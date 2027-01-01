#include <cmath>
#include <iostream>
#include <vector>

#include "../src/main/cpp/kill_aura_core.h"
#include "../src/main/cpp/kill_aura_gate_state.h"
#include "../src/main/cpp/kill_aura_move_fix.h"
#include "../src/main/cpp/modules/kill_aura.h"

static int failures = 0;
static void Check(bool value, const char* message) { if (!value) { std::cerr << "FAIL: " << message << std::endl; ++failures; } }
static void Near(double expected, double actual, double eps, const char* message) { Check(std::abs(expected - actual) <= eps, message); }

static void TestGeometry()
{
    killaura::Box box = { 2, 0, -0.5, 3, 2, 0.5 };
    killaura::Vec3 eyes = { 0, 1.6, 0 };
    Near(2.0, killaura::DistanceToBox(eyes, box), 0.0001, "distance to nearest box point");
    Near(180.0, killaura::AngleToEntity(eyes, 0, 2, 0), 0.001, "OpenMyau doubled FOV angle");
    Check(killaura::RayIntersectsBox(eyes, {-90, 0}, box, 4.0), "ray reaches target box");
    Check(!killaura::RayIntersectsBox(eyes, {90, 0}, box, 4.0), "opposite ray misses target box");
}

static void TestTargets()
{
    std::vector<killaura::TargetCandidate> values;
    values.push_back({"far", 5, 1, 1, 2, false, false, false});
    values.push_back({"swing", 3.4, 20, 5, 10, true, false, false});
    values.push_back({"attack", 2.8, 10, 4, 8, true, true, false});
    values.push_back({"priority", 2.9, 30, 6, 9, true, true, true});
    killaura::ApplyRangeAndPriorityTiers(values);
    Check(values.size() == 1 && values[0].stableId == "priority", "range and priority tiers match upstream");

    values.clear();
    values.push_back({"distance", 2, 30, 5, 50, true, true, false});
    values.push_back({"health", 3, 1, 4, 10, true, true, false});
    killaura::SortTargets(values, killaura::SORT_HEALTH);
    Check(values[0].stableId == "health", "health sort");
    killaura::SortTargets(values, killaura::SORT_DISTANCE);
    Check(values[0].stableId == "distance", "distance tie-break/sort");
}

static void TestRotations()
{
    Near(181.0, killaura::GcdPatch({-179, 0}, {179, 0}, 0.5f).yaw, 0.08, "shortest grid turn");
    killaura::Angles desired = { 14.0f, 5.0f }, previous = { 0, 0 };
    killaura::Angles fixed = killaura::GcdPatch(desired, previous, 0.5f);
    float gcd = killaura::MouseGcd(0.5f);
    Near(0.0, std::fmod(std::abs(fixed.yaw), gcd), 0.0002, "yaw sensitivity grid");

    killaura::Angles back = killaura::SmoothBack({90, 30}, {0, 0});
    Near(63.0, back.yaw, 0.001, "smooth-back 30 percent yaw");

    killaura::Angles raven = killaura::RavenRaw({0,0,0}, 1.62f, 0, 0, {3,0,0}, {2.5,0,0}, 1.62f, 2);
    Check(raven.yaw < -80 && raven.yaw > -100, "Raven predicted yaw");
}

