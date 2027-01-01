#include <winsock2.h>
#include <windows.h>
#include <jni.h>
#include <jvmti.h>
#include <GL/gl.h>
#include <ws2tcpip.h>
#include <string>
#include <vector>
#include <algorithm>
#include <fstream>
#include <sstream>
#include <cstring>
#include <cstdio>
#include <cmath>
#include <cctype>
#include <atomic>
#include <unordered_map>
#include <unordered_set>
#include <deque>
#include "gl_loader.h"
#include "render_backend.h"
#include "win_sync.h"
#include "MinHook.h"
#include "imgui.h"
#include "imgui_impl_win32.h"
#include "imgui_impl_opengl3.h"
#include "json_config_reader.h"
#include "bounded_newline_buffer.h"
#include "auto_rod_core.h"
#include "throwpot_core.h"
#include "auto_tool_core.h"
#include "jump_reset_core.h"
#include "sprint_wtap_core.h"
#include "exclusive_resource_arbiter.h"
#include "bridge_capabilities.h"
#include "bridge_transport.h"
#include "transport/account_dispatch.h"
#include "transport/action_ack.h"
#include "transport/config_parse.h"
#include "transport/connection.h"
#include "transport/socket_server.h"
#include "transport/state_json.h"
#ifdef __linux__
#include "linux_compat/frame.h"
#endif
#include "nick_hider.h"
#include "nick_hider_jvmti.h"
#include "anti_debuff_jvmti.h"
#include "freecam_jvmti.h"
#include "render_frame_jvmti.h"
#include "render_frame_snapshot.h"
#include "hud_layout.h"
#include "overlay_ui.h"
#include "display_health.h"
#include "block_esp_common.h"
#include "modules/base_finder_module.h"
#include "chest_esp_common.h"
#include "chunk_scan_common.h"
#include "bedplates_common.h"
#include "bedplates_icons.h"
#include "beta_modules_core.h"
#include "combat_target.h"
#include "module_status.h"
#include "fight_status_core.h"
#include "fireball_warning_common.h"
#include "aim_assist_projection.h"
#include "screen_projection.h"
#include "silent_aura_aim.h"
#include "kill_aura_core.h"
#include "kill_aura_gate_state.h"
#include "bridge_config.h"
#include "kill_aura_premotion.h"
#include "native_perf_diagnostics.h"
#include "bridge_log.h"
#include "telemetry_schedule.h"
#include "jni_core/scoped_env.h"
#include "jni_core/local_frame.h"
#include "jni_core/matrix_reader.h"
#include "jni_core/helper_bridge.h"
#include "jni_core/account_command_router.h"
#include "jni_core/class_hints.h"
#include "jni_core/text.h"
#include "jni_core/lookup.h"
#include "aim_assist_filters.h"
#include "jni_core/calamus_189.h"
#include "reach_core.h"
#include "reach_bytecode_injector.h"
#include "game/bridge_context.h"
#include "game/mc_189.h"
#include "modules/fast_place.h"
#include "modules/hit_delay_fix.h"
#include "modules/module_host.h"
#include "modules/jump_reset.h"
#include "modules/speed_bridge.h"
#include "modules/sprint_wtap.h"
#include "modules/velocity.h"
#include "modules/anti_debuff.h"
#include "modules/backtrack.h"
#include "modules/reach.h"
#include "modules/auto_tool.h"
#include "modules/auto_rod.h"
#include "modules/throw_pot.h"
#include "modules/trigger_conflict.h"
#include "modules/block_in.h"
#include "modules/clutch.h"
#include "modules/kill_aura.h"
#include "modules/overlays/overlay_theme.h"
#include "modules/overlays/overlay_font.h"
#include "modules/overlays/overlay_projection.h"
#include "modules/overlays/overlay_hud.h"
#include "modules/overlays/overlay_mascots.h"
#include "modules/overlays/overlay_cards.h"
#include "modules/overlays/visual_observer.h"
#include "modules/overlays/overlay_effects.h"
#include "modules/overlays/overlay_esp.h"

using aoko::ui::OverlayTheme;
using aoko::ui::ResolveOverlayTheme;
using aoko::ui::BuildOverlayUiTheme;

// Forward declare ImGui Win32 WndProc handler (declaration is in #if 0 block in header)
extern LRESULT ImGui_ImplWin32_WndProcHandler(HWND hWnd, UINT msg, WPARAM wParam, LPARAM lParam);

// Custom extension in our vendored imgui_impl_opengl3.cpp.
void ImGui_ImplOpenGL3_SetSkipGLDeletes(bool skip);

// ===================== GLOBALS =====================
JavaVM* g_jvm = nullptr;
static volatile LONG g_running = 1;
static lc::ExclusiveResourceArbiter g_exclusiveArbiter;
static lc::game::BridgeContext g_bridgeContext;
static lc::game::SpeedBridgeModule g_speedBridgeModule;
static lc::game::SprintWTapModule g_sprintWTapModule;
static lc::game::JumpResetModule g_jumpResetModule;
static lc::game::FastPlaceModule g_fastPlaceModule;
static lc::game::HitDelayFixModule g_hitDelayFixModule;
static lc::game::SharedModuleHost g_sharedModules;
static lc::game::VelocityModule g_velocityModule;
static lc::game::AntiDebuffModule g_antiDebuffModule;
static lc::game::BacktrackModule g_backtrack;
static lc::game::ReachModule g_reachModule;
static lc::game::AutoToolModule g_autoToolModule;
static lc::game::AutoRodModule g_autoRodModule(lc::game::AutoRodModule::kLegacyTransactionTimeoutMs);
static lc::game::ThrowPotModule g_throwPotModule(
    lc::game::ThrowPotModule::kLegacyTransactionTimeoutMs);
static lc::game::AutoHealModule g_autoHealModule(
    lc::game::AutoHealModule::kLegacyTransactionTimeoutMs);
static lc::game::BlockInModule g_blockInModule;
static lc::game::ClutchModule g_clutchModule;

// A queued ThrowPot press is not an active hotbar transaction; old legacy
// conflict checks only gated on HasPendingThrowPotLegacyTransaction().
static bool IsThrowPotLegacyTransactionActive() {
    return g_throwPotModule.busy() && !g_throwPotModule.requestPending();
}
static bool IsBridgeRunning() {
    return InterlockedCompareExchange(&g_running, 0, 0) != 0;
}
// Per-subsystem JNI locks (finer-grained than the old single JNI lock).
// Overlay scan / camera poll hold g_renderJniMutex; LegoBridge thread holds
// g_stateJniMutex.  Reach state is shared by the LegoBridge thread and WndProc,
// so both reach paths serialize on g_stateJniMutex. The render thread is
// draw-only and does not take either JNI mutex.
static Mutex g_renderJniMutex;  // nametags / chest ESP / closest-player (overlay scan)
static Mutex g_stateJniMutex;   // ReadGameState / reach / velocity (LegoBridge thread)
// BlockESP / BedPlates chunk scans can take 80-140ms during chunk reloads. They run on
// their own lock so a long scan does not stall the nametag / camera / chest-ESP producers
// that share g_renderJniMutex. The MC render/client thread never takes these locks; they
// only order the bridge's own background JNI workers, so this changes contention, not the
// world-access safety model.
static Mutex g_blockScanJniMutex; // BlockESP / BedPlates chunk scan (UpdateSectionChunkScansLegacy)
static DWORD g_legacyMinecraftClientThreadId = 0;

static bool IsLegacyMinecraftClientThread() {
    return g_legacyMinecraftClientThreadId != 0
        && GetCurrentThreadId() == g_legacyMinecraftClientThreadId;
}

static JNIEnv* TryGetLegacyClientJniEnv() {
    if (!g_jvm || !IsLegacyMinecraftClientThread()) return nullptr;
    JNIEnv* env = nullptr;
    if (g_jvm->GetEnv((void**)&env, JNI_VERSION_1_8) == JNI_OK && env) return env;
    env = nullptr;
    if (g_jvm->GetEnv((void**)&env, JNI_VERSION_1_6) == JNI_OK && env) return env;
    return nullptr;
}
static HANDLE g_legacyScanThreadHandle = nullptr;
static HANDLE g_legacyFastPollThreadHandle = nullptr;
static volatile SOCKET g_serverSocket = INVALID_SOCKET;
static volatile SOCKET g_clientSocket = INVALID_SOCKET;
static volatile LONG g_heavyDiscoveryInProgress = 0;
static HANDLE g_legacyMainThreadHandle = nullptr;
static volatile LONG g_legacyDetachRequested = 0;
static Mutex g_legacyDetachCleanupMutex;
static volatile LONG g_legacyRenderCleanupRequested = 0;
static volatile LONG g_legacyRenderCallbacksInFlight = 0;
static void ResetAutoRodLegacyJniCaches(JNIEnv* env);
static void ResetAutoToolLegacyJniCaches(JNIEnv* env);
struct GameState;
static lc::game::Mc189GameView LegacyGameView(JNIEnv* env, const GameState* state);
static bool IsWorldTransitionActive();
struct Config;
static void UpdateTntScanLegacy(JNIEnv* env, const Config& cfg);

class LegacyRenderCallbackLease {
    bool active_;
public:
    LegacyRenderCallbackLease() : active_(false) {
        if (InterlockedCompareExchange(&g_legacyRenderCleanupRequested, 0, 0) != 0) return;
        InterlockedIncrement(&g_legacyRenderCallbacksInFlight);
        if (InterlockedCompareExchange(&g_legacyRenderCleanupRequested, 0, 0) == 0) {
            active_ = true;
        } else {
            InterlockedDecrement(&g_legacyRenderCallbacksInFlight);
        }
    }
    ~LegacyRenderCallbackLease() {
        if (active_) InterlockedDecrement(&g_legacyRenderCallbacksInFlight);
    }
    bool Active() const { return active_; }
};

static void WaitForLegacyRenderCallbacks()
{
    while (InterlockedCompareExchange(&g_legacyRenderCallbacksInFlight, 0, 0) != 0)
        Sleep(1);
}

// Rendering
static bool g_imguiPhase1Done = false;
static bool g_imguiInitialized = false;
static bool g_imguiGlBackendReady = false;
static int g_imguiWarmupFrames = 0;
static HGLRC g_imguiGlrc = nullptr;
static bool g_imguiPendingBackendReset = false;
static HGLRC g_imguiPendingGlrc = nullptr;
static bool g_minhookInitialized = false;
static HWND g_imguiHwnd = nullptr;
static WNDPROC g_origWndProc = nullptr;
static HWND g_gameHwnd = nullptr;
static HWND g_wndProcHookedHwnd = nullptr;

struct Config : lc::SharedConfig {
    // 1.8.9-only fields, plus jitter / reachMax whose defaults differ from 26.1.
    // closestPlayerInfo / nametagShowHealth / nametagShowArmor are the 1.8.9 spellings of keys the 26.1 bridge names closestPlayer / nametagHealth / nametagArmor.
    bool leftClick = true;
    bool jitter = true;
    bool closestPlayerInfo = false;
    bool nametagShowHealth = true;
    bool nametagShowArmor = true;
    float reachMax = 3.0f;
    // Per-module keybinds (VK codes; 0 = unbound)
    int keybindAutoclicker = 0;
    int keybindSpeedBridge = 0;
    int keybindNametags = 0;
    int keybindClosestPlayer = 0;
    int keybindChestEsp = 0;
    int keybindChestStealer = 0;
    int keybindRefill = 0;
    int keybindBlockEsp = 0;
    int keybindBedPlates = 0;
};
static Config g_config;
static Mutex g_configMutex;
static aoko::ui::VisualObserver g_visuals;



static lc::HudLayout g_hudLayout = lc::HudLayout::DefaultLayout();
static lc::HudEditorState g_hudEditor;
static Mutex g_hudEditorMutex;
static std::vector<aoko::ui::HudEditorElement> g_directDragElements18;
static bool g_directClickSwallowed18 = false;
static aoko::ui::MascotAnimator g_mascotAoko18(aoko::ui::kMascotAoko);
static aoko::ui::MascotAnimator g_mascotAlice18(aoko::ui::kMascotAlice);

// ── Block ESP / X-ray shared state (legacy 1.8.9) ──
typedef aoko::ui::EspBlockRenderData BlockEspData18;
static std::vector<BlockEspData18> g_blockEspList;
static Mutex g_blockEspListMutex;
static std::vector<lc::BlockEspTargetDef> g_blockEspTargets;
static Mutex g_blockEspTargetsMutex;
static volatile LONG g_blockEspTargetsVersion = 0;
static DWORD g_lastBlockEspScanMs = 0;

// ── BedPlates shared state (legacy 1.8.9) ──
typedef aoko::ui::EspBedPlateRenderData BedPlateRenderData;
static std::vector<BedPlateRenderData> g_bedPlateList;
static Mutex g_bedPlateListMutex;
static DWORD g_lastBedPlatesScanMs = 0;

// Game State
struct GameState {
    bool mapped = false;
    bool inWorld = false;
    bool guiOpen = false;
    std::string screenName;
    std::string actionBar;
    float health = 20.0f;
    double posX = 0, posY = 0, posZ = 0;
    float pitch = 0.0f;
    float rotationYaw = 0.0f;
    bool holdingBlock = false;
    bool lookingAtBlock = false;
    bool lookingAtEntity = false;
    bool lookingAtEntityLatched = false;
    int lookingAtEntityHurtTime = 0;
    bool breakingBlock = false;
    float attackCooldown = 1.0f;
    float attackCooldownPerTick = 0.08f;
    unsigned long long stateMs = 0;
    std::string chestStealerStateJson;
    std::string refillStateJson;
    std::string killAuraUnavailableReason;
    bool killAuraHasTarget = false;
    bool killAuraBlocking = false;
    bool blockInActive = false;
    float mouseSensitivity = 0.5f;
};
static GameState g_gameState;
static Mutex g_stateMutex;

// Last moduleAction accepted from the loader. requestId lets the managed side
// distinguish a delivered action from one lost on the socket.
static lc::transport::LastActionState g_lastActionState;
// Overlay-only telemetry sampled on the JNI worker; never sent over TCP.
static std::atomic<int> g_overlayPingMs(-1);
static float g_moduleListBaseWidth = 220.0f;
static float g_moduleListBaseHeight = 240.0f;
static int UpdateOverlayPingLegacy(JNIEnv* env, jobject player);
// Serializes the two send() sites on the client socket. Both run on the inbound
// socket thread (ServerLoop), so this mutex never actually contends; it is kept so
// a future second writer cannot interleave into the middle of a frame.
static Mutex g_socketMutex;
static Mutex g_jsonMutex;   // Protects shared JSON buffer
static std::string g_pendingJson; // Entity telemetry projected on the render thread
static unsigned long long g_lastEntitySeenMs = 0;

struct PixelPartySnap {
    bool active = false;
    bool holdingValid = false;
    bool targetFound = false;
    double tx = 0, ty = 0, tz = 0;
    double dist = -1.0;
    float targetYaw = 0.0f;
    std::string colorLabel;
    std::string status;
};
static PixelPartySnap g_pixelPartySnap;
static Mutex g_pixelPartyMutex;
static DWORD g_lastPixelPartyUpdateMs = 0;
// Cached colored-floor Y so the scan stays locked to the platform while the player
// jumps (auto-walk pulses jump to gain speed). Without this the target flickers off
// every jump because the scan band tracked the live player Y.
static int  g_pixelPartyPlatformY = 0;
static bool g_pixelPartyPlatformYValid = false;
static jmethodID g_blockItemGetBlockMethod = nullptr;
static jmethodID g_blockGetUnlocalizedNameMethod = nullptr;
static bool g_loggedPixelPartyResolveFail = false;

// 1.8.9 GTB/action-bar extraction mappings
enum ActionBarFieldKind {
    ActionBarFieldString = 0,
    ActionBarFieldChatComponent = 1
};

struct ActionBarFieldRef {
    jfieldID field = nullptr;
    ActionBarFieldKind kind = ActionBarFieldString;
};

static jfieldID g_ingameGuiField = nullptr;
static jmethodID g_chatComponentGetTextMethod = nullptr;
static std::vector<ActionBarFieldRef> g_actionBarFields;
static DWORD g_lastActionBarProbeMs = 0;
static int g_lastActionBarFieldCountLogged = -1;

// Hook
typedef BOOL(WINAPI* SwapBuffersFn)(HDC);
static SwapBuffersFn g_origSwapBuffers = nullptr;
static void* g_legacyIatSwapSlot = nullptr;
static void* g_legacyIatSwapOriginal = nullptr;


// JNI cached refs
static jclass g_mcClass = nullptr;
static jobject g_mcInstance = nullptr;
static jobject g_gameClassLoader = nullptr;
// Binary name of the resolved Minecraft class, snapshotted at discovery so the
// account command path never has to read g_mcInstance off the discovery thread.
// Also guards the last connect-path triple the warm load handed to the helper.
static Mutex g_mcClassNameMutex;
static std::string g_mcClassName;
// The connect-path names themselves live in ClassHints (jni_core/class_hints.h): it
// caches the last resolved set, so a discovery pass only calls into the helper when a
// resolved name actually changed.
static jfieldID g_thePlayerField = nullptr;
static jfieldID g_currentScreenField = nullptr;
static jmethodID g_getHealthMethod = nullptr;
static jmethodID g_getAbsorptionAmountMethod = nullptr;
static bool g_absorptionMethodResolved = false;
static jfieldID g_posXField = nullptr, g_posYField = nullptr, g_posZField = nullptr;
static bool g_mapped = false;

// Native GUI handling
static jclass g_guiChatClass = nullptr;
static jmethodID g_guiChatConstructor = nullptr;
static jmethodID g_displayGuiScreenMethod = nullptr;

// Nametags / ESP globals
static jfieldID g_theWorldField = nullptr;
static jfieldID g_playerEntitiesField = nullptr;
static jfieldID g_loadedTileEntityListField = nullptr;
static jfieldID g_loadedEntityListField = nullptr;
static jmethodID g_getNameMethod = nullptr;
static jmethodID g_getGameProfileMethod = nullptr;
static jclass g_gameProfileClass = nullptr;
static jmethodID g_gameProfileGetNameMethod = nullptr;
static jfieldID g_gameProfileNameField = nullptr;
static std::string g_nickHiderOriginalProfileName;
static bool g_nickHiderProfileAliasApplied = false;
static jmethodID g_legacyMcGetNetHandlerMethod = nullptr;
static jmethodID g_legacyNetHandlerGetPlayerInfoByNameMethod = nullptr;
static jmethodID g_legacyNetworkPlayerInfoGetProfileMethod = nullptr;
static jfieldID g_legacyNetworkPlayerInfoDisplayNameField = nullptr;
static jmethodID g_legacyGetChatGuiMethod = nullptr;
static jfieldID g_legacyChatLinesField = nullptr;
static jfieldID g_legacyDrawnChatLinesField = nullptr;
static jfieldID g_legacyChatLineComponentField = nullptr;
static jfieldID g_legacyChatTextField = nullptr;
static jmethodID g_legacyComponentSiblingsMethod = nullptr;
struct LegacyNickHiderTextMutation { jobject component = nullptr; std::string original; };
static std::vector<LegacyNickHiderTextMutation> g_legacyNickHiderTextMutations;
static bool g_loggedLegacyNickHiderFallback = false;
static bool g_loggedLegacyNickHiderProfileReady = false;
static bool g_loggedLegacyNickHiderTabReady = false;
static bool g_loggedLegacyNickHiderTabDisplayReady = false;
static bool g_loggedLegacyNickHiderChatReady = false;
static bool g_loggedLegacyNickHiderProfileFailure = false;
static bool g_loggedLegacyNickHiderChatFailure = false;
static jmethodID g_worldGetScoreboardMethod = nullptr;
static jclass g_scoreboardClassLegacy = nullptr;
static jclass g_scorePlayerTeamClassLegacy = nullptr;
static jclass g_teamEnumVisibleClassLegacy = nullptr;
static jmethodID g_scoreboardGetTeamMethodLegacy = nullptr;
static jmethodID g_scoreboardCreateTeamMethodLegacy = nullptr;
static jmethodID g_scoreboardRemoveTeamMethodLegacy = nullptr;
static jmethodID g_scoreboardAddPlayerToTeamMethodLegacy = nullptr;
static jmethodID g_scoreboardGetPlayersTeamMethodLegacy = nullptr;
static jmethodID g_scoreboardRemovePlayerFromTeamsMethodLegacy = nullptr;
static jmethodID g_scorePlayerTeamGetRegisteredNameMethodLegacy = nullptr;
static jmethodID g_scorePlayerTeamSetNameTagVisibilityMethodLegacy = nullptr;
static jmethodID g_scorePlayerTeamGetNameTagVisibilityMethodLegacy = nullptr;
static jobject g_teamEnumVisibleNeverLegacy = nullptr;
static jobject g_teamEnumVisibleAlwaysLegacy = nullptr;
static bool g_legacyNametagSuppressionActive = false;
static bool g_loggedLegacyNametagSuppressionUnavailable = false;
static std::unordered_map<std::string, jobject> g_modifiedTeamVisibilityLegacy;
static std::unordered_set<std::string> g_lcHideTagsMembersLegacy;
static jobject g_lastLegacyNametagSuppressionWorld = nullptr;
static jobject g_legacyNametagSuppressionScoreboard = nullptr;
static Mutex g_legacyNametagSuppressionMutex;

static bool LegacyNametagSuppressionHasState() {
    LockGuard lk(g_legacyNametagSuppressionMutex);
    return g_legacyNametagSuppressionActive || g_legacyNametagSuppressionScoreboard != nullptr ||
        !g_modifiedTeamVisibilityLegacy.empty() || !g_lcHideTagsMembersLegacy.empty();
}
static jmethodID g_objectHashCodeMethod = nullptr;
static jfieldID g_rotationYawField = nullptr;
static jfieldID g_rotationPitchField = nullptr;
static jmethodID g_listSizeMethod = nullptr;
static jmethodID g_listGetMethod = nullptr;
static jclass g_listClass = nullptr; // java/util/List
static jfieldID g_gameSettingsField = nullptr;
static jfieldID g_fovSettingField = nullptr;
static jfieldID g_keyBindSneakField = nullptr;
static jclass g_keyBindingClass = nullptr;
static jmethodID g_keyBindingGetKeyCodeMethod = nullptr;
static jmethodID g_keyBindingSetKeyBindStateMethod = nullptr;
static jfieldID g_keyBindingKeyCodeField = nullptr;
static jclass g_lwjglKeyboardClass = nullptr;
static jmethodID g_keyboardIsKeyDownMethod = nullptr;
static jclass g_lwjglMouseClass = nullptr;
static jmethodID g_mouseIsButtonDownMethod = nullptr;
static jfieldID g_tileEntityPosField = nullptr;
static jclass g_blockPosClass = nullptr;
static jmethodID g_blockPosIntCtor = nullptr;
static jmethodID g_blockPosGetX = nullptr;
static jmethodID g_blockPosGetY = nullptr;
static jmethodID g_blockPosGetZ = nullptr;
static jmethodID g_worldGetBlockStateMethod = nullptr;
static jmethodID g_blockStateGetBlockMethod = nullptr;
static jmethodID g_blockGetMaterialMethod = nullptr;
static jmethodID g_materialIsSolidMethod = nullptr;
static jclass g_tileEntityChestClass = nullptr;
static jclass g_tileEntityEnderChestClass = nullptr;
static jfieldID g_playerControllerField = nullptr;
static jmethodID g_windowClickMethod = nullptr;
static jclass g_guiChestClass = nullptr;
static jfieldID g_guiContainerInventorySlotsField = nullptr;
static jfieldID g_containerWindowIdField = nullptr;
static jfieldID g_containerInventorySlotsField = nullptr;
static jmethodID g_slotGetHasStackMethod = nullptr;
static jfieldID g_slotSlotNumberField = nullptr;
static jfieldID g_slotXDisplayPositionField = nullptr;
static jfieldID g_slotYDisplayPositionField = nullptr;
static jmethodID g_slotGetStackMethod = nullptr;
static jmethodID g_itemStackHasDisplayNameMethod = nullptr;
static jfieldID g_guiLeftField = nullptr;
static jfieldID g_guiTopField = nullptr;
static jfieldID g_guiWidthField = nullptr;
static jfieldID g_guiHeightField = nullptr;

// Interpolation globals
static jfieldID g_timerField = nullptr;
static jfieldID g_renderPartialTicksField = nullptr;
static jfieldID g_lastTickPosXField = nullptr;
static jfieldID g_lastTickPosYField = nullptr;
static jfieldID g_lastTickPosZField = nullptr;

// Inventory / Held Item Globals
static jfieldID  g_inventoryField          = nullptr; // EntityPlayer.inventory
static jmethodID g_getCurrentItemMethod    = nullptr; // InventoryPlayer.getCurrentItem()
static jclass    g_itemBlockClass          = nullptr; // ItemBlock class (instanceof check)
static jmethodID g_getHeldItemMethod       = nullptr; // EntityLivingBase.getHeldItem()
static jmethodID g_getTotalArmorValueMethod= nullptr; // EntityPlayer.getTotalArmorValue()
static jclass    g_itemSwordClass          = nullptr; // ItemSword class (instanceof check)

static jmethodID g_getRenderItemFromMcMethod          = nullptr;
static jmethodID g_renderItemAndEffectIntoGUIMethod   = nullptr;
static jmethodID g_renderItemIntoGUIMethod            = nullptr;

static jfieldID g_objectMouseOverField = nullptr;
static jfieldID g_leftClickCounterField = nullptr;
static jfieldID g_pointedEntityField = nullptr;
static jclass g_movingObjectPositionClass = nullptr;
static jfieldID g_typeOfHitField = nullptr;
static jmethodID g_enumNameMethod = nullptr;
static jfieldID g_entityHitField = nullptr;
static jclass g_movingObjectTypeClass = nullptr;
static jobject g_mopEntityTypeConst = nullptr;
static jmethodID g_mopEntityCtor = nullptr;
static jclass g_vec3Class = nullptr;
static jmethodID g_vec3Ctor = nullptr;
static jfieldID g_hurtTimeField = nullptr;
static jfieldID g_rightClickDelayTimerField = nullptr;
static jfieldID g_keyBindSprintField = nullptr;
static jclass g_tntPrimedClass = nullptr;
static jfieldID g_tntFuseField = nullptr;

typedef aoko::ui::EspTntRenderData LegacyTntRecord;
static std::vector<LegacyTntRecord> g_legacyTntRecords;
static Mutex g_legacyTntMutex;

// KillAura (legacy 1.8.9) — OpenMyau-Plus aligned packet order:
// Credit: https://github.com/IamNespola/OpenMyau-Plus
// swingItem (C0A) → syncCurrentPlayItem → C02 ATTACK → local hit, fired pre-C03 via Premotion.
static jmethodID g_killAuraSwingMethod = nullptr;          // EntityPlayer.swingItem
static jmethodID g_killAuraSyncItemMethod = nullptr;       // PlayerControllerMP.syncCurrentPlayItem
static jmethodID g_killAuraControllerAttack = nullptr;     // PlayerControllerMP.attackEntity
static jmethodID g_killAuraAddToSendQueue = nullptr;       // NetHandlerPlayClient.addToSendQueue
static jfieldID  g_killAuraTickField = nullptr;
static jclass    g_killAuraC07Class = nullptr;
static jmethodID g_killAuraC07Ctor = nullptr;
static jobject   g_killAuraReleaseAction = nullptr;
static jobject   g_killAuraOriginPos = nullptr;
static jobject   g_killAuraFacingDown = nullptr;
static jclass    g_killAuraC08Class = nullptr;
static jmethodID g_killAuraC08Ctor = nullptr;
static jclass    g_killAuraC09Class = nullptr;
static jmethodID g_killAuraC09Ctor = nullptr;
static jmethodID g_killAuraSetItemInUse = nullptr;
static jmethodID g_killAuraStopUsingItem = nullptr;
static jmethodID g_killAuraIsUsingItem = nullptr;
static jfieldID  g_killAuraCurrentItemField = nullptr;
static jmethodID g_killAuraGetStackInSlot = nullptr;
static jfieldID  g_killAuraAttackKeyField = nullptr;
static jfieldID  g_killAuraUseKeyField = nullptr;
static jmethodID g_killAuraKeyIsDown = nullptr;
static jmethodID g_killAuraCanSeeEntity = nullptr;
static jmethodID g_killAuraIsSameTeam = nullptr;
static std::string g_killAuraUnavailableReason;
static Mutex g_killAuraUnavailableMutex;
static bool g_killAuraHasTarget = false;
static std::atomic<bool> g_killAuraBlocking(false);
static int g_killAuraPhase18 = killaura::KA_PHASE_NO_TARGET;
static jclass    g_killAuraC03Class = nullptr;             // C03PacketPlayer (global)
static jfieldID  g_killAuraC03Yaw = nullptr;
static jfieldID  g_killAuraC03Pitch = nullptr;
static jfieldID  g_killAuraC03Rotating = nullptr;
static bool      g_killAuraSendQueueArmed = false;
static jfieldID  g_rotationYawHeadField = nullptr;
static jfieldID  g_renderYawOffsetField = nullptr;
static jfieldID  g_mouseSensitivityField = nullptr;
static jfieldID  g_onGroundField = nullptr;
static float     g_killAuraMouseSens = 0.5f;
static bool      g_killAuraSensResolved = false;
static bool      g_loggedKillAuraAttackFail = false;
static bool      g_loggedKillAuraSilentNoPremotion = false;
static jmethodID g_killAuraGetEyeHeight = nullptr;
static jmethodID g_killAuraIsSneaking = nullptr;
static Mutex g_killAuraTargetMutex;
static int       g_killAuraLiveTargetId = -1;
static std::string g_killAuraLiveTargetKey;
static DWORD     g_lastKillAuraRejectLogMs = 0;
static lc::game::KillAuraRuntime g_killAuraRuntime;
static lc::game::KillAuraGate g_killAuraGate;
static jclass    g_kaLegacyLivingClass = nullptr;
static jclass    g_kaLegacyPlayerClass = nullptr;
static jclass    g_kaLegacyBossClasses[2] = {};
static jclass    g_kaLegacyMobClasses[2] = {};
static jclass    g_kaLegacyAnimalClasses[2] = {};
static jclass    g_kaLegacyGolemClasses[2] = {};
static jclass    g_kaLegacySilverfishClass = nullptr;
static jmethodID g_kaLegacyGetEntityId = nullptr;
static jmethodID g_kaLegacyLivingArmorMethod = nullptr;
static jfieldID  g_kaLegacyLivingHurtField = nullptr;
static bool      g_kaLegacyTargetClassesTried = false;
static DWORD     g_killAuraNextResolveMs = 0;
static DWORD     g_killAuraNextPremotionRefreshMs = 0;
static bool g_reachRawInputPrevDown = false;
// Pauses module/scans/overlay work while the world or player instance is being replaced.
static bool g_worldTransitionActive = false;
static bool g_worldTransitionRequiresWorld = true;
static bool g_worldTransitionResetPending = false;
static std::string g_worldTransitionResetReason;
static volatile LONG g_worldTransitionReadyPolls = 0;
static Mutex g_worldTransitionMutex;
static DWORD g_lastChestStealerMappingLogMs = 0;
static DWORD g_lastChestStealerSkipLogMs = 0;
// NOTE: g_getItemMethod, g_getDisplayNameMethod, g_getUnlocalizedNameMethod,
// g_getDamageVsEntityMethod are intentionally NOT cached globally — they must
// be fetched from the actual object's class each call to avoid calling a
// method ID from the wrong class (causes JVM crash when entity classes differ).

// OpenGL Matrix Globals
static jclass g_activeRenderInfoClass = nullptr;
static jfieldID g_modelViewField = nullptr;
static jfieldID g_projectionField = nullptr;
static jmethodID g_floatBufferGet = nullptr; // FloatBuffer.get(I)F

struct Matrix4x4 {
    float m[16];
};
static Matrix4x4 g_lastCapturedModelView = {0};
static Matrix4x4 g_lastCapturedProjection = {0};
static bool g_hasCapturedRenderMatrices = false;

// RenderManager Globals
static jfieldID g_renderManagerField = nullptr; // Minecraft.renderManager
static jfieldID g_viewerPosXField = nullptr;
static jfieldID g_viewerPosYField = nullptr;
static jfieldID g_viewerPosZField = nullptr;

struct BgCamState18 {
    double camX = 0, camY = 0, camZ = 0;
    float yaw = 0, pitch = 0, fov = 70.0f;
    float partialTicks = 1.0f;
    int32_t tickId = 0;
    bool hasTickId = false;
    bool hasHookFrame = false;
    bool camFound = false;
    Matrix4x4 proj = {}, view = {};
    bool matsOk = false;
};
static BgCamState18 g_bgCamState18 = {};
static Mutex g_bgCamMutex18;

struct FightStatusLocalSample18 {
    fightstatus::CombatantTelemetry telemetry;
    int hurtTime = 0;
    bool hurtTimeAvailable = false;
};

struct FightStatusCandidate18 {
    std::uint64_t stableId = 0;
    std::string stableName;
    std::string displayName;
    fightstatus::CombatantTelemetry telemetry;
    int hurtTime = 0;
    bool hurtTimeAvailable = false;
    double currentX = 0.0, currentY = 0.0, currentZ = 0.0;
    double x = 0.0, y = 0.0, z = 0.0;
    double lx = 0.0, ly = 0.0, lz = 0.0;
    bool hasTickPos = false;
    DWORD sampleMs = 0;
    int32_t worldTick = 0;
    bool hasWorldTick = false;
    float distance = 0.0f;
    float feetX = 0.0f, feetY = 0.0f;
    float headX = 0.0f, headY = 0.0f;
    bool hasProjectedAnchors = false;
};

struct FightStatusTargetObservation18 {
    float resource = 0.0f;
    int hurtTime = 0;
    bool hasResource = false;
    bool hurtTimeAvailable = false;
    DWORD lastSeenMs = 0;
    DWORD lastDamagedMs = 0;
};

struct FightStatusDrawSnapshot18 {
    bool valid = false;
    std::uint64_t stableId = 0;
    std::string targetName;
    float distance = 0.0f;
    double worldX = 0.0, worldY = 0.0, worldZ = 0.0;
    double ex = 0.0, ey = 0.0, ez = 0.0;
    double lx = 0.0, ly = 0.0, lz = 0.0;
    bool hasTickPos = false;
    DWORD sampleMs = 0;
    int32_t worldTick = 0;
    bool hasWorldTick = false;
    bool hasWorldPos = false;
    fightstatus::FightStatusResult result;
    float normalizedAdvantage = 0.0f;
};

struct ClosestPlayerDrawSnapshot18 {
    uint64_t id = 0;
    int mode = 0;
    bool valid = false;
    std::string name;
    std::string heldText;
    float health = 20.0f;
    float displayHealth = 20.0f;
    bool healthAvailable = false;
    bool displayHealthValid = false;
    bool rawSpoofed = false;
    int armorPoints = -1;
    float distance = 0.0f;
    double relativeX = 0.0;
    double relativeZ = 0.0;
    float localYaw = 0.0f;
};

struct OverlayPlayer18 {
    int aimChecks = 0;
    std::string rawName;
    std::string displayName;
    std::string heldText;
    double iX = 0, iY = 0, iZ = 0;
    double ex = 0, ey = 0, ez = 0;
    double lx = 0, ly = 0, lz = 0;
    bool hasTickPos = false;
    DWORD sampleMs = 0;
    int32_t worldTick = 0;
    bool hasWorldTick = false;
    double dist = 0;
    float health = 20.0f;
    float displayHealth = 20.0f;
    bool healthAvailable = false;
    bool displayHealthValid = false;
    bool rawSpoofed = false;
    int armorPoints = -1;
    int hashKey = 0;
    bool inNametagRange = false;
};

static inline void InterpolatedOverlayPos18(const OverlayPlayer18& p, float pt,
                                            double& outX, double& outY, double& outZ) {
    if (p.hasTickPos && std::isfinite(pt) && pt >= 0.0f && pt <= 1.0f) {
        const double dx = p.ex - p.lx;
        const double dy = p.ey - p.ly;
        const double dz = p.ez - p.lz;
        if (dx * dx + dy * dy + dz * dz <= 64.0) {
            outX = p.lx + dx * (double)pt;
            outY = p.ly + dy * (double)pt;
            outZ = p.lz + dz * (double)pt;
            return;
        }
        outX = p.ex;
        outY = p.ey;
        outZ = p.ez;
        return;
    }
    outX = p.iX;
    outY = p.iY;
    outZ = p.iZ;
}
static std::vector<OverlayPlayer18> g_overlayPlayers18;
struct PlayerTickStamp18 {
    double prevX = 0.0, prevY = 0.0, prevZ = 0.0;
    double curX = 0.0, curY = 0.0, curZ = 0.0;
    DWORD sampleMs = 0;
    DWORD lastSeenMs = 0;
};
static std::unordered_map<std::string, PlayerTickStamp18> g_playerTickStamps18;
static jfieldID g_overlayTickField18 = nullptr;
static bool g_overlayTickAttempted18 = false;
static std::atomic<uint64_t> g_renderWorldEpoch18{1};
static Mutex g_overlayPlayersMutex18;
static ClosestPlayerDrawSnapshot18 g_closestPlayerDraw18;
static Mutex g_closestPlayerMutex18;
static std::vector<lc::ChestEspCandidate> g_overlayChests18;
static Mutex g_overlayChestsMutex18;

// ── Base Finder shared runtime (1.8.9 implementation lives in modules/base_finder_189.cpp) ──
static lc::BaseFinderRuntime g_baseFinder18;

static fightstatus::FightStatusTracker g_fightStatusTracker18;
static std::unordered_map<std::uint64_t, FightStatusTargetObservation18> g_fightStatusObservations18;
static FightStatusDrawSnapshot18 g_fightStatusDrawSnapshot18;
static Mutex g_fightStatusMutex18;

static void ResetFightStatusStateLocked18() {
    g_fightStatusTracker18.Reset();
    g_fightStatusObservations18.clear();
    g_fightStatusDrawSnapshot18 = FightStatusDrawSnapshot18();
}

static void ResetFightStatusState18() {
    LockGuard lk(g_fightStatusMutex18);
    ResetFightStatusStateLocked18();
}

static bool FightStatusCandidateCloser18(const FightStatusCandidate18* a,
                                         const FightStatusCandidate18* b) {
    if (a->distance != b->distance) return a->distance < b->distance;
    return a->stableId < b->stableId;
}

static void UpdateFightStatusState18(DWORD now, bool enabled, bool menuOpen,
                                     const FightStatusLocalSample18& self,
                                     const std::vector<FightStatusCandidate18>& candidates) {
    LockGuard lk(g_fightStatusMutex18);
    if (!enabled || menuOpen || !self.telemetry.healthAvailable ||
        !fightstatus::IsFinite(self.telemetry.health) || self.telemetry.health <= 0.0f) {
        ResetFightStatusStateLocked18();
        return;
    }

    std::vector<const FightStatusCandidate18*> eligible;
    eligible.reserve(candidates.size());
    for (const FightStatusCandidate18& candidate : candidates) {
        if (candidate.stableId == 0 || candidate.stableName.empty()) continue;
        if (!candidate.telemetry.healthAvailable ||
            !fightstatus::IsFinite(candidate.telemetry.health) ||
            candidate.telemetry.health <= 0.0f) continue;
        if (!fightstatus::IsWithinRange(candidate.distance, 16.0f)) continue;
        eligible.push_back(&candidate);
    }
    if (eligible.empty()) {
        ResetFightStatusStateLocked18();
        return;
    }

    if (g_fightStatusDrawSnapshot18.valid) {
        bool previousStillEligible = false;
        for (const FightStatusCandidate18* candidate : eligible) {
            if (candidate->stableId == g_fightStatusDrawSnapshot18.stableId) {
                previousStillEligible = true;
                break;
            }
        }
        if (!previousStillEligible) ResetFightStatusStateLocked18();
    }

    for (auto it = g_fightStatusObservations18.begin();
         it != g_fightStatusObservations18.end();) {
        if (now - it->second.lastSeenMs > 10000) it = g_fightStatusObservations18.erase(it);
        else ++it;
    }

    const FightStatusCandidate18* selected = eligible.front();
    for (const FightStatusCandidate18* candidate : eligible) {
        if (FightStatusCandidateCloser18(candidate, selected)) selected = candidate;
    }

    bool selectedRecentDamage = false;
    DWORD selectedDamageMs = 0;
    for (const FightStatusCandidate18* candidate : eligible) {
        FightStatusTargetObservation18& observation =
            g_fightStatusObservations18[candidate->stableId];
        const float resource = fightstatus::TotalHealth(candidate->telemetry);
        const bool resourceDecreased = observation.hasResource &&
            observation.resource - resource > 0.05f;
        const bool hurtEdge = candidate->hurtTimeAvailable && candidate->hurtTime > 0 &&
            (!observation.hurtTimeAvailable || observation.hurtTime <= 0 ||
             candidate->hurtTime > observation.hurtTime);
        const bool plausibleFallback = !candidate->hurtTimeAvailable &&
            candidate->distance <= 6.0f;
        if (resourceDecreased && (hurtEdge || plausibleFallback))
            observation.lastDamagedMs = now;
        observation.resource = resource;
        observation.hurtTime = candidate->hurtTime;
        observation.hasResource = true;
        observation.hurtTimeAvailable = candidate->hurtTimeAvailable;
        observation.lastSeenMs = now;

        const bool recentDamage = observation.lastDamagedMs != 0 &&
            now - observation.lastDamagedMs <= 5000;
        if (recentDamage && (!selectedRecentDamage ||
            observation.lastDamagedMs > selectedDamageMs ||
            (observation.lastDamagedMs == selectedDamageMs &&
             FightStatusCandidateCloser18(candidate, selected)))) {
            selected = candidate;
            selectedDamageMs = observation.lastDamagedMs;
            selectedRecentDamage = true;
        }
    }

    fightstatus::FightStatusResult result = g_fightStatusTracker18.Observe(
        (std::uint64_t)now, self.telemetry, selected->telemetry,
        selected->stableId, selected->distance);

    FightStatusDrawSnapshot18 snapshot;
    snapshot.valid = result.telemetryValid && result.targetRecent;
    snapshot.stableId = selected->stableId;
    snapshot.targetName = selected->displayName;
    snapshot.distance = selected->distance;
    snapshot.worldX = selected->x;
    snapshot.worldY = selected->y;
    snapshot.worldZ = selected->z;
    snapshot.ex = selected->currentX;
    snapshot.ey = selected->currentY;
    snapshot.ez = selected->currentZ;
    snapshot.lx = selected->lx;
    snapshot.ly = selected->ly;
    snapshot.lz = selected->lz;
    snapshot.hasTickPos = selected->hasTickPos;
    snapshot.sampleMs = selected->sampleMs;
    snapshot.worldTick = selected->worldTick;
    snapshot.hasWorldTick = selected->hasWorldTick;
    snapshot.hasWorldPos = true;
    snapshot.result = result;
    snapshot.normalizedAdvantage = fightstatus::NormalizedLead(
        result.selfSurvivability, result.targetSurvivability);
    g_fightStatusDrawSnapshot18 = snapshot;
}


static std::string g_bridgeDir = ".";
static std::string g_logPath = "bridge_debug.log";
static bool g_traceEnabled = false;

// Forward declarations for player-name filtering helpers used by reach/telemetry paths.
static bool LooksLikeFakePlayerLine(const std::string& rawName);
static std::string GetStablePlayerName(JNIEnv* env, jobject playerObj);

// ===================== LOGGING =====================
void InitLogPath(HMODULE hModule) {
    char dllPath[MAX_PATH] = {};
    if (!GetModuleFileNameA(hModule, dllPath, MAX_PATH)) {
        return;
    }

    std::string path = dllPath;
    size_t sep = path.find_last_of("\\/");
    if (sep == std::string::npos) {
        return;
    }
    g_bridgeDir = path.substr(0, sep);
    g_logPath = lc::PrepareBridgeLogPath(g_bridgeDir, "bridge_debug.log");
    g_bridgeContext.configureLog(g_logPath.c_str(), "[Bridge] ");

    char traceEnv[16] = {};
    DWORD traceLen = GetEnvironmentVariableA("LC_BRIDGE_TRACE", traceEnv, sizeof(traceEnv));
    if (traceLen > 0) {
        g_traceEnabled = (traceEnv[0] == '1'
            || traceEnv[0] == 'y' || traceEnv[0] == 'Y'
            || traceEnv[0] == 't' || traceEnv[0] == 'T');
    }
}

void Log(const std::string& msg) {
    lc::AppendLogLine(g_logPath, "[Bridge] ", msg);
}

static void ObserveExclusiveResource(lc::ExclusiveResource resource,
                                     lc::ExclusiveOwner owner) {
    const std::string line =
        lc::ExclusiveResourceConflictLine(g_exclusiveArbiter, resource, owner);
    if (!line.empty()) Log(line);
}

static void MaybeLogNativePerfDiagnostics() {
    static const char* names[lc::PERF_METRIC_COUNT] = {
        "stateScan",
        "playerRenderScan",
        "chestRenderScan",
        "blockScan",
        "statePublish",
        "overlayRender"
    };
    lc::MaybeLogNativePerfDiagnostics(g_logPath, "[Bridge] ", "legacy", names);
}

static void TraceValue(const char* fn, const char* key, const std::string& value) {
    if (!g_traceEnabled) return;
    Log(std::string("TRACE|") + (fn ? fn : "?") + "|" + (key ? key : "?") + "|" + value);
}

static void TraceBranch(const char* fn, const char* branch, bool taken) {
    if (!g_traceEnabled) return;
    Log(std::string("TRACE|") + (fn ? fn : "?") + "|" + (branch ? branch : "?") + "|" + (taken ? "1" : "0"));
}

static bool TraceDecision(const char* fn, const char* branch, bool decision) {
    TraceBranch(fn, branch, decision);
    return decision;
}

#define TRACE_PATH(pathValue) TraceValue(__FUNCTION__, "path", (pathValue))
#define TRACE_VALUE(key, value) TraceValue(__FUNCTION__, (key), (value))
#define TRACE_BRANCH(branch, taken) TraceBranch(__FUNCTION__, (branch), (taken))
#define TRACE_IF(branch, expr) TraceDecision(__FUNCTION__, (branch), (expr))

static std::string GetBridgeDir() {
    return g_bridgeDir;
}

// ===================== JNI HELPERS =====================
jobject GetGameClassLoader(JNIEnv* env) {
    jclass cThread = env->FindClass("java/lang/Thread");
    jmethodID mGetAll = env->GetStaticMethodID(cThread, "getAllStackTraces", "()Ljava/util/Map;");
    jobject map = env->CallStaticObjectMethod(cThread, mGetAll);
    jclass cMap = env->FindClass("java/util/Map");
    jobject set = env->CallObjectMethod(map, env->GetMethodID(cMap, "keySet", "()Ljava/util/Set;"));
    jclass cSet = env->FindClass("java/util/Set");
    jobjectArray threads = (jobjectArray)env->CallObjectMethod(set, env->GetMethodID(cSet, "toArray", "()[Ljava/lang/Object;"));
    jsize count = env->GetArrayLength(threads);
    jmethodID mName = env->GetMethodID(cThread, "getName", "()Ljava/lang/String;");
    jmethodID mGetCL = env->GetMethodID(cThread, "getContextClassLoader", "()Ljava/lang/ClassLoader;");
    for (int i = 0; i < count; i++) {
        jobject t = env->GetObjectArrayElement(threads, i);
        jstring jn = (jstring)env->CallObjectMethod(t, mName);
        const char* cn = env->GetStringUTFChars(jn, nullptr);
        bool isClient = strstr(cn, "Client thread") != nullptr;
        env->ReleaseStringUTFChars(jn, cn);
        if (isClient) return env->CallObjectMethod(t, mGetCL);
    }
    return nullptr;
}

jobject EnsureGameClassLoader(JNIEnv* env) {
    if (!env) return nullptr;
    if (g_gameClassLoader) return g_gameClassLoader;

    jobject local = GetGameClassLoader(env);
    if (!local) return nullptr;

    g_gameClassLoader = env->NewGlobalRef(local);
    env->DeleteLocalRef(local);
    if (g_gameClassLoader) {
        Log("Cached game classloader");
    }
    return g_gameClassLoader;
}

std::string GetClassNameFromClass(JNIEnv* env, jclass cls) {
    if (!env || !cls) return "";
    jclass cClass = env->FindClass("java/lang/Class");
    if (!cClass) { if (env->ExceptionCheck()) env->ExceptionClear(); return ""; }
    jmethodID m = env->GetMethodID(cClass, "getName", "()Ljava/lang/String;");
    if (!m) { env->DeleteLocalRef(cClass); if (env->ExceptionCheck()) env->ExceptionClear(); return ""; }
    jstring jn = (jstring)env->CallObjectMethod(cls, m);
    env->DeleteLocalRef(cClass);
    if (!jn) { if (env->ExceptionCheck()) env->ExceptionClear(); return ""; }
    const char* cn = env->GetStringUTFChars(jn, nullptr);
    std::string r = cn ? cn : "";
    if (cn) env->ReleaseStringUTFChars(jn, cn);
    env->DeleteLocalRef(jn);
    return r;
}

jclass LoadClassWithLoader(JNIEnv* env, jobject cl, const char* name) {
    jclass cCL = env->FindClass("java/lang/ClassLoader");
    jmethodID m = env->GetMethodID(cCL, "loadClass", "(Ljava/lang/String;)Ljava/lang/Class;");
    // name may arrive as the MCP spelling, as the notch one, or already as the
    // name discovery read back; TranslateClass leaves the last two alone.
    std::string dn = calamus189::TranslateClass(name);
    std::replace(dn.begin(), dn.end(), '/', '.');
    jstring jdn = env->NewStringUTF(dn.c_str());
    jclass cls = (jclass)env->CallObjectMethod(cl, m, jdn);
    env->DeleteLocalRef(jdn);
    env->DeleteLocalRef(cCL);
    if (env->ExceptionCheck()) { env->ExceptionClear(); return nullptr; }
    return cls;
}

// Resolve the session helper as soon as the game loader is known, instead of on the
// first account command, and hand it the names this client really uses.
// Never sleeps and never runs on the render thread; an unready loader leaves the
// helper unloaded and the socket-thread load retries later.
static void WarmLoadSessionHelper(JNIEnv* env, jobject gcl, const std::string& mcName) {
    if (!env || !gcl) return;

    jvmtiEnv* jvmti = nullptr;
    if (!g_jvm || g_jvm->GetEnv(reinterpret_cast<void**>(&jvmti), JVMTI_VERSION_1_2) != JNI_OK)
        jvmti = nullptr;

    // Define the helper into the loader that defined Minecraft. EnsureGameClassLoader()
    // hands out the "Client thread" context loader, which a launcher, a mod or a
    // wrapper can replace with one that cannot see the game classes - the helper then
    // cannot resolve Minecraft at all. The reference ranks the game class's own loader
    // first for the same reason (lunar-cookies DiscoverClassLoaderCandidates, tier 0).
    jobject preferred = nullptr;
    if (!SessionHelperBridge::IsLoaded() && jvmti) {
        preferred = ClassHints::FindGameClassLoader(env, jvmti);
    }
    jobject loader = preferred ? preferred : gcl;
    const bool loaded = AccountCommandRouter::LoadHelper(
        env, loader, mcName.empty() ? nullptr : mcName.c_str());
    if (preferred) env->DeleteLocalRef(preferred);
    if (!loaded) return;

    // Probing a guess list for the connect path only works when the client happens to
    // spell it the MCP way: on a 1.8.9 notch client (ave/avm/awz/bdd/bde) none of the
    // names load, the helper falls back to its own list, and a wrong or missing connect
    // class is what the join path is then built from. The reference implementation
    // (lunar-cookies Bridge/bridge.cpp, DiscoverClassHints) scans the loaded classes
    // instead and hands the helper the exact runtime names - the notch ones included.
    //
    // hint()/hintConnect() are static synchronized, so ClassHints::Install() pushes the
    // names once and skips both the loaded-class scan and the call on every later pass:
    // a remap never waits on the helper monitor, and ClassHints::Reset() re-arms it after
    // the teardown that unloaded the helper.
    if (jvmti) ClassHints::Install(env, jvmti);
}

// ===================== CLASS DISCOVERY =====================

// ===================== MAPPING GENERATION =====================
// A 1.8.9 client ships in one of three mapping generations, and the candidate
// lists throughout this file name members in the first two:
//   * Notch        ave/ave-h            (vanilla obfuscation)
//   * MCP / SRG    Minecraft, field_71439_g, thePlayer   (Forge, MCP, Lunar, Badlion)
//   * Calamus gen2 net/minecraft/unmapped/C_<hash>, f_<hash>, m_<hash>  (Ornithe)
// Nothing in a Calamus gen2 client matches an MCP or Notch candidate, so every
// lookup in this file would miss. Deciding the generation once, before the first
// member lookup, is what lets jni_core/lookup.h rewrite each candidate in place:
// the rest of the file keeps its MCP spellings unchanged.
//
// Gen1 (net/minecraft/C_<hash>) is a different hash space that this build has no
// table for; it is recognised only so the failure is reported once instead of
// being retried forever.
static bool g_calamusGen1Unsupported = false;

// Minecraft keeps its real name under gen2, so the class name cannot separate the
// generations. Its singleton field can: gen2 gives the singleton the hash
// f_33079084, and no Notch, MCP or SRG client spells a field that way.
static bool HasCalamusGen2Member(JNIEnv* env, jclass mcClass) {
    jfieldID probe = lc::StaticFieldID(env, mcClass, "f_33079084",
                                           "Lnet/minecraft/client/Minecraft;");
    if (env->ExceptionCheck()) env->ExceptionClear();
    return probe != nullptr;
}

static bool DetectCalamusGen2(JNIEnv* env, jvmtiEnv* jvmti, jclass mcClass,
                              jclass* classes, jint classCount) {
    if (calamus189::Active()) return true;

    bool gen2 = false;
    bool gen1 = false;
    for (jint i = 0; jvmti && i < classCount && !gen2; ++i) {
        if (env->ExceptionCheck()) { env->ExceptionClear(); continue; }
        char* signature = nullptr;
        if (jvmti->GetClassSignature(classes[i], &signature, nullptr) != JVMTI_ERROR_NONE
                || !signature) {
            continue;
        }
        if (std::strstr(signature, "net/minecraft/unmapped/C_")) {
            gen2 = true;
        } else if (std::strstr(signature, "net/minecraft/C_")) {
            gen1 = true;
        }
        jvmti->Deallocate(reinterpret_cast<unsigned char*>(signature));
    }

    if (!gen2 && mcClass && HasCalamusGen2Member(env, mcClass)) gen2 = true;

    if (gen2) {
        calamus189::SetActive(true);
        Log("Mapping generation: Calamus gen2 (Ornithe 1.8.9 intermediary). Every class,"
            " field and method name is rewritten to its unmapped/f_/m_ hash before lookup.");
        return true;
    }
    if (gen1) {
        g_calamusGen1Unsupported = true;
        Log("Mapping generation: Calamus gen1 (net/minecraft/C_<hash>). This build carries"
            " only the gen2 table, so the game classes and members cannot be resolved."
            " Discovery will not retry; relaunch with a gen2 or a notch/MCP 1.8.9 client.");
        return false;
    }
    Log("Mapping generation: notch/MCP/SRG (no Calamus markers present).");
    return false;
}

bool DiscoverMappings(JNIEnv* env) {
    TRACE_PATH("enter");
    ResetFightStatusState18();
    Log("Starting dynamic class discovery...");
    jvmtiEnv* jvmti = nullptr;
    bool jvmtiReady = TRACE_IF("jvmtiReady", (g_jvm->GetEnv((void**)&jvmti, JVMTI_VERSION_1_2) == JNI_OK && jvmti));
    if (!jvmtiReady) {
        Log("ERROR: Failed to get JVMTI"); return false;
    }
    jint classCount = 0; jclass* classes = nullptr;
    jvmti->GetLoadedClasses(&classCount, &classes);
    Log("Loaded classes: " + std::to_string(classCount));

    jobject gcl = EnsureGameClassLoader(env);
    TRACE_BRANCH("gameClassLoaderAvailable", gcl != nullptr);
    if (!gcl) { Log("ERROR: No game classloader"); return false; }

    jclass cClass = env->FindClass("java/lang/Class");
    jmethodID mGetName = env->GetMethodID(cClass, "getName", "()Ljava/lang/String;");
    jmethodID mGetFields = env->GetMethodID(cClass, "getDeclaredFields", "()[Ljava/lang/reflect/Field;");
    jmethodID mGetMethods = env->GetMethodID(cClass, "getDeclaredMethods", "()[Ljava/lang/reflect/Method;");
    jmethodID mGetSuper = env->GetMethodID(cClass, "getSuperclass", "()Ljava/lang/Class;");
    
    jclass cField = env->FindClass("java/lang/reflect/Field");
    jmethodID mFType = env->GetMethodID(cField, "getType", "()Ljava/lang/Class;");
    jmethodID mFName = env->GetMethodID(cField, "getName", "()Ljava/lang/String;");
    jmethodID mFMod = env->GetMethodID(cField, "getModifiers", "()I");
    
    jclass cMethod = env->FindClass("java/lang/reflect/Method");
    jmethodID mMName = env->GetMethodID(cMethod, "getName", "()Ljava/lang/String;");
    jmethodID mMRet = env->GetMethodID(cMethod, "getReturnType", "()Ljava/lang/Class;");
    jmethodID mMParams = env->GetMethodID(cMethod, "getParameterTypes", "()[Ljava/lang/Class;");
    jmethodID mMMod = env->GetMethodID(cMethod, "getModifiers", "()I");
    
    jclass cMod = env->FindClass("java/lang/reflect/Modifier");
    jmethodID mIsStatic = env->GetStaticMethodID(cMod, "isStatic", "(I)Z");

    // Try known names first
    jclass mcClass = nullptr;
    std::string mcName;
    const char* known[] = {"net.minecraft.client.Minecraft", nullptr};
    for (int i = 0; known[i]; i++) {
        jclass c = LoadClassWithLoader(env, gcl, known[i]);
        TRACE_BRANCH("mcLookupKnownNameHit", c != nullptr);
        if (c) { mcClass = c; mcName = known[i]; TRACE_VALUE("mcClassSource", "known-name"); Log("Found MC by name: " + mcName); break; }
    }

    // Scan for singleton pattern
    TRACE_BRANCH("needSingletonScanForMcClass", mcClass == nullptr);
    if (!mcClass) {
        TRACE_PATH("scan-for-mc-singleton");
        for (int i = 0; i < classCount; i++) {
            jclass cls = classes[i];
            if (env->ExceptionCheck()) { env->ExceptionClear(); continue; }
            jstring jn = (jstring)env->CallObjectMethod(cls, mGetName);
            if (!jn || env->ExceptionCheck()) { env->ExceptionClear(); continue; }
            const char* cn = env->GetStringUTFChars(jn, nullptr);
            std::string name = cn; env->ReleaseStringUTFChars(jn, cn);
            if (name.find("java.") == 0 || name.find("sun.") == 0 || name.find("javax.") == 0 ||
                name.find("com.sun.") == 0 || name.find("org.") == 0 || name.find("jdk.") == 0 ||
                name.find("com.google.") == 0 || name.find("io.") == 0 || name[0] == '[' ||
                name.find("MinecraftServer") != std::string::npos ||
                name.find(".server.") != std::string::npos) continue;

            jobjectArray fields = (jobjectArray)env->CallObjectMethod(cls, mGetFields);
            if (!fields || env->ExceptionCheck()) { env->ExceptionClear(); continue; }
            jsize fc = env->GetArrayLength(fields);
            bool hasSelf = false; int objCount = 0;
            for (int f = 0; f < fc; f++) {
                jobject fld = env->GetObjectArrayElement(fields, f);
                if (!fld) continue;
                jint mod = env->CallIntMethod(fld, mFMod);
                bool isS = env->CallStaticBooleanMethod(cMod, mIsStatic, mod);
                jclass ft = (jclass)env->CallObjectMethod(fld, mFType);
                if (!ft || env->ExceptionCheck()) { env->ExceptionClear(); continue; }
                std::string tn = GetClassNameFromClass(env, ft);
                if (isS && tn == name) hasSelf = true;
                if (!isS) objCount++;
            }
            if (hasSelf && objCount > 15) {
                mcClass = (jclass)env->NewGlobalRef(cls);
                mcName = name;
                TRACE_VALUE("mcClassSource", "singleton-scan");
                Log("Found MC class: " + name + " fields=" + std::to_string(objCount));
                break;
            }
        }
    }
    if (!mcClass) { Log("ERROR: MC class not found"); jvmti->Deallocate((unsigned char*)classes); return false; }

    // Before the first member lookup and before the helper is warmed up with class
    // hints, so both see the same answer about how this client spells its metadata.
    DetectCalamusGen2(env, jvmti, mcClass, classes, classCount);

    // Find singleton field
    jobjectArray mcFields = (jobjectArray)env->CallObjectMethod(mcClass, mGetFields);
    jsize mcFC = env->GetArrayLength(mcFields);
    jfieldID singletonField = nullptr;
    jmethodID singletonGetter = nullptr;
    std::string singletonGetterName;
    std::string playerType;

    for (int f = 0; f < mcFC; f++) {
        jobject fld = env->GetObjectArrayElement(mcFields, f);
        if (!fld) continue;
        jint mod = env->CallIntMethod(fld, mFMod);
        bool isS = env->CallStaticBooleanMethod(cMod, mIsStatic, mod);
        jclass ft = (jclass)env->CallObjectMethod(fld, mFType);
        if (!ft || env->ExceptionCheck()) { env->ExceptionClear(); continue; }
        std::string tn = GetClassNameFromClass(env, ft);
        jstring jfn = (jstring)env->CallObjectMethod(fld, mFName);
        const char* cfn = env->GetStringUTFChars(jfn, nullptr);
        std::string fn = cfn; env->ReleaseStringUTFChars(jfn, cfn);

        if (isS && tn == mcName) {
            std::string sig = "L" + mcName + ";"; std::replace(sig.begin(), sig.end(), '.', '/');
            singletonField = env->GetStaticFieldID(mcClass, fn.c_str(), sig.c_str());
            if (env->ExceptionCheck()) env->ExceptionClear();
            Log("Singleton: " + fn);
        }
    }

    // Some Lunar/Forge class-loader combinations expose the client singleton
    // through getMinecraft()/func_71410_x() instead of a self-typed static
    // field. Accept the stable names first, then a zero-argument static method
    // whose return type is the Minecraft class (the obfuscated method name).
    if (!singletonField) {
        const char* getterNames[] = {
            "getMinecraft", "func_71410_x", "getInstance", "instance", nullptr
        };
        std::string returnSig = "()L" + mcName + ";";
        std::replace(returnSig.begin(), returnSig.end(), '.', '/');
        for (int i = 0; getterNames[i] && !singletonGetter; ++i) {
            singletonGetter = env->GetStaticMethodID(mcClass, getterNames[i], returnSig.c_str());
            if (env->ExceptionCheck()) {
                env->ExceptionClear();
                singletonGetter = nullptr;
            } else if (singletonGetter) {
                singletonGetterName = getterNames[i];
            }
        }

        if (!singletonGetter) {
            jobjectArray methods = (jobjectArray)env->CallObjectMethod(mcClass, mGetMethods);
            if (methods && !env->ExceptionCheck()) {
                jsize methodCount = env->GetArrayLength(methods);
                for (jsize i = 0; i < methodCount && !singletonGetter; ++i) {
                    jobject method = env->GetObjectArrayElement(methods, i);
                    if (!method) continue;
                    jint mod = env->CallIntMethod(method, mMMod);
                    jclass ret = (jclass)env->CallObjectMethod(method, mMRet);
                    jobjectArray params = (jobjectArray)env->CallObjectMethod(method, mMParams);
                    if (env->ExceptionCheck()) {
                        env->ExceptionClear();
                        if (params) env->DeleteLocalRef(params);
                        if (ret) env->DeleteLocalRef(ret);
                        env->DeleteLocalRef(method);
                        continue;
                    }
                    const bool zeroArgs = params && env->GetArrayLength(params) == 0;
                    const bool returnsMinecraft = ret && GetClassNameFromClass(env, ret) == mcName;
                    jboolean isStatic = JNI_FALSE;
                    if (!env->ExceptionCheck()) {
                        isStatic = env->CallStaticBooleanMethod(cMod, mIsStatic, mod);
                        if (env->ExceptionCheck()) env->ExceptionClear();
                    }
                    if (isStatic == JNI_TRUE && zeroArgs && returnsMinecraft) {
                        jstring methodName = (jstring)env->CallObjectMethod(method, mMName);
                        if (methodName && !env->ExceptionCheck()) {
                            const char* utfName = env->GetStringUTFChars(methodName, nullptr);
                            singletonGetterName = utfName ? utfName : "";
                            if (utfName) env->ReleaseStringUTFChars(methodName, utfName);
                            singletonGetter = env->GetStaticMethodID(
                                mcClass, singletonGetterName.c_str(), returnSig.c_str());
                            if (env->ExceptionCheck()) {
                                env->ExceptionClear();
                                singletonGetter = nullptr;
                                singletonGetterName.clear();
                            }
                            env->DeleteLocalRef(methodName);
                        } else if (env->ExceptionCheck()) {
                            env->ExceptionClear();
                        }
                    }
                    if (params) env->DeleteLocalRef(params);
                    if (ret) env->DeleteLocalRef(ret);
                    env->DeleteLocalRef(method);
                }
                env->DeleteLocalRef(methods);
            } else if (env->ExceptionCheck()) {
                env->ExceptionClear();
            }
        }
        if (singletonGetter) Log("Singleton getter: " + singletonGetterName);
    }
    TRACE_BRANCH("singletonFieldResolved", singletonField != nullptr);
    TRACE_BRANCH("singletonGetterResolved", singletonGetter != nullptr);
    if (!singletonField && !singletonGetter) {
        Log("ERROR: No singleton field or getter");
        jvmti->Deallocate((unsigned char*)classes);
        return false;
    }

    jobject mcInst = singletonField
        ? env->GetStaticObjectField(mcClass, singletonField)
        : env->CallStaticObjectMethod(mcClass, singletonGetter);
    if (env->ExceptionCheck()) {
        env->ExceptionClear();
        mcInst = nullptr;
    }
    TRACE_BRANCH("mcInstanceAvailable", mcInst != nullptr);
    if (!mcInst) { Log("ERROR: MC null"); jvmti->Deallocate((unsigned char*)classes); return false; }
    Log("Got MC instance");

    // Find player & screen fields
    for (int f = 0; f < mcFC; f++) {
        jobject fld = env->GetObjectArrayElement(mcFields, f);
        if (!fld) continue;
        jint mod = env->CallIntMethod(fld, mFMod);
        if (env->CallStaticBooleanMethod(cMod, mIsStatic, mod)) continue;
        jclass ft = (jclass)env->CallObjectMethod(fld, mFType);
        if (!ft || env->ExceptionCheck()) { env->ExceptionClear(); continue; }
        std::string tn = GetClassNameFromClass(env, ft);
        jstring jfn = (jstring)env->CallObjectMethod(fld, mFName);
        const char* cfn = env->GetStringUTFChars(jfn, nullptr);
        std::string fn = cfn; env->ReleaseStringUTFChars(jfn, cfn);

        jclass walk = ft; int depth = 0;
        bool isPlayer = false, isScreen = false;
        while (walk && depth < 10) {
            jobjectArray methods = (jobjectArray)env->CallObjectMethod(walk, mGetMethods);
            if (methods && !env->ExceptionCheck()) {
                jsize mc2 = env->GetArrayLength(methods);
                for (int m2 = 0; m2 < mc2; m2++) {
                    jobject mth = env->GetObjectArrayElement(methods, m2);
                    if (!mth) continue;
                    jstring jmn = (jstring)env->CallObjectMethod(mth, mMName);
                    const char* cmn = env->GetStringUTFChars(jmn, nullptr);
                    jclass rt = (jclass)env->CallObjectMethod(mth, mMRet);
                    std::string rtn = rt ? GetClassNameFromClass(env, rt) : "";
                    // MatchesMemberName accepts the MCP spelling and, on a Calamus
                    // gen2 client, the m_<hash> the scan actually reads back.
                    if (calamus189::MatchesMemberName(cmn, "getHealth", "()F", true) && rtn == "float") isPlayer = true;
                    if (calamus189::MatchesMemberName(cmn, "drawScreen", "(IIF)V", true)
                            || calamus189::MatchesMemberName(cmn, "drawDefaultBackground", "()V", true)) isScreen = true;
                    env->ReleaseStringUTFChars(jmn, cmn);
                }
            }
            if (env->ExceptionCheck()) env->ExceptionClear();
            walk = (jclass)env->CallObjectMethod(walk, mGetSuper);
            if (env->ExceptionCheck()) { env->ExceptionClear(); break; }
            depth++;
        }
        if (isPlayer && !g_thePlayerField) {
            std::string sig = "L" + tn + ";"; std::replace(sig.begin(), sig.end(), '.', '/');
            g_thePlayerField = env->GetFieldID(mcClass, fn.c_str(), sig.c_str());
            if (env->ExceptionCheck()) env->ExceptionClear();
            playerType = tn;
            Log("Player field: " + fn + " type=" + tn);
        }
        if (isScreen && !g_currentScreenField) {
            std::string sig = "L" + tn + ";"; std::replace(sig.begin(), sig.end(), '.', '/');
            g_currentScreenField = env->GetFieldID(mcClass, fn.c_str(), sig.c_str());
            if (env->ExceptionCheck()) env->ExceptionClear();
            Log("Screen field: " + fn + " type=" + tn);
        }
    }

    // Forge production jars keep the 1.8.9 SRG names, so their player class
    // does not advertise the deobfuscated getHealth name used by the heuristic
    // above. Resolve the stable Minecraft fields directly before giving up.
    if (!g_thePlayerField) {
        g_thePlayerField = lc::FieldID(env, mcClass, "thePlayer", "Lnet/minecraft/client/entity/EntityPlayerSP;");
        if (!g_thePlayerField) {
            env->ExceptionClear();
            g_thePlayerField = lc::FieldID(env, mcClass, "field_71439_g", "Lnet/minecraft/client/entity/EntityPlayerSP;");
        }
        if (g_thePlayerField) {
            playerType = "net.minecraft.client.entity.EntityPlayerSP";
            Log("Player field: resolved direct 1.8.9/Forge mapping");
        } else {
            env->ExceptionClear();
        }
    }
    if (!g_currentScreenField) {
        g_currentScreenField = lc::FieldID(env, mcClass, "currentScreen", "Lnet/minecraft/client/gui/GuiScreen;");
        if (!g_currentScreenField) {
            env->ExceptionClear();
            g_currentScreenField = lc::FieldID(env, mcClass, "field_71462_r", "Lnet/minecraft/client/gui/GuiScreen;");
        }
        if (g_currentScreenField) {
            Log("Screen field: resolved direct 1.8.9/Forge mapping");
        } else {
            env->ExceptionClear();
        }
    }

    // Find getHealth and position fields on player hierarchy
    if (g_thePlayerField && !playerType.empty()) {
        TRACE_VALUE("playerType", playerType);
        jclass pc = LoadClassWithLoader(env, gcl, playerType.c_str());
        if (!pc) { std::string sn = playerType; std::replace(sn.begin(), sn.end(), '.', '/');
            pc = lc::FindClass(env, sn.c_str()); if (env->ExceptionCheck()) env->ExceptionClear(); }
        jclass wc = pc; int d = 0;
        while (wc && d < 10) {
            std::string wcn = GetClassNameFromClass(env, wc);
            if (!g_getHealthMethod) {
                jobjectArray ms = (jobjectArray)env->CallObjectMethod(wc, mGetMethods);
                if (ms && !env->ExceptionCheck()) {
                    jsize mc3 = env->GetArrayLength(ms);
                    for (int m3 = 0; m3 < mc3; m3++) {
                        jobject mt = env->GetObjectArrayElement(ms, m3);
                        if (!mt) continue;
                        jstring jmn = (jstring)env->CallObjectMethod(mt, mMName);
                        const char* cmn = env->GetStringUTFChars(jmn, nullptr);
                        jclass rt = (jclass)env->CallObjectMethod(mt, mMRet);
                        std::string rtn = rt ? GetClassNameFromClass(env, rt) : "";
                        jobjectArray ps = (jobjectArray)env->CallObjectMethod(mt, mMParams);
                        jsize pc2 = ps ? env->GetArrayLength(ps) : 0;
                        // The same method under three spellings: the MCP human name, the
                        // Forge SRG id, and - on a gen2 client - the m_<hash> the scan
                        // reads back. The SRG literal is not translated when Calamus is
                        // off, so it has to stay a separate check or Forge production
                        // clients lose getHealth.
                        if ((calamus189::MatchesMemberName(cmn, "getHealth", "()F", true)
                                || std::strcmp(cmn, "func_110143_aJ") == 0) && rtn == "float" && pc2 == 0) {
                            g_getHealthMethod = env->GetMethodID(wc, cmn, "()F");
                            if (env->ExceptionCheck()) env->ExceptionClear();
                            if (g_getHealthMethod) Log("getHealth() in " + wcn);
                        }
                        env->ReleaseStringUTFChars(jmn, cmn);
                    }
                }
                if (env->ExceptionCheck()) env->ExceptionClear();
            }
            if (!g_posXField || !g_posYField || !g_posZField) {
                // Prefer canonical field names (including inherited Entity fields) over reflection-order fallbacks.
                if (!g_absorptionMethodResolved && !g_getAbsorptionAmountMethod) {
                    g_getAbsorptionAmountMethod = env->GetMethodID(wc, "getAbsorptionAmount", "()F");
                    if (!g_getAbsorptionAmountMethod) {
                        env->ExceptionClear();
                        g_getAbsorptionAmountMethod = lc::MethodID(env, wc, "func_110139_bj", "()F");
                    }
                    if (!g_getAbsorptionAmountMethod) env->ExceptionClear();
                }
                if (!g_posXField) {
                    g_posXField = env->GetFieldID(wc, "posX", "D");
                    TRACE_BRANCH("posXDirectCanonicalHit", g_posXField != nullptr);
                    if (!g_posXField) {
                        env->ExceptionClear();
                        g_posXField = lc::FieldID(env, wc, "field_70165_t", "D");
                        TRACE_BRANCH("posXDirectObfHit", g_posXField != nullptr);
                    }
                    if (!g_posXField) env->ExceptionClear();
                    else Log("posX: resolved by direct lookup");
                }
                if (!g_posYField) {
                    g_posYField = env->GetFieldID(wc, "posY", "D");
                    TRACE_BRANCH("posYDirectCanonicalHit", g_posYField != nullptr);
                    if (!g_posYField) {
                        env->ExceptionClear();
                        g_posYField = lc::FieldID(env, wc, "field_70163_u", "D");
                        TRACE_BRANCH("posYDirectObfHit", g_posYField != nullptr);
                    }
                    if (!g_posYField) env->ExceptionClear();
                    else Log("posY: resolved by direct lookup");
                }
                if (!g_posZField) {
                    g_posZField = env->GetFieldID(wc, "posZ", "D");
                    TRACE_BRANCH("posZDirectCanonicalHit", g_posZField != nullptr);
                    if (!g_posZField) {
                        env->ExceptionClear();
                        g_posZField = lc::FieldID(env, wc, "field_70161_v", "D");
                        TRACE_BRANCH("posZDirectObfHit", g_posZField != nullptr);
                    }
                    if (!g_posZField) env->ExceptionClear();
                    else Log("posZ: resolved by direct lookup");
                }

                jobjectArray fs = (jobjectArray)env->CallObjectMethod(wc, mGetFields);
                if (fs && !env->ExceptionCheck()) {
                    jsize fc2 = env->GetArrayLength(fs);
                    for (int f2 = 0; f2 < fc2; f2++) {
                        jobject fl = env->GetObjectArrayElement(fs, f2);
                        if (!fl) continue;
                        jclass ftt = (jclass)env->CallObjectMethod(fl, mFType);
                        if (!ftt || env->ExceptionCheck()) { env->ExceptionClear(); continue; }
                        jint mod = env->CallIntMethod(fl, mFMod);
                        if (env->CallStaticBooleanMethod(cMod, mIsStatic, mod)) continue;
                        if (GetClassNameFromClass(env, ftt) == "double") {
                            jstring jfn = (jstring)env->CallObjectMethod(fl, mFName);
                            const char* cfn = env->GetStringUTFChars(jfn, nullptr);
                            std::string n = cfn ? cfn : "";
                            env->ReleaseStringUTFChars(jfn, cfn);

                            if (!g_posXField && (n == "posX" || n == "field_70165_t")) {
                                g_posXField = env->GetFieldID(wc, n.c_str(), "D");
                                if (env->ExceptionCheck()) { env->ExceptionClear(); g_posXField = nullptr; }
                                else Log("posX: " + n);
                            }
                            if (!g_posYField && (n == "posY" || n == "field_70163_u")) {
                                g_posYField = env->GetFieldID(wc, n.c_str(), "D");
                                if (env->ExceptionCheck()) { env->ExceptionClear(); g_posYField = nullptr; }
                                else Log("posY: " + n);
                            }
                            if (!g_posZField && (n == "posZ" || n == "field_70161_v")) {
                                g_posZField = env->GetFieldID(wc, n.c_str(), "D");
                                if (env->ExceptionCheck()) { env->ExceptionClear(); g_posZField = nullptr; }
                                else Log("posZ: " + n);
                            }
                        }
                        env->DeleteLocalRef(ftt);
                        env->DeleteLocalRef(fl);
                    }
                    env->DeleteLocalRef(fs);
                }
                if (env->ExceptionCheck()) env->ExceptionClear();
            }
            wc = (jclass)env->CallObjectMethod(wc, mGetSuper);
            if (env->ExceptionCheck()) { env->ExceptionClear(); break; }
            d++;
        }
    }

    // Find GuiChat class to use for native cursor release
    jclass chatClass = LoadClassWithLoader(env, gcl, "net.minecraft.client.gui.GuiChat");
    if (chatClass) {
        g_guiChatClass = (jclass)env->NewGlobalRef(chatClass);
        // GuiChat in 1.8.9 takes a default string
        g_guiChatConstructor = env->GetMethodID(chatClass, "<init>", "(Ljava/lang/String;)V");
        if (g_guiChatConstructor) {
             Log("Found GuiChat constructor");
        } else {
             Log("ERROR: Could not find GuiChat constructor (String)");
        }
    } else {
        Log("ERROR: Could not find GuiChat class");
    }

    // Find displayGuiScreen method in Minecraft
    if (mcClass) {
         // Scan methods for (Lnet/minecraft/client/gui/GuiScreen;)V
         // Name is usually displayGuiScreen or func_147108_a
         jobjectArray methods = (jobjectArray)env->CallObjectMethod(mcClass, mGetMethods);
         jsize mc2 = env->GetArrayLength(methods);
         for (int m2 = 0; m2 < mc2; m2++) {
             jobject mth = env->GetObjectArrayElement(methods, m2);
             if (!mth) continue;
             jstring jmn = (jstring)env->CallObjectMethod(mth, mMName);
             const char* cmn = env->GetStringUTFChars(jmn, nullptr);
             jstring jsig = (jstring)env->CallObjectMethod(mth, env->GetMethodID(cMethod, "toString", "()Ljava/lang/String;")); // Or scan params
             
             // Simpler: Just get it by name if possible, or mapping
             // Let's rely on standard names first
             env->ReleaseStringUTFChars(jmn, cmn);
         }
         
         // Try standard names
         g_displayGuiScreenMethod = lc::MethodID(env, mcClass, "displayGuiScreen", "(Lnet/minecraft/client/gui/GuiScreen;)V");
         if (!g_displayGuiScreenMethod) {
             g_displayGuiScreenMethod = lc::MethodID(env, mcClass, "func_147108_a", "(Lnet/minecraft/client/gui/GuiScreen;)V");
         }
         if (!g_displayGuiScreenMethod) {
             // Fallback: look for method taking GuiScreen
             // ... for now assume one of the above works or logging error
             Log("WARNING: Could not find displayGuiScreen method");
         } else {
             Log("Found displayGuiScreen method");
         }
    }

    g_mcClass = (jclass)env->NewGlobalRef(mcClass);
    g_mcInstance = env->NewGlobalRef(mcInst);
    {
        LockGuard lk(g_mcClassNameMutex);
        g_mcClassName = mcName;
    }
    WarmLoadSessionHelper(env, gcl, mcName);
    if (g_mcInstance && g_thePlayerField)
        ka_premotion::BindMcPlayerLookup(g_mcInstance, g_thePlayerField);
    
    // Nametags Discovery
    if (g_mcClass) {
         // Find theWorld
         jobjectArray fs = (jobjectArray)env->CallObjectMethod(g_mcClass, mGetFields);
         // Simplified search for WorldClient field
         jint worldCount = 0;
         jsize fc = env->GetArrayLength(fs);
         for(int i=0; i<fc; i++) {
             jobject f = env->GetObjectArrayElement(fs, i);
             if(!f) continue;
             jclass ft = (jclass)env->CallObjectMethod(f, mFType);
             std::string wtn = ft ? GetClassNameFromClass(env, ft) : "";
             if (calamus189::MatchesClass(wtn.c_str(), "net/minecraft/client/multiplayer/WorldClient")
                     || wtn.find("WorldClient") != std::string::npos) {
                  g_theWorldField = env->FromReflectedField(f);
                  Log("Found theWorld field");
                  break;
             }
         }
         if (!g_theWorldField) {
              g_theWorldField = lc::FieldID(env, mcClass, "theWorld", "Lnet/minecraft/client/multiplayer/WorldClient;");
              if (!g_theWorldField) g_theWorldField = lc::FieldID(env, mcClass, "field_71441_e", "Lnet/minecraft/client/multiplayer/WorldClient;");
         }
    }

    if (g_theWorldField && g_mcInstance) {
        jobject world = env->GetObjectField(g_mcInstance, g_theWorldField);
        if (world) {
             jclass worldClass = env->GetObjectClass(world);
             g_playerEntitiesField = env->GetFieldID(worldClass, "playerEntities", "Ljava/util/List;");
             if (!g_playerEntitiesField) {
                 env->ExceptionClear();
                 g_playerEntitiesField = lc::FieldID(env, worldClass, "field_73010_i", "Ljava/util/List;");
             }
             if (!g_playerEntitiesField) env->ExceptionClear();
             g_loadedTileEntityListField = env->GetFieldID(worldClass, "loadedTileEntityList", "Ljava/util/List;");
             if (!g_loadedTileEntityListField) {
                 env->ExceptionClear();
                 g_loadedTileEntityListField = lc::FieldID(env, worldClass, "field_147482_g", "Ljava/util/List;");
             }
             if (!g_loadedTileEntityListField) env->ExceptionClear();
              
             if (g_playerEntitiesField) Log("Found playerEntities field");
             if (g_loadedTileEntityListField) Log("Found loadedTileEntityList field");
             env->DeleteLocalRef(worldClass);
             env->DeleteLocalRef(world);
        }
    }

    jclass tileEntityClass = LoadClassWithLoader(env, gcl, "net/minecraft/tileentity/TileEntity");
    if (!tileEntityClass) {
        tileEntityClass = lc::FindClass(env, "net/minecraft/tileentity/TileEntity");
        if (env->ExceptionCheck()) env->ExceptionClear();
    }
    if (tileEntityClass) {
        g_tileEntityPosField = lc::FieldID(env, tileEntityClass, "pos", "Lnet/minecraft/util/BlockPos;");
        if (!g_tileEntityPosField) {
            env->ExceptionClear();
            g_tileEntityPosField = lc::FieldID(env, tileEntityClass, "field_174879_c", "Lnet/minecraft/util/BlockPos;");
        }
        if (!g_tileEntityPosField) env->ExceptionClear();
    }

    jclass blockPosClass = LoadClassWithLoader(env, gcl, "net/minecraft/util/BlockPos");
    if (!blockPosClass) {
        blockPosClass = lc::FindClass(env, "net/minecraft/util/BlockPos");
        if (env->ExceptionCheck()) env->ExceptionClear();
    }
    if (blockPosClass) {
        if (!g_blockPosClass) g_blockPosClass = (jclass)env->NewGlobalRef(blockPosClass);
        g_blockPosIntCtor = env->GetMethodID(blockPosClass, "<init>", "(III)V");
        if (!g_blockPosIntCtor) env->ExceptionClear();

        g_blockPosGetX = env->GetMethodID(blockPosClass, "getX", "()I");
        if (!g_blockPosGetX) { env->ExceptionClear(); g_blockPosGetX = lc::MethodID(env, blockPosClass, "func_177958_n", "()I"); }
        if (!g_blockPosGetX) env->ExceptionClear();

        g_blockPosGetY = env->GetMethodID(blockPosClass, "getY", "()I");
        if (!g_blockPosGetY) { env->ExceptionClear(); g_blockPosGetY = lc::MethodID(env, blockPosClass, "func_177956_o", "()I"); }
        if (!g_blockPosGetY) env->ExceptionClear();

        g_blockPosGetZ = env->GetMethodID(blockPosClass, "getZ", "()I");
        if (!g_blockPosGetZ) { env->ExceptionClear(); g_blockPosGetZ = lc::MethodID(env, blockPosClass, "func_177952_p", "()I"); }
        if (!g_blockPosGetZ) env->ExceptionClear();
    }

    jclass chestCls = LoadClassWithLoader(env, gcl, "net/minecraft/tileentity/TileEntityChest");
    if (!chestCls) chestCls = lc::FindClass(env, "net/minecraft/tileentity/TileEntityChest");
    if (chestCls && !env->ExceptionCheck()) g_tileEntityChestClass = (jclass)env->NewGlobalRef(chestCls);
    if (env->ExceptionCheck()) env->ExceptionClear();

    jclass enderChestCls = LoadClassWithLoader(env, gcl, "net/minecraft/tileentity/TileEntityEnderChest");
    if (!enderChestCls) enderChestCls = lc::FindClass(env, "net/minecraft/tileentity/TileEntityEnderChest");
    if (enderChestCls && !env->ExceptionCheck()) g_tileEntityEnderChestClass = (jclass)env->NewGlobalRef(enderChestCls);
    if (env->ExceptionCheck()) env->ExceptionClear();

    // Game Settings & FOV
    g_gameSettingsField = lc::FieldID(env, mcClass, "gameSettings", "Lnet/minecraft/client/settings/GameSettings;");
    if(!g_gameSettingsField) g_gameSettingsField = lc::FieldID(env, mcClass, "field_71474_y", "Lnet/minecraft/client/settings/GameSettings;");

    if (g_gameSettingsField) {
        jobject gs = env->GetObjectField(g_mcInstance, g_gameSettingsField);
        if (gs) {
            jclass gsClass = env->GetObjectClass(gs);
            g_fovSettingField = env->GetFieldID(gsClass, "fovSetting", "F");
            if (!g_fovSettingField) g_fovSettingField = lc::FieldID(env, gsClass, "field_74334_X", "F");
            if (g_fovSettingField) Log("Found fovSetting field");
            g_keyBindSneakField = lc::FieldID(env, gsClass, "keyBindSneak", "Lnet/minecraft/client/settings/KeyBinding;");
            if (!g_keyBindSneakField) {
                env->ExceptionClear();
                g_keyBindSneakField = lc::FieldID(env, gsClass, "field_74311_E", "Lnet/minecraft/client/settings/KeyBinding;");
            }
            if (!g_keyBindSneakField) env->ExceptionClear();
            else Log("Found keyBindSneak field");

            g_keyBindSprintField = lc::FieldID(env, gsClass, "keyBindSprint", "Lnet/minecraft/client/settings/KeyBinding;");
            if (!g_keyBindSprintField) {
                env->ExceptionClear();
                g_keyBindSprintField = lc::FieldID(env, gsClass, "field_151444_V", "Lnet/minecraft/client/settings/KeyBinding;");
            }
            if (!g_keyBindSprintField) env->ExceptionClear();
            else Log("Found keyBindSprint field");

            if (g_keyBindSneakField) {
                jobject sneakKey = env->GetObjectField(gs, g_keyBindSneakField);
                if (sneakKey && !env->ExceptionCheck()) {
                    jclass kbClass = env->GetObjectClass(sneakKey);
                    if (kbClass) {
                        if (!g_keyBindingClass) g_keyBindingClass = (jclass)env->NewGlobalRef(kbClass);
                        g_keyBindingGetKeyCodeMethod = env->GetMethodID(kbClass, "getKeyCode", "()I");
                        if (!g_keyBindingGetKeyCodeMethod) {
                            env->ExceptionClear();
                            g_keyBindingGetKeyCodeMethod = lc::MethodID(env, kbClass, "func_151463_i", "()I");
                        }
                        if (!g_keyBindingGetKeyCodeMethod) env->ExceptionClear();

                        g_keyBindingKeyCodeField = env->GetFieldID(kbClass, "keyCode", "I");
                        if (!g_keyBindingKeyCodeField) {
                            env->ExceptionClear();
                            g_keyBindingKeyCodeField = lc::FieldID(env, kbClass, "field_74512_d", "I");
                        }
                        if (!g_keyBindingKeyCodeField) env->ExceptionClear();

                        g_keyBindingSetKeyBindStateMethod = env->GetStaticMethodID(kbClass, "setKeyBindState", "(IZ)V");
                        if (!g_keyBindingSetKeyBindStateMethod) {
                            env->ExceptionClear();
                            g_keyBindingSetKeyBindStateMethod = lc::StaticMethodID(env, kbClass, "func_74510_a", "(IZ)V");
                        }
                        if (!g_keyBindingSetKeyBindStateMethod) env->ExceptionClear();

                        env->DeleteLocalRef(kbClass);
                    }
                    env->DeleteLocalRef(sneakKey);
                } else if (env->ExceptionCheck()) {
                    env->ExceptionClear();
                }
            }
            env->DeleteLocalRef(gsClass);
            env->DeleteLocalRef(gs);
        }
    }

    jclass keyboardClass = LoadClassWithLoader(env, gcl, "org.lwjgl.input.Keyboard");
    if (!keyboardClass) {
        keyboardClass = env->FindClass("org/lwjgl/input/Keyboard");
        if (env->ExceptionCheck()) env->ExceptionClear();
    }
    if (keyboardClass && !env->ExceptionCheck()) {
        g_lwjglKeyboardClass = (jclass)env->NewGlobalRef(keyboardClass);
        g_keyboardIsKeyDownMethod = env->GetStaticMethodID(keyboardClass, "isKeyDown", "(I)Z");
        if (!g_keyboardIsKeyDownMethod) env->ExceptionClear();
        env->DeleteLocalRef(keyboardClass);
    } else if (env->ExceptionCheck()) {
        env->ExceptionClear();
    }

    jclass mouseClass = LoadClassWithLoader(env, gcl, "org.lwjgl.input.Mouse");
    if (!mouseClass) {
        mouseClass = env->FindClass("org/lwjgl/input/Mouse");
        if (env->ExceptionCheck()) env->ExceptionClear();
    }
    if (mouseClass && !env->ExceptionCheck()) {
        g_lwjglMouseClass = (jclass)env->NewGlobalRef(mouseClass);
        g_mouseIsButtonDownMethod = env->GetStaticMethodID(mouseClass, "isButtonDown", "(I)Z");
        if (!g_mouseIsButtonDownMethod) env->ExceptionClear();
        env->DeleteLocalRef(mouseClass);
    } else if (env->ExceptionCheck()) {
        env->ExceptionClear();
    }

    // objectMouseOver
    if (mcClass) {
        g_objectMouseOverField = lc::FieldID(env, mcClass, "objectMouseOver", "Lnet/minecraft/util/MovingObjectPosition;");
        if (!g_objectMouseOverField) { env->ExceptionClear(); g_objectMouseOverField = lc::FieldID(env, mcClass, "field_71476_x", "Lnet/minecraft/util/MovingObjectPosition;"); }
        if (!g_objectMouseOverField) env->ExceptionClear();
        else Log("Found objectMouseOver field");

        g_leftClickCounterField = env->GetFieldID(mcClass, "leftClickCounter", "I");
        if (!g_leftClickCounterField) { env->ExceptionClear(); g_leftClickCounterField = lc::FieldID(env, mcClass, "field_71429_W", "I"); }
        if (!g_leftClickCounterField) Log("HitDelayFix: leftClickCounter mapping unavailable; module will remain idle.");
        else Log("HitDelayFix: found leftClickCounter field");

        g_rightClickDelayTimerField = env->GetFieldID(mcClass, "rightClickDelayTimer", "I");
        if (!g_rightClickDelayTimerField) { env->ExceptionClear(); g_rightClickDelayTimerField = lc::FieldID(env, mcClass, "field_71467_ac", "I"); }
        if (!g_rightClickDelayTimerField) { env->ExceptionClear(); g_rightClickDelayTimerField = env->GetFieldID(mcClass, "ap", "I"); }
        if (!g_rightClickDelayTimerField) env->ExceptionClear();
        else Log("FastPlace: found rightClickDelayTimer field");

        g_pointedEntityField = lc::FieldID(env, mcClass, "pointedEntity", "Lnet/minecraft/entity/Entity;");
        if (!g_pointedEntityField) { env->ExceptionClear(); g_pointedEntityField = lc::FieldID(env, mcClass, "field_147125_j", "Lnet/minecraft/entity/Entity;"); }
        if (!g_pointedEntityField) env->ExceptionClear();
        else Log("Found pointedEntity field");
    }

    jclass mopClass = LoadClassWithLoader(env, gcl, "net.minecraft.util.MovingObjectPosition");
    if (!mopClass) mopClass = lc::FindClass(env, "net/minecraft/util/MovingObjectPosition");
    if (mopClass && !env->ExceptionCheck()) {
        g_movingObjectPositionClass = (jclass)env->NewGlobalRef(mopClass);
        g_typeOfHitField = lc::FieldID(env, mopClass, "typeOfHit", "Lnet/minecraft/util/MovingObjectPosition$MovingObjectType;");
        if (!g_typeOfHitField) { env->ExceptionClear(); g_typeOfHitField = lc::FieldID(env, mopClass, "field_72313_a", "Lnet/minecraft/util/MovingObjectPosition$MovingObjectType;"); }
        if (!g_typeOfHitField) env->ExceptionClear();
        else Log("Found typeOfHit field");

        g_entityHitField = lc::FieldID(env, mopClass, "entityHit", "Lnet/minecraft/entity/Entity;");
        if (!g_entityHitField) { env->ExceptionClear(); g_entityHitField = lc::FieldID(env, mopClass, "field_72308_g", "Lnet/minecraft/entity/Entity;"); }
        if (!g_entityHitField) env->ExceptionClear();
        else Log("Found entityHit field");
    }
    if (env->ExceptionCheck()) env->ExceptionClear();

    if (mopClass && !g_movingObjectTypeClass) {
        jclass mopTypeLocal = LoadClassWithLoader(env, gcl, "net.minecraft.util.MovingObjectPosition$MovingObjectType");
        if (!mopTypeLocal) {
            mopTypeLocal = lc::FindClass(env, "net/minecraft/util/MovingObjectPosition$MovingObjectType");
            if (env->ExceptionCheck()) env->ExceptionClear();
        }
        if (mopTypeLocal && !env->ExceptionCheck()) {
            g_movingObjectTypeClass = (jclass)env->NewGlobalRef(mopTypeLocal);

            jfieldID entityConstField = lc::StaticFieldID(env, mopTypeLocal, "ENTITY", "Lnet/minecraft/util/MovingObjectPosition$MovingObjectType;");
            if (!entityConstField) {
                env->ExceptionClear();
                entityConstField = lc::StaticFieldID(env, mopTypeLocal, "field_72310_e", "Lnet/minecraft/util/MovingObjectPosition$MovingObjectType;");
            }
            if (entityConstField) {
                jobject entityConstLocal = env->GetStaticObjectField(mopTypeLocal, entityConstField);
                if (!env->ExceptionCheck() && entityConstLocal) {
                    g_mopEntityTypeConst = env->NewGlobalRef(entityConstLocal);
                    env->DeleteLocalRef(entityConstLocal);
                    Log("Found MovingObjectType.ENTITY constant");
                } else if (env->ExceptionCheck()) {
                    env->ExceptionClear();
                }
            } else {
                env->ExceptionClear();
            }

            env->DeleteLocalRef(mopTypeLocal);
        } else if (env->ExceptionCheck()) {
            env->ExceptionClear();
        }
    }
    
    jclass enumClass = env->FindClass("java/lang/Enum");
    if (enumClass) {
        g_enumNameMethod = env->GetMethodID(enumClass, "name", "()Ljava/lang/String;");
        env->DeleteLocalRef(enumClass);
    }





    if (!g_getRenderItemFromMcMethod) {
        g_getRenderItemFromMcMethod = lc::MethodID(env, mcClass, "getRenderItem", "()Lnet/minecraft/client/renderer/entity/RenderItem;");
        if (!g_getRenderItemFromMcMethod) {
            env->ExceptionClear();
            g_getRenderItemFromMcMethod = lc::MethodID(env, mcClass, "func_175599_af", "()Lnet/minecraft/client/renderer/entity/RenderItem;");
        }
        if (!g_getRenderItemFromMcMethod) env->ExceptionClear();
        else Log("Found Minecraft.getRenderItem");
    }

    if (!g_renderItemAndEffectIntoGUIMethod || !g_renderItemIntoGUIMethod) {
        jclass renderItemClass = LoadClassWithLoader(env, gcl, "net/minecraft/client/renderer/entity/RenderItem");
        if (!renderItemClass) renderItemClass = lc::FindClass(env, "net/minecraft/client/renderer/entity/RenderItem");
        if (renderItemClass && !env->ExceptionCheck()) {
            if (!g_renderItemAndEffectIntoGUIMethod) {
                g_renderItemAndEffectIntoGUIMethod = lc::MethodID(env, renderItemClass, "renderItemAndEffectIntoGUI", "(Lnet/minecraft/item/ItemStack;II)V");
                if (!g_renderItemAndEffectIntoGUIMethod) {
                    env->ExceptionClear();
                    g_renderItemAndEffectIntoGUIMethod = lc::MethodID(env, renderItemClass, "func_180450_b", "(Lnet/minecraft/item/ItemStack;II)V");
                }
                if (!g_renderItemAndEffectIntoGUIMethod) env->ExceptionClear();
                else Log("Found RenderItem.renderItemAndEffectIntoGUI");
            }
            if (!g_renderItemIntoGUIMethod) {
                g_renderItemIntoGUIMethod = lc::MethodID(env, renderItemClass, "renderItemIntoGUI", "(Lnet/minecraft/item/ItemStack;II)V");
                if (!g_renderItemIntoGUIMethod) {
                    env->ExceptionClear();
                    g_renderItemIntoGUIMethod = lc::MethodID(env, renderItemClass, "func_175042_a", "(Lnet/minecraft/item/ItemStack;II)V");
                }
                if (!g_renderItemIntoGUIMethod) env->ExceptionClear();
                else Log("Found RenderItem.renderItemIntoGUI");
            }
        }
        if (env->ExceptionCheck()) env->ExceptionClear();
    }

    // Find rotation fields on Player class (we already found g_posXField's class 'wc')
    // We need to find the class that has rotationYaw/Pitch. It is Entity.
    // 'wc' in previous loop was playerType or super.
    // Let's re-scan if we have playerType.
    // Check for ItemBlock class
    if (!g_itemBlockClass) {
        jclass ibClass = LoadClassWithLoader(env, gcl, "net.minecraft.item.ItemBlock");
        if (!ibClass) ibClass = lc::FindClass(env, "net/minecraft/item/ItemBlock");
        
        // Robust Scan: Find class extending Item that has a field of type Block
        if (!ibClass) {
             Log("ItemBlock not found by name, scanning...");
             // First find Item and Block classes
             jclass itemCls = LoadClassWithLoader(env, gcl, "net.minecraft.item.Item");
             if (!itemCls) itemCls = lc::FindClass(env, "net/minecraft/item/Item");
             jclass blockCls = LoadClassWithLoader(env, gcl, "net.minecraft.block.Block");
             if (!blockCls) blockCls = lc::FindClass(env, "net/minecraft/block/Block");

             if (itemCls && blockCls) {
                 for (int i = 0; i < classCount; i++) {
                     jclass cls = classes[i];
                     if (env->ExceptionCheck()) { env->ExceptionClear(); continue; }
                     
                     // Check superclass
                     jclass super = (jclass)env->CallObjectMethod(cls, mGetSuper);
                     if (!super || !env->IsSameObject(super, itemCls)) continue;

                     // Check fields for one of type Block
                     jobjectArray fs = (jobjectArray)env->CallObjectMethod(cls, mGetFields);
                     bool hasBlock = false;
                     jsize fc = fs ? env->GetArrayLength(fs) : 0;
                     for(int f=0; f<fc; f++) {
                          jobject fld = env->GetObjectArrayElement(fs, f);
                          jclass ft = (jclass)env->CallObjectMethod(fld, mFType);
                          if (ft && env->IsSameObject(ft, blockCls)) {
                              hasBlock = true;
                              break;
                          }
                     }
                     if (hasBlock) {
                         ibClass = cls;
                         Log("Found ItemBlock candidate by signature");
                         break;
                     }
                 }
             }
        }

        if (ibClass && !env->ExceptionCheck()) {
             g_itemBlockClass = (jclass)env->NewGlobalRef(ibClass);
             Log("Found ItemBlock class");
        }
        if (env->ExceptionCheck()) env->ExceptionClear();
    }

    if (!g_itemSwordClass) {
        jclass swordClass = LoadClassWithLoader(env, gcl, "net.minecraft.item.ItemSword");
        if (!swordClass) swordClass = lc::FindClass(env, "net/minecraft/item/ItemSword");
        if (swordClass && !env->ExceptionCheck()) {
            g_itemSwordClass = (jclass)env->NewGlobalRef(swordClass);
            Log("Found ItemSword class");
        }
        if (env->ExceptionCheck()) env->ExceptionClear();
    }

    if (!playerType.empty()) {
        jclass pc = LoadClassWithLoader(env, gcl, playerType.c_str());

        if (!pc) {
             std::string slashName = playerType;
             std::replace(slashName.begin(), slashName.end(), '.', '/');
             pc = env->FindClass(slashName.c_str()); 
        }
        if (!pc) Log("ERROR: Could not find class " + playerType);

        jclass wc = pc; int d = 0;
        while (wc && d < 10 && (!g_rotationYawField || !g_rotationPitchField || !g_getNameMethod || !g_getHeldItemMethod || !g_getTotalArmorValueMethod)) {
             std::string clsName = GetClassNameFromClass(env, wc);
             Log("Scanning hierarchy: " + clsName);

             if (!g_rotationYawField) {
                 g_rotationYawField = env->GetFieldID(wc, "rotationYaw", "F");
                 if(!g_rotationYawField) { env->ExceptionClear(); g_rotationYawField = lc::FieldID(env, wc, "field_70177_z", "F"); }
                 if(!g_rotationYawField) env->ExceptionClear();
                 else Log("Found rotationYaw in " + clsName);
             }
             if (!g_rotationPitchField) {
                 g_rotationPitchField = env->GetFieldID(wc, "rotationPitch", "F");
                 if(!g_rotationPitchField) { env->ExceptionClear(); g_rotationPitchField = lc::FieldID(env, wc, "field_70125_A", "F"); }
                 if(!g_rotationPitchField) env->ExceptionClear();
                 else Log("Found rotationPitch in " + clsName);
             }
             if (!g_getNameMethod) {
                 g_getNameMethod = lc::MethodID(env, wc, "getName", "()Ljava/lang/String;");
                 if(!g_getNameMethod) { env->ExceptionClear(); g_getNameMethod = lc::MethodID(env, wc, "func_70005_c_", "()Ljava/lang/String;"); }
                 if(!g_getNameMethod) env->ExceptionClear();
                 else Log("Found getName in " + clsName);
             }
             if (!g_getHeldItemMethod) {
                 g_getHeldItemMethod = lc::MethodID(env, wc, "getHeldItem", "()Lnet/minecraft/item/ItemStack;");
                 if(!g_getHeldItemMethod) { env->ExceptionClear(); g_getHeldItemMethod = lc::MethodID(env, wc, "func_70694_bm", "()Lnet/minecraft/item/ItemStack;"); }
                 if(!g_getHeldItemMethod) env->ExceptionClear();
                 else Log("Found getHeldItem in " + clsName);
             }
             if (!g_getTotalArmorValueMethod) {
                 g_getTotalArmorValueMethod = env->GetMethodID(wc, "getTotalArmorValue", "()I");
                 if(!g_getTotalArmorValueMethod) { env->ExceptionClear(); g_getTotalArmorValueMethod = lc::MethodID(env, wc, "func_70658_aO", "()I"); }
                 if(!g_getTotalArmorValueMethod) env->ExceptionClear();
                 else Log("Found getTotalArmorValue in " + clsName);
             }

             // Last Tick Pos for Interpolation
             if (!g_lastTickPosXField) {
                 g_lastTickPosXField = env->GetFieldID(wc, "lastTickPosX", "D");
                 if(!g_lastTickPosXField) { env->ExceptionClear(); g_lastTickPosXField = lc::FieldID(env, wc, "field_70142_S", "D"); }
                 if(!g_lastTickPosXField) { env->ExceptionClear(); g_lastTickPosXField = env->GetFieldID(wc, "prevPosX", "D"); }
                 if(g_lastTickPosXField) Log("Found lastTickPosX");
                 else env->ExceptionClear();
             }
             if (!g_lastTickPosYField) {
                 g_lastTickPosYField = env->GetFieldID(wc, "lastTickPosY", "D");
                 if(!g_lastTickPosYField) { env->ExceptionClear(); g_lastTickPosYField = lc::FieldID(env, wc, "field_70137_T", "D"); }
                 if(!g_lastTickPosYField) { env->ExceptionClear(); g_lastTickPosYField = env->GetFieldID(wc, "prevPosY", "D"); }
                 if(g_lastTickPosYField) Log("Found lastTickPosY");
                 else env->ExceptionClear();
             }
             if (!g_lastTickPosZField) {
                 g_lastTickPosZField = env->GetFieldID(wc, "lastTickPosZ", "D");
                 if(!g_lastTickPosZField) { env->ExceptionClear(); g_lastTickPosZField = lc::FieldID(env, wc, "field_70136_U", "D"); }
                 if(!g_lastTickPosZField) { env->ExceptionClear(); g_lastTickPosZField = env->GetFieldID(wc, "prevPosZ", "D"); }
                 if(g_lastTickPosZField) Log("Found lastTickPosZ");
                 else env->ExceptionClear();
             }

             wc = (jclass)env->CallObjectMethod(wc, mGetSuper);
             d++;
        }
        
        // Find Inventory
        if (g_thePlayerField) {
             // We need to look at EntityPlayer (superclass of EntityPlayerSP)
             // But we can just scan fields of the player object instance's class hierarchy again
             // or assume it's "inventory" / "field_71071_by"
             
             // Quick scan on player class for InventoryPlayer
             if (!g_inventoryField) {
                  jobject pObj = env->GetObjectField(g_mcInstance, g_thePlayerField);
                  if (pObj) {
                       jclass pClass = env->GetObjectClass(pObj);
                       jclass w = pClass; int depth = 0;
                       while (w && depth < 5) {
                            jobjectArray fs = (jobjectArray)env->CallObjectMethod(w, mGetFields);
                            jsize fc = fs ? env->GetArrayLength(fs) : 0;
                            for (int i=0; i<fc; i++) {
                                 jobject f = env->GetObjectArrayElement(fs, i);
                                 jclass ft = (jclass)env->CallObjectMethod(f, mFType);
                                 std::string ftn = ft ? GetClassNameFromClass(env, ft) : "";
                                 // A gen2 client names the type net.minecraft.unmapped.C_87542771,
                                 // which carries no "InventoryPlayer" to find: the substring alone
                                 // leaves g_inventoryField null and every consumer of it degrades.
                                 if (calamus189::MatchesClass(ftn.c_str(), "net/minecraft/entity/player/InventoryPlayer")
                                         || ftn.find("InventoryPlayer") != std::string::npos) {
                                      g_inventoryField = env->FromReflectedField(f);
                                      Log("Found inventory field in " + GetClassNameFromClass(env, w));
                                      break;
                                 }
                            }
                            if (g_inventoryField) break;
                            w = (jclass)env->CallObjectMethod(w, mGetSuper);
                            depth++;
                       }
                       env->DeleteLocalRef(pObj);
                  }
                  
                  if (!g_inventoryField) {
                       // Try Common names if reflection failed (e.g. if we didn't have instance yet?)
                       // Actually we have g_mcInstance, so we should be good.
                       // Fallback
                  }
             }

             if (g_inventoryField && !g_getCurrentItemMethod) {
                  jobject pObj = env->GetObjectField(g_mcInstance, g_thePlayerField);
                  if (!env->ExceptionCheck() && pObj) {
                      jobject invObj = env->GetObjectField(pObj, g_inventoryField);
                      if (!env->ExceptionCheck() && invObj) {
                          jclass invClass = env->GetObjectClass(invObj);
                          if (invClass) {
                              g_getCurrentItemMethod = lc::MethodID(env, invClass, "getCurrentItem", "()Lnet/minecraft/item/ItemStack;");
                              if (!g_getCurrentItemMethod) {
                                  env->ExceptionClear();
                                  g_getCurrentItemMethod = lc::MethodID(env, invClass, "func_70448_g", "()Lnet/minecraft/item/ItemStack;");
                              }
                              if (!g_getCurrentItemMethod) env->ExceptionClear();
                              else Log("Found InventoryPlayer.getCurrentItem");
                              env->DeleteLocalRef(invClass);
                          } else if (env->ExceptionCheck()) {
                              env->ExceptionClear();
                          }
                          env->DeleteLocalRef(invObj);
                      } else if (env->ExceptionCheck()) {
                          env->ExceptionClear();
                      }
                      env->DeleteLocalRef(pObj);
                  } else if (env->ExceptionCheck()) {
                      env->ExceptionClear();
                  }
             }
        }
    }

    // Timer Discovery
    if (g_mcClass) {
        g_timerField = lc::FieldID(env, g_mcClass, "timer", "Lnet/minecraft/util/Timer;");
        if (!g_timerField) { env->ExceptionClear(); g_timerField = lc::FieldID(env, g_mcClass, "field_71428_T", "Lnet/minecraft/util/Timer;"); }
        if (!g_timerField) env->ExceptionClear();
        
        if (g_timerField) {
             Log("Found timer field");
             jobject timerObj = env->GetObjectField(g_mcInstance, g_timerField);
             if (timerObj) {
                 jclass timerClass = env->GetObjectClass(timerObj);
                 g_renderPartialTicksField = env->GetFieldID(timerClass, "renderPartialTicks", "F");
                 if (!g_renderPartialTicksField) { env->ExceptionClear(); g_renderPartialTicksField = lc::FieldID(env, timerClass, "field_74281_c", "F"); }
                 if (!g_renderPartialTicksField) { env->ExceptionClear(); g_renderPartialTicksField = env->GetFieldID(timerClass, "elapsedPartialTicks", "F"); }
                 
                 if (g_renderPartialTicksField) Log("Found renderPartialTicks");
                 else { Log("ERROR: Could not find renderPartialTicks"); env->ExceptionClear(); }
                 
                 env->DeleteLocalRef(timerClass);
                 env->DeleteLocalRef(timerObj);
             }
        } else {
             Log("ERROR: Could not find timer field in Minecraft");
        }
    }

    // ActiveRenderInfo Discovery (Dynamic)
    jclass ariClass = LoadClassWithLoader(env, gcl, "net.minecraft.client.renderer.ActiveRenderInfo");
    if (!ariClass) {
        ariClass = lc::FindClass(env, "net/minecraft/client/renderer/ActiveRenderInfo");
        if (env->ExceptionCheck()) env->ExceptionClear();
    }
    if (ariClass) {
        g_activeRenderInfoClass = (jclass)env->NewGlobalRef(ariClass);
        TRACE_BRANCH("activeRenderInfoCanonicalFindClassHit", true);
        Log("Found ActiveRenderInfo class: net.minecraft.client.renderer.ActiveRenderInfo");
    } else {
        Log("ActiveRenderInfo not found by name, scanning classes...");
        TRACE_PATH("scan-for-active-render-info");
        for (int i = 0; i < classCount; i++) {
            jclass cls = classes[i];
            if (env->ExceptionCheck()) { env->ExceptionClear(); continue; }
            
            // Check static fields signature: 3 FloatBuffers, 1 IntBuffer
            jobjectArray fs = (jobjectArray)env->CallObjectMethod(cls, mGetFields);
            if (!fs || env->ExceptionCheck()) { env->ExceptionClear(); continue; }
            
            int fbCount = 0;
            int ibCount = 0;
            jsize fc = env->GetArrayLength(fs);
            for (int f = 0; f < fc; f++) {
                 jobject fld = env->GetObjectArrayElement(fs, f);
                 if (!fld) continue;
                 jint mod = env->CallIntMethod(fld, mFMod);
                 if (!env->CallStaticBooleanMethod(cMod, mIsStatic, mod)) continue; // Must be static
                 
                 jclass ft = (jclass)env->CallObjectMethod(fld, mFType);
                 if (!ft) continue;
                 std::string ftn = GetClassNameFromClass(env, ft);
                 if (ftn == "java.nio.FloatBuffer") fbCount++;
                 else if (ftn == "java.nio.IntBuffer") ibCount++;
            }
            
            if (fbCount >= 2 && ibCount >= 1) { // At least 2 FB (ModelView, Projection) and 1 IB (Viewport)
                 jstring jn = (jstring)env->CallObjectMethod(cls, mGetName);
                 const char* cn = env->GetStringUTFChars(jn, nullptr);
                 Log("Found ActiveRenderInfo candidate: " + std::string(cn));
                 g_activeRenderInfoClass = (jclass)env->NewGlobalRef(cls);
                 env->ReleaseStringUTFChars(jn, cn);
                 break;
            }
        }
    }

    if (g_activeRenderInfoClass) {
        g_modelViewField = env->GetStaticFieldID(g_activeRenderInfoClass, "MODELVIEW", "Ljava/nio/FloatBuffer;");
        if (!g_modelViewField) {
            env->ExceptionClear();
            g_modelViewField = lc::StaticFieldID(env, g_activeRenderInfoClass, "field_178812_b", "Ljava/nio/FloatBuffer;");
        }
        TRACE_BRANCH("modelViewCanonicalHit", g_modelViewField != nullptr);
        if (!g_modelViewField) env->ExceptionClear();
        
        g_projectionField = env->GetStaticFieldID(g_activeRenderInfoClass, "PROJECTION", "Ljava/nio/FloatBuffer;");
        if (!g_projectionField) {
            env->ExceptionClear();
            g_projectionField = lc::StaticFieldID(env, g_activeRenderInfoClass, "field_178813_c", "Ljava/nio/FloatBuffer;");
        }
        TRACE_BRANCH("projectionCanonicalHit", g_projectionField != nullptr);
        if (!g_projectionField) env->ExceptionClear();
        
        if (!g_modelViewField || !g_projectionField) {
             TRACE_PATH("scan-for-model-projection-fallback");
             Log("Scanning fields for ModelView/Projection fallback...");
             jobjectArray fs = (jobjectArray)env->CallObjectMethod(g_activeRenderInfoClass, mGetFields);
             jsize fc = env->GetArrayLength(fs);
             int fbIdx = 0;
             for (int f = 0; f < fc; f++) {
                 jobject fld = env->GetObjectArrayElement(fs, f);
                 jint mod = env->CallIntMethod(fld, mFMod);
                 if (!env->CallStaticBooleanMethod(cMod, mIsStatic, mod)) continue;
                 
                 jclass ft = (jclass)env->CallObjectMethod(fld, mFType);
                 if (GetClassNameFromClass(env, ft) == "java.nio.FloatBuffer") {
                      if (fbIdx == 0) {
                           g_modelViewField = env->FromReflectedField(fld);
                           Log("Assumed MODELVIEW (idx 0)");
                      } else if (fbIdx == 1) {
                           g_projectionField = env->FromReflectedField(fld);
                           Log("Assumed PROJECTION (idx 1)");
                      }
                      fbIdx++;
                 }
             }
        }

        if (g_modelViewField && g_projectionField) Log("Found OpenGL Matrix fields");
        else Log("ERROR: Could not find OpenGL Matrix fields");
    } else {
        Log("ERROR: Could not find ActiveRenderInfo class");
        env->ExceptionClear();
    }
    
    // FloatBuffer helper
    jclass floatBufferClass = env->FindClass("java/nio/FloatBuffer");
    if (floatBufferClass) {
        g_floatBufferGet = env->GetMethodID(floatBufferClass, "get", "(I)F");
        env->DeleteLocalRef(floatBufferClass);
    }

    // RenderManager Discovery
    if (g_mcClass) {
        g_renderManagerField = lc::FieldID(env, g_mcClass, "renderManager", "Lnet/minecraft/client/renderer/entity/RenderManager;");
        if (!g_renderManagerField) { env->ExceptionClear(); g_renderManagerField = lc::FieldID(env, g_mcClass, "field_175616_W", "Lnet/minecraft/client/renderer/entity/RenderManager;"); }
        if (!g_renderManagerField) env->ExceptionClear();

        if (g_renderManagerField) {
             Log("Found renderManager field");
             jobject rmObj = env->GetObjectField(g_mcInstance, g_renderManagerField);
             if (rmObj) {
                 jclass rmClass = env->GetObjectClass(rmObj);
                 
                 g_viewerPosXField = env->GetFieldID(rmClass, "viewerPosX", "D");
                 if (!g_viewerPosXField) { env->ExceptionClear(); g_viewerPosXField = lc::FieldID(env, rmClass, "field_78725_b", "D"); } // o
                 if (!g_viewerPosXField) { env->ExceptionClear(); g_viewerPosXField = env->GetFieldID(rmClass, "o", "D"); }
                 
                 g_viewerPosYField = env->GetFieldID(rmClass, "viewerPosY", "D");
                 if (!g_viewerPosYField) { env->ExceptionClear(); g_viewerPosYField = lc::FieldID(env, rmClass, "field_78726_c", "D"); } // p
                 if (!g_viewerPosYField) { env->ExceptionClear(); g_viewerPosYField = env->GetFieldID(rmClass, "p", "D"); }

                 g_viewerPosZField = env->GetFieldID(rmClass, "viewerPosZ", "D");
                 if (!g_viewerPosZField) { env->ExceptionClear(); g_viewerPosZField = lc::FieldID(env, rmClass, "field_78723_d", "D"); } // q
                 if (!g_viewerPosZField) { env->ExceptionClear(); g_viewerPosZField = env->GetFieldID(rmClass, "q", "D"); }

                 if (g_viewerPosXField) Log("Found RenderManager viewerPos fields");
                 else Log("ERROR: Could not find RenderManager viewerPos fields");
                 
                 env->DeleteLocalRef(rmClass);
                 env->DeleteLocalRef(rmObj);
             }
        }
    }

    // List methods
    jclass listCls = env->FindClass("java/util/List");
    if (listCls) {
        g_listSizeMethod = env->GetMethodID(listCls, "size", "()I");
        g_listGetMethod = env->GetMethodID(listCls, "get", "(I)Ljava/lang/Object;");
        g_listClass = (jclass)env->NewGlobalRef(listCls);
    }

    jclass objectCls = env->FindClass("java/lang/Object");
    if (objectCls) {
        g_objectHashCodeMethod = env->GetMethodID(objectCls, "hashCode", "()I");
        env->DeleteLocalRef(objectCls);
    }

    g_mapped = (g_thePlayerField != nullptr);
    TRACE_BRANCH("mappedReady", g_mapped);
    Log("=== Mapping Report ===");
    Log("Player: " + std::string(g_thePlayerField ? "YES" : "NO"));
    Log("World: " + std::string(g_theWorldField ? "YES" : "NO"));
    Log("Entities: " + std::string(g_playerEntitiesField ? "YES" : "NO"));
    Log("TileEntities: " + std::string(g_loadedTileEntityListField ? "YES" : "NO"));
    Log("TilePos: " + std::string(g_tileEntityPosField ? "YES" : "NO"));
    Log("BlockPosXYZ: " + std::string((g_blockPosGetX && g_blockPosGetY && g_blockPosGetZ) ? "YES" : "NO"));
    Log("Yaw: " + std::string(g_rotationYawField ? "YES" : "NO"));
    Log("Pitch: " + std::string(g_rotationPitchField ? "YES" : "NO"));
    Log("Name: " + std::string(g_getNameMethod ? "YES" : "NO"));
    Log("Inventory: " + std::string(g_inventoryField ? "YES" : "NO"));
    Log("ItemBlock: " + std::string(g_itemBlockClass ? "YES" : "NO"));
    Log("CalamusGen2: " + std::string(calamus189::Active() ? "YES" : "NO"));
    Log("=== End Report ===");
    if (g_mcInstance && g_thePlayerField)
        ka_premotion::BindMcPlayerLookup(g_mcInstance, g_thePlayerField);
    jvmti->Deallocate((unsigned char*)classes);
    return g_mapped;
}

void TryResolveWorldMappings(JNIEnv* env) {
    TRACE_PATH("enter");
    bool prerequisites = (env && g_mcInstance && g_theWorldField);
    TRACE_BRANCH("prerequisitesMet", prerequisites);
    if (!prerequisites) return;
    bool alreadyResolved = (g_playerEntitiesField && g_loadedTileEntityListField);
    TRACE_BRANCH("alreadyResolved", alreadyResolved);
    if (alreadyResolved) return;

    jobject world = env->GetObjectField(g_mcInstance, g_theWorldField);
    TRACE_BRANCH("worldInstanceAvailable", world != nullptr);
    if (!world) {
        if (env->ExceptionCheck()) env->ExceptionClear();
        return;
    }

    jclass worldClass = env->GetObjectClass(world);
    if (worldClass) {
        if (!g_playerEntitiesField) {
            g_playerEntitiesField = env->GetFieldID(worldClass, "playerEntities", "Ljava/util/List;");
            TRACE_BRANCH("playerEntitiesCanonicalHit", g_playerEntitiesField != nullptr);
            if (!g_playerEntitiesField) {
                env->ExceptionClear();
                g_playerEntitiesField = lc::FieldID(env, worldClass, "field_73010_i", "Ljava/util/List;");
                TRACE_BRANCH("playerEntitiesSrgHit", g_playerEntitiesField != nullptr);
            }
            if (!g_playerEntitiesField) {
                env->ExceptionClear();
            } else {
                Log("Late-bound playerEntities field");
            }
        }

        if (!g_loadedTileEntityListField) {
            g_loadedTileEntityListField = env->GetFieldID(worldClass, "loadedTileEntityList", "Ljava/util/List;");
            TRACE_BRANCH("loadedTileEntityListCanonicalHit", g_loadedTileEntityListField != nullptr);
            if (!g_loadedTileEntityListField) {
                env->ExceptionClear();
                g_loadedTileEntityListField = lc::FieldID(env, worldClass, "field_147482_g", "Ljava/util/List;");
                TRACE_BRANCH("loadedTileEntityListSrgHit", g_loadedTileEntityListField != nullptr);
            }
            if (!g_loadedTileEntityListField) {
                env->ExceptionClear();
            } else {
                Log("Late-bound loadedTileEntityList field");
            }
        }

        if (!g_loadedEntityListField) {
            g_loadedEntityListField = env->GetFieldID(worldClass, "loadedEntityList", "Ljava/util/List;");
            if (!g_loadedEntityListField) {
                env->ExceptionClear();
                g_loadedEntityListField = lc::FieldID(env, worldClass, "field_72996_f", "Ljava/util/List;");
            }
            if (!g_loadedEntityListField) {
                env->ExceptionClear();
            } else {
                Log("Late-bound loadedEntityList field");
            }
        }

        env->DeleteLocalRef(worldClass);
    }
    env->DeleteLocalRef(world);
}

void TryResolveRenderMappings(JNIEnv* env, bool includeActionBarMappings = false) {
    TRACE_PATH("enter");
    TRACE_BRANCH("includeActionBarMappings", includeActionBarMappings);
    bool prerequisites = (env && g_mcInstance);
    TRACE_BRANCH("prerequisitesMet", prerequisites);
    if (!prerequisites) return;

    jobject gcl = EnsureGameClassLoader(env);

    // Prefer canonical ActiveRenderInfo by exact class name when it becomes loadable.
    {
        jclass canonicalAri = nullptr;
        if (gcl) {
            canonicalAri = LoadClassWithLoader(env, gcl, "net.minecraft.client.renderer.ActiveRenderInfo");
            TRACE_BRANCH("canonicalAriLoadClassHit", canonicalAri != nullptr);
        }
        if (!canonicalAri) {
            canonicalAri = lc::FindClass(env, "net/minecraft/client/renderer/ActiveRenderInfo");
            TRACE_BRANCH("canonicalAriFindClassHit", canonicalAri != nullptr);
            if (env->ExceptionCheck()) env->ExceptionClear();
        }

        if (canonicalAri) {
            bool replaceAri = (g_activeRenderInfoClass == nullptr)
                || (env->IsSameObject(g_activeRenderInfoClass, canonicalAri) != JNI_TRUE);
            TRACE_BRANCH("replaceActiveRenderInfoBinding", replaceAri);
            if (replaceAri) {
                std::string oldName = g_activeRenderInfoClass ? GetClassNameFromClass(env, g_activeRenderInfoClass) : "";
                std::string newName = GetClassNameFromClass(env, canonicalAri);
                if (g_activeRenderInfoClass) {
                    env->DeleteGlobalRef(g_activeRenderInfoClass);
                    g_activeRenderInfoClass = nullptr;
                }
                g_activeRenderInfoClass = (jclass)env->NewGlobalRef(canonicalAri);
                g_modelViewField = nullptr;
                g_projectionField = nullptr;
                if (!newName.empty()) {
                    Log(oldName.empty()
                        ? ("Late-bound ActiveRenderInfo class: " + newName)
                        : ("Rebound ActiveRenderInfo class: " + oldName + " -> " + newName));
                } else {
                    Log("Rebound ActiveRenderInfo class");
                }
            }
            env->DeleteLocalRef(canonicalAri);
        } else if (g_activeRenderInfoClass) {
            std::string boundName = GetClassNameFromClass(env, g_activeRenderInfoClass);
            if (boundName.find("net.optifine.shaders.Shaders") != std::string::npos) {
                if (!g_modelViewField || !g_projectionField) {
                    Log("WARNING: ActiveRenderInfo still bound to Shaders fallback; waiting for canonical class.");
                }
            }
        }
    }

    if (!g_activeRenderInfoClass) {
        TRACE_PATH("late-bind-active-render-info");
        jclass ariLocal = nullptr;
        if (gcl) {
            ariLocal = LoadClassWithLoader(env, gcl, "net.minecraft.client.renderer.ActiveRenderInfo");
            TRACE_BRANCH("lateBindAriLoadClassHit", ariLocal != nullptr);
        }
        if (!ariLocal) {
            ariLocal = lc::FindClass(env, "net/minecraft/client/renderer/ActiveRenderInfo");
            TRACE_BRANCH("lateBindAriFindClassHit", ariLocal != nullptr);
            if (env->ExceptionCheck()) env->ExceptionClear();
        }
        if (!ariLocal) {
            if (env->ExceptionCheck()) env->ExceptionClear();
        } else {
            g_activeRenderInfoClass = (jclass)env->NewGlobalRef(ariLocal);
            env->DeleteLocalRef(ariLocal);
            Log("Late-bound ActiveRenderInfo class");
        }
    }

    if (g_activeRenderInfoClass) {
        if (!g_modelViewField) {
            g_modelViewField = env->GetStaticFieldID(g_activeRenderInfoClass, "MODELVIEW", "Ljava/nio/FloatBuffer;");
            TRACE_BRANCH("lateBindModelViewCanonicalHit", g_modelViewField != nullptr);
            if (!g_modelViewField) {
                env->ExceptionClear();
            } else {
                Log("Late-bound MODELVIEW field");
            }
        }

        if (!g_projectionField) {
            g_projectionField = env->GetStaticFieldID(g_activeRenderInfoClass, "PROJECTION", "Ljava/nio/FloatBuffer;");
            TRACE_BRANCH("lateBindProjectionCanonicalHit", g_projectionField != nullptr);
            if (!g_projectionField) {
                env->ExceptionClear();
            } else {
                Log("Late-bound PROJECTION field");
            }
        }

        if (includeActionBarMappings) {
            TRACE_PATH("resolve-actionbar-mappings");
            // Ingame GUI / action-bar text mappings (for GTB on 1.8.9)
            if (!g_ingameGuiField) {
                g_ingameGuiField = lc::FieldID(env, g_mcClass, "ingameGUI", "Lnet/minecraft/client/gui/GuiIngame;");
                TRACE_BRANCH("ingameGuiCanonicalHit", g_ingameGuiField != nullptr);
                if (!g_ingameGuiField) env->ExceptionClear();
                else Log("Found ingameGUI field");
            }

            if (g_ingameGuiField) {
                DWORD nowMs = GetTickCount();
                bool shouldProbe = g_actionBarFields.empty() || (nowMs - g_lastActionBarProbeMs) > 4000;
                TRACE_BRANCH("actionBarProbeDue", shouldProbe);
                if (shouldProbe) {
                    g_lastActionBarProbeMs = nowMs;
                    jobject ingameGui = env->GetObjectField(g_mcInstance, g_ingameGuiField);
                    if (ingameGui && !env->ExceptionCheck()) {
                        jclass hudClass = env->GetObjectClass(ingameGui);
                        if (hudClass) {
                            std::vector<ActionBarFieldRef> discovered;
                            auto addFieldByName = [&](const char* name, ActionBarFieldKind kind) {
                                const char* sig = (kind == ActionBarFieldChatComponent)
                                    ? "Lnet/minecraft/util/IChatComponent;"
                                    : "Ljava/lang/String;";
                                jfieldID fid = env->GetFieldID(hudClass, name, sig);
                                if (env->ExceptionCheck()) { env->ExceptionClear(); fid = nullptr; }
                                if (!fid) return;
                                for (size_t i = 0; i < discovered.size(); i++) {
                                    if (discovered[i].field == fid) return;
                                }
                                ActionBarFieldRef ref;
                                ref.field = fid;
                                ref.kind = kind;
                                discovered.push_back(ref);
                            };

                            const char* actionBarNameCandidates[] = {
                                // 1.8.9 often stores actionbar-like text in recordPlaying (String).
                                "recordPlaying",
                                "overlayMessage",
                                "field_73838_g",
                                // Title/subtitle paths used by some plugins/clients.
                                "displayedTitle",
                                "field_73845_h",
                                nullptr
                            };
                            for (int i = 0; actionBarNameCandidates[i]; i++) {
                                // Try both signatures on each candidate name because 1.8.9 forks
                                // differ on whether overlay text is String vs IChatComponent.
                                addFieldByName(actionBarNameCandidates[i], ActionBarFieldString);
                                addFieldByName(actionBarNameCandidates[i], ActionBarFieldChatComponent);
                            }

                            {
                                jclass cClass = env->FindClass("java/lang/Class");
                                jclass cField = env->FindClass("java/lang/reflect/Field");
                                jclass cMod = env->FindClass("java/lang/reflect/Modifier");
                                if (env->ExceptionCheck()) {
                                    env->ExceptionClear();
                                    cClass = nullptr;
                                    cField = nullptr;
                                    cMod = nullptr;
                                }

                                if (cClass && cField && cMod) {
                                    jmethodID mGetFields = env->GetMethodID(cClass, "getDeclaredFields", "()[Ljava/lang/reflect/Field;");
                                    jmethodID mFType = env->GetMethodID(cField, "getType", "()Ljava/lang/Class;");
                                    jmethodID mFMod = env->GetMethodID(cField, "getModifiers", "()I");
                                    jmethodID mIsStatic = env->GetStaticMethodID(cMod, "isStatic", "(I)Z");
                                    if (env->ExceptionCheck()) {
                                        env->ExceptionClear();
                                        mGetFields = nullptr;
                                    }

                                    if (mGetFields && mFType && mFMod && mIsStatic) {
                                        jobjectArray fields = (jobjectArray)env->CallObjectMethod(hudClass, mGetFields);
                                        if (env->ExceptionCheck()) { env->ExceptionClear(); fields = nullptr; }
                                        if (fields) {
                                            jsize fieldCount = env->GetArrayLength(fields);
                                            for (jsize i = 0; i < fieldCount; i++) {
                                                jobject fld = env->GetObjectArrayElement(fields, i);
                                                if (!fld) continue;

                                                jint mod = env->CallIntMethod(fld, mFMod);
                                                if (env->ExceptionCheck()) { env->ExceptionClear(); env->DeleteLocalRef(fld); continue; }
                                                if (env->CallStaticBooleanMethod(cMod, mIsStatic, mod) == JNI_TRUE) {
                                                    env->DeleteLocalRef(fld);
                                                    continue;
                                                }

                                                jclass ft = (jclass)env->CallObjectMethod(fld, mFType);
                                                if (env->ExceptionCheck()) { env->ExceptionClear(); ft = nullptr; }
                                                std::string typeName = ft ? GetClassNameFromClass(env, ft) : "";
                                                if (ft) env->DeleteLocalRef(ft);

                                                ActionBarFieldKind kind;
                                                bool typeOk = false;
                                                if (calamus189::MatchesClass(typeName.c_str(), "net/minecraft/util/IChatComponent")) {
                                                    kind = ActionBarFieldChatComponent;
                                                    typeOk = true;
                                                } else if (typeName == "java.lang.String") {
                                                    kind = ActionBarFieldString;
                                                    typeOk = true;
                                                }

                                                if (typeOk) {
                                                    jfieldID fid = env->FromReflectedField(fld);
                                                    if (env->ExceptionCheck()) { env->ExceptionClear(); fid = nullptr; }
                                                    if (fid) {
                                                        bool exists = false;
                                                        for (size_t k = 0; k < discovered.size(); k++) {
                                                            if (discovered[k].field == fid) { exists = true; break; }
                                                        }
                                                        if (!exists) {
                                                            ActionBarFieldRef ref;
                                                            ref.field = fid;
                                                            ref.kind = kind;
                                                            discovered.push_back(ref);
                                                        }
                                                    }
                                                }

                                                env->DeleteLocalRef(fld);
                                            }
                                            env->DeleteLocalRef(fields);
                                        }
                                    }
                                }

                                if (cClass) env->DeleteLocalRef(cClass);
                                if (cField) env->DeleteLocalRef(cField);
                                if (cMod) env->DeleteLocalRef(cMod);
                            }

                            if (!discovered.empty()) {
                                std::vector<ActionBarFieldRef> prioritized;
                                prioritized.reserve(discovered.size());

                                auto appendKind = [&](ActionBarFieldKind kind) {
                                    for (size_t i = 0; i < discovered.size(); i++) {
                                        if (discovered[i].kind == kind) {
                                            prioritized.push_back(discovered[i]);
                                        }
                                    }
                                };

                                // 1.8.9 GTB usually uses title/string path for the masked word.
                                appendKind(ActionBarFieldString);
                                appendKind(ActionBarFieldChatComponent);

                                if (!prioritized.empty()) {
                                    g_actionBarFields = prioritized;
                                } else {
                                    g_actionBarFields = discovered;
                                }
                                if ((int)g_actionBarFields.size() != g_lastActionBarFieldCountLogged) {
                                    int chatCount = 0;
                                    int stringCount = 0;
                                    for (size_t i = 0; i < g_actionBarFields.size(); i++) {
                                        if (g_actionBarFields[i].kind == ActionBarFieldChatComponent) chatCount++;
                                        else if (g_actionBarFields[i].kind == ActionBarFieldString) stringCount++;
                                    }
                                    Log("Found actionbar field candidates on GuiIngame: total="
                                        + std::to_string((int)g_actionBarFields.size())
                                        + " chat=" + std::to_string(chatCount)
                                        + " string=" + std::to_string(stringCount));
                                    g_lastActionBarFieldCountLogged = (int)g_actionBarFields.size();
                                }
                            } else if (g_lastActionBarFieldCountLogged != 0) {
                                Log("WARNING: no actionbar-like fields found on GuiIngame");
                                g_lastActionBarFieldCountLogged = 0;
                                TRACE_PATH("actionbar-discovery-empty");
                            }
                        }
                        if (hudClass) env->DeleteLocalRef(hudClass);
                        env->DeleteLocalRef(ingameGui);
                    } else if (env->ExceptionCheck()) {
                        env->ExceptionClear();
                    }
                }
            }

            if (!g_chatComponentGetTextMethod) {
                jclass chatCompClass = LoadClassWithLoader(env, gcl, "net.minecraft.util.IChatComponent");
                TRACE_BRANCH("chatComponentLoadClassHit", chatCompClass != nullptr);
                if (!chatCompClass) {
                    chatCompClass = lc::FindClass(env, "net/minecraft/util/IChatComponent");
                    TRACE_BRANCH("chatComponentFindClassHit", chatCompClass != nullptr);
                    if (env->ExceptionCheck()) env->ExceptionClear();
                }
                if (chatCompClass) {
                    g_chatComponentGetTextMethod = env->GetMethodID(chatCompClass, "getUnformattedText", "()Ljava/lang/String;");
                    TRACE_BRANCH("chatGetTextCanonicalHit", g_chatComponentGetTextMethod != nullptr);
                    if (!g_chatComponentGetTextMethod) {
                        env->ExceptionClear();
                        g_chatComponentGetTextMethod = lc::MethodID(env, chatCompClass, "func_150260_c", "()Ljava/lang/String;");
                        TRACE_BRANCH("chatGetTextObfHit", g_chatComponentGetTextMethod != nullptr);
                    }
                    if (!g_chatComponentGetTextMethod) env->ExceptionClear();
                    else Log("Found IChatComponent#getUnformattedText method");
                }
            }
        }
    }

    if (!g_renderManagerField && g_mcClass) {
        g_renderManagerField = lc::FieldID(env, g_mcClass, "renderManager", "Lnet/minecraft/client/renderer/entity/RenderManager;");
        if (!g_renderManagerField) {
            env->ExceptionClear();
            g_renderManagerField = lc::FieldID(env, g_mcClass, "field_175616_W", "Lnet/minecraft/client/renderer/entity/RenderManager;");
        }
        if (!g_renderManagerField) {
            env->ExceptionClear();
        } else {
            Log("Late-bound renderManager field");
        }
    }

    if (g_renderManagerField && (!g_viewerPosXField || !g_viewerPosYField || !g_viewerPosZField)) {
        jobject rmObj = env->GetObjectField(g_mcInstance, g_renderManagerField);
        if (rmObj) {
            jclass rmClass = env->GetObjectClass(rmObj);
            if (rmClass) {
                if (!g_viewerPosXField) {
                    g_viewerPosXField = env->GetFieldID(rmClass, "viewerPosX", "D");
                    if (!g_viewerPosXField) {
                        env->ExceptionClear();
                        g_viewerPosXField = lc::FieldID(env, rmClass, "field_78725_b", "D");
                    }
                    if (!g_viewerPosXField) {
                        env->ExceptionClear();
                        g_viewerPosXField = env->GetFieldID(rmClass, "o", "D");
                    }
                    if (!g_viewerPosXField) env->ExceptionClear();
                }

                if (!g_viewerPosYField) {
                    g_viewerPosYField = env->GetFieldID(rmClass, "viewerPosY", "D");
                    if (!g_viewerPosYField) {
                        env->ExceptionClear();
                        g_viewerPosYField = lc::FieldID(env, rmClass, "field_78726_c", "D");
                    }
                    if (!g_viewerPosYField) {
                        env->ExceptionClear();
                        g_viewerPosYField = env->GetFieldID(rmClass, "p", "D");
                    }
                    if (!g_viewerPosYField) env->ExceptionClear();
                }

                if (!g_viewerPosZField) {
                    g_viewerPosZField = env->GetFieldID(rmClass, "viewerPosZ", "D");
                    if (!g_viewerPosZField) {
                        env->ExceptionClear();
                        g_viewerPosZField = lc::FieldID(env, rmClass, "field_78723_d", "D");
                    }
                    if (!g_viewerPosZField) {
                        env->ExceptionClear();
                        g_viewerPosZField = env->GetFieldID(rmClass, "q", "D");
                    }
                    if (!g_viewerPosZField) env->ExceptionClear();
                }

                if (g_viewerPosXField && g_viewerPosYField && g_viewerPosZField) {
                    Log("Late-bound RenderManager viewerPos fields");
                }

                env->DeleteLocalRef(rmClass);
            }
            env->DeleteLocalRef(rmObj);
        } else if (env->ExceptionCheck()) {
            env->ExceptionClear();
        }
    }
}

static bool NeedsCoreMappingRefresh() {
    // A Calamus gen1 client cannot be mapped by this build: the table in
    // calamus_189.h is gen2, and its hashes are unrelated. Retrying discovery every
    // 10 s (backing off to 120 s) would only rewrite the same line forever, so the
    // retry stops here; DetectCalamusGen2() already said why, once.
    if (g_calamusGen1Unsupported) return false;
    bool need = !g_mapped
        || !g_mcInstance
        || !g_theWorldField;
    TRACE_BRANCH("needsCoreRefresh", need);
    return need;
}

static bool RunHeavyDiscovery(JNIEnv* env, const char* reason) {
    TRACE_PATH("enter");
    ResetFightStatusState18();
    if (!env) return false;
    DWORD startedAt = GetTickCount();
    InterlockedExchange(&g_heavyDiscoveryInProgress, 1);
    {
        lc::game::Mc189GameView view = LegacyGameView(env, nullptr);
        g_blockInModule.reset(g_bridgeContext, view);
        g_clutchModule.reset(view);
        g_sprintWTapModule.reset(g_bridgeContext, view);
    }
    ResetAutoRodLegacyJniCaches(env);
    ResetAutoToolLegacyJniCaches(env);
    Log(std::string("Heavy mapping discovery start: ") + (reason ? reason : "unspecified"));
    bool ok = DiscoverMappings(env);
    DWORD elapsedMs = GetTickCount() - startedAt;
    InterlockedExchange(&g_heavyDiscoveryInProgress, 0);
    Log(std::string("Heavy mapping discovery ")
        + (ok ? "complete" : "failed")
        + " in " + std::to_string(elapsedMs) + "ms");
    return ok;
}

static void TryResolveHoldingBlockMappings(JNIEnv* env);
static void TryResolvePlayerCoreMappings(JNIEnv* env);
static void TryResolveChestEspMappings(JNIEnv* env);

static void TryResolveScreenFieldDirect(JNIEnv* env) {
    TRACE_PATH("enter");
    bool prerequisites = (env && g_mcClass);
    TRACE_BRANCH("prerequisitesMet", prerequisites);
    if (!prerequisites) return;

    jfieldID direct = lc::FieldID(env, g_mcClass, "currentScreen", "Lnet/minecraft/client/gui/GuiScreen;");
    TRACE_BRANCH("currentScreenCanonicalHit", direct != nullptr);
    if (!direct) {
        env->ExceptionClear();
        direct = lc::FieldID(env, g_mcClass, "field_71462_r", "Lnet/minecraft/client/gui/GuiScreen;");
        TRACE_BRANCH("currentScreenSrgHit", direct != nullptr);
        if (!direct) {
            env->ExceptionClear();
            return;
        }
    }

    if (g_currentScreenField != direct) {
        bool hadPrevious = (g_currentScreenField != nullptr);
        g_currentScreenField = direct;
        Log(hadPrevious ? "Rebound currentScreen field" : "Late-bound currentScreen field");
    }
}

static bool NeedsRenderRecoveryMappings() {
    bool need = !g_playerEntitiesField
        || !g_loadedTileEntityListField
        || !g_activeRenderInfoClass
        || !g_modelViewField
        || !g_projectionField
        || !g_renderManagerField
        || !g_viewerPosXField
        || !g_viewerPosYField
        || !g_viewerPosZField
        || !g_tileEntityPosField
        || !g_blockPosGetX
        || !g_blockPosGetY
        || !g_blockPosGetZ;
    TRACE_BRANCH("needsRenderRecovery", need);
    return need;
}

static void TryFallbackRenderRecovery(JNIEnv* env, bool hasReadyPlayer) {
    TRACE_PATH("enter");
    TRACE_BRANCH("hasReadyPlayer", hasReadyPlayer);
    if (!env || !hasReadyPlayer) return;
    bool needRecovery = NeedsRenderRecoveryMappings();
    TRACE_BRANCH("needRecovery", needRecovery);
    if (!needRecovery) return;

    static DWORD nextRenderFallbackAt = 0;
    DWORD now = GetTickCount();
    bool cooldownElapsed = now >= nextRenderFallbackAt;
    TRACE_BRANCH("fallbackCooldownElapsed", cooldownElapsed);
    if (!cooldownElapsed) return;

    Log("Render mappings incomplete, running lightweight fallback recovery...");
    TryResolveScreenFieldDirect(env);
    TryResolveHoldingBlockMappings(env);
    TryResolvePlayerCoreMappings(env);
    TryResolveChestEspMappings(env);
    TryResolveWorldMappings(env);
    TryResolveRenderMappings(env, false);

    bool stillMissing = NeedsRenderRecoveryMappings();
    if (stillMissing) {
        nextRenderFallbackAt = now + 60000;
        Log("Render fallback partial; heavy discovery disabled by core-only policy; next retry in 60000ms");
    } else {
        nextRenderFallbackAt = now + 60000;
        Log("Render fallback recovery complete");
    }
}

static void TryResolveHoldingBlockMappings(JNIEnv* env) {
    TRACE_PATH("enter");
    TRACE_BRANCH("envAvailable", env != nullptr);
    if (!env) return;

    // Late-resolve ItemBlock class
    if (!g_itemBlockClass) {
        jobject gcl = EnsureGameClassLoader(env);
        jclass ibClass = nullptr;
        if (gcl) {
            ibClass = LoadClassWithLoader(env, gcl, "net.minecraft.item.ItemBlock");
            TRACE_BRANCH("itemBlockLoadClassHit", ibClass != nullptr);
        }
        if (!ibClass) {
            ibClass = lc::FindClass(env, "net/minecraft/item/ItemBlock");
            TRACE_BRANCH("itemBlockFindClassHit", ibClass != nullptr);
            if (env->ExceptionCheck()) env->ExceptionClear();
        }
        if (ibClass && !env->ExceptionCheck()) {
            g_itemBlockClass = (jclass)env->NewGlobalRef(ibClass);
            Log("Late-bound ItemBlock class");
        }
        if (env->ExceptionCheck()) env->ExceptionClear();
    }

    // Late-resolve g_inventoryField (THE KEY FIX: this was missing before!)
    if (!g_inventoryField && g_mcInstance && g_thePlayerField) {
        jobject player = env->GetObjectField(g_mcInstance, g_thePlayerField);
        if (!env->ExceptionCheck() && player) {
            // Get reflection helpers
            jclass cClass = env->FindClass("java/lang/Class");
            jclass cField = env->FindClass("java/lang/reflect/Field");
            if (cClass && cField) {
                jmethodID mGetFields = env->GetMethodID(cClass, "getDeclaredFields", "()[Ljava/lang/reflect/Field;");
                jmethodID mGetSuper = env->GetMethodID(cClass, "getSuperclass", "()Ljava/lang/Class;");
                jmethodID mFType = env->GetMethodID(cField, "getType", "()Ljava/lang/Class;");
                
                if (mGetFields && mGetSuper && mFType) {
                    jclass pClass = env->GetObjectClass(player);
                    jclass walk = pClass;
                    int depth = 0;
                    while (walk && depth < 5 && !g_inventoryField) {
                        jobjectArray fields = (jobjectArray)env->CallObjectMethod(walk, mGetFields);
                        if (fields && !env->ExceptionCheck()) {
                            jsize fc = env->GetArrayLength(fields);
                            for (int i = 0; i < fc; i++) {
                                jobject f = env->GetObjectArrayElement(fields, i);
                                if (!f) continue;
                                jclass ft = (jclass)env->CallObjectMethod(f, mFType);
                                if (ft && !env->ExceptionCheck()) {
                                    std::string ftn = GetClassNameFromClass(env, ft);
                                    if (calamus189::MatchesClass(ftn.c_str(), "net/minecraft/entity/player/InventoryPlayer")
                                            || ftn.find("InventoryPlayer") != std::string::npos) {
                                        g_inventoryField = env->FromReflectedField(f);
                                        Log("Late-bound inventory field");
                                        break;
                                    }
                                    env->DeleteLocalRef(ft);
                                } else if (env->ExceptionCheck()) {
                                    env->ExceptionClear();
                                }
                                env->DeleteLocalRef(f);
                            }
                            env->DeleteLocalRef(fields);
                        } else if (env->ExceptionCheck()) {
                            env->ExceptionClear();
                        }
                        jclass nextWalk = (jclass)env->CallObjectMethod(walk, mGetSuper);
                        if (walk != pClass) env->DeleteLocalRef(walk);
                        walk = nextWalk;
                        depth++;
                    }
                    if (walk && walk != pClass) env->DeleteLocalRef(walk);
                    if (pClass) env->DeleteLocalRef(pClass);
                }
            }
            if (env->ExceptionCheck()) env->ExceptionClear();
            env->DeleteLocalRef(player);
        } else if (env->ExceptionCheck()) {
            env->ExceptionClear();
        }
    }

    // Late-resolve getCurrentItem method (only if we now have inventoryField)
    if (!g_getCurrentItemMethod && g_mcInstance && g_thePlayerField && g_inventoryField) {
        TRACE_PATH("resolve-getCurrentItem");
        jobject player = env->GetObjectField(g_mcInstance, g_thePlayerField);
        if (!env->ExceptionCheck() && player) {
            jobject inventory = env->GetObjectField(player, g_inventoryField);
            if (!env->ExceptionCheck() && inventory) {
                jclass invClass = env->GetObjectClass(inventory);
                if (invClass) {
                    g_getCurrentItemMethod = lc::MethodID(env, invClass, "getCurrentItem", "()Lnet/minecraft/item/ItemStack;");
                    TRACE_BRANCH("getCurrentItemCanonicalHit", g_getCurrentItemMethod != nullptr);
                    if (!g_getCurrentItemMethod) {
                        env->ExceptionClear();
                        g_getCurrentItemMethod = lc::MethodID(env, invClass, "func_70448_g", "()Lnet/minecraft/item/ItemStack;");
                        TRACE_BRANCH("getCurrentItemObfHit", g_getCurrentItemMethod != nullptr);
                    }
                    if (!g_getCurrentItemMethod) env->ExceptionClear();
                    else Log("Late-bound InventoryPlayer.getCurrentItem");
                    env->DeleteLocalRef(invClass);
                } else if (env->ExceptionCheck()) {
                    env->ExceptionClear();
                }
                env->DeleteLocalRef(inventory);
            } else if (env->ExceptionCheck()) {
                env->ExceptionClear();
            }
            env->DeleteLocalRef(player);
        } else if (env->ExceptionCheck()) {
            env->ExceptionClear();
        }
    }
}

static void TryResolvePlayerCoreMappings(JNIEnv* env) {
    TRACE_PATH("enter");
    bool prerequisites = (env && g_mcInstance && g_thePlayerField);
    TRACE_BRANCH("prerequisitesMet", prerequisites);
    if (!prerequisites) return;

    const bool needPlayerCore =
        !g_getHealthMethod || !g_absorptionMethodResolved ||
        !g_posXField || !g_posYField || !g_posZField ||
        !g_rotationYawField || !g_rotationPitchField ||
        !g_getNameMethod || !g_getHeldItemMethod || !g_getTotalArmorValueMethod ||
        !g_lastTickPosXField || !g_lastTickPosYField || !g_lastTickPosZField;
    TRACE_BRANCH("needPlayerCore", needPlayerCore);
    if (!needPlayerCore) return;

    jobject player = env->GetObjectField(g_mcInstance, g_thePlayerField);
    if (!player) {
        if (env->ExceptionCheck()) env->ExceptionClear();
        return;
    }

    jclass startClass = env->GetObjectClass(player);
    jclass walk = startClass;
    jclass classClass = env->FindClass("java/lang/Class");
    jmethodID mGetSuper = classClass ? env->GetMethodID(classClass, "getSuperclass", "()Ljava/lang/Class;") : nullptr;
    if (env->ExceptionCheck()) {
        env->ExceptionClear();
        mGetSuper = nullptr;
    }
    int depth = 0;
    while (walk && depth < 10 && mGetSuper) {
        if (!g_getHealthMethod) {
            g_getHealthMethod = env->GetMethodID(walk, "getHealth", "()F");
            TRACE_BRANCH("playerCoreGetHealthCanonicalHit", g_getHealthMethod != nullptr);
            if (!g_getHealthMethod) {
                env->ExceptionClear();
                g_getHealthMethod = lc::MethodID(env, walk, "func_110143_aJ", "()F");
                TRACE_BRANCH("playerCoreGetHealthObfHit", g_getHealthMethod != nullptr);
            }
            if (!g_getHealthMethod) env->ExceptionClear();
        }
        if (!g_absorptionMethodResolved && !g_getAbsorptionAmountMethod) {
            g_getAbsorptionAmountMethod = env->GetMethodID(walk, "getAbsorptionAmount", "()F");
            if (!g_getAbsorptionAmountMethod) {
                env->ExceptionClear();
                g_getAbsorptionAmountMethod = lc::MethodID(env, walk, "func_110139_bj", "()F");
            }
            if (!g_getAbsorptionAmountMethod) env->ExceptionClear();
        }
        if (!g_posXField) {
            g_posXField = env->GetFieldID(walk, "posX", "D");
            TRACE_BRANCH("playerCorePosXCanonicalHit", g_posXField != nullptr);
            if (!g_posXField) {
                env->ExceptionClear();
                g_posXField = lc::FieldID(env, walk, "field_70165_t", "D");
                TRACE_BRANCH("playerCorePosXObfHit", g_posXField != nullptr);
            }
            if (!g_posXField) env->ExceptionClear();
        }
        if (!g_posYField) {
            g_posYField = env->GetFieldID(walk, "posY", "D");
            TRACE_BRANCH("playerCorePosYCanonicalHit", g_posYField != nullptr);
            if (!g_posYField) {
                env->ExceptionClear();
                g_posYField = lc::FieldID(env, walk, "field_70163_u", "D");
                TRACE_BRANCH("playerCorePosYObfHit", g_posYField != nullptr);
            }
            if (!g_posYField) env->ExceptionClear();
        }
        if (!g_posZField) {
            g_posZField = env->GetFieldID(walk, "posZ", "D");
            TRACE_BRANCH("playerCorePosZCanonicalHit", g_posZField != nullptr);
            if (!g_posZField) {
                env->ExceptionClear();
                g_posZField = lc::FieldID(env, walk, "field_70161_v", "D");
                TRACE_BRANCH("playerCorePosZObfHit", g_posZField != nullptr);
            }
            if (!g_posZField) env->ExceptionClear();
        }
        if (!g_rotationYawField) {
            g_rotationYawField = env->GetFieldID(walk, "rotationYaw", "F");
            if (!g_rotationYawField) {
                env->ExceptionClear();
                g_rotationYawField = lc::FieldID(env, walk, "field_70177_z", "F");
            }
            if (!g_rotationYawField) env->ExceptionClear();
        }
        if (!g_rotationPitchField) {
            g_rotationPitchField = env->GetFieldID(walk, "rotationPitch", "F");
            if (!g_rotationPitchField) {
                env->ExceptionClear();
                g_rotationPitchField = lc::FieldID(env, walk, "field_70125_A", "F");
            }
            if (!g_rotationPitchField) env->ExceptionClear();
        }
        if (!g_getNameMethod) {
            g_getNameMethod = lc::MethodID(env, walk, "getName", "()Ljava/lang/String;");
            if (!g_getNameMethod) {
                env->ExceptionClear();
                g_getNameMethod = lc::MethodID(env, walk, "func_70005_c_", "()Ljava/lang/String;");
            }
            if (!g_getNameMethod) env->ExceptionClear();
        }
        if (!g_getHeldItemMethod) {
            g_getHeldItemMethod = lc::MethodID(env, walk, "getHeldItem", "()Lnet/minecraft/item/ItemStack;");
            if (!g_getHeldItemMethod) {
                env->ExceptionClear();
                g_getHeldItemMethod = lc::MethodID(env, walk, "func_70694_bm", "()Lnet/minecraft/item/ItemStack;");
            }
            if (!g_getHeldItemMethod) env->ExceptionClear();
        }
        if (!g_getTotalArmorValueMethod) {
            g_getTotalArmorValueMethod = env->GetMethodID(walk, "getTotalArmorValue", "()I");
            if (!g_getTotalArmorValueMethod) {
                env->ExceptionClear();
                g_getTotalArmorValueMethod = lc::MethodID(env, walk, "func_70658_aO", "()I");
            }
            if (!g_getTotalArmorValueMethod) env->ExceptionClear();
        }
        if (!g_lastTickPosXField) {
            g_lastTickPosXField = env->GetFieldID(walk, "lastTickPosX", "D");
            if (!g_lastTickPosXField) {
                env->ExceptionClear();
                g_lastTickPosXField = lc::FieldID(env, walk, "field_70142_S", "D");
            }
            if (!g_lastTickPosXField) {
                env->ExceptionClear();
                g_lastTickPosXField = env->GetFieldID(walk, "prevPosX", "D");
            }
            if (!g_lastTickPosXField) env->ExceptionClear();
        }
        if (!g_lastTickPosYField) {
            g_lastTickPosYField = env->GetFieldID(walk, "lastTickPosY", "D");
            if (!g_lastTickPosYField) {
                env->ExceptionClear();
                g_lastTickPosYField = lc::FieldID(env, walk, "field_70137_T", "D");
            }
            if (!g_lastTickPosYField) {
                env->ExceptionClear();
                g_lastTickPosYField = env->GetFieldID(walk, "prevPosY", "D");
            }
            if (!g_lastTickPosYField) env->ExceptionClear();
        }
        if (!g_lastTickPosZField) {
            g_lastTickPosZField = env->GetFieldID(walk, "lastTickPosZ", "D");
            if (!g_lastTickPosZField) {
                env->ExceptionClear();
                g_lastTickPosZField = lc::FieldID(env, walk, "field_70136_U", "D");
            }
            if (!g_lastTickPosZField) {
                env->ExceptionClear();
                g_lastTickPosZField = env->GetFieldID(walk, "prevPosZ", "D");
            }
            if (!g_lastTickPosZField) env->ExceptionClear();
        }

        if (g_getHealthMethod &&
            g_posXField && g_posYField && g_posZField &&
            g_rotationYawField && g_rotationPitchField &&
            g_getNameMethod && g_getHeldItemMethod && g_getTotalArmorValueMethod &&
            g_lastTickPosXField && g_lastTickPosYField && g_lastTickPosZField) {
            break;
        }

        jclass nextWalk = (jclass)env->CallObjectMethod(walk, mGetSuper);
        if (env->ExceptionCheck()) {
            env->ExceptionClear();
            break;
        }
        if (walk != startClass) env->DeleteLocalRef(walk);
        walk = nextWalk;
        depth++;
    }
    g_absorptionMethodResolved = true;
    if (classClass) env->DeleteLocalRef(classClass);
    if (walk && walk != startClass) env->DeleteLocalRef(walk);
    if (startClass) env->DeleteLocalRef(startClass);
    env->DeleteLocalRef(player);
}

static void RestoreLegacyVanillaNametagSuppression(JNIEnv* env, jobject scoreboardObj);

static void ResetLegacyNametagSuppressionState(JNIEnv* env, const char* reason) {
    LockGuard lk(g_legacyNametagSuppressionMutex);
    if (g_legacyNametagSuppressionScoreboard) {
        if (env) {
            RestoreLegacyVanillaNametagSuppression(env, g_legacyNametagSuppressionScoreboard);
        }
        if (env) {
            env->DeleteGlobalRef(g_legacyNametagSuppressionScoreboard);
            g_legacyNametagSuppressionScoreboard = nullptr;
        }
    }
    if (g_lastLegacyNametagSuppressionWorld && env) {
        env->DeleteGlobalRef(g_lastLegacyNametagSuppressionWorld);
        g_lastLegacyNametagSuppressionWorld = nullptr;
    }
    if (env) {
        for (auto& entry : g_modifiedTeamVisibilityLegacy) {
            if (entry.second) env->DeleteGlobalRef(entry.second);
        }
    }
    g_modifiedTeamVisibilityLegacy.clear();
    g_lcHideTagsMembersLegacy.clear();
    g_legacyNametagSuppressionActive = false;
    g_loggedLegacyNametagSuppressionUnavailable = false;
    if (reason && *reason) {
        Log(std::string("NametagHideVanilla: legacy suppression state reset (") + reason + ").");
    }
}

static void TrackLegacySuppressionWorldContext(JNIEnv* env, jobject worldObj) {
    if (!env || !worldObj) return;
    LockGuard lk(g_legacyNametagSuppressionMutex);
    if (!g_lastLegacyNametagSuppressionWorld) {
        g_lastLegacyNametagSuppressionWorld = env->NewGlobalRef(worldObj);
        return;
    }

    bool changed = (env->IsSameObject(worldObj, g_lastLegacyNametagSuppressionWorld) == JNI_FALSE);
    if (env->ExceptionCheck()) {
        env->ExceptionClear();
        changed = false;
    }
    if (changed) {
        if (g_legacyNametagSuppressionActive || !g_modifiedTeamVisibilityLegacy.empty() ||
            !g_lcHideTagsMembersLegacy.empty() || g_legacyNametagSuppressionScoreboard) {
            ResetLegacyNametagSuppressionState(env, "world-changed");
            Log("NametagHideVanilla: legacy world context changed; restored and dropped suppression cache.");
        }
        if (g_lastLegacyNametagSuppressionWorld) {
            env->DeleteGlobalRef(g_lastLegacyNametagSuppressionWorld);
            g_lastLegacyNametagSuppressionWorld = nullptr;
        }
        g_lastLegacyNametagSuppressionWorld = env->NewGlobalRef(worldObj);
        ResetFightStatusState18();
    }
}

static bool EnsureLegacyNametagTeamMappings(JNIEnv* env, jobject worldObj) {
    if (!env || !worldObj) return false;

    jobject gcl = EnsureGameClassLoader(env);

    if (!g_scoreboardClassLegacy) {
        jclass c = nullptr;
        if (gcl) c = LoadClassWithLoader(env, gcl, "net.minecraft.scoreboard.Scoreboard");
        if (!c && gcl) c = LoadClassWithLoader(env, gcl, "auo");
        if (!c) {
            c = lc::FindClass(env, "net/minecraft/scoreboard/Scoreboard");
            if (env->ExceptionCheck()) { env->ExceptionClear(); c = nullptr; }
        }
        if (!c) {
            c = env->FindClass("auo");
            if (env->ExceptionCheck()) { env->ExceptionClear(); c = nullptr; }
        }
        if (c) {
            g_scoreboardClassLegacy = (jclass)env->NewGlobalRef(c);
            env->DeleteLocalRef(c);
        }
    }
    if (!g_scorePlayerTeamClassLegacy) {
        jclass c = nullptr;
        if (gcl) c = LoadClassWithLoader(env, gcl, "net.minecraft.scoreboard.ScorePlayerTeam");
        if (!c && gcl) c = LoadClassWithLoader(env, gcl, "aul");
        if (!c) {
            c = lc::FindClass(env, "net/minecraft/scoreboard/ScorePlayerTeam");
            if (env->ExceptionCheck()) { env->ExceptionClear(); c = nullptr; }
        }
        if (!c) {
            c = env->FindClass("aul");
            if (env->ExceptionCheck()) { env->ExceptionClear(); c = nullptr; }
        }
        if (c) {
            g_scorePlayerTeamClassLegacy = (jclass)env->NewGlobalRef(c);
            env->DeleteLocalRef(c);
        }
    }
    if (!g_teamEnumVisibleClassLegacy) {
        jclass c = nullptr;
        if (gcl) c = LoadClassWithLoader(env, gcl, "net.minecraft.scoreboard.Team$EnumVisible");
        if (!c && gcl) c = LoadClassWithLoader(env, gcl, "auq$a");
        if (!c) {
            c = lc::FindClass(env, "net/minecraft/scoreboard/Team$EnumVisible");
            if (env->ExceptionCheck()) { env->ExceptionClear(); c = nullptr; }
        }
        if (!c) {
            c = env->FindClass("auq$a");
            if (env->ExceptionCheck()) { env->ExceptionClear(); c = nullptr; }
        }
        if (c) {
            g_teamEnumVisibleClassLegacy = (jclass)env->NewGlobalRef(c);
            env->DeleteLocalRef(c);
        }
    }

    if (!g_worldGetScoreboardMethod) {
        jclass worldCls = env->GetObjectClass(worldObj);
        if (worldCls && !env->ExceptionCheck()) {
            lc::EnsureMethodIDAnySig(env, worldCls, &g_worldGetScoreboardMethod,
                {"getScoreboard", "func_96441_U", "getWorldScoreboard", "func_175653_ac", "Z", "cp"}, {"()Lnet/minecraft/scoreboard/Scoreboard;", "()Lauo;"});
            env->DeleteLocalRef(worldCls);
        } else {
            env->ExceptionClear();
        }
    }

    if (g_scoreboardClassLegacy) {
        lc::EnsureMethodIDAnySig(env, g_scoreboardClassLegacy, &g_scoreboardGetTeamMethodLegacy,
            {"getTeam", "func_96508_e", "d"}, {"(Ljava/lang/String;)Lnet/minecraft/scoreboard/ScorePlayerTeam;", "(Ljava/lang/String;)Laul;"});
        lc::EnsureMethodIDAnySig(env, g_scoreboardClassLegacy, &g_scoreboardCreateTeamMethodLegacy,
            {"createTeam", "func_96527_f", "e"}, {"(Ljava/lang/String;)Lnet/minecraft/scoreboard/ScorePlayerTeam;", "(Ljava/lang/String;)Laul;"});
        lc::EnsureMethodIDAnySig(env, g_scoreboardClassLegacy, &g_scoreboardRemoveTeamMethodLegacy,
            {"removeTeam", "func_96511_d", "d"}, {"(Lnet/minecraft/scoreboard/ScorePlayerTeam;)V", "(Laul;)V"});
        lc::EnsureMethodID(env, g_scoreboardClassLegacy, &g_scoreboardAddPlayerToTeamMethodLegacy,
            {"addPlayerToTeam", "func_151392_a", "a"}, "(Ljava/lang/String;Ljava/lang/String;)Z");
        lc::EnsureMethodIDAnySig(env, g_scoreboardClassLegacy, &g_scoreboardGetPlayersTeamMethodLegacy,
            {"getPlayersTeam", "func_96509_i", "h"}, {"(Ljava/lang/String;)Lnet/minecraft/scoreboard/ScorePlayerTeam;", "(Ljava/lang/String;)Laul;"});
        lc::EnsureMethodID(env, g_scoreboardClassLegacy, &g_scoreboardRemovePlayerFromTeamsMethodLegacy,
            {"removePlayerFromTeams", "func_96524_g", "f"}, "(Ljava/lang/String;)Z");
    }

    if (g_scorePlayerTeamClassLegacy) {
        lc::EnsureMethodID(env, g_scorePlayerTeamClassLegacy, &g_scorePlayerTeamGetRegisteredNameMethodLegacy,
            {"getRegisteredName", "func_96661_b", "b", "d"}, "()Ljava/lang/String;");
        lc::EnsureMethodIDAnySig(env, g_scorePlayerTeamClassLegacy, &g_scorePlayerTeamSetNameTagVisibilityMethodLegacy,
            {"setNameTagVisibility", "func_178772_a", "a"}, {"(Lnet/minecraft/scoreboard/Team$EnumVisible;)V", "(Lauq$a;)V"});
        lc::EnsureMethodIDAnySig(env, g_scorePlayerTeamClassLegacy, &g_scorePlayerTeamGetNameTagVisibilityMethodLegacy,
            {"getNameTagVisibility", "func_178770_i", "i"}, {"()Lnet/minecraft/scoreboard/Team$EnumVisible;", "()Lauq$a;"});
    }

    if (g_teamEnumVisibleClassLegacy && (!g_teamEnumVisibleNeverLegacy || !g_teamEnumVisibleAlwaysLegacy)) {
        if (!g_teamEnumVisibleAlwaysLegacy) {
            jfieldID fid = nullptr;
            lc::EnsureStaticFieldIDAnySig(env, g_teamEnumVisibleClassLegacy, &fid,
                {"ALWAYS", "a"},
                {"Lnet/minecraft/scoreboard/Team$EnumVisible;", "Lauq$a;"});
            if (fid) {
                jobject alwaysObj = env->GetStaticObjectField(g_teamEnumVisibleClassLegacy, fid);
                if (env->ExceptionCheck()) { env->ExceptionClear(); alwaysObj = nullptr; }
                if (alwaysObj) {
                    g_teamEnumVisibleAlwaysLegacy = env->NewGlobalRef(alwaysObj);
                    env->DeleteLocalRef(alwaysObj);
                }
            }
        }
        if (!g_teamEnumVisibleNeverLegacy) {
            jfieldID fid = nullptr;
            lc::EnsureStaticFieldIDAnySig(env, g_teamEnumVisibleClassLegacy, &fid,
                {"NEVER", "b"},
                {"Lnet/minecraft/scoreboard/Team$EnumVisible;", "Lauq$a;"});
            if (fid) {
                jobject neverObj = env->GetStaticObjectField(g_teamEnumVisibleClassLegacy, fid);
                if (env->ExceptionCheck()) { env->ExceptionClear(); neverObj = nullptr; }
                if (neverObj) {
                    g_teamEnumVisibleNeverLegacy = env->NewGlobalRef(neverObj);
                    env->DeleteLocalRef(neverObj);
                }
            }
        }
        if (!g_teamEnumVisibleNeverLegacy || !g_teamEnumVisibleAlwaysLegacy) {
            const char* sigs[] = {
                "()[Lnet/minecraft/scoreboard/Team$EnumVisible;",
                "()[Lauq$a;",
                nullptr
            };
            jmethodID valuesMid = nullptr;
            for (int s = 0; sigs[s] && !valuesMid; s++) {
                valuesMid = lc::StaticMethodID(env, g_teamEnumVisibleClassLegacy, "values", sigs[s]);
            }
            if (valuesMid) {
                jobjectArray vals = (jobjectArray)env->CallStaticObjectMethod(g_teamEnumVisibleClassLegacy, valuesMid);
                if (env->ExceptionCheck()) { env->ExceptionClear(); vals = nullptr; }
                if (vals) {
                    jsize len = env->GetArrayLength(vals);
                    if (len > 0 && !g_teamEnumVisibleAlwaysLegacy) {
                        jobject alwaysObj = env->GetObjectArrayElement(vals, 0);
                        if (alwaysObj) {
                            g_teamEnumVisibleAlwaysLegacy = env->NewGlobalRef(alwaysObj);
                            env->DeleteLocalRef(alwaysObj);
                        }
                    }
                    if (len > 1 && !g_teamEnumVisibleNeverLegacy) {
                        jobject neverObj = env->GetObjectArrayElement(vals, 1);
                        if (neverObj) {
                            g_teamEnumVisibleNeverLegacy = env->NewGlobalRef(neverObj);
                            env->DeleteLocalRef(neverObj);
                        }
                    }
                    env->DeleteLocalRef(vals);
                }
            }
        }
    }

    bool ok = g_worldGetScoreboardMethod
        && g_scoreboardGetTeamMethodLegacy
        && g_scoreboardCreateTeamMethodLegacy
        && g_scoreboardRemoveTeamMethodLegacy
        && g_scoreboardAddPlayerToTeamMethodLegacy
        && g_scoreboardGetPlayersTeamMethodLegacy
        && g_scoreboardRemovePlayerFromTeamsMethodLegacy
        && g_scorePlayerTeamGetRegisteredNameMethodLegacy
        && g_scorePlayerTeamSetNameTagVisibilityMethodLegacy
        && g_scorePlayerTeamGetNameTagVisibilityMethodLegacy
        && g_teamEnumVisibleNeverLegacy;

    if (!ok && !g_loggedLegacyNametagSuppressionUnavailable) {
        g_loggedLegacyNametagSuppressionUnavailable = true;
        std::string missing;
        if (!g_worldGetScoreboardMethod) missing += " worldGetScoreboard";
        if (!g_scoreboardGetTeamMethodLegacy) missing += " scoreboardGetTeam";
        if (!g_scoreboardCreateTeamMethodLegacy) missing += " scoreboardCreateTeam";
        if (!g_scoreboardRemoveTeamMethodLegacy) missing += " scoreboardRemoveTeam";
        if (!g_scoreboardAddPlayerToTeamMethodLegacy) missing += " scoreboardAddPlayerToTeam";
        if (!g_scoreboardGetPlayersTeamMethodLegacy) missing += " scoreboardGetPlayersTeam";
        if (!g_scoreboardRemovePlayerFromTeamsMethodLegacy) missing += " scoreboardRemovePlayerFromTeams";
        if (!g_scorePlayerTeamGetRegisteredNameMethodLegacy) missing += " scorePlayerTeamGetRegisteredName";
        if (!g_scorePlayerTeamSetNameTagVisibilityMethodLegacy) missing += " scorePlayerTeamSetNameTagVisibility";
        if (!g_scorePlayerTeamGetNameTagVisibilityMethodLegacy) missing += " scorePlayerTeamGetNameTagVisibility";
        if (!g_teamEnumVisibleNeverLegacy) missing += " teamEnumVisibleNever";
        Log("NametagHideVanilla: legacy team-visibility mappings unresolved: missing" + missing);
    } else if (ok) {
        static bool s_loggedSuccess = false;
        if (!s_loggedSuccess) {
            s_loggedSuccess = true;
            Log("NametagHideVanilla: legacy team-visibility mappings resolved successfully.");
        }
    }

    return ok;
}

static jobject GetLegacyScoreboard(JNIEnv* env, jobject worldObj) {
    if (!env || !worldObj || !g_worldGetScoreboardMethod) return nullptr;
    jobject scoreboardObj = env->CallObjectMethod(worldObj, g_worldGetScoreboardMethod);
    if (env->ExceptionCheck()) { env->ExceptionClear(); scoreboardObj = nullptr; }
    return scoreboardObj;
}

static jobject EnsureLegacyHideTeam(JNIEnv* env, jobject scoreboardObj) {
    if (!env || !scoreboardObj || !g_scoreboardGetTeamMethodLegacy || !g_scoreboardCreateTeamMethodLegacy) return nullptr;
    static const char* kHideTeamName = "lc_hide_tags";

    jstring jTeamName = env->NewStringUTF(kHideTeamName);
    if (!jTeamName) return nullptr;

    jobject teamObj = env->CallObjectMethod(scoreboardObj, g_scoreboardGetTeamMethodLegacy, jTeamName);
    if (env->ExceptionCheck()) { env->ExceptionClear(); teamObj = nullptr; }
    if (!teamObj) {
        teamObj = env->CallObjectMethod(scoreboardObj, g_scoreboardCreateTeamMethodLegacy, jTeamName);
        if (env->ExceptionCheck()) { env->ExceptionClear(); teamObj = nullptr; }
    }

    if (teamObj && g_scorePlayerTeamSetNameTagVisibilityMethodLegacy && g_teamEnumVisibleNeverLegacy) {
        env->CallVoidMethod(teamObj, g_scorePlayerTeamSetNameTagVisibilityMethodLegacy, g_teamEnumVisibleNeverLegacy);
        if (env->ExceptionCheck()) env->ExceptionClear();
    }

    env->DeleteLocalRef(jTeamName);
    return teamObj;
}

static bool ApplyLegacyVanillaNametagSuppression(JNIEnv* env, jobject scoreboardObj, jobject hideTeamObj, const std::string& playerName) {
    if (!env || !scoreboardObj || playerName.empty()) return false;
    if (LooksLikeFakePlayerLine(playerName)) return false;

    jstring jPlayerName = env->NewStringUTF(playerName.c_str());
    if (!jPlayerName) return false;

    // Check if the player is already on a scoreboard team.
    jobject currentTeamObj = nullptr;
    if (g_scoreboardGetPlayersTeamMethodLegacy) {
        currentTeamObj = env->CallObjectMethod(scoreboardObj, g_scoreboardGetPlayersTeamMethodLegacy, jPlayerName);
        if (env->ExceptionCheck()) {
            env->ExceptionClear(); env->DeleteLocalRef(jPlayerName); return false;
        }
    }

    if (currentTeamObj) {
        if (hideTeamObj && env->IsSameObject(currentTeamObj, hideTeamObj) == JNI_TRUE) {
            env->DeleteLocalRef(jPlayerName);
            if (g_scorePlayerTeamSetNameTagVisibilityMethodLegacy && g_teamEnumVisibleNeverLegacy) {
                env->CallVoidMethod(currentTeamObj, g_scorePlayerTeamSetNameTagVisibilityMethodLegacy, g_teamEnumVisibleNeverLegacy);
                if (env->ExceptionCheck()) env->ExceptionClear();
            }
            env->DeleteLocalRef(currentTeamObj);
            return true;
        }

        // Player is on a server-managed team. Modify the team's NameTagVisibility to NEVER
        // instead of removing them, preserving team colors, prefixes, and tab list ordering.
        env->DeleteLocalRef(jPlayerName);

        if (!g_scorePlayerTeamSetNameTagVisibilityMethodLegacy || !g_teamEnumVisibleNeverLegacy ||
            !g_scorePlayerTeamGetRegisteredNameMethodLegacy || !g_scorePlayerTeamGetNameTagVisibilityMethodLegacy) {
            env->DeleteLocalRef(currentTeamObj);
            return false;
        }

        // Cache the original visibility on first encounter (for restore).
        std::string teamName;
        jstring jTeamName = (jstring)env->CallObjectMethod(currentTeamObj, g_scorePlayerTeamGetRegisteredNameMethodLegacy);
        if (!env->ExceptionCheck() && jTeamName) {
            teamName = lc::Utf8FromJString(env, jTeamName);
            env->DeleteLocalRef(jTeamName);
        } else {
            env->ExceptionClear();
        }
        if (teamName.empty()) {
            env->DeleteLocalRef(currentTeamObj);
            return false;
        }

        if (g_modifiedTeamVisibilityLegacy.find(teamName) == g_modifiedTeamVisibilityLegacy.end()) {
            jobject originalVis = env->CallObjectMethod(currentTeamObj, g_scorePlayerTeamGetNameTagVisibilityMethodLegacy);
            if (env->ExceptionCheck() || !originalVis) {
                env->ExceptionClear();
                if (originalVis) env->DeleteLocalRef(originalVis);
                env->DeleteLocalRef(currentTeamObj);
                return false;
            }
            jobject saved = env->NewGlobalRef(originalVis);
            env->DeleteLocalRef(originalVis);
            if (env->ExceptionCheck() || !saved) {
                env->ExceptionClear(); env->DeleteLocalRef(currentTeamObj); return false;
            }
            g_modifiedTeamVisibilityLegacy.emplace(teamName, saved);
        }

        // Apply NEVER
        env->CallVoidMethod(currentTeamObj, g_scorePlayerTeamSetNameTagVisibilityMethodLegacy, g_teamEnumVisibleNeverLegacy);
        if (env->ExceptionCheck()) env->ExceptionClear();

        env->DeleteLocalRef(currentTeamObj);
        return true;
    } else {
        // Player is not on any team. Add them to client-only hide team.
        if (!hideTeamObj || !g_scoreboardAddPlayerToTeamMethodLegacy) {
            env->DeleteLocalRef(jPlayerName);
            return false;
        }

        static const char* kHideTeamName = "lc_hide_tags";
        jstring jHideTeamName = env->NewStringUTF(kHideTeamName);
        if (!jHideTeamName) {
            env->DeleteLocalRef(jPlayerName);
            return false;
        }

        jboolean added = env->CallBooleanMethod(scoreboardObj, g_scoreboardAddPlayerToTeamMethodLegacy, jPlayerName, jHideTeamName);
        bool ok = !env->ExceptionCheck();
        if (!ok) env->ExceptionClear();

        if (ok) {
            g_lcHideTagsMembersLegacy.insert(playerName);
        }

        env->DeleteLocalRef(jHideTeamName);
        env->DeleteLocalRef(jPlayerName);
        return ok && (added == JNI_TRUE || added == JNI_FALSE);
    }
}

static void RestoreLegacyVanillaNametagSuppression(JNIEnv* env, jobject scoreboardObj) {
    if (!env || !scoreboardObj) {
        for (auto& entry : g_modifiedTeamVisibilityLegacy) {
            if (entry.second && env) env->DeleteGlobalRef(entry.second);
        }
        g_modifiedTeamVisibilityLegacy.clear();
        g_lcHideTagsMembersLegacy.clear();
        return;
    }

    // 1. Restore NameTagVisibility on every team we modified
    if (g_scoreboardGetTeamMethodLegacy && g_scorePlayerTeamSetNameTagVisibilityMethodLegacy) {
        for (auto it = g_modifiedTeamVisibilityLegacy.begin(); it != g_modifiedTeamVisibilityLegacy.end(); ++it) {
            jstring jTeamName = env->NewStringUTF(it->first.c_str());
            if (jTeamName) {
                jobject teamObj = env->CallObjectMethod(scoreboardObj, g_scoreboardGetTeamMethodLegacy, jTeamName);
                if (!env->ExceptionCheck() && teamObj) {
                    jobject targetVis = it->second ? it->second : g_teamEnumVisibleAlwaysLegacy;
                    if (targetVis) {
                        env->CallVoidMethod(teamObj, g_scorePlayerTeamSetNameTagVisibilityMethodLegacy, targetVis);
                        if (env->ExceptionCheck()) env->ExceptionClear();
                    }
                    env->DeleteLocalRef(teamObj);
                } else {
                    env->ExceptionClear();
                }
                env->DeleteLocalRef(jTeamName);
            }
            if (it->second) {
                env->DeleteGlobalRef(it->second);
            }
        }
    } else {
        for (auto& entry : g_modifiedTeamVisibilityLegacy) {
            if (entry.second) env->DeleteGlobalRef(entry.second);
        }
    }
    g_modifiedTeamVisibilityLegacy.clear();

    // 2. Remove team-less players from lc_hide_tags without touching a
    //    server-managed team they may have joined since suppression began.
    jobject hideTeamObj = nullptr;
    if (g_scoreboardGetTeamMethodLegacy) {
        jstring jHideTeamName = env->NewStringUTF("lc_hide_tags");
        if (jHideTeamName) {
            hideTeamObj = env->CallObjectMethod(scoreboardObj, g_scoreboardGetTeamMethodLegacy, jHideTeamName);
            if (env->ExceptionCheck()) { env->ExceptionClear(); hideTeamObj = nullptr; }
            env->DeleteLocalRef(jHideTeamName);
        }
    }
    if (g_scoreboardRemovePlayerFromTeamsMethodLegacy) {
        for (const auto& playerName : g_lcHideTagsMembersLegacy) {
            jstring jPlayerName = env->NewStringUTF(playerName.c_str());
            if (!jPlayerName) continue;
            bool inHideTeam = hideTeamObj != nullptr;
            if (hideTeamObj && g_scoreboardGetPlayersTeamMethodLegacy) {
                jobject currentTeam = env->CallObjectMethod(scoreboardObj, g_scoreboardGetPlayersTeamMethodLegacy, jPlayerName);
                if (env->ExceptionCheck()) { env->ExceptionClear(); currentTeam = nullptr; }
                inHideTeam = currentTeam && env->IsSameObject(currentTeam, hideTeamObj) == JNI_TRUE;
                if (currentTeam) env->DeleteLocalRef(currentTeam);
            }
            if (inHideTeam) {
                env->CallBooleanMethod(scoreboardObj, g_scoreboardRemovePlayerFromTeamsMethodLegacy, jPlayerName);
                if (env->ExceptionCheck()) env->ExceptionClear();
            }
            env->DeleteLocalRef(jPlayerName);
        }
    }
    g_lcHideTagsMembersLegacy.clear();

    // 3. Remove lc_hide_tags team
    if (hideTeamObj && g_scoreboardRemoveTeamMethodLegacy) {
        env->CallVoidMethod(scoreboardObj, g_scoreboardRemoveTeamMethodLegacy, hideTeamObj);
        if (env->ExceptionCheck()) env->ExceptionClear();
    }
    if (hideTeamObj) env->DeleteLocalRef(hideTeamObj);
    else if (g_scoreboardGetTeamMethodLegacy && g_scoreboardRemoveTeamMethodLegacy) {
        jstring jHideTeamName = env->NewStringUTF("lc_hide_tags");
        if (jHideTeamName) {
            jobject hideTeam = env->CallObjectMethod(scoreboardObj, g_scoreboardGetTeamMethodLegacy, jHideTeamName);
            if (!env->ExceptionCheck() && hideTeam) {
                env->CallVoidMethod(scoreboardObj, g_scoreboardRemoveTeamMethodLegacy, hideTeam);
                if (env->ExceptionCheck()) env->ExceptionClear();
                env->DeleteLocalRef(hideTeam);
            } else {
                env->ExceptionClear();
            }
            env->DeleteLocalRef(jHideTeamName);
        }
    }
}

static void TryResolveChestEspMappings(JNIEnv* env) {
    TRACE_PATH("enter");
    TRACE_BRANCH("envAvailable", env != nullptr);
    if (!env) return;

    bool alreadyResolved = (g_tileEntityPosField && g_blockPosGetX && g_blockPosGetY && g_blockPosGetZ);
    TRACE_BRANCH("alreadyResolved", alreadyResolved);
    if (alreadyResolved) return;

    jobject gcl = EnsureGameClassLoader(env);

    if (!g_tileEntityPosField) {
        jclass teClass = nullptr;
        if (gcl) teClass = LoadClassWithLoader(env, gcl, "net.minecraft.tileentity.TileEntity");
        TRACE_BRANCH("tileEntityLoadClassHit", teClass != nullptr);
        if (!teClass) {
            teClass = lc::FindClass(env, "net/minecraft/tileentity/TileEntity");
            TRACE_BRANCH("tileEntityFindClassHit", teClass != nullptr);
            if (env->ExceptionCheck()) env->ExceptionClear();
        }
        if (teClass) {
            g_tileEntityPosField = lc::FieldID(env, teClass, "pos", "Lnet/minecraft/util/BlockPos;");
            TRACE_BRANCH("tileEntityPosCanonicalHit", g_tileEntityPosField != nullptr);
            if (!g_tileEntityPosField) {
                env->ExceptionClear();
                g_tileEntityPosField = lc::FieldID(env, teClass, "field_174879_c", "Lnet/minecraft/util/BlockPos;");
                TRACE_BRANCH("tileEntityPosSrgHit", g_tileEntityPosField != nullptr);
            }
            if (!g_tileEntityPosField) env->ExceptionClear();
        }
    }

    if (!g_blockPosGetX || !g_blockPosGetY || !g_blockPosGetZ) {
        jclass bpClass = nullptr;
        if (gcl) bpClass = LoadClassWithLoader(env, gcl, "net.minecraft.util.BlockPos");
        TRACE_BRANCH("blockPosLoadClassHit", bpClass != nullptr);
        if (!bpClass) {
            bpClass = lc::FindClass(env, "net/minecraft/util/BlockPos");
            TRACE_BRANCH("blockPosFindClassHit", bpClass != nullptr);
            if (env->ExceptionCheck()) env->ExceptionClear();
        }
        if (bpClass) {
            if (!g_blockPosGetX) {
                g_blockPosGetX = env->GetMethodID(bpClass, "getX", "()I");
                if (!g_blockPosGetX) {
                    env->ExceptionClear();
                    g_blockPosGetX = lc::MethodID(env, bpClass, "func_177958_n", "()I");
                }
                if (!g_blockPosGetX) env->ExceptionClear();
            }
            if (!g_blockPosGetY) {
                g_blockPosGetY = env->GetMethodID(bpClass, "getY", "()I");
                if (!g_blockPosGetY) {
                    env->ExceptionClear();
                    g_blockPosGetY = lc::MethodID(env, bpClass, "func_177956_o", "()I");
                }
                if (!g_blockPosGetY) env->ExceptionClear();
            }
            if (!g_blockPosGetZ) {
                g_blockPosGetZ = env->GetMethodID(bpClass, "getZ", "()I");
                if (!g_blockPosGetZ) {
                    env->ExceptionClear();
                    g_blockPosGetZ = lc::MethodID(env, bpClass, "func_177952_p", "()I");
                }
                if (!g_blockPosGetZ) env->ExceptionClear();
            }
        }
    }
}

static bool NeedsInWorldCriticalRefresh() {
    bool need = !g_thePlayerField
        || !g_getHealthMethod
        || !g_posXField
        || !g_posYField
        || !g_posZField
        || !g_currentScreenField
        || !g_rotationYawField
        || !g_rotationPitchField
        || !g_getNameMethod
        || (!g_objectMouseOverField && !g_pointedEntityField)
        || !g_typeOfHitField
        || !g_enumNameMethod
        || !g_inventoryField
        || !g_getHeldItemMethod;
    TRACE_BRANCH("needsInWorldCriticalRefresh", need);
    return need;
}

static bool HasLiveWorld(JNIEnv* env) {
    if (!env || !g_mcInstance || !g_theWorldField) return false;
    jobject world = env->GetObjectField(g_mcInstance, g_theWorldField);
    bool hasWorld = (world != nullptr);
    if (env->ExceptionCheck()) {
        env->ExceptionClear();
        hasWorld = false;
    }
    if (world) env->DeleteLocalRef(world);
    return hasWorld;
}

static bool HasLivePlayer(JNIEnv* env) {
    if (!env || !g_mcInstance || !g_thePlayerField) return false;
    jobject player = env->GetObjectField(g_mcInstance, g_thePlayerField);
    bool hasPlayer = (player != nullptr);
    if (env->ExceptionCheck()) {
        env->ExceptionClear();
        hasPlayer = false;
    }
    if (player) env->DeleteLocalRef(player);
    return hasPlayer;
}

void MaybeRefreshMappings(JNIEnv* env) {
    TRACE_PATH("enter");
    bool prerequisites = TRACE_IF("prerequisitesMet", (env && g_jvm));
    if (!prerequisites) return;
    TryResolveScreenFieldDirect(env);
    TryResolveHoldingBlockMappings(env);
    TryResolvePlayerCoreMappings(env);
    TryResolveChestEspMappings(env);

    static DWORD nextCoreRetryAt = 0;
    static DWORD coreRetryDelayMs = 10000;
    static DWORD nextInWorldWarnAt = 0;
    static bool hadWorld = false;
    static bool hadReadyPlayer = false;

    bool hasWorld = HasLiveWorld(env);
    bool hasReadyPlayer = hasWorld && HasLivePlayer(env);
    TRACE_BRANCH("hasWorld", hasWorld);
    TRACE_BRANCH("hasReadyPlayer", hasReadyPlayer);
    bool worldBecameAvailable = hasWorld && !hadWorld;
    bool playerReadyBecameAvailable = hasReadyPlayer && !hadReadyPlayer;
    hadWorld = hasWorld;
    hadReadyPlayer = hasReadyPlayer;

    if (worldBecameAvailable) {
        Log("World detected; running lightweight mapping recovery.");
    }
    if (playerReadyBecameAvailable) {
        Log("Local player ready; running lightweight mapping recovery.");
    }

    bool needCoreRefresh = NeedsCoreMappingRefresh();
    bool needRenderFallback = hasReadyPlayer && NeedsRenderRecoveryMappings();
    bool needInWorldRecovery = hasReadyPlayer && NeedsInWorldCriticalRefresh();
    TRACE_BRANCH("needCoreRefresh", needCoreRefresh);
    TRACE_BRANCH("needRenderFallback", needRenderFallback);
    TRACE_BRANCH("needInWorldRecovery", needInWorldRecovery);

    if (!needCoreRefresh) {
        if (needInWorldRecovery) {
            DWORD now = GetTickCount();
            if (now >= nextInWorldWarnAt) {
                nextInWorldWarnAt = now + 30000;
                Log("In-world mappings incomplete; using lightweight recovery only.");
            }
        }
        if (needRenderFallback) {
            TryFallbackRenderRecovery(env, hasReadyPlayer);
        }
        return;
    }

    DWORD now = GetTickCount();
    bool coreRetryDue = now >= nextCoreRetryAt;
    TRACE_BRANCH("coreRetryDue", coreRetryDue);
    if (!coreRetryDue) return;

    Log("Core mappings incomplete, retrying heavy discovery...");
    bool ok = RunHeavyDiscovery(env, "core-refresh");
    TryResolveScreenFieldDirect(env);
    TryResolveHoldingBlockMappings(env);
    TryResolvePlayerCoreMappings(env);
    TryResolveChestEspMappings(env);
    TryResolveWorldMappings(env);
    TryResolveRenderMappings(env, false);

    bool stillNeedCore = NeedsCoreMappingRefresh();
    if (stillNeedCore) {
        coreRetryDelayMs = (std::min)(coreRetryDelayMs * 2, (DWORD)120000);
        Log((ok ? "Mapping refresh partial" : "Mapping refresh failed")
            + std::string("; next retry in ")
            + std::to_string(coreRetryDelayMs) + "ms");
    } else {
        coreRetryDelayMs = 10000;
        Log("Mapping refresh complete");
        if (needRenderFallback) {
            TryFallbackRenderRecovery(env, hasReadyPlayer);
        }
    }
    nextCoreRetryAt = now + coreRetryDelayMs;
}

static void ResetKillAuraLegacyTargetCaches(JNIEnv* env) {
    if (env && g_kaLegacyLivingClass) env->DeleteGlobalRef(g_kaLegacyLivingClass);
    if (env && g_kaLegacyPlayerClass) env->DeleteGlobalRef(g_kaLegacyPlayerClass);
    for (int i = 0; i < 2; ++i) {
        if (env && g_kaLegacyBossClasses[i]) env->DeleteGlobalRef(g_kaLegacyBossClasses[i]);
        if (env && g_kaLegacyMobClasses[i]) env->DeleteGlobalRef(g_kaLegacyMobClasses[i]);
        if (env && g_kaLegacyAnimalClasses[i]) env->DeleteGlobalRef(g_kaLegacyAnimalClasses[i]);
        if (env && g_kaLegacyGolemClasses[i]) env->DeleteGlobalRef(g_kaLegacyGolemClasses[i]);
        g_kaLegacyBossClasses[i] = nullptr;
        g_kaLegacyMobClasses[i] = nullptr;
        g_kaLegacyAnimalClasses[i] = nullptr;
        g_kaLegacyGolemClasses[i] = nullptr;
    }
    if (env && g_kaLegacySilverfishClass) env->DeleteGlobalRef(g_kaLegacySilverfishClass);
    g_kaLegacyLivingClass = nullptr;
    g_kaLegacyPlayerClass = nullptr;
    g_kaLegacySilverfishClass = nullptr;
    g_kaLegacyGetEntityId = nullptr;
    g_kaLegacyLivingArmorMethod = nullptr;
    g_kaLegacyLivingHurtField = nullptr;
    g_kaLegacyTargetClassesTried = false;
    g_killAuraGetEyeHeight = nullptr;
    g_killAuraIsSneaking = nullptr;
    LockGuard targetLock(g_killAuraTargetMutex);
    g_killAuraLiveTargetId = -1;
    g_killAuraLiveTargetKey.clear();
}

static jclass LoadKillAuraLegacyClassGroup(JNIEnv* env, const char* const* names) {
    if (!env || !names) return nullptr;
    jobject gcl = EnsureGameClassLoader(env);
    for (int i = 0; names[i]; ++i) {
        jclass local = nullptr;
        if (gcl) local = LoadClassWithLoader(env, gcl, names[i]);
        if (env->ExceptionCheck()) { env->ExceptionClear(); local = nullptr; }
        if (!local) {
            std::string path(names[i]);
            std::replace(path.begin(), path.end(), '.', '/');
            local = env->FindClass(path.c_str());
            if (env->ExceptionCheck()) { env->ExceptionClear(); local = nullptr; }
        }
        if (local) {
            jclass global = (jclass)env->NewGlobalRef(local);
            env->DeleteLocalRef(local);
            return global;
        }
    }
    return nullptr;
}

static void EnsureKillAuraTargetClassesLegacy(JNIEnv* env) {
    if (g_kaLegacyTargetClassesTried || !env) return;
    if (!EnsureGameClassLoader(env)) return;
    g_kaLegacyTargetClassesTried = true;
    static const char* living[] = {
        "net.minecraft.entity.EntityLivingBase", "pr", "net.minecraft.entity.LivingEntity", nullptr
    };
    static const char* player[] = {
        "net.minecraft.entity.player.EntityPlayer", "wn", "net.minecraft.entity.player.PlayerEntity", nullptr
    };
    static const char* dragon[] = {
        "net.minecraft.entity.boss.EntityDragon", "ug", nullptr
    };
    static const char* wither[] = {
        "net.minecraft.entity.boss.EntityWither", "uk", nullptr
    };
    static const char* mobInterface[] = {
        "net.minecraft.entity.monster.IMob", "vq", nullptr
    };
    static const char* mobBase[] = {
        "net.minecraft.entity.monster.EntityMob", "vv", nullptr
    };
    static const char* animal[] = {
        "net.minecraft.entity.passive.EntityAnimal", "tm", nullptr
    };
    static const char* tameable[] = {
        "net.minecraft.entity.passive.EntityTameable", "qa", nullptr
    };
    static const char* golem[] = {
        "net.minecraft.entity.monster.EntityGolem", "tq", nullptr
    };
    static const char* ironGolem[] = {
        "net.minecraft.entity.monster.EntityIronGolem", "ty", nullptr
    };
    static const char* silverfish[] = {
        "net.minecraft.entity.monster.EntitySilverfish", "vz", nullptr
    };
    g_kaLegacyLivingClass = LoadKillAuraLegacyClassGroup(env, living);
    g_kaLegacyPlayerClass = LoadKillAuraLegacyClassGroup(env, player);
    g_kaLegacyBossClasses[0] = LoadKillAuraLegacyClassGroup(env, dragon);
    g_kaLegacyBossClasses[1] = LoadKillAuraLegacyClassGroup(env, wither);
    g_kaLegacyMobClasses[0] = LoadKillAuraLegacyClassGroup(env, mobInterface);
    g_kaLegacyMobClasses[1] = LoadKillAuraLegacyClassGroup(env, mobBase);
    g_kaLegacyAnimalClasses[0] = LoadKillAuraLegacyClassGroup(env, animal);
    g_kaLegacyAnimalClasses[1] = LoadKillAuraLegacyClassGroup(env, tameable);
    g_kaLegacyGolemClasses[0] = LoadKillAuraLegacyClassGroup(env, golem);
    g_kaLegacyGolemClasses[1] = LoadKillAuraLegacyClassGroup(env, ironGolem);
    g_kaLegacySilverfishClass = LoadKillAuraLegacyClassGroup(env, silverfish);
    if (g_kaLegacyLivingClass) {
        g_kaLegacyLivingArmorMethod = env->GetMethodID(g_kaLegacyLivingClass,
            "getTotalArmorValue", "()I");
        if (env->ExceptionCheck() || !g_kaLegacyLivingArmorMethod) {
            env->ExceptionClear();
            g_kaLegacyLivingArmorMethod = lc::MethodID(env, g_kaLegacyLivingClass,
                "func_70658_aO", "()I");
            if (env->ExceptionCheck()) { env->ExceptionClear(); g_kaLegacyLivingArmorMethod = nullptr; }
        }
        g_kaLegacyLivingHurtField = env->GetFieldID(g_kaLegacyLivingClass, "hurtTime", "I");
        if (env->ExceptionCheck() || !g_kaLegacyLivingHurtField) {
            env->ExceptionClear();
            g_kaLegacyLivingHurtField = lc::FieldID(env, g_kaLegacyLivingClass,
                "field_70737_aN", "I");
            if (env->ExceptionCheck()) { env->ExceptionClear(); g_kaLegacyLivingHurtField = nullptr; }
        }
    }
}

static bool KillAuraInstanceOfAnyLegacy(JNIEnv* env, jobject obj, jclass* classes, int count) {
    for (int i = 0; i < count; ++i) {
        if (classes[i] && env->IsInstanceOf(obj, classes[i]) == JNI_TRUE) return true;
    }
    return false;
}

static int KillAuraCategoryLegacy(JNIEnv* env, jobject candidate, bool isPlayer) {
    if (isPlayer) return lc::target::CATEGORY_PLAYER;
    EnsureKillAuraTargetClassesLegacy(env);
    if (g_kaLegacyLivingClass &&
        env->IsInstanceOf(candidate, g_kaLegacyLivingClass) != JNI_TRUE)
        return lc::target::CATEGORY_OTHER;
    if (KillAuraInstanceOfAnyLegacy(env, candidate, g_kaLegacyBossClasses, 2))
        return lc::target::CATEGORY_BOSS;
    if (g_kaLegacySilverfishClass &&
        env->IsInstanceOf(candidate, g_kaLegacySilverfishClass) == JNI_TRUE)
        return lc::target::CATEGORY_SILVERFISH;
    if (KillAuraInstanceOfAnyLegacy(env, candidate, g_kaLegacyGolemClasses, 2))
        return lc::target::CATEGORY_GOLEM;
    if (KillAuraInstanceOfAnyLegacy(env, candidate, g_kaLegacyAnimalClasses, 2))
        return lc::target::CATEGORY_ANIMAL;
    if (KillAuraInstanceOfAnyLegacy(env, candidate, g_kaLegacyMobClasses, 2))
        return lc::target::CATEGORY_MOB;
    return lc::target::CATEGORY_OTHER;
}

static int KillAuraEntityIdLegacy(JNIEnv* env, jobject entity) {
    if (!env || !entity) return -1;
    if (!g_kaLegacyGetEntityId) {
        jclass cls = env->GetObjectClass(entity);
        if (cls) {
            g_kaLegacyGetEntityId = env->GetMethodID(cls, "getEntityId", "()I");
            if (env->ExceptionCheck() || !g_kaLegacyGetEntityId) {
                env->ExceptionClear();
                g_kaLegacyGetEntityId = lc::MethodID(env, cls, "func_145782_y", "()I");
                if (env->ExceptionCheck()) { env->ExceptionClear(); g_kaLegacyGetEntityId = nullptr; }
            }
            env->DeleteLocalRef(cls);
        }
    }
    if (!g_kaLegacyGetEntityId) return -1;
    const jint id = env->CallIntMethod(entity, g_kaLegacyGetEntityId);
    if (env->ExceptionCheck()) { env->ExceptionClear(); return -1; }
    return static_cast<int>(id);
}

static std::string KillAuraTargetKeyLegacy(JNIEnv* env, jobject entity, bool isPlayer) {
    if (isPlayer) return GetStablePlayerName(env, entity);
    // Non-players are keyed by entity id only; the player-name path can fall
    // back to GameProfile accessors that are not valid on arbitrary mobs.
    const int id = KillAuraEntityIdLegacy(env, entity);
    if (id >= 0) return std::string("entity#") + std::to_string(id);
    return std::string("entity");
}

// Shared-check facts for a 1.8.9 candidate. KillAura and Murder Mystery both
// call lc::target::Evaluate on these.
static lc::target::Facts BuildTargetFactsLegacy(JNIEnv* env, jobject self, jobject candidate,
                                                bool queryTeam, bool queryBot) {
    lc::target::Facts f;
    f.isSelf = env->IsSameObject(candidate, self) == JNI_TRUE;
    if (f.isSelf) return f;
    EnsureKillAuraTargetClassesLegacy(env);
    if (g_kaLegacyPlayerClass)
        f.isPlayer = env->IsInstanceOf(candidate, g_kaLegacyPlayerClass) == JNI_TRUE;
    f.category = KillAuraCategoryLegacy(env, candidate, f.isPlayer);
    if (queryTeam && f.isPlayer && g_killAuraIsSameTeam) {
        jboolean teammate = env->CallBooleanMethod(self, g_killAuraIsSameTeam, candidate);
        if (env->ExceptionCheck()) { env->ExceptionClear(); teammate = JNI_FALSE; }
        f.teammate = teammate == JNI_TRUE;
    }
    if (f.isPlayer || f.category != lc::target::CATEGORY_OTHER) {
        if (g_getHealthMethod) {
            f.health = env->CallFloatMethod(candidate, g_getHealthMethod);
            if (env->ExceptionCheck()) { env->ExceptionClear(); f.health = 0.0f; }
        } else {
            f.healthKnown = false;
        }
    } else {
        f.healthKnown = false;
    }
    f.stableName = KillAuraTargetKeyLegacy(env, candidate, f.isPlayer);
    f.botLike = queryBot && f.isPlayer && !f.stableName.empty() &&
        LooksLikeFakePlayerLine(f.stableName);
    return f;
}

static void EnsureVelocityMappings(JNIEnv* env, jobject playerObj) {
    if (!env || !playerObj) return;
    if (g_hurtTimeField) return;

    jclass playerCls = env->GetObjectClass(playerObj);
    if (!playerCls) {
        if (env->ExceptionCheck()) env->ExceptionClear();
        return;
    }

    if (!g_hurtTimeField) {
        g_hurtTimeField = env->GetFieldID(playerCls, "hurtTime", "I");
        if (!g_hurtTimeField) {
            env->ExceptionClear();
            g_hurtTimeField = lc::FieldID(env, playerCls, "field_70737_aN", "I");
        }
        if (!g_hurtTimeField) env->ExceptionClear();
    }

    env->DeleteLocalRef(playerCls);
}

// ---- KillAura (legacy 1.8.9: OpenMyau C0A→C02 pre-C03 via Premotion) ----
static void KillAuraClearLookLegacy() {
    ka_premotion::SetSilentCombatAngles(false, 0.0f, 0.0f, 0.0f, false);
    ka_premotion::SetVisibleCombatAngles(false, 0.0f, 0.0f, 0.0f, false);
}

static void KillAuraResetState(JNIEnv* env) {
    g_killAuraRuntime.ResetCombatState(false);
    g_exclusiveArbiter.Release(lc::ExclusiveResource::UseItem, lc::ExclusiveOwner::KillAuraBlock);
    KillAuraClearLookLegacy();
    ka_premotion::ClearPendingAttack(env);
    ka_premotion::ResetAttackReadiness();
    LockGuard targetLock(g_killAuraTargetMutex);
    g_killAuraLiveTargetKey.clear();
    g_killAuraLiveTargetId = -1;
}

static void KillAuraLogRejectLegacy(const std::string& reason) {
    const DWORD now = GetTickCount();
    if (g_lastKillAuraRejectLogMs != 0 && now - g_lastKillAuraRejectLogMs < 1000) return;
    g_lastKillAuraRejectLogMs = now;
    Log("KillAura: pending attack rejected (" + reason + ")");
}

static float KillAuraPlayerEyeHeightLegacy(JNIEnv* env, jobject player) {
    if (!env || !player) return 1.62f;
    if (g_killAuraGetEyeHeight) {
        const jfloat height = env->CallFloatMethod(player, g_killAuraGetEyeHeight);
        if (env->ExceptionCheck()) {
            env->ExceptionClear();
        } else if (std::isfinite((double)height) && height > 0.1f && height < 3.0f) {
            return (float)height;
        }
    }
    if (g_killAuraIsSneaking) {
        const jboolean sneaking = env->CallBooleanMethod(player, g_killAuraIsSneaking);
        if (env->ExceptionCheck()) env->ExceptionClear();
        else if (sneaking == JNI_TRUE) return 1.54f;
    }
    return 1.62f;
}

static bool KillAuraPacketAttackReady() {
    return g_killAuraSwingMethod && g_killAuraControllerAttack &&
        g_playerControllerField && g_killAuraTickField && g_killAuraSyncItemMethod;
}

static void KillAuraTryArmSendQueue(JNIEnv* env, jclass nhCls) {
    if (!env || !nhCls || g_killAuraSendQueueArmed) return;
    if (!g_killAuraC03Class || !g_killAuraC03Yaw || !g_killAuraC03Pitch) return;
    ka_premotion::BindC03LookFields(
        g_killAuraC03Class, g_killAuraC03Yaw, g_killAuraC03Pitch, g_killAuraC03Rotating);
    if (ka_premotion::ArmSendQueueHook(env, nhCls)) {
        g_killAuraSendQueueArmed = true;
        ka_premotion::ResumeAfterWorldChange();
    }
}

static void EnsureKillAuraJniLegacy(JNIEnv* env) {
    if (!env || !g_mcInstance || !g_mcClass) return;
    if (KillAuraPacketAttackReady() && g_rotationYawField && g_rotationPitchField && g_killAuraSensResolved
        && g_killAuraSendQueueArmed) {
        ka_premotion::BindRotationFields(
            g_rotationYawField, g_rotationPitchField,
            g_rotationYawHeadField, g_renderYawOffsetField);
        ka_premotion::BindPlayerPositionFields(g_posXField, g_posYField, g_posZField);
        if (g_mcInstance && g_thePlayerField)
            ka_premotion::BindMcPlayerLookup(g_mcInstance, g_thePlayerField);
        if (g_killAuraC03Class && g_killAuraC03Yaw && g_killAuraC03Pitch) {
            ka_premotion::BindC03LookFields(
                g_killAuraC03Class, g_killAuraC03Yaw, g_killAuraC03Pitch, g_killAuraC03Rotating);
            ka_premotion::ResumeAfterWorldChange();
        }
        if ((!g_killAuraGetEyeHeight || !g_killAuraIsSneaking) &&
            g_mcInstance && g_thePlayerField) {
            jobject eyePlayer = env->GetObjectField(g_mcInstance, g_thePlayerField);
            if (!env->ExceptionCheck() && eyePlayer) {
                jclass eyeCls = env->GetObjectClass(eyePlayer);
                for (int d = 0; eyeCls && d < 8; d++) {
                    lc::EnsureMethodID(env, eyeCls, &g_killAuraGetEyeHeight,
                        {"getEyeHeight", "func_70047_e"}, "()F");
                    lc::EnsureMethodID(env, eyeCls, &g_killAuraIsSneaking,
                        {"isSneaking", "func_70093_af"}, "()Z");
                    if (g_killAuraGetEyeHeight && g_killAuraIsSneaking) break;
                    jclass superCls = (jclass)env->GetSuperclass(eyeCls);
                    env->DeleteLocalRef(eyeCls);
                    eyeCls = superCls;
                }
                if (eyeCls) env->DeleteLocalRef(eyeCls);
                env->DeleteLocalRef(eyePlayer);
            } else if (env->ExceptionCheck()) {
                env->ExceptionClear();
            }
        }
        return;
    }

    DWORD now = GetTickCount();
    if (now < g_killAuraNextResolveMs) return;
    g_killAuraNextResolveMs = now + 1000;

    if (!g_playerControllerField) {
        g_playerControllerField = lc::FieldID(env, g_mcClass, "playerController",
            "Lnet/minecraft/client/multiplayer/PlayerControllerMP;");
        if (env->ExceptionCheck() || !g_playerControllerField) {
            env->ExceptionClear();
            g_playerControllerField = lc::FieldID(env, g_mcClass, "field_71442_b",
                "Lnet/minecraft/client/multiplayer/PlayerControllerMP;");
            if (env->ExceptionCheck()) { env->ExceptionClear(); g_playerControllerField = nullptr; }
        }
    }

    jobject gcl = EnsureGameClassLoader(env);

    // PlayerControllerMP.syncCurrentPlayItem
    if ((!g_killAuraSyncItemMethod || !g_killAuraControllerAttack) && g_playerControllerField) {
        jclass modeCls = nullptr;
        if (gcl) {
            modeCls = LoadClassWithLoader(env, gcl, "net.minecraft.client.multiplayer.PlayerControllerMP");
            if (env->ExceptionCheck()) { env->ExceptionClear(); modeCls = nullptr; }
        }
        if (!modeCls) {
            jobject controller = env->GetObjectField(g_mcInstance, g_playerControllerField);
            if (!env->ExceptionCheck() && controller) {
                modeCls = env->GetObjectClass(controller);
                if (env->ExceptionCheck()) { env->ExceptionClear(); modeCls = nullptr; }
                env->DeleteLocalRef(controller);
            } else if (env->ExceptionCheck()) {
                env->ExceptionClear();
            }
        }
        if (modeCls) {
            lc::EnsureMethodID(env, modeCls, &g_killAuraControllerAttack,
                {"attackEntity", "func_78764_a"},
                "(Lnet/minecraft/entity/player/EntityPlayer;Lnet/minecraft/entity/Entity;)V");
            lc::EnsureMethodID(env, modeCls, &g_killAuraSyncItemMethod,
                {"syncCurrentPlayItem", "func_78750_j"}, "()V");
            env->DeleteLocalRef(modeCls);
            if (g_killAuraSyncItemMethod)
                Log("KillAura: resolved PlayerControllerMP.syncCurrentPlayItem");
        }
    }

    if ((!g_killAuraSwingMethod || !g_killAuraTickField) && g_thePlayerField) {
        jobject player = env->GetObjectField(g_mcInstance, g_thePlayerField);
        if (env->ExceptionCheck()) { env->ExceptionClear(); player = nullptr; }
        if (player) {
            jclass cls = env->GetObjectClass(player);
            if (env->ExceptionCheck()) { env->ExceptionClear(); cls = nullptr; }
            if (cls) {
                lc::EnsureMethodID(env, cls, &g_killAuraSwingMethod, {"swingItem", "func_71038_i"}, "()V");
                lc::EnsureFieldID(env, cls, &g_killAuraTickField, {"ticksExisted", "field_70173_aa"}, "I");
                env->DeleteLocalRef(cls);
            }
            env->DeleteLocalRef(player);
        }
    }

    if (!g_killAuraAddToSendQueue) {
        jobject netHandler = nullptr;
        if (g_legacyMcGetNetHandlerMethod) {
            netHandler = env->CallObjectMethod(g_mcInstance, g_legacyMcGetNetHandlerMethod);
            if (env->ExceptionCheck()) { env->ExceptionClear(); netHandler = nullptr; }
        }
        if (!netHandler && g_mcClass) {
            jmethodID getNh = lc::MethodID(env, g_mcClass, "getNetHandler",
                "()Lnet/minecraft/client/network/NetHandlerPlayClient;");
            if (env->ExceptionCheck() || !getNh) {
                env->ExceptionClear();
                getNh = lc::MethodID(env, g_mcClass, "func_147114_u",
                    "()Lnet/minecraft/client/network/NetHandlerPlayClient;");
                if (env->ExceptionCheck()) { env->ExceptionClear(); getNh = nullptr; }
            }
            if (getNh) {
                g_legacyMcGetNetHandlerMethod = getNh;
                netHandler = env->CallObjectMethod(g_mcInstance, getNh);
                if (env->ExceptionCheck()) { env->ExceptionClear(); netHandler = nullptr; }
            }
        }
        if (netHandler) {
            jclass nhCls = env->GetObjectClass(netHandler);
            if (nhCls) {
                g_killAuraAddToSendQueue = lc::MethodID(env, nhCls, "addToSendQueue",
                    "(Lnet/minecraft/network/Packet;)V");
                if (env->ExceptionCheck() || !g_killAuraAddToSendQueue) {
                    env->ExceptionClear();
                    g_killAuraAddToSendQueue = lc::MethodID(env, nhCls, "func_147297_a",
                        "(Lnet/minecraft/network/Packet;)V");
                    if (env->ExceptionCheck()) { env->ExceptionClear(); g_killAuraAddToSendQueue = nullptr; }
                }
                if (g_killAuraAddToSendQueue)
                    Log("KillAura: resolved NetHandlerPlayClient.addToSendQueue");
                KillAuraTryArmSendQueue(env, nhCls);
                env->DeleteLocalRef(nhCls);
            }
            env->DeleteLocalRef(netHandler);
        }
    }

    // C03PacketPlayer yaw/pitch for Silent look patch in send-queue Premotion.
    if (!g_killAuraC03Class || !g_killAuraC03Yaw || !g_killAuraC03Pitch) {
        jobject gclC03 = EnsureGameClassLoader(env);
        jclass c03 = nullptr;
        if (gclC03) {
            c03 = LoadClassWithLoader(env, gclC03, "net.minecraft.network.play.client.C03PacketPlayer");
            if (env->ExceptionCheck()) { env->ExceptionClear(); c03 = nullptr; }
        }
        if (!c03) {
            c03 = lc::FindClass(env, "net/minecraft/network/play/client/C03PacketPlayer");
            if (env->ExceptionCheck()) { env->ExceptionClear(); c03 = nullptr; }
        }
        if (c03) {
            if (!g_killAuraC03Yaw) {
                g_killAuraC03Yaw = env->GetFieldID(c03, "yaw", "F");
                if (env->ExceptionCheck() || !g_killAuraC03Yaw) {
                    env->ExceptionClear();
                    g_killAuraC03Yaw = lc::FieldID(env, c03, "field_149476_e", "F");
                    if (env->ExceptionCheck()) { env->ExceptionClear(); g_killAuraC03Yaw = nullptr; }
                }
            }
            if (!g_killAuraC03Pitch) {
                g_killAuraC03Pitch = env->GetFieldID(c03, "pitch", "F");
                if (env->ExceptionCheck() || !g_killAuraC03Pitch) {
                    env->ExceptionClear();
                    g_killAuraC03Pitch = lc::FieldID(env, c03, "field_149473_f", "F");
                    if (env->ExceptionCheck()) { env->ExceptionClear(); g_killAuraC03Pitch = nullptr; }
                }
            }
            if (!g_killAuraC03Rotating) {
                g_killAuraC03Rotating = env->GetFieldID(c03, "rotating", "Z");
                if (env->ExceptionCheck() || !g_killAuraC03Rotating) {
                    env->ExceptionClear();
                    g_killAuraC03Rotating = lc::FieldID(env, c03, "field_149481_i", "Z");
                    if (env->ExceptionCheck()) { env->ExceptionClear(); g_killAuraC03Rotating = nullptr; }
                }
            }
            if (g_killAuraC03Yaw && g_killAuraC03Pitch) {
                if (!g_killAuraC03Class)
                    g_killAuraC03Class = (jclass)env->NewGlobalRef(c03);
                Log("KillAura: resolved C03PacketPlayer look fields");
            }
            env->DeleteLocalRef(c03);
        }
    }

    // Retry arm if addToSendQueue was resolved earlier but C03/retransform lagged.
    if (!g_killAuraSendQueueArmed && g_killAuraAddToSendQueue && g_killAuraC03Class) {
        jobject netHandlerArm = nullptr;
        if (g_legacyMcGetNetHandlerMethod) {
            netHandlerArm = env->CallObjectMethod(g_mcInstance, g_legacyMcGetNetHandlerMethod);
            if (env->ExceptionCheck()) { env->ExceptionClear(); netHandlerArm = nullptr; }
        }
        if (netHandlerArm) {
            jclass nhClsArm = env->GetObjectClass(netHandlerArm);
            if (nhClsArm) {
                KillAuraTryArmSendQueue(env, nhClsArm);
                env->DeleteLocalRef(nhClsArm);
            }
            env->DeleteLocalRef(netHandlerArm);
        }
    }

    if ((!g_rotationYawHeadField || !g_renderYawOffsetField || !g_onGroundField) && g_thePlayerField) {
        jobject player = env->GetObjectField(g_mcInstance, g_thePlayerField);
        if (!env->ExceptionCheck() && player) {
            jclass walk = env->GetObjectClass(player);
            for (int d = 0; walk && d < 8; d++) {
                if (!g_rotationYawHeadField) {
                    g_rotationYawHeadField = env->GetFieldID(walk, "rotationYawHead", "F");
                    if (env->ExceptionCheck() || !g_rotationYawHeadField) {
                        env->ExceptionClear();
                        g_rotationYawHeadField = lc::FieldID(env, walk, "field_70759_as", "F");
                        if (env->ExceptionCheck()) { env->ExceptionClear(); g_rotationYawHeadField = nullptr; }
                    }
                }
                if (!g_renderYawOffsetField) {
                    g_renderYawOffsetField = env->GetFieldID(walk, "renderYawOffset", "F");
                    if (env->ExceptionCheck() || !g_renderYawOffsetField) {
                        env->ExceptionClear();
                        g_renderYawOffsetField = lc::FieldID(env, walk, "field_70761_aq", "F");
                        if (env->ExceptionCheck()) { env->ExceptionClear(); g_renderYawOffsetField = nullptr; }
                    }
                }
                if (!g_onGroundField) {
                    g_onGroundField = env->GetFieldID(walk, "onGround", "Z");
                    if (env->ExceptionCheck() || !g_onGroundField) {
                        env->ExceptionClear();
                        g_onGroundField = lc::FieldID(env, walk, "field_70122_E", "Z");
                        if (env->ExceptionCheck()) { env->ExceptionClear(); g_onGroundField = nullptr; }
                    }
                }
                jclass superCls = (jclass)env->GetSuperclass(walk);
                env->DeleteLocalRef(walk);
                walk = superCls;
                if (g_rotationYawHeadField && g_renderYawOffsetField && g_onGroundField) break;
            }
            if (walk) env->DeleteLocalRef(walk);
            env->DeleteLocalRef(player);
        } else if (env->ExceptionCheck()) {
            env->ExceptionClear();
        }
    }

    if ((!g_killAuraGetEyeHeight || !g_killAuraIsSneaking) && g_thePlayerField) {
        jobject eyePlayer = env->GetObjectField(g_mcInstance, g_thePlayerField);
        if (!env->ExceptionCheck() && eyePlayer) {
            jclass eyeCls = env->GetObjectClass(eyePlayer);
            for (int d = 0; eyeCls && d < 8; d++) {
                lc::EnsureMethodID(env, eyeCls, &g_killAuraGetEyeHeight,
                    {"getEyeHeight", "func_70047_e"}, "()F");
                lc::EnsureMethodID(env, eyeCls, &g_killAuraIsSneaking,
                    {"isSneaking", "func_70093_af"}, "()Z");
                if (g_killAuraGetEyeHeight && g_killAuraIsSneaking) break;
                jclass superCls = (jclass)env->GetSuperclass(eyeCls);
                env->DeleteLocalRef(eyeCls);
                eyeCls = superCls;
            }
            if (eyeCls) env->DeleteLocalRef(eyeCls);
            env->DeleteLocalRef(eyePlayer);
        } else if (env->ExceptionCheck()) {
            env->ExceptionClear();
        }
    }

    if (!g_killAuraSensResolved && g_gameSettingsField) {
        g_killAuraSensResolved = true;
        jobject gs = env->GetObjectField(g_mcInstance, g_gameSettingsField);
        if (!env->ExceptionCheck() && gs) {
            jclass gsCls = env->GetObjectClass(gs);
            if (gsCls) {
                if (!g_mouseSensitivityField) {
                    g_mouseSensitivityField = env->GetFieldID(gsCls, "mouseSensitivity", "F");
                    if (env->ExceptionCheck() || !g_mouseSensitivityField) {
                        env->ExceptionClear();
                        g_mouseSensitivityField = lc::FieldID(env, gsCls, "field_74341_c", "F");
                        if (env->ExceptionCheck()) { env->ExceptionClear(); g_mouseSensitivityField = nullptr; }
                    }
                }
                env->DeleteLocalRef(gsCls);
            }
            if (g_mouseSensitivityField) {
                float sens = env->GetFloatField(gs, g_mouseSensitivityField);
                if (!env->ExceptionCheck() && std::isfinite(sens) && sens >= 0.0f && sens <= 1.0f)
                    g_killAuraMouseSens = sens;
                else
                    env->ExceptionClear();
            }
            env->DeleteLocalRef(gs);
        } else if (env->ExceptionCheck()) {
            env->ExceptionClear();
        }
    }

    ka_premotion::BindRotationFields(
        g_rotationYawField, g_rotationPitchField,
        g_rotationYawHeadField, g_renderYawOffsetField);
    ka_premotion::BindPlayerPositionFields(g_posXField, g_posYField, g_posZField);
    if (g_mcInstance && g_thePlayerField)
        ka_premotion::BindMcPlayerLookup(g_mcInstance, g_thePlayerField);
}

static void EnsureKillAuraAutoBlockLegacy(JNIEnv* env, jobject player) {
    if (!env || !player) return;
    jobject gcl = g_gameClassLoader;
    if (!gcl) gcl = EnsureGameClassLoader(env);
    if (!g_killAuraC08Class) {
        jclass cls = gcl ? LoadClassWithLoader(env, gcl, "net.minecraft.network.play.client.C08PacketPlayerBlockPlacement") : nullptr;
        if (cls) {
            g_killAuraC08Ctor = lc::MethodID(env, cls, "<init>", "(Lnet/minecraft/item/ItemStack;)V");
            if (env->ExceptionCheck()) { env->ExceptionClear(); g_killAuraC08Ctor = nullptr; }
            if (g_killAuraC08Ctor) g_killAuraC08Class = (jclass)env->NewGlobalRef(cls);
            env->DeleteLocalRef(cls);
        }
    }
    if (!g_killAuraC09Class) {
        jclass cls = gcl ? LoadClassWithLoader(env, gcl, "net.minecraft.network.play.client.C09PacketHeldItemChange") : nullptr;
        if (cls) {
            g_killAuraC09Ctor = env->GetMethodID(cls, "<init>", "(I)V");
            if (env->ExceptionCheck()) { env->ExceptionClear(); g_killAuraC09Ctor = nullptr; }
            if (g_killAuraC09Ctor) g_killAuraC09Class = (jclass)env->NewGlobalRef(cls);
            env->DeleteLocalRef(cls);
        }
    }
    if (!g_killAuraC07Class) {
        jclass packetCls = gcl ? LoadClassWithLoader(env, gcl, "net.minecraft.network.play.client.C07PacketPlayerDigging") : nullptr;
        jclass actionCls = gcl ? LoadClassWithLoader(env, gcl, "net.minecraft.network.play.client.C07PacketPlayerDigging$Action") : nullptr;
        jclass posCls = gcl ? LoadClassWithLoader(env, gcl, "net.minecraft.util.BlockPos") : nullptr;
        jclass facingCls = gcl ? LoadClassWithLoader(env, gcl, "net.minecraft.util.EnumFacing") : nullptr;
        if (packetCls && actionCls && posCls && facingCls) {
            g_killAuraC07Ctor = lc::MethodID(env, packetCls, "<init>",
                "(Lnet/minecraft/network/play/client/C07PacketPlayerDigging$Action;Lnet/minecraft/util/BlockPos;Lnet/minecraft/util/EnumFacing;)V");
            if (env->ExceptionCheck()) { env->ExceptionClear(); g_killAuraC07Ctor = nullptr; }
            jfieldID release = lc::StaticFieldID(env, actionCls, "RELEASE_USE_ITEM",
                "Lnet/minecraft/network/play/client/C07PacketPlayerDigging$Action;");
            if (env->ExceptionCheck()) { env->ExceptionClear(); release = nullptr; }
            jfieldID origin = nullptr;
            lc::EnsureStaticFieldID(env, posCls, &origin, {"ORIGIN", "field_177992_a"}, "Lnet/minecraft/util/BlockPos;");
            jfieldID down = lc::StaticFieldID(env, facingCls, "DOWN", "Lnet/minecraft/util/EnumFacing;");
            if (env->ExceptionCheck()) { env->ExceptionClear(); down = nullptr; }
            jobject releaseObj = release ? env->GetStaticObjectField(actionCls, release) : nullptr;
            jobject originObj = origin ? env->GetStaticObjectField(posCls, origin) : nullptr;
            jobject downObj = down ? env->GetStaticObjectField(facingCls, down) : nullptr;
            if (g_killAuraC07Ctor && releaseObj && originObj && downObj) {
                g_killAuraC07Class = (jclass)env->NewGlobalRef(packetCls);
                g_killAuraReleaseAction = env->NewGlobalRef(releaseObj);
                g_killAuraOriginPos = env->NewGlobalRef(originObj);
                g_killAuraFacingDown = env->NewGlobalRef(downObj);
            }
            if (releaseObj) env->DeleteLocalRef(releaseObj);
            if (originObj) env->DeleteLocalRef(originObj);
            if (downObj) env->DeleteLocalRef(downObj);
        }
        if (packetCls) env->DeleteLocalRef(packetCls);
        if (actionCls) env->DeleteLocalRef(actionCls);
        if (posCls) env->DeleteLocalRef(posCls);
        if (facingCls) env->DeleteLocalRef(facingCls);
    }
    jclass playerCls = env->GetObjectClass(player);
    if (playerCls) {
        lc::EnsureMethodID(env, playerCls, &g_killAuraSetItemInUse, {"setItemInUse", "func_71008_a"}, "(Lnet/minecraft/item/ItemStack;I)V");
        lc::EnsureMethodID(env, playerCls, &g_killAuraStopUsingItem, {"stopUsingItem", "func_71034_by"}, "()V");
        lc::EnsureMethodID(env, playerCls, &g_killAuraIsUsingItem, {"isUsingItem", "func_71039_bw"}, "()Z");
        env->DeleteLocalRef(playerCls);
    }
    if (g_inventoryField && (!g_killAuraCurrentItemField || !g_killAuraGetStackInSlot)) {
        jobject inventory = env->GetObjectField(player, g_inventoryField);
        if (!env->ExceptionCheck() && inventory) {
            jclass invCls = env->GetObjectClass(inventory);
            lc::EnsureFieldID(env, invCls, &g_killAuraCurrentItemField, {"currentItem", "field_70461_c"}, "I");
            lc::EnsureMethodID(env, invCls, &g_killAuraGetStackInSlot, {"getStackInSlot", "func_70301_a"}, "(I)Lnet/minecraft/item/ItemStack;");
            if (invCls) env->DeleteLocalRef(invCls);
            env->DeleteLocalRef(inventory);
        } else env->ExceptionClear();
    }
}

static bool KillAuraSendPacketLegacy(JNIEnv* env, jobject packet) {
    if (!env || !packet || !g_killAuraAddToSendQueue || !g_legacyMcGetNetHandlerMethod) return false;
    jobject netHandler = env->CallObjectMethod(g_mcInstance, g_legacyMcGetNetHandlerMethod);
    if (env->ExceptionCheck() || !netHandler) { env->ExceptionClear(); return false; }
    env->CallVoidMethod(netHandler, g_killAuraAddToSendQueue, packet);
    bool ok = !env->ExceptionCheck();
    if (!ok) env->ExceptionClear();
    env->DeleteLocalRef(netHandler);
    return ok;
}

static jobject KillAuraHeldStackLegacy(JNIEnv* env, jobject player) {
    if (!env || !player) return nullptr;
    if (g_getHeldItemMethod) {
        jobject stack = env->CallObjectMethod(player, g_getHeldItemMethod);
        if (!env->ExceptionCheck()) return stack;
        env->ExceptionClear();
    }
    if (g_inventoryField && g_getCurrentItemMethod) {
        jobject inventory = env->GetObjectField(player, g_inventoryField);
        if (!env->ExceptionCheck() && inventory) {
            jobject stack = env->CallObjectMethod(inventory, g_getCurrentItemMethod);
            if (env->ExceptionCheck()) { env->ExceptionClear(); stack = nullptr; }
            env->DeleteLocalRef(inventory);
            return stack;
        }
        env->ExceptionClear();
    }
    return nullptr;
}

static bool KillAuraStartBlockLegacy(JNIEnv* env, jobject player) {
    jobject stack = KillAuraHeldStackLegacy(env, player);
    if (!stack || !g_killAuraC08Class || !g_killAuraC08Ctor || !g_killAuraSetItemInUse) {
        if (stack) env->DeleteLocalRef(stack);
        return false;
    }
    jobject controller = env->GetObjectField(g_mcInstance, g_playerControllerField);
    if (env->ExceptionCheck() || !controller) {
        env->ExceptionClear();
        env->DeleteLocalRef(stack);
        return false;
    }
    env->CallVoidMethod(controller, g_killAuraSyncItemMethod);
    env->DeleteLocalRef(controller);
    if (env->ExceptionCheck()) {
        env->ExceptionClear();
        env->DeleteLocalRef(stack);
        return false;
    }
    jobject packet = env->NewObject(g_killAuraC08Class, g_killAuraC08Ctor, stack);
    bool ok = packet && !env->ExceptionCheck() && KillAuraSendPacketLegacy(env, packet);
    if (env->ExceptionCheck()) env->ExceptionClear();
    if (packet) env->DeleteLocalRef(packet);
    if (ok) {
        env->CallVoidMethod(player, g_killAuraSetItemInUse, stack, (jint)72000);
        if (env->ExceptionCheck()) { env->ExceptionClear(); ok = false; }
    }
    env->DeleteLocalRef(stack);
    return ok;
}

static bool KillAuraStopBlockLegacy(JNIEnv* env, jobject player) {
    if (!g_killAuraC07Class || !g_killAuraC07Ctor || !g_killAuraReleaseAction ||
        !g_killAuraOriginPos || !g_killAuraFacingDown || !g_killAuraStopUsingItem) return false;
    jobject packet = env->NewObject(g_killAuraC07Class, g_killAuraC07Ctor,
        g_killAuraReleaseAction, g_killAuraOriginPos, g_killAuraFacingDown);
    bool ok = packet && !env->ExceptionCheck() && KillAuraSendPacketLegacy(env, packet);
    if (env->ExceptionCheck()) env->ExceptionClear();
    if (packet) env->DeleteLocalRef(packet);
    if (ok) {
        env->CallVoidMethod(player, g_killAuraStopUsingItem);
        if (env->ExceptionCheck()) { env->ExceptionClear(); ok = false; }
    }
    return ok;
}

static bool KillAuraSendSlotLegacy(JNIEnv* env, int slot) {
    if (!g_killAuraC09Class || !g_killAuraC09Ctor) return false;
    jobject packet = env->NewObject(g_killAuraC09Class, g_killAuraC09Ctor, (jint)slot);
    bool ok = packet && !env->ExceptionCheck() && KillAuraSendPacketLegacy(env, packet);
    if (env->ExceptionCheck()) env->ExceptionClear();
    if (packet) env->DeleteLocalRef(packet);
    return ok;
}

static int KillAuraCurrentSlotLegacy(JNIEnv* env, jobject player) {
    if (!g_inventoryField || !g_killAuraCurrentItemField) return -1;
    jobject inv = env->GetObjectField(player, g_inventoryField);
    if (env->ExceptionCheck() || !inv) { env->ExceptionClear(); return -1; }
    int slot = env->GetIntField(inv, g_killAuraCurrentItemField);
    if (env->ExceptionCheck()) { env->ExceptionClear(); slot = -1; }
    env->DeleteLocalRef(inv);
    return slot;
}

static int KillAuraFindSlotLegacy(JNIEnv* env, jobject player, int current, bool swordOnly) {
    if (!g_inventoryField || !g_killAuraGetStackInSlot) return -1;
    jobject inv = env->GetObjectField(player, g_inventoryField);
    if (env->ExceptionCheck() || !inv) { env->ExceptionClear(); return -1; }
    int fallback = -1;
    for (int slot = 0; slot < 9; ++slot) {
        if (slot == current) continue;
        jobject stack = env->CallObjectMethod(inv, g_killAuraGetStackInSlot, (jint)slot);
        if (env->ExceptionCheck()) { env->ExceptionClear(); stack = nullptr; }
        if (!stack && !swordOnly) { env->DeleteLocalRef(inv); return slot; }
        if (stack && swordOnly) {
            jclass stackCls = env->GetObjectClass(stack);
            jmethodID getItem = stackCls ? lc::MethodID(env, stackCls, "getItem", "()Lnet/minecraft/item/Item;") : nullptr;
            if (env->ExceptionCheck() || !getItem) {
                env->ExceptionClear();
                getItem = stackCls ? lc::MethodID(env, stackCls, "func_77973_b", "()Lnet/minecraft/item/Item;") : nullptr;
                if (env->ExceptionCheck()) { env->ExceptionClear(); getItem = nullptr; }
            }
            jobject item = getItem ? env->CallObjectMethod(stack, getItem) : nullptr;
            bool sword = item && g_itemSwordClass && env->IsInstanceOf(item, g_itemSwordClass) == JNI_TRUE;
            if (item) env->DeleteLocalRef(item);
            if (stackCls) env->DeleteLocalRef(stackCls);
            if (sword) { env->DeleteLocalRef(stack); env->DeleteLocalRef(inv); return slot; }
        } else if (stack && fallback < 0) fallback = slot;
        if (stack) env->DeleteLocalRef(stack);
    }
    env->DeleteLocalRef(inv);
    return swordOnly ? -1 : (fallback >= 0 ? fallback : ((current + 8) % 9));
}

static bool KillAuraValidateAttackLegacy(JNIEnv* env, jobject selfObj, jobject targetObj,
                                         bool requireObservedLook) {
    if (!env || !selfObj || !targetObj || !g_gameHwnd || GetForegroundWindow() != g_gameHwnd) return false;
    double range;
    bool checkScreen;
    {
        LockGuard lock(g_configMutex);
        if (!g_config.killAura) return false;
        range = g_config.killAuraAttackRange;
        checkScreen = g_config.killAuraInventoryCheck;
    }
    if (checkScreen) {
        if (!g_currentScreenField) return false;
        jobject screen = env->GetObjectField(g_mcInstance, g_currentScreenField);
        if (env->ExceptionCheck()) { env->ExceptionClear(); return false; }
        if (screen) { env->DeleteLocalRef(screen); return false; }
    }
    if (env->IsSameObject(selfObj, targetObj) == JNI_TRUE) {
        KillAuraLogRejectLegacy("self target");
        return false;
    }
    const bool isPlayer = g_kaLegacyPlayerClass &&
        env->IsInstanceOf(targetObj, g_kaLegacyPlayerClass) == JNI_TRUE;
    const std::string key = KillAuraTargetKeyLegacy(env, targetObj, isPlayer);
    const int id = KillAuraEntityIdLegacy(env, targetObj);
    bool matches;
    {
        LockGuard lock(g_killAuraTargetMutex);
        matches = !g_killAuraLiveTargetKey.empty() &&
            killaura::SameKillAuraTarget(g_killAuraLiveTargetKey, g_killAuraLiveTargetId, key, id);
    }
    if (!matches) {
        KillAuraLogRejectLegacy("stale or switched target identity");
        return false;
    }
    if (g_getHealthMethod) {
        const jfloat health = env->CallFloatMethod(targetObj, g_getHealthMethod);
        if (env->ExceptionCheck()) {
            env->ExceptionClear();
            KillAuraLogRejectLegacy("target health unreadable");
            return false;
        }
        if (!std::isfinite((double)health) || health <= 0.0f) {
            KillAuraLogRejectLegacy("target is dead");
            return false;
        }
    }
    if (!g_posXField || !g_posYField || !g_posZField ||
        !g_rotationYawField || !g_rotationPitchField) {
        KillAuraLogRejectLegacy("missing entity/player mappings");
        return false;
    }
    const double tx = env->GetDoubleField(targetObj, g_posXField);
    const double ty = env->GetDoubleField(targetObj, g_posYField);
    const double tz = env->GetDoubleField(targetObj, g_posZField);
    if (env->ExceptionCheck()) { env->ExceptionClear(); KillAuraLogRejectLegacy("target position unreadable"); return false; }
    const double sx = env->GetDoubleField(selfObj, g_posXField);
    const double sy = env->GetDoubleField(selfObj, g_posYField);
    const double sz = env->GetDoubleField(selfObj, g_posZField);
    if (env->ExceptionCheck()) { env->ExceptionClear(); KillAuraLogRejectLegacy("self position unreadable"); return false; }
    if (!std::isfinite(tx) || !std::isfinite(ty) || !std::isfinite(tz) ||
        !std::isfinite(sx) || !std::isfinite(sy) || !std::isfinite(sz)) {
        KillAuraLogRejectLegacy("non-finite live position");
        return false;
    }
    float lookYaw = 0.0f, lookPitch = 0.0f;
    if (requireObservedLook) {
        if (!ka_premotion::LastObservedLook(&lookYaw, &lookPitch)) {
            KillAuraLogRejectLegacy("no observed outbound look");
            return false;
        }
    } else {
        lookYaw = env->GetFloatField(selfObj, g_rotationYawField);
        lookPitch = env->GetFloatField(selfObj, g_rotationPitchField);
        if (env->ExceptionCheck()) { env->ExceptionClear(); KillAuraLogRejectLegacy("look unreadable"); return false; }
    }
    if (!std::isfinite(lookYaw) || !std::isfinite(lookPitch)) {
        KillAuraLogRejectLegacy("non-finite observed look");
        return false;
    }
    const float eyeHeight = KillAuraPlayerEyeHeightLegacy(env, selfObj);
    const killaura::Vec3 eyes = { sx, sy + (double)eyeHeight, sz };
    double minX, minY, minZ, maxX, maxY, maxZ;
    saaim::PlayerAabb(tx, ty, tz, &minX, &minY, &minZ, &maxX, &maxY, &maxZ);
    const killaura::Box targetBox = { minX, minY, minZ, maxX, maxY, maxZ };
    const killaura::Angles look = { lookYaw, lookPitch };
    if (!killaura::AttackRayHitsBox(eyes, look, targetBox,
            range)) {
        KillAuraLogRejectLegacy("live target outside eye-box reach or observed look ray miss");
        return false;
    }
    return true;
}

static bool KillAuraTryAttackLegacy(JNIEnv* env, jobject selfPlayer, jobject target) {
    if (!env || !g_mcInstance || !KillAuraPacketAttackReady() ||
        !KillAuraValidateAttackLegacy(env, selfPlayer, target, true)) return false;
    jobject controller = env->GetObjectField(g_mcInstance, g_playerControllerField);
    if (env->ExceptionCheck() || !controller) { env->ExceptionClear(); return false; }
    // Vanilla controller handles held-item sync, attack and local effects.
    const bool fired = SessionHelperBridge::Attack(env, controller, selfPlayer, target,
        g_killAuraControllerAttack, g_killAuraSwingMethod, nullptr) ==
        SessionHelperBridge::AttackResult::Attacked;
    env->DeleteLocalRef(controller);
    return fired;
}

static bool KillAuraPremotionAttackHandler(JNIEnv* env, jobject selfPlayer, jobject target) {
    const bool fired = KillAuraTryAttackLegacy(env, selfPlayer, target);
    g_killAuraRuntime.CompleteAttack(fired, GetTickCount64());
    return fired;
}

static bool KillAuraHoldingWeaponLegacy(JNIEnv* env, jobject player) {
    if (!env || !player) return false;

    jobject stack = nullptr;
    if (g_inventoryField && g_getCurrentItemMethod) {
        jobject inv = env->GetObjectField(player, g_inventoryField);
        if (!env->ExceptionCheck() && inv) {
            stack = env->CallObjectMethod(inv, g_getCurrentItemMethod);
            if (env->ExceptionCheck()) { env->ExceptionClear(); stack = nullptr; }
            env->DeleteLocalRef(inv);
        } else if (env->ExceptionCheck()) {
            env->ExceptionClear();
        }
    }
    if (!stack && g_getHeldItemMethod) {
        stack = env->CallObjectMethod(player, g_getHeldItemMethod);
        if (env->ExceptionCheck()) { env->ExceptionClear(); stack = nullptr; }
    }
    if (!stack) return false;

    bool ok = false;
    jclass stCls = env->GetObjectClass(stack);
    jmethodID getItem = nullptr;
    if (stCls) {
        getItem = lc::MethodID(env, stCls, "getItem", "()Lnet/minecraft/item/Item;");
        if (env->ExceptionCheck() || !getItem) {
            env->ExceptionClear();
            getItem = lc::MethodID(env, stCls, "func_77973_b", "()Lnet/minecraft/item/Item;");
            if (env->ExceptionCheck()) { env->ExceptionClear(); getItem = nullptr; }
        }
        env->DeleteLocalRef(stCls);
    }
    if (getItem) {
        jobject item = env->CallObjectMethod(stack, getItem);
        if (!env->ExceptionCheck() && item) {
            if (g_itemSwordClass && env->IsInstanceOf(item, g_itemSwordClass) == JNI_TRUE) {
                ok = true;
            } else {
                jclass itemCls = env->GetObjectClass(item);
                std::string cn = itemCls ? GetClassNameFromClass(env, itemCls) : "";
                if (itemCls) env->DeleteLocalRef(itemCls);
                // ItemSword and ItemAxe are C_<hash> on a gen2 client, where the
                // lowercased simple-name test below finds neither word. MatchesClass runs
                // on the name as read back, because it compares case-sensitively.
                const bool calamusSwordOrAxe =
                    calamus189::MatchesClass(cn.c_str(), "net/minecraft/item/ItemSword")
                    || calamus189::MatchesClass(cn.c_str(), "net/minecraft/item/ItemAxe");
                for (size_t i = 0; i < cn.size(); i++)
                    cn[i] = (char)std::tolower((unsigned char)cn[i]);
                ok = calamusSwordOrAxe
                    || cn.find("sword") != std::string::npos || cn.find("axe") != std::string::npos;
            }
            env->DeleteLocalRef(item);
        } else {
            env->ExceptionClear();
        }
    }
    env->DeleteLocalRef(stack);
    return ok;
}

static void SetKillAuraUnavailableReasonLegacy(const std::string& reason) {
    LockGuard lk(g_killAuraUnavailableMutex);
    if (g_killAuraUnavailableReason != reason) {
        g_killAuraUnavailableReason = reason;
        if (!reason.empty()) Log("KillAura unavailable: " + reason);
    }
    if (!reason.empty()) { g_killAuraHasTarget = false; g_killAuraBlocking = false; }
}

static bool KillAuraReadKeyLegacy(JNIEnv* env, bool useKey, bool* mapped) {
    if (mapped) *mapped = false;
    if (!env || !g_mcInstance || !g_gameSettingsField) return false;
    jobject settings = env->GetObjectField(g_mcInstance, g_gameSettingsField);
    if (env->ExceptionCheck() || !settings) { env->ExceptionClear(); return false; }
    jclass settingsCls = env->GetObjectClass(settings);
    if (settingsCls && !(useKey ? g_killAuraUseKeyField : g_killAuraAttackKeyField)) {
        const char* names[] = {
            useKey ? "keyBindUseItem" : "keyBindAttack",
            useKey ? "field_74313_G" : "field_74312_F",
            nullptr
        };
        for (int i = 0; names[i]; ++i) {
            jfieldID field = lc::FieldID(env, settingsCls, names[i], "Lnet/minecraft/client/settings/KeyBinding;");
            if (env->ExceptionCheck()) { env->ExceptionClear(); field = nullptr; }
            if (field) {
                if (useKey) g_killAuraUseKeyField = field; else g_killAuraAttackKeyField = field;
                break;
            }
        }
    }
    jfieldID field = useKey ? g_killAuraUseKeyField : g_killAuraAttackKeyField;
    jobject key = field ? env->GetObjectField(settings, field) : nullptr;
    if (env->ExceptionCheck()) { env->ExceptionClear(); key = nullptr; }
    if (settingsCls) env->DeleteLocalRef(settingsCls);
    env->DeleteLocalRef(settings);
    if (!key) return false;
    jclass keyCls = env->GetObjectClass(key);
    lc::EnsureMethodID(env, keyCls, &g_killAuraKeyIsDown, {"isKeyDown", "func_151470_d"}, "()Z");
    bool down = false;
    if (g_killAuraKeyIsDown) {
        down = env->CallBooleanMethod(key, g_killAuraKeyIsDown) == JNI_TRUE;
        if (env->ExceptionCheck()) { env->ExceptionClear(); down = false; }
        else if (mapped) *mapped = true;
    }
    if (keyCls) env->DeleteLocalRef(keyCls);
    env->DeleteLocalRef(key);
    return down;
}

static bool KillAuraLookingAtBlockLegacy(JNIEnv* env) {
    if (!env || !g_mcInstance || !g_objectMouseOverField || !g_typeOfHitField || !g_enumNameMethod) return false;
    jobject hit = env->GetObjectField(g_mcInstance, g_objectMouseOverField);
    if (env->ExceptionCheck() || !hit) { env->ExceptionClear(); return false; }
    jobject type = env->GetObjectField(hit, g_typeOfHitField);
    if (env->ExceptionCheck() || !type) { env->ExceptionClear(); type = nullptr; }
    bool block = false;
    if (type) {
        jstring name = (jstring)env->CallObjectMethod(type, g_enumNameMethod);
        if (!env->ExceptionCheck() && name) {
            const char* chars = env->GetStringUTFChars(name, nullptr);
            block = chars && std::strcmp(chars, "BLOCK") == 0;
            if (chars) env->ReleaseStringUTFChars(name, chars);
            env->DeleteLocalRef(name);
        } else env->ExceptionClear();
        env->DeleteLocalRef(type);
    }
    env->DeleteLocalRef(hit);
    return block;
}

static void ResolveKillAuraCandidateFiltersLegacy(JNIEnv* env, jobject selfObj) {
    if (!env || !selfObj || (g_killAuraCanSeeEntity && g_killAuraIsSameTeam)) return;
    jclass walk = env->GetObjectClass(selfObj);
    for (int depth = 0; walk && depth < 10; ++depth) {
        if (!g_killAuraCanSeeEntity) {
            g_killAuraCanSeeEntity = lc::MethodID(env, walk, "canEntityBeSeen",
                "(Lnet/minecraft/entity/Entity;)Z");
            if (env->ExceptionCheck() || !g_killAuraCanSeeEntity) {
                env->ExceptionClear();
                g_killAuraCanSeeEntity = lc::MethodID(env, walk, "func_70685_l",
                    "(Lnet/minecraft/entity/Entity;)Z");
                if (env->ExceptionCheck()) { env->ExceptionClear(); g_killAuraCanSeeEntity = nullptr; }
            }
        }
        if (!g_killAuraIsSameTeam) {
            g_killAuraIsSameTeam = lc::MethodID(env, walk, "isOnSameTeam",
                "(Lnet/minecraft/entity/EntityLivingBase;)Z");
            if (env->ExceptionCheck() || !g_killAuraIsSameTeam) {
                env->ExceptionClear();
                g_killAuraIsSameTeam = lc::MethodID(env, walk, "func_142014_c",
                    "(Lnet/minecraft/entity/EntityLivingBase;)Z");
                if (env->ExceptionCheck()) { env->ExceptionClear(); g_killAuraIsSameTeam = nullptr; }
            }
        }
        jclass parent = (jclass)env->GetSuperclass(walk);
        env->DeleteLocalRef(walk);
        walk = parent;
    }
    if (walk) env->DeleteLocalRef(walk);
}

// ---- Premotion per-tick resource gate (legacy 1.8.9) -----------------------
// Auto-block packets (C07 release / C08 use / C09 slot) are emitted here —
// once per outbound movement packet, strictly between two C03s — instead of on
// the worker thread. This keeps use-item and attack packets in separate server
// ticks (Rise BadPacketsComponent discipline): the gate denies a queued attack
// on any tick that carried a use/dig/slot packet, and releases blocking when
// target/blocking conditions are lost so attacks never land while the server
// still considers the sword in use.

static jfieldID g_killAuraControllerHittingField = nullptr;

static bool KillAuraReadDiggingOrPlacingLegacy(JNIEnv* env) {
    if (!env || !g_mcInstance) return false;
    bool digging = false;
    if (!g_killAuraControllerHittingField && g_playerControllerField) {
        jobject controller = env->GetObjectField(g_mcInstance, g_playerControllerField);
        if (env->ExceptionCheck()) { env->ExceptionClear(); controller = nullptr; }
        if (controller) {
            jclass ctrlCls = env->GetObjectClass(controller);
            if (env->ExceptionCheck()) { env->ExceptionClear(); ctrlCls = nullptr; }
            if (ctrlCls) {
                lc::EnsureFieldID(env, ctrlCls, &g_killAuraControllerHittingField,
                    {"isHittingBlock", "field_78778_j", "i"}, "Z");
                env->DeleteLocalRef(ctrlCls);
            }
            env->DeleteLocalRef(controller);
        }
    }
    if (g_killAuraControllerHittingField && g_playerControllerField) {
        jobject controller = env->GetObjectField(g_mcInstance, g_playerControllerField);
        if (env->ExceptionCheck()) { env->ExceptionClear(); controller = nullptr; }
        if (controller) {
            digging = env->GetBooleanField(controller, g_killAuraControllerHittingField) == JNI_TRUE;
            if (env->ExceptionCheck()) { env->ExceptionClear(); digging = false; }
            env->DeleteLocalRef(controller);
        }
    }
    return digging;
}

struct LegacyKillAuraGateHost : lc::game::KillAuraGateHost {
    JNIEnv* env;
    jobject selfObj;
    LegacyKillAuraGateHost(JNIEnv* e, jobject s) : env(e), selfObj(s) {}
    bool attackPending() override { return ka_premotion::AttackPending(); }
    int playerTick() override {
        if (!g_killAuraTickField) return -1;
        int tick = env->GetIntField(selfObj, g_killAuraTickField);
        if (env->ExceptionCheck()) { env->ExceptionClear(); return -1; }
        return tick;
    }

    bool ready() override { return true; }
    bool readUsingItem(bool& out) override {
        if (!g_killAuraIsUsingItem) return false;
        out = env->CallBooleanMethod(selfObj, g_killAuraIsUsingItem) == JNI_TRUE;
        if (env->ExceptionCheck()) { env->ExceptionClear(); return false; }
        return true;
    }
    void noteBlockReleased() override { ka_premotion::NoteBlockReleased(); }
    bool diggingOrPlacing() override { return KillAuraReadDiggingOrPlacingLegacy(env); }
    bool slotsSynced() override { return true; }
    bool stopBlock() override { return KillAuraStopBlockLegacy(env, selfObj); }
    bool startBlock() override { return KillAuraStartBlockLegacy(env, selfObj); }
    bool sendSlot(int slot) override { return KillAuraSendSlotLegacy(env, slot); }
    void setBlocking(bool blocking) override {
        LockGuard lk(g_killAuraUnavailableMutex);
        g_killAuraBlocking = blocking;
    }
    void observeUseItem() override {
        ObserveExclusiveResource(lc::ExclusiveResource::UseItem, lc::ExclusiveOwner::KillAuraBlock);
    }
    void releaseUseItem() override {
        g_exclusiveArbiter.Release(lc::ExclusiveResource::UseItem, lc::ExclusiveOwner::KillAuraBlock);
    }
    void setUnavailable(const std::string& reason) override {
        SetKillAuraUnavailableReasonLegacy(reason);
    }
};

static bool KillAuraPremotionTickGate(JNIEnv* env, jobject selfObj) {
    if (g_blockInModule.active() || g_clutchModule.active() || freecam_jvmti::BlocksInteraction()) {
        ka_premotion::ClearPendingAttack(env);
        return false;
    }
    if (!env || !selfObj || !g_mcInstance) return true;
    LegacyKillAuraGateHost host(env, selfObj);
    return lc::game::RunKillAuraGateStep(g_killAuraRuntime, g_killAuraGate, host, false);
}

static void UpdateKillAuraLegacy(JNIEnv* env, const Config& cfg) {
    if (!cfg.killAura) {
        g_killAuraRuntime.ResetForDisable(true);
        SetKillAuraUnavailableReasonLegacy("");
        { LockGuard lk(g_killAuraUnavailableMutex); g_killAuraHasTarget = false; g_killAuraBlocking = false; }
        KillAuraResetState(env);
        g_killAuraGate.Disarm();
        g_killAuraGate.ClearTarget();
        ka_premotion::SetRotationDependent(false);
        ka_premotion::SuspendForWorldChange(env);
        return;
    }
    if (!env || !g_mcInstance) return;
    ka_premotion::SetRotationDependent(cfg.killAuraRotMode != killaura::ROT_NONE);
    ka_premotion::SetSilentTickStamp(cfg.killAuraMoveFix != killaura::MOVE_FIX_NONE);
    if (g_blockInModule.active() || g_clutchModule.active()) {
        KillAuraClearLookLegacy();
        ka_premotion::ClearPendingAttack(env);
        g_killAuraGate.Publish(cfg, false, false, -1, -1, -1);
        return;
    }

    DWORD now = GetTickCount();
    if (!g_killAuraRuntime.BeginScanTick(now)) return;
    if (!SessionHelperBridge::EnsureCombat(env, g_mcInstance)) {
        SetKillAuraUnavailableReasonLegacy("Combat helper unavailable, retrying.");
        KillAuraClearLookLegacy();
        ka_premotion::ClearPendingAttack(env);
        g_killAuraGate.Disarm();
        return;
    }

    static std::string s_lastKillAuraConfigSummary;
    std::string kaSummary = lc::game::KillAuraConfigSummary(cfg, (int)ka_premotion::GetBackend());
    if (kaSummary != s_lastKillAuraConfigSummary) {
        s_lastKillAuraConfigSummary = kaSummary;
        Log("KillAura config: " + s_lastKillAuraConfigSummary);
    }

    const bool wantAllEntitiesLegacy = cfg.killAuraBosses || cfg.killAuraMobs ||
        cfg.killAuraAnimals || cfg.killAuraGolems || cfg.killAuraSilverfish;
    if (!cfg.killAuraPlayers && !wantAllEntitiesLegacy) {
        SetKillAuraUnavailableReasonLegacy("No target categories enabled.");
        KillAuraClearLookLegacy();
        return;
    }
    if (cfg.killAuraWeaponsOnly && cfg.killAuraAllowTools) {
        SetKillAuraUnavailableReasonLegacy("Allow-tools class mappings are not validated on this legacy runtime.");
        KillAuraClearLookLegacy();
        return;
    }
    // Resume/arm the Premotion backend BEFORE gating silent modes on
    // IsOperational(). After SuspendForWorldChange the hook is suspended and
    // the heartbeat is stale; checking availability first made resumption
    // unreachable, so silent rotations stayed dead until Legit was selected.
    EnsureKillAuraJniLegacy(env);
    TryResolvePlayerCoreMappings(env);
    if (now >= g_killAuraNextPremotionRefreshMs) {
        g_killAuraNextPremotionRefreshMs = now + 1500;
        // EnsureKillAuraJniLegacy / KillAuraTryArmSendQueue rebind C03 then resume.
        if (g_killAuraSendQueueArmed && g_killAuraC03Class && g_killAuraC03Yaw && g_killAuraC03Pitch) {
            ka_premotion::BindC03LookFields(
                g_killAuraC03Class, g_killAuraC03Yaw, g_killAuraC03Pitch, g_killAuraC03Rotating);
            if (g_mcInstance && g_thePlayerField)
                ka_premotion::BindMcPlayerLookup(g_mcInstance, g_thePlayerField);
            ka_premotion::ResumeAfterWorldChange();
        }
        ka_premotion::RefreshTargets(env);
    }

    const std::string premotionReasonLegacy = lc::game::KillAuraPremotionUnavailableReason(
        ka_premotion::GetBackend() == ka_premotion::HOOK_PACKET_RETRANSFORM,
        ka_premotion::IsOperational());
    if (!premotionReasonLegacy.empty()) {
        SetKillAuraUnavailableReasonLegacy(premotionReasonLegacy);
        ka_premotion::ClearPendingAttack(env);
        g_killAuraGate.Disarm();
        KillAuraClearLookLegacy();
        return;
    }

    bool attackKeyMapped = false, useKeyMapped = false;
    const bool attackHeld = KillAuraReadKeyLegacy(env, false, &attackKeyMapped);
    const bool useHeld = KillAuraReadKeyLegacy(env, true, &useKeyMapped);
    if (cfg.killAuraRequirePress && !attackKeyMapped) {
        SetKillAuraUnavailableReasonLegacy("Missing legacy attack KeyBinding.isKeyDown mapping.");
        KillAuraClearLookLegacy();
        return;
    }
    if (cfg.killAuraAutoBlockRequirePress && !useKeyMapped) {
        SetKillAuraUnavailableReasonLegacy("Missing legacy use-item KeyBinding.isKeyDown mapping.");
        KillAuraClearLookLegacy();
        return;
    }
    if ((cfg.killAuraRequirePress && !attackHeld) ||
        (cfg.killAuraAutoBlockRequirePress && !useHeld) ||
        (!cfg.killAuraAllowMining && attackHeld && KillAuraLookingAtBlockLegacy(env))) {
        KillAuraClearLookLegacy();
        ka_premotion::ClearPendingAttack(env);
        return;
    }

    if (cfg.killAuraInventoryCheck && g_currentScreenField) {
        jobject screen = env->GetObjectField(g_mcInstance, g_currentScreenField);
        if (env->ExceptionCheck()) { env->ExceptionClear(); screen = nullptr; }
        if (screen) {
            env->DeleteLocalRef(screen);
            KillAuraClearLookLegacy();
            ka_premotion::ClearPendingAttack(env);
            return;
        }
    }

    if (!KillAuraPacketAttackReady() || !g_rotationYawField || !g_rotationPitchField ||
        !g_theWorldField || !g_thePlayerField || !g_posXField || !g_posYField ||
        !g_posZField || !g_getHealthMethod || !g_listSizeMethod || !g_listGetMethod) {
        if (!g_loggedKillAuraAttackFail && !KillAuraPacketAttackReady()) {
            g_loggedKillAuraAttackFail = true;
            Log("KillAura: vanilla attack, swing or player tick unavailable");
        }
        KillAuraClearLookLegacy();
        return;
    }

    jobject worldObj = env->GetObjectField(g_mcInstance, g_theWorldField);
    if (env->ExceptionCheck()) { env->ExceptionClear(); worldObj = nullptr; }
    jobject selfObj = env->GetObjectField(g_mcInstance, g_thePlayerField);
    if (env->ExceptionCheck()) { env->ExceptionClear(); selfObj = nullptr; }
    if (!worldObj || !selfObj) {
        if (worldObj) env->DeleteLocalRef(worldObj);
        if (selfObj) env->DeleteLocalRef(selfObj);
        // Left world / dimension switch — disarm Premotion before C03/player go stale.
        ka_premotion::SuspendForWorldChange(env);
        return;
    }
    EnsureKillAuraTargetClassesLegacy(env);
    if (wantAllEntitiesLegacy &&
        ((!g_kaLegacyPlayerClass) ||
         (cfg.killAuraBosses && !g_kaLegacyBossClasses[0] && !g_kaLegacyBossClasses[1]) ||
         (cfg.killAuraMobs && !g_kaLegacyMobClasses[0] && !g_kaLegacyMobClasses[1]) ||
         (cfg.killAuraAnimals && !g_kaLegacyAnimalClasses[0] && !g_kaLegacyAnimalClasses[1]) ||
         (cfg.killAuraGolems && !g_kaLegacyGolemClasses[0] && !g_kaLegacyGolemClasses[1]) ||
         (cfg.killAuraSilverfish && !g_kaLegacySilverfishClass))) {
        SetKillAuraUnavailableReasonLegacy("Selected category has no resolved entity-class mapping on this legacy runtime.");
        KillAuraClearLookLegacy();
        env->DeleteLocalRef(worldObj);
        env->DeleteLocalRef(selfObj);
        return;
    }
    ResolveKillAuraCandidateFiltersLegacy(env, selfObj);
    if (!cfg.killAuraThroughWalls && !g_killAuraCanSeeEntity) {
        SetKillAuraUnavailableReasonLegacy("Missing EntityLivingBase.canEntityBeSeen(Entity) mapping required by Through Walls=false.");
        KillAuraClearLookLegacy();
        env->DeleteLocalRef(worldObj); env->DeleteLocalRef(selfObj); return;
    }
    if (cfg.killAuraTeams && !g_killAuraIsSameTeam) {
        SetKillAuraUnavailableReasonLegacy("Missing EntityPlayer.isOnSameTeam(EntityLivingBase) mapping required by Teams filter.");
        KillAuraClearLookLegacy();
        env->DeleteLocalRef(worldObj); env->DeleteLocalRef(selfObj); return;
    }
    EnsureKillAuraAutoBlockLegacy(env, selfObj);
    if (!g_killAuraIsUsingItem) {
        SetKillAuraUnavailableReasonLegacy("Missing player item-use mapping.");
        KillAuraClearLookLegacy();
        ka_premotion::ClearPendingAttack(env);
        env->DeleteLocalRef(worldObj); env->DeleteLocalRef(selfObj); return;
    }
    SetKillAuraUnavailableReasonLegacy("");

    // Tab-out guard: when the game window is not foreground, stop attacking and
    // blocking immediately (matches AutoRod / FastPlace eligibility). Without
    // this the aura keeps fighting while you are tabbed into the Aoko GUI.
    if (!g_gameHwnd || GetForegroundWindow() != g_gameHwnd) {
        KillAuraClearLookLegacy();
        ka_premotion::ClearPendingAttack(env);
        g_killAuraGate.Publish(cfg, false, g_killAuraGate.CanBlock(), -1, -1, -1);
        env->DeleteLocalRef(worldObj);
        env->DeleteLocalRef(selfObj);
        return;
    }

    if (cfg.killAuraWeaponsOnly && !KillAuraHoldingWeaponLegacy(env, selfObj)) {
        env->DeleteLocalRef(worldObj);
        env->DeleteLocalRef(selfObj);
        KillAuraClearLookLegacy();
        return;
    }

    if (wantAllEntitiesLegacy && !g_loadedEntityListField) {
        jclass worldCls = env->GetObjectClass(worldObj);
        if (env->ExceptionCheck()) { env->ExceptionClear(); worldCls = nullptr; }
        if (worldCls) {
            g_loadedEntityListField = lc::FieldID(env, worldCls, "loadedEntityList", "Ljava/util/List;");
            if (env->ExceptionCheck() || !g_loadedEntityListField) {
                env->ExceptionClear();
                g_loadedEntityListField = lc::FieldID(env, worldCls, "field_72996_f", "Ljava/util/List;");
                if (env->ExceptionCheck() || !g_loadedEntityListField) {
                    env->ExceptionClear();
                    g_loadedEntityListField = lc::FieldID(env, worldCls, "field_149116_f", "Ljava/util/List;");
                    if (env->ExceptionCheck()) env->ExceptionClear();
                }
            }
            env->DeleteLocalRef(worldCls);
        }
    }
    const jfieldID targetListField = wantAllEntitiesLegacy
        ? g_loadedEntityListField : g_playerEntitiesField;
    if (!targetListField) {
        SetKillAuraUnavailableReasonLegacy(wantAllEntitiesLegacy
            ? "Missing world loaded-entity list mapping required by selected non-player category."
            : "Missing player-entity list mapping required by player targeting.");
        env->DeleteLocalRef(worldObj);
        env->DeleteLocalRef(selfObj);
        KillAuraClearLookLegacy();
        return;
    }

    jobject listObj = env->GetObjectField(worldObj, targetListField);
    if (env->ExceptionCheck()) { env->ExceptionClear(); listObj = nullptr; }
    if (!listObj) {
        env->DeleteLocalRef(worldObj);
        env->DeleteLocalRef(selfObj);
        KillAuraClearLookLegacy();
        return;
    }

    double selfX = env->GetDoubleField(selfObj, g_posXField);
    double selfY = env->GetDoubleField(selfObj, g_posYField);
    double selfZ = env->GetDoubleField(selfObj, g_posZField);
    float clientYaw = env->GetFloatField(selfObj, g_rotationYawField);
    float clientPitch = env->GetFloatField(selfObj, g_rotationPitchField);
    if (env->ExceptionCheck()) {
        env->ExceptionClear();
        clientYaw = 0.0f;
        clientPitch = 0.0f;
    }
    const float playerEyeHeight = KillAuraPlayerEyeHeightLegacy(env, selfObj);

    int count = env->CallIntMethod(listObj, g_listSizeMethod);
    if (env->ExceptionCheck()) { env->ExceptionClear(); count = 0; }

    double attackRange = (double)cfg.killAuraAttackRange;
    const lc::game::KillAuraScanContext scan = lc::game::BuildKillAuraScanContext(
        cfg, selfX, selfY, selfZ, clientYaw);
    lc::game::KillAuraTargetAccumulator targets;
    targets.Begin(g_killAuraRuntime.currentTarget);
    jobject bestEnt = nullptr;
    jobject curEnt = nullptr;

    auto considerCandidateLegacy = [&](jobject candidate) {
        if (!candidate) return;
        if (env->IsSameObject(candidate, selfObj) == JNI_TRUE) return;
        if (!cfg.killAuraThroughWalls) {
            jboolean visible = env->CallBooleanMethod(selfObj, g_killAuraCanSeeEntity, candidate);
            if (env->ExceptionCheck()) { env->ExceptionClear(); visible = JNI_FALSE; }
            if (visible != JNI_TRUE) return;
        }

        double x = env->GetDoubleField(candidate, g_posXField);
        double y = env->GetDoubleField(candidate, g_posYField);
        double z = env->GetDoubleField(candidate, g_posZField);
        if (env->ExceptionCheck()) { env->ExceptionClear(); return; }
        double distSq = 0.0, distance = 0.0;
        float fovScore = 0.0f;
        if (!lc::game::KillAuraCandidatePosition(scan, x, y, z, distSq, distance, fovScore))
            return;

        lc::target::Facts facts = BuildTargetFactsLegacy(
            env, selfObj, candidate, cfg.killAuraTeams, cfg.killAuraBotCheck);
        if (!lc::target::IsValid(facts, scan.policy)) return;
        const float health = facts.health;

        int armor = 0;
        int hurtTime = 0;
        if (facts.isPlayer) {
            armor = g_getTotalArmorValueMethod
                ? env->CallIntMethod(candidate, g_getTotalArmorValueMethod) : 0;
            if (env->ExceptionCheck()) { env->ExceptionClear(); armor = 0; }
            hurtTime = g_hurtTimeField ? env->GetIntField(candidate, g_hurtTimeField) : 0;
            if (env->ExceptionCheck()) { env->ExceptionClear(); hurtTime = 0; }
        } else {
            armor = g_kaLegacyLivingArmorMethod
                ? env->CallIntMethod(candidate, g_kaLegacyLivingArmorMethod) : 0;
            if (env->ExceptionCheck()) { env->ExceptionClear(); armor = 0; }
            hurtTime = g_kaLegacyLivingHurtField
                ? env->GetIntField(candidate, g_kaLegacyLivingHurtField) : 0;
            if (env->ExceptionCheck()) { env->ExceptionClear(); hurtTime = 0; }
        }
        const lc::game::KillAuraCandidate scored = lc::game::MakeKillAuraCandidate(
            cfg, scan, facts.stableName, x, y, z, distSq, distance,
            health, armor, hurtTime, fovScore);
        const int flags = targets.Consider(scored);
        if ((flags & 1) != 0) {
            if (bestEnt) env->DeleteLocalRef(bestEnt);
            bestEnt = env->NewLocalRef(candidate);
        }
        if ((flags & 2) != 0) {
            if (curEnt) env->DeleteLocalRef(curEnt);
            curEnt = env->NewLocalRef(candidate);
        }
    };

    const int scanLimit = wantAllEntitiesLegacy ? (std::min)(count, 400) : count;
    for (int i = 0; i < scanLimit; i++) {
        jobject candidate = env->CallObjectMethod(listObj, g_listGetMethod, (jint)i);
        if (env->ExceptionCheck()) { env->ExceptionClear(); break; }
        if (!candidate) continue;
        considerCandidateLegacy(candidate);
        env->DeleteLocalRef(candidate);
    }

    const lc::game::KillAuraChoice choice = lc::game::SelectKillAuraTarget(
        g_killAuraRuntime, cfg, targets, now);
    if (choice.resetState) KillAuraResetState(env);
    const bool haveChosen = choice.haveChosen;
    const std::string& chosenName = choice.chosenName;
    jobject chosenEnt = nullptr;
    if (haveChosen && !chosenName.empty()) {
        jobject source = choice.chosenIsBest ? bestEnt : curEnt;
        if (source) chosenEnt = env->NewLocalRef(source);
    }
    if (bestEnt) env->DeleteLocalRef(bestEnt);
    if (curEnt) env->DeleteLocalRef(curEnt);
    {
        std::string liveKey;
        int liveId = -1;
        if (haveChosen && chosenEnt) {
            const bool targetIsPlayer = g_kaLegacyPlayerClass &&
                env->IsInstanceOf(chosenEnt, g_kaLegacyPlayerClass) == JNI_TRUE;
            liveKey = KillAuraTargetKeyLegacy(env, chosenEnt, targetIsPlayer);
            liveId = KillAuraEntityIdLegacy(env, chosenEnt);
        }
        LockGuard targetLock(g_killAuraTargetMutex);
        const bool targetChanged = !haveChosen ||
            liveKey != g_killAuraLiveTargetKey || liveId != g_killAuraLiveTargetId;
        if (targetChanged) {
            if (!g_killAuraLiveTargetKey.empty() || haveChosen)
                ka_premotion::ClearPendingAttack(env);
            ka_premotion::ResetAttackReadiness();
        }
        g_killAuraLiveTargetKey = liveKey;
        g_killAuraLiveTargetId = liveId;
        if (!haveChosen) ka_premotion::ResetAttackReadiness();
    }
    lc::game::LogKillAuraTargetAcquired(chosenName, chosenEnt != nullptr,
        [](const std::string& m) { Log(m); });
    { LockGuard lk(g_killAuraUnavailableMutex);
        g_killAuraHasTarget = haveChosen && chosenEnt;
        LockGuard actionLock(g_killAuraRuntime.actionMutex);
        g_killAuraBlocking = g_killAuraRuntime.autoBlockState.isBlocking;
        g_killAuraPhase18 = lc::game::ComputeKillAuraPhase(
            haveChosen, g_killAuraRuntime.autoBlockState.isBlocking,
            g_killAuraRuntime.Remaining(GetTickCount64()));
    }
    {
        int phaseNow = 0;
        { LockGuard lk(g_killAuraUnavailableMutex); phaseNow = g_killAuraPhase18; }
        lc::game::LogKillAuraPhaseChange(phaseNow,
            [](const std::string& m) { Log(m); });
    }

    // Auto-block packets no longer emit from this worker thread. The inputs are
    // published to the Premotion tick gate (KillAuraPremotionTickGate), which
    // performs them once per movement tick so use-item and attack land in
    // separate server ticks.
    const int gateCurrentSlot = KillAuraCurrentSlotLegacy(env, selfObj);
    const int gateEmptySlot = KillAuraFindSlotLegacy(env, selfObj, gateCurrentSlot, false);
    const int gateSwordSlot = KillAuraFindSlotLegacy(env, selfObj, gateCurrentSlot, true);
    g_killAuraGate.Publish(cfg,
        haveChosen && chosenEnt &&
        choice.distSq <= (double)cfg.killAuraAutoBlockRange * cfg.killAuraAutoBlockRange,
        KillAuraHoldingWeaponLegacy(env, selfObj),
        gateCurrentSlot, gateEmptySlot, gateSwordSlot);

    if (haveChosen && chosenEnt) {
        const lc::game::KillAuraCombatStep combat = lc::game::ComputeKillAuraCombatStepEx(
            g_killAuraRuntime, cfg, false, now, selfX, selfY, selfZ, playerEyeHeight,
            clientYaw, clientPitch, choice.x, choice.y, choice.z,
            choice.distSq, attackRange, g_killAuraMouseSens);
        if (combat.anglesFinite) {
            // None has no rotation; Legit and LockView publish visible look for
            // the client tick hook (never written from this 50 ms worker).
            // Grok is silent but only stamps when the client-cone engage gate passes.
            if (combat.stampSilent) {
                ka_premotion::SetVisibleCombatAngles(false, 0.0f, 0.0f, 0.0f, false);
                ka_premotion::SetSilentCombatAngles(true, combat.desired.yaw,
                    combat.desired.pitch, combat.desired.yaw, true);
            } else if (combat.silentMode ||
                       cfg.killAuraRotMode == killaura::ROT_NONE) {
                KillAuraClearLookLegacy();
            } else {
                ka_premotion::SetSilentCombatAngles(false, 0.0f, 0.0f, 0.0f, false);
                ka_premotion::SetVisibleCombatAngles(true,
                    combat.desired.yaw, combat.desired.pitch, combat.desired.yaw, true);
            }

            if (combat.onTarget && combat.inAttackRange) {
                // Prefer queue whenever Premotion is ready (Silent or Legit/Lock).
                const lc::game::KillAuraAttackDispatch dispatch =
                    lc::game::DispatchKillAuraAttack(g_killAuraRuntime, cfg,
                        ka_premotion::IsOperational(), GetTickCount64(),
                        [&]() { return ka_premotion::QueueAttack(env, chosenEnt); });
                if (dispatch == lc::game::KillAuraAttackDispatch::WaitingForPremotion &&
                    !g_loggedKillAuraSilentNoPremotion) {
                    g_loggedKillAuraSilentNoPremotion = true;
                    Log("KillAura: Premotion not armed yet; attacks waiting for send-queue hook");
                }
            }
        }
    } else {
        KillAuraClearLookLegacy();
        ka_premotion::ClearPendingAttack(env);
        LockGuard targetLock(g_killAuraTargetMutex);
        g_killAuraLiveTargetKey.clear();
        g_killAuraLiveTargetId = -1;
    }

    if (chosenEnt) env->DeleteLocalRef(chosenEnt);
    env->DeleteLocalRef(listObj);
    env->DeleteLocalRef(worldObj);
    env->DeleteLocalRef(selfObj);
}

static volatile LONG g_reachJvmtiArmed = 0;
static volatile LONG g_reachRetransformArmed = 0;
static volatile LONG g_reachClassHookToken = 0;
static jclass g_reachHelperClass = nullptr;
static std::string g_erGetMouseOverResolvedName;
static jmethodID g_reachHookedGetMouseOver = nullptr;
static jlocation g_reachReturnSites[16];
static int g_reachReturnSiteCount = 0;
static volatile LONG g_reachInExecution = 0;

static jfieldID g_entityRendererField = nullptr;
static jclass g_entityRendererClass = nullptr;
static jfieldID g_entityRendererPointedEntityField = nullptr;
static jmethodID g_entityRendererGetMouseOverMethod = nullptr;

static jclass g_playerControllerClass = nullptr;
static jmethodID g_getBlockReachDistanceMethod = nullptr;
static std::string g_pcExtendedReachResolvedName;

static jfieldID g_renderViewEntityField = nullptr;
static jmethodID g_getRenderViewEntityMethod = nullptr;

static jmethodID g_entityRayTraceMethod = nullptr;
static jmethodID g_getPositionEyesMethod = nullptr;
static jmethodID g_getLookMethod = nullptr;
static jmethodID g_getEntityBoundingBoxMethod = nullptr;
static jmethodID g_canBeCollidedWithMethod = nullptr;
static jmethodID g_getCollisionBorderSizeMethod = nullptr;
static jfieldID g_ridingEntityField = nullptr;
static jmethodID g_canRiderInteractMethod = nullptr;
static jmethodID g_isSprintingMethod = nullptr;
static jmethodID g_isInWaterMethod = nullptr;
static jmethodID g_handleLavaMovementMethod = nullptr;
static jmethodID g_getEntityIdMethod = nullptr;

static jmethodID g_getEntitiesWithinAABBExcludingEntityMethod = nullptr;

static jclass g_axisAlignedBBClass = nullptr;
static jfieldID g_aabbMinX = nullptr;
static jfieldID g_aabbMinY = nullptr;
static jfieldID g_aabbMinZ = nullptr;
static jfieldID g_aabbMaxX = nullptr;
static jfieldID g_aabbMaxY = nullptr;
static jfieldID g_aabbMaxZ = nullptr;
static jmethodID g_aabbCtor = nullptr;

static jfieldID g_vec3X = nullptr;
static jfieldID g_vec3Y = nullptr;
static jfieldID g_vec3Z = nullptr;

static jmethodID g_mopEntityVecCtor = nullptr;
static jfieldID g_mopHitVecField = nullptr;
static jmethodID g_isInCreativeModeMethod = nullptr;

static void ExecuteReach(JNIEnv* env);
static bool InstallReachReturnSiteBreakpoints(jvmtiEnv* jvmti, jmethodID method);
static bool ArmReachJvmtiHook(JNIEnv* env);
static bool ArmReachRetransformHook(JNIEnv* env);
static bool ArmReachHook(JNIEnv* env);
static void JNICALL OnReachBreakpoint(jvmtiEnv* jvmti, JNIEnv* env, jthread thread,
                                      jmethodID method, jlocation location);
static void JNICALL OnReachFramePop(jvmtiEnv* jvmti, JNIEnv* env, jthread thread,
                                    jmethodID method, jboolean wasPoppedByException);

static bool EnsureReachMappings(JNIEnv* env) {
    if (!env || !g_mcClass) return false;
    if (g_movingObjectPositionClass && g_axisAlignedBBClass && g_playerControllerClass &&
        (InterlockedCompareExchange(&g_reachRetransformArmed, 0, 0) != 0 ||
         InterlockedCompareExchange(&g_reachJvmtiArmed, 0, 0) != 0)) {
        return true;
    }

    jobject gcl = EnsureGameClassLoader(env);

    // 1. MovingObjectPosition
    if (!g_movingObjectPositionClass) {
        jclass mopLocal = lc::FindClass(env, "net/minecraft/util/MovingObjectPosition");
        if (!mopLocal && gcl) {
            env->ExceptionClear();
            mopLocal = LoadClassWithLoader(env, gcl, "net.minecraft.util.MovingObjectPosition");
        }
        if (mopLocal && !env->ExceptionCheck()) {
            g_movingObjectPositionClass = (jclass)env->NewGlobalRef(mopLocal);
            env->DeleteLocalRef(mopLocal);
        } else if (env->ExceptionCheck()) {
            env->ExceptionClear();
        }
    }
    if (!g_movingObjectPositionClass) return false;

    if (!g_mopEntityCtor) {
        g_mopEntityCtor = lc::MethodID(env, g_movingObjectPositionClass, "<init>", "(Lnet/minecraft/entity/Entity;)V");
        if (!g_mopEntityCtor) {
            env->ExceptionClear();
        }
    }
    if (!g_mopEntityVecCtor) {
        g_mopEntityVecCtor = lc::MethodID(env, g_movingObjectPositionClass, "<init>", "(Lnet/minecraft/entity/Entity;Lnet/minecraft/util/Vec3;)V");
        if (!g_mopEntityVecCtor) {
            env->ExceptionClear();
        }
    }
    if (!g_mopHitVecField) {
        g_mopHitVecField = lc::FieldID(env, g_movingObjectPositionClass, "hitVec", "Lnet/minecraft/util/Vec3;");
        if (!g_mopHitVecField) {
            env->ExceptionClear();
            g_mopHitVecField = lc::FieldID(env, g_movingObjectPositionClass, "field_72307_f", "Lnet/minecraft/util/Vec3;");
        }
        if (!g_mopHitVecField) env->ExceptionClear();
    }
    if (!g_entityHitField) {
        g_entityHitField = lc::FieldID(env, g_movingObjectPositionClass, "entityHit", "Lnet/minecraft/entity/Entity;");
        if (!g_entityHitField) {
            env->ExceptionClear();
            g_entityHitField = lc::FieldID(env, g_movingObjectPositionClass, "field_72308_g", "Lnet/minecraft/entity/Entity;");
        }
        if (!g_entityHitField) env->ExceptionClear();
    }
    if (!g_typeOfHitField) {
        g_typeOfHitField = lc::FieldID(env, g_movingObjectPositionClass, "typeOfHit", "Lnet/minecraft/util/MovingObjectPosition$MovingObjectType;");
        if (!g_typeOfHitField) {
            env->ExceptionClear();
            g_typeOfHitField = lc::FieldID(env, g_movingObjectPositionClass, "field_72313_a", "Lnet/minecraft/util/MovingObjectPosition$MovingObjectType;");
        }
        if (!g_typeOfHitField) env->ExceptionClear();
    }
    if (!g_mopEntityTypeConst) {
        jclass mopTypeLocal = lc::FindClass(env, "net/minecraft/util/MovingObjectPosition$MovingObjectType");
        if (!mopTypeLocal && gcl) {
            env->ExceptionClear();
            mopTypeLocal = LoadClassWithLoader(env, gcl, "net.minecraft.util.MovingObjectPosition$MovingObjectType");
        }
        if (mopTypeLocal && !env->ExceptionCheck()) {
            jfieldID entityConstField = lc::StaticFieldID(env, mopTypeLocal, "ENTITY", "Lnet/minecraft/util/MovingObjectPosition$MovingObjectType;");
            if (!entityConstField) {
                env->ExceptionClear();
                entityConstField = lc::StaticFieldID(env, mopTypeLocal, "field_72310_e", "Lnet/minecraft/util/MovingObjectPosition$MovingObjectType;");
            }
            if (entityConstField) {
                jobject entityConstLocal = env->GetStaticObjectField(mopTypeLocal, entityConstField);
                if (!env->ExceptionCheck() && entityConstLocal) {
                    g_mopEntityTypeConst = env->NewGlobalRef(entityConstLocal);
                    env->DeleteLocalRef(entityConstLocal);
                } else if (env->ExceptionCheck()) {
                    env->ExceptionClear();
                }
            } else {
                env->ExceptionClear();
            }
            env->DeleteLocalRef(mopTypeLocal);
        } else if (env->ExceptionCheck()) {
            env->ExceptionClear();
        }
    }

    // 2. Vec3
    if (!g_vec3Class) {
        jclass vec3Local = lc::FindClass(env, "net/minecraft/util/Vec3");
        if (!vec3Local && gcl) {
            env->ExceptionClear();
            vec3Local = LoadClassWithLoader(env, gcl, "net.minecraft.util.Vec3");
        }
        if (vec3Local && !env->ExceptionCheck()) {
            g_vec3Class = (jclass)env->NewGlobalRef(vec3Local);
            env->DeleteLocalRef(vec3Local);
        } else if (env->ExceptionCheck()) {
            env->ExceptionClear();
        }
    }
    if (g_vec3Class) {
        if (!g_vec3Ctor) {
            g_vec3Ctor = env->GetMethodID(g_vec3Class, "<init>", "(DDD)V");
            if (!g_vec3Ctor) env->ExceptionClear();
        }
        if (!g_vec3X) {
            g_vec3X = env->GetFieldID(g_vec3Class, "xCoord", "D");
            if (!g_vec3X) { env->ExceptionClear(); g_vec3X = lc::FieldID(env, g_vec3Class, "field_72450_a", "D"); }
            if (!g_vec3X) env->ExceptionClear();
        }
        if (!g_vec3Y) {
            g_vec3Y = env->GetFieldID(g_vec3Class, "yCoord", "D");
            if (!g_vec3Y) { env->ExceptionClear(); g_vec3Y = lc::FieldID(env, g_vec3Class, "field_72448_b", "D"); }
            if (!g_vec3Y) env->ExceptionClear();
        }
        if (!g_vec3Z) {
            g_vec3Z = env->GetFieldID(g_vec3Class, "zCoord", "D");
            if (!g_vec3Z) { env->ExceptionClear(); g_vec3Z = lc::FieldID(env, g_vec3Class, "field_72449_c", "D"); }
            if (!g_vec3Z) env->ExceptionClear();
        }
    }

    // 3. AxisAlignedBB
    if (!g_axisAlignedBBClass) {
        jclass aabbLocal = lc::FindClass(env, "net/minecraft/util/AxisAlignedBB");
        if (!aabbLocal && gcl) {
            env->ExceptionClear();
            aabbLocal = LoadClassWithLoader(env, gcl, "net.minecraft.util.AxisAlignedBB");
        }
        if (aabbLocal && !env->ExceptionCheck()) {
            g_axisAlignedBBClass = (jclass)env->NewGlobalRef(aabbLocal);
            env->DeleteLocalRef(aabbLocal);
        } else if (env->ExceptionCheck()) {
            env->ExceptionClear();
        }
    }
    if (g_axisAlignedBBClass) {
        if (!g_aabbCtor) {
            g_aabbCtor = env->GetMethodID(g_axisAlignedBBClass, "<init>", "(DDDDDD)V");
            if (!g_aabbCtor) env->ExceptionClear();
        }
        if (!g_aabbMinX) {
            g_aabbMinX = env->GetFieldID(g_axisAlignedBBClass, "minX", "D");
            if (!g_aabbMinX) { env->ExceptionClear(); g_aabbMinX = lc::FieldID(env, g_axisAlignedBBClass, "field_72340_a", "D"); }
            if (!g_aabbMinX) env->ExceptionClear();
        }
        if (!g_aabbMinY) {
            g_aabbMinY = env->GetFieldID(g_axisAlignedBBClass, "minY", "D");
            if (!g_aabbMinY) { env->ExceptionClear(); g_aabbMinY = lc::FieldID(env, g_axisAlignedBBClass, "field_72338_b", "D"); }
            if (!g_aabbMinY) env->ExceptionClear();
        }
        if (!g_aabbMinZ) {
            g_aabbMinZ = env->GetFieldID(g_axisAlignedBBClass, "minZ", "D");
            if (!g_aabbMinZ) { env->ExceptionClear(); g_aabbMinZ = lc::FieldID(env, g_axisAlignedBBClass, "field_72339_c", "D"); }
            if (!g_aabbMinZ) env->ExceptionClear();
        }
        if (!g_aabbMaxX) {
            g_aabbMaxX = env->GetFieldID(g_axisAlignedBBClass, "maxX", "D");
            if (!g_aabbMaxX) { env->ExceptionClear(); g_aabbMaxX = lc::FieldID(env, g_axisAlignedBBClass, "field_72336_d", "D"); }
            if (!g_aabbMaxX) env->ExceptionClear();
        }
        if (!g_aabbMaxY) {
            g_aabbMaxY = env->GetFieldID(g_axisAlignedBBClass, "maxY", "D");
            if (!g_aabbMaxY) { env->ExceptionClear(); g_aabbMaxY = lc::FieldID(env, g_axisAlignedBBClass, "field_72337_e", "D"); }
            if (!g_aabbMaxY) env->ExceptionClear();
        }
        if (!g_aabbMaxZ) {
            g_aabbMaxZ = env->GetFieldID(g_axisAlignedBBClass, "maxZ", "D");
            if (!g_aabbMaxZ) { env->ExceptionClear(); g_aabbMaxZ = lc::FieldID(env, g_axisAlignedBBClass, "field_72334_f", "D"); }
            if (!g_aabbMaxZ) env->ExceptionClear();
        }
    }

    // 4. Minecraft fields
    if (g_mcClass) {
        if (!g_objectMouseOverField) {
            g_objectMouseOverField = lc::FieldID(env, g_mcClass, "objectMouseOver", "Lnet/minecraft/util/MovingObjectPosition;");
            if (!g_objectMouseOverField) { env->ExceptionClear(); g_objectMouseOverField = lc::FieldID(env, g_mcClass, "field_71476_x", "Lnet/minecraft/util/MovingObjectPosition;"); }
            if (!g_objectMouseOverField) env->ExceptionClear();
        }
        if (!g_pointedEntityField) {
            g_pointedEntityField = lc::FieldID(env, g_mcClass, "pointedEntity", "Lnet/minecraft/entity/Entity;");
            if (!g_pointedEntityField) { env->ExceptionClear(); g_pointedEntityField = lc::FieldID(env, g_mcClass, "field_147125_j", "Lnet/minecraft/entity/Entity;"); }
            if (!g_pointedEntityField) env->ExceptionClear();
        }
        if (!g_entityRendererField) {
            g_entityRendererField = lc::FieldID(env, g_mcClass, "entityRenderer", "Lnet/minecraft/client/renderer/EntityRenderer;");
            if (!g_entityRendererField) { env->ExceptionClear(); g_entityRendererField = lc::FieldID(env, g_mcClass, "field_71460_t", "Lnet/minecraft/client/renderer/EntityRenderer;"); }
            if (!g_entityRendererField) env->ExceptionClear();
        }
        if (!g_playerControllerField) {
            const char* pcFieldNames[] = { "playerController", "field_71442_b", "c", nullptr };
            for (int i = 0; pcFieldNames[i] && !g_playerControllerField; ++i) {
                g_playerControllerField = lc::FieldID(env, g_mcClass, pcFieldNames[i], "Lnet/minecraft/client/multiplayer/PlayerControllerMP;");
                if (env->ExceptionCheck() || !g_playerControllerField) {
                    env->ExceptionClear();
                    g_playerControllerField = env->GetFieldID(g_mcClass, pcFieldNames[i], "Lbda;");
                    if (env->ExceptionCheck()) { env->ExceptionClear(); g_playerControllerField = nullptr; }
                }
            }
        }
        if (!g_renderViewEntityField) {
            g_renderViewEntityField = lc::FieldID(env, g_mcClass, "renderViewEntity", "Lnet/minecraft/entity/Entity;");
            if (!g_renderViewEntityField) { env->ExceptionClear(); g_renderViewEntityField = lc::FieldID(env, g_mcClass, "field_175622_Z", "Lnet/minecraft/entity/Entity;"); }
            if (!g_renderViewEntityField) env->ExceptionClear();
        }
        if (!g_getRenderViewEntityMethod) {
            g_getRenderViewEntityMethod = lc::MethodID(env, g_mcClass, "getRenderViewEntity", "()Lnet/minecraft/entity/Entity;");
            if (!g_getRenderViewEntityMethod) { env->ExceptionClear(); g_getRenderViewEntityMethod = lc::MethodID(env, g_mcClass, "func_175606_aa", "()Lnet/minecraft/entity/Entity;"); }
            if (!g_getRenderViewEntityMethod) env->ExceptionClear();
        }
    }

    // 5. EntityRenderer class & methods
    if (!g_entityRendererClass) {
        jclass erLocal = nullptr;
        if (gcl) {
            erLocal = LoadClassWithLoader(env, gcl, "net.minecraft.client.renderer.EntityRenderer");
            if (!erLocal) erLocal = LoadClassWithLoader(env, gcl, "bfk");
        }
        if (!erLocal) {
            erLocal = lc::FindClass(env, "net/minecraft/client/renderer/EntityRenderer");
            if (env->ExceptionCheck()) env->ExceptionClear();
        }
        if (!erLocal) {
            erLocal = env->FindClass("bfk");
            if (env->ExceptionCheck()) env->ExceptionClear();
        }
        if (erLocal && !env->ExceptionCheck()) {
            g_entityRendererClass = (jclass)env->NewGlobalRef(erLocal);
            env->DeleteLocalRef(erLocal);
            Log(std::string("Reach: resolved EntityRenderer class: ") + GetClassNameFromClass(env, g_entityRendererClass));
        } else if (env->ExceptionCheck()) {
            env->ExceptionClear();
        }
    }
    if (g_entityRendererClass) {
        if (!g_entityRendererPointedEntityField) {
            g_entityRendererPointedEntityField = lc::FieldID(env, g_entityRendererClass, "pointedEntity", "Lnet/minecraft/entity/Entity;");
            if (!g_entityRendererPointedEntityField) { env->ExceptionClear(); g_entityRendererPointedEntityField = lc::FieldID(env, g_entityRendererClass, "field_78528_u", "Lnet/minecraft/entity/Entity;"); }
            if (!g_entityRendererPointedEntityField) env->ExceptionClear();
        }
        if (!g_entityRendererGetMouseOverMethod) {
            const char* moNames[] = { "getMouseOver", "func_78473_a", "a", nullptr };
            for (int i = 0; moNames[i] && !g_entityRendererGetMouseOverMethod; ++i) {
                g_entityRendererGetMouseOverMethod = env->GetMethodID(g_entityRendererClass, moNames[i], "(F)V");
                if (g_entityRendererGetMouseOverMethod) {
                    g_erGetMouseOverResolvedName = moNames[i];
                    Log(std::string("Reach: resolved EntityRenderer getMouseOver method name: ") + moNames[i]);
                    break;
                }
                if (env->ExceptionCheck()) env->ExceptionClear();
            }
        }
    }

    // 6. PlayerControllerMP
    if (!g_playerControllerClass) {
        jclass pcCanonical = nullptr;
        if (gcl) {
            pcCanonical = LoadClassWithLoader(env, gcl, "net.minecraft.client.multiplayer.PlayerControllerMP");
            if (!pcCanonical) pcCanonical = LoadClassWithLoader(env, gcl, "bda");
        }
        if (!pcCanonical) {
            pcCanonical = lc::FindClass(env, "net/minecraft/client/multiplayer/PlayerControllerMP");
            if (env->ExceptionCheck()) env->ExceptionClear();
        }
        if (!pcCanonical) {
            pcCanonical = env->FindClass("bda");
            if (env->ExceptionCheck()) env->ExceptionClear();
        }
        if (pcCanonical) {
            g_playerControllerClass = (jclass)env->NewGlobalRef(pcCanonical);
            env->DeleteLocalRef(pcCanonical);
            Log(std::string("Reach: resolved PlayerController class by canonical lookup: ") + GetClassNameFromClass(env, g_playerControllerClass));
        }
    }
    if (!g_playerControllerClass && g_mcInstance && g_playerControllerField) {
        jobject controller = env->GetObjectField(g_mcInstance, g_playerControllerField);
        if (controller && !env->ExceptionCheck()) {
            jclass cur = env->GetObjectClass(controller);
            while (cur) {
                std::string cname = GetClassNameFromClass(env, cur);
                if (calamus189::MatchesClass(cname.c_str(), "net/minecraft/client/multiplayer/PlayerControllerMP")
                        || cname == "bda") {
                    g_playerControllerClass = (jclass)env->NewGlobalRef(cur);
                    break;
                }
                const char* cand[] = { "extendedReach", "func_78749_i", "i", nullptr };
                for (int i = 0; cand[i]; ++i) {
                    jmethodID m = env->GetMethodID(cur, cand[i], "()Z");
                    if (m) {
                        g_playerControllerClass = (jclass)env->NewGlobalRef(cur);
                        break;
                    }
                    if (env->ExceptionCheck()) env->ExceptionClear();
                }
                if (g_playerControllerClass) break;
                jclass parent = env->GetSuperclass(cur);
                env->DeleteLocalRef(cur);
                cur = parent;
            }
            if (cur) env->DeleteLocalRef(cur);
            env->DeleteLocalRef(controller);
            if (g_playerControllerClass) {
                Log(std::string("Reach: resolved PlayerController class by hierarchy walk: ") + GetClassNameFromClass(env, g_playerControllerClass));
            }
        } else if (env->ExceptionCheck()) {
            env->ExceptionClear();
        }
    }
    if (g_playerControllerClass) {
        if (!g_getBlockReachDistanceMethod) {
            g_getBlockReachDistanceMethod = env->GetMethodID(g_playerControllerClass, "getBlockReachDistance", "()F");
            if (!g_getBlockReachDistanceMethod) { env->ExceptionClear(); g_getBlockReachDistanceMethod = lc::MethodID(env, g_playerControllerClass, "func_78757_d", "()F"); }
            if (!g_getBlockReachDistanceMethod) { env->ExceptionClear(); g_getBlockReachDistanceMethod = env->GetMethodID(g_playerControllerClass, "d", "()F"); }
            if (!g_getBlockReachDistanceMethod) env->ExceptionClear();
        }
        lc::EnsureMethodID(env, g_playerControllerClass, &g_isInCreativeModeMethod, {"isInCreativeMode", "func_78762_g", "h"}, "()Z");
        if (g_pcExtendedReachResolvedName.empty()) {
            const char* erNames[] = { "extendedReach", "func_78749_i", "i", nullptr };
            for (int i = 0; erNames[i]; ++i) {
                jmethodID mid = env->GetMethodID(g_playerControllerClass, erNames[i], "()Z");
                if (mid) {
                    g_pcExtendedReachResolvedName = erNames[i];
                    Log(std::string("Reach: resolved PlayerController extendedReach method name: ") + erNames[i]);
                    break;
                }
                if (env->ExceptionCheck()) env->ExceptionClear();
            }
        }
    }

    // 7. Entity / EntityLivingBase methods
    jclass entityLocal = lc::FindClass(env, "net/minecraft/entity/Entity");
    if (!entityLocal && gcl) {
        env->ExceptionClear();
        entityLocal = LoadClassWithLoader(env, gcl, "net.minecraft.entity.Entity");
    }
    if (entityLocal && !env->ExceptionCheck()) {
        if (!g_entityRayTraceMethod) {
            g_entityRayTraceMethod = lc::MethodID(env, entityLocal, "rayTrace", "(DF)Lnet/minecraft/util/MovingObjectPosition;");
            if (!g_entityRayTraceMethod) { env->ExceptionClear(); g_entityRayTraceMethod = lc::MethodID(env, entityLocal, "func_174822_a", "(DF)Lnet/minecraft/util/MovingObjectPosition;"); }
            if (!g_entityRayTraceMethod) env->ExceptionClear();
        }
        if (!g_getPositionEyesMethod) {
            g_getPositionEyesMethod = lc::MethodID(env, entityLocal, "getPositionEyes", "(F)Lnet/minecraft/util/Vec3;");
            if (!g_getPositionEyesMethod) { env->ExceptionClear(); g_getPositionEyesMethod = lc::MethodID(env, entityLocal, "func_174824_e", "(F)Lnet/minecraft/util/Vec3;"); }
            if (!g_getPositionEyesMethod) env->ExceptionClear();
        }
        if (!g_getEntityBoundingBoxMethod) {
            g_getEntityBoundingBoxMethod = lc::MethodID(env, entityLocal, "getEntityBoundingBox", "()Lnet/minecraft/util/AxisAlignedBB;");
            if (!g_getEntityBoundingBoxMethod) { env->ExceptionClear(); g_getEntityBoundingBoxMethod = lc::MethodID(env, entityLocal, "func_174813_aQ", "()Lnet/minecraft/util/AxisAlignedBB;"); }
            if (!g_getEntityBoundingBoxMethod) env->ExceptionClear();
        }
        if (!g_canBeCollidedWithMethod) {
            g_canBeCollidedWithMethod = env->GetMethodID(entityLocal, "canBeCollidedWith", "()Z");
            if (!g_canBeCollidedWithMethod) { env->ExceptionClear(); g_canBeCollidedWithMethod = lc::MethodID(env, entityLocal, "func_70067_L", "()Z"); }
            if (!g_canBeCollidedWithMethod) env->ExceptionClear();
        }
        if (!g_getCollisionBorderSizeMethod) {
            g_getCollisionBorderSizeMethod = env->GetMethodID(entityLocal, "getCollisionBorderSize", "()F");
            if (!g_getCollisionBorderSizeMethod) { env->ExceptionClear(); g_getCollisionBorderSizeMethod = lc::MethodID(env, entityLocal, "func_70111_Y", "()F"); }
            if (!g_getCollisionBorderSizeMethod) env->ExceptionClear();
        }
        if (!g_ridingEntityField) {
            g_ridingEntityField = lc::FieldID(env, entityLocal, "ridingEntity", "Lnet/minecraft/entity/Entity;");
            if (!g_ridingEntityField) { env->ExceptionClear(); g_ridingEntityField = lc::FieldID(env, entityLocal, "field_70154_o", "Lnet/minecraft/entity/Entity;"); }
            if (!g_ridingEntityField) env->ExceptionClear();
        }
        if (!g_canRiderInteractMethod) {
            g_canRiderInteractMethod = env->GetMethodID(entityLocal, "canRiderInteract", "()Z");
            if (!g_canRiderInteractMethod) { env->ExceptionClear(); g_canRiderInteractMethod = lc::MethodID(env, entityLocal, "func_130002_c", "()Z"); }
            if (!g_canRiderInteractMethod) env->ExceptionClear();
        }
        if (!g_isSprintingMethod) {
            g_isSprintingMethod = env->GetMethodID(entityLocal, "isSprinting", "()Z");
            if (!g_isSprintingMethod) { env->ExceptionClear(); g_isSprintingMethod = lc::MethodID(env, entityLocal, "func_70051_ag", "()Z"); }
            if (!g_isSprintingMethod) env->ExceptionClear();
        }
        if (!g_isInWaterMethod) {
            g_isInWaterMethod = env->GetMethodID(entityLocal, "isInWater", "()Z");
            if (!g_isInWaterMethod) { env->ExceptionClear(); g_isInWaterMethod = lc::MethodID(env, entityLocal, "func_70090_H", "()Z"); }
            if (!g_isInWaterMethod) env->ExceptionClear();
        }
        if (!g_handleLavaMovementMethod) {
            g_handleLavaMovementMethod = env->GetMethodID(entityLocal, "handleLavaMovement", "()Z");
            if (!g_handleLavaMovementMethod) { env->ExceptionClear(); g_handleLavaMovementMethod = env->GetMethodID(entityLocal, "func_71061_d_", "()Z"); }
            if (!g_handleLavaMovementMethod) { env->ExceptionClear(); g_handleLavaMovementMethod = lc::MethodID(env, entityLocal, "func_180799_ab", "()Z"); }
            if (!g_handleLavaMovementMethod) env->ExceptionClear();
        }
        if (!g_getEntityIdMethod) {
            g_getEntityIdMethod = env->GetMethodID(entityLocal, "getEntityId", "()I");
            if (!g_getEntityIdMethod) { env->ExceptionClear(); g_getEntityIdMethod = lc::MethodID(env, entityLocal, "func_145782_y", "()I"); }
            if (!g_getEntityIdMethod) env->ExceptionClear();
        }
        env->DeleteLocalRef(entityLocal);
    } else if (env->ExceptionCheck()) {
        env->ExceptionClear();
    }

    // EntityLivingBase getLook
    jclass livingLocal = lc::FindClass(env, "net/minecraft/entity/EntityLivingBase");
    if (!livingLocal && gcl) {
        env->ExceptionClear();
        livingLocal = LoadClassWithLoader(env, gcl, "net.minecraft.entity.EntityLivingBase");
    }
    if (livingLocal && !env->ExceptionCheck()) {
        if (!g_getLookMethod) {
            g_getLookMethod = lc::MethodID(env, livingLocal, "getLook", "(F)Lnet/minecraft/util/Vec3;");
            if (!g_getLookMethod) { env->ExceptionClear(); g_getLookMethod = lc::MethodID(env, livingLocal, "func_70676_i", "(F)Lnet/minecraft/util/Vec3;"); }
            if (!g_getLookMethod) env->ExceptionClear();
        }
        if (!g_getPositionEyesMethod) {
            g_getPositionEyesMethod = lc::MethodID(env, livingLocal, "getPositionEyes", "(F)Lnet/minecraft/util/Vec3;");
            if (!g_getPositionEyesMethod) { env->ExceptionClear(); g_getPositionEyesMethod = lc::MethodID(env, livingLocal, "func_174824_e", "(F)Lnet/minecraft/util/Vec3;"); }
            if (!g_getPositionEyesMethod) env->ExceptionClear();
        }
        env->DeleteLocalRef(livingLocal);
    } else if (env->ExceptionCheck()) {
        env->ExceptionClear();
    }

    // 8. World getEntitiesWithinAABBExcludingEntity
    jclass worldLocal = lc::FindClass(env, "net/minecraft/world/World");
    if (!worldLocal && gcl) {
        env->ExceptionClear();
        worldLocal = LoadClassWithLoader(env, gcl, "net.minecraft.world.World");
    }
    if (worldLocal && !env->ExceptionCheck()) {
        if (!g_getEntitiesWithinAABBExcludingEntityMethod) {
            g_getEntitiesWithinAABBExcludingEntityMethod = lc::MethodID(env, worldLocal, "getEntitiesWithinAABBExcludingEntity", "(Lnet/minecraft/entity/Entity;Lnet/minecraft/util/AxisAlignedBB;)Ljava/util/List;");
            if (!g_getEntitiesWithinAABBExcludingEntityMethod) {
                env->ExceptionClear();
                g_getEntitiesWithinAABBExcludingEntityMethod = lc::MethodID(env, worldLocal, "func_72839_b", "(Lnet/minecraft/entity/Entity;Lnet/minecraft/util/AxisAlignedBB;)Ljava/util/List;");
            }
            if (!g_getEntitiesWithinAABBExcludingEntityMethod) env->ExceptionClear();
        }
        env->DeleteLocalRef(worldLocal);
    } else if (env->ExceptionCheck()) {
        env->ExceptionClear();
    }

    if (!g_listSizeMethod || !g_listGetMethod) {
        TryResolveWorldMappings(env);
    }

    ArmReachHook(env);

    return (g_objectMouseOverField != nullptr && g_axisAlignedBBClass != nullptr && g_aabbCtor != nullptr);
}

static bool InstallReachReturnSiteBreakpoints(jvmtiEnv* jvmti, jmethodID method) {
    if (!jvmti || !method) return false;
    if (!lc::HasJvmtiGetBytecodes()) return false;

    jint bytecodeCount = 0;
    unsigned char* bytecodes = nullptr;
    if (jvmti->GetBytecodes(method, &bytecodeCount, &bytecodes) != JVMTI_ERROR_NONE || !bytecodes)
        return false;

    int installed = 0;
    for (jint i = 0; i < bytecodeCount && installed < 16; ) {
        const unsigned char op = bytecodes[i];
        if (op == 0xb1) { // RETURN
            if (lc::SharedJvmtiSetBreakpoint(method, (jlocation)i)) {
                g_reachReturnSites[installed++] = (jlocation)i;
            }
            ++i;
            continue;
        }
        static const unsigned char kSizes[256] = {
            /* 0x00-0x0f */ 1,1,1,1,1,1,1,1,1,1,1,1,1,1,1,1,
            /* 0x10-0x1f */ 2,3,2,1,1,1,1,1,1,1,1,1,1,1,1,1,
            /* 0x20-0x2f */ 1,1,1,1,1,1,1,1,1,1,1,1,1,1,1,1,
            /* 0x30-0x3f */ 1,1,1,1,1,1,1,1,1,1,1,1,1,1,1,1,
            /* 0x40-0x4f */ 1,1,1,1,1,1,1,1,1,1,1,1,1,1,1,1,
            /* 0x50-0x5f */ 1,1,1,1,1,1,1,1,1,1,1,1,1,1,1,1,
            /* 0x60-0x6f */ 1,1,1,1,1,1,1,1,1,1,1,1,1,1,1,1,
            /* 0x70-0x7f */ 1,1,1,1,1,1,1,1,1,1,1,1,1,1,1,1,
            /* 0x80-0x8f */ 1,1,1,1,1,1,1,1,1,1,1,1,1,1,1,1,
            /* 0x90-0x9f */ 1,1,1,1,1,1,1,1,1,1,1,1,1,1,1,1,
            /* 0xa0-0xaf */ 3,3,3,3,3,3,3,3,3,3,3,3,3,3,3,3,
            /* 0xb0-0xbf */ 1,1,1,1,1,1,1,1,1,3,2,1,1,1,1,1,
            /* 0xc0-0xcf */ 2,2,3,1,1,1,1,1,1,1,1,1,1,1,1,1,
            /* 0xd0-0xdf */ 1,1,1,1,1,1,1,1,1,1,1,1,1,1,1,1,
            /* 0xe0-0xef */ 1,1,1,1,1,1,1,1,1,1,1,1,1,1,1,1,
            /* 0xf0-0xff */ 1,1,1,1,1,1,1,1,1,1,1,1,1,1,1,1,
        };
        unsigned char step = kSizes[op];
        if (op == 0xc4) {
            if (i + 1 >= bytecodeCount) break;
            const unsigned char wop = bytecodes[i + 1];
            step = (wop == 0x84) ? 6 : 4;
        } else if (op == 0xaa || op == 0xab) {
            break;
        }
        if (step < 1) step = 1;
        i += step;
    }

    jvmti->Deallocate(bytecodes);
    g_reachReturnSiteCount = installed;
    return installed > 0;
}

static bool ArmReachJvmtiHook(JNIEnv* /*env*/) {
    if (!lc::IsNickHiderJvmtiInstalled() || !lc::HasJvmtiBreakpoints()) return false;
    if (!g_entityRendererGetMouseOverMethod) return false;
    if (InterlockedCompareExchange(&g_reachJvmtiArmed, 1, 0) == 0) {
        lc::RegisterJvmtiBreakpointHandler(OnReachBreakpoint);
        lc::RegisterJvmtiFramePopHandler(OnReachFramePop);

        if (!lc::SharedJvmtiSetBreakpoint(g_entityRendererGetMouseOverMethod, 0)) {
            InterlockedExchange(&g_reachJvmtiArmed, 0);
            return false;
        }
        g_reachHookedGetMouseOver = g_entityRendererGetMouseOverMethod;

        if (!lc::HasJvmtiFramePop()) {
            InstallReachReturnSiteBreakpoints(lc::SharedJvmtiEnv(), g_entityRendererGetMouseOverMethod);
        }
        Log("Reach: hooked EntityRenderer.getMouseOver via JVMTI");
    }
    return true;
}

static void JNICALL OnReachBreakpoint(jvmtiEnv* /*jvmti*/, JNIEnv* env, jthread thread,
                                      jmethodID method, jlocation location) {
    if (!g_reachHookedGetMouseOver || method != g_reachHookedGetMouseOver) return;
    if (location == 0) {
        if (lc::HasJvmtiFramePop()) {
            lc::SharedJvmtiNotifyFramePop(thread, 0);
        }
    } else {
        for (int i = 0; i < g_reachReturnSiteCount; ++i) {
            if (g_reachReturnSites[i] == location) {
                ExecuteReach(env);
                break;
            }
        }
    }
}

static void JNICALL OnReachFramePop(jvmtiEnv* /*jvmti*/, JNIEnv* env, jthread /*thread*/,
                                    jmethodID method, jboolean wasPoppedByException) {
    if (wasPoppedByException) return;
    if (!g_reachHookedGetMouseOver || method != g_reachHookedGetMouseOver) return;
    ExecuteReach(env);
}


static void JNICALL NativeOnReachCallback(JNIEnv* env, jclass) {
    if (!env) return;
    static volatile LONG s_loggedMouseOver = 0;
    if (InterlockedCompareExchange(&s_loggedMouseOver, 1, 0) == 0) {
        Log("Reach: onMouseOver callback entered (getMouseOver return hook live)");
    }
    ExecuteReach(env);
}

static jboolean JNICALL NativeExtendedReachCallback(JNIEnv* env, jclass) {
    // Vanilla PlayerControllerMP.extendedReach() is creative-only. Forcing true
    // skips the survival 3.0 entity clamp in getMouseOver and traces 6.0 blocks
    // on every swing, which is what Grim Hitboxes flags as air hits.
    if (!env) return JNI_FALSE;
    if (g_mcInstance && g_playerControllerField && g_isInCreativeModeMethod) {
        jobject pc = env->GetObjectField(g_mcInstance, g_playerControllerField);
        if (env->ExceptionCheck()) { env->ExceptionClear(); pc = nullptr; }
        if (pc) {
            jboolean creative = env->CallBooleanMethod(pc, g_isInCreativeModeMethod);
            if (env->ExceptionCheck()) { env->ExceptionClear(); creative = JNI_FALSE; }
            env->DeleteLocalRef(pc);
            return creative;
        }
    }
    return JNI_FALSE;
}

static bool IsReachTargetClass(const char* name, jclass classBeingRedefined, JNIEnv* env) {
    if (classBeingRedefined && env && g_entityRendererClass) {
        if (env->IsSameObject(classBeingRedefined, g_entityRendererClass)) return true;
    }
    if (!name) return false;
    return std::strcmp(name, "net/minecraft/client/renderer/EntityRenderer") == 0 ||
           std::strcmp(name, "net.minecraft.client.renderer.EntityRenderer") == 0 ||
           std::strcmp(name, "bfk") == 0;
}

static void OnReachClassFileLoadHook(jvmtiEnv* /*jvmti*/, JNIEnv* env, jclass classBeingRedefined,
                                     jobject /*loader*/, const char* name, jobject /*protectionDomain*/,
                                     jint classDataLen, const unsigned char* classData,
                                     jint* newClassDataLen, unsigned char** newClassData) {
    if (!classData || classDataLen <= 0 || !newClassDataLen || !newClassData) return;
    if (!IsReachTargetClass(name, classBeingRedefined, env)) return;

    std::vector<std::string> moMethods;
    if (!g_erGetMouseOverResolvedName.empty()) {
        moMethods.push_back(g_erGetMouseOverResolvedName);
    } else {
        moMethods.push_back("getMouseOver");
        moMethods.push_back("func_78473_a");
        moMethods.push_back("a");
    }
    reachinject::InjectResult res = reachinject::InjectReachHookBeforeReturns(
        classData, (size_t)classDataLen, moMethods, "(F)V", "lc/aoko/NativeReachHook", "onMouseOver");
    if (!res.ok) {
        Log(std::string("Reach: EntityRenderer getMouseOver-hook injection failed: ") + res.error);
        return;
    }
    if (res.changed) {
        unsigned char* mem = nullptr;
        if (!lc::SharedJvmtiAllocate((jlong)res.bytes.size(), &mem) || !mem) {
            Log("Reach: JVMTI Allocate failed for EntityRenderer");
            return;
        }
        std::memcpy(mem, res.bytes.data(), res.bytes.size());
        *newClassData = mem;
        *newClassDataLen = (jint)res.bytes.size();
        Log(std::string("Reach: rewrote EntityRenderer.getMouseOver via JVMTI Retransform"));
    }
}

static bool ArmReachRetransformHook(JNIEnv* env) {
    if (!env) return false;
    if (InterlockedCompareExchange(&g_reachRetransformArmed, 0, 0) != 0) return true;
    if (!lc::IsNickHiderJvmtiInstalled() || !lc::HasJvmtiRetransform()) return false;

    if (InterlockedCompareExchange(&g_reachClassHookToken, 1, 0) == 0) {
        int token = lc::RegisterClassFileLoadHook(OnReachClassFileLoadHook);
        if (!token) {
            Log("Reach: class-file broker registration failed");
            return false;
        }
        InterlockedExchange(&g_reachClassHookToken, (LONG)token);
    }

    if (!g_reachHelperClass) {
        jobject loader = EnsureGameClassLoader(env);
        const std::vector<unsigned char> helperBytes =
            reachinject::BuildNativeReachCallbackClass("lc/aoko/NativeReachHook");

        jclass defined = env->DefineClass(
            "lc/aoko/NativeReachHook", loader,
            reinterpret_cast<const jbyte*>(helperBytes.data()),
            (jsize)helperBytes.size());
        if (env->ExceptionCheck() || !defined) {
            env->ExceptionClear();
            defined = env->DefineClass(
                "lc/aoko/NativeReachHook", nullptr,
                reinterpret_cast<const jbyte*>(helperBytes.data()),
                (jsize)helperBytes.size());
            if (env->ExceptionCheck() || !defined) {
                env->ExceptionClear();
                Log("Reach: DefineClass(NativeReachHook) failed");
                return false;
            }
        }

        g_reachHelperClass = (jclass)env->NewGlobalRef(defined);
        env->DeleteLocalRef(defined);

        JNINativeMethod nms[2] = {};
        nms[0].name = const_cast<char*>("onMouseOver");
        nms[0].signature = const_cast<char*>("()V");
        nms[0].fnPtr = (void*)&NativeOnReachCallback;

        nms[1].name = const_cast<char*>("extendedReach");
        nms[1].signature = const_cast<char*>("()Z");
        nms[1].fnPtr = (void*)&NativeExtendedReachCallback;

        if (env->RegisterNatives(g_reachHelperClass, nms, 2) != 0 || env->ExceptionCheck()) {
            env->ExceptionClear();
            Log("Reach: RegisterNatives(NativeReachHook) failed");
            return false;
        }
        Log("Reach: defined and registered lc/aoko/NativeReachHook (onMouseOver, extendedReach)");
    }

    std::vector<jclass> targets;
    if (g_entityRendererClass) targets.push_back(g_entityRendererClass);

    if (!targets.empty()) {
        bool ok = lc::SharedJvmtiRetransformClasses(targets.data(), (jint)targets.size());
        if (!ok) {
            Log("Reach: RetransformClasses failed for EntityRenderer");
            return false;
        }
        InterlockedExchange(&g_reachRetransformArmed, 1);
        Log("Reach: successfully armed JVMTI Retransform hook for EntityRenderer.getMouseOver");
        return true;
    }
    return false;
}

static bool ArmReachHook(JNIEnv* env) {
    if (InterlockedCompareExchange(&g_reachRetransformArmed, 0, 0) != 0 ||
        InterlockedCompareExchange(&g_reachJvmtiArmed, 0, 0) != 0) {
        return true;
    }
    bool retransformArmed = ArmReachRetransformHook(env);
    if (retransformArmed) return true;
    bool breakpointArmed = ArmReachJvmtiHook(env);
    return breakpointArmed;
}

static void ExecuteReach(JNIEnv* env) {
    if (!env || !g_mcInstance || !g_thePlayerField || !g_theWorldField) return;
    if (InterlockedCompareExchange(&g_reachInExecution, 1, 0) != 0) return;

    reach::ReachSettings settings;
    {
        LockGuard lk(g_configMutex);
        settings = g_reachModule.settings(g_config, g_config.reachMax);
    }

    if (!settings.enabled) {
        InterlockedExchange(&g_reachInExecution, 0);
        return;
    }

    if (env->PushLocalFrame(128) < 0) {
        InterlockedExchange(&g_reachInExecution, 0);
        return;
    }

    if (!EnsureReachMappings(env)) {
        env->PopLocalFrame(nullptr);
        InterlockedExchange(&g_reachInExecution, 0);
        return;
    }

    if (g_currentScreenField) {
        jobject curScreen = env->GetObjectField(g_mcInstance, g_currentScreenField);
        if (env->ExceptionCheck()) { env->ExceptionClear(); curScreen = nullptr; }
        if (curScreen) {
            env->DeleteLocalRef(curScreen);
            env->PopLocalFrame(nullptr);
            InterlockedExchange(&g_reachInExecution, 0);
            return;
        }
    }

    jobject player = env->GetObjectField(g_mcInstance, g_thePlayerField);
    if (env->ExceptionCheck() || !player) {
        if (env->ExceptionCheck()) env->ExceptionClear();
        env->PopLocalFrame(nullptr);
        InterlockedExchange(&g_reachInExecution, 0);
        return;
    }

    bool isSprinting = false;
    if (g_isSprintingMethod) {
        isSprinting = (env->CallBooleanMethod(player, g_isSprintingMethod) == JNI_TRUE);
        if (env->ExceptionCheck()) { env->ExceptionClear(); isSprinting = false; }
    }
    bool inWater = false;
    if (g_isInWaterMethod) {
        inWater = (env->CallBooleanMethod(player, g_isInWaterMethod) == JNI_TRUE);
        if (env->ExceptionCheck()) { env->ExceptionClear(); inWater = false; }
    }
    bool inLava = false;
    if (g_handleLavaMovementMethod) {
        inLava = (env->CallBooleanMethod(player, g_handleLavaMovementMethod) == JNI_TRUE);
        if (env->ExceptionCheck()) { env->ExceptionClear(); inLava = false; }
    }

    bool isAllowed = reach::IsReachAllowed(settings, isSprinting, inWater || inLava);

    jobject viewEntity = nullptr;
    if (g_getRenderViewEntityMethod) {
        viewEntity = env->CallObjectMethod(g_mcInstance, g_getRenderViewEntityMethod);
        if (env->ExceptionCheck()) { env->ExceptionClear(); viewEntity = nullptr; }
    }
    if (!viewEntity && g_renderViewEntityField) {
        viewEntity = env->GetObjectField(g_mcInstance, g_renderViewEntityField);
        if (env->ExceptionCheck()) { env->ExceptionClear(); viewEntity = nullptr; }
    }
    if (!viewEntity) {
        viewEntity = player;
    }

    jobject playerController = nullptr;
    if (g_playerControllerField) {
        playerController = env->GetObjectField(g_mcInstance, g_playerControllerField);
        if (env->ExceptionCheck()) { env->ExceptionClear(); playerController = nullptr; }
    }

    double blockReach = 4.5;
    if (playerController && g_getBlockReachDistanceMethod) {
        blockReach = (double)env->CallFloatMethod(playerController, g_getBlockReachDistanceMethod);
        if (env->ExceptionCheck()) { env->ExceptionClear(); blockReach = 4.5; }
    }

    float partialTicks = 1.0f;
    if (g_timerField && g_renderPartialTicksField) {
        jobject timer = env->GetObjectField(g_mcInstance, g_timerField);
        if (timer) {
            partialTicks = env->GetFloatField(timer, g_renderPartialTicksField);
            if (env->ExceptionCheck()) { env->ExceptionClear(); partialTicks = 1.0f; }
            env->DeleteLocalRef(timer);
        } else if (env->ExceptionCheck()) {
            env->ExceptionClear();
        }
    }

    reach::Vec3 eyePos;
    bool haveEyes = false;
    if (g_getPositionEyesMethod && g_vec3X && g_vec3Y && g_vec3Z) {
        jobject eyeVecObj = env->CallObjectMethod(viewEntity, g_getPositionEyesMethod, (jfloat)partialTicks);
        if (env->ExceptionCheck()) { env->ExceptionClear(); eyeVecObj = nullptr; }
        if (eyeVecObj) {
            eyePos.x = env->GetDoubleField(eyeVecObj, g_vec3X);
            eyePos.y = env->GetDoubleField(eyeVecObj, g_vec3Y);
            eyePos.z = env->GetDoubleField(eyeVecObj, g_vec3Z);
            if (!env->ExceptionCheck()) haveEyes = true;
            else env->ExceptionClear();
            env->DeleteLocalRef(eyeVecObj);
        }
    }
    if (!haveEyes) {
        eyePos.x = env->GetDoubleField(viewEntity, g_posXField);
        eyePos.y = env->GetDoubleField(viewEntity, g_posYField) + 1.62;
        eyePos.z = env->GetDoubleField(viewEntity, g_posZField);
        if (env->ExceptionCheck()) env->ExceptionClear();
    }

    double playerY = env->GetDoubleField(viewEntity, g_posYField);
    if (env->ExceptionCheck()) env->ExceptionClear();

    // Check if mc.objectMouseOver is ALREADY pointing to an entity
    // (e.g. from vanilla EntityRenderer.getMouseOver when extendedReach() returned true)
    jobject currentMop = nullptr;
    if (g_objectMouseOverField) {
        currentMop = env->GetObjectField(g_mcInstance, g_objectMouseOverField);
        if (env->ExceptionCheck()) { env->ExceptionClear(); currentMop = nullptr; }
    }

    jobject existingEntityHit = nullptr;
    if (currentMop && g_entityHitField) {
        existingEntityHit = env->GetObjectField(currentMop, g_entityHitField);
        if (env->ExceptionCheck()) { env->ExceptionClear(); existingEntityHit = nullptr; }
    }

    if (existingEntityHit) {
        reach::Vec3 existingHitPos;
        bool hasExistingHitPos = false;
        if (g_mopHitVecField && g_vec3X && g_vec3Y && g_vec3Z) {
            jobject hitVecObj = env->GetObjectField(currentMop, g_mopHitVecField);
            if (env->ExceptionCheck()) { env->ExceptionClear(); hitVecObj = nullptr; }
            if (hitVecObj) {
                existingHitPos.x = env->GetDoubleField(hitVecObj, g_vec3X);
                existingHitPos.y = env->GetDoubleField(hitVecObj, g_vec3Y);
                existingHitPos.z = env->GetDoubleField(hitVecObj, g_vec3Z);
                if (!env->ExceptionCheck()) hasExistingHitPos = true;
                else env->ExceptionClear();
                env->DeleteLocalRef(hitVecObj);
            }
        }
        if (!hasExistingHitPos) {
            existingHitPos.x = env->GetDoubleField(existingEntityHit, g_posXField);
            existingHitPos.y = env->GetDoubleField(existingEntityHit, g_posYField);
            existingHitPos.z = env->GetDoubleField(existingEntityHit, g_posZField);
            if (env->ExceptionCheck()) env->ExceptionClear();
        }

        double existingDist = eyePos.distanceTo(existingHitPos);

        // Vanilla survival never reports entity hits past 3.0 (the flag clamp).
        // A hit past 3.0 means creative 6.0 reach or a leftover expanded mop;
        // keep it only if it still falls inside the configured roll.
        if (existingDist > 3.0) {
            double reachDist = g_reachModule.engine().GetReachDistance(settings, isAllowed);
            bool verticalOk = true;
            if (settings.verticalCheck) {
                double entityY = env->GetDoubleField(existingEntityHit, g_posYField);
                if (env->ExceptionCheck()) env->ExceptionClear();
                if (std::abs(entityY - playerY) > 0.2) verticalOk = false;
            }

            if (isAllowed && existingDist <= reachDist && verticalOk) {
                env->DeleteLocalRef(existingEntityHit);
                if (currentMop) env->DeleteLocalRef(currentMop);
                if (playerController) env->DeleteLocalRef(playerController);
                if (viewEntity && !env->IsSameObject(viewEntity, player)) env->DeleteLocalRef(viewEntity);
                env->DeleteLocalRef(player);
                env->PopLocalFrame(nullptr);
                InterlockedExchange(&g_reachInExecution, 0);
                return;
            }

            // Hit outside configured reach or roll failed: disarm hit
            jobject blockMop = nullptr;
            if (g_entityRayTraceMethod) {
                blockMop = env->CallObjectMethod(viewEntity, g_entityRayTraceMethod, (jdouble)blockReach, (jfloat)partialTicks);
                if (env->ExceptionCheck()) { env->ExceptionClear(); blockMop = nullptr; }
            }
            if (g_objectMouseOverField) {
                env->SetObjectField(g_mcInstance, g_objectMouseOverField, blockMop);
                if (env->ExceptionCheck()) env->ExceptionClear();
            }
            if (g_pointedEntityField) {
                env->SetObjectField(g_mcInstance, g_pointedEntityField, nullptr);
                if (env->ExceptionCheck()) env->ExceptionClear();
            }
            if (g_entityRendererField && g_entityRendererPointedEntityField) {
                jobject er = env->GetObjectField(g_mcInstance, g_entityRendererField);
                if (env->ExceptionCheck()) { env->ExceptionClear(); er = nullptr; }
                if (er) {
                    env->SetObjectField(er, g_entityRendererPointedEntityField, nullptr);
                    if (env->ExceptionCheck()) env->ExceptionClear();
                    env->DeleteLocalRef(er);
                }
            }
            if (blockMop) env->DeleteLocalRef(blockMop);
            env->DeleteLocalRef(existingEntityHit);
            if (currentMop) env->DeleteLocalRef(currentMop);
            if (playerController) env->DeleteLocalRef(playerController);
            if (viewEntity && !env->IsSameObject(viewEntity, player)) env->DeleteLocalRef(viewEntity);
            env->DeleteLocalRef(player);
            env->PopLocalFrame(nullptr);
            InterlockedExchange(&g_reachInExecution, 0);
            return;
        }

        // existingDist <= 3.0: vanilla reach, keep vanilla hit!
        env->DeleteLocalRef(existingEntityHit);
        if (currentMop) env->DeleteLocalRef(currentMop);
        if (playerController) env->DeleteLocalRef(playerController);
        if (viewEntity && !env->IsSameObject(viewEntity, player)) env->DeleteLocalRef(viewEntity);
        env->DeleteLocalRef(player);
        env->PopLocalFrame(nullptr);
        InterlockedExchange(&g_reachInExecution, 0);
        return;
    }
    if (currentMop) env->DeleteLocalRef(currentMop);

    // Fallback: mc.objectMouseOver had no entity. Raytrace manually up to reachDist.
    if (!isAllowed) {
        if (playerController) env->DeleteLocalRef(playerController);
        if (viewEntity && !env->IsSameObject(viewEntity, player)) env->DeleteLocalRef(viewEntity);
        env->DeleteLocalRef(player);
        env->PopLocalFrame(nullptr);
        InterlockedExchange(&g_reachInExecution, 0);
        return;
    }

    double reachDist = g_reachModule.engine().GetReachDistance(settings, isAllowed);
    if (reachDist <= 3.0) {
        if (playerController) env->DeleteLocalRef(playerController);
        if (viewEntity && !env->IsSameObject(viewEntity, player)) env->DeleteLocalRef(viewEntity);
        env->DeleteLocalRef(player);
        env->PopLocalFrame(nullptr);
        InterlockedExchange(&g_reachInExecution, 0);
        return;
    }

    jobject world = env->GetObjectField(g_mcInstance, g_theWorldField);
    if (env->ExceptionCheck() || !world) {
        if (env->ExceptionCheck()) env->ExceptionClear();
        if (playerController) env->DeleteLocalRef(playerController);
        if (viewEntity && !env->IsSameObject(viewEntity, player)) env->DeleteLocalRef(viewEntity);
        env->DeleteLocalRef(player);
        env->PopLocalFrame(nullptr);
        InterlockedExchange(&g_reachInExecution, 0);
        return;
    }

    jobject entityRenderer = nullptr;
    if (g_entityRendererField) {
        entityRenderer = env->GetObjectField(g_mcInstance, g_entityRendererField);
        if (env->ExceptionCheck()) { env->ExceptionClear(); entityRenderer = nullptr; }
    }

    jobject rayTraceResult = nullptr;
    if (g_entityRayTraceMethod) {
        rayTraceResult = env->CallObjectMethod(viewEntity, g_entityRayTraceMethod, (jdouble)reachDist, (jfloat)partialTicks);
        if (env->ExceptionCheck()) { env->ExceptionClear(); rayTraceResult = nullptr; }
    }

    double d3 = reachDist;
    if (rayTraceResult && g_mopHitVecField && g_vec3X && g_vec3Y && g_vec3Z) {
        jobject hitVecObj = env->GetObjectField(rayTraceResult, g_mopHitVecField);
        if (env->ExceptionCheck()) { env->ExceptionClear(); hitVecObj = nullptr; }
        if (hitVecObj) {
            reach::Vec3 hitPos;
            hitPos.x = env->GetDoubleField(hitVecObj, g_vec3X);
            hitPos.y = env->GetDoubleField(hitVecObj, g_vec3Y);
            hitPos.z = env->GetDoubleField(hitVecObj, g_vec3Z);
            if (!env->ExceptionCheck()) {
                d3 = eyePos.distanceTo(hitPos);
            } else {
                env->ExceptionClear();
            }
            env->DeleteLocalRef(hitVecObj);
        }
    }
    if (d3 > 6.0) d3 = 6.0;

    reach::Vec3 lookVec;
    bool haveLook = false;
    if (g_getLookMethod && g_vec3X && g_vec3Y && g_vec3Z) {
        jobject lookVecObj = env->CallObjectMethod(viewEntity, g_getLookMethod, (jfloat)partialTicks);
        if (env->ExceptionCheck()) { env->ExceptionClear(); lookVecObj = nullptr; }
        if (lookVecObj) {
            lookVec.x = env->GetDoubleField(lookVecObj, g_vec3X);
            lookVec.y = env->GetDoubleField(lookVecObj, g_vec3Y);
            lookVec.z = env->GetDoubleField(lookVecObj, g_vec3Z);
            if (!env->ExceptionCheck()) haveLook = true;
            else env->ExceptionClear();
            env->DeleteLocalRef(lookVecObj);
        }
    }
    if (!haveLook && g_rotationYawField && g_rotationPitchField) {
        float yaw = env->GetFloatField(viewEntity, g_rotationYawField);
        float pitch = env->GetFloatField(viewEntity, g_rotationPitchField);
        if (env->ExceptionCheck()) env->ExceptionClear();
        const double kPi = 3.14159265358979323846;
        double yRad = yaw * (kPi / 180.0);
        double pRad = pitch * (kPi / 180.0);
        lookVec.x = -std::sin(yRad) * std::cos(pRad);
        lookVec.y = -std::sin(pRad);
        lookVec.z = std::cos(yRad) * std::cos(pRad);
    }
    reach::Vec3 reachEnd = eyePos.addVector(lookVec.x * reachDist, lookVec.y * reachDist, lookVec.z * reachDist);

    reach::AxisAlignedBB searchBox;
    bool haveBox = false;
    if (g_getEntityBoundingBoxMethod && g_aabbMinX && g_aabbMinY && g_aabbMinZ && g_aabbMaxX && g_aabbMaxY && g_aabbMaxZ) {
        jobject bbObj = env->CallObjectMethod(viewEntity, g_getEntityBoundingBoxMethod);
        if (env->ExceptionCheck()) { env->ExceptionClear(); bbObj = nullptr; }
        if (bbObj) {
            searchBox.minX = env->GetDoubleField(bbObj, g_aabbMinX);
            searchBox.minY = env->GetDoubleField(bbObj, g_aabbMinY);
            searchBox.minZ = env->GetDoubleField(bbObj, g_aabbMinZ);
            searchBox.maxX = env->GetDoubleField(bbObj, g_aabbMaxX);
            searchBox.maxY = env->GetDoubleField(bbObj, g_aabbMaxY);
            searchBox.maxZ = env->GetDoubleField(bbObj, g_aabbMaxZ);
            if (!env->ExceptionCheck()) haveBox = true;
            else env->ExceptionClear();
            env->DeleteLocalRef(bbObj);
        }
    }
    if (!haveBox) {
        double px = env->GetDoubleField(viewEntity, g_posXField);
        double py = env->GetDoubleField(viewEntity, g_posYField);
        double pz = env->GetDoubleField(viewEntity, g_posZField);
        if (env->ExceptionCheck()) env->ExceptionClear();
        searchBox = reach::AxisAlignedBB(px - 0.3, py, pz - 0.3, px + 0.3, py + 1.8, pz + 0.3);
    }
    searchBox = searchBox.addCoord(lookVec.x * reachDist, lookVec.y * reachDist, lookVec.z * reachDist).expand(1.0, 1.0, 1.0);

    jobject searchBoxObj = nullptr;
    if (g_axisAlignedBBClass && g_aabbCtor) {
        searchBoxObj = env->NewObject(g_axisAlignedBBClass, g_aabbCtor,
            searchBox.minX, searchBox.minY, searchBox.minZ,
            searchBox.maxX, searchBox.maxY, searchBox.maxZ);
        if (env->ExceptionCheck()) { env->ExceptionClear(); searchBoxObj = nullptr; }
    }

    jobject entityList = nullptr;
    if (searchBoxObj && g_getEntitiesWithinAABBExcludingEntityMethod) {
        entityList = env->CallObjectMethod(world, g_getEntitiesWithinAABBExcludingEntityMethod, viewEntity, searchBoxObj);
        if (env->ExceptionCheck()) { env->ExceptionClear(); entityList = nullptr; }
        env->DeleteLocalRef(searchBoxObj);
    }

    jobject bestEntity = nullptr;
    reach::Vec3 bestHitVec;
    bool hasBestHitVec = false;
    double d4 = d3;

    jobject ridingEntity = nullptr;
    if (g_ridingEntityField) {
        ridingEntity = env->GetObjectField(viewEntity, g_ridingEntityField);
        if (env->ExceptionCheck()) { env->ExceptionClear(); ridingEntity = nullptr; }
    }

    int listSize = (entityList && g_listSizeMethod) ? env->CallIntMethod(entityList, g_listSizeMethod) : 0;
    if (env->ExceptionCheck()) { env->ExceptionClear(); listSize = 0; }

    playerY = env->GetDoubleField(viewEntity, g_posYField);
    if (env->ExceptionCheck()) env->ExceptionClear();

    for (int i = 0; i < listSize && g_listGetMethod; ++i) {
        jobject entity = env->CallObjectMethod(entityList, g_listGetMethod, i);
        if (env->ExceptionCheck()) { env->ExceptionClear(); break; }
        if (!entity) continue;

        if (env->IsSameObject(entity, viewEntity)) {
            env->DeleteLocalRef(entity);
            continue;
        }

        if (g_canBeCollidedWithMethod) {
            jboolean canCollide = env->CallBooleanMethod(entity, g_canBeCollidedWithMethod);
            if (env->ExceptionCheck()) { env->ExceptionClear(); canCollide = JNI_FALSE; }
            if (!canCollide) {
                env->DeleteLocalRef(entity);
                continue;
            }
        }

        if (settings.verticalCheck) {
            double entityY = env->GetDoubleField(entity, g_posYField);
            if (env->ExceptionCheck()) env->ExceptionClear();
            if (std::abs(entityY - playerY) > 0.2) {
                env->DeleteLocalRef(entity);
                continue;
            }
        }

        float borderSize = 0.0f;
        if (g_getCollisionBorderSizeMethod) {
            borderSize = env->CallFloatMethod(entity, g_getCollisionBorderSizeMethod);
            if (env->ExceptionCheck()) { env->ExceptionClear(); borderSize = 0.0f; }
        }

        reach::AxisAlignedBB entityAABB;
        bool haveEntityAABB = false;
        if (g_getEntityBoundingBoxMethod && g_aabbMinX && g_aabbMinY && g_aabbMinZ && g_aabbMaxX && g_aabbMaxY && g_aabbMaxZ) {
            jobject bb = env->CallObjectMethod(entity, g_getEntityBoundingBoxMethod);
            if (env->ExceptionCheck()) { env->ExceptionClear(); bb = nullptr; }
            if (bb) {
                entityAABB.minX = env->GetDoubleField(bb, g_aabbMinX);
                entityAABB.minY = env->GetDoubleField(bb, g_aabbMinY);
                entityAABB.minZ = env->GetDoubleField(bb, g_aabbMinZ);
                entityAABB.maxX = env->GetDoubleField(bb, g_aabbMaxX);
                entityAABB.maxY = env->GetDoubleField(bb, g_aabbMaxY);
                entityAABB.maxZ = env->GetDoubleField(bb, g_aabbMaxZ);
                if (!env->ExceptionCheck()) haveEntityAABB = true;
                else env->ExceptionClear();
                env->DeleteLocalRef(bb);
            }
        }
        if (!haveEntityAABB) {
            double ex = env->GetDoubleField(entity, g_posXField);
            double ey = env->GetDoubleField(entity, g_posYField);
            double ez = env->GetDoubleField(entity, g_posZField);
            if (env->ExceptionCheck()) env->ExceptionClear();
            entityAABB = reach::AxisAlignedBB(ex - 0.3, ey, ez - 0.3, ex + 0.3, ey + 1.8, ez + 0.3);
        }
        entityAABB = entityAABB.expand((double)borderSize, (double)borderSize, (double)borderSize);

        reach::Vec3 intercept;
        bool hasIntercept = entityAABB.calculateIntercept(eyePos, reachEnd, intercept);

        if (entityAABB.isVecInside(eyePos)) {
            if (0.0 < d4 || d4 == 0.0) {
                if (bestEntity) env->DeleteLocalRef(bestEntity);
                bestEntity = entity;
                bestHitVec = hasIntercept ? intercept : eyePos;
                hasBestHitVec = true;
                d4 = 0.0;
                continue;
            }
            env->DeleteLocalRef(entity);
            continue;
        }

        if (hasIntercept) {
            double d5 = eyePos.distanceTo(intercept);
            if (d5 < d4 || d4 == 0.0) {
                bool isRiding = ridingEntity && env->IsSameObject(entity, ridingEntity);
                bool canInteract = false;
                if (isRiding && g_canRiderInteractMethod) {
                    canInteract = (env->CallBooleanMethod(entity, g_canRiderInteractMethod) == JNI_TRUE);
                    if (env->ExceptionCheck()) { env->ExceptionClear(); canInteract = false; }
                }
                if (isRiding && !canInteract) {
                    if (d4 == 0.0) {
                        if (bestEntity) env->DeleteLocalRef(bestEntity);
                        bestEntity = entity;
                        bestHitVec = intercept;
                        hasBestHitVec = true;
                        continue;
                    }
                } else {
                    if (bestEntity) env->DeleteLocalRef(bestEntity);
                    bestEntity = entity;
                    bestHitVec = intercept;
                    hasBestHitVec = true;
                    d4 = d5;
                    continue;
                }
            }
        }

        env->DeleteLocalRef(entity);
    }

    if (bestEntity && (d4 < d3 || !rayTraceResult)) {
        jobject mop = nullptr;
        jobject vecObj = nullptr;
        if (g_vec3Class && g_vec3Ctor && hasBestHitVec) {
            vecObj = env->NewObject(g_vec3Class, g_vec3Ctor, bestHitVec.x, bestHitVec.y, bestHitVec.z);
            if (env->ExceptionCheck()) { env->ExceptionClear(); vecObj = nullptr; }
        }
        if (g_mopEntityVecCtor && vecObj) {
            mop = env->NewObject(g_movingObjectPositionClass, g_mopEntityVecCtor, bestEntity, vecObj);
            if (env->ExceptionCheck()) { env->ExceptionClear(); mop = nullptr; }
        }
        if (!mop && g_mopEntityCtor) {
            mop = env->NewObject(g_movingObjectPositionClass, g_mopEntityCtor, bestEntity);
            if (env->ExceptionCheck()) { env->ExceptionClear(); mop = nullptr; }
        }

        if (mop) {
            if (vecObj && g_mopHitVecField) {
                env->SetObjectField(mop, g_mopHitVecField, vecObj);
                if (env->ExceptionCheck()) env->ExceptionClear();
            }
            if (g_typeOfHitField && g_mopEntityTypeConst) {
                env->SetObjectField(mop, g_typeOfHitField, g_mopEntityTypeConst);
                if (env->ExceptionCheck()) env->ExceptionClear();
            }
            if (g_entityHitField) {
                env->SetObjectField(mop, g_entityHitField, bestEntity);
                if (env->ExceptionCheck()) env->ExceptionClear();
            }
            if (g_objectMouseOverField) {
                env->SetObjectField(g_mcInstance, g_objectMouseOverField, mop);
                if (env->ExceptionCheck()) env->ExceptionClear();
            }
            env->DeleteLocalRef(mop);
        }
        if (vecObj) env->DeleteLocalRef(vecObj);

        if (entityRenderer && g_entityRendererPointedEntityField) {
            env->SetObjectField(entityRenderer, g_entityRendererPointedEntityField, bestEntity);
            if (env->ExceptionCheck()) env->ExceptionClear();
        }
        if (g_pointedEntityField) {
            env->SetObjectField(g_mcInstance, g_pointedEntityField, bestEntity);
            if (env->ExceptionCheck()) env->ExceptionClear();
        }
    }

    if (bestEntity) env->DeleteLocalRef(bestEntity);
    if (ridingEntity) env->DeleteLocalRef(ridingEntity);
    if (entityList) env->DeleteLocalRef(entityList);
    if (entityRenderer) env->DeleteLocalRef(entityRenderer);
    if (rayTraceResult) env->DeleteLocalRef(rayTraceResult);
    if (playerController) env->DeleteLocalRef(playerController);
    if (world) env->DeleteLocalRef(world);
    if (viewEntity && !env->IsSameObject(viewEntity, player)) env->DeleteLocalRef(viewEntity);
    env->DeleteLocalRef(player);

    env->PopLocalFrame(nullptr);
    InterlockedExchange(&g_reachInExecution, 0);
}

static void ShutdownReach(JNIEnv* env) {
    LONG token = InterlockedExchange(&g_reachClassHookToken, 0);
    if (token > 0) {
        lc::UnregisterClassFileLoadHook((int)token);
    }
    InterlockedExchange(&g_reachRetransformArmed, 0);
    if (g_reachHookedGetMouseOver) {
        lc::SharedJvmtiClearBreakpoint(g_reachHookedGetMouseOver, 0);
        for (int i = 0; i < g_reachReturnSiteCount; ++i) {
            lc::SharedJvmtiClearBreakpoint(g_reachHookedGetMouseOver, g_reachReturnSites[i]);
        }
        g_reachHookedGetMouseOver = nullptr;
        g_reachReturnSiteCount = 0;
    }
    InterlockedExchange(&g_reachJvmtiArmed, 0);
    g_reachModule.reset();
    if (env) {
        if (g_reachHelperClass) { env->DeleteGlobalRef(g_reachHelperClass); g_reachHelperClass = nullptr; }
        if (g_entityRendererClass) { env->DeleteGlobalRef(g_entityRendererClass); g_entityRendererClass = nullptr; }
        if (g_playerControllerClass) { env->DeleteGlobalRef(g_playerControllerClass); g_playerControllerClass = nullptr; }
        if (g_axisAlignedBBClass) { env->DeleteGlobalRef(g_axisAlignedBBClass); g_axisAlignedBBClass = nullptr; }
    }
}


static bool IsSolidBlockAt(JNIEnv* env, double x, double y, double z) {
    if (!env || !g_mcInstance || !g_theWorldField || !g_blockPosClass || !g_blockPosIntCtor) return false;

    jobject world = env->GetObjectField(g_mcInstance, g_theWorldField);
    if (env->ExceptionCheck()) { env->ExceptionClear(); return false; }
    if (!world) return false;

    if (!g_worldGetBlockStateMethod) {
        jclass worldCls = env->GetObjectClass(world);
        if (worldCls && !env->ExceptionCheck()) {
            g_worldGetBlockStateMethod = lc::MethodID(env, worldCls, "getBlockState", "(Lnet/minecraft/util/BlockPos;)Lnet/minecraft/block/state/IBlockState;");
            if (!g_worldGetBlockStateMethod) {
                env->ExceptionClear();
                g_worldGetBlockStateMethod = lc::MethodID(env, worldCls, "func_180495_p", "(Lnet/minecraft/util/BlockPos;)Lnet/minecraft/block/state/IBlockState;");
            }
            if (!g_worldGetBlockStateMethod) env->ExceptionClear();
            env->DeleteLocalRef(worldCls);
        } else if (env->ExceptionCheck()) {
            env->ExceptionClear();
        }
    }

    if (!g_worldGetBlockStateMethod) {
        env->DeleteLocalRef(world);
        return false;
    }

    int bx = (int)std::floor(x);
    int by = (int)std::floor(y);
    int bz = (int)std::floor(z);
    jobject pos = env->NewObject(g_blockPosClass, g_blockPosIntCtor, (jint)bx, (jint)by, (jint)bz);
    if (env->ExceptionCheck() || !pos) {
        if (env->ExceptionCheck()) env->ExceptionClear();
        env->DeleteLocalRef(world);
        return false;
    }

    jobject state = env->CallObjectMethod(world, g_worldGetBlockStateMethod, pos);
    env->DeleteLocalRef(pos);
    env->DeleteLocalRef(world);
    if (env->ExceptionCheck() || !state) {
        if (env->ExceptionCheck()) env->ExceptionClear();
        return false;
    }

    if (!g_blockStateGetBlockMethod) {
        jclass stateCls = env->GetObjectClass(state);
        if (stateCls && !env->ExceptionCheck()) {
            g_blockStateGetBlockMethod = lc::MethodID(env, stateCls, "getBlock", "()Lnet/minecraft/block/Block;");
            if (!g_blockStateGetBlockMethod) {
                env->ExceptionClear();
                g_blockStateGetBlockMethod = lc::MethodID(env, stateCls, "func_177230_c", "()Lnet/minecraft/block/Block;");
            }
            if (!g_blockStateGetBlockMethod) env->ExceptionClear();
            env->DeleteLocalRef(stateCls);
        } else if (env->ExceptionCheck()) {
            env->ExceptionClear();
        }
    }

    if (!g_blockStateGetBlockMethod) {
        env->DeleteLocalRef(state);
        return false;
    }

    jobject block = env->CallObjectMethod(state, g_blockStateGetBlockMethod);
    env->DeleteLocalRef(state);
    if (env->ExceptionCheck() || !block) {
        if (env->ExceptionCheck()) env->ExceptionClear();
        return false;
    }

    if (!g_blockGetMaterialMethod) {
        jclass blockCls = env->GetObjectClass(block);
        if (blockCls && !env->ExceptionCheck()) {
            g_blockGetMaterialMethod = lc::MethodID(env, blockCls, "getMaterial", "()Lnet/minecraft/block/material/Material;");
            if (!g_blockGetMaterialMethod) {
                env->ExceptionClear();
                g_blockGetMaterialMethod = lc::MethodID(env, blockCls, "func_149688_o", "()Lnet/minecraft/block/material/Material;");
            }
            if (!g_blockGetMaterialMethod) env->ExceptionClear();
            env->DeleteLocalRef(blockCls);
        } else if (env->ExceptionCheck()) {
            env->ExceptionClear();
        }
    }

    if (!g_blockGetMaterialMethod) {
        env->DeleteLocalRef(block);
        return false;
    }

    jobject material = env->CallObjectMethod(block, g_blockGetMaterialMethod);
    env->DeleteLocalRef(block);
    if (env->ExceptionCheck() || !material) {
        if (env->ExceptionCheck()) env->ExceptionClear();
        return false;
    }

    if (!g_materialIsSolidMethod) {
        jclass materialCls = env->GetObjectClass(material);
        if (materialCls && !env->ExceptionCheck()) {
            g_materialIsSolidMethod = env->GetMethodID(materialCls, "isSolid", "()Z");
            if (!g_materialIsSolidMethod) {
                env->ExceptionClear();
                g_materialIsSolidMethod = lc::MethodID(env, materialCls, "func_76220_a", "()Z");
            }
            if (!g_materialIsSolidMethod) env->ExceptionClear();
            env->DeleteLocalRef(materialCls);
        } else if (env->ExceptionCheck()) {
            env->ExceptionClear();
        }
    }

    bool solid = false;
    if (g_materialIsSolidMethod) {
        solid = env->CallBooleanMethod(material, g_materialIsSolidMethod) == JNI_TRUE;
        if (env->ExceptionCheck()) { env->ExceptionClear(); solid = false; }
    }
    env->DeleteLocalRef(material);
    return solid;
}

static std::string LegacyGetBlockUnlocalizedName(JNIEnv* env, jobject block) {
    if (!env || !block) return "";
    jclass blockCls = env->GetObjectClass(block);
    if (!blockCls) return "";
    if (!g_blockGetUnlocalizedNameMethod) {
        g_blockGetUnlocalizedNameMethod = env->GetMethodID(blockCls, "getUnlocalizedName", "()Ljava/lang/String;");
        if (!g_blockGetUnlocalizedNameMethod) {
            env->ExceptionClear();
            g_blockGetUnlocalizedNameMethod = lc::MethodID(env, blockCls, "func_149732_F", "()Ljava/lang/String;");
        }
        if (!g_blockGetUnlocalizedNameMethod) env->ExceptionClear();
    }
    env->DeleteLocalRef(blockCls);
    if (!g_blockGetUnlocalizedNameMethod) return "";
    jstring js = (jstring)env->CallObjectMethod(block, g_blockGetUnlocalizedNameMethod);
    if (env->ExceptionCheck() || !js) {
        if (env->ExceptionCheck()) env->ExceptionClear();
        return "";
    }
    const char* utf = env->GetStringUTFChars(js, nullptr);
    std::string out = utf ? utf : "";
    if (utf) env->ReleaseStringUTFChars(js, utf);
    env->DeleteLocalRef(js);
    return out;
}

static std::string LegacyPixelPartyFormatColorLabel(const std::string& unloc) {
    if (unloc.empty()) return "clay";
    std::string lower = unloc;
    for (char& c : lower) c = (char)tolower((unsigned char)c);
    size_t dot = lower.rfind('.');
    std::string name = (dot != std::string::npos) ? lower.substr(dot + 1) : lower;
    if (name == "name" && dot != std::string::npos) {
        size_t prev = lower.rfind('.', dot - 1);
        if (prev != std::string::npos) name = lower.substr(prev + 1, dot - prev - 1);
    }
    if (name.find("clayhardenedstained") != std::string::npos) return "clay";
    if (name == "clayhardened" || name == "hardenedclay") return "white";
    return name;
}

static bool LegacyPixelPartyIsClayDesc(const std::string& unloc) {
    std::string lower = unloc;
    for (char& c : lower) c = (char)tolower((unsigned char)c);
    return lower.find("terracotta") != std::string::npos
        || lower.find("clayhardenedstained") != std::string::npos
        || lower.find("hardenedclay") != std::string::npos
        || lower.find("stained_hardened_clay") != std::string::npos;
}

static bool LegacyGetBlockAtIsNonAir(JNIEnv* env, int bx, int by, int bz, jobject* outBlock, std::string* outUnloc) {
    if (outBlock) *outBlock = nullptr;
    if (outUnloc) outUnloc->clear();
    if (!IsSolidBlockAt(env, (double)bx + 0.5, (double)by + 0.5, (double)bz + 0.5)) return false;

    if (!env || !g_mcInstance || !g_theWorldField || !g_blockPosClass || !g_blockPosIntCtor) return false;
    jobject world = env->GetObjectField(g_mcInstance, g_theWorldField);
    if (env->ExceptionCheck()) { env->ExceptionClear(); return false; }
    if (!world) return false;

    if (!g_worldGetBlockStateMethod) {
        jclass worldCls = env->GetObjectClass(world);
        if (worldCls) {
            g_worldGetBlockStateMethod = lc::MethodID(env, worldCls, "getBlockState", "(Lnet/minecraft/util/BlockPos;)Lnet/minecraft/block/state/IBlockState;");
            if (!g_worldGetBlockStateMethod) {
                env->ExceptionClear();
                g_worldGetBlockStateMethod = lc::MethodID(env, worldCls, "func_180495_p", "(Lnet/minecraft/util/BlockPos;)Lnet/minecraft/block/state/IBlockState;");
            }
            if (!g_worldGetBlockStateMethod) env->ExceptionClear();
            env->DeleteLocalRef(worldCls);
        }
    }
    if (!g_worldGetBlockStateMethod) { env->DeleteLocalRef(world); return false; }

    jobject pos = env->NewObject(g_blockPosClass, g_blockPosIntCtor, (jint)bx, (jint)by, (jint)bz);
    if (env->ExceptionCheck() || !pos) {
        if (env->ExceptionCheck()) env->ExceptionClear();
        env->DeleteLocalRef(world);
        return false;
    }
    jobject state = env->CallObjectMethod(world, g_worldGetBlockStateMethod, pos);
    env->DeleteLocalRef(pos);
    env->DeleteLocalRef(world);
    if (env->ExceptionCheck() || !state) {
        if (env->ExceptionCheck()) env->ExceptionClear();
        return false;
    }

    if (!g_blockStateGetBlockMethod) {
        jclass stateCls = env->GetObjectClass(state);
        if (stateCls) {
            g_blockStateGetBlockMethod = lc::MethodID(env, stateCls, "getBlock", "()Lnet/minecraft/block/Block;");
            if (!g_blockStateGetBlockMethod) {
                env->ExceptionClear();
                g_blockStateGetBlockMethod = lc::MethodID(env, stateCls, "func_177230_c", "()Lnet/minecraft/block/Block;");
            }
            if (!g_blockStateGetBlockMethod) env->ExceptionClear();
            env->DeleteLocalRef(stateCls);
        }
    }
    if (!g_blockStateGetBlockMethod) { env->DeleteLocalRef(state); return false; }

    jobject block = env->CallObjectMethod(state, g_blockStateGetBlockMethod);
    env->DeleteLocalRef(state);
    if (env->ExceptionCheck() || !block) {
        if (env->ExceptionCheck()) env->ExceptionClear();
        return false;
    }
    if (outUnloc) *outUnloc = LegacyGetBlockUnlocalizedName(env, block);
    if (outBlock) *outBlock = block;
    else env->DeleteLocalRef(block);
    return true;
}

// Like LegacyGetBlockAtIsNonAir, but does not require Material.isSolid() —
// BedPlates needs non-solid blocks (e.g. beds themselves) too. Returns the
// normalized block id via outId; false/empty for air or unresolved blocks.
static bool LegacyGetBlockIdAtAny(JNIEnv* env, int bx, int by, int bz, std::string* outId) {
    if (outId) outId->clear();
    if (!env || !g_mcInstance || !g_theWorldField || !g_blockPosClass || !g_blockPosIntCtor) return false;
    jobject world = env->GetObjectField(g_mcInstance, g_theWorldField);
    if (env->ExceptionCheck()) { env->ExceptionClear(); return false; }
    if (!world) return false;

    if (!g_worldGetBlockStateMethod) {
        jclass worldCls = env->GetObjectClass(world);
        if (worldCls) {
            g_worldGetBlockStateMethod = lc::MethodID(env, worldCls, "getBlockState", "(Lnet/minecraft/util/BlockPos;)Lnet/minecraft/block/state/IBlockState;");
            if (!g_worldGetBlockStateMethod) {
                env->ExceptionClear();
                g_worldGetBlockStateMethod = lc::MethodID(env, worldCls, "func_180495_p", "(Lnet/minecraft/util/BlockPos;)Lnet/minecraft/block/state/IBlockState;");
            }
            if (!g_worldGetBlockStateMethod) env->ExceptionClear();
            env->DeleteLocalRef(worldCls);
        }
    }
    if (!g_worldGetBlockStateMethod) { env->DeleteLocalRef(world); return false; }

    jobject pos = env->NewObject(g_blockPosClass, g_blockPosIntCtor, (jint)bx, (jint)by, (jint)bz);
    if (env->ExceptionCheck() || !pos) {
        if (env->ExceptionCheck()) env->ExceptionClear();
        env->DeleteLocalRef(world);
        return false;
    }
    jobject state = env->CallObjectMethod(world, g_worldGetBlockStateMethod, pos);
    env->DeleteLocalRef(pos);
    env->DeleteLocalRef(world);
    if (env->ExceptionCheck() || !state) {
        if (env->ExceptionCheck()) env->ExceptionClear();
        return false;
    }

    if (!g_blockStateGetBlockMethod) {
        jclass stateCls = env->GetObjectClass(state);
        if (stateCls) {
            g_blockStateGetBlockMethod = lc::MethodID(env, stateCls, "getBlock", "()Lnet/minecraft/block/Block;");
            if (!g_blockStateGetBlockMethod) {
                env->ExceptionClear();
                g_blockStateGetBlockMethod = lc::MethodID(env, stateCls, "func_177230_c", "()Lnet/minecraft/block/Block;");
            }
            if (!g_blockStateGetBlockMethod) env->ExceptionClear();
            env->DeleteLocalRef(stateCls);
        }
    }
    if (!g_blockStateGetBlockMethod) { env->DeleteLocalRef(state); return false; }

    jobject block = env->CallObjectMethod(state, g_blockStateGetBlockMethod);
    env->DeleteLocalRef(state);
    if (env->ExceptionCheck() || !block) {
        if (env->ExceptionCheck()) env->ExceptionClear();
        return false;
    }
    std::string unloc = LegacyGetBlockUnlocalizedName(env, block);
    env->DeleteLocalRef(block);
    std::string id = lc::BlockEspNormalizeId(unloc);
    if (id.empty() || lc::IsIgnorableBedPlateBlockId(id)) return false;
    if (outId) *outId = id;
    return true;
}

static bool LegacyResolveHeldClayBlock(JNIEnv* env, jobject player,
    jobject* outBlock, std::string* outUnloc, std::string* outLabel) {
    if (outBlock) *outBlock = nullptr;
    if (outUnloc) outUnloc->clear();
    if (outLabel) outLabel->clear();
    if (!env || !player || !g_getHeldItemMethod) return false;

    if (!g_itemBlockClass) return false;
    if (!g_blockItemGetBlockMethod) {
        jclass biCls = g_itemBlockClass;
        g_blockItemGetBlockMethod = lc::MethodID(env, biCls, "getBlock", "()Lnet/minecraft/block/Block;");
        if (!g_blockItemGetBlockMethod) {
            env->ExceptionClear();
            g_blockItemGetBlockMethod = lc::MethodID(env, biCls, "func_179223_d", "()Lnet/minecraft/block/Block;");
        }
        if (!g_blockItemGetBlockMethod) {
            if (!g_loggedPixelPartyResolveFail) {
                g_loggedPixelPartyResolveFail = true;
                Log("PixelParty legacy: BlockItem.getBlock unresolved");
            }
            env->ExceptionClear();
            return false;
        }
    }

    jobject stack = env->CallObjectMethod(player, g_getHeldItemMethod);
    if (env->ExceptionCheck() || !stack) {
        if (env->ExceptionCheck()) env->ExceptionClear();
        return false;
    }
    jclass stCls = env->GetObjectClass(stack);
    jmethodID getItem = stCls ? lc::MethodID(env, stCls, "getItem", "()Lnet/minecraft/item/Item;") : nullptr;
    if (!getItem && stCls) {
        env->ExceptionClear();
        getItem = lc::MethodID(env, stCls, "func_77973_b", "()Lnet/minecraft/item/Item;");
    }
    if (stCls) env->DeleteLocalRef(stCls);
    if (!getItem) { env->DeleteLocalRef(stack); return false; }

    jobject item = env->CallObjectMethod(stack, getItem);
    env->DeleteLocalRef(stack);
    if (env->ExceptionCheck() || !item) {
        if (env->ExceptionCheck()) env->ExceptionClear();
        return false;
    }
    if (env->IsInstanceOf(item, g_itemBlockClass) != JNI_TRUE) {
        env->DeleteLocalRef(item);
        return false;
    }
    jobject block = env->CallObjectMethod(item, g_blockItemGetBlockMethod);
    env->DeleteLocalRef(item);
    if (env->ExceptionCheck() || !block) {
        if (env->ExceptionCheck()) env->ExceptionClear();
        return false;
    }
    std::string unloc = LegacyGetBlockUnlocalizedName(env, block);
    if (!LegacyPixelPartyIsClayDesc(unloc)) {
        env->DeleteLocalRef(block);
        return false;
    }
    if (outUnloc) *outUnloc = unloc;
    if (outLabel) *outLabel = LegacyPixelPartyFormatColorLabel(unloc);
    if (outBlock) *outBlock = block;
    else env->DeleteLocalRef(block);
    return true;
}

static bool LegacyBlocksMatch(JNIEnv* env, jobject heldBlock, const std::string& heldUnloc,
    jobject worldBlock, const std::string& worldUnloc) {
    if (!env || !heldBlock || !worldBlock) return false;
    if (env->IsSameObject(heldBlock, worldBlock) == JNI_TRUE) return true;
    if (!heldUnloc.empty() && heldUnloc == worldUnloc) return true;
    return false;
}

static void RefreshPixelPartyMouseSensitivityLegacy(JNIEnv* env) {
    if (!env || !g_mcInstance) return;
    if (!g_gameSettingsField && g_mcClass) {
        g_gameSettingsField = lc::FieldID(env, g_mcClass, "gameSettings",
            "Lnet/minecraft/client/settings/GameSettings;");
        if (env->ExceptionCheck()) { env->ExceptionClear(); g_gameSettingsField = nullptr; }
        if (!g_gameSettingsField) {
            g_gameSettingsField = lc::FieldID(env, g_mcClass, "field_71474_y",
                "Lnet/minecraft/client/settings/GameSettings;");
            if (env->ExceptionCheck()) { env->ExceptionClear(); g_gameSettingsField = nullptr; }
        }
    }
    if (!g_gameSettingsField) return;
    jobject gs = env->GetObjectField(g_mcInstance, g_gameSettingsField);
    if (env->ExceptionCheck() || !gs) {
        if (env->ExceptionCheck()) env->ExceptionClear();
        return;
    }
    if (!g_mouseSensitivityField) {
        jclass gsCls = env->GetObjectClass(gs);
        if (gsCls) {
            g_mouseSensitivityField = env->GetFieldID(gsCls, "mouseSensitivity", "F");
            if (env->ExceptionCheck() || !g_mouseSensitivityField) {
                env->ExceptionClear();
                g_mouseSensitivityField = lc::FieldID(env, gsCls, "field_74341_c", "F");
                if (env->ExceptionCheck()) { env->ExceptionClear(); g_mouseSensitivityField = nullptr; }
            }
            env->DeleteLocalRef(gsCls);
        }
    }
    if (g_mouseSensitivityField) {
        const float sens = env->GetFloatField(gs, g_mouseSensitivityField);
        if (!env->ExceptionCheck() && std::isfinite(sens) && sens >= 0.0f && sens <= 1.0f)
            g_killAuraMouseSens = sens;
        else if (env->ExceptionCheck()) env->ExceptionClear();
    }
    env->DeleteLocalRef(gs);
}

static void UpdatePixelPartyAssistLegacy(JNIEnv* env, const Config& cfg, const GameState& state) {
    DWORD now = GetTickCount();
    if (now - g_lastPixelPartyUpdateMs < lc::kPixelPartyScanIntervalMs) return;
    g_lastPixelPartyUpdateMs = now;
    RefreshPixelPartyMouseSensitivityLegacy(env);

    PixelPartySnap snap;
    snap.active = true;

    if (!env || !g_mapped || !g_mcInstance || state.guiOpen) {
        snap.status = state.guiOpen ? "Close menu" : "Waiting for world...";
        LockGuard lk(g_pixelPartyMutex);
        g_pixelPartySnap = snap;
        return;
    }

    jobject player = env->GetObjectField(g_mcInstance, g_thePlayerField);
    if (!player) {
        snap.status = "No player";
        LockGuard lk(g_pixelPartyMutex);
        g_pixelPartySnap = snap;
        return;
    }

    double px = state.posX, py = state.posY, pz = state.posZ;
    jobject heldBlock = nullptr;
    std::string heldUnloc;
    snap.holdingValid = LegacyResolveHeldClayBlock(env, player, &heldBlock, &heldUnloc, &snap.colorLabel);
    env->DeleteLocalRef(player);

    if (!snap.holdingValid || !heldBlock) {
        if (heldBlock) env->DeleteLocalRef(heldBlock);
        snap.status = "Hold matching terracotta";
        LockGuard lk(g_pixelPartyMutex);
        g_pixelPartySnap = snap;
        return;
    }

    int radius = cfg.pixelPartyScanRadius;
    if (radius < 8) radius = 8;
    if (radius > 48) radius = 48;

    // Anchor the scan to the platform floor instead of the live player Y. While the
    // player jumps (auto-walk pulses jump to gain speed) py rises a full block, which
    // previously pushed the colored floor out of the scanned band and made the target
    // flicker off every jump. Re-lock the platform only when the player is genuinely
    // resting on a floor (a solid block directly beneath the feet), and keep scanning
    // that locked level while airborne.
    //
    // NOTE: the earlier heuristic re-locked whenever the feet fraction was near zero
    // (pyFrac < 0.05). That also fired mid-jump every time py crossed an integer Y
    // (e.g. passing through the apex), re-anchoring the band one level too high and
    // dropping the real floor for a split second — the residual stutter being fixed here.
    int feetY = (int)std::floor(py);
    bool grounded = IsSolidBlockAt(env, px, py - 0.1, pz);
    if (grounded) {
        g_pixelPartyPlatformY = feetY - 1;
        g_pixelPartyPlatformYValid = true;
    }
    int platformY;
    if (g_pixelPartyPlatformYValid &&
        (feetY - g_pixelPartyPlatformY) >= 0 &&
        (feetY - g_pixelPartyPlatformY) <= 4) {
        platformY = g_pixelPartyPlatformY;
    } else {
        platformY = feetY - 1;
        g_pixelPartyPlatformY = platformY;
        g_pixelPartyPlatformYValid = true;
    }
    int floorYs[2] = { platformY, platformY + 1 };
    int pxBlock = (int)std::floor(px);
    int pzBlock = (int)std::floor(pz);

    double bestDist = -1.0;
    int bestBx = 0, bestBy = platformY, bestBz = 0;

    for (int yi = 0; yi < 2; yi++) {
        int scanY = floorYs[yi];
        for (int dx = -radius; dx <= radius; dx++) {
            for (int dz = -radius; dz <= radius; dz++) {
                int bx = pxBlock + dx;
                int bz = pzBlock + dz;
                jobject worldBlock = nullptr;
                std::string worldUnloc;
                if (!LegacyGetBlockAtIsNonAir(env, bx, scanY, bz, &worldBlock, &worldUnloc)) continue;
                if (!LegacyBlocksMatch(env, heldBlock, heldUnloc, worldBlock, worldUnloc)) {
                    env->DeleteLocalRef(worldBlock);
                    continue;
                }
                double cx = bx + 0.5 - px;
                double cz = bz + 0.5 - pz;
                double hDist = std::sqrt(cx * cx + cz * cz);
                env->DeleteLocalRef(worldBlock);
                if (bestDist < 0.0 || hDist < bestDist) {
                    bestDist = hDist;
                    bestBx = bx;
                    bestBy = scanY;
                    bestBz = bz;
                }
            }
        }
    }

    env->DeleteLocalRef(heldBlock);

    if (bestDist < 0.0) {
        snap.status = "No match in range";
        LockGuard lk(g_pixelPartyMutex);
        g_pixelPartySnap = snap;
        return;
    }

    snap.targetFound = true;
    snap.tx = bestBx + 0.5;
    snap.ty = bestBy + 0.5;
    snap.tz = bestBz + 0.5;
    snap.dist = bestDist;
    double toX = snap.tx - px;
    double toZ = snap.tz - pz;
    snap.targetYaw = (float)(std::atan2(-toX, toZ) * 57.29577951308232);
    snap.status = "";

    LockGuard lk(g_pixelPartyMutex);
    g_pixelPartySnap = snap;
}


static void LogChestStealerMappingMissing(const char* detail) {
    DWORD now = GetTickCount();
    if (now - g_lastChestStealerMappingLogMs < 5000) return;
    g_lastChestStealerMappingLogMs = now;
    Log(std::string("ChestStealer JNI unresolved: ") + (detail ? detail : "unknown"));
}

static std::string ChestStealerLower(std::string s) {
    for (char& ch : s) ch = (char)std::tolower((unsigned char)ch);
    return s;
}

// Module-owned, client-side only: Minecraft 1.8.9 applies a short click lockout
// after a miss. Reset only that local counter; never invoke combat methods or
// send packets, and do not gate it on the crosshair currently showing a miss
static void UpdateNoHurtCamLegacy(JNIEnv* env, const Config& cfg, const GameState& state) {
    if (!env || !cfg.noHurtCam || !state.mapped || !g_mcInstance || !g_thePlayerField)
        return;

    jobject player = env->GetObjectField(g_mcInstance, g_thePlayerField);
    if (env->ExceptionCheck()) { env->ExceptionClear(); return; }
    if (!player) return;
    // Velocity and Fight Status normally resolve hurtTime; resolve it here too so
    // No Hurt Cam works on its own.
    EnsureVelocityMappings(env, player);
    if (!g_hurtTimeField) { env->DeleteLocalRef(player); return; }

    jint hurtTime = env->GetIntField(player, g_hurtTimeField);
    if (env->ExceptionCheck()) { env->ExceptionClear(); env->DeleteLocalRef(player); return; }
    if (jumpreset::NoHurtCamClearAllowed(
            static_cast<int>(hurtTime), cfg.velocityEnabled,
            g_velocityModule.lastHurtTime(), cfg.jumpReset,
            g_jumpResetModule.seenHurt())) {
        env->SetIntField(player, g_hurtTimeField, 0);
        if (env->ExceptionCheck()) env->ExceptionClear();
    }
    env->DeleteLocalRef(player);
}


// ===================== MODULE STATUS (1.8.9) =====================
// Reasons a supported module is idle; sent to the loader as "moduleStatus".
static void SetModuleStatusLegacy(const char* moduleId, const std::string& reason) {
    g_bridgeContext.setModuleStatus(moduleId, reason);
}

static std::string ModuleStatusJsonLegacy() {
    return g_bridgeContext.moduleStatusJson();
}

static lc::game::RuntimeFlags LegacyRuntimeFlags(const GameState& state) {
    lc::game::RuntimeFlags flags;
    flags.mapped = state.mapped;
    flags.inWorld = state.inWorld;
    flags.screenOpen = state.guiOpen;
    flags.holdingBlock = state.holdingBlock;
    flags.breakingBlock = state.breakingBlock;
    flags.lookingAtEntity = state.lookingAtEntity;
    flags.lookingAtEntityLatched = state.lookingAtEntityLatched;
    flags.focused = g_mcInstance && g_gameHwnd &&
        GetForegroundWindow() == g_gameHwnd;
    flags.worldTransitionActive = IsWorldTransitionActive();
    return flags;
}

static lc::game::Mc189GameView LegacyGameView(JNIEnv* env, const GameState* state) {
    lc::game::RuntimeFlags flags;
    if (state) flags = LegacyRuntimeFlags(*state);
    return lc::game::Mc189GameView(env, g_mcInstance, g_gameClassLoader, flags);
}

static void UpdateSimpleModuleStatusLegacy(const Config& cfg) {
    if (!cfg.fastPlace) SetModuleStatusLegacy("fastplace", "");
    if (!cfg.sprint) SetModuleStatusLegacy("sprint", "");
    SetModuleStatusLegacy("nohurtcam", cfg.noHurtCam && !g_hurtTimeField
        ? "Waiting for EntityLivingBase.hurtTime mapping" : "");
    SetModuleStatusLegacy("hitselect", cfg.hitSelect && !g_entityHitField
        ? "Missing MovingObjectPosition.entityHit mapping" : "");
}

static void ResetAutoToolLegacyJniCaches(JNIEnv* env) {
    if (env) {
        lc::game::Mc189GameView view = LegacyGameView(env, nullptr);
        g_autoToolModule.reset(g_bridgeContext, view);
    } else {
        g_autoToolModule.clearState(g_bridgeContext);
    }
}

static void LogChestStealerSkippedMenu(const std::string& title) {
    DWORD now = GetTickCount();
    if (now - g_lastChestStealerSkipLogMs < 5000) return;
    g_lastChestStealerSkipLogMs = now;
    Log("ChestStealer skipped non-physical GuiChest title=\"" + title + "\"");
}

static bool ResolveChestStealerMappings(JNIEnv* env, jobject currentScreen) {
    if (!env || !g_mcInstance || !g_mcClass) return false;
    jobject gcl = EnsureGameClassLoader(env);

    if (!g_guiChestClass && gcl) {
        jclass cls = LoadClassWithLoader(env, gcl, "net.minecraft.client.gui.inventory.GuiChest");
        if (env->ExceptionCheck()) { env->ExceptionClear(); cls = nullptr; }
        if (cls) {
            g_guiChestClass = (jclass)env->NewGlobalRef(cls);
            env->DeleteLocalRef(cls);
        }
    }

    if (!g_playerControllerField) {
        g_playerControllerField = lc::FieldID(env, g_mcClass, "playerController", "Lnet/minecraft/client/multiplayer/PlayerControllerMP;");
        if (env->ExceptionCheck() || !g_playerControllerField) {
            env->ExceptionClear();
            g_playerControllerField = lc::FieldID(env, g_mcClass, "field_71442_b", "Lnet/minecraft/client/multiplayer/PlayerControllerMP;");
            if (env->ExceptionCheck()) { env->ExceptionClear(); g_playerControllerField = nullptr; }
        }
    }

    jobject controller = g_playerControllerField ? env->GetObjectField(g_mcInstance, g_playerControllerField) : nullptr;
    if (env->ExceptionCheck()) { env->ExceptionClear(); controller = nullptr; }
    if (controller && !g_windowClickMethod) {
        jclass controllerClass = env->GetObjectClass(controller);
        if (controllerClass) {
            g_windowClickMethod = lc::MethodID(env, controllerClass, "windowClick", "(IIIILnet/minecraft/entity/player/EntityPlayer;)Lnet/minecraft/item/ItemStack;");
            if (env->ExceptionCheck() || !g_windowClickMethod) {
                env->ExceptionClear();
                g_windowClickMethod = lc::MethodID(env, controllerClass, "func_78753_a", "(IIIILnet/minecraft/entity/player/EntityPlayer;)Lnet/minecraft/item/ItemStack;");
                if (env->ExceptionCheck()) { env->ExceptionClear(); g_windowClickMethod = nullptr; }
            }
            env->DeleteLocalRef(controllerClass);
        }
    }
    if (controller) env->DeleteLocalRef(controller);

    if (currentScreen && (!g_guiContainerInventorySlotsField || !g_guiLeftField || !g_guiTopField || !g_guiWidthField || !g_guiHeightField)) {
        jclass screenClass = env->GetObjectClass(currentScreen);
        if (screenClass) {
            g_guiContainerInventorySlotsField = lc::FieldID(env, screenClass, "inventorySlots", "Lnet/minecraft/inventory/Container;");
            if (env->ExceptionCheck() || !g_guiContainerInventorySlotsField) {
                env->ExceptionClear();
                g_guiContainerInventorySlotsField = lc::FieldID(env, screenClass, "field_147002_h", "Lnet/minecraft/inventory/Container;");
                if (env->ExceptionCheck()) { env->ExceptionClear(); g_guiContainerInventorySlotsField = nullptr; }
            }
            if (!g_guiLeftField) {
                g_guiLeftField = env->GetFieldID(screenClass, "guiLeft", "I");
                if (env->ExceptionCheck() || !g_guiLeftField) {
                    env->ExceptionClear();
                    g_guiLeftField = lc::FieldID(env, screenClass, "field_147003_i", "I");
                    if (env->ExceptionCheck()) { env->ExceptionClear(); g_guiLeftField = nullptr; }
                }
            }
            if (!g_guiTopField) {
                g_guiTopField = env->GetFieldID(screenClass, "guiTop", "I");
                if (env->ExceptionCheck() || !g_guiTopField) {
                    env->ExceptionClear();
                    g_guiTopField = lc::FieldID(env, screenClass, "field_147009_r", "I");
                    if (env->ExceptionCheck()) { env->ExceptionClear(); g_guiTopField = nullptr; }
                }
            }
            if (!g_guiWidthField) {
                g_guiWidthField = env->GetFieldID(screenClass, "width", "I");
                if (env->ExceptionCheck() || !g_guiWidthField) {
                    env->ExceptionClear();
                    g_guiWidthField = lc::FieldID(env, screenClass, "field_146294_l", "I");
                    if (env->ExceptionCheck()) { env->ExceptionClear(); g_guiWidthField = nullptr; }
                }
            }
            if (!g_guiHeightField) {
                g_guiHeightField = env->GetFieldID(screenClass, "height", "I");
                if (env->ExceptionCheck() || !g_guiHeightField) {
                    env->ExceptionClear();
                    g_guiHeightField = lc::FieldID(env, screenClass, "field_146295_m", "I");
                    if (env->ExceptionCheck()) { env->ExceptionClear(); g_guiHeightField = nullptr; }
                }
            }
            env->DeleteLocalRef(screenClass);
        }
    }

    if (currentScreen && g_guiContainerInventorySlotsField) {
        jobject container = env->GetObjectField(currentScreen, g_guiContainerInventorySlotsField);
        if (env->ExceptionCheck()) { env->ExceptionClear(); container = nullptr; }
        if (container) {
            jclass containerClass = env->GetObjectClass(container);
            if (containerClass) {
                if (!g_containerWindowIdField) {
                    g_containerWindowIdField = env->GetFieldID(containerClass, "windowId", "I");
                    if (env->ExceptionCheck() || !g_containerWindowIdField) {
                        env->ExceptionClear();
                        g_containerWindowIdField = lc::FieldID(env, containerClass, "field_75152_c", "I");
                        if (env->ExceptionCheck()) { env->ExceptionClear(); g_containerWindowIdField = nullptr; }
                    }
                }
                if (!g_containerInventorySlotsField) {
                    g_containerInventorySlotsField = env->GetFieldID(containerClass, "inventorySlots", "Ljava/util/List;");
                    if (env->ExceptionCheck() || !g_containerInventorySlotsField) {
                        env->ExceptionClear();
                        g_containerInventorySlotsField = lc::FieldID(env, containerClass, "field_75151_b", "Ljava/util/List;");
                        if (env->ExceptionCheck()) { env->ExceptionClear(); g_containerInventorySlotsField = nullptr; }
                    }
                }
                env->DeleteLocalRef(containerClass);
            }

            if (g_containerInventorySlotsField && g_listSizeMethod && g_listGetMethod &&
                (!g_slotGetHasStackMethod || !g_slotSlotNumberField || !g_slotXDisplayPositionField || !g_slotYDisplayPositionField)) {
                jobject slotsList = env->GetObjectField(container, g_containerInventorySlotsField);
                if (env->ExceptionCheck()) { env->ExceptionClear(); slotsList = nullptr; }
                if (slotsList) {
                    int size = env->CallIntMethod(slotsList, g_listSizeMethod);
                    if (env->ExceptionCheck()) { env->ExceptionClear(); size = 0; }
                    if (size > 0) {
                        jobject slot = env->CallObjectMethod(slotsList, g_listGetMethod, 0);
                        if (env->ExceptionCheck()) { env->ExceptionClear(); slot = nullptr; }
                        if (slot) {
                            jclass slotClass = env->GetObjectClass(slot);
                            if (slotClass) {
                                if (!g_slotGetHasStackMethod) {
                                    g_slotGetHasStackMethod = env->GetMethodID(slotClass, "getHasStack", "()Z");
                                    if (env->ExceptionCheck() || !g_slotGetHasStackMethod) {
                                        env->ExceptionClear();
                                        g_slotGetHasStackMethod = lc::MethodID(env, slotClass, "func_75216_d", "()Z");
                                        if (env->ExceptionCheck()) { env->ExceptionClear(); g_slotGetHasStackMethod = nullptr; }
                                    }
                                }
                                if (!g_slotSlotNumberField) {
                                    g_slotSlotNumberField = env->GetFieldID(slotClass, "slotNumber", "I");
                                    if (env->ExceptionCheck() || !g_slotSlotNumberField) {
                                        env->ExceptionClear();
                                        g_slotSlotNumberField = lc::FieldID(env, slotClass, "field_75222_d", "I");
                                        if (env->ExceptionCheck()) { env->ExceptionClear(); g_slotSlotNumberField = nullptr; }
                                    }
                                }
                                if (!g_slotXDisplayPositionField) {
                                    g_slotXDisplayPositionField = env->GetFieldID(slotClass, "xDisplayPosition", "I");
                                    if (env->ExceptionCheck() || !g_slotXDisplayPositionField) {
                                        env->ExceptionClear();
                                        g_slotXDisplayPositionField = lc::FieldID(env, slotClass, "field_75223_e", "I");
                                        if (env->ExceptionCheck()) { env->ExceptionClear(); g_slotXDisplayPositionField = nullptr; }
                                    }
                                }
                                if (!g_slotYDisplayPositionField) {
                                    g_slotYDisplayPositionField = env->GetFieldID(slotClass, "yDisplayPosition", "I");
                                    if (env->ExceptionCheck() || !g_slotYDisplayPositionField) {
                                        env->ExceptionClear();
                                        g_slotYDisplayPositionField = lc::FieldID(env, slotClass, "field_75221_f", "I");
                                        if (env->ExceptionCheck()) { env->ExceptionClear(); g_slotYDisplayPositionField = nullptr; }
                                    }
                                }
                                lc::EnsureMethodID(env, slotClass, &g_slotGetStackMethod,
                                    {"getStack", "func_75211_c"}, "()Lnet/minecraft/item/ItemStack;");
                                env->DeleteLocalRef(slotClass);
                            }
                            env->DeleteLocalRef(slot);
                        }
                    }
                    env->DeleteLocalRef(slotsList);
                }
            }
            if (!g_itemStackHasDisplayNameMethod) {
                jobject gcl = EnsureGameClassLoader(env);
                jclass stackClass = gcl ? LoadClassWithLoader(env, gcl, "net.minecraft.item.ItemStack") : lc::FindClass(env, "net/minecraft/item/ItemStack");
                if (env->ExceptionCheck()) { env->ExceptionClear(); stackClass = nullptr; }
                if (stackClass) {
                    lc::EnsureMethodID(env, stackClass, &g_itemStackHasDisplayNameMethod, {"hasDisplayName", "func_82837_s"}, "()Z");
                    env->DeleteLocalRef(stackClass);
                }
            }
            env->DeleteLocalRef(container);
        }
    }

    return g_guiContainerInventorySlotsField && g_containerWindowIdField &&
        g_containerInventorySlotsField && g_slotGetHasStackMethod &&
        g_slotSlotNumberField && g_slotXDisplayPositionField && g_slotYDisplayPositionField &&
        g_guiLeftField && g_guiTopField && g_guiWidthField && g_guiHeightField &&
        g_listSizeMethod && g_listGetMethod;
}

static bool IsLegacyChestScreen(JNIEnv* env, jobject currentScreen) {
    if (!env || !currentScreen) return false;
    if (g_guiChestClass && env->IsInstanceOf(currentScreen, g_guiChestClass)) return true;
    jclass cls = env->GetObjectClass(currentScreen);
    if (!cls) return false;
    std::string name = GetClassNameFromClass(env, cls);
    env->DeleteLocalRef(cls);
    if (env->ExceptionCheck()) env->ExceptionClear();
    return calamus189::MatchesClass(name.c_str(), "net/minecraft/client/gui/inventory/GuiChest")
        || name.find("GuiChest") != std::string::npos;
}

static bool EnsureLegacyChatTextMethod(JNIEnv* env) {
    if (!env) return false;
    if (g_chatComponentGetTextMethod) return true;
    jobject gcl = EnsureGameClassLoader(env);
    jclass chatCompClass = gcl ? LoadClassWithLoader(env, gcl, "net.minecraft.util.IChatComponent") : nullptr;
    if (env->ExceptionCheck()) { env->ExceptionClear(); chatCompClass = nullptr; }
    if (!chatCompClass) {
        chatCompClass = lc::FindClass(env, "net/minecraft/util/IChatComponent");
        if (env->ExceptionCheck()) { env->ExceptionClear(); chatCompClass = nullptr; }
    }
    if (!chatCompClass) return false;

    g_chatComponentGetTextMethod = env->GetMethodID(chatCompClass, "getUnformattedText", "()Ljava/lang/String;");
    if (env->ExceptionCheck() || !g_chatComponentGetTextMethod) {
        env->ExceptionClear();
        g_chatComponentGetTextMethod = lc::MethodID(env, chatCompClass, "func_150260_c", "()Ljava/lang/String;");
        if (env->ExceptionCheck()) { env->ExceptionClear(); g_chatComponentGetTextMethod = nullptr; }
    }
    env->DeleteLocalRef(chatCompClass);
    return g_chatComponentGetTextMethod != nullptr;
}

static std::string ReadLegacyChatText(JNIEnv* env, jobject chatComponent) {
    if (!env || !chatComponent || !EnsureLegacyChatTextMethod(env)) return "";
    jstring js = (jstring)env->CallObjectMethod(chatComponent, g_chatComponentGetTextMethod);
    if (env->ExceptionCheck()) { env->ExceptionClear(); return ""; }
    std::string text = lc::Utf8FromJString(env, js);
    if (js) env->DeleteLocalRef(js);
    return text;
}

static std::string ReadInventoryDisplayName(JNIEnv* env, jobject inventory) {
    if (!env || !inventory) return "";
    jclass invClass = env->GetObjectClass(inventory);
    if (!invClass) return "";

    jmethodID displayName = lc::MethodID(env, invClass, "getDisplayName", "()Lnet/minecraft/util/IChatComponent;");
    if (env->ExceptionCheck() || !displayName) {
        env->ExceptionClear();
        displayName = lc::MethodID(env, invClass, "func_145748_c_", "()Lnet/minecraft/util/IChatComponent;");
        if (env->ExceptionCheck()) { env->ExceptionClear(); displayName = nullptr; }
    }
    env->DeleteLocalRef(invClass);
    if (!displayName) return "";

    jobject textObj = env->CallObjectMethod(inventory, displayName);
    if (env->ExceptionCheck()) { env->ExceptionClear(); return ""; }
    std::string title = ReadLegacyChatText(env, textObj);
    if (textObj) env->DeleteLocalRef(textObj);
    return title;
}

static std::string GetLegacyChestScreenTitle(JNIEnv* env, jobject currentScreen) {
    if (!env || !currentScreen) return "";
    jclass screenClass = env->GetObjectClass(currentScreen);
    if (!screenClass) return "";

    jclass classClass = env->FindClass("java/lang/Class");
    jclass fieldClass = env->FindClass("java/lang/reflect/Field");
    jmethodID getFields = classClass ? env->GetMethodID(classClass, "getDeclaredFields", "()[Ljava/lang/reflect/Field;") : nullptr;
    jmethodID getType = fieldClass ? env->GetMethodID(fieldClass, "getType", "()Ljava/lang/Class;") : nullptr;
    std::string bestTitle;

    if (getFields && getType) {
        jobjectArray fields = (jobjectArray)env->CallObjectMethod(screenClass, getFields);
        if (env->ExceptionCheck()) { env->ExceptionClear(); fields = nullptr; }
        if (fields) {
            jsize count = env->GetArrayLength(fields);
            for (int i = 0; i < count; ++i) {
                jobject field = env->GetObjectArrayElement(fields, i);
                if (!field) continue;
                jclass fieldType = (jclass)env->CallObjectMethod(field, getType);
                if (env->ExceptionCheck()) { env->ExceptionClear(); fieldType = nullptr; }
                std::string typeName = fieldType ? GetClassNameFromClass(env, fieldType) : "";
                if (fieldType) env->DeleteLocalRef(fieldType);

                if (calamus189::MatchesClass(typeName.c_str(), "net/minecraft/inventory/IInventory")
                        || typeName.find("IInventory") != std::string::npos) {
                    jfieldID fid = env->FromReflectedField(field);
                    if (fid) {
                        jobject inv = env->GetObjectField(currentScreen, fid);
                        if (env->ExceptionCheck()) { env->ExceptionClear(); inv = nullptr; }
                        if (inv) {
                            std::string title = ReadInventoryDisplayName(env, inv);
                            env->DeleteLocalRef(inv);
                            std::string lower = ChestStealerLower(title);
                            if (!title.empty() && lower != "inventory") {
                                bestTitle = title;
                            } else if (bestTitle.empty() && !title.empty()) {
                                bestTitle = title;
                            }
                        }
                    }
                }
                env->DeleteLocalRef(field);
            }
            env->DeleteLocalRef(fields);
        }
    }

    if (fieldClass) env->DeleteLocalRef(fieldClass);
    if (classClass) env->DeleteLocalRef(classClass);
    env->DeleteLocalRef(screenClass);
    if (env->ExceptionCheck()) env->ExceptionClear();
    return bestTitle;
}

static bool IsChestTileEntityLegacy(JNIEnv* env, jobject te) {
    if (!env || !te) return false;
    if (g_tileEntityChestClass && env->IsInstanceOf(te, g_tileEntityChestClass)) return true;
    if (g_tileEntityEnderChestClass && env->IsInstanceOf(te, g_tileEntityEnderChestClass)) return true;
    jclass teClass = env->GetObjectClass(te);
    if (!teClass) return false;
    std::string clsName = GetClassNameFromClass(env, teClass);
    env->DeleteLocalRef(teClass);
    if (env->ExceptionCheck()) env->ExceptionClear();
    return calamus189::MatchesClass(clsName.c_str(), "net/minecraft/tileentity/TileEntityChest")
        || calamus189::MatchesClass(clsName.c_str(), "net/minecraft/tileentity/TileEntityEnderChest")
        || clsName.find("Chest") != std::string::npos;
}

static bool HasPhysicalChestNearPlayer(JNIEnv* env, jobject player) {
    if (!env || !g_mcInstance || !player) return false;
    TryResolveWorldMappings(env);
    TryResolveChestEspMappings(env);

    if (!g_theWorldField || !g_loadedTileEntityListField || !g_tileEntityPosField ||
        !g_blockPosGetX || !g_blockPosGetY || !g_blockPosGetZ ||
        !g_posXField || !g_posYField || !g_posZField ||
        !g_listSizeMethod || !g_listGetMethod) {
        LogChestStealerMappingMissing("physical chest validation mappings");
        return false;
    }

    jobject world = env->GetObjectField(g_mcInstance, g_theWorldField);
    if (env->ExceptionCheck()) { env->ExceptionClear(); world = nullptr; }
    if (!world) return false;
    jobject tileList = env->GetObjectField(world, g_loadedTileEntityListField);
    if (env->ExceptionCheck()) { env->ExceptionClear(); tileList = nullptr; }
    env->DeleteLocalRef(world);
    if (!tileList) return false;

    double px = env->GetDoubleField(player, g_posXField);
    double py = env->GetDoubleField(player, g_posYField);
    double pz = env->GetDoubleField(player, g_posZField);
    if (env->ExceptionCheck()) { env->ExceptionClear(); env->DeleteLocalRef(tileList); return false; }

    int size = env->CallIntMethod(tileList, g_listSizeMethod);
    if (env->ExceptionCheck()) { env->ExceptionClear(); env->DeleteLocalRef(tileList); return false; }

    bool found = false;
    const double maxDistSq = 6.5 * 6.5;
    for (int i = 0; i < size && !found; ++i) {
        jobject te = env->CallObjectMethod(tileList, g_listGetMethod, i);
        if (env->ExceptionCheck()) { env->ExceptionClear(); break; }
        if (!te) continue;

        if (IsChestTileEntityLegacy(env, te)) {
            jobject posObj = env->GetObjectField(te, g_tileEntityPosField);
            if (env->ExceptionCheck()) { env->ExceptionClear(); posObj = nullptr; }
            if (posObj) {
                int bx = env->CallIntMethod(posObj, g_blockPosGetX);
                int by = env->CallIntMethod(posObj, g_blockPosGetY);
                int bz = env->CallIntMethod(posObj, g_blockPosGetZ);
                env->DeleteLocalRef(posObj);
                if (env->ExceptionCheck()) {
                    env->ExceptionClear();
                } else {
                    double dx = ((double)bx + 0.5) - px;
                    double dy = ((double)by + 0.5) - py;
                    double dz = ((double)bz + 0.5) - pz;
                    found = (dx * dx + dy * dy + dz * dz) <= maxDistSq;
                }
            }
        }
        env->DeleteLocalRef(te);
    }

    env->DeleteLocalRef(tileList);
    return found;
}

static std::string BuildChestStealerStateJson(JNIEnv* env, bool enabled, bool titleCheck, bool customItemsCheck, bool physicalCheck) {
    if (!enabled || !env || !g_mcInstance || !g_currentScreenField || !g_thePlayerField) return "null";

    if (env->PushLocalFrame(128) < 0) {
        if (env->ExceptionCheck()) env->ExceptionClear();
        return "null";
    }

    jobject currentScreen = env->GetObjectField(g_mcInstance, g_currentScreenField);
    if (env->ExceptionCheck()) { env->ExceptionClear(); currentScreen = nullptr; }
    if (!currentScreen || !IsLegacyChestScreen(env, currentScreen)) {
        env->PopLocalFrame(nullptr);
        return "null";
    }

    if (!ResolveChestStealerMappings(env, currentScreen)) {
        LogChestStealerMappingMissing("container/slot geometry mappings");
        env->PopLocalFrame(nullptr);
        return "null";
    }

    jobject player = env->GetObjectField(g_mcInstance, g_thePlayerField);
    jobject container = env->GetObjectField(currentScreen, g_guiContainerInventorySlotsField);
    if (env->ExceptionCheck()) { env->ExceptionClear(); player = nullptr; container = nullptr; }
    if (!player || !container) {
        env->PopLocalFrame(nullptr);
        return "null";
    }

    int windowId = env->GetIntField(container, g_containerWindowIdField);
    int guiLeft = env->GetIntField(currentScreen, g_guiLeftField);
    int guiTop = env->GetIntField(currentScreen, g_guiTopField);
    int screenWidth = env->GetIntField(currentScreen, g_guiWidthField);
    int screenHeight = env->GetIntField(currentScreen, g_guiHeightField);
    if (env->ExceptionCheck()) {
        env->ExceptionClear();
        env->PopLocalFrame(nullptr);
        return "null";
    }

    std::string title = GetLegacyChestScreenTitle(env, currentScreen);
    std::string titleLower = ChestStealerLower(title);
    bool titleIsMenu = false;
    if (titleCheck && !titleLower.empty()) {
        if (titleLower.find("shop") != std::string::npos ||
            titleLower.find("selector") != std::string::npos ||
            titleLower.find("upgrade") != std::string::npos ||
            titleLower.find("menu") != std::string::npos ||
            titleLower.find("game") != std::string::npos ||
            titleLower.find("cosmetic") != std::string::npos ||
            titleLower.find("play") != std::string::npos ||
            titleLower.find("lobby") != std::string::npos ||
            titleLower.find("teleport") != std::string::npos ||
            titleLower.find("profile") != std::string::npos ||
            titleLower.find("quest") != std::string::npos ||
            titleLower.find("store") != std::string::npos) {
            titleIsMenu = true;
        }
    }

    jobject slotsList = env->GetObjectField(container, g_containerInventorySlotsField);
    if (env->ExceptionCheck()) { env->ExceptionClear(); slotsList = nullptr; }
    if (!slotsList) {
        env->PopLocalFrame(nullptr);
        return "null";
    }

    int size = env->CallIntMethod(slotsList, g_listSizeMethod);
    if (env->ExceptionCheck()) { env->ExceptionClear(); size = 0; }
    int chestSlotCount = size - 36;
    if (chestSlotCount <= 0 || screenWidth <= 0 || screenHeight <= 0) {
        env->PopLocalFrame(nullptr);
        return "null";
    }
    // A normal chest has at most 54 storage slots. Keep a small allowance for
    // unusual container layouts while bounding JNI work and wire payload size.
    if (chestSlotCount > 90) chestSlotCount = 90;

    std::ostringstream slotsJson;
    int count = 0;
    int customItemCount = 0;
    for (int i = 0; i < chestSlotCount; ++i) {
        jobject slot = env->CallObjectMethod(slotsList, g_listGetMethod, i);
        if (env->ExceptionCheck()) { env->ExceptionClear(); slot = nullptr; }
        if (!slot) continue;

        bool hasStack = env->CallBooleanMethod(slot, g_slotGetHasStackMethod) != JNI_FALSE;
        if (env->ExceptionCheck()) { env->ExceptionClear(); hasStack = false; }
        if (hasStack) {
            if (g_slotGetStackMethod) {
                jobject stack = env->CallObjectMethod(slot, g_slotGetStackMethod);
                if (env->ExceptionCheck()) { env->ExceptionClear(); stack = nullptr; }
                if (stack) {
                    if (g_itemStackHasDisplayNameMethod) {
                        bool isCustom = env->CallBooleanMethod(stack, g_itemStackHasDisplayNameMethod) != JNI_FALSE;
                        if (env->ExceptionCheck()) { env->ExceptionClear(); isCustom = false; }
                        if (isCustom) customItemCount++;
                    }
                    env->DeleteLocalRef(stack);
                }
            }

            int slotNumber = env->GetIntField(slot, g_slotSlotNumberField);
            int slotX = env->GetIntField(slot, g_slotXDisplayPositionField);
            int slotY = env->GetIntField(slot, g_slotYDisplayPositionField);
            if (env->ExceptionCheck()) {
                env->ExceptionClear();
            } else {
                if (count > 0) slotsJson << ",";
                slotsJson << "{\"index\":" << i
                          << ",\"slotNumber\":" << slotNumber
                          << ",\"x\":" << (guiLeft + slotX + 8)
                          << ",\"y\":" << (guiTop + slotY + 8)
                          << "}";
                count++;
            }
        }
        env->DeleteLocalRef(slot);
    }

    bool itemsAreMenu = customItemsCheck && (count > 0) && (((float)customItemCount / (float)count) > 0.5f);
    bool physicalNearby = HasPhysicalChestNearPlayer(env, player);
    bool physicalCheckFailed = physicalCheck && !physicalNearby;

    bool blocked = titleIsMenu || itemsAreMenu || physicalCheckFailed;
    bool physical = !blocked;

    if (blocked) {
        if (title.empty()) title = "unknown";
        LogChestStealerSkippedMenu(title + (titleIsMenu ? " [menu-title]" : (itemsAreMenu ? " [custom-items]" : " [no-chest-nearby]")));
        std::ostringstream skipped;
        skipped << "{\"ready\":false,\"physical\":false,\"windowId\":" << windowId
                << ",\"screenWidth\":" << screenWidth
                << ",\"screenHeight\":" << screenHeight
                << ",\"slots\":[]}";
        env->PopLocalFrame(nullptr);
        return skipped.str();
    }

    std::ostringstream out;
    out << "{\"ready\":" << (count > 0 ? "true" : "false")
        << ",\"physical\":" << (physical ? "true" : "false")
        << ",\"windowId\":" << windowId
        << ",\"screenWidth\":" << screenWidth
        << ",\"screenHeight\":" << screenHeight
        << ",\"slots\":[" << slotsJson.str() << "]}";

    env->PopLocalFrame(nullptr);
    return out.str();
}

// ===== Refill (hotbar healing refill) =====
// Observe-only: reports healing-item slot coordinates while the survival
// inventory is open; the loader performs the shift-clicks with the physical
// mouse so vanilla code emits every window click.

static jclass g_refillGuiInventoryClass18 = nullptr;
static jclass g_refillPotionItemClass18 = nullptr;
static jclass g_refillGoldenAppleItemClass18 = nullptr;
static jmethodID g_refillStackGetItemMethod18 = nullptr;
static jmethodID g_refillStackGetDamageMethod18 = nullptr;
static jmethodID g_refillPotionGetEffectsMethod18 = nullptr;
static jmethodID g_refillEffectGetIdMethod18 = nullptr;
static DWORD g_lastRefillFilterLogMs18 = 0;

static void LogRefillMappingMissing18(const char* detail) {
    DWORD now = GetTickCount();
    if (now - g_lastRefillFilterLogMs18 < 5000) return;
    g_lastRefillFilterLogMs18 = now;
    Log(std::string("Refill/Throwpot mapping unresolved: ") + (detail ? detail : "unknown"));
}

static void ResolveRefillMappings18(JNIEnv* env) {
    jobject gcl = EnsureGameClassLoader(env);
    if (!gcl) return;

    if (!g_refillGuiInventoryClass18) {
        jclass cls = LoadClassWithLoader(env, gcl, "net.minecraft.client.gui.inventory.GuiInventory");
        if (env->ExceptionCheck()) { env->ExceptionClear(); cls = nullptr; }
        if (cls) g_refillGuiInventoryClass18 = (jclass)env->NewGlobalRef(cls);
        else LogRefillMappingMissing18("GuiInventory class");
    }
    if (!g_refillPotionItemClass18) {
        jclass cls = LoadClassWithLoader(env, gcl, "net.minecraft.item.ItemPotion");
        if (env->ExceptionCheck()) { env->ExceptionClear(); cls = nullptr; }
        if (cls) {
            g_refillPotionItemClass18 = (jclass)env->NewGlobalRef(cls);
            // ItemPotion.getEffects(ItemStack) -> List<PotionEffect>
            lc::EnsureMethodID(env, g_refillPotionItemClass18, &g_refillPotionGetEffectsMethod18,
                {"getEffects", "func_77832_l", "func_77834_f", "h", "e"}, "(Lnet/minecraft/item/ItemStack;)Ljava/util/List;");
            if (!g_refillPotionGetEffectsMethod18)
                LogRefillMappingMissing18("ItemPotion.getEffects");
        } else {
            LogRefillMappingMissing18("ItemPotion class");
        }
    }
    if (!g_refillGoldenAppleItemClass18) {
        jclass cls = LoadClassWithLoader(env, gcl, "net.minecraft.item.ItemAppleGold");
        if (env->ExceptionCheck()) { env->ExceptionClear(); cls = nullptr; }
        if (cls) g_refillGoldenAppleItemClass18 = (jclass)env->NewGlobalRef(cls);
    }
    if (!g_refillEffectGetIdMethod18) {
        jclass effectCls = LoadClassWithLoader(env, gcl, "net.minecraft.potion.PotionEffect");
        if (env->ExceptionCheck()) { env->ExceptionClear(); effectCls = nullptr; }
        if (effectCls) {
            // PotionEffect.getPotionID() -> int
            lc::EnsureMethodID(env, effectCls, &g_refillEffectGetIdMethod18, {"getPotionID", "func_76456_a", "func_76456_e", "a"}, "()I");
            if (!g_refillEffectGetIdMethod18)
                LogRefillMappingMissing18("PotionEffect.getPotionID");
            env->DeleteLocalRef(effectCls);
        } else {
            LogRefillMappingMissing18("PotionEffect class");
        }
    }
    if (!g_refillStackGetItemMethod18 || !g_refillStackGetDamageMethod18) {
        jclass stackCls = LoadClassWithLoader(env, gcl, "net.minecraft.item.ItemStack");
        if (env->ExceptionCheck()) { env->ExceptionClear(); stackCls = nullptr; }
        if (stackCls) {
            if (!g_refillStackGetItemMethod18) {
                lc::EnsureMethodID(env, stackCls, &g_refillStackGetItemMethod18, {"getItem", "func_77973_b"}, "()Lnet/minecraft/item/Item;");
                if (!g_refillStackGetItemMethod18)
                    LogRefillMappingMissing18("ItemStack.getItem");
            }
            lc::EnsureMethodID(env, stackCls, &g_refillStackGetDamageMethod18, {"getItemDamage", "func_77960_j"}, "()I");
            env->DeleteLocalRef(stackCls);
        }
    }
}

// Mirrors Vape's Refill filter: only potions whose effects include
// Instant Health or Regeneration count as healing. Other potions (speed,
// strength, ...) are excluded.
static bool IsRefillHealingPotion18(JNIEnv* env, jobject item, jobject stack) {
    if (!g_refillPotionGetEffectsMethod18 || !g_refillEffectGetIdMethod18 || !g_listSizeMethod || !g_listGetMethod) {
        // Fallback: decode the 1.8.9 potion damage value directly
        // (bits 0-3 = base potion index; 1 = Regeneration, 5 = Instant Health).
        if (stack && g_refillStackGetDamageMethod18) {
            int dmg = env->CallIntMethod(stack, g_refillStackGetDamageMethod18);
            if (env->ExceptionCheck()) { env->ExceptionClear(); return false; }
            const int baseIndex = dmg & 15;
            return baseIndex == 1 || baseIndex == 5;
        }
        LogRefillMappingMissing18("potion-effect filter (no damage fallback)");
        return false;
    }

    jobject effects = env->CallObjectMethod(item, g_refillPotionGetEffectsMethod18, stack);
    if (env->ExceptionCheck()) { env->ExceptionClear(); return false; }
    if (!effects) return false;

    bool healing = false;
    int size = env->CallIntMethod(effects, g_listSizeMethod);
    if (env->ExceptionCheck()) {
        env->ExceptionClear();
    } else {
        for (int i = 0; i < size && !healing; ++i) {
            jobject effect = env->CallObjectMethod(effects, g_listGetMethod, i);
            if (env->ExceptionCheck()) { env->ExceptionClear(); continue; }
            if (effect) {
                int id = env->CallIntMethod(effect, g_refillEffectGetIdMethod18);
                if (env->ExceptionCheck()) {
                    env->ExceptionClear();
                } else {
                    healing = (id == 6 /* Instant Health */ || id == 10 /* Regeneration */);
                }
                env->DeleteLocalRef(effect);
            }
        }
    }
    env->DeleteLocalRef(effects);
    return healing;
}

static bool IsRefillHealingItem18(JNIEnv* env, jobject item, jobject stack) {
    if (!item) return false;
    if (g_refillGoldenAppleItemClass18 && env->IsInstanceOf(item, g_refillGoldenAppleItemClass18)) return true;
    if (!g_refillPotionItemClass18 || !env->IsInstanceOf(item, g_refillPotionItemClass18)) return false;
    return IsRefillHealingPotion18(env, item, stack);
}

static std::string BuildRefillStateJson(JNIEnv* env, bool enabled) {
    if (!enabled || !env || !g_mcInstance || !g_currentScreenField) return "null";
    ResolveRefillMappings18(env);

    if (env->PushLocalFrame(128) < 0) {
        if (env->ExceptionCheck()) env->ExceptionClear();
        return "null";
    }

    jobject currentScreen = env->GetObjectField(g_mcInstance, g_currentScreenField);
    if (env->ExceptionCheck()) { env->ExceptionClear(); currentScreen = nullptr; }
    if (!currentScreen ||
        !g_refillGuiInventoryClass18 ||
        !env->IsInstanceOf(currentScreen, g_refillGuiInventoryClass18)) {
        env->PopLocalFrame(nullptr);
        return "null";
    }

    if (!ResolveChestStealerMappings(env, currentScreen)) {
        LogChestStealerMappingMissing("refill container/slot geometry mappings");
        env->PopLocalFrame(nullptr);
        return "null";
    }

    jobject container = env->GetObjectField(currentScreen, g_guiContainerInventorySlotsField);
    if (env->ExceptionCheck()) { env->ExceptionClear(); container = nullptr; }
    if (!container || !g_containerWindowIdField || !g_containerInventorySlotsField ||
        !g_slotGetHasStackMethod || !g_slotGetStackMethod ||
        !g_slotSlotNumberField || !g_slotXDisplayPositionField || !g_slotYDisplayPositionField) {
        env->PopLocalFrame(nullptr);
        return "null";
    }

    int windowId = env->GetIntField(container, g_containerWindowIdField);
    int guiLeft = env->GetIntField(currentScreen, g_guiLeftField);
    int guiTop = env->GetIntField(currentScreen, g_guiTopField);
    int screenWidth = env->GetIntField(currentScreen, g_guiWidthField);
    int screenHeight = env->GetIntField(currentScreen, g_guiHeightField);
    if (env->ExceptionCheck()) {
        env->ExceptionClear();
        env->PopLocalFrame(nullptr);
        return "null";
    }

    jobject slotsList = env->GetObjectField(container, g_containerInventorySlotsField);
    if (env->ExceptionCheck()) { env->ExceptionClear(); slotsList = nullptr; }
    if (!slotsList) {
        env->PopLocalFrame(nullptr);
        return "null";
    }

    int size = env->CallIntMethod(slotsList, g_listSizeMethod);
    if (env->ExceptionCheck()) { env->ExceptionClear(); size = 0; }
    // Survival inventory container: 45 slots (9-35 backpack, 36-44 hotbar).
    if (size < 45 || screenWidth <= 0 || screenHeight <= 0) {
        env->DeleteLocalRef(slotsList);
        env->PopLocalFrame(nullptr);
        return "null";
    }

    bool hotbarHasRoom = false;
    for (int i = 36; i <= 44 && !hotbarHasRoom; ++i) {
        jobject slot = env->CallObjectMethod(slotsList, g_listGetMethod, i);
        if (env->ExceptionCheck()) { env->ExceptionClear(); continue; }
        if (slot) {
            bool hasStack = env->CallBooleanMethod(slot, g_slotGetHasStackMethod) != JNI_FALSE;
            if (env->ExceptionCheck()) { env->ExceptionClear(); hasStack = true; }
            hotbarHasRoom = !hasStack;
            env->DeleteLocalRef(slot);
        }
    }

    std::ostringstream slotsJson;
    int count = 0;
    if (hotbarHasRoom) {
        for (int i = 9; i <= 35; ++i) {
            jobject slot = env->CallObjectMethod(slotsList, g_listGetMethod, i);
            if (env->ExceptionCheck()) { env->ExceptionClear(); slot = nullptr; }
            if (!slot) continue;

            bool hasStack = env->CallBooleanMethod(slot, g_slotGetHasStackMethod) != JNI_FALSE;
            if (env->ExceptionCheck()) { env->ExceptionClear(); hasStack = false; }
            bool isHealing = false;
            if (hasStack && g_refillStackGetItemMethod18) {
                jobject stack = env->CallObjectMethod(slot, g_slotGetStackMethod);
                if (env->ExceptionCheck()) { env->ExceptionClear(); stack = nullptr; }
                if (stack) {
                    jobject item = env->CallObjectMethod(stack, g_refillStackGetItemMethod18);
                    if (env->ExceptionCheck()) { env->ExceptionClear(); item = nullptr; }
                    isHealing = IsRefillHealingItem18(env, item, stack);
                    if (item) env->DeleteLocalRef(item);
                    env->DeleteLocalRef(stack);
                }
            }

            if (isHealing) {
                int slotNumber = env->GetIntField(slot, g_slotSlotNumberField);
                int slotX = env->GetIntField(slot, g_slotXDisplayPositionField);
                int slotY = env->GetIntField(slot, g_slotYDisplayPositionField);
                if (env->ExceptionCheck()) {
                    env->ExceptionClear();
                } else {
                    if (count > 0) slotsJson << ",";
                    slotsJson << "{\"index\":" << i
                              << ",\"slotNumber\":" << slotNumber
                              << ",\"x\":" << (guiLeft + slotX + 8)
                              << ",\"y\":" << (guiTop + slotY + 8)
                              << "}";
                    count++;
                }
            }
            env->DeleteLocalRef(slot);
        }
    }

    env->DeleteLocalRef(slotsList);

    std::ostringstream out;
    out << "{\"ready\":" << (count > 0 ? "true" : "false")
        << ",\"windowId\":" << windowId
        << ",\"screenWidth\":" << screenWidth
        << ",\"screenHeight\":" << screenHeight
        << ",\"slots\":[" << slotsJson.str() << "]}";

    env->PopLocalFrame(nullptr);
    return out.str();
}

static void ResetAutoRodLegacyJniCaches(JNIEnv* env) {
    lc::game::Mc189GameView view = LegacyGameView(env, nullptr);
    g_autoRodModule.reset(g_bridgeContext, view);
}

// Hit Select: hurtTime of the living entity under the crosshair (0 when none).
static jclass g_hitSelectLivingCls18 = nullptr;
static bool g_hitSelectLivingTried18 = false;
static int ReadCrosshairEntityHurtTimeLegacy(JNIEnv* env, jobject mop) {
    if (!env || !mop || !g_entityHitField) return 0;
    if (!g_hitSelectLivingTried18) {
        g_hitSelectLivingTried18 = true;
        jobject gcl = EnsureGameClassLoader(env);
        jclass c = gcl ? LoadClassWithLoader(env, gcl, "net.minecraft.entity.EntityLivingBase") : nullptr;
        if (env->ExceptionCheck()) { env->ExceptionClear(); c = nullptr; }
        if (c) { g_hitSelectLivingCls18 = (jclass)env->NewGlobalRef(c); env->DeleteLocalRef(c); }
    }
    if (!g_hitSelectLivingCls18) return 0;
    jobject hit = env->GetObjectField(mop, g_entityHitField);
    if (env->ExceptionCheck()) { env->ExceptionClear(); return 0; }
    if (!hit) return 0;
    int hurt = 0;
    if (env->IsInstanceOf(hit, g_hitSelectLivingCls18) == JNI_TRUE) {
        EnsureVelocityMappings(env, hit);
        if (g_hurtTimeField) {
            hurt = env->GetIntField(hit, g_hurtTimeField);
            if (env->ExceptionCheck()) { env->ExceptionClear(); hurt = 0; }
        }
    }
    env->DeleteLocalRef(hit);
    return hurt;
}

GameState ReadGameState(JNIEnv* env) {
    GameState s = {};
    static DWORD nextRefreshAt = 0;
    DWORD now = GetTickCount();
    if (now >= nextRefreshAt || !g_mapped) {
        MaybeRefreshMappings(env);
        nextRefreshAt = now + 2000;
    }
    s.mapped = g_mapped;
    if (!g_mapped || !g_mcInstance) return s;

    TryResolveWorldMappings(env);

    bool gtbHelperEnabled = false;
    bool shouldCheckHoldingBlock = false;
    bool chestStealerEnabled = false;
    bool chestStealerTitleCheck = true;
    bool chestStealerCustomItemsCheck = true;
    bool chestStealerPhysicalCheck = true;
    bool refillEnabled = false;
    {
        LockGuard lk(g_configMutex);
        gtbHelperEnabled = g_config.gtbHelper;
        // Click in Chests reuses the Chest Stealer menu/physical checks, so the container
        // state is published for either feature.
        chestStealerEnabled = g_config.chestStealer || g_config.clickInChests;
        chestStealerTitleCheck = g_config.chestStealerTitleCheck;
        chestStealerCustomItemsCheck = g_config.chestStealerCustomItemsCheck;
        chestStealerPhysicalCheck = g_config.chestStealerPhysicalCheck;
        refillEnabled = g_config.refill;
        shouldCheckHoldingBlock =
            (g_config.rightClick && g_config.rightBlockOnly) ||
            (g_config.speedBridge && g_config.speedBridgeBlockOnly);
    }
    TryResolveRenderMappings(env, gtbHelperEnabled);
    TryResolveHoldingBlockMappings(env);

    if (g_currentScreenField) {
        jobject scr = env->GetObjectField(g_mcInstance, g_currentScreenField);
        if (env->ExceptionCheck()) { env->ExceptionClear(); scr = nullptr; }
        s.guiOpen = (scr != nullptr);
        if (scr) {
            jclass c = env->GetObjectClass(scr);
            if (env->ExceptionCheck()) { env->ExceptionClear(); c = nullptr; }
            jclass classClass = env->FindClass("java/lang/Class");
            if (c && classClass) {
                jmethodID m = env->GetMethodID(classClass, "getSimpleName", "()Ljava/lang/String;");
                if (m) {
                    jstring jn = (jstring)env->CallObjectMethod(c, m);
                    if (env->ExceptionCheck()) { env->ExceptionClear(); jn = nullptr; }
                    if (jn) {
                        const char* cn = env->GetStringUTFChars(jn, nullptr);
                        if (cn) {
                            s.screenName = cn;
                            env->ReleaseStringUTFChars(jn, cn);
                        } else if (env->ExceptionCheck()) {
                            env->ExceptionClear();
                        }
                        env->DeleteLocalRef(jn);
                    }
                }
                env->DeleteLocalRef(classClass);
            }
            if (c) env->DeleteLocalRef(c);
            env->DeleteLocalRef(scr);
        } else {
            s.screenName = "none";
        }
    }
    
    jobject world = g_theWorldField ? env->GetObjectField(g_mcInstance, g_theWorldField) : nullptr;
    if (env->ExceptionCheck()) { env->ExceptionClear(); world = nullptr; }
    const bool worldPresent = world != nullptr;
    if (world) env->DeleteLocalRef(world);

    jobject player = env->GetObjectField(g_mcInstance, g_thePlayerField);
    if (env->ExceptionCheck()) { env->ExceptionClear(); player = nullptr; }
    UpdateOverlayPingLegacy(env, player);
    if (player) {
            s.inWorld = worldPresent;
            if (g_getHealthMethod) { s.health = env->CallFloatMethod(player, g_getHealthMethod); if (env->ExceptionCheck()) env->ExceptionClear(); }
            if (g_posXField) s.posX = env->GetDoubleField(player, g_posXField);
            if (g_posYField) s.posY = env->GetDoubleField(player, g_posYField);
            if (g_posZField) s.posZ = env->GetDoubleField(player, g_posZField);
            if (g_rotationPitchField) s.pitch = env->GetFloatField(player, g_rotationPitchField);
            if (g_rotationYawField) s.rotationYaw = env->GetFloatField(player, g_rotationYawField);
            // A field id that stopped resolving (a remap, an unloaded class) throws
            // here. Left pending it would silently turn every later call in this
            // function into a no-op, so the session would keep publishing a state
            // that never changes and never says why.
            if (env->ExceptionCheck()) { env->ExceptionClear(); }

            // Check current item
            s.holdingBlock = false;
            if (shouldCheckHoldingBlock && g_inventoryField) {
                jobject inventory = env->GetObjectField(player, g_inventoryField);
                if (inventory) {
                    if (!g_getCurrentItemMethod) {
                        jclass invClass = env->GetObjectClass(inventory);
                        if (invClass) {
                            g_getCurrentItemMethod = lc::MethodID(env, invClass, "getCurrentItem", "()Lnet/minecraft/item/ItemStack;");
                            if (!g_getCurrentItemMethod) {
                                env->ExceptionClear();
                                g_getCurrentItemMethod = lc::MethodID(env, invClass, "func_70448_g", "()Lnet/minecraft/item/ItemStack;");
                            }
                            if (!g_getCurrentItemMethod) {
                                env->ExceptionClear();
                            }
                            env->DeleteLocalRef(invClass);
                        } else if (env->ExceptionCheck()) {
                            env->ExceptionClear();
                        }
                    }

                    if (g_getCurrentItemMethod) {
                        jobject itemStack = env->CallObjectMethod(inventory, g_getCurrentItemMethod);
                        if (env->ExceptionCheck()) { env->ExceptionClear(); itemStack = nullptr; }
                        if (itemStack) {
                            jclass stackClass = env->GetObjectClass(itemStack);
                            if (env->ExceptionCheck()) { env->ExceptionClear(); stackClass = nullptr; }
                            jmethodID getItem = stackClass
                                ? lc::MethodID(env, stackClass, "getItem", "()Lnet/minecraft/item/Item;")
                                : nullptr;
                            if (!getItem) { env->ExceptionClear(); getItem = stackClass ? lc::MethodID(env, stackClass, "func_77973_b", "()Lnet/minecraft/item/Item;") : nullptr; }
                            if (!getItem) env->ExceptionClear();
                            if (stackClass) env->DeleteLocalRef(stackClass);
                            
                            if (getItem) {
                                jobject item = env->CallObjectMethod(itemStack, getItem);
                                if (item) {
                                    bool isBlock = false;

                                    // 1. Instance Check (Fastest)
                                    if (g_itemBlockClass && env->IsInstanceOf(item, g_itemBlockClass)) {
                                        isBlock = true;
                                    }

                                    // 2. Name Check (Fallback & Special Items)
                                    if (!isBlock) {
                                        jclass ic = env->GetObjectClass(item);
                                        std::string inm = GetClassNameFromClass(env, ic);
                                        
                                        if (calamus189::MatchesClass(inm.c_str(), "net/minecraft/item/ItemBlock") ||
                                            calamus189::MatchesClass(inm.c_str(), "net/minecraft/item/ItemReed") ||
                                            calamus189::MatchesClass(inm.c_str(), "net/minecraft/item/ItemRedstone") ||
                                            calamus189::MatchesClass(inm.c_str(), "net/minecraft/item/ItemSkull") ||
                                            inm.find("ItemBlock") != std::string::npos || 
                                            inm.find("Block") != std::string::npos ||
                                            inm.find("ItemReed") != std::string::npos || // Sugar Cane
                                            inm.find("ItemRedstone") != std::string::npos || // Redstone Dust
                                            inm.find("ItemSkull") != std::string::npos) { // Heads
                                            isBlock = true; 
                                        }
                                        env->DeleteLocalRef(ic);
                                    }

                                    s.holdingBlock = isBlock;
                                    env->DeleteLocalRef(item);
                                }
                            }
                            env->DeleteLocalRef(itemStack);
                        }
                    }
                    env->DeleteLocalRef(inventory);
                }
            }
            
            env->DeleteLocalRef(player);
    }

    // Check objectMouseOver
    s.lookingAtBlock = false;
    s.lookingAtEntity = false;
    s.lookingAtEntityLatched = false;
    s.breakingBlock = false;

    if (g_mcClass) {
        lc::EnsureFieldID(env, g_mcClass, &g_playerControllerField,
            {"playerController", "field_71442_b", "b"}, "Lnet/minecraft/client/multiplayer/PlayerControllerMP;");
        if (g_playerControllerField) {
            jobject controller = env->GetObjectField(g_mcInstance, g_playerControllerField);
            if (controller && !env->ExceptionCheck()) {
                jclass ctrlCls = env->GetObjectClass(controller);
                if (ctrlCls) {
                    static jfieldID s_isHittingBlockFld = nullptr;
                    static jfieldID s_curBlockDamageFld = nullptr;
                    lc::EnsureFieldID(env, ctrlCls, &s_isHittingBlockFld, {"isHittingBlock", "field_78778_j", "i"}, "Z");
                    lc::EnsureFieldID(env, ctrlCls, &s_curBlockDamageFld, {"curBlockDamageMP", "field_78770_f", "e"}, "F");
                    if (s_isHittingBlockFld) {
                        s.breakingBlock = (env->GetBooleanField(controller, s_isHittingBlockFld) == JNI_TRUE);
                        if (env->ExceptionCheck()) { env->ExceptionClear(); s.breakingBlock = false; }
                    }
                    if (!s.breakingBlock && s_curBlockDamageFld) {
                        float dmg = env->GetFloatField(controller, s_curBlockDamageFld);
                        if (env->ExceptionCheck()) { env->ExceptionClear(); dmg = 0.0f; }
                        if (dmg > 0.0f) s.breakingBlock = true;
                    }
                    env->DeleteLocalRef(ctrlCls);
                }
                env->DeleteLocalRef(controller);
            } else if (env->ExceptionCheck()) {
                env->ExceptionClear();
            }
        }
    }

    s.attackCooldown = 1.0f;
    s.attackCooldownPerTick = 0.08f;
    s.stateMs = (unsigned long long)GetTickCount64();
    s.chestStealerStateJson = BuildChestStealerStateJson(env, chestStealerEnabled, chestStealerTitleCheck, chestStealerCustomItemsCheck, chestStealerPhysicalCheck);
    s.refillStateJson = BuildRefillStateJson(env, refillEnabled);
    { LockGuard lk(g_killAuraUnavailableMutex);
        s.killAuraUnavailableReason = g_killAuraUnavailableReason;
        s.killAuraHasTarget = g_killAuraHasTarget;
        s.killAuraBlocking = g_killAuraBlocking;
        s.blockInActive = g_blockInModule.active();
        s.mouseSensitivity = g_killAuraMouseSens;
    }
    s.actionBar.clear();
    if (g_objectMouseOverField && g_typeOfHitField && g_enumNameMethod) {
        jobject mop = env->GetObjectField(g_mcInstance, g_objectMouseOverField);
        if (mop) {
            jobject typeOfHit = env->GetObjectField(mop, g_typeOfHitField);
            if (typeOfHit) {
                jstring nameStr = (jstring)env->CallObjectMethod(typeOfHit, g_enumNameMethod);
                if (nameStr && !env->ExceptionCheck()) {
                    const char* nameChars = env->GetStringUTFChars(nameStr, nullptr);
                    if (nameChars) {
                        if (strcmp(nameChars, "BLOCK") == 0) {
                            s.lookingAtBlock = true;
                        } else if (strcmp(nameChars, "ENTITY") == 0) {
                            s.lookingAtEntity = true;
                            s.lookingAtEntityLatched = true;
                            g_lastEntitySeenMs = s.stateMs;
                            s.lookingAtEntityHurtTime = ReadCrosshairEntityHurtTimeLegacy(env, mop);
                        }
                        env->ReleaseStringUTFChars(nameStr, nameChars);
                    }
                    env->DeleteLocalRef(nameStr);
                }
                if (env->ExceptionCheck()) env->ExceptionClear();
                env->DeleteLocalRef(typeOfHit);
            }
            env->DeleteLocalRef(mop);
        }
    }

    if (!s.lookingAtEntity) {
        unsigned long long nowMs = s.stateMs;
        unsigned long long delta = nowMs - g_lastEntitySeenMs;
        if (delta <= 120ULL) {
            s.lookingAtEntityLatched = true;
        }
    }

    // Read action-bar overlay text (used by GTB helper on C# side).
    if (gtbHelperEnabled && g_ingameGuiField && !g_actionBarFields.empty()) {
        int bestActionBarScore = -1;
        auto tryUseActionBarCandidate = [&](const std::string& cand) {
            if (cand.empty()) return;
            int score = (int)cand.size();
            if (cand.find('_') != std::string::npos) score += 1000;
            std::string lower = cand;
            for (size_t i = 0; i < lower.size(); i++) {
                lower[i] = (char)std::tolower((unsigned char)lower[i]);
            }
            if (lower.find("theme") != std::string::npos) score += 200;
            if (lower.find("guess") != std::string::npos) score += 120;
            if (lower.find("word") != std::string::npos) score += 120;
            if (lower.find("_ _") != std::string::npos || lower.find("__") != std::string::npos) score += 180;
            if (lower.find("record") != std::string::npos) score -= 60;
            if (score > bestActionBarScore) {
                s.actionBar = cand;
                bestActionBarScore = score;
            }
        };

        static std::string s_lastActionBarLog;
        static DWORD s_lastActionBarLogAt = 0;

        jobject ingameGui = env->GetObjectField(g_mcInstance, g_ingameGuiField);
        if (ingameGui && !env->ExceptionCheck()) {
            for (size_t i = 0; i < g_actionBarFields.size(); i++) {
                const ActionBarFieldRef& ref = g_actionBarFields[i];
                if (!ref.field) continue;

                if (ref.kind == ActionBarFieldChatComponent) {
                    if (!g_chatComponentGetTextMethod) continue;
                    jobject chatComp = env->GetObjectField(ingameGui, ref.field);
                    if (!env->ExceptionCheck() && chatComp) {
                        jstring jtxt = (jstring)env->CallObjectMethod(chatComp, g_chatComponentGetTextMethod);
                        if (!env->ExceptionCheck() && jtxt) {
                            const char* c = env->GetStringUTFChars(jtxt, nullptr);
                            if (c) {
                                std::string cand = c;
                                env->ReleaseStringUTFChars(jtxt, c);
                                tryUseActionBarCandidate(cand);
                            }
                            env->DeleteLocalRef(jtxt);
                        } else if (env->ExceptionCheck()) {
                            env->ExceptionClear();
                        }
                        env->DeleteLocalRef(chatComp);
                    } else if (env->ExceptionCheck()) {
                        env->ExceptionClear();
                    }
                } else {
                    jstring jtxt = (jstring)env->GetObjectField(ingameGui, ref.field);
                    if (!env->ExceptionCheck() && jtxt) {
                        const char* c = env->GetStringUTFChars(jtxt, nullptr);
                        if (c) {
                            std::string cand = c;
                            env->ReleaseStringUTFChars(jtxt, c);
                            tryUseActionBarCandidate(cand);
                        }
                        env->DeleteLocalRef(jtxt);
                    } else if (env->ExceptionCheck()) {
                        env->ExceptionClear();
                    }
                }
            }
        } else if (env->ExceptionCheck()) {
            env->ExceptionClear();
        }
        if (ingameGui) env->DeleteLocalRef(ingameGui);

        DWORD nowMs = GetTickCount();
        if ((nowMs - s_lastActionBarLogAt) > 2000) {
            s_lastActionBarLogAt = nowMs;
            if (s.actionBar != s_lastActionBarLog) {
                Log(std::string("ActionBar sample: '") + s.actionBar + "'");
                s_lastActionBarLog = s.actionBar;
            }
        }
    }

    if (env->ExceptionCheck()) env->ExceptionClear();
    return s;
}

// ===================== DETACH =====================
static bool CleanupImGuiAndHooks() {
    // Stop new render-hook entries before deleting the context/backend. Any
    // callback that already entered holds a lease and is drained below.
    InterlockedExchange(&g_legacyRenderCleanupRequested, 1);
#ifdef _WIN32
    if (g_legacyIatSwapSlot && g_legacyIatSwapOriginal) {
        DWORD oldProt = 0;
        if (!VirtualProtect(g_legacyIatSwapSlot, sizeof(void*), PAGE_EXECUTE_READWRITE, &oldProt)) {
            Log("ERROR: could not make legacy SwapBuffers IAT writable; retaining bridge loaded.");
            InterlockedExchange(&g_legacyRenderCleanupRequested, 0);
            return false;
        }
        *(void**)g_legacyIatSwapSlot = g_legacyIatSwapOriginal;
        FlushInstructionCache(GetCurrentProcess(), g_legacyIatSwapSlot, sizeof(void*));
        VirtualProtect(g_legacyIatSwapSlot, sizeof(void*), oldProt, &oldProt);
        g_legacyIatSwapSlot = nullptr;
        g_legacyIatSwapOriginal = nullptr;
    }
    if (g_minhookInitialized) MH_DisableHook(MH_ALL_HOOKS);
#else
    ShutdownLinuxFrameHooks();
    if (g_minhookInitialized) MH_DisableHook(MH_ALL_HOOKS);
#endif
    WaitForLegacyRenderCallbacks();
    RenderBackend_Shutdown();

    if (g_wndProcHookedHwnd && g_origWndProc) {
        SetWindowLongPtrA(g_wndProcHookedHwnd, GWLP_WNDPROC, (LONG_PTR)g_origWndProc);
        g_wndProcHookedHwnd = nullptr;
        g_origWndProc = nullptr;
    }

    if (g_imguiPhase1Done) {
        ImGui_ImplWin32_Shutdown();
        g_imguiPhase1Done = false;
    }
    if (g_imguiGlBackendReady || g_imguiInitialized) {
        ImGui_ImplOpenGL3_SetSkipGLDeletes(true);
        ImGui_ImplOpenGL3_Shutdown();
        ImGui_ImplOpenGL3_SetSkipGLDeletes(false);
    }
    if (ImGui::GetCurrentContext()) {
        ImGui::DestroyContext();
    }

    g_imguiInitialized = false;
    g_imguiGlBackendReady = false;
    g_imguiPendingBackendReset = false;
    g_imguiPendingGlrc = nullptr;
    g_imguiGlrc = nullptr;
    g_imguiHwnd = nullptr;
    g_gameHwnd = nullptr;

    if (g_minhookInitialized) {
        MH_DisableHook(MH_ALL_HOOKS);
        MH_Uninitialize();
        g_minhookInitialized = false;
    }
    return true;
}

static void ResetImGuiBackendsForReinit(const char* reason) {
    if (reason && *reason) {
        Log(std::string("ImGui legacy: resetting backends for reinit (") + reason + ").");
    }

    if (g_wndProcHookedHwnd && g_origWndProc) {
        SetWindowLongPtrA(g_wndProcHookedHwnd, GWLP_WNDPROC, (LONG_PTR)g_origWndProc);
        g_wndProcHookedHwnd = nullptr;
        g_origWndProc = nullptr;
    }

    if (g_imguiPhase1Done) {
        ImGui_ImplWin32_Shutdown();
    }
    if (g_imguiGlBackendReady || g_imguiInitialized) {
        ImGui_ImplOpenGL3_SetSkipGLDeletes(true);
        ImGui_ImplOpenGL3_Shutdown();
        ImGui_ImplOpenGL3_SetSkipGLDeletes(false);
    }
    if (ImGui::GetCurrentContext()) {
        ImGui::DestroyContext();
    }

    g_imguiPhase1Done = false;
    g_imguiInitialized = false;
    g_imguiGlBackendReady = false;
    g_imguiPendingBackendReset = false;
    g_imguiPendingGlrc = nullptr;
    g_imguiGlrc = nullptr;
    g_imguiHwnd = nullptr;
    g_imguiWarmupFrames = 0;
}

static bool WaitForOwnedThreadExit(HANDLE& handle, const char* name, DWORD timeoutMs) {
    if (!handle) return true;
    const DWORD result = WaitForSingleObject(handle, timeoutMs);
    if (result != WAIT_OBJECT_0) {
        Log(std::string("Detach: timed out waiting for ") + (name ? name : "worker") +
            "; keeping bridge loaded for safety.");
        return false;
    }
    CloseHandle(handle);
    handle = nullptr;
    return true;
}

static bool WaitForLegacyMainThreadExit(DWORD timeoutMs) {
    if (!g_legacyMainThreadHandle) return true;
    const DWORD result = WaitForSingleObject(g_legacyMainThreadHandle, timeoutMs);
    if (result != WAIT_OBJECT_0) {
        Log("Detach: legacy main thread did not stop; keeping bridge loaded for safety.");
        return false;
    }
    CloseHandle(g_legacyMainThreadHandle);
    g_legacyMainThreadHandle = nullptr;
    return true;
}

extern "C" __declspec(dllexport) void Detach() {
    if (InterlockedExchange(&g_legacyDetachRequested, 1) != 0) {
        Log("Detach requested more than once; cleanup already in progress.");
        return;
    }
    Log("Detach requested");
    ResetFightStatusState18();
    InterlockedExchange(&g_running, 0);

    SOCKET clientSocket = lc::AtomicSocketTake(&g_clientSocket);
    if (clientSocket != INVALID_SOCKET) {
        shutdown(clientSocket, SD_BOTH);
        closesocket(clientSocket);
    }
    SOCKET serverSocket = lc::AtomicSocketTake(&g_serverSocket);
    if (serverSocket != INVALID_SOCKET) {
        shutdown(serverSocket, SD_BOTH);
        closesocket(serverSocket);
    }
    
    // Stop the server/render owner before touching ImGui or MinHook.  The
    // previous path cleaned those resources immediately and unloaded 100 ms
    // later, which could race ServerLoop or a SwapBuffers callback.
    CreateThread(nullptr, 0, [](LPVOID) -> DWORD {
        if (!WaitForOwnedThreadExit(g_legacyScanThreadHandle, "overlay scan thread", 5000) ||
            !WaitForOwnedThreadExit(g_legacyFastPollThreadHandle, "fast poll thread", 5000) ||
            // A setSession already in flight can sit in the helper's 4 s
            // runOnGameThread await plus a follow-up read, so give this thread more
            // than one 5 s budget before giving up on a clean teardown.
            !WaitForLegacyMainThreadExit(15000)) {
            // Permit a later Detach call to retry after a transient server/JNI
    // stall rather than permanently latching a failed teardown.
            InterlockedExchange(&g_legacyDetachRequested, 0);
            return 0;
        }
        LockGuard cleanupGuard(g_legacyDetachCleanupMutex);
        // One-shot teardown thread: attach through JniEnv so the env it caches is the
        // one JniEnv::DetachThisThread() clears on the way out.
        JNIEnv* env = JniEnv::Get(g_jvm);
        // Drain Premotion callbacks first: a bounded timeout keeps the module
        // loaded instead of freeing the DLL under a stuck hook.
        if (!ka_premotion::Shutdown(env)) {
            Log("Detach aborted: Premotion callbacks did not drain within bound; keeping bridge loaded for safety.");
            JniEnv::DetachThisThread(g_jvm);
            InterlockedExchange(&g_legacyDetachRequested, 0);
            return 0;
        }
        if (!anti_debuff_jvmti::Shutdown(env)) {
            JniEnv::DetachThisThread(g_jvm);
            InterlockedExchange(&g_legacyDetachRequested, 0);
            return 0;
        }
        freecam_jvmti::Reset(env, g_bridgeContext);
        if (!freecam_jvmti::Shutdown(env)) {
            JniEnv::DetachThisThread(g_jvm);
            InterlockedExchange(&g_legacyDetachRequested, 0);
            return 0;
        }
        if (!lc::render_frame::Shutdown(env)) {
            JniEnv::DetachThisThread(g_jvm);
            InterlockedExchange(&g_legacyDetachRequested, 0);
            return 0;
        }
        lc::ShutdownNickHiderJvmti(env);
        ShutdownReach(env);
        ResetLegacyNametagSuppressionState(env, "detach");
        JniEnv::DetachThisThread(g_jvm);
        if (!CleanupImGuiAndHooks()) {
            InterlockedExchange(&g_legacyDetachRequested, 0);
            return 0;
        }
        FreeLibraryAndExitThread(GetModuleHandleA("bridge.dll"), 0);
        return 0;
    }, nullptr, 0, nullptr);
}

// ===================== IMGUI RENDERING =====================
std::string StripMinecraftFormatting(const std::string& in) {
    std::string out;
    out.reserve(in.size());
    for (size_t i = 0; i < in.size(); i++) {
        unsigned char c = (unsigned char)in[i];
        // UTF-8 section sign sequence (§) -> C2 A7, followed by format code char.
        if (c == 0xC2 && i + 2 < in.size() && (unsigned char)in[i + 1] == 0xA7) {
            i += 2;
            continue;
        }
        // Raw section sign byte (§) followed by format code char.
        if (c == 0xA7) {
            if (i + 1 < in.size()) i++;
            continue;
        }
        if (c >= 32 && c <= 126) out.push_back((char)c);
    }
    if (out.size() > 96) out.resize(96);
    return out;
}

static bool LooksLikeFakePlayerLine(const std::string& rawName) {
    std::string name = lc::NormalizeNameSpaces(StripMinecraftFormatting(rawName));
    if (name.empty()) return true;

    bool anyAlnum = false;
    bool anyNonDecor = false;
    int alnumCount = 0;
    for (char ch : name) {
        unsigned char c = (unsigned char)ch;
        if (std::isalnum(c)) {
            anyAlnum = true;
            anyNonDecor = true;
            alnumCount++;
            continue;
        }
        if (ch == '_' || ch == ' ') {
            anyNonDecor = true;
            continue;
        }
        if (ch == '-' || ch == '=' || ch == '[' || ch == ']' || ch == '(' || ch == ')' || ch == '<' || ch == '>' || ch == '|' || ch == '*' || ch == '~' || ch == ':') {
            continue;
        }
        anyNonDecor = true;
    }

    if (!anyNonDecor) return true;
    if (!anyAlnum && name != "_") return true;
    if (alnumCount < 2 && !lc::IsLikelyProfileName(name)) return true;
    return false;
}

static void EnsureGameProfileCaches(JNIEnv* env, jobject anyPlayerObj) {
    if (!env) return;

    // Authlib lives on Lunar's game classloader; plain FindClass from a native
    // thread often misses it. Prefer the cached game loader, then fall back.
    if (!g_gameProfileClass) {
        jclass c = nullptr;
        jobject gcl = EnsureGameClassLoader(env);
        if (gcl) c = LoadClassWithLoader(env, gcl, "com.mojang.authlib.GameProfile");
        if (!c) {
            c = env->FindClass("com/mojang/authlib/GameProfile");
            if (env->ExceptionCheck()) { env->ExceptionClear(); c = nullptr; }
        }
        if (c) {
            g_gameProfileClass = (jclass)env->NewGlobalRef(c);
            env->DeleteLocalRef(c);
            Log("NickHider: GameProfile class resolved.");
        }
    }

    if (g_gameProfileClass && !g_gameProfileGetNameMethod) {
        g_gameProfileGetNameMethod = env->GetMethodID(g_gameProfileClass, "getName", "()Ljava/lang/String;");
        if (env->ExceptionCheck()) { env->ExceptionClear(); g_gameProfileGetNameMethod = nullptr; }
    }

    if (!g_getGameProfileMethod && anyPlayerObj) {
        jclass pCls = env->GetObjectClass(anyPlayerObj);
        if (pCls && !env->ExceptionCheck()) {
            // Named MCP / SRG lookups first.
            const char* methodNames[] = { "getGameProfile", "func_146103_bH", nullptr };
            for (int i = 0; methodNames[i] && !g_getGameProfileMethod; ++i) {
                if (g_gameProfileClass) {
                    g_getGameProfileMethod = env->GetMethodID(pCls, methodNames[i],
                        "()Lcom/mojang/authlib/GameProfile;");
                    if (env->ExceptionCheck()) { env->ExceptionClear(); g_getGameProfileMethod = nullptr; }
                }
            }

            // Reflection fallback: find a no-arg instance method returning GameProfile
            // (or any type whose simple/FQ name ends with GameProfile).
            if (!g_getGameProfileMethod) {
                jclass cClass = env->FindClass("java/lang/Class");
                jclass cMethod = env->FindClass("java/lang/reflect/Method");
                jclass cMod = env->FindClass("java/lang/reflect/Modifier");
                if (cClass && cMethod && cMod && !env->ExceptionCheck()) {
                    jmethodID mGetMethods = env->GetMethodID(cClass, "getMethods", "()[Ljava/lang/reflect/Method;");
                    jmethodID mGetName = env->GetMethodID(cMethod, "getName", "()Ljava/lang/String;");
                    jmethodID mGetReturnType = env->GetMethodID(cMethod, "getReturnType", "()Ljava/lang/Class;");
                    jmethodID mGetParamTypes = env->GetMethodID(cMethod, "getParameterTypes", "()[Ljava/lang/Class;");
                    jmethodID mGetMods = env->GetMethodID(cMethod, "getModifiers", "()I");
                    jmethodID mIsStatic = env->GetStaticMethodID(cMod, "isStatic", "(I)Z");
                    if (mGetMethods && mGetName && mGetReturnType && mGetParamTypes && mGetMods && mIsStatic) {
                        jobjectArray methods = (jobjectArray)env->CallObjectMethod(pCls, mGetMethods);
                        if (env->ExceptionCheck()) { env->ExceptionClear(); methods = nullptr; }
                        const jsize count = methods ? env->GetArrayLength(methods) : 0;
                        for (jsize i = 0; i < count && !g_getGameProfileMethod; ++i) {
                            jobject method = env->GetObjectArrayElement(methods, i);
                            if (!method) continue;
                            const jint mods = env->CallIntMethod(method, mGetMods);
                            if (env->ExceptionCheck()) { env->ExceptionClear(); env->DeleteLocalRef(method); continue; }
                            if (env->CallStaticBooleanMethod(cMod, mIsStatic, mods)) {
                                env->DeleteLocalRef(method);
                                continue;
                            }
                            jobjectArray params = (jobjectArray)env->CallObjectMethod(method, mGetParamTypes);
                            if (env->ExceptionCheck()) { env->ExceptionClear(); params = nullptr; }
                            const jsize paramCount = params ? env->GetArrayLength(params) : -1;
                            if (params) env->DeleteLocalRef(params);
                            if (paramCount != 0) { env->DeleteLocalRef(method); continue; }

                            jclass ret = (jclass)env->CallObjectMethod(method, mGetReturnType);
                            if (env->ExceptionCheck()) { env->ExceptionClear(); ret = nullptr; }
                            const std::string retName = ret ? GetClassNameFromClass(env, ret) : "";
                            if (ret && (retName == "com.mojang.authlib.GameProfile" ||
                                        (retName.size() >= 11 &&
                                         retName.compare(retName.size() - 11, 11, "GameProfile") == 0))) {
                                if (!g_gameProfileClass) {
                                    g_gameProfileClass = (jclass)env->NewGlobalRef(ret);
                                    Log("NickHider: GameProfile class resolved via getGameProfile return type.");
                                }
                                if (!g_gameProfileGetNameMethod && g_gameProfileClass) {
                                    g_gameProfileGetNameMethod = env->GetMethodID(g_gameProfileClass, "getName",
                                        "()Ljava/lang/String;");
                                    if (env->ExceptionCheck()) {
                                        env->ExceptionClear();
                                        g_gameProfileGetNameMethod = nullptr;
                                    }
                                }
                                jstring jn = (jstring)env->CallObjectMethod(method, mGetName);
                                if (env->ExceptionCheck()) { env->ExceptionClear(); jn = nullptr; }
                                std::string methodName;
                                if (jn) {
                                    const char* chars = env->GetStringUTFChars(jn, nullptr);
                                    if (chars) {
                                        methodName = chars;
                                        env->ReleaseStringUTFChars(jn, chars);
                                    }
                                    env->DeleteLocalRef(jn);
                                }
                                if (!methodName.empty()) {
                                    // Rebuild a usable jmethodID from the concrete return descriptor.
                                    std::string sig = "()L";
                                    for (size_t n = 0; n < retName.size(); ++n)
                                        sig.push_back(retName[n] == '.' ? '/' : retName[n]);
                                    sig.push_back(';');
                                    g_getGameProfileMethod = env->GetMethodID(pCls, methodName.c_str(), sig.c_str());
                                    if (env->ExceptionCheck()) {
                                        env->ExceptionClear();
                                        g_getGameProfileMethod = nullptr;
                                    }
                                    if (g_getGameProfileMethod)
                                        Log("NickHider: getGameProfile resolved as " + methodName);
                                }
                            }
                            if (ret) env->DeleteLocalRef(ret);
                            env->DeleteLocalRef(method);
                        }
                        if (methods) env->DeleteLocalRef(methods);
                    }
                }
                if (cClass) env->DeleteLocalRef(cClass);
                if (cMethod) env->DeleteLocalRef(cMethod);
                if (cMod) env->DeleteLocalRef(cMod);
                if (env->ExceptionCheck()) env->ExceptionClear();
            }
            env->DeleteLocalRef(pCls);
        } else if (env->ExceptionCheck()) {
            env->ExceptionClear();
        }
    }

    lc::EnsureFieldID(env, g_gameProfileClass, &g_gameProfileNameField, {"name", "field_148861_a"}, "Ljava/lang/String;");
}

static std::string GetStablePlayerName(JNIEnv* env, jobject playerObj) {
    if (!env || !playerObj) return "";

    std::string name;
    jmethodID getNameMethod = g_getNameMethod;
    if (!getNameMethod) {
        jclass pCls = env->GetObjectClass(playerObj);
        if (pCls && !env->ExceptionCheck()) {
            getNameMethod = lc::MethodID(env, pCls, "getName", "()Ljava/lang/String;");
            if (!getNameMethod) {
                env->ExceptionClear();
                getNameMethod = lc::MethodID(env, pCls, "func_70005_c_", "()Ljava/lang/String;");
            }
            if (!getNameMethod) {
                env->ExceptionClear();
            } else {
                g_getNameMethod = getNameMethod;
                Log("Late-bound player getName method");
            }
            env->DeleteLocalRef(pCls);
        } else if (env->ExceptionCheck()) {
            env->ExceptionClear();
        }
    }

    if (getNameMethod) {
        jstring js = (jstring)env->CallObjectMethod(playerObj, getNameMethod);
        if (!env->ExceptionCheck() && js) {
            const char* cs = env->GetStringUTFChars(js, nullptr);
            if (cs) {
                name = cs;
                env->ReleaseStringUTFChars(js, cs);
            }
            env->DeleteLocalRef(js);
        }
        else if (env->ExceptionCheck()) {
            env->ExceptionClear();
        }
    }

    auto trim = [](std::string& s) {
        while (!s.empty() && (s.back() == ' ' || s.back() == '\t' || s.back() == '\r' || s.back() == '\n')) s.pop_back();
        size_t i = 0;
        while (i < s.size() && (s[i] == ' ' || s[i] == '\t' || s[i] == '\r' || s[i] == '\n')) i++;
        if (i > 0) s.erase(0, i);
    };

    trim(name);
    std::string cleanDisplay = lc::NormalizeNameSpaces(StripMinecraftFormatting(name));
    if (!LooksLikeFakePlayerLine(cleanDisplay)) return cleanDisplay;

    EnsureGameProfileCaches(env, playerObj);
    if (!g_getGameProfileMethod || !g_gameProfileGetNameMethod) return "";

    jobject gp = env->CallObjectMethod(playerObj, g_getGameProfileMethod);
    if (env->ExceptionCheck()) { env->ExceptionClear(); gp = nullptr; }
    if (!gp) return "";

    jstring js = (jstring)env->CallObjectMethod(gp, g_gameProfileGetNameMethod);
    if (env->ExceptionCheck()) { env->ExceptionClear(); js = nullptr; }

    std::string profileName;
    if (js) {
        const char* cs = env->GetStringUTFChars(js, nullptr);
        if (cs) {
            profileName = cs;
            env->ReleaseStringUTFChars(js, cs);
        }
        env->DeleteLocalRef(js);
    }
    env->DeleteLocalRef(gp);

    trim(profileName);
    if (lc::IsLikelyProfileName(profileName)) return profileName;
    if (!cleanDisplay.empty() && !LooksLikeFakePlayerLine(cleanDisplay)) return cleanDisplay;
    return "";
}

static std::string ReadNickHiderJavaString(JNIEnv* env, jstring value) {
    if (!env || !value) return "";
    const char* chars = env->GetStringUTFChars(value, nullptr);
    if (!chars) { if (env->ExceptionCheck()) env->ExceptionClear(); return ""; }
    std::string result(chars);
    env->ReleaseStringUTFChars(value, chars);
    return result;
}

static void RestoreLegacyNickHiderTextMutations(JNIEnv* env) {
    if (!env || !g_legacyChatTextField) return;
    for (size_t i = 0; i < g_legacyNickHiderTextMutations.size(); ++i) {
        LegacyNickHiderTextMutation& entry = g_legacyNickHiderTextMutations[i];
        if (!entry.component) continue;
        jstring original = env->NewStringUTF(entry.original.c_str());
        if (original) {
            env->SetObjectField(entry.component, g_legacyChatTextField, original);
            if (env->ExceptionCheck()) env->ExceptionClear();
            env->DeleteLocalRef(original);
        }
        env->DeleteGlobalRef(entry.component);
    }
    g_legacyNickHiderTextMutations.clear();
}

static LegacyNickHiderTextMutation* FindLegacyNickHiderTextMutation(JNIEnv* env, jobject component) {
    for (size_t i = 0; i < g_legacyNickHiderTextMutations.size(); ++i)
        if (env->IsSameObject(component, g_legacyNickHiderTextMutations[i].component) == JNI_TRUE)
            return &g_legacyNickHiderTextMutations[i];
    return nullptr;
}

static void ApplyLegacyNickHiderComponent(JNIEnv* env, jobject component, const Config& cfg, int depth) {
    if (!env || !component || depth > 8) return;
    jclass componentClass = env->GetObjectClass(component);
    if (!componentClass || env->ExceptionCheck()) { env->ExceptionClear(); return; }

    if (!g_legacyChatTextField) {
        g_legacyChatTextField = env->GetFieldID(componentClass, "text", "Ljava/lang/String;");
        if (env->ExceptionCheck()) { env->ExceptionClear(); g_legacyChatTextField = nullptr; }
        if (!g_legacyChatTextField) {
            g_legacyChatTextField = lc::FieldID(env, componentClass, "field_150267_b", "Ljava/lang/String;");
            if (env->ExceptionCheck()) { env->ExceptionClear(); g_legacyChatTextField = nullptr; }
        }
    }

    if (g_legacyChatTextField) {
        jstring currentJava = (jstring)env->GetObjectField(component, g_legacyChatTextField);
        if (env->ExceptionCheck()) { env->ExceptionClear(); currentJava = nullptr; }
        std::string current = ReadNickHiderJavaString(env, currentJava);
        if (currentJava) env->DeleteLocalRef(currentJava);
        const std::string replaced = lc::ReplaceNickHiderText(current, cfg.nickHiderEnabled,
            g_nickHiderOriginalProfileName, cfg.nickHiderAlias);
        if (replaced != current) {
            if (!FindLegacyNickHiderTextMutation(env, component) && g_legacyNickHiderTextMutations.size() < 512) {
                LegacyNickHiderTextMutation entry;
                entry.component = env->NewGlobalRef(component);
                entry.original = current;
                if (entry.component) g_legacyNickHiderTextMutations.push_back(entry);
            }
            jstring next = env->NewStringUTF(replaced.c_str());
            if (next) {
                env->SetObjectField(component, g_legacyChatTextField, next);
                if (env->ExceptionCheck()) env->ExceptionClear();
                env->DeleteLocalRef(next);
            }
        }
    }

    if (!g_legacyComponentSiblingsMethod) {
        g_legacyComponentSiblingsMethod = env->GetMethodID(componentClass, "getSiblings", "()Ljava/util/List;");
        if (env->ExceptionCheck()) { env->ExceptionClear(); g_legacyComponentSiblingsMethod = nullptr; }
        if (!g_legacyComponentSiblingsMethod) {
            g_legacyComponentSiblingsMethod = lc::MethodID(env, componentClass, "func_150253_a", "()Ljava/util/List;");
            if (env->ExceptionCheck()) { env->ExceptionClear(); g_legacyComponentSiblingsMethod = nullptr; }
        }
    }
    if (g_legacyComponentSiblingsMethod && g_listSizeMethod && g_listGetMethod) {
        jobject siblings = env->CallObjectMethod(component, g_legacyComponentSiblingsMethod);
        if (env->ExceptionCheck()) { env->ExceptionClear(); siblings = nullptr; }
        if (siblings) {
            const int count = (std::min)(16, (int)env->CallIntMethod(siblings, g_listSizeMethod));
            if (env->ExceptionCheck()) env->ExceptionClear();
            for (int i = 0; i < count; ++i) {
                jobject child = env->CallObjectMethod(siblings, g_listGetMethod, i);
                if (env->ExceptionCheck()) { env->ExceptionClear(); child = nullptr; }
                if (child) { ApplyLegacyNickHiderComponent(env, child, cfg, depth + 1); env->DeleteLocalRef(child); }
            }
            env->DeleteLocalRef(siblings);
        }
    }
    env->DeleteLocalRef(componentClass);
}

static bool SetLegacyNickHiderProfileName(JNIEnv* env, jobject profile, const std::string& desired) {
    if (!env || !profile || !g_gameProfileNameField || desired.empty()) return false;
    jstring replacement = env->NewStringUTF(desired.c_str());
    if (!replacement) return false;
    env->SetObjectField(profile, g_gameProfileNameField, replacement);
    const bool ok = !env->ExceptionCheck();
    if (!ok) env->ExceptionClear();
    env->DeleteLocalRef(replacement);
    return ok;
}

static jobject GetLegacyNickHiderTabProfile(JNIEnv* env, const std::string& originalName, const Config& cfg) {
    if (!env || !g_mcInstance || !g_mcClass || originalName.empty()) return nullptr;
    lc::EnsureMethodID(env, g_mcClass, &g_legacyMcGetNetHandlerMethod,
        {"getNetHandler", "func_147114_u"}, "()Lnet/minecraft/client/network/NetHandlerPlayClient;");
    if (!g_legacyMcGetNetHandlerMethod) return nullptr;
    jobject netHandler = env->CallObjectMethod(g_mcInstance, g_legacyMcGetNetHandlerMethod);
    if (env->ExceptionCheck()) { env->ExceptionClear(); netHandler = nullptr; }
    if (!netHandler) return nullptr;
    jclass netClass = env->GetObjectClass(netHandler);
    lc::EnsureMethodID(env, netClass, &g_legacyNetHandlerGetPlayerInfoByNameMethod,
        {"getPlayerInfo", "func_175104_a"}, "(Ljava/lang/String;)Lnet/minecraft/client/network/NetworkPlayerInfo;");

    // getPlayerInfo(String) compares against GameProfile.getName(). After we alias the
    // profile, lookups by the original account name miss — also try the active alias.
    jobject info = nullptr;
    const std::string* lookupNames[2] = { &originalName, nullptr };
    std::string aliasLookup;
    if (cfg.nickHiderEnabled && !cfg.nickHiderAlias.empty() && cfg.nickHiderAlias != originalName) {
        aliasLookup = cfg.nickHiderAlias;
        lookupNames[1] = &aliasLookup;
    }
    for (int n = 0; n < 2 && !info; ++n) {
        if (!lookupNames[n] || lookupNames[n]->empty()) continue;
        jstring nameJava = env->NewStringUTF(lookupNames[n]->c_str());
        info = (g_legacyNetHandlerGetPlayerInfoByNameMethod && nameJava)
            ? env->CallObjectMethod(netHandler, g_legacyNetHandlerGetPlayerInfoByNameMethod, nameJava) : nullptr;
        if (env->ExceptionCheck()) { env->ExceptionClear(); info = nullptr; }
        if (nameJava) env->DeleteLocalRef(nameJava);
    }
    if (netClass) env->DeleteLocalRef(netClass);
    env->DeleteLocalRef(netHandler);
    if (!info) return nullptr;
    jclass infoClass = env->GetObjectClass(info);
    lc::EnsureMethodID(env, infoClass, &g_legacyNetworkPlayerInfoGetProfileMethod,
        {"getGameProfile", "func_178845_a"}, "()Lcom/mojang/authlib/GameProfile;");
    lc::EnsureFieldID(env, infoClass, &g_legacyNetworkPlayerInfoDisplayNameField,
        {"displayName", "field_178872_h"}, "Lnet/minecraft/util/IChatComponent;");
    if (g_legacyNetworkPlayerInfoDisplayNameField) {
        jobject displayName = env->GetObjectField(info, g_legacyNetworkPlayerInfoDisplayNameField);
        if (env->ExceptionCheck()) { env->ExceptionClear(); displayName = nullptr; }
        if (displayName) {
            const size_t before = g_legacyNickHiderTextMutations.size();
            ApplyLegacyNickHiderComponent(env, displayName, cfg, 0);
            if (g_legacyNickHiderTextMutations.size() > before && !g_loggedLegacyNickHiderTabDisplayReady) {
                g_loggedLegacyNickHiderTabDisplayReady = true;
                Log("NickHider fallback: tab displayName component alias applied.");
            }
            env->DeleteLocalRef(displayName);
        }
    }
    jobject profile = g_legacyNetworkPlayerInfoGetProfileMethod
        ? env->CallObjectMethod(info, g_legacyNetworkPlayerInfoGetProfileMethod) : nullptr;
    if (env->ExceptionCheck()) { env->ExceptionClear(); profile = nullptr; }
    if (infoClass) env->DeleteLocalRef(infoClass);
    env->DeleteLocalRef(info);
    return profile;
}

static void ApplyLegacyNickHiderProfileFallback(JNIEnv* env, const Config& cfg) {
    if (!env || !g_mcInstance || !g_thePlayerField) return;
    if (!IsLegacyMinecraftClientThread()) return;
    const bool applyAlias = cfg.nickHiderEnabled && !cfg.nickHiderAlias.empty();
    if (!applyAlias) return;
    jobject player = env->GetObjectField(g_mcInstance, g_thePlayerField);
    if (env->ExceptionCheck()) { env->ExceptionClear(); player = nullptr; }
    if (!player) return;

    // Always seed the original account name from getName() so chat rewrite can
    // proceed even when GameProfile mutation mappings are still resolving.
    if (g_nickHiderOriginalProfileName.empty()) {
        const std::string fromGetName = GetStablePlayerName(env, player);
        if (!fromGetName.empty() && fromGetName != cfg.nickHiderAlias)
            g_nickHiderOriginalProfileName = fromGetName;
    }

    EnsureGameProfileCaches(env, player);
    if (!g_gameProfileClass || !g_getGameProfileMethod || !g_gameProfileGetNameMethod) {
        if (cfg.nickHiderEnabled && !g_loggedLegacyNickHiderProfileFailure) {
            g_loggedLegacyNickHiderProfileFailure = true;
            Log(std::string("NickHider fallback: local GameProfile methods unresolved")
                + " (class=" + (g_gameProfileClass ? "yes" : "no")
                + " getProfile=" + (g_getGameProfileMethod ? "yes" : "no")
                + " getName=" + (g_gameProfileGetNameMethod ? "yes" : "no") + ").");
        }
        if (!applyAlias) g_nickHiderOriginalProfileName.clear();
        g_nickHiderProfileAliasApplied = applyAlias && !g_nickHiderOriginalProfileName.empty();
        env->DeleteLocalRef(player);
        return;
    }
    lc::EnsureFieldID(env, g_gameProfileClass, &g_gameProfileNameField, {"name", "field_148861_a"}, "Ljava/lang/String;");
    jobject profile = env->CallObjectMethod(player, g_getGameProfileMethod);
    if (env->ExceptionCheck()) { env->ExceptionClear(); profile = nullptr; }
    if (!profile || !g_gameProfileNameField) {
        if (cfg.nickHiderEnabled && !g_loggedLegacyNickHiderProfileFailure) {
            g_loggedLegacyNickHiderProfileFailure = true;
            Log("NickHider fallback: GameProfile.name field unresolved.");
        }
        if (profile) env->DeleteLocalRef(profile);
        if (!applyAlias) g_nickHiderOriginalProfileName.clear();
        g_nickHiderProfileAliasApplied = applyAlias && !g_nickHiderOriginalProfileName.empty();
        env->DeleteLocalRef(player);
        return;
    }
    jstring currentJava = (jstring)env->CallObjectMethod(profile, g_gameProfileGetNameMethod);
    if (env->ExceptionCheck()) { env->ExceptionClear(); currentJava = nullptr; }
    const std::string current = ReadNickHiderJavaString(env, currentJava);
    if (currentJava) env->DeleteLocalRef(currentJava);
    if (applyAlias && g_nickHiderOriginalProfileName.empty() && !current.empty() && current != cfg.nickHiderAlias)
        g_nickHiderOriginalProfileName = current;
    const std::string desired = applyAlias ? cfg.nickHiderAlias : g_nickHiderOriginalProfileName;
    bool localChanged = false;
    if (!desired.empty() && current != desired) localChanged = SetLegacyNickHiderProfileName(env, profile, desired);
    else localChanged = !desired.empty();

    jobject tabProfile = GetLegacyNickHiderTabProfile(env,
        !g_nickHiderOriginalProfileName.empty() ? g_nickHiderOriginalProfileName : current, cfg);
    bool tabChanged = false;
    if (tabProfile && !desired.empty()) {
        tabChanged = SetLegacyNickHiderProfileName(env, tabProfile, desired);
        env->DeleteLocalRef(tabProfile);
    }
    if (applyAlias && localChanged && !g_loggedLegacyNickHiderProfileReady) {
        g_loggedLegacyNickHiderProfileReady = true;
        Log("NickHider fallback: local profile alias applied.");
    }
    if (applyAlias && tabChanged && !g_loggedLegacyNickHiderTabReady) {
        g_loggedLegacyNickHiderTabReady = true;
        Log("NickHider fallback: tab NetworkPlayerInfo alias applied.");
    }
    g_nickHiderProfileAliasApplied = applyAlias;
    if (!applyAlias) g_nickHiderOriginalProfileName.clear();
    env->DeleteLocalRef(profile);
    env->DeleteLocalRef(player);
}

static void ApplyLegacyNickHiderChatFallback(JNIEnv* env, const Config& cfg) {
    if (env && g_mcClass && !g_ingameGuiField) {
        lc::EnsureFieldID(env, g_mcClass, &g_ingameGuiField, {"ingameGUI", "field_71456_v"}, "Lnet/minecraft/client/gui/GuiIngame;");
        if (g_ingameGuiField) Log("NickHider fallback: Minecraft.ingameGUI resolved.");
    }
    if (!env || !g_mcInstance || !g_ingameGuiField || !g_listSizeMethod || !g_listGetMethod) {
        if (cfg.nickHiderEnabled && !g_loggedLegacyNickHiderChatFailure) {
            g_loggedLegacyNickHiderChatFailure = true;
            Log("NickHider fallback: GuiIngame/List mappings unavailable for chat.");
        }
        return;
    }
    if (!cfg.nickHiderEnabled) { RestoreLegacyNickHiderTextMutations(env); return; }
    jobject ingameGui = env->GetObjectField(g_mcInstance, g_ingameGuiField);
    if (env->ExceptionCheck()) { env->ExceptionClear(); ingameGui = nullptr; }
    if (!ingameGui) return;
    jclass guiClass = env->GetObjectClass(ingameGui);
    if (!g_legacyGetChatGuiMethod && guiClass) {
        g_legacyGetChatGuiMethod = lc::MethodID(env, guiClass, "getChatGUI", "()Lnet/minecraft/client/gui/GuiNewChat;");
        if (env->ExceptionCheck()) { env->ExceptionClear(); g_legacyGetChatGuiMethod = nullptr; }
        if (!g_legacyGetChatGuiMethod) {
            g_legacyGetChatGuiMethod = lc::MethodID(env, guiClass, "func_146158_b", "()Lnet/minecraft/client/gui/GuiNewChat;");
            if (env->ExceptionCheck()) { env->ExceptionClear(); g_legacyGetChatGuiMethod = nullptr; }
        }
    }
    jobject chatGui = g_legacyGetChatGuiMethod ? env->CallObjectMethod(ingameGui, g_legacyGetChatGuiMethod) : nullptr;
    if (env->ExceptionCheck()) { env->ExceptionClear(); chatGui = nullptr; }
    if (guiClass) env->DeleteLocalRef(guiClass);
    env->DeleteLocalRef(ingameGui);
    if (!chatGui) {
        if (!g_loggedLegacyNickHiderChatFailure) {
            g_loggedLegacyNickHiderChatFailure = true;
            Log("NickHider fallback: GuiIngame.getChatGUI unresolved.");
        }
        return;
    }
    jclass chatClass = env->GetObjectClass(chatGui);
    if (chatClass && !g_legacyChatLinesField) {
        g_legacyChatLinesField = env->GetFieldID(chatClass, "chatLines", "Ljava/util/List;");
        if (env->ExceptionCheck()) { env->ExceptionClear(); g_legacyChatLinesField = nullptr; }
        if (!g_legacyChatLinesField) {
            g_legacyChatLinesField = lc::FieldID(env, chatClass, "field_146253_i", "Ljava/util/List;");
            if (env->ExceptionCheck()) { env->ExceptionClear(); g_legacyChatLinesField = nullptr; }
        }
        g_legacyDrawnChatLinesField = env->GetFieldID(chatClass, "drawnChatLines", "Ljava/util/List;");
        if (env->ExceptionCheck()) { env->ExceptionClear(); g_legacyDrawnChatLinesField = nullptr; }
        if (!g_legacyDrawnChatLinesField) {
            g_legacyDrawnChatLinesField = lc::FieldID(env, chatClass, "field_146252_h", "Ljava/util/List;");
            if (env->ExceptionCheck()) { env->ExceptionClear(); g_legacyDrawnChatLinesField = nullptr; }
        }
        if (!g_legacyChatLinesField && !g_legacyDrawnChatLinesField && !g_loggedLegacyNickHiderChatFailure) {
            g_loggedLegacyNickHiderChatFailure = true;
            Log("NickHider fallback: GuiNewChat line lists unresolved.");
        }
    }
    jfieldID lists[] = { g_legacyChatLinesField, g_legacyDrawnChatLinesField };
    for (int listIndex = 0; listIndex < 2; ++listIndex) {
        if (!lists[listIndex]) continue;
        jobject lines = env->GetObjectField(chatGui, lists[listIndex]);
        if (env->ExceptionCheck()) { env->ExceptionClear(); lines = nullptr; }
        if (!lines) continue;
        const int count = (std::min)(200, (int)env->CallIntMethod(lines, g_listSizeMethod));
        if (env->ExceptionCheck()) env->ExceptionClear();
        for (int i = 0; i < count; ++i) {
            jobject line = env->CallObjectMethod(lines, g_listGetMethod, i);
            if (env->ExceptionCheck()) { env->ExceptionClear(); line = nullptr; }
            if (!line) continue;
            jclass lineClass = env->GetObjectClass(line);
            if (lineClass && !g_legacyChatLineComponentField) {
                g_legacyChatLineComponentField = lc::FieldID(env, lineClass, "lineString", "Lnet/minecraft/util/IChatComponent;");
                if (env->ExceptionCheck()) { env->ExceptionClear(); g_legacyChatLineComponentField = nullptr; }
                if (!g_legacyChatLineComponentField) {
                    g_legacyChatLineComponentField = lc::FieldID(env, lineClass, "field_74541_b", "Lnet/minecraft/util/IChatComponent;");
                    if (env->ExceptionCheck()) { env->ExceptionClear(); g_legacyChatLineComponentField = nullptr; }
                }
                if (!g_legacyChatLineComponentField && !g_loggedLegacyNickHiderChatFailure) {
                    g_loggedLegacyNickHiderChatFailure = true;
                    Log("NickHider fallback: ChatLine.lineString unresolved.");
                }
            }
            jobject component = g_legacyChatLineComponentField ? env->GetObjectField(line, g_legacyChatLineComponentField) : nullptr;
            if (env->ExceptionCheck()) { env->ExceptionClear(); component = nullptr; }
            if (component) {
                const size_t before = g_legacyNickHiderTextMutations.size();
                ApplyLegacyNickHiderComponent(env, component, cfg, 0);
                if (g_legacyNickHiderTextMutations.size() > before && !g_loggedLegacyNickHiderChatReady) {
                    g_loggedLegacyNickHiderChatReady = true;
                    Log("NickHider fallback: chat component alias applied.");
                }
                env->DeleteLocalRef(component);
            }
            if (lineClass) env->DeleteLocalRef(lineClass);
            env->DeleteLocalRef(line);
        }
        env->DeleteLocalRef(lines);
    }
    if (chatClass) env->DeleteLocalRef(chatClass);
    env->DeleteLocalRef(chatGui);
}

static void ApplyLegacyNickHiderFallback(JNIEnv* env, const Config& cfg) {
    // Lunar 1.8.9 often exposes a shared JVMTI host (retransform for Premotion) while
    // denying can_access_local_variables, which leaves the text-rewrite interceptor idle.
    // Only skip the JNI profile/chat fallback when local-variable rewrite is actually usable.
    if (lc::HasJvmtiLocalVariables()) return;
    // Patcher's tab overlay sorts NetworkPlayerInfo every HUD frame. Mutating
    // GameProfile / playerInfoMap / tab display names from a worker thread makes
    // that comparator unstable (TimSort "violates its general contract").
    if (!IsLegacyMinecraftClientThread()) return;
    if (!cfg.nickHiderEnabled) {
        RestoreLegacyNickHiderTextMutations(env);
        return;
    }
    ApplyLegacyNickHiderProfileFallback(env, cfg);
    ApplyLegacyNickHiderChatFallback(env, cfg);
    if (!g_loggedLegacyNickHiderFallback) {
        g_loggedLegacyNickHiderFallback = true;
        Log("NickHider: JNI fallback active (JVMTI local-variable rewrite unavailable; tab profile + chat components).");
    }
}

std::string ToLowerAscii(std::string s) {
    for (char& ch : s) ch = (char)std::tolower((unsigned char)ch);
    return s;
}

float SwordDamageFromUnlocalizedName(const std::string& unlocLower) {
    if (unlocLower.find("sword") == std::string::npos) return 0.0f;
    if (unlocLower.find("stone") != std::string::npos) return 5.0f;
    if (unlocLower.find("iron") != std::string::npos) return 6.0f;
    if (unlocLower.find("diamond") != std::string::npos) return 7.0f;
    if (unlocLower.find("wood") != std::string::npos || unlocLower.find("gold") != std::string::npos) return 4.0f;
    return 0.0f;
}

std::string NormalizeSpaces(const std::string& s) {
    std::string out;
    out.reserve(s.size());
    bool wasSpace = false;
    for (char ch : s) {
        bool isSpace = std::isspace((unsigned char)ch) != 0;
        if (isSpace) {
            if (!wasSpace) out.push_back(' ');
        }
        else {
            out.push_back(ch);
        }
        wasSpace = isSpace;
    }
    while (!out.empty() && out.front() == ' ') out.erase(out.begin());
    while (!out.empty() && out.back() == ' ') out.pop_back();
    return out;
}

bool ContainsItemKeyword(const std::string& lower) {
    return lower.find("sword") != std::string::npos ||
        lower.find("axe") != std::string::npos ||
        lower.find("pick") != std::string::npos ||
        lower.find("bow") != std::string::npos ||
        lower.find("rod") != std::string::npos ||
        lower.find("potion") != std::string::npos ||
        lower.find("pearl") != std::string::npos ||
        lower.find("block") != std::string::npos;
}

std::string CleanupHeldBaseName(const std::string& rawName) {
    std::string clean = NormalizeSpaces(rawName);
    if (clean.empty()) return clean;

    std::string lower = ToLowerAscii(clean);

    // Common leftover from MC formatting removal: leading single color/style code letter.
    while (clean.size() >= 2) {
        char first = (char)std::tolower((unsigned char)clean[0]);
        unsigned char second = (unsigned char)clean[1];
        bool looksLikeCode = ((first >= '0' && first <= '9') || (first >= 'a' && first <= 'f') || (first >= 'k' && first <= 'o') || first == 'r');
        if (looksLikeCode && (std::isupper(second) || second == '[' || second == '(')) {
            clean.erase(clean.begin());
            clean = NormalizeSpaces(clean);
        }
        else {
            break;
        }
    }

    size_t possessive = lower.find("'s ");
    if (possessive != std::string::npos && possessive < 20) {
        std::string right = clean.substr(possessive + 3);
        if (ContainsItemKeyword(ToLowerAscii(right))) {
            clean = right;
            lower = ToLowerAscii(clean);
        }
    }

    while (!clean.empty() && !std::isalnum((unsigned char)clean.front())) {
        clean.erase(clean.begin());
    }

    // Strip short numeric junk prefixes like "7(" or "3 -".
    while (!clean.empty() && std::isdigit((unsigned char)clean.front())) {
        size_t p = 1;
        while (p < clean.size() && !std::isalpha((unsigned char)clean[p])) p++;
        if (p > 0 && p < clean.size() && std::isalpha((unsigned char)clean[p])) {
            clean.erase(0, p);
            while (!clean.empty() && !std::isalnum((unsigned char)clean.front())) clean.erase(clean.begin());
        }
        else {
            break;
        }
    }

    return NormalizeSpaces(clean);
}

int RomanValue(char c) {
    switch (std::tolower((unsigned char)c)) {
    case 'i': return 1;
    case 'v': return 5;
    case 'x': return 10;
    case 'l': return 50;
    case 'c': return 100;
    case 'd': return 500;
    case 'm': return 1000;
    default: return 0;
    }
}

int ParseRoman(const std::string& token) {
    if (token.empty()) return 0;
    int total = 0;
    int prev = 0;
    for (int i = (int)token.size() - 1; i >= 0; --i) {
        int v = RomanValue(token[(size_t)i]);
        if (v == 0) return 0;
        if (v < prev) total -= v;
        else total += v;
        prev = v;
    }
    return total;
}

int ExtractSharpnessLevel(const std::string& lowerText) {
    size_t sharp = lowerText.find("sharpness");
    if (sharp != std::string::npos) {
        size_t p = sharp + 9;
        while (p < lowerText.size() && !std::isalnum((unsigned char)lowerText[p])) p++;
        if (p < lowerText.size()) {
            if (std::isdigit((unsigned char)lowerText[p])) {
                int lvl = 0;
                while (p < lowerText.size() && std::isdigit((unsigned char)lowerText[p])) {
                    lvl = lvl * 10 + (lowerText[p] - '0');
                    p++;
                }
                if (lvl > 0) return lvl;
            }
            else {
                size_t start = p;
                while (p < lowerText.size() && std::isalpha((unsigned char)lowerText[p])) p++;
                int roman = ParseRoman(lowerText.substr(start, p - start));
                if (roman > 0) return roman;
            }
        }
    }

    size_t swordPos = lowerText.find("sword");
    if (swordPos != std::string::npos) {
        size_t p = swordPos + 5;
        while (p < lowerText.size() && lowerText[p] == ' ') p++;
        if (p < lowerText.size() && std::isdigit((unsigned char)lowerText[p])) {
            int lvl = 0;
            while (p < lowerText.size() && std::isdigit((unsigned char)lowerText[p])) {
                lvl = lvl * 10 + (lowerText[p] - '0');
                p++;
            }
            if (lvl > 0) return lvl;
        }
    }

    return 0;
}

std::string BuildCappedHeldText(const std::string& rawName, float swordDmg) {
    std::string base = CleanupHeldBaseName(rawName);
    if (base.empty()) base = "Item";

    const int maxTotal = 36;
    std::string suffix;
    if (swordDmg > 0.0f) {
        char dmgBuf[24];
        snprintf(dmgBuf, sizeof(dmgBuf), " (%.1f dmg)", swordDmg);
        suffix = dmgBuf;
    }

    int allowedBase = maxTotal - (int)suffix.size();
    if (allowedBase < 8) allowedBase = 8;
    if ((int)base.size() > allowedBase) {
        if (allowedBase > 3) base = base.substr(0, (size_t)(allowedBase - 3)) + "...";
        else base = base.substr(0, (size_t)allowedBase);
    }

    return base + suffix;
}

std::string DetermineHeldIconCode(const std::string& lowerText, bool isBlock) {
    if (isBlock) return "BL";
    if (lowerText.find("sword") != std::string::npos) return "SW";
    if (lowerText.find("pick") != std::string::npos) return "PK";
    if (lowerText.find("axe") != std::string::npos) return "AX";
    if (lowerText.find("bow") != std::string::npos) return "BW";
    if (lowerText.find("rod") != std::string::npos) return "RD";
    if (lowerText.find("potion") != std::string::npos) return "PT";
    if (lowerText.find("pearl") != std::string::npos) return "EP";
    return "IT";
}

jobject GetEntityHeldItemStack(JNIEnv* env, jobject entity) {
    if (!env || !entity || !g_getHeldItemMethod) return nullptr;
    jobject heldStack = env->CallObjectMethod(entity, g_getHeldItemMethod);
    if (env->ExceptionCheck()) {
        env->ExceptionClear();
        return nullptr;
    }
    return heldStack;
}

std::string GetHeldItemInfoFromStack(JNIEnv* env, jobject heldStack, std::string* iconCodeOut) {
    if (!env || !heldStack) return "";

    std::string heldRawName;
    bool isBlock = false;
    std::string unlocalizedLower;
    float itemBaseDamage = 0.0f;

    // --- ItemStack.getDisplayName() ---
    // Look up fresh from this stack's actual class every call.
    {
        jclass stackClass = env->GetObjectClass(heldStack);
        jmethodID getDisplayName = env->GetMethodID(stackClass, "getDisplayName", "()Ljava/lang/String;");
        if (!getDisplayName) {
            env->ExceptionClear();
            getDisplayName = lc::MethodID(env, stackClass, "func_82833_r", "()Ljava/lang/String;");
        }
        if (!getDisplayName) env->ExceptionClear();
        env->DeleteLocalRef(stackClass);

        if (getDisplayName) {
            jstring heldName = (jstring)env->CallObjectMethod(heldStack, getDisplayName);
            if (!env->ExceptionCheck() && heldName) {
                const char* heldChars = env->GetStringUTFChars(heldName, nullptr);
                if (heldChars) {
                    heldRawName = StripMinecraftFormatting(heldChars);
                    env->ReleaseStringUTFChars(heldName, heldChars);
                }
                env->DeleteLocalRef(heldName);
            } else if (env->ExceptionCheck()) {
                env->ExceptionClear();
            }
        }
    }

    // --- ItemStack.getItem() -> Item ---
    {
        jclass stackClass2 = env->GetObjectClass(heldStack);
        jmethodID getItem = lc::MethodID(env, stackClass2, "getItem", "()Lnet/minecraft/item/Item;");
        if (!getItem) {
            env->ExceptionClear();
            getItem = lc::MethodID(env, stackClass2, "func_77973_b", "()Lnet/minecraft/item/Item;");
        }
        if (!getItem) env->ExceptionClear();
        env->DeleteLocalRef(stackClass2);

        if (getItem) {
            jobject heldItem = env->CallObjectMethod(heldStack, getItem);
            if (!env->ExceptionCheck() && heldItem) {
                isBlock = (g_itemBlockClass && env->IsInstanceOf(heldItem, g_itemBlockClass));

                jclass itemClass = env->GetObjectClass(heldItem);

                // --- Item.getUnlocalizedName() ---
                jmethodID getUnloc = env->GetMethodID(itemClass, "getUnlocalizedName", "()Ljava/lang/String;");
                if (!getUnloc) {
                    env->ExceptionClear();
                    getUnloc = lc::MethodID(env, itemClass, "func_77658_a", "()Ljava/lang/String;");
                }
                if (!getUnloc) env->ExceptionClear();
                if (getUnloc) {
                    jstring unloc = (jstring)env->CallObjectMethod(heldItem, getUnloc);
                    if (!env->ExceptionCheck() && unloc) {
                        const char* u = env->GetStringUTFChars(unloc, nullptr);
                        if (u) { unlocalizedLower = ToLowerAscii(u); env->ReleaseStringUTFChars(unloc, u); }
                        env->DeleteLocalRef(unloc);
                    } else if (env->ExceptionCheck()) { env->ExceptionClear(); }
                }

                // --- Item.getDamageVsEntity() ---
                jmethodID getDmg = env->GetMethodID(itemClass, "getDamageVsEntity", "()F");
                if (!getDmg) {
                    env->ExceptionClear();
                    getDmg = lc::MethodID(env, itemClass, "func_150931_i", "()F");
                }
                if (!getDmg) env->ExceptionClear();
                if (getDmg) {
                    float rawDmg = env->CallFloatMethod(heldItem, getDmg);
                    if (!env->ExceptionCheck() && rawDmg > 0.0f && rawDmg < 20.0f)
                        itemBaseDamage = rawDmg;
                    else if (env->ExceptionCheck()) env->ExceptionClear();
                }

                env->DeleteLocalRef(itemClass);
                env->DeleteLocalRef(heldItem);
            } else if (env->ExceptionCheck()) {
                env->ExceptionClear();
            }
        }
    }

    float finalSwordDamage = 0.0f;
    std::string lowerHeldName = ToLowerAscii(heldRawName);
    bool isSwordName = lowerHeldName.find("sword") != std::string::npos;
    if (isSwordName) {
        finalSwordDamage = SwordDamageFromUnlocalizedName(unlocalizedLower);
        if (finalSwordDamage <= 0.0f && itemBaseDamage > 0.0f) finalSwordDamage = itemBaseDamage;

        int sharpLevel = ExtractSharpnessLevel(lowerHeldName);
        if (sharpLevel > 0) {
            finalSwordDamage += 1.25f * (float)sharpLevel;
        }
    }

    std::string heldText = BuildCappedHeldText(heldRawName, finalSwordDamage);

    if (iconCodeOut) {
        std::string iconSrc = !unlocalizedLower.empty() ? unlocalizedLower : ToLowerAscii(heldText);
        *iconCodeOut = DetermineHeldIconCode(iconSrc, isBlock);
    }

    return heldText;
}

std::string GetEntityHeldItemInfo(JNIEnv* env, jobject entity, std::string* iconCodeOut) {
    jobject heldStack = GetEntityHeldItemStack(env, entity);
    if (!heldStack) return "";
    std::string out = GetHeldItemInfoFromStack(env, heldStack, iconCodeOut);
    env->DeleteLocalRef(heldStack);
    return out;
}

// ── Fireball Warning in-game sound (client-side only, no packets) ──
// Plays vanilla "note.pling" through the client SoundHandler on the background
// JNI thread. Mappings resolve lazily (MCP first, SRG fallback) and fail silent
// (visuals keep working) when the runtime does not match.
static jmethodID g_fireballGetSoundHandler = nullptr;
static jmethodID g_fireballPlaySound = nullptr;
static jclass g_fireballPosSoundClass = nullptr;
static jmethodID g_fireballPosSoundCreate = nullptr;
static jclass g_fireballResLocClass = nullptr;
static jmethodID g_fireballResLocCtor = nullptr;
static bool g_fireballSoundReady = false;
static bool g_fireballSoundLogged = false;
static bool g_fireballPlayWarned = false;
static DWORD g_fireballSoundResolveMs = 0;
static DWORD g_lastFireballSoundMs = 0;

static void EnsureFireballSoundMappings(JNIEnv* env) {
    if (!env || g_fireballSoundReady) return;
    DWORD nowMs = GetTickCount();
    if (g_fireballSoundResolveMs != 0 && nowMs - g_fireballSoundResolveMs < 10000) return;
    g_fireballSoundResolveMs = nowMs;
    if (!g_mcInstance) return;
    // NB: EnsureGameClassLoader returns the cached global; never delete it.
    jobject gcl = EnsureGameClassLoader(env);
    if (env->ExceptionCheck() || !gcl) { env->ExceptionClear(); return; }

    jclass mcCls = env->GetObjectClass(g_mcInstance);
    if (env->ExceptionCheck() || !mcCls) { env->ExceptionClear(); return; }
    lc::EnsureMethodID(env, mcCls, &g_fireballGetSoundHandler, {"getSoundHandler", "func_147118_V"}, "()Lnet/minecraft/client/audio/SoundHandler;");
    env->DeleteLocalRef(mcCls);
    if (!g_fireballGetSoundHandler) return;

    jclass resLoc = LoadClassWithLoader(env, gcl, "net.minecraft.util.ResourceLocation");
    if (env->ExceptionCheck() || !resLoc) { env->ExceptionClear(); return; }
    jmethodID ctor = env->GetMethodID(resLoc, "<init>", "(Ljava/lang/String;)V");
    if (env->ExceptionCheck() || !ctor) {
        env->ExceptionClear();
        env->DeleteLocalRef(resLoc);
        return;
    }
    g_fireballResLocClass = (jclass)env->NewGlobalRef(resLoc);
    g_fireballResLocCtor = ctor;
    env->DeleteLocalRef(resLoc);

    jclass posSound = LoadClassWithLoader(env, gcl, "net.minecraft.client.audio.PositionedSoundRecord");
    if (env->ExceptionCheck() || !posSound) { env->ExceptionClear(); return; }
    lc::EnsureStaticMethodID(env, posSound, &g_fireballPosSoundCreate,
        {"create", "func_147673_a"}, "(Lnet/minecraft/util/ResourceLocation;F)Lnet/minecraft/client/audio/PositionedSoundRecord;");
    if (g_fireballPosSoundCreate)
        g_fireballPosSoundClass = (jclass)env->NewGlobalRef(posSound);
    env->DeleteLocalRef(posSound);
    if (!g_fireballPosSoundCreate) return;

    g_fireballSoundReady = true;
    if (!g_fireballSoundLogged) {
        g_fireballSoundLogged = true;
        Log("FireballWarning: in-game pling sound resolved (1.8.9).");
    }
}

static bool PlayFireballWarningSound(JNIEnv* env) {
    EnsureFireballSoundMappings(env);
    if (!env || !g_fireballSoundReady || !g_mcInstance) return false;
    if (!g_fireballGetSoundHandler || !g_fireballResLocClass || !g_fireballResLocCtor ||
        !g_fireballPosSoundClass || !g_fireballPosSoundCreate) return false;

    jobject soundHandler = env->CallObjectMethod(g_mcInstance, g_fireballGetSoundHandler);
    if (env->ExceptionCheck() || !soundHandler) { env->ExceptionClear(); return false; }
    if (!g_fireballPlaySound) {
        jclass shCls = env->GetObjectClass(soundHandler);
        if (env->ExceptionCheck() || !shCls) { env->ExceptionClear(); env->DeleteLocalRef(soundHandler); return false; }
        lc::EnsureMethodID(env, shCls, &g_fireballPlaySound, {"playSound", "func_147682_a"}, "(Lnet/minecraft/client/audio/ISound;)V");
        env->DeleteLocalRef(shCls);
        if (!g_fireballPlaySound) {
            if (!g_fireballPlayWarned) {
                g_fireballPlayWarned = true;
                Log("FireballWarning: SoundHandler.playSound lookup failed; visuals only.");
            }
            env->DeleteLocalRef(soundHandler);
            return false;
        }
    }

    bool played = false;
    jstring jname = env->NewStringUTF("note.pling");
    if (env->ExceptionCheck() || !jname) {
        env->ExceptionClear();
        env->DeleteLocalRef(soundHandler);
        return false;
    }
    jobject resLoc = env->NewObject(g_fireballResLocClass, g_fireballResLocCtor, jname);
    env->DeleteLocalRef(jname);
    if (env->ExceptionCheck() || !resLoc) {
        env->ExceptionClear();
        env->DeleteLocalRef(soundHandler);
        return false;
    }
    jobject positioned = env->CallStaticObjectMethod(g_fireballPosSoundClass,
        g_fireballPosSoundCreate, resLoc, 2.0f);
    env->DeleteLocalRef(resLoc);
    if (env->ExceptionCheck() || !positioned) {
        env->ExceptionClear();
        env->DeleteLocalRef(soundHandler);
        return false;
    }
    env->CallVoidMethod(soundHandler, g_fireballPlaySound, positioned);
    if (env->ExceptionCheck()) {
        env->ExceptionClear();
        if (!g_fireballPlayWarned) {
            g_fireballPlayWarned = true;
            Log("FireballWarning: playSound call threw; visuals only.");
        }
        played = false;
    } else {
        played = true;
    }
    env->DeleteLocalRef(positioned);
    env->DeleteLocalRef(soundHandler);
    return played;
}

static void MaybePlayFireballWarningSound(JNIEnv* env, bool holderPresent, bool soundEnabled, DWORD nowMs) {
    if (!lc::FireballWarningSoundDue(nowMs, g_lastFireballSoundMs, holderPresent, soundEnabled))
        return;
    g_lastFireballSoundMs = nowMs;
    if (!PlayFireballWarningSound(env) && !g_fireballSoundLogged) {
        g_fireballSoundLogged = true;
        Log("FireballWarning: in-game sound unavailable on this runtime; visuals only.");
    }
}

static bool IsChatScreenName(const std::string& screenName) {
    if (screenName.empty()) return false;
    return calamus189::MatchesClass(screenName.c_str(), "net/minecraft/client/gui/GuiChat")
        || screenName.find("GuiChat") != std::string::npos
        || screenName.find("ChatScreen") != std::string::npos
        || screenName.find("class_408") != std::string::npos;
}

static bool ShouldHideWorldRenderModules(const GameState& state) {
    return state.guiOpen && !IsChatScreenName(state.screenName);
}

// ===================== HUD RENDERING =====================
static void UpdateHudEditor(int winW, int winH) {
    static thread_local std::vector<aoko::ui::HudEditorElement> elems;
    static thread_local std::vector<aoko::ui::HudEditorElement> hoverElems;
    lc::HudLayout layoutDraw;
    std::string grabbedIdForDraw;
    bool active = false;
    bool cursorForHover = false;
    ImVec2 mouseForHover(0, 0);
    hoverElems.clear();
    ImU32 accentColor = IM_COL32(127, 158, 255, 255);

    Config cfgSnapshot;
    { LockGuard lk(g_configMutex); cfgSnapshot = g_config; }
    accentColor = ResolveOverlayTheme(cfgSnapshot.guiTheme).accentPrimary;

    GameState stateSnap;
    { LockGuard lk(g_stateMutex); stateSnap = g_gameState; }
    const bool inWorldReady = stateSnap.inWorld && stateSnap.mapped && !IsWorldTransitionActive();
    const bool hideWorldPanels = ShouldHideWorldRenderModules(stateSnap);
    const bool chatOpen = stateSnap.guiOpen && IsChatScreenName(stateSnap.screenName);
    const bool editorCursorOpen = stateSnap.guiOpen;
    const bool focused = (!g_gameHwnd || GetForegroundWindow() == g_gameHwnd);

    {
        LockGuard hudLock(g_hudEditorMutex);
        if (winW <= 0 || winH <= 0) return;
        active = g_hudEditor.active;
        cursorForHover = chatOpen;

        ImGuiIO& io = ImGui::GetIO();
        mouseForHover = io.MousePos;
        aoko::ui::HudEditorInput input;
        input.winW = winW;
        input.winH = winH;
        input.moduleListBaseWidth = g_moduleListBaseWidth;
        input.moduleListBaseHeight = g_moduleListBaseHeight;
        input.mascotSize = cfgSnapshot.mascotSize;
        input.mouse = io.MousePos;

        if (active) {
            input.mouseDown = editorCursorOpen && focused && io.MouseDown[0];
            input.mouseClicked = editorCursorOpen && focused && ImGui::IsMouseClicked(0);
            input.mouseReleased = ImGui::IsMouseReleased(0);
            LockGuard lk(g_configMutex);
            aoko::ui::UpdateHudEditorState(input, g_hudEditor, g_hudLayout, elems);
            layoutDraw = g_hudLayout;
            grabbedIdForDraw = g_hudEditor.grabbedId;
        } else {
            input.mouseDown = chatOpen && focused && io.MouseDown[0];
            input.mouseClicked = chatOpen && focused && ImGui::IsMouseClicked(0);
            input.mouseReleased = ImGui::IsMouseReleased(0);
            aoko::ui::DirectDragVisibility vis;
            if (inWorldReady && !hideWorldPanels) {
                vis.moduleList = cfgSnapshot.showModuleList;
                vis.closestPlayer = cfgSnapshot.closestPlayerInfo;
                vis.pixelParty = cfgSnapshot.pixelPartyAssist;
                vis.gtbHint = cfgSnapshot.gtbHelper;
                vis.radar = cfgSnapshot.radar;
                vis.baseFinder = cfgSnapshot.baseFinder && cfgSnapshot.baseFinderHud;
                vis.mascotAoko = cfgSnapshot.mascots && cfgSnapshot.mascotAoko;
                vis.mascotAlice = cfgSnapshot.mascots && cfgSnapshot.mascotAlice;
            }
            vis.mascotSize = cfgSnapshot.mascotSize;
            vis.moduleListBaseWidth = g_moduleListBaseWidth;
            vis.moduleListBaseHeight = g_moduleListBaseHeight;
            aoko::ui::CollectDirectDragElements(vis, g_hudLayout, winW, winH, g_directDragElements18);
            LockGuard lk(g_configMutex);
            aoko::ui::UpdateDirectHudDrag(input, chatOpen, g_directDragElements18, g_hudEditor, g_hudLayout);
            layoutDraw = g_hudLayout;
            grabbedIdForDraw = g_hudEditor.grabbedId;
            if (chatOpen) hoverElems = g_directDragElements18;
        }
    }
    if (active) {
        aoko::ui::DrawHudEditorOutlines(ImGui::GetForegroundDrawList(), elems, layoutDraw,
                                        grabbedIdForDraw, winW, winH);
    } else if (cursorForHover && !hoverElems.empty()) {
        aoko::ui::DrawDirectDragHoverOutline(ImGui::GetForegroundDrawList(), hoverElems,
                                             layoutDraw, mouseForHover, grabbedIdForDraw, accentColor);
    }
}

static void RenderMascotsLegacy(int w, int h, const Config& cfg, const GameState& state,
                                const lc::HudLayout& hudLayout) {
    static bool s_prevEnabled = false;
    static bool s_prevAoko = false;
    static bool s_prevAlice = false;

    const bool active = cfg.mascots && state.inWorld && state.mapped &&
                        !IsWorldTransitionActive() && w > 0 && h > 0;
    if (!active) {
        if (s_prevEnabled) {
            g_mascotAoko18.Reset();
            g_mascotAlice18.Reset();
        }
        s_prevEnabled = false;
        s_prevAoko = false;
        s_prevAlice = false;
        return;
    }
    if (!s_prevEnabled || (!s_prevAoko && cfg.mascotAoko)) g_mascotAoko18.Reset();
    if (!s_prevEnabled || (!s_prevAlice && cfg.mascotAlice)) g_mascotAlice18.Reset();
    s_prevEnabled = true;
    s_prevAoko = cfg.mascotAoko;
    s_prevAlice = cfg.mascotAlice;

    aoko::ui::MascotRenderConfig mc;
    mc.enabled = cfg.mascots;
    mc.showAoko = cfg.mascotAoko;
    mc.showAlice = cfg.mascotAlice;
    mc.size = cfg.mascotSize;

    const bool focused = (!g_gameHwnd || GetForegroundWindow() == g_gameHwnd);
    const bool chatOpen = state.guiOpen && IsChatScreenName(state.screenName);
    ImGuiIO& io = ImGui::GetIO();
    aoko::ui::MascotGameplayInput in;
    in.timeSec = ImGui::GetTime();
    in.dt = io.DeltaTime;
    in.hasPos = state.inWorld && state.mapped;
    in.posX = state.posX;
    in.posY = state.posY;
    in.posZ = state.posZ;
    in.hasHealth = state.inWorld && state.mapped && std::isfinite(state.health);
    in.health = state.health;
    in.breakingBlock = state.breakingBlock;
    in.holdingBlock = state.holdingBlock;
    in.sneaking = focused && (GetAsyncKeyState(VK_SHIFT) & 0x8000) != 0;
    in.attacking = focused && !state.guiOpen && (
        state.killAuraHasTarget ||
        state.lookingAtEntityHurtTime > 0 ||
        ((GetAsyncKeyState(VK_LBUTTON) & 0x8000) != 0));
    in.guiOpen = state.guiOpen;

    std::string grabbedId;
    {
        LockGuard hudLock(g_hudEditorMutex);
        grabbedId = g_hudEditor.grabbedId;
    }
    const ImU32 accent = ResolveOverlayTheme(cfg.guiTheme).accentPrimary;
    aoko::ui::RenderMascots(
        ImGui::GetForegroundDrawList(), mc, hudLayout, w, h, in,
        chatOpen, io.MousePos, grabbedId.c_str(), accent,
        g_mascotAoko18, g_mascotAlice18);
}

void RenderHUD(
    int winW,
    int winH,
    const Config& cfg,
    const GameState& state,
    const lc::HudLayout& hudLayout) {
    if (ShouldHideWorldRenderModules(state)) {
        return;
    }

    if (!cfg.showModuleList) {
        return;
    }

    OverlayTheme theme = ResolveOverlayTheme(cfg.guiTheme);
    ImDrawList* fg = ImGui::GetForegroundDrawList();
    ImGuiIO& io = ImGui::GetIO();

    // ── Signature watermark + module list ──────────────────────────────
    std::string cpsTag;
    if (cfg.armed) cpsTag = aoko::ui::CpsTag(cfg.minCPS, cfg.maxCPS);

    static thread_local std::vector<aoko::ui::ModuleEntryState> mods;
    aoko::ui::ModuleListBridgeFlags listFlags;
    listFlags.closestPlayer = cfg.closestPlayerInfo;
    listFlags.jitter = cfg.jitter;
    listFlags.reachMax = cfg.reachMax;
    listFlags.baseFinderCount = (int)g_baseFinder18.siteCount;
    aoko::ui::BuildSharedModuleEntries(cfg, cpsTag.c_str(), listFlags, mods);

    aoko::ui::Theme uiTheme = BuildOverlayUiTheme(theme);
    aoko::ui::HudFrameInput frame;
    frame.renderModuleList = true;
    frame.renderGtb = cfg.gtbHelper;
    frame.moduleListGatesGtb = true;
    frame.order = aoko::ui::kModuleListThenGtb;
    frame.theme = &uiTheme;
    frame.moduleList.states = mods.data();
    frame.moduleList.stateCount = mods.size();
    frame.moduleList.effects = cfg.moduleListEffects;
    frame.moduleList.showLogo = cfg.showLogo;
    frame.moduleList.style = cfg.moduleListStyle;
    frame.moduleList.layout = hudLayout.Resolve(lc::ELEM_MODULELIST);
    frame.moduleList.winW = winW;
    frame.moduleList.winH = winH;
    frame.moduleList.dt = io.DeltaTime;
    frame.moduleList.telemetry.pingMs = g_overlayPingMs;
    frame.moduleList.telemetry.fps = (int)(io.Framerate + 0.5f);
    frame.gtb.hint = cfg.gtbHint.c_str();
    frame.gtb.preview = cfg.gtbPreview.c_str();
    frame.gtb.count = cfg.gtbCount;
    frame.gtb.winW = (int)io.DisplaySize.x;
    frame.gtb.winH = (int)io.DisplaySize.y;

    static thread_local aoko::ui::ModuleList moduleList;
    aoko::ui::HudModuleListResult result;
    aoko::ui::DrawHudFrame(fg, frame, moduleList, &result);
    if (result.updated) {
        g_moduleListBaseWidth = result.baseWidth;
        g_moduleListBaseHeight = result.baseHeight;
    }
}

// Overlay-only latency probe: reads the local tab-list entry once per second.
// Runs on the JNI worker and never mutates gameplay state.
static int UpdateOverlayPingLegacy(JNIEnv* env, jobject player) {
    static DWORD nextProbeMs = 0;
    jmethodID getPlayerInfo = nullptr;
    jmethodID getResponseTime = nullptr;

    const DWORD now = GetTickCount();
    if (now < nextProbeMs) return g_overlayPingMs;
    nextProbeMs = now + 1000;

    if (!env || !g_mcInstance || !player) {
        g_overlayPingMs = -1;
        return g_overlayPingMs;
    }
    if (env->PushLocalFrame(20) < 0) return g_overlayPingMs;

    // Resolve locally so the probe never races the Nick Hider path on the shared
    // g_legacyMcGetNetHandlerMethod cache.
    jmethodID getNetHandler = nullptr;
    jclass mcCls = env->GetObjectClass(g_mcInstance);
    if (mcCls) {
        lc::EnsureMethodID(env, mcCls, &getNetHandler, {"getNetHandler", "func_147114_u"}, "()Lnet/minecraft/client/network/NetHandlerPlayClient;");
        env->DeleteLocalRef(mcCls);
    }
    if (!getNetHandler) {
        env->PopLocalFrame(nullptr);
        return g_overlayPingMs;
    }

    jobject netHandler = env->CallObjectMethod(g_mcInstance, getNetHandler);
    if (env->ExceptionCheck()) { env->ExceptionClear(); netHandler = nullptr; }
    if (!netHandler) {
        g_overlayPingMs = -1;
        env->PopLocalFrame(nullptr);
        return g_overlayPingMs;
    }

    jclass nhCls = env->GetObjectClass(netHandler);
    lc::EnsureMethodID(env, nhCls, &getPlayerInfo,
        {"getPlayerInfo", "func_175104_a"}, "(Ljava/lang/String;)Lnet/minecraft/client/network/NetworkPlayerInfo;");
    if (nhCls) env->DeleteLocalRef(nhCls);

    const std::string stableName = GetStablePlayerName(env, player);
    std::vector<std::string> lookupNames;
    if (!stableName.empty()) lookupNames.push_back(stableName);
    {
        LockGuard lk(g_configMutex);
        if (g_config.nickHiderEnabled && !g_config.nickHiderAlias.empty() &&
            g_config.nickHiderAlias != stableName) {
            lookupNames.push_back(g_config.nickHiderAlias);
        }
    }
    if (!getPlayerInfo || lookupNames.empty()) {
        env->DeleteLocalRef(netHandler);
        env->PopLocalFrame(nullptr);
        return g_overlayPingMs;
    }

    jobject info = nullptr;
    for (size_t i = 0; i < lookupNames.size() && !info; ++i) {
        jstring jname = env->NewStringUTF(lookupNames[i].c_str());
        info = jname ? env->CallObjectMethod(netHandler, getPlayerInfo, jname) : nullptr;
        if (env->ExceptionCheck()) { env->ExceptionClear(); info = nullptr; }
        if (jname) env->DeleteLocalRef(jname);
    }
    env->DeleteLocalRef(netHandler);
    if (!info) {
        env->PopLocalFrame(nullptr);
        return g_overlayPingMs;
    }

    jclass infoCls = env->GetObjectClass(info);
    lc::EnsureMethodID(env, infoCls, &getResponseTime, {"getResponseTime", "func_178853_c"}, "()I");
    if (infoCls) env->DeleteLocalRef(infoCls);

    if (getResponseTime) {
        jint ping = env->CallIntMethod(info, getResponseTime);
        if (env->ExceptionCheck()) {
            env->ExceptionClear();
        } else if (ping >= 0 && ping <= 9999) {
            g_overlayPingMs = (int)ping;
        }
    }
    env->DeleteLocalRef(info);
    env->PopLocalFrame(nullptr);
    return g_overlayPingMs;
}

// ===================== NAMETAGS =====================
struct LegoVec3 { double x, y, z; };

static float MatrixMagnitude(const Matrix4x4& m) {
    float sum = 0.0f;
    for (int i = 0; i < 16; i++) sum += std::fabs(m.m[i]);
    return sum;
}

static bool MatrixProjectionUsable(const Matrix4x4& view, const Matrix4x4& proj) {
    return MatrixMagnitude(view) > 0.0001f && MatrixMagnitude(proj) > 0.0001f;
}

static bool IsLikelyUiOrthoMatrix(const Matrix4x4& view, const Matrix4x4& proj) {
    // Typical UI ortho signatures:
    // - view stays identity-ish
    // - projection has tiny scale terms (~2/w and ~2/h), m[15] ~= 1, m[11] ~= 0
    bool identityView =
        std::fabs(view.m[0] - 1.0f) < 0.02f &&
        std::fabs(view.m[5] - 1.0f) < 0.02f &&
        std::fabs(view.m[10] - 1.0f) < 0.02f &&
        std::fabs(view.m[15] - 1.0f) < 0.02f;
    bool orthoProjection =
        std::fabs(proj.m[15] - 1.0f) < 0.02f &&
        std::fabs(proj.m[11]) < 0.02f &&
        std::fabs(proj.m[0]) > 0.0001f && std::fabs(proj.m[0]) < 0.02f &&
        std::fabs(proj.m[5]) > 0.0001f && std::fabs(proj.m[5]) < 0.02f;
    return identityView && orthoProjection;
}

static void CaptureCurrentRenderMatrices() {
    Matrix4x4 model = {0};
    Matrix4x4 proj = {0};
    glGetFloatv(GL_MODELVIEW_MATRIX, model.m);
    glGetFloatv(GL_PROJECTION_MATRIX, proj.m);

    if (MatrixProjectionUsable(model, proj)) {
        g_lastCapturedModelView = model;
        g_lastCapturedProjection = proj;
        g_hasCapturedRenderMatrices = true;
    }
}

static bool TryUseCapturedRenderMatrices(Matrix4x4& view, Matrix4x4& proj) {
    if (!g_hasCapturedRenderMatrices) return false;
    if (!MatrixProjectionUsable(g_lastCapturedModelView, g_lastCapturedProjection)) return false;
    view = g_lastCapturedModelView;
    proj = g_lastCapturedProjection;
    return true;
}

Matrix4x4 GetMatrix(JNIEnv* env, jfieldID field) {
    Matrix4x4 m = {0};
    if (!env || !g_activeRenderInfoClass || !field) return m;
    
    jobject floatBuffer = env->GetStaticObjectField(g_activeRenderInfoClass, field);
    if (!floatBuffer) return m;

    // Fast path: direct buffer address or array region copy (1 JNI call or memcpy).
    // Falls back to CallFloatMethod×16 only if both fast paths fail.
    if (!ReadFloatBuffer16(env, floatBuffer, m.m, g_floatBufferGet)) {
        env->DeleteLocalRef(floatBuffer);
        Matrix4x4 zero = {0};
        return zero;
    }
    
    env->DeleteLocalRef(floatBuffer);
    return m;
}

static BgCamState18 SnapshotBgCam18() {
    LockGuard lk(g_bgCamMutex18);
    return g_bgCamState18;
}

static void RefreshOverlayCameraFromClientThread18(JNIEnv* env) {
    if (!env || !g_mcInstance) return;

    float pt = 1.0f;
    bool gotPt = false;
    if (g_timerField && g_renderPartialTicksField) {
        jobject timer = env->GetObjectField(g_mcInstance, g_timerField);
        if (env->ExceptionCheck()) { env->ExceptionClear(); timer = nullptr; }
        if (timer) {
            float readPt = env->GetFloatField(timer, g_renderPartialTicksField);
            if (env->ExceptionCheck()) env->ExceptionClear();
            else if (std::isfinite(readPt) && readPt >= 0.0f && readPt <= 1.0f) {
                pt = readPt;
                gotPt = true;
            }
            env->DeleteLocalRef(timer);
        }
    }

    double camX = 0.0, camY = 0.0, camZ = 0.0;
    bool gotCam = false;
    if (g_renderManagerField && g_viewerPosXField && g_viewerPosYField && g_viewerPosZField) {
        jobject rm = env->GetObjectField(g_mcInstance, g_renderManagerField);
        if (env->ExceptionCheck()) { env->ExceptionClear(); rm = nullptr; }
        if (rm) {
            double cx = env->GetDoubleField(rm, g_viewerPosXField);
            double cy = env->GetDoubleField(rm, g_viewerPosYField);
            double cz = env->GetDoubleField(rm, g_viewerPosZField);
            if (env->ExceptionCheck()) {
                env->ExceptionClear();
            } else if (std::isfinite(cx) && std::isfinite(cy) && std::isfinite(cz)) {
                camX = cx;
                camY = cy;
                camZ = cz;
                gotCam = true;
            }
            env->DeleteLocalRef(rm);
        }
    }
    float yaw = 0.0f, pitch = 0.0f;
    bool gotYaw = false, gotPitch = false;
    if (g_thePlayerField) {
        jobject player = env->GetObjectField(g_mcInstance, g_thePlayerField);
        if (env->ExceptionCheck()) { env->ExceptionClear(); player = nullptr; }
        if (player) {
            if (!gotCam && g_posXField && g_posYField && g_posZField) {
                double ex = env->GetDoubleField(player, g_posXField);
                double ey = env->GetDoubleField(player, g_posYField);
                double ez = env->GetDoubleField(player, g_posZField);
                double lx = g_lastTickPosXField ? env->GetDoubleField(player, g_lastTickPosXField) : ex;
                double ly = g_lastTickPosYField ? env->GetDoubleField(player, g_lastTickPosYField) : ey;
                double lz = g_lastTickPosZField ? env->GetDoubleField(player, g_lastTickPosZField) : ez;
                if (env->ExceptionCheck()) {
                    env->ExceptionClear();
                } else {
                    const double dx = ex - lx;
                    const double dy = ey - ly;
                    const double dz = ez - lz;
                    const bool interp = gotPt && (dx * dx + dy * dy + dz * dz <= 64.0);
                    const double t = interp ? (double)pt : 1.0;
                    double cx = lx + dx * t;
                    double cy = ly + dy * t + 1.62;
                    double cz = lz + dz * t;
                    if (std::isfinite(cx) && std::isfinite(cy) && std::isfinite(cz)) {
                        camX = cx;
                        camY = cy;
                        camZ = cz;
                        gotCam = true;
                    }
                }
            }
            if (g_rotationYawField) {
                float y = env->GetFloatField(player, g_rotationYawField);
                if (env->ExceptionCheck()) env->ExceptionClear();
                else if (std::isfinite(y)) { yaw = y; gotYaw = true; }
            }
            if (g_rotationPitchField) {
                float p = env->GetFloatField(player, g_rotationPitchField);
                if (env->ExceptionCheck()) env->ExceptionClear();
                else if (std::isfinite(p)) { pitch = p; gotPitch = true; }
            }
            env->DeleteLocalRef(player);
        }
    }
    // Merge only the fields refreshed on this frame so ReadCameraState18 updates
    // to fov/view/proj/matsOk are never overwritten.
    LockGuard lk(g_bgCamMutex18);
    if (gotPt) g_bgCamState18.partialTicks = pt;
    if (gotCam) {
        g_bgCamState18.camX = camX;
        g_bgCamState18.camY = camY;
        g_bgCamState18.camZ = camZ;
        g_bgCamState18.camFound = true;
    }
    if (gotYaw) g_bgCamState18.yaw = yaw;
    if (gotPitch) g_bgCamState18.pitch = pitch;
    g_bgCamState18.hasHookFrame = false;
    g_bgCamState18.hasTickId = false;
    g_bgCamState18.tickId = 0;
}

static BgCamState18 SnapshotOverlayCamera18() {
    lc::RenderFrameSnapshot rf;
    const uint64_t epoch = g_renderWorldEpoch18.load(std::memory_order_acquire);
    const ULONGLONG rfLast = lc::render_frame::LastFrameMs();
    const bool rfFresh = lc::render_frame::IsHookActive() && rfLast != 0 &&
        (GetTickCount64() - rfLast <= 250);
    if (rfFresh && lc::render_frame::ReadLatest(rf) &&
        (rf.worldId == 0 || rf.worldId == epoch) &&
        lc::FrameSource(rf.flags) != lc::WorkerFallback) {
        BgCamState18 cam = {};
        cam.camX = rf.camX;
        cam.camY = rf.camY;
        cam.camZ = rf.camZ;
        cam.yaw = rf.yaw;
        cam.pitch = rf.pitch;
        cam.fov = rf.fov > 1.0f ? rf.fov : 70.0f;
        cam.partialTicks = lc::ClampPartialTicks(rf.partialTicks);
        cam.tickId = rf.tickId;
        cam.hasTickId = lc::FrameHasTickId(rf.flags);
        cam.hasHookFrame = true;
        cam.camFound = true;
        if (lc::FrameHasMatrix(rf.flags)) {
            std::memset(cam.view.m, 0, sizeof(cam.view.m));
            cam.view.m[0] = cam.view.m[5] = cam.view.m[10] = cam.view.m[15] = 1.0f;
            std::memcpy(cam.proj.m, rf.viewProj, sizeof(cam.proj.m));
            cam.matsOk = true;
        }
        return cam;
    }
    BgCamState18 cam = SnapshotBgCam18();
    Matrix4x4 view = {}, proj = {};
    if (TryUseCapturedRenderMatrices(view, proj) && !IsLikelyUiOrthoMatrix(view, proj)) {
        cam.view = view;
        cam.proj = proj;
        cam.matsOk = true;
    }
    return cam;
}

static void ReadCameraState18(JNIEnv* env) {
    if (!env || !g_mcInstance) return;
    BgCamState18 cs = {};
    cs.fov = 70.0f;

    TryResolvePlayerCoreMappings(env);
    TryResolveRenderMappings(env, false);

    if (g_renderManagerField && g_viewerPosXField && g_viewerPosYField && g_viewerPosZField) {
        jobject rm = env->GetObjectField(g_mcInstance, g_renderManagerField);
        if (env->ExceptionCheck()) { env->ExceptionClear(); rm = nullptr; }
        if (rm) {
            cs.camX = env->GetDoubleField(rm, g_viewerPosXField);
            cs.camY = env->GetDoubleField(rm, g_viewerPosYField);
            cs.camZ = env->GetDoubleField(rm, g_viewerPosZField);
            if (env->ExceptionCheck()) {
                env->ExceptionClear();
            } else {
                cs.camFound = std::isfinite(cs.camX) && std::isfinite(cs.camY) && std::isfinite(cs.camZ);
            }
            env->DeleteLocalRef(rm);
        }
    }
    if (!cs.camFound && g_thePlayerField && g_posXField && g_posYField && g_posZField) {
        jobject player = env->GetObjectField(g_mcInstance, g_thePlayerField);
        if (env->ExceptionCheck()) { env->ExceptionClear(); player = nullptr; }
        if (player) {
            cs.camX = env->GetDoubleField(player, g_posXField);
            cs.camY = env->GetDoubleField(player, g_posYField) + 1.62;
            cs.camZ = env->GetDoubleField(player, g_posZField);
            if (!env->ExceptionCheck() && std::isfinite(cs.camX) && std::isfinite(cs.camY) && std::isfinite(cs.camZ))
                cs.camFound = true;
            else if (env->ExceptionCheck()) env->ExceptionClear();
            env->DeleteLocalRef(player);
        }
    }

    jobject viewObj = nullptr;
    if (g_renderViewEntityField) {
        viewObj = env->GetObjectField(g_mcInstance, g_renderViewEntityField);
        if (env->ExceptionCheck()) { env->ExceptionClear(); viewObj = nullptr; }
    }
    if (!viewObj && g_thePlayerField) {
        viewObj = env->GetObjectField(g_mcInstance, g_thePlayerField);
        if (env->ExceptionCheck()) { env->ExceptionClear(); viewObj = nullptr; }
    }
    if (viewObj) {
        if (g_rotationYawField) {
            cs.yaw = env->GetFloatField(viewObj, g_rotationYawField);
            if (env->ExceptionCheck()) { env->ExceptionClear(); cs.yaw = 0.0f; }
        }
        if (g_rotationPitchField) {
            cs.pitch = env->GetFloatField(viewObj, g_rotationPitchField);
            if (env->ExceptionCheck()) { env->ExceptionClear(); cs.pitch = 0.0f; }
        }
        env->DeleteLocalRef(viewObj);
    }
    if (g_gameSettingsField && g_fovSettingField) {
        jobject gs = env->GetObjectField(g_mcInstance, g_gameSettingsField);
        if (env->ExceptionCheck()) { env->ExceptionClear(); gs = nullptr; }
        if (gs) {
            float fov = env->GetFloatField(gs, g_fovSettingField);
            if (!env->ExceptionCheck() && fov >= 10.0f && fov <= 170.0f) cs.fov = fov;
            else if (env->ExceptionCheck()) env->ExceptionClear();
            env->DeleteLocalRef(gs);
        }
    }

    if (g_activeRenderInfoClass && g_modelViewField && g_projectionField) {
        Matrix4x4 view = GetMatrix(env, g_modelViewField);
        Matrix4x4 proj = GetMatrix(env, g_projectionField);
        if (MatrixProjectionUsable(view, proj) && !IsLikelyUiOrthoMatrix(view, proj)) {
            cs.view = view;
            cs.proj = proj;
            cs.matsOk = true;
        }
    }

    {
        LockGuard lk(g_bgCamMutex18);
        cs.partialTicks = g_bgCamState18.partialTicks;
        g_bgCamState18 = cs;
    }
    if (cs.camFound) {
        const bool rfActive = lc::render_frame::IsHookActive();
        const ULONGLONG rfLast = lc::render_frame::LastFrameMs();
        if (!rfActive || rfLast == 0 || (GetTickCount64() - rfLast > 250)) {
            lc::RenderFrameSnapshot fb;
            std::memset(&fb, 0, sizeof(fb));
            if (cs.matsOk) lc::Multiply4x4(cs.proj.m, cs.view.m, fb.viewProj);
            fb.camX = cs.camX; fb.camY = cs.camY; fb.camZ = cs.camZ;
            fb.partialTicks = lc::ClampPartialTicks(cs.partialTicks);
            fb.yaw = cs.yaw; fb.pitch = cs.pitch; fb.fov = cs.fov;
            fb.worldId = g_renderWorldEpoch18.load(std::memory_order_acquire);
            fb.flags = lc::MakeFrameFlags(lc::WorkerFallback, cs.matsOk);
            lc::render_frame::PublishFallback(fb);
        }
    }
}

bool WorldToScreen(const double x, const double y, const double z, const Matrix4x4& view, const Matrix4x4& proj, int w, int h, float& outX, float& outY) {
    // The 1.8.9 projection accumulates view space in double, 26.x in float.
    return lc::ProjectPointToViewport<double>(x, y, z, view, proj, w, h, 0.02f, &outX, &outY);
}
static void ClearLegacyOverlayPlayers() {
    {
        LockGuard lk(g_overlayPlayersMutex18);
        g_overlayPlayers18.clear();
        g_playerTickStamps18.clear();
    }
    { LockGuard lk(g_closestPlayerMutex18); g_closestPlayerDraw18 = ClosestPlayerDrawSnapshot18(); }
    { LockGuard lk(g_legacyTntMutex); g_legacyTntRecords.clear(); }
}

// ── Display-side health (Closest Player / Nametags) ─────────────────────────
// The entity health field stays raw for combat/target logic; these helpers only
// read the public display health from the below-name objective or the player's
// scoreboard team/display label.
static jmethodID g_displayHealthWorldGetScoreboard18 = nullptr;
static jclass g_displayHealthScoreboardClass18 = nullptr;
static jclass g_displayHealthObjectiveClass18 = nullptr;
static jclass g_displayHealthScoreClass18 = nullptr;
static jclass g_displayHealthCriteriaClass18 = nullptr;
static jmethodID g_displayHealthGetObjectiveInSlot18 = nullptr;
static jmethodID g_displayHealthEntityHasObjective18 = nullptr;
static jmethodID g_displayHealthGetValueFromObjective18 = nullptr;
static jmethodID g_displayHealthObjectiveGetName18 = nullptr;
static jmethodID g_displayHealthObjectiveGetCriteria18 = nullptr;
static jmethodID g_displayHealthObjectiveGetDisplayName18 = nullptr;
static jmethodID g_displayHealthCriteriaGetName18 = nullptr;
static jmethodID g_displayHealthScoreGetPoints18 = nullptr;
static jmethodID g_displayHealthEntityGetDisplayName18 = nullptr;
static jmethodID g_displayHealthEntityGetCustomName18 = nullptr;
static jclass g_displayHealthEntityPlayerClass18 = nullptr;
static DWORD g_displayHealthHoloNextMs18 = 0;
static DWORD g_displayHealthNextResolveMs18 = 0;
static Mutex g_displayHealthStateMutex18;
static aoko::display_health::RawHealthTrust g_rawHealthTrust18;
static std::string g_displayHealthLastSlotSummary18;
static DWORD g_displayHealthMissLogMs18 = 0;

struct DisplayHealthHologram18 {
    double x, y, z;
    std::string text;
};
static std::vector<DisplayHealthHologram18> g_displayHealthHoloCache18;

static void ResetDisplayHealthRuntimeState18() {
    LockGuard lk(g_displayHealthStateMutex18);
    g_rawHealthTrust18.reset();
    g_displayHealthHoloCache18.clear();
    g_displayHealthHoloNextMs18 = 0;
    g_displayHealthLastSlotSummary18.clear();
    g_displayHealthMissLogMs18 = 0;
}

static std::string DisplayHealthReadJavaString18(JNIEnv* env, jstring js) {
    if (!env || !js) return "";
    std::string out;
    const char* chars = env->GetStringUTFChars(js, nullptr);
    if (chars) {
        out = chars;
        env->ReleaseStringUTFChars(js, chars);
    }
    env->DeleteLocalRef(js);
    return out;
}

static jclass LoadDisplayHealthClass18(JNIEnv* env, jobject gcl,
                                       const char* dotted, const char* slashed,
                                       const char* obf) {
    jclass c = nullptr;
    if (gcl) c = LoadClassWithLoader(env, gcl, dotted);
    if (env->ExceptionCheck()) { env->ExceptionClear(); c = nullptr; }
    if (!c) c = lc::FindClass(env, slashed);
    if (env->ExceptionCheck()) { env->ExceptionClear(); c = nullptr; }
    if (!c && gcl && obf) c = LoadClassWithLoader(env, gcl, obf);
    if (env->ExceptionCheck()) { env->ExceptionClear(); c = nullptr; }
    if (!c && obf) {
        c = env->FindClass(obf);
        if (env->ExceptionCheck()) { env->ExceptionClear(); c = nullptr; }
    }
    return c;
}

static bool EnsureDisplayHealthMappings18(JNIEnv* env, jobject worldObj) {
    if (!env || !worldObj) return false;
    const DWORD now = GetTickCount();
    if (g_displayHealthNextResolveMs18 != 0 &&
        static_cast<LONG>(now - g_displayHealthNextResolveMs18) < 0) {
        return false;
    }
    jobject gcl = EnsureGameClassLoader(env);
    if (!g_displayHealthScoreboardClass18) {
        jclass c = LoadDisplayHealthClass18(env, gcl,
            "net.minecraft.scoreboard.Scoreboard", "net/minecraft/scoreboard/Scoreboard", "auo");
        if (c) {
            g_displayHealthScoreboardClass18 = (jclass)env->NewGlobalRef(c);
            env->DeleteLocalRef(c);
        }
    }
    if (!g_displayHealthObjectiveClass18) {
        jclass c = LoadDisplayHealthClass18(env, gcl,
            "net.minecraft.scoreboard.ScoreObjective", "net/minecraft/scoreboard/ScoreObjective", "auk");
        if (c) {
            g_displayHealthObjectiveClass18 = (jclass)env->NewGlobalRef(c);
            env->DeleteLocalRef(c);
        }
    }
    if (!g_displayHealthScoreClass18) {
        jclass c = LoadDisplayHealthClass18(env, gcl,
            "net.minecraft.scoreboard.Score", "net/minecraft/scoreboard/Score", "aum");
        if (c) {
            g_displayHealthScoreClass18 = (jclass)env->NewGlobalRef(c);
            env->DeleteLocalRef(c);
        }
    }
    if (!g_displayHealthCriteriaClass18) {
        jclass c = LoadDisplayHealthClass18(env, gcl,
            "net.minecraft.scoreboard.IScoreObjectiveCriteria", "net/minecraft/scoreboard/IScoreObjectiveCriteria", "auu");
        if (c) {
            g_displayHealthCriteriaClass18 = (jclass)env->NewGlobalRef(c);
            env->DeleteLocalRef(c);
        }
    }
    if (!g_displayHealthWorldGetScoreboard18) {
        jclass worldCls = env->GetObjectClass(worldObj);
        if (worldCls) {
            lc::EnsureMethodIDAnySig(env, worldCls, &g_displayHealthWorldGetScoreboard18,
                {"getScoreboard", "func_96441_U", "getWorldScoreboard", "func_175653_ac", "Z", "cp"},
                {"()Lnet/minecraft/scoreboard/Scoreboard;", "()Lauo;"});
            env->DeleteLocalRef(worldCls);
        }
    }
    if (g_displayHealthScoreboardClass18) {
        lc::EnsureMethodIDAnySig(env, g_displayHealthScoreboardClass18, &g_displayHealthGetObjectiveInSlot18,
            {"getObjectiveInDisplaySlot", "func_96539_a", "a"},
            {"(I)Lnet/minecraft/scoreboard/ScoreObjective;", "(I)Lauk;"});
        lc::EnsureMethodIDAnySig(env, g_displayHealthScoreboardClass18, &g_displayHealthEntityHasObjective18,
            {"entityHasObjective", "func_178819_b", "b"},
            {"(Ljava/lang/String;Lnet/minecraft/scoreboard/ScoreObjective;)Z", "(Ljava/lang/String;Lauk;)Z"});
        lc::EnsureMethodIDAnySig(env, g_displayHealthScoreboardClass18, &g_displayHealthGetValueFromObjective18,
            {"getValueFromObjective", "func_96529_a", "c"},
            {"(Ljava/lang/String;Lnet/minecraft/scoreboard/ScoreObjective;)Lnet/minecraft/scoreboard/Score;",
             "(Ljava/lang/String;Lauk;)Laum;"});
    }
    if (g_displayHealthObjectiveClass18) {
        lc::EnsureMethodID(env, g_displayHealthObjectiveClass18, &g_displayHealthObjectiveGetName18,
            {"getName", "func_96679_b", "b"}, "()Ljava/lang/String;");
        lc::EnsureMethodIDAnySig(env, g_displayHealthObjectiveClass18, &g_displayHealthObjectiveGetCriteria18,
            {"getCriteria", "func_96680_c", "c"},
            {"()Lnet/minecraft/scoreboard/IScoreObjectiveCriteria;", "()Lauu;"});
        lc::EnsureMethodID(env, g_displayHealthObjectiveClass18, &g_displayHealthObjectiveGetDisplayName18,
            {"getDisplayName", "func_96678_d", "d"}, "()Ljava/lang/String;");
    }
    if (g_displayHealthCriteriaClass18) {
        lc::EnsureMethodID(env, g_displayHealthCriteriaClass18, &g_displayHealthCriteriaGetName18,
            {"getName", "func_96636_a", "a"}, "()Ljava/lang/String;");
    }
    if (g_displayHealthScoreClass18) {
        lc::EnsureMethodID(env, g_displayHealthScoreClass18, &g_displayHealthScoreGetPoints18,
            {"getScorePoints", "func_96652_c", "c"}, "()I");
    }
    const bool ready = g_displayHealthWorldGetScoreboard18 && g_displayHealthGetObjectiveInSlot18 &&
        g_displayHealthEntityHasObjective18 && g_displayHealthGetValueFromObjective18 &&
        g_displayHealthObjectiveGetCriteria18 && g_displayHealthObjectiveGetDisplayName18 &&
        g_displayHealthCriteriaGetName18 && g_displayHealthScoreGetPoints18;
    if (!ready) g_displayHealthNextResolveMs18 = now + 1000;
    else g_displayHealthNextResolveMs18 = 0;
    return ready;
}

struct DisplayHealthObjective18 {
    jobject scoreboard = nullptr;
    jobject objective = nullptr;
    aoko::display_health::ObjectiveKind kind = aoko::display_health::OBJECTIVE_NONE;
    jobject sidebarObjective = nullptr;
    aoko::display_health::ObjectiveKind sidebarKind = aoko::display_health::OBJECTIVE_NONE;
};

static DisplayHealthObjective18 OpenDisplayHealthObjective18(JNIEnv* env, jobject worldObj) {
    DisplayHealthObjective18 out;
    if (!EnsureDisplayHealthMappings18(env, worldObj)) return out;
    jobject scoreboard = env->CallObjectMethod(worldObj, g_displayHealthWorldGetScoreboard18);
    if (env->ExceptionCheck()) { env->ExceptionClear(); scoreboard = nullptr; }
    if (!scoreboard) return out;

    const jint slots[] = { 2, 0, 1 }; // BELOW_NAME, LIST, then SIDEBAR fallback
    const char* slotNames[] = { "BELOW_NAME", "LIST", "SIDEBAR" };
    std::string slotSummary;
    std::string matchedName, matchedCriteria, matchedDisplay;
    for (int si = 0; si < 3; ++si) {
        jobject objective = env->CallObjectMethod(scoreboard, g_displayHealthGetObjectiveInSlot18, slots[si]);
        if (env->ExceptionCheck()) { env->ExceptionClear(); objective = nullptr; }
        if (!objective) {
            slotSummary += std::string(slotNames[si]) + "=null ";
            continue;
        }
        std::string objectiveName;
        if (g_displayHealthObjectiveGetName18) {
            jstring nameJs = (jstring)env->CallObjectMethod(objective, g_displayHealthObjectiveGetName18);
            if (env->ExceptionCheck()) { env->ExceptionClear(); nameJs = nullptr; }
            objectiveName = DisplayHealthReadJavaString18(env, nameJs);
        }
        std::string criteriaName;
        jobject criteria = env->CallObjectMethod(objective, g_displayHealthObjectiveGetCriteria18);
        if (env->ExceptionCheck()) { env->ExceptionClear(); criteria = nullptr; }
        if (criteria) {
            jstring js = (jstring)env->CallObjectMethod(criteria, g_displayHealthCriteriaGetName18);
            if (env->ExceptionCheck()) { env->ExceptionClear(); js = nullptr; }
            criteriaName = DisplayHealthReadJavaString18(env, js);
            env->DeleteLocalRef(criteria);
        }
        jstring displayNameJs = (jstring)env->CallObjectMethod(objective, g_displayHealthObjectiveGetDisplayName18);
        if (env->ExceptionCheck()) { env->ExceptionClear(); displayNameJs = nullptr; }
        std::string displayName = DisplayHealthReadJavaString18(env, displayNameJs);
        const aoko::display_health::ObjectiveKind kind =
            aoko::display_health::ClassifyHealthObjective(criteriaName, displayName, objectiveName);
        slotSummary += std::string(slotNames[si]) + "={name='" + objectiveName + "',criteria='" +
            criteriaName + "',display='" + displayName + "',kind=" + std::to_string((int)kind) + "} ";
        if (kind != aoko::display_health::OBJECTIVE_NONE) {
            out.scoreboard = scoreboard;
            if (si < 2) {
                out.objective = objective;
                out.kind = kind;
                matchedName = objectiveName;
                matchedCriteria = criteriaName;
                matchedDisplay = displayName;
                break;
            } else {
                out.sidebarObjective = objective;
                out.sidebarKind = kind;
                matchedName = objectiveName;
                matchedCriteria = criteriaName;
                matchedDisplay = displayName;
                break;
            }
        }
        env->DeleteLocalRef(objective);
    }
    if (!out.objective && !out.sidebarObjective) {
        const DWORD now = GetTickCount();
        bool shouldLog = false;
        {
            LockGuard lk(g_displayHealthStateMutex18);
            if (slotSummary != g_displayHealthLastSlotSummary18 || now - g_displayHealthMissLogMs18 >= 5000) {
                g_displayHealthLastSlotSummary18 = slotSummary;
                g_displayHealthMissLogMs18 = now;
                shouldLog = true;
            }
        }
        if (shouldLog) Log("DisplayHealth18: no health objective [" + slotSummary + "]");
        env->DeleteLocalRef(scoreboard);
        return out;
    }
    static DWORD s_dhObjLogMs18 = 0;
    const DWORD dhObjNow18 = GetTickCount();
    if (dhObjNow18 - s_dhObjLogMs18 >= 5000) {
        s_dhObjLogMs18 = dhObjNow18;
        Log(std::string(out.objective ? "DisplayHealth18: objective name='" : "DisplayHealth18: sidebar fallback name='") +
            matchedName + "' criteria='" + matchedCriteria + "' display='" + matchedDisplay +
            "' kind=" + std::to_string((int)(out.objective ? out.kind : out.sidebarKind)));
    }
    return out;
}

static bool ReadDisplayHealthObjectiveScore18(JNIEnv* env, const DisplayHealthObjective18& ctx,
                                              const std::string& playerName, float* hpOut) {
    if (!env || !hpOut || !ctx.scoreboard || !ctx.objective ||
        ctx.kind == aoko::display_health::OBJECTIVE_NONE || playerName.empty()) {
        return false;
    }
    jstring jName = env->NewStringUTF(playerName.c_str());
    if (!jName) return false;
    jboolean has = env->CallBooleanMethod(ctx.scoreboard, g_displayHealthEntityHasObjective18,
                                          jName, ctx.objective);
    if (env->ExceptionCheck()) {
        env->ExceptionClear();
        env->DeleteLocalRef(jName);
        return false;
    }
    if (!has) {
        env->DeleteLocalRef(jName);
        return false;
    }
    jobject score = env->CallObjectMethod(ctx.scoreboard, g_displayHealthGetValueFromObjective18,
                                          jName, ctx.objective);
    env->DeleteLocalRef(jName);
    if (env->ExceptionCheck()) { env->ExceptionClear(); score = nullptr; }
    if (!score) return false;
    jint points = env->CallIntMethod(score, g_displayHealthScoreGetPoints18);
    env->DeleteLocalRef(score);
    if (env->ExceptionCheck()) { env->ExceptionClear(); return false; }
    const aoko::display_health::Result result =
        aoko::display_health::ScoreToHealth(ctx.kind, (int)points);
    if (!result.valid) return false;
    *hpOut = result.hp;
    return true;
}

static std::string ReadDisplayHealthPlayerLabel18(JNIEnv* env, jobject entity) {
    if (!env || !entity) return "";
    if (!g_displayHealthEntityGetDisplayName18) {
        jclass cls = env->GetObjectClass(entity);
        if (cls) {
            lc::EnsureMethodIDAnySig(env, cls, &g_displayHealthEntityGetDisplayName18,
                {"getDisplayName", "func_145748_c_", "f_"},
                {"()Lnet/minecraft/util/IChatComponent;", "()Leu;"});
            env->DeleteLocalRef(cls);
        }
    }
    if (!g_displayHealthEntityGetDisplayName18) return "";
    jobject component = env->CallObjectMethod(entity, g_displayHealthEntityGetDisplayName18);
    if (env->ExceptionCheck()) { env->ExceptionClear(); component = nullptr; }
    if (!component) return "";
    std::string text = ReadLegacyChatText(env, component);
    env->DeleteLocalRef(component);
    return text;
}

static std::string ReadDisplayHealthPlayerCustomName18(JNIEnv* env, jobject entity) {
    if (!env || !entity) return "";
    if (!g_displayHealthEntityGetCustomName18) {
        jclass cls = env->GetObjectClass(entity);
        if (cls) {
            lc::EnsureMethodIDAnySig(env, cls, &g_displayHealthEntityGetCustomName18,
                {"getCustomNameTag", "func_95999_t"}, {"()Ljava/lang/String;"});
            env->DeleteLocalRef(cls);
        }
    }
    if (!g_displayHealthEntityGetCustomName18) return "";
    jstring js = (jstring)env->CallObjectMethod(entity, g_displayHealthEntityGetCustomName18);
    if (env->ExceptionCheck() || !js) {
        if (env->ExceptionCheck()) env->ExceptionClear();
        if (js) env->DeleteLocalRef(js);
        return "";
    }
    std::string out;
    const char* chars = env->GetStringUTFChars(js, nullptr);
    if (chars) {
        out = chars;
        env->ReleaseStringUTFChars(js, chars);
    }
    env->DeleteLocalRef(js);
    return out;
}

struct DisplayHealthAnchor18 {
    double x, y, z;
    bool isSelf;
};

static std::string ReadDisplayHealthTabList18(JNIEnv* env, const std::string& playerName) {
    if (!env || !g_mcInstance || !g_mcClass || playerName.empty()) return "";
    if (!g_legacyMcGetNetHandlerMethod) {
        lc::EnsureMethodID(env, g_mcClass, &g_legacyMcGetNetHandlerMethod,
            {"getNetHandler", "func_147114_u"}, "()Lnet/minecraft/client/network/NetHandlerPlayClient;");
    }
    if (!g_legacyMcGetNetHandlerMethod) return "";
    jobject netHandler = env->CallObjectMethod(g_mcInstance, g_legacyMcGetNetHandlerMethod);
    if (env->ExceptionCheck()) { env->ExceptionClear(); netHandler = nullptr; }
    if (!netHandler) return "";
    if (!g_legacyNetHandlerGetPlayerInfoByNameMethod) {
        jclass netClass = env->GetObjectClass(netHandler);
        if (netClass) {
            lc::EnsureMethodID(env, netClass, &g_legacyNetHandlerGetPlayerInfoByNameMethod,
                {"getPlayerInfo", "func_175104_a"}, "(Ljava/lang/String;)Lnet/minecraft/client/network/NetworkPlayerInfo;");
            env->DeleteLocalRef(netClass);
        }
    }
    if (!g_legacyNetHandlerGetPlayerInfoByNameMethod) {
        env->DeleteLocalRef(netHandler);
        return "";
    }
    jstring jName = env->NewStringUTF(playerName.c_str());
    if (!jName) {
        env->DeleteLocalRef(netHandler);
        return "";
    }
    jobject info = env->CallObjectMethod(netHandler, g_legacyNetHandlerGetPlayerInfoByNameMethod, jName);
    env->DeleteLocalRef(jName);
    env->DeleteLocalRef(netHandler);
    if (env->ExceptionCheck()) { env->ExceptionClear(); info = nullptr; }
    if (!info) return "";
    if (!g_legacyNetworkPlayerInfoDisplayNameField) {
        jclass infoClass = env->GetObjectClass(info);
        if (infoClass) {
            lc::EnsureFieldID(env, infoClass, &g_legacyNetworkPlayerInfoDisplayNameField,
                {"displayName", "field_178872_h"}, "Lnet/minecraft/util/IChatComponent;");
            env->DeleteLocalRef(infoClass);
        }
    }
    std::string text;
    if (g_legacyNetworkPlayerInfoDisplayNameField) {
        jobject component = env->GetObjectField(info, g_legacyNetworkPlayerInfoDisplayNameField);
        if (env->ExceptionCheck()) { env->ExceptionClear(); component = nullptr; }
        if (component) {
            text = ReadLegacyChatText(env, component);
            env->DeleteLocalRef(component);
        }
    }
    env->DeleteLocalRef(info);
    return text;
}

static void CollectDisplayHealthHolograms18(JNIEnv* env, jobject worldObj,
                                            const std::vector<DisplayHealthAnchor18>& anchors,
                                            std::vector<DisplayHealthHologram18>& out) {
    out.clear();
    if (!env || !worldObj || anchors.empty() || !g_loadedEntityListField ||
        !g_listSizeMethod || !g_listGetMethod ||
        !g_posXField || !g_posYField || !g_posZField) {
        return;
    }
    const DWORD now = GetTickCount();
    {
        LockGuard lk(g_displayHealthStateMutex18);
        if (g_displayHealthHoloNextMs18 != 0 &&
            static_cast<LONG>(now - g_displayHealthHoloNextMs18) < 0) {
            out = g_displayHealthHoloCache18;
            return;
        }
    }
    if (!g_displayHealthEntityPlayerClass18) {
        jclass c = nullptr;
        if (g_gameClassLoader) {
            c = LoadClassWithLoader(env, g_gameClassLoader, "net.minecraft.entity.player.EntityPlayer");
        }
        if (!c) c = lc::FindClass(env, "net/minecraft/entity/player/EntityPlayer");
        if (env->ExceptionCheck()) { env->ExceptionClear(); c = nullptr; }
        if (c) {
            g_displayHealthEntityPlayerClass18 = (jclass)env->NewGlobalRef(c);
            env->DeleteLocalRef(c);
        }
    }

    jobject entityList = env->GetObjectField(worldObj, g_loadedEntityListField);
    if (env->ExceptionCheck()) { env->ExceptionClear(); entityList = nullptr; }
    if (!entityList) return;
    jint listLen = env->CallIntMethod(entityList, g_listSizeMethod);
    if (env->ExceptionCheck()) { env->ExceptionClear(); listLen = 0; }
    if (listLen > 512) listLen = 512;
    for (jint i = 0; i < listLen && out.size() < 64; ++i) {
        jobject ent = env->CallObjectMethod(entityList, g_listGetMethod, i);
        if (env->ExceptionCheck()) { env->ExceptionClear(); break; }
        if (!ent) continue;
        bool isPlayer = false;
        if (g_displayHealthEntityPlayerClass18) {
            isPlayer = env->IsInstanceOf(ent, g_displayHealthEntityPlayerClass18) == JNI_TRUE;
            if (env->ExceptionCheck()) { env->ExceptionClear(); isPlayer = false; }
        }
        if (!isPlayer) {
            const double hx = env->GetDoubleField(ent, g_posXField);
            const double hy = env->GetDoubleField(ent, g_posYField);
            const double hz = env->GetDoubleField(ent, g_posZField);
            if (env->ExceptionCheck()) {
                env->ExceptionClear();
            } else if (std::isfinite(hx) && std::isfinite(hy) && std::isfinite(hz)) {
                bool nearAnyPlayer = false;
                for (const auto& a : anchors) {
                    if (a.isSelf) continue;
                    const double dx = hx - a.x;
                    const double dz = hz - a.z;
                    const double dy = hy - a.y;
                    if (dx * dx + dz * dz <= 1.5 * 1.5 && dy >= -0.5 && dy <= 4.0) {
                        nearAnyPlayer = true;
                        break;
                    }
                }
                if (nearAnyPlayer) {
                    const std::string customName = ReadDisplayHealthPlayerCustomName18(env, ent);
                    if (!customName.empty()) {
                        out.push_back({hx, hy, hz, customName});
                    }
                }
            }
        }
        env->DeleteLocalRef(ent);
    }
    env->DeleteLocalRef(entityList);
    // Unconditional 500 ms cooldown regardless of whether holograms were found.
    LockGuard lk(g_displayHealthStateMutex18);
    g_displayHealthHoloCache18 = out;
    g_displayHealthHoloNextMs18 = now + 500;
}

static bool MatchDisplayHealthHologram18(const std::vector<DisplayHealthHologram18>& holograms,
                                         const std::vector<DisplayHealthAnchor18>& anchors,
                                         double px, double py, double pz,
                                         const std::string& playerName,
                                         float* hpOut, std::string* sampleTextOut = nullptr) {
    if (!hpOut || holograms.empty()) return false;
    double bestHorizSq = 0.75 * 0.75;
    float bestHp = 0.0f;
    std::string bestText;
    bool found = false;
    for (const auto& h : holograms) {
        const double dx = h.x - px;
        const double dz = h.z - pz;
        const double dy = h.y - py;
        const double horizSq = dx * dx + dz * dz;
        if (horizSq > bestHorizSq || dy < -0.2 || dy > 3.6) continue;
        bool closerToOther = false;
        for (const auto& a : anchors) {
            if (std::fabs(a.x - px) < 1e-4 && std::fabs(a.y - py) < 1e-4 && std::fabs(a.z - pz) < 1e-4) continue;
            const double odx = h.x - a.x;
            const double odz = h.z - a.z;
            const double ody = h.y - a.y;
            if (ody >= -0.2 && ody <= 3.6 && odx * odx + odz * odz + 0.01 < horizSq) {
                closerToOther = true;
                break;
            }
        }
        if (closerToOther) continue;
        const aoko::display_health::Result parsed =
            aoko::display_health::ParseHologramHealthText(h.text, playerName);
        if (parsed.valid) {
            bestHorizSq = horizSq;
            bestHp = parsed.hp;
            bestText = h.text;
            found = true;
        } else if (!found && sampleTextOut && sampleTextOut->empty()) {
            *sampleTextOut = h.text;
        }
    }
    if (found) {
        *hpOut = bestHp;
        if (sampleTextOut) *sampleTextOut = bestText;
    }
    return found;
}

static void UpdatePlayerListOverlayLegacy(JNIEnv* env, const Config& config) {
    TRACE_PATH("enter");
    static bool warnedMissingMappings = false;
    bool showHeldItem = config.nametagShowHeldItem;
    // Hide vanilla tags belongs to the Nametags module: disabling Nametags must
    // restore the scoreboard even if the Hide vanilla tags checkbox stays on.
    bool hideVanillaTags = config.nametags && config.nametagHideVanilla;
    bool nametagsEnabled = config.nametags;
    bool nickHiderEnabled = config.nickHiderEnabled;
    bool fightStatusEnabled = config.fightStatus;
    std::string nickHiderAlias = config.nickHiderAlias;
    bool suppressionActive = false;
    {
        LockGuard lk(g_legacyNametagSuppressionMutex);
        suppressionActive = g_legacyNametagSuppressionActive ||
            g_legacyNametagSuppressionScoreboard != nullptr;
    }
    bool entityTelemetryNeeded = config.nametags || config.nickHiderEnabled ||
        config.hitParticles || config.closestPlayerInfo || config.aimAssist || config.fightStatus ||
        config.fireballWarning || lc::NeedsPlayerOverlays(config) ||
        hideVanillaTags || suppressionActive;
    TRACE_BRANCH("entityTelemetryNeeded", entityTelemetryNeeded);
    if (!entityTelemetryNeeded) {
        ResetFightStatusState18();
        ClearLegacyOverlayPlayers();
        return;
    }
    const int nametagRange = lc::ClampOverlayChunkRange(config.nametagRange);
    const bool showArmor = config.nametagShowArmor;

    bool mappedReady = (g_mapped && g_mcInstance);
    TRACE_BRANCH("mappedReady", mappedReady);
    if (!mappedReady) {
        if (fightStatusEnabled) ResetFightStatusState18();
        ClearLegacyOverlayPlayers();
        return;
    }
    if (!env) {
        if (fightStatusEnabled) ResetFightStatusState18();
        ClearLegacyOverlayPlayers();
        return;
    }

    TryResolveScreenFieldDirect(env);
    TryResolvePlayerCoreMappings(env);
    TryResolveWorldMappings(env);
    TryResolveRenderMappings(env, false);

    if (!g_theWorldField || !g_listSizeMethod || !g_listGetMethod ||
        !g_thePlayerField || !g_posXField || !g_posYField || !g_posZField) {
        TRACE_PATH("missing-core-player-mappings");
        if (!warnedMissingMappings) {
            warnedMissingMappings = true;
            Log("Nametags missing core/player mappings.");
        }
        if (fightStatusEnabled) ResetFightStatusState18();
        ClearLegacyOverlayPlayers();
        return;
    }

    if (!g_playerEntitiesField) {
        TRACE_PATH("missing-world-entity-mappings");
        if (!warnedMissingMappings) {
            warnedMissingMappings = true;
            Log("Nametags waiting for JNI world mappings.");
        }
        if (fightStatusEnabled) ResetFightStatusState18();
        ClearLegacyOverlayPlayers();
        return;
    }

    warnedMissingMappings = false;
    if (env->ExceptionCheck()) { env->ExceptionClear(); return; }
    if (env->PushLocalFrame(256) < 0) {
        env->ExceptionClear();
        return;
    }

    float pt = 1.0f;
    if (g_timerField && g_renderPartialTicksField) {
        jobject timer = env->GetObjectField(g_mcInstance, g_timerField);
        if (timer) {
            pt = env->GetFloatField(timer, g_renderPartialTicksField);
            env->DeleteLocalRef(timer);
        }
    }

    jobject world = env->GetObjectField(g_mcInstance, g_theWorldField);
    if (!world) {
        if (fightStatusEnabled) ResetFightStatusState18();
        if (LegacyNametagSuppressionHasState()) {
            ResetLegacyNametagSuppressionState(env, "world-null");
        }
        ClearLegacyOverlayPlayers();
        env->PopLocalFrame(nullptr);
        return;
    }
    TrackLegacySuppressionWorldContext(env, world);
    {
        LockGuard lk(g_legacyNametagSuppressionMutex);
        suppressionActive = g_legacyNametagSuppressionActive;
    }

    jobject startList = env->GetObjectField(world, g_playerEntitiesField);
    if (!startList) {
        if (fightStatusEnabled) ResetFightStatusState18();
        ClearLegacyOverlayPlayers();
        env->PopLocalFrame(nullptr);
        return;
    }

    int size = env->CallIntMethod(startList, g_listSizeMethod);
    if (env->ExceptionCheck()) {
        env->ExceptionClear();
        if (fightStatusEnabled) ResetFightStatusState18();
        ClearLegacyOverlayPlayers();
        env->PopLocalFrame(nullptr);
        return;
    }

    bool guiOpen = false;
    if (g_currentScreenField) {
        jobject currentScreen = env->GetObjectField(g_mcInstance, g_currentScreenField);
        if (currentScreen) {
            guiOpen = true;
            env->DeleteLocalRef(currentScreen);
        }
    }

    constexpr int kEntityJsonCap = 20;
    // `aimAssist` is in this list because it consumes the entity telemetry this loop
    // produces: without it the loop stops after the first kEntityJsonCap entities in
    // world-list order, so on a populated server the entity the crosshair is over is
    // routinely missing from `entities` and aim assist has nothing to steer towards.
    const int entityProcessCap = (fightStatusEnabled || config.hitParticles || config.closestPlayerInfo ||
        config.fireballWarning || lc::NeedsPlayerOverlays(config) ||
        config.aimAssist ||
        hideVanillaTags || suppressionActive || nametagsEnabled)
        ? (std::max)(1, size)
        : kEntityJsonCap;

    jobject player = env->GetObjectField(g_mcInstance, g_thePlayerField);
    if (player && (fightStatusEnabled || config.hitParticles ||
                   (config.closestPlayerInfo && config.closestPlayerMode == 1)))
        EnsureVelocityMappings(env, player);
    const std::string localAccountName = !g_nickHiderOriginalProfileName.empty()
        ? g_nickHiderOriginalProfileName
        : (player ? GetStablePlayerName(env, player) : "");

    float fallbackYaw = 0.0f;
    double localPX = 0.0, localPY = 0.0, localPZ = 0.0;
    bool haveLocalPos = false;
    FightStatusLocalSample18 fightSelf;
    static thread_local std::vector<FightStatusCandidate18> fightCandidates;
    fightCandidates.clear();
    if (fightStatusEnabled &&
        fightCandidates.capacity() < static_cast<size_t>((std::max)(0, size))) {
        fightCandidates.reserve(static_cast<size_t>((std::max)(0, size)));
    }
    ClosestPlayerDrawSnapshot18 closestSnap;
    double closestPlayerDistance = 99999.0;
    std::vector<OverlayPlayer18> localPlayers;
    localPlayers.reserve((size_t)(std::max)(0, size));
    int count = 0;
    const DWORD scanSampleMs = GetTickCount();
    {
        LockGuard lk(g_overlayPlayersMutex18);
        for (auto it = g_playerTickStamps18.begin(); it != g_playerTickStamps18.end(); ) {
            if ((DWORD)(scanSampleMs - it->second.lastSeenMs) > 5000)
                it = g_playerTickStamps18.erase(it);
            else
                ++it;
        }
    }
    int32_t scanWorldTick = 0;
    bool scanHasWorldTick = false;

    if (player) {
        if (!g_overlayTickField18 && !g_overlayTickAttempted18) {
            jclass pCls = env->GetObjectClass(player);
            if (pCls) {
                g_overlayTickAttempted18 = true;
                lc::EnsureFieldID(env, pCls, &g_overlayTickField18,
                    {"ticksExisted", "field_70173_aa"}, "I");
                env->DeleteLocalRef(pCls);
            }
            if (env->ExceptionCheck()) env->ExceptionClear();
        }
        if (g_overlayTickField18) {
            const jint tick = env->GetIntField(player, g_overlayTickField18);
            if (!env->ExceptionCheck()) {
                scanWorldTick = static_cast<int32_t>(tick);
                scanHasWorldTick = true;
            } else {
                env->ExceptionClear();
            }
        }
        localPX = env->GetDoubleField(player, g_posXField);
        localPY = env->GetDoubleField(player, g_posYField);
        localPZ = env->GetDoubleField(player, g_posZField);
        haveLocalPos = true;
        if (fightStatusEnabled && g_getHealthMethod) {
            float selfHealth = env->CallFloatMethod(player, g_getHealthMethod);
            if (!env->ExceptionCheck() && fightstatus::IsFinite(selfHealth)) {
                float selfAbsorption = 0.0f;
                if (g_getAbsorptionAmountMethod) {
                    selfAbsorption = env->CallFloatMethod(player, g_getAbsorptionAmountMethod);
                    if (env->ExceptionCheck() || !fightstatus::IsFinite(selfAbsorption)) {
                        if (env->ExceptionCheck()) env->ExceptionClear();
                        selfAbsorption = 0.0f;
                    }
                }
                fightstatus::ArmorProfile selfArmor;
                if (g_getTotalArmorValueMethod) {
                    int armor = env->CallIntMethod(player, g_getTotalArmorValueMethod);
                    if (env->ExceptionCheck()) env->ExceptionClear();
                    else selfArmor = fightstatus::ArmorProfile::Legacy((float)armor);
                }
                fightSelf.telemetry = fightstatus::CombatantTelemetry(
                    selfHealth, selfAbsorption, selfArmor, (std::max)(20.0f, selfHealth));
            } else if (env->ExceptionCheck()) {
                env->ExceptionClear();
            }
        }
        if (fightStatusEnabled && g_hurtTimeField) {
            fightSelf.hurtTime = env->GetIntField(player, g_hurtTimeField);
            if (env->ExceptionCheck()) env->ExceptionClear();
            else fightSelf.hurtTimeAvailable = true;
        }
        if (g_rotationYawField) {
            fallbackYaw = env->GetFloatField(player, g_rotationYawField);
            if (env->ExceptionCheck()) { env->ExceptionClear(); fallbackYaw = 0.0f; }
        }
    }
    if (!haveLocalPos) {
        if (fightStatusEnabled) ResetFightStatusState18();
        ClearLegacyOverlayPlayers();
        env->PopLocalFrame(nullptr);
        return;
    }

    auto visualScan = g_visuals.begin(env, g_mcInstance, player, false,
        g_objectMouseOverField, g_entityHitField, nullptr,
        config.closestPlayerInfo && config.closestPlayerMode == 2);
    const bool needDisplayHealth =
        config.closestPlayerInfo || fightStatusEnabled || config.playerEsp ||
        (nametagsEnabled && config.nametagShowHealth);
    DisplayHealthObjective18 displayHealthObjective;
    if (needDisplayHealth) displayHealthObjective = OpenDisplayHealthObjective18(env, world);
    bool hologramsCollected18 = false;
    std::vector<DisplayHealthAnchor18> hologramAnchors18;
    std::vector<DisplayHealthHologram18> worldHolograms18;
    auto ensureWorldHolograms18 = [&]() {
        if (hologramsCollected18) return;
        hologramsCollected18 = true;
        hologramAnchors18.reserve((std::size_t)(std::max)(0, size) + 1);
        hologramAnchors18.push_back({localPX, localPY, localPZ, true});
        const int anchorCap = (std::min)(size, 128);
        for (int a = 0; a < anchorCap; ++a) {
            jobject pEnt = env->CallObjectMethod(startList, g_listGetMethod, a);
            if (env->ExceptionCheck()) { env->ExceptionClear(); break; }
            if (!pEnt) continue;
            if (!env->IsSameObject(pEnt, player)) {
                const double ax = env->GetDoubleField(pEnt, g_posXField);
                const double ay = env->GetDoubleField(pEnt, g_posYField);
                const double az = env->GetDoubleField(pEnt, g_posZField);
                if (env->ExceptionCheck()) {
                    env->ExceptionClear();
                } else if (std::isfinite(ax) && std::isfinite(ay) && std::isfinite(az)) {
                    hologramAnchors18.push_back({ax, ay, az, false});
                }
            }
            env->DeleteLocalRef(pEnt);
        }
        CollectDisplayHealthHolograms18(env, world, hologramAnchors18, worldHolograms18);
    };

    for (int i = 0; i < size && count < entityProcessCap; i++) {
        jobject entity = env->CallObjectMethod(startList, g_listGetMethod, i);
        if (env->ExceptionCheck()) {
            env->ExceptionClear();
            break;
        }
        if (!entity) continue;
        if (env->IsSameObject(entity, player)) {
            env->DeleteLocalRef(entity);
            continue;
        }

        double ex = env->GetDoubleField(entity, g_posXField);
        double ey = env->GetDoubleField(entity, g_posYField);
        double ez = env->GetDoubleField(entity, g_posZField);
        double lx = g_lastTickPosXField ? env->GetDoubleField(entity, g_lastTickPosXField) : ex;
        double ly = g_lastTickPosYField ? env->GetDoubleField(entity, g_lastTickPosYField) : ey;
        double lz = g_lastTickPosZField ? env->GetDoubleField(entity, g_lastTickPosZField) : ez;
        double iX = lx + (ex - lx) * pt;
        double iY = ly + (ey - ly) * pt;
        double iZ = lz + (ez - lz) * pt;
        double dx = iX - localPX;
        double dy = iY - localPY;
        double dz = iZ - localPZ;
        double dist = sqrt(dx * dx + dy * dy + dz * dz);

        const bool inNametagRange = lc::InChunkRange(
            (int)std::floor(iX), (int)std::floor(iZ), localPX, localPZ, nametagRange);
        if (!lc::OverlayEntityNeedsFullScan(
                nametagsEnabled, inNametagRange, fightStatusEnabled,
                hideVanillaTags || suppressionActive,
                config.closestPlayerInfo || config.hitParticles || config.fireballWarning ||
                    lc::NeedsPlayerOverlays(config), dist, count < kEntityJsonCap)) {
            env->DeleteLocalRef(entity);
            continue;
        }

        std::string stableName = GetStablePlayerName(env, entity);
        std::string displayName = lc::ReplaceNickHiderText(stableName, nickHiderEnabled, localAccountName, nickHiderAlias);
        if (stableName.empty() || displayName.empty() || LooksLikeFakePlayerLine(stableName) || LooksLikeFakePlayerLine(displayName)) {
            env->DeleteLocalRef(entity);
            continue;
        }

        float health = 20.0f;
        bool healthAvailable = false;
        if (g_getHealthMethod) {
            health = env->CallFloatMethod(entity, g_getHealthMethod);
            if (env->ExceptionCheck()) env->ExceptionClear();
            else healthAvailable = fightstatus::IsFinite(health);
        }
        float displayHealth = health;
        bool displayHealthValid = false;
        bool rawSpoofed = false;
        if (needDisplayHealth) {
            static DWORD s_dhPlayerLogMs18 = 0;
            const DWORD dhSampleNow = GetTickCount();
            const bool logDhSample = (dhSampleNow - s_dhPlayerLogMs18 >= 5000);
            std::string dhSource = "none";
            std::string dhText;
            std::string playerLabel;
            std::string customName;
            std::string tabLabel;
            std::string holoSample;
            float objectiveHp = 0.0f;
            if (ReadDisplayHealthObjectiveScore18(env, displayHealthObjective, stableName, &objectiveHp)) {
                displayHealth = objectiveHp;
                displayHealthValid = true;
                dhSource = "objective";
            } else {
                playerLabel = ReadDisplayHealthPlayerLabel18(env, entity);
                customName = ReadDisplayHealthPlayerCustomName18(env, entity);
                const aoko::display_health::Result parsed =
                    aoko::display_health::ParsePlayerLabelHealth(playerLabel, stableName, customName);
                if (parsed.valid) {
                    displayHealth = parsed.hp;
                    displayHealthValid = true;
                    dhSource = "label";
                    dhText = playerLabel;
                } else {
                    ensureWorldHolograms18();
                    float hologramHp = 0.0f;
                    if (MatchDisplayHealthHologram18(worldHolograms18, hologramAnchors18,
                                                     ex, ey, ez, stableName, &hologramHp, &holoSample)) {
                        displayHealth = hologramHp;
                        displayHealthValid = true;
                        dhSource = "hologram";
                        dhText = holoSample;
                    } else {
                        tabLabel = ReadDisplayHealthTabList18(env, stableName);
                        if (!tabLabel.empty()) {
                            const aoko::display_health::Result tabParsed =
                                aoko::display_health::ParsePlayerLabelHealth(tabLabel, stableName);
                            if (tabParsed.valid) {
                                displayHealth = tabParsed.hp;
                                displayHealthValid = true;
                                dhSource = "tablist";
                                dhText = tabLabel;
                            }
                        }
                        if (!displayHealthValid && displayHealthObjective.sidebarObjective &&
                            displayHealthObjective.sidebarKind != aoko::display_health::OBJECTIVE_NONE) {
                            DisplayHealthObjective18 sbCtx;
                            sbCtx.scoreboard = displayHealthObjective.scoreboard;
                            sbCtx.objective = displayHealthObjective.sidebarObjective;
                            sbCtx.kind = displayHealthObjective.sidebarKind;
                            float sidebarHp = 0.0f;
                            if (ReadDisplayHealthObjectiveScore18(env, sbCtx, stableName, &sidebarHp)) {
                                displayHealth = sidebarHp;
                                displayHealthValid = true;
                                dhSource = "sidebar";
                            }
                        }
                    }
                }
            }
            if (healthAvailable) {
                const uint64_t trustKey = static_cast<uint64_t>(lc::StableFightStatusId(stableName));
                LockGuard lk(g_displayHealthStateMutex18);
                g_rawHealthTrust18.observe(trustKey, health, displayHealthValid, displayHealth,
                                           static_cast<uint64_t>(dhSampleNow));
                rawSpoofed = !g_rawHealthTrust18.rawTrusted(trustKey, health);
            }
            if (logDhSample) {
                s_dhPlayerLogMs18 = dhSampleNow;
                if (displayHealthValid) {
                    Log("DisplayHealth18: sample player='" + stableName +
                        "' source=" + dhSource + " rawHp=" + std::to_string(health) +
                        " text='" + dhText + "' displayHp=" + std::to_string(displayHealth));
                } else {
                    Log("DisplayHealth18: sample player='" + stableName +
                        "' rawHp=" + std::to_string(health) +
                        " objKind=" + std::to_string((int)displayHealthObjective.kind) +
                        " label='" + playerLabel + "' custom='" + customName +
                        "' tab='" + tabLabel + "' holo='" + holoSample +
                        "' holoCount=" + std::to_string(worldHolograms18.size()) +
                        " valid=0 spoofed=" + std::to_string(rawSpoofed ? 1 : 0));
                }
            }
        }
        float absorption = 0.0f;
        if (fightStatusEnabled && g_getAbsorptionAmountMethod) {
            absorption = env->CallFloatMethod(entity, g_getAbsorptionAmountMethod);
            if (env->ExceptionCheck() || !fightstatus::IsFinite(absorption)) {
                if (env->ExceptionCheck()) env->ExceptionClear();
                absorption = 0.0f;
            }
        }
        int armorPoints = -1;
        if ((fightStatusEnabled || (config.aimAssist && config.aimAssistPriority == 3 && dist <= 12.0) ||
             (config.closestPlayerInfo && showArmor) ||
             (nametagsEnabled && showArmor)) && g_getTotalArmorValueMethod) {
            armorPoints = env->CallIntMethod(entity, g_getTotalArmorValueMethod);
            if (env->ExceptionCheck()) { env->ExceptionClear(); armorPoints = -1; }
        }
        int hurtTime = 0;
        bool hurtTimeAvailable = false;
        if (fightStatusEnabled && g_hurtTimeField) {
            hurtTime = env->GetIntField(entity, g_hurtTimeField);
            if (env->ExceptionCheck()) env->ExceptionClear();
            else hurtTimeAvailable = true;
        }

        std::string heldText;
        if ((nametagsEnabled && inNametagRange && lc::NametagShouldFetchHeldItem(showHeldItem, dist)) ||
            (config.closestPlayerInfo && showHeldItem && dist <= lc::kClosestPlayerMaxDist) ||
            (config.fireballWarning && dist <= lc::kClosestPlayerMaxDist)) {
            heldText = GetEntityHeldItemInfo(env, entity, nullptr);
        }

        if (visualScan.attacked || visualScan.crosshair)
            visualScan.observe(env, entity, lc::StableFightStatusId(stableName), ex, ey, ez, g_hurtTimeField);

        DWORD entitySampleMs = scanSampleMs;
        {
            LockGuard lk(g_overlayPlayersMutex18);
            auto& stamp = g_playerTickStamps18[stableName];
            const bool tickMoved = stamp.lastSeenMs == 0 ||
                ex != stamp.curX || ey != stamp.curY || ez != stamp.curZ ||
                lx != stamp.prevX || ly != stamp.prevY || lz != stamp.prevZ;
            if (tickMoved) {
                stamp.prevX = lx; stamp.prevY = ly; stamp.prevZ = lz;
                stamp.curX = ex; stamp.curY = ey; stamp.curZ = ez;
                stamp.sampleMs = scanSampleMs;
            }
            stamp.lastSeenMs = scanSampleMs;
            entitySampleMs = stamp.sampleMs;
        }

        if (fightStatusEnabled) {
            FightStatusCandidate18 candidate;
            candidate.stableId = lc::StableFightStatusId(stableName);
            candidate.stableName = stableName;
            candidate.displayName = displayName;
            fightstatus::ArmorProfile armor;
            if (armorPoints >= 0) armor = fightstatus::ArmorProfile::Legacy((float)armorPoints);
            const aoko::display_health::Result chosenHealth =
                aoko::display_health::ChooseDisplayHealth(
                    displayHealthValid ? aoko::display_health::Result(true, displayHealth)
                                       : aoko::display_health::Result(),
                    aoko::display_health::Result(),
                    healthAvailable,
                    health,
                    !rawSpoofed);
            if (chosenHealth.valid)
                candidate.telemetry = fightstatus::CombatantTelemetry(
                    chosenHealth.hp, absorption, armor, (std::max)(20.0f, chosenHealth.hp));
            candidate.hurtTime = hurtTime;
            candidate.hurtTimeAvailable = hurtTimeAvailable;
            candidate.currentX = ex; candidate.currentY = ey; candidate.currentZ = ez;
            candidate.x = iX; candidate.y = iY; candidate.z = iZ;
            candidate.lx = lx; candidate.ly = ly; candidate.lz = lz;
            candidate.hasTickPos = (g_lastTickPosXField && g_lastTickPosYField && g_lastTickPosZField);
            candidate.sampleMs = entitySampleMs;
            candidate.worldTick = scanWorldTick;
            candidate.hasWorldTick = scanHasWorldTick;
            candidate.distance = (float)dist;
            fightCandidates.push_back(candidate);
        }

        OverlayPlayer18 rec;
        rec.aimChecks = lc::aimassist::PassedFilters(env, player, entity, config, stableName, dist, false);
        rec.rawName = stableName;
        rec.displayName = displayName;
        rec.heldText = heldText;
        rec.iX = iX; rec.iY = iY; rec.iZ = iZ;
        rec.ex = ex; rec.ey = ey; rec.ez = ez;
        rec.lx = lx; rec.ly = ly; rec.lz = lz;
        rec.hasTickPos = (g_lastTickPosXField && g_lastTickPosYField && g_lastTickPosZField);
        rec.sampleMs = entitySampleMs;
        rec.worldTick = scanWorldTick;
        rec.hasWorldTick = scanHasWorldTick;
        rec.dist = dist;
        rec.health = health;
        rec.displayHealth = displayHealth;
        rec.healthAvailable = healthAvailable;
        rec.displayHealthValid = displayHealthValid;
        rec.rawSpoofed = rawSpoofed;
        rec.armorPoints = armorPoints;
        rec.inNametagRange = inNametagRange;
        if (g_objectHashCodeMethod) {
            rec.hashKey = env->CallIntMethod(entity, g_objectHashCodeMethod);
            if (env->ExceptionCheck()) { env->ExceptionClear(); rec.hashKey = 0; }
        }
        if (rec.hashKey == 0)
            rec.hashKey = (int)(iX * 17.0 + iZ * 31.0) ^ i;
        localPlayers.push_back(rec);
        count++;
        env->DeleteLocalRef(entity);
    }

    const uint64_t focus = g_visuals.finish(env, visualScan, config.closestPlayerMode);
    if (config.closestPlayerInfo) {
        const OverlayPlayer18* target = nullptr;
        for (const auto& rec : localPlayers) {
            if (rec.dist > lc::kClosestPlayerMaxDist || rec.dist >= closestPlayerDistance) continue;
            if (config.closestPlayerMode && (!focus || lc::StableFightStatusId(rec.rawName) != focus)) continue;
            target = &rec;
            closestPlayerDistance = rec.dist;
        }
        if (target) {
            closestSnap.valid = true;
            closestSnap.id = lc::StableFightStatusId(target->rawName);
            closestSnap.mode = config.closestPlayerMode;
            closestSnap.name = target->displayName;
            closestSnap.health = target->health;
            closestSnap.displayHealth = target->displayHealth;
            closestSnap.healthAvailable = target->healthAvailable;
            closestSnap.displayHealthValid = target->displayHealthValid;
            closestSnap.rawSpoofed = target->rawSpoofed;
            closestSnap.armorPoints = target->armorPoints;
            closestSnap.distance = static_cast<float>(target->dist);
            closestSnap.relativeX = target->iX - localPX;
            closestSnap.relativeZ = target->iZ - localPZ;
            closestSnap.localYaw = fallbackYaw;
            if (showHeldItem) closestSnap.heldText = target->heldText;
        }
    }
    UpdateFightStatusState18(GetTickCount(), fightStatusEnabled, guiOpen, fightSelf, fightCandidates);
    if (config.fireballWarning && config.fireballWarningSound) {
        bool holderPresent = false;
        for (const auto& rec : localPlayers) {
            if (lc::IsFireballHolderText(rec.heldText)) { holderPresent = true; break; }
        }
        MaybePlayFireballWarningSound(env, holderPresent, true, GetTickCount());
    }
    {
        LockGuard lk(g_overlayPlayersMutex18);
        g_overlayPlayers18.swap(localPlayers);
    }
    {
        LockGuard lk(g_closestPlayerMutex18);
        g_closestPlayerDraw18 = closestSnap;
    }
    env->PopLocalFrame(nullptr);
}

void RenderNametags(
    int w,
    int h,
    const Config& config,
    ClosestPlayerDrawSnapshot18* closestSnapshot) {
    TRACE_PATH("enter");
    if (closestSnapshot) {
        LockGuard lk(g_closestPlayerMutex18);
        *closestSnapshot = g_closestPlayerDraw18;
    }

    bool nametagsEnabled = config.nametags;
    bool fightStatusEnabled = config.fightStatus;
    bool suppressionState = false;
    {
        LockGuard lk(g_legacyNametagSuppressionMutex);
        suppressionState = g_legacyNametagSuppressionActive ||
            g_legacyNametagSuppressionScoreboard != nullptr;
    }
    bool entityTelemetryNeeded = config.nametags || config.nickHiderEnabled ||
        config.hitParticles || config.closestPlayerInfo || config.aimAssist || config.fightStatus ||
        config.fireballWarning ||
        (config.nametags && config.nametagHideVanilla) ||
        suppressionState;
    if (!entityTelemetryNeeded) return;

    const bool showHealth = config.nametagShowHealth;
    const bool showArmor = config.nametagShowArmor;
    const aoko::ui::Theme nametagTheme = BuildOverlayUiTheme(ResolveOverlayTheme(config.guiTheme));
    BgCamState18 cam = SnapshotOverlayCamera18();

    static thread_local std::vector<OverlayPlayer18> players;
    { LockGuard lk(g_overlayPlayersMutex18); players = g_overlayPlayers18; }

    std::stringstream ss;
    ss << "[";
    constexpr int kEntityJsonCap = 20;
    int count = 0;
    const double vX = cam.camX, vY = cam.camY, vZ = cam.camZ;
    const bool matsOk = cam.camFound && cam.matsOk;
    const DWORD overlayNowMs = GetTickCount();

    for (const auto& rec : players) {
        const bool wantNametagDraw = nametagsEnabled && rec.inNametagRange;
        const bool wantJsonSlot = count < kEntityJsonCap;
        const bool wantProject = wantNametagDraw || fightStatusEnabled || wantJsonSlot;
        if (!wantProject) continue;

        double pX = rec.iX, pY = rec.iY, pZ = rec.iZ;
        const float interpPt = static_cast<float>(lc::ResolveInterpPartialTicks(
            cam.hasHookFrame, cam.hasTickId, cam.tickId, cam.partialTicks,
            rec.hasWorldTick, rec.worldTick,
            static_cast<uint32_t>(overlayNowMs), static_cast<uint32_t>(rec.sampleMs)));
        InterpolatedOverlayPos18(rec, interpPt, pX, pY, pZ);

        float sX = 0, sY = 0;
        bool projected = false;
        if (matsOk) {
            projected = WorldToScreen(pX - vX, pY + 2.3 - vY, pZ - vZ,
                cam.view, cam.proj, w, h, sX, sY);
        }

        float aimSX = sX, aimSY = sY;
        bool aimProjected = projected;
        auto projectAimBodyPoint = [&](double worldX, double worldY, double worldZ,
                                       float* outX, float* outY) -> bool {
            if (!matsOk) return false;
            return WorldToScreen(worldX - vX, worldY - vY, worldZ - vZ,
                cam.view, cam.proj, w, h, *outX, *outY);
        };
        float selectedAimX = aimSX, selectedAimY = aimSY;
        if (wantProject && lc::aimassist::SelectClosestBodyPoint(
                pX, pY, pZ, w, h, projectAimBodyPoint,
                &selectedAimX, &selectedAimY)) {
            aimSX = selectedAimX;
            aimSY = selectedAimY;
            aimProjected = true;
        }

        const bool tagVisible = projected && sX >= -64 && sX <= w + 64 && sY >= -64 && sY <= h + 64;
        if (!tagVisible && !(config.aimAssist && aimProjected &&
            aimSX >= 0 && aimSX <= w && aimSY >= 0 && aimSY <= h)) continue;

        if (wantJsonSlot) {
            if (count > 0) ss << ",";
            ss << "{\"sx\":" << aimSX << ",\"sy\":" << aimSY << ",\"dist\":" << rec.dist
               << ",\"name\":\"" << lc::transport::JsonEscape(rec.displayName) << "\""
               << ",\"hp\":" << (rec.healthAvailable ? lc::ClampFloat(rec.health, 0, 40) : 0);
            if (rec.armorPoints >= 0) ss << ",\"armor\":" << rec.armorPoints;
            if (rec.aimChecks) ss << ",\"aimChecks\":" << rec.aimChecks;
            float ax, ay;
            if (config.aimAssist && config.aimAssistArea && rec.dist <= 12.0 &&
                lc::aimassist::SelectClosestBodyPoint(pX, pY, pZ, w, h,
                    projectAimBodyPoint, &ax, &ay, config.aimAssistArea))
                ss << ",\"aimPoint\":[" << ax << "," << ay << "]";
            ss << "}";
            ++count;
        }
        if (!wantNametagDraw || !tagVisible) continue;
        const float shownHealth = rec.displayHealthValid && std::isfinite(rec.displayHealth)
            ? rec.displayHealth : rec.health;
        const bool drawHp = showHealth &&
            ((rec.displayHealthValid && std::isfinite(rec.displayHealth)) ||
             (rec.healthAvailable && !rec.rawSpoofed && std::isfinite(rec.health)));
        const float hpClamped = shownHealth < 0 ? 0 : (shownHealth > 40 ? 40 : shownHealth);
        // Project directly from the frame-synced camera + partial-tick entity position
        // so nametags stay locked onto players with zero FPS-dependent lag.
        const float nameScale = (std::max)(0.65f, (std::min)(1.0f, 1.0f - (float)(rec.dist / 64.0)));
        aoko::ui::DrawNametag(ImGui::GetForegroundDrawList(), nametagTheme,
                              ImVec2(sX, sY), nameScale, rec.displayName.c_str(),
                              showArmor ? rec.armorPoints : -1, drawHp, hpClamped,
                              config.nametagShowHeldItem ? rec.heldText.c_str() : nullptr,
                              config.nametagOpacity);
    }

    ss << "]";
    {
        LockGuard lk(g_jsonMutex);
        g_pendingJson = ss.str();
    }
}

// `config` is the render thread's lock-copied snapshot, not the live global: the
// theme name is a std::string the socket thread reassigns under g_configMutex, and
// reading it here unserialized is a torn read of its buffer.
static void RenderFightStatus(int w, int h, const Config& config) {
    FightStatusDrawSnapshot18 snapshot;
    { LockGuard lk(g_fightStatusMutex18); snapshot = g_fightStatusDrawSnapshot18; }
    if (!snapshot.valid || snapshot.distance > 16.0f || !snapshot.hasWorldPos) return;

    BgCamState18 cam = SnapshotOverlayCamera18();
    if (!cam.camFound || !cam.matsOk) return;
    double fsX = snapshot.worldX, fsY = snapshot.worldY, fsZ = snapshot.worldZ;
    if (snapshot.hasTickPos) {
        const double interpPt = lc::ResolveInterpPartialTicks(
            cam.hasHookFrame, cam.hasTickId, cam.tickId, cam.partialTicks,
            snapshot.hasWorldTick, snapshot.worldTick,
            static_cast<uint32_t>(GetTickCount()), static_cast<uint32_t>(snapshot.sampleMs));
        const double dx = snapshot.ex - snapshot.lx;
        const double dy = snapshot.ey - snapshot.ly;
        const double dz = snapshot.ez - snapshot.lz;
        if (dx * dx + dy * dy + dz * dz <= 64.0) {
            fsX = snapshot.lx + dx * interpPt;
            fsY = snapshot.ly + dy * interpPt;
            fsZ = snapshot.lz + dz * interpPt;
        } else {
            fsX = snapshot.ex;
            fsY = snapshot.ey;
            fsZ = snapshot.ez;
        }
    }
    float feetX = 0, feetY = 0, headX = 0, headY = 0;
    const bool projected =
        WorldToScreen(fsX - cam.camX, fsY - cam.camY, fsZ - cam.camZ,
            cam.view, cam.proj, w, h, feetX, feetY) &&
        WorldToScreen(fsX - cam.camX, fsY + 1.8 - cam.camY, fsZ - cam.camZ,
            cam.view, cam.proj, w, h, headX, headY);
    if (!projected) return;

    OverlayTheme fightTheme = ResolveOverlayTheme(config.guiTheme);
    aoko::ui::FightStatusColors colors;
    colors.barBg = IM_COL32(16, 18, 24, 210);
    colors.advantageFill = fightTheme.accentPrimary;
    colors.disadvantageFill = IM_COL32(235, 75, 75, 245);
    colors.midLine = fightTheme.moduleGlassBorder;
    colors.border = fightTheme.moduleGlassBorder;
    colors.stateWin = fightTheme.accentPrimary;
    colors.stateLose = IM_COL32(245, 90, 90, 250);
    colors.stateEven = fightTheme.accentSecondary;
    colors.textShadow = fightTheme.moduleTextShadow;
    colors.predictionText = fightTheme.moduleTagText;
    aoko::ui::DrawFightStatusCard(ImGui::GetForegroundDrawList(), w, h,
                                  feetX, feetY, headX, headY,
                                  snapshot.result, snapshot.normalizedAdvantage, colors);
}

void RenderPixelPartyAssist(
    int w,
    int h,
    const Config& config,
    const GameState& state) {
    if (!config.pixelPartyAssist) return;

    PixelPartySnap ppSnap;
    { LockGuard lk(g_pixelPartyMutex); ppSnap = g_pixelPartySnap; }

    char dirArrow = '^';
    if (ppSnap.targetFound) {
        dirArrow = aoko::ui::ArrowFromYaw(state.rotationYaw,
                                          ppSnap.tx - state.posX,
                                          ppSnap.tz - state.posZ);
    }

    std::string mainText;
    if (ppSnap.targetFound) {
        mainText = ppSnap.colorLabel.empty() ? "Target" : ppSnap.colorLabel;
    } else if (!ppSnap.holdingValid) {
        mainText = "Hold terracotta";
    } else {
        mainText = ppSnap.status.empty() ? "No match" : ppSnap.status;
    }
    std::string statusText;
    if (ppSnap.targetFound && !ppSnap.status.empty()) statusText = ppSnap.status;
    else if (!ppSnap.targetFound && ppSnap.holdingValid && !ppSnap.status.empty())
        statusText = ppSnap.status;

    OverlayTheme ppTheme = ResolveOverlayTheme(config.guiTheme);
    const aoko::ui::Theme ppUi = BuildOverlayUiTheme(ppTheme);
    const aoko::ui::PixelPartyCardMetrics metrics =
        aoko::ui::MeasurePixelPartyCard(1.0f, mainText.c_str(),
                                        statusText.empty() ? nullptr : statusText.c_str());
    const float cx = (float)w * 0.5f;
    const float bottomOffset = config.closestPlayerInfo ? 208.0f : 128.0f;
    aoko::ui::PixelPartyCardSpec card;
    card.rx = std::floor(cx - metrics.width * 0.5f);
    card.ry = std::floor((float)h - bottomOffset - metrics.height);
    card.width = metrics.width;
    card.height = metrics.height;
    card.scale = 1.0f;
    card.targetFound = ppSnap.targetFound;
    card.holdingValid = ppSnap.holdingValid;
    card.partyColor = ppSnap.targetFound ? aoko::ui::PartyColor(ppSnap.colorLabel) : ppUi.accent;
    card.mainText = mainText.c_str();
    card.statusText = statusText.empty() ? nullptr : statusText.c_str();
    card.dirArrow = dirArrow;
    card.distance = (float)ppSnap.dist;
    card.time = (float)ImGui::GetTime();
    aoko::ui::DrawPixelPartyCard(ImGui::GetForegroundDrawList(), ppUi, card);
}

void RenderClosestPlayerInfo(
    int w,
    int h,
    const Config& config,
    const lc::HudLayout& hudLayout,
    const ClosestPlayerDrawSnapshot18& snapshot) {
    if (!config.closestPlayerInfo || !snapshot.valid || snapshot.mode != config.closestPlayerMode) return;
    const float shownHealth = snapshot.displayHealthValid && std::isfinite(snapshot.displayHealth)
        ? snapshot.displayHealth : snapshot.health;

    aoko::ui::ClosestPlayerHudInput input;
    input.id = snapshot.id;
    input.portrait = config.closestPlayerPortrait;
    input.name = snapshot.name.c_str();
    input.heldText = snapshot.heldText.c_str();
    input.health = shownHealth;
    input.healthKnown = (snapshot.displayHealthValid && std::isfinite(snapshot.displayHealth)) ||
                        (snapshot.healthAvailable && !snapshot.rawSpoofed && std::isfinite(snapshot.health));
    input.armor = snapshot.armorPoints;
    input.showHealth = config.nametagShowHealth;
    input.showArmor = config.nametagShowArmor;
    input.showHeldItem = true;
    input.distance = snapshot.distance;
    input.dirArrow = aoko::ui::ArrowFromYaw(snapshot.localYaw,
                                            snapshot.relativeX,
                                            snapshot.relativeZ);
    const aoko::ui::Theme cpUi = BuildOverlayUiTheme(ResolveOverlayTheme(config.guiTheme));
    aoko::ui::DrawClosestPlayerHud(ImGui::GetForegroundDrawList(), cpUi, hudLayout,
                                   w, h, input, (float)ImGui::GetTime());
}

static void UpdateChestListLegacy(JNIEnv* env, const Config& config) {
    TRACE_PATH("enter");
    static bool warnedChestMappings = false;
    TRACE_BRANCH("chestEspEnabled", config.chestEsp);
    if (!config.chestEsp) {
        LockGuard lk(g_overlayChestsMutex18);
        g_overlayChests18.clear();
        return;
    }
    const int chestEspRange = lc::ClampChestEspRange(config.chestEspRange);
    bool mappedReady = (g_mapped && g_mcInstance);
    TRACE_BRANCH("mappedReady", mappedReady);
    if (!mappedReady || !env) return;

    TryResolveScreenFieldDirect(env);
    TryResolvePlayerCoreMappings(env);
    TryResolveChestEspMappings(env);
    TryResolveWorldMappings(env);

    if (!g_theWorldField || !g_listSizeMethod || !g_listGetMethod ||
        !g_thePlayerField || !g_posXField || !g_posYField || !g_posZField ||
        !g_tileEntityPosField || !g_blockPosGetX || !g_blockPosGetY || !g_blockPosGetZ) {
        TRACE_PATH("missing-core-player-chest-mappings");
        if (!warnedChestMappings) {
            warnedChestMappings = true;
            Log("ChestESP waiting for core/player/chest mappings.");
        }
        return;
    }

    if (!g_loadedTileEntityListField) {
        TRACE_PATH("missing-world-tile-list");
        if (!warnedChestMappings) {
            warnedChestMappings = true;
            Log("ChestESP waiting for JNI world mappings.");
        }
        return;
    }

    warnedChestMappings = false;
    if (env->ExceptionCheck()) { env->ExceptionClear(); return; }
    if (env->PushLocalFrame(256) < 0) { env->ExceptionClear(); return; }

    jobject world = env->GetObjectField(g_mcInstance, g_theWorldField);
    if (!world) { env->PopLocalFrame(nullptr); return; }
    jobject tileList = env->GetObjectField(world, g_loadedTileEntityListField);
    if (!tileList) {
        env->PopLocalFrame(nullptr);
        return;
    }

    jobject player = env->GetObjectField(g_mcInstance, g_thePlayerField);
    if (!player) {
        env->PopLocalFrame(nullptr);
        return;
    }

    double localPX = env->GetDoubleField(player, g_posXField);
    double localPY = env->GetDoubleField(player, g_posYField);
    double localPZ = env->GetDoubleField(player, g_posZField);

    int size = env->CallIntMethod(tileList, g_listSizeMethod);
    if (env->ExceptionCheck()) {
        env->ExceptionClear();
        env->PopLocalFrame(nullptr);
        return;
    }

    std::vector<lc::ChestEspCandidate> chests;
    chests.reserve((size_t)(std::max)(0, size));
    for (int i = 0; i < size; i++) {
        jobject te = env->CallObjectMethod(tileList, g_listGetMethod, i);
        if (env->ExceptionCheck()) { env->ExceptionClear(); break; }
        if (!te) continue;

        bool isChest = false;
        if (g_tileEntityChestClass && env->IsInstanceOf(te, g_tileEntityChestClass)) isChest = true;
        if (!isChest && g_tileEntityEnderChestClass && env->IsInstanceOf(te, g_tileEntityEnderChestClass)) isChest = true;
        if (!isChest && lc::ChestEspNeedClassNameFallback(
                g_tileEntityChestClass != nullptr, g_tileEntityEnderChestClass != nullptr)) {
            jclass teClass = env->GetObjectClass(te);
            if (teClass) {
                std::string clsName = GetClassNameFromClass(env, teClass);
                if (calamus189::MatchesClass(clsName.c_str(), "net/minecraft/tileentity/TileEntityChest")
                        || calamus189::MatchesClass(clsName.c_str(), "net/minecraft/tileentity/TileEntityEnderChest")
                        || clsName.find("Chest") != std::string::npos) isChest = true;
                env->DeleteLocalRef(teClass);
            }
        }
        if (!isChest) {
            env->DeleteLocalRef(te);
            continue;
        }

        jobject posObj = env->GetObjectField(te, g_tileEntityPosField);
        env->DeleteLocalRef(te);
        if (!posObj) continue;

        int bx = env->CallIntMethod(posObj, g_blockPosGetX);
        int by = env->CallIntMethod(posObj, g_blockPosGetY);
        int bz = env->CallIntMethod(posObj, g_blockPosGetZ);
        env->DeleteLocalRef(posObj);
        if (env->ExceptionCheck()) {
            env->ExceptionClear();
            continue;
        }
        if (!lc::ChestEspInChunkRange(bx, bz, localPX, localPZ, chestEspRange)) continue;

        double dx = ((double)bx + 0.5) - localPX;
        double dy = ((double)by + 0.5) - localPY;
        double dz = ((double)bz + 0.5) - localPZ;
        const double distSq = dx * dx + dy * dy + dz * dz;
        if (distSq != distSq) continue;
        chests.push_back({ bx, by, bz, distSq });
    }
    lc::ChestEspSortNearestFirst(chests);
    { LockGuard lk(g_overlayChestsMutex18); g_overlayChests18.swap(chests); }
    env->PopLocalFrame(nullptr);
}

void RenderChestESP(int w, int h, const Config& config) {
    TRACE_PATH("enter");
    TRACE_BRANCH("chestEspEnabled", config.chestEsp);
    if (!config.chestEsp) return;

    static thread_local std::vector<lc::ChestEspCandidate> chests;
    { LockGuard lk(g_overlayChestsMutex18); chests = g_overlayChests18; }
    if (chests.empty()) return;

    BgCamState18 cam = SnapshotOverlayCamera18();
    if (!cam.camFound || !cam.matsOk) return;
    const double vX = cam.camX, vY = cam.camY, vZ = cam.camZ;
    const Matrix4x4& view = cam.view;
    const Matrix4x4& proj = cam.proj;

    ImDrawList* fg = ImGui::GetForegroundDrawList();
    OverlayTheme chestTheme = ResolveOverlayTheme(config.guiTheme);
    auto project = [&](double x, double y, double z, float* sx, float* sy) {
        return WorldToScreen(x - vX, y - vY, z - vZ, view, proj, w, h, *sx, *sy);
    };
    for (const auto& chest : chests) {
        const double dist = std::sqrt(chest.distSq);
        if (config.chestEsp3d) {
            aoko::ui::DrawChestEspBox3D(
                fg, chestTheme,
                (double)chest.bx + 0.5, (double)chest.by + 0.5, (double)chest.bz + 0.5,
                0.5, w, h, 4, dist, false, project);
            continue;
        }
        aoko::ui::EspBoxRect rect = aoko::ui::ComputeEspBoxRect(
            (double)chest.bx + 0.5, (double)chest.by + 0.5, (double)chest.bz + 0.5,
            0.5, false, 0.0f, 0.0f, 0.0f, 0.0f, w, h, 8, project);
        if (!rect.valid) continue;

        aoko::ui::DrawChestEspBox(fg, chestTheme, rect.minX, rect.minY,
                                  rect.maxX, rect.maxY, dist, false);
    }
}

// ===================== BLOCK ESP / X-RAY (legacy 1.8.9) =====================
static jclass    g_blockClass18           = nullptr; // net/minecraft/block/Block
static jmethodID g_blockGetFromName18     = nullptr; // static Block.getBlockFromName(String)->Block
static jmethodID g_worldGetChunk18        = nullptr; // World.getChunkFromChunkCoords(II)->Chunk
static jmethodID g_chunkGetStorageArray18 = nullptr; // Chunk.getBlockStorageArray()->[ExtendedBlockStorage
static jclass    g_storageClass18         = nullptr; // ExtendedBlockStorage
static jmethodID g_storageGet18           = nullptr; // ExtendedBlockStorage.get(III)->IBlockState

struct BlockEspTargetBlock18 { jobject block; unsigned int color; };
static std::vector<BlockEspTargetBlock18> g_blockEspTargetBlocks18;
static LONG g_blockEspTargetBlocksVersion18 = -1;

struct BlockEspChunkCache18 { std::vector<BlockEspData18> hits; };
static std::map<long long, BlockEspChunkCache18> g_blockEspChunkCache18;

static void EnsureBlockClass18(JNIEnv* env) {
    if (g_blockClass18) return;
    jobject gcl = g_gameClassLoader;
    jclass c = nullptr;
    if (gcl) c = LoadClassWithLoader(env, gcl, "net/minecraft/block/Block");
    if (!c) { c = lc::FindClass(env, "net/minecraft/block/Block"); if (env->ExceptionCheck()) { env->ExceptionClear(); c = nullptr; } }
    if (c) { g_blockClass18 = (jclass)env->NewGlobalRef(c); env->DeleteLocalRef(c); }
    lc::EnsureStaticMethodID(env, g_blockClass18, &g_blockGetFromName18,
        {"getBlockFromName", "func_149684_b"}, "(Ljava/lang/String;)Lnet/minecraft/block/Block;");
}

// Rebuild the resolved target Block singletons whenever the config target set changes.
static void EnsureBlockEspTargetBlocks18(JNIEnv* env) {
    LONG ver = g_blockEspTargetsVersion;
    if (ver == g_blockEspTargetBlocksVersion18) return;

    for (auto& t : g_blockEspTargetBlocks18) if (t.block) env->DeleteGlobalRef(t.block);
    g_blockEspTargetBlocks18.clear();
    g_blockEspChunkCache18.clear();

    std::vector<lc::BlockEspTargetDef> targets;
    { LockGuard tlk(g_blockEspTargetsMutex); targets = g_blockEspTargets; }

    EnsureBlockClass18(env);
    if (g_blockClass18 && g_blockGetFromName18) {
        for (const auto& tg : targets) {
            jobject blk = nullptr;
            const std::string tryNames[2] = { tg.id, std::string("minecraft:") + tg.id };
            for (int n = 0; n < 2 && !blk; n++) {
                jstring js = env->NewStringUTF(tryNames[n].c_str());
                if (!js) continue;
                jobject b = env->CallStaticObjectMethod(g_blockClass18, g_blockGetFromName18, js);
                if (env->ExceptionCheck()) { env->ExceptionClear(); b = nullptr; }
                env->DeleteLocalRef(js);
                if (b) { blk = b; }
            }
            if (blk) {
                g_blockEspTargetBlocks18.push_back({ env->NewGlobalRef(blk), tg.color });
                env->DeleteLocalRef(blk);
            }
        }
    }
    g_blockEspTargetBlocksVersion18 = ver;
}

// ===================== BED PLATES (legacy 1.8.9) =====================
// Round-robin chunk scan (reusing the Block ESP chunk-section machinery) that
// detects bed blocks, dedupes head/foot pairs, and samples nearby block ids
// Resolve the 1.8.9 Block.bed singleton once for fast IsSameObject matching.
static jobject g_bedBlock18 = nullptr;
static bool g_bedBlock18Resolved = false;

static jobject EnsureBedBlock18(JNIEnv* env) {
    if (g_bedBlock18Resolved) return g_bedBlock18;
    g_bedBlock18Resolved = true;
    EnsureBlockClass18(env);
    if (!g_blockClass18 || !g_blockGetFromName18) {
        Log("BedPlates: Block.getBlockFromName unavailable");
        return nullptr;
    }
    const char* names[] = { "bed", "minecraft:bed", nullptr };
    for (int i = 0; names[i] && !g_bedBlock18; i++) {
        jstring jn = env->NewStringUTF(names[i]);
        if (!jn) continue;
        jobject blk = env->CallStaticObjectMethod(g_blockClass18, g_blockGetFromName18, jn);
        env->DeleteLocalRef(jn);
        if (env->ExceptionCheck()) { env->ExceptionClear(); blk = nullptr; }
        if (blk) {
            g_bedBlock18 = env->NewGlobalRef(blk);
            env->DeleteLocalRef(blk);
            Log(std::string("BedPlates: resolved bed block via getBlockFromName(\"") + names[i] + "\")");
        }
    }
    if (!g_bedBlock18) Log("BedPlates: failed to resolve bed block singleton");
    return g_bedBlock18;
}

// (via lc::CollectBedPlateSamples) for the on-screen callout.
static std::map<long long, lc::BedPlatesChunkCache> g_bedPlatesChunkCache18;

static void PublishBlockEspFromCache18(double px, double py, double pz, int maxCount) {
    static thread_local std::vector<BlockEspData18> merged;
    merged.clear();
    for (auto& kv : g_blockEspChunkCache18) {
        for (auto& h : kv.second.hits) {
            double ddx = h.x - px, ddy = h.y - py, ddz = h.z - pz;
            BlockEspData18 d = h;
            d.dist = std::sqrt(ddx * ddx + ddy * ddy + ddz * ddz);
            merged.push_back(d);
        }
    }
    std::sort(merged.begin(), merged.end(),
              [](const BlockEspData18& a, const BlockEspData18& b) { return a.dist < b.dist; });
    if ((int)merged.size() > maxCount) merged.resize(maxCount);
    { LockGuard lk(g_blockEspListMutex); g_blockEspList.swap(merged); }
}

static void PublishBedPlatesFromCache18(JNIEnv* env, double px, double py, double pz, DWORD now, int scanned) {
    lc::PublishBedPlatesFromCache<BedPlateRenderData>(
        g_bedPlatesChunkCache18, px, py, pz, now, scanned, std::string(),
        [&](int x, int y, int z, std::string& outId) {
            return LegacyGetBlockIdAtAny(env, x, y, z, &outId);
        },
        [](const std::string& msg) { Log(msg); },
        [](std::vector<BedPlateRenderData>& result) {
            { LockGuard lk(g_bedPlateListMutex); g_bedPlateList.swap(result); }
        });
}

static void UpdateSectionChunkScansLegacy(JNIEnv* env, const Config& cfg) {
    // Runs on its own JNI lock (see g_blockScanJniMutex) so expensive chunk scans during
    // world/chunk reloads do not stall the latency-sensitive overlay producers.
    LockGuard scanLk(g_blockScanJniMutex);
    DWORD now = GetTickCount();
    if (!g_mcInstance || !g_theWorldField || !g_thePlayerField || !g_posXField || !g_posYField || !g_posZField) return;

    EnsureBlockEspTargetBlocks18(env);
    const bool blockOn = cfg.blockEsp && !g_blockEspTargetBlocks18.empty();
    jobject bedBlock = cfg.bedPlates ? EnsureBedBlock18(env) : nullptr;
    const bool bedsOn = cfg.bedPlates && bedBlock != nullptr;

    if (!cfg.blockEsp || g_blockEspTargetBlocks18.empty()) {
        { LockGuard lk(g_blockEspListMutex); g_blockEspList.clear(); }
        g_blockEspChunkCache18.clear();
    }
    if (!cfg.bedPlates) {
        { LockGuard lk(g_bedPlateListMutex); g_bedPlateList.clear(); }
        g_bedPlatesChunkCache18.clear();
    }
    if (!blockOn && !bedsOn) return;

    const bool blockDue = blockOn && (now - g_lastBlockEspScanMs >= 120);
    const bool bedsDue = bedsOn && (now - g_lastBedPlatesScanMs >= 200);
    if (!blockDue && !bedsDue) return;

    int blockRange = lc::ClampChunkRange(cfg.blockEspRange);
    int bedRange = lc::ClampChunkRange(cfg.bedPlatesRange);
    int maxCount = (std::max)(1, (std::min)(512, cfg.blockEspMaxCount));

    jobject world = env->GetObjectField(g_mcInstance, g_theWorldField);
    if (env->ExceptionCheck()) { env->ExceptionClear(); world = nullptr; }
    if (!world) return;
    jobject player = env->GetObjectField(g_mcInstance, g_thePlayerField);
    if (env->ExceptionCheck()) { env->ExceptionClear(); player = nullptr; }
    if (!player) { env->DeleteLocalRef(world); return; }

    double px = env->GetDoubleField(player, g_posXField);
    double py = env->GetDoubleField(player, g_posYField);
    double pz = env->GetDoubleField(player, g_posZField);
    env->DeleteLocalRef(player);

    if (!g_worldGetChunk18) {
        jclass wcls = env->GetObjectClass(world);
        if (wcls) {
            lc::EnsureMethodID(env, wcls, &g_worldGetChunk18,
                {"getChunkFromChunkCoords", "func_72964_e", "getChunk"}, "(II)Lnet/minecraft/world/chunk/Chunk;");
            env->DeleteLocalRef(wcls);
        }
    }
    if (!g_worldGetChunk18) { env->DeleteLocalRef(world); return; }

    int pcx = (int)std::floor(px) >> 4;
    int pcz = (int)std::floor(pz) >> 4;
    if (blockOn) lc::EvictChunksOutsideRange(g_blockEspChunkCache18, pcx, pcz, blockRange);
    if (bedsOn) lc::EvictChunksOutsideRange(g_bedPlatesChunkCache18, pcx, pcz, bedRange);

    const int visitRange = lc::MaxEnabledChunkRange(blockOn, blockRange, bedsOn, bedRange);
    const int budget = lc::CombinedSectionChunkBudget(blockOn, bedsOn);
    std::vector<std::pair<int, int> > chunkOrder;
    lc::BuildNearToFarChunkOffsets(visitRange, chunkOrder);

    int scanned = 0;
    for (size_t ci = 0; ci < chunkOrder.size() && scanned < budget; ci++) {
        int cx = pcx + chunkOrder[ci].first;
        int cz = pcz + chunkOrder[ci].second;
        long long key = lc::ChunkKey(cx, cz);
        const bool needBlock = blockOn && lc::ChunkInChebyshevRange(cx, cz, pcx, pcz, blockRange)
            && g_blockEspChunkCache18.find(key) == g_blockEspChunkCache18.end();
        const bool needBeds = bedsOn && lc::ChunkInChebyshevRange(cx, cz, pcx, pcz, bedRange)
            && g_bedPlatesChunkCache18.find(key) == g_bedPlatesChunkCache18.end();
        if (!needBlock && !needBeds) continue;

        BlockEspChunkCache18 blockCache;
        lc::BedPlatesChunkCache bedCache;
        jobject chunk = env->CallObjectMethod(world, g_worldGetChunk18, cx, cz);
        if (env->ExceptionCheck()) { env->ExceptionClear(); chunk = nullptr; }
        if (!chunk) continue;
        {
            if (!g_chunkGetStorageArray18) {
                jclass ccls = env->GetObjectClass(chunk);
                if (ccls) {
                    lc::EnsureMethodID(env, ccls, &g_chunkGetStorageArray18,
                        {"getBlockStorageArray", "func_76587_i"}, "()[Lnet/minecraft/world/chunk/storage/ExtendedBlockStorage;");
                    env->DeleteLocalRef(ccls);
                }
            }
            if (g_chunkGetStorageArray18) {
                jobjectArray storages = (jobjectArray)env->CallObjectMethod(chunk, g_chunkGetStorageArray18);
                if (env->ExceptionCheck()) { env->ExceptionClear(); storages = nullptr; }
                if (storages) {
                    jsize nsec = env->GetArrayLength(storages);
                    for (jsize si = 0; si < nsec; si++) {
                        jobject sec = env->GetObjectArrayElement(storages, si);
                        if (env->ExceptionCheck()) { env->ExceptionClear(); sec = nullptr; }
                        if (!sec) continue;
                        if (!g_storageGet18) {
                            jclass scls = env->GetObjectClass(sec);
                            if (scls) {
                                if (!g_storageClass18) g_storageClass18 = (jclass)env->NewGlobalRef(scls);
                                lc::EnsureMethodID(env, scls, &g_storageGet18,
                                    {"get", "func_177485_a"}, "(III)Lnet/minecraft/block/state/IBlockState;");
                                env->DeleteLocalRef(scls);
                            }
                        }
                        if (g_storageGet18) {
                            int sectionMinY = (int)si * 16;
                            for (int ly = 0; ly < 16; ly++) {
                                for (int lz = 0; lz < 16; lz++) {
                                    for (int lx = 0; lx < 16; lx++) {
                                        jobject state = env->CallObjectMethod(sec, g_storageGet18, lx, ly, lz);
                                        if (env->ExceptionCheck()) { env->ExceptionClear(); state = nullptr; }
                                        if (!state) continue;
                                        if (!g_blockStateGetBlockMethod) {
                                            jclass stcls = env->GetObjectClass(state);
                                            if (stcls) {
                                                lc::EnsureMethodID(env, stcls, &g_blockStateGetBlockMethod,
                                                    {"getBlock", "func_177230_c"}, "()Lnet/minecraft/block/Block;");
                                                env->DeleteLocalRef(stcls);
                                            }
                                        }
                                        if (g_blockStateGetBlockMethod) {
                                            jobject block = env->CallObjectMethod(state, g_blockStateGetBlockMethod);
                                            if (env->ExceptionCheck()) { env->ExceptionClear(); block = nullptr; }
                                            if (block) {
                                                if (needBlock) {
                                                    for (const auto& tb : g_blockEspTargetBlocks18) {
                                                        if (env->IsSameObject(tb.block, block)) {
                                                            double wx = (double)cx * 16 + lx + 0.5;
                                                            double wy = (double)sectionMinY + ly + 0.5;
                                                            double wz = (double)cz * 16 + lz + 0.5;
                                                            blockCache.hits.push_back({ wx, wy, wz, tb.color, 0.0 });
                                                            break;
                                                        }
                                                    }
                                                }
                                                if (needBeds && env->IsSameObject(block, bedBlock)) {
                                                    lc::BedPlateCandidate c;
                                                    c.x = (cx << 4) + lx;
                                                    c.y = sectionMinY + ly;
                                                    c.z = (cz << 4) + lz;
                                                    bedCache.beds.push_back(c);
                                                }
                                                env->DeleteLocalRef(block);
                                            }
                                        }
                                        env->DeleteLocalRef(state);
                                    }
                                }
                            }
                        }
                        env->DeleteLocalRef(sec);
                    }
                    env->DeleteLocalRef(storages);
                }
            }
            env->DeleteLocalRef(chunk);
        }
        if (needBlock) g_blockEspChunkCache18[key] = std::move(blockCache);
        if (needBeds) g_bedPlatesChunkCache18[key] = std::move(bedCache);
        scanned++;
    }

    env->DeleteLocalRef(world);
    if (blockDue) g_lastBlockEspScanMs = now;
    if (bedsDue) g_lastBedPlatesScanMs = now;
    if (blockOn) PublishBlockEspFromCache18(px, py, pz, maxCount);
    if (bedsDue) PublishBedPlatesFromCache18(env, px, py, pz, now, scanned);
}

static DWORD WINAPI FastPollThreadProc18(LPVOID) {
    JNIEnv* env = JniEnv::Get(g_jvm);
    if (!env) return 1;
    DWORD lastCamFallbackMs = 0;
    while (IsBridgeRunning()) {
        if (g_mapped && g_mcInstance) {
            const DWORD camNowMs = GetTickCount();
            const bool rfActive = lc::render_frame::IsHookActive();
            const ULONGLONG rfLast = lc::render_frame::LastFrameMs();
            const bool rfStale = !rfActive || rfLast == 0 || (GetTickCount64() - rfLast > 250);
            lc::RenderFrameSnapshot rfSnap;
            const uint64_t rfEpoch = g_renderWorldEpoch18.load(std::memory_order_acquire);
            const bool haveFreshRf = !rfStale && lc::render_frame::ReadLatest(rfSnap) &&
                (rfSnap.worldId == 0 || rfSnap.worldId == rfEpoch) &&
                lc::FrameSource(rfSnap.flags) != lc::WorkerFallback;
            if (haveFreshRf && !IsWorldTransitionActive()) {
                BgCamState18 synced = {};
                synced.camX = rfSnap.camX;
                synced.camY = rfSnap.camY;
                synced.camZ = rfSnap.camZ;
                synced.yaw = rfSnap.yaw;
                synced.pitch = rfSnap.pitch;
                synced.fov = rfSnap.fov > 1.0f ? rfSnap.fov : 70.0f;
                synced.partialTicks = lc::ClampPartialTicks(rfSnap.partialTicks);
                synced.tickId = rfSnap.tickId;
                synced.hasTickId = lc::FrameHasTickId(rfSnap.flags);
                synced.hasHookFrame = true;
                synced.camFound = std::isfinite(synced.camX) &&
                    std::isfinite(synced.camY) && std::isfinite(synced.camZ);
                if (lc::FrameHasMatrix(rfSnap.flags)) {
                    std::memset(synced.view.m, 0, sizeof(synced.view.m));
                    synced.view.m[0] = synced.view.m[5] = synced.view.m[10] = synced.view.m[15] = 1.0f;
                    std::memcpy(synced.proj.m, rfSnap.viewProj, sizeof(synced.proj.m));
                    synced.matsOk = true;
                }
                if (synced.camFound) {
                    LockGuard lk(g_bgCamMutex18);
                    g_bgCamState18 = synced;
                }
            } else if (IsWorldTransitionActive() ||
                       lc::IsTelemetryIntervalDue(camNowMs, lastCamFallbackMs, lc::kCameraFallbackIntervalMs)) {
                TryLockGuard jniTry(g_renderJniMutex);
                if (jniTry.owns_lock()) {
                    ReadCameraState18(env);
                    lastCamFallbackMs = camNowMs;
                }
            }
        }
        Sleep(lc::kFastPollIntervalMs);
    }
    JniEnv::DetachThisThread(g_jvm);
    return 0;
}

// ===================== BETA OVERLAYS (1.8.9) =====================
// Trajectories, Murder Mystery and Break Progress. Scans run on the overlay
// scan thread under g_renderJniMutex; Render* functions are draw-only.

static jclass LoadLegacyClassGlobal(JNIEnv* env, const char* dottedName) {
    jobject gcl = EnsureGameClassLoader(env);
    jclass c = gcl ? LoadClassWithLoader(env, gcl, dottedName) : nullptr;
    if (env->ExceptionCheck()) { env->ExceptionClear(); c = nullptr; }
    if (!c) {
        std::string slash = dottedName;
        std::replace(slash.begin(), slash.end(), '.', '/');
        c = env->FindClass(slash.c_str());
        if (env->ExceptionCheck()) { env->ExceptionClear(); c = nullptr; }
    }
    if (!c) return nullptr;
    jclass g = (jclass)env->NewGlobalRef(c);
    env->DeleteLocalRef(c);
    return g;
}

static jobject LegacyStackGetItem(JNIEnv* env, jobject stack) {
    if (!env || !stack) return nullptr;
    jclass stCls = env->GetObjectClass(stack);
    if (!stCls) return nullptr;
    jmethodID getItem = lc::MethodID(env, stCls, "getItem", "()Lnet/minecraft/item/Item;");
    if (!getItem) { env->ExceptionClear(); getItem = lc::MethodID(env, stCls, "func_77973_b", "()Lnet/minecraft/item/Item;"); }
    if (!getItem) env->ExceptionClear();
    env->DeleteLocalRef(stCls);
    if (!getItem) return nullptr;
    jobject item = env->CallObjectMethod(stack, getItem);
    if (env->ExceptionCheck()) { env->ExceptionClear(); return nullptr; }
    return item;
}

static std::string LegacyItemUnlocalizedName(JNIEnv* env, jobject item) {
    if (!env || !item) return "";
    jclass itemCls = env->GetObjectClass(item);
    if (!itemCls) return "";
    jmethodID getUnloc = env->GetMethodID(itemCls, "getUnlocalizedName", "()Ljava/lang/String;");
    if (!getUnloc) { env->ExceptionClear(); getUnloc = lc::MethodID(env, itemCls, "func_77658_a", "()Ljava/lang/String;"); }
    if (!getUnloc) env->ExceptionClear();
    env->DeleteLocalRef(itemCls);
    if (!getUnloc) return "";
    jstring js = (jstring)env->CallObjectMethod(item, getUnloc);
    if (env->ExceptionCheck() || !js) { env->ExceptionClear(); return ""; }
    const char* utf = env->GetStringUTFChars(js, nullptr);
    std::string out = utf ? utf : "";
    if (utf) env->ReleaseStringUTFChars(js, utf);
    env->DeleteLocalRef(js);
    return out;
}

// ── Trajectories ──
struct LegacyTrajectorySnap {
    bool active = false;
    std::vector<lc::beta::TrajPoint> points;
    bool hitBlock = false;
    lc::beta::TrajPoint impact = { 0, 0, 0 };
};
static LegacyTrajectorySnap g_legacyTraj;
static Mutex g_legacyTrajMutex;
static jclass g_trajBowCls18 = nullptr, g_trajSnowballCls18 = nullptr, g_trajEggCls18 = nullptr;
static jclass g_trajPearlCls18 = nullptr, g_trajPotionCls18 = nullptr, g_trajExpCls18 = nullptr;
static bool g_trajClassesTried18 = false;
static jmethodID g_trajItemInUseDuration18 = nullptr;
static jfieldID g_trajItemDamageField18 = nullptr;

static void ClearLegacyTrajectory() {
    LockGuard lk(g_legacyTrajMutex);
    g_legacyTraj = LegacyTrajectorySnap();
}

static void UpdateTrajectoriesLegacy(JNIEnv* env, const Config& cfg) {
    if (!cfg.trajectories) SetModuleStatusLegacy("trajectories", "");
    if (!env || !cfg.trajectories || !g_mcInstance || !g_thePlayerField || !g_posXField ||
        !g_posYField || !g_posZField || !g_rotationYawField || !g_rotationPitchField || !g_getHeldItemMethod) {
        if (cfg.trajectories) SetModuleStatusLegacy("trajectories", "Missing player position, rotation or held-item mapping");
        ClearLegacyTrajectory();
        return;
    }
    if (!g_trajClassesTried18) {
        g_trajClassesTried18 = true;
        g_trajBowCls18 = LoadLegacyClassGlobal(env, "net.minecraft.item.ItemBow");
        g_trajSnowballCls18 = LoadLegacyClassGlobal(env, "net.minecraft.item.ItemSnowball");
        g_trajEggCls18 = LoadLegacyClassGlobal(env, "net.minecraft.item.ItemEgg");
        g_trajPearlCls18 = LoadLegacyClassGlobal(env, "net.minecraft.item.ItemEnderPearl");
        g_trajPotionCls18 = LoadLegacyClassGlobal(env, "net.minecraft.item.ItemPotion");
        g_trajExpCls18 = LoadLegacyClassGlobal(env, "net.minecraft.item.ItemExpBottle");
    }
    if (!g_trajBowCls18 && !g_trajSnowballCls18) {
        SetModuleStatusLegacy("trajectories", "Projectile item classes did not load");
        ClearLegacyTrajectory();
        return;
    }

    jobject player = env->GetObjectField(g_mcInstance, g_thePlayerField);
    if (env->ExceptionCheck()) { env->ExceptionClear(); player = nullptr; }
    if (!player) { ClearLegacyTrajectory(); return; }

    LegacyTrajectorySnap snap;
    jobject stack = env->CallObjectMethod(player, g_getHeldItemMethod);
    if (env->ExceptionCheck()) { env->ExceptionClear(); stack = nullptr; }
    jobject item = LegacyStackGetItem(env, stack);
    lc::beta::ProjectileKind kind = lc::beta::PROJECTILE_NONE;
    int useTicks = 0;
    if (item) {
        auto is = [&](jclass c) { return c && env->IsInstanceOf(item, c) == JNI_TRUE; };
        if (is(g_trajBowCls18)) {
            kind = lc::beta::PROJECTILE_BOW;
            if (!g_trajItemInUseDuration18) {
                jclass pc = env->GetObjectClass(player);
                lc::EnsureMethodID(env, pc, &g_trajItemInUseDuration18, {"getItemInUseDuration", "func_71057_bx"}, "()I");
                if (pc) env->DeleteLocalRef(pc);
            }
            if (g_trajItemInUseDuration18) {
                useTicks = env->CallIntMethod(player, g_trajItemInUseDuration18);
                if (env->ExceptionCheck()) { env->ExceptionClear(); useTicks = 0; }
            }
        } else if (is(g_trajSnowballCls18) || is(g_trajEggCls18) || is(g_trajPearlCls18)) {
            kind = lc::beta::PROJECTILE_THROWABLE;
        } else if (is(g_trajExpCls18)) {
            kind = lc::beta::PROJECTILE_EXP_BOTTLE;
        } else if (is(g_trajPotionCls18) && stack) {
            if (!g_trajItemDamageField18) {
                jclass sc = env->GetObjectClass(stack);
                lc::EnsureFieldID(env, sc, &g_trajItemDamageField18, {"itemDamage", "field_77991_e"}, "I");
                if (sc) env->DeleteLocalRef(sc);
            }
            if (g_trajItemDamageField18) {
                jint meta = env->GetIntField(stack, g_trajItemDamageField18);
                if (env->ExceptionCheck()) { env->ExceptionClear(); meta = 0; }
                if ((meta & 16384) != 0) kind = lc::beta::PROJECTILE_POTION; // ItemPotion.isSplash
            }
        }
        env->DeleteLocalRef(item);
    }
    if (stack) env->DeleteLocalRef(stack);

    lc::beta::ProjectileParams params = lc::beta::ParamsFor(kind, useTicks);
    if (params.valid) {
        const double px = env->GetDoubleField(player, g_posXField);
        const double py = env->GetDoubleField(player, g_posYField);
        const double pz = env->GetDoubleField(player, g_posZField);
        const float yaw = env->GetFloatField(player, g_rotationYawField);
        const float pitch = env->GetFloatField(player, g_rotationPitchField);
        if (!env->ExceptionCheck()) {
            // EntityArrow / EntityThrowable spawn offset from the eye.
            const double yr = yaw / 180.0 * 3.14159265358979323846;
            const double sx = px - std::cos(yr) * 0.16;
            const double sy = py + 1.62 - 0.1;
            const double sz = pz - std::sin(yr) * 0.16;
            lc::beta::TrajectoryResult r = lc::beta::SimulateTrajectory(
                sx, sy, sz, yaw, pitch, params,
                [&](int bx, int by, int bz) {
                    return IsSolidBlockAt(env, bx + 0.5, by + 0.5, bz + 0.5);
                }, lc::beta::TrajectorySteps(kind), 0.0);
            snap.active = r.points.size() >= 2;
            snap.points.swap(r.points);
            snap.hitBlock = r.hitBlock;
            snap.impact = r.impact;
        } else {
            env->ExceptionClear();
        }
    }
    env->DeleteLocalRef(player);
    SetModuleStatusLegacy("trajectories", "");
    LockGuard lk(g_legacyTrajMutex);
    g_legacyTraj.active = snap.active;
    g_legacyTraj.points.swap(snap.points);
    g_legacyTraj.hitBlock = snap.hitBlock;
    g_legacyTraj.impact = snap.impact;
}

void RenderTrajectoriesLegacy(int w, int h, const Config& config) {
    if (!config.trajectories) return;
    static thread_local LegacyTrajectorySnap snap;
    { LockGuard lk(g_legacyTrajMutex); snap = g_legacyTraj; }
    if (!snap.active || snap.points.size() < 2) return;
    BgCamState18 cam = SnapshotOverlayCamera18();
    if (!cam.camFound || !cam.matsOk) return;
    auto project = [&](double x, double y, double z, float* sx, float* sy) {
        return WorldToScreen(x - cam.camX, y - cam.camY, z - cam.camZ, cam.view, cam.proj, w, h, *sx, *sy);
    };
    aoko::ui::BetaOverlayInput input;
    input.trajectoryPoints = &snap.points;
    input.trajectoryGlow = config.trajectoryGlow;
    input.trajectoryActive = snap.active;
    input.trajectoryHitBlock = snap.hitBlock;
    input.trajectoryImpact = snap.impact;
    aoko::ui::DrawBetaOverlays(ImGui::GetForegroundDrawList(), ImGui::GetBackgroundDrawList(),
                               w, h, BuildOverlayUiTheme(ResolveOverlayTheme(config.guiTheme)),
                               input, project);
}

// ── Murder Mystery ──
static std::vector<aoko::ui::MurderTag> g_legacyMurder;
static Mutex g_legacyMurderMutex;
static std::unordered_set<std::string> g_legacyMurderers;
static jobject g_legacyMurderWorld = nullptr;

static void ClearLegacyMurderMystery(JNIEnv* env) {
    { LockGuard lk(g_legacyMurderMutex); g_legacyMurder.clear(); }
    g_legacyMurderers.clear();
    if (env && g_legacyMurderWorld) { env->DeleteGlobalRef(g_legacyMurderWorld); g_legacyMurderWorld = nullptr; }
}

static void UpdateMurderMysteryLegacy(JNIEnv* env, const Config& cfg) {
    if (!cfg.murderMystery) SetModuleStatusLegacy("murdermystery", "");
    if (!env || !cfg.murderMystery || !g_mcInstance || !g_theWorldField || !g_playerEntitiesField ||
        !g_thePlayerField || !g_posXField || !g_posYField || !g_posZField || !g_listSizeMethod || !g_listGetMethod) {
        if (cfg.murderMystery) SetModuleStatusLegacy("murdermystery", "Missing world player list mapping");
        ClearLegacyMurderMystery(env);
        return;
    }
    jobject world = env->GetObjectField(g_mcInstance, g_theWorldField);
    if (env->ExceptionCheck()) { env->ExceptionClear(); world = nullptr; }
    if (!world) { ClearLegacyMurderMystery(env); return; }
    if (!g_legacyMurderWorld || env->IsSameObject(world, g_legacyMurderWorld) != JNI_TRUE) {
        // New world = new round: forget previous murderers.
        ClearLegacyMurderMystery(env);
        g_legacyMurderWorld = env->NewGlobalRef(world);
    }
    jobject self = env->GetObjectField(g_mcInstance, g_thePlayerField);
    jobject list = env->GetObjectField(world, g_playerEntitiesField);
    if (env->ExceptionCheck()) { env->ExceptionClear(); self = nullptr; list = nullptr; }
    if (!self || !list) {
        if (self) env->DeleteLocalRef(self);
        if (list) env->DeleteLocalRef(list);
        env->DeleteLocalRef(world);
        return;
    }
    const double sx = env->GetDoubleField(self, g_posXField);
    const double sy = env->GetDoubleField(self, g_posYField);
    const double sz = env->GetDoubleField(self, g_posZField);
    int size = env->CallIntMethod(list, g_listSizeMethod);
    if (env->ExceptionCheck()) { env->ExceptionClear(); size = 0; }
    if (size > 200) size = 200;

    lc::target::Policy policy;
    policy.skipTeammates = false; // MM has no teams
    std::vector<aoko::ui::MurderTag> local;
    for (int i = 0; i < size; ++i) {
        jobject ent = env->CallObjectMethod(list, g_listGetMethod, (jint)i);
        if (env->ExceptionCheck()) { env->ExceptionClear(); break; }
        if (!ent) continue;
        lc::target::Facts facts = BuildTargetFactsLegacy(env, self, ent, false, true);
        facts.healthKnown = false; // spectators/dead players still matter for the round
        if (!lc::target::IsValid(facts, policy)) { env->DeleteLocalRef(ent); continue; }

        std::string key;
        jobject stack = GetEntityHeldItemStack(env, ent);
        jobject item = LegacyStackGetItem(env, stack);
        if (item) { key = LegacyItemUnlocalizedName(env, item); env->DeleteLocalRef(item); }
        if (stack) env->DeleteLocalRef(stack);

        const bool known = g_legacyMurderers.count(facts.stableName) != 0;
        const lc::beta::MurderRole role = lc::beta::ClassifyMurderRole(key, known);
        if (role == lc::beta::MM_ROLE_MURDERER) g_legacyMurderers.insert(facts.stableName);
        if (role != lc::beta::MM_ROLE_NONE) {
            aoko::ui::MurderTag rec;
            rec.name = facts.stableName;
            rec.x = env->GetDoubleField(ent, g_posXField);
            rec.y = env->GetDoubleField(ent, g_posYField);
            rec.z = env->GetDoubleField(ent, g_posZField);
            if (env->ExceptionCheck()) { env->ExceptionClear(); env->DeleteLocalRef(ent); continue; }
            const double dx = rec.x - sx, dy = rec.y - sy, dz = rec.z - sz;
            rec.dist = (float)std::sqrt(dx * dx + dy * dy + dz * dz);
            rec.role = (int)role;
            local.push_back(rec);
        }
        env->DeleteLocalRef(ent);
    }
    env->DeleteLocalRef(list);
    env->DeleteLocalRef(self);
    env->DeleteLocalRef(world);
    SetModuleStatusLegacy("murdermystery", "");
    LockGuard lk(g_legacyMurderMutex);
    g_legacyMurder.swap(local);
}

void RenderMurderMysteryLegacy(int w, int h, const Config& config) {
    if (!config.murderMystery) return;
    static thread_local std::vector<aoko::ui::MurderTag> recs;
    { LockGuard lk(g_legacyMurderMutex); recs = g_legacyMurder; }
    if (recs.empty()) return;
    BgCamState18 cam = SnapshotOverlayCamera18();
    if (!cam.camFound || !cam.matsOk) return;
    auto project = [&](double x, double y, double z, float* sx, float* sy) {
        return WorldToScreen(x - cam.camX, y - cam.camY, z - cam.camZ, cam.view, cam.proj, w, h, *sx, *sy);
    };
    aoko::ui::BetaOverlayInput input;
    input.murderTags = &recs;
    aoko::ui::DrawBetaOverlays(ImGui::GetForegroundDrawList(), ImGui::GetBackgroundDrawList(),
                               w, h, BuildOverlayUiTheme(ResolveOverlayTheme(config.guiTheme)),
                               input, project);
}

// ── Break Progress ──
static std::vector<aoko::ui::BreakTag> g_legacyBreaks;
static Mutex g_legacyBreaksMutex;
static jfieldID g_bpRenderGlobalField18 = nullptr;
static jfieldID g_bpDamagedBlocksField18 = nullptr;
static jfieldID g_bpMinerIdField18 = nullptr;
static jfieldID g_bpPositionField18 = nullptr;
static jfieldID g_bpStageField18 = nullptr;
static jfieldID g_bpCurrentBlockField18 = nullptr;
static jfieldID g_bpCurDamageField18 = nullptr;
static jmethodID g_bpPosX18 = nullptr, g_bpPosY18 = nullptr, g_bpPosZ18 = nullptr;
static jmethodID g_bpGetEntityById18 = nullptr;
static jmethodID g_bpGetEntityId18 = nullptr;
static jclass g_bpEntityPlayerCls18 = nullptr;
static jmethodID g_bpMapValues18 = nullptr;
static jmethodID g_bpCollectionToArray18 = nullptr;
static bool g_bpResolved18 = false;

static void ResolveBreakProgressLegacy(JNIEnv* env) {
    if (g_bpResolved18 || !env || !g_mcInstance) return;
    g_bpResolved18 = true;
    jclass mcCls = env->GetObjectClass(g_mcInstance);
    if (mcCls) {
        lc::EnsureFieldID(env, mcCls, &g_bpRenderGlobalField18, {"renderGlobal", "field_71438_f"}, "Lnet/minecraft/client/renderer/RenderGlobal;");
        env->DeleteLocalRef(mcCls);
    }
    jclass rgCls = LoadLegacyClassGlobal(env, "net.minecraft.client.renderer.RenderGlobal");
    if (rgCls) {
        lc::EnsureFieldID(env, rgCls, &g_bpDamagedBlocksField18, {"damagedBlocks", "field_72738_E"}, "Ljava/util/Map;");
        env->DeleteGlobalRef(rgCls);
    }
    jclass dbp = LoadLegacyClassGlobal(env, "net.minecraft.client.renderer.DestroyBlockProgress");
    if (dbp) {
        auto field = [&](const char* a, const char* b, const char* sig) {
            jfieldID f = env->GetFieldID(dbp, a, sig);
            if (env->ExceptionCheck() || !f) { env->ExceptionClear(); f = env->GetFieldID(dbp, b, sig); }
            if (env->ExceptionCheck()) { env->ExceptionClear(); f = nullptr; }
            return f;
        };
        g_bpMinerIdField18 = field("miningPlayerEntId", "field_73115_a", "I");
        g_bpPositionField18 = field("position", "field_180247_b", "Lnet/minecraft/util/BlockPos;");
        g_bpStageField18 = field("partialBlockProgress", "field_73112_e", "I");
        env->DeleteGlobalRef(dbp);
    }
    jclass pcm = LoadLegacyClassGlobal(env, "net.minecraft.client.multiplayer.PlayerControllerMP");
    if (pcm) {
        lc::EnsureFieldID(env, pcm, &g_bpCurrentBlockField18, {"currentBlock", "field_178895_c"}, "Lnet/minecraft/util/BlockPos;");
        lc::EnsureFieldID(env, pcm, &g_bpCurDamageField18, {"curBlockDamageMP", "field_78770_f"}, "F");
        env->DeleteGlobalRef(pcm);
    }
    jclass vec3i = LoadLegacyClassGlobal(env, "net.minecraft.util.Vec3i");
    if (vec3i) {
        auto method = [&](const char* a, const char* b) {
            jmethodID m = env->GetMethodID(vec3i, a, "()I");
            if (env->ExceptionCheck() || !m) { env->ExceptionClear(); m = env->GetMethodID(vec3i, b, "()I"); }
            if (env->ExceptionCheck()) { env->ExceptionClear(); m = nullptr; }
            return m;
        };
        g_bpPosX18 = method("getX", "func_177958_n");
        g_bpPosY18 = method("getY", "func_177956_o");
        g_bpPosZ18 = method("getZ", "func_177952_p");
        env->DeleteGlobalRef(vec3i);
    }
    jclass worldCls = LoadLegacyClassGlobal(env, "net.minecraft.world.World");
    if (worldCls) {
        lc::EnsureMethodID(env, worldCls, &g_bpGetEntityById18, {"getEntityByID", "func_73045_a"}, "(I)Lnet/minecraft/entity/Entity;");
        env->DeleteGlobalRef(worldCls);
    }
    jclass entCls = LoadLegacyClassGlobal(env, "net.minecraft.entity.Entity");
    if (entCls) {
        lc::EnsureMethodID(env, entCls, &g_bpGetEntityId18, {"getEntityId", "func_145782_y"}, "()I");
        env->DeleteGlobalRef(entCls);
    }
    g_bpEntityPlayerCls18 = LoadLegacyClassGlobal(env, "net.minecraft.entity.player.EntityPlayer");
    jclass mapCls = env->FindClass("java/util/Map");
    if (mapCls) { g_bpMapValues18 = env->GetMethodID(mapCls, "values", "()Ljava/util/Collection;"); env->DeleteLocalRef(mapCls); }
    jclass colCls = env->FindClass("java/util/Collection");
    if (colCls) { g_bpCollectionToArray18 = env->GetMethodID(colCls, "toArray", "()[Ljava/lang/Object;"); env->DeleteLocalRef(colCls); }
    if (env->ExceptionCheck()) env->ExceptionClear();
}

static bool ReadLegacyBlockPos(JNIEnv* env, jobject pos, int* x, int* y, int* z) {
    if (!pos || !g_bpPosX18 || !g_bpPosY18 || !g_bpPosZ18) return false;
    *x = env->CallIntMethod(pos, g_bpPosX18);
    *y = env->CallIntMethod(pos, g_bpPosY18);
    *z = env->CallIntMethod(pos, g_bpPosZ18);
    if (env->ExceptionCheck()) { env->ExceptionClear(); return false; }
    return true;
}

static void UpdateBreakProgressLegacy(JNIEnv* env, const Config& cfg) {
    if (!cfg.breakProgress) SetModuleStatusLegacy("breakprogress", "");
    if (!env || !cfg.breakProgress || !g_mcInstance || !g_thePlayerField || !g_theWorldField) {
        LockGuard lk(g_legacyBreaksMutex);
        g_legacyBreaks.clear();
        return;
    }
    ResolveBreakProgressLegacy(env);
    const bool othersReady = g_bpRenderGlobalField18 && g_bpDamagedBlocksField18 && g_bpMinerIdField18 &&
        g_bpPositionField18 && g_bpStageField18 && g_bpMapValues18 && g_bpCollectionToArray18;
    const bool selfReady = g_playerControllerField && g_bpCurrentBlockField18 && g_bpCurDamageField18;
    if (!othersReady && !selfReady) {
        SetModuleStatusLegacy("breakprogress", "Missing RenderGlobal.damagedBlocks and PlayerControllerMP mappings");
        LockGuard lk(g_legacyBreaksMutex);
        g_legacyBreaks.clear();
        return;
    }
    SetModuleStatusLegacy("breakprogress", othersReady ? "" : "Only your own mining is shown (damagedBlocks mapping missing)");

    std::vector<aoko::ui::BreakTag> local;
    jobject self = env->GetObjectField(g_mcInstance, g_thePlayerField);
    jobject world = env->GetObjectField(g_mcInstance, g_theWorldField);
    if (env->ExceptionCheck()) { env->ExceptionClear(); self = nullptr; world = nullptr; }
    jint selfId = -1;
    if (self && g_bpGetEntityId18) {
        selfId = env->CallIntMethod(self, g_bpGetEntityId18);
        if (env->ExceptionCheck()) { env->ExceptionClear(); selfId = -1; }
    }

    if (selfReady) {
        jobject ctrl = env->GetObjectField(g_mcInstance, g_playerControllerField);
        if (env->ExceptionCheck()) { env->ExceptionClear(); ctrl = nullptr; }
        if (ctrl) {
            float dmg = env->GetFloatField(ctrl, g_bpCurDamageField18);
            jobject pos = env->GetObjectField(ctrl, g_bpCurrentBlockField18);
            if (env->ExceptionCheck()) { env->ExceptionClear(); dmg = 0.0f; pos = nullptr; }
            int bx, by, bz;
            if (dmg > 0.0f && ReadLegacyBlockPos(env, pos, &bx, &by, &bz)) {
                aoko::ui::BreakTag rec;
                rec.x = bx + 0.5; rec.y = by + 0.5; rec.z = bz + 0.5;
                rec.percent = lc::beta::BreakDamageToPercent(dmg);
                rec.self = true;
                local.push_back(rec);
            }
            if (pos) env->DeleteLocalRef(pos);
            env->DeleteLocalRef(ctrl);
        }
    }

    if (othersReady && world) {
        jobject rg = env->GetObjectField(g_mcInstance, g_bpRenderGlobalField18);
        jobject map = rg ? env->GetObjectField(rg, g_bpDamagedBlocksField18) : nullptr;
        jobject values = map ? env->CallObjectMethod(map, g_bpMapValues18) : nullptr;
        jobjectArray arr = values ? (jobjectArray)env->CallObjectMethod(values, g_bpCollectionToArray18) : nullptr;
        if (env->ExceptionCheck()) { env->ExceptionClear(); arr = nullptr; }
        const int n = arr ? (std::min)(64, (int)env->GetArrayLength(arr)) : 0;
        for (int i = 0; i < n; ++i) {
            jobject prog = env->GetObjectArrayElement(arr, i);
            if (env->ExceptionCheck()) { env->ExceptionClear(); break; }
            if (!prog) continue;
            jint miner = env->GetIntField(prog, g_bpMinerIdField18);
            jint stage = env->GetIntField(prog, g_bpStageField18);
            jobject pos = env->GetObjectField(prog, g_bpPositionField18);
            if (env->ExceptionCheck()) { env->ExceptionClear(); env->DeleteLocalRef(prog); continue; }
            int bx, by, bz;
            if (miner != selfId && stage >= 0 && ReadLegacyBlockPos(env, pos, &bx, &by, &bz)) {
                aoko::ui::BreakTag rec;
                rec.x = bx + 0.5; rec.y = by + 0.5; rec.z = bz + 0.5;
                rec.percent = lc::beta::BreakStageToPercent(stage);
                rec.self = false;
                if (g_bpGetEntityById18) {
                    jobject breaker = env->CallObjectMethod(world, g_bpGetEntityById18, miner);
                    if (env->ExceptionCheck()) { env->ExceptionClear(); breaker = nullptr; }
                    if (breaker) {
                        if (g_bpEntityPlayerCls18 && env->IsInstanceOf(breaker, g_bpEntityPlayerCls18) == JNI_TRUE)
                            rec.breaker = GetStablePlayerName(env, breaker);
                        env->DeleteLocalRef(breaker);
                    }
                }
                local.push_back(rec);
            }
            if (pos) env->DeleteLocalRef(pos);
            env->DeleteLocalRef(prog);
        }
        if (arr) env->DeleteLocalRef(arr);
        if (values) env->DeleteLocalRef(values);
        if (map) env->DeleteLocalRef(map);
        if (rg) env->DeleteLocalRef(rg);
    }
    if (world) env->DeleteLocalRef(world);
    if (self) env->DeleteLocalRef(self);
    LockGuard lk(g_legacyBreaksMutex);
    g_legacyBreaks.swap(local);
}

void RenderBreakProgressLegacy(int w, int h, const Config& config) {
    if (!config.breakProgress) return;
    static thread_local std::vector<aoko::ui::BreakTag> recs;
    { LockGuard lk(g_legacyBreaksMutex); recs = g_legacyBreaks; }
    if (recs.empty()) return;
    BgCamState18 cam = SnapshotOverlayCamera18();
    if (!cam.camFound || !cam.matsOk) return;
    auto project = [&](double x, double y, double z, float* sx, float* sy) {
        return WorldToScreen(x - cam.camX, y - cam.camY, z - cam.camZ, cam.view, cam.proj, w, h, *sx, *sy);
    };
    aoko::ui::BetaOverlayInput input;
    input.breakTags = &recs;
    aoko::ui::DrawBetaOverlays(ImGui::GetForegroundDrawList(), ImGui::GetBackgroundDrawList(),
                               w, h, BuildOverlayUiTheme(ResolveOverlayTheme(config.guiTheme)),
                               input, project);
}

static bool IsWorldTransitionActive() {
    LockGuard lk(g_worldTransitionMutex);
    return g_worldTransitionActive;
}

static bool WorldTransitionRequiresWorld() {
    LockGuard lk(g_worldTransitionMutex);
    return g_worldTransitionRequiresWorld;
}

static void ResetLegacyRuntimeState(JNIEnv* env, const char* reason) {
    lc::game::Mc189GameView view = LegacyGameView(env, nullptr);
    g_backtrack.reset(env, g_bridgeContext);
    g_autoRodModule.reset(g_bridgeContext, view);
    g_blockInModule.reset(g_bridgeContext, view);
    g_clutchModule.reset(view);
    g_sprintWTapModule.reset(g_bridgeContext, view);
    g_jumpResetModule.reset(g_bridgeContext, view);
    g_throwPotModule.reset(g_bridgeContext, view);
    g_autoHealModule.reset(g_bridgeContext, view);
    g_autoToolModule.reset(g_bridgeContext, view);
    g_velocityModule.reset(g_bridgeContext, view);
    g_sharedModules.resetAll(g_bridgeContext, view);
    freecam_jvmti::Reset(env, g_bridgeContext, true, false);
    freecam_jvmti::InvalidateMappings(env);
    g_reachModule.clearState(g_bridgeContext);
    g_antiDebuffModule.reset();
    g_speedBridgeModule.shutdown(g_bridgeContext, view);
    ResetFightStatusState18();
    g_exclusiveArbiter.Release(lc::ExclusiveResource::UseItem, lc::ExclusiveOwner::KillAuraBlock);

    { LockGuard lk(g_overlayChestsMutex18); g_overlayChests18.clear(); }
    g_baseFinder18.clearData();
    InterlockedExchange(&g_baseFinder18.resetPending, 1);
    { LockGuard lk(g_blockEspListMutex); g_blockEspList.clear(); }
    { LockGuard lk(g_bedPlateListMutex); g_bedPlateList.clear(); }
    { LockGuard lk(g_blockScanJniMutex); g_blockEspChunkCache18.clear(); g_bedPlatesChunkCache18.clear(); }
    { LockGuard lk(g_bgCamMutex18); g_bgCamState18 = BgCamState18(); }
    { LockGuard lk(g_pixelPartyMutex); g_pixelPartySnap = PixelPartySnap(); }
    ClearLegacyOverlayPlayers();
    ResetDisplayHealthRuntimeState18();
    g_renderWorldEpoch18.fetch_add(1, std::memory_order_acq_rel);
    lc::render_frame::SetCaptureContext(0, false);
    ClearLegacyTrajectory();
    // MurderMystery owns unsynchronized JVM refs and is cleared by the overlay
    // scan thread once the transition gate makes worldReady false.
    { LockGuard lk(g_legacyBreaksMutex); g_legacyBreaks.clear(); }
    lc::game::ResetMc189ViewCaches(env);

    if (reason && *reason) {
        Log(std::string("Runtime state reset (") + reason + ")");
    }
}

static bool LegacyTransitionResetPending() {
    LockGuard lk(g_worldTransitionMutex);
    return g_worldTransitionResetPending;
}

// Complete the runtime-cache teardown for a world transition once Premotion's
// bounded callback drain succeeds. Returns false while cleanup is still
// deferred; callers keep the transition gate active and retry at the top of
// the client loop after RetrySuspendCleanup.
static bool CompleteLegacyTransitionReset(JNIEnv* env) {
    std::string reason;
    {
        LockGuard lk(g_worldTransitionMutex);
        if (!g_worldTransitionResetPending) return true;
        reason = g_worldTransitionResetReason;
    }
    if (!ka_premotion::SuspendForWorldChange(env)) return false;
    {
        LockGuard jniLk(g_stateJniMutex);
        ResetLegacyRuntimeState(env, reason.empty() ? nullptr : reason.c_str());
    }
    {
        LockGuard lk(g_worldTransitionMutex);
        g_worldTransitionResetPending = false;
        g_worldTransitionResetReason.clear();
    }
    return true;
}

static void ScheduleWorldTransition(JNIEnv* env, const char* reason) {
    {
        LockGuard lk(g_worldTransitionMutex);
        const bool wasActive = g_worldTransitionActive;
        g_worldTransitionActive = true;
        if (!wasActive) g_worldTransitionRequiresWorld = true;
        g_worldTransitionResetPending = true;
        if (reason && *reason) g_worldTransitionResetReason = reason;
    }
    InterlockedExchange(&g_worldTransitionReadyPolls, 0);
    if (!CompleteLegacyTransitionReset(env)) {
        static DWORD s_lastDeferredResetLogMs = 0;
        const DWORD now = GetTickCount();
        if (now - s_lastDeferredResetLogMs >= 1000) {
            s_lastDeferredResetLogMs = now;
            Log("World transition: reset deferred; waiting for Premotion callbacks to drain.");
        }
    }
}

static void CancelWorldTransition(JNIEnv* env) {
    bool wasActive = false;
    {
        LockGuard lk(g_worldTransitionMutex);
        wasActive = g_worldTransitionActive;
        g_worldTransitionActive = false;
        g_worldTransitionRequiresWorld = true;
        g_worldTransitionResetPending = false;
        g_worldTransitionResetReason.clear();
    }
    InterlockedExchange(&g_worldTransitionReadyPolls, 0);
    if (!wasActive) return;

    // Do not resume Premotion with stale KillAura gate inputs.
    g_killAuraRuntime.ResetCombatState(true);
    g_killAuraGate.ClearForWorldTransition();
    g_killAuraHasTarget = false;
    g_killAuraBlocking = false;
    g_killAuraControllerHittingField = nullptr;
    g_killAuraPhase18 = killaura::KA_PHASE_NO_TARGET;
    KillAuraResetState(env);
    if (env) ka_premotion::ClearPendingAttack(env);
    if (!ka_premotion::ResumeAfterWorldChange())
        Log("World transition: cancelled; Premotion resume deferred.");
}

static bool TryCompleteWorldTransition(JNIEnv* env, bool inWorldNow) {
    if (!env || !IsWorldTransitionActive()) return false;
    // Keep the transition gate closed until a deferred Premotion suspend
    // cleanup completes, so modules never resume over stale callback bindings.
    if (ka_premotion::IsSuspendCleanupPending() || LegacyTransitionResetPending()) {
        InterlockedExchange(&g_worldTransitionReadyPolls, 0);
        return false;
    }

    const bool requiresWorld = WorldTransitionRequiresWorld();
    if (requiresWorld) {
        if (!inWorldNow || !HasLiveWorld(env) || !HasLivePlayer(env)) {
            InterlockedExchange(&g_worldTransitionReadyPolls, 0);
            return false;
        }
    }

    const LONG readyPolls = InterlockedIncrement(&g_worldTransitionReadyPolls);
    if (readyPolls < 3) return false;

    {
        LockGuard lk(g_worldTransitionMutex);
        g_worldTransitionActive = false;
    }
    InterlockedExchange(&g_worldTransitionReadyPolls, 0);
    if (ka_premotion::ResumeAfterWorldChange())
        Log("World transition: legacy overlay/modules resumed.");
    else
        Log("World transition: legacy overlay/modules resumed; Premotion resume deferred.");
    return true;
}

static void UpdateBaseFinderLegacy(JNIEnv* env, const Config& cfg) {
    if (!env || !cfg.baseFinder || !g_mapped || !g_mcInstance) return;
    if (!g_theWorldField || !g_loadedTileEntityListField || !g_listSizeMethod || !g_listGetMethod ||
        !g_thePlayerField || !g_posXField || !g_posYField || !g_posZField ||
        !g_tileEntityPosField || !g_blockPosGetX || !g_blockPosGetY || !g_blockPosGetZ) {
        LockGuard overlayJni(g_renderJniMutex);
        TryResolvePlayerCoreMappings(env);
        TryResolveChestEspMappings(env);
        TryResolveWorldMappings(env);
    }
    lc::BaseFinderLegacyHost host;
    host.runtime = &g_baseFinder18;
    host.ctx = &g_bridgeContext;
    host.logPath = &g_logPath;
    host.mcInstance = g_mcInstance;
    host.theWorldField = g_theWorldField;
    host.thePlayerField = g_thePlayerField;
    host.loadedTileEntityListField = g_loadedTileEntityListField;
    host.loadedEntityListField = g_loadedEntityListField;
    host.tileEntityPosField = g_tileEntityPosField;
    host.posXField = g_posXField;
    host.posYField = g_posYField;
    host.posZField = g_posZField;
    host.hurtTimeField = g_hurtTimeField;
    host.listSizeMethod = g_listSizeMethod;
    host.listGetMethod = g_listGetMethod;
    host.blockPosGetX = g_blockPosGetX;
    host.blockPosGetY = g_blockPosGetY;
    host.blockPosGetZ = g_blockPosGetZ;
    host.worldGetChunk = &g_worldGetChunk18;
    host.chunkGetStorageArray = &g_chunkGetStorageArray18;
    host.storageGet = &g_storageGet18;
    host.blockStateGetBlock = &g_blockStateGetBlockMethod;
    host.blockGetUnlocalizedName = &g_blockGetUnlocalizedNameMethod;
    { LockGuard lk(g_stateMutex); host.screenOpen = ShouldHideWorldRenderModules(g_gameState); }
    host.getClassName = GetClassNameFromClass;
    host.getBlockIdAt = LegacyGetBlockIdAtAny;
    host.isSessionHelperLoaded = SessionHelperBridge::IsLoaded;
    host.registerClientDrain = SessionHelperBridge::RegisterClientDrainHandler;
    host.scheduleClientDrain = SessionHelperBridge::ScheduleClientDrain;
    lc::UpdateBaseFinder189(env, cfg, host);
}

static void RenderBaseFinderLegacy(int w, int h, const Config& config, const lc::HudLayout& hudLayout) {
    if (!config.baseFinder) return;
    static thread_local std::vector<lc::BaseSite> sites;
    BgCamState18 cam = SnapshotOverlayCamera18();
    if (!cam.camFound || !cam.matsOk) return;
    g_baseFinder18.snapshotRenderSites(cam.camX, cam.camY, cam.camZ, sites);
    if (sites.empty()) return;

    OverlayTheme theme = ResolveOverlayTheme(config.guiTheme);
    aoko::ui::EspBaseFinderOptions opts;
    opts.columns = config.baseFinderColumns;
    opts.tracers = config.baseFinderTracers;
    opts.hud = config.baseFinderHud;
    auto project = [&](double x, double y, double z, float* sx, float* sy) {
        return WorldToScreen(x - cam.camX, y - cam.camY, z - cam.camZ, cam.view, cam.proj, w, h, *sx, *sy);
    };
    aoko::ui::DrawBaseFinder(ImGui::GetForegroundDrawList(), w, h, sites,
                             cam.camX, cam.camY, cam.camZ, cam.yaw, opts, hudLayout,
                             BuildOverlayUiTheme(theme), project);
}

static DWORD WINAPI OverlayScanThreadProc18(LPVOID) {
    JNIEnv* env = JniEnv::Get(g_jvm);
    if (!env) return 1;
    DWORD lastChestEspScanMs = 0;
    DWORD lastBaseFinderScanMs = 0;
    DWORD lastPlayerScanMs = 0;
    DWORD lastPlayerTickPollMs = 0;
    DWORD lastCameraMs = 0;
    DWORD lastTntScanMs = 0;
    DWORD lastVisualJumpMs = 0;
    DWORD lastTrajectoryMs = 0;
    DWORD lastMurderMysteryMs = 0;
    DWORD lastBreakProgressMs = 0;
    int lastVisualPlayerTick = -1;
    bool visualTickSeeded = false;
    jfieldID overlayTicksExistedField = nullptr;
    bool chestEspScanWasEnabled = false;
    bool entityProducerWasEnabled = false;
    while (IsBridgeRunning()) {
        const unsigned long long scanLoopPerfStarted =
            lc::NativePerfDiagnosticsShared().Enabled() ? lc::NativePerfTimestamp() : 0;
        Config cfg;
        { LockGuard lk(g_configMutex); cfg = g_config; }
        GameState stateSnap;
        { LockGuard lk(g_stateMutex); stateSnap = g_gameState; }

        const bool inWorld = stateSnap.inWorld && g_mapped && g_mcInstance;
        const bool worldReady = inWorld && !ShouldHideWorldRenderModules(stateSnap) &&
            !IsWorldTransitionActive();
        const DWORD nowMs = GetTickCount();
        g_visuals.sync(worldReady ? g_renderWorldEpoch18.load() : 0,
            cfg.hitParticles || (cfg.closestPlayerInfo && cfg.closestPlayerMode == 1),
            cfg.hitParticles, cfg.jumpCircles);
        const bool entityProducerEnabled =
            cfg.nametags || cfg.nickHiderEnabled || cfg.hitParticles || cfg.closestPlayerInfo ||
            cfg.aimAssist || cfg.fightStatus ||
            (cfg.nametags && cfg.nametagHideVanilla) ||
            cfg.fireballWarning || lc::NeedsPlayerOverlays(cfg) ||
            LegacyNametagSuppressionHasState();
        const bool chestEspScanEnabled = cfg.chestEsp;
        const bool baseFinderScanEnabled = cfg.baseFinder;
        const bool chunkScanEnabled = cfg.blockEsp || cfg.bedPlates;
        const bool overlayWork =
            entityProducerEnabled || chestEspScanEnabled || baseFinderScanEnabled || chunkScanEnabled || cfg.tntTimer || cfg.jumpCircles ||
            cfg.trajectories || cfg.murderMystery || cfg.breakProgress ||
            cfg.freecam || freecam_jvmti::IsActive() ||
            entityProducerWasEnabled || chestEspScanWasEnabled;
        const unsigned int playerInterval = lc::PlayerOverlayIntervalMs(cfg.aimAssist);
        {
            LockGuard overlayJni(g_renderJniMutex);
            if (worldReady) {
                if (overlayWork) {
                    const bool rfActive = lc::render_frame::IsHookActive();
                    const ULONGLONG rfLast = lc::render_frame::LastFrameMs();
                    const bool rfStale = !rfActive || rfLast == 0 || (GetTickCount64() - rfLast > 250);
                    if (rfStale && lc::IsTelemetryIntervalDue(nowMs, lastCameraMs, lc::kCameraFallbackIntervalMs)) {
                        ReadCameraState18(env);
                        lastCameraMs = nowMs;
                    }
                    if (entityProducerEnabled) {
                        bool shouldRunPlayerScan =
                            lc::IsTelemetryIntervalDue(nowMs, lastPlayerScanMs, playerInterval);
                        if (!shouldRunPlayerScan &&
                            lc::IsTelemetryIntervalDue(nowMs, lastPlayerTickPollMs, lc::kVisualTickPollIntervalMs)) {
                            lastPlayerTickPollMs = nowMs;
                            if (g_thePlayerField) {
                                jobject playerObj = env->GetObjectField(g_mcInstance, g_thePlayerField);
                                if (env->ExceptionCheck()) { env->ExceptionClear(); playerObj = nullptr; }
                                if (playerObj) {
                                    if (!overlayTicksExistedField) {
                                        jclass pCls = env->GetObjectClass(playerObj);
                                        if (pCls) {
                                            lc::EnsureFieldID(env, pCls, &overlayTicksExistedField,
                                                {"ticksExisted", "field_70173_aa"}, "I");
                                            env->DeleteLocalRef(pCls);
                                        }
                                    }
                                    if (overlayTicksExistedField) {
                                        const int curTick = env->GetIntField(playerObj, overlayTicksExistedField);
                                        if (!env->ExceptionCheck()) {
                                            if (!visualTickSeeded || curTick != lastVisualPlayerTick) {
                                                lastVisualPlayerTick = curTick;
                                                visualTickSeeded = true;
                                                shouldRunPlayerScan = true;
                                            }
                                        } else {
                                            env->ExceptionClear();
                                        }
                                    }
                                    env->DeleteLocalRef(playerObj);
                                }
                            }
                        }
                        if (shouldRunPlayerScan) {
                            lc::NativePerfScope playerScanPerf(lc::PERF_PLAYER_SCAN);
                            UpdatePlayerListOverlayLegacy(env, cfg);
                            lastPlayerScanMs = nowMs;
                        }
                    } else if (entityProducerWasEnabled) {
                        visualTickSeeded = false;
                        lastPlayerTickPollMs = 0;
                        ClearLegacyOverlayPlayers();
                        ResetFightStatusState18();
                    }
                    entityProducerWasEnabled = entityProducerEnabled;

                    if (cfg.jumpCircles && lc::IsTelemetryIntervalDue(nowMs, lastVisualJumpMs, 25)) {
                        g_visuals.jump(env, g_mcInstance, g_thePlayerField, false);
                        lastVisualJumpMs = nowMs;
                    }
                    if (cfg.tntTimer) {
                        if (lc::IsTelemetryIntervalDue(nowMs, lastTntScanMs, 50)) {
                            UpdateTntScanLegacy(env, cfg);
                            lastTntScanMs = nowMs;
                        }
                    } else {
                        LockGuard lk(g_legacyTntMutex);
                        g_legacyTntRecords.clear();
                    }

                    if (cfg.trajectories) {
                        if (lc::IsTelemetryIntervalDue(nowMs, lastTrajectoryMs, lc::kTrajectoryIntervalMs)) {
                            UpdateTrajectoriesLegacy(env, cfg);
                            lastTrajectoryMs = nowMs;
                        }
                    } else {
                        ClearLegacyTrajectory();
                    }
                    if (cfg.murderMystery) {
                        if (lc::IsTelemetryIntervalDue(nowMs, lastMurderMysteryMs, lc::kMurderMysteryIntervalMs)) {
                            UpdateMurderMysteryLegacy(env, cfg);
                            lastMurderMysteryMs = nowMs;
                        }
                    } else {
                        ClearLegacyMurderMystery(env);
                    }
                    if (cfg.breakProgress) {
                        if (lc::IsTelemetryIntervalDue(nowMs, lastBreakProgressMs, lc::kBreakProgressIntervalMs)) {
                            UpdateBreakProgressLegacy(env, cfg);
                            lastBreakProgressMs = nowMs;
                        }
                    } else {
                        LockGuard lk(g_legacyBreaksMutex);
                        g_legacyBreaks.clear();
                    }

                    const bool chestEspScanDue =
                        !chestEspScanWasEnabled ||
                        lc::IsTelemetryIntervalDue(nowMs, lastChestEspScanMs, lc::kChestEspScanIntervalMs);
                    if (chestEspScanEnabled && chestEspScanDue) {
                        lc::NativePerfScope chestScanPerf(lc::PERF_CHEST_SCAN);
                        UpdateChestListLegacy(env, cfg);
                        lastChestEspScanMs = nowMs;
                    } else if (!chestEspScanEnabled && chestEspScanWasEnabled) {
                        UpdateChestListLegacy(env, cfg);
                    }
                    chestEspScanWasEnabled = chestEspScanEnabled;
                }
            }
        }

        if (InterlockedExchange(&g_baseFinder18.resetPending, 0) != 0) {
            lc::ResetBaseFinder189(env, g_baseFinder18, true, g_logPath);
        }
        if (worldReady && baseFinderScanEnabled &&
            lc::IsTelemetryIntervalDue(nowMs, lastBaseFinderScanMs, lc::kBaseFinderScanIntervalMs)) {
            UpdateBaseFinderLegacy(env, cfg);
            lastBaseFinderScanMs = nowMs;
        }

        // BlockESP / BedPlates chunk scans can be very expensive during chunk reloads. Run
        // them outside g_renderJniMutex (the function self-locks on g_blockScanJniMutex) so a
        // long scan never stalls the camera / nametag / chest-ESP producers above.
        if (worldReady && overlayWork && chunkScanEnabled) {
            lc::NativePerfScope sectionScanPerf(lc::PERF_BLOCK_SCAN);
            UpdateSectionChunkScansLegacy(env, cfg);
        }

        {
            LockGuard overlayJni(g_renderJniMutex);
            if (!worldReady) {
                if (entityProducerWasEnabled) {
                    ClearLegacyOverlayPlayers();
                    ResetFightStatusState18();
                }
                entityProducerWasEnabled = false;
                visualTickSeeded = false;
                lastPlayerTickPollMs = 0;
                chestEspScanWasEnabled = false;
                { LockGuard lk(g_overlayChestsMutex18); g_overlayChests18.clear(); }
                if (!inWorld) {
                    overlayTicksExistedField = nullptr;
                    g_overlayTickField18 = nullptr;
                    g_overlayTickAttempted18 = false;
                    { LockGuard lk(g_overlayPlayersMutex18); g_playerTickStamps18.clear(); }
                    lc::ResetBaseFinder189(env, g_baseFinder18, true, g_logPath);
                }
                { LockGuard lk(g_blockEspListMutex); g_blockEspList.clear(); }
                { LockGuard lk(g_bedPlateListMutex); g_bedPlateList.clear(); }
                ClearLegacyTrajectory();
                ClearLegacyMurderMystery(env);
                { LockGuard lk(g_legacyBreaksMutex); g_legacyBreaks.clear(); }
                { LockGuard lk(g_bgCamMutex18); g_bgCamState18 = BgCamState18(); }
            }
        }
        lc::RecordNativePerfSince(lc::PERF_SCAN_LOOP, scanLoopPerfStarted);
        unsigned int sleepMs = lc::kWorkerIdleIntervalMs;
        if (worldReady) {
            const DWORD sleepNow = GetTickCount();
            const bool camFallbackSleepNeeded = overlayWork &&
                (!lc::render_frame::IsHookActive() ||
                 lc::render_frame::LastFrameMs() == 0 ||
                 (GetTickCount64() - lc::render_frame::LastFrameMs() > 250));
            lc::ConsiderJobSleep(
                &sleepMs, sleepNow, lastCameraMs, lc::kCameraFallbackIntervalMs, camFallbackSleepNeeded);
            lc::ConsiderJobSleep(
                &sleepMs, sleepNow, lastPlayerTickPollMs, lc::kVisualTickPollIntervalMs, entityProducerEnabled);
            lc::ConsiderJobSleep(
                &sleepMs, sleepNow, lastChestEspScanMs, lc::kChestEspScanIntervalMs, chestEspScanEnabled);
            lc::ConsiderJobSleep(
                &sleepMs, sleepNow, lastBaseFinderScanMs, lc::kBaseFinderScanIntervalMs, baseFinderScanEnabled);
            lc::ConsiderJobSleep(
                &sleepMs, sleepNow, g_lastBlockEspScanMs, lc::kBlockEspScanIntervalMs, cfg.blockEsp);
            lc::ConsiderJobSleep(
                &sleepMs, sleepNow, g_lastBedPlatesScanMs, lc::kBedPlatesScanIntervalMs, cfg.bedPlates);
            lc::ConsiderJobSleep(
                &sleepMs, sleepNow, lastVisualJumpMs, 25, cfg.jumpCircles);
            lc::ConsiderJobSleep(
                &sleepMs, sleepNow, lastTntScanMs, 50, cfg.tntTimer);
            lc::ConsiderJobSleep(
                &sleepMs, sleepNow, lastTrajectoryMs, lc::kTrajectoryIntervalMs, cfg.trajectories);
            lc::ConsiderJobSleep(
                &sleepMs, sleepNow, lastMurderMysteryMs, lc::kMurderMysteryIntervalMs, cfg.murderMystery);
            lc::ConsiderJobSleep(
                &sleepMs, sleepNow, lastBreakProgressMs, lc::kBreakProgressIntervalMs, cfg.breakProgress);
        }
        if (sleepMs > 0) Sleep(sleepMs);
    }
    lc::ResetBaseFinder189(env, g_baseFinder18, true, g_logPath);
    JniEnv::DetachThisThread(g_jvm);
    return 0;
}

static void StartBackgroundThreadsIfNeeded() {
    static volatile LONG s_started = 0;
    if (!g_jvm || InterlockedCompareExchange(&s_started, 1, 0) != 0) return;
    g_legacyScanThreadHandle = CreateThread(nullptr, 0, OverlayScanThreadProc18, nullptr, 0, nullptr);
    g_legacyFastPollThreadHandle = CreateThread(nullptr, 0, FastPollThreadProc18, nullptr, 0, nullptr);
    Log("Background JNI threads started (camera poll + overlay scan).");
}

void RenderBlockESP(
    int w,
    int h,
    const Config& config,
    const lc::HudLayout& hudLayout) {
    if (!config.blockEsp) return;

    static thread_local std::vector<BlockEspData18> blocks;
    { LockGuard lk(g_blockEspListMutex); blocks = g_blockEspList; }
    if (blocks.empty()) return;
    static thread_local std::vector<lc::BlockEspTargetDef> targets;
    { LockGuard tlk(g_blockEspTargetsMutex); targets = g_blockEspTargets; }

    BgCamState18 cam = SnapshotOverlayCamera18();
    if (!cam.camFound || !cam.matsOk) return;
    const Matrix4x4& view = cam.view;
    const Matrix4x4& proj = cam.proj;
    const double vX = cam.camX, vY = cam.camY, vZ = cam.camZ;

    OverlayTheme blockTheme = ResolveOverlayTheme(config.guiTheme);
    aoko::ui::EspBlockEspOptions options;
    options.boxes = config.blockEspBoxes;
    options.mode3d = config.blockEsp3d;
    options.tracers = config.blockEspTracers;
    options.hud = config.blockEspHud;
    options.minBoxCorners = 8;
    auto project = [&](double x, double y, double z, float* sx, float* sy) {
        return WorldToScreen(x - vX, y - vY, z - vZ, view, proj, w, h, *sx, *sy);
    };
    aoko::ui::DrawBlockEsp(ImGui::GetForegroundDrawList(), w, h, blocks, targets,
                           options, hudLayout, BuildOverlayUiTheme(blockTheme), project);
}

void RenderBedPlates(int w, int h, const Config& config) {
    if (!config.bedPlates) return;

    static thread_local std::vector<BedPlateRenderData> plates;
    { LockGuard lk(g_bedPlateListMutex); plates = g_bedPlateList; }
    if (plates.empty()) return;

    BgCamState18 cam = SnapshotOverlayCamera18();
    if (!cam.camFound || !cam.matsOk) return;
    const Matrix4x4& view = cam.view;
    const Matrix4x4& proj = cam.proj;
    const double vX = cam.camX, vY = cam.camY, vZ = cam.camZ;
    auto project = [&](double x, double y, double z, float* sx, float* sy) {
        return WorldToScreen(x - vX, y - vY, z - vZ, view, proj, w, h, *sx, *sy);
    };
    aoko::ui::DrawBedPlates(ImGui::GetForegroundDrawList(), w, h, plates,
                            config.bedPlatesShowDistance,
                            ResolveOverlayTheme(config.guiTheme), project);
}

void RenderFireballWarning(int w, int h, const Config& config) {
    if (!config.fireballWarning) return;
    static thread_local std::vector<OverlayPlayer18> players;
    { LockGuard lk(g_overlayPlayersMutex18); players = g_overlayPlayers18; }
    if (players.empty()) return;
    BgCamState18 cam = SnapshotOverlayCamera18();
    if (!cam.camFound) return;
    const double vX = cam.camX, vY = cam.camY, vZ = cam.camZ;
    const bool matsOk = cam.matsOk;

    std::vector<aoko::ui::FireballTarget> targets;
    targets.reserve(players.size());
    for (const auto& rec : players) {
        if (!lc::IsFireballHolderText(rec.heldText)) continue;
        aoko::ui::FireballTarget t;
        t.x = rec.iX; t.y = rec.iY; t.z = rec.iZ;
        t.name = rec.displayName.c_str();
        t.dist = rec.dist;
        targets.push_back(t);
    }
    if (targets.empty()) return;

    auto project = [&](double x, double y, double z, float* sx, float* sy) {
        if (!matsOk) return false;
        return WorldToScreen(x - vX, y - vY, z - vZ, cam.view, cam.proj, w, h, *sx, *sy);
    };
    aoko::ui::DrawFireballWarning(ImGui::GetForegroundDrawList(), w, h,
                                  ResolveOverlayTheme(config.guiTheme),
                                  config.fireballWarningBox, config.fireballWarningArrow,
                                  targets, vX, vZ, cam.yaw, project, config.fireballWarning3d);
}

static void UpdateTntScanLegacy(JNIEnv* env, const Config& cfg) {
    if (!env || !cfg.tntTimer || !g_mcInstance || !g_theWorldField) {
        LockGuard lk(g_legacyTntMutex);
        g_legacyTntRecords.clear();
        return;
    }
    jobject world = env->GetObjectField(g_mcInstance, g_theWorldField);
    if (!world || env->ExceptionCheck()) { env->ExceptionClear(); return; }

    if (!g_loadedEntityListField) {
        jclass worldClass = env->GetObjectClass(world);
        if (worldClass) {
            g_loadedEntityListField = env->GetFieldID(worldClass, "loadedEntityList", "Ljava/util/List;");
            if (!g_loadedEntityListField) {
                env->ExceptionClear();
                g_loadedEntityListField = lc::FieldID(env, worldClass, "field_72996_f", "Ljava/util/List;");
            }
            if (env->ExceptionCheck()) env->ExceptionClear();
            env->DeleteLocalRef(worldClass);
        }
    }
    if (!g_loadedEntityListField) {
        env->DeleteLocalRef(world);
        return;
    }

    jobject entList = env->GetObjectField(world, g_loadedEntityListField);
    if (!entList || env->ExceptionCheck()) {
        env->ExceptionClear();
        env->DeleteLocalRef(world);
        return;
    }

    if (!g_tntPrimedClass) {
        jobject gcl = GetGameClassLoader(env);
        jclass c = gcl ? LoadClassWithLoader(env, gcl, "net.minecraft.entity.item.EntityTNTPrimed") : nullptr;
        if (!c) c = lc::FindClass(env, "net/minecraft/entity/item/EntityTNTPrimed");
        if (c && !env->ExceptionCheck()) {
            g_tntPrimedClass = (jclass)env->NewGlobalRef(c);
            g_tntFuseField = env->GetFieldID(c, "fuse", "I");
            if (!g_tntFuseField) { env->ExceptionClear(); g_tntFuseField = lc::FieldID(env, c, "field_70516_a", "I"); }
            if (env->ExceptionCheck()) env->ExceptionClear();
            env->DeleteLocalRef(c);
        } else if (env->ExceptionCheck()) {
            env->ExceptionClear();
        }
    }
    SetModuleStatusLegacy("tnttimer", g_tntPrimedClass ? "" : "EntityTNTPrimed class did not load");
    if (!g_tntPrimedClass) {
        env->DeleteLocalRef(entList);
        env->DeleteLocalRef(world);
        return;
    }

    if (!g_listSizeMethod || !g_listGetMethod) {
        jclass listCls = env->GetObjectClass(entList);
        if (listCls) {
            if (!g_listSizeMethod) g_listSizeMethod = env->GetMethodID(listCls, "size", "()I");
            if (!g_listGetMethod) g_listGetMethod = env->GetMethodID(listCls, "get", "(I)Ljava/lang/Object;");
            if (env->ExceptionCheck()) env->ExceptionClear();
            env->DeleteLocalRef(listCls);
        }
    }
    if (!g_listSizeMethod || !g_listGetMethod) {
        env->DeleteLocalRef(entList);
        env->DeleteLocalRef(world);
        return;
    }

    jint size = env->CallIntMethod(entList, g_listSizeMethod);
    if (env->ExceptionCheck()) { env->ExceptionClear(); size = 0; }
    if (size > 500) size = 500;

    std::vector<LegacyTntRecord> localTnt;
    for (jint i = 0; i < size; ++i) {
        jobject ent = env->CallObjectMethod(entList, g_listGetMethod, i);
        if (env->ExceptionCheck() || !ent) { env->ExceptionClear(); continue; }
        if (env->IsInstanceOf(ent, g_tntPrimedClass) == JNI_TRUE) {
            int fuse = g_tntFuseField ? env->GetIntField(ent, g_tntFuseField) : 80;
            if (env->ExceptionCheck()) { env->ExceptionClear(); fuse = 80; }

            double ex = env->GetDoubleField(ent, g_posXField);
            double ey = env->GetDoubleField(ent, g_posYField);
            double ez = env->GetDoubleField(ent, g_posZField);
            if (env->ExceptionCheck()) { env->ExceptionClear(); }
            else {
                LegacyTntRecord rec;
                rec.x = ex;
                rec.y = ey + 0.9;
                rec.z = ez;
                rec.fuseSeconds = (float)fuse / 20.0f;
                rec.sampleMs = GetTickCount64();
                localTnt.push_back(rec);
            }
        }
        env->DeleteLocalRef(ent);
    }

    env->DeleteLocalRef(entList);
    env->DeleteLocalRef(world);

    {
        LockGuard lk(g_legacyTntMutex);
        g_legacyTntRecords.swap(localTnt);
    }
}

void RenderPlayerOverlaysLegacy(int w, int h, const Config& config, const lc::HudLayout& hudLayout) {
    if (!lc::NeedsPlayerOverlays(config)) return;
    static thread_local std::vector<OverlayPlayer18> snap;
    {
        LockGuard lk(g_overlayPlayersMutex18);
        snap = g_overlayPlayers18;
    }
    BgCamState18 cam = SnapshotOverlayCamera18();
    if (!cam.camFound) return;

    static thread_local std::vector<aoko::ui::EspPlayerRenderData> players;
    players.clear();
    players.reserve(snap.size());
    const DWORD overlayNowMs = GetTickCount();
    for (const auto& p : snap) {
        if (p.rawName.empty() || LooksLikeFakePlayerLine(p.rawName)) continue;
        aoko::ui::EspPlayerRenderData rec;
        const float interpPt = static_cast<float>(lc::ResolveInterpPartialTicks(
            cam.hasHookFrame, cam.hasTickId, cam.tickId, cam.partialTicks,
            p.hasWorldTick, p.worldTick,
            static_cast<uint32_t>(overlayNowMs), static_cast<uint32_t>(p.sampleMs)));
        InterpolatedOverlayPos18(p, interpPt, rec.x, rec.y, rec.z);
        rec.dist = p.dist;
        rec.health = p.displayHealthValid ? p.displayHealth : p.health;
        rec.healthValid = p.displayHealthValid || (p.healthAvailable && !p.rawSpoofed);
        players.push_back(rec);
    }

    const aoko::ui::Theme uiTheme = BuildOverlayUiTheme(ResolveOverlayTheme(config.guiTheme));
    aoko::ui::EspProjectFn project;
    if (cam.matsOk) {
        project = [&](double x, double y, double z, float* sx, float* sy) {
            return WorldToScreen(x - cam.camX, y - cam.camY, z - cam.camZ,
                                 cam.view, cam.proj, w, h, *sx, *sy);
        };
    }
    aoko::ui::DrawPlayerOverlays(ImGui::GetForegroundDrawList(), w, h, players,
                                 cam.camX, cam.camZ, cam.yaw, hudLayout, uiTheme, config, project);
}

void RenderFreecamBodyMarkerLegacy(int w, int h, const Config& config) {
    lc::freecam::FreecamPose pose;
    if (!freecam_jvmti::GetPose(pose) || !pose.showBody ||
        pose.distanceFromBody < lc::freecam::FreecamCore::kShowBodyMinDistance) {
        return;
    }
    BgCamState18 cam = SnapshotOverlayCamera18();
    if (!cam.camFound || !cam.matsOk) return;
    const aoko::ui::Theme uiTheme = BuildOverlayUiTheme(ResolveOverlayTheme(config.guiTheme));
    aoko::ui::EspProjectFn project = [&](double x, double y, double z, float* sx, float* sy) {
        return WorldToScreen(x - cam.camX, y - cam.camY, z - cam.camZ,
                             cam.view, cam.proj, w, h, *sx, *sy);
    };
    aoko::ui::DrawFreecamBodyMarker(ImGui::GetForegroundDrawList(), w, h,
                                    pose.bodyX, pose.bodyY, pose.bodyZ,
                                    pose.distanceFromBody, uiTheme, project);
}

void RenderWorldEffectsLegacy(int w, int h, const Config& config) {
    if (!config.tntTimer && !config.hitParticles && !config.jumpCircles) return;
    static thread_local std::vector<LegacyTntRecord> tnts;
    tnts.clear();
    if (config.tntTimer) {
        LockGuard lk(g_legacyTntMutex);
        tnts = g_legacyTntRecords;
    }
    BgCamState18 cam = SnapshotOverlayCamera18();
    if (!cam.camFound || !cam.matsOk) return;
    const double vX = cam.camX, vY = cam.camY, vZ = cam.camZ;
    auto project = [&](double x, double y, double z, float* sx, float* sy) {
        return WorldToScreen(x - vX, y - vY, z - vZ, cam.view, cam.proj, w, h, *sx, *sy);
    };
    aoko::ui::TntTimerOptions options;
    options.cullToViewport = false;
    options.theme = BuildOverlayUiTheme(ResolveOverlayTheme(config.guiTheme));
    options.now = GetTickCount64();
    options.pulse = config.tntTimerPulse;
    if (config.hitParticles || config.jumpCircles)
        aoko::ui::DrawWorldEffects(ImGui::GetBackgroundDrawList(), options.theme, g_visuals.snapshot(),
            options.now, config.hitParticles ? config.hitParticleCount : 0, config.hitParticleShape,
            config.jumpCircles ? (float)config.jumpCircleRadius : 0.0f, project);
    aoko::ui::DrawTntTimer(ImGui::GetBackgroundDrawList(), w, h, tnts, options, project);
}

// ===================== INPUT HOOK =====================
// WndProc stays installed for reach's left-click edge detection.
LRESULT CALLBACK HookedWndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    // HUD editor: only intercept mouse when editor active AND a GUI/chat is open
    // (chat open = OS cursor is available, so dragging works naturally).
    bool hudEditorActive = false;
    bool hudEditorGrabbed = false;
    bool directDragActive = false;
    bool hitsDirectElement = false;
    bool consumeDirectUp = false;
    bool guiOpen = false;
    bool chatOpen = false;
    {
        LockGuard lk(g_stateMutex);
        guiOpen = g_gameState.guiOpen;
        chatOpen = guiOpen && IsChatScreenName(g_gameState.screenName);
    }
    {
        LockGuard lk(g_hudEditorMutex);
        hudEditorActive = g_hudEditor.active;
        hudEditorGrabbed = !g_hudEditor.grabbedId.empty();
        directDragActive = g_hudEditor.directDragActive;
        if (!hudEditorActive && chatOpen && msg == WM_LBUTTONDOWN && !g_directDragElements18.empty()) {
            const float mx = (float)(short)LOWORD(lParam);
            const float my = (float)(short)HIWORD(lParam);
            hitsDirectElement = aoko::ui::HitTestMovableHudElement(
                g_directDragElements18, g_hudLayout, ImVec2(mx, my));
            if (hitsDirectElement) g_directClickSwallowed18 = true;
        }
        if (msg == WM_LBUTTONUP && g_directClickSwallowed18) {
            consumeDirectUp = true;
            g_directClickSwallowed18 = false;
        }
    }
    const bool isMouseMsg = (msg == WM_LBUTTONDOWN || msg == WM_LBUTTONUP || msg == WM_MOUSEMOVE);
    if (isMouseMsg) {
        if (msg == WM_LBUTTONUP && (hudEditorGrabbed || directDragActive || guiOpen)) {
            ImGui_ImplWin32_WndProcHandler(hwnd, msg, wParam, lParam);
            if (consumeDirectUp || directDragActive || hudEditorGrabbed || (hudEditorActive && guiOpen)) {
                return 0;
            }
        } else if (hudEditorActive && guiOpen) {
            ImGui_ImplWin32_WndProcHandler(hwnd, msg, wParam, lParam);
            if (hudEditorGrabbed || msg == WM_LBUTTONDOWN) {
                return 0;
            }
        } else if (!hudEditorActive && chatOpen && (directDragActive || hitsDirectElement || msg == WM_MOUSEMOVE)) {
            ImGui_ImplWin32_WndProcHandler(hwnd, msg, wParam, lParam);
            if (directDragActive || hitsDirectElement) {
                return 0;
            }
        }
    }

    bool leftNowDown = (GetAsyncKeyState(VK_LBUTTON) & 0x8000) != 0;
    bool rawInputClickEdge = (msg == WM_INPUT) && leftNowDown && !g_reachRawInputPrevDown;
    if (msg == WM_INPUT) {
        g_reachRawInputPrevDown = leftNowDown;
    }

    if (msg == WM_LBUTTONDOWN || rawInputClickEdge) {
        g_reachModule.onAttack();
    }

    return CallWindowProcA(g_origWndProc, hwnd, msg, wParam, lParam);
}

void EnsureWndProcHook(HWND targetHwnd) {
    if (!targetHwnd) return;
    if (g_wndProcHookedHwnd == targetHwnd && g_origWndProc) return;

    if (g_wndProcHookedHwnd && g_origWndProc) {
        SetWindowLongPtrA(g_wndProcHookedHwnd, GWLP_WNDPROC, (LONG_PTR)g_origWndProc);
    }

    WNDPROC previous = (WNDPROC)SetWindowLongPtrA(targetHwnd, GWLP_WNDPROC, (LONG_PTR)HookedWndProc);
    if (previous) {
        g_origWndProc = previous;
        g_wndProcHookedHwnd = targetHwnd;
        Log("WndProc hooked/refreshed");
    }
}

static BOOL CallOriginalSwapBuffers(HDC hdc) {
#ifdef _WIN32
    if (!g_origSwapBuffers) {
        HMODULE hGdi = GetModuleHandleA("gdi32.dll");
        if (hGdi) g_origSwapBuffers = (SwapBuffersFn)GetProcAddress(hGdi, "SwapBuffers");
    }
    return g_origSwapBuffers ? g_origSwapBuffers(hdc) : FALSE;
#else
    return TRUE; // Java owns the actual swap.
#endif
}

static void ApplyLegacyNametagSuppressionOnClientThread(JNIEnv* env, const Config& cfg) {
    if (!env || !IsLegacyMinecraftClientThread() || !g_mcInstance || !g_theWorldField) return;
    LockGuard lk(g_legacyNametagSuppressionMutex);
    jobject world = env->GetObjectField(g_mcInstance, g_theWorldField);
    if (env->ExceptionCheck()) { env->ExceptionClear(); world = nullptr; }
    if (!world) return;

    const bool wantHide = cfg.nametags && cfg.nametagHideVanilla;
    if (!wantHide) {
        if (g_legacyNametagSuppressionActive || g_legacyNametagSuppressionScoreboard ||
            !g_modifiedTeamVisibilityLegacy.empty() || !g_lcHideTagsMembersLegacy.empty()) {
            jobject trackedScoreboard = g_legacyNametagSuppressionScoreboard;
            jobject localScoreboard = nullptr;
            jobject restoreScoreboard = trackedScoreboard;
            if (!restoreScoreboard) {
                localScoreboard = GetLegacyScoreboard(env, world);
                restoreScoreboard = localScoreboard;
            }
            if (restoreScoreboard) {
                RestoreLegacyVanillaNametagSuppression(env, restoreScoreboard);
                g_legacyNametagSuppressionActive = false;
            } else {
                ResetLegacyNametagSuppressionState(env, "restore-scoreboard-null");
            }
            if (trackedScoreboard) {
                env->DeleteGlobalRef(trackedScoreboard);
                g_legacyNametagSuppressionScoreboard = nullptr;
            }
            if (localScoreboard) env->DeleteLocalRef(localScoreboard);
        }
        env->DeleteLocalRef(world);
        return;
    }

    static DWORD lastSuppressionMs = 0;
    DWORD now = GetTickCount();
    if (g_legacyNametagSuppressionActive && (now - lastSuppressionMs < 50)) {
        env->DeleteLocalRef(world);
        return;
    }
    lastSuppressionMs = now;

    if (!EnsureLegacyNametagTeamMappings(env, world)) {
        env->DeleteLocalRef(world);
        return;
    }
    jobject scoreboard = GetLegacyScoreboard(env, world);
    if (scoreboard) {
        if (g_legacyNametagSuppressionScoreboard &&
            env->IsSameObject(scoreboard, g_legacyNametagSuppressionScoreboard) == JNI_FALSE) {
            RestoreLegacyVanillaNametagSuppression(env, g_legacyNametagSuppressionScoreboard);
            env->DeleteGlobalRef(g_legacyNametagSuppressionScoreboard);
            g_legacyNametagSuppressionScoreboard = nullptr;
        }
        if (!g_legacyNametagSuppressionScoreboard) {
            g_legacyNametagSuppressionScoreboard = env->NewGlobalRef(scoreboard);
            if (env->ExceptionCheck()) { env->ExceptionClear(); g_legacyNametagSuppressionScoreboard = nullptr; }
        }
    }
    jobject hideTeam = scoreboard && g_legacyNametagSuppressionScoreboard ? EnsureLegacyHideTeam(env, scoreboard) : nullptr;
    std::vector<OverlayPlayer18> players;
    {
        LockGuard lk(g_overlayPlayersMutex18);
        players = g_overlayPlayers18;
    }
    bool applied = false;
    if (scoreboard && g_legacyNametagSuppressionScoreboard) {
        for (size_t i = 0; i < players.size(); ++i) {
            if (ApplyLegacyVanillaNametagSuppression(env, scoreboard, hideTeam, players[i].rawName))
                applied = true;
        }
    }
    if (applied) g_legacyNametagSuppressionActive = true;
    if (hideTeam) env->DeleteLocalRef(hideTeam);
    if (scoreboard) env->DeleteLocalRef(scoreboard);
    env->DeleteLocalRef(world);
}

struct PendingLegacySlotClick {
    int windowId = -1;
    int slot = -1;
    int button = 0;
    int mode = 1;
    int requestId = 0;
};
static Mutex g_pendingSlotClickMutex;
static std::deque<PendingLegacySlotClick> g_pendingSlotClicks;
#ifdef __linux__
static std::atomic<int> g_pendingHostRightClicksLegacy{0};
static bool QueueHostRightClickLegacy() {
    int cur = g_pendingHostRightClicksLegacy.load(std::memory_order_relaxed);
    while (cur < 4) {
        if (g_pendingHostRightClicksLegacy.compare_exchange_weak(
                cur, cur + 1, std::memory_order_acq_rel, std::memory_order_relaxed)) {
            return true;
        }
    }
    return false;
}
static bool TakeHostRightClickLegacy() {
    int cur = g_pendingHostRightClicksLegacy.load(std::memory_order_relaxed);
    while (cur > 0) {
        if (g_pendingHostRightClicksLegacy.compare_exchange_weak(
                cur, cur - 1, std::memory_order_acq_rel, std::memory_order_relaxed)) {
            return true;
        }
    }
    return false;
}
#endif

static void ClearPendingLegacySlotClicks() {
    LockGuard lk(g_pendingSlotClickMutex);
    g_pendingSlotClicks.clear();
#ifdef __linux__
    g_pendingHostRightClicksLegacy.store(0, std::memory_order_release);
#endif
}

static void DrainPendingLegacySlotClick(JNIEnv* env) {
    PendingLegacySlotClick req;
    {
        LockGuard lk(g_pendingSlotClickMutex);
        if (g_pendingSlotClicks.empty()) return;
        req = g_pendingSlotClicks.front();
        g_pendingSlotClicks.pop_front();
    }
    if (!env || !g_mcInstance || !g_currentScreenField || !g_thePlayerField ||
        !g_playerControllerField || !g_windowClickMethod ||
        !g_guiContainerInventorySlotsField || !g_containerWindowIdField ||
        req.slot < 0 || req.mode < 0 || req.mode > 2 || req.button < 0 || req.button > 8) {
        g_lastActionState.Set(req.requestId, "rejected");
        return;
    }
    if (env->PushLocalFrame(32) < 0) {
        if (env->ExceptionCheck()) env->ExceptionClear();
        g_lastActionState.Set(req.requestId, "rejected");
        return;
    }
    bool ok = false;
    jobject screen = env->GetObjectField(g_mcInstance, g_currentScreenField);
    if (env->ExceptionCheck()) { env->ExceptionClear(); screen = nullptr; }
    jobject player = env->GetObjectField(g_mcInstance, g_thePlayerField);
    if (env->ExceptionCheck()) { env->ExceptionClear(); player = nullptr; }
    jobject controller = env->GetObjectField(g_mcInstance, g_playerControllerField);
    if (env->ExceptionCheck()) { env->ExceptionClear(); controller = nullptr; }
    if (screen && player && controller &&
        (IsLegacyChestScreen(env, screen) ||
         (g_refillGuiInventoryClass18 && env->IsInstanceOf(screen, g_refillGuiInventoryClass18)))) {
        jobject container = env->GetObjectField(screen, g_guiContainerInventorySlotsField);
        if (env->ExceptionCheck()) { env->ExceptionClear(); container = nullptr; }
        if (container) {
            int liveWindowId = env->GetIntField(container, g_containerWindowIdField);
            if (!env->ExceptionCheck() && liveWindowId == req.windowId) {
                jobject result = env->CallObjectMethod(
                    controller, g_windowClickMethod,
                    liveWindowId, req.slot, req.button, req.mode, player);
                if (env->ExceptionCheck()) {
                    env->ExceptionClear();
                } else {
                    if (result) env->DeleteLocalRef(result);
                    ok = true;
                }
            } else if (env->ExceptionCheck()) {
                env->ExceptionClear();
            }
        }
    }
    env->PopLocalFrame(nullptr);
    g_lastActionState.Set(req.requestId, ok ? "ok" : "rejected");
}

static void ApplyLegacyClientThreadOnlyJni(JNIEnv* env, const Config& cfg) {
    if (!env) return;
    ApplyLegacyNickHiderFallback(env, cfg);
    ApplyLegacyNametagSuppressionOnClientThread(env, cfg);
    if (cfg.reachEnabled &&
        InterlockedCompareExchange(&g_reachRetransformArmed, 0, 0) == 0 &&
        InterlockedCompareExchange(&g_reachJvmtiArmed, 0, 0) == 0) {
        ExecuteReach(env);
    }
}

// ===================== SWAPBUFFERS HOOK =====================
bool Bridge_OverlayRenderingDisabled() {
    static const bool s_overlayDisabled = []() {
        char value[16] = {};
        DWORD n = GetEnvironmentVariableA("AOKO_BRIDGE_NO_OVERLAY", value, sizeof(value));
        return n > 0 && value[0] != '0';
    }();
    return s_overlayDisabled;
}

static bool InitLegacyPlatform(HWND currentHwnd, bool openGl) {
    if (g_imguiPhase1Done && g_imguiHwnd == currentHwnd) return true;
    if (g_imguiPhase1Done) {
        // Vulkan can replace the window while retaining the device and ImGui context.
        ImGui_ImplWin32_Shutdown();
        g_imguiPhase1Done = false;
        g_imguiHwnd = nullptr;
    }
    if (!ImGui::GetCurrentContext()) {
        ImGui::CreateContext();
        aoko::ui::ConfigureOverlayImGuiFontAndStyle(
            currentHwnd, GetBridgeDir(), false, true,
            [](const std::string& msg) { Log(msg); });
    }
    const bool ready = openGl ? ImGui_ImplWin32_InitForOpenGL(currentHwnd) : ImGui_ImplWin32_Init(currentHwnd);
    if (!ready) return false;
    EnsureWndProcHook(currentHwnd);
    g_imguiPhase1Done = true;
    g_imguiHwnd = currentHwnd;
    return true;
}

bool Bridge_EnsureImGuiPlatform(HWND hwnd) {
    if (!InitLegacyPlatform(hwnd, false)) return false;
    g_gameHwnd = hwnd;
    // A Vulkan driver may present on a worker. Only allow client JNI on the window thread.
    g_legacyMinecraftClientThreadId = GetWindowThreadProcessId(hwnd, nullptr);
    return true;
}

ImDrawData* Bridge_BuildOverlayDrawData(int w, int h) {
    GameState state;
    { LockGuard lk(g_stateMutex); state = g_gameState; }

    // World-owned render state is invalid while the transition handshake runs.
    if (IsWorldTransitionActive()) return nullptr;

    static bool s_wasNonChatMinecraftScreen = false;
    bool nonChatScreenOpen = ShouldHideWorldRenderModules(state);
    if (nonChatScreenOpen) {
        if (!s_wasNonChatMinecraftScreen) ResetFightStatusState18();
        s_wasNonChatMinecraftScreen = true;
    } else if (s_wasNonChatMinecraftScreen) {
        s_wasNonChatMinecraftScreen = false;
        // The window and renderer remain valid when an inventory/menu closes.
        // Skip this transition frame so Minecraft can restore its world state,
        // but keep the expensive ImGui context, font atlas, and renderer backend.
        return nullptr;
    }

    if (RenderBackend_GetActiveKind() == GfxBackendKind::OpenGL) {
        const bool rfActive = lc::render_frame::IsHookActive();
        const ULONGLONG rfLast = lc::render_frame::LastFrameMs();
        if (!rfActive || rfLast == 0 || (GetTickCount64() - rfLast > 250)) {
            CaptureCurrentRenderMatrices();
        }
        ImGui_ImplOpenGL3_NewFrame();
    }
    ImGui_ImplWin32_NewFrame();
    {
        ImGuiIO& io = ImGui::GetIO();
        if (w > 1 && h > 1) io.DisplaySize = ImVec2((float)w, (float)h);
    }
    ImGui::NewFrame();

    {
        lc::NativePerfScope overlayPerf(lc::PERF_OVERLAY_RENDER);
        UpdateHudEditor(w, h);
        Config renderConfig;
        lc::HudLayout renderHudLayout;
        {
            LockGuard hudLock(g_hudEditorMutex);
            LockGuard lk(g_configMutex);
            renderConfig = g_config;
            renderHudLayout = g_hudLayout;
        }

        if (JNIEnv* clientEnv = TryGetLegacyClientJniEnv()) {
            ApplyLegacyClientThreadOnlyJni(clientEnv, renderConfig);
            const bool rfActive = lc::render_frame::IsHookActive();
            const ULONGLONG rfLast = lc::render_frame::LastFrameMs();
            if (!rfActive || rfLast == 0 || (GetTickCount64() - rfLast > 250)) {
                RefreshOverlayCameraFromClientThread18(clientEnv);
            }
        }

        RenderHUD(w, h, renderConfig, state, renderHudLayout);
        RenderMascotsLegacy(w, h, renderConfig, state, renderHudLayout);
        if (!ShouldHideWorldRenderModules(state)) {
            ClosestPlayerDrawSnapshot18 closestPlayerSnapshot;
            RenderNametags(
                w,
                h,
                renderConfig,
                &closestPlayerSnapshot);
            RenderFightStatus(w, h, renderConfig);
            RenderClosestPlayerInfo(
                w,
                h,
                renderConfig,
                renderHudLayout,
                closestPlayerSnapshot);
            RenderPixelPartyAssist(w, h, renderConfig, state);
            lc::game::BacktrackMarker marker;
            if (renderConfig.backtrackEnabled && renderConfig.backtrackShowPosition && g_backtrack.marker(marker)) {
                const BgCamState18 cam = SnapshotOverlayCamera18();
                if (cam.camFound && cam.matsOk) {
                    aoko::ui::DrawBox3D(ImGui::GetForegroundDrawList(), marker.x, marker.y + 0.9, marker.z,
                        0.3, 0.9, 0.3, w, h, ResolveOverlayTheme(renderConfig.guiTheme).accentPrimary,
                        0.08f, 1.5f, 4, [&](double x, double y, double z, float* sx, float* sy) {
                            return WorldToScreen(x - cam.camX, y - cam.camY, z - cam.camZ,
                                cam.view, cam.proj, w, h, *sx, *sy);
                        });
                }
            }
            RenderChestESP(w, h, renderConfig);
            RenderBlockESP(w, h, renderConfig, renderHudLayout);
            RenderBaseFinderLegacy(w, h, renderConfig, renderHudLayout);
            RenderBedPlates(w, h, renderConfig);
            RenderFireballWarning(w, h, renderConfig);
            RenderPlayerOverlaysLegacy(w, h, renderConfig, renderHudLayout);
            RenderFreecamBodyMarkerLegacy(w, h, renderConfig);
            RenderWorldEffectsLegacy(w, h, renderConfig);
            RenderTrajectoriesLegacy(w, h, renderConfig);
            RenderMurderMysteryLegacy(w, h, renderConfig);
            RenderBreakProgressLegacy(w, h, renderConfig);
        }

        {
            static thread_local std::vector<lc::NotificationItem> notifItems;
            static thread_local std::vector<aoko::ui::NotificationToast> notifToasts;
            g_bridgeContext.snapshotNotifications(notifItems);
            if (!notifItems.empty()) {
                const float nowSec = g_bridgeContext.notificationClockSec();
                notifToasts.clear();
                notifToasts.reserve(notifItems.size());
                for (size_t ni = 0; ni < notifItems.size(); ++ni) {
                    const lc::NotificationItem& it = notifItems[ni];
                    aoko::ui::NotificationToast toast;
                    toast.level = static_cast<int>(it.level);
                    toast.tag = lc::NotifyLevelTag(it.level);
                    toast.title = it.title;
                    toast.message = it.message;
                    toast.ageSec = nowSec - it.createdAtSec;
                    toast.durationSec = it.durationSec;
                    notifToasts.push_back(toast);
                }
                const aoko::ui::Theme notifTheme = BuildOverlayUiTheme(ResolveOverlayTheme(renderConfig.guiTheme));
                aoko::ui::DrawNotifications(ImGui::GetForegroundDrawList(), notifTheme, w, h, notifToasts);
            }
        }

        ImGui::Render();
    }
    ImDrawData* out = ImGui::GetDrawData();
    {
        static bool s_diagNonZero = false, s_diagZero = false;
        const bool hasVerts = out && out->TotalVtxCount > 0;
        if ((hasVerts && !s_diagNonZero) || (!hasVerts && !s_diagZero)) {
            if (hasVerts) s_diagNonZero = true; else s_diagZero = true;
            Log(std::string("Overlay draw data: window=") + std::to_string(w) + "x" + std::to_string(h)
                + " display=" + std::to_string((int)ImGui::GetIO().DisplaySize.x) + "x" + std::to_string((int)ImGui::GetIO().DisplaySize.y)
                + " vtx=" + std::to_string(out ? out->TotalVtxCount : 0)
                + " idx=" + std::to_string(out ? out->TotalIdxCount : 0));
        }
    }
    return out;
}

BOOL WINAPI HookedSwapBuffers(HDC hdc) {
    LegacyRenderCallbackLease renderLease;
    if (!renderLease.Active()) return CallOriginalSwapBuffers(hdc);
    if (!hdc) return CallOriginalSwapBuffers(hdc);

    HGLRC currentRc = wglGetCurrentContext();
    if (!currentRc) return CallOriginalSwapBuffers(hdc);

    HWND currentHwnd = WindowFromDC(hdc);
    if (!currentHwnd || !IsWindow(currentHwnd)) return CallOriginalSwapBuffers(hdc);
    if (!IsWindowVisible(currentHwnd) || !RenderBackend_NotifyOpenGlFrame(currentHwnd)) return CallOriginalSwapBuffers(hdc);
    g_legacyMinecraftClientThreadId = GetCurrentThreadId();
    g_gameHwnd = currentHwnd;
    if (JNIEnv* slotEnv = TryGetLegacyClientJniEnv()) {
        DrainPendingLegacySlotClick(slotEnv);
    }

    if (Bridge_OverlayRenderingDisabled()) {
        static bool logged = false;
        if (!logged) {
            logged = true;
            Log("AOKO_BRIDGE_NO_OVERLAY set; overlay rendering disabled (client-thread JNI still active).");
        }
        Config cfg;
        { LockGuard lk(g_configMutex); cfg = g_config; }
        if (JNIEnv* clientEnv = TryGetLegacyClientJniEnv()) {
            ApplyLegacyClientThreadOnlyJni(clientEnv, cfg);
        }
        return CallOriginalSwapBuffers(hdc);
    }

    if (g_imguiPhase1Done && g_imguiHwnd && currentHwnd != g_imguiHwnd) {
        ResetImGuiBackendsForReinit("window changed");
        return CallOriginalSwapBuffers(hdc);
    }

    if (!g_imguiPhase1Done) {
        if (!InitLegacyPlatform(currentHwnd, true)) return CallOriginalSwapBuffers(hdc);
        g_imguiWarmupFrames = 3;
        g_imguiGlrc = currentRc;
        Log("ImGui phase-1 done for legacy bridge (context + Win32).");
        return CallOriginalSwapBuffers(hdc);
    }

    EnsureWndProcHook(currentHwnd);

    if (g_imguiWarmupFrames > 0) {
        g_imguiWarmupFrames--;
        return CallOriginalSwapBuffers(hdc);
    }

    if (g_imguiInitialized && g_imguiGlBackendReady && g_imguiGlrc && currentRc != g_imguiGlrc) {
        Log("OpenGL context changed; scheduling legacy ImGui backend reset.");
        g_imguiPendingBackendReset = true;
        g_imguiPendingGlrc = currentRc;
        g_imguiWarmupFrames = 3;
        return CallOriginalSwapBuffers(hdc);
    }

    if (g_imguiPendingBackendReset) {
        Log("ImGui legacy: executing deferred OpenGL backend shutdown (skip GL deletes)");
        ImGui_ImplOpenGL3_SetSkipGLDeletes(true);
        ImGui_ImplOpenGL3_Shutdown();
        ImGui_ImplOpenGL3_SetSkipGLDeletes(false);
        g_imguiGlBackendReady = false;
        g_imguiInitialized = false;
        g_imguiGlrc = g_imguiPendingGlrc;
        g_imguiPendingBackendReset = false;
        g_imguiWarmupFrames = 3;
        return CallOriginalSwapBuffers(hdc);
    }

    if (g_imguiInitialized && !ImGui::GetCurrentContext()) {
        ResetImGuiBackendsForReinit("missing ImGui context");
        return CallOriginalSwapBuffers(hdc);
    }

    if (!g_imguiInitialized) {
        static bool glModernLoadedLogged = false;
        if (!glModernLoadedLogged) {
            bool ok = LoadModernOpenGL();
            Log(std::string("Legacy ImGui OpenGL loader: ") + (ok ? "ok" : "FAILED"));
            glModernLoadedLogged = true;
        }

        GLint last_program = 0;
        GLint last_active_texture = 0;
        GLint last_texture_2d = 0;
        GLint last_array_buffer = 0;
        GLint last_element_array_buffer = 0;
        GLint last_vertex_array = 0;
        GLint last_pixel_unpack_buffer = 0;

        glGetIntegerv(GL_CURRENT_PROGRAM, &last_program);
        glGetIntegerv(GL_ACTIVE_TEXTURE, &last_active_texture);
        glGetIntegerv(GL_TEXTURE_BINDING_2D, &last_texture_2d);
        glGetIntegerv(GL_ARRAY_BUFFER_BINDING, &last_array_buffer);
        glGetIntegerv(GL_ELEMENT_ARRAY_BUFFER_BINDING, &last_element_array_buffer);
        if (glBindVertexArray_) glGetIntegerv(GL_VERTEX_ARRAY_BINDING, &last_vertex_array);
        if (glBindBuffer_) glGetIntegerv(GL_PIXEL_UNPACK_BUFFER_BINDING, &last_pixel_unpack_buffer);

        // Let the backend choose the GLSL version for 1.8.9's older GL context.
        ImGui_ImplOpenGL3_Init(nullptr);

        if (glUseProgram_) glUseProgram_((GLuint)last_program);
        if (glActiveTexture_) glActiveTexture_((GLenum)last_active_texture);
        glBindTexture(GL_TEXTURE_2D, (GLuint)last_texture_2d);
        if (glBindBuffer_) {
            glBindBuffer_(GL_ARRAY_BUFFER, (GLuint)last_array_buffer);
            glBindBuffer_(GL_ELEMENT_ARRAY_BUFFER, (GLuint)last_element_array_buffer);
            glBindBuffer_(GL_PIXEL_UNPACK_BUFFER, (GLuint)last_pixel_unpack_buffer);
        }
        if (glBindVertexArray_) glBindVertexArray_((GLuint)last_vertex_array);

        g_imguiGlBackendReady = true;
        g_imguiInitialized = true;
        g_imguiGlrc = currentRc;
        g_imguiWarmupFrames = 3;
        Log("ImGui phase-2 done for legacy bridge (OpenGL backend).");
        return CallOriginalSwapBuffers(hdc);
    }

    RECT rect{};
    if (!GetClientRect(currentHwnd, &rect)) return CallOriginalSwapBuffers(hdc);
    int w = rect.right - rect.left;
    int h = rect.bottom - rect.top;
    if (w <= 0 || h <= 0) return CallOriginalSwapBuffers(hdc);

    ImDrawData* data = Bridge_BuildOverlayDrawData(w, h);
    if (data && data->DisplaySize.x > 1.0f && data->DisplaySize.y > 1.0f) {
        ImGui_ImplOpenGL3_RenderDrawData(data);
        glFlush();
    }
    return CallOriginalSwapBuffers(hdc);
}

#ifdef _WIN32
// IAT hook: patch import table entries for SwapBuffers in a specific module
bool PatchIAT(HMODULE hModule, const char* targetDll, const char* funcName, void* hookFunc, void** origFunc) {
    BYTE* base = (BYTE*)hModule;
    IMAGE_DOS_HEADER* dosHdr = (IMAGE_DOS_HEADER*)base;
    if (dosHdr->e_magic != IMAGE_DOS_SIGNATURE) return false;
    IMAGE_NT_HEADERS* ntHdr = (IMAGE_NT_HEADERS*)(base + dosHdr->e_lfanew);
    if (ntHdr->Signature != IMAGE_NT_SIGNATURE) return false;

    IMAGE_DATA_DIRECTORY* importDir = &ntHdr->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_IMPORT];
    if (!importDir->VirtualAddress || !importDir->Size) return false;

    IMAGE_IMPORT_DESCRIPTOR* imp = (IMAGE_IMPORT_DESCRIPTOR*)(base + importDir->VirtualAddress);
    for (; imp->Name; imp++) {
        const char* dllName = (const char*)(base + imp->Name);
        if (lstrcmpiA(dllName, targetDll) != 0) continue;

        IMAGE_THUNK_DATA* origThunk = (IMAGE_THUNK_DATA*)(base + imp->OriginalFirstThunk);
        IMAGE_THUNK_DATA* firstThunk = (IMAGE_THUNK_DATA*)(base + imp->FirstThunk);

        for (; origThunk->u1.AddressOfData; origThunk++, firstThunk++) {
            if (origThunk->u1.Ordinal & IMAGE_ORDINAL_FLAG64) continue;
            IMAGE_IMPORT_BY_NAME* importByName = (IMAGE_IMPORT_BY_NAME*)(base + origThunk->u1.AddressOfData);
            if (strcmp((const char*)importByName->Name, funcName) == 0) {
                *origFunc = (void*)firstThunk->u1.Function;
                DWORD oldProt;
                VirtualProtect(&firstThunk->u1.Function, sizeof(void*), PAGE_EXECUTE_READWRITE, &oldProt);
                firstThunk->u1.Function = (ULONGLONG)hookFunc;
                VirtualProtect(&firstThunk->u1.Function, sizeof(void*), oldProt, &oldProt);
                if (strcmp(funcName, "SwapBuffers") == 0 && hookFunc == (void*)HookedSwapBuffers) {
                    g_legacyIatSwapSlot = (void*)&firstThunk->u1.Function;
                    g_legacyIatSwapOriginal = *origFunc;
                }
                return true;
            }
        }
    }
    return false;
}

#endif

// AntiDebuff approach A: neutralize the blindness fog at the OpenGL layer without removing
// the BLINDNESS effect (so sprint/crit gating stays in sync with the server). 1.8.9 uses
// fixed-function fog: when blind, EntityRenderer.setupFog sets GL_FOG_START ~0 and
// GL_FOG_END to a few blocks, darkening the view. While the effect is active (flag set by
// the bg JNI thread) we push the linear fog band far beyond render distance so it is not
// visible. All other fog (and all calls while not blind) pass through untouched.
typedef void (WINAPI* glFogfFn)(GLenum, GLfloat);
static glFogfFn g_origGlFogf = nullptr;

void WINAPI HookedGlFogf(GLenum pname, GLfloat param) {
    if (g_antiDebuffModule.fogSuppress() && g_origGlFogf) {
        if (pname == GL_FOG_START) { g_origGlFogf(GL_FOG_START, 900.0f);  return; }
        if (pname == GL_FOG_END)   { g_origGlFogf(GL_FOG_END,   1000.0f); return; }
    }
    if (g_origGlFogf) g_origGlFogf(pname, param);
}

#ifdef _WIN32
void InstallSwapBuffersHook() {
    MH_STATUS mhInit = MH_Initialize();
    if (mhInit == MH_OK || mhInit == MH_ERROR_ALREADY_INITIALIZED) {
        g_minhookInitialized = true;

        RenderBackend_SetLogFn([](const char* msg) { Log(msg); });
        RenderBackend_InitHooks();

        // Hook opengl32!glFogf so AntiDebuff can hide blindness fog without removing the
        // effect. Installed here (before the gdi32 hook returns on success) so it is set up
        // whenever MinHook initializes.
        if (!g_origGlFogf) {
            HMODULE hGl = GetModuleHandleA("opengl32.dll");
            if (hGl) {
                void* pFogf = (void*)GetProcAddress(hGl, "glFogf");
                if (pFogf) {
                    MH_STATUS cs = MH_CreateHook(pFogf, (void*)HookedGlFogf, (void**)&g_origGlFogf);
                    MH_STATUS es = (cs == MH_OK) ? MH_EnableHook(pFogf) : cs;
                    if (cs == MH_OK && es == MH_OK) {
                        Log("MinHook hooked opengl32!glFogf for AntiDebuff blindness-fog suppression.");
                    } else {
                        Log("WARNING: glFogf hook failed create=" + std::to_string((int)cs)
                            + " enable=" + std::to_string((int)es));
                    }
                }
            }
        }

        HMODULE hGdiHook = GetModuleHandleA("gdi32.dll");
        if (hGdiHook) {
            void* pSwap = (void*)GetProcAddress(hGdiHook, "SwapBuffers");
            if (pSwap) {
                MH_STATUS createStatus = MH_CreateHook(pSwap, (void*)HookedSwapBuffers, (void**)&g_origSwapBuffers);
                MH_STATUS enableStatus = (createStatus == MH_OK) ? MH_EnableHook(pSwap) : createStatus;
                if (createStatus == MH_OK && enableStatus == MH_OK) {
                    Log("MinHook hooked gdi32!SwapBuffers for legacy ImGui rendering.");
                    return;
                }
                Log("WARNING: MinHook SwapBuffers hook failed, falling back to IAT scan. create="
                    + std::to_string((int)createStatus) + " enable=" + std::to_string((int)enableStatus));
            }
        }
    } else {
        Log("WARNING: MinHook init failed, falling back to IAT scan. status=" + std::to_string((int)mhInit));
    }

    // Enumerate ALL loaded modules and find the one that imports SwapBuffers
    HANDLE hProc = GetCurrentProcess();
    HMODULE hMods[1024];
    DWORD cbNeeded = 0;
    bool hooked = false;

    // Use K32EnumProcessModules (available since Windows 7)
    typedef BOOL(WINAPI* EnumModsFn)(HANDLE, HMODULE*, DWORD, LPDWORD);
    HMODULE hPsapi = GetModuleHandleA("kernel32.dll");
    EnumModsFn enumMods = (EnumModsFn)GetProcAddress(hPsapi, "K32EnumProcessModules");
    if (!enumMods) {
        hPsapi = LoadLibraryA("psapi.dll");
        if (hPsapi) enumMods = (EnumModsFn)GetProcAddress(hPsapi, "EnumProcessModules");
    }

    if (enumMods && enumMods(hProc, hMods, sizeof(hMods), &cbNeeded)) {
        int modCount = cbNeeded / sizeof(HMODULE);
        Log("Scanning " + std::to_string(modCount) + " modules for SwapBuffers import...");

        for (int i = 0; i < modCount && !hooked; i++) {
            // Skip our own DLL and known system DLLs that we don't want to hook
            char modName[MAX_PATH] = "";
            GetModuleFileNameA(hMods[i], modName, MAX_PATH);
            std::string name = modName;
            
            // Convert to lowercase for comparison
            std::string nameLower = name;
            std::transform(nameLower.begin(), nameLower.end(), nameLower.begin(), ::tolower);
            
            // Skip system DLLs that won't have SwapBuffers
            if (nameLower.find("\\windows\\") != std::string::npos &&
                nameLower.find("opengl32.dll") == std::string::npos) continue;

            void* origFunc = nullptr;
            const char* gdiVariants[] = { "gdi32.dll", "GDI32.dll", "GDI32.DLL", "Gdi32.dll", nullptr };
            for (int g = 0; gdiVariants[g] && !hooked; g++) {
                if (PatchIAT(hMods[i], gdiVariants[g], "SwapBuffers", (void*)HookedSwapBuffers, &origFunc)) {
                    g_origSwapBuffers = (SwapBuffersFn)origFunc;
                    // Get just the filename for logging
                    std::string shortName = name;
                    size_t lastSlash = shortName.find_last_of("\\/");
                    if (lastSlash != std::string::npos) shortName = shortName.substr(lastSlash + 1);
                    Log("IAT hooked SwapBuffers in: " + shortName + " (via " + gdiVariants[g] + ")");
                    hooked = true;
                }
            }
        }
    } else {
        Log("WARNING: EnumProcessModules failed, trying known modules...");
        // Fallback to known module names
        const char* modules[] = { "opengl32.dll", "lwjgl.dll", "lwjgl64.dll", nullptr };
        for (int i = 0; modules[i] && !hooked; i++) {
            HMODULE hMod = GetModuleHandleA(modules[i]);
            if (!hMod) continue;
            void* origFunc = nullptr;
            if (PatchIAT(hMod, "gdi32.dll", "SwapBuffers", (void*)HookedSwapBuffers, &origFunc)) {
                g_origSwapBuffers = (SwapBuffersFn)origFunc;
                Log(std::string("IAT hooked SwapBuffers in ") + modules[i]);
                hooked = true;
            }
        }
    }

    if (!hooked) {
        HMODULE hGdi = GetModuleHandleA("gdi32.dll");
        g_origSwapBuffers = (SwapBuffersFn)GetProcAddress(hGdi, "SwapBuffers");
        Log("WARNING: Could not install IAT hook on any module. HUD will not render.");
    } else {
        Log("SwapBuffers hook installed successfully");
    }
}

#endif
// ===================== TCP SERVER =====================

// accountCommand / serverCommand. Runs on the inbound socket thread: attach JNI
// here, load com.aoko.helper.SessionSwitcher once a game ClassLoader exists, and
// queue the reply for this same thread's send path (never the render hook).
static void HandleAccountCommand(const std::string& packetType,
                                 const lc::SimpleJsonConfigReader& reader) {
    JNIEnv* env = JniEnv::Get(g_jvm);
    if (env && !SessionHelperBridge::IsLoaded()) {
        jobject classLoader = EnsureGameClassLoader(env);
        // g_mcInstance is owned by the discovery path; only ever use the name it
        // snapshotted, never the object.
        std::string mcClassName;
        {
            LockGuard lk(g_mcClassNameMutex);
            mcClassName = g_mcClassName;
        }
        lc::transport::EnsureSessionHelperLoaded(
            env, classLoader, mcClassName.c_str(), Log);
    }
    lc::transport::DispatchAccountCommand(env, packetType, reader);
}

void ParseConfig(const std::string& line) {
    lc::SimpleJsonConfigReader reader(line);

    std::string type = reader.GetString("type");
    if (type == "notify") {
        g_bridgeContext.notify(
            lc::ParseNotifyLevel(reader.GetString("level")),
            reader.GetString("source"),
            reader.GetString("title"),
            reader.GetString("message"));
        return;
    }
    if (type == "accountCommand" || type == "serverCommand") {
        // Over-long command lines are answered by InboundCommandTracker; never let
        // one reach the helper, even if the transport still delivered it.
        if (line.size() > AccountCommandRouter::kCommandLineLimit) return;
        HandleAccountCommand(type, reader);
        return;
    }
    if (type == "moduleAction") {
        const int requestId = reader.GetInt("requestId", 0);
        if (reader.GetString("action") == "autoRod") {
            const std::string phase = reader.GetString("phase");
            if (phase == "release") {
                g_autoRodModule.requestRelease();
            } else if (reader.GetBool("enabled")) {
                g_autoRodModule.enqueue(lc::game::AutoRodRequest(
                    true,
                    lc::ClampInt(reader.GetInt("slotMode", 0), 0, 9),
                    reader.GetBool("verifyForcedSlot", true),
                    lc::ClampInt(reader.GetInt("extensionTicks", autorod::kUseToRestoreTicks),
                                 autorod::kMinExtensionTicks, autorod::kMaxExtensionTicks),
                    reader.GetBool("holdToExtend", false)));
                g_lastActionState.Set(requestId, "queued");
            } else {
                g_autoRodModule.cancelRequests();
                g_lastActionState.Set(requestId, "cancelled");
            }
        } else if (reader.GetString("action") == "throwPot") {
            // One-shot press; no hold/release semantics.
            if (reader.GetBool("enabled", true)) {
                const bool queued = g_throwPotModule.request();
                Log(queued ? "Throwpot: press queued by the host." : "Throwpot: press dropped while busy.");
                g_lastActionState.Set(requestId, queued ? "queued" : "rejected");
            } else {
                g_lastActionState.Set(requestId, "rejected");
            }
        } else if (reader.GetString("action") == "blockIn") {
            if (reader.GetBool("enabled", true)) {
                bool blockInEnabled = false;
                { LockGuard lk(g_configMutex); blockInEnabled = g_config.blockInEnabled; }
                if (!blockInEnabled) {
                    g_blockInModule.cancelPending(g_bridgeContext);
                    Log("BlockIn: press rejected (module disabled).");
                    g_lastActionState.Set(requestId, "rejected");
                } else {
                    g_blockInModule.requestRun();
                    Log("BlockIn: press queued by the host.");
                    g_lastActionState.Set(requestId, "queued");
                }
            } else {
                g_blockInModule.cancelPending(g_bridgeContext);
                g_lastActionState.Set(requestId, "rejected");
            }
        } else if (reader.GetString("action") == "clutch") {
            const std::string phase = reader.GetString("phase");
            if (phase == "release") {
                g_clutchModule.setManualHold(false);
            } else if (reader.GetBool("enabled", true)) {
                bool clutchEnabled = false;
                { LockGuard lk(g_configMutex); clutchEnabled = g_config.clutchEnabled; }
                if (!clutchEnabled) {
                    g_clutchModule.setManualHold(false);
                    Log("Clutch: hold rejected (module disabled).");
                    g_lastActionState.Set(requestId, "rejected");
                } else {
                    g_clutchModule.setManualHold(true);
                    Log("Clutch: hold active.");
                    g_lastActionState.Set(requestId, "queued");
                }
            } else {
                g_clutchModule.setManualHold(false);
                g_lastActionState.Set(requestId, "rejected");
            }
        } else if (reader.GetString("action") == "clickSlot") {
            PendingLegacySlotClick req;
            req.windowId = reader.GetInt("windowId", -1);
            req.slot = reader.GetInt("slot", -1);
            req.button = reader.GetInt("button", 0);
            req.mode = reader.GetInt("mode", 1);
            req.requestId = requestId;
            if (req.windowId >= 0 && req.slot >= 0 &&
                req.mode >= 0 && req.mode <= 2 && req.button >= 0 && req.button <= 8) {
                LockGuard lk(g_pendingSlotClickMutex);
                if (g_pendingSlotClicks.size() < 16) {
                    g_pendingSlotClicks.push_back(req);
                    g_lastActionState.Set(requestId, "queued");
                } else {
                    g_lastActionState.Set(requestId, "rejected");
                }
            } else {
                g_lastActionState.Set(requestId, "rejected");
            }
        }
        return;
    }
    if (type == "config") {
        lc::transport::ApplyPerfDiagnosticsConfig(reader);

        {
        LockGuard lk(g_configMutex);
        g_config.armed = reader.GetBool("armed");
        g_config.clicking = reader.GetBool("clicking");
        g_config.minCPS = lc::ClampFloat(reader.GetFloat("minCPS", g_config.minCPS), 1.0f, 25.0f);
        g_config.maxCPS = lc::ClampFloat(reader.GetFloat("maxCPS", g_config.maxCPS), 1.0f, 25.0f);
        if (g_config.maxCPS < g_config.minCPS) g_config.maxCPS = g_config.minCPS;
        g_config.leftClick = reader.GetBool("left");
        g_config.rightClick = reader.GetBool("right");
        g_config.rightMinCPS = lc::ClampFloat(reader.GetFloat("rightMinCPS", g_config.rightMinCPS), 1.0f, 25.0f);
        g_config.rightMaxCPS = lc::ClampFloat(reader.GetFloat("rightMaxCPS", g_config.rightMaxCPS), 1.0f, 25.0f);
        if (g_config.rightMaxCPS < g_config.rightMinCPS) g_config.rightMaxCPS = g_config.rightMinCPS;
        g_config.rightBlockOnly = reader.GetBool("rightBlock");
        g_config.breakBlocks = reader.GetBool("breakBlocks");
        g_config.jitter = reader.GetBool("jitter");
        g_config.clickInChests = reader.GetBool("clickInChests");
        g_config.aimAssist = reader.GetBool("aimAssist");
        g_config.triggerbot = reader.GetBool("triggerbot");
        const bool wasBacktracking = g_config.backtrackEnabled;
        lc::transport::ApplySharedConfig(g_config, reader);
        if (wasBacktracking != g_config.backtrackEnabled)
            Log(g_config.backtrackEnabled ? "Backtrack enabled" : "Backtrack disabled");
        g_bridgeContext.setNotificationConfig(
            g_config.notificationsEnabled, g_config.notificationsLevel);
        lc::transport::ApplyKillAuraConfig(g_config, reader);
        g_config.speedBridge = reader.GetBool("speedBridge");
        g_config.speedBridgeBlockOnly = reader.GetBool("speedBridgeBlockOnly");
        g_config.speedBridgeHoldingShiftOnly = reader.GetBool("speedBridgeHoldingShiftOnly");
        g_config.speedBridgeLookingDownOnly = reader.GetBool("speedBridgeLookingDownOnly");
        g_config.gtbHelper = reader.GetBool("gtbHelper");
        g_config.nametags = reader.GetBool("nametags");
        g_config.nickHiderEnabled = reader.GetBool("nickHiderEnabled");
        g_config.nickHiderAlias = lc::NormalizeNickHiderAlias(reader.GetString("nickHiderAlias"));
        if (g_config.nickHiderAlias.empty()) g_config.nickHiderEnabled = false;
        lc::ConfigureNickHiderJvmti(g_config.nickHiderEnabled, g_config.nickHiderAlias);
        static bool lastNickHiderEnabled = false;
        static std::string lastNickHiderAlias;
        if (g_config.nickHiderEnabled != lastNickHiderEnabled || g_config.nickHiderAlias != lastNickHiderAlias) {
            lastNickHiderEnabled = g_config.nickHiderEnabled;
            lastNickHiderAlias = g_config.nickHiderAlias;
            Log("NickHider config: enabled=" + std::string(g_config.nickHiderEnabled ? "true" : "false")
                + " aliasLength=" + std::to_string(g_config.nickHiderAlias.size()));
        }
        g_config.closestPlayerInfo = reader.GetBool("closestPlayerInfo");
        bool fightStatusWasEnabled = g_config.fightStatus;
        g_config.fightStatus = reader.GetBool("fightStatus");
        if (fightStatusWasEnabled && !g_config.fightStatus) ResetFightStatusState18();
        g_config.nametagShowHealth = reader.GetBool("nametagShowHealth");
        g_config.nametagShowArmor = reader.GetBool("nametagShowArmor");
        g_config.nametagShowHeldItem = reader.GetBool("nametagShowHeldItem", true);
        g_config.nametagHideVanilla = reader.GetBool("nametagHideVanilla");
        g_config.nametagOpacity = lc::ClampInt(reader.GetInt("nametagOpacity", 100), 0, 100);
        g_config.chestEsp = reader.GetBool("chestEsp");
        g_config.chestStealer = reader.GetBool("chestStealerEnabled");
        g_config.refill = reader.GetBool("refillEnabled");
        g_config.refillDelayMs = lc::ClampInt(reader.GetInt("refillDelayMs", g_config.refillDelayMs), 50, 500);
        g_config.blockEsp = reader.GetBool("blockEspEnabled");
        g_config.blockEspBoxes = reader.GetBool("blockEspBoxes", true);
        g_config.blockEspTracers = reader.GetBool("blockEspTracers");
        g_config.blockEspHud = reader.GetBool("blockEspHud", true);
        {
            int v = reader.GetInt("blockEspMaxCount", -1);
            if (v >= 1) g_config.blockEspMaxCount = (v > 512) ? 512 : v;
            int r = reader.GetInt("blockEspRange", -1);
            if (r >= 1) g_config.blockEspRange = (r > 8) ? 8 : r;
            std::string blocksRaw = reader.GetString("blockEspBlocks");
            std::vector<lc::BlockEspTargetDef> parsed = lc::ParseBlockEspTargets(blocksRaw);
            LockGuard tlk(g_blockEspTargetsMutex);
            // The loader re-sends the full config ~5x/sec. Only bump the version (which
            // invalidates the per-chunk scan cache) when the target set actually changes;
            // otherwise the round-robin scan never accumulates before the next wipe and the
            // module appears to do nothing.
            bool changed = parsed.size() != g_blockEspTargets.size();
            if (!changed) {
                for (size_t i = 0; i < parsed.size(); i++) {
                    if (parsed[i].id != g_blockEspTargets[i].id ||
                        parsed[i].color != g_blockEspTargets[i].color) { changed = true; break; }
                }
            }
            if (changed) {
                g_blockEspTargets.swap(parsed);
                InterlockedIncrement(&g_blockEspTargetsVersion);
            }
        }
        g_config.reachEnabled = reader.GetBool("reachEnabled");
        g_config.velocityEnabled = reader.GetBool("velocityEnabled");
        g_config.hitDelayFixEnabled = reader.GetBool("hitDelayFixEnabled");
        g_config.autoRodEnabled = reader.GetBool("autoRodEnabled");
        if (!g_config.autoRodEnabled) {
            g_autoRodModule.cancelRequests();
            SetModuleStatusLegacy("autorod", "");
        }
        g_config.autoRodSlotMode = lc::ClampInt(reader.GetInt("autoRodSlotMode", g_config.autoRodSlotMode), 0, 9);
        g_config.autoRodVerifyForcedSlot = reader.GetBool("autoRodVerifyForcedSlot", true);
        g_config.autoRodExtensionTicks = lc::ClampInt(
            reader.GetInt("autoRodExtensionTicks", g_config.autoRodExtensionTicks),
            autorod::kMinExtensionTicks, autorod::kMaxExtensionTicks);
        g_config.autoRodHoldToExtend = reader.GetBool("autoRodHoldToExtend", false);
        g_config.throwpotEnabled = reader.GetBool("throwpotEnabled");
        if (!g_config.throwpotEnabled) {
            g_throwPotModule.cancel();
            SetModuleStatusLegacy("throwpot", "");
        }
        g_config.autoHealEnabled = reader.GetBool("autoHealEnabled");
        if (!g_config.autoHealEnabled) SetModuleStatusLegacy("autoheal", "");
        g_config.autoHealHealth = lc::ClampInt(reader.GetInt("autoHealHealth", g_config.autoHealHealth), 1, 20);
        g_config.autoHealDelayMs = lc::ClampInt(reader.GetInt("autoHealDelayMs", g_config.autoHealDelayMs), 50, 2000);
        g_config.autoToolEnabled = reader.GetBool("autoToolEnabled");
        g_config.autoToolSwapWeapon = reader.GetBool("autoToolSwapWeapon", true);
        g_config.autoToolInstantSwap = reader.GetBool("autoToolInstantSwap", true);
        g_config.autoToolSwapToDelay = lc::ClampInt(reader.GetInt("autoToolSwapToDelay", 50), 0, 500);
        g_config.autoToolSwapBack = reader.GetBool("autoToolSwapBack", false);
        g_config.autoToolSwapBackDelay = lc::ClampInt(reader.GetInt("autoToolSwapBackDelay", 350), 0, 1000);
        g_config.autoToolRequireMouseDown = reader.GetBool("autoToolRequireMouseDown", true);
        g_config.autoToolOnlySneaking = reader.GetBool("autoToolOnlySneaking", false);
        g_config.autoToolBedwarsMode = reader.GetBool("autoToolBedwarsMode", true);
        g_config.blockInEnabled = reader.GetBool("blockInEnabled");
        if (!g_config.blockInEnabled) g_blockInModule.cancelPending(g_bridgeContext);
        g_config.blockInDelayMs = lc::ClampInt(
            reader.GetInt("blockInDelayMs", g_config.blockInDelayMs), 0, 1000);

        std::string showModuleListRaw = reader.GetString("showModuleList");
        g_config.showModuleList = showModuleListRaw.empty() ? true : (showModuleListRaw == "true");

        int style = reader.GetInt("moduleListStyle", -1);
        if (style >= 0) g_config.moduleListStyle = aoko::ui::ClampModuleListStyle(style);

        g_config.moduleListEffects = reader.GetBool("moduleListEffects", false);
        std::string showLogoRaw = reader.GetString("showLogo");
        g_config.showLogo = showLogoRaw.empty() ? true : (showLogoRaw == "true");

        std::string guiThemeRaw = reader.GetString("guiTheme");
        g_config.guiTheme = guiThemeRaw.empty() ? "Default" : guiThemeRaw;

        g_config.nametagShowHealth = reader.GetBool("nametagShowHealth");
        g_config.nametagShowArmor = reader.GetBool("nametagShowArmor");
        g_config.nametagShowHeldItem = reader.GetBool("nametagShowHeldItem", true);
        g_config.nametagHideVanilla = reader.GetBool("nametagHideVanilla");
        g_config.nametagOpacity = lc::ClampInt(reader.GetInt("nametagOpacity", 100), 0, 100);

        int nametagRange = reader.GetInt("nametagRange", -1);
        if (nametagRange < 1) nametagRange = g_config.nametagRange;
        if (nametagRange > 8) nametagRange = 8;
        g_config.nametagRange = nametagRange;

        int chestEspRange = reader.GetInt("chestEspRange", -1);
        if (chestEspRange < 1) chestEspRange = g_config.chestEspRange;
        if (chestEspRange > 8) chestEspRange = 8;
        g_config.chestEspRange = chestEspRange;

        int reachChance = reader.GetInt("reachChance", -1);
        if (reachChance < 1) reachChance = g_config.reachChance;
        if (reachChance > 100) reachChance = 100;
        g_config.reachChance = reachChance;

        int velocityHorizontal = reader.GetInt("velocityHorizontal", -1);
        if (velocityHorizontal < 1) velocityHorizontal = g_config.velocityHorizontal;
        if (velocityHorizontal > 100) velocityHorizontal = 100;
        g_config.velocityHorizontal = velocityHorizontal;

        int velocityVertical = reader.GetInt("velocityVertical", -1);
        if (velocityVertical < 1) velocityVertical = g_config.velocityVertical;
        if (velocityVertical > 100) velocityVertical = 100;
        g_config.velocityVertical = velocityVertical;

        int velocityChance = reader.GetInt("velocityChance", -1);
        if (velocityChance < 1) velocityChance = g_config.velocityChance;
        if (velocityChance > 100) velocityChance = 100;
        g_config.velocityChance = velocityChance;

        g_config.antiDebuffEnabled = reader.GetBool("antiDebuffEnabled");

        int speedBridgeDelayMs = reader.GetInt("speedBridgeDelayMs", -1);
        if (speedBridgeDelayMs < 20) speedBridgeDelayMs = g_config.speedBridgeDelayMs;
        if (speedBridgeDelayMs > 250) speedBridgeDelayMs = 250;
        g_config.speedBridgeDelayMs = speedBridgeDelayMs;

        int chestStealerDelayMs = reader.GetInt("chestStealerDelayMs", -1);
        if (chestStealerDelayMs < 50) chestStealerDelayMs = g_config.chestStealerDelayMs;
        if (chestStealerDelayMs > 500) chestStealerDelayMs = 500;
        g_config.chestStealerDelayMs = chestStealerDelayMs;
        bool legacyMenuCheck = reader.GetBool("chestStealerMenuCheck", true);
        g_config.chestStealerTitleCheck = reader.GetBool("chestStealerTitleCheck", legacyMenuCheck);
        g_config.chestStealerCustomItemsCheck = reader.GetBool("chestStealerCustomItemsCheck", legacyMenuCheck);
        g_config.chestStealerPhysicalCheck = reader.GetBool("chestStealerPhysicalCheck", legacyMenuCheck);
        g_config.chestStealerMenuCheck = g_config.chestStealerTitleCheck || g_config.chestStealerCustomItemsCheck || g_config.chestStealerPhysicalCheck;

        std::string gtbHint = reader.GetString("gtbHint");
        int gtbCount = reader.GetInt("gtbCount", g_config.gtbCount);
        if (gtbCount < 0) gtbCount = g_config.gtbCount;
        std::string gtbPreview = reader.GetString("gtbPreview");
        if (!gtbHint.empty()) g_config.gtbHint = gtbHint;
        g_config.gtbCount = gtbCount;
        if (!gtbPreview.empty()) g_config.gtbPreview = gtbPreview;

        float reachMin = reader.GetFloat("reachMin");
        float reachMax = reader.GetFloat("reachMax");
        if (reachMin <= 0.0f) reachMin = g_config.reachMin;
        if (reachMax < reachMin) reachMax = reachMin;
        g_config.reachMin = reachMin;
        g_config.reachMax = reachMax;
        g_config.reachChanceMode = reader.GetInt("reachChanceMode", g_config.reachChanceMode);
        g_config.reachOnlyWhileSprinting = reader.GetBool("reachOnlyWhileSprinting", g_config.reachOnlyWhileSprinting);
        g_config.reachDisableInWater = reader.GetBool("reachDisableInWater", g_config.reachDisableInWater);
        g_config.reachVerticalCheck = reader.GetBool("reachVerticalCheck", g_config.reachVerticalCheck);

        static bool lastNametagsLogged = false;
        if (g_config.nametags != lastNametagsLogged) {
            lastNametagsLogged = g_config.nametags;
            Log(std::string("Config: nametags=") + (g_config.nametags ? "true" : "false"));
        }

        static bool lastHideVanillaLogged = false;
        if (g_config.nametagHideVanilla != lastHideVanillaLogged) {
            lastHideVanillaLogged = g_config.nametagHideVanilla;
            Log(std::string("Config: nametagHideVanilla=") + (g_config.nametagHideVanilla ? "true" : "false"));
        }

        static bool loggedExtendedFields = false;
        if (!loggedExtendedFields) {
            loggedExtendedFields = true;
            Log("Config parser accepts extended parity fields (GTB/Reach/Velocity/Caps).");
        }

        // Per-module keybinds (-1 means absent / don't override)
        { int v = reader.GetInt("keybindAutoclicker", -1);  if (v >= 0) g_config.keybindAutoclicker  = v; }
        { int v = reader.GetInt("keybindSpeedBridge", -1);  if (v >= 0) g_config.keybindSpeedBridge  = v; }
        { int v = reader.GetInt("keybindNametags", -1);      if (v >= 0) g_config.keybindNametags      = v; }
        { int v = reader.GetInt("keybindClosestPlayer", -1); if (v >= 0) g_config.keybindClosestPlayer = v; }
        { int v = reader.GetInt("keybindFightStatus", -1);   if (v >= 0) g_config.keybindFightStatus   = v; }
        { int v = reader.GetInt("keybindChestEsp", -1);      if (v >= 0) g_config.keybindChestEsp      = v; }
        { int v = reader.GetInt("keybindChestStealer", -1);  if (v >= 0) g_config.keybindChestStealer  = v; }
        { int v = reader.GetInt("keybindRefill", -1);        if (v >= 0) g_config.keybindRefill        = v; }
        { int v = reader.GetInt("keybindBlockEsp", -1);      if (v >= 0) g_config.keybindBlockEsp      = v; }
        { int v = reader.GetInt("keybindBedPlates", -1);     if (v >= 0) g_config.keybindBedPlates     = v; }
        { int v = reader.GetInt("keybindFireballWarning", -1); if (v >= 0) g_config.keybindFireballWarning = v; }
        { int v = reader.GetInt("keybindAutoRod", -1);       if (v >= 0) g_config.keybindAutoRod = lc::ClampInt(v, 0, 255); }
        { int v = reader.GetInt("keybindThrowpot", -1);      if (v >= 0) g_config.keybindThrowpot = lc::ClampInt(v, 0, 255); }
        { int v = reader.GetInt("keybindAutoTool", -1);      if (v >= 0) g_config.keybindAutoTool = lc::ClampInt(v, 0, 255); }
        { int v = reader.GetInt("keybindBlockIn", -1);       if (v >= 0) g_config.keybindBlockIn = lc::ClampInt(v, 0, 255); }

        g_config.pixelPartyAssist = reader.GetBool("pixelPartyAssist");
        int ppRadius = reader.GetInt("pixelPartyScanRadius", g_config.pixelPartyScanRadius);
        if (ppRadius < 8) ppRadius = 8;
        if (ppRadius > 48) ppRadius = 48;
        g_config.pixelPartyScanRadius = ppRadius;
        g_config.pixelPartyAutoLook = reader.GetBool("pixelPartyAutoLook");
        g_config.pixelPartyAutoWalk = reader.GetBool("pixelPartyAutoWalk");

        g_config.hudEditor = reader.GetBool("hudEditor");
        }

        // HUD editor state is protected separately so the long configuration
        // parse cannot block render/editor work. Keep the established HUD ->
        // config lock order for this short reconciliation and layout snapshot.
        {
        LockGuard hudLock(g_hudEditorMutex);
        LockGuard lk(g_configMutex);
        lc::transport::ReconcileHudLayoutConfig(
            line, g_config.hudEditor, g_hudEditor, g_hudLayout);
        }
    }
}

// Serializes the two send() sites on the client socket (state publish and
// commandResult drain), both on the inbound socket thread.
static int SendJsonLineLocked(SOCKET sock, const std::string& line) {
    LockGuard lk(g_socketMutex);
    return lc::SendJsonLine(sock, line);
}

void ServerLoop() {
    lc::transport::LoopbackServer server(&g_serverSocket, &g_clientSocket);
    const bool listening = server.Open(Log);

    // FIX: Force C locale for correct JSON float formatting (dots not commas)
    setlocale(LC_NUMERIC, "C"); 

    // Attach through JniEnv so the TLS slot records this thread: DetachThisThread() at
    // the end of this function is then the only detach path for it, whether or not an
    // account command ran and primed the slot.
    JNIEnv* env = JniEnv::AttachThisThread(g_jvm, "LegoBridge");
    lc::InstallNickHiderJvmti(g_jvm, lc::NickHiderJvmtiGeneration::Legacy189, Log);
    anti_debuff_jvmti::Install(g_jvm, Log);
    freecam_jvmti::Install(g_jvm, freecam_jvmti::Generation::Legacy189, Log);
    lc::render_frame::Install(g_jvm, lc::render_frame::Generation::Legacy189, Log);
    ka_premotion::Install(g_jvm, Log);
    ka_premotion::SetAttackHandler(KillAuraPremotionAttackHandler);
    ka_premotion::SetAttackGate(KillAuraPremotionTickGate);

    Log("Discovering classes...");
    bool mapped = DiscoverMappings(env);
    Log(mapped ? "Discovery OK" : "Discovery FAILED");

    // One "waiting" line per accept cycle, not per failed accept: when the port
    // was never taken accept() fails immediately, and a line here would both spin
    // a core and flood the log.
    if (listening) Log("Waiting for client...");
    while (IsBridgeRunning()) {
        SOCKET clientSocket = server.AcceptClient();
        if (clientSocket == INVALID_SOCKET) {
            if (!IsBridgeRunning()) break;
            // Never retry an accept that cannot succeed without pausing: a socket
            // that is not listening fails instantly.
            Sleep(100);
            continue;
        }
        Log("Client connected");
        g_lastActionState.Reset();
        ClearPendingLegacySlotClicks();
        AccountCommandRouter::ClearReplies();

        // Set non-blocking for reading config from C#
        u_long mode = 1; ioctlsocket(clientSocket, FIONBIO, &mode);

        lc::transport::ConnectionFramer framer(2048);
        lc::transport::CapabilitySender capabilitySender;
        bool capabilitiesSent = false;
        bool capabilitiesAttempted = false;
        DWORD lastStateReadMs = 0;
        DWORD lastStatePublishMs = 0;
        bool hadWorldSample = false;
        bool lastInWorld = false;
        DWORD lastSpeedBridgeMs = 0;
        DWORD lastKillAuraMs = 0;
        DWORD lastAutoRodMs = 0;
        DWORD lastThrowPotMs = 0;
        DWORD lastAutoHealMs = 0;
        DWORD lastAutoToolMs = 0;
        DWORD lastBlockInMs = 0;
        DWORD lastClutchMs = 0;
        DWORD lastHitDelayMs = 0;
        DWORD lastBacktrackMs = 0;
        DWORD lastReachMs = 0;
        DWORD lastVelocityMs = 0;
        DWORD lastAntiDebuffMs = 0;
        DWORD lastFreecamMs = 0;
        DWORD lastPixelPartyMs = 0;
        DWORD lastAimSensitivityMs = 0;
        DWORD lastFastPlaceMs = 0;
        DWORD lastSprintMs = 0;
        DWORD lastWTapMs = 0;
        DWORD lastJumpResetMs = 0;
        DWORD lastNoHurtCamMs = 0;
        bool killAuraWasEnabled = false;
        while (IsBridgeRunning()) {
            // Complete a previously deferred suspend cleanup once callbacks exit.
            if (ka_premotion::IsSuspendCleanupPending())
                ka_premotion::RetrySuspendCleanup(env);
            if (LegacyTransitionResetPending() && !ka_premotion::IsSuspendCleanupPending())
                CompleteLegacyTransitionReset(env);
            if (!capabilitiesSent) {
                const int capabilitiesResult = capabilitySender.TrySend(
                    clientSocket, lc::LegacyCapabilitiesJson(), !capabilitiesAttempted, Log);
                capabilitiesSent = capabilitiesResult > 0;
                capabilitiesAttempted = true;
                if (capabilitiesSent) Log("Sent bridge capabilities packet");
                // Keep the capability line contiguous on the newline-delimited
                // stream.  A nonblocking send may have queued only a prefix;
                // publishing state before the remainder would interleave two
                // logical lines and poison the loader's receive buffer.
                if (capabilitiesResult < 0) break;
                if (!capabilitiesSent) {
                    Sleep(1);
                    continue;
                }
            }

            
            // Check config
            bool nametagsEnabled = false;
            bool needEntityTelemetry = false;
            Config cfgSnapshot;
            {
                LockGuard lk(g_configMutex);
                nametagsEnabled = g_config.nametags;
                needEntityTelemetry = g_config.nametags || g_config.hitParticles || g_config.closestPlayerInfo || g_config.aimAssist || g_config.fightStatus || g_config.fireballWarning || g_config.tntTimer || lc::NeedsPlayerOverlays(g_config);
                cfgSnapshot = g_config;
            }
            anti_debuff_jvmti::SetEnabled(cfgSnapshot.antiDebuffEnabled);

            const DWORD nowMs = GetTickCount();
            const bool pixelPartyFast = cfgSnapshot.pixelPartyAssist &&
                (cfgSnapshot.pixelPartyAutoLook || cfgSnapshot.pixelPartyAutoWalk);
            const bool stateDue = lc::IsTelemetryIntervalDue(
                nowMs, lastStateReadMs,
                pixelPartyFast ? lc::kEntityPublishIntervalMs : lc::kStateReadIntervalMs);
            const unsigned int publishInterval = (needEntityTelemetry || pixelPartyFast)
                ? lc::kEntityPublishIntervalMs
                : lc::kStateReadIntervalMs;
            const bool publishDue = lc::IsTelemetryIntervalDue(
                nowMs, lastStatePublishMs, publishInterval);
            const bool speedBridgeEnabled =
                cfgSnapshot.speedBridge || g_speedBridgeModule.busy();
            const bool speedBridgeDue = speedBridgeEnabled &&
                lc::IsTelemetryIntervalDue(nowMs, lastSpeedBridgeMs, lc::kSpeedBridgeIntervalMs);
            const bool autoRodEnabled =
                cfgSnapshot.autoRodEnabled || g_autoRodModule.busy();
            const bool autoRodDue = autoRodEnabled &&
                lc::IsTelemetryIntervalDue(nowMs, lastAutoRodMs, lc::kAutoRodIntervalMs);
            const bool throwPotEnabled =
                cfgSnapshot.throwpotEnabled || g_throwPotModule.busy();
            const bool throwPotDue = throwPotEnabled &&
                lc::IsTelemetryIntervalDue(nowMs, lastThrowPotMs, lc::kThrowPotIntervalMs);
            const bool autoHealEnabled =
                cfgSnapshot.autoHealEnabled || g_autoHealModule.busy();
            const bool autoHealDue = autoHealEnabled &&
                lc::IsTelemetryIntervalDue(nowMs, lastAutoHealMs, lc::kAutoHealIntervalMs);
            const bool autoToolEnabled =
                cfgSnapshot.autoToolEnabled || g_autoToolModule.busy();
            const bool autoToolDue = autoToolEnabled &&
                lc::IsTelemetryIntervalDue(nowMs, lastAutoToolMs, lc::kAutoToolIntervalMs);
            const bool blockInEnabled =
                cfgSnapshot.blockInEnabled || g_blockInModule.active();
            const bool blockInDue = blockInEnabled &&
                lc::IsTelemetryIntervalDue(nowMs, lastBlockInMs, lc::kBlockInIntervalMs);
            const bool clutchEnabled = cfgSnapshot.clutchEnabled || g_clutchModule.active();
            const bool clutchDue = clutchEnabled &&
                lc::IsTelemetryIntervalDue(nowMs, lastClutchMs, lc::kClutchIntervalMs);
            const bool hitDelayDue = cfgSnapshot.hitDelayFixEnabled &&
                lc::IsTelemetryIntervalDue(nowMs, lastHitDelayMs, lc::kHitDelayFixIntervalMs);
            const bool fastPlaceDue = cfgSnapshot.fastPlace &&
                lc::IsTelemetryIntervalDue(nowMs, lastFastPlaceMs, lc::kFastPlaceIntervalMs);
            const bool sharedModulesDue = g_sharedModules.needsTick(cfgSnapshot, nowMs);
            const bool sprintDue = (cfgSnapshot.sprint || g_sprintWTapModule.sprintManaging()) &&
                lc::IsTelemetryIntervalDue(nowMs, lastSprintMs, lc::kSprintIntervalMs);
            const bool jumpResetDue = (cfgSnapshot.jumpReset || g_jumpResetModule.busy()) &&
                lc::IsTelemetryIntervalDue(nowMs, lastJumpResetMs, lc::kJumpResetIntervalMs);
            const bool wTapDue = (cfgSnapshot.wTap || g_sprintWTapModule.wtapBusy()) &&
                lc::IsTelemetryIntervalDue(nowMs, lastWTapMs, lc::kWTapIntervalMs);
            const bool noHurtCamDue = cfgSnapshot.noHurtCam &&
                lc::IsTelemetryIntervalDue(nowMs, lastNoHurtCamMs, lc::kNoHurtCamIntervalMs);
            const bool backtrackEnabled = cfgSnapshot.backtrackEnabled || g_backtrack.active();
            const bool backtrackDue = backtrackEnabled &&
                lc::IsTelemetryIntervalDue(nowMs, lastBacktrackMs, lc::kBacktrackIntervalMs);
            const bool reachEnabled = cfgSnapshot.reachEnabled;
            const bool reachDue = reachEnabled &&
                lc::IsTelemetryIntervalDue(nowMs, lastReachMs, lc::kReachIntervalMs);
            const bool velocityEnabled = cfgSnapshot.velocityEnabled || g_velocityModule.hasPending();
            const bool velocityDue = velocityEnabled &&
                lc::IsTelemetryIntervalDue(nowMs, lastVelocityMs, lc::kVelocityIntervalMs);
            static bool s_killAuraFreecamCleared = false;
            const bool freecamBlocksLoop = freecam_jvmti::BlocksInteraction();
            if (!freecamBlocksLoop) s_killAuraFreecamCleared = false;
            bool kaActiveForFreecam = false;
            if (freecamBlocksLoop) {
                LockGuard lk(g_killAuraUnavailableMutex);
                kaActiveForFreecam = g_killAuraHasTarget || g_killAuraBlocking;
            }
            const bool killAuraFreecamNeedsTick = freecamBlocksLoop &&
                (!s_killAuraFreecamCleared || kaActiveForFreecam);
            const bool killAuraDue = (cfgSnapshot.killAura || killAuraWasEnabled) &&
                (!cfgSnapshot.killAura || killAuraFreecamNeedsTick ||
                 lc::IsTelemetryIntervalDue(nowMs, lastKillAuraMs, lc::kKillAuraWorkerIntervalMs));
            const bool pixelPartyDue = cfgSnapshot.pixelPartyAssist &&
                lc::IsTelemetryIntervalDue(nowMs, lastPixelPartyMs, lc::kPixelPartyIntervalMs);
            static bool s_antiDebuffWasEnabled = false;
            const bool antiDebuffDue = (cfgSnapshot.antiDebuffEnabled || s_antiDebuffWasEnabled) &&
                lc::IsTelemetryIntervalDue(nowMs, lastAntiDebuffMs, lc::kAntiDebuffIntervalMs);
            const bool freecamDue = (cfgSnapshot.freecam || freecam_jvmti::IsActive() || freecam_jvmti::IsDisarmed()) &&
                lc::IsTelemetryIntervalDue(nowMs, lastFreecamMs, lc::kFreecamIntervalMs);

            const unsigned long long stateScanPerfStarted =
                lc::NativePerfDiagnosticsShared().Enabled() ? lc::NativePerfTimestamp() : 0;
            GameState state;
            const bool jniDue =
                stateDue || speedBridgeDue || autoRodDue || throwPotDue || autoHealDue ||
                blockInDue || clutchDue || autoToolDue || hitDelayDue ||
                backtrackDue ||
                reachDue || velocityDue || killAuraDue || pixelPartyDue || antiDebuffDue ||
                fastPlaceDue || sharedModulesDue || sprintDue || wTapDue || noHurtCamDue || jumpResetDue ||
                freecamDue || IsWorldTransitionActive();
            if (jniDue) {
                LockGuard jniLk(g_stateJniMutex);
                if (stateDue) {
                    if (g_mcInstance && g_thePlayerField) {
                        jobject localPlayer = env->GetObjectField(g_mcInstance, g_thePlayerField);
                        if (env->ExceptionCheck()) { env->ExceptionClear(); localPlayer = nullptr; }
                        if (localPlayer) {
                            const std::string stableName = GetStablePlayerName(env, localPlayer);
                            lc::SetNickHiderJvmtiLocalName(
                                !g_nickHiderOriginalProfileName.empty() ? g_nickHiderOriginalProfileName : stableName);
                            env->DeleteLocalRef(localPlayer);
                        }
                    }
                    if (cfgSnapshot.aimAssist &&
                        lc::IsTelemetryIntervalDue(nowMs, lastAimSensitivityMs, 250)) {
                        RefreshPixelPartyMouseSensitivityLegacy(env);
                        lastAimSensitivityMs = nowMs;
                    }
                    state = ReadGameState(env);
                    {
                        lc::game::Mc189GameView view = LegacyGameView(env, &state);
                        g_autoRodModule.observeWorld(g_bridgeContext, view);
                    }
                    UpdateSimpleModuleStatusLegacy(cfgSnapshot);
                    lastStateReadMs = nowMs;
                    { LockGuard lk(g_stateMutex); g_gameState = state; }

                    const bool inWorldNow = state.mapped && state.inWorld;
                    if (hadWorldSample && inWorldNow != lastInWorld) {
                        ScheduleWorldTransition(env, inWorldNow ? "world-entered" : "left-world");
                    }
                    hadWorldSample = true;
                    lastInWorld = inWorldNow;
                } else {
                    LockGuard lk(g_stateMutex);
                    state = g_gameState;
                }

                bool transitionActive = IsWorldTransitionActive();
                if (transitionActive && stateDue) {
                    transitionActive = !TryCompleteWorldTransition(env, state.mapped && state.inWorld);
                }
                if (backtrackDue) {
                    lc::game::Mc189GameView view = LegacyGameView(env, &state);
                    g_backtrack.tick(env, g_bridgeContext, view, cfgSnapshot, g_gameClassLoader,
                        g_mcInstance, g_thePlayerField, transitionActive || freecam_jvmti::BlocksInteraction());
                    lastBacktrackMs = nowMs;
                }
                if (!transitionActive) {
                const bool freecamBlocks = freecam_jvmti::BlocksInteraction();
                if ((autoRodDue || throwPotDue) && !freecamBlocks) {
                    lc::game::Mc189GameView conflictView = LegacyGameView(env, &state);
                    lc::game::ResolveSharedRodPotTrigger(
                        g_bridgeContext, conflictView, cfgSnapshot, g_autoRodModule, g_throwPotModule);
                }
                if (autoRodDue) {
                    lc::game::Mc189GameView view = LegacyGameView(env, &state);
                    g_autoRodModule.observeWorld(g_bridgeContext, view);
                    lc::game::AutoRodBusy busy;
                    busy.blockIn = g_blockInModule.active() || g_clutchModule.active() || freecamBlocks;
                    busy.throwPot = IsThrowPotLegacyTransactionActive();
                    busy.autoHeal = g_autoHealModule.busy();
                    busy.combat = g_killAuraBlocking.load();
                    g_autoRodModule.tick(g_bridgeContext, view, cfgSnapshot, busy);
                    lastAutoRodMs = nowMs;
                }
                if (throwPotDue) {
                    lc::game::Mc189GameView view = LegacyGameView(env, &state);
                    const bool busyGate = g_autoRodModule.busy() ||
                        g_autoHealModule.busy() || g_autoToolModule.busy() ||
                        g_blockInModule.active() || g_clutchModule.active() || freecamBlocks ||
                        g_killAuraBlocking.load();
                    Config tpCfg = cfgSnapshot;
                    if (freecamBlocks) tpCfg.throwpotEnabled = false;
                    g_throwPotModule.tick(g_bridgeContext, view, tpCfg, busyGate);
                    lastThrowPotMs = nowMs;
                }
                if (autoHealDue) {
                    lc::game::Mc189GameView view = LegacyGameView(env, &state);
                    const bool busyGate = g_autoRodModule.busy() ||
                        IsThrowPotLegacyTransactionActive() || g_autoToolModule.busy() ||
                        g_blockInModule.active() || g_clutchModule.active() || freecamBlocks;
                    Config ahCfg = cfgSnapshot;
                    if (freecamBlocks) ahCfg.autoHealEnabled = false;
                    g_autoHealModule.tick(g_bridgeContext, view, ahCfg, busyGate);
                    lastAutoHealMs = nowMs;
                }
                if (blockInDue || clutchDue) {
                    lc::game::Mc189GameView view = LegacyGameView(env, &state);
                    lc::game::BlockInBusy busy;
                    busy.killAuraBlocking = g_killAuraBlocking.load();
                    busy.autoRod = g_autoRodModule.busy();
                    busy.throwPot = IsThrowPotLegacyTransactionActive();
                    busy.autoHeal = g_autoHealModule.busy();
                    busy.autoTool = g_autoToolModule.busy();
                    Config biCfg = cfgSnapshot;
                    if (freecamBlocks) biCfg.blockInEnabled = false;
                    if (blockInDue) {
                        g_blockInModule.tick(g_bridgeContext, view, biCfg, busy);
                        lastBlockInMs = nowMs;
                    }
                    if (clutchDue) {
                        g_clutchModule.tick(g_bridgeContext, view, biCfg, nowMs,
                            freecamBlocks || busy.any() || g_blockInModule.active());
                        lastClutchMs = nowMs;
                    }
                }
                if (pixelPartyDue) {
                    UpdatePixelPartyAssistLegacy(env, cfgSnapshot, state);
                    lastPixelPartyMs = nowMs;
                }
                if (speedBridgeDue) {
                    lc::game::Mc189GameView view = LegacyGameView(env, &state);
                    g_speedBridgeModule.tick(g_bridgeContext, view, cfgSnapshot);
                    lastSpeedBridgeMs = nowMs;
                }
                if (reachDue) {
                    lc::game::Mc189GameView view = LegacyGameView(env, &state);
                    g_reachModule.tick(g_bridgeContext, view, cfgSnapshot, cfgSnapshot.reachMax);
                    lastReachMs = nowMs;
                }
                if (velocityDue) {
                    lc::game::Mc189GameView view = LegacyGameView(env, &state);
                    g_velocityModule.tick(g_bridgeContext, view, cfgSnapshot);
                    if (cfgSnapshot.noHurtCam) {
                        int hurtTime = 0;
                        if (view.readHurtTime(hurtTime) &&
                            jumpreset::NoHurtCamClearAllowed(
                                hurtTime, cfgSnapshot.velocityEnabled,
                                g_velocityModule.lastHurtTime(),
                                cfgSnapshot.jumpReset,
                                g_jumpResetModule.seenHurt())) {
                            view.writeHurtTime(0);
                        }
                    }
                    lastVelocityMs = nowMs;
                }
                if (killAuraDue) {
                    Config kaCfg = cfgSnapshot;
                    if (freecamBlocks) {
                        kaCfg.killAura = false;
                        s_killAuraFreecamCleared = true;
                    }
                    UpdateKillAuraLegacy(env, kaCfg);
                    if (cfgSnapshot.killAura && !freecamBlocks) lastKillAuraMs = nowMs;
                    killAuraWasEnabled = cfgSnapshot.killAura;
                }
                if (antiDebuffDue) {
                    lc::game::Mc189GameView view = LegacyGameView(env, &state);
                    g_antiDebuffModule.tick(g_bridgeContext, view, cfgSnapshot);
                    lastAntiDebuffMs = nowMs;
                    s_antiDebuffWasEnabled = cfgSnapshot.antiDebuffEnabled;
                }
                if (hitDelayDue) {
                    lc::game::Mc189GameView view = LegacyGameView(env, &state);
                    g_hitDelayFixModule.tick(g_bridgeContext, view, cfgSnapshot);
                    lastHitDelayMs = nowMs;
                }
                if (autoToolDue) {
                    lc::game::Mc189GameView view = LegacyGameView(env, &state);
                    lc::game::AutoToolBusy busy;
                    busy.autoRod = g_autoRodModule.busy();
                    busy.throwPot = IsThrowPotLegacyTransactionActive();
                    busy.autoHeal = g_autoHealModule.busy();
                    busy.blockIn = g_blockInModule.active() || g_clutchModule.active();
                    busy.killAuraBlocking = g_killAuraBlocking.load();
                    Config atCfg = cfgSnapshot;
                    if (freecamBlocks) atCfg.autoToolEnabled = false;
                    g_autoToolModule.tick(g_bridgeContext, view, atCfg, busy);
                    lastAutoToolMs = nowMs;
                }
                if (fastPlaceDue) {
                    lc::game::Mc189GameView view = LegacyGameView(env, &state);
                    lc::game::FastPlaceBusy busy;
                    busy.autoRod = g_autoRodModule.busy();
                    busy.throwPot = IsThrowPotLegacyTransactionActive();
                    busy.autoHeal = g_autoHealModule.busy();
                    busy.blockIn = g_blockInModule.active() || g_clutchModule.active() || freecamBlocks;
                    busy.killAura = g_killAuraBlocking;
                    g_fastPlaceModule.tick(g_bridgeContext, view, cfgSnapshot, busy);
                    lastFastPlaceMs = nowMs;
                }
                if (sharedModulesDue) {
                    lc::game::Mc189GameView view = LegacyGameView(env, &state);
                    g_sharedModules.tick(g_bridgeContext, view, cfgSnapshot, nowMs);
                }
                if (freecamDue) {
                    lc::game::Mc189GameView view = LegacyGameView(env, &state);
                    freecam_jvmti::Tick(env, g_mcInstance, g_gameClassLoader,
                                        g_bridgeContext, view, cfgSnapshot);
                    lastFreecamMs = nowMs;
                }
                // WTap runs before Sprint so Sprint sees a reset that starts
                // or ends in this pass when both are due, instead of one pass later.
                if (wTapDue) {
                    lc::game::Mc189GameView view = LegacyGameView(env, &state);
                    g_sprintWTapModule.tickWTap(g_bridgeContext, view, cfgSnapshot);
                    lastWTapMs = nowMs;
                }
                if (sprintDue) {
                    lc::game::Mc189GameView view = LegacyGameView(env, &state);
                    g_sprintWTapModule.tickSprint(g_bridgeContext, view, cfgSnapshot);
                    lastSprintMs = nowMs;
                }
                if (jumpResetDue) {
                    lc::game::Mc189GameView view = LegacyGameView(env, &state);
                    g_jumpResetModule.tick(g_bridgeContext, view, cfgSnapshot);
                    lastJumpResetMs = nowMs;
                }
                if (noHurtCamDue) {
                    UpdateNoHurtCamLegacy(env, cfgSnapshot, state);
                    lastNoHurtCamMs = nowMs;
                }
                }
                if (state.mapped && state.inWorld && !transitionActive) {
                    lc::render_frame::ArmLegacy(env, g_jvm, g_gameClassLoader, g_mcInstance,
                        lc::render_frame::Config{lc::render_frame::Generation::Legacy189, Log});
                    lc::render_frame::SetCaptureContext(
                        g_renderWorldEpoch18.load(std::memory_order_acquire), true);
                } else {
                    lc::render_frame::SetCaptureContext(0, false);
                }
            } else {
                LockGuard lk(g_stateMutex);
                state = g_gameState;
            }
            lc::RecordNativePerfSince(lc::PERF_SCAN_LOOP, stateScanPerfStarted);
            if (!cfgSnapshot.reachEnabled) {
                g_reachModule.reset();
            }
            if (!cfgSnapshot.velocityEnabled) {
                g_velocityModule.clearState(g_bridgeContext);
            }

            bool publishFailed = false;
            if (publishDue) {
                const unsigned long long statePublishPerfStarted =
                    lc::NativePerfDiagnosticsShared().Enabled() ? lc::NativePerfTimestamp() : 0;
                lc::transport::JsonObjectWriter json;
#ifdef __linux__
                WriteLinuxWindow(json);
#endif
                json.Bool("mapped", state.mapped);
                json.Bool("inWorld", state.inWorld);
                json.Bool("guiOpen", state.guiOpen);
                json.String("screenName", state.screenName);
                json.String("actionBar", state.actionBar);
                json.Raw("health", std::to_string(lc::JsonFiniteNumber(state.health, 20.0)));
                json.Raw("posX", std::to_string(lc::JsonFiniteNumber(state.posX, 0.0)));
                json.Raw("posY", std::to_string(lc::JsonFiniteNumber(state.posY, 0.0)));
                json.Raw("posZ", std::to_string(lc::JsonFiniteNumber(state.posZ, 0.0)));
                json.Raw("pitch", std::to_string(lc::JsonFiniteNumber(state.pitch, 0.0)));
                // Aim assist needs the camera FOV and the viewport it projects in. The
                // host's controller sizes its step from both and otherwise assumes 70
                // degrees and the OS window rect. RenderNametags projects entities with
                // GetClientRect(w, h) on this window, so publish that same space, and
                // the FOV the camera poll already captured (BgCamState18::fov, filled in
                // ReadCameraState18 from gameSettings.fovSetting). No extra JNI call.
                // Until the first camera poll (and for one tick after a world change
                // clears it) the snapshot still holds 0, which is not a usable FOV.
                char fovBuf[32];
                float publishedFov = SnapshotBgCam18().fov;
                if (!(publishedFov > 0.0f) || !std::isfinite(publishedFov)) publishedFov = 70.0f;
                snprintf(fovBuf, sizeof(fovBuf), "%.2f", publishedFov);
                json.Raw("fov", fovBuf);
                int viewportW = 1920, viewportH = 1080;
                if (g_gameHwnd && IsWindow(g_gameHwnd)) {
                    RECT viewportRect{};
                    if (GetClientRect(g_gameHwnd, &viewportRect)) {
                        viewportW = (std::max)(1, (int)(viewportRect.right - viewportRect.left));
                        viewportH = (std::max)(1, (int)(viewportRect.bottom - viewportRect.top));
                    }
                }
                json.Int("viewportWidth", viewportW);
                json.Int("viewportHeight", viewportH);
                json.Bool("holdingBlock", state.holdingBlock);
                json.Bool("lookingAtBlock", state.lookingAtBlock);
                json.Bool("lookingAtEntity", state.lookingAtEntity);
                json.Bool("lookingAtEntityLatched", state.lookingAtEntityLatched);
                json.Int("lookingAtEntityHurtTime", state.lookingAtEntityHurtTime);
                json.Raw("moduleStatus", ModuleStatusJsonLegacy());
                json.Bool("breakingBlock", state.breakingBlock);
                json.Raw("attackCooldown", std::to_string(state.attackCooldown));
                json.Raw("attackCooldownPerTick", std::to_string(state.attackCooldownPerTick));
                json.String("killAuraUnavailableReason", state.killAuraUnavailableReason);
                json.Bool("killAuraHasTarget", state.killAuraHasTarget);
                json.Bool("killAuraBlocking", state.killAuraBlocking);
                json.Bool("blockInActive", state.blockInActive);
                json.Bool("clutchActive", g_clutchModule.active());
                json.RawMembers(g_lastActionState.LastActionJson());
                json.UInt64("stateMs", state.stateMs);
                json.Raw("chestStealerState",
                         state.chestStealerStateJson.empty() ? "null" : state.chestStealerStateJson);
                json.Raw("refillState",
                         state.refillStateJson.empty() ? "null" : state.refillStateJson);

                PixelPartySnap ppSnap;
                { LockGuard lk(g_pixelPartyMutex); ppSnap = g_pixelPartySnap; }
                float ppYawDelta = 0.0f;
                if (ppSnap.targetFound) {
                    ppYawDelta = ppSnap.targetYaw - state.rotationYaw;
                    while (ppYawDelta > 180.0f) ppYawDelta -= 360.0f;
                    while (ppYawDelta < -180.0f) ppYawDelta += 360.0f;
                }
                json.Bool("pixelPartyTargetFound", ppSnap.targetFound);
                json.Raw("pixelPartyTargetYaw", std::to_string(ppSnap.targetYaw));
                json.Raw("pixelPartyTargetDist", std::to_string((float)ppSnap.dist));
                json.Raw("pixelPartyYawDelta", std::to_string(ppYawDelta));
                float sensOut = state.mouseSensitivity;
                if (!std::isfinite(sensOut) || sensOut < 0.0f || sensOut > 1.0f) sensOut = 0.5f;
                json.Raw("mouseSensitivity", std::to_string(sensOut));

                std::string entitiesJson = "[]";
                if (needEntityTelemetry) {
                    LockGuard lk(g_jsonMutex);
                    if (!g_pendingJson.empty()) {
                        entitiesJson = g_pendingJson;
                        g_pendingJson.clear();
                    }
                }
                json.Raw("entities", entitiesJson);
                {
                    LockGuard hudLock(g_hudEditorMutex);
                    LockGuard lk(g_configMutex);
                    if (g_hudEditor.layoutDirty) {
                        json.Raw("hudLayout", lc::SerializeHudLayout(g_hudLayout));
                        g_hudEditor.layoutDirty = false;
                        g_hudEditor.layoutEchoPending = true;
                        g_hudEditor.layoutEchoDeadlineMs = lc::HudSteadyNowMs() + 1500;
                    }
                }
                std::string jsonToSend = json.FinishLine();

                if (SendJsonLineLocked(clientSocket, jsonToSend) < 0) publishFailed = true;
                lc::RecordNativePerfSince(
                    lc::PERF_STATE_PUBLISH,
                    statePublishPerfStarted,
                    static_cast<unsigned long long>(jsonToSend.size()));
                lastStatePublishMs = nowMs;
            }
            if (publishFailed) break;

            static DWORD lastNickHiderRefreshMs = 0;
            const DWORD nickHiderNow = GetTickCount();
            if (nickHiderNow - lastNickHiderRefreshMs >= 2000) {
                lastNickHiderRefreshMs = nickHiderNow;
                lc::RefreshNickHiderJvmtiTargets();
                lc::FlushNickHiderJvmtiDiagnostics();
                ka_premotion::RefreshTargets(env);
            }
            // Read config from C# (non-blocking)
            {
                const lc::transport::ReceiveStatus recvStatus =
                    framer.Receive(clientSocket,
                        [](const std::string& line, void*) {
                            if (!line.empty()) ParseConfig(line);
                        }, nullptr, Log);
                if (recvStatus == lc::transport::kReceiveClosed ||
                    recvStatus == lc::transport::kReceiveError) {
                    break;
                }
            }

            // accountCommand / serverCommand answers travel on the same connection
            // through the existing state send path. Drained every iteration, not
            // only after a recv, so a reply that hit backpressure is retried instead
            // of waiting for the client to speak again.
            lc::transport::DrainCommandReplies(SendJsonLineLocked, clientSocket);
#ifdef __linux__
            if (TakeHostRightClickLegacy()) {
                (void)SendJsonLineLocked(clientSocket, "{\"type\":\"hostAction\",\"action\":\"rightClick\"}\n");
            }
#endif

            MaybeLogNativePerfDiagnostics();
            unsigned int sleepMs = lc::kStateReadIntervalMs;
            const DWORD sleepNow = GetTickCount();
            const bool transitionActiveForSleep = IsWorldTransitionActive();
            lc::ConsiderJobSleep(
                &sleepMs, sleepNow, lastStateReadMs, lc::kStateReadIntervalMs, true);
            lc::ConsiderJobSleep(
                &sleepMs, sleepNow, lastStatePublishMs, publishInterval, true);
            lc::ConsiderJobSleep(
                &sleepMs, sleepNow, lastBacktrackMs, lc::kBacktrackIntervalMs, backtrackEnabled);
            if (!transitionActiveForSleep) {
            lc::ConsiderJobSleep(
                &sleepMs, sleepNow, lastSpeedBridgeMs, lc::kSpeedBridgeIntervalMs, speedBridgeEnabled);
            lc::ConsiderJobSleep(
                &sleepMs, sleepNow, lastAutoRodMs, lc::kAutoRodIntervalMs, autoRodEnabled);
            lc::ConsiderJobSleep(
                &sleepMs, sleepNow, lastThrowPotMs, lc::kThrowPotIntervalMs, throwPotEnabled);
            lc::ConsiderJobSleep(
                &sleepMs, sleepNow, lastAutoHealMs, lc::kAutoHealIntervalMs, autoHealEnabled);
            lc::ConsiderJobSleep(
                &sleepMs, sleepNow, lastBlockInMs, lc::kBlockInIntervalMs,
                cfgSnapshot.blockInEnabled || g_blockInModule.active());
            lc::ConsiderJobSleep(
                &sleepMs, sleepNow, lastClutchMs, lc::kClutchIntervalMs, clutchEnabled);
            lc::ConsiderJobSleep(
                &sleepMs, sleepNow, lastAutoToolMs, lc::kAutoToolIntervalMs, autoToolEnabled);
            lc::ConsiderJobSleep(
                &sleepMs, sleepNow, lastHitDelayMs, lc::kHitDelayFixIntervalMs, cfgSnapshot.hitDelayFixEnabled);
            lc::ConsiderJobSleep(
                &sleepMs, sleepNow, lastReachMs, lc::kReachIntervalMs, reachEnabled);
            lc::ConsiderJobSleep(
                &sleepMs, sleepNow, lastVelocityMs, lc::kVelocityIntervalMs, velocityEnabled);
            lc::ConsiderJobSleep(
                &sleepMs, sleepNow, lastKillAuraMs, lc::kKillAuraWorkerIntervalMs, cfgSnapshot.killAura);
            lc::ConsiderJobSleep(
                &sleepMs, sleepNow, lastPixelPartyMs, lc::kPixelPartyIntervalMs, cfgSnapshot.pixelPartyAssist);
            lc::ConsiderJobSleep(
                &sleepMs, sleepNow, lastAntiDebuffMs, lc::kAntiDebuffIntervalMs, cfgSnapshot.antiDebuffEnabled || s_antiDebuffWasEnabled);
            lc::ConsiderJobSleep(
                &sleepMs, sleepNow, lastFastPlaceMs, lc::kFastPlaceIntervalMs, cfgSnapshot.fastPlace);
            g_sharedModules.considerSleep(&sleepMs, sleepNow, cfgSnapshot);
            lc::ConsiderJobSleep(
                &sleepMs, sleepNow, lastFreecamMs, lc::kFreecamIntervalMs,
                cfgSnapshot.freecam || freecam_jvmti::IsActive() || freecam_jvmti::IsDisarmed());
            lc::ConsiderJobSleep(
                &sleepMs, sleepNow, lastSprintMs, lc::kSprintIntervalMs, cfgSnapshot.sprint || g_sprintWTapModule.sprintManaging());
            lc::ConsiderJobSleep(
                &sleepMs, sleepNow, lastWTapMs, lc::kWTapIntervalMs, cfgSnapshot.wTap || g_sprintWTapModule.wtapBusy());
            lc::ConsiderJobSleep(
                &sleepMs, sleepNow, lastJumpResetMs, lc::kJumpResetIntervalMs,
                cfgSnapshot.jumpReset || g_jumpResetModule.holding());
            lc::ConsiderJobSleep(
                &sleepMs, sleepNow, lastNoHurtCamMs, lc::kNoHurtCamIntervalMs, cfgSnapshot.noHurtCam);
            }
            if (sleepMs > 0) Sleep(sleepMs);
        }
        {
            LockGuard jniLk(g_stateJniMutex);
            ResetLegacyRuntimeState(env, "client-disconnected");
            CancelWorldTransition(env);
        }
        {
            LockGuard cfgLk(g_configMutex);
            g_config.backtrackEnabled = false;
            g_sharedModules.disableOnDisconnect(g_config);
            g_config.freecam = false;
        }
        lc::transport::LoopbackServer::CloseOwned(&g_clientSocket);
        Log("Client disconnected");
        Log("Waiting for client...");
    }
    // Drain Premotion before taking g_stateJniMutex or clearing JNI state. If
    // the bounded drain times out, keep every bridge/JNI cache and the helper
    // intact and retry instead of tearing down under an in-flight callback.
    bool premotionShutdown = ka_premotion::Shutdown(env);
    while (!premotionShutdown) {
        static DWORD s_lastShutdownDeferLogMs = 0;
        const DWORD now = GetTickCount();
        if (now - s_lastShutdownDeferLogMs >= 1000) {
            s_lastShutdownDeferLogMs = now;
            Log("Shutdown deferred: waiting for Premotion callbacks to drain; keeping bridge loaded.");
        }
        Sleep(50);
        premotionShutdown = ka_premotion::Shutdown(env);
    }
    {
        LockGuard jniLk(g_stateJniMutex);
        ResetLegacyRuntimeState(env, "shutdown");
        ClearPendingLegacySlotClicks();
        CancelWorldTransition(env);
        g_blockInModule.clearState(g_bridgeContext);
        g_clutchModule.clearState();
        g_jumpResetModule.clearState(g_bridgeContext);
        {
            lc::game::Mc189GameView view = LegacyGameView(env, nullptr);
            g_blockInModule.resetMappings(view);
        }
        ResetAutoRodLegacyJniCaches(env);
        ResetAutoToolLegacyJniCaches(env);
        if (premotionShutdown) ResetKillAuraLegacyTargetCaches(env);
        ResetFightStatusState18();
        HelperBridge::Unload(env);
        // The helper's global class ref and cached jmethodIDs are released only
        // here: this is the same thread that calls into it, so no other thread can
        // hold the ids when they go. Re-arm the class hints with it, so a reload scans
        // the loaded classes again instead of trusting the dropped helper's names.
        g_backtrack.shutdown(env, g_bridgeContext);
        SessionHelperBridge::Unload(env);
        ClassHints::Reset();
        const bool antiDebuffSafeToUnload =
            premotionShutdown && anti_debuff_jvmti::Shutdown(env);
        const bool freecamSafeToUnload =
            antiDebuffSafeToUnload && freecam_jvmti::Shutdown(env);
        const bool renderFrameSafeToUnload =
            freecamSafeToUnload && lc::render_frame::Shutdown(env);
        g_antiDebuffModule.clearState(g_bridgeContext);
        if (renderFrameSafeToUnload) {
            lc::ShutdownNickHiderJvmti(env);
            ShutdownReach(env);
        } else if (!premotionShutdown) {
            Log("Premotion teardown incomplete; shared JVMTI host remains loaded for a safe detach retry.");
        } else if (!antiDebuffSafeToUnload) {
            Log("AntiDebuff teardown incomplete; shared JVMTI host remains loaded for a safe detach retry.");
        } else if (!freecamSafeToUnload) {
            Log("Freecam teardown incomplete; shared JVMTI host remains loaded for a safe detach retry.");
        } else {
            Log("RenderFrame teardown incomplete; shared JVMTI host remains loaded for a safe detach retry.");
        }
    }
    // One detach path owns this thread: the attachment from the top of this function
    // lives in the JniEnv TLS slot, so this call detaches once and clears the slot once.
    JniEnv::DetachThisThread(g_jvm);
    AccountCommandRouter::ClearReplies();
    lc::transport::LoopbackServer::CloseOwned(&g_serverSocket);
    WSACleanup();
}

// ===================== MAIN THREAD & DLLMAIN =====================
DWORD WINAPI MainThread(LPVOID lpParam) {
    Log("MainThread started | built " __DATE__ " " __TIME__);
#ifdef _WIN32
    HMODULE hJvm = GetModuleHandleA("jvm.dll");
    if (!hJvm) { Log("ERROR: jvm.dll not found"); return 0; }
    typedef jint(JNICALL* FnGetVMs)(JavaVM**, jsize, jsize*);
    FnGetVMs fn = (FnGetVMs)GetProcAddress(hJvm, "JNI_GetCreatedJavaVMs");
    if (!fn) { Log("ERROR: GetCreatedJavaVMs not found"); return 0; }
    jsize cnt; jint res = fn(&g_jvm, 1, &cnt);
    if (res != JNI_OK || cnt == 0) { Log("ERROR: No JVM"); return 0; }
    Log("JVM found");

    InstallSwapBuffersHook();
#else
    if (!g_jvm) g_jvm = FindLinuxJvm([](const char* msg) { Log(msg); });
    if (!g_jvm) { Log("ERROR: No JVM found on Linux."); return 0; }
    Log("JVM found");

    if (InstallLinuxFrameHooks([](const char* msg) { Log(msg); })) {
        g_minhookInitialized = true;
    }
    LinuxSetRightClickHandler(QueueHostRightClickLegacy);
    RenderBackend_SetLogFn([](const char* msg) { Log(msg); });
    RenderBackend_InitHooks();

    if (!g_origGlFogf) {
        HMODULE hGl = GetModuleHandleA("opengl32.dll");
        if (hGl) {
            void* pFogf = (void*)GetProcAddress(hGl, "glFogf");
            if (pFogf &&
                MH_CreateHook(pFogf, (void*)HookedGlFogf, (void**)&g_origGlFogf) == MH_OK &&
                MH_EnableHook(pFogf) == MH_OK) {
                g_minhookInitialized = true;
                Log("Inline-hooked libGL!glFogf for AntiDebuff blindness-fog suppression.");
            }
        }
    }
#endif
    StartBackgroundThreadsIfNeeded();

    // Start TCP server
    Log("Starting server...");
    ServerLoop();
    return 0;
}

extern "C" __declspec(dllexport) void Dummy() {}

BOOL APIENTRY DllMain(HMODULE hModule, DWORD reason, LPVOID lpReserved) {
    if (reason == DLL_PROCESS_ATTACH) {
        DisableThreadLibraryCalls(hModule);
        InitLogPath(hModule);
        std::ofstream f(g_logPath.c_str(), std::ios_base::trunc);
        f << "[Bridge] DLL_PROCESS_ATTACH" << std::endl; f.close();
        Log("Log path: " + g_logPath);
        g_legacyMainThreadHandle = CreateThread(nullptr, 0, MainThread, nullptr, 0, nullptr);
    } else if (reason == DLL_PROCESS_DETACH) {
        g_autoRodModule.clearState(g_bridgeContext);
        g_autoToolModule.clearState(g_bridgeContext);
        g_blockInModule.clearState(g_bridgeContext);
        g_clutchModule.clearState();
        g_throwPotModule.clearState(g_bridgeContext);
        g_autoHealModule.clearState(g_bridgeContext);
        g_velocityModule.clearState(g_bridgeContext);
        g_reachModule.clearState(g_bridgeContext);
        g_antiDebuffModule.clearState(g_bridgeContext);
        g_jumpResetModule.clearState(g_bridgeContext);
        ResetFightStatusState18();
        CleanupImGuiAndHooks();
        Log("DLL_PROCESS_DETACH");
    }
    return TRUE;
}

#ifdef __linux__
bool StartLinuxBridge(JavaVM* vm) {
    if (vm) g_jvm = vm;
    return DllMain(nullptr, DLL_PROCESS_ATTACH, nullptr) && g_legacyMainThreadHandle;
}

void RenderLinuxFrame(HWND window) {
    if (InterlockedCompareExchange(&g_running, 0, 0))
        HookedSwapBuffers(window);
}
#endif
