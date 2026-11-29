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
    int nametagRange = 4; // chunks, clamp 1..8
    bool chestEsp = false;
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
    bool blockEspTracers = false;
    bool blockEspHud = true;
    int blockEspMaxCount = 64;
    int blockEspRange = 4;
    bool bedPlates = false;
    bool bedPlatesShowDistance = true;
    int bedPlatesRange = 4; // chunks, clamp 1..8
    bool fireballWarning = false;
    bool fireballWarningBox = true;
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
    bool wTap = false;
    int keybindWTap = 0;
    bool jumpReset = false;
    int jumpResetChance = 80;
    int keybindJumpReset = 0;
    bool hitSelect = false;
    int keybindHitSelect = 0;
    bool trajectories = false;
    int keybindTrajectories = 0;
    bool murderMystery = false;
    int keybindMurderMystery = 0;
    bool breakProgress = false;
    int keybindBreakProgress = 0;
    std::string gtbHint;
    int gtbCount = 0;
    std::string gtbPreview;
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
    bool throwpotEnabled = false;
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
    bool showModuleList = true;
    int moduleListStyle = 0;
    bool showLogo = true;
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

}  // namespace lc