static void TestGrok()
{
    killaura::Angles client = { 0.0f, 0.0f };
    killaura::Angles farDesired = { 90.0f, 40.0f };
    killaura::Angles clamped = killaura::ClampAnglesToCone(farDesired, client, 12.0f, 8.0f);
    Near(12.0, clamped.yaw, 0.001, "cone clamps yaw to skew");
    Near(8.0, clamped.pitch, 0.001, "cone clamps pitch to skew");
    Check(killaura::AnglesWithinCone(clamped, client, 12.0f, 8.0f), "clamped angles stay in cone");
    Check(!killaura::AnglesWithinCone(farDesired, client, 12.0f, 8.0f), "far angles outside cone");

    killaura::Angles wrapClient = { 170.0f, 0.0f };
    killaura::Angles wrapDesired = { -170.0f, 0.0f };
    killaura::Angles wrapClamped = killaura::ClampAnglesToCone(wrapDesired, wrapClient, 12.0f, 8.0f);
    Near(12.0, std::abs(killaura::Shortest(wrapClient.yaw, wrapClamped.yaw)), 0.01,
         "cone uses shortest yaw path");
    Check(killaura::AnglesWithinCone(wrapClamped, wrapClient, 12.0f, 8.0f),
          "wrapped clamp stays within skew");

    killaura::GrokState state;
    killaura::GrokParams params = {};
    params.maxSkewYaw = 12.0f;
    params.maxSkewPitch = 8.0f;
    params.deadZone = 0.5f;
    params.minTurnSpeed = 5.0f;
    params.maxTurnSpeed = 25.0f;
    params.acceleration = 2.5f;
    params.deceleration = 1.5f;
    params.noiseStrength = 0.0f;
    params.clientFovHalf = 180.0f;

    killaura::Angles target = { 10.0f, 2.0f };
    killaura::GrokResult first = killaura::GrokStep(client, target, client, state, params, 0.5f, 0.0f);
    Check(killaura::AnglesWithinCone(first.desired, client, 14.0f, 10.0f), "Grok step stays near client cone");
    Check(first.engage, "near target engages silent stamp");
    Check(std::abs(first.yawVel - state.yawVel) <= params.maxTurnSpeed * 0.35f + 0.01f, "jerk limited yaw");

    // Dead zone: from already on intent with zero vel should barely move.
    state.yawVel = 0.0f;
    state.pitchVel = 0.0f;
    state.orbitPhase = 0.0f;
    killaura::Angles onTarget = { 0.1f, 0.0f };
    killaura::GrokResult settled = killaura::GrokStep(onTarget, onTarget, client, state, params, 0.4f, 0.0f);
    Check(std::abs(settled.desired.yaw - onTarget.yaw) < 3.0f, "dead zone leaves residual without snap");

    // Target far outside FOV must not engage.
    params.clientFovHalf = 30.0f;
    killaura::Angles behind = { 120.0f, 0.0f };
    killaura::GrokResult noEngage = killaura::GrokStep(client, behind, client, state, params, 0.5f, 0.0f);
    Check(!noEngage.engage, "out-of-FOV target disengages");
    Check(killaura::AnglesWithinCone(noEngage.desired, client, 14.0f, 10.0f),
          "disengaged step still cone-clamped");
}

static void TestCps()
{
    Check(killaura::RecordedPatternSize() > 1000, "full recorded trace retained");
    Check(killaura::RecordedDelayMs(0) == 16 && killaura::RecordedDelayMs(1) == 22, "record trace begins exactly");
    Check(killaura::RecordedDelayMs(killaura::RecordedPatternSize()) == 16, "record trace wraps");
    Check(killaura::NextNormalDelayMs(14, 14, 0.5) == 71, "normal CPS Java long sampling behavior");
    Check(killaura::AttackDelayMs(true, 8.0f, true, 0, 14, 14, 0.5) == 125,
          "blocking uses auto-block CPS ahead of recorded CPS");
    Check(killaura::AttackDelayMs(false, 8.0f, true, 0, 14, 14, 0.5) == 16,
          "record mode uses current trace entry when not blocking");
}

static void TestAutoBlock()
{
    killaura::AutoBlockState state;
    killaura::AutoBlockInput in = { killaura::BLOCK_HYPIXEL, true, true, false, false, false, true, true, 0 };
    killaura::AutoBlockResult first = killaura::StepAutoBlock(state, in);
    Check((first.actions & killaura::ACTION_START_BLOCK) != 0 && !first.allowAttack,
          "starting a block owns the tick");
    in.playerBlocking = true;
    killaura::AutoBlockResult second = killaura::StepAutoBlock(state, in);
    Check((second.actions & killaura::ACTION_START_BLOCK) == 0,
          "holding a block does not repeat use");

    state = killaura::AutoBlockState(); in.mode = killaura::BLOCK_MORDEN; in.playerBlocking = true;
    Check(!killaura::StepAutoBlock(state, in).allowAttack && state.mordenTick == 1, "Morden first hold tick");
    Check(!killaura::StepAutoBlock(state, in).allowAttack && state.mordenTick == 2, "Morden second hold tick");
    in.playerBlocking = false;
    killaura::AutoBlockResult third = killaura::StepAutoBlock(state, in);
    Check(third.allowAttack && (third.actions & killaura::ACTION_START_BLOCK) != 0 && state.mordenTick == 0, "Morden attack/block tick");

    state = killaura::AutoBlockState();
    in = { killaura::BLOCK_SWAP, true, true, false, false, true, true, true, 0 };
    killaura::AutoBlockResult digging = killaura::StepAutoBlock(state, in);
    Check((digging.actions & (killaura::ACTION_START_BLOCK | killaura::ACTION_SWAP_SWORD)) == 0,
          "Swap auto-block yields while breaking blocks");
}

