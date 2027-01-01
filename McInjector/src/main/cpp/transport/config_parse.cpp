// transport/config_parse.cpp
// Shared config-parser blocks proven identical between both bridges.

#include "transport/config_parse.h"

#include "native_perf_diagnostics.h"
#include "notifications.h"

namespace lc {
namespace transport {

void ApplySharedConfig(lc::SharedConfig& config,
                       const lc::SimpleJsonConfigReader& reader) {
    config.throwpotMode = lc::ClampInt(reader.GetInt("throwpotMode", 1), 0, 2);
    config.throwpotMaxThrows = lc::ClampInt(reader.GetInt("throwpotMaxThrows", 9), 1, 9);
    config.throwpotIntervalTicks = lc::ClampInt(reader.GetInt("throwpotIntervalTicks", 4), 4, 10);
    config.throwpotRequireLookDown = reader.GetBool("throwpotRequireLookDown", false);
    config.autoRodSkipOnEntity = reader.GetBool("autoRodSkipOnEntity");
    config.autoRodSwitchToWeapon = reader.GetBool("autoRodSwitchToWeapon");
    config.autoRodAdaptiveExtension = reader.GetBool("autoRodAdaptiveExtension");
    config.autoRodReleaseOnHitMiss = reader.GetBool("autoRodReleaseOnHitMiss");
    config.autoRodProjectileMode = lc::ClampInt(reader.GetInt("autoRodProjectileMode", 0), 0, 2);
    config.autoRodDelayVariation = lc::ClampInt(reader.GetInt("autoRodDelayVariation", 0), 0, 3);
    config.autoRodCastDelayTicks = lc::ClampInt(reader.GetInt("autoRodCastDelayTicks", 2), 2, 10);
    config.clutchEnabled = reader.GetBool("clutchEnabled");
    config.clutchMinDrop = lc::ClampInt(reader.GetInt("clutchMinDrop", 3), 2, 8);
    config.clutchAutoSelect = reader.GetBool("clutchAutoSelect", true);
    config.clutchRestoreLook = reader.GetBool("clutchRestoreLook", true);
    config.clutchDamageOnly = reader.GetBool("clutchDamageOnly");
    config.clutchVoidOnly = reader.GetBool("clutchVoidOnly");
    config.clutchLethalFall = reader.GetBool("clutchLethalFall");
    config.clutchRequireBackwards = reader.GetBool("clutchRequireBackwards");
    config.clutchAimSpeed = lc::ClampInt(reader.GetInt("clutchAimSpeed", 90), 5, 180);
    config.clutchSnapbackDelayTicks = lc::ClampInt(reader.GetInt("clutchSnapbackDelayTicks", 0), 0, 10);
    config.clutchSnapbackSpeed = lc::ClampInt(reader.GetInt("clutchSnapbackSpeed", 180), 5, 180);
    config.clutchSidewaysOnly = reader.GetBool("clutchSidewaysOnly");
    config.clutchMaxBlocks = lc::ClampInt(reader.GetInt("clutchMaxBlocks", 1), 1, 5);
    config.clutchBlockSelect = lc::ClampInt(reader.GetInt("clutchBlockSelect", 0), 0, 2);
    config.clutchBlockBlacklist = reader.GetString("clutchBlockBlacklist");
    if (config.clutchBlockBlacklist.size() > 512) {
        config.clutchBlockBlacklist.resize(512);
    }
    config.clutchRestoreSlot = reader.GetBool("clutchRestoreSlot", true);
    config.clutchSlotReturnDelayTicks = lc::ClampInt(reader.GetInt("clutchSlotReturnDelayTicks", 0), 0, 10);
    config.keybindClutch = lc::ClampInt(reader.GetInt("keybindClutch", 0), 0, 255);
    config.backtrackEnabled = reader.GetBool("backtrackEnabled");
    config.backtrackDelayMs = lc::ClampInt(reader.GetInt("backtrackDelayMs", 120), 10, 500);
    config.backtrackMinRange = lc::ClampFloat(reader.GetFloat("backtrackMinRange", 2.0f), 0.0f, 6.0f);
    config.backtrackMaxRange = lc::ClampFloat(reader.GetFloat("backtrackMaxRange", 4.5f),
        config.backtrackMinRange > 1.0f ? config.backtrackMinRange : 1.0f, 6.0f);
    config.backtrackCooldownMs = lc::ClampInt(reader.GetInt("backtrackCooldownMs", 250), 0, 2000);
    config.backtrackRetreatOnly = reader.GetBool("backtrackRetreatOnly", true);
    config.backtrackReleaseOnHit = reader.GetBool("backtrackReleaseOnHit", true);
    config.backtrackWeaponOnly = reader.GetBool("backtrackWeaponOnly");
    config.backtrackShowPosition = reader.GetBool("backtrackShowPosition", true);
    config.aimAssistPriority = lc::ClampInt(reader.GetInt("aimAssistPriority", 0), 0, 3);
    config.aimAssistArea = lc::ClampInt(reader.GetInt("aimAssistArea", 0), 0, 5);
    config.aimAssistIgnoreTeams = reader.GetBool("aimAssistIgnoreTeams");
    config.aimAssistIgnoreInvisible = reader.GetBool("aimAssistIgnoreInvisible");
    config.aimAssistVisibleOnly = reader.GetBool("aimAssistVisibleOnly");
    config.aimAssistIgnoreFriends = reader.GetBool("aimAssistIgnoreFriends");
    config.aimAssistFriends = reader.GetString("aimAssistFriends");
    config.chestEsp3d = reader.GetBool("chestEsp3d");
    config.blockEsp3d = reader.GetBool("blockEsp3d");
    config.playerEsp3d = reader.GetBool("playerEsp3d");
    config.bedPlates = reader.GetBool("bedPlatesEnabled");
    config.bedPlatesShowDistance = reader.GetBool("bedPlatesShowDistance", true);
    config.bedPlatesRange = lc::ClampInt(reader.GetInt("bedPlatesRange", config.bedPlatesRange), 1, 8);
    config.fireballWarning = reader.GetBool("fireballWarning");
    config.fireballWarningBox = reader.GetBool("fireballWarningBox", true);
    config.fireballWarning3d = reader.GetBool("fireballWarning3d");
    config.fireballWarningArrow = reader.GetBool("fireballWarningArrow", true);
    config.fireballWarningSound = reader.GetBool("fireballWarningSound", true);
    config.keybindFireballWarning = lc::ClampInt(reader.GetInt("keybindFireballWarning", config.keybindFireballWarning), 0, 255);
    config.fastPlace = reader.GetBool("fastPlace");
    config.keybindFastPlace = lc::ClampInt(reader.GetInt("keybindFastPlace", config.keybindFastPlace), 0, 255);
    config.noHurtCam = reader.GetBool("noHurtCam");
    config.keybindNoHurtCam = lc::ClampInt(reader.GetInt("keybindNoHurtCam", config.keybindNoHurtCam), 0, 255);
    config.sprint = reader.GetBool("sprint");
    config.keybindSprint = lc::ClampInt(reader.GetInt("keybindSprint", config.keybindSprint), 0, 255);
    config.tntTimer = reader.GetBool("tntTimer");
    config.hitParticles = reader.GetBool("hitParticles", false);
    config.jumpCircles = reader.GetBool("jumpCircles", false);
    config.closestPlayerPortrait = reader.GetBool("closestPlayerPortrait", true);
    config.tntTimerPulse = reader.GetBool("tntTimerPulse", true);
    config.closestPlayerMode = lc::ClampInt(reader.GetInt("closestPlayerMode", 0), 0, 2);
    config.hitParticleShape = lc::ClampInt(reader.GetInt("hitParticleShape", 0), 0, 2);
    config.hitParticleCount = lc::ClampInt(reader.GetInt("hitParticleCount", 14), 4, 32);
    config.jumpCircleRadius = lc::ClampInt(reader.GetInt("jumpCircleRadius", 2), 1, 4);
    config.trajectoryGlow = lc::ClampInt(reader.GetInt("trajectoryGlow", 65), 0, 100);
    config.keybindHitParticles = lc::ClampInt(reader.GetInt("keybindHitParticles", 0), 0, 255);
    config.keybindJumpCircles = lc::ClampInt(reader.GetInt("keybindJumpCircles", 0), 0, 255);
    config.keybindTntTimer = lc::ClampInt(reader.GetInt("keybindTntTimer", config.keybindTntTimer), 0, 255);
    config.wTap = reader.GetBool("wTap");
    config.wTapMode = lc::ClampInt(reader.GetInt("wTapMode", config.wTapMode), 0, 2);
    config.wTapChance = lc::ClampInt(reader.GetInt("wTapChance", config.wTapChance), 0, 100);
    config.wTapDelayTicks = lc::ClampInt(reader.GetInt("wTapDelayTicks", config.wTapDelayTicks), 0, 10);
    config.wTapHoldTicks = lc::ClampInt(reader.GetInt("wTapHoldTicks", config.wTapHoldTicks), 1, 10);
    config.wTapCooldownTicks = lc::ClampInt(reader.GetInt("wTapCooldownTicks", config.wTapCooldownTicks), 0, 40);
    config.wTapOnlyOnGround = reader.GetBool("wTapOnlyOnGround", config.wTapOnlyOnGround);
    config.wTapPlayersOnly = reader.GetBool("wTapPlayersOnly", config.wTapPlayersOnly);
    config.wTapRequireWeapon = reader.GetBool("wTapRequireWeapon", config.wTapRequireWeapon);
    config.keybindWTap = lc::ClampInt(reader.GetInt("keybindWTap", config.keybindWTap), 0, 255);
    config.jumpReset = reader.GetBool("jumpReset");
    config.jumpResetChance = lc::ClampInt(reader.GetInt("jumpResetChance", config.jumpResetChance), 0, 100);
    config.jumpResetRandomize = reader.GetBool("jumpResetRandomize", config.jumpResetRandomize);
    config.jumpResetDelayTicks = lc::ClampInt(reader.GetInt("jumpResetDelayTicks", config.jumpResetDelayTicks), 0, 10);
    config.jumpResetHoldMs = lc::ClampInt(reader.GetInt("jumpResetHoldMs", config.jumpResetHoldMs), 20, 500);
    config.jumpResetCooldownTicks = lc::ClampInt(reader.GetInt("jumpResetCooldownTicks", config.jumpResetCooldownTicks), 0, 40);
    config.jumpResetRequireForward = reader.GetBool("jumpResetRequireForward", config.jumpResetRequireForward);
    config.jumpResetRequireSprinting = reader.GetBool("jumpResetRequireSprinting", config.jumpResetRequireSprinting);
    config.jumpResetRequireTarget = reader.GetBool("jumpResetRequireTarget", config.jumpResetRequireTarget);
    config.jumpResetRequireWeapon = reader.GetBool("jumpResetRequireWeapon", config.jumpResetRequireWeapon);
    config.jumpResetRequireMouse = reader.GetBool("jumpResetRequireMouse", config.jumpResetRequireMouse);
    config.jumpResetRequireKnockback = reader.GetBool("jumpResetRequireKnockback", config.jumpResetRequireKnockback);
    config.keybindJumpReset = lc::ClampInt(reader.GetInt("keybindJumpReset", config.keybindJumpReset), 0, 255);
    config.hitSelect = reader.GetBool("hitSelect");
    config.keybindHitSelect = lc::ClampInt(reader.GetInt("keybindHitSelect", config.keybindHitSelect), 0, 255);
    config.trajectories = reader.GetBool("trajectories");
    config.keybindTrajectories = lc::ClampInt(reader.GetInt("keybindTrajectories", config.keybindTrajectories), 0, 255);
    config.murderMystery = reader.GetBool("murderMystery");
    config.keybindMurderMystery = lc::ClampInt(reader.GetInt("keybindMurderMystery", config.keybindMurderMystery), 0, 255);
    config.breakProgress = reader.GetBool("breakProgress");
    config.keybindBreakProgress = lc::ClampInt(reader.GetInt("keybindBreakProgress", config.keybindBreakProgress), 0, 255);
    config.radar = reader.GetBool("radar");
    config.keybindRadar = lc::ClampInt(reader.GetInt("keybindRadar", config.keybindRadar), 0, 255);
    config.playerEsp = reader.GetBool("playerEsp");
    config.keybindPlayerEsp = lc::ClampInt(reader.GetInt("keybindPlayerEsp", config.keybindPlayerEsp), 0, 255);
    config.pointers = reader.GetBool("pointers");
    config.keybindPointers = lc::ClampInt(reader.GetInt("keybindPointers", config.keybindPointers), 0, 255);
    config.fullbright = reader.GetBool("fullbright");
    config.keybindFullbright = lc::ClampInt(reader.GetInt("keybindFullbright", config.keybindFullbright), 0, 255);
    config.noJumpDelay = reader.GetBool("noJumpDelay");
    config.keybindNoJumpDelay = lc::ClampInt(reader.GetInt("keybindNoJumpDelay", config.keybindNoJumpDelay), 0, 255);
    config.freecam = reader.GetBool("freecam");
    config.freecamSpeed = lc::ClampFloat(reader.GetFloat("freecamSpeed", config.freecamSpeed), 0.2f, 5.0f);
    config.freecamStaySneaking = reader.GetBool("freecamStaySneaking", config.freecamStaySneaking);
    config.freecamDisableOnDamage = reader.GetBool("freecamDisableOnDamage", config.freecamDisableOnDamage);
    config.freecamAllowInteract = reader.GetBool("freecamAllowInteract", config.freecamAllowInteract);
    config.freecamShowBody = reader.GetBool("freecamShowBody", config.freecamShowBody);
    config.keybindFreecam = lc::ClampInt(reader.GetInt("keybindFreecam", config.keybindFreecam), 0, 255);
    config.baseFinder = reader.GetBool("baseFinder");
    config.baseFinderRange = lc::ClampInt(reader.GetInt("baseFinderRange", config.baseFinderRange), 2, 16);
    config.baseFinderMinScore = lc::ClampInt(reader.GetInt("baseFinderMinScore", config.baseFinderMinScore), 2, 100);
    config.baseFinderMinSpawnDist = lc::ClampInt(reader.GetInt("baseFinderMinSpawnDist", config.baseFinderMinSpawnDist), 0, 20000);
    config.baseFinderIgnoreNatural = reader.GetBool("baseFinderIgnoreNatural", config.baseFinderIgnoreNatural);
    config.baseFinderColumns = reader.GetBool("baseFinderColumns", config.baseFinderColumns);
    config.baseFinderTracers = reader.GetBool("baseFinderTracers", config.baseFinderTracers);
    config.baseFinderHud = reader.GetBool("baseFinderHud", config.baseFinderHud);
    config.baseFinderNotify = reader.GetBool("baseFinderNotify", config.baseFinderNotify);
    config.baseFinderSaveLog = reader.GetBool("baseFinderSaveLog", config.baseFinderSaveLog);
    config.baseFinderEntities = reader.GetBool("baseFinderEntities", config.baseFinderEntities);
    config.baseFinderTunnels = reader.GetBool("baseFinderTunnels", config.baseFinderTunnels);
    config.baseFinderPersist = reader.GetBool("baseFinderPersist", config.baseFinderPersist);
    config.baseFinderSectionClues = reader.GetBool("baseFinderSectionClues", config.baseFinderSectionClues);
    config.baseFinderLightScan = reader.GetBool("baseFinderLightScan", config.baseFinderLightScan);
    config.baseFinderGrowthClues = reader.GetBool("baseFinderGrowthClues", config.baseFinderGrowthClues);
    config.baseFinderInspectCard = reader.GetBool("baseFinderInspectCard", config.baseFinderInspectCard);
    config.baseFinderAutoRtp = reader.GetBool("baseFinderAutoRtp", config.baseFinderAutoRtp);
    config.baseFinderRtpDelaySec = lc::ClampInt(reader.GetInt("baseFinderRtpDelaySec", config.baseFinderRtpDelaySec), 10, 120);
    config.keybindBaseFinder = lc::ClampInt(reader.GetInt("keybindBaseFinder", config.keybindBaseFinder), 0, 255);
    config.mascots = reader.GetBool("mascots");
    config.mascotAoko = reader.GetBool("mascotAoko", config.mascotAoko);
    config.mascotAlice = reader.GetBool("mascotAlice", config.mascotAlice);
    config.mascotSize = lc::ClampInt(reader.GetInt("mascotSize", config.mascotSize), 1, 5);
    config.keybindMascots = lc::ClampInt(reader.GetInt("keybindMascots", config.keybindMascots), 0, 255);
    config.notificationsEnabled = reader.GetBool("notificationsEnabled", config.notificationsEnabled);
    const std::string notifyLevelRaw = reader.GetString("notificationsLevel");
    if (!notifyLevelRaw.empty()) {
        config.notificationsLevel = static_cast<int>(
            lc::ParseNotifyLevel(notifyLevelRaw, lc::ClampNotifyLevel(config.notificationsLevel)));
    }
}

void ApplyKillAuraConfig(lc::SharedConfig& config,
                         const lc::SimpleJsonConfigReader& reader) {
    config.killAura = reader.GetBool("killAura");
    config.killAuraRecordCps = reader.GetString("killAuraCpsMode") == "record";
    config.killAuraMode = reader.GetString("killAuraMode") == "single"
        ? killaura::TARGET_SINGLE : killaura::TARGET_SWITCH;
    {
        std::string value = reader.GetString("killAuraSort");
        config.killAuraSort = value == "distance" ? killaura::SORT_DISTANCE
            : value == "hurttime" ? killaura::SORT_HURT_TIME
            : value == "fov" ? killaura::SORT_FOV
            : killaura::SORT_HEALTH;
    }
    {
        static const char* modes[] = {"none","vanilla","spoof","hypixel","blink","interact","swap","legit","fake","morden"};
        std::string value = reader.GetString("killAuraAutoBlock");
        config.killAuraAutoBlock = killaura::BLOCK_HYPIXEL;
        for (int i = 0; i < 10; ++i) if (value == modes[i]) { config.killAuraAutoBlock = i; break; }
    }
    config.killAuraAttackTick = lc::ClampInt(reader.GetInt("killAuraAttackTick", 0), 0, 5);
    config.killAuraAutoBlockRequirePress = reader.GetBool("killAuraAutoBlockRequirePress");
    config.killAuraAutoBlockCps = lc::ClampFloat(reader.GetFloat("killAuraAutoBlockCps", 8), 1, 10);
    config.killAuraAutoBlockRange = lc::ClampFloat(reader.GetFloat("killAuraAutoBlockRange", 6), 3, 8);
    config.killAuraSwingRange = lc::ClampFloat(reader.GetFloat("killAuraSwingRange", 3.5f), 3, 6);
    config.killAuraAttackRange = lc::ClampFloat(reader.GetFloat("killAuraAttackRange", 3), 3, 6);
    config.killAuraFov = lc::ClampInt(reader.GetInt("killAuraFov", 360), 30, 360);
    config.killAuraMinCps = lc::ClampInt(reader.GetInt("killAuraMinCps", 14), 1, 20);
    config.killAuraMaxCps = lc::ClampInt(reader.GetInt("killAuraMaxCps", 14), 1, 20);
    if (config.killAuraMinCps > config.killAuraMaxCps) config.killAuraMinCps = config.killAuraMaxCps;
    config.killAuraSwitchDelayMs = lc::ClampInt(reader.GetInt("killAuraSwitchDelay", 150), 0, 1000);
    {
        std::string value = reader.GetString("killAuraRotations");
        config.killAuraRotMode = value == "none" ? killaura::ROT_NONE
            : value == "legit" ? killaura::ROT_LEGIT
            : value == "lockview" ? killaura::ROT_LOCK_VIEW
            : value == "liquidbounce" ? killaura::ROT_LIQUID_BOUNCE
            : value == "hypixel" ? killaura::ROT_HYPIXEL
            : value == "grok" ? killaura::ROT_GROK
            : killaura::ROT_SILENT;
    }
    config.killAuraDeadZone = lc::ClampFloat(reader.GetFloat("killAuraDeadZone", .5f), 0, 2);
    config.killAuraMaxTurnSpeed = lc::ClampFloat(reader.GetFloat("killAuraMaxTurnSpeed", 25), 5, 180);
    config.killAuraMinTurnSpeed = lc::ClampFloat(reader.GetFloat("killAuraMinTurnSpeed", 5), 1, 90);
    config.killAuraAcceleration = lc::ClampFloat(reader.GetFloat("killAuraAcceleration", 2.5f), .1f, 10);
    config.killAuraDeceleration = lc::ClampFloat(reader.GetFloat("killAuraDeceleration", 1.5f), .1f, 10);
    config.killAuraUseOvershoot = reader.GetBool("killAuraUseOvershoot", true);
    config.killAuraOvershootStrength = lc::ClampFloat(reader.GetFloat("killAuraOvershootStrength", 5), 0, 20);
    config.killAuraOvershootRecovery = lc::ClampFloat(reader.GetFloat("killAuraOvershootRecovery", .2f), .01f, 1);
    config.killAuraNoiseStrength = lc::ClampFloat(reader.GetFloat("killAuraNoiseStrength", .2f), 0, 2);
    config.killAuraVisualizeAim = reader.GetBool("killAuraVisualizeAim", true);
    config.killAuraSmoothBack = reader.GetBool("killAuraSmoothBack", true);
    {
        std::string value = reader.GetString("killAuraMoveFix");
        config.killAuraMoveFix = value == "none" ? killaura::MOVE_FIX_NONE
            : value == "strict" ? killaura::MOVE_FIX_STRICT
            : killaura::MOVE_FIX_SILENT;
    }
    config.killAuraSmoothing = lc::ClampInt(reader.GetInt("killAuraSmoothing", 0), 0, 100);
    config.killAuraRavenSmoothing = lc::ClampInt(reader.GetInt("killAuraRavenSmoothing", 0), 0, 10);
    config.killAuraRavenPredictTicks = lc::ClampInt(reader.GetInt("killAuraRavenPredictTicks", 0), 0, 5);
    config.killAuraRavenYawRandom = lc::ClampInt(reader.GetInt("killAuraRavenYawRandom", 0), 0, 5);
    config.killAuraGrokMaxSkew = lc::ClampFloat(reader.GetFloat("killAuraGrokMaxSkew", 12.0f), 6.0f, 25.0f);
    config.killAuraAngleStep = lc::ClampInt(reader.GetInt("killAuraAngleStep", 90), 30, 180);
    config.killAuraThroughWalls = reader.GetBool("killAuraThroughWalls", true);
    config.killAuraRequirePress = reader.GetBool("killAuraRequirePress");
    config.killAuraAllowMining = reader.GetBool("killAuraAllowMining", true);
    config.killAuraWeaponsOnly = reader.GetBool("killAuraWeaponsOnly", true);
    config.killAuraAllowTools = reader.GetBool("killAuraAllowTools");
    config.killAuraInventoryCheck = reader.GetBool("killAuraInventoryCheck", true);
    config.killAuraBotCheck = reader.GetBool("killAuraBotCheck", true);
    config.killAuraPlayers = reader.GetBool("killAuraPlayers", true);
    config.killAuraBosses = reader.GetBool("killAuraBosses");
    config.killAuraMobs = reader.GetBool("killAuraMobs");
    config.killAuraAnimals = reader.GetBool("killAuraAnimals");
    config.killAuraGolems = reader.GetBool("killAuraGolems");
    config.killAuraSilverfish = reader.GetBool("killAuraSilverfish");
    config.killAuraTeams = reader.GetBool("killAuraTeams", true);
    config.killAuraShowTarget = reader.GetString("killAuraShowTarget") == "default";
    config.killAuraDebugHealth = reader.GetString("killAuraDebug") == "health";
    config.killAuraRandomize = reader.GetBool("killAuraRandomize", true);
    config.killAuraRandomizeRange = lc::ClampFloat(reader.GetFloat("killAuraRandomizeRange", .4f), 0, 1);
    config.killAuraYRandomize = lc::ClampFloat(reader.GetFloat("killAuraYRandomize", .3f), 0, 1);
    config.killAuraLbHorizontalSpeed = lc::ClampFloat(reader.GetFloat("killAuraLbHorizontalSpeed", 180), 1, 180);
    config.killAuraLbVerticalSpeed = lc::ClampFloat(reader.GetFloat("killAuraLbVerticalSpeed", 180), 1, 180);
    config.killAuraLbSmooth = lc::ClampFloat(reader.GetFloat("killAuraLbSmooth", .5f), .1f, 1);
    config.killAuraLbPredict = reader.GetBool("killAuraLbPredict", true);
    config.killAuraLbPredictSize = lc::ClampFloat(reader.GetFloat("killAuraLbPredictSize", 1), 0, 3);
    config.killAuraLbRandomize = reader.GetBool("killAuraLbRandomize", true);
    config.killAuraLbRandomRange = lc::ClampFloat(reader.GetFloat("killAuraLbRandomRange", .5f), 0, 1);
    config.killAuraLbHorizontalSearch = lc::ClampFloat(reader.GetFloat("killAuraLbHorizontalSearch", .5f), 0, 1);
    config.killAuraLbBodyMin = lc::ClampFloat(reader.GetFloat("killAuraLbBodyMin", .1f), 0, 1);
    config.killAuraLbBodyMax = lc::ClampFloat(reader.GetFloat("killAuraLbBodyMax", .9f), 0, 1);
}

void ApplyPerfDiagnosticsConfig(const lc::SimpleJsonConfigReader& reader) {
    const std::string perfDiagnostics = reader.GetString("perfDiagnostics");
    if (!perfDiagnostics.empty())
        lc::SetNativePerfDiagnosticsEnabled(reader.GetBool("perfDiagnostics"));
}

void ReconcileHudLayoutConfig(const std::string& line, bool hudEditorEnabled,
                              lc::HudEditorState& editor, lc::HudLayout& layout) {
    if (hudEditorEnabled) {
        editor.directDragActive = false;
    } else if (!editor.directDragActive) {
        editor.grabbedId.clear();
        editor.mode = lc::HudEditorState::Mode::None;
    }
    editor.active = hudEditorEnabled;
    // Parse hudLayout (under same config mutex since the caller already holds it).
    // Don't stomp an element the user is actively dragging, or a finished drag that
    // has not yet been flushed back to the host.
    if (editor.layoutDirty) return;
    lc::HudLayout incoming = lc::ParseHudLayout(line);
    if (editor.layoutEchoPending) {
        if (lc::HudLayoutsNearlyEqual(incoming, layout)) {
            editor.layoutEchoPending = false;
        } else if (lc::HudSteadyNowMs() < editor.layoutEchoDeadlineMs) {
            return;
        } else {
            editor.layoutEchoPending = false;
        }
    }
    if (!editor.grabbedId.empty()) {
        auto it = layout.elements.find(editor.grabbedId);
        if (it != layout.elements.end())
            incoming.elements[editor.grabbedId] = it->second;
    }
    layout = incoming;
}

} // namespace transport
} // namespace lc
