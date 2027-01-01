// modules/kill_aura.cpp
// Shared KillAura implementation used by both native bridges.
#include "kill_aura.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <sstream>

namespace lc {
namespace game {

namespace {
const uint32_t kSlotNone = static_cast<uint32_t>(-1);
const char* const kModernUnsupportedAutoBlockReason =
    "Selected auto-block mode requires a validated modern slot, interaction, or Blink packet adapter.";
const char* const kLegacyBlinkAutoBlockReason =
    "Selected legacy mode requires ordered Blink packet buffering; broker is not armed.";
} // namespace

void KillAuraRuntime::ResetCombatState(bool resetAutoBlock)
{
    combatValid = false;
    yawVel = pitchVel = 0.0f;
    grokOrbitPhase = 0.0f;
    grokEngaged = false;
    aimFracX = 0.5f; aimFracY = 0.55f; aimFracZ = 0.5f;
    nextAimPointMs = 0;
    prevValid = false;
    if (resetAutoBlock) {
        LockGuard lock(actionMutex);
        autoBlockState = killaura::AutoBlockState();
    }
}

void KillAuraRuntime::ResetForDisable(bool resetAutoBlock)
{
    lastScanMs = 0;
    currentTarget.clear();
    lastSwitchMs = 0;
    {
        LockGuard lock(actionMutex);
        patternIndex = 0;
        nextAttackMs = 0;
        queuedDelayMs = 0;
        queuedRecorded = false;
    }
    ResetCombatState(resetAutoBlock);
}

bool KillAuraRuntime::BeginScanTick(DWORD now)
{
    if (now - lastScanMs < 50) return false;
    lastScanMs = now;
    return true;
}

KillAuraGate::KillAuraGate()
    : armed_(0), mode_(0), hasTarget_(0), canBlock_(0),
      currentSlot_(kSlotNone), emptySlot_(kSlotNone), swordSlot_(kSlotNone),
      lastTick_(kSlotNone)
{
    kill_aura_gate::PublishRangeSq(rangeSq_, 0.0);
}

void KillAuraGate::Publish(const lc::SharedConfig& cfg, bool hasTargetInRange,
                           bool canBlock, int currentSlot, int emptySlot,
                           int swordSlot)
{
    LockGuard lock(snapshotMutex_);
    mode_.Store(static_cast<uint32_t>(cfg.killAuraAutoBlock));
    kill_aura_gate::PublishRangeSq(rangeSq_,
        (double)cfg.killAuraAutoBlockRange * cfg.killAuraAutoBlockRange);
    hasTarget_.Store(hasTargetInRange ? 1u : 0u);
    canBlock_.Store(canBlock ? 1u : 0u);
    currentSlot_.Store(static_cast<uint32_t>(currentSlot));
    emptySlot_.Store(static_cast<uint32_t>(emptySlot));
    swordSlot_.Store(static_cast<uint32_t>(swordSlot));
    armed_.Store(cfg.killAuraAutoBlock != killaura::BLOCK_NONE ? 1u : 0u);
}

void KillAuraGate::ClearForWorldTransition()
{
    LockGuard lock(snapshotMutex_);
    lastTick_.Store(kSlotNone);
    armed_.Store(0); hasTarget_.Store(0); canBlock_.Store(0);
}

KillAuraGate::Snapshot KillAuraGate::Read()
{
    LockGuard lock(snapshotMutex_);
    Snapshot out;
    out.mode = static_cast<int>(mode_.Load());
    out.hasTarget = hasTarget_.Load() != 0;
    out.canBlock = canBlock_.Load() != 0;
    out.currentSlot = static_cast<int>(currentSlot_.Load());
    out.emptySlot = static_cast<int>(emptySlot_.Load());
    out.swordSlot = static_cast<int>(swordSlot_.Load());
    return out;
}
bool KillAuraGate::ClaimTick(int tick)
{
    if (tick < 0) return false;
    uint32_t previous = lastTick_.Load();
    const uint32_t current = static_cast<uint32_t>(tick);
    return previous != current && lastTick_.CompareExchange(&previous, current);
}

bool RunKillAuraGateStep(KillAuraRuntime& rt, KillAuraGate& gate,
                         KillAuraGateHost& host, bool modern121)
{
    const bool pending = host.attackPending();
    if (!gate.Armed() && !pending) return true;
    if (!host.ready() || !gate.ClaimTick(host.playerTick())) return false;
    const KillAuraGate::Snapshot snap = gate.Read();
    bool usingItem = false;
    if (!host.readUsingItem(usingItem)) return false;
    if (!gate.Armed()) return !usingItem;
    killaura::AutoBlockInput input;
    input.mode = (killaura::AutoBlockMode)snap.mode;
    input.hasTarget = snap.hasTarget;
    input.canBlock = snap.canBlock;
    input.playerBlocking = usingItem;
    input.usingItem = usingItem;
    input.diggingOrPlacing = host.diggingOrPlacing();
    input.slotsSynced = modern121 ? host.slotsSynced() : (snap.currentSlot >= 0);
    input.hasSecondSword = !modern121 && snap.swordSlot >= 0;
    bool wasStateBlocking, blocking;
    killaura::AutoBlockResult result = { killaura::ACTION_NONE, true };
    const bool unsupportedSwap = modern121 && snap.mode == killaura::BLOCK_SWAP;
    const bool release = !snap.hasTarget || !input.canBlock || unsupportedSwap;
    const bool realBlock = snap.mode != killaura::BLOCK_NONE && snap.mode != killaura::BLOCK_FAKE;
    {
        LockGuard lock(rt.actionMutex);
        input.attackDelayMs = rt.Remaining(GetTickCount64());
        wasStateBlocking = rt.autoBlockState.isBlocking;
        if (release || pending) {
            rt.autoBlockState = killaura::AutoBlockState();
        } else if (usingItem && !wasStateBlocking) {
            return false; // Never adopt a manual use as an aura-owned block.
        } else if (!input.diggingOrPlacing) {
            result = killaura::StepAutoBlock(rt.autoBlockState, input);
        }
        blocking = rt.autoBlockState.isBlocking;
    }
    // A queued hit gets a separate release tick. Never release a manual use
    // or start another block while an attack waits for its movement callback.
    if (release || pending) {
        const bool stop = wasStateBlocking && usingItem && realBlock;
        if (stop && !host.stopBlock()) {
            LockGuard lock(rt.actionMutex);
            rt.autoBlockState.isBlocking = true;
            return false;
        }
        if (pending && stop) host.noteBlockReleased();
        if (release || stop || !usingItem) {
            host.releaseUseItem();
            host.setBlocking(false);
        }
        if (unsupportedSwap) host.setUnavailable(kModernUnsupportedAutoBlockReason);
        return !usingItem && !unsupportedSwap && !input.diggingOrPlacing;
    }
    if (input.diggingOrPlacing) return false;
    if (modern121) {
        const uint32_t unsupported = killaura::ACTION_SWAP_EMPTY |
            killaura::ACTION_SWAP_SWORD | killaura::ACTION_INTERACT |
            killaura::ACTION_BLINK_ON;
        if ((result.actions & unsupported) != 0) {
            host.setUnavailable(kModernUnsupportedAutoBlockReason);
            return false;
        }
    } else if ((result.actions & killaura::ACTION_BLINK_ON) != 0) {
        host.setUnavailable(kLegacyBlinkAutoBlockReason);
        return false;
    }
    bool acted = false;
    if ((result.actions & killaura::ACTION_STOP_BLOCK) != 0) {
        if (!host.stopBlock()) return false;
        host.releaseUseItem();
        blocking = false;
        acted = true;
    }
    if ((result.actions & killaura::ACTION_SWAP_EMPTY) != 0 && snap.emptySlot >= 0) {
        bool slotsOk = host.sendSlot(snap.emptySlot);
        if (snap.mode == killaura::BLOCK_SPOOF)
            slotsOk = host.sendSlot(snap.currentSlot) && slotsOk;
        acted = slotsOk || acted;
    }
    if ((result.actions & killaura::ACTION_SWAP_SWORD) != 0 && snap.swordSlot >= 0)
        acted = host.sendSlot(snap.swordSlot) || acted;
    if ((result.actions & killaura::ACTION_START_BLOCK) != 0) {
        host.observeUseItem();
        blocking = host.startBlock();
        if (!blocking) host.releaseUseItem();
        acted = true;
    } else if (!usingItem) {
        blocking = false;
        if (wasStateBlocking) host.releaseUseItem();
    }
    {
        LockGuard lock(rt.actionMutex);
        rt.autoBlockState.isBlocking = blocking;
    }
    host.setBlocking(blocking);
    if (acted) return false;
    return result.allowAttack;
}

KillAuraScanContext BuildKillAuraScanContext(const lc::SharedConfig& cfg,
    double selfX, double selfY, double selfZ, float clientYaw)
{
    KillAuraScanContext scan;
    scan.selfX = selfX; scan.selfY = selfY; scan.selfZ = selfZ;
    scan.clientYaw = clientYaw;
    scan.attackRange = (double)cfg.killAuraAttackRange;
    scan.aimRange = (double)(std::max)(cfg.killAuraSwingRange, cfg.killAuraAttackRange);
    if (cfg.killAuraAutoBlock != killaura::BLOCK_NONE) {
        scan.aimRange = (double)(std::max)(scan.aimRange, (double)cfg.killAuraAutoBlockRange);
    }
    scan.aimRangeSq = scan.aimRange * scan.aimRange;
    scan.fovHalf = (float)std::max(30, std::min(360, cfg.killAuraFov)) * 0.5f;
    scan.policy.requirePlayer = false;
    scan.policy.allowPlayers = cfg.killAuraPlayers;
    scan.policy.allowBosses = cfg.killAuraBosses;
    scan.policy.allowMobs = cfg.killAuraMobs;
    scan.policy.allowAnimals = cfg.killAuraAnimals;
    scan.policy.allowGolems = cfg.killAuraGolems;
    scan.policy.allowSilverfish = cfg.killAuraSilverfish;
    scan.policy.skipTeammates = cfg.killAuraTeams;
    scan.policy.skipBots = cfg.killAuraBotCheck;
    return scan;
}
bool KillAuraCandidatePosition(const KillAuraScanContext& scan,
    double x, double y, double z, double& distSq, double& distance,
    float& fovScore)
{
    double dx = x - scan.selfX, dy = y - scan.selfY, dz = z - scan.selfZ;
    distSq = dx * dx + dy * dy + dz * dz;
    if (!std::isfinite(distSq) || distSq > scan.aimRangeSq) return false;
    double horiz = std::sqrt(dx * dx + dz * dz);
    fovScore = 0.0f;
    if (horiz > 1e-6) {
        float yawTo = (float)(std::atan2(-dx, dz) * 57.29577951308232);
        float delta = std::abs(saaim::ShortestYawDelta(scan.clientYaw, yawTo));
        if (delta > scan.fovHalf) return false;
        fovScore = delta;
    }
    distance = std::sqrt(distSq);
    return true;
}
KillAuraCandidate MakeKillAuraCandidate(const lc::SharedConfig& cfg,
    const KillAuraScanContext& scan, const std::string& stableName,
    double x, double y, double z, double distSq, double distance,
    float health, int armor, int hurtTime, float fovScore)
{
    KillAuraCandidate out;
    out.stableName = stableName;
    out.x = x; out.y = y; out.z = z;
    out.distSq = distSq; out.distance = distance; out.health = health;
    const float healthScore = armor == 0 ? std::numeric_limits<float>::infinity()
        : health * (20.0f / (float)armor);
    out.hurtTime = hurtTime;
    out.rangeTier = distance <= scan.attackRange ? 0
        : distance <= cfg.killAuraSwingRange ? 1 : 2;
    double sortScore = distSq;
    if (cfg.killAuraSort == killaura::SORT_HEALTH) {
        sortScore = std::isfinite(healthScore)
            ? (double)healthScore * 10000.0 + distSq : 1.0e15 + distSq;
    } else if (cfg.killAuraSort == killaura::SORT_HURT_TIME) {
        sortScore = (double)hurtTime * 10000.0 + distSq;
    } else if (cfg.killAuraSort == killaura::SORT_FOV) {
        sortScore = (double)fovScore * 10000.0 + distSq;
    }
    out.score = (double)out.rangeTier * 1.0e12 + sortScore;
    return out;
}
void KillAuraTargetAccumulator::Begin(const std::string& currentTarget)
{
    currentTarget_ = currentTarget;
    bestScore_ = 1e18;
    haveBest_ = false;
    haveCurrent_ = false;
}

int KillAuraTargetAccumulator::Consider(const KillAuraCandidate& candidate)
{
    int flags = 0;
    if (candidate.score < bestScore_) {
        bestScore_ = candidate.score;
        best_ = candidate;
        haveBest_ = true;
        flags |= 1;
    }
    if (!currentTarget_.empty() && candidate.stableName == currentTarget_) {
        current_ = candidate;
        haveCurrent_ = true;
        flags |= 2;
    }
    return flags;
}

KillAuraChoice SelectKillAuraTarget(KillAuraRuntime& rt,
    const lc::SharedConfig& cfg, const KillAuraTargetAccumulator& targets,
    DWORD now)
{
    KillAuraChoice choice;
    if (targets.hasCurrent()) {
        const KillAuraCandidate& cur = targets.current();
        const KillAuraCandidate& best = targets.best();
        DWORD switchDelay = (DWORD)std::max(0, cfg.killAuraSwitchDelayMs);
        bool switchAllowed = cfg.killAuraMode == killaura::TARGET_SWITCH &&
            targets.hasBest() && best.stableName != rt.currentTarget &&
            (rt.lastSwitchMs == 0 || now - rt.lastSwitchMs >= switchDelay);
        if (switchAllowed) {
            rt.currentTarget = best.stableName;
            rt.lastSwitchMs = now;
            choice.x = best.x; choice.y = best.y; choice.z = best.z;
            choice.distSq = best.distSq; choice.health = best.health;
            choice.chosenName = best.stableName;
            choice.chosenIsBest = true;
            choice.resetState = true;
        } else {
            choice.x = cur.x; choice.y = cur.y; choice.z = cur.z;
            choice.distSq = cur.distSq; choice.health = cur.health;
            choice.chosenName = rt.currentTarget;
            choice.chosenIsBest = false;
        }
        choice.haveChosen = true;
    } else if (targets.hasBest()) {
        const KillAuraCandidate& best = targets.best();
        if (best.stableName != rt.currentTarget) {
            rt.currentTarget = best.stableName;
            rt.lastSwitchMs = now;
            choice.resetState = true;
        }
        choice.x = best.x; choice.y = best.y; choice.z = best.z;
        choice.distSq = best.distSq; choice.health = best.health;
        choice.chosenName = best.stableName;
        choice.chosenIsBest = true;
        choice.haveChosen = true;
    } else {
        rt.currentTarget.clear();
        choice.resetState = true;
    }
    return choice;
}

int ComputeKillAuraPhase(bool haveChosen, bool blocking, int attackDelayMs)
{
    if (!haveChosen) return killaura::KA_PHASE_NO_TARGET;
    if (blocking) return killaura::KA_PHASE_BLOCKING;
    return attackDelayMs > 0 ? killaura::KA_PHASE_COOLDOWN : killaura::KA_PHASE_ROTATING;
}

std::string KillAuraConfigSummary(const lc::SharedConfig& cfg, int premotionBackend)
{
    double aimRange = (double)(std::max)(cfg.killAuraSwingRange, cfg.killAuraAttackRange);
    if (cfg.killAuraAutoBlock != killaura::BLOCK_NONE) {
        aimRange = (double)(std::max)(aimRange, (double)cfg.killAuraAutoBlockRange);
    }
    std::ostringstream out;
    out << "rot=" << cfg.killAuraRotMode
        << " rotationMode=" << cfg.killAuraRotMode
        << " pre=" << premotionBackend
        << " mode=" << cfg.killAuraMode
        << " targetMode=" << cfg.killAuraMode
        << " autoBlock=" << cfg.killAuraAutoBlock
        << " block=" << cfg.killAuraAutoBlock
        << " attackRange=" << cfg.killAuraAttackRange
        << " attack=" << cfg.killAuraAttackRange
        << " swingRange=" << cfg.killAuraSwingRange
        << " swing=" << cfg.killAuraSwingRange
        << " aimRange=" << aimRange
        << " aim=" << aimRange
        << " autoBlockRange=" << cfg.killAuraAutoBlockRange
        << " minCps=" << cfg.killAuraMinCps
        << " maxCps=" << cfg.killAuraMaxCps
        << " cps=" << cfg.killAuraMinCps << "-" << cfg.killAuraMaxCps
        << " recordCps=" << cfg.killAuraRecordCps
        << " fov=" << cfg.killAuraFov
        << " weaponsOnly=" << cfg.killAuraWeaponsOnly
        << " smoothing=" << cfg.killAuraSmoothing
        << " moveFix=" << cfg.killAuraMoveFix
        << " players=" << cfg.killAuraPlayers
        << " mobs=" << cfg.killAuraMobs
        << " animals=" << cfg.killAuraAnimals
        << " bosses=" << cfg.killAuraBosses
        << " requirePress=" << cfg.killAuraRequirePress
        << " require=" << cfg.killAuraRequirePress
        << " useRequire=" << cfg.killAuraAutoBlockRequirePress
        << " allowMining=" << cfg.killAuraAllowMining;
    return out.str();
}
std::string KillAuraPremotionUnavailableReason(bool packetRetransform, bool operational)
{
    if (operational) return "";
    return packetRetransform
        ? "Waiting for a movement callback before attacking."
        : "KillAura requires a client movement hook on this JVM.";
}

void LogKillAuraPhaseChange(int phase, const std::function<void(const std::string&)>& log)
{
    static int lastPhase = -1;
    static DWORD lastLogMs = 0;
    const DWORD nowMs = GetTickCount();
    if (phase != lastPhase && (lastLogMs == 0 || nowMs - lastLogMs >= 2000)) {
        lastPhase = phase;
        lastLogMs = nowMs;
        log(std::string("KillAura phase: ") + killaura::KillAuraPhaseName(phase));
    }
}

void LogKillAuraTargetAcquired(const std::string& name, bool hasEntity,
    const std::function<void(const std::string&)>& log)
{
    static std::string lastTarget;
    if (hasEntity && name != lastTarget) {
        lastTarget = name;
        log("KillAura: target acquired: " + name);
    } else if (!hasEntity) {
        lastTarget.clear();
    }
}

KillAuraCombatStep ComputeKillAuraCombatStepEx(KillAuraRuntime& rt,
    const lc::SharedConfig& cfg, bool modern121, DWORD now,
    double selfX, double selfY, double selfZ, float playerEyeHeight,
    float clientYaw, float clientPitch,
    double targetX, double targetY, double targetZ, double targetDistSq,
    double attackRange, float mouseSensitivity)
{
    (void)modern121;
    (void)targetDistSq;
    const double eyeHeight = (std::isfinite(playerEyeHeight) && playerEyeHeight > 0.1f)
        ? (double)playerEyeHeight : 1.62;
    const double eyeX = selfX, eyeY = selfY + eyeHeight, eyeZ = selfZ;
    KillAuraCombatStep out;
    out.randomization = cfg.killAuraRandomize ? cfg.killAuraRandomizeRange * 100.0f : 0.0f;
    const int rotMode = cfg.killAuraRotMode;

    // Live target box is always unleaded and is used for attack gating.
    double liveMinX, liveMinY, liveMinZ, liveMaxX, liveMaxY, liveMaxZ;
    saaim::PlayerAabb(targetX, targetY, targetZ,
        &liveMinX, &liveMinY, &liveMinZ, &liveMaxX, &liveMaxY, &liveMaxZ);
    const killaura::Box liveBox = {
        liveMinX, liveMinY, liveMinZ, liveMaxX, liveMaxY, liveMaxZ };

    double aimFeetX = targetX, aimFeetY = targetY, aimFeetZ = targetZ;
    killaura::Vec3 lastEntity = { rt.prevValid ? rt.prevTX : targetX,
                                  rt.prevValid ? rt.prevTY : targetY,
                                  rt.prevValid ? rt.prevTZ : targetZ };
    // Keep lead prediction only for the Hypixel/Raven mode; standard modes aim
    // at the live target box so the ray gate and rotation agree.
    if (rt.prevValid && rotMode == killaura::ROT_HYPIXEL) {
        aimFeetX += (targetX - rt.prevTX) * 0.55;
        aimFeetY += (targetY - rt.prevTY) * 0.25;
        aimFeetZ += (targetZ - rt.prevTZ) * 0.55;
    }
    rt.prevTX = targetX; rt.prevTY = targetY; rt.prevTZ = targetZ;
    rt.prevValid = true;
    double minX, minY, minZ, maxX, maxY, maxZ;
    saaim::PlayerAabb(aimFeetX, aimFeetY, aimFeetZ,
        &minX, &minY, &minZ, &maxX, &maxY, &maxZ);
    const killaura::Box aimBox = { minX, minY, minZ, maxX, maxY, maxZ };

    float wander = saaim::AimWanderStrength(out.randomization);
    if (now >= rt.nextAimPointMs) {
        saaim::AimPointFracs fracs;
        if (saaim::SelectAimPointFracs(
                eyeX, eyeY, eyeZ, aimFeetX, aimFeetY, aimFeetZ, attackRange, wander,
                &killaura::Rand01, &fracs)) {
            rt.aimFracX = fracs.x; rt.aimFracY = fracs.y; rt.aimFracZ = fracs.z;
        }
        rt.nextAimPointMs = now + 180 + (DWORD)(rand() % 220);
    }
    out.aimPoint = saaim::PointFromFracs(minX, minY, minZ, maxX, maxY, maxZ,
        rt.aimFracX, rt.aimFracY, rt.aimFracZ);
    saaim::Angles targetAng = saaim::AnglesToPoint(eyeX, eyeY, eyeZ,
        out.aimPoint.x, out.aimPoint.y, out.aimPoint.z);
    out.anglesFinite = std::isfinite(targetAng.yaw) && std::isfinite(targetAng.pitch);
    if (!out.anglesFinite) return out;
    const killaura::Vec3 eyes = { eyeX, eyeY, eyeZ };
    const killaura::Vec3 targetPos = { targetX, targetY, targetZ };
    const killaura::Angles clientLook = { clientYaw, clientPitch };
    const killaura::Angles targetLook = { targetAng.yaw, targetAng.pitch };
    float fromYaw = rt.combatValid ? rt.combatYaw : clientLook.yaw;
    float fromPitch = rt.combatValid ? rt.combatPitch : clientLook.pitch;
    if (rotMode == killaura::ROT_GROK) {
        const float skewYaw = cfg.killAuraGrokMaxSkew;
        const float skewPitch = skewYaw * (8.0f / 12.0f);
        killaura::Angles combat = { fromYaw, fromPitch };
        if (!rt.grokEngaged || !rt.combatValid ||
            !killaura::AnglesWithinCone(combat, clientLook, skewYaw, skewPitch)) {
            fromYaw = clientLook.yaw; fromPitch = clientLook.pitch;
        }
    }
    killaura::Angles current = { fromYaw, fromPitch };
    killaura::Angles desired = targetLook;
    bool grokEngage = true;
    if (rotMode == killaura::ROT_NONE) {
        desired = modern121 ? current : clientLook;
    } else if (rotMode == killaura::ROT_GROK) {
        killaura::GrokState grokState;
        grokState.yawVel = rt.yawVel; grokState.pitchVel = rt.pitchVel;
        grokState.orbitPhase = rt.grokOrbitPhase; grokState.engaged = rt.grokEngaged;
        killaura::GrokParams grokParams = {};
        grokParams.maxSkewYaw = cfg.killAuraGrokMaxSkew;
        grokParams.maxSkewPitch = cfg.killAuraGrokMaxSkew * (8.0f / 12.0f);
        grokParams.deadZone = cfg.killAuraDeadZone;
        grokParams.minTurnSpeed = cfg.killAuraMinTurnSpeed;
        grokParams.maxTurnSpeed = cfg.killAuraMaxTurnSpeed;
        grokParams.acceleration = cfg.killAuraAcceleration;
        grokParams.deceleration = cfg.killAuraDeceleration;
        grokParams.noiseStrength = cfg.killAuraNoiseStrength;
        grokParams.clientFovHalf = (float)cfg.killAuraFov * 0.5f;
        killaura::GrokResult grok = killaura::GrokStep(
            current, targetLook, clientLook, grokState, grokParams,
            killaura::Rand01(), killaura::RandSigned01());
        desired = grok.desired;
        rt.yawVel = grok.yawVel; rt.pitchVel = grok.pitchVel;
        rt.grokOrbitPhase = grok.orbitPhase;
        rt.grokEngaged = grok.engage;
        grokEngage = grok.engage;
    } else if (rotMode == killaura::ROT_HYPIXEL) {
        desired = killaura::RavenRaw(eyes, 0.0f, current.yaw, current.pitch,
            targetPos, lastEntity, 1.62f, cfg.killAuraRavenPredictTicks);
        desired.yaw += killaura::RandSigned01() * cfg.killAuraRavenYawRandom;
        desired = killaura::RavenSmooth(desired, current,
            cfg.killAuraRavenSmoothing, 0.0f, 0.0f);
        rt.grokEngaged = false;
    } else if (rotMode == killaura::ROT_LIQUID_BOUNCE) {
        desired = killaura::LimitAngleChange(current, desired,
            cfg.killAuraLbHorizontalSpeed, cfg.killAuraLbVerticalSpeed,
            cfg.killAuraLbSmooth);
        rt.grokEngaged = false;
    } else {
        float smooth = (float)cfg.killAuraSmoothing / 100.0f;
        desired = killaura::StandardRotation(eyes, aimBox, current,
            (float)cfg.killAuraAngleStep + killaura::RandSigned01() * 5.0f, smooth,
            killaura::RandSigned01() * 0.1f, killaura::RandSigned01() * 0.1f);
        rt.grokEngaged = false;
    }
    desired = killaura::GcdPatch(desired, current, mouseSensitivity);
    rt.combatYaw = desired.yaw; rt.combatPitch = desired.pitch; rt.combatValid = true;
    if (rotMode != killaura::ROT_GROK) rt.yawVel = rt.pitchVel = 0.0f;
    out.desired = desired;
    out.silentMode = rotMode == killaura::ROT_SILENT ||
        rotMode == killaura::ROT_LIQUID_BOUNCE ||
        rotMode == killaura::ROT_HYPIXEL ||
        rotMode == killaura::ROT_GROK;
    out.stampSilent = out.silentMode &&
        (rotMode != killaura::ROT_GROK || grokEngage);
    // Unified eye-to-AABB ray/box gate for both bridges.
    bool onTarget = killaura::RayIntersectsBox(eyes, desired, liveBox, attackRange);
    if (rotMode == killaura::ROT_NONE) onTarget = true;
    if (rotMode == killaura::ROT_GROK && !grokEngage) onTarget = false;
    out.onTarget = onTarget;
    out.inAttackRange = killaura::DistanceToBox(eyes, liveBox) <= attackRange;
    return out;
}

KillAuraCombatStep ComputeKillAuraCombatStep(KillAuraRuntime& rt,
    const lc::SharedConfig& cfg, bool modern121, DWORD now,
    double selfX, double selfY, double selfZ, float clientYaw, float clientPitch,
    double targetX, double targetY, double targetZ, double targetDistSq,
    double attackRange, float mouseSensitivity)
{
    return ComputeKillAuraCombatStepEx(rt, cfg, modern121, now,
        selfX, selfY, selfZ, 1.62f, clientYaw, clientPitch,
        targetX, targetY, targetZ, targetDistSq, attackRange, mouseSensitivity);
}

KillAuraAttackDispatch DispatchKillAuraAttack(KillAuraRuntime& rt,
    const lc::SharedConfig& cfg, bool premotionOperational, ULONGLONG now,
    const std::function<bool()>& queueAttack)
{
    if (!premotionOperational) return KillAuraAttackDispatch::WaitingForPremotion;
    LockGuard lock(rt.actionMutex);
    if (rt.Remaining(now) || !queueAttack || !queueAttack()) return KillAuraAttackDispatch::None;
    rt.queuedDelayMs = (int)killaura::AttackDelayMs(
        rt.autoBlockState.isBlocking, cfg.killAuraAutoBlockCps,
        cfg.killAuraRecordCps, rt.patternIndex, cfg.killAuraMinCps,
        cfg.killAuraMaxCps, killaura::Rand01());
    rt.queuedRecorded = cfg.killAuraRecordCps;
    return KillAuraAttackDispatch::Queued;
}

void KillAuraRuntime::CompleteAttack(bool fired, ULONGLONG now)
{
    LockGuard lock(actionMutex);
    if (fired && queuedDelayMs > 0) {
        nextAttackMs = now + queuedDelayMs;
        if (queuedRecorded) ++patternIndex;
    }
    queuedDelayMs = 0;
    queuedRecorded = false;
}
} // namespace game
} // namespace lc