static void TestYawContinuityAndDuplicateLook()
{
    const float acrossPos = killaura::UnwrapYawNear(179.0f, -179.0f);
    Check(std::abs(acrossPos - 181.0f) < 1e-4f, "unwrap crosses +180 smoothly instead of wrapping -358");
    const float acrossNeg = killaura::UnwrapYawNear(-350.0f, 15.0f);
    Check(std::abs(acrossNeg - (-345.0f)) < 1e-4f, "unwrap stays near -350 to avoid AimModulo360");
    Check(killaura::IsDuplicateLook(45.0f, 10.0f, 45.0f, 10.0f), "identical look flagged as duplicate");
    Check(!killaura::IsDuplicateLook(45.0f, 10.0f, 45.1f, 10.0f), "changed yaw is not duplicate");
    Check(!killaura::IsDuplicateLook(45.0f, 10.0f, 45.0f, 9.9f), "changed pitch is not duplicate");

    float outYaw = 0.0f, outPitch = 0.0f, outBody = 0.0f;
    Check(killaura::SanitizeLookForWrite(185.5f, 120.0f, -190.25f,
              &outYaw, &outPitch, &outBody),
          "finite continuous look accepted for write");
    Near(185.5, outYaw, 1e-4, "write keeps continuous yaw >180");
    Near(-190.25, outBody, 1e-4, "write keeps continuous body yaw <-180");
    Near(90.0, outPitch, 1e-4, "write clamps pitch only");
    Check(!killaura::SanitizeLookForWrite(NAN, 0.0f, 0.0f, &outYaw, &outPitch, &outBody),
          "non-finite yaw rejected");
    Check(!killaura::SanitizeLookForWrite(0.0f, 0.0f, INFINITY, &outYaw, &outPitch, &outBody),
          "non-finite body yaw rejected");

    Check(!killaura::PendingAttackStale(1000, 1050), "fresh pending attack accepted");
    Check(killaura::PendingAttackStale(1000, 1101), "pending attack older than 100ms rejected");
    Check(!killaura::PendingAttackStale(1000, 1101, killaura::kAfterBlockReleaseMaxAgeMs),
          "release tick allows a delayed next callback");
    Check(killaura::PendingAttackStale(1000, 1151, killaura::kAfterBlockReleaseMaxAgeMs),
          "release adds at most one tick to the original deadline");
    Check(!killaura::PendingAttackStale(0, 5000), "uninitialized queue timestamp is not stale");
    Check(killaura::SameKillAuraTarget("player#7", 42, "player#7", 42),
          "matching target key and id accepted");
    Check(!killaura::SameKillAuraTarget("player#7", 42, "player#8", 42),
          "switched target key rejected");
    Check(!killaura::SameKillAuraTarget("player#7", 42, "player#7", 43),
          "replaced entity id rejected");
}

static void TestBoxRayGate()
{
    killaura::Vec3 eyes = { 0.0, 1.62, 0.0 };
    double minX, minY, minZ, maxX, maxY, maxZ;
    saaim::PlayerAabb(2.0, 0.0, 0.0, &minX, &minY, &minZ, &maxX, &maxY, &maxZ);
    killaura::Box box = { minX, minY, minZ, maxX, maxY, maxZ };
    Check(killaura::AttackRayHitsBox(eyes, { -90.0f, 0.0f }, box, 3.0),
          "observed look ray hits live box inside effective range");
    Check(!killaura::AttackRayHitsBox(eyes, { 90.0f, 0.0f }, box, 3.0),
          "observed look ray miss rejected");
    Check(!killaura::AttackRayHitsBox(eyes, { -90.0f, 0.0f }, box, 1.9),
          "box beyond configured range minus safety margin rejected");

    const double tn = killaura::KillAuraEffectiveAttackRange(3.0);
    Near(2.75, tn, 1e-6, "3.0 configured range keeps a 0.25 safety margin");
}

