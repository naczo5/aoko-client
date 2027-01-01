#pragma once
// bridge_config.h
// The module settings block shared by bridge.cpp (1.8.9) and bridge_261.cpp
// (1.21 / 26.x): every field both bridges declare with the same name, type
// and default. Field order and declaration text follow bridge.cpp's Config;
// each bridge's own Config inherits this and adds its extension fields.
//
// Deliberately left per-bridge:
//  - jitter and reachMax: declared by both, but the defaults differ
//    (1.8.9: true / 3.0f; 26.1: false / 6.0f).
//  - closestPlayerInfo vs closestPlayer, nametagShowHealth vs nametagHealth,
//    nametagShowArmor vs nametagArmor: the same wire keys under two
//    spellings, so both spellings stay with their own bridge's access sites.

#include "auto_rod_core.h"
#include "kill_aura_core.h"

#include <string>

namespace lc {

// Shared module settings; see ParseConfig in each bridge for the wire keys.
struct SharedConfig {
    bool rightClick = false;
    bool rightBlockOnly = false;
    bool breakBlocks = false;
    bool clickInChests = false;
    bool aimAssist = false;
    int aimAssistPriority = 0;
    int aimAssistArea = 0;
    bool aimAssistIgnoreTeams = false;
    bool aimAssistIgnoreInvisible = false;
    bool aimAssistVisibleOnly = false;
    bool aimAssistIgnoreFriends = false;
    std::string aimAssistFriends;
    bool triggerbot = false;
    bool speedBridge = false;
    bool speedBridgeBlockOnly = true;
    int speedBridgeDelayMs = 85;
    bool speedBridgeHoldingShiftOnly = true;
    bool speedBridgeLookingDownOnly = true;
    bool gtbHelper = false;
    bool nametags = false;
    bool nickHiderEnabled = false;
    std::string nickHiderAlias;
    bool fightStatus = false;
    bool nametagShowHeldItem = true;
    bool nametagHideVanilla = false;
    int nametagOpacity = 100; // percent, 0..100
    int nametagRange = 4; // chunks, clamp 1..8
    bool chestEsp = false;
    bool chestEsp3d = false;
    int chestEspRange = 4; // chunks, clamp 1..8
    bool chestStealer = false;
    int chestStealerDelayMs = 120;
    bool chestStealerMenuCheck = true;
    bool chestStealerTitleCheck = true;
    bool chestStealerCustomItemsCheck = true;
    bool chestStealerPhysicalCheck = true;
    bool refill = false;
    int refillDelayMs = 120;
    bool blockEsp = false;
    bool blockEspBoxes = true;
    bool blockEsp3d = false;
    bool blockEspTracers = false;
    bool blockEspHud = true;
    int blockEspMaxCount = 64;
    int blockEspRange = 4;
    bool bedPlates = false;
    bool bedPlatesShowDistance = true;
    int bedPlatesRange = 4; // chunks, clamp 1..8
    bool fireballWarning = false;
    bool fireballWarningBox = true;
    bool fireballWarning3d = false;
    bool fireballWarningArrow = true;
    bool fireballWarningSound = true;
    int keybindFireballWarning = 0;
    bool fastPlace = false;
    int keybindFastPlace = 0;
    bool noHurtCam = false;
    int keybindNoHurtCam = 0;
    bool sprint = false;
    int keybindSprint = 0;
    bool tntTimer = false;
    int keybindTntTimer = 0;
    bool hitParticles = false;
    bool jumpCircles = false;
    int closestPlayerMode = 0;
    int hitParticleShape = 0;
    int hitParticleCount = 14;
    int jumpCircleRadius = 2;
    int trajectoryGlow = 65;
    bool closestPlayerPortrait = true;
    bool tntTimerPulse = true;
    int keybindHitParticles = 0;
    int keybindJumpCircles = 0;
    bool wTap = false;
    int wTapMode = 0; // 0 = W-Tap, 1 = S-Tap, 2 = Sneak Tap
    int wTapChance = 100;
    int wTapDelayTicks = 0;
    int wTapHoldTicks = 2;
    int wTapCooldownTicks = 0;
    bool wTapOnlyOnGround = false;
    bool wTapPlayersOnly = true;
    bool wTapRequireWeapon = false;
    int keybindWTap = 0;
    bool jumpReset = false;
    int jumpResetChance = 80;
    bool jumpResetRandomize = true;
    int jumpResetDelayTicks = 0;
    int jumpResetHoldMs = 70;
    int jumpResetCooldownTicks = 0;
    bool jumpResetRequireForward = true;
    bool jumpResetRequireSprinting = false;
    bool jumpResetRequireTarget = false;
    bool jumpResetRequireWeapon = false;
    bool jumpResetRequireMouse = false;
    bool jumpResetRequireKnockback = true;
    int keybindJumpReset = 0;
    bool hitSelect = false;
    int keybindHitSelect = 0;
    bool trajectories = false;
    int keybindTrajectories = 0;
    bool murderMystery = false;
    int keybindMurderMystery = 0;
    bool breakProgress = false;
    int keybindBreakProgress = 0;
    bool radar = false;
    int keybindRadar = 0;
    bool playerEsp = false;
    bool playerEsp3d = false;
    int keybindPlayerEsp = 0;
    bool pointers = false;
    int keybindPointers = 0;
    bool fullbright = false;
    int keybindFullbright = 0;
    bool noJumpDelay = false;
    int keybindNoJumpDelay = 0;
    bool freecam = false;
    float freecamSpeed = 1.0f;
    bool freecamStaySneaking = true;
    bool freecamDisableOnDamage = true;
    bool freecamAllowInteract = false;
    bool freecamShowBody = true;
    int keybindFreecam = 0;
    bool baseFinder = false;
    int baseFinderRange = 8; // chunks, clamp 2..16
    int baseFinderMinScore = 6; // clamp 2..100
    int baseFinderMinSpawnDist = 0; // blocks, clamp 0..20000
    bool baseFinderIgnoreNatural = true;
    bool baseFinderColumns = true;
    bool baseFinderTracers = true;
    bool baseFinderHud = true;
    bool baseFinderNotify = true;
    bool baseFinderSaveLog = false;
    bool baseFinderEntities = true;
    bool baseFinderTunnels = false;
    bool baseFinderPersist = true;
    bool baseFinderSectionClues = true;
    bool baseFinderLightScan = true;
    bool baseFinderGrowthClues = false;
    bool baseFinderInspectCard = true;
    bool baseFinderAutoRtp = false;
    int baseFinderRtpDelaySec = 20; // seconds, clamp 10..120
    int keybindBaseFinder = 0;
    bool mascots = false;
    bool mascotAoko = true;
    bool mascotAlice = true;
    int mascotSize = 2; // px per art pixel, clamp 1..5
    int keybindMascots = 0;
    std::string gtbHint;
    int gtbCount = 0;
    std::string gtbPreview;
    bool backtrackEnabled = false;
    int backtrackDelayMs = 120;
    float backtrackMinRange = 2.0f;
    float backtrackMaxRange = 4.5f;
    int backtrackCooldownMs = 250;
    bool backtrackRetreatOnly = true;
    bool backtrackReleaseOnHit = true;
    bool backtrackWeaponOnly = false;
    bool backtrackShowPosition = true;
    bool reachEnabled = false;
    float reachMin = 3.0f;
    int reachChance = 100;
    int reachChanceMode = 0; // 0 = Normal, 1 = Advanced
    bool reachOnlyWhileSprinting = false;
    bool reachDisableInWater = false;
    bool reachVerticalCheck = false;
    bool velocityEnabled = false;
    int velocityHorizontal = 100;
    int velocityVertical = 100;
    int velocityChance = 100;
    bool antiDebuffEnabled = false;
    bool hitDelayFixEnabled = false;
    bool autoRodEnabled = false;
    int autoRodSlotMode = 0;
    bool autoRodVerifyForcedSlot = true;
    int autoRodExtensionTicks = autorod::kUseToRestoreTicks;
    bool autoRodHoldToExtend = false;
    bool autoRodSkipOnEntity = false;
    bool autoRodSwitchToWeapon = false;
    bool autoRodAdaptiveExtension = false;
    bool autoRodReleaseOnHitMiss = false;
    int autoRodProjectileMode = 0;
    int autoRodDelayVariation = 0;
    int autoRodCastDelayTicks = 2;
    bool throwpotEnabled = false;
    int throwpotMode = 1;
    int throwpotMaxThrows = 9;
    int throwpotIntervalTicks = 4;
    bool throwpotRequireLookDown = false;
    bool autoHealEnabled = false;
    int autoHealHealth = 17;
    int autoHealDelayMs = 500;
    bool autoToolEnabled = false;
    bool autoToolSwapWeapon = true;
    bool autoToolInstantSwap = true;
    int  autoToolSwapToDelay = 50;
    bool autoToolSwapBack = false;
    int  autoToolSwapBackDelay = 350;
    bool autoToolRequireMouseDown = true;
    bool autoToolOnlySneaking = false;
    bool autoToolBedwarsMode = true;
    bool blockInEnabled = false;
    int blockInDelayMs = 200;
    int keybindBlockIn = 0;
    bool clutchEnabled = false;
    int clutchMinDrop = 3;
    bool clutchAutoSelect = true;
    bool clutchRestoreLook = true;
    bool clutchDamageOnly = false;
    bool clutchVoidOnly = false;
    bool clutchLethalFall = false;
    bool clutchRequireBackwards = false;
    int clutchAimSpeed = 90;
    int clutchSnapbackDelayTicks = 0;
    int clutchSnapbackSpeed = 180;
    bool clutchSidewaysOnly = false;
    int clutchMaxBlocks = 1;
    int clutchBlockSelect = 0;
    std::string clutchBlockBlacklist;
    bool clutchRestoreSlot = true;
    int clutchSlotReturnDelayTicks = 0;
    int keybindClutch = 0;
    bool showModuleList = true;
    int moduleListStyle = 0;
    bool moduleListEffects = false;
    bool showLogo = true;
    bool notificationsEnabled = true;
    int notificationsLevel = 1; // 0=critical, 1=important/warning, 2=info, 3=debug
    std::string guiTheme = "Default";
    float minCPS = 10, maxCPS = 14;
    float rightMinCPS = 10, rightMaxCPS = 14;
    bool armed = false; // "Self Destruct" / Enable toggle
    bool clicking = false; // Internal state
    int keybindFightStatus = 0;
    int keybindAutoRod = 0;
    int keybindAutoTool = 0;
    int keybindThrowpot = 0;
    bool pixelPartyAssist = false;
    int pixelPartyScanRadius = 28;
    bool pixelPartyAutoLook = false;
    bool pixelPartyAutoWalk = false;
    bool hudEditor = false;
    // KillAura mirrors OpenMyau-Plus fc7c95d. Runtime adapters consume this
    // version-neutral configuration; no unsupported mode is silently remapped.
    bool  killAura = false;
    bool  killAuraRecordCps = false;
    int   killAuraMode = killaura::TARGET_SWITCH;
    int   killAuraSort = killaura::SORT_HEALTH;
    int   killAuraAutoBlock = killaura::BLOCK_HYPIXEL;
    int   killAuraAttackTick = 0;
    bool  killAuraAutoBlockRequirePress = false;
    float killAuraAutoBlockCps = 8.0f;
    float killAuraAutoBlockRange = 6.0f;
    float killAuraSwingRange = 3.5f;
    float killAuraAttackRange = 3.0f;
    int   killAuraFov = 360;
    int   killAuraMinCps = 14;
    int   killAuraMaxCps = 14;
    int   killAuraSwitchDelayMs = 150;
    int   killAuraRotMode = killaura::ROT_SILENT;
    float killAuraDeadZone = 0.5f;
    float killAuraMaxTurnSpeed = 25.0f;
    float killAuraMinTurnSpeed = 5.0f;
    float killAuraAcceleration = 2.5f;
    float killAuraDeceleration = 1.5f;
    bool  killAuraUseOvershoot = true;
    float killAuraOvershootStrength = 5.0f;
    float killAuraOvershootRecovery = 0.2f;
    float killAuraNoiseStrength = 0.2f;
    bool  killAuraVisualizeAim = true;
    bool  killAuraSmoothBack = true;
    int   killAuraMoveFix = killaura::MOVE_FIX_SILENT;
    int   killAuraSmoothing = 0;
    int   killAuraRavenSmoothing = 0;
    int   killAuraRavenPredictTicks = 0;
    int   killAuraRavenYawRandom = 0;
    float killAuraGrokMaxSkew = 12.0f;
    int   killAuraAngleStep = 90;
    bool  killAuraThroughWalls = true;
    bool  killAuraRequirePress = false;
    bool  killAuraAllowMining = true;
    bool  killAuraWeaponsOnly = true;
    bool  killAuraAllowTools = false;
    bool  killAuraInventoryCheck = true;
    bool  killAuraBotCheck = true;
    bool  killAuraPlayers = true;
    bool  killAuraBosses = false;
    bool  killAuraMobs = false;
    bool  killAuraAnimals = false;
    bool  killAuraGolems = false;
    bool  killAuraSilverfish = false;
    bool  killAuraTeams = true;
    bool  killAuraShowTarget = false;
    bool  killAuraDebugHealth = false;
    bool  killAuraRandomize = true;
    float killAuraRandomizeRange = 0.4f;
    float killAuraYRandomize = 0.3f;
    float killAuraLbHorizontalSpeed = 180.0f;
    float killAuraLbVerticalSpeed = 180.0f;
    float killAuraLbSmooth = 0.5f;
    bool  killAuraLbPredict = true;
    float killAuraLbPredictSize = 1.0f;
    bool  killAuraLbRandomize = true;
    float killAuraLbRandomRange = 0.5f;
    float killAuraLbHorizontalSearch = 0.5f;
    float killAuraLbBodyMin = 0.1f;
    float killAuraLbBodyMax = 0.9f;
};

// Shared predicate for overlay modules backed by the existing player snapshot.
inline bool NeedsPlayerOverlays(const SharedConfig& cfg) {
    return cfg.radar || cfg.playerEsp || cfg.pointers;
}

}  // namespace lc