static void TestGateState()
{
    kill_aura_gate::AtomicU64 range;
    kill_aura_gate::PublishRangeSq(range, 12.5);
    Near(12.5, kill_aura_gate::ReadRangeSq(range), 0.0001, "atomic range round-trip");

    lc::game::KillAuraGate gate;
    Check(gate.ClaimTick(0), "initial player tick");
    Check(!gate.ClaimTick(0), "duplicate callback rejected");
    Check(gate.ClaimTick(1), "next player tick allowed even during catch-up");
    Check(!gate.ClaimTick(-1), "unreadable tick rejected");
    gate.ClearForWorldTransition();
    Check(gate.ClaimTick(1), "new world resets gate");
}

static void TestSharedTargeting()
{
    lc::SharedConfig cfg;
    cfg.killAuraFov = 360;
    cfg.killAuraAutoBlock = killaura::BLOCK_NONE;
    cfg.killAuraAutoBlockRange = 6.0f;
    cfg.killAuraAttackRange = 3.0f;
    cfg.killAuraSwingRange = 3.5f;
    lc::game::KillAuraScanContext scan =
        lc::game::BuildKillAuraScanContext(cfg, 0, 0, 0, 0);
    Near(3.5, scan.aimRange, 1e-6, "scan range ignores auto-block range when auto-block is none");
    cfg.killAuraAutoBlock = killaura::BLOCK_HYPIXEL;
    scan = lc::game::BuildKillAuraScanContext(cfg, 0, 0, 0, 0);
    Near(6.0, scan.aimRange, 1e-6, "scan range includes auto-block range when enabled");
    cfg.killAuraAutoBlock = killaura::BLOCK_NONE;
    scan = lc::game::BuildKillAuraScanContext(cfg, 0, 0, 0, 0);
    double distSq = 0, distance = 0;
    float fov = 0;
    Check(lc::game::KillAuraCandidatePosition(scan, 2, 0, 0, distSq, distance, fov),
          "shared candidate accepted in range");
    Near(2.0, distance, 1e-6, "shared candidate distance");
    Check(!lc::game::KillAuraCandidatePosition(scan, 4.0, 0, 0, distSq, distance, fov),
          "candidate outside attack/swing range rejected without auto-block widening");

    lc::SharedConfig summaryCfg;
    summaryCfg.killAuraRotMode = killaura::ROT_LEGIT;
    summaryCfg.killAuraAutoBlock = killaura::BLOCK_NONE;
    summaryCfg.killAuraAutoBlockRange = 6.0f;
    summaryCfg.killAuraMoveFix = killaura::MOVE_FIX_NONE;
    summaryCfg.killAuraRequirePress = false;
    summaryCfg.killAuraAttackRange = 3.0f;
    summaryCfg.killAuraMinCps = 9;
    summaryCfg.killAuraMaxCps = 13;
    const std::string summary = lc::game::KillAuraConfigSummary(summaryCfg, 2);
    Check(summary.find("rot=1") != std::string::npos &&
          summary.find("rotationMode=1") != std::string::npos &&
          summary.find("pre=2") != std::string::npos &&
          summary.find("mode=1") != std::string::npos &&
          summary.find("targetMode=1") != std::string::npos &&
          summary.find("autoBlock=0") != std::string::npos &&
          summary.find("block=0") != std::string::npos &&
          summary.find("attackRange=3") != std::string::npos &&
          summary.find("attack=3") != std::string::npos &&
          summary.find("swingRange=3.5") != std::string::npos &&
          summary.find("swing=3.5") != std::string::npos &&
          summary.find("aimRange=3.5") != std::string::npos &&
          summary.find("aim=") != std::string::npos &&
          summary.find("autoBlockRange=6") != std::string::npos &&
          summary.find("minCps=9") != std::string::npos &&
          summary.find("maxCps=13") != std::string::npos &&
          summary.find("cps=9-13") != std::string::npos &&
          summary.find("fov=360") != std::string::npos &&
          summary.find("weaponsOnly=1") != std::string::npos &&
          summary.find("smoothing=0") != std::string::npos &&
          summary.find("moveFix=0") != std::string::npos &&
          summary.find("requirePress=0") != std::string::npos &&
          summary.find("require=0") != std::string::npos,
          "config summary exposes effective diagnostics");
    lc::SharedConfig summaryCfg2 = summaryCfg;
    summaryCfg2.killAuraMoveFix = killaura::MOVE_FIX_SILENT;
    summaryCfg2.killAuraRequirePress = true;
    summaryCfg2.killAuraAutoBlock = killaura::BLOCK_VANILLA;
    summaryCfg2.killAuraAutoBlockRange = 6.0f;
    const std::string summary2 = lc::game::KillAuraConfigSummary(summaryCfg2, 2);
    Check(summary2.find("moveFix=1") != std::string::npos &&
          summary2.find("requirePress=1") != std::string::npos &&
          summary2.find("autoBlock=1") != std::string::npos &&
          summary2.find("block=1") != std::string::npos &&
          summary2.find("aimRange=6") != std::string::npos &&
          summary2.find("aim=6") != std::string::npos,
          "config summary reflects moveFix, requirePress, and effective auto-block aim range");
    cfg.killAuraFov = 60;
    scan = lc::game::BuildKillAuraScanContext(cfg, 0, 0, 0, 0);
    Check(!lc::game::KillAuraCandidatePosition(scan, -2, 0, 0, distSq, distance, fov),
          "shared candidate outside FOV rejected");

    cfg.killAuraFov = 360;
    cfg.killAuraSort = killaura::SORT_HEALTH;
    scan = lc::game::BuildKillAuraScanContext(cfg, 0, 0, 0, 0);
    const lc::game::KillAuraCandidate healthy = lc::game::MakeKillAuraCandidate(
        cfg, scan, "healthy", 2.0, 0, 0, 4.0, 2.0, 20.0f, 20, 0, 0.0f);
    const lc::game::KillAuraCandidate weak = lc::game::MakeKillAuraCandidate(
        cfg, scan, "weak", 2.5, 0, 0, 6.25, 2.5, 5.0f, 20, 0, 0.0f);
    Check(weak.score < healthy.score, "health sort prefers lower effective health");

    lc::game::KillAuraRuntime rt;
    cfg.killAuraMode = killaura::TARGET_SWITCH;
    cfg.killAuraSwitchDelayMs = 150;
    lc::game::KillAuraTargetAccumulator acc;
    acc.Begin("");
    acc.Consider(healthy);
    lc::game::KillAuraChoice choice =
        lc::game::SelectKillAuraTarget(rt, cfg, acc, 1000);
    Check(choice.haveChosen && choice.chosenIsBest && choice.resetState &&
          rt.currentTarget == "healthy", "initial target acquisition");

    acc.Begin(rt.currentTarget);
    acc.Consider(weak);
    acc.Consider(healthy);
    choice = lc::game::SelectKillAuraTarget(rt, cfg, acc, 1100);
    Check(choice.haveChosen && !choice.chosenIsBest &&
          choice.chosenName == "healthy", "switch delay retains current target");
    choice = lc::game::SelectKillAuraTarget(rt, cfg, acc, 1200);
    Check(choice.chosenIsBest && choice.resetState && rt.currentTarget == "weak",
          "switch occurs after the delay expires");

    rt.currentTarget = "healthy";
    cfg.killAuraMode = killaura::TARGET_SINGLE;
    acc.Begin(rt.currentTarget);
    acc.Consider(weak);
    acc.Consider(healthy);
    choice = lc::game::SelectKillAuraTarget(rt, cfg, acc, 5000);
    Check(!choice.chosenIsBest && choice.chosenName == "healthy",
          "single-target mode retains current target");

    Check(lc::game::ComputeKillAuraPhase(false, false, 0) == killaura::KA_PHASE_NO_TARGET,
          "phase no target");
    Check(lc::game::ComputeKillAuraPhase(true, true, 0) == killaura::KA_PHASE_BLOCKING,
          "phase blocking");
    Check(lc::game::ComputeKillAuraPhase(true, false, 10) == killaura::KA_PHASE_COOLDOWN,
          "phase cooldown");
    Check(lc::game::ComputeKillAuraPhase(true, false, 0) == killaura::KA_PHASE_ROTATING,
          "phase rotating");
}

static void TestSharedRotationAndAttack()
{
    lc::SharedConfig cfg;
    cfg.killAuraRotMode = killaura::ROT_SILENT;
    cfg.killAuraRandomize = false;
    lc::game::KillAuraRuntime rt;
    const lc::game::KillAuraCombatStep step = lc::game::ComputeKillAuraCombatStep(
        rt, cfg, false, 500, 0, 0, 0, 0, 0, 2, 0, 0, 4.0, 3.0, 0.5f);
    Check(step.anglesFinite, "aim target produces finite angles");
    Check(step.aimPoint.x > 1.7 && step.aimPoint.x < 2.3,
          "aim point stays inside target box");
    Check(step.silentMode && step.stampSilent, "silent rotation stamps pre-motion look");
    Check(rt.combatValid, "rotation records combat angles");

    cfg.killAuraRotMode = killaura::ROT_NONE;
    lc::game::KillAuraRuntime legacy;
    legacy.combatValid = true; legacy.combatYaw = 15.0f; legacy.combatPitch = 5.0f;
    lc::game::KillAuraRuntime modern;
    modern.combatValid = true; modern.combatYaw = 15.0f; modern.combatPitch = 5.0f;
    const lc::game::KillAuraCombatStep legacyStep = lc::game::ComputeKillAuraCombatStep(
        legacy, cfg, false, 500, 0, 0, 0, 0, 0, 2, 0, 0, 4.0, 3.0, 0.5f);
    const lc::game::KillAuraCombatStep modernStep = lc::game::ComputeKillAuraCombatStep(
        modern, cfg, true, 500, 0, 0, 0, 0, 0, 2, 0, 0, 4.0, 3.0, 0.5f);
    Check(std::abs(legacyStep.desired.yaw) < 0.01f, "legacy ROT_NONE targets client look");
    Near(15.0, modernStep.desired.yaw, 0.5, "modern ROT_NONE holds previous combat angle");

    lc::game::KillAuraRuntime legacyRange;
    const lc::game::KillAuraCombatStep legacyWindow = lc::game::ComputeKillAuraCombatStep(
        legacyRange, cfg, false, 500, 0, 0, 0, 0, 0, 2.8, 0, 0, 2.8 * 2.8, 3.0, 0.5f);
    lc::game::KillAuraRuntime modernRange;
    const lc::game::KillAuraCombatStep modernWindow = lc::game::ComputeKillAuraCombatStep(
        modernRange, cfg, true, 500, 0, 0, 0, 0, 0, 2.8, 0, 0, 2.8 * 2.8, 3.0, 0.5f);
    Check(legacyWindow.onTarget && legacyWindow.inAttackRange,
          "legacy attack range uses unified eye-to-box gate");
    Check(modernWindow.onTarget && modernWindow.inAttackRange,
          "modern attack range uses unified eye-to-box gate");

    cfg.killAuraMinCps = 14; cfg.killAuraMaxCps = 14;
    cfg.killAuraRecordCps = false;
    lc::game::KillAuraRuntime attackRt;
    using lc::game::DispatchKillAuraAttack;
    using lc::game::KillAuraAttackDispatch;
    int calls = 0;
    auto enqueue = [&]() { ++calls; return true; };
    Check(DispatchKillAuraAttack(attackRt, cfg, false, 100, enqueue) ==
          KillAuraAttackDispatch::WaitingForPremotion && !calls, "no worker attack fallback");
    Check(DispatchKillAuraAttack(attackRt, cfg, true, 110, [] { return false; }) ==
          KillAuraAttackDispatch::None && !attackRt.queuedDelayMs, "busy queue consumes no delay");
    cfg.killAuraRecordCps = true;
    Check(DispatchKillAuraAttack(attackRt, cfg, true, 120, enqueue) ==
          KillAuraAttackDispatch::Queued && !attackRt.Remaining(125) && !attackRt.patternIndex,
          "enqueue alone consumes no cooldown or trace entry");
    attackRt.CompleteAttack(false, 130);
    Check(!attackRt.Remaining(130) && !attackRt.patternIndex, "live ray rejection permits retry");
    DispatchKillAuraAttack(attackRt, cfg, true, 140, enqueue);
    attackRt.CompleteAttack(true, 180);
    Check(attackRt.Remaining(180) == 16 && attackRt.patternIndex == 1,
          "successful execution starts cooldown at delivery");
    Check(DispatchKillAuraAttack(attackRt, cfg, true, 195, enqueue) ==
          KillAuraAttackDispatch::None && calls == 2, "cooldown rejects an early attack");
    Check(DispatchKillAuraAttack(attackRt, cfg, true, 196, enqueue) ==
          KillAuraAttackDispatch::Queued, "next attack after full cooldown");
    attackRt.ResetForDisable(true);
    attackRt.CompleteAttack(true, 201);
    Check(!attackRt.Remaining(201) && !attackRt.patternIndex, "disable discards late completion");
}

struct FakeGateHost : lc::game::KillAuraGateHost
{
    bool blockingItem;
    bool stopResult;
    bool startResult;
    bool started;
    bool stopped;
    bool observed;
    bool released;
    bool blocking;
    int sentSlot;
    std::string unavailable;
    FakeGateHost() : blockingItem(false), stopResult(true), startResult(true),
        started(false), stopped(false), observed(false), released(false),
        blocking(false), sentSlot(-999) {}
    int tick = 1;
    bool pending = false;
    bool attackPending() override { return pending; }
    int playerTick() override { return tick; }
    bool ready() override { return true; }
    bool itemReadable = true;
    int releaseNotes = 0;
    bool readUsingItem(bool& out) override { out = blockingItem; return itemReadable; }
    void noteBlockReleased() override { ++releaseNotes; }
    bool diggingOrPlacing() override { return false; }
    bool slotsSynced() override { return true; }
    bool stopBlock() override { stopped = true; return stopResult; }
    bool startBlock() override { started = true; return startResult; }
    bool sendSlot(int slot) override { sentSlot = slot; return true; }
    void setBlocking(bool value) override { blocking = value; }
    void observeUseItem() override { observed = true; }
    void releaseUseItem() override { released = true; }
    void setUnavailable(const std::string& reason) override { unavailable = reason; }
};

static void TestSharedGate()
{
    lc::SharedConfig cfg;
    cfg.killAuraAutoBlock = killaura::BLOCK_HYPIXEL;
    cfg.killAuraAutoBlockRange = 6.0f;

    lc::game::KillAuraRuntime rt;
    lc::game::KillAuraGate gate;
    FakeGateHost host;
    gate.Publish(cfg, true, true);
    Check(gate.Armed() && gate.CanBlock(), "gate publish arms inputs");
    Check(!lc::game::RunKillAuraGateStep(rt, gate, host, false),
          "block tick excludes attack");
    Check(host.started && host.observed && host.blocking,
          "Hypixel start block observes exclusive use ownership");

    host.pending = true;
    host.blockingItem = true;
    Check(!lc::game::RunKillAuraGateStep(rt, gate, host, false) && !host.stopped,
          "duplicate walking callback cannot consume a second action");
    ++host.tick;
    host.itemReadable = false;
    Check(!lc::game::RunKillAuraGateStep(rt, gate, host, false) && !host.stopped &&
          rt.autoBlockState.isBlocking, "unknown use state preserves the owned block");
    ++host.tick;
    host.itemReadable = true;
    host.stopResult = false;
    Check(!lc::game::RunKillAuraGateStep(rt, gate, host, false) && host.releaseNotes == 0 &&
          rt.autoBlockState.isBlocking, "failed release gives no extra attack time");
    ++host.tick;
    host.stopResult = true;
    host.stopped = false;
    Check(!lc::game::RunKillAuraGateStep(rt, gate, host, false) && host.stopped && host.releaseNotes == 1,
          "owned block stops before a pending attack");
    ++host.tick;
    host.blockingItem = false;
    Check(lc::game::RunKillAuraGateStep(rt, gate, host, false),
          "attack allowed only after observing release on another tick");
    ++host.tick;
    host.blockingItem = true;
    host.stopped = false;
    Check(!lc::game::RunKillAuraGateStep(rt, gate, host, false) && !host.stopped,
          "manual use is never released by the attack gate");

    ++host.tick;
    host.pending = false;
    host.started = false;
    Check(!lc::game::RunKillAuraGateStep(rt, gate, host, false) && !host.started &&
          !rt.autoBlockState.isBlocking, "manual use cannot become aura-owned");
    ++host.tick;
    host.blockingItem = false;
    host.startResult = false;
    host.released = false;
    Check(!lc::game::RunKillAuraGateStep(rt, gate, host, false) && host.released &&
          !rt.autoBlockState.isBlocking, "failed block does not leak use ownership");

    lc::SharedConfig releaseCfg = cfg;
    releaseCfg.killAuraAutoBlock = killaura::BLOCK_VANILLA;
    lc::game::KillAuraRuntime releaseRt;
    releaseRt.autoBlockState.isBlocking = true;
    lc::game::KillAuraGate releaseGate;
    FakeGateHost releaseHost;
    releaseHost.blockingItem = true;
    releaseGate.Publish(releaseCfg, false, true);
    Check(!lc::game::RunKillAuraGateStep(releaseRt, releaseGate, releaseHost, true),
          "lost target release denies the attack on the release tick");
    Check(releaseHost.stopped && releaseHost.released && !releaseHost.blocking && releaseHost.releaseNotes == 0,
          "lost target stops aura-owned blocking once");

    lc::SharedConfig swapCfg = cfg;
    swapCfg.killAuraAutoBlock = killaura::BLOCK_SWAP;
    lc::game::KillAuraRuntime swapRt;
    lc::game::KillAuraGate swapGate;
    FakeGateHost swapHost;
    swapGate.Publish(swapCfg, true, true);
    Check(!lc::game::RunKillAuraGateStep(swapRt, swapGate, swapHost, true) &&
          swapHost.unavailable.find("modern") != std::string::npos,
          "modern rejects unsupported swap auto-block");

    lc::SharedConfig blinkCfg = cfg;
    blinkCfg.killAuraAutoBlock = killaura::BLOCK_BLINK;
    lc::game::KillAuraRuntime blinkRt;
    lc::game::KillAuraGate blinkGate;
    FakeGateHost blinkHost;
    blinkGate.Publish(blinkCfg, true, true);
    Check(!lc::game::RunKillAuraGateStep(blinkRt, blinkGate, blinkHost, false) &&
          blinkHost.unavailable.find("Blink") != std::string::npos,
          "legacy rejects unsupported blink auto-block");
}

static void TestMoveFix()
{
    using namespace lc::game;
    Ownership owners;
    ka_premotion::MoveFixTick tick;
    Check(!tick.begin(killaura::MOVE_FIX_NONE) && !tick.claim(owners), "off leaves movement alone");
    Check(tick.begin(killaura::MOVE_FIX_STRICT) && !tick.claim(owners), "strict rotates without remapping");
    Check(!tick.begin(killaura::MOVE_FIX_SILENT) && tick.claim(owners) && tick.current(),
          "silent waits for input and owns movement and look");
    Check(!tick.claim(owners), "only one sample per tick");
    owners.reset();
    auto clutch = owners.acquireLease(Resource::Look, Owner::Clutch);
    Check(!tick.current(), "world transition invalidates move fix");
    tick.finish();
    Check(clutch.current(), "cleanup preserves replacement owner");
    tick.begin(killaura::MOVE_FIX_SILENT);
    Check(!tick.claim(owners) && owners.ownerOf(Resource::Forward) == Owner::None,
          "conflicting look owner unwinds partial claim");
    clutch.release();
    auto wtap = owners.acquireLease(Resource::Forward, Owner::WTap);
    tick.begin(killaura::MOVE_FIX_SILENT);
    Check(!tick.claim(owners) && wtap.current(), "WTap keeps forward");
    wtap.release();
    tick.begin(killaura::MOVE_FIX_SILENT);
    tick.finish();
    Check(!tick.claim(owners), "cancelled sample cannot replay");
}

int main()
{
    TestMoveFix();
    TestGeometry(); TestTargets(); TestRotations(); TestYawContinuityAndDuplicateLook(); TestBoxRayGate(); TestGrok(); TestCps(); TestAutoBlock(); TestGateState();
    TestSharedTargeting(); TestSharedRotationAndAttack(); TestSharedGate();
    if (failures) return 1;
    std::cout << "kill_aura_core_tests: all passed" << std::endl;
    return 0;
}
