/**
 * bridge_261.cpp - aoko client Native Bridge for Lunar 26.1 (Fabric)
 * Build: 2026-02-20
 *
 * Architecture:
 *  - Hooks wglSwapBuffers -> renders ImGui overlay every frame.
 *  - Hooks glfwSetInputMode -> detects when Minecraft naturally re-grabs cursor.
 *  - Maintains TCP server (port 25590) for state/config sync with C# Loader.
 *
 * Screen detection: glfwGetInputMode polling plus JNI screen state.
 *  - If cursor mode is NORMAL and JNI reports a non-chat screen, Minecraft has a GUI open.
 *  - Module controls live in the external WPF window; this bridge does not render an internal ClickGUI.
 */
#include <winsock2.h>
#include <windows.h>
#ifdef _WIN32
#include <tlhelp32.h>
#endif
#include <jni.h>
#include <jvmti.h>
#include <string>
#include <vector>
#include <algorithm>
#include <cctype>
#include <atomic>
#include <unordered_map>
#include <unordered_set>
#include <deque>
#include <fstream>
#include <sstream>
#include <cmath>
#include <cstring>
#include <new>
#include <GL/gl.h>
#include "gl_loader.h"
#include "win_sync.h"
#include "MinHook.h"
#include "imgui.h"
#include "imgui_impl_win32.h"
#include "imgui_impl_opengl3.h"
#include "json_config_reader.h"
#include "bounded_newline_buffer.h"
#include "auto_rod_core.h"
#include "auto_mace_core.h"
#include "throwpot_core.h"
#include "auto_tool_core.h"
#include "auto_totem_core.h"
#include "auto_crystal_core.h"
#include "anchor_aura_core.h"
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
#include "auto_crystal_overlay.h"
#include "display_health.h"
#include "beta_modules_core.h"
#include "combat_target.h"
#include "module_status.h"
#include "block_esp_common.h"
#include "modules/base_finder_module.h"
#include "chest_esp_common.h"
#include "chunk_scan_common.h"
#include "bedplates_common.h"
#include "bedplates_icons.h"
#include "fight_status_core.h"
#include "fireball_warning_common.h"
#include "aim_assist_projection.h"
#include "screen_projection.h"
#include "telemetry_schedule.h"
#include "native_perf_diagnostics.h"
#include "bridge_log.h"
#include "mapping_probe_gate.h"
#include "jni_core/scoped_env.h"
#include "jni_core/local_frame.h"
#include "jni_core/helper_bridge.h"
#include "jni_core/account_command_router.h"
#include "jni_core/class_hints.h"
#include "jni_core/text.h"
#include "jni_core/lookup.h"
#include "aim_assist_filters.h"
#include "render_backend.h"
#include "kill_aura_core.h"
#include "kill_aura_gate_state.h"
#include "bridge_config.h"
#include "kill_aura_premotion.h"
#include "silent_aura_aim.h" // temporary for non-engine JNI geometry helpers
#include "game/bridge_context.h"
#include "game/mc_121.h"
#include "modules/anti_debuff.h"
#include "modules/auto_rod.h"
#include "modules/auto_tool.h"
#include "modules/block_in.h"
#include "modules/clutch.h"
#include "modules/fast_place.h"
#include "modules/hit_delay_fix.h"
#include "modules/module_host.h"
#include "modules/jump_reset.h"
#include "modules/backtrack.h"
#include "modules/reach.h"
#include "modules/speed_bridge.h"
#include "modules/sprint_wtap.h"
#include "modules/throw_pot.h"
#include "modules/trigger_conflict.h"
#include "modules/velocity.h"
#include "game/mc_121_config.h"
#include "game/mc_121_runtime.h"
#include "game/mc_121_combat.h"
#include "game/mc_121_container.h"
#include "modules/anchor_aura.h"
#include "modules/auto_crystal.h"
#include "modules/auto_mace.h"
#include "modules/auto_totem.h"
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

using lc::game::MainHandSwing121;
using lc::game::CombatCall121;
using lc::game::ResolveMainHandSwing121;
using lc::game::CanSwingAttack121;
using lc::game::SwingMainHand121;
using lc::game::EnsureAttackSwingPacket121;
using aoko::ui::OverlayTheme;
using aoko::ui::ResolveOverlayTheme;
using aoko::ui::BuildOverlayUiTheme;

// Custom extension in our vendored imgui_impl_opengl3.cpp
void ImGui_ImplOpenGL3_SetSkipGLDeletes(bool skip);

// Forward decls (some helpers are defined later in this translation unit)
static std::string CallTextToString(JNIEnv* env, jobject textObj);
static std::string GetStablePlayerName(JNIEnv* env, jobject playerObj);
static bool LooksLikeFakePlayerLine(const std::string& name);
static void RefreshSilentAuraMouseSensitivity(JNIEnv* env);

static bool g_trace261Enabled = false;

static void TraceValue261(const char* fn, const char* key, const std::string& value) {
    if (!g_trace261Enabled) return;
    Log(std::string("TRACE|") + (fn ? fn : "?") + "|" + (key ? key : "?") + "|" + value);
}

static void TraceBranch261(const char* fn, const char* branch, bool taken) {
    if (!g_trace261Enabled) return;
    Log(std::string("TRACE|") + (fn ? fn : "?") + "|" + (branch ? branch : "?") + "|" + (taken ? "1" : "0"));
}

static bool TraceDecision261(const char* fn, const char* branch, bool decision) {
    TraceBranch261(fn, branch, decision);
    return decision;
}

#define TRACE261_PATH(pathValue) TraceValue261(__FUNCTION__, "path", (pathValue))
#define TRACE261_VALUE(key, value) TraceValue261(__FUNCTION__, (key), (value))
#define TRACE261_BRANCH(branch, taken) TraceBranch261(__FUNCTION__, (branch), (taken))
#define TRACE261_IF(branch, expr) TraceDecision261(__FUNCTION__, (branch), (expr))

// ===================== CONFIG (mirrors C# Clicker state) =====================
using Config = lc::game::ModernConfig;
Config g_config;
Mutex g_configMutex;
static aoko::ui::VisualObserver g_visuals;
static lc::game::BridgeContext g_bridgeContext;

// Shared gameplay modules (Slice 3). Declared before ParseConfig because the
// socket action/config handlers enqueue and clear requests through them.
static lc::game::VelocityModule g_velocityModule(lc::game::VelocityMode::ModernPending);
static lc::game::AntiDebuffModule g_antiDebuffModule;
static lc::game::BacktrackModule g_backtrack;
static lc::game::ReachModule g_reachModule;
lc::game::AutoToolModule g_autoToolModule;
static lc::game::AutoRodModule g_autoRodModule;
static lc::game::ThrowPotModule g_throwPotModule;
static lc::game::AutoHealModule g_autoHealModule;
lc::game::BlockInModule g_blockInModule;
lc::game::ClutchModule g_clutchModule;

// Compatibility predicates for unmigrated modules that still arbitrate against
// the shared hotbar transactions.
bool IsAutoRodTransactionActive121() { return g_autoRodModule.busy(); }
bool IsThrowPotTransactionActive121() {
    // Match the old transaction predicate: a press that is merely queued is
    // not yet a transaction until the ThrowPot worker consumes it.
    return g_throwPotModule.busy() && !g_throwPotModule.requestPending();
}
bool IsAutoHealTransactionActive121() { return g_autoHealModule.busy(); }
// Block ESP parsed targets (populated in ParseConfig, read by scan thread).
static std::vector<lc::BlockEspTargetDef> g_blockEspTargets;
static Mutex g_blockEspTargetsMutex;
static volatile LONG g_blockEspTargetsVersion = 0;
static lc::HudLayout g_hudLayout = lc::HudLayout::DefaultLayout();
static lc::HudEditorState g_hudEditor;
static Mutex g_hudEditorMutex;
static std::vector<aoko::ui::HudEditorElement> g_directDragElements121;
static aoko::ui::MascotAnimator g_mascotAoko121(aoko::ui::kMascotAoko);
static aoko::ui::MascotAnimator g_mascotAlice121(aoko::ui::kMascotAlice);
static volatile LONG g_forceGlobalJniRemap_121 = 0;
// UpdateJniState runs under g_jniRemapMtx; a loading-screen transition is
// scheduled by FastPollThreadProc only after releasing that lock so Premotion's
// bounded callback drain can never hold g_jniRemapMtx.
static volatile LONG g_pendingLoadingTransition121 = 0;
// Bounded wait for client-thread actions before JNI globals are torn down or
// remapped. Never INFINITE: callers defer and retry when this times out.
static const DWORD kClientActionIdleWaitMs121 = 500;
static lc::transport::LastActionState g_lastActionState;
// Runs accountCommand / serverCommand on the inbound socket thread and queues the
// commandResult for that same thread to write back.
static void HandleAccountCommand(const std::string& packetType,
                                 const lc::SimpleJsonConfigReader& reader);

struct PendingSlotClick121 {
    int windowId = -1;
    int slot = -1;
    int button = 0;
    int mode = 1;
    int requestId = 0;
    int retries = 0;
};
static Mutex g_pendingSlotClickMutex121;
static std::deque<PendingSlotClick121> g_pendingSlotClicks121;
#ifdef __linux__
static std::atomic<int> g_pendingHostRightClicks121{0};
static bool QueueHostRightClick121() {
    int cur = g_pendingHostRightClicks121.load(std::memory_order_relaxed);
    while (cur < 4) {
        if (g_pendingHostRightClicks121.compare_exchange_weak(
                cur, cur + 1, std::memory_order_acq_rel, std::memory_order_relaxed)) {
            return true;
        }
    }
    return false;
}
static bool TakeHostRightClick121() {
    int cur = g_pendingHostRightClicks121.load(std::memory_order_relaxed);
    while (cur > 0) {
        if (g_pendingHostRightClicks121.compare_exchange_weak(
                cur, cur - 1, std::memory_order_acq_rel, std::memory_order_relaxed)) {
            return true;
        }
    }
    return false;
}
#endif

static void ClearPendingSlotClicks121() {
    LockGuard lk(g_pendingSlotClickMutex121);
    g_pendingSlotClicks121.clear();
#ifdef __linux__
    g_pendingHostRightClicks121.store(0, std::memory_order_release);
#endif
}

static void DrainPendingSlotClick121(JNIEnv* env) {
    if (!env || !g_mcInstance) return;
    if (IsWorldTransitionActive()) {
        ClearPendingSlotClicks121();
        return;
    }
    PendingSlotClick121 req;
    {
        LockGuard lk(g_pendingSlotClickMutex121);
        if (g_pendingSlotClicks121.empty()) return;
        req = g_pendingSlotClicks121.front();
        g_pendingSlotClicks121.pop_front();
    }
    jobject scr = GetCurrentScreenObject(env, g_mcInstance);
    const bool screenOpen = scr != nullptr;
    if (scr) env->DeleteLocalRef(scr);
    const int status = lc::game::SubmitSlotClick121(
        env, req.windowId, req.slot, req.button, req.mode, screenOpen);
    if (status == 3) {
        // Client-action queue busy or its bounded wait elapsed. The click has not
        // been committed; keep it pending instead of dropping it. The host loop
        // already counts a queued click as done, so a dropped retry here leaves
        // the item behind until its cooldown expires (the "needs several tries"
        // chest-stealer symptom on the Wayland bridge-click path).
        if (req.retries < 12) {
            LockGuard lk(g_pendingSlotClickMutex121);
            if (g_pendingSlotClicks121.size() < 16) {
                ++req.retries;
                g_pendingSlotClicks121.push_front(req);
                return;
            }
        }
        static DWORD s_lastRetryExhaustedLogMs = 0;
        const DWORD logNow = GetTickCount();
        if (logNow - s_lastRetryExhaustedLogMs >= 2000) {
            s_lastRetryExhaustedLogMs = logNow;
            Log("SlotClick: busy/timeout retries exhausted (window=" + std::to_string(req.windowId)
                + " slot=" + std::to_string(req.slot) + " request=" + std::to_string(req.requestId) + ").");
        }
        g_lastActionState.Set(req.requestId, "rejected");
        return;
    }
    if (status == 0) {
        static int s_rejectDiagLogs = 0;
        if (s_rejectDiagLogs < 8) {
            ++s_rejectDiagLogs;
            Log("SlotClick: rejected (window=" + std::to_string(req.windowId)
                + " slot=" + std::to_string(req.slot) + " request=" + std::to_string(req.requestId)
                + " screenOpen=" + (screenOpen ? "1" : "0") + ").");
        }
    }
    g_lastActionState.Set(req.requestId, status == 2 ? "ok" : (status == 1 ? "queued" : "rejected"));
}

// ===================== CONFIG PARSER =====================
static void ParseConfig(const std::string& line) {
    TRACE261_PATH("enter");
    lc::SimpleJsonConfigReader reader(line);

    const std::string packetType = reader.GetString("type");
    if (packetType == "accountCommand" || packetType == "serverCommand") {
        // Over-long command lines are answered by InboundCommandTracker; never let
        // one reach the helper, even if the transport still delivered it.
        if (line.size() > AccountCommandRouter::kCommandLineLimit) return;
        HandleAccountCommand(packetType, reader);
        return;
    }
    if (packetType == "notify") {
        g_bridgeContext.notify(
            lc::ParseNotifyLevel(reader.GetString("level")),
            reader.GetString("source"),
            reader.GetString("title"),
            reader.GetString("message"));
        return;
    }
    if (packetType == "moduleAction") {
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
            PendingSlotClick121 req;
            req.windowId = reader.GetInt("windowId", -1);
            req.slot = reader.GetInt("slot", -1);
            req.button = reader.GetInt("button", 0);
            req.mode = reader.GetInt("mode", 1);
            req.requestId = requestId;
            if (req.windowId >= 0 && req.slot >= 0 &&
                req.mode >= 0 && req.mode <= 2 && req.button >= 0 && req.button <= 8) {
                LockGuard lk(g_pendingSlotClickMutex121);
                if (g_pendingSlotClicks121.size() < 16) {
                    g_pendingSlotClicks121.push_back(req);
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
    bool isConfig = TRACE261_IF("isConfigPacket", packetType == "config");
    if (!isConfig) return;

    lc::transport::ApplyPerfDiagnosticsConfig(reader);

    {
    LockGuard lk(g_configMutex);
    int prevReloadNonce = g_config.reloadMappingsNonce;
    g_config.armed         = reader.GetBool("armed");
    g_config.clicking      = reader.GetBool("clicking");
    g_config.minCPS        = lc::ClampFloat(reader.GetFloat("minCPS", g_config.minCPS), 1.0f, 25.0f);
    g_config.maxCPS        = lc::ClampFloat(reader.GetFloat("maxCPS", g_config.maxCPS), 1.0f, 25.0f);
    if (g_config.maxCPS < g_config.minCPS) g_config.maxCPS = g_config.minCPS;
    g_config.jitter        = reader.GetBool("jitter");
    g_config.clickInChests = reader.GetBool("clickInChests");
    g_config.aimAssist     = reader.GetBool("aimAssist");
    g_config.triggerbot    = reader.GetBool("triggerbot");
    // Partial fast-state packets are opt-in so a newer bridge remains safe
    // with an older loader that deserializes each line as a complete GameState.
    g_config.supportsStatePatches = reader.GetBool("supportsStatePatches", false);

    const bool wasBacktracking = g_config.backtrackEnabled;
    lc::transport::ApplySharedConfig(g_config, reader);
    if (wasBacktracking != g_config.backtrackEnabled)
        Log(g_config.backtrackEnabled ? "Backtrack enabled" : "Backtrack disabled");
    g_bridgeContext.setNotificationConfig(
        g_config.notificationsEnabled, g_config.notificationsLevel);
    lc::transport::ApplyKillAuraConfig(g_config, reader);
    g_config.nametags      = reader.GetBool("nametags");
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
    g_config.chestEsp      = reader.GetBool("chestEsp");
    g_config.chestStealer  = reader.GetBool("chestStealerEnabled");
    bool legacyMenuCheck = reader.GetBool("chestStealerMenuCheck", true);
    g_config.chestStealerTitleCheck = reader.GetBool("chestStealerTitleCheck", legacyMenuCheck);
    g_config.chestStealerCustomItemsCheck = reader.GetBool("chestStealerCustomItemsCheck", legacyMenuCheck);
    g_config.chestStealerPhysicalCheck = reader.GetBool("chestStealerPhysicalCheck", legacyMenuCheck);
    g_config.chestStealerMenuCheck = g_config.chestStealerTitleCheck || g_config.chestStealerCustomItemsCheck || g_config.chestStealerPhysicalCheck;
    std::string showModuleListRaw = reader.GetString("showModuleList");
    g_config.showModuleList = showModuleListRaw.empty() ? true : (showModuleListRaw == "true");
    g_config.closestPlayer = reader.GetBool("closestPlayerInfo");
    g_config.fightStatus = reader.GetBool("fightStatus");
    g_config.keybindFightStatus = reader.GetInt("keybindFightStatus", 0);
    g_config.nametagHealth = reader.GetBool("nametagShowHealth");
    g_config.nametagArmor  = reader.GetBool("nametagShowArmor");
    g_config.nametagShowHeldItem = reader.GetBool("nametagShowHeldItem", true);
    g_config.nametagHideVanilla = reader.GetBool("nametagHideVanilla");
    g_config.nametagOpacity = lc::ClampInt(reader.GetInt("nametagOpacity", 100), 0, 100);
    g_config.nametagRange = lc::ClampInt(reader.GetInt("nametagRange", g_config.nametagRange), 1, 8);
    g_config.chestEspRange = lc::ClampInt(reader.GetInt("chestEspRange", g_config.chestEspRange), 1, 8);
    g_config.chestStealerDelayMs = lc::ClampInt(reader.GetInt("chestStealerDelayMs", g_config.chestStealerDelayMs), 50, 500);
    g_config.refill = reader.GetBool("refillEnabled");
    g_config.refillDelayMs = lc::ClampInt(reader.GetInt("refillDelayMs", g_config.refillDelayMs), 50, 500);
    g_config.blockEsp        = reader.GetBool("blockEspEnabled");
    g_config.blockEspBoxes   = reader.GetBool("blockEspBoxes", true);
    g_config.blockEspTracers = reader.GetBool("blockEspTracers");
    g_config.blockEspHud     = reader.GetBool("blockEspHud", true);
    g_config.blockEspMaxCount = lc::ClampInt(reader.GetInt("blockEspMaxCount", g_config.blockEspMaxCount), 1, 512);
    g_config.blockEspRange   = lc::ClampInt(reader.GetInt("blockEspRange", g_config.blockEspRange), 1, 8);
    {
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
    g_config.blockInEnabled = reader.GetBool("blockInEnabled");
    if (!g_config.blockInEnabled) g_blockInModule.cancelPending(g_bridgeContext);
    g_config.blockInDelayMs = lc::ClampInt(reader.GetInt("blockInDelayMs", g_config.blockInDelayMs), 0, 1000);
    g_config.keybindBlockIn = lc::ClampInt(reader.GetInt("keybindBlockIn", g_config.keybindBlockIn), 0, 255);
    g_config.rightClick    = reader.GetBool("right");
    g_config.rightMinCPS   = lc::ClampFloat(reader.GetFloat("rightMinCPS", g_config.rightMinCPS), 1.0f, 25.0f);
    g_config.rightMaxCPS   = lc::ClampFloat(reader.GetFloat("rightMaxCPS", g_config.rightMaxCPS), 1.0f, 25.0f);
    if (g_config.rightMaxCPS < g_config.rightMinCPS) g_config.rightMaxCPS = g_config.rightMinCPS;
    g_config.moduleListStyle = aoko::ui::ClampModuleListStyle(reader.GetInt("moduleListStyle", 0));
    g_config.moduleListEffects = reader.GetBool("moduleListEffects", false);
    std::string showLogoRaw = reader.GetString("showLogo");
    g_config.showLogo = showLogoRaw.empty() ? true : (showLogoRaw == "true");
    std::string guiThemeRaw = reader.GetString("guiTheme");
    g_config.guiTheme = guiThemeRaw.empty() ? "Default" : guiThemeRaw;
    g_config.rightBlockOnly= reader.GetBool("rightBlock");
    g_config.breakBlocks   = reader.GetBool("breakBlocks");
    g_config.speedBridge   = reader.GetBool("speedBridge");
    g_config.speedBridgeBlockOnly = reader.GetBool("speedBridgeBlockOnly");
    g_config.speedBridgeDelayMs = lc::ClampInt(reader.GetInt("speedBridgeDelayMs", g_config.speedBridgeDelayMs), 20, 250);
    g_config.speedBridgeHoldingShiftOnly = reader.GetBool("speedBridgeHoldingShiftOnly");
    g_config.speedBridgeLookingDownOnly = reader.GetBool("speedBridgeLookingDownOnly");
    g_config.gtbHelper     = reader.GetBool("gtbHelper");
    g_config.gtbHint       = reader.GetString("gtbHint");
    g_config.gtbCount      = reader.GetInt("gtbCount", 0);
    g_config.gtbPreview    = reader.GetString("gtbPreview");
    g_config.reachEnabled  = reader.GetBool("reachEnabled");
    g_config.reachMin      = lc::ClampFloat(reader.GetFloat("reachMin", g_config.reachMin), 3.0f, 6.0f);
    g_config.reachMax      = lc::ClampFloat(reader.GetFloat("reachMax", g_config.reachMax), 3.0f, 6.0f);
    if (g_config.reachMax < g_config.reachMin) g_config.reachMax = g_config.reachMin;
    g_config.reachChance   = reader.GetInt("reachChance", 100);
    g_config.reachChanceMode = lc::ClampInt(reader.GetInt("reachChanceMode", 0), 0, 1);
    g_config.reachOnlyWhileSprinting = reader.GetBool("reachOnlyWhileSprinting");
    g_config.reachDisableInWater = reader.GetBool("reachDisableInWater");
    g_config.reachVerticalCheck = reader.GetBool("reachVerticalCheck");
    g_config.velocityEnabled = reader.GetBool("velocityEnabled");
    g_config.velocityHorizontal = lc::ClampInt(reader.GetInt("velocityHorizontal", 100), 1, 100);
    g_config.velocityVertical = lc::ClampInt(reader.GetInt("velocityVertical", 100), 1, 100);
    g_config.velocityChance = lc::ClampInt(reader.GetInt("velocityChance", 100), 1, 100);
    g_config.autoMaceEnabled = reader.GetBool("autoMaceEnabled");
    g_config.autoMaceMinFallDistance = lc::ClampInt(reader.GetInt("autoMaceMinFallDistance", 15), 0, 500);
    g_config.autoMaceOnlyWithMace = reader.GetBool("autoMaceOnlyWithMace", true);
    g_config.autoMaceCooldownAware = reader.GetBool("autoMaceCooldownAware", true);
    g_config.autoMaceMinCooldownScale = lc::ClampInt(reader.GetInt("autoMaceMinCooldownScale", 90), 0, 100);
    g_config.autoMaceOncePerFall = reader.GetBool("autoMaceOncePerFall", true);
    g_config.autoTotemEnabled = reader.GetBool("autoTotemEnabled");
    g_config.autoTotemMode = lc::ClampInt(reader.GetInt("autoTotemMode", 0), 0, 1);
    g_config.autoTotemHealth = lc::ClampInt(reader.GetInt("autoTotemHealth", 10), 0, 36);
    g_config.autoTotemElytra = reader.GetBool("autoTotemElytra");
    g_config.autoTotemDelay = lc::ClampInt(reader.GetInt("autoTotemDelay", 0), 0, 20);
    g_config.autoTotemBehaviorMode = lc::ClampInt(reader.GetInt("autoTotemBehaviorMode", 0), 0, 1);
    // AutoTotem v2. The clamps are the same triples `Profile` applies in
    // `crates/aoko-protocol/src/profile.rs` and the UI declares in
    // `ui/src/data/settings.ts`: 0..20 margin, 0..1 offhand mode. A key the host
    // does not send keeps the legacy value, so an older host and this bridge
    // still agree.
    g_config.autoTotemPrediction = reader.GetBool("autoTotemPrediction", false);
    g_config.autoTotemPredictionMargin =
        lc::ClampInt(reader.GetInt("autoTotemPredictionMargin", 4), 0, 20);
    g_config.autoTotemOffhandMode = lc::ClampInt(reader.GetInt("autoTotemOffhandMode", 0), 0, 1);
    g_config.autoTotemRefill = reader.GetBool("autoTotemRefill", false);
    g_config.antiDebuffEnabled = reader.GetBool("antiDebuffEnabled");
    g_config.hitDelayFixEnabled = reader.GetBool("hitDelayFixEnabled");
    g_config.autoRodEnabled = reader.GetBool("autoRodEnabled");
    if (!g_config.autoRodEnabled) g_autoRodModule.cancelRequests();
    g_config.autoRodSlotMode = lc::ClampInt(reader.GetInt("autoRodSlotMode", g_config.autoRodSlotMode), 0, 9);
    g_config.autoRodVerifyForcedSlot = reader.GetBool("autoRodVerifyForcedSlot", true);
    g_config.autoRodExtensionTicks = lc::ClampInt(
        reader.GetInt("autoRodExtensionTicks", g_config.autoRodExtensionTicks),
        autorod::kMinExtensionTicks, autorod::kMaxExtensionTicks);
    g_config.autoRodHoldToExtend = reader.GetBool("autoRodHoldToExtend", false);
    g_config.keybindAutoRod = lc::ClampInt(reader.GetInt("keybindAutoRod", g_config.keybindAutoRod), 0, 255);
    g_config.throwpotEnabled = reader.GetBool("throwpotEnabled");
    if (!g_config.throwpotEnabled) g_throwPotModule.cancel();
    g_config.keybindThrowpot = lc::ClampInt(reader.GetInt("keybindThrowpot", g_config.keybindThrowpot), 0, 255);
    g_config.autoHealEnabled = reader.GetBool("autoHealEnabled");
    // Disabling AutoHeal is cleaned up by TickAutoHealModule121 so an in-flight
    // transaction restores its original slot through GameView first.
    g_config.autoHealHealth = lc::ClampInt(reader.GetInt("autoHealHealth", g_config.autoHealHealth), 1, 20);
    g_config.autoHealDelayMs = lc::ClampInt(reader.GetInt("autoHealDelayMs", g_config.autoHealDelayMs), 50, 2000);
    const bool crystalWasOn = g_config.autoCrystalEnabled;
    const bool anchorWasOn = g_config.anchorAuraEnabled;
    g_config.autoCrystalEnabled = reader.GetBool("autoCrystalEnabled");
    g_config.autoCrystalMinDamage = lc::ClampFloat(reader.GetFloat("autoCrystalMinDamage", 6.0f), 0.0f, 36.0f);
    g_config.autoCrystalMaxSelfDamage = lc::ClampFloat(reader.GetFloat("autoCrystalMaxSelfDamage", 6.0f), 0.0f, 36.0f);
    g_config.autoCrystalPlaceRange = lc::ClampFloat(reader.GetFloat("autoCrystalPlaceRange", 4.5f), 0.0f, 6.0f);
    g_config.autoCrystalBreakRange = lc::ClampFloat(reader.GetFloat("autoCrystalBreakRange", 4.5f), 0.0f, 6.0f);
    g_config.autoCrystalDelayTicks = lc::ClampInt(reader.GetInt("autoCrystalDelayTicks", 2), 0, 20);
    g_config.autoCrystalSequential = reader.GetBool("autoCrystalSequential", false);
    g_config.autoCrystalFacePlace = reader.GetBool("autoCrystalFacePlace", false);
    g_config.autoCrystalAntiSuicide = reader.GetBool("autoCrystalAntiSuicide", true);
    g_config.autoCrystalPlayersOnly = reader.GetBool("autoCrystalPlayersOnly", true);
    g_config.autoCrystalRotate = reader.GetBool("autoCrystalRotate", true);
    g_config.autoCrystalRotationMode = reader.GetString("autoCrystalRotationMode") == "visible";
    g_config.autoCrystalMaxRotationDegrees = lc::ClampFloat(
        reader.GetFloat("autoCrystalMaxRotationDegrees", 180.0f), 1.0f, 180.0f);
    g_config.autoCrystalObsidianBase = reader.GetBool("autoCrystalObsidianBase", true);
    g_config.anchorAuraEnabled = reader.GetBool("anchorAuraEnabled");
    static bool loggedExplosives = false;
    if (!loggedExplosives || crystalWasOn != g_config.autoCrystalEnabled || anchorWasOn != g_config.anchorAuraEnabled) {
        loggedExplosives = true;
        Log("Combat config: AutoCrystal=" + std::to_string(g_config.autoCrystalEnabled) +
            " AnchorAura=" + std::to_string(g_config.anchorAuraEnabled));
    }
    g_config.anchorAuraTargetRange = lc::ClampFloat(reader.GetFloat("anchorAuraTargetRange", 10.0f), 1.0f, 16.0f);
    g_config.anchorAuraMinDamage = lc::ClampFloat(reader.GetFloat("anchorAuraMinDamage", 6.0f), 0.0f, 36.0f);
    g_config.anchorAuraMaxSelfDamage = lc::ClampFloat(reader.GetFloat("anchorAuraMaxSelfDamage", 6.0f), 0.0f, 36.0f);
    g_config.anchorAuraPlaceRange = lc::ClampFloat(reader.GetFloat("anchorAuraPlaceRange", 4.5f), 0.0f, 6.0f);
    g_config.anchorAuraBreakRange = lc::ClampFloat(reader.GetFloat("anchorAuraBreakRange", 4.5f), 0.0f, 6.0f);
    g_config.anchorAuraDelayTicks = lc::ClampInt(reader.GetInt("anchorAuraDelayTicks", 2), 0, 20);
    g_config.anchorAuraRotate = reader.GetBool("anchorAuraRotate", true);
    g_config.anchorAuraRotationMode = reader.GetString("anchorAuraRotationMode") == "visible";
    g_config.anchorAuraMaxRotationDegrees = lc::ClampFloat(
        reader.GetFloat("anchorAuraMaxRotationDegrees", 180.0f), 1.0f, 180.0f);
    g_config.anchorAuraAntiSuicide = reader.GetBool("anchorAuraAntiSuicide", true);
    g_config.autoToolEnabled = reader.GetBool("autoToolEnabled");
    g_config.autoToolSwapWeapon = reader.GetBool("autoToolSwapWeapon", true);
    g_config.autoToolInstantSwap = reader.GetBool("autoToolInstantSwap", true);
    g_config.autoToolSwapToDelay = lc::ClampInt(reader.GetInt("autoToolSwapToDelay", 50), 0, 500);
    g_config.autoToolSwapBack = reader.GetBool("autoToolSwapBack", false);
    g_config.autoToolSwapBackDelay = lc::ClampInt(reader.GetInt("autoToolSwapBackDelay", 350), 0, 1000);
    g_config.autoToolRequireMouseDown = reader.GetBool("autoToolRequireMouseDown", true);
    g_config.autoToolOnlySneaking = reader.GetBool("autoToolOnlySneaking", false);
    g_config.autoToolBedwarsMode = reader.GetBool("autoToolBedwarsMode", true);
    g_config.keybindAutoTool = lc::ClampInt(reader.GetInt("keybindAutoTool", g_config.keybindAutoTool), 0, 255);
    g_config.pixelPartyAssist = reader.GetBool("pixelPartyAssist");
    g_config.pixelPartyScanRadius = lc::ClampInt(reader.GetInt("pixelPartyScanRadius", g_config.pixelPartyScanRadius), 8, 48);
    g_config.pixelPartyAutoLook = reader.GetBool("pixelPartyAutoLook");
    g_config.pixelPartyAutoWalk = reader.GetBool("pixelPartyAutoWalk");
    g_config.reloadMappingsNonce = reader.GetInt("reloadMappingsNonce", g_config.reloadMappingsNonce);
    bool reloadPulse = (g_config.reloadMappingsNonce != prevReloadNonce);
    TRACE261_BRANCH("reloadMappingsPulse", reloadPulse);
    if (reloadPulse) {
        InterlockedExchange(&g_forceGlobalJniRemap_121, 1);
        Log("ReloadMappings: received loader pulse; scheduling full JNI remap across modules.");
    }

    g_config.hudEditor = reader.GetBool("hudEditor");
    }

    // HUD editor state is protected separately so the long configuration parse
    // cannot block render/editor work. Keep the established HUD -> config lock
    // order for this short reconciliation and layout snapshot.
    {
    LockGuard hudLock(g_hudEditorMutex);
    LockGuard lk(g_configMutex);
    lc::transport::ReconcileHudLayoutConfig(
        line, g_config.hudEditor, g_hudEditor, g_hudLayout);
    }
}

static std::string ToLowerAscii(std::string value)
{
    for (char& ch : value) ch = (char)std::tolower((unsigned char)ch);
    return value;
}

// ===================== GLOBALS =====================
static volatile LONG g_running = 1;
static lc::game::SpeedBridgeModule g_speedBridgeModule;
lc::game::SprintWTapModule g_sprintWTapModule;
static lc::game::JumpResetModule g_jumpResetModule;
static lc::game::FastPlaceModule g_fastPlaceModule;
static lc::game::HitDelayFixModule g_hitDelayFixModule;
static lc::game::SharedModuleHost g_sharedModules;

lc::ExclusiveResourceArbiter g_exclusiveArbiter;

static bool IsBridgeRunning121() {
    return InterlockedCompareExchange(&g_running, 0, 0) != 0;
}
static bool g_imguiInitialized = false;
static bool g_realGuiOpen      = false;
static int  g_imguiWarmupFrames = 0;
static bool g_imguiPhase1Done = false;

static volatile SOCKET g_serverSocket = INVALID_SOCKET;
static volatile SOCKET g_clientSocket = INVALID_SOCKET;
// Track the OpenGL context used for ImGui rendering. Minecraft/Lunar can recreate GL contexts
// (resolution/fullscreen changes, GPU resets, etc.). If we keep using stale GL objects, the
// driver may crash inside SwapBuffers/flipFrame.
static HGLRC g_imguiGlrc = nullptr;
static bool  g_imguiGlBackendReady = false;

// If the host recreates the OpenGL context, we need to tear down and re-init ImGui's
// OpenGL backend. We MUST avoid calling glDelete* on stale object IDs when the old
// context isn't current (can delete unrelated objects and corrupt rendering).
static bool  g_imguiPendingBackendReset = false;
static HGLRC g_imguiPendingGlrc = nullptr;

HWND   g_hwnd     = nullptr;
static JavaVM* g_jvm     = nullptr;

// ImGui owns the only authoritative draw viewport. JNI scans run on a different
// thread, so publish a small synchronized snapshot instead of reading Win32 or
// ImGui state from those scans.
struct OverlayViewport121 {
    int width = 0;
    int height = 0;
    unsigned long generation = 0;
};
static OverlayViewport121 g_overlayViewport121 = {};
static Mutex g_overlayViewportMutex121;
static volatile LONG g_rendererProjectionAccepted121 = 0;
static volatile LONG g_rendererProjectionRejected121 = 0;

static void PublishOverlayViewport121(int width, int height) {
    if (width <= 1 || height <= 1) return;
    LockGuard lk(g_overlayViewportMutex121);
    if (g_overlayViewport121.width != width || g_overlayViewport121.height != height) {
        ++g_overlayViewport121.generation;
    }
    g_overlayViewport121.width = width;
    g_overlayViewport121.height = height;
}

static bool ReadOverlayViewport121(OverlayViewport121* out) {
    if (!out) return false;
    LockGuard lk(g_overlayViewportMutex121);
    *out = g_overlayViewport121;
    return out->width > 1 && out->height > 1;
}

typedef void* (*PFN_glfwGetCurrentContext)();
typedef void  (*PFN_glfwSetInputMode)(void* window, int mode, int value);
typedef int   (*PFN_glfwGetInputMode)(void* window, int mode);
typedef int   (*PFN_glfwGetKey)(void* window, int key);
static PFN_glfwGetCurrentContext glfwGetCurrentContext_fn = nullptr;
static PFN_glfwSetInputMode      glfwSetInputMode_fn     = nullptr;
static PFN_glfwGetInputMode      glfwGetInputMode_fn     = nullptr;
static PFN_glfwGetKey            glfwGetKey_fn           = nullptr;

#define GLFW_CURSOR            0x00033001
#define GLFW_CURSOR_NORMAL     0x00034001
#define GLFW_CURSOR_DISABLED   0x00034003
#define GLFW_RAW_MOUSE_MOTION  0x00033005
#define GLFW_PRESS             1

// Minecraft 26.3 replaced GLFW with SDL3 for windowing and input. There is no glfw.dll to
// query, and KeyMapping/InputConstants.Key values are SDL scancodes instead of GLFW key
// codes. When true, bound-key values read over JNI are translated to Windows virtual keys.
static bool g_sdlInputBackend = false;

// True when a module whose file name contains 'needleLower' (lowercase) is loaded.
#ifdef _WIN32
static bool ProcessHasModuleContaining(const char* needleLower) {
    HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPMODULE | TH32CS_SNAPMODULE32, GetCurrentProcessId());
    if (snap == INVALID_HANDLE_VALUE) return false;
    MODULEENTRY32 me;
    me.dwSize = sizeof(me);
    bool found = false;
    if (Module32First(snap, &me)) {
        do {
            std::string name = me.szModule;
            for (char& ch : name) ch = (char)std::tolower((unsigned char)ch);
            if (name.find(needleLower) != std::string::npos) { found = true; break; }
        } while (Module32Next(snap, &me));
    }
    CloseHandle(snap);
    return found;
}
#endif

// GLFW key code (what InputConstants.Key.getValue returns, even on the 26.3 SDL
// input backend) -> Windows virtual-key code. 0 when unmapped.
static int GlfwKeyToVirtualKey(int key) {
    if ((key >= 'A' && key <= 'Z') || (key >= '0' && key <= '9')) return key;
    if (key >= 290 && key <= 313) return VK_F1 + (key - 290);
    if (key >= 320 && key <= 329) return VK_NUMPAD0 + (key - 320);
    switch (key) {
        case 32:  return VK_SPACE;
        case 39:  return VK_OEM_7;
        case 44:  return VK_OEM_COMMA;
        case 45:  return VK_OEM_MINUS;
        case 46:  return VK_OEM_PERIOD;
        case 47:  return VK_OEM_2;
        case 59:  return VK_OEM_1;
        case 61:  return VK_OEM_PLUS;
        case 91:  return VK_OEM_4;
        case 92:  return VK_OEM_5;
        case 93:  return VK_OEM_6;
        case 96:  return VK_OEM_3;
        case 256: return VK_ESCAPE;
        case 257: return VK_RETURN;
        case 258: return VK_TAB;
        case 259: return VK_BACK;
        case 260: return VK_INSERT;
        case 261: return VK_DELETE;
        case 262: return VK_RIGHT;
        case 263: return VK_LEFT;
        case 264: return VK_DOWN;
        case 265: return VK_UP;
        case 266: return VK_PRIOR;
        case 267: return VK_NEXT;
        case 268: return VK_HOME;
        case 269: return VK_END;
        case 280: return VK_CAPITAL;
        case 281: return VK_SCROLL;
        case 282: return VK_NUMLOCK;
        case 283: return VK_SNAPSHOT;
        case 284: return VK_PAUSE;
        case 330: return VK_DECIMAL;
        case 331: return VK_DIVIDE;
        case 332: return VK_MULTIPLY;
        case 333: return VK_SUBTRACT;
        case 334: return VK_ADD;
        case 335: return VK_RETURN;
        case 336: return VK_OEM_PLUS;
        case 161: return VK_OEM_102;
        case 162: return VK_OEM_102;
        case 340: return VK_LSHIFT;
        case 341: return VK_LCONTROL;
        case 342: return VK_LMENU;
        case 343: return VK_LWIN;
        case 344: return VK_RSHIFT;
        case 345: return VK_RCONTROL;
        case 346: return VK_RMENU;
        case 347: return VK_RWIN;
        case 348: return VK_APPS;
        default:  return 0;
    }
}

// Physical key state for a KeyMapping's bound GLFW key code on the SDL
// (26.3+) backend. Returns 1 pressed, 0 released, -1 unmapped.
static int QuerySdlBoundKeyDown(int glfwKey) {
    int vk = GlfwKeyToVirtualKey(glfwKey);
    if (!vk) return -1;
    return (GetAsyncKeyState(vk) & 0x8000) != 0 ? 1 : 0;
}

// True when the OS cursor is visible. The game hides it with SetCursor(NULL) while the
// mouse is captured (GLFW disabled-cursor mode / SDL relative mouse mode), which leaves
// hCursor null; CURSOR_SHOWING alone is not a reliable signal for that.
static bool IsOsCursorVisible() {
    CURSORINFO ci = {};
    ci.cbSize = sizeof(ci);
    if (!GetCursorInfo(&ci)) return false;
    return (ci.flags & CURSOR_SHOWING) != 0 && ci.hCursor != nullptr;
}

// Cached game ClassLoader (global ref) used for safe class loads.
jobject g_gameClassLoader = nullptr;

// What the account command path is allowed to read off the inbound socket thread:
// the resolved Minecraft binary name, and a class loader reference that is created
// once at discovery and released only after that thread exited. A forced reload
// (reloadmappings) deletes g_mcInstance and g_gameClassLoader; the 5 s auto-retry
// replaces only g_mcInstance. Neither may be used from that thread, so the two
// snapshots below stand in for them.
static Mutex       g_helperHintsMtx;
static std::string g_mcClassName;
static jobject     g_helperCommandLoader = nullptr;

// The connect-path hints themselves live in ClassHints (jni_core/class_hints.h): it
// caches the last resolved set, so a discovery pass only calls into the helper when a
// resolved name changed. hintConnect() is static synchronized and can wait behind a
// session command's 4 s game-thread await, which must not happen under g_jniRemapMtx.

static void SetMcClassNameHint(const std::string& name) {
    LockGuard lk(g_helperHintsMtx);
    g_mcClassName = name;
}

// JNI globals: chat screen cursor + game state
jobject   g_mcInstance      = nullptr;
jmethodID g_setScreenMethod = nullptr;
static jclass    g_chatScreenClass = nullptr;
static jmethodID g_chatScreenCtor  = nullptr;
static int       g_chatCtorKind    = 0; // 0=()V, 1=(String)V, 2=(String,Z)V
static jfieldID  g_screenField     = nullptr; // Minecraft.currentScreen/screen (26.1 and earlier)
jfieldID  g_guiField        = nullptr;
static jclass    g_guiClass        = nullptr;
static jmethodID g_guiGetScreenMethod = nullptr; // Gui.screen()
jmethodID g_guiSetScreenMethod = nullptr;
static jmethodID g_guiOpenChatScreenMethod = nullptr; // Gui.openChatScreen(String)
static bool      g_chatJniReady    = false;
bool      g_stateJniReady   = false;
static std::string g_screenType;              // FQ name of Screen base class
static std::string g_screenAccessPath;        // "legacy-field", "gui.screen()", or empty

// Per-frame JNI state (read in SwapBuffers, consumed in TCP)
std::string g_jniScreenName;
static std::string g_jniActionBar;
bool        g_jniGuiOpen     = false;
bool        g_jniInWorld     = false;
// Overlay-only telemetry sampled on the JNI worker; never sent over TCP.
static std::atomic<int> g_overlayPingMs(-1);
static float       g_moduleListBaseWidth121 = 220.0f;
static float       g_moduleListBaseHeight121 = 240.0f;
static bool        g_jniLookingAtBlock = false;
static bool        g_jniLookingAtEntity = false;
static bool        g_jniLookingAtEntityLatched = false;
bool        g_jniBreakingBlock  = false;
static bool        g_jniHoldingBlock   = false;
static float       g_jniHealth         = 20.0f;
static float       g_jniAttackCooldown = 1.0f;
static float       g_jniAttackCooldownPerTick = 0.08f;
// Triggerbot v2 crit-window inputs, published with the rest of the state frame.
// The defaults are the "no crit window" answer, which is what a bridge that never
// resolves the two fields keeps reporting.
static float       g_jniFallDistance   = 0.0f;
static bool        g_jniOnGround       = true;
static bool        g_loggedCritFallDistanceResolve = false;
static bool        g_loggedCritFallDistanceMissing = false;
static bool        g_loggedCritOnGroundResolve = false;
static bool        g_loggedCritOnGroundMissing = false;
static std::string g_jniKillAuraUnavailableReason;
static std::string g_jniChestStealerStateJson;
static std::string g_jniRefillStateJson;
static unsigned long long g_jniStateMs = 0;
static unsigned long long g_lastEntitySeenMs = 0;
static bool        g_loggedCooldownProgressResolve = false;
static bool        g_loggedCooldownPerTickResolve = false;
static bool        g_loggedCooldownProgressMissing = false;
static bool        g_loggedCooldownPerTickMissing = false;
static bool        g_loggedCooldownPlayerFieldMissing = false;
static bool        g_loggedCooldownPlayerObjectMissing = false;
static bool        g_loggedHoldingBlockDiag_121 = false;
static unsigned long long g_lastCooldownProgressFallbackLogMs = 0;
static unsigned long long g_lastCooldownPerTickFallbackLogMs = 0;
static unsigned long long g_lastCooldownSampleLogMs = 0;
Mutex       g_jniStateMtx;
Mutex       g_jniRemapMtx;
// Incremented whenever the JNI cache is invalidated. Lazy optional mapping
// probes use this token to avoid repeating the same failing JNI lookups on
// every scan tick while still retrying after an explicit remap/world reload.
static volatile LONG g_mappingGeneration121 = 1;
static lc::MappingProbeGate g_entityMappingProbeGate121;
static lc::MappingProbeGate g_speedBridgeWorldMappingProbeGate121;
static lc::MappingProbeGate g_speedBridgeStateMappingProbeGate121;
static lc::MappingProbeGate g_blockEspMappingProbeGate121;
static lc::MappingProbeGate g_blockEspBaseMappingProbeGate121;
static lc::MappingProbeGate g_chestStateMappingProbeGate121;
static lc::MappingProbeGate g_chestBaseStateMappingProbeGate121;
static lc::MappingProbeGate g_chunkAccessMappingProbeGate121;
static lc::MappingProbeGate g_blockEntityClassProbeGate121;
static lc::MappingProbeGate g_chunkEntityMappingProbeGate121;
static lc::MappingProbeGate g_blockPosMappingProbeGate121;
static std::string g_lastLoggedScreen;
static jfieldID    g_inGameHudField_121 = nullptr; // MinecraftClient.gui/inGameHud
static jfieldID    g_hudRootField_121 = nullptr;   // 26.3: Gui.hud (Hud owns the overlay text)
static jfieldID    g_overlayMessageField_121 = nullptr; // action-bar Component field
static std::vector<jfieldID> g_hudTextFields_121;  // HUD Text/Component fields
static DWORD       g_lastHudTextProbeMs = 0;
static bool        g_hudTextNested_121 = false;
static bool        g_loggedHudTextDiag_121 = false;

// ===================== REACH MODULE JNI GLOBALS =====================
static bool g_reachJniInit = false;

static jfieldID g_hurtTimeField_121 = nullptr;
static jmethodID g_vec3dCtor_121 = nullptr;

// ===================== SPEEDBRIDGE MODULE JNI GLOBALS =====================
static jmethodID g_speedBridgeBlockPosCtor_121 = nullptr;
static jmethodID g_speedBridgeWorldGetBlockState_121 = nullptr;
static jmethodID g_speedBridgeBlockStateIsAir_121 = nullptr;
static bool g_loggedSpeedBridgeResolveFail_121 = false;

// ===================== NEW MODULES JNI GLOBALS (1.21) =====================
typedef aoko::ui::EspTntRenderData ModernTntRecord;
static std::vector<ModernTntRecord> g_modernTntRecords;
static Mutex g_modernTntMutex;
static jclass g_tntClass_121 = nullptr;
static jfieldID g_tntFuseField_121 = nullptr;
static jmethodID g_tntGetFuse_121 = nullptr;

// ===================== CHEST STEALER JNI GLOBALS =====================
static jfieldID  g_chestStealerScreenHandlerField_121 = nullptr;
static jfieldID  g_chestStealerScreenXField_121 = nullptr;
static jfieldID  g_chestStealerScreenYField_121 = nullptr;
static jfieldID  g_chestStealerScreenWidthField_121 = nullptr;
static jfieldID  g_chestStealerScreenHeightField_121 = nullptr;
static jfieldID  g_chestStealerHandlerSyncIdField_121 = nullptr;
static jfieldID  g_chestStealerHandlerSlotsField_121 = nullptr;
static jfieldID  g_chestStealerSlotIdField_121 = nullptr;
static jfieldID  g_chestStealerSlotXField_121 = nullptr;
static jfieldID  g_chestStealerSlotYField_121 = nullptr;
static jmethodID g_chestStealerSlotHasStackMethod_121 = nullptr;
static jmethodID g_chestStealerSlotGetStackMethod_121 = nullptr;
static jmethodID g_itemStackHasCustomName_121 = nullptr;
static jmethodID g_itemStackGetCustomName_121 = nullptr;
static DWORD     g_lastChestStealerMappingLogMs_121 = 0;
static DWORD     g_lastChestStealerSkipLogMs_121 = 0;

static unsigned long long CurrentMappingGeneration121() {
    return static_cast<unsigned long long>(
        InterlockedCompareExchange(&g_mappingGeneration121, 0, 0));
}


// Auto Rod / hotbar mappings still shared by the UpdateJniState main-hand
// fallback. The shared AutoRod/ThrowPot/AutoHeal modules and BlockIn resolve
// the same fields through Mc121GameView.
static jmethodID g_autoRodGetInventory121 = nullptr;
static jmethodID g_autoRodInventoryGetItem121 = nullptr;
static jfieldID  g_autoRodSelectedSlotField121 = nullptr;
static jfieldID  g_autoRodPlayerTickCountField121 = nullptr;

// Cached JNI lookups for UpdateAutoTotem hot path (resolved once in EnsureAutoTotemJni)
jmethodID g_getConnectionMethod_121 = nullptr;
jfieldID  g_gameModeFieldCached_121 = nullptr;
// Shared rotation/attack JNI used by KillAura (legacy SilentAura names kept).
static jmethodID g_silentAuraAttackMethod_121 = nullptr; // MultiPlayerGameMode.attack(Player, Entity)
static MainHandSwing121 g_silentAuraSwing121;
static jmethodID g_killAuraSyncHeldItemMethod_121 = nullptr; // GameMode.ensureHasSentCarriedItem/syncSelectedSlot
static jmethodID g_killAuraUseItemMethod_121 = nullptr;
static jmethodID g_killAuraReleaseItemMethod_121 = nullptr;
static jmethodID g_killAuraIsUsingItemMethod_121 = nullptr;
static jfieldID  g_killAuraGameModeDestroyingField_121 = nullptr;
static jmethodID g_silentAuraSetYawMethod_121 = nullptr; // Entity.setYRot(float)
static jmethodID g_silentAuraSetPitchMethod_121 = nullptr; // Entity.setXRot(float)
static jmethodID g_silentAuraSetBodyYawMethod_121 = nullptr; // LivingEntity.setYBodyRot(float)
static jobject   g_silentAuraMainHand_121 = nullptr;     // InteractionHand.MAIN_HAND
static bool      g_silentAuraMethodsResolved_121 = false;
static bool      g_silentAuraRuntimeBlocked_121 = false;
static bool      g_loggedSilentAuraResolveFail_121 = false;
static DWORD     g_silentAuraNextResolveMs_121 = 0;
static std::atomic<float> g_silentAuraMouseSens_121(0.5f);   // Options.sensitivity cache (fallback 0.5)
static jfieldID  g_silentAuraSensField_121 = nullptr;
static bool      g_silentAuraSensResolved_121 = false;
static char      g_sensitivityType_121 = 'L';
static jmethodID g_sensitivityGet_121 = nullptr;

static jobject   g_lastAutoTotemWorld_121 = nullptr;   // Tracks world obj to detect transitions





#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif

struct Matrix4x4 {
    float m[16];
};

static jclass    g_renderSystemClass_121 = nullptr;
static jmethodID g_getProjectionMatrix_121 = nullptr;
static jmethodID g_getModelViewMatrix_121  = nullptr;
static jfieldID  g_projectionMatrixField_121 = nullptr;
static jfieldID  g_modelViewMatrixField_121 = nullptr;
static jmethodID g_gameRendererBasicProjectionMatrix_121 = nullptr;
static jmethodID g_gameRendererProjectPointToScreen_121 = nullptr;

static jclass    g_matrix4fClass_121 = nullptr;
static jfieldID  g_matrixM00=nullptr, g_matrixM01=nullptr, g_matrixM02=nullptr, g_matrixM03=nullptr;
static jfieldID  g_matrixM10=nullptr, g_matrixM11=nullptr, g_matrixM12=nullptr, g_matrixM13=nullptr;
static jfieldID  g_matrixM20=nullptr, g_matrixM21=nullptr, g_matrixM22=nullptr, g_matrixM23=nullptr;
static jfieldID  g_matrixM30=nullptr, g_matrixM31=nullptr, g_matrixM32=nullptr, g_matrixM33=nullptr;
static jmethodID g_matrixGetFloatArray_121 = nullptr; // Matrix4f.get(float[]) -> float[]
static jmethodID g_matrix4fCtor_121 = nullptr;

// JNI globals: camera extraction
static jfieldID  g_gameRendererField_121 = nullptr; // Lnet/minecraft/class_757;
static jfieldID  g_gameRendererCameraField_121 = nullptr; // Lnet/minecraft/class_4184;

static jclass    g_cameraClass_121 = nullptr;
static jfieldID  g_cameraPosF_121= nullptr;
static jfieldID  g_cameraYawF_121 = nullptr;
static jfieldID  g_cameraPitchF_121 = nullptr;
static jmethodID g_cameraGetYawMethod_121 = nullptr;
static jmethodID g_cameraGetPitchMethod_121 = nullptr;
static jmethodID g_cameraViewRotationProjection_121 = nullptr;

static jclass    g_vec3dClass_121  = nullptr;
static jfieldID  g_vec3dX_121=nullptr, g_vec3dY_121=nullptr, g_vec3dZ_121=nullptr;

// Cached Lunar Client saved-matrix field IDs (set once by bg thread, valid for lifetime)
static jfieldID  g_lunarProjField_121 = nullptr;
static jfieldID  g_lunarViewField_121 = nullptr;
static bool      g_lunarMatrixLookupDone_121 = false;

// Shared camera state: written by background thread, read by render thread (no JNI on render thread)
struct BgCamState {
    double camX = 0, camY = 0, camZ = 0;
    float  yaw = 0, pitch = 0;
    float  fov = 70.0f;
    bool   camFound = false;
    Matrix4x4 proj = {}, view = {};
    bool   matsOk = false;
};
static BgCamState  g_bgCamState = {};
static Mutex       g_bgCamMutex;

static jfieldID  g_optionsField_121 = nullptr; // MinecraftClient.options
static jfieldID  g_fovField_121     = nullptr; // GameOptions.fov (SimpleOption)
static jmethodID g_simpleOptionGet_121 = nullptr; // SimpleOption.getValue/get

// EnsureReflectInvokeCaches was removed; camera fields are fetched directly.

static bool ReadMatrix4f(JNIEnv* env, jobject matObj, Matrix4x4& out) {
    if (!matObj) return false;

    // Only use safe direct field reads — no CallObjectMethod on the render thread.
    const bool haveFields =
        g_matrixM00 && g_matrixM01 && g_matrixM02 && g_matrixM03 &&
        g_matrixM10 && g_matrixM11 && g_matrixM12 && g_matrixM13 &&
        g_matrixM20 && g_matrixM21 && g_matrixM22 && g_matrixM23 &&
        g_matrixM30 && g_matrixM31 && g_matrixM32 && g_matrixM33;

    if (!haveFields) return false;

    out.m[0]  = env->GetFloatField(matObj, g_matrixM00);
    out.m[1]  = env->GetFloatField(matObj, g_matrixM01);
    out.m[2]  = env->GetFloatField(matObj, g_matrixM02);
    out.m[3]  = env->GetFloatField(matObj, g_matrixM03);
    out.m[4]  = env->GetFloatField(matObj, g_matrixM10);
    out.m[5]  = env->GetFloatField(matObj, g_matrixM11);
    out.m[6]  = env->GetFloatField(matObj, g_matrixM12);
    out.m[7]  = env->GetFloatField(matObj, g_matrixM13);
    out.m[8]  = env->GetFloatField(matObj, g_matrixM20);
    out.m[9]  = env->GetFloatField(matObj, g_matrixM21);
    out.m[10] = env->GetFloatField(matObj, g_matrixM22);
    out.m[11] = env->GetFloatField(matObj, g_matrixM23);
    out.m[12] = env->GetFloatField(matObj, g_matrixM30);
    out.m[13] = env->GetFloatField(matObj, g_matrixM31);
    out.m[14] = env->GetFloatField(matObj, g_matrixM32);
    out.m[15] = env->GetFloatField(matObj, g_matrixM33);
    if (env->ExceptionCheck()) { env->ExceptionClear(); return false; }
    return true;
}

static double CallDoubleNoArgs(JNIEnv* env, jobject obj, jmethodID method) {
    if (!obj || !method) return 0.0;
    double res = env->CallDoubleMethod(obj, method);
    if (env->ExceptionCheck()) { env->ExceptionClear(); return 0.0; }
    return res;
}

static float CallFloatNoArgs(JNIEnv* env, jobject obj, jmethodID method) {
    if (!obj || !method) return 0.0f;
    float res = env->CallFloatMethod(obj, method);
    if (env->ExceptionCheck()) { env->ExceptionClear(); return 0.0f; }
    return res;
}


struct LegoVec3 { double x, y, z; };

static bool WorldToScreen(LegoVec3 pos, LegoVec3 camPos, const Matrix4x4& view, const Matrix4x4& proj, int winW, int winH, float* sx, float* sy) {
    return lc::ProjectPointToViewport<float>(pos.x - camPos.x, pos.y - camPos.y, pos.z - camPos.z,
                                             view, proj, winW, winH, 0.1f, sx, sy);
}

// WorldToScreen using camera angles (yaw/pitch from JNI) -- no OpenGL state needed.
// yawDeg:   Minecraft entity yaw (0=south, 90=west, 180=north, 270=east)
// pitchDeg: Minecraft entity pitch (+ve = looking down, -ve = looking up)
// fovDeg:   Vertical field-of-view in degrees (default MC is 70).
static bool WorldToScreen_Angles(LegoVec3 worldPos, LegoVec3 camPos,
                                  float yawDeg, float pitchDeg, float fovDeg,
                                  int winW, int winH, float* sx, float* sy) {
    return lc::ProjectCameraAnglesToViewport(
        worldPos.x - camPos.x, worldPos.y - camPos.y, worldPos.z - camPos.z,
        yawDeg, pitchDeg, fovDeg, winW, winH, 0.1f, sx, sy);
}

static bool ProjectWorldPointToScreen121(JNIEnv* env, jobject gameRenderer,
                                         LegoVec3 worldPos, float* sx, float* sy) {
    if (!env || !gameRenderer || !sx || !sy || !g_gameRendererProjectPointToScreen_121
        || !g_vec3dClass_121 || !g_vec3dCtor_121 || !g_vec3dX_121 || !g_vec3dY_121
        || (g_lunarProjField_121 && g_lunarViewField_121)) {
        return false;
    }

    jobject point = env->NewObject(g_vec3dClass_121, g_vec3dCtor_121,
                                   (jdouble)worldPos.x, (jdouble)worldPos.y, (jdouble)worldPos.z);
    if (env->ExceptionCheck() || !point) {
        env->ExceptionClear();
        return false;
    }
    jobject screen = env->CallObjectMethod(gameRenderer, g_gameRendererProjectPointToScreen_121, point);
    if (env->ExceptionCheck() || !screen) {
        env->ExceptionClear();
        env->DeleteLocalRef(point);
        return false;
    }

    double x = env->GetDoubleField(screen, g_vec3dX_121);
    double y = env->GetDoubleField(screen, g_vec3dY_121);
    double z = g_vec3dZ_121 ? env->GetDoubleField(screen, g_vec3dZ_121) : NAN;
    bool readable = !env->ExceptionCheck();
    if (env->ExceptionCheck()) env->ExceptionClear();
    env->DeleteLocalRef(screen);
    env->DeleteLocalRef(point);
    if (!readable) {
        InterlockedIncrement(&g_rendererProjectionRejected121);
        return false;
    }

    OverlayViewport121 viewport;
    lc::ScreenProjection projected;
    const bool ok = ReadOverlayViewport121(&viewport) &&
        lc::ConvertNdcProjectionToViewport(x, y, z, viewport.width, viewport.height, &projected);
    if (ok) {
        *sx = projected.x;
        *sy = projected.y;
        InterlockedIncrement(&g_rendererProjectionAccepted121);
    } else {
        InterlockedIncrement(&g_rendererProjectionRejected121);
    }

    static DWORD s_projectionDiagMs = 0;
    DWORD now = GetTickCount();
    if (now - s_projectionDiagMs >= 5000) {
        s_projectionDiagMs = now;
        Log("Fabric renderer projection: rawNdc=(" + std::to_string(x) + "," + std::to_string(y) + "," + std::to_string(z)
            + ") viewport=" + std::to_string(viewport.width) + "x" + std::to_string(viewport.height)
            + " result=" + (ok ? "pixel=(" + std::to_string(projected.x) + "," + std::to_string(projected.y) + ")" : "rejected")
            + " accepted=" + std::to_string((long long)InterlockedCompareExchange(&g_rendererProjectionAccepted121, 0, 0))
            + " rejected=" + std::to_string((long long)InterlockedCompareExchange(&g_rendererProjectionRejected121, 0, 0)));
    }
    return ok;
}

// ===================== RENDER MODULE STATE (1.21 incremental) =====================
struct PlayerData121 {
    int targetMode = 0;
    std::string name;
    std::string jsonEscapedName;
    std::string stableName;
    double dist;
    double ex, ey, ez;
    double prevX, prevY, prevZ;
    bool hasPrevPos;
    DWORD sampleMs;
    int32_t worldTick = 0;
    bool hasWorldTick = false;
    double hp;
    double absorption;
    double displayHp;
    int armor;
    int hurtTime;
    bool healthAvailable;
    bool displayHealthValid;
    bool rawSpoofed = false;
    bool armorAvailable;
    bool hurtTimeAvailable;
    std::string heldItem;
    float screenX;
    float screenY;
    bool hasScreenPoint;
    float managedScreenX;
    float managedScreenY;
    bool hasManagedScreenPoint;
    int aimChecks;
    bool hasAimPoint;
    float aimX, aimY;
    float nametagScreenX;
    float nametagScreenY;
    bool hasNametagScreenPoint;
};
static std::vector<PlayerData121> g_playerList;
static lc::SnapshotSlot<std::vector<PlayerData121>> g_playerSnapSlot121;
static std::atomic<uint64_t> g_renderWorldEpoch121{1};
static Mutex g_playerListMutex;
static DWORD g_lastPlayerListUpdateMs = 0;

struct FightStatusLocalSample121 {
    fightstatus::CombatantTelemetry telemetry;
    int hurtTime = 0;
    bool hurtTimeAvailable = false;
};

struct FightStatusTargetObservation121 {
    float resource = 0.0f;
    int hurtTime = 0;
    bool hasResource = false;
    bool hurtTimeAvailable = false;
    DWORD lastSeenMs = 0;
    DWORD lastDamagedMs = 0;
};

struct FightStatusDrawSnapshot121 {
    bool valid = false;
    std::uint64_t stableId = 0;
    std::string targetName;
    double x = 0.0, y = 0.0, z = 0.0;
    double prevX = 0.0, prevY = 0.0, prevZ = 0.0;
    bool hasPrevPos = false;
    DWORD sampleMs = 0;
    int32_t worldTick = 0;
    bool hasWorldTick = false;
    float distance = 0.0f;
    fightstatus::FightStatusResult result;
    float normalizedAdvantage = 0.0f;
};

static fightstatus::FightStatusTracker g_fightStatusTracker121;
static std::unordered_map<std::uint64_t, FightStatusTargetObservation121> g_fightStatusObservations121;
static FightStatusDrawSnapshot121 g_fightStatusDrawSnapshot121;
static Mutex g_fightStatusMutex121;

static void ResetFightStatusStateLocked121() {
    g_fightStatusTracker121.Reset();
    g_fightStatusObservations121.clear();
    g_fightStatusDrawSnapshot121 = FightStatusDrawSnapshot121();
}

static void ResetFightStatusState121() {
    LockGuard lk(g_fightStatusMutex121);
    ResetFightStatusStateLocked121();
}

static void UpdateFightStatusState121(DWORD now, const FightStatusLocalSample121& self,
                                      const std::vector<PlayerData121>& players) {
    LockGuard lk(g_fightStatusMutex121);
    if (IsWorldTransitionActive()) {
        ResetFightStatusStateLocked121();
        return;
    }

    auto resolveFightHealth = [](const PlayerData121& player) -> aoko::display_health::Result {
        return aoko::display_health::ChooseDisplayHealth(
            player.displayHealthValid ? aoko::display_health::Result(true, (float)player.displayHp)
                                      : aoko::display_health::Result(),
            aoko::display_health::Result(),
            player.healthAvailable,
            (float)player.hp,
            !player.rawSpoofed);
    };

    std::vector<const PlayerData121*> eligible;
    eligible.reserve(players.size());
    for (const auto& player : players) {
        if (player.stableName.empty() || LooksLikeFakePlayerLine(player.stableName)) continue;
        const aoko::display_health::Result chosenHealth = resolveFightHealth(player);
        if (!chosenHealth.valid || !std::isfinite(chosenHealth.hp) || chosenHealth.hp <= 0.0f) continue;
        if (!std::isfinite(player.dist) || player.dist < 0.0 || player.dist > 16.0) continue;
        eligible.push_back(&player);
    }
    if (eligible.empty() || !self.telemetry.healthAvailable || self.telemetry.health <= 0.0f) {
        ResetFightStatusStateLocked121();
        return;
    }

    if (g_fightStatusDrawSnapshot121.valid) {
        bool previousStillEligible = false;
        for (const PlayerData121* player : eligible) {
            if (lc::StableFightStatusId(player->stableName) == g_fightStatusDrawSnapshot121.stableId) {
                previousStillEligible = true;
                break;
            }
        }
        if (!previousStillEligible) ResetFightStatusStateLocked121();
    }

    for (auto it = g_fightStatusObservations121.begin(); it != g_fightStatusObservations121.end();) {
        if (now - it->second.lastSeenMs > 10000) it = g_fightStatusObservations121.erase(it);
        else ++it;
    }

    const PlayerData121* selected = eligible.front();
    DWORD selectedDamageMs = 0;
    for (const PlayerData121* player : eligible) {
        const std::uint64_t id = lc::StableFightStatusId(player->stableName);
        FightStatusTargetObservation121& observation = g_fightStatusObservations121[id];
        const aoko::display_health::Result chosenHealth = resolveFightHealth(*player);
        const float resource = chosenHealth.hp + (float)(std::max)(0.0, player->absorption);
        const bool resourceDecreased = observation.hasResource && observation.resource - resource > 0.05f;
        const bool hurtEdge = player->hurtTimeAvailable && player->hurtTime > 0 &&
            (!observation.hurtTimeAvailable || observation.hurtTime <= 0 ||
             player->hurtTime > observation.hurtTime);
        const bool plausibleFallback = !player->hurtTimeAvailable && player->dist <= 6.0;
        if (resourceDecreased && (hurtEdge || plausibleFallback)) observation.lastDamagedMs = now;
        observation.resource = resource;
        observation.hurtTime = player->hurtTime;
        observation.hasResource = true;
        observation.hurtTimeAvailable = player->hurtTimeAvailable;
        observation.lastSeenMs = now;

        if (observation.lastDamagedMs != 0 && now - observation.lastDamagedMs <= 5000 &&
            (selectedDamageMs == 0 || observation.lastDamagedMs > selectedDamageMs ||
             (observation.lastDamagedMs == selectedDamageMs && player->dist < selected->dist))) {
            selected = player;
            selectedDamageMs = observation.lastDamagedMs;
        }
    }

    const std::uint64_t selectedId = lc::StableFightStatusId(selected->stableName);
    fightstatus::ArmorProfile targetArmor;
    if (selected->armorAvailable)
        targetArmor = fightstatus::ArmorProfile::Modern((float)selected->armor, 0.0f);
    const aoko::display_health::Result selectedHealth = resolveFightHealth(*selected);
    fightstatus::CombatantTelemetry target(
        selectedHealth.hp, (float)selected->absorption, targetArmor,
        (std::max)(20.0f, selectedHealth.hp));
    fightstatus::FightStatusResult result = g_fightStatusTracker121.Observe(
        (std::uint64_t)now, self.telemetry, target, selectedId, (float)selected->dist);

    static DWORD s_fightStatusDiagMs = 0;
    if (result.telemetryValid && now - s_fightStatusDiagMs >= 2000) {
        s_fightStatusDiagMs = now;
        char fsBuf[320];
        snprintf(fsBuf, sizeof(fsBuf),
            "FightStatus: self(hp=%.1f abs=%.1f arm=%.0f surv=%.1f) "
            "target(%s rawHp=%.1f dispHp=%.1f dispValid=%d abs=%.1f arm=%.0f surv=%.1f) "
            "state=%d winner=%d pred=%.3f ready=%d adv=%.3f",
            self.telemetry.health, self.telemetry.absorption, self.telemetry.armor.armorPoints,
            result.selfSurvivability,
            selected->stableName.c_str(), selected->hp, selected->displayHp,
            selected->displayHealthValid ? 1 : 0, selected->absorption,
            targetArmor.armorPoints, result.targetSurvivability,
            (int)result.state, (int)result.winner, result.predictionScore,
            result.ready ? 1 : 0,
            fightstatus::NormalizedLead(result.selfSurvivability, result.targetSurvivability));
        Log(fsBuf);
    }

    FightStatusDrawSnapshot121 snapshot;
    snapshot.valid = result.telemetryValid && result.targetRecent;
    snapshot.stableId = selectedId;
    snapshot.targetName = selected->name;
    snapshot.x = selected->ex;
    snapshot.y = selected->ey;
    snapshot.z = selected->ez;
    snapshot.prevX = selected->prevX;
    snapshot.prevY = selected->prevY;
    snapshot.prevZ = selected->prevZ;
    snapshot.hasPrevPos = selected->hasPrevPos;
    snapshot.sampleMs = selected->sampleMs;
    snapshot.worldTick = selected->worldTick;
    snapshot.hasWorldTick = selected->hasWorldTick;
    snapshot.distance = (float)selected->dist;
    snapshot.result = result;
    snapshot.normalizedAdvantage = fightstatus::NormalizedLead(
        result.selfSurvivability, result.targetSurvivability);
    g_fightStatusDrawSnapshot121 = snapshot;
}

struct ChestData121 {
    double x, y, z;
    double dist;
    float minScreenX, minScreenY, maxScreenX, maxScreenY;
    bool hasScreenRect;
};
static std::vector<ChestData121> g_chestList;
static Mutex g_chestListMutex;
// While a container screen is open the chunk block-entity map cannot be
// iterated safely, so ChestStealer's physical check uses a bounded nearby
// block-state probe instead. It refreshes on the chest scan cadence rather
// than freezing until the screen closes.
// Written by the chest-scan thread and read by the fast-poll state thread, so both
// need atomics. The probe result is only cleared after a complete probe, never at
// the start of a scan: publishing a transient false makes the host's chest gate
// drop the container (and its per-slot retry blocks) every 500 ms while looting.
static std::atomic<bool>  g_chestStealerBlockProbeFound{false};
static std::atomic<DWORD> g_chestStealerBlockProbeAtMs{0};
static const DWORD kChestStealerBlockProbeIntervalMs = 500;
static DWORD g_lastChestScanMs = 0;
struct ChestChunkCache121 { std::vector<ChestData121> hits; };
static std::map<long long, ChestChunkCache121> g_chestChunkCache;

static void ClearChestChunkCache121() {
    g_chestChunkCache.clear();
}

// ── Block ESP / X-ray shared state ──
typedef aoko::ui::EspBlockRenderData BlockEspData121;
static std::vector<BlockEspData121> g_blockEspList;
static Mutex g_blockEspListMutex;
static DWORD g_lastBlockEspScanMs = 0;

// ── BedPlates shared state ──
typedef aoko::ui::EspBedPlateRenderData BedPlateRenderData;
static std::vector<BedPlateRenderData> g_bedPlateList;
static Mutex g_bedPlateListMutex;
static DWORD g_lastBedPlatesScanMs = 0;

// ── Base Finder shared runtime (modern implementation lives in modules/base_finder_121.cpp) ──
static lc::BaseFinderRuntime g_baseFinder121;

struct PixelPartySnap121 {
    bool active = false;
    bool holdingValid = false;
    bool targetFound = false;
    double tx = 0, ty = 0, tz = 0;
    double dist = -1.0;
    float targetYaw = 0.0f;
    std::string colorLabel;
    std::string status;
};
static PixelPartySnap121 g_pixelPartySnap;
static Mutex g_pixelPartyMutex;
static DWORD g_lastPixelPartyUpdateMs = 0;
// Cached colored-floor Y so the scan stays locked to the platform while the player
// jumps (auto-walk pulses jump to gain speed). Without this the target flickers off
// every jump because the scan band tracked the live player Y.
static int  g_pixelPartyPlatformY_121 = 0;
static bool g_pixelPartyPlatformYValid_121 = false;

static jmethodID g_blockItemGetBlock_121 = nullptr;
static jclass    g_blockItemClass_121 = nullptr;
static bool      g_loggedPixelPartyResolveFail_121 = false;
// Chunk-based block entity access (1.21: no flat list on world, BEs live in WorldChunk.blockEntities Map)
static jmethodID g_worldGetChunkMethod_121       = nullptr; // World.getChunk(II) -> WorldChunk
static jfieldID  g_chunkBlockEntitiesMapField_121 = nullptr; // WorldChunk.blockEntities: Map<BlockPos,BE>
static jclass    g_blockEntityClass_121           = nullptr;

// BlockEntity.getPos() -> BlockPos
static jmethodID g_beGetPos_121 = nullptr; 
static jfieldID  g_blockPosX_121 = nullptr;
static jfieldID  g_blockPosY_121 = nullptr;
static jfieldID  g_blockPosZ_121 = nullptr;
static jclass    g_blockPosClass_121 = nullptr;

// Direct BlockEntity.pos field access (avoids beGetPos_121 CallObjectMethod per chest)
static jfieldID  g_beBlockPosField_121    = nullptr;
// Direct Entity.pos field (Vec3d) — avoids getX/Y/Z CallDoubleMethod × N players
static jfieldID  g_entityPosField_121     = nullptr;
static jfieldID  g_prevX_121 = nullptr, g_prevY_121 = nullptr, g_prevZ_121 = nullptr;
// HashMap.table[] direct access — eliminates values().iterator() call chain
static jclass    g_javaHashMapClass       = nullptr; // global ref for IsInstanceOf guard
static jfieldID  g_javaHashMapTableField  = nullptr;
static jfieldID  g_javaHMNodeValueField   = nullptr;
static jfieldID  g_javaHMNodeNextField    = nullptr;
static jfieldID  g_javaHMNodeKeyField     = nullptr; // Map key = BlockPos directly
static Mutex     g_blockEspCacheMutex;
// BlockPos coordinate methods (fallback when direct fields fail)
static jmethodID g_blockPosGetX_121       = nullptr;
static jmethodID g_blockPosGetY_121       = nullptr;
static jmethodID g_blockPosGetZ_121       = nullptr;
// World transition guard: invalidate world-owned state immediately, then resume
// once the new world has produced stable JNI/player/camera state. A fixed grace
// period made normal server teleports feel like a full client pause and was not
// sufficient on slower clients anyway.
static bool g_worldTransitionActive = false;
static bool g_worldTransitionRequiresWorld = true;
static volatile LONG g_worldTransitionReadyPolls = 0;
static Mutex g_worldTransitionMutex;

// Chest detection helpers (mapping/obf-robust)
static jclass g_blockStateClass_121 = nullptr; // net.minecraft.class_2680
static jclass g_blockClass_121      = nullptr; // net.minecraft.class_2248
static jmethodID g_beGetCachedState_121 = nullptr;
static jmethodID g_stateGetBlock_121    = nullptr;
static jmethodID g_blockGetTranslationKey_121 = nullptr;

// HitResult -> Type (for lookingAtBlock)
static jmethodID g_hitResultGetType_121 = nullptr;

// JNI caches for closest player
jfieldID  g_worldField_121  = nullptr; // MinecraftClient.world
jfieldID  g_playerField_121 = nullptr; // MinecraftClient.player
static jfieldID  g_worldPlayersListField_121 = nullptr; // ClientWorld.<players list>
jclass    g_playerEntityClass_121 = nullptr;
static jmethodID g_getX_121 = nullptr;
static jmethodID g_getY_121 = nullptr;
static jmethodID g_getZ_121 = nullptr;
jmethodID g_getYaw_121 = nullptr;
jmethodID g_getPitch_121 = nullptr;
jmethodID g_getHealth_121 = nullptr;
jmethodID g_getAbsorptionAmount_121 = nullptr;
static jmethodID g_isOnGround_121 = nullptr;
static jmethodID g_getName_121 = nullptr;      // Entity.getName() -> Text
static jmethodID g_setCustomNameVisible_121 = nullptr; // Entity.setCustomNameVisible(bool)
static jmethodID g_isCustomNameVisible_121 = nullptr;  // Entity.isCustomNameVisible()
static jmethodID g_shouldRenderName_121 = nullptr;      // Entity.shouldRenderName()
static jmethodID g_worldGetScoreboard_121 = nullptr;    // World.getScoreboard() -> Scoreboard
static jclass    g_scoreboardClass_121 = nullptr;
static jclass    g_teamClass_121 = nullptr;
static jclass    g_abstractTeamClass_121 = nullptr;
static jclass    g_visibilityRuleClass_121 = nullptr;
static jmethodID g_scoreboardGetTeam_121 = nullptr;            // Scoreboard.getTeam(String) -> Team
static jmethodID g_scoreboardAddTeam_121 = nullptr;            // Scoreboard.addTeam(String) -> Team
static jmethodID g_scoreboardRemoveTeam_121 = nullptr;         // Scoreboard.removeTeam(Team)
static jmethodID g_scoreboardAddHolderToTeam_121 = nullptr;    // Scoreboard.addScoreHolderToTeam(String, Team)
static jmethodID g_scoreboardGetHolderTeam_121 = nullptr;      // Scoreboard.getScoreHolderTeam(String) -> Team
static jmethodID g_scoreboardClearTeam_121 = nullptr;          // Scoreboard.clearTeam(String)
static jmethodID g_scoreboardRemoveHolderFromTeam_121 = nullptr; // Scoreboard.removePlayerFromTeam(String, Team)
static jmethodID g_abstractTeamGetName_121 = nullptr;          // AbstractTeam.getName() -> String
static jmethodID g_teamSetNameTagVisibilityRule_121 = nullptr; // Team.setNameTagVisibilityRule(VisibilityRule)
static jmethodID g_teamGetNameTagVisibilityRule_121 = nullptr; // Team.getNameTagVisibilityRule() -> VisibilityRule
static jobject   g_visibilityRuleNever_121 = nullptr;          // AbstractTeam.VisibilityRule.NEVER
static jmethodID g_getScoreboardName_121 = nullptr;            // Entity.getScoreboardName() -> String
static bool g_nametagSuppressionActive_121 = false;
static bool g_loggedNametagSuppressionUnavailable_121 = false;
static bool g_loggedNametagRestoreUnavailable_121 = false;
static std::unordered_map<std::string, jobject> g_modifiedTeamVisibility_121; // team name -> original VisibilityRule (global ref)
static std::unordered_set<std::string> g_lcHideTagsMembers_121;
static jobject g_lastNametagSuppressionWorld_121 = nullptr;
static volatile LONG g_nametagSuppressionWorldResetPending_121 = 0;
static jobject g_nametagSuppressionScoreboard_121 = nullptr;   // scoreboard we mutated, for restore independent of world
static DWORD g_nextNametagSuppressionResolveRetryMs_121 = 0;
static int g_nametagSuppressionResolveRetryCount_121 = 0;
static jmethodID g_textGetString_121 = nullptr; // Text.getString() -> String
static jmethodID g_getArmor_121 = nullptr;      // LivingEntity.getArmor() -> I
static jfieldID  g_tickCountField_121 = nullptr; // Entity.tickCount / field_6012 -> I
static jmethodID g_getArmorItemBySlot_121 = nullptr;
static jmethodID g_armorStackGetItem_121 = nullptr;
static jmethodID g_armorStackIsEmpty_121 = nullptr;
static jmethodID g_armorItemGetDescId_121 = nullptr;
static jobject   g_armorEquipSlots_121[4] = { nullptr, nullptr, nullptr, nullptr };
static bool      g_armorFallbackAttempted_121 = false;
static ULONGLONG g_armorFallbackNextAttemptMs_121 = 0;
static bool      g_loggedArmorFallback_121 = false;
static jmethodID g_getMainHandStack_121 = nullptr; // LivingEntity.getMainHandStack() -> ItemStack
static jmethodID g_itemStackGetName_121 = nullptr; // ItemStack.getName() -> Text
static jmethodID g_itemStackGetDamage_121 = nullptr; // ItemStack.getDamage() -> I
static jmethodID g_itemStackGetMaxDamage_121 = nullptr; // ItemStack.getMaxDamage() -> I

// Stable name fallback (server-independent): GameProfile.getName()
static jclass    g_gameProfileClass_121 = nullptr; // com.mojang.authlib.GameProfile
static jmethodID g_getGameProfile_121 = nullptr;   // PlayerEntity.getGameProfile() -> GameProfile
static jmethodID g_gameProfileGetName_121 = nullptr; // GameProfile.getName() -> String
static jfieldID  g_gameProfileNameField_121 = nullptr;
static jmethodID g_connGetPlayerInfoByName_121 = nullptr;
static jmethodID g_playerInfoGetLatency_121 = nullptr;
static jmethodID g_connGetLocalGameProfile_121 = nullptr;
static jmethodID g_playerInfoGetProfile_121 = nullptr;
static std::string g_nickHiderOriginalProfileName_121;
static bool g_nickHiderProfileAliasApplied_121 = false;
static bool g_loggedModernNickHiderFallback_121 = false;
static bool g_loggedModernNickHiderProfileReady_121 = false;
static bool g_loggedModernNickHiderTabReady_121 = false;
static bool g_loggedModernNickHiderLocalConnReady_121 = false;
static bool g_loggedModernNickHiderProfileFailure_121 = false;

static jclass    g_itemStackClass_121 = nullptr;

static void ResetArmorFallbackMappings121(JNIEnv* env) {
    g_getArmorItemBySlot_121 = nullptr;
    g_armorStackGetItem_121 = nullptr;
    g_armorStackIsEmpty_121 = nullptr;
    g_armorItemGetDescId_121 = nullptr;
    for (int i = 0; i < 4; ++i) {
        if (env && g_armorEquipSlots_121[i]) env->DeleteGlobalRef(g_armorEquipSlots_121[i]);
        g_armorEquipSlots_121[i] = nullptr;
    }
    g_armorFallbackAttempted_121 = false;
    g_armorFallbackNextAttemptMs_121 = 0;
    g_loggedArmorFallback_121 = false;
}

static void EnsureArmorFallbackMappings121(JNIEnv* env, jobject entity) {
    if (!env || !entity || g_armorFallbackAttempted_121) return;
    const ULONGLONG nowMs = GetTickCount64();
    if (g_armorFallbackNextAttemptMs_121 != 0 && nowMs < g_armorFallbackNextAttemptMs_121) return;
    jclass entCls = env->GetObjectClass(entity);
    if (entCls) {
        lc::EnsureMethodIDAnySig(env, entCls, &g_getArmorItemBySlot_121,
            {"method_6118", "getEquippedStack", "getItemBySlot"},
            {"(Lnet/minecraft/class_1304;)Lnet/minecraft/class_1799;",
             "(Lnet/minecraft/entity/EquipmentSlot;)Lnet/minecraft/item/ItemStack;",
             "(Lnet/minecraft/world/entity/EquipmentSlot;)Lnet/minecraft/world/item/ItemStack;"});
        env->DeleteLocalRef(entCls);
    }
    if (env->ExceptionCheck()) env->ExceptionClear();

    const char* slotClasses[] = {
        "net.minecraft.class_1304",
        "net.minecraft.entity.EquipmentSlot",
        "net.minecraft.world.entity.EquipmentSlot",
        nullptr
    };
    const char* slotSigs[] = {
        "Lnet/minecraft/class_1304;",
        "Lnet/minecraft/entity/EquipmentSlot;",
        "Lnet/minecraft/world/entity/EquipmentSlot;",
        nullptr
    };
    const char* slotYarn[4] = { "field_6169", "field_6174", "field_6172", "field_6166" };
    const char* slotMoj[4]  = { "HEAD", "CHEST", "LEGS", "FEET" };
    jclass slotCls = nullptr;
    for (int i = 0; slotClasses[i] && !slotCls; ++i) {
        if (g_gameClassLoader) slotCls = LoadClassWithLoader(env, g_gameClassLoader, slotClasses[i]);
        if (!slotCls) {
            std::string alt = slotClasses[i];
            std::replace(alt.begin(), alt.end(), '.', '/');
            slotCls = env->FindClass(alt.c_str());
            if (env->ExceptionCheck()) { env->ExceptionClear(); slotCls = nullptr; }
        }
    }
    if (slotCls) {
        for (int i = 0; i < 4; ++i) {
            if (g_armorEquipSlots_121[i]) continue;
            jfieldID fid = nullptr;
            const char* names[3] = { slotYarn[i], slotMoj[i], nullptr };
            for (int n = 0; names[n] && !fid; ++n) {
                for (int s = 0; slotSigs[s] && !fid; ++s) {
                    fid = env->GetStaticFieldID(slotCls, names[n], slotSigs[s]);
                    if (env->ExceptionCheck()) { env->ExceptionClear(); fid = nullptr; }
                }
            }
            if (fid) {
                jobject obj = env->GetStaticObjectField(slotCls, fid);
                if (env->ExceptionCheck() || !obj) {
                    env->ExceptionClear();
                    if (obj) env->DeleteLocalRef(obj);
                } else {
                    g_armorEquipSlots_121[i] = env->NewGlobalRef(obj);
                    if (env->ExceptionCheck()) {
                        env->ExceptionClear();
                        g_armorEquipSlots_121[i] = nullptr;
                    }
                    env->DeleteLocalRef(obj);
                }
            }
        }
        env->DeleteLocalRef(slotCls);
    }

    const char* stackClasses[] = {
        "net.minecraft.class_1799",
        "net.minecraft.item.ItemStack",
        "net.minecraft.world.item.ItemStack",
        nullptr
    };
    jclass stackCls = nullptr;
    for (int i = 0; stackClasses[i] && !stackCls; ++i) {
        if (g_gameClassLoader) stackCls = LoadClassWithLoader(env, g_gameClassLoader, stackClasses[i]);
        if (!stackCls) {
            std::string alt = stackClasses[i];
            std::replace(alt.begin(), alt.end(), '.', '/');
            stackCls = env->FindClass(alt.c_str());
            if (env->ExceptionCheck()) { env->ExceptionClear(); stackCls = nullptr; }
        }
    }
    if (stackCls) {
        lc::EnsureMethodID(env, stackCls, &g_armorStackIsEmpty_121,
            {"method_7960", "isEmpty"}, "()Z");
        lc::EnsureMethodIDAnySig(env, stackCls, &g_armorStackGetItem_121,
            {"method_7909", "getItem"},
            {"()Lnet/minecraft/class_1792;",
             "()Lnet/minecraft/item/Item;",
             "()Lnet/minecraft/world/item/Item;"});
        env->DeleteLocalRef(stackCls);
    }

    const char* itemClasses[] = {
        "net.minecraft.class_1792",
        "net.minecraft.item.Item",
        "net.minecraft.world.item.Item",
        nullptr
    };
    jclass itemCls = nullptr;
    for (int i = 0; itemClasses[i] && !itemCls; ++i) {
        if (g_gameClassLoader) itemCls = LoadClassWithLoader(env, g_gameClassLoader, itemClasses[i]);
        if (!itemCls) {
            std::string alt = itemClasses[i];
            std::replace(alt.begin(), alt.end(), '.', '/');
            itemCls = env->FindClass(alt.c_str());
            if (env->ExceptionCheck()) { env->ExceptionClear(); itemCls = nullptr; }
        }
    }
    if (itemCls) {
        lc::EnsureMethodID(env, itemCls, &g_armorItemGetDescId_121,
            {"method_7876", "getTranslationKey", "getDescriptionId"},
            "()Ljava/lang/String;");
        env->DeleteLocalRef(itemCls);
    }
    const bool complete =
        g_getArmorItemBySlot_121 && g_armorStackGetItem_121 && g_armorItemGetDescId_121 &&
        g_armorEquipSlots_121[0] && g_armorEquipSlots_121[1] &&
        g_armorEquipSlots_121[2] && g_armorEquipSlots_121[3];
    if (complete) {
        g_armorFallbackAttempted_121 = true;
        g_armorFallbackNextAttemptMs_121 = 0;
    } else {
        g_armorFallbackNextAttemptMs_121 = nowMs + 2000;
    }
}

static int GetEntityEquipmentArmorFallback121(JNIEnv* env, jobject entity) {
    if (!env || !entity) return 0;
    EnsureArmorFallbackMappings121(env, entity);
    if (!g_getArmorItemBySlot_121 || !g_armorStackGetItem_121 || !g_armorItemGetDescId_121 ||
        !g_armorEquipSlots_121[0] || !g_armorEquipSlots_121[1] ||
        !g_armorEquipSlots_121[2] || !g_armorEquipSlots_121[3]) {
        return 0;
    }
    int total = 0;
    for (int i = 0; i < 4; ++i) {
        jobject stack = env->CallObjectMethod(entity, g_getArmorItemBySlot_121,
                                              g_armorEquipSlots_121[i]);
        if (env->ExceptionCheck() || !stack) {
            env->ExceptionClear();
            if (stack) env->DeleteLocalRef(stack);
            continue;
        }
        bool empty = false;
        if (g_armorStackIsEmpty_121) {
            empty = env->CallBooleanMethod(stack, g_armorStackIsEmpty_121) == JNI_TRUE;
            if (env->ExceptionCheck()) { env->ExceptionClear(); empty = true; }
        }
        if (!empty) {
            jobject item = env->CallObjectMethod(stack, g_armorStackGetItem_121);
            if (!env->ExceptionCheck() && item) {
                jstring descJs = static_cast<jstring>(
                    env->CallObjectMethod(item, g_armorItemGetDescId_121));
                if (!env->ExceptionCheck() && descJs) {
                    const char* utf = env->GetStringUTFChars(descJs, nullptr);
                    if (utf) {
                        total += fightstatus::ArmorPointsFromItemKey(utf);
                        env->ReleaseStringUTFChars(descJs, utf);
                    }
                    env->DeleteLocalRef(descJs);
                } else {
                    env->ExceptionClear();
                }
                env->DeleteLocalRef(item);
            } else {
                env->ExceptionClear();
            }
        }
        env->DeleteLocalRef(stack);
    }
    return total;
}

static int GetEntityArmor(JNIEnv* env, jobject entity) {
    if (!env || !entity || !g_getArmor_121) return 0;
    int armor = env->CallIntMethod(entity, g_getArmor_121);
    if (env->ExceptionCheck()) { env->ExceptionClear(); return -1; }
    if (armor == 0) {
        // 1.8.9 servers accessed via ViaVersion (e.g. Minemen Classic) send
        // equipped armor items without syncing Attributes.ARMOR.
        const int equipArmor = GetEntityEquipmentArmorFallback121(env, entity);
        if (equipArmor > 0) {
            if (!g_loggedArmorFallback_121) {
                g_loggedArmorFallback_121 = true;
                Log("ArmorFallback: attribute armor=0, resolved equipment armor=" +
                    std::to_string(equipArmor));
            }
            return equipArmor;
        }
    }
    return armor;
}

static std::string GetHeldItemInfo(JNIEnv* env, jobject entity) {
    if (!env || !entity || !g_getMainHandStack_121 || !g_itemStackGetName_121) return "";
    jobject stack = env->CallObjectMethod(entity, g_getMainHandStack_121);
    if (env->ExceptionCheck()) { env->ExceptionClear(); return ""; }
    if (!stack) return "";

    std::string result = "";
    
    // Name
    jobject textObj = env->CallObjectMethod(stack, g_itemStackGetName_121);
    if (!env->ExceptionCheck() && textObj) {
        result = CallTextToString(env, textObj);
        env->DeleteLocalRef(textObj);
    } else env->ExceptionClear();

    // Limit item name to ~14 chars
    if (result.length() > 14) result = result.substr(0, 14) + "..";

    // Damage
    if (g_itemStackGetDamage_121 && g_itemStackGetMaxDamage_121) {
        int dmg = env->CallIntMethod(stack, g_itemStackGetDamage_121);
        if (env->ExceptionCheck()) env->ExceptionClear();
        int maxDmg = env->CallIntMethod(stack, g_itemStackGetMaxDamage_121);
        if (env->ExceptionCheck()) env->ExceptionClear();
        
        if (maxDmg > 0) { // maxDmg > 0 means it's a damagable tool
            int remaining = maxDmg - dmg;
            char buf[32];
            snprintf(buf, sizeof(buf), " (%d/%d)", remaining, maxDmg);
            result += buf;
        }
    }

    env->DeleteLocalRef(stack);
    return result;
}

// ── Fireball Warning in-game sound (client-side UI cue, no packets) ──
// Plays a note-block pling through the client SoundManager on the background
// JNI thread. All mappings resolve lazily with Yarn-first/Mojmap-fallback and
// fail silent (visuals keep working) when the runtime does not match.
static jmethodID g_fireballGetSoundManager_121 = nullptr;
static jmethodID g_fireballSoundPlay_121 = nullptr;
static bool g_fireballPlayReturnsResult_121 = false;
static jclass g_fireballSoundInstanceClass_121 = nullptr;
static jmethodID g_fireballMasterSound_121 = nullptr;
static const char* g_fireballMasterSig_121 = nullptr;
// 1 = SoundEvent+pitch, 2 = Holder+pitch, 3 = Holder, 4 = Holder+pitch+volume,
// 5 = SoundEvent+pitch+volume.
static int g_fireballMasterMode_121 = 0;
static jclass g_fireballSoundEventsClass_121 = nullptr;
static jfieldID g_fireballPlingField_121 = nullptr;
static jobject g_fireballPlingEvent_121 = nullptr;   // unwrapped SoundEvent
static jobject g_fireballPlingHolder_121 = nullptr;  // Holder / RegistryEntry (26.3+)
static bool g_fireballSoundReady_121 = false;
static bool g_fireballSoundLogged_121 = false;
static bool g_fireballPlayWarned_121 = false;
static DWORD g_fireballSoundResolveMs_121 = 0;
static DWORD g_lastFireballSoundMs_121 = 0;

static void EnsureFireballSoundMappings121(JNIEnv* env) {
    if (!env || g_fireballSoundReady_121) return;
    DWORD nowMs = GetTickCount();
    if (g_fireballSoundResolveMs_121 != 0 && nowMs - g_fireballSoundResolveMs_121 < 10000) return;
    g_fireballSoundResolveMs_121 = nowMs;
    if (!g_mcInstance || !g_gameClassLoader) return;

    jclass mcCls = env->GetObjectClass(g_mcInstance);
    if (env->ExceptionCheck() || !mcCls) { env->ExceptionClear(); return; }
    const char* smSigs[] = {
        "()Lnet/minecraft/client/sound/SoundManager;",
        "()Lnet/minecraft/client/sounds/SoundManager;",
        nullptr
    };
    for (int i = 0; smSigs[i] && !g_fireballGetSoundManager_121; i++) {
        jmethodID m = env->GetMethodID(mcCls, "getSoundManager", smSigs[i]);
        if (env->ExceptionCheck()) { env->ExceptionClear(); m = nullptr; }
        if (m) g_fireballGetSoundManager_121 = m;
    }
    env->DeleteLocalRef(mcCls);
    if (!g_fireballGetSoundManager_121) return;

    const char* seNames[] = {
        "net.minecraft.sound.SoundEvents",
        "net.minecraft.sounds.SoundEvents",
        nullptr
    };
    for (int i = 0; seNames[i] && !g_fireballSoundEventsClass_121; i++) {
        jclass c = LoadClassWithLoader(env, g_gameClassLoader, seNames[i]);
        if (env->ExceptionCheck()) { env->ExceptionClear(); c = nullptr; }
        if (c) {
            g_fireballSoundEventsClass_121 = (jclass)env->NewGlobalRef(c);
            env->DeleteLocalRef(c);
        }
    }
    if (!g_fireballSoundEventsClass_121) return;

    lc::EnsureStaticFieldIDAnySig(env, g_fireballSoundEventsClass_121, &g_fireballPlingField_121,
        {"BLOCK_NOTE_BLOCK_PLING", "NOTE_BLOCK_PLING"},
        {"Lnet/minecraft/sound/SoundEvent;", "Lnet/minecraft/sounds/SoundEvent;"});
    if (!g_fireballPlingField_121) {
        // 26.3: Holder.Reference; 26.4.1: Holder (the interface type).
        lc::EnsureStaticFieldIDAnySig(env, g_fireballSoundEventsClass_121, &g_fireballPlingField_121,
            {"BLOCK_NOTE_BLOCK_PLING", "NOTE_BLOCK_PLING"},
            {"Lnet/minecraft/registry/entry/RegistryEntry$Reference;",
             "Lnet/minecraft/registry/entry/RegistryEntry;",
             "Lnet/minecraft/core/Holder$Reference;",
             "Lnet/minecraft/core/Holder;"});
    }
    if (!g_fireballPlingField_121) return;

    jobject plingObj = env->GetStaticObjectField(g_fireballSoundEventsClass_121, g_fireballPlingField_121);
    if (env->ExceptionCheck() || !plingObj) { env->ExceptionClear(); return; }

    jclass soundEventYarn = LoadClassWithLoader(env, g_gameClassLoader, "net.minecraft.sound.SoundEvent");
    if (env->ExceptionCheck()) { env->ExceptionClear(); soundEventYarn = nullptr; }
    jclass soundEventMoj = nullptr;
    if (!soundEventYarn) {
        soundEventMoj = LoadClassWithLoader(env, g_gameClassLoader, "net.minecraft.sounds.SoundEvent");
        if (env->ExceptionCheck()) { env->ExceptionClear(); soundEventMoj = nullptr; }
    }
    jclass soundEventCls = soundEventYarn ? soundEventYarn : soundEventMoj;

    // Keep the Holder/RegistryEntry itself for forUI(Holder, ...) (26.3+) and also
    // unwrap value() to the raw SoundEvent for forUI(SoundEvent, ...) / legacy master.
    jobject plingSoundLocal = nullptr;
    bool ownsPlingSoundLocal = false;
    bool plingIsRawSoundEvent = false;
    if (soundEventCls) {
        plingIsRawSoundEvent = (env->IsInstanceOf(plingObj, soundEventCls) == JNI_TRUE);
        if (env->ExceptionCheck()) { env->ExceptionClear(); plingIsRawSoundEvent = false; }
    }
    if (plingIsRawSoundEvent) {
        plingSoundLocal = plingObj;
    } else {
        g_fireballPlingHolder_121 = env->NewGlobalRef(plingObj);
        jclass holderCls = env->GetObjectClass(plingObj);
        jmethodID mValue = nullptr;
        if (holderCls && !env->ExceptionCheck()) {
            mValue = env->GetMethodID(holderCls, "value", "()Ljava/lang/Object;");
            if (env->ExceptionCheck()) { env->ExceptionClear(); mValue = nullptr; }
        } else if (env->ExceptionCheck()) {
            env->ExceptionClear();
        }
        if (mValue) {
            jobject unwrapped = env->CallObjectMethod(plingObj, mValue);
            if (env->ExceptionCheck() || !unwrapped) { env->ExceptionClear(); unwrapped = nullptr; }
            if (unwrapped && soundEventCls && env->IsInstanceOf(unwrapped, soundEventCls) == JNI_TRUE) {
                if (env->ExceptionCheck()) env->ExceptionClear();
                else { plingSoundLocal = unwrapped; ownsPlingSoundLocal = true; }
            } else if (unwrapped) {
                env->DeleteLocalRef(unwrapped);
            }
        }
        if (holderCls) env->DeleteLocalRef(holderCls);
    }
    if (plingSoundLocal) {
        g_fireballPlingEvent_121 = env->NewGlobalRef(plingSoundLocal);
        if (ownsPlingSoundLocal) env->DeleteLocalRef(plingSoundLocal);
    }
    env->DeleteLocalRef(plingObj);
    if (soundEventYarn) env->DeleteLocalRef(soundEventYarn);
    if (soundEventMoj) env->DeleteLocalRef(soundEventMoj);
    if (!g_fireballPlingEvent_121 && !g_fireballPlingHolder_121) return;

    const char* instNames[] = {
        "net.minecraft.client.sound.PositionedSoundInstance",
        "net.minecraft.client.resources.sounds.SimpleSoundInstance",
        nullptr
    };
    for (int i = 0; instNames[i] && !g_fireballSoundInstanceClass_121; i++) {
        jclass c = LoadClassWithLoader(env, g_gameClassLoader, instNames[i]);
        if (env->ExceptionCheck()) { env->ExceptionClear(); c = nullptr; }
        if (c) {
            g_fireballSoundInstanceClass_121 = (jclass)env->NewGlobalRef(c);
            env->DeleteLocalRef(c);
        }
    }
    if (!g_fireballSoundInstanceClass_121) return;

    struct MasterCand {
        const char* name;
        const char* sig;
        int mode;
        bool needsHolder;
    };
    const MasterCand masterCands[] = {
        // 26.4.1 dropped the SoundEvent overloads and added forUI(Holder) /
        // forUI(Holder, pitch, volume); prefer the 3-arg form to keep pitch 2.0.
        { "forUI", "(Lnet/minecraft/core/Holder;FF)Lnet/minecraft/client/resources/sounds/SimpleSoundInstance;", 4, true },
        { "forUI", "(Lnet/minecraft/core/Holder;)Lnet/minecraft/client/resources/sounds/SimpleSoundInstance;", 3, true },
        { "forUI", "(Lnet/minecraft/core/Holder;F)Lnet/minecraft/client/resources/sounds/SimpleSoundInstance;", 2, true },
        { "forUI", "(Lnet/minecraft/sounds/SoundEvent;FF)Lnet/minecraft/client/resources/sounds/SimpleSoundInstance;", 5, false },
        { "forUI", "(Lnet/minecraft/sounds/SoundEvent;F)Lnet/minecraft/client/resources/sounds/SimpleSoundInstance;", 1, false },
        { "master", "(Lnet/minecraft/sound/SoundEvent;F)Lnet/minecraft/client/sound/PositionedSoundInstance;", 1, false },
        { "master", "(Lnet/minecraft/registry/entry/RegistryEntry;F)Lnet/minecraft/client/sound/PositionedSoundInstance;", 2, true },
        { nullptr, nullptr, 0, false }
    };
    for (int i = 0; masterCands[i].name && !g_fireballMasterSound_121; i++) {
        if (masterCands[i].needsHolder && !g_fireballPlingHolder_121) continue;
        if (!masterCands[i].needsHolder && !g_fireballPlingEvent_121) continue;
        jmethodID m = env->GetStaticMethodID(g_fireballSoundInstanceClass_121,
            masterCands[i].name, masterCands[i].sig);
        if (env->ExceptionCheck()) { env->ExceptionClear(); m = nullptr; }
        if (m) {
            g_fireballMasterSound_121 = m;
            g_fireballMasterSig_121 = masterCands[i].sig;
            g_fireballMasterMode_121 = masterCands[i].mode;
        }
    }
    if (!g_fireballMasterSound_121) return;

    g_fireballSoundReady_121 = true;
    if (!g_fireballSoundLogged_121) {
        g_fireballSoundLogged_121 = true;
        Log(std::string("FireballWarning: in-game pling sound resolved (") + g_fireballMasterSig_121 + ").");
    }
}

static bool PlayFireballWarningSound121(JNIEnv* env) {
    EnsureFireballSoundMappings121(env);
    if (!env || !g_fireballSoundReady_121 || !g_mcInstance) return false;
    if (!g_fireballGetSoundManager_121 || !(g_fireballPlingEvent_121 || g_fireballPlingHolder_121) ||
        !g_fireballSoundInstanceClass_121 || !g_fireballMasterSound_121) return false;

    jobject soundManager = env->CallObjectMethod(g_mcInstance, g_fireballGetSoundManager_121);
    if (env->ExceptionCheck() || !soundManager) { env->ExceptionClear(); return false; }
    jclass smCls = env->GetObjectClass(soundManager);
    if (env->ExceptionCheck() || !smCls) { env->ExceptionClear(); env->DeleteLocalRef(soundManager); return false; }
    if (!g_fireballSoundPlay_121) {
        // 26.x returns SoundSystem/SoundEngine PlayResult; older builds return void.
        struct PlayCand { const char* sig; bool returnsResult; };
        const PlayCand playCands[] = {
            { "(Lnet/minecraft/client/sound/SoundInstance;)V", false },
            { "(Lnet/minecraft/client/resources/sounds/SoundInstance;)V", false },
            { "(Lnet/minecraft/client/sound/SoundInstance;)Lnet/minecraft/client/sound/SoundSystem$PlayResult;", true },
            { "(Lnet/minecraft/client/resources/sounds/SoundInstance;)Lnet/minecraft/client/sounds/SoundEngine$PlayResult;", true },
            { nullptr, false }
        };
        for (int i = 0; playCands[i].sig && !g_fireballSoundPlay_121; i++) {
            jmethodID m = env->GetMethodID(smCls, "play", playCands[i].sig);
            if (env->ExceptionCheck()) { env->ExceptionClear(); m = nullptr; }
            if (m) {
                g_fireballSoundPlay_121 = m;
                g_fireballPlayReturnsResult_121 = playCands[i].returnsResult;
            }
        }
    }
    bool played = false;
    if (!g_fireballSoundPlay_121) {
        if (!g_fireballPlayWarned_121) {
            g_fireballPlayWarned_121 = true;
            Log("FireballWarning: SoundManager.play lookup failed; visuals only.");
        }
    } else {
        jobject inst = nullptr;
        switch (g_fireballMasterMode_121) {
        case 4:
            if (g_fireballPlingHolder_121)
                inst = env->CallStaticObjectMethod(g_fireballSoundInstanceClass_121,
                    g_fireballMasterSound_121, g_fireballPlingHolder_121, 2.0f, 0.25f);
            break;
        case 3:
            if (g_fireballPlingHolder_121)
                inst = env->CallStaticObjectMethod(g_fireballSoundInstanceClass_121,
                    g_fireballMasterSound_121, g_fireballPlingHolder_121);
            break;
        case 2:
            if (g_fireballPlingHolder_121)
                inst = env->CallStaticObjectMethod(g_fireballSoundInstanceClass_121,
                    g_fireballMasterSound_121, g_fireballPlingHolder_121, 2.0f);
            break;
        case 5:
            if (g_fireballPlingEvent_121)
                inst = env->CallStaticObjectMethod(g_fireballSoundInstanceClass_121,
                    g_fireballMasterSound_121, g_fireballPlingEvent_121, 2.0f, 0.25f);
            break;
        case 1:
        default:
            if (g_fireballPlingEvent_121)
                inst = env->CallStaticObjectMethod(g_fireballSoundInstanceClass_121,
                    g_fireballMasterSound_121, g_fireballPlingEvent_121, 2.0f);
            break;
        }
        if (env->ExceptionCheck() || !inst) {
            env->ExceptionClear();
        } else {
            if (g_fireballPlayReturnsResult_121) {
                jobject playRes = env->CallObjectMethod(soundManager, g_fireballSoundPlay_121, inst);
                if (env->ExceptionCheck()) {
                    env->ExceptionClear();
                    if (!g_fireballPlayWarned_121) {
                        g_fireballPlayWarned_121 = true;
                        Log("FireballWarning: SoundManager.play call threw; visuals only.");
                    }
                } else {
                    played = true;
                    if (playRes) env->DeleteLocalRef(playRes);
                }
            } else {
                env->CallVoidMethod(soundManager, g_fireballSoundPlay_121, inst);
                if (env->ExceptionCheck()) {
                    env->ExceptionClear();
                    if (!g_fireballPlayWarned_121) {
                        g_fireballPlayWarned_121 = true;
                        Log("FireballWarning: SoundManager.play call threw; visuals only.");
                    }
                } else {
                    played = true;
                }
            }
            env->DeleteLocalRef(inst);
        }
    }
    (void)g_fireballMasterSig_121;
    env->DeleteLocalRef(smCls);
    env->DeleteLocalRef(soundManager);
    return played;
}

static void MaybePlayFireballWarningSound121(JNIEnv* env, bool holderPresent, bool soundEnabled, DWORD nowMs) {
    if (!lc::FireballWarningSoundDue(nowMs, g_lastFireballSoundMs_121, holderPresent, soundEnabled))
        return;
    g_lastFireballSoundMs_121 = nowMs;
    if (!PlayFireballWarningSound121(env) && !g_fireballSoundLogged_121) {
        g_fireballSoundLogged_121 = true;
        Log("FireballWarning: in-game sound unavailable on this runtime; visuals only.");
    }
}

static std::string ReadModernNickHiderJavaString(JNIEnv* env, jstring value) {
    if (!env || !value) return "";
    const char* chars = env->GetStringUTFChars(value, nullptr);
    if (!chars) { if (env->ExceptionCheck()) env->ExceptionClear(); return ""; }
    std::string result(chars);
    env->ReleaseStringUTFChars(value, chars);
    return result;
}

static void EnsureGameProfileCaches(JNIEnv* env, jobject anyPlayerObj) {
    if (!env) return;

    if (!g_gameProfileClass_121) {
        jclass c = nullptr;
        if (g_gameClassLoader) c = LoadClassWithLoader(env, g_gameClassLoader, "com.mojang.authlib.GameProfile");
        if (!c) {
            c = env->FindClass("com/mojang/authlib/GameProfile");
            if (env->ExceptionCheck()) { env->ExceptionClear(); c = nullptr; }
        }
        if (c) {
            g_gameProfileClass_121 = (jclass)env->NewGlobalRef(c);
            env->DeleteLocalRef(c);
            Log("NickHider: GameProfile class resolved.");
        }
    }

    if (g_gameProfileClass_121 && !g_gameProfileGetName_121) {
        g_gameProfileGetName_121 = env->GetMethodID(g_gameProfileClass_121, "getName", "()Ljava/lang/String;");
        if (env->ExceptionCheck()) { env->ExceptionClear(); g_gameProfileGetName_121 = nullptr; }
    }

    if (g_gameProfileClass_121 && !g_gameProfileNameField_121) {
        lc::EnsureFieldID(env, g_gameProfileClass_121, &g_gameProfileNameField_121, {"name"}, "Ljava/lang/String;");
        if (!g_gameProfileNameField_121) {
            // Last resort: first declared non-static String field on GameProfile.
            jclass cClass = env->FindClass("java/lang/Class");
            jclass cField = env->FindClass("java/lang/reflect/Field");
            jclass cMod = env->FindClass("java/lang/reflect/Modifier");
            jclass cString = env->FindClass("java/lang/String");
            if (cClass && cField && cMod && cString && !env->ExceptionCheck()) {
                jmethodID mGetFields = env->GetMethodID(cClass, "getDeclaredFields", "()[Ljava/lang/reflect/Field;");
                jmethodID mGetType = env->GetMethodID(cField, "getType", "()Ljava/lang/Class;");
                jmethodID mGetName = env->GetMethodID(cField, "getName", "()Ljava/lang/String;");
                jmethodID mGetMods = env->GetMethodID(cField, "getModifiers", "()I");
                jmethodID mIsStatic = env->GetStaticMethodID(cMod, "isStatic", "(I)Z");
                if (mGetFields && mGetType && mGetName && mGetMods && mIsStatic) {
                    jobjectArray fields = (jobjectArray)env->CallObjectMethod(g_gameProfileClass_121, mGetFields);
                    if (env->ExceptionCheck()) { env->ExceptionClear(); fields = nullptr; }
                    const jsize count = fields ? env->GetArrayLength(fields) : 0;
                    for (jsize i = 0; i < count && !g_gameProfileNameField_121; ++i) {
                        jobject field = env->GetObjectArrayElement(fields, i);
                        if (!field) continue;
                        const jint mods = env->CallIntMethod(field, mGetMods);
                        if (env->ExceptionCheck()) { env->ExceptionClear(); env->DeleteLocalRef(field); continue; }
                        if (env->CallStaticBooleanMethod(cMod, mIsStatic, mods)) {
                            env->DeleteLocalRef(field);
                            continue;
                        }
                        jclass type = (jclass)env->CallObjectMethod(field, mGetType);
                        if (env->ExceptionCheck()) { env->ExceptionClear(); type = nullptr; }
                        const bool isString = type && env->IsSameObject(type, cString);
                        if (type) env->DeleteLocalRef(type);
                        if (!isString) { env->DeleteLocalRef(field); continue; }
                        jstring jn = (jstring)env->CallObjectMethod(field, mGetName);
                        if (env->ExceptionCheck()) { env->ExceptionClear(); jn = nullptr; }
                        const std::string fieldName = ReadModernNickHiderJavaString(env, jn);
                        if (jn) env->DeleteLocalRef(jn);
                        if (fieldName == "name" || fieldName.find("name") != std::string::npos || fieldName.find("Name") != std::string::npos) {
                            g_gameProfileNameField_121 = env->GetFieldID(g_gameProfileClass_121, fieldName.c_str(), "Ljava/lang/String;");
                            if (env->ExceptionCheck()) { env->ExceptionClear(); g_gameProfileNameField_121 = nullptr; }
                            if (g_gameProfileNameField_121)
                                Log("NickHider: GameProfile name field resolved as " + fieldName);
                        }
                        env->DeleteLocalRef(field);
                    }
                    if (fields) env->DeleteLocalRef(fields);
                }
            }
            if (cClass) env->DeleteLocalRef(cClass);
            if (cField) env->DeleteLocalRef(cField);
            if (cMod) env->DeleteLocalRef(cMod);
            if (cString) env->DeleteLocalRef(cString);
            if (env->ExceptionCheck()) env->ExceptionClear();
        }
    }

    if (!g_getGameProfile_121 && anyPlayerObj) {
        jclass pCls = env->GetObjectClass(anyPlayerObj);
        if (pCls && !env->ExceptionCheck()) {
            lc::EnsureMethodID(env, pCls, &g_getGameProfile_121, {"getGameProfile", "method_7334", "m_36316_"}, "()Lcom/mojang/authlib/GameProfile;");

            if (!g_getGameProfile_121) {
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
                        for (jsize i = 0; i < count && !g_getGameProfile_121; ++i) {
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
                                if (!g_gameProfileClass_121) {
                                    g_gameProfileClass_121 = (jclass)env->NewGlobalRef(ret);
                                    Log("NickHider: GameProfile class resolved via getGameProfile return type.");
                                }
                                jstring jn = (jstring)env->CallObjectMethod(method, mGetName);
                                if (env->ExceptionCheck()) { env->ExceptionClear(); jn = nullptr; }
                                const std::string methodName = ReadModernNickHiderJavaString(env, jn);
                                if (jn) env->DeleteLocalRef(jn);
                                if (!methodName.empty()) {
                                    std::string sig = "()L";
                                    for (size_t n = 0; n < retName.size(); ++n)
                                        sig.push_back(retName[n] == '.' ? '/' : retName[n]);
                                    sig.push_back(';');
                                    g_getGameProfile_121 = env->GetMethodID(pCls, methodName.c_str(), sig.c_str());
                                    if (env->ExceptionCheck()) {
                                        env->ExceptionClear();
                                        g_getGameProfile_121 = nullptr;
                                    }
                                    if (g_getGameProfile_121)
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

    if (g_gameProfileClass_121 && !g_gameProfileGetName_121) {
        g_gameProfileGetName_121 = env->GetMethodID(g_gameProfileClass_121, "getName", "()Ljava/lang/String;");
        if (env->ExceptionCheck()) { env->ExceptionClear(); g_gameProfileGetName_121 = nullptr; }
    }
}

static bool SetModernNickHiderProfileName(JNIEnv* env, jobject profile, const std::string& desired) {
    if (!env || !profile || !g_gameProfileNameField_121 || desired.empty()) return false;
    jstring replacement = env->NewStringUTF(desired.c_str());
    if (!replacement) return false;
    env->SetObjectField(profile, g_gameProfileNameField_121, replacement);
    const bool ok = !env->ExceptionCheck();
    if (!ok) env->ExceptionClear();
    env->DeleteLocalRef(replacement);
    return ok;
}

static void EnsureModernNickHiderConnectionCaches(JNIEnv* env, jobject connection) {
    if (!env || !connection) return;
    jclass connClass = env->GetObjectClass(connection);
    if (!connClass || env->ExceptionCheck()) { env->ExceptionClear(); return; }

    lc::EnsureMethodID(env, connClass, &g_connGetLocalGameProfile_121,
        {"getLocalGameProfile", "getProfile", "method_2879", "m_105144_"}, "()Lcom/mojang/authlib/GameProfile;");

    lc::EnsureMethodIDAnySig(env, connClass, &g_connGetPlayerInfoByName_121,
        {"getPlayerInfo", "getPlayerListEntry", "method_2874", "m_104949_"}, {"(Ljava/lang/String;)Lnet/minecraft/client/multiplayer/PlayerInfo;", "(Ljava/lang/String;)Lnet/minecraft/client/network/PlayerListEntry;", "(Ljava/lang/String;)Lnet/minecraft/class_640;"});
    env->DeleteLocalRef(connClass);
}

static jobject GetModernNickHiderTabProfile(JNIEnv* env, const std::string& originalName, const Config& cfg) {
    if (!env || !g_mcInstance || originalName.empty()) return nullptr;
    if (!g_getConnectionMethod_121) {
        jclass mcCls = env->GetObjectClass(g_mcInstance);
        if (mcCls) {
            g_getConnectionMethod_121 = env->GetMethodID(mcCls, "getConnection",
                "()Lnet/minecraft/client/multiplayer/ClientPacketListener;");
            if (env->ExceptionCheck()) { env->ExceptionClear(); g_getConnectionMethod_121 = nullptr; }
            if (!g_getConnectionMethod_121) {
                g_getConnectionMethod_121 = env->GetMethodID(mcCls, "method_1558",
                    "()Lnet/minecraft/class_634;");
                if (env->ExceptionCheck()) { env->ExceptionClear(); g_getConnectionMethod_121 = nullptr; }
            }
            env->DeleteLocalRef(mcCls);
        }
    }
    if (!g_getConnectionMethod_121) return nullptr;

    jobject connection = env->CallObjectMethod(g_mcInstance, g_getConnectionMethod_121);
    if (env->ExceptionCheck()) { env->ExceptionClear(); connection = nullptr; }
    if (!connection) return nullptr;
    EnsureModernNickHiderConnectionCaches(env, connection);

    jobject info = nullptr;
    const std::string* lookupNames[2] = { &originalName, nullptr };
    std::string aliasLookup;
    if (cfg.nickHiderEnabled && !cfg.nickHiderAlias.empty() && cfg.nickHiderAlias != originalName) {
        aliasLookup = cfg.nickHiderAlias;
        lookupNames[1] = &aliasLookup;
    }
    for (int n = 0; n < 2 && !info; ++n) {
        if (!lookupNames[n] || lookupNames[n]->empty() || !g_connGetPlayerInfoByName_121) continue;
        jstring nameJava = env->NewStringUTF(lookupNames[n]->c_str());
        info = nameJava
            ? env->CallObjectMethod(connection, g_connGetPlayerInfoByName_121, nameJava) : nullptr;
        if (env->ExceptionCheck()) { env->ExceptionClear(); info = nullptr; }
        if (nameJava) env->DeleteLocalRef(nameJava);
    }

    jobject localProfile = nullptr;
    if (g_connGetLocalGameProfile_121) {
        localProfile = env->CallObjectMethod(connection, g_connGetLocalGameProfile_121);
        if (env->ExceptionCheck()) { env->ExceptionClear(); localProfile = nullptr; }
    }
    env->DeleteLocalRef(connection);

    jobject tabProfile = nullptr;
    if (info) {
        jclass infoClass = env->GetObjectClass(info);
        if (infoClass && !g_playerInfoGetProfile_121) {
            lc::EnsureMethodID(env, infoClass, &g_playerInfoGetProfile_121,
                {"getProfile", "method_2966", "m_105312_"}, "()Lcom/mojang/authlib/GameProfile;");
        }
        if (g_playerInfoGetProfile_121) {
            tabProfile = env->CallObjectMethod(info, g_playerInfoGetProfile_121);
            if (env->ExceptionCheck()) { env->ExceptionClear(); tabProfile = nullptr; }
        }
        if (infoClass) env->DeleteLocalRef(infoClass);
        env->DeleteLocalRef(info);
    }

    // Prefer tab PlayerInfo profile; fall back to connection localGameProfile.
    if (tabProfile) {
        if (localProfile) env->DeleteLocalRef(localProfile);
        return tabProfile;
    }
    return localProfile;
}

static void ApplyModernNickHiderFallback(JNIEnv* env, const Config& cfg) {
    if (!env || lc::HasJvmtiLocalVariables()) return;
    if (!g_mcInstance || !g_playerField_121) return;

    jobject player = env->GetObjectField(g_mcInstance, g_playerField_121);
    if (env->ExceptionCheck()) { env->ExceptionClear(); player = nullptr; }
    if (!player) return;

    const bool applyAlias = cfg.nickHiderEnabled && !cfg.nickHiderAlias.empty();
    if (applyAlias && g_nickHiderOriginalProfileName_121.empty()) {
        const std::string fromGetName = GetStablePlayerName(env, player);
        if (!fromGetName.empty() && fromGetName != cfg.nickHiderAlias)
            g_nickHiderOriginalProfileName_121 = fromGetName;
    }

    EnsureGameProfileCaches(env, player);
    if (!g_gameProfileClass_121 || !g_getGameProfile_121 || !g_gameProfileGetName_121 || !g_gameProfileNameField_121) {
        if (cfg.nickHiderEnabled && !g_loggedModernNickHiderProfileFailure_121) {
            g_loggedModernNickHiderProfileFailure_121 = true;
            Log(std::string("NickHider fallback: modern GameProfile methods unresolved")
                + " (class=" + (g_gameProfileClass_121 ? "yes" : "no")
                + " getProfile=" + (g_getGameProfile_121 ? "yes" : "no")
                + " getName=" + (g_gameProfileGetName_121 ? "yes" : "no")
                + " nameField=" + (g_gameProfileNameField_121 ? "yes" : "no") + ").");
        }
        if (!applyAlias) g_nickHiderOriginalProfileName_121.clear();
        g_nickHiderProfileAliasApplied_121 = applyAlias && !g_nickHiderOriginalProfileName_121.empty();
        env->DeleteLocalRef(player);
        return;
    }

    jobject profile = env->CallObjectMethod(player, g_getGameProfile_121);
    if (env->ExceptionCheck()) { env->ExceptionClear(); profile = nullptr; }
    if (!profile) {
        env->DeleteLocalRef(player);
        return;
    }

    jstring currentJava = (jstring)env->CallObjectMethod(profile, g_gameProfileGetName_121);
    if (env->ExceptionCheck()) { env->ExceptionClear(); currentJava = nullptr; }
    const std::string current = ReadModernNickHiderJavaString(env, currentJava);
    if (currentJava) env->DeleteLocalRef(currentJava);
    if (applyAlias && g_nickHiderOriginalProfileName_121.empty() && !current.empty() && current != cfg.nickHiderAlias)
        g_nickHiderOriginalProfileName_121 = current;

    const std::string desired = applyAlias ? cfg.nickHiderAlias : g_nickHiderOriginalProfileName_121;
    bool localChanged = false;
    if (!desired.empty() && current != desired)
        localChanged = SetModernNickHiderProfileName(env, profile, desired);
    else
        localChanged = !desired.empty();

    const std::string lookupName = !g_nickHiderOriginalProfileName_121.empty()
        ? g_nickHiderOriginalProfileName_121 : current;
    jobject tabOrLocalProfile = GetModernNickHiderTabProfile(env, lookupName, cfg);
    bool tabChanged = false;
    bool localConnChanged = false;
    if (tabOrLocalProfile && !desired.empty()) {
        // If tab profile is a different object from entity profile, mutate it too.
        if (env->IsSameObject(tabOrLocalProfile, profile) == JNI_TRUE) {
            localConnChanged = localChanged;
        } else {
            const bool changed = SetModernNickHiderProfileName(env, tabOrLocalProfile, desired);
            // Heuristic: connection.getLocalGameProfile() vs PlayerInfo.getProfile().
            if (g_connGetLocalGameProfile_121) localConnChanged = changed;
            tabChanged = changed;
        }
        env->DeleteLocalRef(tabOrLocalProfile);
    }

    // Also mutate connection localGameProfile explicitly when available.
    if (!desired.empty() && g_getConnectionMethod_121) {
        jobject connection = env->CallObjectMethod(g_mcInstance, g_getConnectionMethod_121);
        if (env->ExceptionCheck()) { env->ExceptionClear(); connection = nullptr; }
        if (connection) {
            EnsureModernNickHiderConnectionCaches(env, connection);
            if (g_connGetLocalGameProfile_121) {
                jobject localGp = env->CallObjectMethod(connection, g_connGetLocalGameProfile_121);
                if (env->ExceptionCheck()) { env->ExceptionClear(); localGp = nullptr; }
                if (localGp) {
                    if (env->IsSameObject(localGp, profile) != JNI_TRUE) {
                        if (SetModernNickHiderProfileName(env, localGp, desired))
                            localConnChanged = true;
                    }
                    env->DeleteLocalRef(localGp);
                }
            }
            env->DeleteLocalRef(connection);
        }
    }

    if (applyAlias && localChanged && !g_loggedModernNickHiderProfileReady_121) {
        g_loggedModernNickHiderProfileReady_121 = true;
        Log("NickHider fallback: modern local profile alias applied.");
    }
    if (applyAlias && tabChanged && !g_loggedModernNickHiderTabReady_121) {
        g_loggedModernNickHiderTabReady_121 = true;
        Log("NickHider fallback: modern tab PlayerInfo alias applied.");
    }
    if (applyAlias && localConnChanged && !g_loggedModernNickHiderLocalConnReady_121) {
        g_loggedModernNickHiderLocalConnReady_121 = true;
        Log("NickHider fallback: modern connection localGameProfile alias applied.");
    }
    if (!g_loggedModernNickHiderFallback_121) {
        g_loggedModernNickHiderFallback_121 = true;
        Log("NickHider: modern JNI fallback active (JVMTI local-variable rewrite unavailable).");
    }

    g_nickHiderProfileAliasApplied_121 = applyAlias;
    if (!applyAlias) g_nickHiderOriginalProfileName_121.clear();
    env->DeleteLocalRef(profile);
    env->DeleteLocalRef(player);
}

static std::string StripMinecraftFormattingCodes(const std::string& in) {
    std::string out;
    out.reserve(in.size());
    for (size_t i = 0; i < in.size(); i++) {
        unsigned char c = (unsigned char)in[i];
        if (c == 0xC2 && i + 2 < in.size() && (unsigned char)in[i + 1] == 0xA7) {
            i += 2;
            continue;
        }
        if (c == 0xA7) {
            if (i + 1 < in.size()) i++;
            continue;
        }
        out.push_back((char)c);
    }
    return out;
}

static bool LooksLikeFakePlayerLine(const std::string& rawName) {
    std::string name = lc::NormalizeNameSpaces(StripMinecraftFormattingCodes(rawName));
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

static std::string GetStablePlayerName(JNIEnv* env, jobject playerObj) {
    if (!env || !playerObj) return "";

    // Primary: Entity.getName() -> Text -> String
    std::string name;
    if (g_getName_121) {
        jobject textObj = env->CallObjectMethod(playerObj, g_getName_121);
        if (env->ExceptionCheck()) { env->ExceptionClear(); textObj = nullptr; }
        name = textObj ? CallTextToString(env, textObj) : "";
        if (textObj) env->DeleteLocalRef(textObj);
    }

    auto trim = [](std::string& s) {
        while (!s.empty() && (s.back() == ' ' || s.back() == '\t' || s.back() == '\r' || s.back() == '\n')) s.pop_back();
        size_t i = 0;
        while (i < s.size() && (s[i] == ' ' || s[i] == '\t' || s[i] == '\r' || s[i] == '\n')) i++;
        if (i > 0) s.erase(0, i);
    };
    trim(name);
    std::string cleanDisplay = lc::NormalizeNameSpaces(StripMinecraftFormattingCodes(name));

    // If display name looks sane, use it directly.
    if (!LooksLikeFakePlayerLine(cleanDisplay)) return cleanDisplay;

    EnsureGameProfileCaches(env, playerObj);
    if (!g_getGameProfile_121 || !g_gameProfileGetName_121) return "";

    jobject gp = env->CallObjectMethod(playerObj, g_getGameProfile_121);
    if (env->ExceptionCheck()) { env->ExceptionClear(); gp = nullptr; }
    if (!gp) return "";
    jstring js = (jstring)env->CallObjectMethod(gp, g_gameProfileGetName_121);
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

    // Last fallback: if cleaned display had useful content but profile name lookup failed,
    // keep the cleaned display rather than dropping everything.
    if (!cleanDisplay.empty() && !LooksLikeFakePlayerLine(cleanDisplay)) return cleanDisplay;
    return "";
}

// Overlay-only latency probe: reads the local PlayerInfo entry once per second.
// Runs on the JNI worker; no packet or game-state mutation.
static int UpdateOverlayPing121(JNIEnv* env) {
    static DWORD nextProbeMs = 0;
    const DWORD now = GetTickCount();
    if (now < nextProbeMs) return g_overlayPingMs;
    nextProbeMs = now + 1000;

    if (!env || !g_mcInstance || !g_playerField_121) {
        g_overlayPingMs = -1;
        return g_overlayPingMs;
    }
    if (env->PushLocalFrame(24) < 0) return g_overlayPingMs;

    if (!g_getConnectionMethod_121) {
        jclass mcCls = env->GetObjectClass(g_mcInstance);
        if (mcCls) {
            lc::EnsureMethodIDAnySig(env, mcCls, &g_getConnectionMethod_121,
                {"getConnection", "method_1558"}, {"()Lnet/minecraft/client/multiplayer/ClientPacketListener;", "()Lnet/minecraft/class_634;"});
            env->DeleteLocalRef(mcCls);
        }
    }
    if (!g_getConnectionMethod_121) {
        env->PopLocalFrame(nullptr);
        return g_overlayPingMs;
    }

    jobject connection = env->CallObjectMethod(g_mcInstance, g_getConnectionMethod_121);
    if (env->ExceptionCheck()) { env->ExceptionClear(); connection = nullptr; }
    if (!connection) {
        g_overlayPingMs = -1;
        env->PopLocalFrame(nullptr);
        return g_overlayPingMs;
    }
    EnsureModernNickHiderConnectionCaches(env, connection);
    if (!g_connGetPlayerInfoByName_121) {
        env->DeleteLocalRef(connection);
        env->PopLocalFrame(nullptr);
        return g_overlayPingMs;
    }

    jobject self = env->GetObjectField(g_mcInstance, g_playerField_121);
    if (env->ExceptionCheck()) { env->ExceptionClear(); self = nullptr; }
    if (!self) {
        g_overlayPingMs = -1;
        env->DeleteLocalRef(connection);
        env->PopLocalFrame(nullptr);
        return g_overlayPingMs;
    }
    const std::string stableName = GetStablePlayerName(env, self);
    env->DeleteLocalRef(self);
    std::vector<std::string> lookupNames;
    if (!stableName.empty()) lookupNames.push_back(stableName);
    {
        LockGuard lk(g_configMutex);
        if (g_config.nickHiderEnabled && !g_config.nickHiderAlias.empty() &&
            g_config.nickHiderAlias != stableName) {
            lookupNames.push_back(g_config.nickHiderAlias);
        }
    }
    if (lookupNames.empty()) {
        g_overlayPingMs = -1;
        env->DeleteLocalRef(connection);
        env->PopLocalFrame(nullptr);
        return g_overlayPingMs;
    }

    jobject info = nullptr;
    for (size_t i = 0; i < lookupNames.size() && !info; ++i) {
        jstring jname = env->NewStringUTF(lookupNames[i].c_str());
        info = jname
            ? env->CallObjectMethod(connection, g_connGetPlayerInfoByName_121, jname) : nullptr;
        if (env->ExceptionCheck()) { env->ExceptionClear(); info = nullptr; }
        if (jname) env->DeleteLocalRef(jname);
    }
    env->DeleteLocalRef(connection);
    if (!info) {
        env->PopLocalFrame(nullptr);
        return g_overlayPingMs;
    }

    jclass infoCls = env->GetObjectClass(info);
    if (infoCls && !g_playerInfoGetLatency_121) {
        lc::EnsureMethodID(env, infoCls, &g_playerInfoGetLatency_121, {"getLatency", "method_2959", "m_105295_"}, "()I");
    }
    if (infoCls) env->DeleteLocalRef(infoCls);

    if (g_playerInfoGetLatency_121) {
        jint ping = env->CallIntMethod(info, g_playerInfoGetLatency_121);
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

// HitResult / crosshair target caches (for lookingAtBlock)
static jfieldID g_crosshairTargetField_121 = nullptr; // MinecraftClient.<hitResult>
static jclass   g_hitResultClass_121 = nullptr;       // net.minecraft.class_239
static jclass   g_blockHitResultClass_121 = nullptr;  // net.minecraft.class_3965
static jclass   g_entityHitResultClass_121 = nullptr; // net.minecraft.class_3966

static void EnsureHitResultCaches(JNIEnv* env) {
    TRACE261_PATH("enter");
    bool ready = TRACE261_IF("prerequisitesMet", (env && g_gameClassLoader));
    if (!ready) return;
    if (!g_hitResultClass_121) {
        TRACE261_PATH("resolve-hitresult-class");
        const char* names[] = {
            "net.minecraft.class_239",
            "net.minecraft.world.phys.HitResult",
            "net.minecraft.util.hit.HitResult",
            nullptr
        };
        for (int i = 0; names[i] && !g_hitResultClass_121; i++) {
            jclass c = LoadClassWithLoader(env, g_gameClassLoader, names[i]);
            if (env->ExceptionCheck()) env->ExceptionClear();
            TRACE261_BRANCH("hitResultClassCandidateHit", c != nullptr);
            if (c) {
                g_hitResultClass_121 = (jclass)env->NewGlobalRef(c);
                TRACE261_VALUE("hitResultClassSource", names[i]);
                env->DeleteLocalRef(c);
            }
        }
    }
    if (!g_blockHitResultClass_121) {
        TRACE261_PATH("resolve-blockhitresult-class");
        // Yarn 1.21.x BlockHitResult is class_3965; deobf name included as fallback.
        const char* names[] = {
            "net.minecraft.class_3965",
            "net.minecraft.world.phys.BlockHitResult",
            "net.minecraft.util.hit.BlockHitResult",
            nullptr
        };
        for (int i = 0; names[i]; i++) {
            jclass c = LoadClassWithLoader(env, g_gameClassLoader, names[i]);
            if (env->ExceptionCheck()) env->ExceptionClear();
            TRACE261_BRANCH("blockHitResultClassCandidateHit", c != nullptr);
            if (c) {
                g_blockHitResultClass_121 = (jclass)env->NewGlobalRef(c);
                TRACE261_VALUE("blockHitResultClassSource", names[i]);
                env->DeleteLocalRef(c);
                break;
            }
        }
    }
    if (!g_entityHitResultClass_121) {
        TRACE261_PATH("resolve-entityhitresult-class");
        const char* names[] = {
            "net.minecraft.class_3966",
            "net.minecraft.world.phys.EntityHitResult",
            "net.minecraft.util.hit.EntityHitResult",
            nullptr
        };
        for (int i = 0; names[i]; i++) {
            jclass c = LoadClassWithLoader(env, g_gameClassLoader, names[i]);
            if (env->ExceptionCheck()) env->ExceptionClear();
            TRACE261_BRANCH("entityHitResultClassCandidateHit", c != nullptr);
            if (c) {
                g_entityHitResultClass_121 = (jclass)env->NewGlobalRef(c);
                TRACE261_VALUE("entityHitResultClassSource", names[i]);
                env->DeleteLocalRef(c);
                break;
            }
        }
    }
}

static jmethodID ResolveHitResultGetType(JNIEnv* env) {
    if (!env) return nullptr;
    if (g_hitResultGetType_121) return g_hitResultGetType_121;
    EnsureHitResultCaches(env);
    if (!g_hitResultClass_121) return nullptr;

    // Most stable route: HitResult.getType() : HitResult.Type (enum)
    // Try a few known signatures across mappings.
    const char* names[] = { "getType", "method_17783", "m_6662_", nullptr };
    const char* sigs[] = {
        "()Lnet/minecraft/class_239$class_240;",     // Yarn inner class name
        "()Lnet/minecraft/class_239$Type;",          // alternate inner name
        "()Lnet/minecraft/world/phys/HitResult$Type;", // Mojmap 1.20+
        "()Lnet/minecraft/util/hit/HitResult$Type;", // deobf
        "()Lnet/minecraft/client/renderer/HitResult$Type;", // older package
        nullptr
    };

    for (int ni = 0; names[ni]; ni++) {
        for (int si = 0; sigs[si]; si++) {
            jmethodID mid = env->GetMethodID(g_hitResultClass_121, names[ni], sigs[si]);
            if (env->ExceptionCheck()) { env->ExceptionClear(); mid = nullptr; }
            if (mid) { g_hitResultGetType_121 = mid; return mid; }
        }
    }
    return nullptr;
}

static int GetHitResultTypeOrdinal(JNIEnv* env, jobject hitObj) {
    if (!env || !hitObj) return -1;

    EnsureHitResultCaches(env);

    jmethodID mGetType = ResolveHitResultGetType(env);
    if (mGetType) {
        jobject typeObj = env->CallObjectMethod(hitObj, mGetType);
        if (env->ExceptionCheck()) { env->ExceptionClear(); typeObj = nullptr; }
        if (typeObj) {
            int ordinal = -1;
            jclass enumBase = env->FindClass("java/lang/Enum");
            jmethodID mOrdinal = enumBase ? env->GetMethodID(enumBase, "ordinal", "()I") : nullptr;
            jmethodID mName = enumBase ? env->GetMethodID(enumBase, "name", "()Ljava/lang/String;") : nullptr;
            if (env->ExceptionCheck()) { env->ExceptionClear(); mOrdinal = nullptr; mName = nullptr; }
            if (mOrdinal) {
                ordinal = env->CallIntMethod(typeObj, mOrdinal);
                if (env->ExceptionCheck()) { env->ExceptionClear(); ordinal = -1; }
            }
            if (ordinal < 0 && mName) {
                jstring nameStr = (jstring)env->CallObjectMethod(typeObj, mName);
                if (env->ExceptionCheck()) { env->ExceptionClear(); nameStr = nullptr; }
                if (nameStr) {
                    const char* chars = env->GetStringUTFChars(nameStr, nullptr);
                    if (chars) {
                        if (strcmp(chars, "MISS") == 0) ordinal = 0;
                        else if (strcmp(chars, "BLOCK") == 0) ordinal = 1;
                        else if (strcmp(chars, "ENTITY") == 0) ordinal = 2;
                        env->ReleaseStringUTFChars(nameStr, chars);
                    }
                    env->DeleteLocalRef(nameStr);
                }
            }
            if (enumBase) env->DeleteLocalRef(enumBase);
            env->DeleteLocalRef(typeObj);
            if (ordinal >= 0) return ordinal;
        }
    }

    if (g_entityHitResultClass_121 && env->IsInstanceOf(hitObj, g_entityHitResultClass_121)) {
        return 2; // ENTITY
    }

    return -1;
}

static void EnsureCrosshairTargetField(JNIEnv* env, jclass mcCls) {
    TRACE261_PATH("enter");
    bool prerequisites = TRACE261_IF("prerequisitesMet", (env && mcCls));
    TRACE261_BRANCH("alreadyResolved", g_crosshairTargetField_121 != nullptr);
    if (!prerequisites || g_crosshairTargetField_121) return;
    EnsureHitResultCaches(env);

    auto tryField = [&](const char* name, const char* sig) -> jfieldID {
        jfieldID f = env->GetFieldID(mcCls, name, sig);
        if (env->ExceptionCheck()) { env->ExceptionClear(); f = nullptr; }
        return f;
    };

    // Fast path for common Yarn field name.
    jfieldID fid = tryField("field_1765", "Lnet/minecraft/class_239;");
    TRACE261_BRANCH("crosshairFastYarnHit", fid != nullptr);
    if (!fid) fid = tryField("field_1765", "Lnet/minecraft/world/phys/HitResult;");
    TRACE261_BRANCH("crosshairFastMojmapHit", fid != nullptr);

    // Some runtimes keep a readable name; the descriptor is still the obf HitResult type.
    if (!fid) {
        TRACE261_PATH("crosshair-known-name-signature-scan");
        const char* names[] = { "hitResult", "crosshairTarget", "field_1765", "f_91077_", nullptr };
        const char* sigs[]  = {
            "Lnet/minecraft/world/phys/HitResult;",
            "Lnet/minecraft/class_239;",
            "Lnet/minecraft/util/hit/HitResult;",
            nullptr
        };
        for (int ni = 0; names[ni] && !fid; ni++) {
            for (int si = 0; sigs[si] && !fid; si++) {
                fid = tryField(names[ni], sigs[si]);
                TRACE261_BRANCH("crosshairKnownComboHit", fid != nullptr);
            }
        }
    }

    if (fid) g_crosshairTargetField_121 = fid;
    TRACE261_BRANCH("crosshairTargetResolved", g_crosshairTargetField_121 != nullptr);
}


static jmethodID FindZeroArgMethodReturningClass(JNIEnv* env, jclass owner, jclass expectedRetClass, const char* preferredName1, const char* preferredName2, const char* sig) {
    if (!owner || !expectedRetClass) return nullptr;

    if (preferredName1) {
        jmethodID mid = env->GetMethodID(owner, preferredName1, sig);
        if (!env->ExceptionCheck() && mid) return mid;
        env->ExceptionClear();
    }
    if (preferredName2) {
        jmethodID mid = env->GetMethodID(owner, preferredName2, sig);
        if (!env->ExceptionCheck() && mid) return mid;
        env->ExceptionClear();
    }

    // Reflection scan fallback: find a 0-arg method with the exact expected return type class.
    jclass cClass = env->FindClass("java/lang/Class");
    jmethodID mGetMethods = cClass ? env->GetMethodID(cClass, "getDeclaredMethods", "()[Ljava/lang/reflect/Method;") : nullptr;
    if (env->ExceptionCheck()) { env->ExceptionClear(); mGetMethods = nullptr; }

    jclass cMethod = env->FindClass("java/lang/reflect/Method");
    jmethodID mParams = cMethod ? env->GetMethodID(cMethod, "getParameterTypes", "()[Ljava/lang/Class;") : nullptr;
    jmethodID mRet    = cMethod ? env->GetMethodID(cMethod, "getReturnType", "()Ljava/lang/Class;") : nullptr;
    jmethodID mName   = cMethod ? env->GetMethodID(cMethod, "getName", "()Ljava/lang/String;") : nullptr;
    if (env->ExceptionCheck()) { env->ExceptionClear(); mParams = nullptr; mRet = nullptr; mName = nullptr; }

    if (!cClass || !cMethod || !mGetMethods || !mParams || !mRet || !mName) {
        env->ExceptionClear();
        if (cClass) env->DeleteLocalRef(cClass);
        if (cMethod) env->DeleteLocalRef(cMethod);
        return nullptr;
    }

    jobjectArray methods = (jobjectArray)env->CallObjectMethod(owner, mGetMethods);
    if (env->ExceptionCheck()) { env->ExceptionClear(); methods = nullptr; }
    if (!methods) {
        env->DeleteLocalRef(cClass);
        env->DeleteLocalRef(cMethod);
        return nullptr;
    }

    jsize mc = env->GetArrayLength(methods);
    for (int i = 0; i < mc; i++) {
        jobject m = env->GetObjectArrayElement(methods, i);
        if (!m) continue;
        jobjectArray params = (jobjectArray)env->CallObjectMethod(m, mParams);
        if (env->ExceptionCheck()) { env->ExceptionClear(); params = nullptr; }
        if (!params) { env->DeleteLocalRef(m); continue; }
        if (env->GetArrayLength(params) != 0) { env->DeleteLocalRef(params); env->DeleteLocalRef(m); continue; }
        env->DeleteLocalRef(params);

        jclass rt = (jclass)env->CallObjectMethod(m, mRet);
        if (env->ExceptionCheck()) { env->ExceptionClear(); rt = nullptr; }
        if (!rt) { env->DeleteLocalRef(m); continue; }
        
        bool match = env->IsSameObject(rt, expectedRetClass);
        env->DeleteLocalRef(rt);
        if (!match) { env->DeleteLocalRef(m); continue; }

        jstring jmn = (jstring)env->CallObjectMethod(m, mName);
        if (env->ExceptionCheck()) { env->ExceptionClear(); jmn = nullptr; }
        if (!jmn) { env->DeleteLocalRef(m); continue; }
        const char* cmn = env->GetStringUTFChars(jmn, nullptr);
        std::string name = cmn ? cmn : "";
        if (cmn) env->ReleaseStringUTFChars(jmn, cmn);
        env->DeleteLocalRef(jmn);

        // We found a method returning exactly the right class!
        // We still need its signature, since the return type might be obfuscated. 
        // Calling GetMethodID with the original sig might fail.
        // Wait, if we found it through reflection, we can just get the method ID by calling env->FromReflectedMethod(m)!
        jmethodID mid = env->FromReflectedMethod(m);
        env->DeleteLocalRef(m);
        if (mid) {
            env->DeleteLocalRef(methods);
            env->DeleteLocalRef(cClass);
            env->DeleteLocalRef(cMethod);
            return mid;
        }
    }

    env->DeleteLocalRef(methods);
    env->DeleteLocalRef(cClass);
    env->DeleteLocalRef(cMethod);
    return nullptr;
}

static jclass g_chestBlockEntityClasses[4] = { nullptr, nullptr, nullptr, nullptr };

static bool IsChestLikeToken(const std::string& valueLower) {
    return valueLower.find("chest") != std::string::npos
        || valueLower.find("barrel") != std::string::npos
        || valueLower.find("shulker") != std::string::npos;
}

static void EnsureChestStateDetectionCaches(JNIEnv* env, jobject be) {
    if (!env) return;
    const unsigned long long generation = CurrentMappingGeneration121();
    const bool probeBase = g_chestBaseStateMappingProbeGate121.Begin(generation);
    const bool probeEntity = be && g_chestStateMappingProbeGate121.Begin(generation);
    if (!probeBase && !probeEntity) return;

    if (!g_blockStateClass_121) {
        const char* stateNames[] = {
            "net.minecraft.class_2680",
            "net.minecraft.world.level.block.state.BlockState",
            "net.minecraft.block.BlockState",
            nullptr
        };
        for (int i = 0; stateNames[i] && !g_blockStateClass_121; i++) {
            jclass c = nullptr;
            if (g_gameClassLoader) c = LoadClassWithLoader(env, g_gameClassLoader, stateNames[i]);
            if (!c) {
                std::string alt = stateNames[i];
                std::replace(alt.begin(), alt.end(), '.', '/');
                c = env->FindClass(alt.c_str());
                if (env->ExceptionCheck()) { env->ExceptionClear(); c = nullptr; }
            }
            if (c) { g_blockStateClass_121 = (jclass)env->NewGlobalRef(c); env->DeleteLocalRef(c); }
        }
    }
    if (!g_blockClass_121) {
        const char* blockNames[] = {
            "net.minecraft.class_2248",
            "net.minecraft.world.level.block.Block",
            "net.minecraft.block.Block",
            nullptr
        };
        for (int i = 0; blockNames[i] && !g_blockClass_121; i++) {
            jclass c = nullptr;
            if (g_gameClassLoader) c = LoadClassWithLoader(env, g_gameClassLoader, blockNames[i]);
            if (!c) {
                std::string alt = blockNames[i];
                std::replace(alt.begin(), alt.end(), '.', '/');
                c = env->FindClass(alt.c_str());
                if (env->ExceptionCheck()) { env->ExceptionClear(); c = nullptr; }
            }
            if (c) { g_blockClass_121 = (jclass)env->NewGlobalRef(c); env->DeleteLocalRef(c); }
        }
    }

    if (be && !g_beGetCachedState_121) {
        jclass beCls = env->GetObjectClass(be);
        if (beCls) {
            lc::EnsureMethodIDAnySig(env, beCls, &g_beGetCachedState_121,
                {"getCachedState", "method_11010"}, {"()Lnet/minecraft/class_2680;", "()Lnet/minecraft/world/level/block/state/BlockState;", "()Lnet/minecraft/block/BlockState;"});
            if (!g_beGetCachedState_121 && g_blockStateClass_121) {
                g_beGetCachedState_121 = FindZeroArgMethodReturningClass(env, beCls, g_blockStateClass_121, nullptr, nullptr, "()Ljava/lang/Object;");
            }
            env->DeleteLocalRef(beCls);
        }
    }

    if (!g_stateGetBlock_121 && g_blockStateClass_121) {
        lc::EnsureMethodIDAnySig(env, g_blockStateClass_121, &g_stateGetBlock_121,
            {"getBlock", "method_26204"}, {"()Lnet/minecraft/class_2248;", "()Lnet/minecraft/world/level/block/Block;", "()Lnet/minecraft/block/Block;"});
        if (!g_stateGetBlock_121 && g_blockClass_121) {
            g_stateGetBlock_121 = FindZeroArgMethodReturningClass(env, g_blockStateClass_121, g_blockClass_121, nullptr, nullptr, "()Ljava/lang/Object;");
        }
    }

    if (!g_blockGetTranslationKey_121 && g_blockClass_121) {
        lc::EnsureMethodID(env, g_blockClass_121, &g_blockGetTranslationKey_121,
            {"getTranslationKey", "getDescriptionId", "method_9518"}, "()Ljava/lang/String;");
    }
}

static bool IsChestBlockEntity(JNIEnv* env, jobject be) {
    if (!env || !be) return false;
    
    static unsigned long long initGeneration = 0;
    static unsigned long long loggedGeneration = 0;
    const unsigned long long mappingGeneration = CurrentMappingGeneration121();
    if (initGeneration != mappingGeneration) {
        initGeneration = mappingGeneration;
        const char* yarn[] = { "net.minecraft.class_2595", "net.minecraft.class_2611", "net.minecraft.class_3719", "net.minecraft.class_2627" };
        const char* moj[]  = { "net.minecraft.world.level.block.entity.ChestBlockEntity", "net.minecraft.world.level.block.entity.EnderChestBlockEntity", "net.minecraft.world.level.block.entity.BarrelBlockEntity", "net.minecraft.world.level.block.entity.ShulkerBoxBlockEntity" };
        
        for (int i = 0; i < 4; i++) {
            jclass c = nullptr;
            if (g_gameClassLoader) c = LoadClassWithLoader(env, g_gameClassLoader, yarn[i]);
            if (!c) c = LoadClassWithLoader(env, g_gameClassLoader, moj[i]);
            if (!c) {
                std::string alt = yarn[i]; std::replace(alt.begin(), alt.end(), '.', '/');
                c = env->FindClass(alt.c_str());
                if (env->ExceptionCheck()) { env->ExceptionClear(); c = nullptr; }
            }
            if (!c) {
                std::string alt = moj[i]; std::replace(alt.begin(), alt.end(), '.', '/');
                c = env->FindClass(alt.c_str());
                if (env->ExceptionCheck()) { env->ExceptionClear(); c = nullptr; }
            }
            if (c) { g_chestBlockEntityClasses[i] = (jclass)env->NewGlobalRef(c); env->DeleteLocalRef(c); }
        }
        Log("IsChestBlockEntity init: classes loaded = " + std::to_string(g_chestBlockEntityClasses[0] ? 1 : 0) + "," + std::to_string(g_chestBlockEntityClasses[1] ? 1 : 0) + "," + std::to_string(g_chestBlockEntityClasses[2] ? 1 : 0) + "," + std::to_string(g_chestBlockEntityClasses[3] ? 1 : 0));
    }

    // Diagnostic: log BE class name on first call
    if (loggedGeneration != mappingGeneration) {
        loggedGeneration = mappingGeneration;
        jclass beCls = env->GetObjectClass(be);
        std::string beClsName = beCls ? GetClassNameFromClass(env, beCls) : "null";
        if (beCls) env->DeleteLocalRef(beCls);
        Log("IsChestBlockEntity first BE class: " + beClsName);
    }
    
    for (int i = 0; i < 4; i++) {
        if (g_chestBlockEntityClasses[i] && env->IsInstanceOf(be, g_chestBlockEntityClasses[i])) return true;
    }

    int resolvedTyped = 0;
    for (int i = 0; i < 4; i++) {
        if (g_chestBlockEntityClasses[i]) resolvedTyped++;
    }
    if (!lc::ChestEspNeedNameFallback(resolvedTyped, 4)) return false;

    // Fallback: detect chest-like block entities via BlockState -> Block translation key/class name.
    // This keeps Chest ESP resilient when class IDs shift across client remaps.
    EnsureChestStateDetectionCaches(env, be);
    if (g_beGetCachedState_121 && g_stateGetBlock_121) {
        jobject stateObj = env->CallObjectMethod(be, g_beGetCachedState_121);
        if (env->ExceptionCheck()) { env->ExceptionClear(); stateObj = nullptr; }
        if (stateObj) {
            jobject blockObj = env->CallObjectMethod(stateObj, g_stateGetBlock_121);
            if (env->ExceptionCheck()) { env->ExceptionClear(); blockObj = nullptr; }
            if (blockObj) {
                bool matched = false;

                if (g_blockGetTranslationKey_121) {
                    jstring jKey = (jstring)env->CallObjectMethod(blockObj, g_blockGetTranslationKey_121);
                    if (env->ExceptionCheck()) { env->ExceptionClear(); jKey = nullptr; }
                    if (jKey) {
                        const char* cKey = env->GetStringUTFChars(jKey, nullptr);
                        std::string key = cKey ? cKey : "";
                        if (cKey) env->ReleaseStringUTFChars(jKey, cKey);
                        env->DeleteLocalRef(jKey);
                        matched = IsChestLikeToken(ToLowerAscii(key));
                    }
                }

                if (!matched) {
                    jclass blkCls = env->GetObjectClass(blockObj);
                    if (!env->ExceptionCheck() && blkCls) {
                        std::string clsName = GetClassNameFromClass(env, blkCls);
                        matched = IsChestLikeToken(ToLowerAscii(clsName));
                        env->DeleteLocalRef(blkCls);
                    } else {
                        env->ExceptionClear();
                    }
                }

                env->DeleteLocalRef(blockObj);
                env->DeleteLocalRef(stateObj);
                if (matched) return true;
            } else {
                env->DeleteLocalRef(stateObj);
            }
        }
    }

    return false;
}

// Global cached player and its Reach attribute instance
static jobject g_cachedLocalPlayer = nullptr;
static jobject g_cachedReachAttrInst = nullptr;
static jobject g_cachedBlockReachAttrInst = nullptr;

static bool g_reachMethodsResolved = false;
static jmethodID g_dynGetAttributes = nullptr;   // class_1309 -> class_5131
static jmethodID g_dynGetCustomInstance = nullptr; // class_5131 (class_6880) -> class_1324
static jmethodID g_dynGetAttributeInstance = nullptr; // class_5131 (class_6880) -> class_1324 (fallback, e.g. method_55698)
static jmethodID g_dynRegistryEntryToString = nullptr; // class_6880 () -> String
static jmethodID g_dynRegistryEntryMatchesIdentifier = nullptr; // class_6880 (class_2960) -> boolean
static jmethodID g_dynSetBaseValue = nullptr;    // class_1324 (D)V
static jmethodID g_reachGetBaseValueMethod121 = nullptr;
static double s_reachOriginalBase121 = 3.0;
static bool s_reachApplied121 = false;
static jclass    g_identifierClass_121 = nullptr; // net.minecraft.class_2960 or net.minecraft.resources.ResourceLocation
static jmethodID g_identifierFromString_121 = nullptr; // Identifier.parse-like static method
static jobject   g_entityReachIdentifier_121 = nullptr; // minecraft:entity_interaction_range
static jobject   g_blockReachIdentifier_121 = nullptr; // minecraft:block_interaction_range

static jmethodID FindMethodBySignature(JNIEnv* env, jclass tgtCls, const std::string& retTypeStr, int paramCount, const std::string& p1TypeStr = "") {
    jclass cClass = env->FindClass("java/lang/Class");
    jclass cMethod = env->FindClass("java/lang/reflect/Method");
    jmethodID mGetMethods = env->GetMethodID(cClass, "getDeclaredMethods", "()[Ljava/lang/reflect/Method;");
    jmethodID mGetName = env->GetMethodID(cMethod, "getName", "()Ljava/lang/String;");
    jmethodID mGetRetType = env->GetMethodID(cMethod, "getReturnType", "()Ljava/lang/Class;");
    jmethodID mGetParamTypes = env->GetMethodID(cMethod, "getParameterTypes", "()[Ljava/lang/Class;");
    jmethodID mGetModifiers = env->GetMethodID(cMethod, "getModifiers", "()I");
    jmethodID mIsSynthetic = env->GetMethodID(cMethod, "isSynthetic", "()Z");
    if (env->ExceptionCheck()) env->ExceptionClear();

    jobjectArray methods = (jobjectArray)env->CallObjectMethod(tgtCls, mGetMethods);
    if (env->ExceptionCheck()) { env->ExceptionClear(); methods = nullptr; }
    if (!methods) {
        if (cMethod) env->DeleteLocalRef(cMethod);
        if (cClass) env->DeleteLocalRef(cClass);
        return nullptr;
    }
    
    jsize count = env->GetArrayLength(methods);
    jmethodID found = nullptr;
    
    for (int i=0; i<count; ++i) {
        jobject m = env->GetObjectArrayElement(methods, i);
        if (!m) continue;

        if (mIsSynthetic) {
            jboolean isSynth = env->CallBooleanMethod(m, mIsSynthetic);
            if (env->ExceptionCheck()) { env->ExceptionClear(); isSynth = JNI_FALSE; }
            if (isSynth) {
                env->DeleteLocalRef(m);
                continue;
            }
        }

        if (mGetModifiers) {
            jint mods = env->CallIntMethod(m, mGetModifiers);
            if (env->ExceptionCheck()) { env->ExceptionClear(); mods = 0; }
            // 0x00000008 is Modifier.STATIC in Java; instance methods only
            if (mods & 0x00000008) {
                env->DeleteLocalRef(m);
                continue;
            }
        }

        jstring nameStr = (jstring)env->CallObjectMethod(m, mGetName);
        if (env->ExceptionCheck()) { env->ExceptionClear(); nameStr = nullptr; }
        if (!nameStr) {
            env->DeleteLocalRef(m);
            continue;
        }
        const char* nameC = env->GetStringUTFChars(nameStr, nullptr);
        std::string methodName = nameC ? nameC : "";
        if (nameC) env->ReleaseStringUTFChars(nameStr, nameC);
        env->DeleteLocalRef(nameStr);

        // Filter synthetic, lambda, and compiler bridge methods ($ / lambda$ / access$)
        if (methodName.find('$') != std::string::npos ||
            methodName.rfind("lambda", 0) == 0 ||
            methodName.rfind("access$", 0) == 0) {
            env->DeleteLocalRef(m);
            continue;
        }

        jclass rType = (jclass)env->CallObjectMethod(m, mGetRetType);
        if (env->ExceptionCheck()) { env->ExceptionClear(); rType = nullptr; }
        jobjectArray pTypes = (jobjectArray)env->CallObjectMethod(m, mGetParamTypes);
        if (env->ExceptionCheck()) { env->ExceptionClear(); pTypes = nullptr; }
        jsize pCount = pTypes ? env->GetArrayLength(pTypes) : 0;
        
        if (pCount == paramCount) {
            std::string rName = rType ? GetClassNameFromClass(env, rType) : "";
            if (rName == retTypeStr || (retTypeStr == "V" && rName == "void") || (retTypeStr == "D" && rName == "double") || (retTypeStr == "Z" && rName == "boolean")) {
                bool pMatch = true;
                if (paramCount == 1 && !p1TypeStr.empty() && pTypes) {
                    jclass p1Cls = (jclass)env->GetObjectArrayElement(pTypes, 0);
                    if (env->ExceptionCheck()) { env->ExceptionClear(); p1Cls = nullptr; }
                    std::string p1Name = p1Cls ? GetClassNameFromClass(env, p1Cls) : "";
                    if (p1Name != p1TypeStr && !(p1TypeStr == "D" && p1Name == "double")) {
                        pMatch = false;
                    }
                    if (p1Cls) env->DeleteLocalRef(p1Cls);
                }
                if (pMatch) {
                    std::string sig = "(";
                    if (paramCount == 1 && p1TypeStr == "D") sig += "D";
                    else if (paramCount == 1) {
                        std::string fixedP = p1TypeStr;
                        for(size_t pos=0; pos<fixedP.length(); pos++) { if (fixedP[pos] == '.') fixedP[pos] = '/'; }
                        sig += "L" + fixedP + ";";
                    }
                    sig += ")";
                    
                    if (retTypeStr == "V") sig += "V";
                    else if (retTypeStr == "D") sig += "D";
                    else if (retTypeStr == "Z") sig += "Z";
                    else {
                        std::string fixedR = retTypeStr;
                        for(size_t pos=0; pos<fixedR.length(); pos++) { if (fixedR[pos] == '.') fixedR[pos] = '/'; }
                        sig += "L" + fixedR + ";";
                    }
                    
                    found = env->GetMethodID(tgtCls, methodName.c_str(), sig.c_str());
                    if (env->ExceptionCheck()) { env->ExceptionClear(); found = nullptr; }
                    
                    if (found) Log("FindMethodBySignature: Found " + methodName + sig);
                }
            }
        }
        if (rType) env->DeleteLocalRef(rType);
        if (pTypes) env->DeleteLocalRef(pTypes);
        env->DeleteLocalRef(m);
        if (found) break;
    }
    env->DeleteLocalRef(methods);
    env->DeleteLocalRef(cMethod);
    env->DeleteLocalRef(cClass);
    return found;
}

static void EnsureClosestPlayerCaches(JNIEnv* env);
static void DiscoverWorldPlayersListField(JNIEnv* env, jobject worldObj);
static void UpdateKillAura(JNIEnv* env, const Config& cfg);
static bool AreNametagSuppressionCoreMappingsReady121();
static bool AreNametagSuppressionRestoreMappingsReady121();
static void LogNametagSuppressionMissingMappings121(JNIEnv* env, jobject worldObj);
static void ResetNametagSuppressionCaches121(JNIEnv* env, const char* reason);
static void ResetAutoTotemCaches(JNIEnv* env);
static void ResetAutoRodSharedMappings121(JNIEnv* env);
static void ResetRefillModernCaches(JNIEnv* env);
static bool ResetModernJniRuntimeCaches121(JNIEnv* env, const char* reason);
static void ResetBetaModuleCaches121(JNIEnv* env);
static bool TrackSuppressionWorldContext121(JNIEnv* env, jobject worldObj);
static bool WorldTransitionRequiresWorld();
static bool ScheduleWorldTransition(JNIEnv* env, const char* reason);
static bool TryCompleteWorldTransition(JNIEnv* env, bool inWorldNow);
static bool EnsureNametagSuppressionTeamMappings121(JNIEnv* env, jobject worldObj);
static jobject GetScoreboard121(JNIEnv* env, jobject worldObj);
static jobject EnsureNametagHideTeam121(JNIEnv* env, jobject scoreboardObj);
static bool ApplyVanillaNametagSuppression121(JNIEnv* env, jobject scoreboardObj, jobject hideTeamObj, const std::string& playerName);
static void RestoreVanillaNametagSuppression121(JNIEnv* env, jobject scoreboardObj);
static std::string GetScoreboardHolderName(JNIEnv* env, jobject entityObj);
static std::string GetStablePlayerName(JNIEnv* env, jobject playerObj);

static std::string NormalizeReachKey(const std::string& raw) {
    std::string out;
    out.reserve(raw.size());
    for (char ch : raw) {
        if (std::isalnum((unsigned char)ch)) out.push_back((char)std::tolower((unsigned char)ch));
    }
    return out;
}

static int ScoreEntityReachKey(const std::string& raw) {
    std::string normalized = NormalizeReachKey(raw);
    if (normalized.find("entityinteractionrange") != std::string::npos) return 220;
    if (normalized.find("playerentityinteractionrange") != std::string::npos) return 220;
    if (normalized.find("attackrange") != std::string::npos) return 140;
    if (normalized.find("interactionrange") != std::string::npos && normalized.find("entity") != std::string::npos) return 100;
    return -1;
}

static int ScoreBlockReachKey(const std::string& raw) {
    std::string normalized = NormalizeReachKey(raw);
    if (normalized.find("blockinteractionrange") != std::string::npos) return 220;
    if (normalized.find("playerblockinteractionrange") != std::string::npos) return 220;
    return -1;
}

static std::string SafeObjectToString(JNIEnv* env, jobject obj) {
    if (!env || !obj) return "";
    jclass objCls = env->FindClass("java/lang/Object");
    if (env->ExceptionCheck()) { env->ExceptionClear(); objCls = nullptr; }
    if (!objCls) return "";

    jmethodID mToStr = env->GetMethodID(objCls, "toString", "()Ljava/lang/String;");
    if (env->ExceptionCheck()) { env->ExceptionClear(); mToStr = nullptr; }
    if (!mToStr) {
        env->DeleteLocalRef(objCls);
        return "";
    }

    jstring js = (jstring)env->CallObjectMethod(obj, mToStr);
    if (env->ExceptionCheck()) { env->ExceptionClear(); js = nullptr; }
    std::string out;
    if (js) {
        const char* cstr = env->GetStringUTFChars(js, nullptr);
        out = cstr ? cstr : "";
        if (cstr) env->ReleaseStringUTFChars(js, cstr);
        env->DeleteLocalRef(js);
    }
    env->DeleteLocalRef(objCls);
    return out;
}

static void EnsureReachIdentifiers(JNIEnv* env) {
    if (!env || !g_gameClassLoader) return;

    if (!g_identifierClass_121) {
        const char* idClassNames[] = {
            "net.minecraft.resources.Identifier",
            "net.minecraft.resources.ResourceLocation",
            "net.minecraft.class_2960",
            nullptr
        };
        for (int i = 0; idClassNames[i] && !g_identifierClass_121; i++) {
            jclass idCls = LoadClassWithLoader(env, g_gameClassLoader, idClassNames[i]);
            if (!idCls) {
                std::string slashName = idClassNames[i];
                for (char& c : slashName) if (c == '.') c = '/';
                idCls = env->FindClass(slashName.c_str());
                if (env->ExceptionCheck()) { env->ExceptionClear(); idCls = nullptr; }
            }
            if (idCls) {
                g_identifierClass_121 = (jclass)env->NewGlobalRef(idCls);
                env->DeleteLocalRef(idCls);
            }
        }
    }
    if (!g_identifierClass_121) return;

    if (!g_identifierFromString_121) {
        const char* names[] = {
            "parse", "tryParse", "fromNamespaceAndPath",
            "method_60656", "method_12829", "method_60654",
            "method_45136", "method_45138", "method_48331",
            "a", "b", "c", "e", "f", "g",
            nullptr
        };

        const char* sigs[] = {
            "(Ljava/lang/String;)Lnet/minecraft/resources/Identifier;",
            "(Ljava/lang/String;)Lnet/minecraft/resources/ResourceLocation;",
            "(Ljava/lang/String;)Lnet/minecraft/class_2960;",
            nullptr
        };

        for (int i = 0; names[i] && !g_identifierFromString_121; ++i) {
            for (int s = 0; sigs[s] && !g_identifierFromString_121; ++s) {
                jmethodID mid = env->GetStaticMethodID(g_identifierClass_121, names[i], sigs[s]);
                if (env->ExceptionCheck()) { env->ExceptionClear(); mid = nullptr; }
                if (!mid) continue;

                jstring js = env->NewStringUTF("minecraft:entity_interaction_range");
                jobject testId = env->CallStaticObjectMethod(g_identifierClass_121, mid, js);
                if (env->ExceptionCheck()) { env->ExceptionClear(); testId = nullptr; }
                env->DeleteLocalRef(js);
                if (!testId) continue;

                std::string parsed = SafeObjectToString(env, testId);
                env->DeleteLocalRef(testId);
                if (ScoreEntityReachKey(parsed) >= 0) {
                    g_identifierFromString_121 = mid;
                    Log("EnsureReachIdentifiers: selected parser " + std::string(names[i]) + " -> " + parsed);
                    break;
                }
            }
        }

        if (!g_identifierFromString_121) Log("EnsureReachIdentifiers: FAILED to resolve Identifier parse method.");
    }
    if (!g_identifierFromString_121) return;

    auto makeId = [&](const char* value) -> jobject {
        jstring js = env->NewStringUTF(value);
        jobject idObj = env->CallStaticObjectMethod(g_identifierClass_121, g_identifierFromString_121, js);
        if (env->ExceptionCheck()) { env->ExceptionClear(); idObj = nullptr; }
        env->DeleteLocalRef(js);
        return idObj;
    };

    if (!g_entityReachIdentifier_121) {
        jobject id = makeId("minecraft:entity_interaction_range");
        if (!id) id = makeId("minecraft:player.entity_interaction_range");
        if (!id) id = makeId("entity_interaction_range");
        if (!id) id = makeId("player.entity_interaction_range");
        if (id) {
            Log("EnsureReachIdentifiers: entity identifier = " + SafeObjectToString(env, id));
            g_entityReachIdentifier_121 = env->NewGlobalRef(id);
            env->DeleteLocalRef(id);
        } else {
            Log("EnsureReachIdentifiers: FAILED to create entity reach identifier.");
        }
    }

    if (!g_blockReachIdentifier_121) {
        jobject id = makeId("minecraft:block_interaction_range");
        if (!id) id = makeId("minecraft:player.block_interaction_range");
        if (!id) id = makeId("block_interaction_range");
        if (!id) id = makeId("player.block_interaction_range");
        if (id) {
            Log("EnsureReachIdentifiers: block identifier = " + SafeObjectToString(env, id));
            g_blockReachIdentifier_121 = env->NewGlobalRef(id);
            env->DeleteLocalRef(id);
        } else {
            Log("EnsureReachIdentifiers: FAILED to create block reach identifier.");
        }
    }
}

static jobject CallReachAttributeLookup(JNIEnv* env, jobject attrCont, jobject registryEntry) {
    if (!env || !attrCont || !registryEntry) return nullptr;

    jobject inst = nullptr;
    if (g_dynGetCustomInstance) {
        inst = env->CallObjectMethod(attrCont, g_dynGetCustomInstance, registryEntry);
        if (env->ExceptionCheck()) { env->ExceptionClear(); inst = nullptr; }
    }

    if (!inst && g_dynGetAttributeInstance && g_dynGetAttributeInstance != g_dynGetCustomInstance) {
        inst = env->CallObjectMethod(attrCont, g_dynGetAttributeInstance, registryEntry);
        if (env->ExceptionCheck()) { env->ExceptionClear(); inst = nullptr; }
    }

    return inst;
}

static void TryResolveReachAttributesFromRegistry(JNIEnv* env, jobject attrCont, jobject* outEntityInst, jobject* outBlockInst) {
    if (outEntityInst) *outEntityInst = nullptr;
    if (outBlockInst) *outBlockInst = nullptr;
    if (!env || !attrCont || !g_gameClassLoader || (!g_dynGetCustomInstance && !g_dynGetAttributeInstance)) return;
    EnsureReachIdentifiers(env);

    jclass attrsCls = nullptr;
    const char* attrsNames[] = { "net.minecraft.world.entity.ai.attributes.Attributes", "net.minecraft.class_5134", nullptr };
    for (int i = 0; attrsNames[i] && !attrsCls; i++) {
        attrsCls = LoadClassWithLoader(env, g_gameClassLoader, attrsNames[i]);
        if (env->ExceptionCheck()) { env->ExceptionClear(); attrsCls = nullptr; }
    }
    if (!attrsCls) return;

    jclass objCls = env->FindClass("java/lang/Object");
    if (env->ExceptionCheck()) { env->ExceptionClear(); objCls = nullptr; }
    if (!objCls) {
        env->DeleteLocalRef(attrsCls);
        return;
    }

    jmethodID mToStr = env->GetMethodID(objCls, "toString", "()Ljava/lang/String;");
    if (env->ExceptionCheck()) { env->ExceptionClear(); mToStr = nullptr; }
    if (!mToStr) {
        env->DeleteLocalRef(objCls);
        env->DeleteLocalRef(attrsCls);
        return;
    }

    jobject bestEntityInst = nullptr;
    int bestEntityScore = -1;
    std::string bestEntityLabel;

    jobject bestBlockInst = nullptr;
    int bestBlockScore = -1;
    std::string bestBlockLabel;

    std::vector<std::string> sampledLabels;

    jclass cClass = env->FindClass("java/lang/Class");
    jclass cField = env->FindClass("java/lang/reflect/Field");
    jclass cMod = env->FindClass("java/lang/reflect/Modifier");
    jmethodID mGetFields = cClass ? env->GetMethodID(cClass, "getDeclaredFields", "()[Ljava/lang/reflect/Field;") : nullptr;
    jmethodID mFType = cField ? env->GetMethodID(cField, "getType", "()Ljava/lang/Class;") : nullptr;
    jmethodID mFMod = cField ? env->GetMethodID(cField, "getModifiers", "()I") : nullptr;
    jmethodID mFGet = cField ? env->GetMethodID(cField, "get", "(Ljava/lang/Object;)Ljava/lang/Object;") : nullptr;
    jmethodID mIsStatic = cMod ? env->GetStaticMethodID(cMod, "isStatic", "(I)Z") : nullptr;
    if (env->ExceptionCheck()) {
        env->ExceptionClear();
        mGetFields = mFType = mFMod = mFGet = mIsStatic = nullptr;
    }

    jobjectArray fields = nullptr;
    jclass regEntryCls = nullptr;
    int scannedFields = 0;
    int scannedEntries = 0;
    if (mGetFields && mFType && mFMod && mFGet && mIsStatic) {
        fields = (jobjectArray)env->CallObjectMethod(attrsCls, mGetFields);
        if (env->ExceptionCheck()) { env->ExceptionClear(); fields = nullptr; }
        const char* regEntryNames[] = { "net.minecraft.core.Holder", "net.minecraft.class_6880", nullptr };
        for (int i = 0; regEntryNames[i] && !regEntryCls; i++) {
            regEntryCls = LoadClassWithLoader(env, g_gameClassLoader, regEntryNames[i]);
            if (env->ExceptionCheck()) { env->ExceptionClear(); regEntryCls = nullptr; }
        }
        if (fields && regEntryCls) {
            jsize fc = env->GetArrayLength(fields);
            for (int i = 0; i < fc; ++i) {
                jobject fld = env->GetObjectArrayElement(fields, i);
                if (!fld) continue;
                ++scannedFields;

                jint mod = env->CallIntMethod(fld, mFMod);
                if (env->ExceptionCheck()) { env->ExceptionClear(); env->DeleteLocalRef(fld); continue; }
                bool isStatic = (env->CallStaticBooleanMethod(cMod, mIsStatic, mod) == JNI_TRUE);
                if (env->ExceptionCheck()) { env->ExceptionClear(); env->DeleteLocalRef(fld); continue; }
                if (!isStatic) { env->DeleteLocalRef(fld); continue; }

                jclass ft = (jclass)env->CallObjectMethod(fld, mFType);
                if (env->ExceptionCheck()) { env->ExceptionClear(); ft = nullptr; }
                bool isRegistryEntry = (ft && env->IsAssignableFrom(ft, regEntryCls));
                if (ft) env->DeleteLocalRef(ft);
                if (!isRegistryEntry) { env->DeleteLocalRef(fld); continue; }

                jobject registryEntry = env->CallObjectMethod(fld, mFGet, nullptr);
                if (env->ExceptionCheck()) { env->ExceptionClear(); registryEntry = nullptr; }
                if (!registryEntry) { env->DeleteLocalRef(fld); continue; }
                ++scannedEntries;

                bool isEntityReachEntry = false;
                bool isBlockReachEntry = false;
                if (g_dynRegistryEntryMatchesIdentifier) {
                    if (g_entityReachIdentifier_121) {
                        isEntityReachEntry = (env->CallBooleanMethod(registryEntry, g_dynRegistryEntryMatchesIdentifier, g_entityReachIdentifier_121) == JNI_TRUE);
                        if (env->ExceptionCheck()) { env->ExceptionClear(); isEntityReachEntry = false; }
                    }
                    if (g_blockReachIdentifier_121) {
                        isBlockReachEntry = (env->CallBooleanMethod(registryEntry, g_dynRegistryEntryMatchesIdentifier, g_blockReachIdentifier_121) == JNI_TRUE);
                        if (env->ExceptionCheck()) { env->ExceptionClear(); isBlockReachEntry = false; }
                    }
                }

                if (isEntityReachEntry) {
                    jobject inst = CallReachAttributeLookup(env, attrCont, registryEntry);
                    if (inst) {
                        if (bestEntityInst) env->DeleteLocalRef(bestEntityInst);
                        bestEntityInst = inst;
                        bestEntityScore = 1000;
                        bestEntityLabel = "identifier:entity_interaction_range";
                    }
                    env->DeleteLocalRef(registryEntry);
                    env->DeleteLocalRef(fld);
                    continue;
                }

                if (isBlockReachEntry) {
                    jobject inst = CallReachAttributeLookup(env, attrCont, registryEntry);
                    if (inst) {
                        if (bestBlockInst) env->DeleteLocalRef(bestBlockInst);
                        bestBlockInst = inst;
                        bestBlockScore = 1000;
                        bestBlockLabel = "identifier:block_interaction_range";
                    }
                    env->DeleteLocalRef(registryEntry);
                    env->DeleteLocalRef(fld);
                    continue;
                }

                std::string entryKey;
                if (g_dynRegistryEntryToString) {
                    jstring jsKey = (jstring)env->CallObjectMethod(registryEntry, g_dynRegistryEntryToString);
                    if (!env->ExceptionCheck() && jsKey) {
                        const char* cstr = env->GetStringUTFChars(jsKey, nullptr);
                        entryKey = cstr ? cstr : "";
                        if (cstr) env->ReleaseStringUTFChars(jsKey, cstr);
                        env->DeleteLocalRef(jsKey);
                    } else {
                        env->ExceptionClear();
                    }
                }

                std::string lookupLabel = entryKey;
                if (lookupLabel.empty()) {
                    jstring jsEntry = (jstring)env->CallObjectMethod(registryEntry, mToStr);
                    if (!env->ExceptionCheck() && jsEntry) {
                        const char* cstr = env->GetStringUTFChars(jsEntry, nullptr);
                        lookupLabel = cstr ? cstr : "";
                        if (cstr) env->ReleaseStringUTFChars(jsEntry, cstr);
                        env->DeleteLocalRef(jsEntry);
                    } else {
                        env->ExceptionClear();
                    }
                }

                jobject instCandidate = nullptr;
                std::string instanceLabel;
                if (lookupLabel.empty()) {
                    instCandidate = CallReachAttributeLookup(env, attrCont, registryEntry);
                    if (instCandidate) instanceLabel = SafeObjectToString(env, instCandidate);
                }

                if (!lookupLabel.empty() && sampledLabels.size() < 16) sampledLabels.push_back(lookupLabel);
                if (!instanceLabel.empty() && sampledLabels.size() < 16) sampledLabels.push_back("inst:" + instanceLabel);

                int eScore = ScoreEntityReachKey(lookupLabel);
                if (eScore < 0 && !instanceLabel.empty()) eScore = ScoreEntityReachKey(instanceLabel);

                int bScore = ScoreBlockReachKey(lookupLabel);
                if (bScore < 0 && !instanceLabel.empty()) bScore = ScoreBlockReachKey(instanceLabel);

                if (eScore >= 0) {
                    jobject inst = instCandidate;
                    if (!inst) {
                        inst = CallReachAttributeLookup(env, attrCont, registryEntry);
                    }
                    if (inst && eScore > bestEntityScore) {
                        if (bestEntityInst) env->DeleteLocalRef(bestEntityInst);
                        bestEntityInst = inst;
                        bestEntityScore = eScore;
                        bestEntityLabel = !lookupLabel.empty() ? lookupLabel : instanceLabel;
                    } else if (inst) {
                        env->DeleteLocalRef(inst);
                    }
                    instCandidate = nullptr;
                } else if (bScore >= 0) {
                    jobject inst = instCandidate;
                    if (!inst) {
                        inst = CallReachAttributeLookup(env, attrCont, registryEntry);
                    }
                    if (inst && bScore > bestBlockScore) {
                        if (bestBlockInst) env->DeleteLocalRef(bestBlockInst);
                        bestBlockInst = inst;
                        bestBlockScore = bScore;
                        bestBlockLabel = !lookupLabel.empty() ? lookupLabel : instanceLabel;
                    } else if (inst) {
                        env->DeleteLocalRef(inst);
                    }
                    instCandidate = nullptr;
                }

                if (instCandidate) env->DeleteLocalRef(instCandidate);
                env->DeleteLocalRef(registryEntry);
                env->DeleteLocalRef(fld);
            }
        }
    }

    if (bestEntityInst && bestEntityScore >= 0) {
        // Log on change, not once: a server switch re-resolves and may pick a
        // different attribute or label, and that change is the diagnostic.
        // The score is a deterministic function of the label, so an unchanged
        // selection logs exactly once.
        static bool s_haveLoggedEntityReach121 = false;
        static int s_loggedEntityScore121 = -1;
        static std::string s_loggedEntityLabel121;
        if (!s_haveLoggedEntityReach121 || bestEntityScore != s_loggedEntityScore121 || bestEntityLabel != s_loggedEntityLabel121) {
            s_haveLoggedEntityReach121 = true;
            s_loggedEntityScore121 = bestEntityScore;
            s_loggedEntityLabel121 = bestEntityLabel;
            Log("UpdateReach: Registry-selected entity reach attribute (" + std::to_string(bestEntityScore) + "): " + bestEntityLabel);
        }
        if (outEntityInst) *outEntityInst = bestEntityInst;
        else env->DeleteLocalRef(bestEntityInst);
    } else if (bestEntityInst) {
        env->DeleteLocalRef(bestEntityInst);
    }

    if (bestBlockInst && bestBlockScore >= 0) {
        static bool s_haveLoggedBlockReach121 = false;
        static int s_loggedBlockScore121 = -1;
        static std::string s_loggedBlockLabel121;
        if (!s_haveLoggedBlockReach121 || bestBlockScore != s_loggedBlockScore121 || bestBlockLabel != s_loggedBlockLabel121) {
            s_haveLoggedBlockReach121 = true;
            s_loggedBlockScore121 = bestBlockScore;
            s_loggedBlockLabel121 = bestBlockLabel;
            Log("UpdateReach: Registry-selected block reach attribute (" + std::to_string(bestBlockScore) + "): " + bestBlockLabel);
        }
        if (outBlockInst) *outBlockInst = bestBlockInst;
        else env->DeleteLocalRef(bestBlockInst);
    } else if (bestBlockInst) {
        env->DeleteLocalRef(bestBlockInst);
    }

    if (!bestEntityInst && !sampledLabels.empty()) {
        // Compare the label list, not the joined string: the join is only
        // built when the scan actually picked different entries.
        static bool s_haveLoggedRegistryScan121 = false;
        static std::vector<std::string> s_loggedSampledLabels121;
        if (!s_haveLoggedRegistryScan121 || sampledLabels != s_loggedSampledLabels121) {
            s_haveLoggedRegistryScan121 = true;
            s_loggedSampledLabels121 = sampledLabels;
            std::string joined = sampledLabels[0];
            for (size_t i = 1; i < sampledLabels.size(); ++i) joined += " | " + sampledLabels[i];
            Log("UpdateReach: Registry entries scanned (entity reach not found): " + joined);
        }
    }

    if (!bestEntityInst) {
        static bool s_haveLoggedScanSummary121 = false;
        static int s_loggedScannedFields121 = -1;
        static int s_loggedScannedEntries121 = -1;
        if (!s_haveLoggedScanSummary121 || scannedFields != s_loggedScannedFields121 || scannedEntries != s_loggedScannedEntries121) {
            s_haveLoggedScanSummary121 = true;
            s_loggedScannedFields121 = scannedFields;
            s_loggedScannedEntries121 = scannedEntries;
            Log("UpdateReach: scanned " + std::to_string(scannedFields) + " fields, " + std::to_string(scannedEntries) + " registry entries.");
        }
    }

    if (regEntryCls) env->DeleteLocalRef(regEntryCls);
    if (fields) env->DeleteLocalRef(fields);
    if (cMod) env->DeleteLocalRef(cMod);
    if (cField) env->DeleteLocalRef(cField);
    if (cClass) env->DeleteLocalRef(cClass);
    env->DeleteLocalRef(objCls);
    env->DeleteLocalRef(attrsCls);
}

static void EnsureReachJni(JNIEnv* env) {
    if (g_reachJniInit) return;
    g_reachJniInit = true;

    Log("EnsureReachJni: Resolving dynamic Reach methods");
    if (!g_gameClassLoader) return;

    // 1. LivingEntity -> getAttributes
    const char* livingEntNames[] = { "net.minecraft.world.entity.LivingEntity", "net.minecraft.class_1309", nullptr };
    jclass livingEntCls = nullptr;
    for (int i = 0; livingEntNames[i] && !livingEntCls; i++) {
        livingEntCls = LoadClassWithLoader(env, g_gameClassLoader, livingEntNames[i]);
        if (env->ExceptionCheck()) { env->ExceptionClear(); livingEntCls = nullptr; }
    }
    if (livingEntCls) {
        lc::EnsureMethodIDAnySig(env, livingEntCls, &g_dynGetAttributes,
            {"getAttributes", "method_26827"}, {"()Lnet/minecraft/world/entity/ai/attributes/AttributeMap;", "()Lnet/minecraft/class_5131;"});
        if (!g_dynGetAttributes) g_dynGetAttributes = FindMethodBySignature(env, livingEntCls, "net.minecraft.world.entity.ai.attributes.AttributeMap", 0);
        if (!g_dynGetAttributes) g_dynGetAttributes = FindMethodBySignature(env, livingEntCls, "net.minecraft.class_5131", 0);
        env->DeleteLocalRef(livingEntCls);
        if (!g_dynGetAttributes) Log("EnsureReachJni: FAILED to find getAttributes");
    }

    // 2. AttributeMap -> getInstance(Holder) / getCustomInstance(RegistryEntry)
    const char* attrContNames[] = { "net.minecraft.world.entity.ai.attributes.AttributeMap", "net.minecraft.class_5131", nullptr };
    jclass attrContCls = nullptr;
    for (int i = 0; attrContNames[i] && !attrContCls; i++) {
        attrContCls = LoadClassWithLoader(env, g_gameClassLoader, attrContNames[i]);
        if (env->ExceptionCheck()) { env->ExceptionClear(); attrContCls = nullptr; }
    }
    if (attrContCls) {
        const char* getterNames[] = { "getInstance", "getCustomInstance", "method_55698", "method_26841", "getAttributeInstance", "getValue", nullptr };
        const char* getterSigs[] = {
            "(Lnet/minecraft/core/Holder;)Lnet/minecraft/world/entity/ai/attributes/AttributeInstance;",
            "(Lnet/minecraft/class_6880;)Lnet/minecraft/class_1324;",
            nullptr
        };
        for (int ni = 0; getterNames[ni] && !g_dynGetCustomInstance; ni++) {
            for (int si = 0; getterSigs[si] && !g_dynGetCustomInstance; si++) {
                g_dynGetCustomInstance = env->GetMethodID(attrContCls, getterNames[ni], getterSigs[si]);
                if (env->ExceptionCheck()) { env->ExceptionClear(); g_dynGetCustomInstance = nullptr; }
                if (g_dynGetCustomInstance) {
                    Log(std::string("EnsureReachJni: Resolved attribute getter: ") + getterNames[ni] + getterSigs[si]);
                    break;
                }
            }
        }
        if (!g_dynGetCustomInstance) g_dynGetCustomInstance = FindMethodBySignature(env, attrContCls, "net.minecraft.world.entity.ai.attributes.AttributeInstance", 1, "net.minecraft.core.Holder");
        if (!g_dynGetCustomInstance) g_dynGetCustomInstance = FindMethodBySignature(env, attrContCls, "net.minecraft.class_1324", 1, "net.minecraft.class_6880");
        g_dynGetAttributeInstance = g_dynGetCustomInstance;
        env->DeleteLocalRef(attrContCls);
    }

    // 3. AttributeInstance -> setBaseValue(D)V
    const char* attrInstNames[] = { "net.minecraft.world.entity.ai.attributes.AttributeInstance", "net.minecraft.class_1324", nullptr };
    jclass attrInstCls = nullptr;
    for (int i = 0; attrInstNames[i] && !attrInstCls; i++) {
        attrInstCls = LoadClassWithLoader(env, g_gameClassLoader, attrInstNames[i]);
        if (env->ExceptionCheck()) { env->ExceptionClear(); attrInstCls = nullptr; }
    }
    if (attrInstCls) {
        lc::EnsureMethodID(env, attrInstCls, &g_dynSetBaseValue, {"setBaseValue", "method_6192"}, "(D)V");
        if (!g_dynSetBaseValue) g_dynSetBaseValue = FindMethodBySignature(env, attrInstCls, "V", 1, "D");
        lc::EnsureMethodIDAnySig(env, attrInstCls, &g_reachGetBaseValueMethod121,
            {"getBaseValue", "method_6193"}, {"()D"});
        env->DeleteLocalRef(attrInstCls);
    }

    const char* holderNames[] = { "net.minecraft.core.Holder", "net.minecraft.class_6880", nullptr };
    jclass regEntryCls = nullptr;
    for (int i = 0; holderNames[i] && !regEntryCls; i++) {
        regEntryCls = LoadClassWithLoader(env, g_gameClassLoader, holderNames[i]);
        if (env->ExceptionCheck()) { env->ExceptionClear(); regEntryCls = nullptr; }
    }
    if (regEntryCls) {
        lc::EnsureMethodID(env, regEntryCls, &g_dynRegistryEntryToString, {"toString"}, "()Ljava/lang/String;");
        if (!g_dynRegistryEntryToString) g_dynRegistryEntryToString = FindMethodBySignature(env, regEntryCls, "java.lang.String", 0);

        const char* idMatchSigs[] = {
            "(Lnet/minecraft/resources/Identifier;)Z",
            "(Lnet/minecraft/resources/ResourceLocation;)Z",
            "(Lnet/minecraft/class_2960;)Z",
            nullptr
        };
        for (int i = 0; idMatchSigs[i] && !g_dynRegistryEntryMatchesIdentifier; i++) {
            g_dynRegistryEntryMatchesIdentifier = env->GetMethodID(regEntryCls, "is", idMatchSigs[i]);
            if (env->ExceptionCheck()) { env->ExceptionClear(); g_dynRegistryEntryMatchesIdentifier = nullptr; }
        }
        if (!g_dynRegistryEntryMatchesIdentifier) {
            g_dynRegistryEntryMatchesIdentifier = env->GetMethodID(regEntryCls, "method_40228", "(Lnet/minecraft/class_2960;)Z");
            if (env->ExceptionCheck()) { env->ExceptionClear(); g_dynRegistryEntryMatchesIdentifier = nullptr; }
        }
        if (!g_dynRegistryEntryMatchesIdentifier) g_dynRegistryEntryMatchesIdentifier = FindMethodBySignature(env, regEntryCls, "Z", 1, "net.minecraft.resources.Identifier");
        if (!g_dynRegistryEntryMatchesIdentifier) g_dynRegistryEntryMatchesIdentifier = FindMethodBySignature(env, regEntryCls, "Z", 1, "net.minecraft.resources.ResourceLocation");
        if (!g_dynRegistryEntryMatchesIdentifier) g_dynRegistryEntryMatchesIdentifier = FindMethodBySignature(env, regEntryCls, "Z", 1, "net.minecraft.class_2960");
        env->DeleteLocalRef(regEntryCls);
    }
    if (g_dynGetAttributes && (g_dynGetCustomInstance || g_dynGetAttributeInstance) && g_dynSetBaseValue) {
        g_reachMethodsResolved = true;
        Log("EnsureReachJni: SUCCESS - All Reach methods resolved dynamically.");
    } else {
        Log("EnsureReachJni: FAILURE - Missing dynamic methods.");
    }
}

static lc::game::RuntimeFlags ReadFastPollFlags121() {
    lc::game::RuntimeFlags flags;
    flags.mapped = g_stateJniReady;
    {
        LockGuard lk(g_jniStateMtx);
        flags.inWorld = g_jniInWorld;
        flags.screenOpen = g_jniGuiOpen;
        flags.holdingBlock = g_jniHoldingBlock;
        flags.breakingBlock = g_jniBreakingBlock;
        flags.lookingAtEntity = g_jniLookingAtEntity;
        flags.lookingAtEntityLatched = g_jniLookingAtEntityLatched;
    }
    flags.focused = (g_hwnd && GetForegroundWindow() == g_hwnd);
    flags.worldTransitionActive = IsWorldTransitionActive();
    return flags;
}

static void UpdateReach(JNIEnv* env, const Config& cfg) {
    if (!env || !g_stateJniReady) return;

    // The shared module owns target/allowed/chance and advances its engine every
    // poll; the attribute adapter below consumes engine()/settings().
    lc::game::RuntimeFlags flags = ReadFastPollFlags121();
    lc::game::Mc121GameView view(env, g_mcInstance, g_gameClassLoader, flags);
    g_reachModule.tick(g_bridgeContext, view, cfg, cfg.reachMax);
    static bool s_reachAttackPrevDown = false;
    const bool attackDown = (GetAsyncKeyState(VK_LBUTTON) & 0x8000) != 0;
    if (attackDown && !s_reachAttackPrevDown) g_reachModule.onAttack();
    s_reachAttackPrevDown = attackDown;

    EnsureReachJni(env);
    if (!g_reachMethodsResolved) return;

    if (!g_mcInstance || !g_playerField_121) return;

    jobject selfObj = env->GetObjectField(g_mcInstance, g_playerField_121);
    if (env->ExceptionCheck()) { env->ExceptionClear(); selfObj = nullptr; }

    if (!selfObj) {
        if (g_cachedReachAttrInst) {
            env->DeleteGlobalRef(g_cachedReachAttrInst);
            g_cachedReachAttrInst = nullptr;
        }
        if (g_cachedBlockReachAttrInst) {
            env->DeleteGlobalRef(g_cachedBlockReachAttrInst);
            g_cachedBlockReachAttrInst = nullptr;
        }
        if (g_cachedLocalPlayer) {
            env->DeleteGlobalRef(g_cachedLocalPlayer);
            g_cachedLocalPlayer = nullptr;
        }
        g_reachModule.reset();
        return;
    }

    if (!g_cachedLocalPlayer || !env->IsSameObject(selfObj, g_cachedLocalPlayer)) {
        if (g_cachedLocalPlayer) env->DeleteGlobalRef(g_cachedLocalPlayer);
        if (g_cachedReachAttrInst) env->DeleteGlobalRef(g_cachedReachAttrInst);
        if (g_cachedBlockReachAttrInst) env->DeleteGlobalRef(g_cachedBlockReachAttrInst);
        g_cachedLocalPlayer = env->NewGlobalRef(selfObj);
        g_cachedReachAttrInst = nullptr;
        g_cachedBlockReachAttrInst = nullptr;

        jobject attrCont = env->CallObjectMethod(selfObj, g_dynGetAttributes);
        if (env->ExceptionCheck()) { env->ExceptionClear(); attrCont = nullptr; }
        if (attrCont) {
            jobject entityInst = nullptr;
            jobject blockInst = nullptr;
            TryResolveReachAttributesFromRegistry(env, attrCont, &entityInst, &blockInst);
            if (entityInst) {
                g_cachedReachAttrInst = env->NewGlobalRef(entityInst);
                env->DeleteLocalRef(entityInst);
            }
            if (blockInst) {
                g_cachedBlockReachAttrInst = env->NewGlobalRef(blockInst);
                env->DeleteLocalRef(blockInst);
            }

            if (!g_cachedReachAttrInst) {
                static bool loggedMissingReachAttr = false;
                if (!loggedMissingReachAttr) {
                    loggedMissingReachAttr = true;
                    Log("UpdateReach: Failed to resolve entity interaction range attribute.");
                }
            }
            if (!g_cachedBlockReachAttrInst) {
                static bool loggedMissingBlockAttr = false;
                if (!loggedMissingBlockAttr) {
                    loggedMissingBlockAttr = true;
                    Log("UpdateReach: Failed to resolve block interaction range attribute.");
                }
            }
            env->DeleteLocalRef(attrCont);
        }
    }

    if (g_cachedReachAttrInst) {
        if (!cfg.reachEnabled && !s_reachApplied121) {
            // Leave a range set by a datapack/plugin alone until Reach has owned it.
            env->DeleteLocalRef(selfObj);
            return;
        }
        if (cfg.reachEnabled && !s_reachApplied121 && g_reachGetBaseValueMethod121) {
            const jdouble base = env->CallDoubleMethod(g_cachedReachAttrInst, g_reachGetBaseValueMethod121);
            if (env->ExceptionCheck()) env->ExceptionClear();
            else if (std::isfinite(base) && base > 0.0) s_reachOriginalBase121 = (double)base;
        }
        const reach::ReachSettings reachSettings = g_reachModule.settings(cfg, cfg.reachMax);
        const bool reachContextAllowed = flags.mapped && flags.inWorld &&
            !flags.screenOpen && !flags.worldTransitionActive;
        bool reachAllowed = reachSettings.enabled && reachContextAllowed;
        if (reachAllowed && (reachSettings.onlyWhileSprinting || reachSettings.disableInWater)) {
            if (reachSettings.onlyWhileSprinting) {
                bool isSprinting = false;
                if (!view.readSprinting(isSprinting) || !isSprinting) reachAllowed = false;
            }
            if (reachAllowed && reachSettings.disableInWater) {
                bool inWater = false;
                bool inLava = false;
                if (!view.readFluidState(inWater, inLava) || inWater || inLava) reachAllowed = false;
            }
        }
        // Block reach stays at vanilla 4.5; entity reach is the only setting.
        const double currentEntityRange = cfg.reachEnabled
            ? g_reachModule.engine().GetReachDistance(reachSettings, reachAllowed)
            : s_reachOriginalBase121;
        env->CallVoidMethod(g_cachedReachAttrInst, g_dynSetBaseValue, currentEntityRange);
        if (env->ExceptionCheck()) env->ExceptionClear();
        s_reachApplied121 = cfg.reachEnabled;
    }
    env->DeleteLocalRef(selfObj);
}

static void TickVelocityModule121(JNIEnv* env, const Config& cfg) {
    if (!env || !g_mcInstance || !g_playerField_121) return;
    lc::game::RuntimeFlags flags = ReadFastPollFlags121();
    flags.mapped = true;
    lc::game::Mc121GameView view(env, g_mcInstance, g_gameClassLoader, flags);

    jobject selfObj = env->GetObjectField(g_mcInstance, g_playerField_121);
    if (env->ExceptionCheck()) { env->ExceptionClear(); selfObj = nullptr; }
    if (!selfObj) {
        g_velocityModule.reset(g_bridgeContext, view);
        return;
    }
    if (!g_hurtTimeField_121) EnsureEntityMethods(env, selfObj);
    env->DeleteLocalRef(selfObj);

    g_velocityModule.tick(g_bridgeContext, view, cfg);
    // Preserve modern No Hurt Cam behavior: the shared Velocity module must see
    // the hurt edge first, and Jump Reset must have sampled the same hit before
    // hurtTime is cleared. This matches the legacy bridge guard.
    const int lastHurt = g_velocityModule.lastHurtTime();
    if (cfg.noHurtCam && jumpreset::NoHurtCamClearAllowed(
            lastHurt, cfg.velocityEnabled, lastHurt, cfg.jumpReset,
            g_jumpResetModule.seenHurt())) {
        view.writeHurtTime(0);
    }
}


static void EnsureSpeedBridgeBlockProbeJni(JNIEnv* env, jobject worldObj, jobject stateObj) {
    if (!env) return;
    // World and BlockState objects arrive on separate calls. Keep independent
    // gates so resolving the world method does not suppress the later state
    // method probe for the same mapping generation.
    if (worldObj && !g_speedBridgeWorldMappingProbeGate121.Begin(CurrentMappingGeneration121())) {
        worldObj = nullptr;
    }
    if (stateObj && !g_speedBridgeStateMappingProbeGate121.Begin(CurrentMappingGeneration121())) {
        stateObj = nullptr;
    }
    if (!worldObj && !stateObj) return;

    if (!g_blockPosClass_121) {
        const char* names[] = { "net.minecraft.class_2338", "net.minecraft.core.BlockPos", "net.minecraft.util.math.BlockPos", nullptr };
        for (int i = 0; names[i] && !g_blockPosClass_121; i++) {
            jclass c = LoadClassWithLoader(env, g_gameClassLoader, names[i]);
            if (env->ExceptionCheck()) { env->ExceptionClear(); c = nullptr; }
            if (c) {
                g_blockPosClass_121 = (jclass)env->NewGlobalRef(c);
                env->DeleteLocalRef(c);
            }
        }
    }

    if (g_blockPosClass_121 && !g_speedBridgeBlockPosCtor_121) {
        g_speedBridgeBlockPosCtor_121 = env->GetMethodID(g_blockPosClass_121, "<init>", "(III)V");
        if (env->ExceptionCheck()) { env->ExceptionClear(); g_speedBridgeBlockPosCtor_121 = nullptr; }
    }

    if (worldObj && !g_speedBridgeWorldGetBlockState_121) {
        jclass worldCls = env->GetObjectClass(worldObj);
        if (worldCls) {
            lc::EnsureMethodIDAnySig(env, worldCls, &g_speedBridgeWorldGetBlockState_121,
                {"getBlockState", "method_8320"}, {"(Lnet/minecraft/core/BlockPos;)Lnet/minecraft/world/level/block/state/BlockState;", "(Lnet/minecraft/class_2338;)Lnet/minecraft/class_2680;", "(Lnet/minecraft/util/math/BlockPos;)Lnet/minecraft/block/BlockState;"});
            env->DeleteLocalRef(worldCls);
        } else if (env->ExceptionCheck()) {
            env->ExceptionClear();
        }
    }

    if (stateObj && !g_speedBridgeBlockStateIsAir_121) {
        jclass stateCls = env->GetObjectClass(stateObj);
        if (stateCls) {
            lc::EnsureMethodID(env, stateCls, &g_speedBridgeBlockStateIsAir_121, {"isAir", "method_26215"}, "()Z");
            env->DeleteLocalRef(stateCls);
        } else if (env->ExceptionCheck()) {
            env->ExceptionClear();
        }
    }
}

static bool IsSolidBlockAt121(JNIEnv* env, double x, double y, double z) {
    if (!env || !g_mcInstance || !g_worldField_121) return false;

    jobject world = env->GetObjectField(g_mcInstance, g_worldField_121);
    if (env->ExceptionCheck()) { env->ExceptionClear(); return false; }
    if (!world) return false;

    EnsureSpeedBridgeBlockProbeJni(env, world, nullptr);
    if (!g_blockPosClass_121 || !g_speedBridgeBlockPosCtor_121 || !g_speedBridgeWorldGetBlockState_121) {
        env->DeleteLocalRef(world);
        if (!g_loggedSpeedBridgeResolveFail_121) {
            g_loggedSpeedBridgeResolveFail_121 = true;
            Log(std::string("SpeedBridge JNI unresolved: blockPos=") + (g_blockPosClass_121 ? "1" : "0") +
                " ctor=" + (g_speedBridgeBlockPosCtor_121 ? "1" : "0") +
                " worldGetBlockState=" + (g_speedBridgeWorldGetBlockState_121 ? "1" : "0"));
        }
        return false;
    }

    int bx = (int)std::floor(x);
    int by = (int)std::floor(y);
    int bz = (int)std::floor(z);
    jobject pos = env->NewObject(g_blockPosClass_121, g_speedBridgeBlockPosCtor_121, (jint)bx, (jint)by, (jint)bz);
    if (env->ExceptionCheck() || !pos) {
        if (env->ExceptionCheck()) env->ExceptionClear();
        env->DeleteLocalRef(world);
        return false;
    }

    jobject state = env->CallObjectMethod(world, g_speedBridgeWorldGetBlockState_121, pos);
    env->DeleteLocalRef(pos);
    env->DeleteLocalRef(world);
    if (env->ExceptionCheck() || !state) {
        if (env->ExceptionCheck()) env->ExceptionClear();
        return false;
    }

    EnsureSpeedBridgeBlockProbeJni(env, nullptr, state);
    bool solid = false;
    if (g_speedBridgeBlockStateIsAir_121) {
        jboolean isAir = env->CallBooleanMethod(state, g_speedBridgeBlockStateIsAir_121);
        if (env->ExceptionCheck()) {
            env->ExceptionClear();
            solid = false;
        } else {
            solid = (isAir != JNI_TRUE);
        }
    }
    env->DeleteLocalRef(state);
    return solid;
}

static std::string PixelPartyGetBlockDescriptionId(JNIEnv* env, jobject block) {
    if (!env || !block) return "";
    EnsureChestStateDetectionCaches(env, nullptr);
    if (!g_blockGetTranslationKey_121) return "";
    jstring js = (jstring)env->CallObjectMethod(block, g_blockGetTranslationKey_121);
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

static std::string PixelPartyFormatColorLabel(const std::string& descId) {
    if (descId.empty()) return "terracotta";
    size_t dot = descId.rfind('.');
    std::string name = (dot != std::string::npos) ? descId.substr(dot + 1) : descId;
    const std::string suffix = "_terracotta";
    if (name.size() > suffix.size() && name.compare(name.size() - suffix.size(), suffix.size(), suffix) == 0)
        name = name.substr(0, name.size() - suffix.size());
    if (name == "terracotta") return "white";
    return name;
}

static bool PixelPartyIsTerracottaDesc(const std::string& descId) {
    return descId.find("terracotta") != std::string::npos;
}

static bool GetBlockAt121IsNonAir(JNIEnv* env, int bx, int by, int bz, jobject* outBlock, std::string* outDescId) {
    if (outBlock) *outBlock = nullptr;
    if (outDescId) outDescId->clear();

    if (!env || !g_mcInstance || !g_worldField_121) return false;

    jobject world = env->GetObjectField(g_mcInstance, g_worldField_121);
    if (env->ExceptionCheck()) { env->ExceptionClear(); return false; }
    if (!world) return false;

    EnsureSpeedBridgeBlockProbeJni(env, world, nullptr);
    if (!g_blockPosClass_121 || !g_speedBridgeBlockPosCtor_121 || !g_speedBridgeWorldGetBlockState_121) {
        env->DeleteLocalRef(world);
        return false;
    }

    jobject pos = env->NewObject(g_blockPosClass_121, g_speedBridgeBlockPosCtor_121, (jint)bx, (jint)by, (jint)bz);
    if (env->ExceptionCheck() || !pos) {
        if (env->ExceptionCheck()) env->ExceptionClear();
        env->DeleteLocalRef(world);
        return false;
    }

    jobject state = env->CallObjectMethod(world, g_speedBridgeWorldGetBlockState_121, pos);
    env->DeleteLocalRef(pos);
    env->DeleteLocalRef(world);
    if (env->ExceptionCheck() || !state) {
        if (env->ExceptionCheck()) env->ExceptionClear();
        return false;
    }

    if (g_speedBridgeBlockStateIsAir_121) {
        jboolean isAir = env->CallBooleanMethod(state, g_speedBridgeBlockStateIsAir_121);
        if (env->ExceptionCheck()) { env->ExceptionClear(); env->DeleteLocalRef(state); return false; }
        if (isAir == JNI_TRUE) {
            if (outDescId) *outDescId = "minecraft:air";
            env->DeleteLocalRef(state);
            return false;
        }
    }

    EnsureChestStateDetectionCaches(env, nullptr);
    jobject block = nullptr;
    if (g_stateGetBlock_121) {
        block = env->CallObjectMethod(state, g_stateGetBlock_121);
        if (env->ExceptionCheck()) { env->ExceptionClear(); block = nullptr; }
    }
    env->DeleteLocalRef(state);
    if (!block) return false;

    if (outDescId) *outDescId = PixelPartyGetBlockDescriptionId(env, block);
    if (outBlock) *outBlock = block;
    else env->DeleteLocalRef(block);
    return true;
}

static void EnsurePixelPartyJni(JNIEnv* env) {
    if (!env) return;
    if (!g_blockItemClass_121) {
        const char* names[] = {
            "net.minecraft.world.item.BlockItem",
            "net.minecraft.item.BlockItem",
            "net.minecraft.class_1747",
            nullptr
        };
        for (int i = 0; names[i] && !g_blockItemClass_121; i++) {
            jclass c = LoadClassWithLoader(env, g_gameClassLoader, names[i]);
            if (!c) {
                std::string alt = names[i];
                std::replace(alt.begin(), alt.end(), '.', '/');
                c = env->FindClass(alt.c_str());
                if (env->ExceptionCheck()) { env->ExceptionClear(); c = nullptr; }
            }
            if (c) { g_blockItemClass_121 = (jclass)env->NewGlobalRef(c); env->DeleteLocalRef(c); }
        }
    }
    if (g_blockItemClass_121 && !g_blockItemGetBlock_121) {
        lc::EnsureMethodIDAnySig(env, g_blockItemClass_121, &g_blockItemGetBlock_121,
            {"getBlock", "method_7711"}, {"()Lnet/minecraft/world/level/block/Block;", "()Lnet/minecraft/class_2248;", "()Lnet/minecraft/block/Block;"});
        if (!g_blockItemGetBlock_121 && g_blockClass_121) {
            g_blockItemGetBlock_121 = FindZeroArgMethodReturningClass(env, g_blockItemClass_121, g_blockClass_121, nullptr, nullptr, "()Ljava/lang/Object;");
        }
    }
    EnsureChestStateDetectionCaches(env, nullptr);
}

static bool ResolveHeldTerracottaBlock(JNIEnv* env, jobject player,
    jobject* outBlock, std::string* outDescId, std::string* outLabel) {
    if (outBlock) *outBlock = nullptr;
    if (outDescId) outDescId->clear();
    if (outLabel) outLabel->clear();
    if (!env || !player) return false;

    EnsurePixelPartyJni(env);
    if (!g_blockItemClass_121 || !g_blockItemGetBlock_121) {
        if (!g_loggedPixelPartyResolveFail_121) {
            g_loggedPixelPartyResolveFail_121 = true;
            Log("PixelParty JNI unresolved: BlockItem=" + std::to_string(g_blockItemClass_121 ? 1 : 0) +
                " getBlock=" + std::to_string(g_blockItemGetBlock_121 ? 1 : 0));
        }
        return false;
    }

    static jmethodID s_getMainHand = nullptr;
    jclass plCls = env->GetObjectClass(player);
    if (!plCls) return false;
    lc::EnsureMethodIDAnySig(env, plCls, &s_getMainHand,
        {"getMainHandItem", "getMainHandStack", "method_6047"}, {"()Lnet/minecraft/world/item/ItemStack;", "()Lnet/minecraft/class_1799;"});
    env->DeleteLocalRef(plCls);
    if (!s_getMainHand) return false;

    jobject stackObj = env->CallObjectMethod(player, s_getMainHand);
    if (env->ExceptionCheck() || !stackObj) {
        if (env->ExceptionCheck()) env->ExceptionClear();
        return false;
    }

    static jmethodID s_getItem = nullptr;
    jclass stCls = env->GetObjectClass(stackObj);
    if (stCls) {
        lc::EnsureMethodIDAnySig(env, stCls, &s_getItem,
            {"getItem", "method_7909"}, {"()Lnet/minecraft/world/item/Item;", "()Lnet/minecraft/class_1792;"});
        env->DeleteLocalRef(stCls);
    }
    if (!s_getItem) { env->DeleteLocalRef(stackObj); return false; }

    jobject itemObj = env->CallObjectMethod(stackObj, s_getItem);
    env->DeleteLocalRef(stackObj);
    if (env->ExceptionCheck() || !itemObj) {
        if (env->ExceptionCheck()) env->ExceptionClear();
        return false;
    }

    if (env->IsInstanceOf(itemObj, g_blockItemClass_121) != JNI_TRUE) {
        env->DeleteLocalRef(itemObj);
        return false;
    }

    jobject block = env->CallObjectMethod(itemObj, g_blockItemGetBlock_121);
    env->DeleteLocalRef(itemObj);
    if (env->ExceptionCheck() || !block) {
        if (env->ExceptionCheck()) env->ExceptionClear();
        return false;
    }

    std::string descId = PixelPartyGetBlockDescriptionId(env, block);
    if (!PixelPartyIsTerracottaDesc(descId)) {
        env->DeleteLocalRef(block);
        return false;
    }

    if (outDescId) *outDescId = descId;
    if (outLabel) *outLabel = PixelPartyFormatColorLabel(descId);
    if (outBlock) *outBlock = block;
    else env->DeleteLocalRef(block);
    return true;
}

static bool BlocksMatch121(JNIEnv* env, jobject heldBlock, const std::string& heldDescId, jobject worldBlock, const std::string& worldDescId) {
    if (!env || !heldBlock || !worldBlock) return false;
    if (env->IsSameObject(heldBlock, worldBlock) == JNI_TRUE) return true;
    if (!heldDescId.empty() && heldDescId == worldDescId) return true;
    return false;
}

static void UpdatePixelPartyAssist(JNIEnv* env, const Config& cfg) {
    DWORD now = GetTickCount();
    if (now - g_lastPixelPartyUpdateMs < lc::kPixelPartyScanIntervalMs) return;
    g_lastPixelPartyUpdateMs = now;
    RefreshSilentAuraMouseSensitivity(env);

    PixelPartySnap121 snap;
    snap.active = true;

    if (!env || !g_mcInstance || !g_playerField_121 || !g_worldField_121) {
        snap.status = "Waiting for world...";
        LockGuard lk(g_pixelPartyMutex);
        g_pixelPartySnap = snap;
        return;
    }

    jobject selfObj = env->GetObjectField(g_mcInstance, g_playerField_121);
    if (env->ExceptionCheck()) { env->ExceptionClear(); selfObj = nullptr; }
    if (!selfObj) {
        snap.status = "No player";
        LockGuard lk(g_pixelPartyMutex);
        g_pixelPartySnap = snap;
        return;
    }

    EnsureEntityMethods(env, selfObj);
    if (!g_getX_121 || !g_getY_121 || !g_getZ_121) {
        env->DeleteLocalRef(selfObj);
        snap.status = "Position unavailable";
        LockGuard lk(g_pixelPartyMutex);
        g_pixelPartySnap = snap;
        return;
    }

    double px = CallDoubleNoArgs(env, selfObj, g_getX_121);
    double py = CallDoubleNoArgs(env, selfObj, g_getY_121);
    double pz = CallDoubleNoArgs(env, selfObj, g_getZ_121);

    jobject heldBlock = nullptr;
    std::string heldDescId;
    snap.holdingValid = ResolveHeldTerracottaBlock(env, selfObj, &heldBlock, &heldDescId, &snap.colorLabel);
    env->DeleteLocalRef(selfObj);

    if (!snap.holdingValid || !heldBlock) {
        if (heldBlock) env->DeleteLocalRef(heldBlock);
        snap.status = "Hold matching terracotta";
        LockGuard lk(g_pixelPartyMutex);
        g_pixelPartySnap = snap;
        return;
    }

    int radius = cfg.pixelPartyScanRadius;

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
    bool grounded = IsSolidBlockAt121(env, px, py - 0.1, pz);
    if (grounded) {
        g_pixelPartyPlatformY_121 = feetY - 1;
        g_pixelPartyPlatformYValid_121 = true;
    }
    int platformY;
    if (g_pixelPartyPlatformYValid_121 &&
        (feetY - g_pixelPartyPlatformY_121) >= 0 &&
        (feetY - g_pixelPartyPlatformY_121) <= 4) {
        platformY = g_pixelPartyPlatformY_121;
    } else {
        platformY = feetY - 1;
        g_pixelPartyPlatformY_121 = platformY;
        g_pixelPartyPlatformYValid_121 = true;
    }
    int floorYs[2] = { platformY, platformY + 1 };

    double bestDist = -1.0;
    int bestBx = 0, bestBy = platformY, bestBz = 0;

    int pxBlock = (int)std::floor(px);
    int pzBlock = (int)std::floor(pz);

    for (int yi = 0; yi < 2; yi++) {
        int scanY = floorYs[yi];
        for (int dx = -radius; dx <= radius; dx++) {
            for (int dz = -radius; dz <= radius; dz++) {
                int bx = pxBlock + dx;
                int bz = pzBlock + dz;
                jobject worldBlock = nullptr;
                std::string worldDescId;
                if (!GetBlockAt121IsNonAir(env, bx, scanY, bz, &worldBlock, &worldDescId)) continue;
                if (!BlocksMatch121(env, heldBlock, heldDescId, worldBlock, worldDescId)) {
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



// ── Display-side health (Closest Player / Nametags) ─────────────────────────
// The entity hp field stays raw for combat/target logic; these helpers only read
// the public display health from the below-name objective or the player's
// scoreboard team/display label.
static jclass g_displayHealthScoreboardClass121 = nullptr;
static jclass g_displayHealthDisplaySlotClass121 = nullptr;
static jobject g_displayHealthBelowNameSlot121 = nullptr;
static jobject g_displayHealthListSlot121 = nullptr;
static jobject g_displayHealthSidebarSlot121 = nullptr;
static jmethodID g_displayHealthWorldGetScoreboard121 = nullptr;
static jmethodID g_displayHealthGetObjective121 = nullptr;
static jmethodID g_displayHealthGetObjectiveName121 = nullptr;
static jmethodID g_displayHealthGetObjectiveCriteria121 = nullptr;
static jmethodID g_displayHealthGetObjectiveDisplayName121 = nullptr;
static jmethodID g_displayHealthGetCriteriaName121 = nullptr;
static jmethodID g_displayHealthGetPlayerScoreInfo121 = nullptr;
static jmethodID g_displayHealthScoreInfoValue121 = nullptr;
static jmethodID g_displayHealthEntityGetDisplayName121 = nullptr;
static jmethodID g_displayHealthEntityGetCustomName121 = nullptr;
static jmethodID g_displayHealthEntityGetPassengers121 = nullptr;
static jmethodID g_displayHealthTextDisplayGetText121 = nullptr;
static jmethodID g_displayHealthPlayerInfoGetTabDisplayName121 = nullptr;
static jmethodID g_displayHealthWorldGetEntities121 = nullptr;
static jmethodID g_displayHealthListSize121 = nullptr;
static jmethodID g_displayHealthListGet121 = nullptr;
static jmethodID g_displayHealthIterableIter121 = nullptr;
static jmethodID g_displayHealthIterHasNext121 = nullptr;
static jmethodID g_displayHealthIterNext121 = nullptr;
static jclass g_displayHealthArmorStandClass121 = nullptr;
static jclass g_displayHealthTextDisplayClass121 = nullptr;
static jclass g_displayHealthAreaEffectCloudClass121 = nullptr;
static DWORD g_displayHealthHologramResolveMs121 = 0;
static DWORD g_displayHealthHoloNextMs121 = 0;
static DWORD g_displayHealthNextResolveMs121 = 0;
static Mutex g_displayHealthStateMutex121;
static aoko::display_health::RawHealthTrust g_rawHealthTrust121;
static std::string g_displayHealthLastSlotSummary121;
static DWORD g_displayHealthMissLogMs121 = 0;

struct DisplayHealthHologram121 {
    double x, y, z;
    std::string text;
};
static std::vector<DisplayHealthHologram121> g_displayHealthHoloCache121;

static void ResetDisplayHealthRuntimeState121() {
    LockGuard lk(g_displayHealthStateMutex121);
    g_rawHealthTrust121.reset();
    g_displayHealthHoloCache121.clear();
    g_displayHealthHoloNextMs121 = 0;
    g_displayHealthLastSlotSummary121.clear();
    g_displayHealthMissLogMs121 = 0;
}

static jclass LoadDisplayHealthClass121(JNIEnv* env, const char* const* names) {
    if (!env || !names) return nullptr;
    for (int i = 0; names[i]; ++i) {
        jclass c = nullptr;
        if (g_gameClassLoader) c = LoadClassWithLoader(env, g_gameClassLoader, names[i]);
        if (env->ExceptionCheck()) { env->ExceptionClear(); c = nullptr; }
        if (!c) {
            std::string alt = names[i];
            std::replace(alt.begin(), alt.end(), '.', '/');
            c = env->FindClass(alt.c_str());
            if (env->ExceptionCheck()) { env->ExceptionClear(); c = nullptr; }
        }
        if (c) return c;
    }
    return nullptr;
}

static bool EnsureDisplayHealthMappings121(JNIEnv* env, jobject worldObj) {
    if (!env || !worldObj) return false;
    const DWORD now = GetTickCount();
    if (g_displayHealthNextResolveMs121 != 0 &&
        static_cast<LONG>(now - g_displayHealthNextResolveMs121) < 0) {
        return false;
    }
    if (!g_displayHealthScoreboardClass121) {
        const char* names[] = {
            "net.minecraft.class_269",
            "net.minecraft.scoreboard.Scoreboard",
            "net.minecraft.world.scores.Scoreboard",
            "eyg",
            nullptr
        };
        jclass c = LoadDisplayHealthClass121(env, names);
        if (c) {
            g_displayHealthScoreboardClass121 = (jclass)env->NewGlobalRef(c);
            env->DeleteLocalRef(c);
        }
    }
    if (!g_displayHealthDisplaySlotClass121) {
        const char* names[] = {
            "net.minecraft.class_8646",
            "net.minecraft.scoreboard.ScoreboardDisplaySlot",
            "net.minecraft.scoreboard.DisplaySlot",
            "net.minecraft.world.scores.DisplaySlot",
            "exx",
            nullptr
        };
        jclass c = LoadDisplayHealthClass121(env, names);
        if (c) {
            g_displayHealthDisplaySlotClass121 = (jclass)env->NewGlobalRef(c);
            env->DeleteLocalRef(c);
        }
    }
    if ((!g_displayHealthBelowNameSlot121 || !g_displayHealthListSlot121 || !g_displayHealthSidebarSlot121) &&
        g_displayHealthDisplaySlotClass121) {
        if (!g_displayHealthBelowNameSlot121) {
            jfieldID field = nullptr;
            lc::EnsureStaticFieldIDAnySig(env, g_displayHealthDisplaySlotClass121, &field,
                {"BELOW_NAME", "c"},
                {"Lnet/minecraft/class_8646;",
                 "Lnet/minecraft/scoreboard/ScoreboardDisplaySlot;",
                 "Lnet/minecraft/world/scores/DisplaySlot;",
                 "Lexx;"});
            if (field) {
                jobject slot = env->GetStaticObjectField(g_displayHealthDisplaySlotClass121, field);
                if (env->ExceptionCheck()) { env->ExceptionClear(); slot = nullptr; }
                if (slot) {
                    g_displayHealthBelowNameSlot121 = env->NewGlobalRef(slot);
                    env->DeleteLocalRef(slot);
                }
            }
        }
        if (!g_displayHealthSidebarSlot121) {
            jfieldID field = nullptr;
            lc::EnsureStaticFieldIDAnySig(env, g_displayHealthDisplaySlotClass121, &field,
                {"SIDEBAR", "b"},
                {"Lnet/minecraft/class_8646;",
                 "Lnet/minecraft/scoreboard/ScoreboardDisplaySlot;",
                 "Lnet/minecraft/world/scores/DisplaySlot;",
                 "Lexx;"});
            if (field) {
                jobject slot = env->GetStaticObjectField(g_displayHealthDisplaySlotClass121, field);
                if (env->ExceptionCheck()) { env->ExceptionClear(); slot = nullptr; }
                if (slot) {
                    g_displayHealthSidebarSlot121 = env->NewGlobalRef(slot);
                    env->DeleteLocalRef(slot);
                }
            }
        }
        if (!g_displayHealthBelowNameSlot121 || !g_displayHealthListSlot121 || !g_displayHealthSidebarSlot121) {
            const char* valueSigs[] = {
                "()[Lnet/minecraft/class_8646;",
                "()[Lnet/minecraft/scoreboard/ScoreboardDisplaySlot;",
                "()[Lnet/minecraft/world/scores/DisplaySlot;",
                "()[Lexx;",
                nullptr
            };
            jmethodID valuesMid = nullptr;
            for (int i = 0; valueSigs[i] && !valuesMid; ++i) {
                valuesMid = lc::StaticMethodID(env, g_displayHealthDisplaySlotClass121, "values", valueSigs[i]);
            }
            if (valuesMid) {
                jobjectArray values = (jobjectArray)env->CallStaticObjectMethod(
                    g_displayHealthDisplaySlotClass121, valuesMid);
                if (env->ExceptionCheck()) { env->ExceptionClear(); values = nullptr; }
                if (values) {
                    const jsize len = env->GetArrayLength(values);
                    if (len > 0 && !g_displayHealthListSlot121) {
                        jobject slot = env->GetObjectArrayElement(values, 0);
                        if (slot) {
                            g_displayHealthListSlot121 = env->NewGlobalRef(slot);
                            env->DeleteLocalRef(slot);
                        }
                    }
                    if (len > 1 && !g_displayHealthSidebarSlot121) {
                        jobject slot = env->GetObjectArrayElement(values, 1);
                        if (slot) {
                            g_displayHealthSidebarSlot121 = env->NewGlobalRef(slot);
                            env->DeleteLocalRef(slot);
                        }
                    }
                    if (len > 2 && !g_displayHealthBelowNameSlot121) {
                        jobject slot = env->GetObjectArrayElement(values, 2);
                        if (slot) {
                            g_displayHealthBelowNameSlot121 = env->NewGlobalRef(slot);
                            env->DeleteLocalRef(slot);
                        }
                    }
                    env->DeleteLocalRef(values);
                }
            }
        }
    }
    if (!g_displayHealthWorldGetScoreboard121) {
        jclass worldCls = env->GetObjectClass(worldObj);
        if (worldCls) {
            lc::EnsureMethodIDAnySig(env, worldCls, &g_displayHealthWorldGetScoreboard121,
                {"getScoreboard", "method_8428", "M"},
                {"()Lnet/minecraft/world/scores/Scoreboard;",
                 "()Lnet/minecraft/scoreboard/Scoreboard;",
                 "()Lnet/minecraft/class_269;",
                 "()Leyg;"});
            env->DeleteLocalRef(worldCls);
        }
    }
    const bool ready = g_displayHealthScoreboardClass121 && g_displayHealthBelowNameSlot121 &&
        g_displayHealthWorldGetScoreboard121;
    if (!ready) {
        g_displayHealthNextResolveMs121 = now + 1000;
        static DWORD s_dhMapFailMs = 0;
        if (now - s_dhMapFailMs >= 5000) {
            s_dhMapFailMs = now;
            Log("DisplayHealth: mappings incomplete scoreboard=" +
                std::to_string(g_displayHealthScoreboardClass121 ? 1 : 0) +
                " displaySlot=" + std::to_string(g_displayHealthDisplaySlotClass121 ? 1 : 0) +
                " belowName=" + std::to_string(g_displayHealthBelowNameSlot121 ? 1 : 0) +
                " worldGetScoreboard=" + std::to_string(g_displayHealthWorldGetScoreboard121 ? 1 : 0));
        }
    } else {
        g_displayHealthNextResolveMs121 = 0;
    }
    return ready;
}

struct DisplayHealthObjective121 {
    jobject scoreboard = nullptr;
    jobject objective = nullptr;
    aoko::display_health::ObjectiveKind kind = aoko::display_health::OBJECTIVE_NONE;
    jobject sidebarObjective = nullptr;
    aoko::display_health::ObjectiveKind sidebarKind = aoko::display_health::OBJECTIVE_NONE;
};

static std::string DisplayHealthReadJavaString121(JNIEnv* env, jstring js) {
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

static void ResolveDisplayHealthObjectiveMethods121(JNIEnv* env, jclass objectiveCls) {
    if (!env || !objectiveCls) return;
    lc::EnsureMethodID(env, objectiveCls, &g_displayHealthGetObjectiveName121,
        {"getName", "b"}, "()Ljava/lang/String;");
    lc::EnsureMethodIDAnySig(env, objectiveCls, &g_displayHealthGetObjectiveCriteria121,
        {"getCriteria", "getCriterion", "c"},
        {"()Lnet/minecraft/world/scores/criteria/ObjectiveCriteria;",
         "()Lnet/minecraft/scoreboard/ScoreboardCriterion;",
         "()Lnet/minecraft/scoreboard/ScoreboardObjectiveCriterion;",
         "()Leyj;"});
    lc::EnsureMethodIDAnySig(env, objectiveCls, &g_displayHealthGetObjectiveDisplayName121,
        {"getDisplayName", "d"},
        {"()Lnet/minecraft/network/chat/Component;",
         "()Lnet/minecraft/class_2561;",
         "()Lnet/minecraft/text/Text;",
         "()Lwz;"});
}

static aoko::display_health::ObjectiveKind ClassifyDisplayHealthObjective121(
    JNIEnv* env, jobject objective, std::string* criteriaOut, std::string* displayOut,
    std::string* nameOut = nullptr) {
    if (!env || !objective) return aoko::display_health::OBJECTIVE_NONE;
    if (!g_displayHealthGetObjectiveCriteria121 || !g_displayHealthGetObjectiveDisplayName121 ||
        !g_displayHealthGetObjectiveName121) {
        jclass objectiveCls = env->GetObjectClass(objective);
        if (objectiveCls) {
            ResolveDisplayHealthObjectiveMethods121(env, objectiveCls);
            env->DeleteLocalRef(objectiveCls);
        }
    }
    if (!g_displayHealthGetObjectiveCriteria121 || !g_displayHealthGetObjectiveDisplayName121) {
        return aoko::display_health::OBJECTIVE_NONE;
    }
    std::string objectiveName;
    if (g_displayHealthGetObjectiveName121) {
        jstring nameJs = (jstring)env->CallObjectMethod(objective, g_displayHealthGetObjectiveName121);
        if (env->ExceptionCheck()) { env->ExceptionClear(); nameJs = nullptr; }
        objectiveName = DisplayHealthReadJavaString121(env, nameJs);
    }
    std::string criteriaName;
    jobject criteria = env->CallObjectMethod(objective, g_displayHealthGetObjectiveCriteria121);
    if (env->ExceptionCheck()) { env->ExceptionClear(); criteria = nullptr; }
    if (criteria) {
        if (!g_displayHealthGetCriteriaName121) {
            jclass criteriaCls = env->GetObjectClass(criteria);
            if (criteriaCls) {
                lc::EnsureMethodIDAnySig(env, criteriaCls, &g_displayHealthGetCriteriaName121,
                    {"getName", "d"}, {"()Ljava/lang/String;"});
                env->DeleteLocalRef(criteriaCls);
            }
        }
        if (g_displayHealthGetCriteriaName121) {
            jstring js = (jstring)env->CallObjectMethod(criteria, g_displayHealthGetCriteriaName121);
            if (env->ExceptionCheck()) { env->ExceptionClear(); js = nullptr; }
            criteriaName = DisplayHealthReadJavaString121(env, js);
        }
        env->DeleteLocalRef(criteria);
    }
    std::string displayName;
    jobject displayComponent = env->CallObjectMethod(objective, g_displayHealthGetObjectiveDisplayName121);
    if (env->ExceptionCheck()) { env->ExceptionClear(); displayComponent = nullptr; }
    if (displayComponent) {
        displayName = CallTextToString(env, displayComponent);
        env->DeleteLocalRef(displayComponent);
    }
    if (criteriaOut) *criteriaOut = criteriaName;
    if (displayOut) *displayOut = displayName;
    if (nameOut) *nameOut = objectiveName;
    return aoko::display_health::ClassifyHealthObjective(criteriaName, displayName, objectiveName);
}

static DisplayHealthObjective121 OpenDisplayHealthObjective121(JNIEnv* env, jobject worldObj) {
    DisplayHealthObjective121 out;
    if (!EnsureDisplayHealthMappings121(env, worldObj)) return out;
    if (!g_displayHealthGetObjective121 && g_displayHealthScoreboardClass121) {
        lc::EnsureMethodIDAnySig(env, g_displayHealthScoreboardClass121, &g_displayHealthGetObjective121,
            {"method_1184", "getObjectiveForSlot", "getDisplayObjective", "a"},
            {"(Lnet/minecraft/class_8646;)Lnet/minecraft/class_266;",
             "(Lnet/minecraft/scoreboard/ScoreboardDisplaySlot;)Lnet/minecraft/scoreboard/ScoreboardObjective;",
             "(Lnet/minecraft/world/scores/DisplaySlot;)Lnet/minecraft/world/scores/Objective;",
             "(Lexx;)Lexy;"});
    }
    if (!g_displayHealthGetObjective121) return out;
    jobject scoreboard = env->CallObjectMethod(worldObj, g_displayHealthWorldGetScoreboard121);
    if (env->ExceptionCheck()) { env->ExceptionClear(); scoreboard = nullptr; }
    if (!scoreboard) return out;

    std::string slotSummary;
    auto trySlot = [&](const char* label, jobject slot, std::string& criteriaName,
                       std::string& displayName, std::string& objectiveName,
                       aoko::display_health::ObjectiveKind& kind) -> jobject {
        if (!slot) {
            slotSummary += std::string(label) + "=unmapped ";
            return nullptr;
        }
        jobject obj = env->CallObjectMethod(scoreboard, g_displayHealthGetObjective121, slot);
        if (env->ExceptionCheck()) { env->ExceptionClear(); obj = nullptr; }
        if (!obj) {
            slotSummary += std::string(label) + "=null ";
            return nullptr;
        }
        kind = ClassifyDisplayHealthObjective121(env, obj, &criteriaName, &displayName, &objectiveName);
        slotSummary += std::string(label) + "={name='" + objectiveName + "',criteria='" +
            criteriaName + "',display='" + displayName + "',kind=" + std::to_string((int)kind) + "} ";
        if (kind == aoko::display_health::OBJECTIVE_NONE) {
            env->DeleteLocalRef(obj);
            return nullptr;
        }
        return obj;
    };

    std::string criteriaName, displayName, objectiveName;
    aoko::display_health::ObjectiveKind kind = aoko::display_health::OBJECTIVE_NONE;
    jobject objective = trySlot("BELOW_NAME", g_displayHealthBelowNameSlot121,
                                criteriaName, displayName, objectiveName, kind);
    if (!objective) {
        objective = trySlot("LIST", g_displayHealthListSlot121,
                            criteriaName, displayName, objectiveName, kind);
    }
    std::string sbCriteria, sbDisplay, sbName;
    aoko::display_health::ObjectiveKind sbKind = aoko::display_health::OBJECTIVE_NONE;
    jobject sidebarObjective = nullptr;
    if (!objective) {
        sidebarObjective = trySlot("SIDEBAR", g_displayHealthSidebarSlot121,
                                   sbCriteria, sbDisplay, sbName, sbKind);
    }
    if (!objective && !sidebarObjective) {
        const DWORD now = GetTickCount();
        bool shouldLog = false;
        {
            LockGuard lk(g_displayHealthStateMutex121);
            if (slotSummary != g_displayHealthLastSlotSummary121 || now - g_displayHealthMissLogMs121 >= 5000) {
                g_displayHealthLastSlotSummary121 = slotSummary;
                g_displayHealthMissLogMs121 = now;
                shouldLog = true;
            }
        }
        if (shouldLog) {
            Log("DisplayHealth: no health objective [" + slotSummary + "]");
        }
        env->DeleteLocalRef(scoreboard);
        return out;
    }
    static DWORD s_dhObjLogMs = 0;
    const DWORD dhObjNow = GetTickCount();
    if (dhObjNow - s_dhObjLogMs >= 5000) {
        s_dhObjLogMs = dhObjNow;
        if (objective) {
            Log("DisplayHealth: objective name='" + objectiveName +
                "' criteria='" + criteriaName +
                "' display='" + displayName +
                "' kind=" + std::to_string((int)kind));
        } else {
            Log("DisplayHealth: sidebar fallback name='" + sbName +
                "' criteria='" + sbCriteria +
                "' display='" + sbDisplay +
                "' kind=" + std::to_string((int)sbKind));
        }
    }
    out.scoreboard = scoreboard;
    out.objective = objective;
    out.kind = kind;
    out.sidebarObjective = sidebarObjective;
    out.sidebarKind = sbKind;
    return out;
}

static bool ReadDisplayHealthObjectiveScore121(JNIEnv* env, const DisplayHealthObjective121& ctx,
                                               jobject playerObj, float* hpOut) {
    if (!env || !playerObj || !hpOut || !ctx.scoreboard || !ctx.objective ||
        ctx.kind == aoko::display_health::OBJECTIVE_NONE) {
        return false;
    }
    if (!g_displayHealthGetPlayerScoreInfo121) {
        jclass scoreboardCls = env->GetObjectClass(ctx.scoreboard);
        if (scoreboardCls) {
            lc::EnsureMethodIDAnySig(env, scoreboardCls, &g_displayHealthGetPlayerScoreInfo121,
                {"getPlayerScoreInfo", "getScoreInfo", "getScore", "d"},
                {"(Lnet/minecraft/world/scores/ScoreHolder;Lnet/minecraft/world/scores/Objective;)Lnet/minecraft/world/scores/ReadOnlyScoreInfo;",
                 "(Lnet/minecraft/scoreboard/ScoreHolder;Lnet/minecraft/scoreboard/ScoreboardObjective;)Lnet/minecraft/scoreboard/ScoreboardScoreInfo;",
                 "(Leyf;Lexy;)Leyc;"});
            env->DeleteLocalRef(scoreboardCls);
        }
    }
    if (!g_displayHealthGetPlayerScoreInfo121) return false;
    jobject info = env->CallObjectMethod(ctx.scoreboard, g_displayHealthGetPlayerScoreInfo121,
                                          playerObj, ctx.objective);
    if (env->ExceptionCheck()) { env->ExceptionClear(); info = nullptr; }
    if (!info) return false;
    if (!g_displayHealthScoreInfoValue121) {
        jclass infoCls = env->GetObjectClass(info);
        if (infoCls) {
            lc::EnsureMethodIDAnySig(env, infoCls, &g_displayHealthScoreInfoValue121,
                {"value", "getScore", "a"}, {"()I"});
            env->DeleteLocalRef(infoCls);
        }
    }
    if (!g_displayHealthScoreInfoValue121) {
        env->DeleteLocalRef(info);
        return false;
    }
    jint value = env->CallIntMethod(info, g_displayHealthScoreInfoValue121);
    env->DeleteLocalRef(info);
    if (env->ExceptionCheck()) { env->ExceptionClear(); return false; }
    const aoko::display_health::Result result =
        aoko::display_health::ScoreToHealth(ctx.kind, (int)value);
    if (!result.valid) return false;
    *hpOut = result.hp;
    return true;
}

static std::string ReadDisplayHealthPlayerLabel121(JNIEnv* env, jobject entity) {
    if (!env || !entity) return "";
    if (!g_displayHealthEntityGetDisplayName121) {
        jclass cls = env->GetObjectClass(entity);
        if (cls) {
            lc::EnsureMethodIDAnySig(env, cls, &g_displayHealthEntityGetDisplayName121,
                {"getDisplayName", "method_5477", "S_"},
                {"()Lnet/minecraft/network/chat/Component;",
                 "()Lnet/minecraft/class_2561;",
                 "()Lnet/minecraft/text/Text;",
                 "()Lwz;"});
            env->DeleteLocalRef(cls);
        }
    }
    if (!g_displayHealthEntityGetDisplayName121) return "";
    jobject component = env->CallObjectMethod(entity, g_displayHealthEntityGetDisplayName121);
    if (env->ExceptionCheck()) { env->ExceptionClear(); component = nullptr; }
    if (!component) return "";
    std::string text = CallTextToString(env, component);
    env->DeleteLocalRef(component);
    return text;
}

static std::string ReadDisplayHealthPlayerCustomName121(JNIEnv* env, jobject entity) {
    if (!env || !entity) return "";
    if (!g_displayHealthEntityGetCustomName121) {
        jclass cls = env->GetObjectClass(entity);
        if (cls) {
            lc::EnsureMethodIDAnySig(env, cls, &g_displayHealthEntityGetCustomName121,
                {"getCustomName", "method_5772"},
                {"()Lnet/minecraft/network/chat/Component;",
                 "()Lnet/minecraft/class_2561;",
                 "()Lnet/minecraft/text/Text;"});
            env->DeleteLocalRef(cls);
        }
    }
    if (!g_displayHealthEntityGetCustomName121) return "";
    jobject component = env->CallObjectMethod(entity, g_displayHealthEntityGetCustomName121);
    if (env->ExceptionCheck()) { env->ExceptionClear(); component = nullptr; }
    if (!component) return "";
    std::string text = CallTextToString(env, component);
    env->DeleteLocalRef(component);
    return text;
}

static void EnsureDisplayHealthHologramClasses121(JNIEnv* env) {
    if (!env) return;
    if (g_displayHealthArmorStandClass121 && g_displayHealthTextDisplayClass121 &&
        g_displayHealthAreaEffectCloudClass121) {
        return;
    }
    const DWORD now = GetTickCount();
    if (g_displayHealthHologramResolveMs121 != 0 &&
        static_cast<LONG>(now - g_displayHealthHologramResolveMs121) < 0) {
        return;
    }
    g_displayHealthHologramResolveMs121 = now + 5000;
    if (!g_displayHealthArmorStandClass121) {
        const char* names[] = {
            "net.minecraft.class_1531",
            "net.minecraft.entity.decoration.ArmorStandEntity",
            "net.minecraft.world.entity.decoration.ArmorStand",
            nullptr
        };
        jclass c = LoadDisplayHealthClass121(env, names);
        if (c) { g_displayHealthArmorStandClass121 = (jclass)env->NewGlobalRef(c); env->DeleteLocalRef(c); }
    }
    if (!g_displayHealthTextDisplayClass121) {
        const char* names[] = {
            "net.minecraft.class_8113$class_8123",
            "net.minecraft.entity.decoration.DisplayEntity$TextDisplayEntity",
            "net.minecraft.world.entity.Display$TextDisplay",
            nullptr
        };
        jclass c = LoadDisplayHealthClass121(env, names);
        if (c) { g_displayHealthTextDisplayClass121 = (jclass)env->NewGlobalRef(c); env->DeleteLocalRef(c); }
    }
    if (!g_displayHealthAreaEffectCloudClass121) {
        const char* names[] = {
            "net.minecraft.class_1295",
            "net.minecraft.entity.AreaEffectCloudEntity",
            "net.minecraft.world.entity.AreaEffectCloud",
            nullptr
        };
        jclass c = LoadDisplayHealthClass121(env, names);
        if (c) { g_displayHealthAreaEffectCloudClass121 = (jclass)env->NewGlobalRef(c); env->DeleteLocalRef(c); }
    }
}

static std::string ReadDisplayHealthHologramEntityText121(JNIEnv* env, jobject entity) {
    if (!env || !entity) return "";
    std::string text = ReadDisplayHealthPlayerCustomName121(env, entity);
    if (!text.empty()) return text;
    if (g_displayHealthTextDisplayClass121 &&
        env->IsInstanceOf(entity, g_displayHealthTextDisplayClass121) == JNI_TRUE) {
        if (!g_displayHealthTextDisplayGetText121) {
            lc::EnsureMethodIDAnySig(env, g_displayHealthTextDisplayClass121, &g_displayHealthTextDisplayGetText121,
                {"method_48905", "getText"},
                {"()Lnet/minecraft/class_2561;",
                 "()Lnet/minecraft/text/Text;",
                 "()Lnet/minecraft/network/chat/Component;"});
        }
        if (g_displayHealthTextDisplayGetText121) {
            jobject comp = env->CallObjectMethod(entity, g_displayHealthTextDisplayGetText121);
            if (env->ExceptionCheck()) { env->ExceptionClear(); comp = nullptr; }
            if (comp) {
                text = CallTextToString(env, comp);
                env->DeleteLocalRef(comp);
            }
        }
    }
    if (env->ExceptionCheck()) env->ExceptionClear();
    return text;
}

static bool ReadDisplayHealthPassenger121(JNIEnv* env, jobject entity, const std::string& playerName,
                                          float* hpOut, std::string* sampleTextOut, int depth = 0) {
    if (!env || !entity || !hpOut || depth >= 3) return false;
    EnsureDisplayHealthHologramClasses121(env);
    if (!g_displayHealthEntityGetPassengers121) {
        jclass cls = env->GetObjectClass(entity);
        if (cls) {
            lc::EnsureMethodID(env, cls, &g_displayHealthEntityGetPassengers121,
                {"method_5685", "getPassengerList", "getPassengers"}, "()Ljava/util/List;");
            env->DeleteLocalRef(cls);
        }
    }
    if (!g_displayHealthEntityGetPassengers121) return false;
    jobject listObj = env->CallObjectMethod(entity, g_displayHealthEntityGetPassengers121);
    if (env->ExceptionCheck()) { env->ExceptionClear(); listObj = nullptr; }
    if (!listObj) return false;
    if (!g_displayHealthListSize121 || !g_displayHealthListGet121) {
        jclass listCls = env->FindClass("java/util/List");
        if (listCls) {
            g_displayHealthListSize121 = env->GetMethodID(listCls, "size", "()I");
            g_displayHealthListGet121 = env->GetMethodID(listCls, "get", "(I)Ljava/lang/Object;");
            if (env->ExceptionCheck()) {
                env->ExceptionClear();
                g_displayHealthListSize121 = nullptr;
                g_displayHealthListGet121 = nullptr;
            }
            env->DeleteLocalRef(listCls);
        } else if (env->ExceptionCheck()) {
            env->ExceptionClear();
        }
    }
    if (!g_displayHealthListSize121 || !g_displayHealthListGet121) {
        env->DeleteLocalRef(listObj);
        return false;
    }
    jint count = env->CallIntMethod(listObj, g_displayHealthListSize121);
    if (env->ExceptionCheck()) { env->ExceptionClear(); count = 0; }
    if (count > 8) count = 8;
    bool found = false;
    for (jint i = 0; i < count && !found; ++i) {
        jobject passenger = env->CallObjectMethod(listObj, g_displayHealthListGet121, i);
        if (env->ExceptionCheck()) { env->ExceptionClear(); continue; }
        if (!passenger) continue;
        const std::string text = ReadDisplayHealthHologramEntityText121(env, passenger);
        if (!text.empty()) {
            const aoko::display_health::Result parsed =
                aoko::display_health::ParseHologramHealthText(text, playerName);
            if (parsed.valid) {
                if (sampleTextOut) *sampleTextOut = text;
                *hpOut = parsed.hp;
                found = true;
            } else if (sampleTextOut && sampleTextOut->empty()) {
                *sampleTextOut = text;
            }
        }
        if (!found) {
            found = ReadDisplayHealthPassenger121(env, passenger, playerName, hpOut, sampleTextOut, depth + 1);
        }
        env->DeleteLocalRef(passenger);
    }
    env->DeleteLocalRef(listObj);
    return found;
}

struct DisplayHealthAnchor121 {
    double x, y, z;
    bool isSelf;
};

static std::string ReadDisplayHealthTabList121(JNIEnv* env, const std::string& playerName) {
    if (!env || !g_mcInstance || playerName.empty()) return "";
    if (!g_getConnectionMethod_121) {
        jclass mcCls = env->GetObjectClass(g_mcInstance);
        if (mcCls) {
            lc::EnsureMethodIDAnySig(env, mcCls, &g_getConnectionMethod_121,
                {"method_1558", "getConnection", "getNetworkHandler"},
                {"()Lnet/minecraft/class_634;",
                 "()Lnet/minecraft/client/multiplayer/ClientPacketListener;",
                 "()Lnet/minecraft/client/network/ClientPlayNetworkHandler;"});
            env->DeleteLocalRef(mcCls);
        }
    }
    if (!g_getConnectionMethod_121) return "";
    jobject connection = env->CallObjectMethod(g_mcInstance, g_getConnectionMethod_121);
    if (env->ExceptionCheck()) { env->ExceptionClear(); connection = nullptr; }
    if (!connection) return "";
    if (!g_connGetPlayerInfoByName_121) {
        EnsureModernNickHiderConnectionCaches(env, connection);
    }
    if (!g_connGetPlayerInfoByName_121) {
        env->DeleteLocalRef(connection);
        return "";
    }
    jstring jName = env->NewStringUTF(playerName.c_str());
    if (!jName) {
        env->DeleteLocalRef(connection);
        return "";
    }
    jobject info = env->CallObjectMethod(connection, g_connGetPlayerInfoByName_121, jName);
    env->DeleteLocalRef(jName);
    env->DeleteLocalRef(connection);
    if (env->ExceptionCheck()) { env->ExceptionClear(); info = nullptr; }
    if (!info) return "";
    if (!g_displayHealthPlayerInfoGetTabDisplayName121) {
        jclass infoCls = env->GetObjectClass(info);
        if (infoCls) {
            lc::EnsureMethodIDAnySig(env, infoCls, &g_displayHealthPlayerInfoGetTabDisplayName121,
                {"method_2971", "getDisplayName", "getTabListDisplayName"},
                {"()Lnet/minecraft/class_2561;",
                 "()Lnet/minecraft/text/Text;",
                 "()Lnet/minecraft/network/chat/Component;"});
            env->DeleteLocalRef(infoCls);
        }
    }
    std::string text;
    if (g_displayHealthPlayerInfoGetTabDisplayName121) {
        jobject component = env->CallObjectMethod(info, g_displayHealthPlayerInfoGetTabDisplayName121);
        if (env->ExceptionCheck()) { env->ExceptionClear(); component = nullptr; }
        if (component) {
            text = CallTextToString(env, component);
            env->DeleteLocalRef(component);
        }
    }
    env->DeleteLocalRef(info);
    return text;
}

static void CollectDisplayHealthHolograms121(JNIEnv* env, jobject worldObj,
                                             const std::vector<DisplayHealthAnchor121>& anchors,
                                             std::vector<DisplayHealthHologram121>& out) {
    out.clear();
    if (!env || !worldObj || anchors.empty()) return;
    const DWORD now = GetTickCount();
    {
        LockGuard lk(g_displayHealthStateMutex121);
        if (g_displayHealthHoloNextMs121 != 0 &&
            static_cast<LONG>(now - g_displayHealthHoloNextMs121) < 0) {
            out = g_displayHealthHoloCache121;
            return;
        }
    }
    EnsureDisplayHealthHologramClasses121(env);
    if (!g_displayHealthArmorStandClass121 && !g_displayHealthTextDisplayClass121 &&
        !g_displayHealthAreaEffectCloudClass121) {
        return;
    }
    if (!g_displayHealthWorldGetEntities121) {
        jclass worldCls = env->GetObjectClass(worldObj);
        if (worldCls) {
            lc::EnsureMethodID(env, worldCls, &g_displayHealthWorldGetEntities121,
                {"method_18112", "getEntities", "entitiesForRendering", "m_104812_"},
                "()Ljava/lang/Iterable;");
            env->DeleteLocalRef(worldCls);
        }
    }
    if (!g_displayHealthWorldGetEntities121) return;
    if (!g_displayHealthIterableIter121) {
        jclass itbCls = env->FindClass("java/lang/Iterable");
        if (itbCls) {
            g_displayHealthIterableIter121 = env->GetMethodID(itbCls, "iterator", "()Ljava/util/Iterator;");
            if (env->ExceptionCheck()) { env->ExceptionClear(); g_displayHealthIterableIter121 = nullptr; }
            env->DeleteLocalRef(itbCls);
        } else if (env->ExceptionCheck()) {
            env->ExceptionClear();
        }
    }
    if (!g_displayHealthIterHasNext121 || !g_displayHealthIterNext121) {
        jclass iterCls = env->FindClass("java/util/Iterator");
        if (iterCls) {
            g_displayHealthIterHasNext121 = env->GetMethodID(iterCls, "hasNext", "()Z");
            g_displayHealthIterNext121 = env->GetMethodID(iterCls, "next", "()Ljava/lang/Object;");
            if (env->ExceptionCheck()) {
                env->ExceptionClear();
                g_displayHealthIterHasNext121 = nullptr;
                g_displayHealthIterNext121 = nullptr;
            }
            env->DeleteLocalRef(iterCls);
        } else if (env->ExceptionCheck()) {
            env->ExceptionClear();
        }
    }
    if (!g_displayHealthIterableIter121 || !g_displayHealthIterHasNext121 || !g_displayHealthIterNext121) {
        return;
    }
    jobject iterable = env->CallObjectMethod(worldObj, g_displayHealthWorldGetEntities121);
    if (env->ExceptionCheck()) { env->ExceptionClear(); iterable = nullptr; }
    if (!iterable) return;
    jobject iter = env->CallObjectMethod(iterable, g_displayHealthIterableIter121);
    env->DeleteLocalRef(iterable);
    if (env->ExceptionCheck()) { env->ExceptionClear(); iter = nullptr; }
    if (!iter) return;
    int scanned = 0;
    while (scanned < 512 && out.size() < 64) {
        jboolean more = env->CallBooleanMethod(iter, g_displayHealthIterHasNext121);
        if (env->ExceptionCheck() || more != JNI_TRUE) {
            if (env->ExceptionCheck()) env->ExceptionClear();
            break;
        }
        jobject ent = env->CallObjectMethod(iter, g_displayHealthIterNext121);
        if (env->ExceptionCheck()) { env->ExceptionClear(); break; }
        if (!ent) continue;
        ++scanned;
        const bool isHolo =
            (g_displayHealthArmorStandClass121 && env->IsInstanceOf(ent, g_displayHealthArmorStandClass121) == JNI_TRUE) ||
            (g_displayHealthTextDisplayClass121 && env->IsInstanceOf(ent, g_displayHealthTextDisplayClass121) == JNI_TRUE) ||
            (g_displayHealthAreaEffectCloudClass121 && env->IsInstanceOf(ent, g_displayHealthAreaEffectCloudClass121) == JNI_TRUE);
        if (env->ExceptionCheck()) { env->ExceptionClear(); env->DeleteLocalRef(ent); continue; }
        if (!isHolo) {
            env->DeleteLocalRef(ent);
            continue;
        }
        double hx = 0.0, hy = 0.0, hz = 0.0;
        bool posOk = false;
        if (g_entityPosField_121 && g_vec3dX_121 && g_vec3dY_121 && g_vec3dZ_121) {
            jobject posVec = env->GetObjectField(ent, g_entityPosField_121);
            if (env->ExceptionCheck()) { env->ExceptionClear(); posVec = nullptr; }
            if (posVec) {
                hx = env->GetDoubleField(posVec, g_vec3dX_121);
                hy = env->GetDoubleField(posVec, g_vec3dY_121);
                hz = env->GetDoubleField(posVec, g_vec3dZ_121);
                env->DeleteLocalRef(posVec);
                if (env->ExceptionCheck()) env->ExceptionClear();
                else posOk = std::isfinite(hx) && std::isfinite(hy) && std::isfinite(hz);
            }
        }
        if (!posOk && g_getX_121 && g_getY_121 && g_getZ_121) {
            hx = CallDoubleNoArgs(env, ent, g_getX_121);
            hy = CallDoubleNoArgs(env, ent, g_getY_121);
            hz = CallDoubleNoArgs(env, ent, g_getZ_121);
            posOk = std::isfinite(hx) && std::isfinite(hy) && std::isfinite(hz);
        }
        bool nearAnyPlayer = false;
        if (posOk) {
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
        }
        if (nearAnyPlayer) {
            const std::string text = ReadDisplayHealthHologramEntityText121(env, ent);
            if (!text.empty()) {
                out.push_back({hx, hy, hz, text});
            }
        }
        env->DeleteLocalRef(ent);
    }
    env->DeleteLocalRef(iter);
    // Unconditional 500 ms cooldown regardless of whether holograms were found:
    // prevents walking 512 world entities on every scan pass in populated lobbies.
    LockGuard lk(g_displayHealthStateMutex121);
    g_displayHealthHoloCache121 = out;
    g_displayHealthHoloNextMs121 = now + 500;
}

static bool MatchDisplayHealthHologram121(const std::vector<DisplayHealthHologram121>& holograms,
                                          const std::vector<DisplayHealthAnchor121>& anchors,
                                          double px, double py, double pz,
                                          const std::string& playerName,
                                          float* hpOut, std::string* sampleTextOut) {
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
        // Do not borrow a hologram that sits strictly closer to another player.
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

static void UpdatePlayerListOverlay(JNIEnv* env) {
    Config cfg;
    { LockGuard lk(g_configMutex); cfg = g_config; }
    bool fightStatusActive = cfg.fightStatus;
    if (fightStatusActive) {
        LockGuard lk(g_jniStateMtx);
        fightStatusActive = !g_jniGuiOpen;
    }
    if (cfg.fightStatus && !fightStatusActive) ResetFightStatusState121();
    // Hide vanilla tags belongs to the Nametags module: disabling Nametags must
    // restore the scoreboard even if the Hide vanilla tags checkbox stays on.
    const bool hideVanillaTags = cfg.nametags && cfg.nametagHideVanilla;
    const bool restoreVanillaTags = (!hideVanillaTags &&
        (g_nametagSuppressionActive_121 || g_nametagSuppressionScoreboard_121 != nullptr ||
         !g_modifiedTeamVisibility_121.empty() || !g_lcHideTagsMembers_121.empty()));
    bool suppressionAppliedThisPass = false;
    bool suppressionAttemptedThisPass = false;

    DWORD now = GetTickCount();
    // Visual player snapshots run at natural 20 Hz tick cadence, completely
    // independent of AimAssist/Triggerbot. Poll the cached tick field on a
    // 15 ms beat so we catch tick edges promptly without spinning at 125 Hz.
    static thread_local int s_lastVisualPlayerTick121 = -1;
    static thread_local bool s_visualTickSeeded121 = false;
    EnsureClosestPlayerCaches(env);
    if (!g_mcInstance || !g_worldField_121 || !g_playerField_121) {
        if (cfg.fightStatus) ResetFightStatusState121();
        return;
    }

    jobject worldObj = env->GetObjectField(g_mcInstance, g_worldField_121);
    jobject selfObj = env->GetObjectField(g_mcInstance, g_playerField_121);
    if (env->ExceptionCheck()) { env->ExceptionClear(); worldObj = nullptr; selfObj = nullptr; }
    if (!worldObj || !selfObj) {
        s_visualTickSeeded121 = false;
        if (g_nametagSuppressionActive_121 || g_nametagSuppressionScoreboard_121 ||
            !g_modifiedTeamVisibility_121.empty() || !g_lcHideTagsMembers_121.empty()) {
            ResetNametagSuppressionCaches121(env, "world-or-player-null");
        }
        if (worldObj) env->DeleteLocalRef(worldObj);
        if (selfObj) env->DeleteLocalRef(selfObj);
        if (cfg.fightStatus) ResetFightStatusState121();
        return;
    }

    if (TrackSuppressionWorldContext121(env, worldObj)) {
        // The world object changed during this producer pass. Do not continue
        // walking entities or scoreboard state from the old context after the
        // transition guard has invalidated its caches.
        s_visualTickSeeded121 = false;
        env->DeleteLocalRef(worldObj);
        env->DeleteLocalRef(selfObj);
        if (cfg.fightStatus) ResetFightStatusState121();
        return;
    }

    int curVisualTick = -1;
    const bool haveVisualTick = ReadAutoRodPlayerTick121(env, selfObj, &curVisualTick);
    const bool tickAdvanced = haveVisualTick && (!s_visualTickSeeded121 || curVisualTick != s_lastVisualPlayerTick121);
    if (!tickAdvanced && (now - g_lastPlayerListUpdateMs < lc::kPlayerOverlayIntervalMs)) {
        env->DeleteLocalRef(worldObj);
        env->DeleteLocalRef(selfObj);
        return;
    }
    if (haveVisualTick) {
        s_lastVisualPlayerTick121 = curVisualTick;
        s_visualTickSeeded121 = true;
    }
    g_lastPlayerListUpdateMs = now;

    EnsureEntityMethods(env, selfObj);
    const std::string localAccountName = !g_nickHiderOriginalProfileName_121.empty()
        ? g_nickHiderOriginalProfileName_121
        : GetStablePlayerName(env, selfObj);
    lc::SetNickHiderJvmtiLocalName(localAccountName);
    bool suppressionMappingsReady = true;
    bool suppressionRestoreReady = true;
    if (hideVanillaTags || restoreVanillaTags || g_nametagSuppressionActive_121) {
        bool shouldAttemptResolve = (g_nextNametagSuppressionResolveRetryMs_121 == 0) || (now >= g_nextNametagSuppressionResolveRetryMs_121);
        if (shouldAttemptResolve) {
            suppressionMappingsReady = EnsureNametagSuppressionTeamMappings121(env, worldObj);
            if (suppressionMappingsReady) {
                g_nametagSuppressionResolveRetryCount_121 = 0;
                g_nextNametagSuppressionResolveRetryMs_121 = 0;
            } else {
                g_nametagSuppressionResolveRetryCount_121++;
                DWORD backoffMs = (DWORD)(150 + (std::min)(3000, g_nametagSuppressionResolveRetryCount_121 * 250));
                g_nextNametagSuppressionResolveRetryMs_121 = now + backoffMs;
            }
        } else {
            suppressionMappingsReady = AreNametagSuppressionCoreMappingsReady121();
        }
        suppressionRestoreReady = AreNametagSuppressionRestoreMappingsReady121();
    }

    if ((hideVanillaTags || restoreVanillaTags) && !suppressionMappingsReady && !g_loggedNametagSuppressionUnavailable_121) {
        g_loggedNametagSuppressionUnavailable_121 = true;
        Log("NametagHideVanilla: modern team-visibility mappings unresolved; fail-open (vanilla nametags remain visible).");
        LogNametagSuppressionMissingMappings121(env, worldObj);
    }
    if (hideVanillaTags && suppressionMappingsReady && !suppressionRestoreReady) {
        suppressionMappingsReady = false;
        if (!g_loggedNametagRestoreUnavailable_121) {
            g_loggedNametagRestoreUnavailable_121 = true;
            Log("NametagHideVanilla: restore mappings are incomplete; suppression disabled to avoid stuck hidden tags.");
            LogNametagSuppressionMissingMappings121(env, worldObj);
        }
    }
    if (restoreVanillaTags) {
        if (g_nametagSuppressionScoreboard_121) {
            RestoreVanillaNametagSuppression121(env, g_nametagSuppressionScoreboard_121);
            env->DeleteGlobalRef(g_nametagSuppressionScoreboard_121);
            g_nametagSuppressionScoreboard_121 = nullptr;
        } else {
            jobject restoreScoreboard = GetScoreboard121(env, worldObj);
            if (restoreScoreboard) {
                RestoreVanillaNametagSuppression121(env, restoreScoreboard);
                env->DeleteLocalRef(restoreScoreboard);
            } else {
                for (auto& entry : g_modifiedTeamVisibility_121) {
                    if (entry.second && env) env->DeleteGlobalRef(entry.second);
                }
                g_modifiedTeamVisibility_121.clear();
                g_lcHideTagsMembers_121.clear();
            }
        }
        g_nametagSuppressionActive_121 = false;
    }

    DiscoverWorldPlayersListField(env, worldObj);
    if (!g_worldPlayersListField_121) {
        env->DeleteLocalRef(worldObj);
        env->DeleteLocalRef(selfObj);
        if (cfg.fightStatus) ResetFightStatusState121();
        return;
    }

    jobject listObj = env->GetObjectField(worldObj, g_worldPlayersListField_121);
    if (env->ExceptionCheck()) { env->ExceptionClear(); listObj = nullptr; }
    if (!listObj) { env->DeleteLocalRef(worldObj); env->DeleteLocalRef(selfObj); if (cfg.fightStatus) ResetFightStatusState121(); return; }

    // Use Collection.toArray() — one CallObjectMethod instead of N get(i) calls
    jclass colCls2 = env->FindClass("java/util/Collection");
    jmethodID mToArr = colCls2 ? env->GetMethodID(colCls2, "toArray", "()[Ljava/lang/Object;") : nullptr;
    if (env->ExceptionCheck()) { env->ExceptionClear(); mToArr = nullptr; }
    if (colCls2) env->DeleteLocalRef(colCls2);
    if (!mToArr) { env->DeleteLocalRef(listObj); env->DeleteLocalRef(worldObj); env->DeleteLocalRef(selfObj); if (cfg.fightStatus) ResetFightStatusState121(); return; }

    jobjectArray entArr = (jobjectArray)env->CallObjectMethod(listObj, mToArr);
    if (env->ExceptionCheck()) { env->ExceptionClear(); entArr = nullptr; }
    if (!entArr) { env->DeleteLocalRef(listObj); env->DeleteLocalRef(worldObj); env->DeleteLocalRef(selfObj); if (cfg.fightStatus) ResetFightStatusState121(); return; }
    
    int size = (int)env->GetArrayLength(entArr);
    int maxPlayersToProcess = size; // Process all players to avoid target flickering
    if (maxPlayersToProcess > 200) maxPlayersToProcess = 200; // safety sanity limit

    jobject hideScoreboardObj = nullptr;
    jobject hideTeamObj = nullptr;
    if (hideVanillaTags && suppressionMappingsReady) {
        hideScoreboardObj = GetScoreboard121(env, worldObj);
        if (hideScoreboardObj) {
            if (g_nametagSuppressionScoreboard_121 &&
                env->IsSameObject(g_nametagSuppressionScoreboard_121, hideScoreboardObj) == JNI_FALSE) {
                RestoreVanillaNametagSuppression121(env, g_nametagSuppressionScoreboard_121);
                env->DeleteGlobalRef(g_nametagSuppressionScoreboard_121);
                g_nametagSuppressionScoreboard_121 = nullptr;
            }
            if (!g_nametagSuppressionScoreboard_121) {
                g_nametagSuppressionScoreboard_121 = env->NewGlobalRef(hideScoreboardObj);
                if (env->ExceptionCheck()) { env->ExceptionClear(); g_nametagSuppressionScoreboard_121 = nullptr; }
            }
            if (g_nametagSuppressionScoreboard_121) {
                hideTeamObj = EnsureNametagHideTeam121(env, hideScoreboardObj);
            }
            if (!hideTeamObj && !g_loggedNametagSuppressionUnavailable_121) {
                g_loggedNametagSuppressionUnavailable_121 = true;
                Log("NametagHideVanilla: modern hide team unavailable; fail-open (vanilla nametags remain visible).");
            }
        } else if (!g_loggedNametagSuppressionUnavailable_121) {
            g_loggedNametagSuppressionUnavailable_121 = true;
            Log("NametagHideVanilla: modern scoreboard unavailable; fail-open (vanilla nametags remain visible).");
        }
    }

    const bool needDisplayHealth =
        cfg.closestPlayer || fightStatusActive || cfg.playerEsp || (cfg.nametags && cfg.nametagHealth);
    DisplayHealthObjective121 displayHealthObjective;
    if (needDisplayHealth) displayHealthObjective = OpenDisplayHealthObjective121(env, worldObj);

    // Accumulate in localList; atomically publish to g_playerList at scope exit.
    std::vector<PlayerData121> localList;
    struct PublishOnExit {
        std::vector<PlayerData121>& local;
        ~PublishOnExit() {
            auto snap = std::make_shared<std::vector<PlayerData121>>(local);
            g_playerSnapSlot121.store(snap);
            LockGuard lk(g_playerListMutex);
            g_playerList.swap(local);
        }
    } pub{localList};

    // Fight Status distance must use the local entity position; camera state is
    // retained for the other overlays and for render-time projection only.
    BgCamState managedProjectionCamera;
    {
        LockGuard lk(g_bgCamMutex);
        managedProjectionCamera = g_bgCamState;
    }
    OverlayViewport121 managedProjectionViewport;
    const bool canProjectManagedAim =
        (cfg.aimAssist || cfg.triggerbot) &&
        managedProjectionCamera.camFound &&
        ReadOverlayViewport121(&managedProjectionViewport);

    double sx = 0, sy = 0, sz = 0;
    if (fightStatusActive) {
        sx = CallDoubleNoArgs(env, selfObj, g_getX_121);
        sy = CallDoubleNoArgs(env, selfObj, g_getY_121);
        sz = CallDoubleNoArgs(env, selfObj, g_getZ_121);
    } else {
        sx = managedProjectionCamera.camX;
        sy = managedProjectionCamera.camY;
        sz = managedProjectionCamera.camZ;
        if (sx == 0 && sy == 0 && sz == 0) {
            sx = CallDoubleNoArgs(env, selfObj, g_getX_121);
            sy = CallDoubleNoArgs(env, selfObj, g_getY_121);
            sz = CallDoubleNoArgs(env, selfObj, g_getZ_121);
        }
    }

    // Read the local player tick once per scan so RenderOverlayPanels and
    // SendState can align render-thread partialTicks to the sampled tick.
    int32_t scanWorldTick = 0;
    bool scanHasWorldTick = false;
    EnsureEntityMethods(env, selfObj);
    if (g_tickCountField_121) {
        const jint t = env->GetIntField(selfObj, g_tickCountField_121);
        if (!env->ExceptionCheck()) {
            scanWorldTick = static_cast<int32_t>(t);
            scanHasWorldTick = true;
        } else {
            env->ExceptionClear();
        }
    }

    FightStatusLocalSample121 localFightSample;
    if (fightStatusActive && g_getHealth_121) {
        float health = env->CallFloatMethod(selfObj, g_getHealth_121);
        if (!env->ExceptionCheck() && std::isfinite(health)) {
            float absorption = 0.0f;
            if (g_getAbsorptionAmount_121) {
                absorption = env->CallFloatMethod(selfObj, g_getAbsorptionAmount_121);
                if (env->ExceptionCheck() || !std::isfinite(absorption)) {
                    env->ExceptionClear();
                    absorption = 0.0f;
                }
            }
            fightstatus::ArmorProfile armor;
            if (g_getArmor_121)
                armor = fightstatus::ArmorProfile::Modern((float)GetEntityArmor(env, selfObj), 0.0f);
            localFightSample.telemetry = fightstatus::CombatantTelemetry(
                health, absorption, armor, (std::max)(20.0f, health));
        } else {
            env->ExceptionClear();
        }
        if (g_hurtTimeField_121) {
            localFightSample.hurtTime = env->GetIntField(selfObj, g_hurtTimeField_121);
            if (!env->ExceptionCheck()) localFightSample.hurtTimeAvailable = true;
            else env->ExceptionClear();
        }
    }

    // 1. Fetch lightweight info (XYZ + previous-tick XYZ for smooth interpolation).
    struct LightweightEntity {
        jobject obj;
        double dist;
        double x, y, z;
        double prevX, prevY, prevZ;
        bool hasPrevPos;
    };
    std::vector<LightweightEntity> lwList;

    for (int i = 0; i < maxPlayersToProcess; i++) {
        jobject entObj = env->GetObjectArrayElement(entArr, i);
        if (env->ExceptionCheck()) { env->ExceptionClear(); entObj = nullptr; }
        if (!entObj) continue;

        // Skip self
        if (env->IsSameObject(entObj, selfObj)) { env->DeleteLocalRef(entObj); continue; }

        EnsureEntityMethods(env, entObj);
        if (hideVanillaTags && g_nametagSuppressionScoreboard_121 && hideScoreboardObj && hideTeamObj) {
            std::string suppressionName = GetScoreboardHolderName(env, entObj);
            if (!suppressionName.empty() && !LooksLikeFakePlayerLine(suppressionName)) {
                suppressionAttemptedThisPass = true;
                bool applied = ApplyVanillaNametagSuppression121(env, hideScoreboardObj, hideTeamObj, suppressionName);
                if (applied) suppressionAppliedThisPass = true;
            }
        }
        double ex = 0, ey = 0, ez = 0;
        // Prefer direct Entity.pos field (zero CallDoubleMethod)
        if (g_entityPosField_121 && g_vec3dX_121 && g_vec3dY_121 && g_vec3dZ_121) {
            jobject posVec = env->GetObjectField(entObj, g_entityPosField_121);
            if (env->ExceptionCheck()) { env->ExceptionClear(); posVec = nullptr; }
            if (posVec) {
                ex = env->GetDoubleField(posVec, g_vec3dX_121);
                ey = env->GetDoubleField(posVec, g_vec3dY_121);
                ez = env->GetDoubleField(posVec, g_vec3dZ_121);
                env->ExceptionClear();
                env->DeleteLocalRef(posVec);
            } else {
                ex = CallDoubleNoArgs(env, entObj, g_getX_121);
                ey = CallDoubleNoArgs(env, entObj, g_getY_121);
                ez = CallDoubleNoArgs(env, entObj, g_getZ_121);
            }
        } else {
            ex = CallDoubleNoArgs(env, entObj, g_getX_121);
            ey = CallDoubleNoArgs(env, entObj, g_getY_121);
            ez = CallDoubleNoArgs(env, entObj, g_getZ_121);
        }
        double prevX = ex, prevY = ey, prevZ = ez;
        bool hasPrevPos = false;
        if (g_prevX_121 && g_prevY_121 && g_prevZ_121) {
            double rx = env->GetDoubleField(entObj, g_prevX_121);
            double ry = env->GetDoubleField(entObj, g_prevY_121);
            double rz = env->GetDoubleField(entObj, g_prevZ_121);
            if (env->ExceptionCheck()) {
                env->ExceptionClear();
            } else if (std::isfinite(rx) && std::isfinite(ry) && std::isfinite(rz)) {
                prevX = rx;
                prevY = ry;
                prevZ = rz;
                hasPrevPos = true;
            }
        }
        double dx = ex - sx, dy = ey - sy, dz = ez - sz;
        double dist = sqrt(dx*dx + dy*dy + dz*dz);
        if (dist != dist) { env->DeleteLocalRef(entObj); continue; }

        lwList.push_back({entObj, dist, ex, ey, ez, prevX, prevY, prevZ, hasPrevPos});
    }
    env->DeleteLocalRef(entArr);

    // Sort by distance
    std::sort(lwList.begin(), lwList.end(), [](const LightweightEntity& a, const LightweightEntity& b) {
        return a.dist < b.dist;
    });

    // 2. Process heavy JNI only on nearest N (config-driven).
    // Fast path: use HelperBridge to pack all entity data in one JNI call.
    int processedCount = 0;
    bool usedHelper = false;
    const bool needHeldItem = (cfg.nametagShowHeldItem && (cfg.nametags || cfg.closestPlayer)) || cfg.fireballWarning;
    // The renderer projector is only callable on this background JNI thread.
    // Its screen coordinates are stale by the next swap frame during fast turns,
    // so render-time angle projection owns Fabric visual placement instead.
    const bool cacheRendererScreenPoints = false;
    jobject gameRendererForProjection = nullptr;
    if (cacheRendererScreenPoints && g_gameRendererProjectPointToScreen_121 && g_gameRendererField_121) {
        gameRendererForProjection = env->GetObjectField(g_mcInstance, g_gameRendererField_121);
        if (env->ExceptionCheck()) { env->ExceptionClear(); gameRendererForProjection = nullptr; }
    }
    static DWORD s_dhPlayerLogMs = 0;
    const bool logDisplayHealthSample = needDisplayHealth && (now - s_dhPlayerLogMs >= 5000);
    bool loggedDisplayHealthSample = false;
    bool hologramsCollected = false;
    std::vector<DisplayHealthAnchor121> hologramAnchors;
    std::vector<DisplayHealthHologram121> worldHolograms;
    auto ensureWorldHolograms = [&]() {
        if (hologramsCollected) return;
        hologramsCollected = true;
        hologramAnchors.reserve(lwList.size() + 1);
        for (const auto& item : lwList) {
            hologramAnchors.push_back({item.x, item.y, item.z, false});
        }
        // Include the local player's feet position so self-holograms are not
        // borrowed by an opponent standing within melee range.
        double selfX = sx, selfY = sy, selfZ = sz;
        if (!fightStatusActive && selfObj && g_getX_121 && g_getY_121 && g_getZ_121) {
            selfX = CallDoubleNoArgs(env, selfObj, g_getX_121);
            selfY = CallDoubleNoArgs(env, selfObj, g_getY_121);
            selfZ = CallDoubleNoArgs(env, selfObj, g_getZ_121);
        }
        if (std::isfinite(selfX) && std::isfinite(selfY) && std::isfinite(selfZ)) {
            hologramAnchors.push_back({selfX, selfY, selfZ, true});
        }
        CollectDisplayHealthHolograms121(env, worldObj, hologramAnchors, worldHolograms);
    };
    auto resolvePlayerDisplayHealth = [&](const LightweightEntity& lw, const std::string& stableName,
                                          double rawHp, double* displayHp, bool* displayHealthValid) {
        *displayHp = rawHp;
        *displayHealthValid = false;
        if (!needDisplayHealth || !lw.obj) return;
        float objectiveHp = 0.0f;
        if (ReadDisplayHealthObjectiveScore121(env, displayHealthObjective, lw.obj, &objectiveHp)) {
            *displayHp = objectiveHp;
            *displayHealthValid = true;
            if (logDisplayHealthSample && !loggedDisplayHealthSample) {
                loggedDisplayHealthSample = true;
                s_dhPlayerLogMs = now;
                Log("DisplayHealth: sample player='" + stableName +
                    "' source=objective rawHp=" + std::to_string(rawHp) +
                    " displayHp=" + std::to_string(objectiveHp));
            }
            return;
        }
        float passengerHp = 0.0f;
        std::string passengerSample;
        if (ReadDisplayHealthPassenger121(env, lw.obj, stableName, &passengerHp, &passengerSample)) {
            *displayHp = passengerHp;
            *displayHealthValid = true;
            if (logDisplayHealthSample && !loggedDisplayHealthSample) {
                loggedDisplayHealthSample = true;
                s_dhPlayerLogMs = now;
                Log("DisplayHealth: sample player='" + stableName +
                    "' source=passenger rawHp=" + std::to_string(rawHp) +
                    " text='" + passengerSample +
                    "' displayHp=" + std::to_string(passengerHp));
            }
            return;
        }
        const std::string playerLabel = ReadDisplayHealthPlayerLabel121(env, lw.obj);
        const std::string customName = ReadDisplayHealthPlayerCustomName121(env, lw.obj);
        const aoko::display_health::Result parsed =
            aoko::display_health::ParsePlayerLabelHealth(playerLabel, stableName, customName);
        if (parsed.valid) {
            *displayHp = parsed.hp;
            *displayHealthValid = true;
            if (logDisplayHealthSample && !loggedDisplayHealthSample) {
                loggedDisplayHealthSample = true;
                s_dhPlayerLogMs = now;
                Log("DisplayHealth: sample player='" + stableName +
                    "' source=label rawHp=" + std::to_string(rawHp) +
                    " label='" + playerLabel + "' displayHp=" + std::to_string(*displayHp));
            }
            return;
        }
        ensureWorldHolograms();
        float hologramHp = 0.0f;
        std::string hologramSample;
        if (MatchDisplayHealthHologram121(worldHolograms, hologramAnchors,
                                          lw.x, lw.y, lw.z, stableName,
                                          &hologramHp, &hologramSample)) {
            *displayHp = hologramHp;
            *displayHealthValid = true;
            if (logDisplayHealthSample && !loggedDisplayHealthSample) {
                loggedDisplayHealthSample = true;
                s_dhPlayerLogMs = now;
                Log("DisplayHealth: sample player='" + stableName +
                    "' source=hologram rawHp=" + std::to_string(rawHp) +
                    " text='" + hologramSample +
                    "' displayHp=" + std::to_string(hologramHp));
            }
            return;
        }
        const std::string tabLabel = ReadDisplayHealthTabList121(env, stableName);
        if (!tabLabel.empty()) {
            const aoko::display_health::Result tabParsed =
                aoko::display_health::ParsePlayerLabelHealth(tabLabel, stableName);
            if (tabParsed.valid) {
                *displayHp = tabParsed.hp;
                *displayHealthValid = true;
                if (logDisplayHealthSample && !loggedDisplayHealthSample) {
                    loggedDisplayHealthSample = true;
                    s_dhPlayerLogMs = now;
                    Log("DisplayHealth: sample player='" + stableName +
                        "' source=tablist rawHp=" + std::to_string(rawHp) +
                        " text='" + tabLabel +
                        "' displayHp=" + std::to_string(*displayHp));
                }
                return;
            }
        }
        if (displayHealthObjective.sidebarObjective &&
            displayHealthObjective.sidebarKind != aoko::display_health::OBJECTIVE_NONE) {
            DisplayHealthObjective121 sbCtx;
            sbCtx.scoreboard = displayHealthObjective.scoreboard;
            sbCtx.objective = displayHealthObjective.sidebarObjective;
            sbCtx.kind = displayHealthObjective.sidebarKind;
            float sidebarHp = 0.0f;
            if (ReadDisplayHealthObjectiveScore121(env, sbCtx, lw.obj, &sidebarHp)) {
                *displayHp = sidebarHp;
                *displayHealthValid = true;
                if (logDisplayHealthSample && !loggedDisplayHealthSample) {
                    loggedDisplayHealthSample = true;
                    s_dhPlayerLogMs = now;
                    Log("DisplayHealth: sample player='" + stableName +
                        "' source=sidebar rawHp=" + std::to_string(rawHp) +
                        " displayHp=" + std::to_string(sidebarHp));
                }
                return;
            }
        }
        if (logDisplayHealthSample && !loggedDisplayHealthSample) {
            loggedDisplayHealthSample = true;
            s_dhPlayerLogMs = now;
            Log("DisplayHealth: sample player='" + stableName +
                "' source=label rawHp=" + std::to_string(rawHp) +
                " objKind=" + std::to_string((int)displayHealthObjective.kind) +
                " label='" + playerLabel + "' custom='" + customName +
                "' tab='" + tabLabel +
                "' pass='" + passengerSample + "' holo='" + hologramSample +
                "' holoCount=" + std::to_string(worldHolograms.size()) +
                " valid=0 displayHp=" + std::to_string(*displayHp));
        }
    };
    // Only advance sampleMs when the entity's tick position actually changes so
    // fast 5 ms AimAssist/Triggerbot polls never cause a 200 Hz sawtooth reset.
    struct PlayerTickStamp121 {
        double prevX = 0.0, prevY = 0.0, prevZ = 0.0;
        double curX = 0.0, curY = 0.0, curZ = 0.0;
        DWORD sampleMs = 0;
        DWORD lastSeenMs = 0;
    };
    static thread_local std::unordered_map<std::string, PlayerTickStamp121> s_playerTickStamps;
    for (auto it = s_playerTickStamps.begin(); it != s_playerTickStamps.end(); ) {
        if ((DWORD)(now - it->second.lastSeenMs) > 5000) it = s_playerTickStamps.erase(it);
        else ++it;
    }

    auto visualScan = g_visuals.begin(env, g_mcInstance, selfObj, true,
        g_crosshairTargetField_121, nullptr, g_entityHitResultClass_121,
        cfg.closestPlayer && cfg.closestPlayerMode == 2);
    auto appendPlayer = [&](const std::string& name, const LightweightEntity& lw,
                            double hp, bool healthAvailable, double absorption,
                            int armor, bool armorAvailable, int hurtTime,
                            bool hurtTimeAvailable, const std::string& held,
                            double displayHp, bool displayHealthValid) {
        PlayerData121 data{};
        data.name = lc::ReplaceNickHiderText(name, cfg.nickHiderEnabled, localAccountName, cfg.nickHiderAlias);
        data.jsonEscapedName.clear();
        data.jsonEscapedName.reserve(data.name.size() + 8);
        lc::transport::AppendJsonEscapedString(data.jsonEscapedName, data.name);
        data.aimChecks = lc::aimassist::PassedFilters(env, selfObj, lw.obj, cfg, name, lw.dist, true);
        data.stableName = name;
        if (visualScan.attacked || visualScan.crosshair)
            visualScan.observe(env, lw.obj, lc::StableFightStatusId(name), lw.x, lw.y, lw.z, g_hurtTimeField_121);
        data.dist = lw.dist;
        data.ex = lw.x; data.ey = lw.y; data.ez = lw.z;
        data.prevX = lw.prevX; data.prevY = lw.prevY; data.prevZ = lw.prevZ;
        data.hasPrevPos = lw.hasPrevPos;
        auto& stamp = s_playerTickStamps[name];
        const bool tickMoved = stamp.lastSeenMs == 0 ||
            lw.x != stamp.curX || lw.y != stamp.curY || lw.z != stamp.curZ ||
            lw.prevX != stamp.prevX || lw.prevY != stamp.prevY || lw.prevZ != stamp.prevZ;
        if (tickMoved) {
            stamp.prevX = lw.prevX; stamp.prevY = lw.prevY; stamp.prevZ = lw.prevZ;
            stamp.curX = lw.x; stamp.curY = lw.y; stamp.curZ = lw.z;
            stamp.sampleMs = now;
        }
        stamp.lastSeenMs = now;
        data.sampleMs = stamp.sampleMs;
        data.worldTick = scanWorldTick;
        data.hasWorldTick = scanHasWorldTick;
        data.hp = hp;
        data.displayHp = displayHp;
        data.absorption = absorption;
        data.armor = armor;
        data.hurtTime = hurtTime;
        data.healthAvailable = healthAvailable;
        data.displayHealthValid = displayHealthValid;
        if (needDisplayHealth && healthAvailable) {
            const uint64_t trustKey = static_cast<uint64_t>(lc::StableFightStatusId(name));
            LockGuard lk(g_displayHealthStateMutex121);
            g_rawHealthTrust121.observe(trustKey, static_cast<float>(hp),
                                        displayHealthValid, static_cast<float>(displayHp),
                                        static_cast<uint64_t>(now));
            data.rawSpoofed = !g_rawHealthTrust121.rawTrusted(trustKey, static_cast<float>(hp));
        }
        data.armorAvailable = armorAvailable;
        data.hurtTimeAvailable = hurtTimeAvailable;
        data.heldItem = held;
        if (canProjectManagedAim) {
            const LegoVec3 cameraPosition = {
                managedProjectionCamera.camX,
                managedProjectionCamera.camY,
                managedProjectionCamera.camZ
            };
            auto projectBodyPoint = [&](double worldX, double worldY, double worldZ,
                                        float* outX, float* outY) -> bool {
                const LegoVec3 point = { worldX, worldY, worldZ };
                return managedProjectionCamera.matsOk
                    ? WorldToScreen(
                        point,
                        cameraPosition,
                        managedProjectionCamera.view,
                        managedProjectionCamera.proj,
                        managedProjectionViewport.width,
                        managedProjectionViewport.height,
                        outX,
                        outY)
                    : WorldToScreen_Angles(
                        point,
                        cameraPosition,
                        managedProjectionCamera.yaw,
                        managedProjectionCamera.pitch,
                        managedProjectionCamera.fov,
                        managedProjectionViewport.width,
                        managedProjectionViewport.height,
                        outX,
                        outY);
            };
            data.hasManagedScreenPoint = lc::aimassist::SelectClosestBodyPoint(
                lw.x,
                lw.y,
                lw.z,
                managedProjectionViewport.width,
                managedProjectionViewport.height,
                projectBodyPoint,
                &data.managedScreenX,
                &data.managedScreenY);
            if (cfg.aimAssist && cfg.aimAssistArea && lw.dist <= 12.0)
                data.hasAimPoint = lc::aimassist::SelectClosestBodyPoint(lw.x, lw.y, lw.z,
                    managedProjectionViewport.width, managedProjectionViewport.height,
                    projectBodyPoint, &data.aimX, &data.aimY, cfg.aimAssistArea);
        }
        if (gameRendererForProjection) {
            data.hasScreenPoint = ProjectWorldPointToScreen121(
                env, gameRendererForProjection, LegoVec3{lw.x, lw.y + 0.95, lw.z},
                &data.screenX, &data.screenY);
            data.hasNametagScreenPoint = ProjectWorldPointToScreen121(
                env, gameRendererForProjection, LegoVec3{lw.x, lw.y + 1.9, lw.z},
                &data.nametagScreenX, &data.nametagScreenY);
        }
        localList.emplace_back(std::move(data));
    };

    // Fireball Warning needs per-entity held-item strings the helper does not pack,
    // so it takes the slow per-entity JNI loop below instead of this batched path.
    if (HelperBridge::IsLoaded() && !hideVanillaTags && !fightStatusActive && !cfg.fireballWarning) {
        // Build a java.util.List view from lwList objects for the helper.
        // We pass listObj directly (already the world players list) and let the
        // helper iterate it; selfObj is passed so the helper skips the local player.
        // Reflection handles: use global refs cached during discovery.
        // fPosVec / vec fields: g_entityPosField_121 / g_vec3dX_121 etc. are jfieldIDs,
        // not reflect.Field objects — pass nullptr and let the helper use getX/Y/Z methods.
        // mGetX/Y/Z / mGetHealth: wrap jmethodID as reflect.Method via ToReflectedMethod.
        // To avoid the ToReflectedMethod overhead every call, cache the reflect.Method globals.
        static jobject s_reflGetX = nullptr, s_reflGetY = nullptr, s_reflGetZ = nullptr;
        static jobject s_reflGetHealth = nullptr, s_reflGetName = nullptr;

        if (!s_reflGetX && g_getX_121 && g_mcInstance) {
            // Resolve the entity class to get ToReflectedMethod
            jclass entCls = nullptr;
            if (g_mcInstance) {
                jobject plObj = g_playerField_121 ? env->GetObjectField(g_mcInstance, g_playerField_121) : nullptr;
                if (plObj) { entCls = env->GetObjectClass(plObj); env->DeleteLocalRef(plObj); }
            }
            if (entCls) {
                jobject r = env->ToReflectedMethod(entCls, g_getX_121, JNI_FALSE);
                if (!env->ExceptionCheck() && r) s_reflGetX = env->NewGlobalRef(r);
                else env->ExceptionClear();
                if (r) env->DeleteLocalRef(r);

                r = env->ToReflectedMethod(entCls, g_getY_121, JNI_FALSE);
                if (!env->ExceptionCheck() && r) s_reflGetY = env->NewGlobalRef(r);
                else env->ExceptionClear();
                if (r) env->DeleteLocalRef(r);

                r = env->ToReflectedMethod(entCls, g_getZ_121, JNI_FALSE);
                if (!env->ExceptionCheck() && r) s_reflGetZ = env->NewGlobalRef(r);
                else env->ExceptionClear();
                if (r) env->DeleteLocalRef(r);

                if (g_getHealth_121) {
                    r = env->ToReflectedMethod(entCls, g_getHealth_121, JNI_FALSE);
                    if (!env->ExceptionCheck() && r) s_reflGetHealth = env->NewGlobalRef(r);
                    else env->ExceptionClear();
                    if (r) env->DeleteLocalRef(r);
                }
                env->DeleteLocalRef(entCls);
            }
        }

        if (s_reflGetX && s_reflGetY && s_reflGetZ) {
            HelperBridge::EntityFrame frame;
            int n = HelperBridge::CollectEntities(
                env, listObj, selfObj,
                nullptr,       // fPosVec (use method path)
                nullptr, nullptr, nullptr,  // fVecX/Y/Z
                s_reflGetX, s_reflGetY, s_reflGetZ,
                s_reflGetHealth, s_reflGetName,
                frame);

            if (n >= 0) {
                usedHelper = true;
                // Merge helper results with lwList distance data
                // (helper iterates in list order; lwList is sorted by distance)
                // Build a name→snapshot map for O(1) lookup
                std::unordered_map<std::string, const HelperBridge::EntitySnapshot*> snapMap;
                for (auto& snap : frame.entities) {
                    if (!snap.name.empty()) snapMap[snap.name] = &snap;
                }

                for (auto& lw : lwList) {
                    if (processedCount >= maxPlayersToProcess) { env->DeleteLocalRef(lw.obj); continue; }
                    // Get name via stable helper (still one JNI call per entity for name only)
                    std::string name = GetStablePlayerName(env, lw.obj);
                    if (name.empty() || LooksLikeFakePlayerLine(name)) {
                        env->DeleteLocalRef(lw.obj);
                        continue;
                    }

                    float hp = 20.0f;
                    auto it = snapMap.find(name);
                    if (it != snapMap.end()) hp = it->second->health;
                    double displayHp = hp;
                    bool displayHealthValid = false;
                    resolvePlayerDisplayHealth(lw, name, hp, &displayHp, &displayHealthValid);
                    const bool cardCandidate = cfg.closestPlayer && (cfg.closestPlayerMode == 0
                        ? localList.empty()
                        : visualScan.needsDetails(env, lw.obj, lc::StableFightStatusId(name), cfg.closestPlayerMode));
                    const bool needArmor = g_getArmor_121 &&
                        ((cfg.aimAssist && cfg.aimAssistPriority == 3 && lw.dist <= 12.0) ||
                         (cardCandidate && cfg.nametagArmor));
                    int armor = needArmor ? GetEntityArmor(env, lw.obj) : 0;
                    std::string held;
                    if (cardCandidate && cfg.nametagShowHeldItem)
                        held = GetHeldItemInfo(env, lw.obj);
                    appendPlayer(name, lw, hp, it != snapMap.end(), 0.0, armor, needArmor && armor >= 0,
                                 0, false, held, displayHp, displayHealthValid);
                    env->DeleteLocalRef(lw.obj);
                    processedCount++;
                }
            }
        }
    }

    if (!usedHelper) {
        // Slow path: original per-entity JNI calls
        for (auto& lw : lwList) {
            if (processedCount < maxPlayersToProcess) {
                std::string name = GetStablePlayerName(env, lw.obj);
                if (name.empty()) {
                    if (fightStatusActive) {
                        env->DeleteLocalRef(lw.obj);
                        continue;
                    }
                    char fallback[24];
                    snprintf(fallback, sizeof(fallback), "Player_%d", processedCount + 1);
                    name = fallback;
                }
                if (LooksLikeFakePlayerLine(name)) {
                    env->DeleteLocalRef(lw.obj);
                    continue;
                }

                double hp = 20.0;
                bool healthAvailable = false;
                if (g_getHealth_121) {
                    hp = env->CallFloatMethod(lw.obj, g_getHealth_121);
                    if (env->ExceptionCheck() || !std::isfinite(hp)) {
                        env->ExceptionClear();
                        hp = 20.0;
                    } else {
                        healthAvailable = true;
                    }
                }
                double absorption = 0.0;
                if (fightStatusActive && g_getAbsorptionAmount_121) {
                    absorption = env->CallFloatMethod(lw.obj, g_getAbsorptionAmount_121);
                    if (env->ExceptionCheck() || !std::isfinite(absorption)) {
                        env->ExceptionClear();
                        absorption = 0.0;
                    }
                }
                int hurtTime = 0;
                bool hurtTimeAvailable = false;
                if (fightStatusActive && g_hurtTimeField_121) {
                    hurtTime = env->GetIntField(lw.obj, g_hurtTimeField_121);
                    if (!env->ExceptionCheck()) hurtTimeAvailable = true;
                    else env->ExceptionClear();
                }

                double displayHp = hp;
                bool displayHealthValid = false;
                resolvePlayerDisplayHealth(lw, name, hp, &displayHp, &displayHealthValid);

                int armor = GetEntityArmor(env, lw.obj);
                std::string held;
                if (cfg.fireballWarning && lw.dist <= lc::kClosestPlayerMaxDist)
                    held = GetHeldItemInfo(env, lw.obj);
                else if (lc::NametagShouldFetchHeldItem(needHeldItem, lw.dist))
                    held = GetHeldItemInfo(env, lw.obj);
                appendPlayer(name, lw, hp, healthAvailable, absorption, armor,
                    g_getArmor_121 != nullptr && armor >= 0, hurtTime, hurtTimeAvailable, held,
                    displayHp, displayHealthValid);
                processedCount++;
            }
            env->DeleteLocalRef(lw.obj);
        }
    }

    const uint64_t focus = g_visuals.finish(env, visualScan, cfg.closestPlayerMode);
    if (cfg.closestPlayer && cfg.closestPlayerMode && focus) {
        for (auto& data : localList) {
            if (lc::StableFightStatusId(data.stableName) == focus) {
                data.targetMode = cfg.closestPlayerMode;
                break;
            }
        }
    }

    static DWORD s_playerProjectionLogMs = 0;
    if (now - s_playerProjectionLogMs >= 5000) {
        s_playerProjectionLogMs = now;
        int rendererProjected = 0;
        int nametagsProjected = 0;
        for (const auto& player : localList) {
            if (player.hasScreenPoint) ++rendererProjected;
            if (player.hasNametagScreenPoint) ++nametagsProjected;
        }
        Log("PlayerOverlay: candidates=" + std::to_string(lwList.size())
            + " published=" + std::to_string(localList.size())
            + " pointProjected=" + std::to_string(rendererProjected)
            + " nametagProjected=" + std::to_string(nametagsProjected)
            + " source=" + ((g_lunarProjField_121 && g_lunarViewField_121) ? "Lunar matrices"
                : (managedProjectionCamera.matsOk ? "camera matrices"
                : ((rendererProjected > 0 || nametagsProjected > 0) ? "Fabric renderer projection" : "angle fallback"))));
    }

    if (cfg.fightStatus) {
        if (!fightStatusActive || IsWorldTransitionActive()) ResetFightStatusState121();
        else UpdateFightStatusState121(now, localFightSample, localList);
    }

    if (cfg.fireballWarning && cfg.fireballWarningSound) {
        bool holderPresent = false;
        for (const auto& pd : localList) {
            if (!pd.stableName.empty() && lc::IsFireballHolderText(pd.heldItem)) {
                holderPresent = true;
                break;
            }
        }
        MaybePlayFireballWarningSound121(env, holderPresent, true, now);
    }

    if (gameRendererForProjection) env->DeleteLocalRef(gameRendererForProjection);

    // Clean up local references exactly once.
    if (displayHealthObjective.sidebarObjective) env->DeleteLocalRef(displayHealthObjective.sidebarObjective);
    if (displayHealthObjective.objective) env->DeleteLocalRef(displayHealthObjective.objective);
    if (displayHealthObjective.scoreboard) env->DeleteLocalRef(displayHealthObjective.scoreboard);
    if (hideTeamObj) env->DeleteLocalRef(hideTeamObj);
    if (hideScoreboardObj) env->DeleteLocalRef(hideScoreboardObj);
    if (listObj) env->DeleteLocalRef(listObj);
    if (worldObj) env->DeleteLocalRef(worldObj);
    if (selfObj) env->DeleteLocalRef(selfObj);

    if (hideVanillaTags && suppressionAppliedThisPass) {
        g_nametagSuppressionActive_121 = true;
    } else if (hideVanillaTags && suppressionAttemptedThisPass && !suppressionAppliedThisPass && !g_loggedNametagSuppressionUnavailable_121) {
        g_loggedNametagSuppressionUnavailable_121 = true;
        Log("NametagHideVanilla: unable to assign players to hide team; fail-open on this runtime.");
    }
}

static jmethodID g_clientWorldGetEntities_121 = nullptr;
static jmethodID g_iterableIterator_121 = nullptr;
static jmethodID g_iteratorHasNext_121 = nullptr;
static jmethodID g_iteratorNext_121 = nullptr;

static void EnsureModernTntClass(JNIEnv* env) {
    if (!g_tntClass_121 && env && g_gameClassLoader) {
        const char* names[] = {
            "net.minecraft.class_1541",
            "net.minecraft.entity.TntEntity",
            "net.minecraft.world.entity.item.PrimedTnt",
            nullptr
        };
        for (int i = 0; names[i] && !g_tntClass_121; ++i) {
            jclass c = LoadClassWithLoader(env, g_gameClassLoader, names[i]);
            if (env->ExceptionCheck()) { env->ExceptionClear(); c = nullptr; }
            if (c) {
                g_tntClass_121 = (jclass)env->NewGlobalRef(c);
                env->DeleteLocalRef(c);
            }
        }
    }
    if (g_tntClass_121 && !g_tntGetFuse_121) {
        lc::EnsureMethodID(env, g_tntClass_121, &g_tntGetFuse_121, {"method_6938", "getFuse", "m_32067_"}, "()I");
    }
    if (g_tntClass_121 && !g_tntFuseField_121) {
        lc::EnsureFieldID(env, g_tntClass_121, &g_tntFuseField_121, {"field_7218", "fuse", "f_32048_"}, "I");
    }
}

static void UpdateTntScan121(JNIEnv* env, const Config& cfg) {
    if (!env || !cfg.tntTimer || !g_mcInstance || !g_worldField_121) {
        LockGuard lk(g_modernTntMutex);
        g_modernTntRecords.clear();
        return;
    }
    EnsureModernTntClass(env);
    if (!g_tntClass_121 || (!g_tntGetFuse_121 && !g_tntFuseField_121)) return;

    jobject world = env->GetObjectField(g_mcInstance, g_worldField_121);
    if (!world || env->ExceptionCheck()) { env->ExceptionClear(); return; }

    if (!g_clientWorldGetEntities_121) {
        jclass worldCls = env->GetObjectClass(world);
        if (worldCls) {
            lc::EnsureMethodID(env, worldCls, &g_clientWorldGetEntities_121,
                {"method_18112", "getEntities", "entitiesForRendering", "m_104812_"}, "()Ljava/lang/Iterable;");
            env->DeleteLocalRef(worldCls);
        }
    }
    if (!g_clientWorldGetEntities_121) {
        env->DeleteLocalRef(world);
        return;
    }

    if (!g_iterableIterator_121 || !g_iteratorHasNext_121 || !g_iteratorNext_121) {
        jclass iterableCls = env->FindClass("java/lang/Iterable");
        if (iterableCls) {
            g_iterableIterator_121 = env->GetMethodID(iterableCls, "iterator", "()Ljava/util/Iterator;");
            env->DeleteLocalRef(iterableCls);
        }
        jclass iterCls = env->FindClass("java/util/Iterator");
        if (iterCls) {
            g_iteratorHasNext_121 = env->GetMethodID(iterCls, "hasNext", "()Z");
            g_iteratorNext_121 = env->GetMethodID(iterCls, "next", "()Ljava/lang/Object;");
            env->DeleteLocalRef(iterCls);
        }
        if (env->ExceptionCheck()) env->ExceptionClear();
    }
    if (!g_iterableIterator_121 || !g_iteratorHasNext_121 || !g_iteratorNext_121) {
        env->DeleteLocalRef(world);
        return;
    }

    jobject iterable = env->CallObjectMethod(world, g_clientWorldGetEntities_121);
    if (env->ExceptionCheck() || !iterable) {
        env->ExceptionClear();
        env->DeleteLocalRef(world);
        return;
    }

    jobject iter = env->CallObjectMethod(iterable, g_iterableIterator_121);
    if (env->ExceptionCheck() || !iter) {
        env->ExceptionClear();
        env->DeleteLocalRef(iterable);
        env->DeleteLocalRef(world);
        return;
    }

    std::vector<ModernTntRecord> localList;
    int inspected = 0;
    while (inspected < 500) {
        jboolean hasNext = env->CallBooleanMethod(iter, g_iteratorHasNext_121);
        if (env->ExceptionCheck() || !hasNext) { env->ExceptionClear(); break; }
        inspected++;

        jobject ent = env->CallObjectMethod(iter, g_iteratorNext_121);
        if (env->ExceptionCheck() || !ent) { env->ExceptionClear(); continue; }

        if (env->IsInstanceOf(ent, g_tntClass_121) == JNI_TRUE) {
            int fuse = 80;
            if (g_tntGetFuse_121) {
                fuse = env->CallIntMethod(ent, g_tntGetFuse_121);
            } else if (g_tntFuseField_121) {
                fuse = env->GetIntField(ent, g_tntFuseField_121);
            }
            if (env->ExceptionCheck()) { env->ExceptionClear(); fuse = 80; }

            double x = CallDoubleNoArgs(env, ent, g_getX_121);
            double y = CallDoubleNoArgs(env, ent, g_getY_121);
            double z = CallDoubleNoArgs(env, ent, g_getZ_121);

            ModernTntRecord rec;
            rec.x = x;
            rec.y = y + 0.9;
            rec.z = z;
            rec.fuseSeconds = (float)fuse / 20.0f;
            rec.sampleMs = GetTickCount64();
            localList.push_back(rec);
        }
        env->DeleteLocalRef(ent);
    }

    env->DeleteLocalRef(iter);
    env->DeleteLocalRef(iterable);
    env->DeleteLocalRef(world);

    {
        LockGuard lk(g_modernTntMutex);
        g_modernTntRecords.swap(localList);
    }
}

// --- Chunk-based block entity discovery helpers (replaces flat-list approach) ---

// Ensure the base BlockEntity class is cached.
static void EnsureBlockEntityClass(JNIEnv* env) {
    if (!env || !g_blockEntityClassProbeGate121.Begin(CurrentMappingGeneration121())) return;
    if (g_blockEntityClass_121) return;
    const char* names[] = { "net.minecraft.class_2586", "net.minecraft.world.level.block.entity.BlockEntity", "net.minecraft.tileentity.TileEntity", nullptr };
    jclass be = nullptr;
    for (int i = 0; names[i] && !be; i++) {
        if (g_gameClassLoader) be = LoadClassWithLoader(env, g_gameClassLoader, names[i]);
        if (!be) {
            std::string alt = names[i]; std::replace(alt.begin(), alt.end(), '.', '/');
            be = env->FindClass(alt.c_str());
            if (env->ExceptionCheck()) { env->ExceptionClear(); be = nullptr; }
        }
    }
    if (be) { g_blockEntityClass_121 = (jclass)env->NewGlobalRef(be); env->DeleteLocalRef(be); }
    if (!g_blockEntityClass_121) {
        static bool logged = false;
        if (!logged) { Log("EnsureBlockEntityClass: failed to find BlockEntity!"); logged = true; }
    }
}

// Try known getChunk(int,int) signatures directly; only fall back to reflection if needed.
static bool EnsureChunkAccess(JNIEnv* env, jobject worldObj) {
    if (!env || !g_chunkAccessMappingProbeGate121.Begin(CurrentMappingGeneration121())) {
        return g_worldGetChunkMethod_121 != nullptr;
    }
    if (g_worldGetChunkMethod_121) return true;
    if (!worldObj) return false;

    jclass worldCls = env->GetObjectClass(worldObj);
    if (!worldCls) return false;

    // 1) Try the exact signature discovered in previous sessions.
    struct { const char* name; const char* sig; } directTries[] = {
        { "getChunk",     "(II)Lnet/minecraft/world/level/chunk/LevelChunk;" },
        { "getChunk",     "(II)Lnet/minecraft/client/multiplayer/ClientLevel;" },
        { "method_22338", "(II)Lnet/minecraft/class_2818;" },
        { "getChunk",     "(II)Lnet/minecraft/class_2818;" },
        { "method_22338", "(II)Lnet/minecraft/class_1922;" },
        { "getChunk",     "(II)Lnet/minecraft/class_1922;" },
    };
    for (auto& t : directTries) {
        jmethodID mid = env->GetMethodID(worldCls, t.name, t.sig);
        if (env->ExceptionCheck()) { env->ExceptionClear(); continue; }
        if (mid) {
            g_worldGetChunkMethod_121 = mid;
            Log(std::string("Found getChunk (direct): ") + t.name + " " + t.sig);
            env->DeleteLocalRef(worldCls);
            return true;
        }
    }

    // 2) Reflection fallback – walk superclass chain for any (int,int)->Object method.
    jclass cClass  = env->FindClass("java/lang/Class");
    jclass cMethod = env->FindClass("java/lang/reflect/Method");
    if (env->ExceptionCheck() || !cClass || !cMethod) {
        env->ExceptionClear();
        if (cClass ) env->DeleteLocalRef(cClass);
        if (cMethod) env->DeleteLocalRef(cMethod);
        env->DeleteLocalRef(worldCls);
        return false;
    }

    jmethodID mDeclMethods = env->GetMethodID(cClass, "getDeclaredMethods", "()[Ljava/lang/reflect/Method;");
    jmethodID mGetSuper    = env->GetMethodID(cClass, "getSuperclass",      "()Ljava/lang/Class;");
    jmethodID mMName       = env->GetMethodID(cMethod,"getName",            "()Ljava/lang/String;");
    jmethodID mMParams     = env->GetMethodID(cMethod,"getParameterTypes",  "()[Ljava/lang/Class;");
    jmethodID mMRet        = env->GetMethodID(cMethod,"getReturnType",      "()Ljava/lang/Class;");
    if (env->ExceptionCheck()) env->ExceptionClear();

    if (!mDeclMethods || !mGetSuper || !mMName || !mMParams || !mMRet) {
        env->DeleteLocalRef(cClass); env->DeleteLocalRef(cMethod); env->DeleteLocalRef(worldCls);
        static bool lg = false;
        if (!lg) { Log("EnsureChunkAccess: reflection method IDs unavailable"); lg = true; }
        return false;
    }

    std::vector<jclass> chain;
    jclass cur = (jclass)env->NewLocalRef(worldCls);
    while (cur) {
        chain.push_back(cur);
        jclass sup = (jclass)env->CallObjectMethod(cur, mGetSuper);
        if (env->ExceptionCheck()) { env->ExceptionClear(); sup = nullptr; }
        cur = sup;
    }

    bool found = false;
    for (jclass cls : chain) {
        if (found) break;
        jobjectArray methods = (jobjectArray)env->CallObjectMethod(cls, mDeclMethods);
        if (env->ExceptionCheck()) { env->ExceptionClear(); continue; }
        if (!methods) continue;

        jsize mc = env->GetArrayLength(methods);
        for (int i = 0; i < mc && !found; i++) {
            jobject m = env->GetObjectArrayElement(methods, i);
            if (!m) continue;

            jobjectArray params = (jobjectArray)env->CallObjectMethod(m, mMParams);
            if (env->ExceptionCheck()) { env->ExceptionClear(); params = nullptr; }
            bool intInt = false;
            if (params && env->GetArrayLength(params) == 2) {
                jobject p0 = env->GetObjectArrayElement(params, 0);
                jobject p1 = env->GetObjectArrayElement(params, 1);
                std::string n0 = p0 ? GetClassNameFromClass(env, (jclass)p0) : "";
                std::string n1 = p1 ? GetClassNameFromClass(env, (jclass)p1) : "";
                intInt = (n0 == "int" && n1 == "int");
                if (p0) env->DeleteLocalRef(p0);
                if (p1) env->DeleteLocalRef(p1);
            }
            if (params) env->DeleteLocalRef(params);
            if (!intInt) { env->DeleteLocalRef(m); continue; }

            jstring jmn = (jstring)env->CallObjectMethod(m, mMName);
            if (env->ExceptionCheck()) { env->ExceptionClear(); env->DeleteLocalRef(m); continue; }
            const char* cmn = jmn ? env->GetStringUTFChars(jmn, nullptr) : nullptr;
            std::string mname = cmn ? cmn : "";
            if (cmn) env->ReleaseStringUTFChars(jmn, cmn);
            if (jmn) env->DeleteLocalRef(jmn);

            jobject retCls = env->CallObjectMethod(m, mMRet);
            if (env->ExceptionCheck()) { env->ExceptionClear(); retCls = nullptr; }
            std::string retName = retCls ? GetClassNameFromClass(env, (jclass)retCls) : "";
            if (retCls) env->DeleteLocalRef(retCls);
            env->DeleteLocalRef(m);

            if (retName.empty() || retName == "void" || retName == "int" ||
                retName == "long" || retName == "boolean" || retName == "float" || retName == "double")
                continue;

            std::string retDesc = retName;
            for (char& c : retDesc) if (c == '.') c = '/';
            std::string sig = "(II)L" + retDesc + ";";

            jmethodID mid = env->GetMethodID(cls, mname.c_str(), sig.c_str());
            if (env->ExceptionCheck()) { env->ExceptionClear(); mid = nullptr; }
            if (mid) {
                g_worldGetChunkMethod_121 = mid;
                Log("Found getChunk (reflection): " + mname + " " + sig);
                found = true;
            }
        }
        env->DeleteLocalRef(methods);
    }

    for (jclass cls : chain) env->DeleteLocalRef(cls);
    env->DeleteLocalRef(cClass);
    env->DeleteLocalRef(cMethod);
    env->DeleteLocalRef(worldCls);

    if (!found) {
        static bool logged = false;
        if (!logged) { Log("EnsureChunkAccess: no getChunk(II) method found on world class!"); logged = true; }
    }
    return found;
}

// Probe only the current chunk object before allowing the expensive chest/block
// scanners to walk chunk internals. This deliberately does not inspect the
// block-entity map: the scanners perform their own validated map resolution once
// the object exists, and a failed probe simply retries on the next poll.
static bool ProbeModernChunkObject(JNIEnv* env) {
    if (!env || !g_mcInstance || !g_worldField_121) return false;

    jobject worldObj = env->GetObjectField(g_mcInstance, g_worldField_121);
    if (env->ExceptionCheck()) { env->ExceptionClear(); worldObj = nullptr; }
    if (!worldObj) return false;

    BgCamState camera;
    { LockGuard lk(g_bgCamMutex); camera = g_bgCamState; }
    if (!camera.camFound || !std::isfinite(camera.camX) || !std::isfinite(camera.camZ) ||
        !EnsureChunkAccess(env, worldObj)) {
        env->DeleteLocalRef(worldObj);
        return false;
    }

    const int chunkX = (int)std::floor(camera.camX) >> 4;
    const int chunkZ = (int)std::floor(camera.camZ) >> 4;
    jobject chunkObj = env->CallObjectMethod(worldObj, g_worldGetChunkMethod_121, chunkX, chunkZ);
    if (env->ExceptionCheck()) { env->ExceptionClear(); chunkObj = nullptr; }
    if (chunkObj) env->DeleteLocalRef(chunkObj);
    env->DeleteLocalRef(worldObj);
    return chunkObj != nullptr;
}

// Find the blockEntities Map field on WorldChunk (class_2818) or its parent class Chunk (class_2791).
// Walks the full class hierarchy and VALIDATES each Map field by checking if its values
// are actually instanceof BlockEntity (class_2586).  This is necessary because class_2818
// has field_27222 (blockEntityTickers map) whose values are NOT BlockEntity instances —
// they are class_5564 wrappers around BlockEntityTickInvoker.  The real blockEntities map
// lives on the parent class class_2791 with a version-specific obfuscated name.
static bool EnsureChunkBEMap(JNIEnv* env, jobject chunkObj) {
    if (!env || !g_chunkEntityMappingProbeGate121.Begin(CurrentMappingGeneration121())) {
        return g_chunkBlockEntitiesMapField_121 != nullptr;
    }
    if (g_chunkBlockEntitiesMapField_121) return true;
    if (!chunkObj) return false;

    // Work from the runtime chunk class instead of hard-failing on a single mapped class name.
    jclass chunkRootCls = env->GetObjectClass(chunkObj);
    if (env->ExceptionCheck()) { env->ExceptionClear(); chunkRootCls = nullptr; }
    if (!chunkRootCls) {
        return false;
    }

    EnsureBlockEntityClass(env);

    // Fast path: try known field names directly before the expensive reflection+validation loop.
    // field_34543 on class_2791 (Chunk) was confirmed as the blockEntities map by debug log.
    // field_12833 on class_2818 (WorldChunk) is the Yarn name for 1.21.
    // Mojmap name: blockEntities
    {
        const char* knownNames[] = { "blockEntities", "field_12833", "field_34543", "f_187611_", nullptr };
        for (int i = 0; knownNames[i]; i++) {
            jfieldID fid = env->GetFieldID(chunkRootCls, knownNames[i], "Ljava/util/Map;");
            if (env->ExceptionCheck()) { env->ExceptionClear(); fid = nullptr; }
            if (fid) {
                g_chunkBlockEntitiesMapField_121 = fid;
                Log("EnsureChunkBEMap: fast-path found blockEntities map: " + std::string(knownNames[i]));
                env->DeleteLocalRef(chunkRootCls);
                return true;
            }
        }
    }

    // ---------- Step 2: Reflection helpers ----------
    jclass cClass = env->FindClass("java/lang/Class");
    jclass cField = env->FindClass("java/lang/reflect/Field");
    jmethodID mGetDeclFields = cClass ? env->GetMethodID(cClass, "getDeclaredFields", "()[Ljava/lang/reflect/Field;") : nullptr;
    jmethodID mGetSuper      = cClass ? env->GetMethodID(cClass, "getSuperclass", "()Ljava/lang/Class;") : nullptr;
    jmethodID mFName  = cField ? env->GetMethodID(cField, "getName", "()Ljava/lang/String;") : nullptr;
    jmethodID mFType  = cField ? env->GetMethodID(cField, "getType", "()Ljava/lang/Class;")  : nullptr;
    if (env->ExceptionCheck()) env->ExceptionClear();

    jclass mapInterface = env->FindClass("java/util/Map");
    jmethodID mSize = mapInterface ? env->GetMethodID(mapInterface, "size", "()I") : nullptr;
    jmethodID mVals = mapInterface ? env->GetMethodID(mapInterface, "values", "()Ljava/util/Collection;") : nullptr;
    if (env->ExceptionCheck()) env->ExceptionClear();
    jclass colCls = env->FindClass("java/util/Collection");
    jmethodID mIter = colCls ? env->GetMethodID(colCls, "iterator", "()Ljava/util/Iterator;") : nullptr;
    if (env->ExceptionCheck()) env->ExceptionClear();
    jclass itCls = env->FindClass("java/util/Iterator");
    jmethodID mHN  = itCls ? env->GetMethodID(itCls, "hasNext", "()Z") : nullptr;
    jmethodID mNxt = itCls ? env->GetMethodID(itCls, "next", "()Ljava/lang/Object;") : nullptr;
    if (env->ExceptionCheck()) env->ExceptionClear();

    bool canReflect = mGetDeclFields && mGetSuper && mFName && mFType
                   && mSize && mVals && mIter && mHN && mNxt;

    // ---------- Step 3: Walk the class hierarchy and find validated Map field ----------
    if (canReflect) {
        jclass currentClass = (jclass)env->NewLocalRef(chunkRootCls);
        int depth = 0;
        while (currentClass && depth < 10) {
            std::string clsName = GetClassNameFromClass(env, currentClass);
            if (clsName == "java.lang.Object") { env->DeleteLocalRef(currentClass); break; }

            jobjectArray fields = (jobjectArray)env->CallObjectMethod(currentClass, mGetDeclFields);
            if (env->ExceptionCheck()) { env->ExceptionClear(); fields = nullptr; }
            if (fields) {
                jsize fc = env->GetArrayLength(fields);
                Log("EnsureChunkBEMap scanning " + clsName + " (" + std::to_string(fc) + " fields)");

                for (int i = 0; i < fc; i++) {
                    jobject fld = env->GetObjectArrayElement(fields, i);
                    if (!fld) continue;

                    jclass ft = (jclass)env->CallObjectMethod(fld, mFType);
                    if (env->ExceptionCheck()) { env->ExceptionClear(); ft = nullptr; }

                    bool isMap = ft && mapInterface && (env->IsAssignableFrom(ft, mapInterface) == JNI_TRUE);
                    if (env->ExceptionCheck()) { env->ExceptionClear(); isMap = false; }

                    if (isMap) {
                        // Get field name
                        jstring jfn = (jstring)env->CallObjectMethod(fld, mFName);
                        if (env->ExceptionCheck()) { env->ExceptionClear(); jfn = nullptr; }
                        std::string fn = "?";
                        if (jfn) {
                            const char* c = env->GetStringUTFChars(jfn, nullptr);
                            fn = c ? c : "?"; if (c) env->ReleaseStringUTFChars(jfn, c);
                            env->DeleteLocalRef(jfn);
                        }

                        // Get fieldID — try Ljava/util/Map; first, then actual type
                        jfieldID fid = env->GetFieldID(chunkRootCls, fn.c_str(), "Ljava/util/Map;");
                        if (env->ExceptionCheck()) { env->ExceptionClear(); fid = nullptr; }
                        if (!fid) {
                            std::string tn = GetClassNameFromClass(env, ft);
                            std::string desc = "L" + tn + ";";
                            for (char& cc : desc) if (cc == '.') cc = '/';
                            fid = env->GetFieldID(chunkRootCls, fn.c_str(), desc.c_str());
                            if (env->ExceptionCheck()) { env->ExceptionClear(); fid = nullptr; }
                        }

                        if (fid) {
                            jobject mapObj = env->GetObjectField(chunkObj, fid);
                            if (env->ExceptionCheck()) { env->ExceptionClear(); mapObj = nullptr; }
                            if (mapObj) {
                                int mapSz = env->CallIntMethod(mapObj, mSize);
                                if (env->ExceptionCheck()) { env->ExceptionClear(); mapSz = 0; }

                                Log("  Map candidate: " + fn + " on " + clsName + " size=" + std::to_string(mapSz));

                                if (mapSz > 0 && g_blockEntityClass_121) {
                                    // Validate: check if first value is instanceof BlockEntity
                                    jobject col = env->CallObjectMethod(mapObj, mVals);
                                    if (env->ExceptionCheck()) { env->ExceptionClear(); col = nullptr; }
                                    if (col) {
                                        jobject it = env->CallObjectMethod(col, mIter);
                                        if (env->ExceptionCheck()) { env->ExceptionClear(); it = nullptr; }
                                        if (it) {
                                            jboolean hn = env->CallBooleanMethod(it, mHN);
                                            if (env->ExceptionCheck()) { env->ExceptionClear(); hn = false; }
                                            if (hn) {
                                                jobject val = env->CallObjectMethod(it, mNxt);
                                                if (env->ExceptionCheck()) { env->ExceptionClear(); val = nullptr; }
                                                if (val) {
                                                    bool isBE = (env->IsInstanceOf(val, g_blockEntityClass_121) == JNI_TRUE);
                                                    if (env->ExceptionCheck()) { env->ExceptionClear(); isBE = false; }
                                                    jclass vCls = env->GetObjectClass(val);
                                                    std::string vType = vCls ? GetClassNameFromClass(env, vCls) : "?";
                                                    if (vCls) env->DeleteLocalRef(vCls);
                                                    Log("    First value: " + vType + " isBE=" + (isBE ? "true" : "false"));

                                                    if (isBE) {
                                                        g_chunkBlockEntitiesMapField_121 = fid;
                                                        Log("VALIDATED blockEntities map: " + fn + " on " + clsName);
                                                        env->DeleteLocalRef(val);
                                                        env->DeleteLocalRef(it);
                                                        env->DeleteLocalRef(col);
                                                        env->DeleteLocalRef(mapObj);
                                                        if (ft) env->DeleteLocalRef(ft);
                                                        env->DeleteLocalRef(fld);
                                                        env->DeleteLocalRef(fields);
                                                        env->DeleteLocalRef(currentClass);
                                                        if (cClass) env->DeleteLocalRef(cClass);
                                                        if (cField) env->DeleteLocalRef(cField);
                                                        if (mapInterface) env->DeleteLocalRef(mapInterface);
                                                        if (colCls) env->DeleteLocalRef(colCls);
                                                        if (itCls) env->DeleteLocalRef(itCls);
                                                        env->DeleteLocalRef(chunkRootCls);
                                                        return true;
                                                    }
                                                    env->DeleteLocalRef(val);
                                                }
                                            }
                                            env->DeleteLocalRef(it);
                                        }
                                        env->DeleteLocalRef(col);
                                    }
                                }
                                env->DeleteLocalRef(mapObj);
                            }
                        }
                    }
                    if (ft) env->DeleteLocalRef(ft);
                    env->DeleteLocalRef(fld);
                }
                env->DeleteLocalRef(fields);
            }

            // Move to parent class
            jclass parent = (jclass)env->CallObjectMethod(currentClass, mGetSuper);
            if (env->ExceptionCheck()) { env->ExceptionClear(); parent = nullptr; }
            env->DeleteLocalRef(currentClass);
            currentClass = parent;
            depth++;
        }
    }

    // ---------- Cleanup ----------
    static bool loggedFail = false;
    if (!loggedFail) {
        loggedFail = true;
        Log("EnsureChunkBEMap: no Map with BlockEntity values found in hierarchy (chunk may be empty — will retry)");
    }
    if (cClass) env->DeleteLocalRef(cClass);
    if (cField) env->DeleteLocalRef(cField);
    if (mapInterface) env->DeleteLocalRef(mapInterface);
    if (colCls) env->DeleteLocalRef(colCls);
    if (itCls) env->DeleteLocalRef(itCls);
    env->DeleteLocalRef(chunkRootCls);
    return false;
}

static void EnsureBlockPosCache(JNIEnv* env, jobject beObj) {
    if (!env || !beObj || !g_blockPosMappingProbeGate121.Begin(CurrentMappingGeneration121())) return;

    if (!g_beGetPos_121) {
        jclass beCls = env->GetObjectClass(beObj);
        if (beCls) {
            // Mojmap: getBlockPos, Yarn: getPos/method_11014
            lc::EnsureMethodIDAnySig(env, beCls, &g_beGetPos_121,
                {"getBlockPos", "getPos", "method_11014", "f_58858_"}, {"()Lnet/minecraft/core/BlockPos;", "()Lnet/minecraft/class_2338;"});
            env->DeleteLocalRef(beCls);
        }
    }

    if (!g_blockPosClass_121) {
        const char* bpNames[] = { "net.minecraft.core.BlockPos", "net.minecraft.class_2338", "net.minecraft.util.math.BlockPos", nullptr };
        jclass bp = nullptr;
        for (int i = 0; bpNames[i] && !bp; i++) {
            if (g_gameClassLoader) bp = LoadClassWithLoader(env, g_gameClassLoader, bpNames[i]);
            if (!bp) {
                std::string alt = bpNames[i]; std::replace(alt.begin(), alt.end(), '.', '/');
                bp = env->FindClass(alt.c_str());
                if (env->ExceptionCheck()) { env->ExceptionClear(); bp = nullptr; }
            }
        }
        if (bp) {
            g_blockPosClass_121 = (jclass)env->NewGlobalRef(bp);
            env->DeleteLocalRef(bp);
            
            lc::EnsureFieldID(env, g_blockPosClass_121, &g_blockPosX_121, {"x", "field_11175", "field_13358", "f_123290_"}, "I");
            lc::EnsureFieldID(env, g_blockPosClass_121, &g_blockPosY_121, {"y", "field_11174", "field_13357", "f_123291_"}, "I");
            lc::EnsureFieldID(env, g_blockPosClass_121, &g_blockPosZ_121, {"z", "field_11173", "field_11172", "field_13359", "f_123292_"}, "I");

            if (!g_blockPosX_121 || !g_blockPosY_121 || !g_blockPosZ_121) {
                const char* v3iNames[] = { "net.minecraft.core.Vec3i", "net.minecraft.class_2382", "net.minecraft.util.math.Vec3i", nullptr };
                jclass vec3iCls = nullptr;
                for (int i = 0; v3iNames[i] && !vec3iCls; i++) {
                    if (g_gameClassLoader) vec3iCls = LoadClassWithLoader(env, g_gameClassLoader, v3iNames[i]);
                    if (!vec3iCls) {
                        std::string alt = v3iNames[i]; std::replace(alt.begin(), alt.end(), '.', '/');
                        vec3iCls = env->FindClass(alt.c_str());
                        if (env->ExceptionCheck()) { env->ExceptionClear(); vec3iCls = nullptr; }
                    }
                }
                if (vec3iCls) {
                    lc::EnsureFieldID(env, vec3iCls, &g_blockPosX_121, {"x", "field_11175", "field_13358", "f_123290_"}, "I");
                    lc::EnsureFieldID(env, vec3iCls, &g_blockPosY_121, {"y", "field_11174", "field_13357", "f_123291_"}, "I");
                    lc::EnsureFieldID(env, vec3iCls, &g_blockPosZ_121, {"z", "field_11173", "field_11172", "field_13359", "f_123292_"}, "I");
                    env->DeleteLocalRef(vec3iCls);
                }
            }
        }
    }

    // Last resort: dynamically find all 3 int fields via getDeclaredFields
    if (!g_blockPosX_121 || !g_blockPosY_121 || !g_blockPosZ_121) {
        jclass vec3iCls2 = LoadClassWithLoader(env, g_gameClassLoader, "net.minecraft.class_2382");
        if (!vec3iCls2) vec3iCls2 = env->FindClass("net/minecraft/class_2382");
        if (env->ExceptionCheck()) { env->ExceptionClear(); vec3iCls2 = nullptr; }
        if (vec3iCls2) {
            jclass cCls = env->FindClass("java/lang/Class");
            jmethodID mGDF = cCls ? env->GetMethodID(cCls, "getDeclaredFields", "()[Ljava/lang/reflect/Field;") : nullptr;
            jclass fCls = env->FindClass("java/lang/reflect/Field");
            jmethodID mGT = fCls ? env->GetMethodID(fCls, "getType", "()Ljava/lang/Class;") : nullptr;
            jmethodID mGN = fCls ? env->GetMethodID(fCls, "getName", "()Ljava/lang/String;") : nullptr;
            if (mGDF && mGT && mGN) {
                jobjectArray fields = (jobjectArray)env->CallObjectMethod(vec3iCls2, mGDF);
                if (fields && !env->ExceptionCheck()) {
                    jclass intTypeCls = env->FindClass("java/lang/Integer");
                    jfieldID intTypeField = intTypeCls ? env->GetStaticFieldID(intTypeCls, "TYPE", "Ljava/lang/Class;") : nullptr;
                    jobject intPrimCls = intTypeField ? env->GetStaticObjectField(intTypeCls, intTypeField) : nullptr;
                    jsize fc = env->GetArrayLength(fields);
                    std::vector<std::string> intNames;
                    for (jsize i = 0; i < fc && intNames.size() < 3; i++) {
                        jobject f = env->GetObjectArrayElement(fields, i);
                        jobject ft = env->CallObjectMethod(f, mGT);
                        if (ft && intPrimCls && env->IsSameObject(ft, intPrimCls)) {
                            jstring jn = (jstring)env->CallObjectMethod(f, mGN);
                            const char* cn = env->GetStringUTFChars(jn, nullptr);
                            if (cn) { intNames.push_back(cn); env->ReleaseStringUTFChars(jn, cn); }
                            env->DeleteLocalRef(jn);
                        }
                        if (ft) env->DeleteLocalRef(ft);
                        env->DeleteLocalRef(f);
                    }
                    if (intNames.size() >= 3) {
                        if (!g_blockPosX_121) g_blockPosX_121 = env->GetFieldID(vec3iCls2, intNames[0].c_str(), "I");
                        if (!g_blockPosY_121) g_blockPosY_121 = env->GetFieldID(vec3iCls2, intNames[1].c_str(), "I");
                        if (!g_blockPosZ_121) g_blockPosZ_121 = env->GetFieldID(vec3iCls2, intNames[2].c_str(), "I");
                        if (env->ExceptionCheck()) env->ExceptionClear();
                    }
                    if (intTypeCls) env->DeleteLocalRef(intTypeCls);
                }
                if (fields) env->DeleteLocalRef(fields);
            }
            if (cCls) env->DeleteLocalRef(cCls);
            if (fCls) env->DeleteLocalRef(fCls);
            env->DeleteLocalRef(vec3iCls2);
        }
    }

    // Try to find BlockEntity.pos field directly
    if (!g_beBlockPosField_121 && g_blockPosClass_121 && beObj) {
        jclass beCls2 = env->GetObjectClass(beObj);
        if (beCls2) {
            lc::EnsureFieldIDAnySig(env, beCls2, &g_beBlockPosField_121,
                {"worldPosition", "pos", "field_11177", "f_58851_"},
                {"Lnet/minecraft/core/BlockPos;", "Lnet/minecraft/class_2338;"});
            env->DeleteLocalRef(beCls2);
        }
    }

    // BlockPos coordinate methods fallback
    if (g_blockPosClass_121) {
        lc::EnsureMethodID(env, g_blockPosClass_121, &g_blockPosGetX_121, {"getX", "method_4900"}, "()I");
        lc::EnsureMethodID(env, g_blockPosClass_121, &g_blockPosGetY_121, {"getY", "method_4898"}, "()I");
        lc::EnsureMethodID(env, g_blockPosClass_121, &g_blockPosGetZ_121, {"getZ", "method_4896"}, "()I");
    }

    static bool s_bpDiag = false;
    if (!s_bpDiag) {
        s_bpDiag = true;
        Log(std::string("BlockPosCache: beGetPos=") + (g_beGetPos_121 ? "1" : "0")
            + " beField=" + (g_beBlockPosField_121 ? "1" : "0")
            + " bpClass=" + (g_blockPosClass_121 ? "1" : "0")
            + " getX=" + (g_blockPosGetX_121 ? "1" : "0")
            + " getY=" + (g_blockPosGetY_121 ? "1" : "0")
            + " getZ=" + (g_blockPosGetZ_121 ? "1" : "0"));
    }
}

static void EnsureHashMapDirectFields(JNIEnv* env) {
    if (g_javaHashMapTableField) return;
    jclass hmCls = env->FindClass("java/util/HashMap");
    if (!hmCls) { env->ExceptionClear(); return; }
    g_javaHashMapTableField = env->GetFieldID(hmCls, "table", "[Ljava/util/HashMap$Node;");
    if (env->ExceptionCheck()) { env->ExceptionClear(); g_javaHashMapTableField = nullptr; }
    // Keep a global ref so we can IsInstanceOf-check every map before direct access
    if (!g_javaHashMapClass)
        g_javaHashMapClass = (jclass)env->NewGlobalRef(hmCls);
    env->DeleteLocalRef(hmCls);
    jclass nodeCls = env->FindClass("java/util/HashMap$Node");
    if (!nodeCls) { env->ExceptionClear(); return; }
    g_javaHMNodeValueField = env->GetFieldID(nodeCls, "value", "Ljava/lang/Object;");
    if (env->ExceptionCheck()) { env->ExceptionClear(); g_javaHMNodeValueField = nullptr; }
    g_javaHMNodeKeyField   = env->GetFieldID(nodeCls, "key",   "Ljava/lang/Object;");
    if (env->ExceptionCheck()) { env->ExceptionClear(); g_javaHMNodeKeyField = nullptr; }
    g_javaHMNodeNextField  = env->GetFieldID(nodeCls, "next",  "Ljava/util/HashMap$Node;");
    if (env->ExceptionCheck()) { env->ExceptionClear(); g_javaHMNodeNextField = nullptr; }
    env->DeleteLocalRef(nodeCls);
    if (g_javaHashMapTableField && g_javaHMNodeValueField && g_javaHMNodeNextField)
        Log(std::string("HashMap direct iteration fields ready. keyField=") + (g_javaHMNodeKeyField ? "1" : "0"));
}

// Read x,y,z from a BlockPos jobject. Returns true if all three coords obtained.
// Priority: direct field reads (fast) → method calls (safe on bg thread, handles Lunar remapping)
static bool ReadBlockPosCoords(JNIEnv* env, jobject bp, double& outX, double& outY, double& outZ) {
    if (!bp) return false;
    bool hasX = false, hasY = false, hasZ = false;
    if (g_blockPosX_121) { outX = env->GetIntField(bp, g_blockPosX_121); if (env->ExceptionCheck()) env->ExceptionClear(); else hasX = true; }
    if (g_blockPosY_121) { outY = env->GetIntField(bp, g_blockPosY_121); if (env->ExceptionCheck()) env->ExceptionClear(); else hasY = true; }
    if (g_blockPosZ_121) { outZ = env->GetIntField(bp, g_blockPosZ_121); if (env->ExceptionCheck()) env->ExceptionClear(); else hasZ = true; }
    if (!hasX && g_blockPosGetX_121) { outX = env->CallIntMethod(bp, g_blockPosGetX_121); if (env->ExceptionCheck()) { env->ExceptionClear(); } else hasX = true; }
    if (!hasY && g_blockPosGetY_121) { outY = env->CallIntMethod(bp, g_blockPosGetY_121); if (env->ExceptionCheck()) { env->ExceptionClear(); } else hasY = true; }
    if (!hasZ && g_blockPosGetZ_121) { outZ = env->CallIntMethod(bp, g_blockPosGetZ_121); if (env->ExceptionCheck()) { env->ExceptionClear(); } else hasZ = true; }
    return hasX && hasY && hasZ;
}

static jfieldID TryGetFieldAny121(JNIEnv* env, jclass cls, const char* const* names, const char* const* sigs) {
    if (!env || !cls) return nullptr;

    jclass classCls = env->FindClass("java/lang/Class");
    jmethodID getSuperclass = classCls ? env->GetMethodID(classCls, "getSuperclass", "()Ljava/lang/Class;") : nullptr;
    if (env->ExceptionCheck()) { env->ExceptionClear(); getSuperclass = nullptr; }

    jclass cur = (jclass)env->NewLocalRef(cls);
    for (int depth = 0; cur && depth < 8; depth++) {
        for (int ni = 0; names[ni]; ni++) {
            for (int si = 0; sigs[si]; si++) {
                jfieldID fid = env->GetFieldID(cur, names[ni], sigs[si]);
                if (env->ExceptionCheck()) { env->ExceptionClear(); fid = nullptr; }
                if (fid) {
                    env->DeleteLocalRef(cur);
                    if (classCls) env->DeleteLocalRef(classCls);
                    return fid;
                }
            }
        }

        if (!getSuperclass) break;
        jclass superCls = (jclass)env->CallObjectMethod(cur, getSuperclass);
        if (env->ExceptionCheck()) { env->ExceptionClear(); superCls = nullptr; }
        env->DeleteLocalRef(cur);
        cur = superCls;
    }

    if (cur) env->DeleteLocalRef(cur);
    if (classCls) env->DeleteLocalRef(classCls);
    return nullptr;
}

static const char* MissingChestStealerMappingDetail121() {
    if (!g_chestStealerScreenHandlerField_121) return "screen handler field";
    if (!g_chestStealerScreenXField_121) return "screen left/x field";
    if (!g_chestStealerScreenYField_121) return "screen top/y field";
    if (!g_chestStealerScreenWidthField_121) return "screen width field";
    if (!g_chestStealerScreenHeightField_121) return "screen height field";
    if (!g_chestStealerHandlerSyncIdField_121) return "handler sync/container id field";
    if (!g_chestStealerHandlerSlotsField_121) return "handler slots field";
    return "screen handler/layout fields";
}

static const char* MissingChestStealerSlotMappingDetail121() {
    if (!g_chestStealerSlotIdField_121) return "slot id/index field";
    if (!g_chestStealerSlotXField_121) return "slot x field";
    if (!g_chestStealerSlotYField_121) return "slot y field";
    if (!g_chestStealerSlotHasStackMethod_121) return "slot has item method";
    return "slot fields";
}

static bool IsJavaListLike121(JNIEnv* env, jobject obj) {
    if (!env || !obj) return false;
    jclass listCls = env->FindClass("java/util/List");
    if (!listCls || env->ExceptionCheck()) {
        env->ExceptionClear();
        if (listCls) env->DeleteLocalRef(listCls);
        return false;
    }
    bool ok = env->IsInstanceOf(obj, listCls) == JNI_TRUE;
    env->DeleteLocalRef(listCls);
    return ok;
}

static bool ResolveListAccess121(JNIEnv* env, jobject listObj, jmethodID& sizeMid, jmethodID& getMid, jclass& accessCls) {
    sizeMid = nullptr;
    getMid = nullptr;
    accessCls = nullptr;
    if (!env || !listObj) return false;

    if (IsJavaListLike121(env, listObj)) {
        accessCls = env->FindClass("java/util/List");
        if (env->ExceptionCheck()) { env->ExceptionClear(); accessCls = nullptr; }
    }

    if (!accessCls) {
        accessCls = env->GetObjectClass(listObj);
        if (env->ExceptionCheck()) { env->ExceptionClear(); accessCls = nullptr; }
    }

    if (!accessCls) return false;

    sizeMid = env->GetMethodID(accessCls, "size", "()I");
    if (env->ExceptionCheck()) { env->ExceptionClear(); sizeMid = nullptr; }
    getMid = env->GetMethodID(accessCls, "get", "(I)Ljava/lang/Object;");
    if (env->ExceptionCheck()) { env->ExceptionClear(); getMid = nullptr; }

    return sizeMid && getMid;
}

static void LogChestStealerMappingMissing121(const char* detail) {
    DWORD now = GetTickCount();
    if (now - g_lastChestStealerMappingLogMs_121 < 5000) return;
    g_lastChestStealerMappingLogMs_121 = now;
    Log(std::string("Modern ChestStealer JNI unresolved: ") + (detail ? detail : "unknown"));
}

static void LogChestStealerSkippedMenu121(const std::string& screenName) {
    DWORD now = GetTickCount();
    if (now - g_lastChestStealerSkipLogMs_121 < 5000) return;
    g_lastChestStealerSkipLogMs_121 = now;
    Log("Modern ChestStealer skipped non-physical container screen=\"" + screenName + "\"");
}

static bool ResolveModernChestStealerMappings(JNIEnv* env, jobject screenObj) {
    if (!env || !screenObj) return false;
    jclass screenCls = env->GetObjectClass(screenObj);
    if (!screenCls) return false;

    const char* intSigs[] = { "I", nullptr };
    if (!g_chestStealerScreenHandlerField_121) {
        const char* names[] = { "handler", "menu", "field_2792", "f_97732_", nullptr };
        const char* sigs[] = {
            "Lnet/minecraft/class_1703;",
            "Lnet/minecraft/screen/ScreenHandler;",
            "Lnet/minecraft/world/inventory/AbstractContainerMenu;",
            nullptr
        };
        g_chestStealerScreenHandlerField_121 = TryGetFieldAny121(env, screenCls, names, sigs);
    }
    if (!g_chestStealerScreenXField_121) {
        const char* names[] = { "x", "leftPos", "field_2776", "f_97735_", nullptr };
        g_chestStealerScreenXField_121 = TryGetFieldAny121(env, screenCls, names, intSigs);
    }
    if (!g_chestStealerScreenYField_121) {
        const char* names[] = { "y", "topPos", "field_2800", "f_97736_", nullptr };
        g_chestStealerScreenYField_121 = TryGetFieldAny121(env, screenCls, names, intSigs);
    }
    if (!g_chestStealerScreenWidthField_121) {
        const char* names[] = { "width", "field_22789", "f_96543_", nullptr };
        g_chestStealerScreenWidthField_121 = TryGetFieldAny121(env, screenCls, names, intSigs);
    }
    if (!g_chestStealerScreenHeightField_121) {
        const char* names[] = { "height", "field_22790", "f_96544_", nullptr };
        g_chestStealerScreenHeightField_121 = TryGetFieldAny121(env, screenCls, names, intSigs);
    }

    jobject handlerObj = g_chestStealerScreenHandlerField_121 ? env->GetObjectField(screenObj, g_chestStealerScreenHandlerField_121) : nullptr;
    if (env->ExceptionCheck()) { env->ExceptionClear(); handlerObj = nullptr; }
    if (!handlerObj) {
        env->DeleteLocalRef(screenCls);
        return false;
    }

    jclass handlerCls = env->GetObjectClass(handlerObj);
    if (handlerCls) {
        if (!g_chestStealerHandlerSyncIdField_121) {
            const char* names[] = { "syncId", "containerId", "field_7763", "f_38840_", nullptr };
            g_chestStealerHandlerSyncIdField_121 = TryGetFieldAny121(env, handlerCls, names, intSigs);
        }
        if (!g_chestStealerHandlerSlotsField_121) {
            const char* names[] = { "slots", "field_7761", "f_38839_", nullptr };
            const char* sigs[] = {
                "Ljava/util/List;",
                "Lnet/minecraft/class_2371;",
                "Lnet/minecraft/util/collection/DefaultedList;",
                "Lnet/minecraft/core/NonNullList;",
                nullptr
            };
            g_chestStealerHandlerSlotsField_121 = TryGetFieldAny121(env, handlerCls, names, sigs);
        }
        env->DeleteLocalRef(handlerCls);
    }

    env->DeleteLocalRef(handlerObj);
    env->DeleteLocalRef(screenCls);
    return g_chestStealerScreenHandlerField_121 && g_chestStealerScreenXField_121 &&
        g_chestStealerScreenYField_121 && g_chestStealerScreenWidthField_121 &&
        g_chestStealerScreenHeightField_121 && g_chestStealerHandlerSyncIdField_121 &&
        g_chestStealerHandlerSlotsField_121;
}

static bool ResolveModernChestStealerSlotMappings(JNIEnv* env, jobject slotObj) {
    if (!env || !slotObj) return false;
    jclass slotCls = env->GetObjectClass(slotObj);
    if (!slotCls) return false;
    const char* intSigs[] = { "I", nullptr };
    if (!g_chestStealerSlotIdField_121) {
        const char* names[] = { "id", "index", "slot", "field_7874", "f_40220_", nullptr };
        g_chestStealerSlotIdField_121 = TryGetFieldAny121(env, slotCls, names, intSigs);
    }
    if (!g_chestStealerSlotXField_121) {
        const char* names[] = { "x", "xDisplayPosition", "field_7873", "f_40221_", nullptr };
        g_chestStealerSlotXField_121 = TryGetFieldAny121(env, slotCls, names, intSigs);
    }
    if (!g_chestStealerSlotYField_121) {
        const char* names[] = { "y", "yDisplayPosition", "field_7872", "f_40222_", nullptr };
        g_chestStealerSlotYField_121 = TryGetFieldAny121(env, slotCls, names, intSigs);
    }
    lc::EnsureMethodID(env, slotCls, &g_chestStealerSlotHasStackMethod_121, {"hasStack", "hasItem", "method_7681", "m_6657_"}, "()Z");
    lc::EnsureMethodIDAnySig(env, slotCls, &g_chestStealerSlotGetStackMethod_121,
        {"getItem", "getStack", "method_7677", "m_7993_"}, {"()Lnet/minecraft/world/item/ItemStack;", "()Lnet/minecraft/class_1799;", "()Lnet/minecraft/item/ItemStack;"});
    env->DeleteLocalRef(slotCls);
    return g_chestStealerSlotIdField_121 && g_chestStealerSlotXField_121 &&
        g_chestStealerSlotYField_121 && g_chestStealerSlotHasStackMethod_121;
}

static bool ResolveModernItemStackCustomNameMappings(JNIEnv* env, jclass stackCls) {
    if (!env || !stackCls) return false;
    if (g_itemStackGetCustomName_121 || g_itemStackHasCustomName_121) return true;

    // 26.x removed ItemStack.hasCustomName(); getCustomName() returns a nullable
    // Component instead. Try that accessor first so 26.1+ keeps the custom-item check.
    lc::EnsureMethodIDAnySig(env, stackCls, &g_itemStackGetCustomName_121,
        {"getCustomName"}, {"()Lnet/minecraft/network/chat/Component;", "()Lnet/minecraft/text/Text;", "()Lnet/minecraft/class_2561;"});

    if (!g_itemStackGetCustomName_121) {
        lc::EnsureMethodID(env, stackCls, &g_itemStackHasCustomName_121, {"hasCustomName", "method_7986", "m_41784_"}, "()Z");
    }

    return g_itemStackGetCustomName_121 || g_itemStackHasCustomName_121;
}

static bool IsModernItemStackCustomNamed(JNIEnv* env, jobject stackObj, bool* mappingResolved = nullptr) {
    if (mappingResolved) *mappingResolved = false;
    if (!env || !stackObj) return false;

    jclass stackCls = env->GetObjectClass(stackObj);
    if (!stackCls) return false;
    bool resolved = ResolveModernItemStackCustomNameMappings(env, stackCls);
    env->DeleteLocalRef(stackCls);
    if (mappingResolved) *mappingResolved = resolved;
    if (!resolved) return false;

    if (g_itemStackGetCustomName_121) {
        jobject nameObj = env->CallObjectMethod(stackObj, g_itemStackGetCustomName_121);
        if (env->ExceptionCheck()) { env->ExceptionClear(); return false; }
        bool res = nameObj != nullptr;
        if (nameObj) env->DeleteLocalRef(nameObj);
        return res;
    }

    bool res = env->CallBooleanMethod(stackObj, g_itemStackHasCustomName_121) == JNI_TRUE;
    if (env->ExceptionCheck()) { env->ExceptionClear(); return false; }
    return res;
}

static std::string GetModernScreenTitle(JNIEnv* env, jobject screenObj) {
    if (!env || !screenObj) return "";
    jclass screenCls = env->GetObjectClass(screenObj);
    if (!screenCls) return "";

    jobject textObj = nullptr;
    const char* methodNames[] = { "getTitle", "method_25440", "m_96636_", nullptr };
    const char* sigs[] = {
        "()Lnet/minecraft/network/chat/Component;",
        "()Lnet/minecraft/text/Text;",
        "()Lnet/minecraft/class_2561;",
        nullptr
    };
    for (int ni = 0; methodNames[ni] && !textObj; ni++) {
        for (int si = 0; sigs[si] && !textObj; si++) {
            jmethodID mid = env->GetMethodID(screenCls, methodNames[ni], sigs[si]);
            if (env->ExceptionCheck()) { env->ExceptionClear(); mid = nullptr; }
            if (mid) {
                textObj = env->CallObjectMethod(screenObj, mid);
                if (env->ExceptionCheck()) { env->ExceptionClear(); textObj = nullptr; }
            }
        }
    }

    if (!textObj) {
        const char* fieldNames[] = { "title", "field_22785", "f_96539_", nullptr };
        for (int ni = 0; fieldNames[ni] && !textObj; ni++) {
            for (int si = 0; sigs[si] && !textObj; si++) {
                jfieldID fid = env->GetFieldID(screenCls, fieldNames[ni], sigs[si]);
                if (env->ExceptionCheck()) { env->ExceptionClear(); fid = nullptr; }
                if (fid) {
                    textObj = env->GetObjectField(screenObj, fid);
                    if (env->ExceptionCheck()) { env->ExceptionClear(); textObj = nullptr; }
                }
            }
        }
    }
    env->DeleteLocalRef(screenCls);

    if (!textObj) return "";
    std::string title = CallTextToString(env, textObj);
    env->DeleteLocalRef(textObj);
    return title;
}

static bool IsModernChestStealerPhysicalContainer() {
    std::vector<ChestData121> chests;
    { LockGuard lk(g_chestListMutex); chests = g_chestList; }
    for (const auto& c : chests) {
        if (c.dist <= 6.5) return true;
    }
    return g_chestStealerBlockProbeFound.load(std::memory_order_acquire);
}

static bool ScreenChainContainsClass121(const std::string& screenName, const char* simpleName) {
    if (!simpleName || !*simpleName) return false;
    size_t start = 0;
    while (start <= screenName.size()) {
        size_t end = screenName.find('|', start);
        if (end == std::string::npos) end = screenName.size();
        std::string part = screenName.substr(start, end - start);
        if (part == simpleName) return true;
        if (part.size() > strlen(simpleName) &&
            part.compare(part.size() - strlen(simpleName), strlen(simpleName), simpleName) == 0 &&
            part[part.size() - strlen(simpleName) - 1] == '.') {
            return true;
        }
        if (end == screenName.size()) break;
        start = end + 1;
    }
    return false;
}

// True while a real Minecraft screen covers the game: the pause menu, an inventory, a
// container, the OneClient pause screen. The chat screen is our own cursor-unlock surface
// rather than a menu, so it does not count. bridge.cpp's ShouldHideWorldRenderModules asks
// the same question of the 1.8.9 GameState; the answer comes from the JNI screen chain
// because 26.3 runs the SDL3 input backend, where neither GLFW's cursor mode nor the Win32
// cursor flag tracks the game's own cursor grab.
static bool ShouldHideWorldRenderModules121() {
    std::string sn;
    bool guiOpen = false;
    { LockGuard lk(g_jniStateMtx); sn = g_jniScreenName; guiOpen = g_jniGuiOpen; }
    return guiOpen && !ScreenChainContainsClass121(sn, "ChatScreen");
}

static bool IsModernTransitionScreenName(const std::string& screenName) {
    return screenName.find("LevelLoadingScreen") != std::string::npos
        || screenName.find("ProgressScreen") != std::string::npos
        || screenName.find("DeathScreen") != std::string::npos
        || screenName.find("ConnectScreen") != std::string::npos
        || screenName.find("ServerReconfigScreen") != std::string::npos
        || screenName.find("ReceivingLevelScreen") != std::string::npos;
}

// Hopper / dispenser / dropper screens. Their block entities are not in the chest scan list
// (that list backs Chest ESP), so the physical-chest check cannot be evaluated for them; the
// title and custom-item checks still apply.
static bool IsModernUntrackedContainerScreenName(const std::string& screenName) {
    return ScreenChainContainsClass121(screenName, "HopperScreen") ||
        ScreenChainContainsClass121(screenName, "class_488") ||
        ScreenChainContainsClass121(screenName, "DispenserScreen");
}

static bool IsModernContainerScreenName(const std::string& screenName) {
    if (ScreenChainContainsClass121(screenName, "InventoryScreen") ||
        ScreenChainContainsClass121(screenName, "CreativeModeInventoryScreen") ||
        ScreenChainContainsClass121(screenName, "CreativeInventoryScreen")) {
        return false;
    }

    return ScreenChainContainsClass121(screenName, "ContainerScreen") ||
        ScreenChainContainsClass121(screenName, "GenericContainerScreen") ||
        ScreenChainContainsClass121(screenName, "class_476") ||
        ScreenChainContainsClass121(screenName, "ShulkerBoxScreen") ||
        ScreenChainContainsClass121(screenName, "class_495") ||
        IsModernUntrackedContainerScreenName(screenName);
}

static std::string BuildModernChestStealerStateJson(JNIEnv* env, jobject screenObj, const std::string& screenName, bool enabled, bool titleCheck, bool customItemsCheck, bool physicalCheck) {
    if (!enabled || !env || !screenObj || !IsModernContainerScreenName(screenName)) return "null";
    if (!ResolveModernChestStealerMappings(env, screenObj)) {
        LogChestStealerMappingMissing121(MissingChestStealerMappingDetail121());
        return "null";
    }

    jobject handlerObj = env->GetObjectField(screenObj, g_chestStealerScreenHandlerField_121);
    if (env->ExceptionCheck()) { env->ExceptionClear(); handlerObj = nullptr; }
    if (!handlerObj) return "null";

    int windowId = env->GetIntField(handlerObj, g_chestStealerHandlerSyncIdField_121);
    int guiX = env->GetIntField(screenObj, g_chestStealerScreenXField_121);
    int guiY = env->GetIntField(screenObj, g_chestStealerScreenYField_121);
    int screenWidth = env->GetIntField(screenObj, g_chestStealerScreenWidthField_121);
    int screenHeight = env->GetIntField(screenObj, g_chestStealerScreenHeightField_121);
    if (env->ExceptionCheck()) {
        env->ExceptionClear();
        env->DeleteLocalRef(handlerObj);
        return "null";
    }

    std::string screenTitle = GetModernScreenTitle(env, screenObj);
    std::string titleLower = screenTitle;
    for (char& ch : titleLower) ch = (char)std::tolower((unsigned char)ch);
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

    jobject slotsObj = env->GetObjectField(handlerObj, g_chestStealerHandlerSlotsField_121);
    if (env->ExceptionCheck()) { env->ExceptionClear(); slotsObj = nullptr; }
    env->DeleteLocalRef(handlerObj);
    if (!slotsObj) return "null";

    jclass listAccessCls = nullptr;
    jmethodID sizeMid = nullptr;
    jmethodID getMid = nullptr;
    if (!ResolveListAccess121(env, slotsObj, sizeMid, getMid, listAccessCls)) {
        if (listAccessCls) env->DeleteLocalRef(listAccessCls);
        env->DeleteLocalRef(slotsObj);
        return "null";
    }

    int size = env->CallIntMethod(slotsObj, sizeMid);
    if (env->ExceptionCheck()) { env->ExceptionClear(); size = 0; }
    int chestSlotCount = size - 36;
    if (chestSlotCount <= 0 || screenWidth <= 0 || screenHeight <= 0) {
        env->DeleteLocalRef(listAccessCls);
        env->DeleteLocalRef(slotsObj);
        return "null";
    }
    // A normal chest has at most 54 storage slots. Keep a small allowance for
    // unusual container layouts while bounding JNI work and wire payload size.
    if (chestSlotCount > 90) chestSlotCount = 90;

    std::ostringstream slotsJson;
    int count = 0;
    int customItemCount = 0;
    bool customNameCheckFailed = false;
    for (int i = 0; i < chestSlotCount; i++) {
        jobject slotObj = env->CallObjectMethod(slotsObj, getMid, i);
        if (env->ExceptionCheck()) { env->ExceptionClear(); slotObj = nullptr; }
        if (!slotObj) continue;
        if (!ResolveModernChestStealerSlotMappings(env, slotObj)) {
            LogChestStealerMappingMissing121(MissingChestStealerSlotMappingDetail121());
            env->DeleteLocalRef(slotObj);
            continue;
        }
        bool hasStack = env->CallBooleanMethod(slotObj, g_chestStealerSlotHasStackMethod_121) == JNI_TRUE;
        if (env->ExceptionCheck()) { env->ExceptionClear(); hasStack = false; }
        if (hasStack) {
            if (g_chestStealerSlotGetStackMethod_121) {
                jobject stackObj = env->CallObjectMethod(slotObj, g_chestStealerSlotGetStackMethod_121);
                if (env->ExceptionCheck()) { env->ExceptionClear(); stackObj = nullptr; }
                if (stackObj) {
                    bool nameMappingResolved = false;
                    if (IsModernItemStackCustomNamed(env, stackObj, &nameMappingResolved)) {
                        customItemCount++;
                    } else if (customItemsCheck && !nameMappingResolved) {
                        customNameCheckFailed = true;
                    }
                    env->DeleteLocalRef(stackObj);
                }
            }

            int slotNumber = env->GetIntField(slotObj, g_chestStealerSlotIdField_121);
            int slotX = env->GetIntField(slotObj, g_chestStealerSlotXField_121);
            int slotY = env->GetIntField(slotObj, g_chestStealerSlotYField_121);
            if (env->ExceptionCheck()) {
                env->ExceptionClear();
            } else {
                if (count > 0) slotsJson << ",";
                slotsJson << "{\"index\":" << i
                          << ",\"slotNumber\":" << slotNumber
                          << ",\"x\":" << (guiX + slotX + 8)
                          << ",\"y\":" << (guiY + slotY + 8)
                          << "}";
                count++;
            }
        }
        env->DeleteLocalRef(slotObj);
    }

    env->DeleteLocalRef(listAccessCls);
    env->DeleteLocalRef(slotsObj);

    if (customNameCheckFailed) {
        // A safety check the user enabled must not silently pass on an unmapped runtime.
        LogChestStealerMappingMissing121("item custom-name accessor");
    }
    bool itemsAreMenu = customItemsCheck && (count > 0) &&
        ((((float)customItemCount / (float)count) > 0.5f) || customNameCheckFailed);
    bool physicalNearby = IsModernChestStealerPhysicalContainer();
    bool physicalCheckFailed = physicalCheck && !physicalNearby &&
        !IsModernUntrackedContainerScreenName(screenName);

    bool blocked = titleIsMenu || itemsAreMenu || physicalCheckFailed;
    bool physical = !blocked;

    if (blocked) {
        std::string label = screenTitle.empty() ? screenName : screenTitle;
        LogChestStealerSkippedMenu121(label + (titleIsMenu ? " [menu-title]" : (itemsAreMenu ? " [custom-items]" : " [no-chest-nearby]")));
        std::ostringstream skipped;
        skipped << "{\"ready\":false,\"physical\":false,\"windowId\":" << windowId
                << ",\"screenWidth\":" << screenWidth
                << ",\"screenHeight\":" << screenHeight
                << ",\"slots\":[]}";
        return skipped.str();
    }

    std::ostringstream out;
    out << "{\"ready\":" << (count > 0 ? "true" : "false")
        << ",\"physical\":" << (physical ? "true" : "false")
        << ",\"windowId\":" << windowId
        << ",\"screenWidth\":" << screenWidth
        << ",\"screenHeight\":" << screenHeight
        << ",\"slots\":[" << slotsJson.str() << "]}";
    return out.str();
}

// ===== Refill (hotbar healing refill) =====
// Observe-only: reports healing-item slot coordinates while the survival
// inventory is open; the loader performs the shift-clicks with the physical
// mouse so vanilla code emits every window click.

static void LogThrowPotModernRateLimited(const char* message) {
    static DWORD s_lastThrowPotLogMs121 = 0;
    const DWORD now = GetTickCount();
    if (now - s_lastThrowPotLogMs121 < 5000) return;
    s_lastThrowPotLogMs121 = now;
    Log(std::string("Throwpot: ") + (message ? message : "unknown"));
}

static jfieldID g_refillPotionField_121 = nullptr;
static jfieldID g_refillGoldenAppleField_121 = nullptr;
static jfieldID g_refillEnchantedGoldenAppleField_121 = nullptr;
static jmethodID g_itemGetDescriptionIdWithStack_121 = nullptr;
static jclass g_dataComponentsClass_121 = nullptr;
static jfieldID g_dataComponentsPotionContentsField_121 = nullptr;
static jmethodID g_itemStackGetComponent_121 = nullptr;
static jmethodID g_itemStackGetHoverName_121 = nullptr;
static jmethodID g_componentGetString_121 = nullptr;
static jmethodID g_itemStackGetTranslationKey_121 = nullptr;
static DWORD g_lastRefillFilterLogMs121 = 0;

static jfieldID ResolveRefillItemsStaticField121(
    JNIEnv* env,
    const char* const* names,
    const char* const* sigs)
{
    if (!g_itemsClass_121) return nullptr;
    for (int ni = 0; names[ni]; ni++) {
        for (int si = 0; sigs[si]; si++) {
            jfieldID fid = env->GetStaticFieldID(g_itemsClass_121, names[ni], sigs[si]);
            if (env->ExceptionCheck()) { env->ExceptionClear(); fid = nullptr; }
            if (fid) return fid;
        }
    }
    return nullptr;
}

static bool EnsureRefillItemMappings121(JNIEnv* env) {
    // Reuse the shared Items / ItemStack.getItem() caches also used by AutoTotem.
    if (!lc::game::EnsureItemsClass121(env, g_gameClassLoader)) return false;
    lc::game::EnsureItemStackGetItem121(env, g_gameClassLoader);

    if (!g_refillPotionField_121) {
        const char* names[] = { "POTION", "f_42589_", "field_8574", nullptr };
        const char* sigs[] = { "Lnet/minecraft/class_1792;", "Lnet/minecraft/world/item/Item;", "Lnet/minecraft/item/Item;", nullptr };
        g_refillPotionField_121 = ResolveRefillItemsStaticField121(env, names, sigs);
    }
    if (!g_refillGoldenAppleField_121) {
        const char* names[] = { "GOLDEN_APPLE", "f_42436_", "field_8463", nullptr };
        const char* sigs[] = { "Lnet/minecraft/class_1792;", "Lnet/minecraft/world/item/Item;", "Lnet/minecraft/item/Item;", nullptr };
        g_refillGoldenAppleField_121 = ResolveRefillItemsStaticField121(env, names, sigs);
    }
    if (!g_refillEnchantedGoldenAppleField_121) {
        const char* names[] = { "ENCHANTED_GOLDEN_APPLE", "f_42437_", "field_8367", nullptr };
        const char* sigs[] = { "Lnet/minecraft/class_1792;", "Lnet/minecraft/world/item/Item;", "Lnet/minecraft/item/Item;", nullptr };
        g_refillEnchantedGoldenAppleField_121 = ResolveRefillItemsStaticField121(env, names, sigs);
    }

    // Modern Item.getDescriptionId(ItemStack) -> String (e.g. item.minecraft.splash_potion.effect.healing)
    if (!g_itemGetDescriptionIdWithStack_121) {
        jclass itemCls = nullptr;
        const char* itemNames[] = {
            "net.minecraft.class_1792",
            "net.minecraft.world.item.Item",
            "net.minecraft.item.Item",
            nullptr
        };
        for (int i = 0; itemNames[i] && !itemCls; i++) {
            itemCls = LoadClassWithLoader(env, g_gameClassLoader, itemNames[i]);
            if (env->ExceptionCheck()) { env->ExceptionClear(); itemCls = nullptr; }
        }
        if (itemCls) {
            lc::EnsureMethodIDAnySig(env, itemCls, &g_itemGetDescriptionIdWithStack_121,
                {"getDescriptionId", "getTranslationKey", "method_7876", "m_5671_"}, {"(Lnet/minecraft/class_1799;)Ljava/lang/String;", "(Lnet/minecraft/world/item/ItemStack;)Ljava/lang/String;", "(Lnet/minecraft/item/ItemStack;)Ljava/lang/String;"});
            env->DeleteLocalRef(itemCls);
        }
    }

    // Modern DataComponents.POTION_CONTENTS (1.20.5+ / 1.21 / 26.1 / 26.2)
    if (!g_dataComponentsClass_121) {
        const char* dcNames[] = {
            "net.minecraft.class_9278",
            "net.minecraft.core.component.DataComponents",
            "net.minecraft.component.DataComponentTypes",
            nullptr
        };
        for (int i = 0; dcNames[i] && !g_dataComponentsClass_121; i++) {
            jclass cls = LoadClassWithLoader(env, g_gameClassLoader, dcNames[i]);
            if (env->ExceptionCheck()) { env->ExceptionClear(); cls = nullptr; }
            if (cls) g_dataComponentsClass_121 = (jclass)env->NewGlobalRef(cls);
        }
    }
    if (g_dataComponentsClass_121 && !g_dataComponentsPotionContentsField_121) {
        lc::EnsureStaticFieldIDAnySig(env, g_dataComponentsClass_121, &g_dataComponentsPotionContentsField_121,
            {"POTION_CONTENTS", "field_49386", "f_314188_"},
            {"Lnet/minecraft/class_9331;", "Lnet/minecraft/core/component/DataComponentType;", "Lnet/minecraft/component/ComponentType;", "Lnet/minecraft/component/type/PotionContentsComponent;"});
    }
    if (!g_itemStackGetComponent_121) {
        jclass stackCls = nullptr;
        const char* stackNames[] = {
            "net.minecraft.class_1799",
            "net.minecraft.world.item.ItemStack",
            "net.minecraft.item.ItemStack",
            nullptr
        };
        for (int i = 0; stackNames[i] && !stackCls; i++) {
            stackCls = LoadClassWithLoader(env, g_gameClassLoader, stackNames[i]);
            if (env->ExceptionCheck()) { env->ExceptionClear(); stackCls = nullptr; }
        }
        if (stackCls) {
            lc::EnsureMethodIDAnySig(env, stackCls, &g_itemStackGetComponent_121,
                {"get", "method_57353", "m_323215_"}, {"(Lnet/minecraft/class_9331;)Ljava/lang/Object;", "(Lnet/minecraft/core/component/DataComponentType;)Ljava/lang/Object;", "(Lnet/minecraft/component/ComponentType;)Ljava/lang/Object;"});
            env->DeleteLocalRef(stackCls);
        }
    }

    // Hover name -> Component.getString() fallback
    if (!g_itemStackGetHoverName_121) {
        jclass stackCls = nullptr;
        const char* stackNames[] = {
            "net.minecraft.class_1799",
            "net.minecraft.world.item.ItemStack",
            "net.minecraft.item.ItemStack",
            nullptr
        };
        for (int i = 0; stackNames[i] && !stackCls; i++) {
            stackCls = LoadClassWithLoader(env, g_gameClassLoader, stackNames[i]);
            if (env->ExceptionCheck()) { env->ExceptionClear(); stackCls = nullptr; }
        }
        if (stackCls) {
            lc::EnsureMethodIDAnySig(env, stackCls, &g_itemStackGetHoverName_121,
                {"getHoverName", "getName", "method_7864", "m_41786_"}, {"()Lnet/minecraft/class_2561;", "()Lnet/minecraft/network/chat/Component;", "()Lnet/minecraft/text/Text;"});
            env->DeleteLocalRef(stackCls);
        }
    }
    if (!g_componentGetString_121) {
        jclass compCls = nullptr;
        const char* compNames[] = {
            "net.minecraft.class_2561",
            "net.minecraft.network.chat.Component",
            "net.minecraft.text.Text",
            nullptr
        };
        for (int i = 0; compNames[i] && !compCls; i++) {
            compCls = LoadClassWithLoader(env, g_gameClassLoader, compNames[i]);
            if (env->ExceptionCheck()) { env->ExceptionClear(); compCls = nullptr; }
        }
        if (compCls) {
            lc::EnsureMethodIDAnySig(env, compCls, &g_componentGetString_121, {"getString", "method_10851", "m_130675_"}, {"()Ljava/lang/String;"});
            env->DeleteLocalRef(compCls);
        }
    }

    // Legacy ItemStack translation key (0-arg)
    if (!g_itemStackGetTranslationKey_121) {
        jclass stackCls = nullptr;
        const char* stackNames[] = {
            "net.minecraft.class_1799",
            "net.minecraft.world.item.ItemStack",
            "net.minecraft.item.ItemStack",
            nullptr
        };
        for (int i = 0; stackNames[i] && !stackCls; i++) {
            stackCls = LoadClassWithLoader(env, g_gameClassLoader, stackNames[i]);
            if (env->ExceptionCheck()) { env->ExceptionClear(); stackCls = nullptr; }
        }
        if (stackCls) {
            lc::EnsureMethodIDAnySig(env, stackCls, &g_itemStackGetTranslationKey_121,
                {"getTranslationKey", "getDescriptionId", "method_7866", "m_41603_"}, {"()Ljava/lang/String;"});
            env->DeleteLocalRef(stackCls);
        }
    }

    return true;
}

static bool ContainsHealingOrRegen(const std::string& raw) {
    if (raw.empty()) return false;
    std::string key = raw;
    for (char& ch : key) ch = (char)std::tolower((unsigned char)ch);
    return key.find("healing") != std::string::npos ||
           key.find("regen") != std::string::npos ||
           key.find("health") != std::string::npos ||
           key.find("instant_health") != std::string::npos ||
           key.find("leczenie") != std::string::npos ||
           key.find("regeneracja") != std::string::npos ||
           key.find("uzdrowienie") != std::string::npos ||
           key.find("zdrowie") != std::string::npos;
}

// Mirrors Vape's Refill filter: only potions whose effect name contains
// healing/regeneration count (e.g. ...effect.healing, ...strong_healing,
// ...regeneration). Speed/strength/etc. are excluded. Golden apples pass.
static bool IsRefillHealingPotionKey121(JNIEnv* env, jobject stackObj, jobject itemObj) {
    if (!env || !stackObj) return false;

    std::string detectedName;
    std::string detectedCompMap;
    std::string detectedDesc;

    jclass stackCls = env->GetObjectClass(stackObj);
    if (stackCls) {
        // 1. DataComponentMap via getComponents() / method_57353() / m_323215_() (1.20.5+ / 1.21 / 26.2)
        const char* compMapNames[] = { "getComponents", "method_57353", "m_323215_", "components", nullptr };
        const char* compMapSigs[] = {
            "()Lnet/minecraft/class_9323;",
            "()Lnet/minecraft/core/component/DataComponentMap;",
            "()Lnet/minecraft/component/ComponentMap;",
            "()Lnet/minecraft/core/component/PatchedDataComponentMap;",
            nullptr
        };
        for (int ni = 0; compMapNames[ni] && detectedCompMap.empty(); ni++) {
            for (int si = 0; compMapSigs[si] && detectedCompMap.empty(); si++) {
                jmethodID getCompMid = env->GetMethodID(stackCls, compMapNames[ni], compMapSigs[si]);
                if (env->ExceptionCheck()) { env->ExceptionClear(); getCompMid = nullptr; }
                if (getCompMid) {
                    jobject compMapObj = env->CallObjectMethod(stackObj, getCompMid);
                    if (env->ExceptionCheck()) { env->ExceptionClear(); compMapObj = nullptr; }
                    if (compMapObj) {
                        jclass cmCls = env->GetObjectClass(compMapObj);
                        if (cmCls) {
                            jmethodID toStr = env->GetMethodID(cmCls, "toString", "()Ljava/lang/String;");
                            if (env->ExceptionCheck()) { env->ExceptionClear(); toStr = nullptr; }
                            if (toStr) {
                                jstring sObj = (jstring)env->CallObjectMethod(compMapObj, toStr);
                                if (env->ExceptionCheck()) { env->ExceptionClear(); sObj = nullptr; }
                                if (sObj) {
                                    const char* c = env->GetStringUTFChars(sObj, nullptr);
                                    if (c) { detectedCompMap = c; env->ReleaseStringUTFChars(sObj, c); }
                                    env->DeleteLocalRef(sObj);
                                }
                            }
                            env->DeleteLocalRef(cmCls);
                        }
                        env->DeleteLocalRef(compMapObj);
                    }
                }
            }
        }

        // 2. Hover Name / Display Name via getName() / getHoverName() / method_7864()
        const char* nameMethodNames[] = { "getHoverName", "getName", "method_7864", "m_41786_", nullptr };
        const char* nameMethodSigs[] = {
            "()Lnet/minecraft/class_2561;",
            "()Lnet/minecraft/network/chat/Component;",
            "()Lnet/minecraft/text/Text;",
            nullptr
        };
        for (int ni = 0; nameMethodNames[ni] && detectedName.empty(); ni++) {
            for (int si = 0; nameMethodSigs[si] && detectedName.empty(); si++) {
                jmethodID getNameMid = env->GetMethodID(stackCls, nameMethodNames[ni], nameMethodSigs[si]);
                if (env->ExceptionCheck()) { env->ExceptionClear(); getNameMid = nullptr; }
                if (getNameMid) {
                    jobject textObj = env->CallObjectMethod(stackObj, getNameMid);
                    if (env->ExceptionCheck()) { env->ExceptionClear(); textObj = nullptr; }
                    if (textObj) {
                        detectedName = CallTextToString(env, textObj);
                        env->DeleteLocalRef(textObj);
                    }
                }
            }
        }

        env->DeleteLocalRef(stackCls);
    }

    if (ContainsHealingOrRegen(detectedCompMap)) return true;
    if (ContainsHealingOrRegen(detectedName)) return true;

    // 3. Modern Item.getDescriptionId(ItemStack)
    if (itemObj) {
        jclass itemCls = env->GetObjectClass(itemObj);
        if (itemCls) {
            const char* descNames[] = { "getDescriptionId", "getTranslationKey", "method_7876", "m_5671_", nullptr };
            const char* descSigs[] = {
                "(Lnet/minecraft/class_1799;)Ljava/lang/String;",
                "(Lnet/minecraft/world/item/ItemStack;)Ljava/lang/String;",
                "(Lnet/minecraft/item/ItemStack;)Ljava/lang/String;",
                nullptr
            };
            for (int ni = 0; descNames[ni] && detectedDesc.empty(); ni++) {
                for (int si = 0; descSigs[si] && detectedDesc.empty(); si++) {
                    jmethodID descMid = env->GetMethodID(itemCls, descNames[ni], descSigs[si]);
                    if (env->ExceptionCheck()) { env->ExceptionClear(); descMid = nullptr; }
                    if (descMid) {
                        jstring sObj = (jstring)env->CallObjectMethod(itemObj, descMid, stackObj);
                        if (env->ExceptionCheck()) { env->ExceptionClear(); sObj = nullptr; }
                        if (sObj) {
                            const char* c = env->GetStringUTFChars(sObj, nullptr);
                            if (c) { detectedDesc = c; env->ReleaseStringUTFChars(sObj, c); }
                            env->DeleteLocalRef(sObj);
                        }
                    }
                }
            }
            env->DeleteLocalRef(itemCls);
        }
    }

    if (ContainsHealingOrRegen(detectedDesc)) return true;

    DWORD now = GetTickCount();
    if (now - g_lastRefillFilterLogMs121 >= 5000) {
        g_lastRefillFilterLogMs121 = now;
        Log(std::string("Refill potion effect/translation check: name='") + detectedName + "' map='" + detectedCompMap + "' desc='" + detectedDesc + "'");
    }
    return false;
}

static bool IsRefillHealingStack121(JNIEnv* env, jobject stackObj) {
    if (!env || !stackObj) return false;
    jobject item = g_itemStackGetItem_121 ? env->CallObjectMethod(stackObj, g_itemStackGetItem_121) : nullptr;
    if (env->ExceptionCheck()) { env->ExceptionClear(); item = nullptr; }

    // 1. Potion check (Splash or Drinkable)
    if (IsRefillHealingPotionKey121(env, stackObj, item)) {
        if (item) env->DeleteLocalRef(item);
        return true;
    }

    // 2. Golden Apple / Enchanted Golden Apple static item check
    bool isGoldenApple = false;
    if (item && g_itemsClass_121) {
        auto matches = [&](jfieldID field) {
            if (!field) return false;
            jobject target = env->GetStaticObjectField(g_itemsClass_121, field);
            if (env->ExceptionCheck()) { env->ExceptionClear(); target = nullptr; return false; }
            bool same = target && env->IsSameObject(item, target) == JNI_TRUE;
            if (target) env->DeleteLocalRef(target);
            return same;
        };

        if (g_refillGoldenAppleField_121 && matches(g_refillGoldenAppleField_121)) {
            isGoldenApple = true;
        }
        if (!isGoldenApple && g_refillEnchantedGoldenAppleField_121 && matches(g_refillEnchantedGoldenAppleField_121)) {
            isGoldenApple = true;
        }
    }

    // 3. Fallback name check for Golden Apple
    if (!isGoldenApple) {
        jclass stackCls = env->GetObjectClass(stackObj);
        if (stackCls) {
            const char* nameMethodNames[] = { "getHoverName", "getName", "method_7864", "m_41786_", nullptr };
            const char* nameMethodSigs[] = {
                "()Lnet/minecraft/class_2561;",
                "()Lnet/minecraft/network/chat/Component;",
                "()Lnet/minecraft/text/Text;",
                nullptr
            };
            for (int ni = 0; nameMethodNames[ni] && !isGoldenApple; ni++) {
                for (int si = 0; nameMethodSigs[si] && !isGoldenApple; si++) {
                    jmethodID getNameMid = env->GetMethodID(stackCls, nameMethodNames[ni], nameMethodSigs[si]);
                    if (env->ExceptionCheck()) { env->ExceptionClear(); getNameMid = nullptr; }
                    if (getNameMid) {
                        jobject textObj = env->CallObjectMethod(stackObj, getNameMid);
                        if (env->ExceptionCheck()) { env->ExceptionClear(); textObj = nullptr; }
                        if (textObj) {
                            std::string name = CallTextToString(env, textObj);
                            env->DeleteLocalRef(textObj);
                            for (char& c : name) c = (char)std::tolower((unsigned char)c);
                            if (name.find("golden apple") != std::string::npos ||
                                name.find("jabłko") != std::string::npos ||
                                name.find("gapple") != std::string::npos) {
                                isGoldenApple = true;
                            }
                        }
                    }
                }
            }
            env->DeleteLocalRef(stackCls);
        }
    }

    if (item) env->DeleteLocalRef(item);
    return isGoldenApple;
}

static std::string BuildModernRefillStateJson(JNIEnv* env, jobject screenObj, const std::string& screenName, bool enabled) {
    if (!enabled || !env || !screenObj) return "null";
    // Exclude creative inventory screens
    if (ScreenChainContainsClass121(screenName, "CreativeModeInventoryScreen") ||
        ScreenChainContainsClass121(screenName, "CreativeInventoryScreen") ||
        ScreenChainContainsClass121(screenName, "class_481")) {
        return "null";
    }
    // Survival inventory only (Mojmap/Yarn InventoryScreen, Intermediary class_490)
    if (!ScreenChainContainsClass121(screenName, "InventoryScreen") &&
        !ScreenChainContainsClass121(screenName, "class_490")) {
        return "null";
    }
    if (!EnsureRefillItemMappings121(env)) {
        LogThrowPotModernRateLimited("refill item mappings unavailable");
        return "null";
    }

    if (!ResolveModernChestStealerMappings(env, screenObj)) {
        LogChestStealerMappingMissing121(MissingChestStealerMappingDetail121());
        return "null";
    }

    jobject handlerObj = env->GetObjectField(screenObj, g_chestStealerScreenHandlerField_121);
    if (env->ExceptionCheck()) { env->ExceptionClear(); handlerObj = nullptr; }
    if (!handlerObj) return "null";

    int windowId = env->GetIntField(handlerObj, g_chestStealerHandlerSyncIdField_121);
    int guiX = env->GetIntField(screenObj, g_chestStealerScreenXField_121);
    int guiY = env->GetIntField(screenObj, g_chestStealerScreenYField_121);
    int screenWidth = env->GetIntField(screenObj, g_chestStealerScreenWidthField_121);
    int screenHeight = env->GetIntField(screenObj, g_chestStealerScreenHeightField_121);
    if (env->ExceptionCheck()) {
        env->ExceptionClear();
        env->DeleteLocalRef(handlerObj);
        return "null";
    }

    jobject slotsObj = env->GetObjectField(handlerObj, g_chestStealerHandlerSlotsField_121);
    if (env->ExceptionCheck()) { env->ExceptionClear(); slotsObj = nullptr; }
    env->DeleteLocalRef(handlerObj);
    if (!slotsObj) return "null";

    jclass listAccessCls = nullptr;
    jmethodID sizeMid = nullptr;
    jmethodID getMid = nullptr;
    if (!ResolveListAccess121(env, slotsObj, sizeMid, getMid, listAccessCls)) {
        if (listAccessCls) env->DeleteLocalRef(listAccessCls);
        env->DeleteLocalRef(slotsObj);
        return "null";
    }

    int size = env->CallIntMethod(slotsObj, sizeMid);
    if (env->ExceptionCheck()) { env->ExceptionClear(); size = 0; }
    // Player screen handler: 46 slots (9-35 backpack, 36-44 hotbar, 45 offhand).
    if (size < 45 || screenWidth <= 0 || screenHeight <= 0) {
        env->DeleteLocalRef(listAccessCls);
        env->DeleteLocalRef(slotsObj);
        return "null";
    }

    bool hotbarHasRoom = false;
    for (int i = 36; i <= 44 && !hotbarHasRoom; i++) {
        jobject slotObj = env->CallObjectMethod(slotsObj, getMid, i);
        if (env->ExceptionCheck()) { env->ExceptionClear(); continue; }
        if (!slotObj) { hotbarHasRoom = true; continue; }
        if (!ResolveModernChestStealerSlotMappings(env, slotObj)) {
            env->DeleteLocalRef(slotObj);
            continue;
        }
        bool hasStack = env->CallBooleanMethod(slotObj, g_chestStealerSlotHasStackMethod_121) == JNI_TRUE;
        if (env->ExceptionCheck()) { env->ExceptionClear(); hasStack = false; }
        if (!hasStack) {
            hotbarHasRoom = true;
        } else if (g_chestStealerSlotGetStackMethod_121) {
            jobject st = env->CallObjectMethod(slotObj, g_chestStealerSlotGetStackMethod_121);
            if (env->ExceptionCheck()) { env->ExceptionClear(); st = nullptr; }
            if (st) {
                jclass stCls = env->GetObjectClass(st);
                if (stCls) {
                    const char* emptyNames[] = { "isEmpty", "method_7960", "m_41619_", nullptr };
                    for (int ei = 0; emptyNames[ei]; ei++) {
                        jmethodID emptyMid = env->GetMethodID(stCls, emptyNames[ei], "()Z");
                        if (env->ExceptionCheck()) { env->ExceptionClear(); emptyMid = nullptr; }
                        if (emptyMid) {
                            if (env->CallBooleanMethod(st, emptyMid) == JNI_TRUE) {
                                hotbarHasRoom = true;
                            }
                            break;
                        }
                    }
                    env->DeleteLocalRef(stCls);
                }
                env->DeleteLocalRef(st);
            } else {
                hotbarHasRoom = true;
            }
        }
        env->DeleteLocalRef(slotObj);
    }

    std::ostringstream slotsJson;
    int count = 0;
    if (hotbarHasRoom) {
        for (int i = 9; i <= 35; i++) {
            jobject slotObj = env->CallObjectMethod(slotsObj, getMid, i);
            if (env->ExceptionCheck()) { env->ExceptionClear(); slotObj = nullptr; }
            if (!slotObj) continue;
            if (!ResolveModernChestStealerSlotMappings(env, slotObj)) {
                LogChestStealerMappingMissing121(MissingChestStealerSlotMappingDetail121());
                env->DeleteLocalRef(slotObj);
                continue;
            }
            bool hasStack = env->CallBooleanMethod(slotObj, g_chestStealerSlotHasStackMethod_121) == JNI_TRUE;
            if (env->ExceptionCheck()) { env->ExceptionClear(); hasStack = false; }
            bool isHealing = false;
            if (hasStack && g_chestStealerSlotGetStackMethod_121) {
                jobject stackObj = env->CallObjectMethod(slotObj, g_chestStealerSlotGetStackMethod_121);
                if (env->ExceptionCheck()) { env->ExceptionClear(); stackObj = nullptr; }
                if (stackObj) {
                    isHealing = IsRefillHealingStack121(env, stackObj);
                    env->DeleteLocalRef(stackObj);
                }
            }

            if (isHealing) {
                int slotNumber = env->GetIntField(slotObj, g_chestStealerSlotIdField_121);
                int slotX = env->GetIntField(slotObj, g_chestStealerSlotXField_121);
                int slotY = env->GetIntField(slotObj, g_chestStealerSlotYField_121);
                if (env->ExceptionCheck()) {
                    env->ExceptionClear();
                } else {
                    if (count > 0) slotsJson << ",";
                    slotsJson << "{\"index\":" << i
                              << ",\"slotNumber\":" << slotNumber
                              << ",\"x\":" << (guiX + slotX + 8)
                              << ",\"y\":" << (guiY + slotY + 8)
                              << "}";
                    count++;
                }
            }
            env->DeleteLocalRef(slotObj);
        }
    }

    env->DeleteLocalRef(listAccessCls);
    env->DeleteLocalRef(slotsObj);

    std::ostringstream out;
    out << "{\"ready\":" << (count > 0 ? "true" : "false")
        << ",\"windowId\":" << windowId
        << ",\"screenWidth\":" << screenWidth
        << ",\"screenHeight\":" << screenHeight
        << ",\"slots\":[" << slotsJson.str() << "]}";
    return out.str();
}

struct ChestProbeOffset121 { int dx, dy, dz; int distSq; };

static void UpdateChestStealerPhysicalProbe(JNIEnv* env) {
    // Serialize cache/JNI initialization with the fast-poll remap resets.
    LockGuard remapGuard(g_jniRemapMtx);
    bool found = false;
    if (env && g_mcInstance && g_playerField_121 && g_worldField_121) {
        jobject self = env->GetObjectField(g_mcInstance, g_playerField_121);
        if (env->ExceptionCheck()) { env->ExceptionClear(); self = nullptr; }
        if (self) {
            EnsureEntityMethods(env, self);
            if (g_getX_121 && g_getY_121 && g_getZ_121) {
                const double px = CallDoubleNoArgs(env, self, g_getX_121);
                const double py = CallDoubleNoArgs(env, self, g_getY_121);
                const double pz = CallDoubleNoArgs(env, self, g_getZ_121);
                if (std::isfinite(px) && std::isfinite(py) && std::isfinite(pz)) {
                    static std::vector<ChestProbeOffset121> offsets;
                    if (offsets.empty()) {
                        for (int dx = -7; dx <= 7; ++dx)
                            for (int dy = -7; dy <= 7; ++dy)
                                for (int dz = -7; dz <= 7; ++dz) {
                                    const int sq = dx * dx + dy * dy + dz * dz;
                                    if (sq <= 49) offsets.push_back({dx, dy, dz, sq});
                                }
                        std::sort(offsets.begin(), offsets.end(),
                            [](const ChestProbeOffset121& a, const ChestProbeOffset121& b) {
                                return a.distSq < b.distSq;
                            });
                    }
                    const int bx = (int)std::floor(px);
                    const int by = (int)std::floor(py);
                    const int bz = (int)std::floor(pz);
                    const double cy = py + 1.0;
                    const double maxDistSq = 6.5 * 6.5;
                    for (const auto& off : offsets) {
                        const double dx = (bx + off.dx + 0.5) - px;
                        const double dy = (by + off.dy + 0.5) - cy;
                        const double dz = (bz + off.dz + 0.5) - pz;
                        if (dx * dx + dy * dy + dz * dz > maxDistSq) continue;
                        jobject block = nullptr;
                        std::string desc;
                        if (!GetBlockAt121IsNonAir(env, bx + off.dx, by + off.dy, bz + off.dz, &block, &desc)) continue;
                        bool chest = false;
                        if (block) {
                            std::string lower;
                            lower.reserve(desc.size());
                            for (char ch : desc) lower.push_back((char)std::tolower((unsigned char)ch));
                            chest = IsChestLikeToken(lower);
                            env->DeleteLocalRef(block);
                        }
                        if (chest) {
                            found = true;
                            break;
                        }
                    }
                }
            }
            env->DeleteLocalRef(self);
        }
    }
    g_chestStealerBlockProbeFound.store(found, std::memory_order_release);
}

static void UpdateChestList(JNIEnv* env) {
    DWORD now = GetTickCount();
    if (now - g_lastChestScanMs < 100) return;
    if (IsWorldTransitionActive()) return;
    // Skip the chunk block-entity map while a container screen is open: the game
    // thread mutates it as the container opens/closes, causing a race that crashes
    // via IsInstanceOf on a partially-constructed object.  The log shows BEs
    // jumping to 595-727 exactly when ContainerScreen / AbstractContainerScreen
    // appears in the screen chain.  Keep the physical-chest answer fresh with a
    // bounded block-state probe instead of freezing the cached list.
    {
        std::string sn;
        { LockGuard lk(g_jniStateMtx); sn = g_jniScreenName; }
        if (sn.find("ContainerScreen") != std::string::npos ||
            sn.find("AbstractContainerScreen") != std::string::npos) {
            const DWORD lastProbe = g_chestStealerBlockProbeAtMs.load(std::memory_order_acquire);
            if (now - lastProbe >= kChestStealerBlockProbeIntervalMs) {
                g_chestStealerBlockProbeAtMs.store(now, std::memory_order_release);
                UpdateChestStealerPhysicalProbe(env);
            }
            return;
        }
    }
    g_lastChestScanMs = now;
    g_chestStealerBlockProbeFound.store(false, std::memory_order_release);
    g_chestStealerBlockProbeAtMs.store(0, std::memory_order_release);
    std::vector<ChestData121> localList;

    // Diagnostic: log entry every 5 seconds
    static DWORD s_chestEntryLogMs = 0;
    bool entryLog = (now - s_chestEntryLogMs > 5000);
    if (entryLog) s_chestEntryLogMs = now;

    if (!g_mcInstance || !g_worldField_121 || !g_playerField_121) {
        if (entryLog) Log("ChestESP: precondition fail mc=" + std::to_string((long long)g_mcInstance) + " world=" + std::to_string((long long)g_worldField_121) + " player=" + std::to_string((long long)g_playerField_121));
        return;
    }
    jobject worldObj = env->GetObjectField(g_mcInstance, g_worldField_121);
    if (env->ExceptionCheck()) { env->ExceptionClear(); worldObj = nullptr; }
    if (!worldObj) {
        if (entryLog) Log("ChestESP: worldObj is null");
        return;
    }

    // Player position — use bg cam state (already read this iteration; no extra JNI)
    double sx = 0, sy = 0, sz = 0;
    { LockGuard lk(g_bgCamMutex); sx = g_bgCamState.camX; sy = g_bgCamState.camY; sz = g_bgCamState.camZ; }

    EnsureBlockEntityClass(env);
    if (!EnsureChunkAccess(env, worldObj)) {
        if (entryLog) Log("ChestESP: EnsureChunkAccess failed");
        env->DeleteLocalRef(worldObj);
        return;
    }

    // Ensure direct HashMap field access (eliminates Call*Method for BE iteration)
    EnsureHashMapDirectFields(env);

    int pcx = (int)std::floor(sx) >> 4;
    int pcz = (int)std::floor(sz) >> 4;
    int RANGE = 4;
    { LockGuard lk(g_configMutex); RANGE = lc::ClampChestEspRange(g_config.chestEspRange); }

    static DWORD lastLogMs = 0;
    bool shouldLog = (now - lastLogMs > 5000);
    static bool loggedMapDiag = false;
    int totalChests = 0;
    int totalBEsScanned = 0;
    bool sawHashMap = false;
    bool usedDirectPath = false;
    bool usedFallbackPath = false;
    int chunksScanned = 0;
    int chunksWithBEMap = 0;

    lc::EvictChunksOutsideRange(g_chestChunkCache, pcx, pcz, RANGE);
    const int chestBudget = lc::ChestEspChunkScanBudget();
    std::vector<std::pair<int, int> > chestOrder;
    lc::BuildNearToFarChunkOffsets(RANGE, chestOrder);
    for (size_t ci = 0; ci < chestOrder.size(); ci++) {
            if (IsWorldTransitionActive()) break;
            int ccx = pcx + chestOrder[ci].first;
            int ccz = pcz + chestOrder[ci].second;
            long long chestKey = lc::ChunkKey(ccx, ccz);
            if (g_chestChunkCache.find(chestKey) != g_chestChunkCache.end()) continue;
            if (chunksScanned >= chestBudget) continue;
            jobject chunkObj = env->CallObjectMethod(worldObj, g_worldGetChunkMethod_121, ccx, ccz);
            if (env->ExceptionCheck()) { env->ExceptionClear(); continue; }
            if (!chunkObj) continue;
            chunksScanned++;
            std::vector<ChestData121> chunkChests;

            if (!g_chunkBlockEntitiesMapField_121)
                EnsureChunkBEMap(env, chunkObj);

            if (g_chunkBlockEntitiesMapField_121) {
                jobject mapObj = env->GetObjectField(chunkObj, g_chunkBlockEntitiesMapField_121);
                if (env->ExceptionCheck()) { env->ExceptionClear(); mapObj = nullptr; }
                if (mapObj) {
                    chunksWithBEMap++;
                    if (!loggedMapDiag) {
                        loggedMapDiag = true;
                        Log("ChestESP: blockEntities map found on chunk.");
                    }
                    // Iterate via HashMap.table[] — zero Call*Method
                    // SAFETY: only use direct field access if mapObj is actually a HashMap
                    // (Lunar might use a custom Map impl; wrong field offset = ACCESS_VIOLATION)
                    bool iterated = false;
                    bool isHashMap = (g_javaHashMapClass && 
                                      env->IsInstanceOf(mapObj, g_javaHashMapClass) == JNI_TRUE);
                    if (isHashMap) sawHashMap = true;
                    if (isHashMap && g_javaHashMapTableField && g_javaHMNodeValueField && g_javaHMNodeNextField) {
                        jobjectArray tbl = (jobjectArray)env->GetObjectField(mapObj, g_javaHashMapTableField);
                        if (env->ExceptionCheck()) { env->ExceptionClear(); tbl = nullptr; }
                        if (tbl) {
                            jsize tlen = env->GetArrayLength(tbl);
                            if (env->ExceptionCheck()) { env->ExceptionClear(); env->DeleteLocalRef(tbl); tbl = nullptr; }
                            if (tbl) {
                            iterated = true;
                            usedDirectPath = true;
                            for (jsize ti = 0; ti < tlen; ti++) {
                                jobject node = env->GetObjectArrayElement(tbl, ti);
                                if (env->ExceptionCheck()) { env->ExceptionClear(); node = nullptr; }
                                while (node) {
                                    jobject be = env->GetObjectField(node, g_javaHMNodeValueField);
                                    if (env->ExceptionCheck()) { env->ExceptionClear(); be = nullptr; }
                                    if (be) {
                                        totalBEsScanned++;
                                        if (IsChestBlockEntity(env, be)) {
                                            totalChests++;
                                            EnsureBlockPosCache(env, be);
                                            double cx2 = 0.5, cy2 = 0.0, cz2 = 0.5;
                                            bool gotPos = false;
                                            int posPath = 0;
                                            // Path 1: read BlockPos directly from the map KEY (no getPos() call)
                                            if (!gotPos && g_javaHMNodeKeyField) {
                                                jobject keyBp = env->GetObjectField(node, g_javaHMNodeKeyField);
                                                if (env->ExceptionCheck()) { env->ExceptionClear(); keyBp = nullptr; }
                                                if (keyBp) {
                                                    // Verify key is actually a BlockPos before reading fields
                                                    bool isBP = g_blockPosClass_121 && env->IsInstanceOf(keyBp, g_blockPosClass_121);
                                                    if (isBP) {
                                                        gotPos = ReadBlockPosCoords(env, keyBp, cx2, cy2, cz2);
                                                        if (gotPos) { cx2 += 0.5; cz2 += 0.5; posPath = 1; }
                                                    }
                                                    static bool s_keyDiag = false;
                                                    if (!s_keyDiag) {
                                                        s_keyDiag = true;
                                                        jclass keyCls = env->GetObjectClass(keyBp);
                                                        std::string keyClsName = keyCls ? GetClassNameFromClass(env, keyCls) : "null";
                                                        if (keyCls) env->DeleteLocalRef(keyCls);
                                                        Log("ChestKey diag: isBP=" + std::to_string(isBP) + " keyClass=" + keyClsName
                                                            + " gotPos=" + std::to_string(gotPos)
                                                            + " cx=" + std::to_string(cx2) + " cy=" + std::to_string(cy2) + " cz=" + std::to_string(cz2));
                                                    }
                                                    env->DeleteLocalRef(keyBp);
                                                }
                                            }
                                            // Path 2: direct field on BlockEntity
                                            if (!gotPos && g_beBlockPosField_121) {
                                                jobject bp = env->GetObjectField(be, g_beBlockPosField_121);
                                                if (env->ExceptionCheck()) { env->ExceptionClear(); bp = nullptr; }
                                                if (bp) {
                                                    gotPos = ReadBlockPosCoords(env, bp, cx2, cy2, cz2);
                                                    if (gotPos) { cx2 += 0.5; cz2 += 0.5; posPath = 2; }
                                                    env->DeleteLocalRef(bp);
                                                }
                                            }
                                            // Path 3: call getPos() on BlockEntity
                                            if (!gotPos && g_beGetPos_121) {
                                                jobject bp = env->CallObjectMethod(be, g_beGetPos_121);
                                                if (env->ExceptionCheck()) { env->ExceptionClear(); bp = nullptr; }
                                                if (bp) {
                                                    gotPos = ReadBlockPosCoords(env, bp, cx2, cy2, cz2);
                                                    if (gotPos) { cx2 += 0.5; cz2 += 0.5; posPath = 3; }
                                                    env->DeleteLocalRef(bp);
                                                }
                                            }
                                            static bool s_posDiag = false;
                                            if (!s_posDiag) {
                                                s_posDiag = true;
                                                Log("ChestPos diag: gotPos=" + std::to_string(gotPos) + " path=" + std::to_string(posPath)
                                                    + " pos=(" + std::to_string(cx2) + "," + std::to_string(cy2) + "," + std::to_string(cz2) + ")"
                                                    + " beGetPos=" + std::to_string(g_beGetPos_121 ? 1 : 0)
                                                    + " beField=" + std::to_string(g_beBlockPosField_121 ? 1 : 0)
                                                    + " keyField=" + std::to_string(g_javaHMNodeKeyField ? 1 : 0));
                                            }
                                            if (gotPos) {
                                                chunkChests.push_back({cx2, cy2, cz2, 0.0});
                                            }
                                        }
                                        env->DeleteLocalRef(be);
                                    }
                                    jobject nxt = env->GetObjectField(node, g_javaHMNodeNextField);
                                    if (env->ExceptionCheck()) { env->ExceptionClear(); nxt = nullptr; }
                                    env->DeleteLocalRef(node);
                                    node = nxt;
                                }
                            }
                            env->DeleteLocalRef(tbl);
                            } // inner if(tbl) after GetArrayLength check
                        } // outer if(tbl)
                    }
                    if (!iterated) {
                        usedFallbackPath = true;
                        // Fallback: old iterator approach if direct fields failed
                        jclass mapCls = env->FindClass("java/util/Map");
                        jmethodID mEntrySet = mapCls ? env->GetMethodID(mapCls, "entrySet", "()Ljava/util/Set;") : nullptr;
                        if (env->ExceptionCheck()) { env->ExceptionClear(); mEntrySet = nullptr; }
                        jclass colCls = env->FindClass("java/util/Collection");
                        jmethodID mIter = colCls ? env->GetMethodID(colCls, "iterator", "()Ljava/util/Iterator;") : nullptr;
                        if (env->ExceptionCheck()) { env->ExceptionClear(); mIter = nullptr; }
                        jclass itCls = env->FindClass("java/util/Iterator");
                        jmethodID mHN = itCls ? env->GetMethodID(itCls, "hasNext", "()Z") : nullptr;
                        jmethodID mNxt2 = itCls ? env->GetMethodID(itCls, "next", "()Ljava/lang/Object;") : nullptr;
                        if (env->ExceptionCheck()) { env->ExceptionClear(); mHN = mNxt2 = nullptr; }
                        jclass entryCls = env->FindClass("java/util/Map$Entry");
                        jmethodID mGetKey = entryCls ? env->GetMethodID(entryCls, "getKey", "()Ljava/lang/Object;") : nullptr;
                        jmethodID mGetVal = entryCls ? env->GetMethodID(entryCls, "getValue", "()Ljava/lang/Object;") : nullptr;
                        if (env->ExceptionCheck()) { env->ExceptionClear(); mGetKey = mGetVal = nullptr; }
                        if (mEntrySet && mIter && mHN && mNxt2 && mGetKey && mGetVal) {
                            jobject col = env->CallObjectMethod(mapObj, mEntrySet);
                            if (env->ExceptionCheck()) { env->ExceptionClear(); col = nullptr; }
                            if (col) {
                                jobject it = env->CallObjectMethod(col, mIter);
                                if (env->ExceptionCheck()) { env->ExceptionClear(); it = nullptr; }
                                if (it) {
                                    while (true) {
                                        jboolean hn = env->CallBooleanMethod(it, mHN);
                                        if (env->ExceptionCheck()) { env->ExceptionClear(); break; }
                                        if (!hn) break;
                                        jobject entryObj = env->CallObjectMethod(it, mNxt2);
                                        if (env->ExceptionCheck()) { env->ExceptionClear(); if (entryObj) env->DeleteLocalRef(entryObj); break; }
                                        if (!entryObj) continue;
                                        jobject keyBp = env->CallObjectMethod(entryObj, mGetKey);
                                        if (env->ExceptionCheck()) { env->ExceptionClear(); keyBp = nullptr; }
                                        jobject be = env->CallObjectMethod(entryObj, mGetVal);
                                        if (env->ExceptionCheck()) { env->ExceptionClear(); if (keyBp) env->DeleteLocalRef(keyBp); env->DeleteLocalRef(entryObj); break; }
                                        env->DeleteLocalRef(entryObj);
                                        if (!be) continue;
                                        totalBEsScanned++;
                                        if (IsChestBlockEntity(env, be)) {
                                            totalChests++;
                                            EnsureBlockPosCache(env, be);
                                            double cx2 = 0.5, cy2 = 0.0, cz2 = 0.5;
                                            bool gotPos = false;
                                            if (!gotPos && keyBp && g_blockPosClass_121 && env->IsInstanceOf(keyBp, g_blockPosClass_121)) {
                                                gotPos = ReadBlockPosCoords(env, keyBp, cx2, cy2, cz2);
                                                if (gotPos) { cx2 += 0.5; cz2 += 0.5; }
                                            }
                                            if (!gotPos && g_beGetPos_121) {
                                                jobject bp = env->CallObjectMethod(be, g_beGetPos_121);
                                                if (!env->ExceptionCheck() && bp) {
                                                    gotPos = ReadBlockPosCoords(env, bp, cx2, cy2, cz2);
                                                    if (gotPos) { cx2 += 0.5; cz2 += 0.5; }
                                                    env->DeleteLocalRef(bp);
                                                } else env->ExceptionClear();
                                            }
                                            if (!gotPos && g_beBlockPosField_121) {
                                                jobject bp = env->GetObjectField(be, g_beBlockPosField_121);
                                                if (!env->ExceptionCheck() && bp) {
                                                    gotPos = ReadBlockPosCoords(env, bp, cx2, cy2, cz2);
                                                    if (gotPos) { cx2 += 0.5; cz2 += 0.5; }
                                                    env->DeleteLocalRef(bp);
                                                } else env->ExceptionClear();
                                            }
                                            if (gotPos) {
                                                chunkChests.push_back({cx2, cy2, cz2, 0.0});
                                            }
                                        }
                                        if (keyBp) env->DeleteLocalRef(keyBp);
                                        env->DeleteLocalRef(be);
                                    }
                                    env->DeleteLocalRef(it);
                                }
                                env->DeleteLocalRef(col);
                            }
                        }
                        if (mapCls) env->DeleteLocalRef(mapCls);
                        if (colCls) env->DeleteLocalRef(colCls);
                        if (itCls)  env->DeleteLocalRef(itCls);
                        if (entryCls) env->DeleteLocalRef(entryCls);
                    }
                    env->DeleteLocalRef(mapObj);
                }
            }
            env->DeleteLocalRef(chunkObj);
            g_chestChunkCache[chestKey].hits = std::move(chunkChests);
    }

    for (auto& kv : g_chestChunkCache) {
        for (auto& h : kv.second.hits) {
            ChestData121 d = h;
            double ddx = d.x - sx, ddy = d.y - sy, ddz = d.z - sz;
            d.dist = std::sqrt(ddx * ddx + ddy * ddy + ddz * ddz);
            localList.push_back(d);
        }
    }

    if (shouldLog) { lastLogMs = now; Log("UpdateChestList: chunks=" + std::to_string(chunksScanned) + " withMap=" + std::to_string(chunksWithBEMap) + " chests=" + std::to_string(totalChests) + " listed=" + std::to_string(localList.size()) + " BEs=" + std::to_string(totalBEsScanned) + " hmDirect=" + std::to_string(g_javaHashMapTableField ? 1 : 0) + " hashMapSeen=" + std::to_string(sawHashMap ? 1 : 0) + " usedDirect=" + std::to_string(usedDirectPath ? 1 : 0) + " usedFallback=" + std::to_string(usedFallbackPath ? 1 : 0)); }

    env->DeleteLocalRef(worldObj);

    std::sort(localList.begin(), localList.end(), [](const ChestData121& a, const ChestData121& b){ return a.dist < b.dist; });

    // Screen-space rectangles generated on this scan thread are stale during
    // high-speed camera movement. Fabric chest ESP is projected at render time
    // from the current camera snapshot instead.
    const bool cacheRendererScreenRects = false;
    if (cacheRendererScreenRects && g_gameRendererProjectPointToScreen_121 && g_gameRendererField_121) {
        jobject gameRenderer = env->GetObjectField(g_mcInstance, g_gameRendererField_121);
        if (env->ExceptionCheck()) { env->ExceptionClear(); gameRenderer = nullptr; }
        if (gameRenderer) {
            const size_t projectionLimit = (std::min)(localList.size(), (size_t)20);
            const double offsets[8][3] = {
                {-0.5, 0.0, -0.5}, {0.5, 0.0, -0.5}, {-0.5, 0.0, 0.5}, {0.5, 0.0, 0.5},
                {-0.5, 1.0, -0.5}, {0.5, 1.0, -0.5}, {-0.5, 1.0, 0.5}, {0.5, 1.0, 0.5}
            };
            for (size_t i = 0; i < projectionLimit; ++i) {
                ChestData121& chest = localList[i];
                float minX = 999999.0f, minY = 999999.0f;
                float maxX = -999999.0f, maxY = -999999.0f;
                int projectedCorners = 0;
                for (int corner = 0; corner < 8; ++corner) {
                    float x = 0.0f, y = 0.0f;
                    if (!ProjectWorldPointToScreen121(env, gameRenderer,
                            LegoVec3{chest.x + offsets[corner][0], chest.y + offsets[corner][1], chest.z + offsets[corner][2]},
                            &x, &y)) continue;
                    minX = (std::min)(minX, x); minY = (std::min)(minY, y);
                    maxX = (std::max)(maxX, x); maxY = (std::max)(maxY, y);
                    ++projectedCorners;
                }
                if (projectedCorners >= 4) {
                    chest.minScreenX = minX; chest.minScreenY = minY;
                    chest.maxScreenX = maxX; chest.maxScreenY = maxY;
                    chest.hasScreenRect = true;
                }
            }
            env->DeleteLocalRef(gameRenderer);
        }
    }
    { LockGuard lk(g_chestListMutex); g_chestList.swap(localList); }
}

// ===================== BLOCK ESP / X-RAY SCAN (modern) =====================
// Section + block-identity JNI handles (resolved lazily; cached method/field IDs).
static jclass    g_chunkSectionClass_121     = nullptr;
static jmethodID g_chunkGetSectionArray_121  = nullptr; // WorldChunk.getSectionArray() -> ChunkSection[]
static jmethodID g_sectionIsEmpty_121        = nullptr; // ChunkSection.isEmpty()/hasOnlyAir() -> Z
static jmethodID g_sectionGetBlockState_121  = nullptr; // ChunkSection.getBlockState(III) -> BlockState
static jmethodID g_worldGetBottomY_121       = nullptr; // World.getBottomY()/getMinY() -> I

// Distinct Block singleton -> normalized path token (global refs, JVM lifetime; bounded small).
struct BlockIdCacheEntry121 { jobject block; std::string id; };
static std::vector<BlockIdCacheEntry121> g_blockIdCache_121;

// Per-chunk scan cache, populated round-robin; invalidated on target change / leave-range.
struct BlockEspChunkCache121 { std::vector<BlockEspData121> hits; };
static std::map<long long, BlockEspChunkCache121> g_blockEspChunkCache;
static LONG g_blockEspCacheVersion = -1;

static void EnsureBlockEspSectionMappings(JNIEnv* env, jobject chunkObj, jobject worldObj) {
    if (!env) return;
    const unsigned long long generation = CurrentMappingGeneration121();
    const bool probeBase = g_blockEspBaseMappingProbeGate121.Begin(generation);
    const bool probeChunk = chunkObj && g_blockEspMappingProbeGate121.Begin(generation);
    if (!probeBase && !probeChunk) return;
    if (chunkObj && !g_chunkGetSectionArray_121) {
        jclass cls = env->GetObjectClass(chunkObj);
        if (cls) {
            struct { const char* name; const char* sig; } tries[] = {
                { "getSectionArray", "()[Lnet/minecraft/class_2826;" },
                { "method_38259",    "()[Lnet/minecraft/class_2826;" },
                { "getSections",     "()[Lnet/minecraft/world/level/chunk/LevelChunkSection;" },
                { "getSectionArray", "()[Lnet/minecraft/world/level/chunk/LevelChunkSection;" },
            };
            for (auto& t : tries) {
                g_chunkGetSectionArray_121 = env->GetMethodID(cls, t.name, t.sig);
                if (env->ExceptionCheck()) { env->ExceptionClear(); g_chunkGetSectionArray_121 = nullptr; }
                if (g_chunkGetSectionArray_121) break;
            }
            env->DeleteLocalRef(cls);
        }
    }
    if (!g_chunkSectionClass_121) {
        const char* names[] = {
            "net.minecraft.class_2826",
            "net.minecraft.world.level.chunk.LevelChunkSection",
            "net.minecraft.world.chunk.ChunkSection",
            nullptr
        };
        for (int i = 0; names[i] && !g_chunkSectionClass_121; i++) {
            jclass c = nullptr;
            if (g_gameClassLoader) c = LoadClassWithLoader(env, g_gameClassLoader, names[i]);
            if (!c) {
                std::string alt = names[i]; std::replace(alt.begin(), alt.end(), '.', '/');
                c = env->FindClass(alt.c_str());
                if (env->ExceptionCheck()) { env->ExceptionClear(); c = nullptr; }
            }
            if (c) { g_chunkSectionClass_121 = (jclass)env->NewGlobalRef(c); env->DeleteLocalRef(c); }
        }
    }
    if (g_chunkSectionClass_121 && !g_sectionGetBlockState_121) {
        lc::EnsureMethodIDAnySig(env, g_chunkSectionClass_121, &g_sectionGetBlockState_121,
            {"getBlockState", "method_12254"}, {"(III)Lnet/minecraft/class_2680;", "(III)Lnet/minecraft/world/level/block/state/BlockState;", "(III)Lnet/minecraft/block/BlockState;"});
    }
    if (g_chunkSectionClass_121 && !g_sectionIsEmpty_121) {
        lc::EnsureMethodID(env, g_chunkSectionClass_121, &g_sectionIsEmpty_121, {"isEmpty", "hasOnlyAir", "method_18077"}, "()Z");
    }
    if (worldObj && !g_worldGetBottomY_121) {
        jclass wcls = env->GetObjectClass(worldObj);
        if (wcls) {
            lc::EnsureMethodID(env, wcls, &g_worldGetBottomY_121, {"getBottomY", "getMinY", "getMinBuildHeight", "method_31607"}, "()I");
            env->DeleteLocalRef(wcls);
        }
    }
}

// Resolve a block object to its normalized path token (cached by singleton identity).
static const std::string* BlockEspIdForBlock121(JNIEnv* env, jobject block) {
    for (auto& e : g_blockIdCache_121) {
        if (env->IsSameObject(e.block, block)) return &e.id;
    }
    std::string id;
    if (g_blockGetTranslationKey_121) {
        jstring jKey = (jstring)env->CallObjectMethod(block, g_blockGetTranslationKey_121);
        if (env->ExceptionCheck()) { env->ExceptionClear(); jKey = nullptr; }
        if (jKey) {
            const char* c = env->GetStringUTFChars(jKey, nullptr);
            std::string key = c ? c : "";
            if (c) env->ReleaseStringUTFChars(jKey, c);
            env->DeleteLocalRef(jKey);
            id = lc::BlockEspNormalizeId(key);
        }
    }
    jobject g = env->NewGlobalRef(block);
    g_blockIdCache_121.push_back({ g, id });
    return &g_blockIdCache_121.back().id;
}

static std::map<long long, lc::BedPlatesChunkCache> g_bedPlatesChunkCache;
static Mutex g_bedPlatesCacheMutex;

static jclass g_javaLangClass_121 = nullptr;
static jmethodID g_classGetName_121 = nullptr;

static bool IsBedBlock121(JNIEnv* env, jobject block, const std::string* id) {
    if (id && lc::IsBedBlockId(*id)) return true;
    if (!block) return false;
    jclass bcls = env->GetObjectClass(block);
    if (!bcls) return false;
    if (!g_javaLangClass_121) {
        jclass classCls = env->FindClass("java/lang/Class");
        if (env->ExceptionCheck()) { env->ExceptionClear(); classCls = nullptr; }
        if (classCls) {
            g_javaLangClass_121 = (jclass)env->NewGlobalRef(classCls);
            env->DeleteLocalRef(classCls);
        }
    }
    if (!g_classGetName_121 && g_javaLangClass_121) {
        g_classGetName_121 = env->GetMethodID(g_javaLangClass_121, "getName", "()Ljava/lang/String;");
        if (env->ExceptionCheck()) { env->ExceptionClear(); g_classGetName_121 = nullptr; }
    }
    bool isBed = false;
    if (g_classGetName_121) {
        jstring jn = (jstring)env->CallObjectMethod(bcls, g_classGetName_121);
        if (env->ExceptionCheck()) { env->ExceptionClear(); jn = nullptr; }
        if (jn) {
            const char* utf = env->GetStringUTFChars(jn, nullptr);
            std::string cn = utf ? utf : "";
            if (utf) env->ReleaseStringUTFChars(jn, utf);
            env->DeleteLocalRef(jn);
            isBed = lc::IsBedBlockClassName(cn);
        }
    }
    env->DeleteLocalRef(bcls);
    return isBed;
}

static void PublishBlockEspFromCache121(double sx, double sy, double sz, int maxCount) {
    std::vector<BlockEspData121> merged;
    for (auto& kv : g_blockEspChunkCache) {
        for (auto& h : kv.second.hits) {
            double ddx = h.x - sx, ddy = h.y - sy, ddz = h.z - sz;
            BlockEspData121 d = h;
            d.dist = std::sqrt(ddx * ddx + ddy * ddy + ddz * ddz);
            merged.push_back(d);
        }
    }
    std::sort(merged.begin(), merged.end(),
              [](const BlockEspData121& a, const BlockEspData121& b) { return a.dist < b.dist; });
    if ((int)merged.size() > maxCount) merged.resize(maxCount);
    { LockGuard lk(g_blockEspListMutex); g_blockEspList.swap(merged); }
}

static void PublishBedPlatesFromCache121(JNIEnv* env, double sx, double sy, double sz, DWORD now, int scanned) {
    const std::string diagSuffix =
        std::string(" translationKey=") + (g_blockGetTranslationKey_121 ? "1" : "0");
    lc::PublishBedPlatesFromCache<BedPlateRenderData>(
        g_bedPlatesChunkCache, sx, sy, sz, now, scanned, diagSuffix,
        [&](int x, int y, int z, std::string& outId) {
            std::string descId;
            if (!GetBlockAt121IsNonAir(env, x, y, z, nullptr, &descId)) return false;
            outId = lc::BlockEspNormalizeId(descId);
            return !outId.empty();
        },
        [](const std::string& msg) { Log(msg); },
        [](std::vector<BedPlateRenderData>& result) {
            { LockGuard lk(g_bedPlateListMutex); g_bedPlateList.swap(result); }
        });
}

// One section walk fills Block ESP and/or BedPlates for each visited chunk.
static void UpdateSectionChunkScans(JNIEnv* env) {
    Config cfg;
    { LockGuard lk(g_configMutex); cfg = g_config; }

    DWORD now = GetTickCount();
    if (IsWorldTransitionActive()) return;

    std::vector<lc::BlockEspTargetDef> targets;
    LONG version;
    { LockGuard tlk(g_blockEspTargetsMutex); targets = g_blockEspTargets; version = g_blockEspTargetsVersion; }
    int blockRange = lc::ClampChunkRange(cfg.blockEspRange);
    int bedRange = lc::ClampChunkRange(cfg.bedPlatesRange);
    int maxCount = cfg.blockEspMaxCount;
    if (maxCount < 1) maxCount = 1;
    if (maxCount > 512) maxCount = 512;

    const bool blockOn = cfg.blockEsp && !targets.empty();
    const bool bedsOn = cfg.bedPlates;

    if (!cfg.blockEsp || targets.empty()) {
        { LockGuard lk(g_blockEspListMutex); g_blockEspList.clear(); }
        { LockGuard lk(g_blockEspCacheMutex); g_blockEspChunkCache.clear(); }
    }
    if (!bedsOn) {
        { LockGuard lk(g_bedPlateListMutex); g_bedPlateList.clear(); }
        { LockGuard cacheLk(g_bedPlatesCacheMutex); g_bedPlatesChunkCache.clear(); }
    }
    if (!blockOn && !bedsOn) return;

    const bool blockDue = blockOn && (now - g_lastBlockEspScanMs >= 120);
    const bool bedsDue = bedsOn && (now - g_lastBedPlatesScanMs >= lc::kBedPlatesScanIntervalMs);
    if (!blockDue && !bedsDue) return;

    {
        std::string sn;
        { LockGuard lk(g_jniStateMtx); sn = g_jniScreenName; }
        if (sn.find("ContainerScreen") != std::string::npos ||
            sn.find("AbstractContainerScreen") != std::string::npos) return;
    }

    LockGuard blockCacheLock(g_blockEspCacheMutex);
    LockGuard bedCacheLock(g_bedPlatesCacheMutex);
    if (IsWorldTransitionActive()) return;

    if (blockOn && version != g_blockEspCacheVersion) {
        g_blockEspChunkCache.clear();
        g_blockEspCacheVersion = version;
    }

    if (!g_mcInstance || !g_worldField_121) return;
    jobject worldObj = env->GetObjectField(g_mcInstance, g_worldField_121);
    if (env->ExceptionCheck()) { env->ExceptionClear(); worldObj = nullptr; }
    if (!worldObj) return;

    double sx = 0, sy = 0, sz = 0;
    { LockGuard lk(g_bgCamMutex); sx = g_bgCamState.camX; sy = g_bgCamState.camY; sz = g_bgCamState.camZ; }

    if (!EnsureChunkAccess(env, worldObj)) { env->DeleteLocalRef(worldObj); return; }
    EnsureChestStateDetectionCaches(env, nullptr);
    EnsureBlockEspSectionMappings(env, nullptr, worldObj);

    int pcx = (int)std::floor(sx) >> 4;
    int pcz = (int)std::floor(sz) >> 4;

    int bottomY = -64;
    if (g_worldGetBottomY_121) {
        int b = env->CallIntMethod(worldObj, g_worldGetBottomY_121);
        if (env->ExceptionCheck()) env->ExceptionClear();
        else if (b > -512 && b < 512) bottomY = b;
    }

    if (blockOn) lc::EvictChunksOutsideRange(g_blockEspChunkCache, pcx, pcz, blockRange);
    if (bedsOn) lc::EvictChunksOutsideRange(g_bedPlatesChunkCache, pcx, pcz, bedRange);

    const int visitRange = lc::MaxEnabledChunkRange(blockOn, blockRange, bedsOn, bedRange);
    const int budget = lc::CombinedSectionChunkBudget(blockOn, bedsOn);
    std::vector<std::pair<int, int> > chunkOrder;
    lc::BuildNearToFarChunkOffsets(visitRange, chunkOrder);

    int scanned = 0;
    for (size_t ci = 0; ci < chunkOrder.size() && scanned < budget; ci++) {
        if (IsWorldTransitionActive()) break;
        int cx = pcx + chunkOrder[ci].first;
        int cz = pcz + chunkOrder[ci].second;
        long long key = lc::ChunkKey(cx, cz);
        const bool needBlock = blockOn && lc::ChunkInChebyshevRange(cx, cz, pcx, pcz, blockRange)
            && g_blockEspChunkCache.find(key) == g_blockEspChunkCache.end();
        const bool needBeds = bedsOn && lc::ChunkInChebyshevRange(cx, cz, pcx, pcz, bedRange)
            && g_bedPlatesChunkCache.find(key) == g_bedPlatesChunkCache.end();
        if (!needBlock && !needBeds) continue;

        BlockEspChunkCache121 blockCache;
        lc::BedPlatesChunkCache bedCache;
        jobject chunkObj = env->CallObjectMethod(worldObj, g_worldGetChunkMethod_121, cx, cz);
        if (env->ExceptionCheck()) { env->ExceptionClear(); chunkObj = nullptr; }
        if (!chunkObj) continue;
        if (!g_chunkGetSectionArray_121) EnsureBlockEspSectionMappings(env, chunkObj, worldObj);
        if (!g_chunkGetSectionArray_121 || !g_sectionGetBlockState_121 || !g_stateGetBlock_121) {
            env->DeleteLocalRef(chunkObj);
            break;
        }
        {
                jobjectArray sections = (jobjectArray)env->CallObjectMethod(chunkObj, g_chunkGetSectionArray_121);
                if (env->ExceptionCheck()) { env->ExceptionClear(); sections = nullptr; }
                if (sections) {
                    jsize nsec = env->GetArrayLength(sections);
                    for (jsize si = 0; si < nsec; si++) {
                        jobject sec = env->GetObjectArrayElement(sections, si);
                        if (env->ExceptionCheck()) { env->ExceptionClear(); sec = nullptr; }
                        if (!sec) continue;
                        bool empty = false;
                        if (g_sectionIsEmpty_121) {
                            empty = env->CallBooleanMethod(sec, g_sectionIsEmpty_121) == JNI_TRUE;
                            if (env->ExceptionCheck()) { env->ExceptionClear(); empty = false; }
                        }
                        if (!empty) {
                            int sectionMinY = bottomY + (int)si * 16;
                            for (int ly = 0; ly < 16; ly++) {
                                for (int lz = 0; lz < 16; lz++) {
                                    for (int lx = 0; lx < 16; lx++) {
                                        jobject state = env->CallObjectMethod(sec, g_sectionGetBlockState_121, lx, ly, lz);
                                        if (env->ExceptionCheck()) { env->ExceptionClear(); state = nullptr; }
                                        if (!state) continue;
                                        jobject block = env->CallObjectMethod(state, g_stateGetBlock_121);
                                        if (env->ExceptionCheck()) { env->ExceptionClear(); block = nullptr; }
                                        if (block) {
                                            const std::string* id = BlockEspIdForBlock121(env, block);
                                            if (needBlock && id && !id->empty()) {
                                                for (const auto& tg : targets) {
                                                    if (tg.id == *id) {
                                                        double wx = (double)cx * 16 + lx + 0.5;
                                                        double wy = (double)sectionMinY + ly + 0.5;
                                                        double wz = (double)cz * 16 + lz + 0.5;
                                                        blockCache.hits.push_back({ wx, wy, wz, tg.color, 0.0 });
                                                        break;
                                                    }
                                                }
                                            }
                                            if (needBeds && IsBedBlock121(env, block, id)) {
                                                lc::BedPlateCandidate c;
                                                c.x = (cx << 4) + lx;
                                                c.y = sectionMinY + ly;
                                                c.z = (cz << 4) + lz;
                                                bedCache.beds.push_back(c);
                                            }
                                            env->DeleteLocalRef(block);
                                        }
                                        env->DeleteLocalRef(state);
                                    }
                                }
                            }
                        }
                        env->DeleteLocalRef(sec);
                    }
                    env->DeleteLocalRef(sections);
                }
            env->DeleteLocalRef(chunkObj);
        }
        if (needBlock) g_blockEspChunkCache[key] = std::move(blockCache);
        if (needBeds) g_bedPlatesChunkCache[key] = std::move(bedCache);
        scanned++;
    }

    env->DeleteLocalRef(worldObj);
    if (blockDue) g_lastBlockEspScanMs = now;
    if (bedsDue) g_lastBedPlatesScanMs = now;
    if (blockOn) PublishBlockEspFromCache121(sx, sy, sz, maxCount);
    if (bedsDue) PublishBedPlatesFromCache121(env, sx, sy, sz, now, scanned);
}

// Require a few complete background polls after the world/player/camera state is
// valid. At the normal 50 ms scan cadence this is a short stability handshake,
// not a blind multi-second pause.
static const LONG kWorldTransitionStablePolls = 3;
// Blocks moved between consecutive scan polls that imply a teleport rather than
// normal movement. Sprint/elytra is well under ~2 blocks per 50ms poll, so 24 is safe.
static const double kTeleportJumpBlocks = 24.0;

bool IsWorldTransitionActive() {
    LockGuard lk(g_worldTransitionMutex);
    return g_worldTransitionActive;
}

static bool WorldTransitionRequiresWorld() {
    LockGuard lk(g_worldTransitionMutex);
    return g_worldTransitionRequiresWorld;
}

static bool ScheduleWorldTransition(JNIEnv* env, const char* reason) {
    lc::game::AutoMaceSuspendForWorldChange121();
    g_autoRodModule.cancelRequests();
    g_throwPotModule.cancel();

    DWORD now = GetTickCount();
    const bool requiresWorld = !(reason && std::strcmp(reason, "reload-mappings") == 0);
    {
        LockGuard lk(g_worldTransitionMutex);
        const bool wasActive = g_worldTransitionActive;
        g_worldTransitionActive = true;
        if (!wasActive) g_worldTransitionRequiresWorld = requiresWorld;
        else if (requiresWorld) g_worldTransitionRequiresWorld = true;
    }
    InterlockedExchange(&g_worldTransitionReadyPolls, 0);
    // The transition gate is already armed, so AutoTotem's transition cleanup
    // branch closes its owned inventory screen while the player/world are still
    // readable instead of the scan thread later dropping ownership under the
    // transition gate. Run under g_jniRemapMtx like the normal AutoTotem tick.
    if (env && lc::game::AutoTotemNeedsTick121()) {
        Config totemCfg;
        { LockGuard lk(g_configMutex); totemCfg = g_config; }
        LockGuard remapGuard(g_jniRemapMtx);
        lc::game::UpdateAutoTotem(env, totemCfg);
    }
    // Arm the transition gate before suspending: concurrent KillAura ticks
    // must not call EnsureKillAuraPremotion121/Resume while this drain runs.
    // Suspend Premotion BEFORE teardown: ServerReconfig/config-phase still
    // invokes NativePacketHook.onPacket while C03/player JNI may be deleted.
    // The drain is bounded; false means cleanup is deferred and premotion's
    // bridge-owned JNI globals must stay alive until a retry succeeds.
    const bool premotionClean = ka_premotion::SuspendForWorldChange(env);

    { g_playerSnapSlot121.reset(); LockGuard lk(g_playerListMutex); g_playerList.clear(); }
    ResetFightStatusState121();
    { LockGuard lk(g_chestListMutex); g_chestList.clear(); }
    g_chestStealerBlockProbeFound.store(false, std::memory_order_release);
    g_chestStealerBlockProbeAtMs.store(0, std::memory_order_release);
    ClearChestChunkCache121();
    { LockGuard lk(g_blockEspListMutex); g_blockEspList.clear(); }
    { LockGuard lk(g_blockEspCacheMutex); g_blockEspChunkCache.clear(); }
    { LockGuard lk(g_bedPlateListMutex); g_bedPlateList.clear(); }
    { LockGuard lk(g_bedPlatesCacheMutex); g_bedPlatesChunkCache.clear(); }
    { LockGuard lk(g_bgCamMutex); g_bgCamState = BgCamState(); }
    ResetDisplayHealthRuntimeState121();
    g_renderWorldEpoch121.fetch_add(1, std::memory_order_acq_rel);
    lc::render_frame::SetCaptureContext(0, false);
    InterlockedExchange(&g_nametagSuppressionWorldResetPending_121, 1);

    static DWORD s_lastLogMs = 0;
    if (reason && *reason && (now - s_lastLogMs >= 1000)) {
        s_lastLogMs = now;
        Log(std::string("World transition: invalidated overlay/scans (") + reason + ")");
    }
    return premotionClean;
}

static bool TryCompleteWorldTransition(JNIEnv* env, bool inWorldNow) {
    if (!env || !IsWorldTransitionActive()) return false;
    // Do not let modules resume/rebind while Premotion still has a deferred
    // suspend cleanup waiting for its in-flight callbacks to drain.
    if (ka_premotion::IsSuspendCleanupPending()) {
        InterlockedExchange(&g_worldTransitionReadyPolls, 0);
        return false;
    }
    // A deferred manual mapping reload keeps the gate closed until its reset
    // and discovery pass finish; otherwise modules could resume in between.
    if (InterlockedCompareExchange(&g_forceGlobalJniRemap_121, 0, 0) != 0) {
        InterlockedExchange(&g_worldTransitionReadyPolls, 0);
        return false;
    }

    const bool requiresWorld = WorldTransitionRequiresWorld();
    std::string screenName;
    { LockGuard lk(g_jniStateMtx); screenName = g_jniScreenName; }
    if (IsModernTransitionScreenName(screenName)) {
        InterlockedExchange(&g_worldTransitionReadyPolls, 0);
        return false;
    }

    if (!g_stateJniReady || (requiresWorld && !inWorldNow)) {
        InterlockedExchange(&g_worldTransitionReadyPolls, 0);
        return false;
    }

    if (requiresWorld) {
        if (!g_mcInstance || !g_worldField_121 || !g_playerField_121) {
            InterlockedExchange(&g_worldTransitionReadyPolls, 0);
            return false;
        }

        jobject worldObj = env->GetObjectField(g_mcInstance, g_worldField_121);
        if (env->ExceptionCheck()) { env->ExceptionClear(); worldObj = nullptr; }
        jobject playerObj = env->GetObjectField(g_mcInstance, g_playerField_121);
        if (env->ExceptionCheck()) { env->ExceptionClear(); playerObj = nullptr; }
        const bool objectsReady = worldObj && playerObj;
        if (worldObj) env->DeleteLocalRef(worldObj);
        if (playerObj) env->DeleteLocalRef(playerObj);
        if (!objectsReady) {
            InterlockedExchange(&g_worldTransitionReadyPolls, 0);
            return false;
        }

        BgCamState camera;
        { LockGuard lk(g_bgCamMutex); camera = g_bgCamState; }
        // Matrix availability is optional: the renderer has an angle-based
        // projection fallback. Camera position is the actual readiness signal
        // needed before world/chunk scans resume.
        if (!camera.camFound || !std::isfinite(camera.camX) ||
            !std::isfinite(camera.camY) || !std::isfinite(camera.camZ)) {
            InterlockedExchange(&g_worldTransitionReadyPolls, 0);
            return false;
        }
    }

    const LONG readyPolls = InterlockedIncrement(&g_worldTransitionReadyPolls);
    if (readyPolls < kWorldTransitionStablePolls) return false;

    bool completed = false;
    {
        LockGuard lk(g_worldTransitionMutex);
        if (g_worldTransitionActive) {
            g_worldTransitionActive = false;
            completed = true;
        }
    }
    if (completed) {
        // Retry modern mappings immediately after every completed transition,
        // including same-world player changes and teleports.
        lc::game::ResetAutoMaceModernCaches(env);
        g_silentAuraNextResolveMs_121 = 0;
        InterlockedExchange(&g_worldTransitionReadyPolls, 0);
        Log("World transition: world/player/camera state stable; resuming bridge modules.");
    }
    return completed;
}

static std::string CallTextToString(JNIEnv* env, jobject textObj) {
    if (!textObj) return "";

    jclass textCls = nullptr;
    const char* textClassNames[] = {
        "net.minecraft.network.chat.Component",
        "net.minecraft.text.Text",
        "net.minecraft.class_2561",
        nullptr
    };
    for (int i = 0; textClassNames[i] && !textCls; i++) {
        if (g_gameClassLoader) textCls = LoadClassWithLoader(env, g_gameClassLoader, textClassNames[i]);
        if (!textCls) {
            std::string alt = textClassNames[i]; std::replace(alt.begin(), alt.end(), '.', '/');
            textCls = env->FindClass(alt.c_str());
            if (env->ExceptionCheck()) { env->ExceptionClear(); textCls = nullptr; }
        }
    }
    // Fallback just in case
    if (!textCls) textCls = env->GetObjectClass(textObj);
    if (!textCls) return "";

    if (!g_textGetString_121) {
        lc::EnsureMethodID(env, textCls, &g_textGetString_121, {"getString", "method_10851", "f_130669_"}, "()Ljava/lang/String;");

        // Last resort: some clients rename this method differently.

        // Scan declared methods for any 0-arg method returning String and cache it.
        if (!g_textGetString_121) {
            jclass cClass = env->FindClass("java/lang/Class");
            jclass cMethod = env->FindClass("java/lang/reflect/Method");
            jclass cString = env->FindClass("java/lang/String");
            jmethodID mGetMethods = cClass ? env->GetMethodID(cClass, "getDeclaredMethods", "()[Ljava/lang/reflect/Method;") : nullptr;
            jmethodID mParams = cMethod ? env->GetMethodID(cMethod, "getParameterTypes", "()[Ljava/lang/Class;") : nullptr;
            jmethodID mRet    = cMethod ? env->GetMethodID(cMethod, "getReturnType", "()Ljava/lang/Class;") : nullptr;
            jmethodID mName   = cMethod ? env->GetMethodID(cMethod, "getName", "()Ljava/lang/String;") : nullptr;
            if (env->ExceptionCheck()) { env->ExceptionClear(); mGetMethods = nullptr; mParams = nullptr; mRet = nullptr; mName = nullptr; }

            if (cClass && cMethod && cString && mGetMethods && mParams && mRet && mName) {
                jobjectArray methods = (jobjectArray)env->CallObjectMethod(textCls, mGetMethods);
                if (env->ExceptionCheck()) { env->ExceptionClear(); methods = nullptr; }
                if (methods) {
                    jsize mc = env->GetArrayLength(methods);
                    if (mc > 128) mc = 128;
                    for (int i = 0; i < mc; i++) {
                        jobject m = env->GetObjectArrayElement(methods, i);
                        if (!m) continue;

                        jobjectArray params = (jobjectArray)env->CallObjectMethod(m, mParams);
                        if (env->ExceptionCheck()) { env->ExceptionClear(); params = nullptr; }
                        if (!params) { env->DeleteLocalRef(m); continue; }
                        bool zeroArgs = (env->GetArrayLength(params) == 0);
                        env->DeleteLocalRef(params);
                        if (!zeroArgs) { env->DeleteLocalRef(m); continue; }

                        jobject rt = env->CallObjectMethod(m, mRet);
                        if (env->ExceptionCheck()) { env->ExceptionClear(); rt = nullptr; }
                        bool isString = (rt && env->IsSameObject(rt, cString) == JNI_TRUE);
                        if (rt) env->DeleteLocalRef(rt);
                        if (!isString) { env->DeleteLocalRef(m); continue; }

                        jstring jmn = (jstring)env->CallObjectMethod(m, mName);
                        if (env->ExceptionCheck()) { env->ExceptionClear(); jmn = nullptr; }
                        if (!jmn) { env->DeleteLocalRef(m); continue; }
                        const char* cmn = env->GetStringUTFChars(jmn, nullptr);
                        std::string name = cmn ? cmn : "";
                        if (cmn) env->ReleaseStringUTFChars(jmn, cmn);
                        env->DeleteLocalRef(jmn);

                        jmethodID mid = env->GetMethodID(textCls, name.c_str(), "()Ljava/lang/String;");
                        if (env->ExceptionCheck()) { env->ExceptionClear(); mid = nullptr; }
                        env->DeleteLocalRef(m);
                        if (mid) { g_textGetString_121 = mid; break; }
                    }
                    env->DeleteLocalRef(methods);
                }
            } else {
                if (env->ExceptionCheck()) env->ExceptionClear();
            }

            if (cClass) env->DeleteLocalRef(cClass);
            if (cMethod) env->DeleteLocalRef(cMethod);
            if (cString) env->DeleteLocalRef(cString);
        }
    }
    std::string r;
    if (g_textGetString_121) {
        jstring js = (jstring)env->CallObjectMethod(textObj, g_textGetString_121);
        if (!env->ExceptionCheck() && js) {
            const char* cs = env->GetStringUTFChars(js, nullptr);
            if (cs) {
                r = cs;
                env->ReleaseStringUTFChars(js, cs);
            } else {
                r = "";
            }
            env->DeleteLocalRef(js);
        } else {
            env->ExceptionClear();
        }
    }
    env->DeleteLocalRef(textCls);
    return r;
}

static void EnsureClosestPlayerCaches(JNIEnv* env) {
    if (!g_mcInstance) return;

    if (!g_playerEntityClass_121) {
        // Mojmap: net.minecraft.world.entity.player.Player, Yarn: net.minecraft.class_1657
        const char* names[] = {
            "net.minecraft.world.entity.player.Player",
            "net.minecraft.entity.player.PlayerEntity",
            "net.minecraft.class_1657",
            "net.minecraft.client.network.AbstractClientPlayerEntity",
            "net.minecraft.class_742",
            nullptr
        };
        jclass c = nullptr;
        for (int i = 0; names[i] && !c; i++) {
            if (g_gameClassLoader) c = LoadClassWithLoader(env, g_gameClassLoader, names[i]);
            if (!c) {
                std::string alt = names[i]; std::replace(alt.begin(), alt.end(), '.', '/');
                c = env->FindClass(alt.c_str());
                if (env->ExceptionCheck()) { env->ExceptionClear(); c = nullptr; }
            }
        }
        if (c) { g_playerEntityClass_121 = (jclass)env->NewGlobalRef(c); env->DeleteLocalRef(c); }
    }

    jclass mcCls = env->GetObjectClass(g_mcInstance);
    if (!mcCls) return;

    if (!g_worldField_121) {
        lc::EnsureFieldIDAnySig(env, mcCls, &g_worldField_121,
            {"level", "world", "field_1687", "f_91073_"},
            {"Lnet/minecraft/class_638;", "Lnet/minecraft/client/multiplayer/ClientLevel;", "Lnet/minecraft/client/world/ClientWorld;", "Lnet/minecraft/world/level/Level;"});
    }
    if (!g_playerField_121) {
        lc::EnsureFieldIDAnySig(env, mcCls, &g_playerField_121,
            {"player", "localPlayer", "field_1724", "f_91074_"},
            {"Lnet/minecraft/class_746;", "Lnet/minecraft/client/player/LocalPlayer;", "Lnet/minecraft/world/entity/player/Player;"});
    }

    env->DeleteLocalRef(mcCls);
}


// Resolve only the vanilla interaction entry point needed by Silent Aura. This is
// deliberately separate from the AutoTotem resolver so enabling this module does not
// force unrelated inventory mappings or reflection work.
void EnsureSilentAuraJni(JNIEnv* env) {
    if (!env || !g_mcInstance || g_silentAuraRuntimeBlocked_121) return;
    // SilentAura only needs rotations; KillAura also needs attack. Keep retrying
    // attack after rotations resolve (e.g. first pass ran with null gameMode).
    const bool rotationReady = g_silentAuraMethodsResolved_121;
    const bool combatReady = g_silentAuraAttackMethod_121 != nullptr &&
        g_silentAuraSwing121.Ready() && CanSwingAttack121(g_silentAuraSwing121) &&
        g_silentAuraMainHand_121 != nullptr &&
        g_killAuraSyncHeldItemMethod_121 != nullptr && g_killAuraUseItemMethod_121 != nullptr &&
        g_killAuraReleaseItemMethod_121 != nullptr && g_killAuraIsUsingItemMethod_121 != nullptr;
    if (rotationReady && combatReady) return;
    DWORD now = GetTickCount();
    if (now < g_silentAuraNextResolveMs_121) return;
    g_silentAuraNextResolveMs_121 = now + 1000;

    jclass mcCls = env->GetObjectClass(g_mcInstance);
    if (env->ExceptionCheck() || !mcCls) {
        env->ExceptionClear();
        return;
    }

    if (!g_gameModeFieldCached_121) {
        lc::EnsureFieldIDAnySig(env, mcCls, &g_gameModeFieldCached_121,
            {"gameMode", "field_1761", "f_91078_"},
            {"Lnet/minecraft/client/multiplayer/MultiPlayerGameMode;", "Lnet/minecraft/class_636;"});
    }
    env->DeleteLocalRef(mcCls);

    if (!g_silentAuraAttackMethod_121 || !g_killAuraSyncHeldItemMethod_121 ||
        !g_killAuraUseItemMethod_121 || !g_killAuraReleaseItemMethod_121) {
        // Prefer class lookup so we can resolve before gameMode is non-null (menus/lobby).
        const char* modeClassNames[] = {
            "net.minecraft.client.multiplayer.MultiPlayerGameMode",
            "net.minecraft.class_636",
            "net.minecraft.client.network.ClientPlayerInteractionManager",
            nullptr
        };
        jclass modeCls = nullptr;
        for (int i = 0; modeClassNames[i] && !modeCls; i++) {
            modeCls = LoadClassWithLoader(env, g_gameClassLoader, modeClassNames[i]);
            if (env->ExceptionCheck()) { env->ExceptionClear(); modeCls = nullptr; }
        }
        if (!modeCls && g_gameModeFieldCached_121) {
            jobject gameModeObj = env->GetObjectField(g_mcInstance, g_gameModeFieldCached_121);
            if (env->ExceptionCheck() || !gameModeObj) {
                env->ExceptionClear();
                gameModeObj = nullptr;
            }
            if (gameModeObj) {
                modeCls = env->GetObjectClass(gameModeObj);
                if (env->ExceptionCheck() || !modeCls) {
                    env->ExceptionClear();
                    modeCls = nullptr;
                }
                env->DeleteLocalRef(gameModeObj);
            }
        }
        if (modeCls) {
            lc::EnsureMethodIDAnySig(env, modeCls, &g_silentAuraAttackMethod_121,
                {"attack", "attackEntity", "method_2918"}, {"(Lnet/minecraft/world/entity/player/Player;Lnet/minecraft/world/entity/Entity;)V", "(Lnet/minecraft/class_1657;Lnet/minecraft/class_1297;)V", "(Lnet/minecraft/entity/player/PlayerEntity;Lnet/minecraft/entity/Entity;)V"});
            lc::EnsureMethodID(env, modeCls, &g_killAuraSyncHeldItemMethod_121,
                {"ensureHasSentCarriedItem", "syncSelectedSlot", "method_2911"}, "()V");
            lc::EnsureMethodIDAnySig(env, modeCls, &g_killAuraUseItemMethod_121,
                {"useItem", "interactItem", "method_2919"}, {"(Lnet/minecraft/world/entity/player/Player;Lnet/minecraft/world/InteractionHand;)Lnet/minecraft/world/InteractionResult;", "(Lnet/minecraft/class_1657;Lnet/minecraft/class_1268;)Lnet/minecraft/class_1269;", "(Lnet/minecraft/entity/player/PlayerEntity;Lnet/minecraft/util/Hand;)Lnet/minecraft/util/ActionResult;"});
            lc::EnsureMethodIDAnySig(env, modeCls, &g_killAuraReleaseItemMethod_121,
                {"method_2897", "stopUsingItem", "releaseUsingItem"}, {"(Lnet/minecraft/world/entity/player/Player;)V", "(Lnet/minecraft/class_1657;)V", "(Lnet/minecraft/entity/player/PlayerEntity;)V"});
            env->DeleteLocalRef(modeCls);
        }
    }

    if (!g_silentAuraSwing121.Ready() || !CanSwingAttack121(g_silentAuraSwing121) ||
        !g_killAuraIsUsingItemMethod_121 || !g_silentAuraSetYawMethod_121 || !g_silentAuraSetPitchMethod_121) {
        const char* livingNames[] = {
            "net.minecraft.world.entity.LivingEntity",
            "net.minecraft.class_1309",
            "net.minecraft.entity.LivingEntity",
            nullptr
        };
        jclass livingCls = nullptr;
        for (int i = 0; livingNames[i] && !livingCls; i++) {
            livingCls = LoadClassWithLoader(env, g_gameClassLoader, livingNames[i]);
            if (env->ExceptionCheck()) { env->ExceptionClear(); livingCls = nullptr; }
        }
        if (livingCls) {
            ResolveMainHandSwing121(env, livingCls, g_silentAuraSwing121);
            lc::EnsureMethodID(env, livingCls, &g_killAuraIsUsingItemMethod_121, {"method_6115", "isUsingItem"}, "()Z");
            lc::EnsureMethodID(env, livingCls, &g_silentAuraSetBodyYawMethod_121, {"method_5636", "setBodyYaw", "setYBodyRot"}, "(F)V");
            env->DeleteLocalRef(livingCls);
        }

        const char* entityNames[] = {
            "net.minecraft.world.entity.Entity",
            "net.minecraft.class_1297",
            "net.minecraft.entity.Entity",
            nullptr
        };
        jclass entityCls = nullptr;
        for (int i = 0; entityNames[i] && !entityCls; i++) {
            entityCls = LoadClassWithLoader(env, g_gameClassLoader, entityNames[i]);
            if (env->ExceptionCheck()) { env->ExceptionClear(); entityCls = nullptr; }
        }
        if (entityCls) {
            lc::EnsureMethodID(env, entityCls, &g_silentAuraSetYawMethod_121, {"setYRot", "method_36456", "setYaw"}, "(F)V");
            lc::EnsureMethodID(env, entityCls, &g_silentAuraSetPitchMethod_121, {"setXRot", "method_36457", "setPitch"}, "(F)V");
            env->DeleteLocalRef(entityCls);
        }
    }

    if (!g_silentAuraMainHand_121) {
        const char* handClassNames[] = {
            "net.minecraft.class_1268",
            "net.minecraft.world.InteractionHand",
            "net.minecraft.util.Hand",
            nullptr
        };
        const char* mainHandSigs[] = {
            "Lnet/minecraft/class_1268;",
            "Lnet/minecraft/world/InteractionHand;",
            "Lnet/minecraft/util/Hand;",
            nullptr
        };
        jclass handCls = nullptr;
        for (int i = 0; handClassNames[i] && !handCls; i++) {
            handCls = LoadClassWithLoader(env, g_gameClassLoader, handClassNames[i]);
            if (env->ExceptionCheck()) { env->ExceptionClear(); handCls = nullptr; }
        }
        if (handCls) {
            jfieldID mainField = nullptr;
            const char* mainHandNames[] = {"field_5808", "MAIN_HAND", nullptr};
            for (int ni = 0; mainHandNames[ni] && !mainField; ++ni) {
                for (int si = 0; mainHandSigs[si] && !mainField; ++si) {
                    mainField = env->GetStaticFieldID(handCls, mainHandNames[ni], mainHandSigs[si]);
                    if (env->ExceptionCheck()) {
                        env->ExceptionClear();
                        mainField = nullptr;
                    }
                }
            }
            if (mainField) {
                jobject mainHand = env->GetStaticObjectField(handCls, mainField);
                if (env->ExceptionCheck()) {
                    env->ExceptionClear();
                    mainHand = nullptr;
                }
                if (mainHand) {
                    g_silentAuraMainHand_121 = env->NewGlobalRef(mainHand);
                    env->DeleteLocalRef(mainHand);
                }
            }
            env->DeleteLocalRef(handCls);
        }
    }

    // Click-based aura only needs the rotation setters; attacks go through Win32
    // clicks (the game does the combat), so the vanilla attack/swing methods are
    // no longer required to consider the module resolved.
    g_silentAuraMethodsResolved_121 =
        g_silentAuraSetYawMethod_121 != nullptr &&
        g_silentAuraSetPitchMethod_121 != nullptr;
    if (!g_silentAuraMethodsResolved_121 && !g_loggedSilentAuraResolveFail_121) {
        g_loggedSilentAuraResolveFail_121 = true;
        Log(std::string("SilentAura JNI unresolved: setYaw=")
            + (g_silentAuraSetYawMethod_121 ? "1" : "0")
            + " setPitch=" + (g_silentAuraSetPitchMethod_121 ? "1" : "0"));
    }
}

static void RefreshSilentAuraMouseSensitivity(JNIEnv* env) {
    if (!env || !g_mcInstance || !g_optionsField_121) return;

    if (g_silentAuraSensResolved_121 && !g_silentAuraSensField_121) return;
    jobject opts = env->GetObjectField(g_mcInstance, g_optionsField_121);
    if (env->ExceptionCheck() || !opts) {
        env->ExceptionClear();
        return;
    }
    if (!g_silentAuraSensResolved_121) {
        jclass cls = env->GetObjectClass(opts);
        if (!cls) {
            env->ExceptionClear();
            env->DeleteLocalRef(opts);
            return;
        }
        // A JNI field ID must only be read with its resolved type. Reading
        // an option reference as a double can look like zero sensitivity.
        const std::initializer_list<const char*> names = {
            "mouseSensitivity", "sensitivity", "field_1825", "f_92075_"};
        g_sensitivityType_121 = 'L';
        if (!lc::EnsureFieldIDAnySig(env, cls, &g_silentAuraSensField_121, names,
                {"Lnet/minecraft/client/option/SimpleOption;", "Lnet/minecraft/class_7172;",
                 "Lnet/minecraft/client/OptionInstance;"})) {
            if (lc::EnsureFieldID(env, cls, &g_silentAuraSensField_121, names, "D"))
                g_sensitivityType_121 = 'D';
            else if (lc::EnsureFieldID(env, cls, &g_silentAuraSensField_121, names, "F"))
                g_sensitivityType_121 = 'F';
        }
        g_silentAuraSensResolved_121 = true;
        env->DeleteLocalRef(cls);
    }
    if (!g_silentAuraSensField_121) {
        env->DeleteLocalRef(opts);
        return;
    }
    if (g_sensitivityType_121 != 'L') {
        const double value = g_sensitivityType_121 == 'D'
            ? env->GetDoubleField(opts, g_silentAuraSensField_121)
            : env->GetFloatField(opts, g_silentAuraSensField_121);
        if (env->ExceptionCheck()) env->ExceptionClear();
        else if (value >= 0.0 && value <= 1.0) g_silentAuraMouseSens_121 = (float)value;
        env->DeleteLocalRef(opts);
        return;
    }

    jobject sensOpt = env->GetObjectField(opts, g_silentAuraSensField_121);
    if (env->ExceptionCheck() || !sensOpt) {
        env->ExceptionClear();
        env->DeleteLocalRef(opts);
        return;
    }
    if (!g_sensitivityGet_121) {
        jclass cls = env->GetObjectClass(sensOpt);
        if (cls) {
            lc::EnsureMethodID(env, cls, &g_sensitivityGet_121,
                {"getValue", "method_41753", "get"}, "()Ljava/lang/Object;");
            env->DeleteLocalRef(cls);
        } else env->ExceptionClear();
    }
    if (g_sensitivityGet_121) {
        jobject value = env->CallObjectMethod(sensOpt, g_sensitivityGet_121);
        if (env->ExceptionCheck()) env->ExceptionClear();
        else if (value) {
            jclass number = env->FindClass("java/lang/Number");
            if (number && env->IsInstanceOf(value, number)) {
                jmethodID get = env->GetMethodID(number, "doubleValue", "()D");
                if (get) {
                    const double d = env->CallDoubleMethod(value, get);
                    if (!env->ExceptionCheck() && d >= 0.0 && d <= 1.0)
                        g_silentAuraMouseSens_121 = (float)d;
                }
            }
            if (env->ExceptionCheck()) env->ExceptionClear();
            if (number) env->DeleteLocalRef(number);
            env->DeleteLocalRef(value);
        }
    }
    env->DeleteLocalRef(sensOpt);
    env->DeleteLocalRef(opts);
}

// ---- KillAura (OpenMyau-Plus silent Premotion; Legit / Lock visible aim) ----
// Credit: https://github.com/IamNespola/OpenMyau-Plus — Silent stamps look only
// while motion packets are built, then restores the client camera.
static lc::game::KillAuraRuntime g_killAuraRuntime;
static lc::game::KillAuraGate g_killAuraGate;
static bool      g_loggedKillAuraAttackFail_121 = false;
static bool      g_loggedKillAuraSilentNoPremotion = false;
static bool      g_killAuraSendQueueArmed_121 = false;
static jclass    g_killAuraMovePacketClass_121 = nullptr; // global PlayerMoveC2S
static jfieldID  g_killAuraMoveYaw_121 = nullptr;
static jfieldID  g_killAuraMovePitch_121 = nullptr;
static jfieldID  g_killAuraMoveChangeLook_121 = nullptr;
static jfieldID  g_killAuraAttackKeyField_121 = nullptr;
static jfieldID  g_killAuraUseKeyField_121 = nullptr;
static jmethodID g_killAuraKeyIsDown_121 = nullptr;
static jmethodID g_killAuraCanSeeEntity_121 = nullptr;
static jmethodID g_killAuraIsSameTeam_121 = nullptr;

static jclass LoadModernClassGlobal(JNIEnv* env, const char* const* names) {
    if (!env || !g_gameClassLoader) return nullptr;
    for (int i = 0; names[i]; ++i) {
        jclass c = LoadClassWithLoader(env, g_gameClassLoader, names[i]);
        if (env->ExceptionCheck()) { env->ExceptionClear(); c = nullptr; }
        if (c) {
            jclass g = (jclass)env->NewGlobalRef(c);
            env->DeleteLocalRef(c);
            return g;
        }
    }
    return nullptr;
}

static jmethodID FindMethod121(JNIEnv* env, jclass cls, const char* const* names, const char* const* sigs) {
    if (!env || !cls) return nullptr;
    for (int ni = 0; names[ni]; ++ni) {
        for (int si = 0; sigs[si]; ++si) {
            jmethodID m = env->GetMethodID(cls, names[ni], sigs[si]);
            if (env->ExceptionCheck()) { env->ExceptionClear(); m = nullptr; }
            if (m) return m;
        }
    }
    return nullptr;
}

static jfieldID FindField121(JNIEnv* env, jclass cls, const char* const* names, const char* const* sigs) {
    if (!env || !cls) return nullptr;
    for (int ni = 0; names[ni]; ++ni) {
        for (int si = 0; sigs[si]; ++si) {
            jfieldID f = env->GetFieldID(cls, names[ni], sigs[si]);
            if (env->ExceptionCheck()) { env->ExceptionClear(); f = nullptr; }
            if (f) return f;
        }
    }
    return nullptr;
}

static const char* const kKeyMappingSigs121[] = {
    "Lnet/minecraft/client/KeyMapping;",
    "Lnet/minecraft/client/option/KeyBinding;",
    "Lnet/minecraft/class_304;",
    nullptr
};

// Target category classes for KillAura (players, bosses, hostile mobs,
// animals, golems, silverfish). Classes are resolved across Yarn/Mojmap names.
static jclass g_kaLivingClass_121 = nullptr;
static jclass g_kaBossClasses_121[4] = {};
static jclass g_kaMobClasses_121[3] = {};
static jclass g_kaAnimalClasses_121[2] = {};
static jclass g_kaGolemClasses_121[2] = {};
static jclass g_kaSilverfishClasses_121[1] = {};
static jmethodID g_kaGetEntityId_121 = nullptr;
static jmethodID g_kaWorldEntities_121 = nullptr;
static jmethodID g_kaIterHasNext_121 = nullptr;
static jmethodID g_kaIterNext_121 = nullptr;
static bool g_kaTargetClassesTried_121 = false;

static void ResetKillAuraTargetCaches121(JNIEnv* env) {
    if (env) {
        if (g_kaLivingClass_121) env->DeleteGlobalRef(g_kaLivingClass_121);
        for (int i = 0; i < 4; ++i)
            if (g_kaBossClasses_121[i]) env->DeleteGlobalRef(g_kaBossClasses_121[i]);
        for (int i = 0; i < 3; ++i)
            if (g_kaMobClasses_121[i]) env->DeleteGlobalRef(g_kaMobClasses_121[i]);
        for (int i = 0; i < 2; ++i)
            if (g_kaAnimalClasses_121[i]) env->DeleteGlobalRef(g_kaAnimalClasses_121[i]);
        for (int i = 0; i < 2; ++i)
            if (g_kaGolemClasses_121[i]) env->DeleteGlobalRef(g_kaGolemClasses_121[i]);
        if (g_kaSilverfishClasses_121[0]) env->DeleteGlobalRef(g_kaSilverfishClasses_121[0]);
    }
    g_kaLivingClass_121 = nullptr;
    for (int i = 0; i < 4; ++i) g_kaBossClasses_121[i] = nullptr;
    for (int i = 0; i < 3; ++i) g_kaMobClasses_121[i] = nullptr;
    for (int i = 0; i < 2; ++i) { g_kaAnimalClasses_121[i] = nullptr; g_kaGolemClasses_121[i] = nullptr; }
    g_kaSilverfishClasses_121[0] = nullptr;
    g_kaGetEntityId_121 = nullptr;
    g_kaWorldEntities_121 = nullptr;
    g_kaIterHasNext_121 = nullptr;
    g_kaIterNext_121 = nullptr;
    g_kaTargetClassesTried_121 = false;
}

static jclass LoadKillAuraClassGroup121(JNIEnv* env, const char* const* names) {
    if (!env || !names || !names[0] || !g_gameClassLoader) return nullptr;
    for (int i = 0; names[i]; ++i) {
        for (int pass = 0; pass < 2; ++pass) {
            jclass local = nullptr;
            if (pass == 0) {
                local = LoadClassWithLoader(env, g_gameClassLoader, names[i]);
            } else {
                std::string path(names[i]);
                std::replace(path.begin(), path.end(), '.', '/');
                local = env->FindClass(path.c_str());
            }
            if (env->ExceptionCheck()) { env->ExceptionClear(); local = nullptr; }
            if (local) {
                jclass global = (jclass)env->NewGlobalRef(local);
                env->DeleteLocalRef(local);
                return global;
            }
        }
    }
    return nullptr;
}

static void EnsureKillAuraTargetClasses121(JNIEnv* env) {
    if (g_kaTargetClassesTried_121 || !env || !g_gameClassLoader) return;
    g_kaTargetClassesTried_121 = true;
    static const char* living[] = {
        "net.minecraft.world.entity.LivingEntity", "net.minecraft.entity.LivingEntity",
        "net.minecraft.class_1309", nullptr
    };
    g_kaLivingClass_121 = LoadKillAuraClassGroup121(env, living);
    static const char* bossDragon[] = {
        "net.minecraft.world.entity.boss.enderdragon.EnderDragon",
        "net.minecraft.entity.boss.dragon.EnderDragonEntity",
        "net.minecraft.entity.boss.EntityDragon", "net.minecraft.class_1510", nullptr
    };
    static const char* bossWither[] = {
        "net.minecraft.world.entity.boss.wither.WitherBoss",
        "net.minecraft.entity.boss.WitherEntity", "net.minecraft.entity.boss.EntityWither",
        "net.minecraft.class_1528", nullptr
    };
    static const char* bossWarden[] = {
        "net.minecraft.world.entity.monster.warden.Warden",
        "net.minecraft.entity.mob.WardenEntity", "net.minecraft.class_7260", nullptr
    };
    static const char* bossGuardian[] = {
        "net.minecraft.world.entity.monster.ElderGuardian",
        "net.minecraft.entity.mob.ElderGuardianEntity", "net.minecraft.class_1550", nullptr
    };
    g_kaBossClasses_121[0] = LoadKillAuraClassGroup121(env, bossDragon);
    g_kaBossClasses_121[1] = LoadKillAuraClassGroup121(env, bossWither);
    g_kaBossClasses_121[2] = LoadKillAuraClassGroup121(env, bossWarden);
    g_kaBossClasses_121[3] = LoadKillAuraClassGroup121(env, bossGuardian);
    static const char* mobEnemy[] = {
        "net.minecraft.world.entity.monster.Enemy", "net.minecraft.entity.mob.HostileEntity",
        "net.minecraft.class_1588", nullptr
    };
    static const char* mobMonster[] = {
        "net.minecraft.world.entity.monster.Monster", "net.minecraft.entity.mob.Monster",
        "net.minecraft.class_1569", nullptr
    };
    static const char* mobLegacy[] = {
        "net.minecraft.entity.mob.HostileEntity", "net.minecraft.entity.mob.EntityMob", nullptr
    };
    g_kaMobClasses_121[0] = LoadKillAuraClassGroup121(env, mobEnemy);
    g_kaMobClasses_121[1] = LoadKillAuraClassGroup121(env, mobMonster);
    g_kaMobClasses_121[2] = LoadKillAuraClassGroup121(env, mobLegacy);
    static const char* animal[] = {
        "net.minecraft.world.entity.animal.Animal",
        "net.minecraft.entity.passive.AnimalEntity",
        "net.minecraft.entity.passive.EntityAnimal", "net.minecraft.class_1429", nullptr
    };
    static const char* tameable[] = {
        "net.minecraft.world.entity.animal.TamableAnimal",
        "net.minecraft.entity.passive.TameableEntity",
        "net.minecraft.entity.passive.EntityTameable", "net.minecraft.class_1321", nullptr
    };
    g_kaAnimalClasses_121[0] = LoadKillAuraClassGroup121(env, animal);
    g_kaAnimalClasses_121[1] = LoadKillAuraClassGroup121(env, tameable);
    static const char* golem[] = {
        "net.minecraft.world.entity.animal.golem.AbstractGolem",
        "net.minecraft.entity.passive.GolemEntity", "net.minecraft.entity.mob.AbstractGolem",
        "net.minecraft.entity.mob.EntityGolem", "net.minecraft.entity.monster.EntityGolem",
        "net.minecraft.class_1427", nullptr
    };
    static const char* golemIron[] = {
        "net.minecraft.world.entity.animal.golem.IronGolem",
        "net.minecraft.entity.passive.IronGolemEntity", "net.minecraft.entity.mob.IronGolemEntity",
        "net.minecraft.entity.monster.EntityIronGolem", "net.minecraft.class_1439", nullptr
    };
    g_kaGolemClasses_121[0] = LoadKillAuraClassGroup121(env, golem);
    g_kaGolemClasses_121[1] = LoadKillAuraClassGroup121(env, golemIron);
    static const char* silverfish[] = {
        "net.minecraft.world.entity.monster.Silverfish",
        "net.minecraft.entity.mob.SilverfishEntity",
        "net.minecraft.entity.monster.EntitySilverfish", "net.minecraft.class_1614", nullptr
    };
    g_kaSilverfishClasses_121[0] = LoadKillAuraClassGroup121(env, silverfish);
}

static bool AnyKillAuraClass121(const jclass* classes, int count) {
    for (int i = 0; i < count; ++i) if (classes[i]) return true;
    return false;
}

static bool KillAuraInstanceOfAny121(JNIEnv* env, jobject obj, jclass* classes, int count) {
    for (int i = 0; i < count; ++i) {
        if (classes[i] && env->IsInstanceOf(obj, classes[i]) == JNI_TRUE) return true;
    }
    return false;
}

static int KillAuraCategory121(JNIEnv* env, jobject candidate, bool isPlayer) {
    if (isPlayer) return lc::target::CATEGORY_PLAYER;
    EnsureKillAuraTargetClasses121(env);
    if (g_kaLivingClass_121 && env->IsInstanceOf(candidate, g_kaLivingClass_121) != JNI_TRUE)
        return lc::target::CATEGORY_OTHER;
    if (KillAuraInstanceOfAny121(env, candidate, g_kaBossClasses_121, 4)) return lc::target::CATEGORY_BOSS;
    if (KillAuraInstanceOfAny121(env, candidate, g_kaSilverfishClasses_121, 1)) return lc::target::CATEGORY_SILVERFISH;
    if (KillAuraInstanceOfAny121(env, candidate, g_kaGolemClasses_121, 2)) return lc::target::CATEGORY_GOLEM;
    if (KillAuraInstanceOfAny121(env, candidate, g_kaAnimalClasses_121, 2)) return lc::target::CATEGORY_ANIMAL;
    if (KillAuraInstanceOfAny121(env, candidate, g_kaMobClasses_121, 3)) return lc::target::CATEGORY_MOB;
    return lc::target::CATEGORY_OTHER;
}

static int KillAuraEntityId121(JNIEnv* env, jobject entity) {
    if (!env || !entity) return -1;
    if (!g_kaGetEntityId_121) {
        jclass cls = env->GetObjectClass(entity);
        if (cls) {
            lc::EnsureMethodIDAnySig(env, cls, &g_kaGetEntityId_121,
                {"getId", "getEntityId", "method_5628", "func_145782_y"}, {"()I"});
            env->DeleteLocalRef(cls);
        }
    }
    if (!g_kaGetEntityId_121) return -1;
    const jint id = env->CallIntMethod(entity, g_kaGetEntityId_121);
    if (env->ExceptionCheck()) { env->ExceptionClear(); return -1; }
    return static_cast<int>(id);
}

static std::string KillAuraTargetKey121(JNIEnv* env, jobject entity, bool isPlayer) {
    if (isPlayer) return GetStablePlayerName(env, entity);
    // Non-players are keyed by entity id only: GetStablePlayerName may fall back
    // to GameProfile accessors that exist on Player but not on arbitrary mobs.
    const int id = KillAuraEntityId121(env, entity);
    if (id >= 0) return std::string("entity#") + std::to_string(id);
    return std::string("entity");
}

// Shared-check facts for a modern candidate (KillAura, Murder Mystery).
static lc::target::Facts BuildTargetFacts121(JNIEnv* env, jobject self, jobject candidate,
                                             bool queryTeam, bool queryBot) {
    lc::target::Facts f;
    f.isSelf = self && env->IsSameObject(candidate, self) == JNI_TRUE;
    if (f.isSelf) return f;
    if (g_playerEntityClass_121)
        f.isPlayer = env->IsInstanceOf(candidate, g_playerEntityClass_121) == JNI_TRUE;
    f.category = KillAuraCategory121(env, candidate, f.isPlayer);
    if (queryTeam && f.isPlayer && g_killAuraIsSameTeam_121 && self) {
        jboolean teammate = env->CallBooleanMethod(self, g_killAuraIsSameTeam_121, candidate);
        if (env->ExceptionCheck()) { env->ExceptionClear(); teammate = JNI_FALSE; }
        f.teammate = teammate == JNI_TRUE;
    }
    if (f.isPlayer || f.category != lc::target::CATEGORY_OTHER) {
        if (g_getHealth_121) {
            f.health = env->CallFloatMethod(candidate, g_getHealth_121);
            if (env->ExceptionCheck()) { env->ExceptionClear(); f.health = 0.0f; }
        } else {
            f.healthKnown = false;
        }
    } else {
        f.healthKnown = false;
    }
    f.stableName = KillAuraTargetKey121(env, candidate, f.isPlayer);
    f.botLike = queryBot && f.isPlayer && !f.stableName.empty() &&
        LooksLikeFakePlayerLine(f.stableName);
    return f;
}

// ===================== HIT SELECT (1.21 / 26.x) =====================
static jmethodID g_entityHitResultGetEntity_121 = nullptr;
static jclass g_livingEntityClass_121 = nullptr;
static bool g_hitSelectResolved_121 = false;
static int g_jniLookingAtEntityHurtTime = 0;

static int ReadCrosshairEntityHurtTime121(JNIEnv* env, jobject hitObj) {
    if (!env || !hitObj || !g_hurtTimeField_121) return 0;
    if (!g_hitSelectResolved_121) {
        g_hitSelectResolved_121 = true;
        EnsureHitResultCaches(env);
        static const char* const names[] = { "getEntity", "method_17782", nullptr };
        static const char* const sigs[] = {
            "()Lnet/minecraft/world/entity/Entity;",
            "()Lnet/minecraft/class_1297;",
            "()Lnet/minecraft/entity/Entity;",
            nullptr
        };
        g_entityHitResultGetEntity_121 = FindMethod121(env, g_entityHitResultClass_121, names, sigs);
        static const char* const living[] = {
            "net.minecraft.class_1309",
            "net.minecraft.world.entity.LivingEntity",
            "net.minecraft.entity.LivingEntity",
            nullptr
        };
        g_livingEntityClass_121 = LoadModernClassGlobal(env, living);
    }
    if (!g_entityHitResultGetEntity_121 || !g_livingEntityClass_121) return 0;
    if (!g_entityHitResultClass_121 || env->IsInstanceOf(hitObj, g_entityHitResultClass_121) != JNI_TRUE) return 0;
    jobject ent = env->CallObjectMethod(hitObj, g_entityHitResultGetEntity_121);
    if (env->ExceptionCheck()) { env->ExceptionClear(); return 0; }
    if (!ent) return 0;
    int hurt = 0;
    if (env->IsInstanceOf(ent, g_livingEntityClass_121) == JNI_TRUE) {
        hurt = env->GetIntField(ent, g_hurtTimeField_121);
        if (env->ExceptionCheck()) { env->ExceptionClear(); hurt = 0; }
    }
    env->DeleteLocalRef(ent);
    return hurt;
}

static DWORD     g_killAuraNextPremotionRefreshMs_121 = 0;
static void SetKillAuraUnavailableReason(const std::string& reason);
KillAuraRenderSnapshot121 g_killAuraRenderSnapshot_121;
Mutex g_killAuraRenderMutex_121;
static jmethodID g_killAuraGetEyeY_121 = nullptr;
static jmethodID g_killAuraIsSneaking_121 = nullptr;
static jfieldID g_killAuraLastYawClient_121 = nullptr;
static jfieldID g_killAuraLastPitchClient_121 = nullptr;
static std::string g_killAuraLiveTargetKey_121;
static int       g_killAuraLiveTargetId_121 = -1;
static float     g_killAuraAttackRange_121 = 3.0f;
static volatile LONG g_lastKillAuraRejectLogMs_121 = 0;
static volatile LONG g_loggedKillAuraAttackOrder_121 = 0;

static void KillAuraClearLook121() {
    ka_premotion::SetSilentCombatAngles(false, 0.0f, 0.0f, 0.0f, false);
    ka_premotion::SetVisibleCombatAngles(false, 0.0f, 0.0f, 0.0f, false);
}

static void KillAuraLogReject121(const std::string& reason) {
    const LONG now = (LONG)GetTickCount();
    const LONG last = InterlockedCompareExchange(&g_lastKillAuraRejectLogMs_121, 0, 0);
    if (last != 0 && now - last < 1000) return;
    if (InterlockedCompareExchange(&g_lastKillAuraRejectLogMs_121, now, last) != last)
        return;
    Log("KillAura: attack rejected (" + reason + ")");
}

static void KillAuraLogAttackOrder121(const char* order) {
    if (InterlockedCompareExchange(&g_loggedKillAuraAttackOrder_121, 1, 0) != 0)
        return;
    Log(std::string("KillAura: attack order ") + order);
}

static void KillAuraSetLiveTarget121(const std::string& key, int id) {
    LockGuard lk(g_killAuraRenderMutex_121);
    g_killAuraLiveTargetKey_121 = key;
    g_killAuraLiveTargetId_121 = id;
}

static void KillAuraReadLiveTarget121(std::string* key, int* id) {
    LockGuard lk(g_killAuraRenderMutex_121);
    if (key) *key = g_killAuraLiveTargetKey_121;
    if (id) *id = g_killAuraLiveTargetId_121;
}

static void EnsureKillAuraPlayerMappings121(JNIEnv* env, jobject selfObj) {
    if (!env || !selfObj) return;
    if (g_killAuraGetEyeY_121 && g_killAuraIsSneaking_121) return;
    jclass cls = env->GetObjectClass(selfObj);
    if (!cls) {
        if (env->ExceptionCheck()) env->ExceptionClear();
        return;
    }
    lc::EnsureMethodID(env, cls, &g_killAuraGetEyeY_121,
        {"getEyeY", "method_23320", "m_23320_"}, "()D");
    lc::EnsureMethodID(env, cls, &g_killAuraIsSneaking_121,
        {"isShiftKeyDown", "isSneaking", "isCrouching", "method_5715", "method_18276",
         "m_6144_"}, "()Z");
    env->DeleteLocalRef(cls);
}

static float KillAuraPlayerEyeHeight121(JNIEnv* env, jobject player) {
    if (!env || !player) return 1.62f;
    if (g_killAuraGetEyeY_121 && g_getY_121) {
        const jdouble eyeY = env->CallDoubleMethod(player, g_killAuraGetEyeY_121);
        if (env->ExceptionCheck()) {
            env->ExceptionClear();
        } else {
            const jdouble feetY = env->CallDoubleMethod(player, g_getY_121);
            if (env->ExceptionCheck()) {
                env->ExceptionClear();
            } else if (std::isfinite((double)eyeY) && std::isfinite((double)feetY)) {
                const double height = (double)eyeY - (double)feetY;
                if (std::isfinite(height) && height > 0.1 && height < 3.0)
                    return (float)height;
            }
        }
    }
    if (g_killAuraIsSneaking_121) {
        const jboolean sneaking = env->CallBooleanMethod(player, g_killAuraIsSneaking_121);
        if (env->ExceptionCheck()) env->ExceptionClear();
        else if (sneaking == JNI_TRUE) return 1.54f;
    }
    return 1.62f;
}

static bool KillAuraValidateAttack121(JNIEnv* env, jobject selfObj, jobject targetObj,
                                      bool requireObservedLook) {
    if (!env || !selfObj || !targetObj || !g_hwnd || GetForegroundWindow() != g_hwnd) return false;
    bool checkScreen;
    {
        LockGuard lock(g_configMutex);
        if (!g_config.killAura) return false;
        checkScreen = g_config.killAuraInventoryCheck;
    }
    if (checkScreen) {
        bool read = false;
        jobject screen = GetCurrentScreenObject(env, g_mcInstance, &read);
        if (screen) env->DeleteLocalRef(screen);
        if (screen || !read) return false;
    }
    std::string expectedKey;
    int expectedId = -1;
    KillAuraReadLiveTarget121(&expectedKey, &expectedId);
    if (expectedKey.empty()) {
        KillAuraLogReject121("no active target");
        return false;
    }
    if (env->IsSameObject(selfObj, targetObj) == JNI_TRUE) {
        KillAuraLogReject121("self target");
        return false;
    }
    const bool isPlayer = g_playerEntityClass_121 &&
        env->IsInstanceOf(targetObj, g_playerEntityClass_121) == JNI_TRUE;
    const std::string key = KillAuraTargetKey121(env, targetObj, isPlayer);
    const int id = KillAuraEntityId121(env, targetObj);
    if (!killaura::SameKillAuraTarget(expectedKey, expectedId, key, id)) {
        KillAuraLogReject121("stale or switched target identity");
        return false;
    }
    if (g_getHealth_121) {
        const jfloat health = env->CallFloatMethod(targetObj, g_getHealth_121);
        if (env->ExceptionCheck()) {
            env->ExceptionClear();
            KillAuraLogReject121("target health unreadable");
            return false;
        }
        if (!std::isfinite((double)health) || health <= 0.0f) {
            KillAuraLogReject121("target is dead");
            return false;
        }
    }
    if (!g_getX_121 || !g_getY_121 || !g_getZ_121) {
        KillAuraLogReject121("missing entity position mappings");
        return false;
    }
    const double tx = env->CallDoubleMethod(targetObj, g_getX_121);
    if (env->ExceptionCheck()) { env->ExceptionClear(); KillAuraLogReject121("target position unreadable"); return false; }
    const double ty = env->CallDoubleMethod(targetObj, g_getY_121);
    if (env->ExceptionCheck()) { env->ExceptionClear(); KillAuraLogReject121("target position unreadable"); return false; }
    const double tz = env->CallDoubleMethod(targetObj, g_getZ_121);
    if (env->ExceptionCheck()) { env->ExceptionClear(); KillAuraLogReject121("target position unreadable"); return false; }
    const double sx = env->CallDoubleMethod(selfObj, g_getX_121);
    if (env->ExceptionCheck()) { env->ExceptionClear(); KillAuraLogReject121("self position unreadable"); return false; }
    const double sy = env->CallDoubleMethod(selfObj, g_getY_121);
    if (env->ExceptionCheck()) { env->ExceptionClear(); KillAuraLogReject121("self position unreadable"); return false; }
    const double sz = env->CallDoubleMethod(selfObj, g_getZ_121);
    if (env->ExceptionCheck()) { env->ExceptionClear(); KillAuraLogReject121("self position unreadable"); return false; }
    if (!std::isfinite(tx) || !std::isfinite(ty) || !std::isfinite(tz) ||
        !std::isfinite(sx) || !std::isfinite(sy) || !std::isfinite(sz)) {
        KillAuraLogReject121("non-finite live position");
        return false;
    }
    float lookYaw = 0.0f, lookPitch = 0.0f;
    if (requireObservedLook) {
        if (!ka_premotion::LastObservedLook(&lookYaw, &lookPitch)) {
            KillAuraLogReject121("no observed outbound look");
            return false;
        }
    } else {
        if (!g_getYaw_121 || !g_getPitch_121) {
            KillAuraLogReject121("missing player look mappings");
            return false;
        }
        lookYaw = env->CallFloatMethod(selfObj, g_getYaw_121);
        if (env->ExceptionCheck()) { env->ExceptionClear(); KillAuraLogReject121("look unreadable"); return false; }
        lookPitch = env->CallFloatMethod(selfObj, g_getPitch_121);
        if (env->ExceptionCheck()) { env->ExceptionClear(); KillAuraLogReject121("look unreadable"); return false; }
    }
    if (!std::isfinite(lookYaw) || !std::isfinite(lookPitch)) {
        KillAuraLogReject121("non-finite observed look");
        return false;
    }
    const float eyeHeight = KillAuraPlayerEyeHeight121(env, selfObj);
    const killaura::Vec3 eyes = { sx, sy + (double)eyeHeight, sz };
    double minX, minY, minZ, maxX, maxY, maxZ;
    saaim::PlayerAabb(tx, ty, tz, &minX, &minY, &minZ, &maxX, &maxY, &maxZ);
    const killaura::Box targetBox = { minX, minY, minZ, maxX, maxY, maxZ };
    const killaura::Angles look = { lookYaw, lookPitch };
    double attackRange = 3.0;
    {
        LockGuard lk(g_killAuraRenderMutex_121);
        attackRange = (double)g_killAuraAttackRange_121;
    }
    if (!killaura::AttackRayHitsBox(eyes, look, targetBox, attackRange)) {
        KillAuraLogReject121("live target outside eye-box reach or observed look ray miss");
        return false;
    }
    return true;
}

static void KillAuraResetState(JNIEnv* env) {
    g_killAuraRuntime.ResetCombatState(true);
    g_exclusiveArbiter.Release(lc::ExclusiveResource::UseItem, lc::ExclusiveOwner::KillAuraBlock);
    KillAuraClearLook121();
    if (env) ka_premotion::ClearPendingAttack(env);
    ka_premotion::ResetAttackReadiness();
    KillAuraSetLiveTarget121(std::string(), -1);
}

// Attack and block calls can enter on the movement callback while the
// scanner is choosing a cell. Never wait for the worker inside a callback.
// Only a selected action claims the tick. A scan alone owns nothing.
static bool ExplosiveActionActive121() {
    return lc::game::CombatExplosiveLookActive121() ||
        lc::game::AutoCrystalPlacePending121() ||
        lc::game::AnchorAuraBusy121() ||
        lc::game::CombatExplosiveWindowActive121();
}

bool TotemCombatBusy121() {
    if (ExplosiveActionActive121() ||
        lc::game::CombatMeleeWindowActive121()) return true;
    LockGuard lk(g_killAuraRenderMutex_121);
    return g_killAuraRenderSnapshot_121.blocking;
}

static bool KillAuraSetNativeBlocking(JNIEnv* env, jobject player, bool start) {
    CombatCall121 call;
    if (!call.acquired || ExplosiveActionActive121()) return false;
    if (!env || !player || !g_mcInstance || !g_gameModeFieldCached_121 ||
        !g_silentAuraMainHand_121 || !g_killAuraUseItemMethod_121 ||
        !g_killAuraReleaseItemMethod_121) {
        SetKillAuraUnavailableReason("Missing modern start/release item-use mapping.");
        return false;
    }
    jobject gameMode = env->GetObjectField(g_mcInstance, g_gameModeFieldCached_121);
    if (env->ExceptionCheck() || !gameMode) {
        env->ExceptionClear();
        SetKillAuraUnavailableReason("Modern game-mode object is unavailable for item use.");
        return false;
    }
    lc::game::NoteCombatMeleeAction121();
    if (start) {
        jobject result = env->CallObjectMethod(gameMode, g_killAuraUseItemMethod_121,
                                               player, g_silentAuraMainHand_121);
        if (!env->ExceptionCheck() && lc::game::CombatUseRejected121(env, result)) {
            if (result) env->DeleteLocalRef(result);
            env->DeleteLocalRef(gameMode);
            SetKillAuraUnavailableReason("Runtime rejected native sword use.");
            return false;
        }
        if (result) env->DeleteLocalRef(result);
    } else {
        env->CallVoidMethod(gameMode, g_killAuraReleaseItemMethod_121, player);
    }
    bool ok = !env->ExceptionCheck();
    if (!ok) env->ExceptionClear();
    env->DeleteLocalRef(gameMode);
    if (!ok) SetKillAuraUnavailableReason(start
        ? "Native start-item-use invocation failed."
        : "Native release-item-use invocation failed.");
    return ok;
}

static void SetKillAuraUnavailableReason(const std::string& reason) {
    {
        LockGuard lk(g_jniStateMtx);
        if (g_jniKillAuraUnavailableReason != reason) {
            g_jniKillAuraUnavailableReason = reason;
            if (!reason.empty()) Log("KillAura unavailable: " + reason);
        }
    }
    if (!reason.empty()) {
        LockGuard lk(g_killAuraRenderMutex_121);
        g_killAuraRenderSnapshot_121.hasTarget = false;
        g_killAuraRenderSnapshot_121.blocking = false;
    }
}

static bool KillAuraReadKey121(JNIEnv* env, bool useKey, bool* mapped) {
    if (mapped) *mapped = false;
    if (!env || !g_mcInstance || !g_optionsField_121) return false;
    jobject options = env->GetObjectField(g_mcInstance, g_optionsField_121);
    if (env->ExceptionCheck() || !options) { env->ExceptionClear(); return false; }
    jclass optionsCls = env->GetObjectClass(options);
    jfieldID& cached = useKey ? g_killAuraUseKeyField_121 : g_killAuraAttackKeyField_121;
    if (optionsCls && !cached) {
        lc::EnsureFieldIDAnySig(env, optionsCls, &cached,
            {useKey ? "keyUse" : "keyAttack", useKey ? "useKey" : "attackKey", useKey ? "field_1904" : "field_1886"},
            {"Lnet/minecraft/client/KeyMapping;", "Lnet/minecraft/client/option/KeyBinding;", "Lnet/minecraft/class_304;"});
    }
    jobject key = cached ? env->GetObjectField(options, cached) : nullptr;
    if (env->ExceptionCheck()) { env->ExceptionClear(); key = nullptr; }
    if (optionsCls) env->DeleteLocalRef(optionsCls);
    env->DeleteLocalRef(options);
    if (!key) return false;
    jclass keyCls = env->GetObjectClass(key);
    if (keyCls && !g_killAuraKeyIsDown_121) {
        lc::EnsureMethodID(env, keyCls, &g_killAuraKeyIsDown_121, {"isDown", "isPressed", "method_1434"}, "()Z");
    }
    bool down = false;
    if (g_killAuraKeyIsDown_121) {
        down = env->CallBooleanMethod(key, g_killAuraKeyIsDown_121) == JNI_TRUE;
        if (env->ExceptionCheck()) { env->ExceptionClear(); down = false; }
        else if (mapped) *mapped = true;
    }
    if (keyCls) env->DeleteLocalRef(keyCls);
    env->DeleteLocalRef(key);
    return down;
}

static void ResolveKillAuraCandidateFilters121(JNIEnv* env, jobject selfObj) {
    if (!env || !selfObj || (g_killAuraCanSeeEntity_121 && g_killAuraIsSameTeam_121)) return;
    jclass walk = env->GetObjectClass(selfObj);
    for (int depth = 0; walk && depth < 12; ++depth) {
        lc::EnsureMethodIDAnySig(env, walk, &g_killAuraCanSeeEntity_121,
            {"hasLineOfSight", "canSee", "method_6057"}, {"(Lnet/minecraft/world/entity/Entity;)Z", "(Lnet/minecraft/entity/Entity;)Z", "(Lnet/minecraft/class_1297;)Z"});
        lc::EnsureMethodIDAnySig(env, walk, &g_killAuraIsSameTeam_121,
            {"isAlliedTo", "isTeammate", "method_5737"}, {"(Lnet/minecraft/world/entity/Entity;)Z", "(Lnet/minecraft/entity/Entity;)Z", "(Lnet/minecraft/class_1297;)Z"});
        jclass parent = (jclass)env->GetSuperclass(walk);
        env->DeleteLocalRef(walk);
        walk = parent;
    }
    if (walk) env->DeleteLocalRef(walk);
}

struct KillAuraHeldItemStatus {
    bool sword;
    bool nativeBlocking;
    bool mappingsReady;
    std::string reason;
    KillAuraHeldItemStatus() : sword(false), nativeBlocking(false), mappingsReady(false) {}
};

static KillAuraHeldItemStatus InspectKillAuraHeldItem(JNIEnv* env, jobject player) {
    KillAuraHeldItemStatus status;
    if (!env || !player) {
        status.reason = "Player or JNI environment is unavailable.";
        return status;
    }
    static jmethodID s_getMainHand = nullptr;
    jclass plCls = env->GetObjectClass(player);
    if (!plCls) {
        status.reason = "Missing player class for held-stack lookup.";
        return status;
    }
    lc::EnsureMethodIDAnySig(env, plCls, &s_getMainHand,
        {"getMainHandItem", "getMainHandStack", "method_6047"}, {"()Lnet/minecraft/world/item/ItemStack;", "()Lnet/minecraft/class_1799;"});
    env->DeleteLocalRef(plCls);
    if (!s_getMainHand) {
        status.reason = "Missing Player.getMainHandItem/getMainHandStack mapping.";
        return status;
    }

    jobject stack = env->CallObjectMethod(player, s_getMainHand);
    if (env->ExceptionCheck() || !stack) {
        env->ExceptionClear();
        status.reason = "Held stack is unavailable.";
        return status;
    }

    static jmethodID s_getItem = nullptr;
    jclass stCls = env->GetObjectClass(stack);
    if (stCls && !s_getItem) {
        s_getItem = env->GetMethodID(stCls, "getItem", "()Lnet/minecraft/world/item/Item;");
        if (env->ExceptionCheck()) {
            env->ExceptionClear();
            s_getItem = env->GetMethodID(stCls, "method_7909", "()Lnet/minecraft/class_1792;");
            if (env->ExceptionCheck()) { env->ExceptionClear(); s_getItem = nullptr; }
        }
    }
    if (stCls) env->DeleteLocalRef(stCls);

    jobject item = nullptr;
    if (s_getItem) {
        item = env->CallObjectMethod(stack, s_getItem);
        if (env->ExceptionCheck()) {
            env->ExceptionClear();
            item = nullptr;
        }
    }

    if (!s_getItem || !item) {
        status.reason = "Missing ItemStack.getItem mapping.";
        env->DeleteLocalRef(stack);
        return status;
    }

    static jclass s_swordClass = nullptr;
    static jobject s_swordsTag = nullptr;
    static jmethodID s_stackIsTag = nullptr;
    if (!s_swordClass) {
        const char* names[] = {
            "net.minecraft.world.item.SwordItem",
            "net.minecraft.item.SwordItem",
            "net.minecraft.class_1829",
            nullptr
        };
        for (int i = 0; names[i] && !s_swordClass; ++i) {
            jclass local = g_gameClassLoader ? LoadClassWithLoader(env, g_gameClassLoader, names[i]) : nullptr;
            if (!local) {
                std::string slash = names[i];
                for (size_t n = 0; n < slash.size(); ++n) if (slash[n] == '.') slash[n] = '/';
                local = env->FindClass(slash.c_str());
                if (env->ExceptionCheck()) { env->ExceptionClear(); local = nullptr; }
            }
            if (local) {
                s_swordClass = (jclass)env->NewGlobalRef(local);
                env->DeleteLocalRef(local);
            }
        }
    }
    if (!s_swordClass && !s_swordsTag) {
        // 26.1 removed the concrete SwordItem class.  Its supported Mojmap
        // equivalent is the vanilla ItemTags.SWORDS membership check.
        jclass itemTags = g_gameClassLoader
            ? LoadClassWithLoader(env, g_gameClassLoader, "net.minecraft.tags.ItemTags") : nullptr;
        if (!itemTags) {
            itemTags = env->FindClass("net/minecraft/tags/ItemTags");
            if (env->ExceptionCheck()) { env->ExceptionClear(); itemTags = nullptr; }
        }
        if (itemTags) {
            jfieldID swords = env->GetStaticFieldID(
                itemTags, "SWORDS", "Lnet/minecraft/tags/TagKey;");
            if (env->ExceptionCheck()) { env->ExceptionClear(); swords = nullptr; }
            jobject localTag = swords ? env->GetStaticObjectField(itemTags, swords) : nullptr;
            if (env->ExceptionCheck()) { env->ExceptionClear(); localTag = nullptr; }
            if (localTag) {
                s_swordsTag = env->NewGlobalRef(localTag);
                env->DeleteLocalRef(localTag);
            }
            env->DeleteLocalRef(itemTags);
        }
    }
    if (s_swordsTag && !s_stackIsTag) {
        jclass stackClass = env->GetObjectClass(stack);
        if (stackClass) {
            s_stackIsTag = env->GetMethodID(
                stackClass, "is", "(Lnet/minecraft/tags/TagKey;)Z");
            if (env->ExceptionCheck()) { env->ExceptionClear(); s_stackIsTag = nullptr; }
            env->DeleteLocalRef(stackClass);
        }
    }
    if (s_swordClass) {
        status.sword = env->IsInstanceOf(item, s_swordClass) == JNI_TRUE;
    } else if (s_swordsTag && s_stackIsTag) {
        status.sword = env->CallBooleanMethod(stack, s_stackIsTag, s_swordsTag) == JNI_TRUE;
        if (env->ExceptionCheck()) { env->ExceptionClear(); status.sword = false; }
    } else {
        status.reason = "Missing SwordItem and ItemTags.SWORDS mappings.";
        env->DeleteLocalRef(item);
        env->DeleteLocalRef(stack);
        return status;
    }
    status.mappingsReady = true;
    if (!status.sword) {
        status.reason = "Held item is not a sword.";
        env->DeleteLocalRef(item);
        env->DeleteLocalRef(stack);
        return status;
    }

    // Component-era combat: minecraft:blocks_attacks is authoritative. Query
    // the server-provided stack through DataComponentHolder; never add/replace it.
    static jobject s_blocksAttacksType = nullptr;
    static jmethodID s_containsComponent = nullptr;
    if (!s_blocksAttacksType) {
        const char* owners[] = {
            "net.minecraft.core.component.DataComponents",
            "net.minecraft.component.DataComponentTypes",
            "net.minecraft.class_9334",
            nullptr
        };
        const char* typeSigs[] = {
            "Lnet/minecraft/core/component/DataComponentType;",
            "Lnet/minecraft/component/ComponentType;",
            "Lnet/minecraft/class_9331;",
            nullptr
        };
        const char* fields[] = { "BLOCKS_ATTACKS", "field_56396", nullptr };
        for (int oi = 0; owners[oi] && !s_blocksAttacksType; ++oi) {
            jclass owner = g_gameClassLoader ? LoadClassWithLoader(env, g_gameClassLoader, owners[oi]) : nullptr;
            if (!owner) {
                std::string slash = owners[oi];
                for (size_t c = 0; c < slash.size(); ++c) if (slash[c] == '.') slash[c] = '/';
                owner = env->FindClass(slash.c_str());
                if (env->ExceptionCheck()) { env->ExceptionClear(); owner = nullptr; }
            }
            if (!owner) continue;
            for (int fi = 0; fields[fi] && !s_blocksAttacksType; ++fi) {
                for (int si = 0; typeSigs[si] && !s_blocksAttacksType; ++si) {
                    jfieldID field = env->GetStaticFieldID(owner, fields[fi], typeSigs[si]);
                    if (env->ExceptionCheck()) { env->ExceptionClear(); field = nullptr; }
                    jobject local = field ? env->GetStaticObjectField(owner, field) : nullptr;
                    if (env->ExceptionCheck()) { env->ExceptionClear(); local = nullptr; }
                    if (local) { s_blocksAttacksType = env->NewGlobalRef(local); env->DeleteLocalRef(local); }
                }
            }
            env->DeleteLocalRef(owner);
        }
    }
    bool componentApiMapped = false;
    if (s_blocksAttacksType) {
        jclass stackCls = env->GetObjectClass(stack);
        if (stackCls && !s_containsComponent) {
            lc::EnsureMethodIDAnySig(env, stackCls, &s_containsComponent,
                {"has", "contains", "method_57826"}, {"(Lnet/minecraft/core/component/DataComponentType;)Z", "(Lnet/minecraft/component/ComponentType;)Z", "(Lnet/minecraft/class_9331;)Z"});
        }
        if (stackCls) env->DeleteLocalRef(stackCls);
        if (s_containsComponent) {
            componentApiMapped = true;
            status.nativeBlocking = env->CallBooleanMethod(stack, s_containsComponent, s_blocksAttacksType) == JNI_TRUE;
            if (env->ExceptionCheck()) { env->ExceptionClear(); componentApiMapped = false; status.nativeBlocking = false; }
            if (componentApiMapped && !status.nativeBlocking) {
                status.reason = "Held sword does not support native blocking.";
                env->DeleteLocalRef(item);
                env->DeleteLocalRef(stack);
                return status;
            }
        }
    }

    // On component-era clients a stack carrying minecraft:blocks_attacks exposes
    // the native BLOCK use animation. This observes the server-provided stack; it
    // never adds a component or substitutes a shield.
    static jmethodID s_getUseAnimation = nullptr;
    jclass stUseCls = env->GetObjectClass(stack);
    if (stUseCls && !s_getUseAnimation) {
        lc::EnsureMethodIDAnySig(env, stUseCls, &s_getUseAnimation,
            {"getUseAnimation", "getUseAction", "method_7976"}, {"()Lnet/minecraft/world/item/UseAnim;", "()Lnet/minecraft/world/item/ItemUseAnimation;", "()Lnet/minecraft/world/item/consume/UseAnim;", "()Lnet/minecraft/util/UseAction;", "()Lnet/minecraft/item/consume/UseAction;", "()Lnet/minecraft/class_1839;"});
    }
    if (stUseCls) env->DeleteLocalRef(stUseCls);
    if (!s_getUseAnimation) {
        status.mappingsReady = false;
        status.reason = "Missing ItemStack blocking-use mapping.";
    } else {
        jobject useAnimation = env->CallObjectMethod(stack, s_getUseAnimation);
        if (env->ExceptionCheck() || !useAnimation) {
            env->ExceptionClear();
            status.mappingsReady = false;
            status.reason = "ItemStack blocking-use behavior could not be read.";
        } else {
            jclass objectCls = env->FindClass("java/lang/Object");
            jmethodID toString = objectCls ? env->GetMethodID(objectCls, "toString", "()Ljava/lang/String;") : nullptr;
            jstring value = toString ? (jstring)env->CallObjectMethod(useAnimation, toString) : nullptr;
            std::string name;
            if (!env->ExceptionCheck() && value) {
                const char* utf = env->GetStringUTFChars(value, nullptr);
                if (utf) { name = utf; env->ReleaseStringUTFChars(value, utf); }
            } else if (env->ExceptionCheck()) env->ExceptionClear();
            if (value) env->DeleteLocalRef(value);
            if (objectCls) env->DeleteLocalRef(objectCls);
            env->DeleteLocalRef(useAnimation);
            for (size_t i = 0; i < name.size(); ++i) name[i] = (char)std::toupper((unsigned char)name[i]);
            const bool blockAnimation = name == "BLOCK" || name.find("BLOCK") != std::string::npos;
            status.nativeBlocking = componentApiMapped ? (status.nativeBlocking && blockAnimation) : blockAnimation;
            if (!status.nativeBlocking) status.reason = "Held sword does not support native blocking.";
        }
    }
    env->DeleteLocalRef(item);
    env->DeleteLocalRef(stack);
    return status;
}

static bool KillAuraPerformAttackImpl(JNIEnv* env, jobject selfObj, jobject targetObj,
                                      bool* attackAttempted, bool allowDuringMelee,
                                      bool validateKillAuraTarget) {
    if (attackAttempted) *attackAttempted = false;
    CombatCall121 call;
    if (!call.acquired || ExplosiveActionActive121()) return false;
    if (!allowDuringMelee && lc::game::AutoMaceAttackWindowActive121()) return false;
    if (!env || !selfObj || !targetObj || !g_mcInstance) return false;
    if (!g_silentAuraSwing121.Ready() || !CanSwingAttack121(g_silentAuraSwing121) ||
        !g_silentAuraMainHand_121 ||
        !g_killAuraSyncHeldItemMethod_121 || !g_silentAuraAttackMethod_121 ||
        !g_gameModeFieldCached_121) {
        SetKillAuraUnavailableReason("Required swing, held-item sync, or attack mapping is unavailable.");
        return false;
    }
    if (validateKillAuraTarget &&
        !KillAuraValidateAttack121(env, selfObj, targetObj, true))
        return false;

    jobject gameMode = env->GetObjectField(g_mcInstance, g_gameModeFieldCached_121);
    if (env->ExceptionCheck() || !gameMode) {
        env->ExceptionClear();
        return false;
    }

    // Vanilla-modern order (Minecraft.clickMouse / Rise >1.8): carried-item
    // sync, interact-ATTACK packet via GameMode.attack, then the swing packet.
    // Swinging before the attack is inverted and trips swing-order checks.
    env->CallVoidMethod(gameMode, g_killAuraSyncHeldItemMethod_121);
    if (env->ExceptionCheck()) {
        env->ExceptionClear();
        env->DeleteLocalRef(gameMode);
        SetKillAuraUnavailableReason("Held-item synchronization failed.");
        return false;
    }
    lc::game::NoteCombatMeleeAction121();
    if (attackAttempted) *attackAttempted = true;
    if (validateKillAuraTarget) {
        const auto result = SessionHelperBridge::Attack(env, gameMode, selfObj, targetObj,
            g_silentAuraAttackMethod_121, g_silentAuraSwing121.classic, g_silentAuraMainHand_121);
        if (result == SessionHelperBridge::AttackResult::Refused) {
            env->DeleteLocalRef(gameMode);
            SetKillAuraUnavailableReason("Client attack invocation failed.");
            return false;
        }
        // Once attack returned, a failed animation must never replay it.
        if (result == SessionHelperBridge::AttackResult::SwingFailed ||
            (!g_silentAuraSwing121.classic &&
             !SwingMainHand121(env, selfObj, g_silentAuraMainHand_121, g_silentAuraSwing121))) {
            SetKillAuraUnavailableReason("Attack delivered but swing failed.");
        }
    } else {
        env->CallVoidMethod(gameMode, g_silentAuraAttackMethod_121, selfObj, targetObj);
        if (env->ExceptionCheck()) {
            env->ExceptionClear();
            env->DeleteLocalRef(gameMode);
            SetKillAuraUnavailableReason("Entity attack invocation failed.");
            return false;
        }
        if (!SwingMainHand121(env, selfObj, g_silentAuraMainHand_121, g_silentAuraSwing121)) {
            env->DeleteLocalRef(gameMode);
            SetKillAuraUnavailableReason("Swing invocation failed.");
            return false;
        }
    }
    env->DeleteLocalRef(gameMode);
    if (validateKillAuraTarget) {
        KillAuraLogAttackOrder121(g_silentAuraSwing121.classic
            ? "held-sync -> GameMode.attack -> swing"
            : "held-sync -> GameMode.attack -> local swing -> ServerboundPunchPacket");
    }
    return true;
}

bool KillAuraPerformAttack(JNIEnv* env, jobject selfObj, jobject targetObj,
                                  bool* attackAttempted,
                                  bool allowDuringMelee) {
    return KillAuraPerformAttackImpl(env, selfObj, targetObj, attackAttempted,
        allowDuringMelee, false);
}

static bool KillAuraPremotionAttackHandler121(JNIEnv* env, jobject selfPlayer, jobject target) {
    const bool fired = KillAuraPerformAttackImpl(env, selfPlayer, target, nullptr, false, true);
    g_killAuraRuntime.CompleteAttack(fired, GetTickCount64());
    return fired;
}

// Serialize Resume with ScheduleWorldTransition's gate arming. If this takes
// the mutex first, the bind/resume completes before the transition suspends;
// if the transition already armed its gate, Resume is deferred and the next
// UpdateKillAura tick retries after the transition completes.
static bool TryResumePremotion121() {
    LockGuard lk(g_worldTransitionMutex);
    if (g_worldTransitionActive) return false;
    return ka_premotion::ResumeAfterWorldChange();
}

// Resolve PlayerMoveC2S look fields + arm send-queue Premotion (OpenMyau-aligned).
void EnsureKillAuraPremotion121(JNIEnv* env) {
    if (!env || !g_mcInstance || !g_playerField_121) return;
    if (IsWorldTransitionActive()) return;

    ka_premotion::BindMcPlayerLookup(g_mcInstance, g_playerField_121);
    if (g_silentAuraSetYawMethod_121 && g_silentAuraSetPitchMethod_121 &&
        g_getYaw_121 && g_getPitch_121) {
        ka_premotion::BindRotationMethods(
            g_getYaw_121, g_getPitch_121,
            g_silentAuraSetYawMethod_121, g_silentAuraSetPitchMethod_121,
            g_silentAuraSetBodyYawMethod_121);
    }
    if (g_getX_121 && g_getY_121 && g_getZ_121)
        ka_premotion::BindPlayerPositionMethods(g_getX_121, g_getY_121, g_getZ_121);
    if (!g_killAuraLastYawClient_121 || !g_killAuraLastPitchClient_121) {
        jobject syncPlayer = env->GetObjectField(g_mcInstance, g_playerField_121);
        if (env->ExceptionCheck()) { env->ExceptionClear(); syncPlayer = nullptr; }
        if (syncPlayer) {
            jclass syncCls = env->GetObjectClass(syncPlayer);
            if (syncCls) {
                lc::EnsureFieldID(env, syncCls, &g_killAuraLastYawClient_121,
                    {"field_3941", "lastYawClient", "yRotLast"}, "F");
                lc::EnsureFieldID(env, syncCls, &g_killAuraLastPitchClient_121,
                    {"field_3925", "lastPitchClient", "xRotLast"}, "F");
                env->DeleteLocalRef(syncCls);
            }
            env->DeleteLocalRef(syncPlayer);
        }
    }
    if (g_killAuraLastYawClient_121 && g_killAuraLastPitchClient_121) {
        ka_premotion::BindPlayerLookSyncFields(
            g_killAuraLastYawClient_121, g_killAuraLastPitchClient_121);
    }

    if (g_killAuraSendQueueArmed_121 && g_killAuraMovePacketClass_121 &&
        g_killAuraMoveYaw_121 && g_killAuraMovePitch_121) {
        ka_premotion::BindC03LookFields(
            g_killAuraMovePacketClass_121,
            g_killAuraMoveYaw_121, g_killAuraMovePitch_121,
            g_killAuraMoveChangeLook_121);
        (void)TryResumePremotion121();
        return;
    }

    jobject gcl = g_gameClassLoader;
    static const char* moveClsNames[] = {
        "net.minecraft.network.packet.c2s.play.PlayerMoveC2SPacket",
        "net.minecraft.class_2828",
        "net.minecraft.network.protocol.game.ServerboundMovePlayerPacket",
        nullptr
    };
    if (!g_killAuraMovePacketClass_121) {
        for (int i = 0; moveClsNames[i] && !g_killAuraMovePacketClass_121; i++) {
            jclass local = nullptr;
            if (gcl) local = LoadClassWithLoader(env, gcl, moveClsNames[i]);
            if (!local) {
                std::string slash = moveClsNames[i];
                for (size_t c = 0; c < slash.size(); c++)
                    if (slash[c] == '.') slash[c] = '/';
                local = env->FindClass(slash.c_str());
                if (env->ExceptionCheck()) { env->ExceptionClear(); local = nullptr; }
            }
            if (local) {
                g_killAuraMovePacketClass_121 = (jclass)env->NewGlobalRef(local);
                env->DeleteLocalRef(local);
            }
        }
    }
    if (!g_killAuraMovePacketClass_121) return;

    if (!g_killAuraMoveYaw_121 || !g_killAuraMovePitch_121) {
        jclass cls = g_killAuraMovePacketClass_121;
        lc::EnsureFieldID(env, cls, &g_killAuraMoveYaw_121, {"yaw", "field_12887", "yRot", "f_133808_"}, "F");
        lc::EnsureFieldID(env, cls, &g_killAuraMovePitch_121, {"pitch", "field_12885", "xRot", "f_133809_"}, "F");
        lc::EnsureFieldID(env, cls, &g_killAuraMoveChangeLook_121, {"changeLook", "looks", "field_12891", "hasRot", "f_133811_"}, "Z");
        // Reflection scan for float yaw/pitch if named lookup failed.
        if (!g_killAuraMoveYaw_121 || !g_killAuraMovePitch_121) {
            jclass cCls = env->FindClass("java/lang/Class");
            jclass fCls = env->FindClass("java/lang/reflect/Field");
            jmethodID getFields = cCls ? env->GetMethodID(cCls, "getDeclaredFields", "()[Ljava/lang/reflect/Field;") : nullptr;
            jmethodID getType = fCls ? env->GetMethodID(fCls, "getType", "()Ljava/lang/Class;") : nullptr;
            jmethodID getName = fCls ? env->GetMethodID(fCls, "getName", "()Ljava/lang/String;") : nullptr;
            jmethodID setAcc = fCls ? env->GetMethodID(fCls, "setAccessible", "(Z)V") : nullptr;
            if (getFields && getType && getName) {
                jobjectArray fields = (jobjectArray)env->CallObjectMethod(cls, getFields);
                if (!env->ExceptionCheck() && fields) {
                    jsize n = env->GetArrayLength(fields);
                    jclass floatCls = env->FindClass("java/lang/Float");
                    jclass floatType = nullptr;
                    if (floatCls) {
                        jfieldID TYPE = env->GetStaticFieldID(floatCls, "TYPE", "Ljava/lang/Class;");
                        if (TYPE && !env->ExceptionCheck())
                            floatType = (jclass)env->GetStaticObjectField(floatCls, TYPE);
                        else env->ExceptionClear();
                    }
                    for (jsize i = 0; i < n; i++) {
                        jobject f = env->GetObjectArrayElement(fields, i);
                        if (!f) continue;
                        jclass ft = (jclass)env->CallObjectMethod(f, getType);
                        jstring jn = (jstring)env->CallObjectMethod(f, getName);
                        std::string name;
                        if (jn) {
                            const char* utf = env->GetStringUTFChars(jn, nullptr);
                            if (utf) { name = utf; env->ReleaseStringUTFChars(jn, utf); }
                            env->DeleteLocalRef(jn);
                        }
                        bool isFloat = floatType && ft && env->IsSameObject(ft, floatType);
                        if (ft) env->DeleteLocalRef(ft);
                        if (isFloat && setAcc) {
                            env->CallVoidMethod(f, setAcc, JNI_TRUE);
                            if (env->ExceptionCheck()) env->ExceptionClear();
                        }
                        // FromFieldID needs the Field object — use GetFieldID by name instead.
                        if (isFloat && !name.empty()) {
                            jfieldID fid = env->GetFieldID(cls, name.c_str(), "F");
                            if (env->ExceptionCheck()) { env->ExceptionClear(); fid = nullptr; }
                            if (fid) {
                                std::string lower = name;
                                for (size_t c = 0; c < lower.size(); c++)
                                    lower[c] = (char)std::tolower((unsigned char)lower[c]);
                                if (!g_killAuraMoveYaw_121 &&
                                    (lower.find("yaw") != std::string::npos || lower.find("yrot") != std::string::npos))
                                    g_killAuraMoveYaw_121 = fid;
                                else if (!g_killAuraMovePitch_121 &&
                                    (lower.find("pitch") != std::string::npos || lower.find("xrot") != std::string::npos))
                                    g_killAuraMovePitch_121 = fid;
                            }
                        }
                        env->DeleteLocalRef(f);
                    }
                    if (floatCls) env->DeleteLocalRef(floatCls);
                    if (floatType) env->DeleteLocalRef(floatType);
                    env->DeleteLocalRef(fields);
                } else if (env->ExceptionCheck()) {
                    env->ExceptionClear();
                }
            }
            if (cCls) env->DeleteLocalRef(cCls);
            if (fCls) env->DeleteLocalRef(fCls);
        }
    }

    if (!g_killAuraMoveYaw_121 || !g_killAuraMovePitch_121) return;

    ka_premotion::BindC03LookFields(
        g_killAuraMovePacketClass_121,
        g_killAuraMoveYaw_121, g_killAuraMovePitch_121,
        g_killAuraMoveChangeLook_121);
    if (!TryResumePremotion121()) return;

    if (g_killAuraSendQueueArmed_121) return;

    static const char* nhNames[] = {
        "net.minecraft.client.network.ClientPlayNetworkHandler",
        "net.minecraft.client.network.ClientCommonNetworkHandler",
        "net.minecraft.class_634",
        "net.minecraft.client.multiplayer.ClientCommonPacketListenerImpl",
        "net.minecraft.client.multiplayer.ClientPacketListener",
        "net.minecraft.network.ClientConnection",
        "net.minecraft.class_2535",
        "net.minecraft.network.Connection",
        nullptr
    };
    for (int i = 0; nhNames[i] && !g_killAuraSendQueueArmed_121; i++) {
        jclass nh = nullptr;
        if (gcl) nh = LoadClassWithLoader(env, gcl, nhNames[i]);
        if (!nh) {
            std::string slash = nhNames[i];
            for (size_t c = 0; c < slash.size(); c++)
                if (slash[c] == '.') slash[c] = '/';
            nh = env->FindClass(slash.c_str());
            if (env->ExceptionCheck()) { env->ExceptionClear(); nh = nullptr; }
        }
        if (!nh) continue;
        if (ka_premotion::ArmSendQueueHook(env, nh, true))
            g_killAuraSendQueueArmed_121 = true;
        env->DeleteLocalRef(nh);
    }
    if (g_killAuraSendQueueArmed_121 && gcl) {
        for (const char* name : {"net.minecraft.client.input.KeyboardInput", "net.minecraft.class_743",
                                 "net.minecraft.client.player.KeyboardInput"}) {
            jclass keyboard = LoadClassWithLoader(env, gcl, name);
            if (!keyboard) continue;
            if (!ka_premotion::ArmMoveFix(env, keyboard, g_bridgeContext.ownership()))
                Log("KillAura: keyboard hook unavailable; Silent MoveFix leaves movement unchanged");
            env->DeleteLocalRef(keyboard);
            break;
        }
    }
}

// ---- Premotion per-tick resource gate (modern) -----------------------------
// Auto-block start/release runs here — once per outbound movement packet,
// strictly between two C03s — instead of on the worker thread, so use-item and
// attack packets never share a server tick. The gate also releases blocking
// when target/blocking conditions are lost.
static bool KillAuraReadDiggingOrPlacing121(JNIEnv* env) {
    if (!env || !g_mcInstance) return false;
    bool digging = false;
    if (!g_killAuraGameModeDestroyingField_121 && g_gameModeFieldCached_121) {
        jobject gm = env->GetObjectField(g_mcInstance, g_gameModeFieldCached_121);
        if (env->ExceptionCheck()) { env->ExceptionClear(); gm = nullptr; }
        if (gm) {
            jclass gmCls = env->GetObjectClass(gm);
            if (env->ExceptionCheck()) { env->ExceptionClear(); gmCls = nullptr; }
            if (gmCls) {
                lc::EnsureFieldID(env, gmCls, &g_killAuraGameModeDestroyingField_121,
                    {"breakingBlock", "field_3717", "f_105196_", "isDestroying"}, "Z");
                env->DeleteLocalRef(gmCls);
            }
            env->DeleteLocalRef(gm);
        }
    }
    if (g_killAuraGameModeDestroyingField_121 && g_gameModeFieldCached_121) {
        jobject gm = env->GetObjectField(g_mcInstance, g_gameModeFieldCached_121);
        if (env->ExceptionCheck()) { env->ExceptionClear(); gm = nullptr; }
        if (gm) {
            digging = env->GetBooleanField(gm, g_killAuraGameModeDestroyingField_121) == JNI_TRUE;
            if (env->ExceptionCheck()) { env->ExceptionClear(); digging = false; }
            env->DeleteLocalRef(gm);
        }
    }
    if (!digging) {
        LockGuard lk(g_jniStateMtx);
        digging = g_jniBreakingBlock;
    }
    return digging;
}

struct ModernKillAuraGateHost : lc::game::KillAuraGateHost {
    JNIEnv* env;
    jobject selfObj;
    ModernKillAuraGateHost(JNIEnv* e, jobject s) : env(e), selfObj(s) {}
    bool attackPending() override { return ka_premotion::AttackPending(); }
    int playerTick() override {
        int tick = -1;
        return ReadAutoRodPlayerTick121(env, selfObj, &tick) ? tick : -1;
    }

    bool ready() override {
        return g_mcInstance && g_gameModeFieldCached_121 && g_silentAuraMainHand_121 &&
            (!g_killAuraGate.Armed() || (g_killAuraUseItemMethod_121 && g_killAuraReleaseItemMethod_121));
    }
    bool readUsingItem(bool& out) override {
        if (!g_killAuraIsUsingItemMethod_121) return false;
        out = env->CallBooleanMethod(selfObj, g_killAuraIsUsingItemMethod_121) == JNI_TRUE;
        if (env->ExceptionCheck()) { env->ExceptionClear(); return false; }
        return true;
    }
    void noteBlockReleased() override { ka_premotion::NoteBlockReleased(); }
    bool diggingOrPlacing() override { return KillAuraReadDiggingOrPlacing121(env); }
    bool slotsSynced() override { return g_killAuraSyncHeldItemMethod_121 != nullptr; }
    bool stopBlock() override { return KillAuraSetNativeBlocking(env, selfObj, false); }
    bool startBlock() override { return KillAuraSetNativeBlocking(env, selfObj, true); }
    bool sendSlot(int) override { return false; }
    void setBlocking(bool blocking) override {
        LockGuard lk(g_killAuraRenderMutex_121);
        g_killAuraRenderSnapshot_121.blocking = blocking;
    }
    void observeUseItem() override {
        ObserveExclusiveResource(lc::ExclusiveResource::UseItem, lc::ExclusiveOwner::KillAuraBlock);
    }
    void releaseUseItem() override {
        g_exclusiveArbiter.Release(lc::ExclusiveResource::UseItem, lc::ExclusiveOwner::KillAuraBlock);
    }
    void setUnavailable(const std::string& reason) override {
        SetKillAuraUnavailableReason(reason);
    }
};

static bool KillAuraPremotionTickGate(JNIEnv* env, jobject selfObj) {
    // Leave the walking hook open for auxiliary rotation. The attack call
    // itself rechecks ownership, including a target taken before the claim.
    if (g_blockInModule.active() || g_clutchModule.active() || freecam_jvmti::BlocksInteraction()) {
        ka_premotion::ClearPendingAttack(env);
        return false;
    }
    if (ExplosiveActionActive121()) return true;
    // AutoMace owns this tick's attack; keep the pending hit queued and do not
    // emit a use-item or slot packet on top of it.
    if (lc::game::AutoMaceAttackWindowActive121()) return false;
    if (!env || !selfObj) return true;
    ModernKillAuraGateHost host(env, selfObj);
    return lc::game::RunKillAuraGateStep(g_killAuraRuntime, g_killAuraGate, host, true);
}

static void UpdateKillAura(JNIEnv* env, const Config& cfg) {
    if (!cfg.killAura) {
        g_killAuraRuntime.ResetForDisable(true);
        { LockGuard lk(g_killAuraRenderMutex_121); g_killAuraRenderSnapshot_121 = KillAuraRenderSnapshot121(); }
        SetKillAuraUnavailableReason("");
        KillAuraResetState(env);
        g_killAuraGate.Disarm();
        g_killAuraGate.ClearTarget();
        ka_premotion::SetRotationDependent(false);
        ka_premotion::SetSilentTickStamp(false);
        ka_premotion::ClearPendingAttack(env);
        return;
    }
    if (!env || !g_mcInstance) return;
    ka_premotion::SetRotationDependent(cfg.killAuraRotMode != killaura::ROT_NONE);
    ka_premotion::SetMoveFix(cfg.killAuraMoveFix);
    if (g_blockInModule.active() || g_clutchModule.active()) {
        KillAuraClearLook121();
        ka_premotion::ClearPendingAttack(env);
        g_killAuraGate.Publish(cfg, false, false);
        return;
    }
    if (IsWorldTransitionActive()) {
        ka_premotion::SuspendForWorldChange(env);
        return;
    }

    if (ExplosiveActionActive121()) {
        static ULONGLONG lastYieldMs = 0;
        const ULONGLONG nowMs = GetTickCount64();
        if (!lastYieldMs || nowMs - lastYieldMs >= 5000) {
            Log("KillAura: yielding attack, block and look to AutoCrystal or AnchorAura");
            lastYieldMs = nowMs;
        }
        KillAuraClearLook121();
        ka_premotion::ClearPendingAttack(env);
        g_killAuraGate.Publish(cfg, false, false);
        return;
    }

    // Tab-out guard: when the game window is not foreground, stop attacking and
    // blocking immediately. Without this the aura keeps fighting while you are
    // tabbed into the Aoko GUI.
    if (g_hwnd && GetForegroundWindow() != g_hwnd) {
        KillAuraClearLook121();
        ka_premotion::ClearPendingAttack(env);
        g_killAuraGate.Publish(cfg, false, false);
        return;
    }

    DWORD now = GetTickCount();
    if (!g_killAuraRuntime.BeginScanTick(now)) return;
    if (!SessionHelperBridge::EnsureCombat(env, g_mcInstance)) {
        SetKillAuraUnavailableReason("Combat helper unavailable, retrying.");
        KillAuraClearLook121();
        ka_premotion::ClearPendingAttack(env);
        g_killAuraGate.Disarm();
        return;
    }

    static std::string s_lastKillAuraConfigSummary121;
    std::string kaSummary = lc::game::KillAuraConfigSummary(cfg, (int)ka_premotion::GetBackend());
    if (kaSummary != s_lastKillAuraConfigSummary121) {
        s_lastKillAuraConfigSummary121 = kaSummary;
        Log("KillAura config: " + s_lastKillAuraConfigSummary121);
    }


    if (now >= g_killAuraNextPremotionRefreshMs_121) {
        g_killAuraNextPremotionRefreshMs_121 = now + 1500;
        EnsureKillAuraPremotion121(env);
        ka_premotion::RefreshTargets(env);
    }

    bool guiOpen = false;
    bool breakingBlock = false;
    float attackCooldown = 0.0f;
    {
        LockGuard lk(g_jniStateMtx);
        guiOpen = g_jniGuiOpen;
        breakingBlock = g_jniBreakingBlock;
        attackCooldown = g_jniAttackCooldown;
    }
    if (guiOpen && cfg.killAuraInventoryCheck) {
        KillAuraClearLook121();
        ka_premotion::ClearPendingAttack(env);
        return;
    }

    EnsureClosestPlayerCaches(env);
    EnsureSilentAuraJni(env);
    RefreshSilentAuraMouseSensitivity(env);
    EnsureKillAuraPremotion121(env);
    const bool needPacketAttack = true;
    if (!g_silentAuraSetYawMethod_121 || !g_silentAuraSetPitchMethod_121 ||
        (needPacketAttack && (!g_killAuraIsUsingItemMethod_121 || !g_silentAuraAttackMethod_121 || !g_silentAuraSwing121.Ready() ||
            !CanSwingAttack121(g_silentAuraSwing121) ||
            !g_silentAuraMainHand_121 || !g_killAuraSyncHeldItemMethod_121)) ||
        !g_worldField_121 || !g_playerField_121) {
        SetKillAuraUnavailableReason("Required modern KillAura mapping is unavailable (rotation, swing, item use, held-item sync, attack, world, or player).");
        KillAuraClearLook121();
        ka_premotion::ClearPendingAttack(env);
        if (!g_loggedKillAuraAttackFail_121 && g_silentAuraMethodsResolved_121 &&
            needPacketAttack && !g_silentAuraAttackMethod_121) {
            g_loggedKillAuraAttackFail_121 = true;
            Log("KillAura: MultiPlayerGameMode.attack unresolved");
        }
        return;
    }

    jobject worldObj = env->GetObjectField(g_mcInstance, g_worldField_121);
    if (env->ExceptionCheck()) { env->ExceptionClear(); worldObj = nullptr; }
    jobject selfObj = env->GetObjectField(g_mcInstance, g_playerField_121);
    if (env->ExceptionCheck()) { env->ExceptionClear(); selfObj = nullptr; }
    if (!worldObj || !selfObj) {
        KillAuraClearLook121();
        ka_premotion::ClearPendingAttack(env);
        if (worldObj) env->DeleteLocalRef(worldObj);
        if (selfObj) env->DeleteLocalRef(selfObj);
        return;
    }

    KillAuraHeldItemStatus heldItem = InspectKillAuraHeldItem(env, selfObj);
    if (cfg.killAuraAutoBlock != killaura::BLOCK_NONE && !heldItem.nativeBlocking) {
        SetKillAuraUnavailableReason(heldItem.reason.empty()
            ? "Held sword does not support native blocking."
            : heldItem.reason);
        KillAuraClearLook121();
        ka_premotion::ClearPendingAttack(env);
        env->DeleteLocalRef(worldObj);
        env->DeleteLocalRef(selfObj);
        return;
    }
    if (!cfg.killAuraAllowMining && breakingBlock) {
        KillAuraClearLook121();
        ka_premotion::ClearPendingAttack(env);
        env->DeleteLocalRef(worldObj);
        env->DeleteLocalRef(selfObj);
        return;
    }
    const std::string premotionReason121 = lc::game::KillAuraPremotionUnavailableReason(
        ka_premotion::GetBackend() == ka_premotion::HOOK_PACKET_RETRANSFORM,
        ka_premotion::IsOperational());
    if (!premotionReason121.empty()) {
        SetKillAuraUnavailableReason(premotionReason121);
        g_killAuraGate.Disarm();
        KillAuraClearLook121();
        ka_premotion::ClearPendingAttack(env);
        env->DeleteLocalRef(worldObj); env->DeleteLocalRef(selfObj); return;
    }

    ResolveKillAuraCandidateFilters121(env, selfObj);
    if (!cfg.killAuraThroughWalls && !g_killAuraCanSeeEntity_121) {
        SetKillAuraUnavailableReason("Missing LivingEntity line-of-sight mapping required by Through Walls=false.");
        KillAuraClearLook121();
        ka_premotion::ClearPendingAttack(env);
        env->DeleteLocalRef(worldObj); env->DeleteLocalRef(selfObj); return;
    }
    if (cfg.killAuraTeams && !g_killAuraIsSameTeam_121) {
        SetKillAuraUnavailableReason("Missing Entity team-alliance mapping required by Teams filter.");
        KillAuraClearLook121();
        ka_premotion::ClearPendingAttack(env);
        env->DeleteLocalRef(worldObj); env->DeleteLocalRef(selfObj); return;
    }

    bool attackKeyMapped = false, useKeyMapped = false;
    const bool attackHeld = KillAuraReadKey121(env, false, &attackKeyMapped);
    const bool useHeld = KillAuraReadKey121(env, true, &useKeyMapped);
    if (cfg.killAuraRequirePress && !attackKeyMapped) {
        SetKillAuraUnavailableReason("Missing modern attack KeyMapping.isDown mapping.");
        KillAuraClearLook121();
        ka_premotion::ClearPendingAttack(env);
        env->DeleteLocalRef(worldObj); env->DeleteLocalRef(selfObj); return;
    }
    if (cfg.killAuraAutoBlockRequirePress && !useKeyMapped) {
        SetKillAuraUnavailableReason("Missing modern use-item KeyMapping.isDown mapping.");
        KillAuraClearLook121();
        ka_premotion::ClearPendingAttack(env);
        env->DeleteLocalRef(worldObj); env->DeleteLocalRef(selfObj); return;
    }
    if ((cfg.killAuraRequirePress && !attackHeld) ||
        (cfg.killAuraAutoBlockRequirePress && !useHeld)) {
        KillAuraClearLook121();
        ka_premotion::ClearPendingAttack(env);
        env->DeleteLocalRef(worldObj); env->DeleteLocalRef(selfObj); return;
    }

    if (cfg.killAuraWeaponsOnly && cfg.killAuraAllowTools && !heldItem.sword) {
        SetKillAuraUnavailableReason("Allow-tools item-class mappings are not validated on this modern mapping family.");
        KillAuraClearLook121();
        ka_premotion::ClearPendingAttack(env);
        env->DeleteLocalRef(worldObj);
        env->DeleteLocalRef(selfObj);
        return;
    }
    SetKillAuraUnavailableReason("");
    if (cfg.killAuraWeaponsOnly && !heldItem.sword) {
        KillAuraClearLook121();
        ka_premotion::ClearPendingAttack(env);
        env->DeleteLocalRef(worldObj);
        env->DeleteLocalRef(selfObj);
        return;
    }

    EnsureEntityMethods(env, selfObj);
    if (!g_getX_121 || !g_getY_121 || !g_getZ_121 || !g_getHealth_121 || !g_getYaw_121 || !g_getPitch_121) {
        KillAuraClearLook121();
        ka_premotion::ClearPendingAttack(env);
        env->DeleteLocalRef(worldObj);
        env->DeleteLocalRef(selfObj);
        return;
    }
    EnsureKillAuraPlayerMappings121(env, selfObj);
    if (g_getX_121 && g_getY_121 && g_getZ_121)
        ka_premotion::BindPlayerPositionMethods(g_getX_121, g_getY_121, g_getZ_121);
    EnsureKillAuraTargetClasses121(env);
    const bool hasAnyTargetCategory = cfg.killAuraPlayers || cfg.killAuraBosses ||
        cfg.killAuraMobs || cfg.killAuraAnimals || cfg.killAuraGolems || cfg.killAuraSilverfish;
    if (!hasAnyTargetCategory) {
        SetKillAuraUnavailableReason("No target categories enabled.");
        KillAuraClearLook121();
        ka_premotion::ClearPendingAttack(env);
        env->DeleteLocalRef(worldObj);
        env->DeleteLocalRef(selfObj);
        return;
    }
    const bool wantAllEntities = cfg.killAuraBosses || cfg.killAuraMobs ||
        cfg.killAuraAnimals || cfg.killAuraGolems || cfg.killAuraSilverfish;
    if (wantAllEntities && !g_playerEntityClass_121) {
        SetKillAuraUnavailableReason("Missing player entity class mapping required to classify non-player targets.");
        KillAuraClearLook121();
        ka_premotion::ClearPendingAttack(env);
        env->DeleteLocalRef(worldObj);
        env->DeleteLocalRef(selfObj);
        return;
    }
    if ((cfg.killAuraBosses && !AnyKillAuraClass121(g_kaBossClasses_121, 4)) ||
        (cfg.killAuraMobs && !AnyKillAuraClass121(g_kaMobClasses_121, 3)) ||
        (cfg.killAuraAnimals && !AnyKillAuraClass121(g_kaAnimalClasses_121, 2)) ||
        (cfg.killAuraGolems && !AnyKillAuraClass121(g_kaGolemClasses_121, 2)) ||
        (cfg.killAuraSilverfish && !g_kaSilverfishClasses_121[0])) {
        SetKillAuraUnavailableReason("Selected non-player target category has no resolved entity-class mapping on this runtime.");
        KillAuraClearLook121();
        ka_premotion::ClearPendingAttack(env);
        env->DeleteLocalRef(worldObj);
        env->DeleteLocalRef(selfObj);
        return;
    }

    jobject listObj = nullptr;
    jobject worldIterable = nullptr;
    jobject worldIterator = nullptr;
    jmethodID listGet = nullptr;
    int count = 0;
    if (!wantAllEntities) {
        DiscoverWorldPlayersListField(env, worldObj);
        if (!g_worldPlayersListField_121) {
            KillAuraClearLook121();
            ka_premotion::ClearPendingAttack(env);
            env->DeleteLocalRef(worldObj);
            env->DeleteLocalRef(selfObj);
            return;
        }
        listObj = env->GetObjectField(worldObj, g_worldPlayersListField_121);
        if (env->ExceptionCheck()) { env->ExceptionClear(); listObj = nullptr; }
        if (!listObj) {
            KillAuraClearLook121();
            ka_premotion::ClearPendingAttack(env);
            env->DeleteLocalRef(worldObj);
            env->DeleteLocalRef(selfObj);
            return;
        }
        jclass listCls = env->GetObjectClass(listObj);
        jmethodID listSize = listCls ? env->GetMethodID(listCls, "size", "()I") : nullptr;
        listGet = listCls ? env->GetMethodID(listCls, "get", "(I)Ljava/lang/Object;") : nullptr;
        if (env->ExceptionCheck()) { env->ExceptionClear(); listSize = listGet = nullptr; }
        if (listCls) env->DeleteLocalRef(listCls);
        if (!listSize || !listGet) {
            KillAuraClearLook121();
            ka_premotion::ClearPendingAttack(env);
            env->DeleteLocalRef(listObj);
            env->DeleteLocalRef(worldObj);
            env->DeleteLocalRef(selfObj);
            return;
        }
        count = env->CallIntMethod(listObj, listSize);
        if (env->ExceptionCheck()) { env->ExceptionClear(); count = 0; }
    } else {
        if (!g_kaWorldEntities_121) {
            jclass worldCls = env->GetObjectClass(worldObj);
            if (worldCls) {
                lc::EnsureMethodIDAnySig(env, worldCls, &g_kaWorldEntities_121,
                    {"method_18112", "entitiesForRendering", "getEntities"},
                    {"()Ljava/lang/Iterable;", "()Ljava/util/List;"});
                env->DeleteLocalRef(worldCls);
            }
        }
        if (g_kaWorldEntities_121 && (!g_kaIterHasNext_121 || !g_kaIterNext_121)) {
            jclass iterCls = env->FindClass("java/util/Iterator");
            if (iterCls) {
                lc::EnsureMethodID(env, iterCls, &g_kaIterHasNext_121, {"hasNext"}, "()Z");
                lc::EnsureMethodID(env, iterCls, &g_kaIterNext_121, {"next"}, "()Ljava/lang/Object;");
                env->DeleteLocalRef(iterCls);
            }
        }
        if (!g_kaWorldEntities_121 || !g_kaIterHasNext_121 || !g_kaIterNext_121) {
            SetKillAuraUnavailableReason("Missing world entity list mapping required by selected non-player target category.");
            KillAuraClearLook121();
            ka_premotion::ClearPendingAttack(env);
            env->DeleteLocalRef(worldObj);
            env->DeleteLocalRef(selfObj);
            return;
        }
        worldIterable = env->CallObjectMethod(worldObj, g_kaWorldEntities_121);
        if (env->ExceptionCheck()) { env->ExceptionClear(); worldIterable = nullptr; }
        jclass iterableCls = env->FindClass("java/lang/Iterable");
        jmethodID iterableIterator = iterableCls
            ? env->GetMethodID(iterableCls, "iterator", "()Ljava/util/Iterator;") : nullptr;
        if (env->ExceptionCheck()) { env->ExceptionClear(); iterableIterator = nullptr; }
        if (iterableCls) env->DeleteLocalRef(iterableCls);
        if (worldIterable && iterableIterator)
            worldIterator = env->CallObjectMethod(worldIterable, iterableIterator);
        if (env->ExceptionCheck()) { env->ExceptionClear(); worldIterator = nullptr; }
        if (!worldIterator) {
            if (worldIterable) env->DeleteLocalRef(worldIterable);
            KillAuraClearLook121();
            ka_premotion::ClearPendingAttack(env);
            env->DeleteLocalRef(worldObj);
            env->DeleteLocalRef(selfObj);
            return;
        }
    }

    double selfX = CallDoubleNoArgs(env, selfObj, g_getX_121);
    double selfY = CallDoubleNoArgs(env, selfObj, g_getY_121);
    double selfZ = CallDoubleNoArgs(env, selfObj, g_getZ_121);
    float clientYaw = env->CallFloatMethod(selfObj, g_getYaw_121);
    float clientPitch = env->CallFloatMethod(selfObj, g_getPitch_121);
    if (env->ExceptionCheck()) {
        env->ExceptionClear();
        clientYaw = 0.0f;
        clientPitch = 0.0f;
    }
    const float playerEyeHeight = KillAuraPlayerEyeHeight121(env, selfObj);

    double attackRange = (double)cfg.killAuraAttackRange;
    {
        LockGuard lk(g_killAuraRenderMutex_121);
        g_killAuraAttackRange_121 = (float)attackRange;
    }
    const lc::game::KillAuraScanContext scan = lc::game::BuildKillAuraScanContext(
        cfg, selfX, selfY, selfZ, clientYaw);
    lc::game::KillAuraTargetAccumulator targets;
    targets.Begin(g_killAuraRuntime.currentTarget);
    jobject bestEnt = nullptr;
    jobject curEnt = nullptr;

    auto considerCandidate = [&](jobject candidate) {
        if (!candidate) return;
        if (env->IsSameObject(candidate, selfObj) == JNI_TRUE) return;
        if (!cfg.killAuraThroughWalls) {
            jboolean visible = env->CallBooleanMethod(selfObj, g_killAuraCanSeeEntity_121, candidate);
            if (env->ExceptionCheck()) { env->ExceptionClear(); visible = JNI_FALSE; }
            if (visible != JNI_TRUE) return;
        }

        double x = CallDoubleNoArgs(env, candidate, g_getX_121);
        double y = CallDoubleNoArgs(env, candidate, g_getY_121);
        double z = CallDoubleNoArgs(env, candidate, g_getZ_121);
        double distSq = 0.0, distance = 0.0;
        float fovScore = 0.0f;
        if (!lc::game::KillAuraCandidatePosition(scan, x, y, z, distSq, distance, fovScore))
            return;

        lc::target::Facts facts = BuildTargetFacts121(
            env, selfObj, candidate, cfg.killAuraTeams, cfg.killAuraBotCheck);
        if (!lc::target::IsValid(facts, scan.policy)) return;
        const float health = facts.health;

        int hurtTime = 0;
        static jfieldID s_hurtTime = nullptr;
        if (!s_hurtTime) {
            jclass candidateCls = env->GetObjectClass(candidate);
            lc::EnsureFieldID(env, candidateCls, &s_hurtTime, {"hurtTime", "field_6235", "f_20916_"}, "I");
            if (candidateCls) env->DeleteLocalRef(candidateCls);
        }
        if (s_hurtTime) {
            hurtTime = env->GetIntField(candidate, s_hurtTime);
            if (env->ExceptionCheck()) { env->ExceptionClear(); hurtTime = 0; }
        }
        int armor = 0;
        if (!g_getArmor_121) {
            jclass candidateCls = env->GetObjectClass(candidate);
            lc::EnsureMethodID(env, candidateCls, &g_getArmor_121, {"getArmorValue", "getArmor", "method_6096"}, "()I");
            if (candidateCls) env->DeleteLocalRef(candidateCls);
        }
        if (g_getArmor_121) {
            armor = env->CallIntMethod(candidate, g_getArmor_121);
            if (env->ExceptionCheck()) { env->ExceptionClear(); armor = 0; }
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

    if (wantAllEntities) {
        for (int inspected = 0; inspected < 400; ++inspected) {
            const jboolean more = env->CallBooleanMethod(worldIterator, g_kaIterHasNext_121);
            if (env->ExceptionCheck()) { env->ExceptionClear(); break; }
            if (!more) break;
            jobject candidate = env->CallObjectMethod(worldIterator, g_kaIterNext_121);
            if (env->ExceptionCheck()) { env->ExceptionClear(); break; }
            if (!candidate) continue;
            considerCandidate(candidate);
            env->DeleteLocalRef(candidate);
        }
        if (worldIterator) env->DeleteLocalRef(worldIterator);
        if (worldIterable) env->DeleteLocalRef(worldIterable);
    } else {
        for (int i = 0; i < count; i++) {
            jobject candidate = env->CallObjectMethod(listObj, listGet, (jint)i);
            if (env->ExceptionCheck()) { env->ExceptionClear(); break; }
            if (!candidate) continue;
            considerCandidate(candidate);
            env->DeleteLocalRef(candidate);
        }
        env->DeleteLocalRef(listObj);
        listObj = nullptr;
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
            const bool targetIsPlayer = g_playerEntityClass_121 &&
                env->IsInstanceOf(chosenEnt, g_playerEntityClass_121) == JNI_TRUE;
            liveKey = KillAuraTargetKey121(env, chosenEnt, targetIsPlayer);
            liveId = KillAuraEntityId121(env, chosenEnt);
        }
        std::string previousKey;
        int previousId = -1;
        KillAuraReadLiveTarget121(&previousKey, &previousId);
        const bool targetChanged = !haveChosen ||
            liveKey != previousKey || liveId != previousId;
        if (targetChanged) {
            if (!previousKey.empty() || haveChosen)
                ka_premotion::ClearPendingAttack(env);
            ka_premotion::ResetAttackReadiness();
        }
        KillAuraSetLiveTarget121(liveKey, liveId);
        if (!haveChosen) ka_premotion::ResetAttackReadiness();
    }
    lc::game::LogKillAuraTargetAcquired(chosenName, chosenEnt != nullptr,
        [](const std::string& m) { Log(m); });
    {
        LockGuard lk(g_killAuraRenderMutex_121);
        g_killAuraRenderSnapshot_121.hasTarget = haveChosen && chosenEnt;
        g_killAuraRenderSnapshot_121.x = choice.x;
        g_killAuraRenderSnapshot_121.y = choice.y;
        g_killAuraRenderSnapshot_121.z = choice.z;
        g_killAuraRenderSnapshot_121.health = choice.health;
        g_killAuraRenderSnapshot_121.hasAimPoint = false;
        LockGuard actionLock(g_killAuraRuntime.actionMutex);
        g_killAuraRenderSnapshot_121.blocking = g_killAuraRuntime.autoBlockState.isBlocking;
        g_killAuraRenderSnapshot_121.phase = lc::game::ComputeKillAuraPhase(
            haveChosen, g_killAuraRuntime.autoBlockState.isBlocking,
            g_killAuraRuntime.Remaining(GetTickCount64()));
    }
    {
        int phaseNow = 0;
        { LockGuard lk(g_killAuraRenderMutex_121); phaseNow = g_killAuraRenderSnapshot_121.phase; }
        lc::game::LogKillAuraPhaseChange(phaseNow,
            [](const std::string& m) { Log(m); });
    }
    // Auto-block packets no longer emit from this worker thread. Inputs are
    // published to the Premotion tick gate (KillAuraPremotionTickGate), which
    // performs them once per movement tick so use-item and attack land in
    // separate server ticks.
    g_killAuraGate.Publish(cfg,
        haveChosen && chosenEnt &&
        choice.distSq <= (double)cfg.killAuraAutoBlockRange * cfg.killAuraAutoBlockRange,
        heldItem.nativeBlocking);

    if (haveChosen && chosenEnt) {
        const lc::game::KillAuraCombatStep combat = lc::game::ComputeKillAuraCombatStepEx(
            g_killAuraRuntime, cfg, true, now, selfX, selfY, selfZ, playerEyeHeight,
            clientYaw, clientPitch, choice.x, choice.y, choice.z,
            choice.distSq, attackRange, g_silentAuraMouseSens_121);
        {
            LockGuard lk(g_killAuraRenderMutex_121);
            g_killAuraRenderSnapshot_121.hasAimPoint = true;
            g_killAuraRenderSnapshot_121.aimX = combat.aimPoint.x;
            g_killAuraRenderSnapshot_121.aimY = combat.aimPoint.y;
            g_killAuraRenderSnapshot_121.aimZ = combat.aimPoint.z;
        }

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
                KillAuraClearLook121();
            } else {
                ka_premotion::SetSilentCombatAngles(false, 0.0f, 0.0f, 0.0f, false);
                ka_premotion::SetVisibleCombatAngles(true,
                    combat.desired.yaw, combat.desired.pitch, combat.desired.yaw, true);
            }

            // Tighter on-target gate for silent/legit so we don't swing off-crosshair.
            if (combat.onTarget && combat.inAttackRange) {
                const lc::game::KillAuraAttackDispatch dispatch =
                    lc::game::DispatchKillAuraAttack(g_killAuraRuntime, cfg,
                        ka_premotion::IsOperational(), GetTickCount64(),
                        [&]() { return ka_premotion::QueueAttack(env, chosenEnt); });
                if (dispatch == lc::game::KillAuraAttackDispatch::WaitingForPremotion &&
                    !g_loggedKillAuraSilentNoPremotion) {
                    g_loggedKillAuraSilentNoPremotion = true;
                    Log("KillAura: Premotion not armed yet; attacks waiting for send-queue / sendMovementPackets hook");
                }
            }
        }
    } else {
        KillAuraClearLook121();
        ka_premotion::ClearPendingAttack(env);
        KillAuraSetLiveTarget121(std::string(), -1);
    }

    if (chosenEnt) env->DeleteLocalRef(chosenEnt);
    if (listObj) env->DeleteLocalRef(listObj);
    env->DeleteLocalRef(worldObj);
    env->DeleteLocalRef(selfObj);
}

static void TryResolveWorldFieldByReflection(JNIEnv* env, jclass mcCls) {
    if (!env || !mcCls || g_worldField_121) return;

    jclass cCls = env->FindClass("java/lang/Class");
    jclass cFld = env->FindClass("java/lang/reflect/Field");
    jmethodID mGF = cCls ? env->GetMethodID(cCls, "getDeclaredFields", "()[Ljava/lang/reflect/Field;") : nullptr;
    jmethodID mFT = cFld ? env->GetMethodID(cFld, "getType", "()Ljava/lang/Class;") : nullptr;
    jmethodID mFN = cFld ? env->GetMethodID(cFld, "getName", "()Ljava/lang/String;") : nullptr;
    if (env->ExceptionCheck()) { env->ExceptionClear(); return; }
    if (!mGF || !mFT || !mFN) return;

    jobjectArray fields = (jobjectArray)env->CallObjectMethod(mcCls, mGF);
    if (!fields || env->ExceptionCheck()) { env->ExceptionClear(); return; }

    jsize fc = env->GetArrayLength(fields);
    for (int i = 0; i < fc && !g_worldField_121; i++) {
        jobject f = env->GetObjectArrayElement(fields, i);
        if (!f) continue;
        jclass ft = (jclass)env->CallObjectMethod(f, mFT);
        std::string ftn = ft ? GetClassNameFromClass(env, ft) : "";
        if (ft) env->DeleteLocalRef(ft);
        if (ftn.find("ClientLevel") == std::string::npos &&
            ftn.find("ClientWorld") == std::string::npos &&
            ftn.find("class_638") == std::string::npos) {
            env->DeleteLocalRef(f);
            continue;
        }

        jstring jfn = (jstring)env->CallObjectMethod(f, mFN);
        const char* cfn = env->GetStringUTFChars(jfn, nullptr);
        std::string fn = cfn ? cfn : "";
        if (cfn) env->ReleaseStringUTFChars(jfn, cfn);
        env->DeleteLocalRef(jfn);
        env->DeleteLocalRef(f);

        if (fn.empty()) continue;
        std::string sig = "L" + ftn + ";";
        std::replace(sig.begin(), sig.end(), '.', '/');
        g_worldField_121 = env->GetFieldID(mcCls, fn.c_str(), sig.c_str());
        if (env->ExceptionCheck()) { env->ExceptionClear(); g_worldField_121 = nullptr; }
        else Log("Found world field via reflection: " + fn + " type=" + ftn);
    }
    env->DeleteLocalRef(fields);
}

static void DiscoverWorldPlayersListField(JNIEnv* env, jobject worldObj) {
    if (!worldObj || g_worldPlayersListField_121) return;

    jclass worldCls = env->GetObjectClass(worldObj);
    if (!worldCls) return;

    // Fast path: try known 1.21 names first (Mojmap: players, Yarn: field_24730)
    const char* knownNames[] = { "players", "field_24730", "field_44861", "f_104595_", nullptr };
    const char* knownSigs[] = {
        "Ljava/util/List;",
        "Ljava/util/Collection;",
        "Lit/unimi/dsi/fastutil/objects/ObjectArrayList;",
        "Lit/unimi/dsi/fastutil/objects/ObjectList;",
        nullptr
    };
    for (int i = 0; knownNames[i]; i++) {
        for (int si = 0; knownSigs[si]; si++) {
            jfieldID fid = env->GetFieldID(worldCls, knownNames[i], knownSigs[si]);
            if (env->ExceptionCheck()) { env->ExceptionClear(); fid = nullptr; }
            if (fid) {
                g_worldPlayersListField_121 = fid;
                Log("Discovered world players list field (fast-path): " + std::string(knownNames[i]) + " " + knownSigs[si]);
                env->DeleteLocalRef(worldCls);
                return;
            }
        }
    }

    // Use reflection once to find a List field that contains PlayerEntity.
    jclass cClass = env->FindClass("java/lang/Class");
    jmethodID mGetFields = cClass ? env->GetMethodID(cClass, "getDeclaredFields", "()[Ljava/lang/reflect/Field;") : nullptr;
    if (env->ExceptionCheck()) { env->ExceptionClear(); mGetFields = nullptr; }
    if (!mGetFields) { if (cClass) env->DeleteLocalRef(cClass); env->DeleteLocalRef(worldCls); return; }

    jclass cField = env->FindClass("java/lang/reflect/Field");
    jmethodID mFType = cField ? env->GetMethodID(cField, "getType", "()Ljava/lang/Class;") : nullptr;
    jmethodID mFName = cField ? env->GetMethodID(cField, "getName", "()Ljava/lang/String;") : nullptr;
    jmethodID mFMod  = cField ? env->GetMethodID(cField, "getModifiers", "()I") : nullptr;
    if (env->ExceptionCheck()) { env->ExceptionClear(); mFType = mFName = mFMod = nullptr; }

    jclass cMod = env->FindClass("java/lang/reflect/Modifier");
    jmethodID mIsStatic = cMod ? env->GetStaticMethodID(cMod, "isStatic", "(I)Z") : nullptr;
    if (env->ExceptionCheck()) { env->ExceptionClear(); mIsStatic = nullptr; }

    jclass collectionClass = env->FindClass("java/util/Collection");
    jmethodID mToArray = collectionClass ? env->GetMethodID(collectionClass, "toArray", "()[Ljava/lang/Object;") : nullptr;
    if (env->ExceptionCheck()) { env->ExceptionClear(); mToArray = nullptr; }

    jobjectArray fields = (jobjectArray)env->CallObjectMethod(worldCls, mGetFields);
    if (env->ExceptionCheck() || !fields) {
        env->ExceptionClear();
        if (collectionClass) env->DeleteLocalRef(collectionClass);
        if (cMod) env->DeleteLocalRef(cMod);
        if (cField) env->DeleteLocalRef(cField);
        if (cClass) env->DeleteLocalRef(cClass);
        env->DeleteLocalRef(worldCls);
        return;
    }

    jsize fc = env->GetArrayLength(fields);
    for (int i = 0; i < fc; i++) {
        jobject fld = env->GetObjectArrayElement(fields, i);
        if (!fld) continue;
        jint mod = mFMod ? env->CallIntMethod(fld, mFMod) : 0;
        if (mIsStatic && env->CallStaticBooleanMethod(cMod, mIsStatic, mod)) { env->DeleteLocalRef(fld); continue; }
        jclass ft = mFType ? (jclass)env->CallObjectMethod(fld, mFType) : nullptr;
        if (env->ExceptionCheck()) { env->ExceptionClear(); ft = nullptr; }
        if (!ft) { env->DeleteLocalRef(fld); continue; }
        bool isCollection = (collectionClass && env->IsAssignableFrom(ft, collectionClass));
        if (env->ExceptionCheck()) { env->ExceptionClear(); isCollection = false; }
        if (!isCollection) { env->DeleteLocalRef(ft); env->DeleteLocalRef(fld); continue; }

        // Get field name
        jstring jfn = mFName ? (jstring)env->CallObjectMethod(fld, mFName) : nullptr;
        if (env->ExceptionCheck() || !jfn) { env->ExceptionClear(); env->DeleteLocalRef(ft); env->DeleteLocalRef(fld); continue; }
        const char* cfn = env->GetStringUTFChars(jfn, nullptr);
        std::string fn = cfn ? cfn : "";
        if (cfn) env->ReleaseStringUTFChars(jfn, cfn);
        env->DeleteLocalRef(jfn);

        // Resolve jfieldID using declared type descriptor first, then interface descriptors.
        std::string ftName = GetClassNameFromClass(env, ft);
        std::string exactSig;
        if (!ftName.empty()) {
            exactSig = "L" + ftName + ";";
            for (char& ch : exactSig) if (ch == '.') ch = '/';
        }
        jfieldID fid = nullptr;
        if (!exactSig.empty()) {
            fid = env->GetFieldID(worldCls, fn.c_str(), exactSig.c_str());
            if (env->ExceptionCheck()) { env->ExceptionClear(); fid = nullptr; }
        }
        if (!fid) {
            fid = env->GetFieldID(worldCls, fn.c_str(), "Ljava/util/List;");
            if (env->ExceptionCheck()) { env->ExceptionClear(); fid = nullptr; }
        }
        if (!fid) {
            fid = env->GetFieldID(worldCls, fn.c_str(), "Ljava/util/Collection;");
            if (env->ExceptionCheck()) { env->ExceptionClear(); fid = nullptr; }
        }

        if (env->ExceptionCheck()) { env->ExceptionClear(); fid = nullptr; }
        if (fid) {
            jobject listObj = env->GetObjectField(worldObj, fid);
            if (!env->ExceptionCheck() && listObj) {
                bool looksLikePlayer = false;
                if (collectionClass && mToArray && env->IsInstanceOf(listObj, collectionClass) == JNI_TRUE) {
                    jobjectArray arr = (jobjectArray)env->CallObjectMethod(listObj, mToArray);
                    if (!env->ExceptionCheck() && arr) {
                        jsize sz = env->GetArrayLength(arr);
                        int sampleCount = (int)(sz > 3 ? 3 : sz);
                        for (int si = 0; si < sampleCount && !looksLikePlayer; si++) {
                            jobject sample = env->GetObjectArrayElement(arr, si);
                            if (!sample) continue;
                            if (g_playerEntityClass_121) {
                                looksLikePlayer = (env->IsInstanceOf(sample, g_playerEntityClass_121) == JNI_TRUE);
                                if (env->ExceptionCheck()) { env->ExceptionClear(); looksLikePlayer = false; }
                            }
                            if (!looksLikePlayer) {
                                jclass sampleCls = env->GetObjectClass(sample);
                                std::string sampleType = sampleCls ? GetClassNameFromClass(env, sampleCls) : "";
                                if (sampleCls) env->DeleteLocalRef(sampleCls);
                                looksLikePlayer =
                                    sampleType.find("Player") != std::string::npos ||
                                    sampleType.find("class_1657") != std::string::npos ||
                                    sampleType.find("class_742") != std::string::npos ||
                                    sampleType.find("class_746") != std::string::npos;
                            }
                            env->DeleteLocalRef(sample);
                        }
                    }
                    if (arr) env->DeleteLocalRef(arr);
                    if (env->ExceptionCheck()) env->ExceptionClear();
                }

                if (looksLikePlayer) {
                    g_worldPlayersListField_121 = fid;
                    Log("Discovered world players list field: " + fn + (exactSig.empty() ? "" : (" " + exactSig)));
                    env->DeleteLocalRef(listObj);
                    env->DeleteLocalRef(ft);
                    env->DeleteLocalRef(fld);
                    break;
                }
                env->DeleteLocalRef(listObj);
            } else {
                env->ExceptionClear();
            }
        }

        env->DeleteLocalRef(ft);
        env->DeleteLocalRef(fld);
        if (g_worldPlayersListField_121) break;
    }

    env->DeleteLocalRef(fields);
    if (collectionClass) env->DeleteLocalRef(collectionClass);
    if (cMod) env->DeleteLocalRef(cMod);
    if (cField) env->DeleteLocalRef(cField);
    if (cClass) env->DeleteLocalRef(cClass);
    env->DeleteLocalRef(worldCls);
}

void EnsureEntityMethods(JNIEnv* env, jobject entObj) {
    if (!env || !entObj || !g_entityMappingProbeGate121.Begin(CurrentMappingGeneration121())) return;
    jclass entCls = env->GetObjectClass(entObj);
    if (entCls) {
        if (!g_getX_121) {
            g_getX_121 = env->GetMethodID(entCls, "getX", "()D");
            if (env->ExceptionCheck()) { env->ExceptionClear(); g_getX_121 = nullptr; }
            if (!g_getX_121) {
                g_getX_121 = env->GetMethodID(entCls, "method_23317", "()D");
                if (env->ExceptionCheck()) { env->ExceptionClear(); g_getX_121 = nullptr; }
            }
        }
        if (!g_getY_121) {
            g_getY_121 = env->GetMethodID(entCls, "getY", "()D");
            if (env->ExceptionCheck()) { env->ExceptionClear(); g_getY_121 = nullptr; }
            if (!g_getY_121) {
                g_getY_121 = env->GetMethodID(entCls, "method_23318", "()D");
                if (env->ExceptionCheck()) { env->ExceptionClear(); g_getY_121 = nullptr; }
            }
        }
        if (!g_getZ_121) {
            g_getZ_121 = env->GetMethodID(entCls, "getZ", "()D");
            if (env->ExceptionCheck()) { env->ExceptionClear(); g_getZ_121 = nullptr; }
            if (!g_getZ_121) {
                g_getZ_121 = env->GetMethodID(entCls, "method_23321", "()D");
                if (env->ExceptionCheck()) { env->ExceptionClear(); g_getZ_121 = nullptr; }
            }
        }
        lc::EnsureMethodID(env, entCls, &g_getYaw_121, {"getYRot", "getYaw", "method_36454", "method_5669"}, "()F");
        lc::EnsureMethodID(env, entCls, &g_getPitch_121, {"getXRot", "getPitch", "method_36455", "method_5667"}, "()F");
        lc::EnsureMethodID(env, entCls, &g_getHealth_121, {"method_6032", "getHealth"}, "()F");
        lc::EnsureMethodID(env, entCls, &g_isOnGround_121, {"onGround", "isOnGround", "method_24828"}, "()Z");
        lc::EnsureMethodID(env, entCls, &g_getAbsorptionAmount_121, {"method_6067", "getAbsorptionAmount"}, "()F");
        lc::EnsureFieldID(env, entCls, &g_hurtTimeField_121, {"field_6235", "hurtTime", "f_20916_"}, "I");
        lc::EnsureFieldID(env, entCls, &g_tickCountField_121, {"field_6012", "f_19797_", "tickCount", "age"}, "I");
        lc::EnsureMethodIDAnySig(env, entCls, &g_getName_121,
            {"getName", "getDisplayName", "method_5477"}, {"()Lnet/minecraft/network/chat/Component;", "()Lnet/minecraft/class_2561;"});
        lc::EnsureMethodID(env, entCls, &g_setCustomNameVisible_121, {"setCustomNameVisible", "method_5880"}, "(Z)V");
        lc::EnsureMethodID(env, entCls, &g_isCustomNameVisible_121, {"isCustomNameVisible", "method_5807"}, "()Z");
        lc::EnsureMethodID(env, entCls, &g_shouldRenderName_121, {"shouldRenderName", "method_5733"}, "()Z");
        // Scoreboard team keys are the score holder's name, not a display name.
        // 26.x Mojmap: getScoreboardName; 1.21.x Yarn: getNameForScoreboard; intermediary: method_5820.
        lc::EnsureMethodID(env, entCls, &g_getScoreboardName_121,
            {"getScoreboardName", "getNameForScoreboard", "method_5820"}, "()Ljava/lang/String;");
        lc::EnsureMethodID(env, entCls, &g_getArmor_121, {"getArmorValue", "getArmor", "method_6096"}, "()I");
        if (!g_entityPosField_121) {
            // Mojmap: pos, Yarn: field_5979
            lc::EnsureFieldIDAnySig(env, entCls, &g_entityPosField_121,
                {"pos", "position", "field_5979", "f_19854_"},
                {"Lnet/minecraft/world/phys/Vec3;", "Lnet/minecraft/class_243;", "Lnet/minecraft/util/math/Vec3d;"});
        }
        // Previous-tick position for smooth render interpolation (Yarn-first, then Mojmap).
        lc::EnsureFieldID(env, entCls, &g_prevX_121, {"prevX", "lastX", "field_6014", "xo"}, "D");
        lc::EnsureFieldID(env, entCls, &g_prevY_121, {"prevY", "lastY", "field_6036", "yo"}, "D");
        lc::EnsureFieldID(env, entCls, &g_prevZ_121, {"prevZ", "lastZ", "field_5969", "zo"}, "D");
        lc::EnsureMethodIDAnySig(env, entCls, &g_getMainHandStack_121,
            {"getMainHandItem", "getMainHandStack", "method_6047"}, {"()Lnet/minecraft/world/item/ItemStack;", "()Lnet/minecraft/class_1799;"});
        
        if (!g_itemStackClass_121) {
            const char* names[] = { "net.minecraft.world.item.ItemStack", "net.minecraft.class_1799", nullptr };
            jclass c = nullptr;
            for (int i = 0; names[i] && !c; i++) {
                if (g_gameClassLoader) c = LoadClassWithLoader(env, g_gameClassLoader, names[i]);
                if (!c) {
                    std::string alt = names[i]; std::replace(alt.begin(), alt.end(), '.', '/');
                    c = env->FindClass(alt.c_str());
                    if (env->ExceptionCheck()) { env->ExceptionClear(); c = nullptr; }
                }
            }
            if (c) { 
                g_itemStackClass_121 = (jclass)env->NewGlobalRef(c); 
                env->DeleteLocalRef(c); 
                
                lc::EnsureMethodIDAnySig(env, g_itemStackClass_121, &g_itemStackGetName_121,
                    {"getHoverName", "getName", "method_7964"}, {"()Lnet/minecraft/network/chat/Component;", "()Lnet/minecraft/class_2561;"});
                
                lc::EnsureMethodID(env, g_itemStackClass_121, &g_itemStackGetDamage_121, {"getDamageValue", "getDamage", "method_7919"}, "()I");

                lc::EnsureMethodID(env, g_itemStackClass_121, &g_itemStackGetMaxDamage_121, {"getMaxDamage", "method_7936"}, "()I");
            }
        }

        // Prep stable-name fallback caches (GameProfile) using this entity object.
        EnsureGameProfileCaches(env, entObj);
        env->DeleteLocalRef(entCls);
    }
}

static std::string GetScoreboardHolderName(JNIEnv* env, jobject entityObj) {
    if (!env || !entityObj || !g_getScoreboardName_121) return "";
    jstring js = (jstring)env->CallObjectMethod(entityObj, g_getScoreboardName_121);
    if (env->ExceptionCheck() || !js) { env->ExceptionClear(); return ""; }
    std::string name = lc::Utf8FromJString(env, js);
    env->DeleteLocalRef(js);
    return name;
}

static bool AreNametagSuppressionCoreMappingsReady121() {
    return g_worldGetScoreboard_121
        && g_scoreboardGetTeam_121
        && g_scoreboardAddTeam_121
        && g_scoreboardAddHolderToTeam_121
        && g_teamSetNameTagVisibilityRule_121
        && g_visibilityRuleNever_121;
}

static bool AreNametagSuppressionRestoreMappingsReady121() {
    return g_scoreboardGetTeam_121
        && g_scoreboardRemoveTeam_121
        && g_scoreboardGetHolderTeam_121
        && g_scoreboardRemoveHolderFromTeam_121
        && g_abstractTeamGetName_121
        && g_teamGetNameTagVisibilityRule_121;
}

static void LogNametagSuppressionMissingMappings121(JNIEnv* env, jobject worldObj) {
    DWORD now = GetTickCount();
    static DWORD s_lastLogMs = 0;
    if (now - s_lastLogMs < 8000) return;
    s_lastLogMs = now;

    std::vector<std::string> missingCore;
    if (!g_worldGetScoreboard_121) missingCore.push_back("World.getScoreboard()");
    if (!g_scoreboardGetTeam_121) missingCore.push_back("Scoreboard.getTeam(String)");
    if (!g_scoreboardAddTeam_121) missingCore.push_back("Scoreboard.addTeam(String)");
    if (!g_scoreboardAddHolderToTeam_121) missingCore.push_back("Scoreboard.addScoreHolderToTeam(String,Team)");
    if (!g_teamSetNameTagVisibilityRule_121) missingCore.push_back("Team.setNameTagVisibilityRule(VisibilityRule)");
    if (!g_visibilityRuleNever_121) missingCore.push_back("VisibilityRule.NEVER");

    std::vector<std::string> missingRestore;
    if (!g_scoreboardGetHolderTeam_121) missingRestore.push_back("Scoreboard.getScoreHolderTeam(String)");
    if (!g_abstractTeamGetName_121) missingRestore.push_back("AbstractTeam.getName()");
    if (!g_teamGetNameTagVisibilityRule_121) missingRestore.push_back("Team.getNameTagVisibilityRule()");
    if (!g_scoreboardClearTeam_121) missingRestore.push_back("Scoreboard.clearTeam(String)");
    if (!g_scoreboardRemoveHolderFromTeam_121) missingRestore.push_back("Scoreboard.removePlayerFromTeam(String, Team)");
    if (!g_scoreboardRemoveTeam_121) missingRestore.push_back("Scoreboard.removeTeam(Team)");

    auto Join = [](const std::vector<std::string>& parts) -> std::string {
        if (parts.empty()) return "none";
        std::string out = parts[0];
        for (size_t i = 1; i < parts.size(); ++i) out += ", " + parts[i];
        return out;
    };

    std::string worldClass = "?";
    if (env && worldObj) {
        jclass wc = env->GetObjectClass(worldObj);
        if (!env->ExceptionCheck() && wc) {
            worldClass = GetClassNameFromClass(env, wc);
            env->DeleteLocalRef(wc);
        } else {
            env->ExceptionClear();
        }
    }
    std::string scoreboardClass = g_scoreboardClass_121 ? GetClassNameFromClass(env, g_scoreboardClass_121) : "?";
    std::string teamClass = g_teamClass_121 ? GetClassNameFromClass(env, g_teamClass_121) : "?";

    Log("NametagHideVanilla unresolved mappings: core=[" + Join(missingCore)
        + "] restore=[" + Join(missingRestore)
        + "] worldClass=" + worldClass
        + " scoreboardClass=" + scoreboardClass
        + " teamClass=" + teamClass);
}

static void ResetNametagSuppressionCaches121(JNIEnv* env, const char* reason) {
    // Restore the scoreboard we mutated before dropping the bookkeeping. This
    // matters when the world wrapper changes while the underlying scoreboard
    // survives, or when the player leaves during a world transition.
    if (env && g_nametagSuppressionScoreboard_121) {
        RestoreVanillaNametagSuppression121(env, g_nametagSuppressionScoreboard_121);
    }
    if (g_nametagSuppressionScoreboard_121 && env) {
        env->DeleteGlobalRef(g_nametagSuppressionScoreboard_121);
    }
    g_nametagSuppressionScoreboard_121 = nullptr;

    if (g_lastNametagSuppressionWorld_121 && env) {
        env->DeleteGlobalRef(g_lastNametagSuppressionWorld_121);
        g_lastNametagSuppressionWorld_121 = nullptr;
    }

    if (g_visibilityRuleNever_121 && env) {
        env->DeleteGlobalRef(g_visibilityRuleNever_121);
        g_visibilityRuleNever_121 = nullptr;
    }

    if (g_scoreboardClass_121 && env) {
        env->DeleteGlobalRef(g_scoreboardClass_121);
        g_scoreboardClass_121 = nullptr;
    }
    if (g_teamClass_121 && env) {
        env->DeleteGlobalRef(g_teamClass_121);
        g_teamClass_121 = nullptr;
    }
    if (g_abstractTeamClass_121 && env) {
        env->DeleteGlobalRef(g_abstractTeamClass_121);
        g_abstractTeamClass_121 = nullptr;
    }
    if (g_visibilityRuleClass_121 && env) {
        env->DeleteGlobalRef(g_visibilityRuleClass_121);
        g_visibilityRuleClass_121 = nullptr;
    }

    g_worldGetScoreboard_121 = nullptr;
    g_scoreboardGetTeam_121 = nullptr;
    g_scoreboardAddTeam_121 = nullptr;
    g_scoreboardRemoveTeam_121 = nullptr;
    g_scoreboardAddHolderToTeam_121 = nullptr;
    g_scoreboardGetHolderTeam_121 = nullptr;
    g_scoreboardClearTeam_121 = nullptr;
    g_scoreboardRemoveHolderFromTeam_121 = nullptr;
    g_abstractTeamGetName_121 = nullptr;
    g_teamSetNameTagVisibilityRule_121 = nullptr;
    g_teamGetNameTagVisibilityRule_121 = nullptr;
    g_worldPlayersListField_121 = nullptr;

    for (auto& entry : g_modifiedTeamVisibility_121) {
        if (entry.second && env) env->DeleteGlobalRef(entry.second);
    }
    g_modifiedTeamVisibility_121.clear();
    g_lcHideTagsMembers_121.clear();
    g_nametagSuppressionActive_121 = false;
    g_loggedNametagSuppressionUnavailable_121 = false;
    g_loggedNametagRestoreUnavailable_121 = false;
    g_nextNametagSuppressionResolveRetryMs_121 = 0;
    g_nametagSuppressionResolveRetryCount_121 = 0;
    ResetDisplayHealthRuntimeState121();
    g_renderWorldEpoch121.fetch_add(1, std::memory_order_acq_rel);
    lc::render_frame::SetCaptureContext(0, false);

    if (reason && *reason) {
        Log(std::string("NametagHideVanilla: reset suppression caches (") + reason + ").");
    }
}

static bool TrackSuppressionWorldContext121(JNIEnv* env, jobject worldObj) {
    if (!env || !worldObj) return false;
    if (InterlockedExchange(&g_nametagSuppressionWorldResetPending_121, 0) != 0 &&
        g_lastNametagSuppressionWorld_121) {
        env->DeleteGlobalRef(g_lastNametagSuppressionWorld_121);
        g_lastNametagSuppressionWorld_121 = nullptr;
    }
    if (!g_lastNametagSuppressionWorld_121) {
        g_lastNametagSuppressionWorld_121 = env->NewGlobalRef(worldObj);
        return false;
    }

    bool changed = (env->IsSameObject(worldObj, g_lastNametagSuppressionWorld_121) == JNI_FALSE);
    if (env->ExceptionCheck()) {
        env->ExceptionClear();
        changed = false;
    }
    if (changed) {
        ResetNametagSuppressionCaches121(env, "world-context-changed");
        ScheduleWorldTransition(env, "world-context-changed");
        InterlockedExchange(&g_nametagSuppressionWorldResetPending_121, 0);
        if (g_lastNametagSuppressionWorld_121) {
            env->DeleteGlobalRef(g_lastNametagSuppressionWorld_121);
        }
        g_lastNametagSuppressionWorld_121 = env->NewGlobalRef(worldObj);
    }
    return changed;
}

static bool EnsureNametagSuppressionTeamMappings121(JNIEnv* env, jobject worldObj) {
    if (!env || !worldObj) return false;

    if (!g_scoreboardClass_121) {
        const char* names[] = { "net.minecraft.world.scores.Scoreboard", "net.minecraft.scoreboard.Scoreboard", "net.minecraft.class_269", "eyg", nullptr };
        jclass c = nullptr;
        for (int i = 0; names[i] && !c; i++) {
            if (g_gameClassLoader) c = LoadClassWithLoader(env, g_gameClassLoader, names[i]);
            if (!c) {
                std::string alt = names[i];
                std::replace(alt.begin(), alt.end(), '.', '/');
                c = env->FindClass(alt.c_str());
                if (env->ExceptionCheck()) { env->ExceptionClear(); c = nullptr; }
            }
        }
        if (c) {
            g_scoreboardClass_121 = (jclass)env->NewGlobalRef(c);
            env->DeleteLocalRef(c);
        }
    }
    if (!g_teamClass_121) {
        const char* names[] = { "net.minecraft.world.scores.PlayerTeam", "net.minecraft.world.scores.Team", "net.minecraft.scoreboard.Team", "net.minecraft.class_268", "eyb", nullptr };
        jclass c = nullptr;
        for (int i = 0; names[i] && !c; i++) {
            if (g_gameClassLoader) c = LoadClassWithLoader(env, g_gameClassLoader, names[i]);
            if (!c) {
                std::string alt = names[i];
                std::replace(alt.begin(), alt.end(), '.', '/');
                c = env->FindClass(alt.c_str());
                if (env->ExceptionCheck()) { env->ExceptionClear(); c = nullptr; }
            }
        }
        if (c) {
            g_teamClass_121 = (jclass)env->NewGlobalRef(c);
            env->DeleteLocalRef(c);
        }
    }
    if (!g_abstractTeamClass_121) {
        const char* names[] = { "net.minecraft.world.scores.Team", "net.minecraft.scoreboard.AbstractTeam", "net.minecraft.class_270", "eyi", nullptr };
        jclass c = nullptr;
        for (int i = 0; names[i] && !c; i++) {
            if (g_gameClassLoader) c = LoadClassWithLoader(env, g_gameClassLoader, names[i]);
            if (!c) {
                std::string alt = names[i];
                std::replace(alt.begin(), alt.end(), '.', '/');
                c = env->FindClass(alt.c_str());
                if (env->ExceptionCheck()) { env->ExceptionClear(); c = nullptr; }
            }
        }
        if (c) {
            g_abstractTeamClass_121 = (jclass)env->NewGlobalRef(c);
            env->DeleteLocalRef(c);
        }
    }
    if (!g_visibilityRuleClass_121) {
        const char* names[] = {
            "net.minecraft.world.scores.Team$Visibility",
            "net.minecraft.scoreboard.AbstractTeam$VisibilityRule",
            "net.minecraft.class_270$class_272",
            "eyi$b",
            nullptr
        };
        jclass c = nullptr;
        for (int i = 0; names[i] && !c; i++) {
            if (g_gameClassLoader) c = LoadClassWithLoader(env, g_gameClassLoader, names[i]);
            if (!c) {
                std::string alt = names[i];
                std::replace(alt.begin(), alt.end(), '.', '/');
                c = env->FindClass(alt.c_str());
                if (env->ExceptionCheck()) { env->ExceptionClear(); c = nullptr; }
            }
        }
        if (c) {
            g_visibilityRuleClass_121 = (jclass)env->NewGlobalRef(c);
            env->DeleteLocalRef(c);
        }
    }

    if (!g_worldGetScoreboard_121) {
        jclass worldCls = env->GetObjectClass(worldObj);
        if (worldCls && !env->ExceptionCheck()) {
            lc::EnsureMethodIDAnySig(env, worldCls, &g_worldGetScoreboard_121,
                {"getScoreboard", "method_8428", "M"}, {"()Lnet/minecraft/world/scores/Scoreboard;", "()Lnet/minecraft/scoreboard/Scoreboard;", "()Lnet/minecraft/class_269;"});
            env->DeleteLocalRef(worldCls);
        } else {
            env->ExceptionClear();
        }
    }

    if (g_scoreboardClass_121) {
        lc::EnsureMethodIDAnySig(env, g_scoreboardClass_121, &g_scoreboardGetTeam_121,
            {"getPlayerTeam", "getTeam", "method_1153", "b"}, {"(Ljava/lang/String;)Lnet/minecraft/world/scores/PlayerTeam;", "(Ljava/lang/String;)Lnet/minecraft/world/scores/Team;", "(Ljava/lang/String;)Lnet/minecraft/scoreboard/Team;", "(Ljava/lang/String;)Lnet/minecraft/class_268;"});
        lc::EnsureMethodIDAnySig(env, g_scoreboardClass_121, &g_scoreboardAddTeam_121,
            {"addPlayerTeam", "addTeam", "method_1171", "c"}, {"(Ljava/lang/String;)Lnet/minecraft/world/scores/PlayerTeam;", "(Ljava/lang/String;)Lnet/minecraft/world/scores/Team;", "(Ljava/lang/String;)Lnet/minecraft/scoreboard/Team;", "(Ljava/lang/String;)Lnet/minecraft/class_268;"});
        lc::EnsureMethodIDAnySig(env, g_scoreboardClass_121, &g_scoreboardRemoveTeam_121,
            {"removePlayerTeam", "removeTeam", "method_1191", "d"}, {"(Lnet/minecraft/world/scores/PlayerTeam;)V", "(Lnet/minecraft/world/scores/Team;)V", "(Lnet/minecraft/scoreboard/Team;)V", "(Lnet/minecraft/class_268;)V"});
        lc::EnsureMethodIDAnySig(env, g_scoreboardClass_121, &g_scoreboardAddHolderToTeam_121,
            {"addPlayerToTeam", "addScoreHolderToTeam", "method_1172", "a"}, {"(Ljava/lang/String;Lnet/minecraft/world/scores/PlayerTeam;)Z", "(Ljava/lang/String;Lnet/minecraft/world/scores/Team;)Z", "(Ljava/lang/String;Lnet/minecraft/scoreboard/Team;)Z", "(Ljava/lang/String;Lnet/minecraft/class_268;)Z"});
        lc::EnsureMethodIDAnySig(env, g_scoreboardClass_121, &g_scoreboardGetHolderTeam_121,
            {"getPlayersTeam", "getScoreHolderTeam", "method_1164", "e"}, {"(Ljava/lang/String;)Lnet/minecraft/world/scores/PlayerTeam;", "(Ljava/lang/String;)Lnet/minecraft/world/scores/Team;", "(Ljava/lang/String;)Lnet/minecraft/scoreboard/Team;", "(Ljava/lang/String;)Lnet/minecraft/class_268;"});
        lc::EnsureMethodIDAnySig(env, g_scoreboardClass_121, &g_scoreboardClearTeam_121,
            {"removePlayerFromTeam", "clearTeam", "method_1195", "d"}, {"(Ljava/lang/String;)Z"});
        lc::EnsureMethodIDAnySig(env, g_scoreboardClass_121, &g_scoreboardRemoveHolderFromTeam_121,
            {"removePlayerFromTeam", "removeScoreHolderFromTeam", "method_1157", "b"},
            {"(Ljava/lang/String;Lnet/minecraft/world/scores/PlayerTeam;)V",
             "(Ljava/lang/String;Lnet/minecraft/world/scores/Team;)V",
             "(Ljava/lang/String;Lnet/minecraft/scoreboard/PlayerTeam;)V",
             "(Ljava/lang/String;Lnet/minecraft/scoreboard/Team;)V",
             "(Ljava/lang/String;Lnet/minecraft/class_268;)V"});
    }

    if (g_abstractTeamClass_121 && !g_abstractTeamGetName_121) {
        lc::EnsureMethodID(env, g_abstractTeamClass_121, &g_abstractTeamGetName_121, {"getName", "method_1197", "b"}, "()Ljava/lang/String;");
    }

    if (g_teamClass_121 && !g_teamSetNameTagVisibilityRule_121) {
        lc::EnsureMethodIDAnySig(env, g_teamClass_121, &g_teamSetNameTagVisibilityRule_121,
            {"setNameTagVisibility", "setNameTagVisibilityRule", "method_1149", "a"}, {"(Lnet/minecraft/world/scores/Team$Visibility;)V", "(Lnet/minecraft/scoreboard/AbstractTeam$VisibilityRule;)V", "(Lnet/minecraft/class_270$class_272;)V"});
    }

    if (g_teamClass_121 && !g_teamGetNameTagVisibilityRule_121) {
        lc::EnsureMethodIDAnySig(env, g_teamClass_121, &g_teamGetNameTagVisibilityRule_121,
            {"getNameTagVisibility", "getNameTagVisibilityRule", "method_1148", "b"}, {"()Lnet/minecraft/world/scores/Team$Visibility;", "()Lnet/minecraft/scoreboard/AbstractTeam$VisibilityRule;", "()Lnet/minecraft/class_270$class_272;"});
    }

    if (g_visibilityRuleClass_121 && !g_visibilityRuleNever_121) {
        const char* sigs[] = {
            "Lnet/minecraft/world/scores/Team$Visibility;",
            "Lnet/minecraft/scoreboard/AbstractTeam$VisibilityRule;",
            "Lnet/minecraft/class_270$class_272;",
            nullptr
        };
        jfieldID neverField = nullptr;
        for (int si = 0; sigs[si] && !neverField; si++) {
            neverField = env->GetStaticFieldID(g_visibilityRuleClass_121, "NEVER", sigs[si]);
            if (env->ExceptionCheck()) { env->ExceptionClear(); neverField = nullptr; }
        }
        if (neverField) {
            jobject neverObj = env->GetStaticObjectField(g_visibilityRuleClass_121, neverField);
            if (env->ExceptionCheck()) { env->ExceptionClear(); neverObj = nullptr; }
            if (neverObj) {
                g_visibilityRuleNever_121 = env->NewGlobalRef(neverObj);
                env->DeleteLocalRef(neverObj);
            }
        }

        if (!g_visibilityRuleNever_121) {
            const char* valueSigs[] = {
                "()[Lnet/minecraft/world/scores/Team$Visibility;",
                "()[Lnet/minecraft/scoreboard/AbstractTeam$VisibilityRule;",
                "()[Lnet/minecraft/class_270$class_272;",
                nullptr
            };
            jmethodID valuesMid = nullptr;
            for (int si = 0; valueSigs[si] && !valuesMid; si++) {
                valuesMid = env->GetStaticMethodID(g_visibilityRuleClass_121, "values", valueSigs[si]);
                if (env->ExceptionCheck()) { env->ExceptionClear(); valuesMid = nullptr; }
            }
            if (valuesMid) {
                jobjectArray vals = (jobjectArray)env->CallStaticObjectMethod(g_visibilityRuleClass_121, valuesMid);
                if (env->ExceptionCheck()) { env->ExceptionClear(); vals = nullptr; }
                if (vals) {
                    jsize len = env->GetArrayLength(vals);
                    if (len > 1) {
                        jobject neverObj = env->GetObjectArrayElement(vals, 1);
                        if (neverObj) {
                            g_visibilityRuleNever_121 = env->NewGlobalRef(neverObj);
                            env->DeleteLocalRef(neverObj);
                        }
                    }
                    env->DeleteLocalRef(vals);
                }
            }
        }
    }

    bool coreReady = AreNametagSuppressionCoreMappingsReady121();
    if (!coreReady) {
        LogNametagSuppressionMissingMappings121(env, worldObj);
    }
    return coreReady;
}

static jobject GetScoreboard121(JNIEnv* env, jobject worldObj) {
    if (!env || !worldObj || !g_worldGetScoreboard_121) return nullptr;
    jobject scoreboardObj = env->CallObjectMethod(worldObj, g_worldGetScoreboard_121);
    if (env->ExceptionCheck()) { env->ExceptionClear(); scoreboardObj = nullptr; }
    return scoreboardObj;
}

static jobject EnsureNametagHideTeam121(JNIEnv* env, jobject scoreboardObj) {
    if (!env || !scoreboardObj || !g_scoreboardGetTeam_121 || !g_scoreboardAddTeam_121) return nullptr;

    static const char* kHideTeamName = "lc_hide_tags";
    jstring jTeamName = env->NewStringUTF(kHideTeamName);
    if (!jTeamName) return nullptr;

    jobject teamObj = env->CallObjectMethod(scoreboardObj, g_scoreboardGetTeam_121, jTeamName);
    if (env->ExceptionCheck()) { env->ExceptionClear(); teamObj = nullptr; }
    if (!teamObj) {
        teamObj = env->CallObjectMethod(scoreboardObj, g_scoreboardAddTeam_121, jTeamName);
        if (env->ExceptionCheck()) { env->ExceptionClear(); teamObj = nullptr; }
    }

    if (teamObj && g_teamSetNameTagVisibilityRule_121 && g_visibilityRuleNever_121) {
        env->CallVoidMethod(teamObj, g_teamSetNameTagVisibilityRule_121, g_visibilityRuleNever_121);
        if (env->ExceptionCheck()) { env->ExceptionClear(); }
    }

    env->DeleteLocalRef(jTeamName);
    return teamObj;
}

static bool ApplyVanillaNametagSuppression121(JNIEnv* env, jobject scoreboardObj, jobject hideTeamObj, const std::string& playerName) {
    if (!env || !scoreboardObj || playerName.empty()) return false;

    jstring jPlayerName = env->NewStringUTF(playerName.c_str());
    if (!jPlayerName) return false;

    // Check if the player is already on a scoreboard team.
    jobject currentTeamObj = nullptr;
    if (g_scoreboardGetHolderTeam_121) {
        currentTeamObj = env->CallObjectMethod(scoreboardObj, g_scoreboardGetHolderTeam_121, jPlayerName);
        if (env->ExceptionCheck()) {
            env->ExceptionClear(); env->DeleteLocalRef(jPlayerName); return false;
        }
    }

    if (currentTeamObj) {
        // Already in the client-only hide team: keep its rule at NEVER and do
        // not record it as a server-managed team to restore.
        if (hideTeamObj && env->IsSameObject(currentTeamObj, hideTeamObj) == JNI_TRUE) {
            env->DeleteLocalRef(jPlayerName);
            if (g_teamSetNameTagVisibilityRule_121 && g_visibilityRuleNever_121) {
                env->CallVoidMethod(currentTeamObj, g_teamSetNameTagVisibilityRule_121, g_visibilityRuleNever_121);
                if (env->ExceptionCheck()) env->ExceptionClear();
            }
            env->DeleteLocalRef(currentTeamObj);
            return true;
        }

        // Player is on a server-managed team. Instead of moving them (which
        // desyncs the client scoreboard and causes protocol kicks), modify the
        // team's NameTagVisibility rule client-side to NEVER.
        env->DeleteLocalRef(jPlayerName);

        if (!g_teamSetNameTagVisibilityRule_121 || !g_visibilityRuleNever_121 ||
            !g_abstractTeamGetName_121 || !g_teamGetNameTagVisibilityRule_121) {
            env->DeleteLocalRef(currentTeamObj);
            return false;
        }

        // Cache the original visibility on first encounter (for restore). If
        // the team identity or original rule cannot be read, fail open rather
        // than leave a team hidden with no way back.
        std::string teamName;
        jstring jTeamName = (jstring)env->CallObjectMethod(currentTeamObj, g_abstractTeamGetName_121);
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

        if (g_modifiedTeamVisibility_121.find(teamName) == g_modifiedTeamVisibility_121.end()) {
            jobject originalVis = env->CallObjectMethod(currentTeamObj, g_teamGetNameTagVisibilityRule_121);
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
            g_modifiedTeamVisibility_121.emplace(teamName, saved);
        }

        // Always apply NEVER (server may have reset it since last frame).
        env->CallVoidMethod(currentTeamObj, g_teamSetNameTagVisibilityRule_121, g_visibilityRuleNever_121);
        if (env->ExceptionCheck()) env->ExceptionClear();

        env->DeleteLocalRef(currentTeamObj);
        return true;
    } else {
        // Player is not on any team.  It is safe to add them to a client-only
        // hide team because the server does not track them.
        if (!hideTeamObj || !g_scoreboardAddHolderToTeam_121) {
            env->DeleteLocalRef(jPlayerName);
            return false;
        }

        jboolean added = env->CallBooleanMethod(scoreboardObj, g_scoreboardAddHolderToTeam_121, jPlayerName, hideTeamObj);
        bool ok = !env->ExceptionCheck();
        if (!ok) env->ExceptionClear();

        if (ok) {
            g_lcHideTagsMembers_121.insert(playerName);
        }

        env->DeleteLocalRef(jPlayerName);
        return ok;
    }
}

static void RestoreVanillaNametagSuppression121(JNIEnv* env, jobject scoreboardObj) {
    if (!env || !scoreboardObj) {
        for (auto& entry : g_modifiedTeamVisibility_121) {
            if (entry.second && env) env->DeleteGlobalRef(entry.second);
        }
        g_modifiedTeamVisibility_121.clear();
        g_lcHideTagsMembers_121.clear();
        return;
    }

    // 1. Restore NameTagVisibility on every team we modified.
    if (g_scoreboardGetTeam_121 && g_teamSetNameTagVisibilityRule_121) {
        for (auto it = g_modifiedTeamVisibility_121.begin(); it != g_modifiedTeamVisibility_121.end(); ) {
            jstring jTeamName = env->NewStringUTF(it->first.c_str());
            if (jTeamName) {
                jobject teamObj = env->CallObjectMethod(scoreboardObj, g_scoreboardGetTeam_121, jTeamName);
                if (!env->ExceptionCheck() && teamObj) {
                    env->CallVoidMethod(teamObj, g_teamSetNameTagVisibilityRule_121, it->second);
                    if (env->ExceptionCheck()) env->ExceptionClear();
                    env->DeleteLocalRef(teamObj);
                } else {
                    env->ExceptionClear();
                }
                env->DeleteLocalRef(jTeamName);
            }
            if (it->second) env->DeleteGlobalRef(it->second);
            it = g_modifiedTeamVisibility_121.erase(it);
        }
    } else {
        for (auto& entry : g_modifiedTeamVisibility_121) {
            if (entry.second) env->DeleteGlobalRef(entry.second);
        }
        g_modifiedTeamVisibility_121.clear();
    }

    // 2. Remove team-less players from the client-only hide team without
    //    touching any server-managed team they may have joined since.
    jobject hideTeam = nullptr;
    if (g_scoreboardGetTeam_121) {
        jstring jHideTeamName = env->NewStringUTF("lc_hide_tags");
        if (jHideTeamName) {
            hideTeam = env->CallObjectMethod(scoreboardObj, g_scoreboardGetTeam_121, jHideTeamName);
            if (env->ExceptionCheck()) { env->ExceptionClear(); hideTeam = nullptr; }
            env->DeleteLocalRef(jHideTeamName);
        }
    }
    for (const auto& playerName : g_lcHideTagsMembers_121) {
        jstring jPlayerName = env->NewStringUTF(playerName.c_str());
        if (!jPlayerName) continue;
        if (g_scoreboardRemoveHolderFromTeam_121 && hideTeam) {
            env->CallVoidMethod(scoreboardObj, g_scoreboardRemoveHolderFromTeam_121, jPlayerName, hideTeam);
            if (env->ExceptionCheck()) env->ExceptionClear();
        } else if (g_scoreboardGetHolderTeam_121 && g_scoreboardClearTeam_121) {
            jobject currentTeam = env->CallObjectMethod(scoreboardObj, g_scoreboardGetHolderTeam_121, jPlayerName);
            if (env->ExceptionCheck()) { env->ExceptionClear(); currentTeam = nullptr; }
            bool inHideTeam = currentTeam && hideTeam &&
                env->IsSameObject(currentTeam, hideTeam) == JNI_TRUE;
            if (currentTeam) env->DeleteLocalRef(currentTeam);
            if (inHideTeam) {
                env->CallBooleanMethod(scoreboardObj, g_scoreboardClearTeam_121, jPlayerName);
                if (env->ExceptionCheck()) env->ExceptionClear();
            }
        } else if (!g_loggedNametagRestoreUnavailable_121) {
            g_loggedNametagRestoreUnavailable_121 = true;
            Log("NametagHideVanilla: hide-team removal mapping missing; team-less players may remain hidden.");
        }
        env->DeleteLocalRef(jPlayerName);
    }
    g_lcHideTagsMembers_121.clear();

    // 3. Delete the client-only hide team.
    if (hideTeam && g_scoreboardRemoveTeam_121) {
        env->CallVoidMethod(scoreboardObj, g_scoreboardRemoveTeam_121, hideTeam);
        if (env->ExceptionCheck()) env->ExceptionClear();
    }
    if (hideTeam) env->DeleteLocalRef(hideTeam);
}

typedef BOOL (WINAPI* TwglSwapBuffers)(HDC);
#ifdef _WIN32
static TwglSwapBuffers o_wglSwapBuffers = nullptr;
#else
static TwglSwapBuffers o_wglSwapBuffers = [](HDC) -> BOOL { return TRUE; };
#endif

static HMODULE g_hModule121 = nullptr;
static HANDLE  g_mainThreadHandle = nullptr;
static HANDLE  g_chestThreadHandle = nullptr;
static HANDLE  g_fastPollThreadHandle = nullptr;
static volatile LONG g_detachRequested121 = 0;
static Mutex g_detachCleanupMutex121;
static volatile LONG g_modernRenderCleanupRequested = 0;
static volatile LONG g_modernRenderCallbacksInFlight = 0;

class ModernRenderCallbackLease {
    bool active_;
public:
    ModernRenderCallbackLease() : active_(false) {
        if (InterlockedCompareExchange(&g_modernRenderCleanupRequested, 0, 0) != 0) return;
        InterlockedIncrement(&g_modernRenderCallbacksInFlight);
        if (InterlockedCompareExchange(&g_modernRenderCleanupRequested, 0, 0) == 0) {
            active_ = true;
        } else {
            InterlockedDecrement(&g_modernRenderCallbacksInFlight);
        }
    }
    ~ModernRenderCallbackLease() {
        if (active_) InterlockedDecrement(&g_modernRenderCallbacksInFlight);
    }
    bool Active() const { return active_; }
};

static void WaitForModernRenderCallbacks()
{
    while (InterlockedCompareExchange(&g_modernRenderCallbacksInFlight, 0, 0) != 0)
        Sleep(1);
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

// ===================== LOGGER =====================
static std::string g_bridgeDir = ".";
static std::string g_logPath = "bridge_261_debug.log";

void Log(const std::string& msg)
{
    char prefix[16]; // "HH:MM:SS.mmm " + NUL
    lc::FormatLogTimePrefix(prefix, sizeof(prefix));
    lc::AppendLogLine(g_logPath, prefix, msg);
}

void ObserveExclusiveResource(lc::ExclusiveResource resource,
                                     lc::ExclusiveOwner owner)
{
    const std::string line =
        lc::ExclusiveResourceConflictLine(g_exclusiveArbiter, resource, owner);
    if (!line.empty()) Log(line);
}

static void MaybeLogNativePerfDiagnostics()
{
    static const char* names[lc::PERF_METRIC_COUNT] = {
        "scanLoop",
        "playerScan",
        "chestScan",
        "blockScan",
        "statePublish",
        "overlayRender"
    };
    lc::MaybeLogNativePerfDiagnostics(g_logPath, "", "modern", names);
}

static std::string GetBridgeDir() {
    return g_bridgeDir;
}

void DeleteGlobalRefSafe(JNIEnv* env, jobject& obj) {
    if (env && obj) {
        env->DeleteGlobalRef(obj);
        obj = nullptr;
    }
}

void DeleteGlobalRefSafe(JNIEnv* env, jclass& cls) {
    if (env && cls) {
        env->DeleteGlobalRef(cls);
        cls = nullptr;
    }
}

static void ResetAutoRodSharedMappings121(JNIEnv* env) {
    (void)env;
    g_autoRodGetInventory121 = nullptr;
    g_autoRodInventoryGetItem121 = nullptr;
    g_autoRodSelectedSlotField121 = nullptr;
    g_autoRodPlayerTickCountField121 = nullptr;
}


// Full AutoTotem/shared mapping reset for a mapping reload or teardown only.
// World transitions call lc::game::ResetAutoTotemWorldState instead so resolved
// JNI ids, one-time log flags and the InventoryScreen class survive across worlds.
// Callers run on the scan thread and hold g_jniRemapMtx: the fast-poll thread reads
// the beta/hurt-time lookups while holding that same lock and must never observe a
// deleted class ref or a nulled method ID. Premotion was suspended and drained
// outside that lock before ResetModernJniRuntimeCaches121 reached this point.
static void ResetAutoTotemCaches(JNIEnv* env) {
    lc::game::ResetAutoMaceModernCaches(env);

    g_getAbsorptionAmount_121 = nullptr;
    g_getConnectionMethod_121 = nullptr;
    g_gameModeFieldCached_121 = nullptr;
    g_killAuraGameModeDestroyingField_121 = nullptr;
    g_killAuraSyncHeldItemMethod_121 = nullptr;
    g_killAuraUseItemMethod_121 = nullptr;
    g_killAuraReleaseItemMethod_121 = nullptr;
    g_killAuraIsUsingItemMethod_121 = nullptr;
    g_killAuraGate.ClearForWorldTransition();
    g_killAuraRuntime.ResetForDisable(true);
    g_silentAuraAttackMethod_121 = nullptr;
    g_silentAuraSwing121 = MainHandSwing121();
    lc::game::ResetCombatSwingCaches121(env);
    g_silentAuraSetYawMethod_121 = nullptr;
    g_silentAuraSetPitchMethod_121 = nullptr;
    g_silentAuraSetBodyYawMethod_121 = nullptr;
    g_killAuraGetEyeY_121 = nullptr;
    g_killAuraIsSneaking_121 = nullptr;
    g_killAuraLastYawClient_121 = nullptr;
    g_killAuraLastPitchClient_121 = nullptr;
    g_killAuraAttackRange_121 = 3.0f;
    InterlockedExchange(&g_lastKillAuraRejectLogMs_121, 0);
    InterlockedExchange(&g_loggedKillAuraAttackOrder_121, 0);
    KillAuraSetLiveTarget121(std::string(), -1);
    DeleteGlobalRefSafe(env, g_silentAuraMainHand_121);
    g_silentAuraMethodsResolved_121 = false;
    g_silentAuraRuntimeBlocked_121 = false;
    g_loggedSilentAuraResolveFail_121 = false;
    g_silentAuraNextResolveMs_121 = 0;
    g_loggedKillAuraAttackFail_121 = false;
    g_loggedKillAuraSilentNoPremotion = false;
    g_killAuraSendQueueArmed_121 = false;
    DeleteGlobalRefSafe(env, g_killAuraMovePacketClass_121);
    g_killAuraMoveYaw_121 = nullptr;
    g_killAuraMovePitch_121 = nullptr;
    g_killAuraMoveChangeLook_121 = nullptr;
    g_killAuraNextPremotionRefreshMs_121 = 0;
    // Suspend already cleared pending/silent; keep explicit clears for clarity.
    ka_premotion::ClearPendingAttack(env);
    KillAuraClearLook121();
    ka_premotion::SetSilentTickStamp(false);

    lc::game::ResetAutoTotemModuleCaches(env);

    DeleteGlobalRefSafe(env, g_tntClass_121);
    ResetBetaModuleCaches121(env);
    g_tntFuseField_121 = nullptr;
    g_tntGetFuse_121 = nullptr;
    g_clientWorldGetEntities_121 = nullptr;
    g_iterableIterator_121 = nullptr;
    g_iteratorHasNext_121 = nullptr;
    g_iteratorNext_121 = nullptr;
    {
        LockGuard lk(g_modernTntMutex);
        g_modernTntRecords.clear();
    }

    ResetRefillModernCaches(env);
}

static void ResetRefillModernCaches(JNIEnv* env) {
    g_refillPotionField_121 = nullptr;
    g_refillGoldenAppleField_121 = nullptr;
    g_refillEnchantedGoldenAppleField_121 = nullptr;
    g_itemGetDescriptionIdWithStack_121 = nullptr;
    g_itemStackGetTranslationKey_121 = nullptr;
    DeleteGlobalRefSafe(env, g_dataComponentsClass_121);
    g_dataComponentsPotionContentsField_121 = nullptr;
    g_itemStackGetComponent_121 = nullptr;
    g_itemStackGetHoverName_121 = nullptr;
    g_componentGetString_121 = nullptr;
}

static void CleanupJniGlobals(JNIEnv* env) {
    if (!env) return;

    ResetRefillModernCaches(env);

    lc::ResetBaseFinder121(env, g_baseFinder121, true, g_logPath,
                          lc::game::SetClientDrainExtraHook121);
    DeleteGlobalRefSafe(env, g_gameClassLoader);
    DeleteGlobalRefSafe(env, g_mcInstance);
    DeleteGlobalRefSafe(env, g_chatScreenClass);
    DeleteGlobalRefSafe(env, g_guiClass);

    DeleteGlobalRefSafe(env, g_renderSystemClass_121);
    DeleteGlobalRefSafe(env, g_matrix4fClass_121);
    DeleteGlobalRefSafe(env, g_cameraClass_121);
    DeleteGlobalRefSafe(env, g_vec3dClass_121);

    DeleteGlobalRefSafe(env, g_gameProfileClass_121);
    DeleteGlobalRefSafe(env, g_hitResultClass_121);
    DeleteGlobalRefSafe(env, g_blockHitResultClass_121);
    DeleteGlobalRefSafe(env, g_entityHitResultClass_121);
    for (int i = 0; i < 4; i++) DeleteGlobalRefSafe(env, g_chestBlockEntityClasses[i]);
    DeleteGlobalRefSafe(env, g_blockEntityClass_121);
    DeleteGlobalRefSafe(env, g_blockPosClass_121);
    DeleteGlobalRefSafe(env, g_javaHashMapClass);
    DeleteGlobalRefSafe(env, g_playerEntityClass_121);
    ResetKillAuraTargetCaches121(env);
    lc::game::ResetAutoTotemModuleCaches(env);
    lc::game::ResetContainerItemCaches121(env);
    DeleteGlobalRefSafe(env, g_scoreboardClass_121);
    DeleteGlobalRefSafe(env, g_teamClass_121);
    DeleteGlobalRefSafe(env, g_abstractTeamClass_121);
    DeleteGlobalRefSafe(env, g_visibilityRuleClass_121);
    DeleteGlobalRefSafe(env, g_visibilityRuleNever_121);
    DeleteGlobalRefSafe(env, g_tntClass_121);
    ResetBetaModuleCaches121(env);
    DeleteGlobalRefSafe(env, g_lastNametagSuppressionWorld_121);
    DeleteGlobalRefSafe(env, g_lastAutoTotemWorld_121);
    DeleteGlobalRefSafe(env, g_itemStackClass_121);
    DeleteGlobalRefSafe(env, g_identifierClass_121);
    DeleteGlobalRefSafe(env, g_entityReachIdentifier_121);
    DeleteGlobalRefSafe(env, g_blockReachIdentifier_121);
    ResetArmorFallbackMappings121(env);

    DeleteGlobalRefSafe(env, g_cachedLocalPlayer);
    DeleteGlobalRefSafe(env, g_cachedReachAttrInst);
    DeleteGlobalRefSafe(env, g_cachedBlockReachAttrInst);
    HelperBridge::Unload(env);
}

static bool ResetModernJniRuntimeCaches121(JNIEnv* env, const char* reason) {
    if (!env) return false;
    // Callers must suspend and drain Premotion outside g_jniRemapMtx before
    // reaching this teardown; otherwise deleting C03/player globals below could
    // race an in-flight JVMTI/packet callback.
    if (!ka_premotion::IsSuspended() || ka_premotion::IsSuspendCleanupPending()) {
        Log("ReloadMappings: reset skipped; Premotion callbacks are not drained.");
        return false;
    }
    // A committed client action handler can still be unwinding on the client
    // thread after the worker returned CLIENT_ACTION_IN_FLIGHT. Do not clear
    // mappings/globals it may read until it is idle; the reload path retries.
    if (!lc::game::WaitForClientActionIdle121(kClientActionIdleWaitMs121)) {
        static DWORD s_lastDeferredResetLogMs = 0;
        const DWORD logNow = GetTickCount();
        if (logNow - s_lastDeferredResetLogMs >= 1000) {
            s_lastDeferredResetLogMs = logNow;
            Log("ReloadMappings: reset deferred; client action still in flight.");
        }
        return false;
    }

    InterlockedIncrement(&g_mappingGeneration121);

    {
        lc::game::RuntimeFlags flags;
        lc::game::Mc121GameView view(env, g_mcInstance, g_gameClassLoader, flags);
        g_sprintWTapModule.reset(g_bridgeContext, view);
        g_speedBridgeModule.shutdown(g_bridgeContext, view);
        g_jumpResetModule.reset(g_bridgeContext, view);
        g_velocityModule.clearState(g_bridgeContext);
        g_sharedModules.resetAll(g_bridgeContext, view);
        freecam_jvmti::Reset(env, g_bridgeContext, true, false);
        freecam_jvmti::InvalidateMappings(env);
        g_antiDebuffModule.clearState(g_bridgeContext);
        g_reachModule.clearState(g_bridgeContext);
        g_autoToolModule.clearState(g_bridgeContext);
        g_autoRodModule.clearState(g_bridgeContext);
        g_throwPotModule.clearState(g_bridgeContext);
        g_autoHealModule.clearState(g_bridgeContext);
        g_blockInModule.reset(g_bridgeContext, view);
        g_clutchModule.reset(view);
    }
    lc::game::ResetMc121ViewCaches(env);
    ResetAutoRodSharedMappings121(env);
    lc::game::ResetAutoMaceModernCaches(env);
    lc::game::ResetAutoCrystalCaches(env);
    lc::game::ResetAnchorAuraCaches(env);
    ResetNametagSuppressionCaches121(env, nullptr);
    CleanupJniGlobals(env);

    g_setScreenMethod = nullptr;
    g_chatScreenCtor = nullptr;
    g_chatCtorKind = 0;
    g_guiField = nullptr;
    g_guiGetScreenMethod = nullptr;
    g_guiSetScreenMethod = nullptr;
    g_guiOpenChatScreenMethod = nullptr;
    g_screenField = nullptr;
    g_chatJniReady = false;
    g_stateJniReady = false;
    g_screenType.clear();
    g_screenAccessPath.clear();
    g_lastLoggedScreen.clear();

    g_jniScreenName.clear();
    g_jniActionBar.clear();
    g_jniGuiOpen = false;
    g_jniInWorld = false;
    g_jniLookingAtBlock = false;
    g_jniLookingAtEntity = false;
    g_jniLookingAtEntityLatched = false;
    g_jniBreakingBlock = false;
    g_jniHoldingBlock = false;
    g_jniAttackCooldown = 1.0f;
    g_jniAttackCooldownPerTick = 0.08f;
    g_jniStateMs = 0;
    g_lastEntitySeenMs = 0;
    ResetFightStatusState121();
    g_exclusiveArbiter.Release(lc::ExclusiveResource::UseItem, lc::ExclusiveOwner::KillAuraBlock);
    g_loggedCooldownProgressResolve = false;
    g_loggedCooldownPerTickResolve = false;
    g_loggedCooldownProgressMissing = false;
    g_loggedCooldownPerTickMissing = false;
    g_loggedCooldownPlayerFieldMissing = false;
    g_loggedCooldownPlayerObjectMissing = false;
    g_loggedHoldingBlockDiag_121 = false;
    g_lastCooldownProgressFallbackLogMs = 0;
    g_lastCooldownPerTickFallbackLogMs = 0;
    g_lastCooldownSampleLogMs = 0;

    g_inGameHudField_121 = nullptr;
    g_hudRootField_121 = nullptr;
    g_overlayMessageField_121 = nullptr;
    g_hudTextFields_121.clear();
    g_lastHudTextProbeMs = 0;
    g_hudTextNested_121 = false;
    g_loggedHudTextDiag_121 = false;

    g_reachJniInit = false;
    g_reachMethodsResolved = false;
    g_dynGetAttributes = nullptr;
    g_dynGetCustomInstance = nullptr;
    g_dynGetAttributeInstance = nullptr;
    g_dynRegistryEntryToString = nullptr;
    g_dynRegistryEntryMatchesIdentifier = nullptr;
    g_dynSetBaseValue = nullptr;
    g_reachGetBaseValueMethod121 = nullptr;
    s_reachOriginalBase121 = 3.0;
    s_reachApplied121 = false;
    g_identifierFromString_121 = nullptr;

    g_hurtTimeField_121 = nullptr;
    g_vec3dCtor_121 = nullptr;

    g_speedBridgeBlockPosCtor_121 = nullptr;
    g_speedBridgeWorldGetBlockState_121 = nullptr;
    g_speedBridgeBlockStateIsAir_121 = nullptr;
    g_loggedSpeedBridgeResolveFail_121 = false;

    // Auto-totem cached hot-path JNI lookups
    ResetAutoTotemCaches(env);

    g_getProjectionMatrix_121 = nullptr;
    g_getModelViewMatrix_121 = nullptr;
    g_projectionMatrixField_121 = nullptr;
    g_modelViewMatrixField_121 = nullptr;
    g_gameRendererBasicProjectionMatrix_121 = nullptr;
    g_gameRendererProjectPointToScreen_121 = nullptr;
    g_matrixGetFloatArray_121 = nullptr;
    g_matrix4fCtor_121 = nullptr;
    g_matrixM00 = g_matrixM01 = g_matrixM02 = g_matrixM03 = nullptr;
    g_matrixM10 = g_matrixM11 = g_matrixM12 = g_matrixM13 = nullptr;
    g_matrixM20 = g_matrixM21 = g_matrixM22 = g_matrixM23 = nullptr;
    g_matrixM30 = g_matrixM31 = g_matrixM32 = g_matrixM33 = nullptr;

    g_gameRendererField_121 = nullptr;
    g_gameRendererCameraField_121 = nullptr;
    g_cameraPosF_121 = nullptr;
    g_cameraYawF_121 = nullptr;
    g_cameraPitchF_121 = nullptr;
    g_cameraGetYawMethod_121 = nullptr;
    g_cameraGetPitchMethod_121 = nullptr;
    g_cameraViewRotationProjection_121 = nullptr;
    g_vec3dX_121 = g_vec3dY_121 = g_vec3dZ_121 = nullptr;
    g_lunarProjField_121 = nullptr;
    g_lunarViewField_121 = nullptr;
    g_lunarMatrixLookupDone_121 = false;
    g_optionsField_121 = nullptr;
    g_fovField_121 = nullptr;
    g_sensitivityGet_121 = nullptr;
    g_silentAuraSensField_121 = nullptr;
    g_silentAuraSensResolved_121 = false;
    g_simpleOptionGet_121 = nullptr;

    g_worldGetChunkMethod_121 = nullptr;
    g_chunkBlockEntitiesMapField_121 = nullptr;
    g_beGetPos_121 = nullptr;
    g_blockPosX_121 = nullptr;
    g_blockPosY_121 = nullptr;
    g_blockPosZ_121 = nullptr;
    g_beBlockPosField_121 = nullptr;
    g_entityPosField_121 = nullptr;
    g_prevX_121 = nullptr;
    g_prevY_121 = nullptr;
    g_prevZ_121 = nullptr;
    g_javaHashMapTableField = nullptr;
    g_javaHMNodeValueField = nullptr;
    g_javaHMNodeNextField = nullptr;
    g_javaHMNodeKeyField = nullptr;
    g_blockPosGetX_121 = nullptr;
    g_blockPosGetY_121 = nullptr;
    g_blockPosGetZ_121 = nullptr;
    g_beGetCachedState_121 = nullptr;
    g_stateGetBlock_121 = nullptr;
    g_blockGetTranslationKey_121 = nullptr;
    for (int i = 0; i < 4; i++) g_chestBlockEntityClasses[i] = nullptr;

    g_hitResultGetType_121 = nullptr;
    g_crosshairTargetField_121 = nullptr;

    g_worldField_121 = nullptr;
    g_playerField_121 = nullptr;
    g_worldPlayersListField_121 = nullptr;
    g_getX_121 = nullptr;
    g_getY_121 = nullptr;
    g_getZ_121 = nullptr;
    g_getYaw_121 = nullptr;
    g_getPitch_121 = nullptr;
    g_getHealth_121 = nullptr;
    g_getName_121 = nullptr;
    g_getScoreboardName_121 = nullptr;
    g_setCustomNameVisible_121 = nullptr;
    g_isCustomNameVisible_121 = nullptr;
    g_shouldRenderName_121 = nullptr;
    g_textGetString_121 = nullptr;
    g_getArmor_121 = nullptr;
    g_tickCountField_121 = nullptr;
    ResetArmorFallbackMappings121(env);
    g_getMainHandStack_121 = nullptr;
    g_itemStackGetName_121 = nullptr;
    g_itemStackGetDamage_121 = nullptr;
    g_itemStackGetMaxDamage_121 = nullptr;
    g_chestStealerSlotGetStackMethod_121 = nullptr;
    g_itemStackHasCustomName_121 = nullptr;
    g_itemStackGetCustomName_121 = nullptr;
    g_getGameProfile_121 = nullptr;
    g_gameProfileGetName_121 = nullptr;
    g_gameProfileNameField_121 = nullptr;
    g_connGetPlayerInfoByName_121 = nullptr;
    g_playerInfoGetLatency_121 = nullptr;
    g_connGetLocalGameProfile_121 = nullptr;
    g_playerInfoGetProfile_121 = nullptr;
    g_nickHiderOriginalProfileName_121.clear();
    g_nickHiderProfileAliasApplied_121 = false;
    g_loggedModernNickHiderFallback_121 = false;
    g_loggedModernNickHiderProfileReady_121 = false;
    g_loggedModernNickHiderTabReady_121 = false;
    g_loggedModernNickHiderLocalConnReady_121 = false;
    g_loggedModernNickHiderProfileFailure_121 = false;

    g_lastPlayerListUpdateMs = 0;
    g_lastChestScanMs = 0;

    {
        LockGuard lk(g_playerListMutex);
        g_playerSnapSlot121.reset();
        g_playerList.clear();
    }
    {
        LockGuard lk(g_chestListMutex);
        g_chestList.clear();
    }
    {
        LockGuard lk(g_bgCamMutex);
        g_bgCamState = BgCamState();
    }

    if (reason && *reason) {
        Log(std::string("ReloadMappings: reset JNI caches (") + reason + ").");
    }
    return true;
}

static void CleanupImGuiAndHooks() {

    // Stop new OpenGL hook entries before destroying ImGui/Vulkan resources;
    // callbacks already inside the hook hold a lease and are drained first.
    InterlockedExchange(&g_modernRenderCleanupRequested, 1);
#ifdef __linux__
    ShutdownLinuxFrameHooks();
#endif
    MH_DisableHook(MH_ALL_HOOKS);
    WaitForModernRenderCallbacks();

    // Tear down the Vulkan overlay backend (and its hooks) FIRST, while the ImGui context
    // is still alive — ImGui_ImplVulkan_Shutdown() requires a valid context. No-ops on
    // OpenGL sessions where the Vulkan backend was never initialized.
    RenderBackend_Shutdown();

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
    g_hwnd = nullptr;
    g_realGuiOpen = false;

    MH_DisableHook(MH_ALL_HOOKS);
    MH_Uninitialize();
}

extern "C" __declspec(dllexport) void Detach() {
    if (InterlockedExchange(&g_detachRequested121, 1) != 0) {
        Log("Detach requested more than once; cleanup already in progress.");
        return;
    }
    Log("Detach requested (26.1)");
    g_autoRodModule.cancelRequests();
    g_throwPotModule.cancel();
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

    CreateThread(nullptr, 0, [](LPVOID) -> DWORD {
        LockGuard cleanupGuard(g_detachCleanupMutex121);
        // JNI globals and renderer resources must not be deleted while an
        // attached bridge worker can still execute code that references them.
        // The old bounded polling loop could unload the DLL after ~2 seconds
        // even when a worker was still inside JNI.  Wait for every owned
        // thread before entering the cold-path cleanup; if a thread is stuck,
        // leave the module loaded rather than turning a shutdown into a use-
        // after-free or an invalid instruction fetch.
        const bool workersStopped =
            WaitForOwnedThreadExit(g_chestThreadHandle, "chest scan thread", 5000) &&
            WaitForOwnedThreadExit(g_fastPollThreadHandle, "fast poll thread", 5000) &&
            // A setSession already in flight can sit in the helper's 4 s
            // runOnGameThread await plus a follow-up read, so give this thread more
            // than one 5 s budget before giving up on a clean teardown.
            WaitForOwnedThreadExit(g_mainThreadHandle, "main thread", 15000);
        if (!workersStopped) {
            // The caller may retry after a transient JNI stall; do not leave
            // the idempotence latch permanently closed when no cleanup ran.
            InterlockedExchange(&g_detachRequested121, 0);
            return 0;
        }

        // One-shot teardown thread: attach through JniEnv so the env it caches is
        // the one JniEnv::DetachThisThread() clears on the way out.
        JNIEnv* env = JniEnv::Get(g_jvm);

        // Drain Premotion callbacks first: a bounded timeout keeps the module
        // loaded instead of freeing JNI globals or the DLL under a stuck hook.
        if (!ka_premotion::Shutdown(env)) {
            Log("Detach aborted: Premotion callbacks did not drain within bound; keeping bridge loaded for safety.");
            JniEnv::DetachThisThread(g_jvm);
            InterlockedExchange(&g_detachRequested121, 0);
            return 0;
        }
        // Wait bounded for any committed client action handler to finish before
        // tearing down the JNI globals it reads. On timeout abort the detach and
        // leave the bridge loaded so a later retry can complete cleanly.
        if (!lc::game::WaitForClientActionIdle121(kClientActionIdleWaitMs121)) {
            Log("Detach aborted: client action did not become idle within bound; keeping bridge loaded for safety.");
            JniEnv::DetachThisThread(g_jvm);
            InterlockedExchange(&g_detachRequested121, 0);
            return 0;
        }
        // Disarm the helper's client drain before deleting g_mcInstance and the
        // screen/player mappings: Unload waits for an in-flight nativeDrain to
        // return and prevents any later callback from entering this DLL.
        SessionHelperBridge::Unload(env);

        // These hooks may have been installed before mapping discovery started;
        // own their final shutdown here as well as in the normal worker exit
        // path so a failed/partial startup cannot leave callbacks in the DLL.
        if (!anti_debuff_jvmti::Shutdown(env)) {
            Log("Detach aborted: AntiDebuff renderer bytecode could not be restored safely.");
            JniEnv::DetachThisThread(g_jvm);
            InterlockedExchange(&g_detachRequested121, 0);
            return 0;
        }
        freecam_jvmti::Reset(env, g_bridgeContext);
        if (!freecam_jvmti::Shutdown(env)) {
            Log("Detach aborted: Freecam callbacks did not drain safely.");
            JniEnv::DetachThisThread(g_jvm);
            InterlockedExchange(&g_detachRequested121, 0);
            return 0;
        }
        if (!lc::render_frame::Shutdown(env)) {
            Log("Detach aborted: RenderFrame callbacks did not drain safely.");
            JniEnv::DetachThisThread(g_jvm);
            InterlockedExchange(&g_detachRequested121, 0);
            return 0;
        }
        lc::ShutdownNickHiderJvmti(env);
        CleanupImGuiAndHooks();
        {
            lc::game::RuntimeFlags flags;
            lc::game::Mc121GameView view(env, g_mcInstance, g_gameClassLoader, flags);
            g_sprintWTapModule.reset(g_bridgeContext, view);
            g_speedBridgeModule.shutdown(g_bridgeContext, view);
            g_jumpResetModule.reset(g_bridgeContext, view);
            g_velocityModule.clearState(g_bridgeContext);
            g_sharedModules.resetAll(g_bridgeContext, view);
            g_antiDebuffModule.clearState(g_bridgeContext);
            g_reachModule.clearState(g_bridgeContext);
            g_autoToolModule.clearState(g_bridgeContext);
            g_autoRodModule.clearState(g_bridgeContext);
            g_throwPotModule.clearState(g_bridgeContext);
            g_autoHealModule.clearState(g_bridgeContext);
            g_blockInModule.reset(g_bridgeContext, view);
            g_clutchModule.reset(view);
            g_jumpResetModule.clearState(g_bridgeContext);
        }
        lc::game::ResetMc121ViewCaches(env);
        ResetAutoRodSharedMappings121(env);
        lc::game::ResetAutoMaceModernCaches(env);
        lc::game::ResetAutoCrystalCaches(env);
        lc::game::ResetAnchorAuraCaches(env);
        ResetNametagSuppressionCaches121(env, "detach");
        CleanupJniGlobals(env);

        // The socket thread (part of the main worker) has exited, so nothing can
        // reach the command loader any more: release it here. The helper itself
        // was already disarmed/unloaded before the JNI globals were torn down.
        ClassHints::Reset();
        {
            LockGuard lk(g_helperHintsMtx);
            DeleteGlobalRefSafe(env, g_helperCommandLoader);
            g_mcClassName.clear();
        }

        JniEnv::DetachThisThread(g_jvm);

        if (g_mainThreadHandle) {
            CloseHandle(g_mainThreadHandle);
            g_mainThreadHandle = nullptr;
        }

        HMODULE self = g_hModule121;
        if (!self) self = GetModuleHandleA("bridge_261.dll");
        if (self) {
            FreeLibraryAndExitThread(self, 0);
        }
        return 0;
    }, nullptr, 0, nullptr);
}

// ===================== JNI HELPERS (ported from 1.8.9 bridge) =====================
std::string GetClassNameFromClass(JNIEnv* env, jclass cls) {
    if (!cls) return "";
    jclass classClass = env->FindClass("java/lang/Class");
    if (!classClass || env->ExceptionCheck()) { env->ExceptionClear(); return ""; }
    jmethodID getName = env->GetMethodID(classClass, "getName", "()Ljava/lang/String;");
    if (!getName || env->ExceptionCheck()) { env->ExceptionClear(); env->DeleteLocalRef(classClass); return ""; }
    jstring jn = (jstring)env->CallObjectMethod(cls, getName);
    if (!jn || env->ExceptionCheck()) { env->ExceptionClear(); env->DeleteLocalRef(classClass); return ""; }
    const char* cn = env->GetStringUTFChars(jn, nullptr);
    std::string r = "";
    if (cn) {
        r = cn;
        env->ReleaseStringUTFChars(jn, cn);
    } else {
        env->ExceptionClear();
    }
    env->DeleteLocalRef(jn);
    env->DeleteLocalRef(classClass);
    return r;
}

// accountCommand / serverCommand. Runs on the inbound socket thread: attach JNI
// here, load com.aoko.helper.SessionSwitcher once a game ClassLoader exists, and
// queue the reply for this same thread's send path (never the render hook).
static void HandleAccountCommand(const std::string& packetType,
                                 const lc::SimpleJsonConfigReader& reader) {
    JNIEnv* env = JniEnv::Get(g_jvm);
    if (env && !SessionHelperBridge::IsLoaded()) {
        // Never read g_mcInstance here: the scan thread deletes that global ref
        // during a remap and using it afterwards aborts the JVM. The class name and
        // the loader are snapshots discovery owns under g_helperHintsMtx, read under
        // one lock so the pair cannot come from two different discovery passes.
        std::string mcClassName;
        jobject commandLoader = nullptr;
        {
            LockGuard lk(g_helperHintsMtx);
            mcClassName = g_mcClassName;
            commandLoader = g_helperCommandLoader;
        }
        lc::transport::EnsureSessionHelperLoaded(
            env, commandLoader, mcClassName.c_str(), Log);
    }
    if (env && SessionHelperBridge::IsLoaded()) {
        SessionHelperBridge::RegisterClientDrainHandler(env, lc::game::OnClientDrainMainThread);
    }
    lc::transport::DispatchAccountCommand(env, packetType, reader);
}

static jfieldID FindFieldByType(JNIEnv* env, jclass targetClass, const std::string& typeSig) {
    if (!targetClass) return nullptr;
    jclass cls = env->FindClass("java/lang/Class");
    jmethodID getFields = env->GetMethodID(cls, "getDeclaredFields", "()[Ljava/lang/reflect/Field;");
    jclass fldCls = env->FindClass("java/lang/reflect/Field");
    jmethodID getType = env->GetMethodID(fldCls, "getType", "()Ljava/lang/Class;");
    jmethodID getName = env->GetMethodID(fldCls, "getName", "()Ljava/lang/String;");
    
    jobjectArray fields = (jobjectArray)env->CallObjectMethod(targetClass, getFields);
    jsize count = fields ? env->GetArrayLength(fields) : 0;
    jfieldID res = nullptr;
    
    for (int i = 0; i < count; i++) {
        jobject f = env->GetObjectArrayElement(fields, i);
        if (!f) continue;
        jclass t = (jclass)env->CallObjectMethod(f, getType);
        std::string tName = GetClassNameFromClass(env, t);
        if (t) env->DeleteLocalRef(t);
        
        std::string expected = typeSig;
        if (expected.length() > 2 && expected[0] == 'L' && expected.back() == ';') {
            expected = expected.substr(1, expected.length() - 2);
            std::replace(expected.begin(), expected.end(), '/', '.');
        }
        if (tName == expected) {
            jstring jName = (jstring)env->CallObjectMethod(f, getName);
            const char* n = env->GetStringUTFChars(jName, nullptr);
            res = env->GetFieldID(targetClass, n, typeSig.c_str());
            env->ReleaseStringUTFChars(jName, n);
            env->DeleteLocalRef(jName);
            env->DeleteLocalRef(f);
            break;
        }
        env->DeleteLocalRef(f);
    }
    if (fields) env->DeleteLocalRef(fields);
    env->DeleteLocalRef(fldCls);
    env->DeleteLocalRef(cls);
    if (env->ExceptionCheck()) env->ExceptionClear();
    return res;
}

static jobject GetGameClassLoader(JNIEnv* env) {
    if (!env) return nullptr;

    jclass cThread = env->FindClass("java/lang/Thread");
    if (!cThread || env->ExceptionCheck()) {
        env->ExceptionClear();
        if (cThread) env->DeleteLocalRef(cThread);
        return nullptr;
    }

    jmethodID mGetAll = env->GetStaticMethodID(cThread, "getAllStackTraces", "()Ljava/util/Map;");
    if (!mGetAll || env->ExceptionCheck()) {
        env->ExceptionClear();
        env->DeleteLocalRef(cThread);
        return nullptr;
    }

    jobject map = env->CallStaticObjectMethod(cThread, mGetAll);
    if (!map || env->ExceptionCheck()) {
        env->ExceptionClear();
        env->DeleteLocalRef(cThread);
        if (map) env->DeleteLocalRef(map);
        return nullptr;
    }

    jclass cMap = env->FindClass("java/util/Map");
    jclass cSet = env->FindClass("java/util/Set");
    if (!cMap || !cSet || env->ExceptionCheck()) {
        env->ExceptionClear();
        if (cMap) env->DeleteLocalRef(cMap);
        if (cSet) env->DeleteLocalRef(cSet);
        env->DeleteLocalRef(map);
        env->DeleteLocalRef(cThread);
        return nullptr;
    }

    jmethodID mKeySet = env->GetMethodID(cMap, "keySet", "()Ljava/util/Set;");
    jmethodID mToArray = env->GetMethodID(cSet, "toArray", "()[Ljava/lang/Object;");
    jmethodID mName = env->GetMethodID(cThread, "getName", "()Ljava/lang/String;");
    jmethodID mGetCL = env->GetMethodID(cThread, "getContextClassLoader", "()Ljava/lang/ClassLoader;");
    if (!mKeySet || !mToArray || !mName || !mGetCL || env->ExceptionCheck()) {
        env->ExceptionClear();
        env->DeleteLocalRef(cSet);
        env->DeleteLocalRef(cMap);
        env->DeleteLocalRef(map);
        env->DeleteLocalRef(cThread);
        return nullptr;
    }

    jobject set = env->CallObjectMethod(map, mKeySet);
    if (!set || env->ExceptionCheck()) {
        env->ExceptionClear();
        if (set) env->DeleteLocalRef(set);
        env->DeleteLocalRef(cSet);
        env->DeleteLocalRef(cMap);
        env->DeleteLocalRef(map);
        env->DeleteLocalRef(cThread);
        return nullptr;
    }

    jobjectArray threads = (jobjectArray)env->CallObjectMethod(set, mToArray);
    if (!threads || env->ExceptionCheck()) {
        env->ExceptionClear();
        if (threads) env->DeleteLocalRef(threads);
        env->DeleteLocalRef(set);
        env->DeleteLocalRef(cSet);
        env->DeleteLocalRef(cMap);
        env->DeleteLocalRef(map);
        env->DeleteLocalRef(cThread);
        return nullptr;
    }

    jsize count = env->GetArrayLength(threads);

    // Look for "Render thread" (1.21) or "Client thread" (1.8.9)
    for (int i = 0; i < count; i++) {
        jobject t = env->GetObjectArrayElement(threads, i);
        if (!t || env->ExceptionCheck()) {
            env->ExceptionClear();
            if (t) env->DeleteLocalRef(t);
            continue;
        }

        jstring jn = (jstring)env->CallObjectMethod(t, mName);
        if (env->ExceptionCheck()) {
            env->ExceptionClear();
            env->DeleteLocalRef(t);
            continue;
        }

        const char* cn = jn ? env->GetStringUTFChars(jn, nullptr) : nullptr;
        bool found = cn && (
            strstr(cn, "Render thread") != nullptr ||
            strstr(cn, "Client thread") != nullptr ||
            strstr(cn, "main") != nullptr);

        if (cn) env->ReleaseStringUTFChars(jn, cn);
        if (jn) env->DeleteLocalRef(jn);

        if (found) {
            jobject cl = env->CallObjectMethod(t, mGetCL);
            if (env->ExceptionCheck()) {
                env->ExceptionClear();
                cl = nullptr;
            }
            env->DeleteLocalRef(t);
            env->DeleteLocalRef(threads);
            env->DeleteLocalRef(set);
            env->DeleteLocalRef(cSet);
            env->DeleteLocalRef(cMap);
            env->DeleteLocalRef(map);
            env->DeleteLocalRef(cThread);
            return cl;
        }

        env->DeleteLocalRef(t);
    }

    env->DeleteLocalRef(threads);
    env->DeleteLocalRef(set);
    env->DeleteLocalRef(cSet);
    env->DeleteLocalRef(cMap);
    env->DeleteLocalRef(map);
    env->DeleteLocalRef(cThread);
    return nullptr;
}

jclass LoadClassWithLoader(JNIEnv* env, jobject cl, const char* name) {
    jclass cCL = env->FindClass("java/lang/ClassLoader");
    jmethodID m = env->GetMethodID(cCL, "loadClass", "(Ljava/lang/String;)Ljava/lang/Class;");
    std::string dn = name; std::replace(dn.begin(), dn.end(), '/', '.');
    jstring jdn = env->NewStringUTF(dn.c_str());
    jclass cls = (jclass)env->CallObjectMethod(cl, m, jdn);
    env->DeleteLocalRef(jdn);
    env->DeleteLocalRef(cCL);
    if (env->ExceptionCheck()) { env->ExceptionClear(); return nullptr; }
    return cls;
}

bool HasScreenAccess() {
    return g_screenField != nullptr || g_guiGetScreenMethod != nullptr;
}

jobject GetCurrentScreenObject(JNIEnv* env, jobject mcInst, bool* read) {
    if (read) *read = false;
    if (!env || !mcInst) return nullptr;

    jobject screen;
    if (g_screenField) {
        screen = env->GetObjectField(mcInst, g_screenField);
    } else if (g_guiField && g_guiGetScreenMethod) {
        jobject gui = env->GetObjectField(mcInst, g_guiField);
        if (env->ExceptionCheck() || !gui) { env->ExceptionClear(); return nullptr; }
        screen = env->CallObjectMethod(gui, g_guiGetScreenMethod);
        env->DeleteLocalRef(gui);
    } else {
        return nullptr;
    }
    if (env->ExceptionCheck()) { env->ExceptionClear(); return nullptr; }
    if (read) *read = true;
    return screen;
}

static std::string ScreenTypeFromReturnSig(const char* sig) {
    if (!sig || sig[0] != '(') return {};
    const char* ret = strchr(sig, ')');
    if (!ret || ret[1] != 'L') return {};
    std::string tn = ret + 2;
    if (!tn.empty() && tn.back() == ';') tn.pop_back();
    std::replace(tn.begin(), tn.end(), '/', '.');
    return tn;
}

static bool ResolveGuiScreenPath(JNIEnv* env, jobject mcInst, jclass mcClass, jobject gcl, std::string& screenType) {
    if (!env || !mcInst || !mcClass || g_screenField || g_guiGetScreenMethod) return false;

    lc::EnsureFieldIDAnySig(env, mcClass, &g_guiField, {"gui"}, {"Lnet/minecraft/client/gui/Gui;"});
    if (!g_guiField) return false;

    jobject guiObj = env->GetObjectField(mcInst, g_guiField);
    if (!guiObj || env->ExceptionCheck()) { env->ExceptionClear(); return false; }

    jclass guiCls = env->GetObjectClass(guiObj);
    if (!guiCls || env->ExceptionCheck()) {
        env->ExceptionClear();
        env->DeleteLocalRef(guiObj);
        return false;
    }

    const char* screenMethodNames[] = { "screen", "getScreen", nullptr };
    const char* screenReturnSigs[] = {
        "()Lnet/minecraft/client/gui/screens/Screen;",
        "()Lnet/minecraft/client/gui/screen/Screen;",
        "()Lnet/minecraft/class_437;",
        nullptr
    };
    for (int ni = 0; screenMethodNames[ni] && !g_guiGetScreenMethod; ni++) {
        for (int si = 0; screenReturnSigs[si] && !g_guiGetScreenMethod; si++) {
            g_guiGetScreenMethod = env->GetMethodID(guiCls, screenMethodNames[ni], screenReturnSigs[si]);
            if (env->ExceptionCheck()) { env->ExceptionClear(); g_guiGetScreenMethod = nullptr; }
            if (g_guiGetScreenMethod) {
                std::string tn = ScreenTypeFromReturnSig(screenReturnSigs[si]);
                if (!tn.empty()) {
                    screenType = tn;
                    g_screenType = tn;
                }
                Log(std::string("Screen path: gui.screen() via ") + screenMethodNames[ni] + " type=" + tn);
                g_screenAccessPath = "gui.screen()";
            }
        }
    }

    if (!g_guiGetScreenMethod) {
        env->DeleteLocalRef(guiCls);
        env->DeleteLocalRef(guiObj);
        return false;
    }

    if (g_guiClass) {
        env->DeleteGlobalRef(g_guiClass);
        g_guiClass = nullptr;
    }
    g_guiClass = (jclass)env->NewGlobalRef(guiCls);

    if (!screenType.empty()) {
        std::string screenSig = "L" + screenType + ";";
        std::replace(screenSig.begin(), screenSig.end(), '.', '/');
        std::string fullSig = "(" + screenSig + ")V";
        g_guiSetScreenMethod = env->GetMethodID(guiCls, "setScreen", fullSig.c_str());
        if (env->ExceptionCheck()) { env->ExceptionClear(); g_guiSetScreenMethod = nullptr; }
        if (!g_guiSetScreenMethod) {
            g_guiSetScreenMethod = env->GetMethodID(guiCls, "method_1507", fullSig.c_str());
            if (env->ExceptionCheck()) { env->ExceptionClear(); g_guiSetScreenMethod = nullptr; }
        }
        if (g_guiSetScreenMethod) {
            Log(std::string("Gui.setScreen resolved: sig=") + fullSig);
        }
    }

    g_guiOpenChatScreenMethod = env->GetMethodID(guiCls, "openChatScreen", "(Ljava/lang/String;)V");
    if (env->ExceptionCheck()) { env->ExceptionClear(); g_guiOpenChatScreenMethod = nullptr; }
    if (g_guiOpenChatScreenMethod) Log("Gui.openChatScreen resolved");

    env->DeleteLocalRef(guiCls);
    env->DeleteLocalRef(guiObj);
    return true;
}

// The account path may load the helper from the socket thread, so it needs a
// loader reference that survives a remap: created once here, released only after
// that thread exited (Detach).
static void EnsureHelperCommandLoader(JNIEnv* env, jobject classLoader) {
    if (!env || !classLoader) return;
    LockGuard lk(g_helperHintsMtx);
    if (!g_helperCommandLoader) g_helperCommandLoader = env->NewGlobalRef(classLoader);
}

// Resolve the session helper as soon as the game loader is known, instead of on the
// first account command: the first switch must not race class resolution. Runs on
// the discovery thread (which already holds g_jniRemapMtx) and never sleeps; a
// loader that is not ready yet just leaves the helper unloaded.
static void WarmLoadSessionHelper(JNIEnv* env, jobject gcl, const std::string& mcName) {
    if (!env || !gcl) return;

    jvmtiEnv* jvmti = nullptr;
    if (!g_jvm || g_jvm->GetEnv(reinterpret_cast<void**>(&jvmti), JVMTI_VERSION_1_2) != JNI_OK)
        jvmti = nullptr;

    // Define the helper into the loader that defined Minecraft: a launcher or modded
    // client can hand out a context loader that cannot see the game classes, and the
    // helper then cannot resolve Minecraft at all. The reference ranks the game class's
    // own loader first for the same reason (lunar-cookies DiscoverClassLoaderCandidates,
    // tier 0).
    jobject preferred = nullptr;
    if (!SessionHelperBridge::IsLoaded() && jvmti) {
        preferred = ClassHints::FindGameClassLoader(env, jvmti);
        if (preferred) EnsureHelperCommandLoader(env, preferred);
    }
    jobject loader = preferred ? preferred : gcl;
    const bool loaded = AccountCommandRouter::LoadHelper(
        env, loader, mcName.empty() ? nullptr : mcName.c_str());
    if (preferred) env->DeleteLocalRef(preferred);
    if (!loaded) return;
    SessionHelperBridge::RegisterClientDrainHandler(env, lc::game::OnClientDrainMainThread);

    // Hand the helper the names this client actually uses instead of probing a guess
    // list: an interim or obfuscated client loads none of the guessed names, so the
    // helper fell back to its own list - on 1.8.9 that meant resolving a connect path
    // by luck. The reference implementation scans the loaded classes for the same
    // reason (lunar-cookies Bridge/bridge.cpp, DiscoverClassHints).
    //
    // hint()/hintConnect() are static synchronized in the helper, so Install() pushes the
    // names once and skips the loaded-class scan and the call on every later pass, which
    // keeps the helper monitor from being waited on under g_jniRemapMtx; Reset() re-arms
    // the scan after the teardown that unloaded the helper.
    if (jvmti) ClassHints::Install(env, jvmti);
}

// ===================== JNI DISCOVERY (ported from 1.8.9, adapted for 1.21) =====================
// Uses JVMTI to scan loaded classes, finds Minecraft by singleton pattern,
// discovers screen field by method hierarchy walking, finds ChatScreen + setScreen.
static bool DiscoverJniMappings(JNIEnv* env) {
    TRACE261_PATH("enter");
    // A discovery pass is an explicit mapping-generation boundary. Optional
    // lazy probes may safely retry once after this pass, including startup and
    // automatic recovery attempts that do not go through the full reset path.
    InterlockedIncrement(&g_mappingGeneration121);
    Log("Starting JNI discovery for 26.1...");

    // Get JVMTI
    jvmtiEnv* jvmti = nullptr;
    bool jvmtiReady = TRACE261_IF("jvmtiReady", (g_jvm->GetEnv((void**)&jvmti, JVMTI_VERSION_1_2) == JNI_OK && jvmti));
    if (!jvmtiReady) {
        Log("ERROR: Failed to get JVMTI"); return false;
    }
    jint classCount = 0; jclass* classes = nullptr;
    jvmti->GetLoadedClasses(&classCount, &classes);
    Log("Loaded classes: " + std::to_string(classCount));

    // Get game classloader
    jobject gcl = GetGameClassLoader(env);
    TRACE261_BRANCH("gameClassLoaderAvailable", gcl != nullptr);
    if (!gcl) { Log("ERROR: No game classloader found"); jvmti->Deallocate((unsigned char*)classes); return false; }
    Log("Game classloader found.");

    // Store classloader globally for later lazy class loads.
    if (!g_gameClassLoader) {
        g_gameClassLoader = env->NewGlobalRef(gcl);
        Log("Stored game classloader global ref.");
    }

    // Reflection setup
    jclass cClass = env->FindClass("java/lang/Class");
    jmethodID mGetName    = env->GetMethodID(cClass, "getName", "()Ljava/lang/String;");
    jmethodID mGetFields  = env->GetMethodID(cClass, "getDeclaredFields", "()[Ljava/lang/reflect/Field;");
    jmethodID mGetMethods = env->GetMethodID(cClass, "getDeclaredMethods", "()[Ljava/lang/reflect/Method;");
    jmethodID mGetSuper   = env->GetMethodID(cClass, "getSuperclass", "()Ljava/lang/Class;");

    jclass cField = env->FindClass("java/lang/reflect/Field");
    jmethodID mFType = env->GetMethodID(cField, "getType", "()Ljava/lang/Class;");
    jmethodID mFName = env->GetMethodID(cField, "getName", "()Ljava/lang/String;");
    jmethodID mFMod  = env->GetMethodID(cField, "getModifiers", "()I");

    jclass cMethod = env->FindClass("java/lang/reflect/Method");
    jmethodID mMName   = env->GetMethodID(cMethod, "getName", "()Ljava/lang/String;");
    jmethodID mMRet    = env->GetMethodID(cMethod, "getReturnType", "()Ljava/lang/Class;");
    jmethodID mMParams = env->GetMethodID(cMethod, "getParameterTypes", "()[Ljava/lang/Class;");
    jmethodID mMMod    = env->GetMethodID(cMethod, "getModifiers", "()I");

    jclass cMod = env->FindClass("java/lang/reflect/Modifier");
    jmethodID mIsStatic = env->GetStaticMethodID(cMod, "isStatic", "(I)Z");

    // ---- Step 1: Find Minecraft class by known name or singleton scan ----
    jclass mcClass = nullptr;
    std::string mcName;

    // Try known names first (prioritize unobfuscated 26.1 and Mojmap)
    const char* knownMC[] = {
        "net.minecraft.client.Minecraft",
        "net.minecraft.client.MinecraftClient",
        "net.minecraft.class_310",
        nullptr
    };
    for (int i = 0; knownMC[i]; i++) {
        jclass c = LoadClassWithLoader(env, gcl, knownMC[i]);
        TRACE261_BRANCH("mcKnownNameHit", c != nullptr);
        if (c) { mcClass = c; mcName = knownMC[i]; TRACE261_VALUE("mcClassSource", "known-name"); Log("Found MC by name: " + mcName); break; }
    }

    if (!mcClass) { Log("ERROR: Minecraft class not found"); jvmti->Deallocate((unsigned char*)classes); return false; }

    // ---- Step 2: Find MC singleton instance ----
    jobjectArray mcFields = (jobjectArray)env->CallObjectMethod(mcClass, mGetFields);
    jsize mcFC = env->GetArrayLength(mcFields);
    jfieldID singletonField = nullptr;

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
        std::string fn = cfn ? cfn : "";
        if (cfn) env->ReleaseStringUTFChars(jfn, cfn);
        if (isS && tn == mcName) {
            std::string sig = "L" + mcName + ";"; std::replace(sig.begin(), sig.end(), '.', '/');
            singletonField = env->GetStaticFieldID(mcClass, fn.c_str(), sig.c_str());
            if (env->ExceptionCheck()) env->ExceptionClear();
            Log("Singleton field: " + fn);
        }
    }
    TRACE261_BRANCH("singletonFieldResolved", singletonField != nullptr);
    if (!singletonField) { Log("ERROR: No singleton field"); jvmti->Deallocate((unsigned char*)classes); return false; }

    jobject mcInst = env->GetStaticObjectField(mcClass, singletonField);
    TRACE261_BRANCH("mcInstanceAvailable", mcInst != nullptr);
    if (!mcInst) { Log("ERROR: MC instance null"); jvmti->Deallocate((unsigned char*)classes); return false; }
    Log("Got Minecraft instance.");

    // Diagnostics disabled

    // ---- Step 3: Find screen field by direct names, then hierarchy walk ----
    // In 26.x some clients use Mojmap/official names, others use intermediary.
    std::string screenType;
    auto tryScreenField = [&](const char* fieldName, const char* fieldSig) -> bool {
        if (!fieldName || !fieldSig || g_screenField) return false;
        jfieldID fid = env->GetFieldID(mcClass, fieldName, fieldSig);
        if (env->ExceptionCheck()) { env->ExceptionClear(); fid = nullptr; }
        if (!fid) return false;

        g_screenField = fid;
        std::string tn = fieldSig;
        if (tn.size() > 2 && tn[0] == 'L' && tn.back() == ';') {
            tn = tn.substr(1, tn.size() - 2);
            std::replace(tn.begin(), tn.end(), '/', '.');
        }
        screenType = tn;
        g_screenType = tn;
        Log("Screen field (direct): " + std::string(fieldName) + " type=" + tn);
        return true;
    };

    const char* directScreenNames[] = {
        "field_1755",
        "screen",
        "currentScreen",
        nullptr
    };
    const char* directScreenSigs[] = {
        "Lnet/minecraft/class_437;",
        "Lnet/minecraft/client/gui/screen/Screen;",
        "Lnet/minecraft/client/gui/screens/Screen;",
        "Lnet/minecraft/client/gui/GuiScreen;",
        nullptr
    };
    for (int ni = 0; directScreenNames[ni] && !g_screenField; ni++) {
        for (int si = 0; directScreenSigs[si] && !g_screenField; si++) {
            bool hit = tryScreenField(directScreenNames[ni], directScreenSigs[si]);
            TRACE261_BRANCH("screenDirectLookupHit", hit);
        }
    }

    if (g_screenField && !screenType.empty()) {
        g_screenAccessPath = "legacy-field";
        TRACE261_VALUE("screenType", screenType);
    }

    // 26.2+: screen moved to Minecraft.gui.screen()
    if (!g_screenField) {
        if (ResolveGuiScreenPath(env, mcInst, mcClass, gcl, screenType)) {
            TRACE261_VALUE("screenType", screenType);
        }
    }

    if (screenType.empty() && HasScreenAccess()) {
        screenType = "net.minecraft.client.gui.screens.Screen";
        g_screenType = screenType;
    }

    if (g_screenField && !screenType.empty()) {
        TRACE261_VALUE("screenType", screenType);
    }

    // ---- Step 4: Find setScreen method (takes Screen type, returns void) ----
    // 1.21 Mojmap: setScreen(Screen)  |  1.8.9: displayGuiScreen(GuiScreen)
    if (!screenType.empty()) {
        std::string screenSig = "L" + screenType + ";";
        std::replace(screenSig.begin(), screenSig.end(), '.', '/');
        std::string fullSig = "(" + screenSig + ")V";

        // Prefer known method names first (Yarn commonly: method_1507).
        g_setScreenMethod = env->GetMethodID(mcClass, "setScreen", fullSig.c_str());
        if (env->ExceptionCheck()) { env->ExceptionClear(); g_setScreenMethod = nullptr; }
        TRACE261_BRANCH("setScreenPreferredSetScreenHit", g_setScreenMethod != nullptr);
        if (!g_setScreenMethod) {
            g_setScreenMethod = env->GetMethodID(mcClass, "method_1507", fullSig.c_str());
            if (env->ExceptionCheck()) { env->ExceptionClear(); g_setScreenMethod = nullptr; }
            TRACE261_BRANCH("setScreenPreferredMethod1507Hit", g_setScreenMethod != nullptr);
        }
        if (g_setScreenMethod) {
            Log(std::string("setScreen method (preferred): sig=") + fullSig);
        }

        // 26.2+: setScreen lives on Gui when not on Minecraft
        if (!g_setScreenMethod && g_guiClass && !g_guiSetScreenMethod) {
            g_guiSetScreenMethod = env->GetMethodID(g_guiClass, "setScreen", fullSig.c_str());
            if (env->ExceptionCheck()) { env->ExceptionClear(); g_guiSetScreenMethod = nullptr; }
            if (g_guiSetScreenMethod) Log(std::string("Gui.setScreen (late): sig=") + fullSig);
        }

    }

    // ---- Step 5: Find ChatScreen (subclass of Screen with String constructor) ----
    if (!screenType.empty()) {
        TRACE261_PATH("resolve-chat-screen");
        // Try known names first
        const char* knownChat[] = {
            "net.minecraft.client.gui.screens.ChatScreen",
            "net.minecraft.client.gui.GuiChat",
            "net.minecraft.class_408", // Fabric ChatScreen
            "net.minecraft.class_437", // Fabric Screen (fallback empty screen)
            nullptr
        };
        for (int i = 0; knownChat[i]; i++) {
            jclass c = LoadClassWithLoader(env, gcl, knownChat[i]);
            TRACE261_BRANCH("chatKnownNameClassHit", c != nullptr);
            if (c) {
                // Constructors vary in 1.21 clients (some take String, some String+bool, some empty).
                // Use reflection to find an allowed ctor and then resolve it to a jmethodID.
                jclass cClass = env->FindClass("java/lang/Class");
                jmethodID mGetCtors = cClass ? env->GetMethodID(cClass, "getDeclaredConstructors", "()[Ljava/lang/reflect/Constructor;") : nullptr;
                if (env->ExceptionCheck()) { env->ExceptionClear(); mGetCtors = nullptr; }

                jclass cCtor = env->FindClass("java/lang/reflect/Constructor");
                jmethodID mParams = cCtor ? env->GetMethodID(cCtor, "getParameterTypes", "()[Ljava/lang/Class;") : nullptr;
                if (env->ExceptionCheck()) { env->ExceptionClear(); mParams = nullptr; }

                jclass cString = env->FindClass("java/lang/String");
                jclass cBoolPrim = env->FindClass("java/lang/Boolean"); // only used for name; primitive check via class name

                int kind = -1;
                std::string sig;
                if (mGetCtors && mParams) {
                    jobjectArray ctors = (jobjectArray)env->CallObjectMethod(c, mGetCtors);
                    if (env->ExceptionCheck()) { env->ExceptionClear(); ctors = nullptr; }
                    if (ctors) {
                        jsize cc = env->GetArrayLength(ctors);
                        for (int ci = 0; ci < cc; ci++) {
                            jobject ctorObj = env->GetObjectArrayElement(ctors, ci);
                            if (!ctorObj) continue;
                            jobjectArray params = (jobjectArray)env->CallObjectMethod(ctorObj, mParams);
                            if (env->ExceptionCheck()) { env->ExceptionClear(); params = nullptr; }
                            if (!params) { env->DeleteLocalRef(ctorObj); continue; }

                            jsize pc = env->GetArrayLength(params);
                            if (pc == 0) {
                                kind = 0; sig = "()V";
                            } else if (pc == 1) {
                                jclass p0 = (jclass)env->GetObjectArrayElement(params, 0);
                                if (p0 && cString && env->IsAssignableFrom(p0, cString)) {
                                    kind = 1; sig = "(Ljava/lang/String;)V";
                                }
                                if (p0) env->DeleteLocalRef(p0);
                            } else if (pc == 2) {
                                jclass p0 = (jclass)env->GetObjectArrayElement(params, 0);
                                jclass p1 = (jclass)env->GetObjectArrayElement(params, 1);
                                std::string p1n = p1 ? GetClassNameFromClass(env, p1) : "";
                                if (p0 && cString && env->IsAssignableFrom(p0, cString) && (p1n == "boolean" || p1n == "java.lang.Boolean")) {
                                    kind = 2; sig = "(Ljava/lang/String;Z)V";
                                }
                                if (p0) env->DeleteLocalRef(p0);
                                if (p1) env->DeleteLocalRef(p1);
                            }

                            env->DeleteLocalRef(params);
                            env->DeleteLocalRef(ctorObj);
                            if (kind != -1) break;
                        }
                        env->DeleteLocalRef(ctors);
                    }
                }

                if (cBoolPrim) env->DeleteLocalRef(cBoolPrim);
                if (cString) env->DeleteLocalRef(cString);
                if (cCtor) env->DeleteLocalRef(cCtor);
                if (cClass) env->DeleteLocalRef(cClass);

                if (kind != -1) {
                    jmethodID ctor = env->GetMethodID(c, "<init>", sig.c_str());
                    if (env->ExceptionCheck()) { env->ExceptionClear(); ctor = nullptr; }
                    if (ctor) {
                        if (g_chatScreenClass) {
                            env->DeleteGlobalRef(g_chatScreenClass);
                            g_chatScreenClass = nullptr;
                        }
                        g_chatScreenClass = (jclass)env->NewGlobalRef(c);
                        g_chatScreenCtor  = ctor;
                        g_chatCtorKind    = kind;
                        TRACE261_VALUE("chatScreenSource", knownChat[i]);
                        Log("Found ChatScreen by name: " + std::string(knownChat[i]) + " ctorSig=" + sig);
                        break;
                    }
                }
            }
        }
    }

    // ---- Step 6: Find options field and FOV ----
    const char* optionsNames[] = { "options", "field_1690", nullptr };
    for (int i = 0; optionsNames[i] && !g_optionsField_121; i++) {
        const char* optionsSigs[] = { "Lnet/minecraft/client/Options;", "Lnet/minecraft/class_315;", nullptr };
        for (int si = 0; optionsSigs[si] && !g_optionsField_121; si++) {
            g_optionsField_121 = env->GetFieldID(mcClass, optionsNames[i], optionsSigs[si]);
            if (env->ExceptionCheck()) { env->ExceptionClear(); g_optionsField_121 = nullptr; }
        }
        if (g_optionsField_121) Log("Found options field: " + std::string(optionsNames[i]));
    }

    if (g_optionsField_121) {
        jobject optsObj = env->GetObjectField(mcInst, g_optionsField_121);
        if (optsObj && !env->ExceptionCheck()) {
            jclass optsCls = env->GetObjectClass(optsObj);
            const char* fovNames[] = { "fov", "field_1903", nullptr };
            for (int i = 0; fovNames[i] && !g_fovField_121; i++) {
                const char* fovSigs[] = { "Lnet/minecraft/client/OptionInstance;", "Lnet/minecraft/class_7172;", nullptr };
                for (int si = 0; fovSigs[si] && !g_fovField_121; si++) {
                    g_fovField_121 = env->GetFieldID(optsCls, fovNames[i], fovSigs[si]);
                    if (env->ExceptionCheck()) { env->ExceptionClear(); g_fovField_121 = nullptr; }
                }
                if (g_fovField_121) {
                    Log("Found fov field: " + std::string(fovNames[i]));
                    // Resolve OptionInstance.get() / SimpleOption.getValue()
                    jclass optInstCls = LoadClassWithLoader(env, gcl, "net.minecraft.client.OptionInstance");
                    if (!optInstCls) optInstCls = LoadClassWithLoader(env, gcl, "net.minecraft.class_7172");
                    if (optInstCls) {
                        g_simpleOptionGet_121 = env->GetMethodID(optInstCls, "get", "()Ljava/lang/Object;");
                        if (env->ExceptionCheck()) { env->ExceptionClear(); g_simpleOptionGet_121 = env->GetMethodID(optInstCls, "method_41753", "()Ljava/lang/Object;"); if (env->ExceptionCheck()) env->ExceptionClear(); }
                        env->DeleteLocalRef(optInstCls);
                    }
                }
            }
            env->DeleteLocalRef(optsCls);
            env->DeleteLocalRef(optsObj);
        } else if (env->ExceptionCheck()) env->ExceptionClear();
    }

    // ---- Step 7: Store globals ----
    if (g_mcInstance) {
        env->DeleteGlobalRef(g_mcInstance);
        g_mcInstance = nullptr;
    }
    g_mcInstance = env->NewGlobalRef(mcInst);
    g_stateJniReady = (g_mcInstance != nullptr && HasScreenAccess());

    // What the inbound socket thread may use. g_mcInstance and g_gameClassLoader
    // above are replaced/deleted by the next remap, so the account path gets the
    // binary class name and a loader reference that outlives remaps instead.
    SetMcClassNameHint(mcName);
    EnsureHelperCommandLoader(env, gcl);
    WarmLoadSessionHelper(env, gcl, mcName);
    bool hasSetScreen = (g_setScreenMethod != nullptr || g_guiSetScreenMethod != nullptr);
    bool hasChatPath = ((g_chatScreenClass != nullptr && g_chatScreenCtor != nullptr) || g_guiOpenChatScreenMethod != nullptr);
    g_chatJniReady  = hasSetScreen && hasChatPath;
    if (!g_screenAccessPath.empty()) {
        Log("Screen access path: " + g_screenAccessPath);
    } else if (!HasScreenAccess()) {
        Log("WARNING: Screen access unresolved (no legacy field or gui.screen())");
    }
    TRACE261_BRANCH("stateJniReady", g_stateJniReady);
    TRACE261_BRANCH("chatJniReady", g_chatJniReady);


    if (!g_renderSystemClass_121) {
        Log("Attempting to load RenderSystem class...");
        jclass rsCls = LoadClassWithLoader(env, gcl, "com.mojang.blaze3d.systems.RenderSystem");
        if (rsCls) {
            Log("Loaded RenderSystem class");
            g_renderSystemClass_121 = (jclass)env->NewGlobalRef(rsCls);
            
            Log("Trying getProjectionMatrix() -> Matrix4f");
            const char* projMethodNames[] = {
                "getProjectionMatrix", "getProjectionMatrixCopy", nullptr
            };
            for (int i = 0; projMethodNames[i] && !g_getProjectionMatrix_121; i++) {
                g_getProjectionMatrix_121 = env->GetStaticMethodID(rsCls, projMethodNames[i], "()Lorg/joml/Matrix4f;");
                if (g_getProjectionMatrix_121) {
                    Log(std::string("Found ") + projMethodNames[i] + " with JOML Matrix4f signature");
                } else {
                    env->ExceptionClear();
                }
            }
            if (!g_getProjectionMatrix_121) {
                Log("Trying getProjectionMatrix() -> Minecraft Matrix4f");
                g_getProjectionMatrix_121 = env->GetStaticMethodID(rsCls, "getProjectionMatrix", "()Lnet/minecraft/class_10366;");
                if (g_getProjectionMatrix_121) {
                    Log("Found getProjectionMatrix with Minecraft Matrix4f signature");
                } else {
                    env->ExceptionClear();
                    Log("Trying projectionMatrix static field (Mojmap)");
                    g_projectionMatrixField_121 = env->GetStaticFieldID(rsCls, "projectionMatrix", "Lorg/joml/Matrix4f;");
                    if (g_projectionMatrixField_121 && !env->ExceptionCheck()) {
                        Log("Found projectionMatrix as static field");
                    } else {
                        env->ExceptionClear();
                        g_projectionMatrixField_121 = nullptr;
                        Log("WARNING: getProjectionMatrix not found as method or field");
                    }
                }
            }
            
            Log("Trying getModelViewMatrix() -> Matrix4f");
            const char* viewMethodNames[] = {
                "getModelViewMatrix", "getModelViewMatrixCopy", nullptr
            };
            for (int i = 0; viewMethodNames[i] && !g_getModelViewMatrix_121; i++) {
                g_getModelViewMatrix_121 = env->GetStaticMethodID(rsCls, viewMethodNames[i], "()Lorg/joml/Matrix4f;");
                if (g_getModelViewMatrix_121) {
                    Log(std::string("Found ") + viewMethodNames[i]);
                } else {
                    env->ExceptionClear();
                }
            }
            if (!g_getModelViewMatrix_121) {
                g_modelViewMatrixField_121 = env->GetStaticFieldID(rsCls, "modelViewMatrix", "Lorg/joml/Matrix4f;");
                if (g_modelViewMatrixField_121 && !env->ExceptionCheck()) {
                    Log("Found modelViewMatrix as static field");
                } else {
                    env->ExceptionClear();
                    g_modelViewMatrixField_121 = nullptr;
                    Log("WARNING: getModelViewMatrix not found");
                }
            }
            env->DeleteLocalRef(rsCls);
        } else {
            if (env->ExceptionCheck()) env->ExceptionClear();
            Log("WARNING: Could not load RenderSystem class");
        }
    }

    if (!g_matrix4fClass_121) {
        jclass m4Cls = LoadClassWithLoader(env, gcl, "org.joml.Matrix4f");
        if (m4Cls) {
            g_matrix4fClass_121 = (jclass)env->NewGlobalRef(m4Cls);
            g_matrixM00 = env->GetFieldID(m4Cls, "m00", "F"); g_matrixM01 = env->GetFieldID(m4Cls, "m01", "F"); g_matrixM02 = env->GetFieldID(m4Cls, "m02", "F"); g_matrixM03 = env->GetFieldID(m4Cls, "m03", "F");
            g_matrixM10 = env->GetFieldID(m4Cls, "m10", "F"); g_matrixM11 = env->GetFieldID(m4Cls, "m11", "F"); g_matrixM12 = env->GetFieldID(m4Cls, "m12", "F"); g_matrixM13 = env->GetFieldID(m4Cls, "m13", "F");
            g_matrixM20 = env->GetFieldID(m4Cls, "m20", "F"); g_matrixM21 = env->GetFieldID(m4Cls, "m21", "F"); g_matrixM22 = env->GetFieldID(m4Cls, "m22", "F"); g_matrixM23 = env->GetFieldID(m4Cls, "m23", "F");
            g_matrixM30 = env->GetFieldID(m4Cls, "m30", "F"); g_matrixM31 = env->GetFieldID(m4Cls, "m31", "F"); g_matrixM32 = env->GetFieldID(m4Cls, "m32", "F"); g_matrixM33 = env->GetFieldID(m4Cls, "m33", "F");
            if (!g_matrixGetFloatArray_121) {
                g_matrixGetFloatArray_121 = env->GetMethodID(m4Cls, "get", "([F)[F");
                if (env->ExceptionCheck()) { env->ExceptionClear(); g_matrixGetFloatArray_121 = nullptr; }
            }
            g_matrix4fCtor_121 = env->GetMethodID(m4Cls, "<init>", "()V");
            if (env->ExceptionCheck()) { env->ExceptionClear(); g_matrix4fCtor_121 = nullptr; }
            if (env->ExceptionCheck()) env->ExceptionClear();
            env->DeleteLocalRef(m4Cls);
        } else {
            if (env->ExceptionCheck()) env->ExceptionClear();
        }
    }

    // Resolve GameRenderer to get Camera without invoking crashing reflection scans.
    if (!g_gameRendererField_121) {
        TRACE261_PATH("resolve-gamerenderer-field");
        const char* gameRendererSigs[] = {
            "Lnet/minecraft/class_757;",
            "Lnet/minecraft/client/render/GameRenderer;",
            "Lnet/minecraft/client/renderer/GameRenderer;",
            nullptr
        };
        for (int i = 0; gameRendererSigs[i] && !g_gameRendererField_121; i++) {
            Log(std::string("Trying GameRenderer sig: ") + gameRendererSigs[i]);
            g_gameRendererField_121 = FindFieldByType(env, mcClass, gameRendererSigs[i]);
            if (g_gameRendererField_121) {
                TRACE261_VALUE("gameRendererFieldSource", gameRendererSigs[i]);
                Log("Found GameRenderer field with sig: " + std::string(gameRendererSigs[i]));
            }
        }
        if (!g_gameRendererField_121) {
            Log("WARNING: GameRenderer field not found with any known signature");
        }
    }
    if (g_gameRendererField_121) {
        jclass grCls = nullptr;
        const char* gameRendererNames[] = {
            "net.minecraft.class_757",
            "net.minecraft.client.render.GameRenderer",
            "net.minecraft.client.renderer.GameRenderer",
            nullptr
        };
        for (int i = 0; gameRendererNames[i] && !grCls; i++) {
            Log(std::string("Trying to load GameRenderer class: ") + gameRendererNames[i]);
            grCls = LoadClassWithLoader(env, gcl, gameRendererNames[i]);
            if (env->ExceptionCheck()) { env->ExceptionClear(); grCls = nullptr; }
            if (grCls) {
                TRACE261_VALUE("gameRendererClassSource", gameRendererNames[i]);
                Log("Loaded GameRenderer class: " + std::string(gameRendererNames[i]));
            }
        }
        if (grCls) {
            const char* projectionNames[] = { "getBasicProjectionMatrix", "method_22973", nullptr };
            for (int i = 0; projectionNames[i] && !g_gameRendererBasicProjectionMatrix_121; i++) {
                g_gameRendererBasicProjectionMatrix_121 = env->GetMethodID(
                    grCls, projectionNames[i], "(F)Lorg/joml/Matrix4f;");
                if (env->ExceptionCheck()) {
                    env->ExceptionClear();
                    g_gameRendererBasicProjectionMatrix_121 = nullptr;
                }
                if (g_gameRendererBasicProjectionMatrix_121) {
                    Log(std::string("Found GameRenderer projection method: ") + projectionNames[i]);
                }
            }
            if (!g_gameRendererProjectPointToScreen_121) {
                lc::EnsureMethodIDAnySig(env, grCls, &g_gameRendererProjectPointToScreen_121,
                    {"projectPointToScreen", "method_70778"}, {"(Lnet/minecraft/world/phys/Vec3;)Lnet/minecraft/world/phys/Vec3;", "(Lnet/minecraft/class_243;)Lnet/minecraft/class_243;"});
                if (g_gameRendererProjectPointToScreen_121) Log("Found GameRenderer point projection method");
            }
            const char* cameraFieldNames[] = { "field_18765", "camera", "mainCamera", "f_109099_", nullptr };
            const char* cameraFieldSigs[] = {
                "Lnet/minecraft/class_4184;",
                "Lnet/minecraft/client/render/Camera;",
                "Lnet/minecraft/client/renderer/Camera;",
                "Lcom/mojang/blaze3d/platform/Camera;",
                nullptr
            };
            for (int ni = 0; cameraFieldNames[ni] && !g_gameRendererCameraField_121; ni++) {
                for (int si = 0; cameraFieldSigs[si] && !g_gameRendererCameraField_121; si++) {
                    Log(std::string("Trying camera field: ") + cameraFieldNames[ni] + " sig: " + cameraFieldSigs[si]);
                    g_gameRendererCameraField_121 = env->GetFieldID(grCls, cameraFieldNames[ni], cameraFieldSigs[si]);
                    if (env->ExceptionCheck()) { env->ExceptionClear(); g_gameRendererCameraField_121 = nullptr; }
                    else if (g_gameRendererCameraField_121) {
                        TRACE261_VALUE("cameraFieldSource", std::string(cameraFieldNames[ni]) + "|" + cameraFieldSigs[si]);
                        Log(std::string("Found camera field: ") + cameraFieldNames[ni] + " with sig: " + cameraFieldSigs[si]);
                        break;
                    }
                }
            }
            
            // Reflection scan fallback: find first field with "Camera" in its type
            if (!g_gameRendererCameraField_121) {
                TRACE261_PATH("camera-field-reflection-fallback");
                Log("Scanning GameRenderer fields via reflection...");
                jclass cClass = env->FindClass("java/lang/Class");
                jclass cField = env->FindClass("java/lang/reflect/Field");
                jmethodID mGetFields = cClass ? env->GetMethodID(cClass, "getDeclaredFields", "()[Ljava/lang/reflect/Field;") : nullptr;
                jmethodID mFType = cField ? env->GetMethodID(cField, "getType", "()Ljava/lang/Class;") : nullptr;
                jmethodID mFName = cField ? env->GetMethodID(cField, "getName", "()Ljava/lang/String;") : nullptr;
                if (env->ExceptionCheck()) env->ExceptionClear();
                
                if (mGetFields && mFType && mFName) {
                    jobjectArray fields = (jobjectArray)env->CallObjectMethod(grCls, mGetFields);
                    if (fields && !env->ExceptionCheck()) {
                        jsize fc = env->GetArrayLength(fields);
                        for (int i = 0; i < fc && !g_gameRendererCameraField_121; i++) {
                            jobject fld = env->GetObjectArrayElement(fields, i);
                            if (!fld) continue;
                            
                            jclass ftype = (jclass)env->CallObjectMethod(fld, mFType);
                            jstring fname = (jstring)env->CallObjectMethod(fld, mFName);
                            if (env->ExceptionCheck()) { env->ExceptionClear(); continue; }
                            
                            std::string ftypeName = ftype ? GetClassNameFromClass(env, ftype) : "";
                            const char* fnameC = fname ? env->GetStringUTFChars(fname, nullptr) : nullptr;
                            std::string fnameStr = fnameC ? fnameC : "";
                            if (fnameC) env->ReleaseStringUTFChars(fname, fnameC);
                            
                            if (ftypeName.find("Camera") != std::string::npos || ftypeName.find("camera") != std::string::npos) {
                                Log("Found Camera-like field via reflection: " + fnameStr + " type=" + ftypeName);
                                // Try to get the field ID using the discovered name
                                std::string sig = "L" + ftypeName + ";";
                                std::replace(sig.begin(), sig.end(), '.', '/');
                                g_gameRendererCameraField_121 = env->GetFieldID(grCls, fnameStr.c_str(), sig.c_str());
                                if (env->ExceptionCheck()) { 
                                    env->ExceptionClear(); 
                                    g_gameRendererCameraField_121 = nullptr; 
                                } else if (g_gameRendererCameraField_121) {
                                    TRACE261_VALUE("cameraFieldSource", std::string("reflection|") + fnameStr + "|" + sig);
                                    Log("Successfully got field ID for camera field");
                                    break;
                                }
                            }
                            
                            if (ftype) env->DeleteLocalRef(ftype);
                            if (fname) env->DeleteLocalRef(fname);
                            env->DeleteLocalRef(fld);
                        }
                        env->DeleteLocalRef(fields);
                    } else if (env->ExceptionCheck()) env->ExceptionClear();
                }
                if (cClass) env->DeleteLocalRef(cClass);
                if (cField) env->DeleteLocalRef(cField);
            }
            
            if (!g_gameRendererCameraField_121) {
                Log("WARNING: Camera field not found in GameRenderer even after reflection scan");
            }
            env->DeleteLocalRef(grCls);
        } else {
            Log("WARNING: Could not load GameRenderer class");
        }
    }

    // Get Camera class by actually getting the camera instance from GameRenderer
    jclass camCls = nullptr;
    if (!camCls && g_gameRendererCameraField_121 && g_gameRendererField_121) {
        TRACE261_PATH("camera-class-runtime-path");
        Log("Getting Camera class from runtime instance...");
        jobject grObj = env->GetObjectField(g_mcInstance, g_gameRendererField_121);
        if (grObj && !env->ExceptionCheck()) {
            jobject camObj = env->GetObjectField(grObj, g_gameRendererCameraField_121);
            if (camObj && !env->ExceptionCheck()) {
                camCls = env->GetObjectClass(camObj);
                if (camCls) {
                    std::string camClassName = GetClassNameFromClass(env, camCls);
                    Log("Got Camera class from runtime instance: " + camClassName);
                }
                env->DeleteLocalRef(camObj);
            } else if (env->ExceptionCheck()) {
                env->ExceptionClear();
            }
            env->DeleteLocalRef(grObj);
        } else if (env->ExceptionCheck()) {
            env->ExceptionClear();
        }
    }
    
    if (camCls) {
        g_cameraClass_121 = (jclass)env->NewGlobalRef(camCls);
        
        // Try direct field lookups first
        const char* cameraPosNames[] = { "field_18712", "pos", "position", "f_90570_", nullptr };
        const char* cameraPosSigs[] = {
            "Lnet/minecraft/class_243;",
            "Lnet/minecraft/util/math/Vec3d;",
            "Lnet/minecraft/world/phys/Vec3;",
            "Lorg/joml/Vector3f;",
            nullptr
        };
        for (int ni = 0; cameraPosNames[ni] && !g_cameraPosF_121; ni++) {
            for (int si = 0; cameraPosSigs[si] && !g_cameraPosF_121; si++) {
                Log(std::string("Trying camera pos field: ") + cameraPosNames[ni] + " sig: " + cameraPosSigs[si]);
                g_cameraPosF_121 = env->GetFieldID(camCls, cameraPosNames[ni], cameraPosSigs[si]);
                if (env->ExceptionCheck()) { env->ExceptionClear(); g_cameraPosF_121 = nullptr; }
                else if (g_cameraPosF_121) {
                    TRACE261_VALUE("cameraPosFieldSource", std::string(cameraPosNames[ni]) + "|" + cameraPosSigs[si]);
                    Log(std::string("Found camera pos field: ") + cameraPosNames[ni] + " with sig: " + cameraPosSigs[si]);
                    break;
                }
            }
        }
        
        const char* yawNames[] = { "yaw", "yRot", "field_18718", "f_90571_", "yRotation", "field_18715", nullptr };
        for (int i = 0; yawNames[i] && !g_cameraYawF_121; i++) {
            Log(std::string("Trying camera yaw field: ") + yawNames[i]);
            g_cameraYawF_121 = env->GetFieldID(camCls, yawNames[i], "F");
            if (env->ExceptionCheck()) { env->ExceptionClear(); g_cameraYawF_121 = nullptr; }
            else if (g_cameraYawF_121) {
                Log(std::string("Found camera yaw field: ") + yawNames[i]);
                break;
            }
        }

        const char* pitchNames[] = { "pitch", "xRot", "field_18717", "f_90572_", "xRotation", "field_18714", nullptr };
        for (int i = 0; pitchNames[i] && !g_cameraPitchF_121; i++) {
            Log(std::string("Trying camera pitch field: ") + pitchNames[i]);
            g_cameraPitchF_121 = env->GetFieldID(camCls, pitchNames[i], "F");
            if (env->ExceptionCheck()) { env->ExceptionClear(); g_cameraPitchF_121 = nullptr; }
            else if (g_cameraPitchF_121) {
                Log(std::string("Found camera pitch field: ") + pitchNames[i]);
                break;
            }
        }

        lc::EnsureMethodID(env, camCls, &g_cameraGetYawMethod_121, {"getYaw", "method_19330"}, "()F");
        lc::EnsureMethodID(env, camCls, &g_cameraGetPitchMethod_121, {"getPitch", "method_19329"}, "()F");

        env->DeleteLocalRef(camCls);
    } else {
        Log("WARNING: Could not load Camera class");
    }

    // Get Vec3d class from camera position field if we found it
    jclass vecCls = nullptr;
    if (g_cameraPosF_121 && g_cameraClass_121 && g_gameRendererField_121 && g_gameRendererCameraField_121) {
        Log("Getting Vec3d class from camera position runtime instance...");
        jobject grObj = env->GetObjectField(g_mcInstance, g_gameRendererField_121);
        if (grObj && !env->ExceptionCheck()) {
            jobject camObj = env->GetObjectField(grObj, g_gameRendererCameraField_121);
            if (camObj && !env->ExceptionCheck()) {
                jobject posObj = env->GetObjectField(camObj, g_cameraPosF_121);
                if (posObj && !env->ExceptionCheck()) {
                    vecCls = env->GetObjectClass(posObj);
                    if (vecCls) {
                        std::string vecClassName = GetClassNameFromClass(env, vecCls);
                        Log("Got Vec3d class from runtime instance: " + vecClassName);
                    }
                    env->DeleteLocalRef(posObj);
                } else if (env->ExceptionCheck()) {
                    env->ExceptionClear();
                }
                env->DeleteLocalRef(camObj);
            } else if (env->ExceptionCheck()) {
                env->ExceptionClear();
            }
            env->DeleteLocalRef(grObj);
        } else if (env->ExceptionCheck()) {
            env->ExceptionClear();
        }
    }
    
    if (vecCls) {
        g_vec3dClass_121 = (jclass)env->NewGlobalRef(vecCls);
        g_vec3dCtor_121 = env->GetMethodID(vecCls, "<init>", "(DDD)V");
        if (env->ExceptionCheck()) { env->ExceptionClear(); g_vec3dCtor_121 = nullptr; }
        const char* vecXNames[] = { "field_1352", "x", "f_82479_", "xCoord", nullptr };
        const char* vecYNames[] = { "field_1351", "y", "f_82480_", "yCoord", nullptr };
        const char* vecZNames[] = { "field_1350", "field_1353", "z", "f_82481_", "zCoord", nullptr };
        
        // Try both double and float types
        for (int i = 0; vecXNames[i] && !g_vec3dX_121; i++) {
            Log(std::string("Trying Vec3d x field: ") + vecXNames[i]);
            g_vec3dX_121 = env->GetFieldID(vecCls, vecXNames[i], "D");
            if (env->ExceptionCheck()) { env->ExceptionClear(); g_vec3dX_121 = nullptr; }
            else if (g_vec3dX_121) {
                Log(std::string("Found Vec3d x field (double): ") + vecXNames[i]);
                break;
            }
        }
        for (int i = 0; vecYNames[i] && !g_vec3dY_121; i++) {
            Log(std::string("Trying Vec3d y field: ") + vecYNames[i]);
            g_vec3dY_121 = env->GetFieldID(vecCls, vecYNames[i], "D");
            if (env->ExceptionCheck()) { env->ExceptionClear(); g_vec3dY_121 = nullptr; }
            else if (g_vec3dY_121) {
                Log(std::string("Found Vec3d y field (double): ") + vecYNames[i]);
                break;
            }
        }
        for (int i = 0; vecZNames[i] && !g_vec3dZ_121; i++) {
            Log(std::string("Trying Vec3d z field: ") + vecZNames[i]);
            g_vec3dZ_121 = env->GetFieldID(vecCls, vecZNames[i], "D");
            if (env->ExceptionCheck()) { env->ExceptionClear(); g_vec3dZ_121 = nullptr; }
            else if (g_vec3dZ_121) {
                Log(std::string("Found Vec3d z field (double): ") + vecZNames[i]);
                break;
            }
        }
        env->DeleteLocalRef(vecCls);
    } else {
        Log("WARNING: Could not load Vec3d class");
    }

    // Resolve world/player early so background threads can detect in-world state.
    EnsureClosestPlayerCaches(env);
    if (!g_worldField_121) {
        TryResolveWorldFieldByReflection(env, mcClass);
    }
    Log(std::string("Mapped world=") + (g_worldField_121 ? "1" : "0") +
        " player=" + (g_playerField_121 ? "1" : "0"));

    // Resolution diagnostics
    Log(std::string("Mapped GameRenderer=") + (g_gameRendererField_121 ? "1" : "0") + 
        ", cameraField=" + (g_gameRendererCameraField_121 ? "1" : "0"));
    Log(std::string("Mapped camPos=") + (g_cameraPosF_121 ? "1" : "0") +
        ", camYaw=" + (g_cameraYawF_121 || g_cameraGetYawMethod_121 ? "1" : "0") +
        ", camPitch=" + (g_cameraPitchF_121 || g_cameraGetPitchMethod_121 ? "1" : "0"));
    Log(std::string("Mapped vec3dX=") + (g_vec3dX_121 ? "1" : "0") +
        ", vec3dY=" + (g_vec3dY_121 ? "1" : "0") +
        ", vec3dZ=" + (g_vec3dZ_121 ? "1" : "0"));
    Log(std::string("Mapped RenderSystem=") + (g_renderSystemClass_121 ? "1" : "0") +
        ", getProj=" + (g_getProjectionMatrix_121 || g_projectionMatrixField_121 ? "1" : "0") +
        ", getModelView=" + (g_getModelViewMatrix_121 || g_modelViewMatrixField_121 ? "1" : "0"));
    Log(std::string("Mapped Matrix4f=") + (g_matrix4fClass_121 ? "1" : "0") +
        ", getFloatArray=" + (g_matrixGetFloatArray_121 ? "1" : "0") +
        ", m00=" + (g_matrixM00 ? "1" : "0") + " m11=" + (g_matrixM11 ? "1" : "0") +
        " m22=" + (g_matrixM22 ? "1" : "0") + " m33=" + (g_matrixM33 ? "1" : "0"));

    Log("Discovery complete: stateJniReady=" + std::string(g_stateJniReady ? "true" : "false")
        + " chatJniReady=" + std::string(g_chatJniReady ? "true" : "false"));

    jvmti->Deallocate((unsigned char*)classes);
    return true;
}

// ===================== JNI GAME STATE READING =====================
// Called from ChestScanThreadProc (background thread) every 50ms — NOT from the render thread.
// Moving this here eliminates CallObjectMethod (getSuperclass, getMainHandStack, etc.) from the
// render thread which caused nvoglv64.dll AVX2 crashes (see 1.21_MAPPINGS.md).
static bool IsInWorldNow(JNIEnv* env) {
    TRACE261_PATH("enter");
    bool prerequisites = TRACE261_IF("prerequisitesMet", (env && g_mcInstance));
    if (!prerequisites) return false;
    if (!g_worldField_121) {
        TRACE261_PATH("resolve-world-field");
        jclass mcCls = env->GetObjectClass(g_mcInstance);
        if (mcCls) {
            const char* worldNames[] = { "field_1687", "world", "level", "f_91073_", nullptr };
            const char* worldSigs[] = {
                "Lnet/minecraft/class_638;",
                "Lnet/minecraft/client/multiplayer/ClientLevel;",
                "Lnet/minecraft/client/world/ClientWorld;",
                "Lnet/minecraft/world/level/Level;",
                nullptr
            };
            // This runs from the 50 ms in-world poll, so an unresolved mapping used to
            // write 4x4 probe lines plus a warning every tick: one Fabric session left
            // ~70k of those lines in a 5 MB log. Keep the first probe verbose - that is
            // the trace worth having when a new mapping set lands - then repeat the
            // burst at most once every 30 s.
            static DWORD s_lastWorldProbeLogMs = 0;
            static bool s_worldProbeLogged = false;
            const DWORD worldProbeNow = GetTickCount();
            const bool logWorldProbe =
                (!s_worldProbeLogged || (worldProbeNow - s_lastWorldProbeLogMs) >= 30000);
            if (logWorldProbe) {
                s_worldProbeLogged = true;
                s_lastWorldProbeLogMs = worldProbeNow;
            }
            for (int ni = 0; worldNames[ni] && !g_worldField_121; ni++) {
                for (int si = 0; worldSigs[si] && !g_worldField_121; si++) {
                    if (logWorldProbe)
                        Log(std::string("Trying world field: ") + worldNames[ni] + " sig: " + worldSigs[si]);
                    g_worldField_121 = env->GetFieldID(mcCls, worldNames[ni], worldSigs[si]);
                    if (env->ExceptionCheck()) { env->ExceptionClear(); g_worldField_121 = nullptr; }
                    else if (g_worldField_121) {
                        TRACE261_VALUE("worldFieldSource", std::string(worldNames[ni]) + "|" + worldSigs[si]);
                        Log(std::string("Found world field: ") + worldNames[ni] + " with sig: " + worldSigs[si]);
                        break;
                    }
                }
            }
            if (!g_worldField_121) {
                if (logWorldProbe)
                    Log("WARNING: World field unresolved from known names/signatures.");
            }
            env->DeleteLocalRef(mcCls);
        }
    }
    TRACE261_BRANCH("worldFieldResolved", g_worldField_121 != nullptr);
    if (!g_worldField_121) {
        jclass mcCls = env->GetObjectClass(g_mcInstance);
        if (mcCls) {
            TryResolveWorldFieldByReflection(env, mcCls);
            env->DeleteLocalRef(mcCls);
        }
    }
    if (!g_worldField_121 && g_playerField_121) {
        jobject playerCheck = env->GetObjectField(g_mcInstance, g_playerField_121);
        if (env->ExceptionCheck()) { env->ExceptionClear(); playerCheck = nullptr; }
        if (playerCheck) {
            env->DeleteLocalRef(playerCheck);
            static bool s_playerWorldFallbackDiag = false;
            if (!s_playerWorldFallbackDiag) {
                s_playerWorldFallbackDiag = true;
                Log("In-world check: using localPlayer fallback (world field unresolved).");
            }
            return true;
        }
    }
    if (!g_worldField_121) return false;
    jobject worldCheck = env->GetObjectField(g_mcInstance, g_worldField_121);
    if (env->ExceptionCheck()) { env->ExceptionClear(); worldCheck = nullptr; }
    if (!worldCheck) {
        static bool s_worldNullDiag = false;
        if (!s_worldNullDiag) {
            s_worldNullDiag = true;
            Log("WARNING: World field found but is null (not in world yet)");
        }
        return false;
    }
    env->DeleteLocalRef(worldCheck);
    
    static bool s_worldFoundDiag = false;
    if (!s_worldFoundDiag) {
        s_worldFoundDiag = true;
        Log("World field is non-null, inWorld should be true");
    }
    return true;
}

static void EnsureHudTextFields(JNIEnv* env, jclass mcCls, jobject hudObj) {
    TRACE261_PATH("enter");
    bool prerequisites = TRACE261_IF("prerequisitesMet", (env && mcCls));
    if (!prerequisites) return;

    if (!g_inGameHudField_121) {
        TRACE261_PATH("resolve-ingamehud-field");
        const char* hudSigs[] = {
            "Lnet/minecraft/class_329;",
            "Lnet/minecraft/client/gui/Gui;",
            "Lnet/minecraft/client/gui/hud/InGameHud;",
            nullptr
        };
        for (int si = 0; hudSigs[si] && !g_inGameHudField_121; si++) {
            const char* hudNames[] = { "gui", "inGameHud", "field_1705", nullptr };
            for (int ni = 0; hudNames[ni] && !g_inGameHudField_121; ni++) {
                g_inGameHudField_121 = env->GetFieldID(mcCls, hudNames[ni], hudSigs[si]);
                if (env->ExceptionCheck()) { env->ExceptionClear(); g_inGameHudField_121 = nullptr; }
                TRACE261_BRANCH("inGameHudFieldCandidateHit", g_inGameHudField_121 != nullptr);
                if (g_inGameHudField_121) TRACE261_VALUE("inGameHudFieldSource", std::string(hudNames[ni]) + "|" + hudSigs[si]);
            }
        }
    }

    TRACE261_BRANCH("hudObjAvailable", hudObj != nullptr);
    if (!hudObj) return;
    TRACE261_BRANCH("hudTextAlreadyResolved", !g_hudTextFields_121.empty());
    if (!g_hudTextFields_121.empty()) return;
    DWORD now = GetTickCount();
    bool probeDue = (now - g_lastHudTextProbeMs >= 2000);
    TRACE261_BRANCH("hudTextProbeDue", probeDue);
    if (!probeDue) return;
    g_lastHudTextProbeMs = now;

    jclass hudCls = env->GetObjectClass(hudObj);
    if (!hudCls || env->ExceptionCheck()) { env->ExceptionClear(); return; }

    auto addHudTextField = [&](const char* name) {
        const char* sigs[] = {
            "Lnet/minecraft/class_2561;",
            "Lnet/minecraft/network/chat/Component;",
            "Lnet/minecraft/text/Text;",
            nullptr
        };
        jfieldID fid = nullptr;
        for (int si = 0; sigs[si]; si++) {
            fid = env->GetFieldID(hudCls, name, sigs[si]);
            if (env->ExceptionCheck()) { env->ExceptionClear(); fid = nullptr; }
            if (fid) break;
        }
        if (!fid) return;
        for (auto existing : g_hudTextFields_121)
            if (existing == fid) return;
        g_hudTextFields_121.push_back(fid);
    };

    // The action bar lives in a well-known Component field. Prefer it directly
    // (26.3 moved overlayMessageString/title/subtitle from Gui to Hud).
    const char* overlayNames[] = {
        "overlayMessageString", "overlayMessage", "actionBar", "actionBarText", nullptr
    };
    for (int ni = 0; overlayNames[ni] && !g_overlayMessageField_121; ni++) {
        const char* sigs[] = {
            "Lnet/minecraft/network/chat/Component;",
            "Lnet/minecraft/class_2561;",
            "Lnet/minecraft/text/Text;",
            nullptr
        };
        for (int si = 0; sigs[si] && !g_overlayMessageField_121; si++) {
            jfieldID fid = env->GetFieldID(hudCls, overlayNames[ni], sigs[si]);
            if (env->ExceptionCheck()) { env->ExceptionClear(); fid = nullptr; }
            if (fid) g_overlayMessageField_121 = fid;
        }
    }
    if (g_overlayMessageField_121) {
        bool exists = false;
        for (auto existing : g_hudTextFields_121)
            if (existing == g_overlayMessageField_121) exists = true;
        if (!exists) g_hudTextFields_121.push_back(g_overlayMessageField_121);
    }

    TRACE261_PATH("hudtext-reflection-fallback");
    jclass cClass = env->FindClass("java/lang/Class");
    jclass cField = env->FindClass("java/lang/reflect/Field");
    jclass cMod = env->FindClass("java/lang/reflect/Modifier");
    if (env->ExceptionCheck()) { env->ExceptionClear(); cClass = nullptr; cField = nullptr; cMod = nullptr; }
    if (cClass && cField && cMod) {
        jmethodID mGetFields = env->GetMethodID(cClass, "getDeclaredFields", "()[Ljava/lang/reflect/Field;");
        jmethodID mFName = env->GetMethodID(cField, "getName", "()Ljava/lang/String;");
        jmethodID mFType = env->GetMethodID(cField, "getType", "()Ljava/lang/Class;");
        jmethodID mFMod  = env->GetMethodID(cField, "getModifiers", "()I");
        jmethodID mIsStatic = env->GetStaticMethodID(cMod, "isStatic", "(I)Z");
        if (env->ExceptionCheck()) { env->ExceptionClear(); mGetFields = nullptr; }

        if (mGetFields && mFName && mFType && mFMod && mIsStatic) {
            jobjectArray fields = (jobjectArray)env->CallObjectMethod(hudCls, mGetFields);
            if (env->ExceptionCheck()) { env->ExceptionClear(); fields = nullptr; }
            if (fields) {
                jsize count = env->GetArrayLength(fields);
                for (jsize i = 0; i < count; i++) {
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
                    if (typeName != "net.minecraft.class_2561" && typeName != "net.minecraft.network.chat.Component" && typeName != "net.minecraft.text.Text") { env->DeleteLocalRef(fld); continue; }

                    jstring jfn = (jstring)env->CallObjectMethod(fld, mFName);
                    if (env->ExceptionCheck()) { env->ExceptionClear(); jfn = nullptr; }
                    if (!jfn) { env->DeleteLocalRef(fld); continue; }
                    const char* cfn = env->GetStringUTFChars(jfn, nullptr);
                    std::string fn = cfn ? cfn : "";
                    if (cfn) env->ReleaseStringUTFChars(jfn, cfn);
                    env->DeleteLocalRef(jfn);

                    if (!fn.empty()) addHudTextField(fn.c_str());
                    env->DeleteLocalRef(fld);
                }
                env->DeleteLocalRef(fields);
            }
        }
    }
    if (cClass) env->DeleteLocalRef(cClass);
    if (cField) env->DeleteLocalRef(cField);
    if (cMod) env->DeleteLocalRef(cMod);

    env->DeleteLocalRef(hudCls);
}

static bool EnsureAutoRodModernMappings(JNIEnv* env, jobject player, bool needRodClass);

static void UpdateJniState() {
    TRACE261_PATH("enter");
    bool prerequisites = TRACE261_IF("prerequisitesMet", (g_stateJniReady && g_jvm && g_mcInstance && HasScreenAccess()));
    if (!prerequisites) return;
    JNIEnv* env = nullptr;
    bool envReady = TRACE261_IF("jniEnvReady", (g_jvm->GetEnv((void**)&env, JNI_VERSION_1_8) == JNI_OK && env));
    if (!envReady) return;
    UpdateOverlayPing121(env);
    unsigned long long nowMs = (unsigned long long)GetTickCount64();
    Config cfg;
    { LockGuard lk(g_configMutex); cfg = g_config; }
    bool hitDelayFixEnabled = cfg.hitDelayFixEnabled;

    jobject scr = GetCurrentScreenObject(env, g_mcInstance);
    if (env->ExceptionCheck()) { env->ExceptionClear(); return; }

    bool guiOpen = (scr != nullptr);
    TRACE261_BRANCH("guiOpen", guiOpen);
    bool inWorld = false;
    std::string screenName;
    std::string actionBarText;
    if (scr) {
        // Build a name chain: "thisClass|super1|super2...".
        // This makes C# GUI detection robust even when only base classes are known.
        jclass classClass = env->FindClass("java/lang/Class");
        jmethodID mGetSuper = nullptr;
        if (classClass) {
            mGetSuper = env->GetMethodID(classClass, "getSuperclass", "()Ljava/lang/Class;");
            if (env->ExceptionCheck()) { env->ExceptionClear(); mGetSuper = nullptr; }
        } else if (env->ExceptionCheck()) {
            env->ExceptionClear();
        }

        jclass walk = env->GetObjectClass(scr);
        int depth = 0;
        while (walk && depth < 6) {
            std::string cn = GetClassNameFromClass(env, walk);
            if (!cn.empty()) {
                if (!screenName.empty()) screenName += "|";
                screenName += cn;
            }
            jclass superC = nullptr;
            if (mGetSuper) {
                superC = (jclass)env->CallObjectMethod(walk, mGetSuper);
                if (env->ExceptionCheck()) { env->ExceptionClear(); superC = nullptr; }
            }
            // walk is a local ref from GetObjectClass; safe to delete.
            env->DeleteLocalRef(walk);
            walk = superC;
            depth++;
        }
        if (walk) env->DeleteLocalRef(walk);
        if (classClass) env->DeleteLocalRef(classClass);
    }

    bool chestStealerEnabled = false;
    bool chestStealerTitleCheck = true;
    bool chestStealerCustomItemsCheck = true;
    bool chestStealerPhysicalCheck = true;
    bool refillEnabled = false;
    {
        LockGuard lk(g_configMutex);
        // Click in Chests reuses the Chest Stealer menu/physical checks, so the container
        // state is published for either feature.
        chestStealerEnabled = g_config.chestStealer || g_config.clickInChests;
        chestStealerTitleCheck = g_config.chestStealerTitleCheck;
        chestStealerCustomItemsCheck = g_config.chestStealerCustomItemsCheck;
        chestStealerPhysicalCheck = g_config.chestStealerPhysicalCheck;
        refillEnabled = g_config.refill;
    }
    std::string chestStealerStateJson = BuildModernChestStealerStateJson(env, scr, screenName, chestStealerEnabled, chestStealerTitleCheck, chestStealerCustomItemsCheck, chestStealerPhysicalCheck);
    std::string refillStateJson = BuildModernRefillStateJson(env, scr, screenName, refillEnabled);
    if (scr) env->DeleteLocalRef(scr);

    // Debug: log screen changes (helps diagnose Click-in-Chests matching).
    if (screenName != g_lastLoggedScreen) {
        if (!screenName.empty())
            Log("Screen chain: " + screenName);
        g_lastLoggedScreen = screenName;
        // Only block modules for actual world transitions (loading/connecting/dying),
        // not for regular GUI screens like inventory, chat, or pause.
        bool isTransitionScreen = IsModernTransitionScreenName(screenName);
        if (isTransitionScreen)
            InterlockedExchange(&g_pendingLoadingTransition121, 1); // scheduled outside g_jniRemapMtx
        // NOTE: avoid forcing per-screen cache resets here; it causes remap thrash and
        // prevents mapping convergence on some runtimes.
    }

    // ===== lookingAtBlock (crosshair hit = BLOCK) =====
    bool lookingAtBlock = false;
    bool lookingAtEntity = false;
    int lookingAtEntityHurtTime = 0;

    // Find crosshairTarget / hitResult (field name varies across clients/mappings)
    jclass mcCls = env->GetObjectClass(g_mcInstance);
    if (mcCls) {
        // If a GUI/screen is open, do not report crosshair state (prevents "pause" in menus).
        if (guiOpen) {
            lookingAtBlock = false;
        }

        // If world is null (main menu / not in-game), treat as not looking at a block.
        inWorld = IsInWorldNow(env);
        if (!inWorld) lookingAtBlock = false;

        EnsureCrosshairTargetField(env, mcCls);
        jfieldID hitFld = g_crosshairTargetField_121;
        TRACE261_BRANCH("crosshairFieldResolved", hitFld != nullptr);
        if (!guiOpen && hitFld) {
            jobject hitObj = env->GetObjectField(g_mcInstance, hitFld);
            if (env->ExceptionCheck()) { env->ExceptionClear(); hitObj = nullptr; }
            if (hitObj) {
                int hitOrd = GetHitResultTypeOrdinal(env, hitObj);
                if (hitOrd >= 0) {
                    TRACE261_PATH("hitresult-ordinal-path");
                    lookingAtBlock = (hitOrd == 1);
                    lookingAtEntity = (hitOrd == 2);
                    if (lookingAtEntity) lookingAtEntityHurtTime = ReadCrosshairEntityHurtTime121(env, hitObj);
                    {
                        lc::game::RuntimeFlags flags;
                        flags.mapped = true;
                        flags.inWorld = inWorld;
                        flags.screenOpen = guiOpen;
                        lc::game::Mc121GameView view(env, g_mcInstance, g_gameClassLoader, flags);
                        g_hitDelayFixModule.tick(g_bridgeContext, view, cfg);
                    }
                }
                env->DeleteLocalRef(hitObj);
            }
        }

        // ===== breakingBlock (actual mining) =====
        // Use cached descriptors instead of repeated GetFieldID on every call.
        bool breakingBlock = false;
        {
            static jfieldID s_gameModeField = nullptr;
            if (!s_gameModeField) {
                lc::EnsureFieldIDAnySig(env, mcCls, &s_gameModeField,
                    {"field_1761", "gameMode", "f_91072_"},
                    {"Lnet/minecraft/class_636;", "Lnet/minecraft/client/multiplayer/MultiPlayerGameMode;", "Lnet/minecraft/client/network/ClientPlayerInteractionManager;"});
            }
            if (s_gameModeField) {
                jobject imObj = env->GetObjectField(g_mcInstance, s_gameModeField);
                if (imObj && !env->ExceptionCheck()) {
                    jclass imCls = env->GetObjectClass(imObj);
                    if (imCls) {
                        static jfieldID s_brkFld = nullptr;
                        static jfieldID s_progressFld = nullptr;
                        lc::EnsureFieldID(env, imCls, &s_brkFld, {"breakingBlock", "field_3717", "f_105196_", "isDestroying"}, "Z");
                        lc::EnsureFieldID(env, imCls, &s_progressFld, {"currentBreakingProgress", "field_3715", "f_105193_", "destroyProgress"}, "F");
                        if (s_brkFld) {
                            breakingBlock = (env->GetBooleanField(imObj, s_brkFld) == JNI_TRUE);
                            if (env->ExceptionCheck()) { env->ExceptionClear(); breakingBlock = false; }
                        }
                        if (!breakingBlock && s_progressFld) {
                            float prog = env->GetFloatField(imObj, s_progressFld);
                            if (env->ExceptionCheck()) { env->ExceptionClear(); prog = 0.0f; }
                            if (prog > 0.0f) breakingBlock = true;
                        }
                        env->DeleteLocalRef(imCls);
                    }
                    env->DeleteLocalRef(imObj);
                } else env->ExceptionClear();
            }
        }

        // Resolve and cache Minecraft.player field across known mappings.
        auto ResolvePlayerField = [&]() -> jfieldID {
            if (g_playerField_121) return g_playerField_121;
            const char* playerNames[] = { "player", "field_1724", "f_91074_", nullptr };
            const char* playerSigs[] = {
                "Lnet/minecraft/client/player/LocalPlayer;",
                "Lnet/minecraft/class_746;",
                "Lnet/minecraft/world/entity/player/Player;",
                nullptr
            };
            for (int ni = 0; playerNames[ni]; ni++) {
                for (int si = 0; playerSigs[si]; si++) {
                    jfieldID fid = env->GetFieldID(mcCls, playerNames[ni], playerSigs[si]);
                    if (env->ExceptionCheck()) {
                        env->ExceptionClear();
                        fid = nullptr;
                    }
                    if (fid) {
                        g_playerField_121 = fid;
                        return fid;
                    }
                }
            }
            return nullptr;
        };

        // ===== holdingBlock & health =====
        bool holdingBlock = false;
        float healthVal = 20.0f;
        // Triggerbot v2 crit-window inputs. Fail closed: fallDistance 0 with
        // onGround true is "no crit window", which is what a player standing
        // still reports.
        float fallDistanceVal = 0.0f;
        bool onGroundVal = true;
        jfieldID plFld = ResolvePlayerField();
        if (plFld) {
            jobject plObj = env->GetObjectField(g_mcInstance, plFld);
            if (plObj && !env->ExceptionCheck()) {
                jclass plCls = env->GetObjectClass(plObj);
                if (plCls) {
                    static jmethodID s_getHealthMethod = nullptr;
                    lc::EnsureMethodID(env, plCls, &s_getHealthMethod, {"getHealth", "method_6032", "m_21223_"}, "()F");
                    if (s_getHealthMethod) {
                        healthVal = env->CallFloatMethod(plObj, s_getHealthMethod);
                        if (env->ExceptionCheck()) { env->ExceptionClear(); healthVal = 20.0f; }
                    }

                    // Triggerbot v2 crit window: two vanilla Entity fields, read
                    // through TryCandidate so a Calamus-renamed client resolves
                    // them by SRG like every other lookup here.
                    //   fallDistance - yarn field_6017 (D) / mojmap f_19789_
                    //   onGround     - yarn field_5952 (Z) / mojmap f_19861_
                    // Both were checked in _refs/OpenGrim yarn-1.21.11+build.6 tiny
                    // and _refs/chat-v4 forge12111 fields.csv, not inferred from a
                    // neighbouring SRG. Older mappings spelled fallDistance as a
                    // float, so F stays as the second descriptor.
                    {
                        static jfieldID s_fallDistanceField = nullptr;
                        static bool s_fallDistanceIsFloat = false;
                        static jfieldID s_onGroundField = nullptr;
                        if (!s_fallDistanceField) {
                            lc::EnsureFieldID(env, plCls, &s_fallDistanceField,
                                {"fallDistance", "field_6017", "f_19789_"}, "D");
                            if (s_fallDistanceField) {
                                s_fallDistanceIsFloat = false;
                            } else {
                                lc::EnsureFieldID(env, plCls, &s_fallDistanceField,
                                    {"fallDistance", "field_6017", "f_19789_"}, "F");
                                s_fallDistanceIsFloat = s_fallDistanceField != nullptr;
                            }
                            if (s_fallDistanceField && !g_loggedCritFallDistanceResolve) {
                                g_loggedCritFallDistanceResolve = true;
                                Log(std::string("CritJNI: fallDistance field resolved as ") +
                                    (s_fallDistanceIsFloat ? "F" : "D"));
                            }
                            if (!s_fallDistanceField && !g_loggedCritFallDistanceMissing) {
                                g_loggedCritFallDistanceMissing = true;
                                Log("CritJNI: fallDistance unresolved; the crit gate will fail closed.");
                            }
                        }
                        if (!s_onGroundField) {
                            lc::EnsureFieldID(env, plCls, &s_onGroundField,
                                {"onGround", "field_5952", "f_19861_"}, "Z");
                            if (s_onGroundField && !g_loggedCritOnGroundResolve) {
                                g_loggedCritOnGroundResolve = true;
                                Log("CritJNI: onGround field resolved (Z)");
                            }
                            if (!s_onGroundField && !g_loggedCritOnGroundMissing) {
                                g_loggedCritOnGroundMissing = true;
                                Log("CritJNI: onGround unresolved; the crit gate will fail closed.");
                            }
                        }
                        if (s_fallDistanceField) {
                            fallDistanceVal = s_fallDistanceIsFloat
                                ? env->GetFloatField(plObj, s_fallDistanceField)
                                : static_cast<float>(env->GetDoubleField(plObj, s_fallDistanceField));
                            if (env->ExceptionCheck() || !std::isfinite(static_cast<double>(fallDistanceVal))) {
                                env->ExceptionClear();
                                fallDistanceVal = 0.0f;
                            }
                        }
                        if (s_onGroundField) {
                            onGroundVal = env->GetBooleanField(plObj, s_onGroundField);
                            if (env->ExceptionCheck()) { env->ExceptionClear(); onGroundVal = true; }
                        }
                    }

                    // Resolve getMainHandStack() lazily.
                    static jmethodID s_getMainHand = nullptr;
                    lc::EnsureMethodIDAnySig(env, plCls, &s_getMainHand,
                        {"getMainHandItem", "getMainHandStack", "method_6047", "m_21205_"}, {"()Lnet/minecraft/world/item/ItemStack;", "()Lnet/minecraft/class_1799;"});

                    jobject stackObj = (s_getMainHand) ? env->CallObjectMethod(plObj, s_getMainHand) : nullptr;
                    if (env->ExceptionCheck()) { env->ExceptionClear(); stackObj = nullptr; }

                    // Fallback to inventory selected slot if getMainHandItem returned null
                    if (!stackObj && EnsureAutoRodModernMappings(env, plObj, false)) {
                        if (g_autoRodGetInventory121 && g_autoRodSelectedSlotField121 && g_autoRodInventoryGetItem121) {
                            jobject inv = env->CallObjectMethod(plObj, g_autoRodGetInventory121);
                            if (env->ExceptionCheck()) { env->ExceptionClear(); inv = nullptr; }
                            if (inv) {
                                int selSlot = env->GetIntField(inv, g_autoRodSelectedSlotField121);
                                if (env->ExceptionCheck()) { env->ExceptionClear(); selSlot = -1; }
                                if (selSlot >= 0 && selSlot < 9) {
                                    stackObj = env->CallObjectMethod(inv, g_autoRodInventoryGetItem121, selSlot);
                                    if (env->ExceptionCheck()) { env->ExceptionClear(); stackObj = nullptr; }
                                }
                                env->DeleteLocalRef(inv);
                            }
                        }
                    }

                    if (stackObj) {
                        jclass stCls = env->GetObjectClass(stackObj);
                        static jmethodID s_getItem = nullptr;
                        if (stCls) {
                            lc::EnsureMethodIDAnySig(env, stCls, &s_getItem,
                                {"getItem", "method_7909", "m_41720_"}, {"()Lnet/minecraft/world/item/Item;", "()Lnet/minecraft/item/Item;", "()Lnet/minecraft/class_1792;"});
                            if (s_getItem) {
                                jobject itemObj = env->CallObjectMethod(stackObj, s_getItem);
                                if (env->ExceptionCheck()) { env->ExceptionClear(); itemObj = nullptr; }

                                // Resolve BlockItem class lazily.
                                static jclass s_blockItemCls = nullptr;
                                if (!s_blockItemCls) {
                                    const char* names[] = {
                                        "net.minecraft.world.item.BlockItem",
                                        "net.minecraft.item.BlockItem",
                                        "net.minecraft.class_1747",
                                        nullptr
                                    };
                                    for (int i = 0; names[i] && !s_blockItemCls; i++) {
                                        jclass c = LoadClassWithLoader(env, g_gameClassLoader, names[i]);
                                        if (c) s_blockItemCls = (jclass)env->NewGlobalRef(c);
                                        if (env->ExceptionCheck()) env->ExceptionClear();
                                    }
                                    if (!s_blockItemCls) {
                                        const char* slashNames[] = {
                                            "net/minecraft/world/item/BlockItem",
                                            "net/minecraft/item/BlockItem",
                                            "net/minecraft/class_1747",
                                            nullptr
                                        };
                                        for (int i = 0; slashNames[i] && !s_blockItemCls; i++) {
                                            jclass c = env->FindClass(slashNames[i]);
                                            if (env->ExceptionCheck()) { env->ExceptionClear(); c = nullptr; }
                                            if (c) s_blockItemCls = (jclass)env->NewGlobalRef(c);
                                        }
                                    }
                                }

                                if (itemObj) {
                                    // BlockItem is the answer whenever the class loads. The
                                    // translation-key test that used to run on a "no" here only
                                    // ever produced false positives: a plain item on a
                                    // custom-item server carries any key, so a held bow read as
                                    // a block and the right clicker's "only when holding blocks"
                                    // gate let it through. The class name is the substitute when
                                    // BlockItem itself cannot be loaded, as on 1.8.9.
                                    if (s_blockItemCls) {
                                        holdingBlock = (env->IsInstanceOf(itemObj, s_blockItemCls) == JNI_TRUE);
                                    } else {
                                        jclass itCls = env->GetObjectClass(itemObj);
                                        if (itCls) {
                                            holdingBlock = GetClassNameFromClass(env, itCls).find("BlockItem") != std::string::npos;
                                            env->DeleteLocalRef(itCls);
                                        }
                                    }
                                    if (!g_loggedHoldingBlockDiag_121) {
                                        g_loggedHoldingBlockDiag_121 = true;
                                        jclass diagItemCls = env->GetObjectClass(itemObj);
                                        Log(std::string("HoldingBlock diag: blockItemClass=") +
                                            (s_blockItemCls ? "1" : "0") +
                                            " getMainHand=" + (s_getMainHand ? "1" : "0") +
                                            " getItem=" + (s_getItem ? "1" : "0") +
                                            " stackClass=" + GetClassNameFromClass(env, stCls) +
                                            " itemClass=" +
                                            (diagItemCls ? GetClassNameFromClass(env, diagItemCls) : std::string("?")) +
                                            " holdingBlock=" + (holdingBlock ? "1" : "0"));
                                        if (diagItemCls) env->DeleteLocalRef(diagItemCls);
                                    }
                                    env->DeleteLocalRef(itemObj);
                                }
                            }
                            env->DeleteLocalRef(stCls);
                        }
                        env->DeleteLocalRef(stackObj);
                    }
                    env->DeleteLocalRef(plCls);
                }
                env->DeleteLocalRef(plObj);
            } else env->ExceptionClear();
        }

        float attackCooldown = 1.0f;
        float attackCooldownPerTick = 0.08f;
        if (inWorld) {
            jfieldID plFld2 = ResolvePlayerField();
            if (!plFld2 && !g_loggedCooldownPlayerFieldMissing) {
                g_loggedCooldownPlayerFieldMissing = true;
                Log("CooldownJNI: failed to resolve player field (player/field_1724/f_91074_); using cooldown defaults.");
            }
            if (plFld2) {
                jobject plObj2 = env->GetObjectField(g_mcInstance, plFld2);
                if (plObj2 && !env->ExceptionCheck()) {
                    jclass plCls2 = env->GetObjectClass(plObj2);
                    if (plCls2) {
                        static jmethodID s_getAttackCooldownProgress = nullptr;
                        static jmethodID s_getAttackCooldownPerTick = nullptr;
                        if (!s_getAttackCooldownProgress) {
                            const char* names[] = { "getAttackStrengthScale", "getAttackCooldownProgress", "method_7261", nullptr };
                            for (int ni = 0; names[ni] && !s_getAttackCooldownProgress; ni++) {
                                s_getAttackCooldownProgress = env->GetMethodID(plCls2, names[ni], "(F)F");
                                if (s_getAttackCooldownProgress && !g_loggedCooldownProgressResolve) {
                                    g_loggedCooldownProgressResolve = true;
                                    Log(std::string("CooldownJNI: resolved progress method: ") + names[ni] + "(F)F");
                                }
                                if (env->ExceptionCheck()) { env->ExceptionClear(); s_getAttackCooldownProgress = nullptr; }
                            }
                            if (!s_getAttackCooldownProgress && !g_loggedCooldownProgressMissing) {
                                g_loggedCooldownProgressMissing = true;
                                Log("CooldownJNI: failed to resolve progress method; progress will fallback to 1.0.");
                            }
                        }

                        if (!s_getAttackCooldownPerTick) {
                            const char* names[] = { "getCurrentItemAttackStrengthDelay", "getAttackCooldownProgressPerTick", "method_7279", nullptr };
                            for (int ni = 0; names[ni] && !s_getAttackCooldownPerTick; ni++) {
                                s_getAttackCooldownPerTick = env->GetMethodID(plCls2, names[ni], "()F");
                                if (s_getAttackCooldownPerTick && !g_loggedCooldownPerTickResolve) {
                                    g_loggedCooldownPerTickResolve = true;
                                    Log(std::string("CooldownJNI: resolved perTick method: ") + names[ni] + "()F");
                                }
                                if (env->ExceptionCheck()) { env->ExceptionClear(); s_getAttackCooldownPerTick = nullptr; }
                            }
                            if (!s_getAttackCooldownPerTick && !g_loggedCooldownPerTickMissing) {
                                g_loggedCooldownPerTickMissing = true;
                                Log("CooldownJNI: failed to resolve perTick method; perTick will fallback to 0.08.");
                            }
                        }

                        if (s_getAttackCooldownProgress) {
                            attackCooldown = env->CallFloatMethod(plObj2, s_getAttackCooldownProgress, 0.0f);
                            if (env->ExceptionCheck()) {
                                env->ExceptionClear();
                                attackCooldown = 1.0f;
                                if ((nowMs - g_lastCooldownProgressFallbackLogMs) > 5000ULL) {
                                    g_lastCooldownProgressFallbackLogMs = nowMs;
                                    Log("CooldownJNI: progress call threw; fallback to 1.0.");
                                }
                            }
                        }

                        if (s_getAttackCooldownPerTick) {
                            attackCooldownPerTick = env->CallFloatMethod(plObj2, s_getAttackCooldownPerTick);
                            if (env->ExceptionCheck()) {
                                env->ExceptionClear();
                                attackCooldownPerTick = 0.08f;
                                if ((nowMs - g_lastCooldownPerTickFallbackLogMs) > 5000ULL) {
                                    g_lastCooldownPerTickFallbackLogMs = nowMs;
                                    Log("CooldownJNI: perTick call threw; fallback to 0.08.");
                                }
                            }
                        }

                        env->DeleteLocalRef(plCls2);
                    }
                    env->DeleteLocalRef(plObj2);
                } else {
                    env->ExceptionClear();
                    if (!g_loggedCooldownPlayerObjectMissing) {
                        g_loggedCooldownPlayerObjectMissing = true;
                        Log("CooldownJNI: player object unavailable; using cooldown defaults.");
                    }
                }
            }
        }

        if (!std::isfinite(attackCooldown)) attackCooldown = 1.0f;
        if (attackCooldown < 0.0f) attackCooldown = 0.0f;
        if (attackCooldown > 1.0f) attackCooldown = 1.0f;
        if (!std::isfinite(attackCooldownPerTick)) attackCooldownPerTick = 0.08f;
        if (attackCooldownPerTick <= 0.0f) attackCooldownPerTick = 0.08f;
        // Keep values > 1.0f intact: some mappings return cooldown period in ticks
        // (e.g., sword ~= 12.5), and C# normalizes by inverting these values.
        if (inWorld && (nowMs - g_lastCooldownSampleLogMs) > 5000ULL) {
            g_lastCooldownSampleLogMs = nowMs;
            Log("CooldownJNI sample: attackCooldown=" + std::to_string(attackCooldown)
                + " perTick=" + std::to_string(attackCooldownPerTick));
        }

        if (inWorld) {
            EnsureHudTextFields(env, mcCls, nullptr);
            if (g_inGameHudField_121) {
                jobject guiObj = env->GetObjectField(g_mcInstance, g_inGameHudField_121);
                if (env->ExceptionCheck()) { env->ExceptionClear(); guiObj = nullptr; }
                if (guiObj) {
                    jobject hudObj = nullptr;
                    if (!g_hudTextNested_121) {
                        EnsureHudTextFields(env, mcCls, guiObj);
                    }
                    if (g_hudTextFields_121.empty() || g_hudTextNested_121) {
                        if (!g_hudRootField_121) {
                            jclass guiCls = env->GetObjectClass(guiObj);
                            if (guiCls) {
                                lc::EnsureFieldIDAnySig(env, guiCls, &g_hudRootField_121,
                                    {"hud", "inGameHud"},
                                    {"Lnet/minecraft/client/gui/Hud;",
                                     "Lnet/minecraft/client/gui/hud/InGameHud;"});
                                env->DeleteLocalRef(guiCls);
                            } else if (env->ExceptionCheck()) {
                                env->ExceptionClear();
                            }
                        }
                        if (g_hudRootField_121) {
                            hudObj = env->GetObjectField(guiObj, g_hudRootField_121);
                            if (env->ExceptionCheck()) { env->ExceptionClear(); hudObj = nullptr; }
                            if (hudObj) {
                                if (!g_hudTextNested_121) {
                                    g_hudTextFields_121.clear();
                                    g_overlayMessageField_121 = nullptr;
                                    g_lastHudTextProbeMs = 0;
                                    g_hudTextNested_121 = true;
                                }
                                EnsureHudTextFields(env, mcCls, hudObj);
                            }
                        }
                    }
                    jobject textOwner = hudObj ? hudObj : guiObj;
                    if (g_overlayMessageField_121) {
                        jobject txtObj = env->GetObjectField(textOwner, g_overlayMessageField_121);
                        if (env->ExceptionCheck()) { env->ExceptionClear(); txtObj = nullptr; }
                        if (txtObj) {
                            actionBarText = CallTextToString(env, txtObj);
                            env->DeleteLocalRef(txtObj);
                        }
                    }
                    if (actionBarText.empty()) {
                        for (auto fid : g_hudTextFields_121) {
                            if (fid == g_overlayMessageField_121) continue;
                            jobject txtObj = env->GetObjectField(textOwner, fid);
                            if (env->ExceptionCheck()) { env->ExceptionClear(); txtObj = nullptr; }
                            if (!txtObj) continue;

                            std::string txt = CallTextToString(env, txtObj);
                            env->DeleteLocalRef(txtObj);
                            if (txt.empty() || txt.find('_') == std::string::npos) continue;
                            if (actionBarText.empty() || txt.size() > actionBarText.size())
                                actionBarText = txt;
                        }
                    }
                    if (!g_loggedHudTextDiag_121) {
                        g_loggedHudTextDiag_121 = true;
                        Log(std::string("HUD text mappings: gui=") + (g_inGameHudField_121 ? "1" : "0") +
                            " nestedHud=" + (g_hudTextNested_121 ? "1" : "0") +
                            " fields=" + std::to_string(g_hudTextFields_121.size()) +
                            " overlay=" + (g_overlayMessageField_121 ? "1" : "0") +
                            " sampleLen=" + std::to_string(actionBarText.size()));
                    }
                    if (hudObj) env->DeleteLocalRef(hudObj);
                    env->DeleteLocalRef(guiObj);
                }
            }
        }

        env->DeleteLocalRef(mcCls);

        { LockGuard lk(g_jniStateMtx);
            if (!inWorld || guiOpen) {
                g_lastEntitySeenMs = 0;
            } else if (lookingAtEntity) {
                g_lastEntitySeenMs = nowMs;
            }
            bool lookingAtEntityLatched = g_lastEntitySeenMs != 0 && (nowMs - g_lastEntitySeenMs) <= 12ULL;

            g_jniScreenName = screenName;
            g_jniActionBar = actionBarText;
            g_jniGuiOpen = guiOpen;
            g_jniInWorld = inWorld;
            g_jniLookingAtBlock = lookingAtBlock;
            g_jniLookingAtEntity = lookingAtEntity;
            g_jniLookingAtEntityLatched = lookingAtEntityLatched;
            g_jniLookingAtEntityHurtTime = lookingAtEntityHurtTime;
            g_jniBreakingBlock = breakingBlock;
            g_jniHoldingBlock = holdingBlock;
            g_jniHealth = healthVal;
            g_jniAttackCooldown = attackCooldown;
            g_jniAttackCooldownPerTick = attackCooldownPerTick;
            g_jniFallDistance = fallDistanceVal;
            g_jniOnGround = onGroundVal;
            g_jniChestStealerStateJson = chestStealerStateJson;
            g_jniRefillStateJson = refillStateJson;
            g_jniStateMs = nowMs;
        }
        return;
    }

    { LockGuard lk(g_jniStateMtx);
        g_jniScreenName = screenName;
        g_jniActionBar = actionBarText;
        g_jniGuiOpen = guiOpen;
        g_jniInWorld = inWorld;
        g_jniLookingAtBlock = lookingAtBlock;
        g_jniLookingAtEntity = lookingAtEntity;
        g_jniLookingAtEntityLatched = false;
        g_jniLookingAtEntityHurtTime = 0;
        g_jniBreakingBlock = false;
        g_jniHoldingBlock = false;
        g_jniHealth = 20.0f;
        g_jniAttackCooldown = 1.0f;
        g_jniAttackCooldownPerTick = 0.08f;
        g_jniFallDistance = 0.0f;
        g_jniOnGround = true;
        g_jniStateMs = nowMs;
        g_lastEntitySeenMs = 0;
    }
}

// ===================== SCREEN DETECTION =====================
// Whether a real Minecraft GUI (inventory/chest/menu/pause) is open, so world-space overlays
// (nametags/ESP) and the HUD cards hide behind it — matching the OpenGL behavior.
//
// The screen chain the JNI worker reads from Minecraft.gui.screen() is the whole answer. It
// used to be gated on the cursor being visible, which the 26.3 SDL3 backend never reports:
// the game grabs the cursor through SDL relative-mouse mode, so GLFW is absent (no window to
// ask) and the Win32 cursor stays hidden, leaving g_realGuiOpen false for the entire session
// and every suppression below it dead.
static void UpdateRealGuiState() {
    TRACE261_PATH("enter");
    g_realGuiOpen = ShouldHideWorldRenderModules121();
    TRACE261_BRANCH("realGuiOpen", g_realGuiOpen);
}

// ===================== CHEST SCAN BACKGROUND THREAD =====================
// UpdateChestList calls Java methods (CallObjectMethod) which MUST NOT run on the render thread
// (see 1.21_MAPPINGS.md critical warning). This thread attaches its own JNI env and runs the
// chest scan independently, protecting g_chestList with g_chestListMutex.

// Reads camera position, yaw, pitch, and Lunar projection/view matrices on the BACKGROUND thread.
// Stores the result in g_bgCamState (under g_bgCamMutex) so the render thread can use it with
// zero JNI calls.
static void ReadCameraState(JNIEnv* env) {
    TRACE261_PATH("enter");
    bool prerequisites = TRACE261_IF("prerequisitesMet", (g_mcInstance && g_gameRendererField_121 && g_gameRendererCameraField_121));
    if (!prerequisites) return;

    BgCamState cs = {};
    cs.fov = 70.0f; // default
    Matrix4x4 fabricCameraProjection = {};
    bool fabricCameraProjectionReady = false;

    if (g_optionsField_121 && g_fovField_121 && g_simpleOptionGet_121) {
        jobject opts = env->GetObjectField(g_mcInstance, g_optionsField_121);
        if (opts && !env->ExceptionCheck()) {
            jobject fovOpt = env->GetObjectField(opts, g_fovField_121);
            if (fovOpt && !env->ExceptionCheck()) {
                jobject valObj = env->CallObjectMethod(fovOpt, g_simpleOptionGet_121);
                if (valObj && !env->ExceptionCheck()) {
                    // OptionInstance<Integer> (vanilla FOV slider) or <Double>: both extend
                    // java.lang.Number, so read through Number.doubleValue() with the matching
                    // Call*Method. (Calling an Integer's ()D method ID via CallIntMethod
                    // returns garbage and made every FOV read look invalid.)
                    static jmethodID s_numberDoubleValue = nullptr;  // method IDs are valid across threads
                    jclass numberCls = env->FindClass("java/lang/Number");
                    if (env->ExceptionCheck()) { env->ExceptionClear(); numberCls = nullptr; }
                    if (numberCls && !s_numberDoubleValue) {
                        s_numberDoubleValue = env->GetMethodID(numberCls, "doubleValue", "()D");
                        if (env->ExceptionCheck()) { env->ExceptionClear(); s_numberDoubleValue = nullptr; }
                    }
                    if (s_numberDoubleValue && env->IsInstanceOf(valObj, numberCls)) {
                        double v = env->CallDoubleMethod(valObj, s_numberDoubleValue);
                        if (env->ExceptionCheck()) env->ExceptionClear();
                        else cs.fov = (float)v;
                    }
                    if (numberCls) env->DeleteLocalRef(numberCls);
                    env->DeleteLocalRef(valObj);
                }
                env->DeleteLocalRef(fovOpt);
            }
            env->DeleteLocalRef(opts);
        }
        if (env->ExceptionCheck()) env->ExceptionClear();
    }
    // Some Fabric option wrappers report a transient/default numeric value while
    // the screen is changing. A zero/invalid FOV makes every angle projection
    // fail, so retain the vanilla default until a usable value is available.
    if (!std::isfinite(cs.fov) || cs.fov < 30.0f || cs.fov > 170.0f) {
        static bool s_loggedInvalidFov = false;
        if (!s_loggedInvalidFov) {
            s_loggedInvalidFov = true;
            Log("Camera FOV read was invalid; using 70 degree fallback.");
        }
        cs.fov = 70.0f;
    }

    jobject gr = env->GetObjectField(g_mcInstance, g_gameRendererField_121);
    if (env->ExceptionCheck()) { env->ExceptionClear(); gr = nullptr; }
    if (gr) {
        jobject camera = env->GetObjectField(gr, g_gameRendererCameraField_121);
        if (!env->ExceptionCheck() && camera) {
            // Yaw/pitch from Camera fields first, then Camera getters. 1.21.11
            // renamed the fields and stores the live rotation on Camera, so the
            // player entity is only the last resort.
            bool gotYaw = false, gotPitch = false;
            if (g_cameraYawF_121) {
                cs.yaw = env->GetFloatField(camera, g_cameraYawF_121);
                if (env->ExceptionCheck()) { env->ExceptionClear(); cs.yaw = 0.0f; }
                else gotYaw = std::isfinite(cs.yaw);
            } else if (g_cameraGetYawMethod_121) {
                cs.yaw = env->CallFloatMethod(camera, g_cameraGetYawMethod_121);
                if (env->ExceptionCheck()) { env->ExceptionClear(); cs.yaw = 0.0f; }
                else gotYaw = std::isfinite(cs.yaw);
            }
            if (g_cameraPitchF_121) {
                cs.pitch = env->GetFloatField(camera, g_cameraPitchF_121);
                if (env->ExceptionCheck()) { env->ExceptionClear(); cs.pitch = 0.0f; }
                else gotPitch = std::isfinite(cs.pitch);
            } else if (g_cameraGetPitchMethod_121) {
                cs.pitch = env->CallFloatMethod(camera, g_cameraGetPitchMethod_121);
                if (env->ExceptionCheck()) { env->ExceptionClear(); cs.pitch = 0.0f; }
                else gotPitch = std::isfinite(cs.pitch);
            }

            // Fallback: yaw/pitch from player entity (CallFloatMethod is safe on bg thread)
            if ((!gotYaw || !gotPitch) && g_playerField_121) {
                jobject playerObj = env->GetObjectField(g_mcInstance, g_playerField_121);
                if (!env->ExceptionCheck() && playerObj) {
                    if (!g_getYaw_121 || !g_getPitch_121) EnsureEntityMethods(env, playerObj);
                    if (!gotYaw && g_getYaw_121) {
                        float yaw = env->CallFloatMethod(playerObj, g_getYaw_121);
                        if (env->ExceptionCheck()) env->ExceptionClear();
                        else if (std::isfinite(yaw)) { cs.yaw = yaw; gotYaw = true; }
                    }
                    if (!gotPitch && g_getPitch_121) {
                        float pitch = env->CallFloatMethod(playerObj, g_getPitch_121);
                        if (env->ExceptionCheck()) env->ExceptionClear();
                        else if (std::isfinite(pitch)) { cs.pitch = pitch; gotPitch = true; }
                    }
                    env->DeleteLocalRef(playerObj);
                } else env->ExceptionClear();
            }

            // Camera position (Vec3d)
            if (g_cameraPosF_121) {
                jobject vec = env->GetObjectField(camera, g_cameraPosF_121);
                if (!env->ExceptionCheck() && vec) {
                    if (g_vec3dX_121) cs.camX = env->GetDoubleField(vec, g_vec3dX_121);
                    if (g_vec3dY_121) cs.camY = env->GetDoubleField(vec, g_vec3dY_121);
                    if (g_vec3dZ_121) cs.camZ = env->GetDoubleField(vec, g_vec3dZ_121);
                    cs.camFound = true;
                    
                    static bool s_posFieldDiag = false;
                    if (!s_posFieldDiag) {
                        s_posFieldDiag = true;
                        Log(std::string("Camera pos read: x=") + std::to_string(cs.camX) + 
                            " y=" + std::to_string(cs.camY) + " z=" + std::to_string(cs.camZ));
                        Log(std::string("Vec class: ") + GetClassNameFromClass(env, env->GetObjectClass(vec)));
                    }
                    
                    env->DeleteLocalRef(vec);
                } else {
                    env->ExceptionClear();
                    static bool s_vecNullDiag = false;
                    if (!s_vecNullDiag) {
                        s_vecNullDiag = true;
                        Log("WARNING: Camera position vec is null or exception occurred");
                    }
                }
            }

            // Minecraft 26.1 moved the active world projection from
            // RenderSystem into Camera. This matrix includes the game's real
            // FOV and render transforms, so it is the Fabric equivalent of
            // Lunar's saved renderer matrices.
            if (!g_cameraViewRotationProjection_121 && g_cameraClass_121) {
                // 26.1 writes into a caller-provided Matrix4f rather than
                // allocating one: Camera.getViewRotationProjectionMatrix(dest).
                g_cameraViewRotationProjection_121 = env->GetMethodID(
                    g_cameraClass_121, "getViewRotationProjectionMatrix",
                    "(Lorg/joml/Matrix4f;)Lorg/joml/Matrix4f;");
                if (env->ExceptionCheck()) {
                    env->ExceptionClear();
                    g_cameraViewRotationProjection_121 = nullptr;
                } else {
                    Log("Found Fabric Camera projection method: getViewRotationProjectionMatrix(Matrix4f).");
                }
            }
            if (g_cameraViewRotationProjection_121 && g_matrix4fClass_121 && g_matrix4fCtor_121) {
                jobject destination = env->NewObject(g_matrix4fClass_121, g_matrix4fCtor_121);
                if (!env->ExceptionCheck() && destination) {
                    jobject matrix = env->CallObjectMethod(camera, g_cameraViewRotationProjection_121, destination);
                    if (!env->ExceptionCheck()) {
                        fabricCameraProjectionReady = ReadMatrix4f(env, matrix ? matrix : destination, fabricCameraProjection);
                    } else {
                        env->ExceptionClear();
                    }
                    if (matrix) env->DeleteLocalRef(matrix);
                    env->DeleteLocalRef(destination);
                } else {
                    env->ExceptionClear();
                }
            }
            env->DeleteLocalRef(camera);
        } else env->ExceptionClear();

        // Fabric has no Lunar fields. Probe once so the fast camera poll never
        // repeats reflective field enumeration on a standard Fabric runtime.
        if (!g_lunarMatrixLookupDone_121) {
            jclass grCls = env->GetObjectClass(gr);
            if (grCls) {
                // Try known names first (including 26.1)
                const char* projNames[] = { "lunar$savedProjection$v26_2", "lunar$savedProjection$v26_1", "lunar$savedProjection$v1_21", "lunar$savedProjection$v1_19_3", "lunar$savedProjection", nullptr };
                const char* viewNames[] = { "lunar$savedModelView$v26_2", "lunar$savedModelView$v26_1", "lunar$savedModelView$v1_21", "lunar$savedModelView$v1_19_3", "lunar$savedModelView", nullptr };
                const char* matSig = "Lorg/joml/Matrix4f;";

                for (int i = 0; projNames[i]; i++) {
                    g_lunarProjField_121 = env->GetFieldID(grCls, projNames[i], matSig);
                    if (env->ExceptionCheck()) { env->ExceptionClear(); g_lunarProjField_121 = nullptr; }
                    if (g_lunarProjField_121) break;
                }
                for (int i = 0; viewNames[i]; i++) {
                    g_lunarViewField_121 = env->GetFieldID(grCls, viewNames[i], matSig);
                    if (env->ExceptionCheck()) { env->ExceptionClear(); g_lunarViewField_121 = nullptr; }
                    if (g_lunarViewField_121) break;
                }

                // Reflection fallback for unknown suffixes
                if (!g_lunarProjField_121 || !g_lunarViewField_121) {
                    jclass cCls = env->FindClass("java/lang/Class");
                    jclass cFld = env->FindClass("java/lang/reflect/Field");
                    jmethodID mGF = cCls ? env->GetMethodID(cCls, "getDeclaredFields", "()[Ljava/lang/reflect/Field;") : nullptr;
                    jmethodID mFT = cFld ? env->GetMethodID(cFld, "getType", "()Ljava/lang/Class;") : nullptr;
                    jmethodID mFN = cFld ? env->GetMethodID(cFld, "getName", "()Ljava/lang/String;") : nullptr;
                    if (env->ExceptionCheck()) { env->ExceptionClear(); mGF = mFT = mFN = nullptr; }
                    if (mGF && mFT && mFN) {
                        jobjectArray fields = (jobjectArray)env->CallObjectMethod(grCls, mGF);
                        if (fields && !env->ExceptionCheck()) {
                            jsize fc = env->GetArrayLength(fields);
                            for (int i = 0; i < fc; i++) {
                                jobject f = env->GetObjectArrayElement(fields, i);
                                if (!f) continue;
                                jclass ft = (jclass)env->CallObjectMethod(f, mFT);
                                std::string ftn = ft ? GetClassNameFromClass(env, ft) : "";
                                if (ft) env->DeleteLocalRef(ft);
                                if (ftn != "org.joml.Matrix4f") { env->DeleteLocalRef(f); continue; }
                                
                                jstring jfn = (jstring)env->CallObjectMethod(f, mFN);
                                const char* cfn = env->GetStringUTFChars(jfn, nullptr);
                                std::string fn = cfn ? cfn : "";
                                if (cfn) env->ReleaseStringUTFChars(jfn, cfn);
                                env->DeleteLocalRef(jfn);
                                env->DeleteLocalRef(f);

                                if (!g_lunarProjField_121 && fn.find("lunar$savedProjection") != std::string::npos) {
                                    g_lunarProjField_121 = env->GetFieldID(grCls, fn.c_str(), matSig);
                                    if (env->ExceptionCheck()) { env->ExceptionClear(); g_lunarProjField_121 = nullptr; }
                                    else Log("Discovered Lunar projection matrix: " + fn);
                                }
                                if (!g_lunarViewField_121 && fn.find("lunar$savedModelView") != std::string::npos) {
                                    g_lunarViewField_121 = env->GetFieldID(grCls, fn.c_str(), matSig);
                                    if (env->ExceptionCheck()) { env->ExceptionClear(); g_lunarViewField_121 = nullptr; }
                                    else Log("Discovered Lunar modelview matrix: " + fn);
                                }
                                if (g_lunarProjField_121 && g_lunarViewField_121) break;
                            }
                        }
                        if (fields) env->DeleteLocalRef(fields);
                    }
                    if (cCls) env->DeleteLocalRef(cCls);
                    if (cFld) env->DeleteLocalRef(cFld);
                    if (env->ExceptionCheck()) env->ExceptionClear();
                }
                env->DeleteLocalRef(grCls);
            }
            g_lunarMatrixLookupDone_121 = true;
        }
        if (g_lunarProjField_121 && g_lunarViewField_121) {
            jobject pO = env->GetObjectField(gr, g_lunarProjField_121);
            jobject vO = env->GetObjectField(gr, g_lunarViewField_121);
            if (pO && vO) {
                if (ReadMatrix4f(env, pO, cs.proj) && ReadMatrix4f(env, vO, cs.view)) {
                    cs.matsOk = true;
                    static bool s_lunarMatDiag = false;
                    if (!s_lunarMatDiag) { s_lunarMatDiag = true; Log("Matrix source: Lunar saved fields"); }
                }
            }
            if (pO) env->DeleteLocalRef(pO);
            if (vO) env->DeleteLocalRef(vO);
        }
        if (!cs.matsOk && fabricCameraProjectionReady) {
            cs.proj = fabricCameraProjection;
            std::memset(cs.view.m, 0, sizeof(cs.view.m));
            cs.view.m[0] = cs.view.m[5] = cs.view.m[10] = cs.view.m[15] = 1.0f;
            cs.matsOk = true;
            static bool s_fabricCameraMatDiag = false;
            if (!s_fabricCameraMatDiag) {
                s_fabricCameraMatDiag = true;
                Log("Matrix source: Fabric Camera view-rotation projection.");
            }
        }
        const bool hasProjectionSource = g_getProjectionMatrix_121 || g_projectionMatrixField_121 || g_gameRendererBasicProjectionMatrix_121;
        if (!cs.matsOk && g_renderSystemClass_121 && hasProjectionSource) {
            jobject pO = nullptr;
            jobject vO = nullptr;
            bool usingGameRendererProjection = false;
            if (g_getProjectionMatrix_121) {
                pO = env->CallStaticObjectMethod(g_renderSystemClass_121, g_getProjectionMatrix_121);
                if (env->ExceptionCheck()) {
                    // Some Fabric builds assert render-thread use; fall through to GameRenderer.
                    env->ExceptionClear();
                    pO = nullptr;
                    g_getProjectionMatrix_121 = nullptr;
                }
            } else if (g_projectionMatrixField_121) {
                pO = env->GetStaticObjectField(g_renderSystemClass_121, g_projectionMatrixField_121);
                if (env->ExceptionCheck()) { env->ExceptionClear(); pO = nullptr; }
            }

            if (!pO && g_gameRendererBasicProjectionMatrix_121) {
                pO = env->CallObjectMethod(gr, g_gameRendererBasicProjectionMatrix_121, (jfloat)cs.fov);
                if (env->ExceptionCheck()) { env->ExceptionClear(); pO = nullptr; }
                usingGameRendererProjection = pO != nullptr;
            }

            if (g_getModelViewMatrix_121) {
                vO = env->CallStaticObjectMethod(g_renderSystemClass_121, g_getModelViewMatrix_121);
                if (env->ExceptionCheck()) {
                    // RenderSystem.getModelViewMatrix() asserts the render thread
                    // on modern Fabric; build the rotation from the camera angles.
                    env->ExceptionClear();
                    vO = nullptr;
                    g_getModelViewMatrix_121 = nullptr;
                }
            } else if (g_modelViewMatrixField_121) {
                vO = env->GetStaticObjectField(g_renderSystemClass_121, g_modelViewMatrixField_121);
                if (env->ExceptionCheck()) { env->ExceptionClear(); vO = nullptr; }
            }

            const bool projRead = pO && ReadMatrix4f(env, pO, cs.proj);
            bool viewRead = vO && ReadMatrix4f(env, vO, cs.view);
            bool syntheticView = false;
            if (projRead && !viewRead && std::isfinite(cs.yaw) && std::isfinite(cs.pitch)) {
                lc::BuildCameraViewMatrix(cs.yaw, cs.pitch, cs.view);
                viewRead = true;
                syntheticView = true;
            }

            if (projRead && viewRead) {
                cs.matsOk = true;
                static bool s_rsMatDiag = false;
                if (!s_rsMatDiag) {
                    s_rsMatDiag = true;
                    Log(std::string("Matrix source: ")
                        + (usingGameRendererProjection ? "GameRenderer basic projection" : "RenderSystem projection")
                        + (syntheticView ? " + camera rotation view" : " + RenderSystem modelview"));
                }
            }
            if (pO) env->DeleteLocalRef(pO);
            if (vO) env->DeleteLocalRef(vO);
        }
        env->DeleteLocalRef(gr);
    }

    static bool s_camDiag = false;
    if (!s_camDiag && cs.camFound) {
        s_camDiag = true;
        Log(std::string("CamState: camFound=1 pos=(") + std::to_string(cs.camX) + ","
            + std::to_string(cs.camY) + "," + std::to_string(cs.camZ)
            + ") yaw=" + std::to_string(cs.yaw) + " pitch=" + std::to_string(cs.pitch)
            + " fov=" + std::to_string(cs.fov) + " matsOk=" + (cs.matsOk ? "1" : "0"));
    }

    { LockGuard lk(g_bgCamMutex); g_bgCamState = cs; }
    if (cs.camFound && !IsWorldTransitionActive()) {
        const bool rfHookActive = lc::render_frame::IsHookActive();
        const ULONGLONG rfLastMs = lc::render_frame::LastFrameMs();
        if (!rfHookActive || rfLastMs == 0 || (GetTickCount64() - rfLastMs > 250)) {
            lc::RenderFrameSnapshot fb;
            std::memset(&fb, 0, sizeof(fb));
            if (cs.matsOk) lc::Multiply4x4(cs.proj.m, cs.view.m, fb.viewProj);
            fb.camX = cs.camX; fb.camY = cs.camY; fb.camZ = cs.camZ;
            fb.partialTicks = 1.0f;
            fb.yaw = cs.yaw; fb.pitch = cs.pitch; fb.fov = cs.fov;
            fb.worldId = g_renderWorldEpoch121.load(std::memory_order_acquire);
            fb.flags = lc::MakeFrameFlags(lc::WorkerFallback, cs.matsOk);
            lc::render_frame::PublishFallback(fb);
        }
    }
}

static DWORD WINAPI FastPollThreadProc(LPVOID);
static DWORD WINAPI ChestScanThreadProc(LPVOID);

static void StartBackgroundThreadsIfNeeded() {
    static volatile LONG s_started = 0;
    if (!g_jvm || InterlockedCompareExchange(&s_started, 1, 0) != 0) return;
    g_chestThreadHandle = CreateThread(nullptr, 0, ChestScanThreadProc, nullptr, 0, nullptr);
    g_fastPollThreadHandle = CreateThread(nullptr, 0, FastPollThreadProc, nullptr, 0, nullptr);
    Log("Background JNI threads started (state poll + chest scan).");
}


static bool EnsureAutoRodPlayerTickMapping121(JNIEnv* env, jobject player) {
    if (!env || !player) return false;
    if (g_autoRodPlayerTickCountField121) return true;

    jclass playerCls = env->GetObjectClass(player);
    if (!playerCls) {
        if (env->ExceptionCheck()) env->ExceptionClear();
        return false;
    }

    // Entity.age is field_6012 at Fabric runtime; Mojmap exposes the same int as tickCount.
    // GetFieldID searches superclasses, so resolving from the concrete player class is valid.
    lc::EnsureFieldID(env, playerCls, &g_autoRodPlayerTickCountField121, {"field_6012", "tickCount"}, "I");
    env->DeleteLocalRef(playerCls);
    return g_autoRodPlayerTickCountField121 != nullptr;
}

bool ReadAutoRodPlayerTick121(JNIEnv* env, jobject player, int* tickOut) {
    if (!tickOut || !EnsureAutoRodPlayerTickMapping121(env, player)) return false;
    const jint tick = env->GetIntField(player, g_autoRodPlayerTickCountField121);
    if (env->ExceptionCheck()) {
        env->ExceptionClear();
        return false;
    }
    *tickOut = static_cast<int>(tick);
    return true;
}

static bool EnsureAutoRodModernMappings(JNIEnv* env, jobject player, bool needRodClass) {
    (void)needRodClass;
    if (!env || !player || !g_mcInstance) return false;
    jclass playerCls = env->GetObjectClass(player);
    if (!playerCls) return false;

    EnsureAutoRodPlayerTickMapping121(env, player);

    lc::EnsureMethodIDAnySig(env, playerCls, &g_autoRodGetInventory121,
        {"method_31548", "getInventory", "m_150109_"}, {"()Lnet/minecraft/class_1661;", "()Lnet/minecraft/world/entity/player/Inventory;", "()Lnet/minecraft/entity/player/PlayerInventory;"});

    jobject inventory = g_autoRodGetInventory121 ? env->CallObjectMethod(player, g_autoRodGetInventory121) : nullptr;
    if (env->ExceptionCheck()) { env->ExceptionClear(); inventory = nullptr; }
    if (inventory) {
        jclass invCls = env->GetObjectClass(inventory);
        if (invCls) {
            lc::EnsureFieldID(env, invCls, &g_autoRodSelectedSlotField121, {"field_7545", "selected", "selectedSlot", "f_35977_"}, "I");
            lc::EnsureMethodIDAnySig(env, invCls, &g_autoRodInventoryGetItem121,
                {"method_5438", "getItem", "getStack", "m_8020_", "getStackInSlot"}, {"(I)Lnet/minecraft/class_1799;", "(I)Lnet/minecraft/world/item/ItemStack;", "(I)Lnet/minecraft/item/ItemStack;"});
            env->DeleteLocalRef(invCls);
        }
        env->DeleteLocalRef(inventory);
    }

    env->DeleteLocalRef(playerCls);
    return g_autoRodGetInventory121 && g_autoRodSelectedSlotField121 &&
        g_autoRodPlayerTickCountField121 &&
        g_autoRodInventoryGetItem121;
}

static bool HasLocalPlayer121(JNIEnv* env) {
    if (!env || !g_mcInstance || !g_playerField_121) return false;
    jobject player = env->GetObjectField(g_mcInstance, g_playerField_121);
    if (env->ExceptionCheck()) {
        env->ExceptionClear();
        if (player) env->DeleteLocalRef(player);
        return false;
    }
    const bool alive = player != nullptr;
    if (player) env->DeleteLocalRef(player);
    return alive;
}

static void TickAutoRodModule121(JNIEnv* env) {
    Config cfg;
    { LockGuard lk(g_configMutex); cfg = g_config; }
    if (!env || !g_stateJniReady || !g_mcInstance || !g_playerField_121 ||
        !HasLocalPlayer121(env)) {
        g_autoRodModule.clearState(g_bridgeContext);
        return;
    }
    lc::game::RuntimeFlags flags = ReadFastPollFlags121();
    lc::game::Mc121GameView view(env, g_mcInstance, g_gameClassLoader, flags);
    g_autoRodModule.observeWorld(g_bridgeContext, view);
    const bool freecamBlocks = freecam_jvmti::BlocksInteraction();
    if (!freecamBlocks) {
        lc::game::ResolveSharedRodPotTrigger(
            g_bridgeContext, view, cfg, g_autoRodModule, g_throwPotModule);
    }
    lc::game::AutoRodBusy busy;
    busy.blockIn = g_blockInModule.active() || g_clutchModule.active() || freecamBlocks;
    busy.throwPot = IsThrowPotTransactionActive121();
    busy.autoHeal = IsAutoHealTransactionActive121();
    busy.anchorAura = lc::game::AnchorAuraBusy121();
    busy.combat = lc::game::AutoCrystalPlacePending121();
    {
        LockGuard lk(g_killAuraRenderMutex_121);
        busy.combat = busy.combat || g_killAuraRenderSnapshot_121.blocking;
    }
    g_autoRodModule.tick(g_bridgeContext, view, cfg, busy);
}

static void TickThrowPotModule121(JNIEnv* env) {
    Config cfg;
    { LockGuard lk(g_configMutex); cfg = g_config; }
    if (!env || !g_stateJniReady || !g_mcInstance || !g_playerField_121 ||
        !HasLocalPlayer121(env)) {
        g_throwPotModule.clearState(g_bridgeContext);
        return;
    }
    lc::game::RuntimeFlags flags = ReadFastPollFlags121();
    lc::game::Mc121GameView view(env, g_mcInstance, g_gameClassLoader, flags);
    const bool freecamBlocks = freecam_jvmti::BlocksInteraction();
    if (freecamBlocks) cfg.throwpotEnabled = false;
    bool blocking = false;
    {
        LockGuard lk(g_killAuraRenderMutex_121);
        blocking = g_killAuraRenderSnapshot_121.blocking;
    }
    const bool busyGate = IsAutoRodTransactionActive121() || blocking ||
        IsAutoHealTransactionActive121() || lc::game::AutoCrystalPlacePending121() ||
        lc::game::AnchorAuraBusy121() || g_blockInModule.active() || g_clutchModule.active() ||
        freecamBlocks;
    g_throwPotModule.tick(g_bridgeContext, view, cfg, busyGate);
}

static void TickAutoHealModule121(JNIEnv* env) {
    Config cfg;
    { LockGuard lk(g_configMutex); cfg = g_config; }
    if (!env || !g_stateJniReady || !g_mcInstance || !g_playerField_121 ||
        !HasLocalPlayer121(env)) {
        g_autoHealModule.clearState(g_bridgeContext);
        return;
    }
    lc::game::RuntimeFlags flags = ReadFastPollFlags121();
    lc::game::Mc121GameView view(env, g_mcInstance, g_gameClassLoader, flags);
    const bool freecamBlocks = freecam_jvmti::BlocksInteraction();
    if (freecamBlocks) cfg.autoHealEnabled = false;
    const bool busyGate = IsAutoRodTransactionActive121() ||
        IsThrowPotTransactionActive121() ||
        lc::game::AnchorAuraBusy121() || g_blockInModule.active() || g_clutchModule.active() ||
        freecamBlocks;
    g_autoHealModule.tick(g_bridgeContext, view, cfg, busyGate);
}


static void TickAutoToolModule121(JNIEnv* env, const Config& cfg) {
    if (!env || !g_stateJniReady || !g_mcInstance || !g_playerField_121) return;
    lc::game::RuntimeFlags flags = ReadFastPollFlags121();
    lc::game::Mc121GameView view(env, g_mcInstance, g_gameClassLoader, flags);
    lc::game::AutoToolBusy busy;
    busy.autoRod = IsAutoRodTransactionActive121();
    busy.throwPot = IsThrowPotTransactionActive121();
    busy.autoHeal = IsAutoHealTransactionActive121();
    busy.blockIn = g_blockInModule.active() || g_clutchModule.active();
    busy.autoCrystal = lc::game::AutoCrystalPlacePending121();
    busy.anchorAura = lc::game::AnchorAuraBusy121();
    {
        LockGuard lk(g_killAuraRenderMutex_121);
        busy.killAura = g_killAuraRenderSnapshot_121.blocking;
    }
    Config toolCfg = cfg;
    if (freecam_jvmti::BlocksInteraction()) toolCfg.autoToolEnabled = false;
    g_autoToolModule.tick(g_bridgeContext, view, toolCfg, busy);
}




// ===================== MODULE STATUS (1.21 / 26.x) =====================
static void SetModuleStatus121(const char* moduleId, const std::string& reason) {
    g_bridgeContext.setModuleStatus(moduleId, reason);
}

static std::string ModuleStatusJson121() {
    return g_bridgeContext.moduleStatusJson();
}

static void UpdateSimpleModuleStatus121(const Config& cfg) {
    if (!cfg.fastPlace) SetModuleStatus121("fastplace", "");
    SetModuleStatus121("nohurtcam", cfg.noHurtCam && !g_hurtTimeField_121
        ? "Waiting for LivingEntity.hurtTime mapping" : "");
    SetModuleStatus121("tnttimer", cfg.tntTimer && !g_tntClass_121 && g_mcInstance
        ? "Primed TNT class did not load" : "");
}

// ===================== BETA OVERLAY SCANS (1.21 / 26.x) =====================
static jmethodID g_betaStackGetItem_121 = nullptr;
static jmethodID g_betaItemTranslationKey_121 = nullptr;

static jobject StackGetItem121(JNIEnv* env, jobject stack) {
    if (!env || !stack) return nullptr;
    if (!g_betaStackGetItem_121) {
        jclass sc = env->GetObjectClass(stack);
        static const char* const names[] = { "getItem", "method_7909", "m_41720_", nullptr };
        static const char* const sigs[] = {
            "()Lnet/minecraft/world/item/Item;",
            "()Lnet/minecraft/class_1792;",
            "()Lnet/minecraft/item/Item;",
            nullptr
        };
        g_betaStackGetItem_121 = FindMethod121(env, sc, names, sigs);
        if (sc) env->DeleteLocalRef(sc);
    }
    if (!g_betaStackGetItem_121) return nullptr;
    jobject item = env->CallObjectMethod(stack, g_betaStackGetItem_121);
    if (env->ExceptionCheck()) { env->ExceptionClear(); return nullptr; }
    return item;
}

static std::string ItemTranslationKey121(JNIEnv* env, jobject item) {
    if (!env || !item) return "";
    if (!g_betaItemTranslationKey_121) {
        static const char* const itemNames[] = {
            "net.minecraft.class_1792", "net.minecraft.world.item.Item", "net.minecraft.item.Item", nullptr
        };
        jclass itemCls = LoadModernClassGlobal(env, itemNames);
        static const char* const names[] = { "getDescriptionId", "getTranslationKey", "method_7876", nullptr };
        static const char* const sigs[] = { "()Ljava/lang/String;", nullptr };
        g_betaItemTranslationKey_121 = FindMethod121(env, itemCls, names, sigs);
        if (itemCls) env->DeleteGlobalRef(itemCls);
    }
    if (!g_betaItemTranslationKey_121) return "";
    jstring js = (jstring)env->CallObjectMethod(item, g_betaItemTranslationKey_121);
    if (env->ExceptionCheck() || !js) { env->ExceptionClear(); return ""; }
    const char* utf = env->GetStringUTFChars(js, nullptr);
    std::string out = utf ? utf : "";
    if (utf) env->ReleaseStringUTFChars(js, utf);
    env->DeleteLocalRef(js);
    return out;
}

static jobject MainHandStack121(JNIEnv* env, jobject entity) {
    if (!env || !entity) return nullptr;
    EnsureEntityMethods(env, entity);
    if (!g_getMainHandStack_121) return nullptr;
    jobject stack = env->CallObjectMethod(entity, g_getMainHandStack_121);
    if (env->ExceptionCheck()) { env->ExceptionClear(); return nullptr; }
    return stack;
}

// ── Trajectories ──
struct ModernTrajectorySnap {
    bool active = false;
    std::vector<lc::beta::TrajPoint> points;
    bool hitBlock = false;
    lc::beta::TrajPoint impact = { 0, 0, 0 };
};
static ModernTrajectorySnap g_modernTraj;
static Mutex g_modernTrajMutex;
static jclass g_trajBowCls_121 = nullptr, g_trajSnowballCls_121 = nullptr, g_trajEggCls_121 = nullptr;
static jclass g_trajPearlCls_121 = nullptr, g_trajPotionCls_121 = nullptr, g_trajExpCls_121 = nullptr;
static bool g_trajClassesTried_121 = false;
static jmethodID g_trajUseTicks_121 = nullptr;
static jmethodID g_trajEyeY_121 = nullptr;
static jmethodID g_trajKnownMove_121 = nullptr;
static jfieldID g_trajVelX_121 = nullptr, g_trajVelY_121 = nullptr, g_trajVelZ_121 = nullptr;

// Projectile.shootFromRotation adds the shooter's known movement to the launch
// velocity (Y only while airborne). Capture it for every projectile kind so a
// moving player's preview matches the projectile the game actually spawns.
static void ReadTrajectoryShooterVelocity121(JNIEnv* env, jobject self,
                                             double* outVx, double* outVy, double* outVz) {
    *outVx = *outVy = *outVz = 0.0;
    if (!env || !self) return;
    if (!g_trajKnownMove_121) {
        jclass pc = env->GetObjectClass(self);
        if (env->ExceptionCheck() || !pc) { env->ExceptionClear(); return; }
        static const char* const names[] = {
            "method_60478", "getKnownMovement", "getMovement",
            "method_18798", "getDeltaMovement", "getVelocity", "m_20184_", nullptr
        };
        static const char* const sigs[] = {
            "()Lnet/minecraft/world/phys/Vec3;",
            "()Lnet/minecraft/class_243;",
            "()Lnet/minecraft/util/math/Vec3d;",
            nullptr
        };
        g_trajKnownMove_121 = FindMethod121(env, pc, names, sigs);
        env->DeleteLocalRef(pc);
    }
    if (!g_trajKnownMove_121) return;
    jobject vec = env->CallObjectMethod(self, g_trajKnownMove_121);
    if (env->ExceptionCheck() || !vec) {
        if (env->ExceptionCheck()) env->ExceptionClear();
        if (vec) env->DeleteLocalRef(vec);
        return;
    }
    if (!g_trajVelX_121 || !g_trajVelY_121 || !g_trajVelZ_121) {
        jclass vc = env->GetObjectClass(vec);
        if (env->ExceptionCheck() || !vc) {
            env->ExceptionClear(); env->DeleteLocalRef(vec); return;
        }
        static const char* const xNames[] = { "x", "field_1352", "f_82479_", "xCoord", nullptr };
        static const char* const yNames[] = { "y", "field_1351", "f_82480_", "yCoord", nullptr };
        static const char* const zNames[] = { "field_1350", "z", "f_82481_", "zCoord", nullptr };
        static const char* const dSig[] = { "D", nullptr };
        g_trajVelX_121 = FindField121(env, vc, xNames, dSig);
        g_trajVelY_121 = FindField121(env, vc, yNames, dSig);
        g_trajVelZ_121 = FindField121(env, vc, zNames, dSig);
        env->DeleteLocalRef(vc);
    }
    if (!g_trajVelX_121 || !g_trajVelY_121 || !g_trajVelZ_121) {
        env->DeleteLocalRef(vec);
        return;
    }
    double vx = env->GetDoubleField(vec, g_trajVelX_121);
    double vy = env->GetDoubleField(vec, g_trajVelY_121);
    double vz = env->GetDoubleField(vec, g_trajVelZ_121);
    env->DeleteLocalRef(vec);
    if (env->ExceptionCheck()) { env->ExceptionClear(); return; }
    if (!std::isfinite(vx) || !std::isfinite(vy) || !std::isfinite(vz)) return;
    if (g_isOnGround_121) {
        jboolean grounded = env->CallBooleanMethod(self, g_isOnGround_121);
        if (env->ExceptionCheck()) { env->ExceptionClear(); vy = 0.0; }
        else if (grounded == JNI_TRUE) vy = 0.0;
    } else {
        vy = 0.0;
    }
    *outVx = vx; *outVy = vy; *outVz = vz;
}

static void ClearModernTrajectory() {
    LockGuard lk(g_modernTrajMutex);
    g_modernTraj = ModernTrajectorySnap();
}

static void UpdateTrajectories121(JNIEnv* env, const Config& cfg) {
    if (!cfg.trajectories) SetModuleStatus121("trajectories", "");
    if (!env || !cfg.trajectories || !g_mcInstance || !g_playerField_121) { ClearModernTrajectory(); return; }
    if (!g_trajClassesTried_121) {
        g_trajClassesTried_121 = true;
        static const char* const bow[] = { "net.minecraft.class_1753", "net.minecraft.world.item.BowItem", "net.minecraft.item.BowItem", nullptr };
        static const char* const snow[] = { "net.minecraft.class_1823", "net.minecraft.world.item.SnowballItem", "net.minecraft.item.SnowballItem", nullptr };
        static const char* const egg[] = { "net.minecraft.class_1771", "net.minecraft.world.item.EggItem", "net.minecraft.item.EggItem", nullptr };
        static const char* const pearl[] = { "net.minecraft.class_1776", "net.minecraft.world.item.EnderpearlItem", "net.minecraft.item.EnderPearlItem", nullptr };
        static const char* const potion[] = { "net.minecraft.class_4537", "net.minecraft.world.item.ThrowablePotionItem", "net.minecraft.item.ThrowablePotionItem", nullptr };
        static const char* const exp[] = { "net.minecraft.class_1779", "net.minecraft.world.item.ExperienceBottleItem", "net.minecraft.item.ExperienceBottleItem", nullptr };
        g_trajBowCls_121 = LoadModernClassGlobal(env, bow);
        g_trajSnowballCls_121 = LoadModernClassGlobal(env, snow);
        g_trajEggCls_121 = LoadModernClassGlobal(env, egg);
        g_trajPearlCls_121 = LoadModernClassGlobal(env, pearl);
        g_trajPotionCls_121 = LoadModernClassGlobal(env, potion);
        g_trajExpCls_121 = LoadModernClassGlobal(env, exp);
    }
    if (!g_trajBowCls_121 && !g_trajSnowballCls_121) {
        SetModuleStatus121("trajectories", "Projectile item classes did not load");
        ClearModernTrajectory();
        return;
    }
    jobject self = env->GetObjectField(g_mcInstance, g_playerField_121);
    if (env->ExceptionCheck()) { env->ExceptionClear(); self = nullptr; }
    if (!self) { ClearModernTrajectory(); return; }

    jobject stack = MainHandStack121(env, self);
    jobject item = StackGetItem121(env, stack);
    lc::beta::ProjectileKind kind = lc::beta::PROJECTILE_NONE;
    int useTicks = 0;
    if (item) {
        auto is = [&](jclass c) { return c && env->IsInstanceOf(item, c) == JNI_TRUE; };
        if (is(g_trajBowCls_121)) {
            kind = lc::beta::PROJECTILE_BOW;
            if (!g_trajUseTicks_121) {
                jclass pc = env->GetObjectClass(self);
                static const char* const names[] = { "getItemUseTime", "getTicksUsingItem", "method_6048", nullptr };
                static const char* const sigs[] = { "()I", nullptr };
                g_trajUseTicks_121 = FindMethod121(env, pc, names, sigs);
                if (pc) env->DeleteLocalRef(pc);
            }
            if (g_trajUseTicks_121) {
                useTicks = env->CallIntMethod(self, g_trajUseTicks_121);
                if (env->ExceptionCheck()) { env->ExceptionClear(); useTicks = 0; }
            }
        } else if (is(g_trajSnowballCls_121) || is(g_trajEggCls_121) || is(g_trajPearlCls_121)) {
            kind = lc::beta::PROJECTILE_THROWABLE;
        } else if (is(g_trajPotionCls_121)) {
            kind = lc::beta::PROJECTILE_POTION;
        } else if (is(g_trajExpCls_121)) {
            kind = lc::beta::PROJECTILE_EXP_BOTTLE;
        }
        env->DeleteLocalRef(item);
    }
    if (stack) env->DeleteLocalRef(stack);

    ModernTrajectorySnap snap;
    lc::beta::ProjectileParams params = lc::beta::ParamsFor(kind, useTicks);
    if (params.valid && g_getX_121 && g_getYaw_121 && g_getPitch_121) {
        if (!g_trajEyeY_121) {
            jclass pc = env->GetObjectClass(self);
            static const char* const names[] = { "getEyeY", "method_23320", nullptr };
            static const char* const sigs[] = { "()D", nullptr };
            g_trajEyeY_121 = FindMethod121(env, pc, names, sigs);
            if (pc) env->DeleteLocalRef(pc);
        }
        const double px = CallDoubleNoArgs(env, self, g_getX_121);
        const double pz = CallDoubleNoArgs(env, self, g_getZ_121);
        const double eyeY = g_trajEyeY_121 ? CallDoubleNoArgs(env, self, g_trajEyeY_121)
                                           : CallDoubleNoArgs(env, self, g_getY_121) + 1.62;
        const float yaw = CallFloatNoArgs(env, self, g_getYaw_121);
        const float pitch = CallFloatNoArgs(env, self, g_getPitch_121);
        // 1.21.11+/26.x Projectile.shootFromRotation adds the shooter's known
        // movement to every projectile's launch velocity (Y only while airborne).
        double shooterVx = 0.0, shooterVy = 0.0, shooterVz = 0.0;
        ReadTrajectoryShooterVelocity121(env, self, &shooterVx, &shooterVy, &shooterVz);
        // Modern projectiles spawn at eye height - 0.1 with no sideways offset.
        lc::beta::TrajectoryResult r = lc::beta::SimulateTrajectory(
            px, eyeY - 0.1, pz, yaw, pitch, params,
            [&](int bx, int by, int bz) { return IsSolidBlockAt121(env, bx + 0.5, by + 0.5, bz + 0.5); },
            lc::beta::TrajectorySteps(kind), -64.0, shooterVx, shooterVy, shooterVz);
        snap.active = r.points.size() >= 2;
        snap.points.swap(r.points);
        snap.hitBlock = r.hitBlock;
        snap.impact = r.impact;
    }
    env->DeleteLocalRef(self);
    SetModuleStatus121("trajectories", "");
    LockGuard lk(g_modernTrajMutex);
    g_modernTraj.active = snap.active;
    g_modernTraj.points.swap(snap.points);
    g_modernTraj.hitBlock = snap.hitBlock;
    g_modernTraj.impact = snap.impact;
}

// ── Murder Mystery ──
static std::vector<aoko::ui::MurderTag> g_modernMurder;
static Mutex g_modernMurderMutex;
static std::unordered_set<std::string> g_modernMurderers;
static jobject g_modernMurderWorld = nullptr;

static void ClearModernMurderMystery(JNIEnv* env) {
    { LockGuard lk(g_modernMurderMutex); g_modernMurder.clear(); }
    g_modernMurderers.clear();
    if (env && g_modernMurderWorld) { env->DeleteGlobalRef(g_modernMurderWorld); g_modernMurderWorld = nullptr; }
}

static void UpdateMurderMystery121(JNIEnv* env, const Config& cfg) {
    if (!cfg.murderMystery) SetModuleStatus121("murdermystery", "");
    if (!env || !cfg.murderMystery || !g_mcInstance || !g_worldField_121 || !g_playerField_121) {
        ClearModernMurderMystery(env);
        return;
    }
    jobject world = env->GetObjectField(g_mcInstance, g_worldField_121);
    jobject self = env->GetObjectField(g_mcInstance, g_playerField_121);
    if (env->ExceptionCheck()) { env->ExceptionClear(); world = nullptr; self = nullptr; }
    if (!world || !self) {
        if (world) env->DeleteLocalRef(world);
        if (self) env->DeleteLocalRef(self);
        ClearModernMurderMystery(env);
        return;
    }
    if (!g_modernMurderWorld || env->IsSameObject(world, g_modernMurderWorld) != JNI_TRUE) {
        ClearModernMurderMystery(env); // new world = new round
        g_modernMurderWorld = env->NewGlobalRef(world);
    }
    EnsureEntityMethods(env, self);
    DiscoverWorldPlayersListField(env, world);
    jobject list = g_worldPlayersListField_121 ? env->GetObjectField(world, g_worldPlayersListField_121) : nullptr;
    if (env->ExceptionCheck()) { env->ExceptionClear(); list = nullptr; }
    jobjectArray arr = nullptr;
    if (list) {
        jclass colCls = env->FindClass("java/util/Collection");
        jmethodID toArray = colCls ? env->GetMethodID(colCls, "toArray", "()[Ljava/lang/Object;") : nullptr;
        if (env->ExceptionCheck()) { env->ExceptionClear(); toArray = nullptr; }
        if (colCls) env->DeleteLocalRef(colCls);
        if (toArray) arr = (jobjectArray)env->CallObjectMethod(list, toArray);
        if (env->ExceptionCheck()) { env->ExceptionClear(); arr = nullptr; }
    }
    if (!arr || !g_getX_121) {
        SetModuleStatus121("murdermystery", "Missing world player list mapping");
        if (arr) env->DeleteLocalRef(arr);
        if (list) env->DeleteLocalRef(list);
        env->DeleteLocalRef(self);
        env->DeleteLocalRef(world);
        return;
    }
    const double sx = CallDoubleNoArgs(env, self, g_getX_121);
    const double sy = CallDoubleNoArgs(env, self, g_getY_121);
    const double sz = CallDoubleNoArgs(env, self, g_getZ_121);
    const int n = (std::min)(200, (int)env->GetArrayLength(arr));

    lc::target::Policy policy;
    policy.skipTeammates = false;
    std::vector<aoko::ui::MurderTag> local;
    for (int i = 0; i < n; ++i) {
        jobject ent = env->GetObjectArrayElement(arr, i);
        if (env->ExceptionCheck()) { env->ExceptionClear(); break; }
        if (!ent) continue;
        lc::target::Facts facts = BuildTargetFacts121(env, self, ent, false, true);
        facts.healthKnown = false;
        if (!lc::target::IsValid(facts, policy)) { env->DeleteLocalRef(ent); continue; }

        jobject stack = MainHandStack121(env, ent);
        jobject item = StackGetItem121(env, stack);
        const std::string key = ItemTranslationKey121(env, item);
        if (item) env->DeleteLocalRef(item);
        if (stack) env->DeleteLocalRef(stack);

        const bool known = g_modernMurderers.count(facts.stableName) != 0;
        const lc::beta::MurderRole role = lc::beta::ClassifyMurderRole(key, known);
        if (role == lc::beta::MM_ROLE_MURDERER) g_modernMurderers.insert(facts.stableName);
        if (role != lc::beta::MM_ROLE_NONE) {
            aoko::ui::MurderTag tag;
            tag.name = facts.stableName;
            tag.x = CallDoubleNoArgs(env, ent, g_getX_121);
            tag.y = CallDoubleNoArgs(env, ent, g_getY_121);
            tag.z = CallDoubleNoArgs(env, ent, g_getZ_121);
            const double dx = tag.x - sx, dy = tag.y - sy, dz = tag.z - sz;
            tag.dist = (float)std::sqrt(dx * dx + dy * dy + dz * dz);
            tag.role = (int)role;
            local.push_back(tag);
        }
        env->DeleteLocalRef(ent);
    }
    env->DeleteLocalRef(arr);
    env->DeleteLocalRef(list);
    env->DeleteLocalRef(self);
    env->DeleteLocalRef(world);
    SetModuleStatus121("murdermystery", "");
    LockGuard lk(g_modernMurderMutex);
    g_modernMurder.swap(local);
}

// ── Break Progress ──
static std::vector<aoko::ui::BreakTag> g_modernBreaks;
static Mutex g_modernBreaksMutex;
static jfieldID g_bpWorldMapField_121 = nullptr;     // ClientLevel.destroyingBlocks (26.x)
static jfieldID g_bpRendererField_121 = nullptr;     // Minecraft.worldRenderer / levelRenderer
static jfieldID g_bpRendererMapField_121 = nullptr;  // WorldRenderer.blockBreakingInfos (1.21)
static jfieldID g_bpGameModeField_121 = nullptr;
static jfieldID g_bpSelfPosField_121 = nullptr;
static jfieldID g_bpSelfProgressField_121 = nullptr;
static jmethodID g_bpInfoActor_121 = nullptr, g_bpInfoPos_121 = nullptr, g_bpInfoStage_121 = nullptr;
static jmethodID g_bpPosX_121 = nullptr, g_bpPosY_121 = nullptr, g_bpPosZ_121 = nullptr;
static jmethodID g_bpWorldGetEntity_121 = nullptr;
static jmethodID g_bpEntityGetId_121 = nullptr;
static jmethodID g_bpMapValues_121 = nullptr, g_bpToArray_121 = nullptr;
static bool g_bpResolved_121 = false;

static void ResolveBreakProgress121(JNIEnv* env, jobject world, jobject self) {
    if (g_bpResolved_121 || !env || !g_mcInstance || !world || !self) return;
    g_bpResolved_121 = true;
    static const char* const mapSig[] = { "Lit/unimi/dsi/fastutil/ints/Int2ObjectMap;", nullptr };
    jclass worldCls = env->GetObjectClass(world);
    static const char* const worldMapNames[] = { "destroyingBlocks", nullptr };
    g_bpWorldMapField_121 = FindField121(env, worldCls, worldMapNames, mapSig);
    static const char* const getEntNames[] = { "getEntityById", "getEntity", "method_8469", nullptr };
    static const char* const getEntSigs[] = {
        "(I)Lnet/minecraft/world/entity/Entity;", "(I)Lnet/minecraft/class_1297;", "(I)Lnet/minecraft/entity/Entity;", nullptr
    };
    g_bpWorldGetEntity_121 = FindMethod121(env, worldCls, getEntNames, getEntSigs);
    if (worldCls) env->DeleteLocalRef(worldCls);

    jclass mcCls = env->GetObjectClass(g_mcInstance);
    if (!g_bpWorldMapField_121) {
        static const char* const rNames[] = { "worldRenderer", "levelRenderer", "field_1769", nullptr };
        static const char* const rSigs[] = {
            "Lnet/minecraft/class_761;", "Lnet/minecraft/client/renderer/LevelRenderer;",
            "Lnet/minecraft/client/render/WorldRenderer;", nullptr
        };
        g_bpRendererField_121 = FindField121(env, mcCls, rNames, rSigs);
        if (g_bpRendererField_121) {
            jobject r = env->GetObjectField(g_mcInstance, g_bpRendererField_121);
            if (env->ExceptionCheck()) { env->ExceptionClear(); r = nullptr; }
            if (r) {
                jclass rc = env->GetObjectClass(r);
                static const char* const mNames[] = { "blockBreakingInfos", "destroyingBlocks", "field_4058", nullptr };
                g_bpRendererMapField_121 = FindField121(env, rc, mNames, mapSig);
                if (rc) env->DeleteLocalRef(rc);
                env->DeleteLocalRef(r);
            }
        }
    }
    static const char* const gmNames[] = { "gameMode", "interactionManager", "field_1761", nullptr };
    static const char* const gmSigs[] = {
        "Lnet/minecraft/client/multiplayer/MultiPlayerGameMode;", "Lnet/minecraft/class_636;",
        "Lnet/minecraft/client/network/ClientPlayerInteractionManager;", nullptr
    };
    g_bpGameModeField_121 = FindField121(env, mcCls, gmNames, gmSigs);
    if (mcCls) env->DeleteLocalRef(mcCls);
    if (g_bpGameModeField_121) {
        jobject gm = env->GetObjectField(g_mcInstance, g_bpGameModeField_121);
        if (env->ExceptionCheck()) { env->ExceptionClear(); gm = nullptr; }
        if (gm) {
            jclass gc = env->GetObjectClass(gm);
            static const char* const posNames[] = { "destroyBlockPos", "currentBreakingPos", "field_3714", nullptr };
            static const char* const posSigs[] = {
                "Lnet/minecraft/core/BlockPos;", "Lnet/minecraft/class_2338;", "Lnet/minecraft/util/math/BlockPos;", nullptr
            };
            g_bpSelfPosField_121 = FindField121(env, gc, posNames, posSigs);
            static const char* const progNames[] = { "destroyProgress", "currentBreakingProgress", "field_3715", nullptr };
            static const char* const floatSig[] = { "F", nullptr };
            g_bpSelfProgressField_121 = FindField121(env, gc, progNames, floatSig);
            if (gc) env->DeleteLocalRef(gc);
            env->DeleteLocalRef(gm);
        }
    }
    static const char* const posCls[] = {
        "net.minecraft.class_2382", "net.minecraft.core.Vec3i", "net.minecraft.util.math.Vec3i", nullptr
    };
    jclass vec3i = LoadModernClassGlobal(env, posCls);
    static const char* const intSig[] = { "()I", nullptr };
    static const char* const xNames[] = { "getX", "method_10263", nullptr };
    static const char* const yNames[] = { "getY", "method_10264", nullptr };
    static const char* const zNames[] = { "getZ", "method_10260", nullptr };
    g_bpPosX_121 = FindMethod121(env, vec3i, xNames, intSig);
    g_bpPosY_121 = FindMethod121(env, vec3i, yNames, intSig);
    g_bpPosZ_121 = FindMethod121(env, vec3i, zNames, intSig);
    if (vec3i) env->DeleteGlobalRef(vec3i);
    jclass selfCls = env->GetObjectClass(self);
    static const char* const idNames[] = { "getId", "method_5628", nullptr };
    g_bpEntityGetId_121 = FindMethod121(env, selfCls, idNames, intSig);
    if (selfCls) env->DeleteLocalRef(selfCls);
    jclass mapCls = env->FindClass("java/util/Map");
    if (mapCls) { g_bpMapValues_121 = env->GetMethodID(mapCls, "values", "()Ljava/util/Collection;"); env->DeleteLocalRef(mapCls); }
    jclass colCls = env->FindClass("java/util/Collection");
    if (colCls) { g_bpToArray_121 = env->GetMethodID(colCls, "toArray", "()[Ljava/lang/Object;"); env->DeleteLocalRef(colCls); }
    if (env->ExceptionCheck()) env->ExceptionClear();
}

static bool ReadBlockPos121(JNIEnv* env, jobject pos, int* x, int* y, int* z) {
    if (!pos || !g_bpPosX_121 || !g_bpPosY_121 || !g_bpPosZ_121) return false;
    *x = env->CallIntMethod(pos, g_bpPosX_121);
    *y = env->CallIntMethod(pos, g_bpPosY_121);
    *z = env->CallIntMethod(pos, g_bpPosZ_121);
    if (env->ExceptionCheck()) { env->ExceptionClear(); return false; }
    return true;
}

static void UpdateBreakProgress121(JNIEnv* env, const Config& cfg) {
    if (!cfg.breakProgress) SetModuleStatus121("breakprogress", "");
    if (!env || !cfg.breakProgress || !g_mcInstance || !g_worldField_121 || !g_playerField_121) {
        LockGuard lk(g_modernBreaksMutex);
        g_modernBreaks.clear();
        return;
    }
    jobject world = env->GetObjectField(g_mcInstance, g_worldField_121);
    jobject self = env->GetObjectField(g_mcInstance, g_playerField_121);
    if (env->ExceptionCheck()) { env->ExceptionClear(); world = nullptr; self = nullptr; }
    if (!world || !self) {
        if (world) env->DeleteLocalRef(world);
        if (self) env->DeleteLocalRef(self);
        return;
    }
    ResolveBreakProgress121(env, world, self);
    const bool othersReady = (g_bpWorldMapField_121 || (g_bpRendererField_121 && g_bpRendererMapField_121)) &&
        g_bpMapValues_121 && g_bpToArray_121;
    const bool selfReady = g_bpGameModeField_121 && g_bpSelfPosField_121 && g_bpSelfProgressField_121;
    SetModuleStatus121("breakprogress", (!othersReady && !selfReady)
        ? "Missing block-destruction and game-mode mappings"
        : (othersReady ? "" : "Only your own mining is shown (destroyingBlocks mapping missing)"));

    std::vector<aoko::ui::BreakTag> local;
    jint selfId = -1;
    if (g_bpEntityGetId_121) {
        selfId = env->CallIntMethod(self, g_bpEntityGetId_121);
        if (env->ExceptionCheck()) { env->ExceptionClear(); selfId = -1; }
    }
    if (selfReady) {
        jobject gm = env->GetObjectField(g_mcInstance, g_bpGameModeField_121);
        if (env->ExceptionCheck()) { env->ExceptionClear(); gm = nullptr; }
        if (gm) {
            float prog = env->GetFloatField(gm, g_bpSelfProgressField_121);
            jobject pos = env->GetObjectField(gm, g_bpSelfPosField_121);
            if (env->ExceptionCheck()) { env->ExceptionClear(); prog = 0.0f; pos = nullptr; }
            int bx, by, bz;
            if (prog > 0.0f && ReadBlockPos121(env, pos, &bx, &by, &bz)) {
                aoko::ui::BreakTag tag;
                tag.x = bx + 0.5; tag.y = by + 0.5; tag.z = bz + 0.5;
                tag.percent = lc::beta::BreakDamageToPercent(prog);
                tag.self = true;
                local.push_back(tag);
            }
            if (pos) env->DeleteLocalRef(pos);
            env->DeleteLocalRef(gm);
        }
    }
    if (othersReady) {
        jobject map = nullptr;
        if (g_bpWorldMapField_121) {
            map = env->GetObjectField(world, g_bpWorldMapField_121);
        } else {
            jobject r = env->GetObjectField(g_mcInstance, g_bpRendererField_121);
            if (r && !env->ExceptionCheck()) map = env->GetObjectField(r, g_bpRendererMapField_121);
            if (r) env->DeleteLocalRef(r);
        }
        if (env->ExceptionCheck()) { env->ExceptionClear(); map = nullptr; }
        jobject values = map ? env->CallObjectMethod(map, g_bpMapValues_121) : nullptr;
        jobjectArray arr = values ? (jobjectArray)env->CallObjectMethod(values, g_bpToArray_121) : nullptr;
        if (env->ExceptionCheck()) { env->ExceptionClear(); arr = nullptr; }
        const int n = arr ? (std::min)(64, (int)env->GetArrayLength(arr)) : 0;
        for (int i = 0; i < n; ++i) {
            jobject info = env->GetObjectArrayElement(arr, i);
            if (env->ExceptionCheck()) { env->ExceptionClear(); break; }
            if (!info) continue;
            if (!g_bpInfoActor_121 || !g_bpInfoPos_121 || !g_bpInfoStage_121) {
                jclass ic = env->GetObjectClass(info);
                static const char* const intSig[] = { "()I", nullptr };
                static const char* const actorNames[] = { "getActorId", "getId", "method_34868", nullptr };
                static const char* const stageNames[] = { "getStage", "getProgress", "method_13988", nullptr };
                static const char* const posNames[] = { "getPos", "method_13991", nullptr };
                static const char* const posSigs[] = {
                    "()Lnet/minecraft/core/BlockPos;", "()Lnet/minecraft/class_2338;", "()Lnet/minecraft/util/math/BlockPos;", nullptr
                };
                g_bpInfoActor_121 = FindMethod121(env, ic, actorNames, intSig);
                g_bpInfoStage_121 = FindMethod121(env, ic, stageNames, intSig);
                g_bpInfoPos_121 = FindMethod121(env, ic, posNames, posSigs);
                if (ic) env->DeleteLocalRef(ic);
            }
            if (!g_bpInfoActor_121 || !g_bpInfoPos_121 || !g_bpInfoStage_121) { env->DeleteLocalRef(info); break; }
            jint actor = env->CallIntMethod(info, g_bpInfoActor_121);
            jint stage = env->CallIntMethod(info, g_bpInfoStage_121);
            jobject pos = env->CallObjectMethod(info, g_bpInfoPos_121);
            if (env->ExceptionCheck()) { env->ExceptionClear(); env->DeleteLocalRef(info); continue; }
            int bx, by, bz;
            if (actor != selfId && stage >= 0 && ReadBlockPos121(env, pos, &bx, &by, &bz)) {
                aoko::ui::BreakTag tag;
                tag.x = bx + 0.5; tag.y = by + 0.5; tag.z = bz + 0.5;
                tag.percent = lc::beta::BreakStageToPercent(stage);
                tag.self = false;
                if (g_bpWorldGetEntity_121) {
                    jobject breaker = env->CallObjectMethod(world, g_bpWorldGetEntity_121, actor);
                    if (env->ExceptionCheck()) { env->ExceptionClear(); breaker = nullptr; }
                    if (breaker) {
                        if (g_playerEntityClass_121 && env->IsInstanceOf(breaker, g_playerEntityClass_121) == JNI_TRUE)
                            tag.breaker = GetStablePlayerName(env, breaker);
                        env->DeleteLocalRef(breaker);
                    }
                }
                local.push_back(tag);
            }
            if (pos) env->DeleteLocalRef(pos);
            env->DeleteLocalRef(info);
        }
        if (arr) env->DeleteLocalRef(arr);
        if (values) env->DeleteLocalRef(values);
        if (map) env->DeleteLocalRef(map);
    }
    env->DeleteLocalRef(self);
    env->DeleteLocalRef(world);
    LockGuard lk(g_modernBreaksMutex);
    g_modernBreaks.swap(local);
}

static void ClearModernBetaOverlays(JNIEnv* env) {
    ClearModernTrajectory();
    ClearModernMurderMystery(env);
    { LockGuard lk(g_modernBreaksMutex); g_modernBreaks.clear(); }
}

// Re-arms the Beta modules' resolve-once latches and releases their class refs.
// Called from the mapping reload path and from CleanupJniGlobals.
static void ResetBetaModuleCaches121(JNIEnv* env) {
    DeleteGlobalRefSafe(env, g_livingEntityClass_121);
    g_entityHitResultGetEntity_121 = nullptr;
    g_hitSelectResolved_121 = false;
    DeleteGlobalRefSafe(env, g_trajBowCls_121);
    DeleteGlobalRefSafe(env, g_trajSnowballCls_121);
    DeleteGlobalRefSafe(env, g_trajEggCls_121);
    DeleteGlobalRefSafe(env, g_trajPearlCls_121);
    DeleteGlobalRefSafe(env, g_trajPotionCls_121);
    DeleteGlobalRefSafe(env, g_trajExpCls_121);
    g_trajClassesTried_121 = false;
    g_trajUseTicks_121 = nullptr;
    g_trajEyeY_121 = nullptr;
    g_trajKnownMove_121 = nullptr;
    g_trajVelX_121 = g_trajVelY_121 = g_trajVelZ_121 = nullptr;
    g_betaStackGetItem_121 = nullptr;
    g_betaItemTranslationKey_121 = nullptr;
    g_bpWorldMapField_121 = nullptr;
    g_bpRendererField_121 = nullptr;
    g_bpRendererMapField_121 = nullptr;
    g_bpGameModeField_121 = nullptr;
    g_bpSelfPosField_121 = nullptr;
    g_bpSelfProgressField_121 = nullptr;
    g_bpInfoActor_121 = g_bpInfoPos_121 = g_bpInfoStage_121 = nullptr;
    g_bpPosX_121 = g_bpPosY_121 = g_bpPosZ_121 = nullptr;
    g_bpWorldGetEntity_121 = nullptr;
    g_bpEntityGetId_121 = nullptr;
    g_bpResolved_121 = false;
    DeleteGlobalRefSafe(env, g_modernMurderWorld);
    g_modernMurderers.clear();
}

static DWORD WINAPI FastPollThreadProc(LPVOID) {
    JNIEnv* env = JniEnv::Get(g_jvm);
    if (!env) return 1;
    DWORD lastBacktrackMs = 0;
    DWORD lastBlockInMs = 0;
    DWORD lastClutchMs = 0;
    while (IsBridgeRunning121()) {
        if (g_stateJniReady) {
            {
                LockGuard remapGuard(g_jniRemapMtx);
                if (g_stateJniReady) {
                    UpdateJniState();
                    if (InterlockedCompareExchange(&g_pendingLoadingTransition121, 0, 0) == 0) {
                    TickAutoRodModule121(env);
                    TickThrowPotModule121(env);
                    TickAutoHealModule121(env);
                    const DWORD pollNowMs = GetTickCount();
                    {
                        Config blockInCfg;
                        { LockGuard lk(g_configMutex); blockInCfg = g_config; }
                        const bool freecamBlocksFast = freecam_jvmti::BlocksInteraction();
                        if (freecamBlocksFast) blockInCfg.blockInEnabled = false;
                        const bool blockInEnabled =
                            blockInCfg.blockInEnabled || g_blockInModule.active();
                        const bool blockInDue = blockInEnabled &&
                            lc::IsTelemetryIntervalDue(pollNowMs, lastBlockInMs, lc::kBlockInIntervalMs);
                        const bool clutchDue = (blockInCfg.clutchEnabled || g_clutchModule.active()) &&
                            lc::IsTelemetryIntervalDue(pollNowMs, lastClutchMs, lc::kClutchIntervalMs);
                        if (blockInDue || clutchDue) {
                            lc::game::RuntimeFlags flags = ReadFastPollFlags121();
                            lc::game::Mc121GameView view(env, g_mcInstance, g_gameClassLoader, flags);
                            lc::game::BlockInBusy busy;
                            {
                                LockGuard lk(g_killAuraRenderMutex_121);
                                busy.killAuraBlocking = g_killAuraRenderSnapshot_121.blocking;
                            }
                            busy.autoRod = IsAutoRodTransactionActive121();
                            busy.throwPot = IsThrowPotTransactionActive121();
                            busy.autoHeal = IsAutoHealTransactionActive121();
                            busy.autoTool = g_autoToolModule.busy();
                            int blockInTick = -1;
                            const bool blockInTickValid = view.readPlayerTick(blockInTick);
                            busy.autoCrystal = lc::game::AutoCrystalLookActive121() ||
                                (blockInTickValid && lc::game::AutoCrystalActedOnTick121(blockInTick));
                            busy.autoCrystalPlacePending = lc::game::AutoCrystalPlacePending121();
                            busy.anchorAura = lc::game::AnchorAuraBusy121() || lc::game::AnchorAuraLookActive121();
                            busy.autoTotem = lc::game::IsAutoTotemTransactionActive121();
                            busy.autoMace = lc::game::AutoMaceSmashActive121();
                            if (blockInDue) {
                                g_blockInModule.tick(g_bridgeContext, view, blockInCfg, busy);
                                lastBlockInMs = pollNowMs;
                            }
                            if (clutchDue) {
                                g_clutchModule.tick(g_bridgeContext, view, blockInCfg, pollNowMs,
                                    freecamBlocksFast || busy.any() || g_blockInModule.active());
                                lastClutchMs = pollNowMs;
                            }
                        }
                    }
                    {
                        Config cfg;
                        { LockGuard lk(g_configMutex); cfg = g_config; }
                        if (cfg.autoToolEnabled || g_autoToolModule.busy()) {
                            TickAutoToolModule121(env, cfg);
                        }
                        if ((cfg.backtrackEnabled || g_backtrack.active()) &&
                            lc::IsTelemetryIntervalDue(pollNowMs, lastBacktrackMs, lc::kBacktrackIntervalMs)) {
                            lc::game::Mc121GameView view(env, g_mcInstance, g_gameClassLoader, ReadFastPollFlags121());
                            g_backtrack.tick(env, g_bridgeContext, view, cfg, g_gameClassLoader,
                                g_mcInstance, g_playerField_121, freecam_jvmti::BlocksInteraction());
                            lastBacktrackMs = pollNowMs;
                        }
                        UpdateReach(env, cfg);
                        // Before TickVelocityModule121: it clears hurtTime for No Hurt Cam.
                        if (cfg.jumpReset || g_jumpResetModule.busy()) {
                            lc::game::RuntimeFlags flags = ReadFastPollFlags121();
                            flags.mapped = true;
                            lc::game::Mc121GameView view(env, g_mcInstance, g_gameClassLoader, flags);
                            g_jumpResetModule.tick(g_bridgeContext, view, cfg);
                        }
                        TickVelocityModule121(env, cfg);
                    }
                    // Keep g_bgCamState synced from the lock-free render-frame
                    // snapshot when the hook is active (zero JNI cost), so chunk
                    // scans, distances, and teleport detection never freeze;
                    // fall back to ReadCameraState during transitions or when
                    // the hook is inactive/stale.
                    static DWORD s_lastCamFallbackMs = 0;
                    const DWORD camNowMs = GetTickCount();
                    const bool rfActive = lc::render_frame::IsHookActive();
                    const ULONGLONG rfLast = lc::render_frame::LastFrameMs();
                    const bool rfStale = !rfActive || rfLast == 0 || (GetTickCount64() - rfLast > 250);
                    lc::RenderFrameSnapshot rfSnap;
                    const uint64_t rfEpoch = g_renderWorldEpoch121.load(std::memory_order_acquire);
                    const bool haveFreshRf = !rfStale && lc::render_frame::ReadLatest(rfSnap) &&
                        (rfSnap.worldId == 0 || rfSnap.worldId == rfEpoch) &&
                        lc::FrameSource(rfSnap.flags) != lc::WorkerFallback;
                    if (IsWorldTransitionActive()) {
                        ReadCameraState(env);
                        s_lastCamFallbackMs = camNowMs;
                    } else if (haveFreshRf) {
                        BgCamState synced;
                        synced.camX = rfSnap.camX;
                        synced.camY = rfSnap.camY;
                        synced.camZ = rfSnap.camZ;
                        synced.yaw = rfSnap.yaw;
                        synced.pitch = rfSnap.pitch;
                        synced.fov = rfSnap.fov > 1.0f ? rfSnap.fov : 70.0f;
                        synced.camFound = std::isfinite(synced.camX) &&
                            std::isfinite(synced.camY) && std::isfinite(synced.camZ);
                        if (lc::FrameHasMatrix(rfSnap.flags)) {
                            std::memset(synced.view.m, 0, sizeof(synced.view.m));
                            synced.view.m[0] = synced.view.m[5] = synced.view.m[10] = synced.view.m[15] = 1.0f;
                            std::memcpy(synced.proj.m, rfSnap.viewProj, sizeof(synced.proj.m));
                            synced.matsOk = true;
                        }
                        if (synced.camFound) {
                            LockGuard lk(g_bgCamMutex);
                            g_bgCamState = synced;
                        }
                    } else if (lc::IsTelemetryIntervalDue(camNowMs, s_lastCamFallbackMs, lc::kCameraFallbackIntervalMs)) {
                        ReadCameraState(env);
                        s_lastCamFallbackMs = camNowMs;
                    }
                    } else if (g_clutchModule.active()) {
                        // This pass skips the worker that normally releases the controls.
                        lc::game::Mc121GameView view(env, g_mcInstance, g_gameClassLoader,
                                                     ReadFastPollFlags121());
                        g_clutchModule.reset(view);
                    }
                }
            }
            if (InterlockedExchange(&g_pendingLoadingTransition121, 0) != 0) {
                g_backtrack.reset(env, g_bridgeContext);
                ScheduleWorldTransition(env, "loading-screen");
            }
        } else if (g_backtrack.active()) {
            g_backtrack.reset(env, g_bridgeContext);
        }
        Sleep(lc::kFastPollIntervalMs);
    }
    g_backtrack.shutdown(env, g_bridgeContext);
    JniEnv::DetachThisThread(g_jvm);
    return 0;
}

static void BaseFinderEnsureChunkBEMap121(JNIEnv* env, jobject chunkObj) {
    EnsureChunkBEMap(env, chunkObj);
}

static void BaseFinderEnsureSection121(JNIEnv* env, jobject chunkObj, jobject worldObj) {
    EnsureBlockEspSectionMappings(env, chunkObj, worldObj);
}

static bool BaseFinderGetBlockDesc121(JNIEnv* env, int bx, int by, int bz, std::string* outDesc) {
    return GetBlockAt121IsNonAir(env, bx, by, bz, nullptr, outDesc);
}

static jclass BaseFinderLoadGameClass121(JNIEnv* env, const char* dottedName) {
    if (!env || !dottedName || !g_gameClassLoader) return nullptr;
    return LoadClassWithLoader(env, g_gameClassLoader, dottedName);
}

static void UpdateBaseFinder121Bridge(JNIEnv* env, const Config& cfg) {
    if (!env || !cfg.baseFinder || !g_mcInstance || !g_worldField_121 || IsWorldTransitionActive()) return;
    jobject worldObj = env->GetObjectField(g_mcInstance, g_worldField_121);
    if (env->ExceptionCheck()) { env->ExceptionClear(); worldObj = nullptr; }
    if (!worldObj) return;
    EnsureBlockEntityClass(env);
    const bool ok = EnsureChunkAccess(env, worldObj);
    env->DeleteLocalRef(worldObj);
    if (!ok) return;
    EnsureHashMapDirectFields(env);

    lc::BaseFinderModernHost host;
    host.runtime = &g_baseFinder121;
    host.ctx = &g_bridgeContext;
    host.logPath = &g_logPath;
    host.mcInstance = g_mcInstance;
    {
        LockGuard lk(g_bgCamMutex);
        if (!g_bgCamState.camFound) return;
        host.camX = g_bgCamState.camX;
        host.camY = g_bgCamState.camY;
        host.camZ = g_bgCamState.camZ;
    }
    {
        LockGuard lk(g_jniStateMtx);
        host.screenOpen = g_jniGuiOpen;
        host.health = g_jniHealth;
        host.healthValid = std::isfinite(g_jniHealth);
    }
    host.worldField = &g_worldField_121;
    host.playerField = &g_playerField_121;
    host.chunkBlockEntitiesMapField = &g_chunkBlockEntitiesMapField_121;
    host.beBlockPosField = &g_beBlockPosField_121;
    host.javaHashMapClass = &g_javaHashMapClass;
    host.javaHashMapTableField = &g_javaHashMapTableField;
    host.javaHMNodeValueField = &g_javaHMNodeValueField;
    host.javaHMNodeNextField = &g_javaHMNodeNextField;
    host.javaHMNodeKeyField = &g_javaHMNodeKeyField;
    host.blockPosClass = &g_blockPosClass_121;
    host.worldGetChunkMethod = &g_worldGetChunkMethod_121;
    host.beGetPos = &g_beGetPos_121;
    host.beGetCachedState = &g_beGetCachedState_121;
    host.stateGetBlock = &g_stateGetBlock_121;
    host.blockGetTranslationKey = &g_blockGetTranslationKey_121;
    host.clientWorldGetEntities = &g_clientWorldGetEntities_121;
    host.iterableIterator = &g_iterableIterator_121;
    host.iteratorHasNext = &g_iteratorHasNext_121;
    host.iteratorNext = &g_iteratorNext_121;
    host.getX = &g_getX_121;
    host.getY = &g_getY_121;
    host.getZ = &g_getZ_121;
    host.chunkGetSectionArray = &g_chunkGetSectionArray_121;
    host.sectionGetBlockState = &g_sectionGetBlockState_121;
    host.sectionIsEmpty = &g_sectionIsEmpty_121;
    host.worldGetBottomY = &g_worldGetBottomY_121;
    host.currentMappingGen = CurrentMappingGeneration121;
    host.isWorldTransitionActive = IsWorldTransitionActive;
    host.getClassName = GetClassNameFromClass;
    host.ensureChestStateCaches = EnsureChestStateDetectionCaches;
    host.ensureChunkBEMap = BaseFinderEnsureChunkBEMap121;
    host.ensureBlockPosCache = EnsureBlockPosCache;
    host.readBlockPosCoords = ReadBlockPosCoords;
    host.ensureSectionMappings = BaseFinderEnsureSection121;
    host.getBlockAtIsNonAir = BaseFinderGetBlockDesc121;
    host.setClientDrainHook = lc::game::SetClientDrainExtraHook121;
    host.scheduleClientDrain = SessionHelperBridge::ScheduleClientDrain;
    host.loadGameClass = BaseFinderLoadGameClass121;
    host.logFn = Log;
    lc::UpdateBaseFinder121(env, cfg, host);
}

static DWORD WINAPI ChestScanThreadProc(LPVOID) {
    JNIEnv* env = JniEnv::Get(g_jvm);
    if (!env) return 1;
    TRACE261_PATH("thread-start");
    DWORD lastAutoRemapRetryMs = 0;
    DWORD lastNickHiderRefreshMs = 0;
    DWORD lastChestEspScanMs = 0;
    DWORD lastBaseFinderScanMs = 0;
    DWORD lastPlayerScanMs = 0;
    DWORD lastSpeedBridgeMs = 0;
    DWORD lastKillAuraMs = 0;
    DWORD lastAutoMaceMs = 0;
    bool autoMaceWasEnabled = false;
    DWORD lastReachMs = 0;
    DWORD lastVelocityMs = 0;
    DWORD lastAutoTotemMs = 0;
    DWORD lastAutoCrystalMs = 0;
    DWORD lastAnchorAuraMs = 0;
    DWORD lastAntiDebuffMs = 0;
    DWORD lastFreecamMs = 0;
    DWORD lastPixelPartyMs = 0;
    DWORD lastAimSensitivityMs = 0;
    DWORD lastNickHiderFallbackMs = 0;
    DWORD lastFastPlaceMs = 0;
    DWORD lastSprintMs = 0;
    DWORD lastWTapMs = 0;
    DWORD lastTntScanMs = 0;
    DWORD lastVisualJumpMs = 0;
    DWORD lastTrajectoryMs = 0;
    DWORD lastMurderMysteryMs = 0;
    DWORD lastBreakProgressMs = 0;
    DWORD lastModuleStatusMs = 0;
    bool chestEspScanWasEnabled = false;
    bool entityProducerWasEnabled = false;
    // Teleport detection: track last scanned player position to catch same-world jumps
    // (arena teleports) that bypass the loading-screen / world-instance guards.
    double lastScanX = 0, lastScanY = 0, lastScanZ = 0;
    bool lastScanPosValid = false;
    bool freecamWasActive = false;
    bool freecamSuppressActive = false;
    DWORD freecamSuppressJumpUntilMs = 0;
    jobject lastObservedPlayer = nullptr;
    bool hadLivePlayer = false;
    while (IsBridgeRunning121()) {
        // Complete a previously deferred suspend cleanup once callbacks exit.
        if (ka_premotion::IsSuspendCleanupPending())
            ka_premotion::RetrySuspendCleanup(env);
        const unsigned long long scanLoopPerfStarted =
            lc::NativePerfDiagnosticsShared().Enabled() ? lc::NativePerfTimestamp() : 0;
        const DWORD nickHiderNow = GetTickCount();
        if (nickHiderNow - lastNickHiderRefreshMs >= 2000) {
            lastNickHiderRefreshMs = nickHiderNow;
            lc::RefreshNickHiderJvmtiTargets();
            lc::FlushNickHiderJvmtiDiagnostics();
        }
        Config cfg;
        { LockGuard lk(g_configMutex); cfg = g_config; }
        unsigned int sleepMs = lc::kWorkerIdleIntervalMs;
        bool inWorldForSleep = false;
        anti_debuff_jvmti::SetEnabled(cfg.antiDebuffEnabled);

        bool forcedRemap = (InterlockedExchange(&g_forceGlobalJniRemap_121, 0) != 0);
        TRACE261_BRANCH("forcedGlobalRemapPulse", forcedRemap);
        if (forcedRemap) {
            // Suspend/drain Premotion and arm the world-transition gate before
            // taking g_jniRemapMtx. On timeout, defer the whole remap and retry
            // after callbacks exit; no Premotion-owned globals are deleted yet.
            const bool premotionClean =
                ScheduleWorldTransition(env, "reload-mappings");
            if (!premotionClean) {
                InterlockedExchange(&g_forceGlobalJniRemap_121, 1);
                static DWORD s_lastDeferredReloadLogMs = 0;
                const DWORD logNowMs = GetTickCount();
                if (logNowMs - s_lastDeferredReloadLogMs >= 1000) {
                    s_lastDeferredReloadLogMs = logNowMs;
                    Log("ReloadMappings: deferred; waiting for Premotion callbacks to drain.");
                }
            } else {
                bool resetOk = false;
                {
                    LockGuard remapGuard(g_jniRemapMtx);
                    TRACE261_PATH("manual-remap-cycle");
                    {
                        lc::game::RuntimeFlags flags;
                        lc::game::Mc121GameView view(env, g_mcInstance, g_gameClassLoader, flags);
                        g_speedBridgeModule.shutdown(g_bridgeContext, view);
                    }
                    resetOk = ResetModernJniRuntimeCaches121(env, "manual-reload-request");
                }
                bool remapReady = false;
                if (resetOk) {
                    for (int attempt = 0; attempt < 8 && IsBridgeRunning121(); ++attempt) {
                        bool discovered = false;
                        {
                            // Keep the remap lock for the discovery pass itself;
                            // release it across the 500 ms retry sleep so fast-poll,
                            // scan and config paths are not starved.
                            LockGuard remapGuard(g_jniRemapMtx);
                            discovered = DiscoverJniMappings(env);
                        }
                        if (discovered) {
                            remapReady = true;
                            break;
                        }
                        Sleep(500);
                    }
                }
                if (resetOk) {
                    Log(std::string("ReloadMappings: full JNI remap ")
                        + (remapReady ? "completed." : "still unresolved; auto-retry will continue."));
                } else {
                    InterlockedExchange(&g_forceGlobalJniRemap_121, 1);
                }
            }
        }

        DWORD loopNow = GetTickCount();
        bool needAutoRetry = ((!g_stateJniReady || !g_mcInstance || !HasScreenAccess()) && (loopNow - lastAutoRemapRetryMs >= 5000));
        TRACE261_BRANCH("autoRemapRetryDue", needAutoRetry);
        if (needAutoRetry) {
            lastAutoRemapRetryMs = loopNow;
            LockGuard remapGuard(g_jniRemapMtx);
            // DiscoverJniMappings replaces g_mcInstance and mapping ids; gate it
            // on client actions being idle so an abandoned/committed handler cannot
            // resume against the remapped globals.
            if (lc::game::WaitForClientActionIdle121(kClientActionIdleWaitMs121)) {
                TRACE261_PATH("auto-remap-retry");
                DiscoverJniMappings(env);
            } else {
                static DWORD s_lastDeferredAutoRemapLogMs = 0;
                const DWORD logNowMs = GetTickCount();
                if (logNowMs - s_lastDeferredAutoRemapLogMs >= 1000) {
                    s_lastDeferredAutoRemapLogMs = logNowMs;
                    Log("Auto-remap retry deferred; client action still in flight.");
                }
            }
        }

        if (g_mcInstance) {
            bool inWorldNow = false;
            if (g_stateJniReady) {
                // World/chunk work remains on this scan thread. Camera state is
                // refreshed independently by the 200 Hz fast-poll thread.
                inWorldNow = IsInWorldNow(env);
            } else {
                inWorldNow = IsInWorldNow(env);
            }
            bool wasInWorldPublished = false;
            { LockGuard lk(g_jniStateMtx); wasInWorldPublished = g_jniInWorld; }
            // Leaving the world: arm the transition and run AutoTotem's cleanup
            // before publishing inWorld=false so its owned inventory can still
            // close through the client-action context check.
            if (!inWorldNow && wasInWorldPublished)
                ScheduleWorldTransition(env, "left-world");
            { LockGuard lk(g_jniStateMtx); g_jniInWorld = inWorldNow; }
            inWorldForSleep = inWorldNow;
            g_visuals.sync(inWorldNow && !IsWorldTransitionActive() ? g_renderWorldEpoch121.load() : 0,
                cfg.hitParticles || (cfg.closestPlayer && cfg.closestPlayerMode == 1),
                cfg.hitParticles, cfg.jumpCircles);
            if (!inWorldNow) {
                freecamWasActive = false;
                freecamSuppressActive = false;
            }
            if (g_stateJniReady && inWorldNow) {
                // A respawn/reconnect can replace the local player while retaining
                // the same ClientLevel. Treat that exactly like a world switch so
                // Premotion never keeps a stale player global reference.
                jobject playerObj = g_playerField_121
                    ? env->GetObjectField(g_mcInstance, g_playerField_121) : nullptr;
                if (env->ExceptionCheck()) { env->ExceptionClear(); playerObj = nullptr; }
                if (playerObj) {
                    bool playerChanged = false;
                    if (lastObservedPlayer) {
                        playerChanged = env->IsSameObject(playerObj, lastObservedPlayer) == JNI_FALSE;
                        if (env->ExceptionCheck()) { env->ExceptionClear(); playerChanged = false; }
                    }
                    if (!hadLivePlayer) {
                        ScheduleWorldTransition(env, "world-entered");
                    } else if (playerChanged) {
                        ScheduleWorldTransition(env, "player-instance-changed");
                    }
                    if (lastObservedPlayer) env->DeleteGlobalRef(lastObservedPlayer);
                    lastObservedPlayer = env->NewGlobalRef(playerObj);
                    env->DeleteLocalRef(playerObj);
                    hadLivePlayer = true;
                } else {
                    if (lastObservedPlayer) {
                        env->DeleteGlobalRef(lastObservedPlayer);
                        lastObservedPlayer = nullptr;
                    }
                    hadLivePlayer = false;
                }

                // Detect same-world teleports (e.g. Hypixel waiting room -> arena) that show
                // no loading screen and keep the same world instance, so no other guard fires.
                // A large position jump means the destination chunks are streaming in; pause
                // chunk/block-entity scans until the new camera/world state is stable.
                const bool freecamActiveNow = freecam_jvmti::IsActive();
                if (freecamActiveNow) {
                    freecamWasActive = true;
                    freecamSuppressActive = false;
                    lastScanPosValid = false;
                } else if (freecamWasActive) {
                    freecamWasActive = false;
                    freecamSuppressActive = true;
                    freecamSuppressJumpUntilMs = loopNow + 500u;
                    lastScanPosValid = false;
                } else if (freecamSuppressActive &&
                           static_cast<int>(loopNow - freecamSuppressJumpUntilMs) >= 0) {
                    freecamSuppressActive = false;
                }
                const bool freecamJumpSuppressed = freecamActiveNow || freecamSuppressActive;
                if (IsWorldTransitionActive() || freecamJumpSuppressed) {
                    lastScanPosValid = false;
                } else {
                    BgCamState camera;
                    { LockGuard lk(g_bgCamMutex); camera = g_bgCamState; }
                    const double cx = camera.camX;
                    const double cy = camera.camY;
                    const double cz = camera.camZ;
                    const bool camValid = camera.camFound && std::isfinite(cx) &&
                        std::isfinite(cy) && std::isfinite(cz);
                    if (camValid && lastScanPosValid) {
                        double jdx = cx - lastScanX, jdy = cy - lastScanY, jdz = cz - lastScanZ;
                        if (jdx*jdx + jdy*jdy + jdz*jdz > kTeleportJumpBlocks * kTeleportJumpBlocks) {
                            ScheduleWorldTransition(env, "teleport-jump");
                        }
                    }
                    if (camValid) {
                        lastScanX = cx; lastScanY = cy; lastScanZ = cz;
                        lastScanPosValid = true;
                    }
                }

                // Detect world changes to reset stale JNI caches (prevents crash on server switch)
                if (g_worldField_121) {
                    jobject worldObj = env->GetObjectField(g_mcInstance, g_worldField_121);
                    if (env->ExceptionCheck()) { env->ExceptionClear(); worldObj = nullptr; }
                    if (worldObj) {
                        if (!g_lastAutoTotemWorld_121 || env->IsSameObject(worldObj, g_lastAutoTotemWorld_121) == JNI_FALSE) {
                            if (env->ExceptionCheck()) env->ExceptionClear();
                            if (g_lastAutoTotemWorld_121) {
                                ScheduleWorldTransition(env, "world-instance-changed");
                            }
                            // These lookups are also read by the fast-poll thread
                            // (AutoTool, AutoTotem, Jump Reset/Hit Select hurt time).
                            // Reset them under g_jniRemapMtx so a reset cannot land
                            // between that thread's null check and its JNI call.
                            {
                                LockGuard remapGuard(g_jniRemapMtx);
                                {
                                    lc::game::RuntimeFlags flags;
                                    flags.mapped = true;
                                    flags.inWorld = inWorldNow;
                                    flags.screenOpen = g_realGuiOpen;
                                    lc::game::Mc121GameView view(env, g_mcInstance, g_gameClassLoader, flags);
                                    g_sprintWTapModule.reset(g_bridgeContext, view);
                                    g_velocityModule.clearState(g_bridgeContext);
                                    g_sharedModules.resetAll(g_bridgeContext, view);
                                    freecam_jvmti::Reset(env, g_bridgeContext, true, false);
                                    g_antiDebuffModule.clearState(g_bridgeContext);
                                    g_reachModule.clearState(g_bridgeContext);
                                    g_autoToolModule.clearState(g_bridgeContext);
                                    g_autoRodModule.clearState(g_bridgeContext);
                                    g_throwPotModule.clearState(g_bridgeContext);
                                    g_autoHealModule.clearState(g_bridgeContext);
                                    g_blockInModule.reset(g_bridgeContext, view);
                                    g_clutchModule.reset(view);
                                }
                                ResetAutoRodSharedMappings121(env);
                                lc::game::ResetAutoMaceModernCaches(env);
                                // Preserves an owned AutoTotem screen whose close
                                // is still retrying during the active transition.
                                lc::game::ResetAutoTotemWorldState(env);
                                lc::game::ResetAutoCrystalCaches(env);
                                lc::game::ResetAnchorAuraCaches(env);
                                if (g_lastAutoTotemWorld_121) env->DeleteGlobalRef(g_lastAutoTotemWorld_121);
                                g_lastAutoTotemWorld_121 = env->NewGlobalRef(worldObj);
                            }
                        }
                        env->DeleteLocalRef(worldObj);
                    }
                }

                    TryCompleteWorldTransition(env, inWorldNow);
                    if (IsWorldTransitionActive() && env &&
                        lc::game::AutoTotemNeedsTick121()) {
                        // Retry a deferred AutoTotem screen close while the
                        // transition gate remains active and the player is live.
                        LockGuard remapGuard(g_jniRemapMtx);
                        lc::game::UpdateAutoTotem(env, cfg);
                    }
                    if (!IsWorldTransitionActive()) {
                        // Periodic diagnostic for chest esp config state
                        static DWORD s_cfgLogMs = 0;
                        DWORD nowMs = GetTickCount();
                        if (nowMs - s_cfgLogMs > 10000) {
                            s_cfgLogMs = nowMs;
                            Log("ScanThread cfg: chestEsp=" + std::to_string(cfg.chestEsp) + " nametags=" + std::to_string(cfg.nametags) + " closestPlayer=" + std::to_string(cfg.closestPlayer) + " fightStatus=" + std::to_string(cfg.fightStatus) + " hideVanilla=" + std::to_string(cfg.nametagHideVanilla) +
                                " AutoCrystal=" + std::to_string(cfg.autoCrystalEnabled) + " AnchorAura=" +
                                std::to_string(cfg.anchorAuraEnabled) + " KillAura=" + std::to_string(cfg.killAura) +
                                " Backtrack=" + std::to_string(cfg.backtrackEnabled) +
                                " Triggerbot=" + std::to_string(cfg.triggerbot));
                        }

                        if (cfg.nickHiderEnabled || g_nickHiderProfileAliasApplied_121) {
                            if (lc::IsTelemetryIntervalDue(
                                    nowMs, lastNickHiderFallbackMs, lc::kStateReadIntervalMs)) {
                                ApplyModernNickHiderFallback(env, cfg);
                                lastNickHiderFallbackMs = nowMs;
                            }
                        }

                        static bool s_autoTotemWasEnabled = false;
                        {
                            LockGuard remapGuard(g_jniRemapMtx);
                            DrainPendingSlotClick121(env);
                        }
                    if (cfg.autoTotemEnabled || s_autoTotemWasEnabled) {
                        if (!cfg.autoTotemEnabled ||
                            lc::IsTelemetryIntervalDue(nowMs, lastAutoTotemMs, lc::kAutoTotemIntervalMs)) {
                            LockGuard remapGuard(g_jniRemapMtx);
                            lc::game::UpdateAutoTotem(env, cfg);
                            lastAutoTotemMs = nowMs;
                            s_autoTotemWasEnabled = cfg.autoTotemEnabled || lc::game::AutoTotemNeedsTick121();
                        }
                    }

                    const bool freecamBlocks = freecam_jvmti::BlocksInteraction();
                    static bool s_autoCrystalFreecamCleared = false;
                    static bool s_anchorAuraFreecamCleared = false;
                    static bool s_killAuraFreecamCleared = false;
                    static bool s_autoMaceFreecamCleared = false;
                    if (!freecamBlocks) {
                        s_autoCrystalFreecamCleared = false;
                        s_anchorAuraFreecamCleared = false;
                        s_killAuraFreecamCleared = false;
                        s_autoMaceFreecamCleared = false;
                    }
                    static bool s_autoCrystalWasEnabled = false;
                    if (cfg.autoCrystalEnabled || s_autoCrystalWasEnabled) {
                        const bool crystalNeedsFreecamTick = freecamBlocks &&
                            (!s_autoCrystalFreecamCleared || lc::game::AutoCrystalNeedsTick121());
                        if (!cfg.autoCrystalEnabled || crystalNeedsFreecamTick ||
                            lc::IsTelemetryIntervalDue(nowMs, lastAutoCrystalMs, lc::kAutoCrystalIntervalMs)) {
                            Config crystalCfg = cfg;
                            if (freecamBlocks) {
                                crystalCfg.autoCrystalEnabled = false;
                                s_autoCrystalFreecamCleared = true;
                            }
                            LockGuard remapGuard(g_jniRemapMtx);
                            lc::game::UpdateAutoCrystal121(env, crystalCfg);
                            lastAutoCrystalMs = nowMs;
                            // Keep ticking after disable while a pending select or
                            // slot-restore cleanup still owns the hotbar.
                            s_autoCrystalWasEnabled =
                                cfg.autoCrystalEnabled || lc::game::AutoCrystalNeedsTick121();
                        }
                    }

                    static bool s_anchorAuraWasEnabled = false;
                    if (cfg.anchorAuraEnabled || s_anchorAuraWasEnabled) {
                        const bool anchorNeedsFreecamTick = freecamBlocks &&
                            (!s_anchorAuraFreecamCleared || lc::game::AnchorAuraBusy121());
                        if (!cfg.anchorAuraEnabled || anchorNeedsFreecamTick ||
                            lc::IsTelemetryIntervalDue(nowMs, lastAnchorAuraMs, lc::kAnchorAuraIntervalMs)) {
                            Config anchorCfg = cfg;
                            if (freecamBlocks) {
                                anchorCfg.anchorAuraEnabled = false;
                                s_anchorAuraFreecamCleared = true;
                            }
                            LockGuard remapGuard(g_jniRemapMtx);
                            lc::game::UpdateAnchorAura121(env, anchorCfg);
                            lastAnchorAuraMs = nowMs;
                            // Keep ticking while a slot restore is still pending
                            // after the module was switched off.
                            s_anchorAuraWasEnabled = cfg.anchorAuraEnabled || lc::game::AnchorAuraBusy121();
                        }
                    }

                    static bool s_killAuraWasEnabled = false;
                    if (cfg.killAura || s_killAuraWasEnabled) {
                        bool kaBlockingOrTarget = false;
                        {
                            LockGuard lk(g_killAuraRenderMutex_121);
                            kaBlockingOrTarget = g_killAuraRenderSnapshot_121.blocking ||
                                                 g_killAuraRenderSnapshot_121.hasTarget;
                        }
                        const bool kaNeedsFreecamTick = freecamBlocks &&
                            (!s_killAuraFreecamCleared || kaBlockingOrTarget);
                        if (!cfg.killAura || kaNeedsFreecamTick ||
                            lc::IsTelemetryIntervalDue(
                                nowMs, lastKillAuraMs, lc::kKillAuraWorkerIntervalMs)) {
                            Config kaCfg = cfg;
                            if (freecamBlocks) {
                                kaCfg.killAura = false;
                                s_killAuraFreecamCleared = true;
                            }
                            UpdateKillAura(env, kaCfg);
                            if (cfg.killAura && !freecamBlocks) lastKillAuraMs = nowMs;
                            s_killAuraWasEnabled = cfg.killAura;
                        }
                    }

                    if (cfg.autoMaceEnabled || autoMaceWasEnabled) {
                        const bool maceNeedsFreecamTick = freecamBlocks &&
                            (!s_autoMaceFreecamCleared || lc::game::AutoMaceSmashActive121());
                        if (!cfg.autoMaceEnabled || maceNeedsFreecamTick ||
                            lc::IsTelemetryIntervalDue(nowMs, lastAutoMaceMs, lc::kAutoMaceIntervalMs)) {
                            Config maceCfg = cfg;
                            if (freecamBlocks) {
                                maceCfg.autoMaceEnabled = false;
                                s_autoMaceFreecamCleared = true;
                            }
                            lc::game::UpdateAutoMace121(env, maceCfg);
                            lastAutoMaceMs = nowMs;
                            autoMaceWasEnabled = cfg.autoMaceEnabled;
                        }
                    }

                    static bool s_antiDebuffWasEnabled = false;
                    if (cfg.antiDebuffEnabled || s_antiDebuffWasEnabled) {
                        if (lc::IsTelemetryIntervalDue(
                                nowMs, lastAntiDebuffMs, lc::kAntiDebuffIntervalMs) ||
                            (!cfg.antiDebuffEnabled && s_antiDebuffWasEnabled)) {
                            lc::game::RuntimeFlags flags;
                            flags.mapped = true;
                            flags.inWorld = inWorldNow;
                            flags.screenOpen = g_realGuiOpen;
                            {
                                LockGuard lk(g_jniStateMtx);
                                flags.holdingBlock = g_jniHoldingBlock;
                                flags.breakingBlock = g_jniBreakingBlock;
                                flags.lookingAtEntity = g_jniLookingAtEntity;
                                flags.lookingAtEntityLatched = g_jniLookingAtEntityLatched;
                            }
                            flags.worldTransitionActive = IsWorldTransitionActive();
                            lc::game::Mc121GameView view(env, g_mcInstance, g_gameClassLoader, flags);
                            g_antiDebuffModule.tick(g_bridgeContext, view, cfg);
                            lastAntiDebuffMs = nowMs;
                            s_antiDebuffWasEnabled = cfg.antiDebuffEnabled;
                        }
                    }

                    static bool s_speedBridgeWasEnabled = false;
                    if (cfg.speedBridge || s_speedBridgeWasEnabled || g_speedBridgeModule.busy()) {
                        if (lc::IsTelemetryIntervalDue(
                                nowMs, lastSpeedBridgeMs, lc::kSpeedBridgeIntervalMs) ||
                            (!cfg.speedBridge && s_speedBridgeWasEnabled)) {
                            lc::game::RuntimeFlags flags;
                            flags.mapped = true;
                            flags.inWorld = inWorldNow;
                            {
                                LockGuard lk(g_jniStateMtx);
                                flags.screenOpen = g_jniGuiOpen;
                                flags.holdingBlock = g_jniHoldingBlock;
                                flags.breakingBlock = g_jniBreakingBlock;
                                flags.lookingAtEntity = g_jniLookingAtEntity;
                                flags.lookingAtEntityLatched = g_jniLookingAtEntityLatched;
                            }
                            lc::game::Mc121GameView view(env, g_mcInstance, g_gameClassLoader, flags);
                            g_speedBridgeModule.tick(g_bridgeContext, view, cfg);
                            lastSpeedBridgeMs = nowMs;
                            s_speedBridgeWasEnabled = cfg.speedBridge;
                        }
                    }

                    if (cfg.aimAssist &&
                        lc::IsTelemetryIntervalDue(nowMs, lastAimSensitivityMs, 250)) {
                        RefreshSilentAuraMouseSensitivity(env);
                        lastAimSensitivityMs = nowMs;
                    }
                    if (cfg.pixelPartyAssist) {
                        if (lc::IsTelemetryIntervalDue(
                                nowMs, lastPixelPartyMs, lc::kPixelPartyIntervalMs)) {
                            UpdatePixelPartyAssist(env, cfg);
                            lastPixelPartyMs = nowMs;
                        }
                    }

                    static bool s_fastPlaceWasEnabled = false;
                    if (cfg.fastPlace || s_fastPlaceWasEnabled) {
                        if (!cfg.fastPlace || lc::IsTelemetryIntervalDue(nowMs, lastFastPlaceMs, lc::kFastPlaceIntervalMs)) {
                            lc::game::RuntimeFlags flags;
                            flags.mapped = true;
                            flags.inWorld = inWorldNow;
                            flags.screenOpen = g_realGuiOpen;
                            lc::game::FastPlaceBusy busy;
                            busy.autoRod = IsAutoRodTransactionActive121();
                            busy.throwPot = IsThrowPotTransactionActive121();
                            busy.autoHeal = IsAutoHealTransactionActive121();
                            busy.blockIn = g_blockInModule.active() || g_clutchModule.active() || freecamBlocks;
                            busy.autoCrystal = lc::game::AutoCrystalPlacePending121() ||
                                lc::game::AutoCrystalTransactionPending121();
                            busy.autoTotem = lc::game::IsAutoTotemTransactionActive121();
                            {
                                LockGuard lk(g_killAuraRenderMutex_121);
                                busy.killAura = g_killAuraRenderSnapshot_121.blocking;
                            }
                            busy.anchorAura = lc::game::AnchorAuraBusy121();
                            lc::game::Mc121GameView view(env, g_mcInstance, g_gameClassLoader, flags);
                            g_fastPlaceModule.tick(g_bridgeContext, view, cfg, busy);
                            lastFastPlaceMs = nowMs;
                            s_fastPlaceWasEnabled = cfg.fastPlace;
                        }
                    }

                    if (g_sharedModules.needsTick(cfg, nowMs)) {
                        lc::game::RuntimeFlags flags;
                        flags.mapped = true;
                        flags.inWorld = inWorldNow;
                        flags.screenOpen = g_realGuiOpen;
                        lc::game::Mc121GameView view(env, g_mcInstance, g_gameClassLoader, flags);
                        g_sharedModules.tick(g_bridgeContext, view, cfg, nowMs);
                    }
                    if ((cfg.freecam || freecam_jvmti::IsActive() || freecam_jvmti::IsDisarmed()) &&
                        lc::IsTelemetryIntervalDue(nowMs, lastFreecamMs, lc::kFreecamIntervalMs)) {
                        lc::game::RuntimeFlags flags;
                        flags.mapped = true;
                        flags.inWorld = inWorldNow;
                        {
                            LockGuard lk(g_jniStateMtx);
                            flags.screenOpen = g_jniGuiOpen;
                        }
                        lc::game::Mc121GameView view(env, g_mcInstance, g_gameClassLoader, flags);
                        freecam_jvmti::Tick(env, g_mcInstance, g_gameClassLoader,
                                            g_bridgeContext, view, cfg);
                        lastFreecamMs = nowMs;
                    }
                    if (inWorldNow && !IsWorldTransitionActive()) {
                        lc::render_frame::ArmModern(env, g_jvm, g_gameClassLoader, g_mcInstance,
                            lc::render_frame::Config{lc::render_frame::Generation::Auto, Log});
                        lc::render_frame::SetCaptureContext(
                            g_renderWorldEpoch121.load(std::memory_order_acquire), true);
                    } else {
                        lc::render_frame::SetCaptureContext(0, false);
                    }

                    // WTap runs before Sprint so Sprint sees a reset that starts
                    // or ends in this pass when both are due, instead of one pass later.
                    static bool s_wTapWasEnabled = false;
                    int movementTick = -1;
                    const int totemActionTick = lc::game::AutoTotemActionTick121();
                    const bool windowAction = totemActionTick >= 0 && lastObservedPlayer &&
                        ReadAutoRodPlayerTick121(env, lastObservedPlayer, &movementTick) &&
                        movementTick == totemActionTick;
                    if (!windowAction && (cfg.wTap || s_wTapWasEnabled || g_sprintWTapModule.wtapBusy())) {
                        if (!cfg.wTap || lc::IsTelemetryIntervalDue(nowMs, lastWTapMs, lc::kWTapIntervalMs)) {
                            lc::game::RuntimeFlags flags = ReadFastPollFlags121();
                            flags.mapped = true;
                            flags.inWorld = inWorldNow;
                            flags.screenOpen = g_realGuiOpen;
                            {
                                LockGuard lk(g_jniStateMtx);
                                flags.lookingAtEntity = g_jniLookingAtEntity;
                                flags.lookingAtEntityLatched = g_jniLookingAtEntityLatched;
                            }
                            lc::game::Mc121GameView view(env, g_mcInstance, g_gameClassLoader, flags);
                            g_sprintWTapModule.tickWTap(g_bridgeContext, view, cfg);
                            lastWTapMs = nowMs;
                            s_wTapWasEnabled = cfg.wTap;
                        }
                    }

                    static bool s_sprintWasEnabled = false;
                    if (!windowAction && (cfg.sprint || s_sprintWasEnabled || g_sprintWTapModule.sprintManaging())) {
                        if (lc::IsTelemetryIntervalDue(nowMs, lastSprintMs, lc::kSprintIntervalMs) ||
                            (!cfg.sprint && s_sprintWasEnabled)) {
                            lc::game::RuntimeFlags flags = ReadFastPollFlags121();
                            flags.mapped = true;
                            flags.inWorld = inWorldNow;
                            flags.screenOpen = g_realGuiOpen;
                            lc::game::Mc121GameView view(env, g_mcInstance, g_gameClassLoader, flags);
                            g_sprintWTapModule.tickSprint(g_bridgeContext, view, cfg);
                            lastSprintMs = nowMs;
                            s_sprintWasEnabled = cfg.sprint;
                        }
                    }

                    if (cfg.jumpCircles && lc::IsTelemetryIntervalDue(nowMs, lastVisualJumpMs, 25)) {
                        g_visuals.jump(env, g_mcInstance, g_playerField_121, true);
                        lastVisualJumpMs = nowMs;
                    }
                    static bool s_tntTimerWasEnabled = false;
                    if (cfg.tntTimer || s_tntTimerWasEnabled) {
                        if (!cfg.tntTimer) {
                            LockGuard lk(g_modernTntMutex);
                            g_modernTntRecords.clear();
                            s_tntTimerWasEnabled = false;
                        } else if (lc::IsTelemetryIntervalDue(nowMs, lastTntScanMs, 50)) {
                            UpdateTntScan121(env, cfg);
                            lastTntScanMs = nowMs;
                            s_tntTimerWasEnabled = true;
                        }
                    }

                    if (lc::IsTelemetryIntervalDue(nowMs, lastModuleStatusMs, 500)) {
                        UpdateSimpleModuleStatus121(cfg);
                        lastModuleStatusMs = nowMs;
                    }
                    if (cfg.trajectories) {
                        if (lc::IsTelemetryIntervalDue(nowMs, lastTrajectoryMs, lc::kTrajectoryIntervalMs)) {
                            UpdateTrajectories121(env, cfg);
                            lastTrajectoryMs = nowMs;
                        }
                    } else {
                        ClearModernTrajectory();
                    }
                    if (cfg.murderMystery) {
                        if (lc::IsTelemetryIntervalDue(nowMs, lastMurderMysteryMs, lc::kMurderMysteryIntervalMs)) {
                            UpdateMurderMystery121(env, cfg);
                            lastMurderMysteryMs = nowMs;
                        }
                    } else {
                        ClearModernMurderMystery(env);
                    }
                    if (cfg.breakProgress) {
                        if (lc::IsTelemetryIntervalDue(nowMs, lastBreakProgressMs, lc::kBreakProgressIntervalMs)) {
                            UpdateBreakProgress121(env, cfg);
                            lastBreakProgressMs = nowMs;
                        }
                    } else {
                        LockGuard lkBp(g_modernBreaksMutex);
                        g_modernBreaks.clear();
                    }

                    const bool chunkScansEnabled = cfg.chestEsp || cfg.chestStealer || cfg.clickInChests || cfg.blockEsp || cfg.bedPlates || cfg.baseFinder;
                    const bool chunkScanReady = !chunkScansEnabled ||
                        (!IsWorldTransitionActive() && ProbeModernChunkObject(env));
                    static bool s_fightStatusWasEnabled = false;
                    if (!cfg.fightStatus && s_fightStatusWasEnabled) ResetFightStatusState121();
                    s_fightStatusWasEnabled = cfg.fightStatus;
                    const bool entityProducerEnabled =
                        cfg.nametags || cfg.nickHiderEnabled || cfg.hitParticles || cfg.closestPlayer ||
                        cfg.fightStatus || cfg.aimAssist || cfg.triggerbot ||
                        cfg.fireballWarning || cfg.tntTimer ||
                        lc::NeedsPlayerOverlays(cfg) ||
                        (cfg.nametags && cfg.nametagHideVanilla) ||
                        g_nametagSuppressionActive_121 || g_nametagSuppressionScoreboard_121;
                    // Wake on the 15 ms tick-poll beat; UpdatePlayerListOverlay itself
                    // enforces tick-edge gating with a 50 ms fallback, decoupled from AimAssist.
                    const unsigned int playerInterval = lc::kVisualTickPollIntervalMs;
                    if (entityProducerEnabled) {
                        if (lc::IsTelemetryIntervalDue(nowMs, lastPlayerScanMs, playerInterval)) {
                            lc::NativePerfScope playerScanPerf(lc::PERF_PLAYER_SCAN);
                            UpdatePlayerListOverlay(env);
                            lastPlayerScanMs = nowMs;
                        }
                    } else if (entityProducerWasEnabled) {
                        // Do not let full or newly-enabled fast state packets
                        // publish targets from the last enabled producer run.
                        g_playerSnapSlot121.reset();
                        LockGuard playerListLock(g_playerListMutex);
                        g_playerList.clear();
                    }
                    entityProducerWasEnabled = entityProducerEnabled;
                    const DWORD producerNowMs = GetTickCount();
                    // Click in Chests reuses the physical-chest check, which reads the scanned chest list.
                    const bool chestEspScanEnabled = cfg.chestEsp || cfg.chestStealer || cfg.clickInChests;
                    const bool chestEspScanDue =
                        !chestEspScanWasEnabled ||
                        lc::IsTelemetryIntervalDue(
                            producerNowMs,
                            lastChestEspScanMs,
                            lc::kChestEspScanIntervalMs);
                    if (chestEspScanEnabled && chestEspScanDue) {
                        lc::NativePerfScope chestScanPerf(lc::PERF_CHEST_SCAN);
                        bool containerOpen = false;
                        if (!chunkScanReady) {
                            std::string sn;
                            { LockGuard lk(g_jniStateMtx); sn = g_jniScreenName; }
                            containerOpen = sn.find("ContainerScreen") != std::string::npos ||
                                sn.find("AbstractContainerScreen") != std::string::npos;
                        }
                        if (chunkScanReady) {
                            UpdateChestList(env);
                        } else if (containerOpen &&
                                   producerNowMs - g_chestStealerBlockProbeAtMs.load(std::memory_order_acquire) >= kChestStealerBlockProbeIntervalMs) {
                            g_chestStealerBlockProbeAtMs.store(producerNowMs, std::memory_order_release);
                            UpdateChestStealerPhysicalProbe(env);
                        }
                        lastChestEspScanMs = producerNowMs;
                    }
                    chestEspScanWasEnabled = chestEspScanEnabled;

                    if (cfg.blockEsp || cfg.bedPlates) {
                        lc::NativePerfScope sectionScanPerf(lc::PERF_BLOCK_SCAN);
                        UpdateSectionChunkScans(env);
                    }
                    if (cfg.baseFinder &&
                        lc::IsTelemetryIntervalDue(producerNowMs, lastBaseFinderScanMs, lc::kBaseFinderScanIntervalMs)) {
                        if (chunkScanReady) {
                            UpdateBaseFinder121Bridge(env, cfg);
                        }
                        lastBaseFinderScanMs = producerNowMs;
                    }
                }
            } else if (g_stateJniReady && !inWorldNow) {
                if (hadLivePlayer)
                    ScheduleWorldTransition(env, "left-world");
                {
                    LockGuard remapGuard(g_jniRemapMtx);
                    {
                        lc::game::RuntimeFlags flags;
                        flags.mapped = true;
                        lc::game::Mc121GameView view(env, g_mcInstance, g_gameClassLoader, flags);
                        g_sprintWTapModule.reset(g_bridgeContext, view);
                        g_velocityModule.reset(g_bridgeContext, view);
                        g_sharedModules.resetAll(g_bridgeContext, view);
                        freecam_jvmti::Reset(env, g_bridgeContext, true, false);
                        g_antiDebuffModule.reset();
                        g_reachModule.reset();
                        g_autoToolModule.reset(g_bridgeContext, view);
                        g_autoRodModule.reset(g_bridgeContext, view);
                        g_throwPotModule.reset(g_bridgeContext, view);
                        g_autoHealModule.reset(g_bridgeContext, view);
                        g_blockInModule.reset(g_bridgeContext, view);
                        g_clutchModule.reset(view);
                    }
                    ResetAutoRodSharedMappings121(env);
                    lc::game::ResetAutoMaceModernCaches(env);
                    lc::game::ResetAutoCrystalCaches(env);
                    lc::game::ResetAnchorAuraCaches(env);
                }
                // Left world - reset caches so next world gets fresh JNI lookups
                lastScanPosValid = false;
                hadLivePlayer = false;
                if (lastObservedPlayer) {
                    env->DeleteGlobalRef(lastObservedPlayer);
                    lastObservedPlayer = nullptr;
                }
                {
                    LockGuard remapGuard(g_jniRemapMtx);
                    lc::game::ResetAutoTotemWorldState(env);
                }
                DeleteGlobalRefSafe(env, g_lastAutoTotemWorld_121);
                lc::ResetBaseFinder121(env, g_baseFinder121, true, g_logPath,
                          lc::game::SetClientDrainExtraHook121);
                if (g_nametagSuppressionActive_121 || g_nametagSuppressionScoreboard_121 ||
                    !g_modifiedTeamVisibility_121.empty() || !g_lcHideTagsMembers_121.empty()) {
                    ResetNametagSuppressionCaches121(env, "left-world");
                }
                {
                    lc::game::RuntimeFlags flags;
                    flags.mapped = true;
                    lc::game::Mc121GameView view(env, g_mcInstance, g_gameClassLoader, flags);
                    g_speedBridgeModule.shutdown(g_bridgeContext, view);
                    g_jumpResetModule.reset(g_bridgeContext, view);
                }
                { g_playerSnapSlot121.reset(); LockGuard lk(g_playerListMutex); g_playerList.clear(); }
                ResetFightStatusState121();
                { LockGuard lk2(g_chestListMutex); g_chestList.clear(); }
                ClearChestChunkCache121();
                { LockGuard lkb(g_blockEspListMutex); g_blockEspList.clear(); }
                { LockGuard lkCache(g_blockEspCacheMutex); g_blockEspChunkCache.clear(); }
                { LockGuard lk3(g_bgCamMutex); g_bgCamState = BgCamState(); }
                { LockGuard lk4(g_pixelPartyMutex); g_pixelPartySnap = PixelPartySnap121(); }
                { LockGuard lkTnt(g_modernTntMutex); g_modernTntRecords.clear(); }
                ClearModernBetaOverlays(env);
                // Mapping-only reloads are allowed to complete in menus; genuine
                // world transitions remain active until a world is present again.
                TryCompleteWorldTransition(env, false);
            }
        } else {
            if (hadLivePlayer)
                ScheduleWorldTransition(env, "jni-not-ready");
            {
                LockGuard remapGuard(g_jniRemapMtx);
                {
                    lc::game::RuntimeFlags flags;
                    flags.mapped = true;
                    lc::game::Mc121GameView view(env, g_mcInstance, g_gameClassLoader, flags);
                    g_sprintWTapModule.reset(g_bridgeContext, view);
                    g_velocityModule.clearState(g_bridgeContext);
                    g_antiDebuffModule.clearState(g_bridgeContext);
                    g_reachModule.clearState(g_bridgeContext);
                    g_autoToolModule.clearState(g_bridgeContext);
                    g_autoRodModule.clearState(g_bridgeContext);
                    g_throwPotModule.clearState(g_bridgeContext);
                    g_autoHealModule.clearState(g_bridgeContext);
                    // This branch runs only when g_mcInstance is null, so a
                    // GameView restore cannot reach a player. Drop ownership and
                    // cached mappings without pretending a slot/look restore exists.
                    g_blockInModule.clearState(g_bridgeContext);
                    g_clutchModule.clearState();
                    g_blockInModule.resetMappings(view);
                }
                ResetAutoRodSharedMappings121(env);
                lc::game::ResetAutoMaceModernCaches(env);
                lc::game::ResetAutoCrystalCaches(env);
                lc::game::ResetAnchorAuraCaches(env);
            }
            freecam_jvmti::Reset(env, g_bridgeContext, true, false);
            lastScanPosValid = false;
            hadLivePlayer = false;
            if (lastObservedPlayer) {
                env->DeleteGlobalRef(lastObservedPlayer);
                lastObservedPlayer = nullptr;
            }
            if (g_nametagSuppressionActive_121 || g_nametagSuppressionScoreboard_121 ||
                !g_modifiedTeamVisibility_121.empty() || !g_lcHideTagsMembers_121.empty()) {
                ResetNametagSuppressionCaches121(env, "jni-not-ready");
            }
            {
                lc::game::RuntimeFlags flags;
                flags.mapped = true;
                lc::game::Mc121GameView view(env, g_mcInstance, g_gameClassLoader, flags);
                g_speedBridgeModule.shutdown(g_bridgeContext, view);
                g_jumpResetModule.reset(g_bridgeContext, view);
            }
            { g_playerSnapSlot121.reset(); LockGuard lk(g_playerListMutex); g_playerList.clear(); }
            ResetFightStatusState121();
            { LockGuard lk2(g_chestListMutex); g_chestList.clear(); }
            ClearChestChunkCache121();
            { LockGuard lkb(g_blockEspListMutex); g_blockEspList.clear(); }
            { LockGuard lkCache(g_blockEspCacheMutex); g_blockEspChunkCache.clear(); }
            { LockGuard lk3(g_bgCamMutex); g_bgCamState = BgCamState(); }
            { LockGuard lkTnt(g_modernTntMutex); g_modernTntRecords.clear(); }
            ClearModernBetaOverlays(env);
        }
        lc::RecordNativePerfSince(lc::PERF_SCAN_LOOP, scanLoopPerfStarted);
        MaybeLogNativePerfDiagnostics();
        if (inWorldForSleep && !IsWorldTransitionActive()) {
            const DWORD sleepNow = GetTickCount();
            lc::ConsiderJobSleep(
                &sleepMs, sleepNow, lastSpeedBridgeMs, lc::kSpeedBridgeIntervalMs,
                cfg.speedBridge || g_speedBridgeModule.busy());
            lc::ConsiderJobSleep(
                &sleepMs, sleepNow, lastKillAuraMs, lc::kKillAuraWorkerIntervalMs, cfg.killAura);
            lc::ConsiderJobSleep(
                &sleepMs, sleepNow, lastAutoMaceMs, lc::kAutoMaceIntervalMs, cfg.autoMaceEnabled);
            lc::ConsiderJobSleep(
                &sleepMs, sleepNow, lastReachMs, lc::kReachIntervalMs, cfg.reachEnabled);
            lc::ConsiderJobSleep(
                &sleepMs, sleepNow, lastVelocityMs, lc::kVelocityIntervalMs, cfg.velocityEnabled);
            lc::ConsiderJobSleep(
                &sleepMs, sleepNow, lastAutoTotemMs, lc::kAutoTotemIntervalMs, cfg.autoTotemEnabled);
            lc::ConsiderJobSleep(
                &sleepMs, sleepNow, lastAutoCrystalMs, lc::kAutoCrystalIntervalMs, cfg.autoCrystalEnabled);
            lc::ConsiderJobSleep(
                &sleepMs, sleepNow, lastAnchorAuraMs, lc::kAnchorAuraIntervalMs, cfg.anchorAuraEnabled);
            lc::ConsiderJobSleep(
                &sleepMs, sleepNow, lastAntiDebuffMs, lc::kAntiDebuffIntervalMs, cfg.antiDebuffEnabled);
            lc::ConsiderJobSleep(
                &sleepMs, sleepNow, lastPixelPartyMs, lc::kPixelPartyIntervalMs, cfg.pixelPartyAssist);
            lc::ConsiderJobSleep(
                &sleepMs, sleepNow, lastTrajectoryMs, lc::kTrajectoryIntervalMs, cfg.trajectories);
            lc::ConsiderJobSleep(
                &sleepMs, sleepNow, lastMurderMysteryMs, lc::kMurderMysteryIntervalMs, cfg.murderMystery);
            lc::ConsiderJobSleep(
                &sleepMs, sleepNow, lastBreakProgressMs, lc::kBreakProgressIntervalMs, cfg.breakProgress);
            lc::ConsiderJobSleep(
                &sleepMs, sleepNow, lastPlayerScanMs,
                lc::kVisualTickPollIntervalMs,
                cfg.nametags || cfg.nickHiderEnabled || cfg.hitParticles || cfg.closestPlayer ||
                cfg.fireballWarning || cfg.tntTimer ||
                lc::NeedsPlayerOverlays(cfg) ||
                cfg.fightStatus || cfg.aimAssist || cfg.triggerbot ||
                (cfg.nametags && cfg.nametagHideVanilla) ||
                g_nametagSuppressionActive_121 || g_nametagSuppressionScoreboard_121);
            lc::ConsiderJobSleep(
                &sleepMs, sleepNow, lastChestEspScanMs, lc::kChestEspScanIntervalMs,
                cfg.chestEsp || cfg.chestStealer || cfg.clickInChests);
            lc::ConsiderJobSleep(
                &sleepMs, sleepNow, lastBaseFinderScanMs, lc::kBaseFinderScanIntervalMs,
                cfg.baseFinder);
            lc::ConsiderJobSleep(
                &sleepMs, sleepNow, lastNickHiderFallbackMs, lc::kStateReadIntervalMs,
                cfg.nickHiderEnabled);
            lc::ConsiderJobSleep(
                &sleepMs, sleepNow, lastFastPlaceMs, lc::kFastPlaceIntervalMs,
                cfg.fastPlace);
            g_sharedModules.considerSleep(&sleepMs, sleepNow, cfg);
            lc::ConsiderJobSleep(
                &sleepMs, sleepNow, lastFreecamMs, lc::kFreecamIntervalMs,
                cfg.freecam || freecam_jvmti::IsActive() || freecam_jvmti::IsDisarmed());
            lc::ConsiderJobSleep(
                &sleepMs, sleepNow, lastSprintMs, lc::kSprintIntervalMs,
                cfg.sprint || g_sprintWTapModule.sprintManaging());
            lc::ConsiderJobSleep(
                &sleepMs, sleepNow, lastWTapMs, lc::kWTapIntervalMs,
                cfg.wTap || g_sprintWTapModule.wtapBusy());
            lc::ConsiderJobSleep(
                &sleepMs, sleepNow, lastVisualJumpMs, 25, cfg.jumpCircles);
            lc::ConsiderJobSleep(
                &sleepMs, sleepNow, lastTntScanMs, 50,
                cfg.tntTimer);
        }
        if (sleepMs > 0) Sleep(sleepMs);
    }
    if (lastObservedPlayer) env->DeleteGlobalRef(lastObservedPlayer);
    {
        lc::game::RuntimeFlags flags;
        flags.mapped = true;
        lc::game::Mc121GameView view(env, g_mcInstance, g_gameClassLoader, flags);
        g_speedBridgeModule.shutdown(g_bridgeContext, view);
        g_jumpResetModule.reset(g_bridgeContext, view);
        g_jumpResetModule.clearState(g_bridgeContext);
    }
    const bool premotionShutdown = ka_premotion::Shutdown(env);
    const bool antiDebuffSafeToUnload =
        premotionShutdown && anti_debuff_jvmti::Shutdown(env);
    const bool freecamSafeToUnload =
        antiDebuffSafeToUnload && freecam_jvmti::Shutdown(env);
    const bool renderFrameSafeToUnload =
        freecamSafeToUnload && lc::render_frame::Shutdown(env);
    if (renderFrameSafeToUnload) {
        lc::ShutdownNickHiderJvmti(env);
    } else if (!premotionShutdown) {
        Log("Premotion teardown incomplete; shared JVMTI host remains loaded for a safe detach retry.");
    } else if (!antiDebuffSafeToUnload) {
        Log("AntiDebuff teardown incomplete; shared JVMTI host remains loaded for a safe detach retry.");
    } else if (!freecamSafeToUnload) {
        Log("Freecam teardown incomplete; shared JVMTI host remains loaded for a safe detach retry.");
    } else {
        Log("RenderFrame teardown incomplete; shared JVMTI host remains loaded for a safe detach retry.");
    }
    JniEnv::DetachThisThread(g_jvm);
    return 0;
}

// ===================== HUD EDITOR =====================
static bool IsCursorAvailable121() {
    // Dragging only works while the game has let go of the cursor, which is exactly what an
    // open screen (chat included) means to the game. The JNI screen chain is the one probe
    // that answers it on every renderer: 26.3 runs the SDL3 input backend, which grabs the
    // cursor through SDL relative-mouse mode, so glfwGetInputMode has no window to read and
    // the Win32 cursor stays hidden for the whole session — both probes below read
    // "captured" with a screen up, and dragging never started. UpdateRealGuiState asks the
    // same state the same way. The two probes stay for a session whose JNI state the poller
    // has not published yet.
    bool cursorAvailable = false;
    { LockGuard lk(g_jniStateMtx); cursorAvailable = g_jniGuiOpen; }
    if (!cursorAvailable && glfwGetCurrentContext_fn && glfwGetInputMode_fn) {
        void* win = glfwGetCurrentContext_fn();
        if (win) cursorAvailable = (glfwGetInputMode_fn(win, GLFW_CURSOR) == GLFW_CURSOR_NORMAL);
    }
    if (!cursorAvailable) {
        cursorAvailable = IsOsCursorVisible();
    }
    return cursorAvailable;
}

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

    bool inWorld = false;
    bool guiOpen = false;
    std::string screenName;
    {
        LockGuard lk(g_jniStateMtx);
        inWorld = g_jniInWorld;
        guiOpen = g_jniGuiOpen;
        screenName = g_jniScreenName;
    }
    const bool inWorldReady = inWorld && !IsWorldTransitionActive();
    const bool hideWorldPanels = guiOpen && !ScreenChainContainsClass121(screenName, "ChatScreen");
    const bool chatOpen = guiOpen && !hideWorldPanels;
    const bool focused = (!g_hwnd || GetForegroundWindow() == g_hwnd);

    {
        LockGuard hudLock(g_hudEditorMutex);
        if (winW <= 0 || winH <= 0) return;
        active = g_hudEditor.active;

        const bool cursorAvailable = IsCursorAvailable121();
        const bool directCursorOpen = cursorAvailable && !hideWorldPanels;
        cursorForHover = directCursorOpen;

        ImGuiIO& io = ImGui::GetIO();

        // The 26.1 bridge has no WndProc hook, so ImGui never receives mouse-button
        // messages (io.MouseDown stays false). Poll the physical button and cursor
        // position directly, and feed them to ImGui so MousePos is also correct.
        ImVec2 mouse = io.MousePos;
        if (g_hwnd) {
            POINT p;
            if (GetCursorPos(&p) && ScreenToClient(g_hwnd, &p)) {
                mouse = ImVec2((float)p.x, (float)p.y);
                io.MousePos = mouse;
            }
        }
        mouseForHover = mouse;

        const bool physDown = focused && ((GetAsyncKeyState(VK_LBUTTON) & 0x8000) != 0);
        static bool s_prevDown = false;
        const bool physClicked = physDown && !s_prevDown;
        const bool physReleased = !physDown && s_prevDown;
        s_prevDown = physDown;

        aoko::ui::HudEditorInput input;
        input.winW = winW;
        input.winH = winH;
        input.moduleListBaseWidth = g_moduleListBaseWidth121;
        input.moduleListBaseHeight = g_moduleListBaseHeight121;
        input.mascotSize = cfgSnapshot.mascotSize;
        input.mouse = mouse;
        input.mouseReleased = physReleased;

        if (active) {
            input.mouseDown = cursorAvailable && physDown;
            input.mouseClicked = cursorAvailable && physClicked;
            LockGuard lk(g_configMutex);
            aoko::ui::UpdateHudEditorState(input, g_hudEditor, g_hudLayout, elems);
            layoutDraw = g_hudLayout;
            grabbedIdForDraw = g_hudEditor.grabbedId;
        } else {
            input.mouseDown = directCursorOpen && physDown;
            input.mouseClicked = directCursorOpen && physClicked;
            aoko::ui::DirectDragVisibility vis;
            if (inWorldReady && !hideWorldPanels) {
                vis.moduleList = cfgSnapshot.showModuleList;
                vis.closestPlayer = cfgSnapshot.closestPlayer;
                vis.pixelParty = cfgSnapshot.pixelPartyAssist;
                vis.gtbHint = cfgSnapshot.gtbHelper;
                vis.radar = cfgSnapshot.radar;
                vis.baseFinder = cfgSnapshot.baseFinder && cfgSnapshot.baseFinderHud;
                vis.mascotAoko = cfgSnapshot.mascots && cfgSnapshot.mascotAoko;
                vis.mascotAlice = cfgSnapshot.mascots && cfgSnapshot.mascotAlice;
            }
            vis.mascotSize = cfgSnapshot.mascotSize;
            vis.moduleListBaseWidth = g_moduleListBaseWidth121;
            vis.moduleListBaseHeight = g_moduleListBaseHeight121;
            aoko::ui::CollectDirectDragElements(vis, g_hudLayout, winW, winH, g_directDragElements121);
            LockGuard lk(g_configMutex);
            aoko::ui::UpdateDirectHudDrag(input, directCursorOpen, g_directDragElements121, g_hudEditor, g_hudLayout);
            layoutDraw = g_hudLayout;
            grabbedIdForDraw = g_hudEditor.grabbedId;
            if (chatOpen || directCursorOpen) hoverElems = g_directDragElements121;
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

static void RenderMascots121(int winW, int winH, const Config& cfg,
                             const OverlayTheme& overlayTheme,
                             const lc::HudLayout& hudLayout) {
    static bool s_prevEnabled = false;
    static bool s_prevAoko = false;
    static bool s_prevAlice = false;

    BgCamState cam;
    { LockGuard lk(g_bgCamMutex); cam = g_bgCamState; }
    bool inWorld = false, guiOpen = false, breakingBlock = false, holdingBlock = false, onGround = true;
    float health = 20.0f, fallDist = 0.0f;
    int lookHurt = 0;
    std::string screenName;
    {
        LockGuard lk(g_jniStateMtx);
        inWorld = g_jniInWorld;
        guiOpen = g_jniGuiOpen;
        screenName = g_jniScreenName;
        breakingBlock = g_jniBreakingBlock;
        holdingBlock = g_jniHoldingBlock;
        health = g_jniHealth;
        fallDist = g_jniFallDistance;
        onGround = g_jniOnGround;
        lookHurt = g_jniLookingAtEntityHurtTime;
    }

    const bool active = cfg.mascots && inWorld && !IsWorldTransitionActive() && winW > 0 && winH > 0;
    if (!active) {
        if (s_prevEnabled) {
            g_mascotAoko121.Reset();
            g_mascotAlice121.Reset();
        }
        s_prevEnabled = false;
        s_prevAoko = false;
        s_prevAlice = false;
        return;
    }
    if (!s_prevEnabled || (!s_prevAoko && cfg.mascotAoko)) g_mascotAoko121.Reset();
    if (!s_prevEnabled || (!s_prevAlice && cfg.mascotAlice)) g_mascotAlice121.Reset();
    s_prevEnabled = true;
    s_prevAoko = cfg.mascotAoko;
    s_prevAlice = cfg.mascotAlice;

    aoko::ui::MascotRenderConfig mc;
    mc.enabled = cfg.mascots;
    mc.showAoko = cfg.mascotAoko;
    mc.showAlice = cfg.mascotAlice;
    mc.size = cfg.mascotSize;

    bool kaTarget = false;
    { LockGuard lk(g_killAuraRenderMutex_121); kaTarget = g_killAuraRenderSnapshot_121.hasTarget; }

    const bool focused = (!g_hwnd || GetForegroundWindow() == g_hwnd);
    const bool hideWorldPanels = guiOpen && !ScreenChainContainsClass121(screenName, "ChatScreen");
    const bool directCursorOpen = IsCursorAvailable121() && !hideWorldPanels;
    ImGuiIO& io = ImGui::GetIO();
    aoko::ui::MascotGameplayInput in;
    in.timeSec = ImGui::GetTime();
    in.dt = io.DeltaTime;
    // Skip camera-derived velocity while Freecam is detached so mascots stay grounded.
    in.hasPos = inWorld && cam.camFound && !cfg.freecam;
    in.posX = cam.camX;
    in.posY = cam.camY;
    in.posZ = cam.camZ;
    in.hasHealth = inWorld && std::isfinite(health);
    in.health = health;
    in.hasFallDistance = inWorld && std::isfinite(fallDist);
    in.fallDistance = fallDist;
    in.hasOnGround = inWorld;
    in.onGround = onGround;
    in.breakingBlock = breakingBlock;
    in.holdingBlock = holdingBlock;
    in.sneaking = focused && (GetAsyncKeyState(VK_SHIFT) & 0x8000) != 0;
    in.attacking = focused && !guiOpen && (
        kaTarget ||
        lookHurt > 0 ||
        ((GetAsyncKeyState(VK_LBUTTON) & 0x8000) != 0));
    in.guiOpen = guiOpen;

    std::string grabbedId;
    { LockGuard hudLock(g_hudEditorMutex); grabbedId = g_hudEditor.grabbedId; }
    aoko::ui::RenderMascots(
        ImGui::GetForegroundDrawList(), mc, hudLayout, winW, winH, in,
        directCursorOpen, io.MousePos, grabbedId.c_str(), overlayTheme.accentPrimary,
        g_mascotAoko121, g_mascotAlice121);
}

static void RenderOverlayPanels(
    bool inWorld,
    const Config& cfg,
    const OverlayTheme& overlayTheme,
    const lc::HudLayout& hudLayout,
    int winW,
    int winH) {
    if (!inWorld || IsWorldTransitionActive()) return;
    lc::NativePerfScope overlayPerf(lc::PERF_OVERLAY_RENDER);
    TRACE261_PATH("overlay-render-active");
            ImDrawList* fg = ImGui::GetForegroundDrawList();
            ImGuiIO& io = ImGui::GetIO();
            BgCamState cpCamState;
            lc::RenderFrameSnapshot rfSnap;
            const uint64_t rfEpoch = g_renderWorldEpoch121.load(std::memory_order_acquire);
            const bool hasRfSnap = lc::render_frame::ReadLatest(rfSnap) &&
                (rfSnap.worldId == 0 || rfSnap.worldId == rfEpoch);
            if (hasRfSnap) {
                cpCamState.camX = rfSnap.camX;
                cpCamState.camY = rfSnap.camY;
                cpCamState.camZ = rfSnap.camZ;
                cpCamState.yaw = rfSnap.yaw;
                cpCamState.pitch = rfSnap.pitch;
                cpCamState.fov = rfSnap.fov > 1.0f ? rfSnap.fov : 70.0f;
                cpCamState.camFound = true;
                if (lc::FrameHasMatrix(rfSnap.flags)) {
                    std::memset(cpCamState.view.m, 0, sizeof(cpCamState.view.m));
                    cpCamState.view.m[0] = cpCamState.view.m[5] = cpCamState.view.m[10] = cpCamState.view.m[15] = 1.0f;
                    std::memcpy(cpCamState.proj.m, rfSnap.viewProj, sizeof(cpCamState.proj.m));
                    cpCamState.matsOk = true;
                }
            } else {
                LockGuard lk(g_bgCamMutex);
                cpCamState = g_bgCamState;
            }

            // Load the immutable player snapshot by reference (zero lock, zero string/vector copy).
            static const std::vector<PlayerData121> kEmptyPlayerSnap121;
            const auto playerSnapPtr = g_playerSnapSlot121.load();
            const std::vector<PlayerData121>& playerSnap = playerSnapPtr ? *playerSnapPtr : kEmptyPlayerSnap121;

            const DWORD overlayNowMs = GetTickCount();
            const bool hasHookFrame = hasRfSnap && lc::FrameSource(rfSnap.flags) != lc::WorkerFallback;
            const bool frameHasTick = hasHookFrame && lc::FrameHasTickId(rfSnap.flags);
            auto interpolatePos = [&](double ex, double ey, double ez,
                                      double prevX, double prevY, double prevZ,
                                      bool hasPrevPos, DWORD sampleMs,
                                      bool hasSampleTick, int32_t sampleTick) -> LegoVec3 {
                if (!hasPrevPos) return { ex, ey, ez };
                const double dx = ex - prevX;
                const double dy = ey - prevY;
                const double dz = ez - prevZ;
                if (dx * dx + dy * dy + dz * dz > 64.0) return { ex, ey, ez };
                const double t = lc::ResolveInterpPartialTicks(
                    hasHookFrame, frameHasTick, rfSnap.tickId, rfSnap.partialTicks,
                    hasSampleTick, sampleTick,
                    static_cast<uint32_t>(overlayNowMs), static_cast<uint32_t>(sampleMs));
                return { prevX + dx * t, prevY + dy * t, prevZ + dz * t };
            };
            auto interpolatePlayerPos = [&](const PlayerData121& p) -> LegoVec3 {
                return interpolatePos(p.ex, p.ey, p.ez, p.prevX, p.prevY, p.prevZ,
                                      p.hasPrevPos, p.sampleMs,
                                      p.hasWorldTick, p.worldTick);
            };

            // A menu owns the screen: the module list, the HUD cards and the ESP all belong to
            // the world layer, so they step aside with nametags instead of drawing over the
            // pause screen. g_realGuiOpen carries the same answer for the elements below that
            // already test it.
            const bool screenCoversWorld = ShouldHideWorldRenderModules121();

            if (cfg.autoCrystalEnabled && winW > 1 && winH > 1 && !screenCoversWorld && cpCamState.camFound &&
                g_hwnd && GetForegroundWindow() == g_hwnd) {
                autocrystal::PlacementPreview plan;
                lc::game::AutoCrystalReadPreview121(&plan);
                bool guiOpen;
                { LockGuard lk(g_jniStateMtx); guiOpen = g_jniGuiOpen; }
                if (!guiOpen && plan.Visible(GetTickCount64())) {
                    const LegoVec3 cam = {cpCamState.camX, cpCamState.camY, cpCamState.camZ};
                    auto project = [&](autocrystal::Position pos, ImVec2* out) {
                        const LegoVec3 p = {pos.x, pos.y, pos.z};
                        return cpCamState.matsOk
                            ? WorldToScreen(p, cam, cpCamState.view, cpCamState.proj,
                                winW, winH, &out->x, &out->y)
                            : WorldToScreen_Angles(p, cam, cpCamState.yaw, cpCamState.pitch,
                                cpCamState.fov, winW, winH, &out->x, &out->y);
                    };
                    autocrystal::DrawPlacement(fg, BuildOverlayUiTheme(overlayTheme), plan, project);
                }
            }

            // ── Closest Player: styled HUD box above hotbar ───
            const PlayerData121* target = nullptr;
            if (!screenCoversWorld && cfg.closestPlayer && !playerSnap.empty()) {
                if (!cfg.closestPlayerMode) target = &playerSnap.front();
                else for (const auto& p : playerSnap) {
                    if (p.targetMode == cfg.closestPlayerMode) { target = &p; break; }
                }
            }
            if (TRACE261_IF("renderClosestPlayer", target != nullptr)) {
                const auto& cp = *target;
                const double shownHp = cp.displayHealthValid && std::isfinite(cp.displayHp)
                    ? cp.displayHp : cp.hp;

                char dirArrow = '^';
                bool dirResolved = false;
                if (cpCamState.camFound) {
                    const LegoVec3 cpPos = interpolatePlayerPos(cp);
                    LegoVec3 camPos = { cpCamState.camX, cpCamState.camY, cpCamState.camZ };
                    LegoVec3 targetPos = { cpPos.x, cpPos.y + 1.2, cpPos.z };
                    float sx = 0.0f, sy = 0.0f;
                    bool projected = cpCamState.matsOk
                        ? WorldToScreen(targetPos, camPos, cpCamState.view, cpCamState.proj,
                                        (int)io.DisplaySize.x, (int)io.DisplaySize.y, &sx, &sy)
                        : WorldToScreen_Angles(targetPos, camPos, cpCamState.yaw, cpCamState.pitch, cpCamState.fov,
                                               (int)io.DisplaySize.x, (int)io.DisplaySize.y, &sx, &sy);
                    if (projected) {
                        dirArrow = aoko::ui::ArrowFromScreenDelta(
                            sx - (io.DisplaySize.x * 0.5f),
                            sy - (io.DisplaySize.y * 0.5f));
                        dirResolved = true;
                    }
                }
                if (!dirResolved) {
                    const LegoVec3 cpPos = interpolatePlayerPos(cp);
                    dirArrow = aoko::ui::ArrowFromYaw(cpCamState.yaw,
                                                      cpPos.x - cpCamState.camX,
                                                      cpPos.z - cpCamState.camZ);
                }

                aoko::ui::ClosestPlayerHudInput input;
                input.id = lc::StableFightStatusId(cp.stableName);
                input.portrait = cfg.closestPlayerPortrait;
                input.name = cp.name.c_str();
                input.heldText = cp.heldItem.c_str();
                input.health = shownHp;
                input.healthKnown = (cp.displayHealthValid && std::isfinite(cp.displayHp)) ||
                                    (cp.healthAvailable && !cp.rawSpoofed && std::isfinite(cp.hp));
                input.armor = cp.armor;
                input.showHealth = cfg.nametagHealth;
                input.showArmor = cfg.nametagArmor;
                input.showHeldItem = cfg.nametagShowHeldItem;
                input.distance = cp.dist;
                input.dirArrow = dirArrow;
                aoko::ui::DrawClosestPlayerHud(fg, BuildOverlayUiTheme(overlayTheme),
                                               hudLayout, winW, winH, input,
                                               (float)ImGui::GetTime());
            }

            // ── Pixel Party Assist HUD ─────────────────────────────
            bool renderPixelParty = TRACE261_IF("renderPixelParty",
                (!screenCoversWorld && cfg.pixelPartyAssist));
            if (renderPixelParty) {
                PixelPartySnap121 ppSnap;
                { LockGuard lk(g_pixelPartyMutex); ppSnap = g_pixelPartySnap; }

                char dirArrow = '^';
                bool dirResolved = false;
                const ImU32 partyCol = ppSnap.targetFound
                    ? aoko::ui::PartyColor(ppSnap.colorLabel) : overlayTheme.accentPrimary;

                if (ppSnap.targetFound && cpCamState.camFound) {
                    LegoVec3 camPos = { cpCamState.camX, cpCamState.camY, cpCamState.camZ };
                    LegoVec3 targetPos = { ppSnap.tx, ppSnap.ty + 0.5, ppSnap.tz };
                    float sx = 0.0f, sy = 0.0f;
                    bool projected = cpCamState.matsOk
                        ? WorldToScreen(targetPos, camPos, cpCamState.view, cpCamState.proj,
                                        (int)io.DisplaySize.x, (int)io.DisplaySize.y, &sx, &sy)
                        : WorldToScreen_Angles(targetPos, camPos, cpCamState.yaw, cpCamState.pitch, cpCamState.fov,
                                               (int)io.DisplaySize.x, (int)io.DisplaySize.y, &sx, &sy);
                    if (projected) {
                        dirArrow = aoko::ui::ArrowFromScreenDelta(
                            sx - (io.DisplaySize.x * 0.5f),
                            sy - (io.DisplaySize.y * 0.5f));
                        dirResolved = true;
                        fg->AddLine(
                            ImVec2(io.DisplaySize.x * 0.5f, io.DisplaySize.y * 0.5f),
                            ImVec2(sx, sy),
                            aoko::ui::WithAlpha(partyCol, 110), 1.4f);
                    }
                }

                if (!dirResolved && ppSnap.targetFound) {
                    dirArrow = aoko::ui::ArrowFromYawDelta(ppSnap.targetYaw - cpCamState.yaw);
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
                if (!ppSnap.status.empty() && ppSnap.targetFound) statusText = ppSnap.status;
                else if (ppSnap.holdingValid && !ppSnap.targetFound && !ppSnap.status.empty())
                    statusText = ppSnap.status;

                lc::HudElementLayout ppLayout = hudLayout.Resolve(lc::ELEM_PIXELPARTY);
                const float ppScale = ppLayout.scale;
                const aoko::ui::PixelPartyCardMetrics metrics =
                    aoko::ui::MeasurePixelPartyCard(
                        ppScale, mainText.c_str(),
                        statusText.empty() ? nullptr : statusText.c_str());
                ImVec2 ppTL = lc::HudElementPixelPos(
                    ppLayout, metrics.width, metrics.height, winW, winH);

                aoko::ui::PixelPartyCardSpec card;
                card.rx = ppTL.x;
                card.ry = ppTL.y;
                card.width = metrics.width;
                card.height = metrics.height;
                card.scale = ppScale;
                card.targetFound = ppSnap.targetFound;
                card.holdingValid = ppSnap.holdingValid;
                card.partyColor = partyCol;
                card.mainText = mainText.c_str();
                card.statusText = statusText.empty() ? nullptr : statusText.c_str();
                card.dirArrow = dirArrow;
                card.distance = (float)ppSnap.dist;
                card.time = (float)ImGui::GetTime();
                aoko::ui::DrawPixelPartyCard(fg, BuildOverlayUiTheme(overlayTheme), card);
            }

            // Single camera snapshot per frame so every overlay projects against the same view.
            const LegoVec3 sharedCam = { cpCamState.camX, cpCamState.camY, cpCamState.camZ };
            const float sharedYaw = cpCamState.yaw;
            const float sharedPitch = cpCamState.pitch;
            const bool sharedCamFound = cpCamState.camFound;
            const Matrix4x4 sharedProj = cpCamState.proj;
            const Matrix4x4 sharedView = cpCamState.view;
            const bool sharedMatsOk = cpCamState.matsOk;

            int drawnTags = -1;

            // ── Fight Status: immutable off-thread telemetry, renderer-neutral draw ──
            // ── Fight Status: immutable off-thread telemetry, renderer-neutral draw ──
            if (!g_realGuiOpen && cfg.fightStatus && sharedCamFound) {
                FightStatusDrawSnapshot121 snap;
                { LockGuard lk(g_fightStatusMutex121); snap = g_fightStatusDrawSnapshot121; }
                if (snap.valid && snap.distance <= 16.0f) {
                    const int viewportW = (int)io.DisplaySize.x;
                    const int viewportH = (int)io.DisplaySize.y;
                    auto projectFight = [&](const LegoVec3& point, float* x, float* y) {
                        return sharedMatsOk
                            ? WorldToScreen(point, sharedCam, sharedView, sharedProj,
                                viewportW, viewportH, x, y)
                            : WorldToScreen_Angles(point, sharedCam, sharedYaw, sharedPitch,
                                cpCamState.fov, viewportW, viewportH, x, y);
                    };

                    const LegoVec3 fsPos = interpolatePos(
                        snap.x, snap.y, snap.z, snap.prevX, snap.prevY, snap.prevZ,
                        snap.hasPrevPos, snap.sampleMs,
                        snap.hasWorldTick, snap.worldTick);
                    float feetX = 0.0f, feetY = 0.0f, headX = 0.0f, headY = 0.0f;
                    const bool projected = projectFight({fsPos.x, fsPos.y, fsPos.z}, &feetX, &feetY) &&
                        projectFight({fsPos.x, fsPos.y + 1.8, fsPos.z}, &headX, &headY);
                    if (projected) {
                        aoko::ui::FightStatusColors colors;
                        colors.barBg = IM_COL32(16, 18, 24, 210);
                        colors.advantageFill = IM_COL32(70, 220, 105, 245);
                        colors.disadvantageFill = IM_COL32(235, 75, 75, 245);
                        colors.midLine = IM_COL32(235, 235, 240, 225);
                        colors.border = IM_COL32(225, 225, 235, 210);
                        colors.stateWin = IM_COL32(90, 235, 120, 250);
                        colors.stateLose = IM_COL32(245, 90, 90, 250);
                        colors.stateEven = IM_COL32(235, 220, 120, 250);
                        colors.textShadow = IM_COL32(0, 0, 0, 220);
                        colors.predictionText = IM_COL32(235, 238, 245, 240);
                        aoko::ui::DrawFightStatusCard(fg, viewportW, viewportH,
                                                      feetX, feetY, headX, headY,
                                                      snap.result, snap.normalizedAdvantage,
                                                      colors);
                    }
                }
            }

            // ── Nametags: no JNI on render thread, all data from background-thread snapshots ──
            bool renderNametags = TRACE261_IF("renderNametags", (!g_realGuiOpen && cfg.nametags && sharedCamFound));
            if (renderNametags) {
                drawnTags = 0;
                const int nametagRange = lc::ClampOverlayChunkRange(cfg.nametagRange);
                const aoko::ui::Theme nametagTheme = BuildOverlayUiTheme(overlayTheme);
                const float nametagLayoutScale =
                    hudLayout.Resolve(lc::ELEM_NAMETAGS).scale;

                if (!playerSnap.empty()) {
                    const LegoVec3  cam      = sharedCam;
                    const float     yaw      = sharedYaw;
                    const float     pitch    = sharedPitch;
                    const Matrix4x4 projMat  = sharedProj;
                    const Matrix4x4 viewMat  = sharedView;
                    const bool      matsOk   = sharedMatsOk;
                    const float fov  = cpCamState.fov;
                    const int   winW = (int)io.DisplaySize.x;
                    const int   winH = (int)io.DisplaySize.y;

                    for (const auto& it : playerSnap) {
                        if (LooksLikeFakePlayerLine(it.name)) continue;
                        const LegoVec3 interpPos = interpolatePlayerPos(it);
                        if (!lc::InChunkRange((int)std::floor(interpPos.x), (int)std::floor(interpPos.z),
                                cam.x, cam.z, nametagRange)) continue;

                        // Centre of player's head
                        const LegoVec3 headPos = { interpPos.x, interpPos.y + 1.9, interpPos.z };

                        float sx = 0, sy = 0;

                        bool projected = it.hasNametagScreenPoint;
                        if (projected) {
                            sx = it.nametagScreenX;
                            sy = it.nametagScreenY;
                        } else {
                            bool useMatrices = TRACE261_IF("nametagUseMatrices", matsOk);
                            if (useMatrices) {
                                projected = WorldToScreen(headPos, cam, viewMat, projMat, winW, winH, &sx, &sy);
                            } else {
                                projected = WorldToScreen_Angles(headPos, cam, yaw, pitch, fov, winW, winH, &sx, &sy);
                            }
                        }

                        if (!projected) continue;

                        // Scale text down with distance, keep readable minimum
                        float val       = 1.0f - (float)(it.dist / 64.0f);
                        float nameScale = std::max(0.65f, std::min(val, 1.0f));

                        const double shownHp = it.displayHealthValid && std::isfinite(it.displayHp)
                            ? it.displayHp : it.hp;
                        const bool showHp = cfg.nametagHealth &&
                            ((it.displayHealthValid && std::isfinite(it.displayHp)) ||
                             (it.healthAvailable && !it.rawSpoofed && std::isfinite(it.hp)));
                        aoko::ui::DrawNametag(fg, nametagTheme, ImVec2(sx, sy),
                                              nameScale * nametagLayoutScale, it.name.c_str(),
                                              cfg.nametagArmor && it.armor > 0 ? it.armor : -1,
                                              showHp, (float)shownHp,
                                              cfg.nametagShowHeldItem ? it.heldItem.c_str() : nullptr,
                                              cfg.nametagOpacity);
                        drawnTags++;
                    }
                        } // sharedCamFound && playerSnap
            } // cfg.nametags

            lc::game::BacktrackMarker marker;
            if (!screenCoversWorld && cfg.backtrackEnabled && cfg.backtrackShowPosition &&
                sharedCamFound && g_backtrack.marker(marker)) {
                const int w = (int)io.DisplaySize.x, h = (int)io.DisplaySize.y;
                aoko::ui::DrawBox3D(fg, marker.x, marker.y + 0.9, marker.z,
                    0.3, 0.9, 0.3, w, h, overlayTheme.accentPrimary, 0.08f, 1.5f, 4,
                    [&](double x, double y, double z, float* sx, float* sy) {
                        const LegoVec3 pos = {x, y, z};
                        return sharedMatsOk
                            ? WorldToScreen(pos, sharedCam, sharedView, sharedProj, w, h, sx, sy)
                            : WorldToScreen_Angles(pos, sharedCam, sharedYaw, sharedPitch, cpCamState.fov, w, h, sx, sy);
                    });
            }

            // ── Chest ESP: draw bounding rect over each nearby chest ──
            bool renderChestEsp = TRACE261_IF("renderChestEsp", (!g_realGuiOpen && cfg.chestEsp && sharedCamFound));
            if (renderChestEsp) {
                static thread_local std::vector<ChestData121> chestSnapshot;
                {
                    LockGuard chestLk(g_chestListMutex);
                    chestSnapshot = g_chestList;
                }

                // Use shared camera data (same source as nametags – no redundant JNI fetch)
                const LegoVec3   espCam   = sharedCam;
                const float      espYaw   = sharedYaw;
                const float      espPitch = sharedPitch;
                const bool       espMatsOk = sharedMatsOk;
                const Matrix4x4  espProj  = sharedProj;
                const Matrix4x4  espView  = sharedView;
                auto project = [&](double x, double y, double z, float* sx, float* sy) {
                    LegoVec3 corner = { x, y, z };
                    return espMatsOk
                        ? WorldToScreen(corner, espCam, espView, espProj,
                                        (int)io.DisplaySize.x, (int)io.DisplaySize.y, sx, sy)
                        : WorldToScreen_Angles(corner, espCam, espYaw, espPitch, cpCamState.fov,
                                               (int)io.DisplaySize.x, (int)io.DisplaySize.y, sx, sy);
                };

                // One-time diagnostic: log projection state on first ESP frame
                static bool s_espDiagLogged = false;
                if (!s_espDiagLogged && !chestSnapshot.empty()) {
                    s_espDiagLogged = true;
                    const auto& ch0 = chestSnapshot[0];
                    float csx = ch0.hasScreenRect ? (ch0.minScreenX + ch0.maxScreenX) * 0.5f : 0.0f;
                    float csy = ch0.hasScreenRect ? (ch0.minScreenY + ch0.maxScreenY) * 0.5f : 0.0f;
                    bool ok = ch0.hasScreenRect;
                    if (!ok) ok = project(ch0.x, ch0.y + 0.5, ch0.z, &csx, &csy);
                    Log(std::string("ChestESP diag: matsOk=") + (espMatsOk?"1":"0")
                        + " rendererProjection=" + (ch0.hasScreenRect ? "1" : "0")
                        + " yaw=" + std::to_string(espYaw) + " pitch=" + std::to_string(espPitch)
                        + " cam=(" + std::to_string(espCam.x) + "," + std::to_string(espCam.y) + "," + std::to_string(espCam.z) + ")"
                        + " chest=(" + std::to_string(ch0.x) + "," + std::to_string(ch0.y) + "," + std::to_string(ch0.z) + ")"
                        + " projected=" + (ok?"1":"0") + " sx=" + std::to_string(csx) + " sy=" + std::to_string(csy));
                }
                {
                    const int winW = (int)io.DisplaySize.x;
                    const int winH = (int)io.DisplaySize.y;

                    const int chestEspRange = lc::ClampChestEspRange(cfg.chestEspRange);
                    struct RenderChestCandidate { const ChestData121* chest; double dist; };
                    static thread_local std::vector<RenderChestCandidate> renderChests;
                    renderChests.clear();
                    renderChests.reserve(chestSnapshot.size());
                    for (const auto& ch : chestSnapshot) {
                        if (!lc::ChestEspInChunkRange((int)std::floor(ch.x), (int)std::floor(ch.z),
                                espCam.x, espCam.z, chestEspRange)) continue;
                        double dx = ch.x - espCam.x;
                        double dy = ch.y - espCam.y;
                        double dz = ch.z - espCam.z;
                        double distNow = std::sqrt(dx*dx + dy*dy + dz*dz);
                        if (distNow != distNow) continue;
                        renderChests.push_back({ &ch, distNow });
                    }
                    std::sort(renderChests.begin(), renderChests.end(),
                        [](const RenderChestCandidate& a, const RenderChestCandidate& b) {
                            const bool aOk = a.dist == a.dist;
                            const bool bOk = b.dist == b.dist;
                            if (aOk != bOk) return aOk;
                            return a.dist < b.dist;
                        });

                    OverlayTheme chestTheme = ResolveOverlayTheme(cfg.guiTheme);
                    for (const auto& candidate : renderChests) {
                        const auto& ch = *candidate.chest;
                        const double chestDist = candidate.dist;
                        if (cfg.chestEsp3d) {
                            aoko::ui::DrawChestEspBox3D(
                                fg, chestTheme, ch.x, ch.y + 0.5, ch.z, 0.5,
                                winW, winH, 4, chestDist, true, project);
                            continue;
                        }
                        aoko::ui::EspBoxRect rect = aoko::ui::ComputeEspBoxRect(
                            ch.x, ch.y + 0.5, ch.z, 0.5,
                            ch.hasScreenRect,
                            ch.minScreenX, ch.minScreenY, ch.maxScreenX, ch.maxScreenY,
                            winW, winH, 4, project);
                        if (!rect.valid) continue;
                        aoko::ui::DrawChestEspBox(fg, chestTheme, rect.minX, rect.minY, rect.maxX, rect.maxY,
                                                  chestDist, true);
                    }
                }
            } // cfg.chestEsp

            // KillAura render state is immutable outside its worker update.
            if (!g_realGuiOpen && cfg.killAura && sharedCamFound &&
                (cfg.killAuraShowTarget || cfg.killAuraVisualizeAim || cfg.killAuraDebugHealth)) {
                KillAuraRenderSnapshot121 snap;
                { LockGuard lk(g_killAuraRenderMutex_121); snap = g_killAuraRenderSnapshot_121; }
                const int winW = (int)io.DisplaySize.x, winH = (int)io.DisplaySize.y;
                auto projectAura = [&](const LegoVec3& point, float* x, float* y) {
                    return sharedMatsOk
                        ? WorldToScreen(point, sharedCam, sharedView, sharedProj, winW, winH, x, y)
                        : WorldToScreen_Angles(point, sharedCam, sharedYaw, sharedPitch,
                            cpCamState.fov, winW, winH, x, y);
                };
                if (snap.hasTarget && cfg.killAuraShowTarget) {
                    float fx = 0, fy = 0, hx = 0, hy = 0;
                    if (projectAura({snap.x, snap.y, snap.z}, &fx, &fy) &&
                        projectAura({snap.x, snap.y + 1.8, snap.z}, &hx, &hy)) {
                        float height = std::abs(fy - hy);
                        float halfWidth = height * (0.6f / 1.8f) * 0.5f;
                        ImU32 color = overlayTheme.accentPrimary;
                        fg->AddRectFilled(ImVec2(hx - halfWidth, hy), ImVec2(hx + halfWidth, fy), aoko::ui::WithAlpha(overlayTheme.accentPrimary, 30));
                        fg->AddRect(ImVec2(hx - halfWidth, hy), ImVec2(hx + halfWidth, fy), color, 0, 0, 2.0f);
                        if (cfg.killAuraDebugHealth) {
                            char hp[48]; snprintf(hp, sizeof(hp), "Health %.1f", snap.health);
                            fg->AddText(ImVec2(hx + halfWidth + 5, hy + 1), overlayTheme.moduleTextShadow, hp);
                            fg->AddText(ImVec2(hx + halfWidth + 4, hy), overlayTheme.moduleText, hp);
                        }
                    }
                }
                if (snap.hasAimPoint && cfg.killAuraVisualizeAim) {
                    float ax = 0, ay = 0;
                    if (projectAura({snap.aimX, snap.aimY, snap.aimZ}, &ax, &ay)) {
                        fg->AddCircleFilled(ImVec2(ax, ay), 4.0f, overlayTheme.accentPrimary, 16);
                        fg->AddCircle(ImVec2(ax, ay), 7.0f, overlayTheme.accentSecondary, 16, 1.5f);
                    }
                }
            }

            // ── Block ESP / X-ray: per-color boxes + tracers + HUD list ──
            bool renderBlockEsp = TRACE261_IF("renderBlockEsp", (!g_realGuiOpen && cfg.blockEsp && sharedCamFound));
            if (renderBlockEsp) {
                static thread_local std::vector<BlockEspData121> blocks;
                { LockGuard lk(g_blockEspListMutex); blocks = g_blockEspList; }
                static thread_local std::vector<lc::BlockEspTargetDef> targets;
                { LockGuard tlk(g_blockEspTargetsMutex); targets = g_blockEspTargets; }

                const int     winW = (int)io.DisplaySize.x;
                const int     winH = (int)io.DisplaySize.y;
                const float   fov  = cpCamState.fov;
                const LegoVec3   espCam   = sharedCam;
                const float      espYaw   = sharedYaw;
                const float      espPitch = sharedPitch;
                const bool       espMatsOk = sharedMatsOk;
                const Matrix4x4  espProj  = sharedProj;
                const Matrix4x4  espView  = sharedView;
                auto project = [&](double x, double y, double z, float* sx, float* sy) {
                    LegoVec3 p = { x, y, z };
                    return espMatsOk
                        ? WorldToScreen(p, espCam, espView, espProj, winW, winH, sx, sy)
                        : WorldToScreen_Angles(p, espCam, espYaw, espPitch, fov, winW, winH, sx, sy);
                };
                aoko::ui::EspBlockEspOptions options;
                options.boxes = cfg.blockEspBoxes;
                options.mode3d = cfg.blockEsp3d;
                options.tracers = cfg.blockEspTracers;
                options.hud = cfg.blockEspHud;
                options.minBoxCorners = 4;
                aoko::ui::DrawBlockEsp(fg, winW, winH, blocks, targets, options,
                                       hudLayout, BuildOverlayUiTheme(overlayTheme), project);
            } // cfg.blockEsp

            // ── BedPlates: Vape-style distance + block icons above beds ──
            bool renderBedPlates = TRACE261_IF("renderBedPlates", (!g_realGuiOpen && cfg.bedPlates && sharedCamFound));
            if (renderBedPlates) {
                static thread_local std::vector<BedPlateRenderData> plates;
                { LockGuard lk(g_bedPlateListMutex); plates = g_bedPlateList; }

                const int winWBed = (int)io.DisplaySize.x;
                const int winHBed = (int)io.DisplaySize.y;
                auto project = [&](double x, double y, double z, float* sx, float* sy) {
                    LegoVec3 target = { x, y, z };
                    return sharedMatsOk
                        ? WorldToScreen(target, sharedCam, sharedView, sharedProj, winWBed, winHBed, sx, sy)
                        : WorldToScreen_Angles(target, sharedCam, sharedYaw, sharedPitch,
                                               cpCamState.fov, winWBed, winHBed, sx, sy);
                };
                aoko::ui::DrawBedPlates(fg, winWBed, winHBed, plates,
                                        cfg.bedPlatesShowDistance, overlayTheme, project);
            } // cfg.bedPlates

            // ── Base Finder: cluster bounds, beacon columns, tracers, HUD panel, inspect card ──
            if (!g_realGuiOpen && cfg.baseFinder && sharedCamFound) {
                static thread_local std::vector<lc::BaseSite> baseSites;
                static thread_local std::vector<lc::BaseLiveMarker> baseLiveMarkers;
                g_baseFinder121.snapshotRenderSites(sharedCam.x, sharedCam.y, sharedCam.z, baseSites);
                bool baseLiveLimited = false;
                if (cfg.baseFinderInspectCard) {
                    g_baseFinder121.snapshotLiveMarkers(baseLiveMarkers, baseLiveLimited);
                } else {
                    baseLiveMarkers.clear();
                }
                if (!baseSites.empty() || !baseLiveMarkers.empty()) {
                    const int winW = (int)io.DisplaySize.x;
                    const int winH = (int)io.DisplaySize.y;
                    auto project = [&](double x, double y, double z, float* sx, float* sy) {
                        LegoVec3 p = { x, y, z };
                        return sharedMatsOk
                            ? WorldToScreen(p, sharedCam, sharedView, sharedProj, winW, winH, sx, sy)
                            : WorldToScreen_Angles(p, sharedCam, sharedYaw, sharedPitch,
                                                   cpCamState.fov, winW, winH, sx, sy);
                    };
                    const aoko::ui::Theme bfTheme = BuildOverlayUiTheme(overlayTheme);
                    if (!baseSites.empty()) {
                        aoko::ui::EspBaseFinderOptions opts;
                        opts.columns = cfg.baseFinderColumns;
                        opts.tracers = cfg.baseFinderTracers;
                        opts.hud = cfg.baseFinderHud;
                        aoko::ui::DrawBaseFinder(fg, winW, winH, baseSites,
                                                 sharedCam.x, sharedCam.y, sharedCam.z, sharedYaw,
                                                 opts, hudLayout, bfTheme, project);
                    }
                    if (!baseLiveMarkers.empty()) {
                        aoko::ui::DrawBaseFinderLiveAndInspect(
                            fg, winW, winH, baseLiveMarkers, baseLiveLimited,
                            sharedCam.x, sharedCam.y, sharedCam.z, sharedYaw, sharedPitch,
                            cfg.baseFinderInspectCard, bfTheme, project);
                    }
                }
            }

            // ── Fireball Warning: box + arrow + sound for holders ──
            bool renderFireball = TRACE261_IF("renderFireballWarning", (!g_realGuiOpen && cfg.fireballWarning && sharedCamFound));
            if (renderFireball) {
                const int winW = (int)io.DisplaySize.x;
                const int winH = (int)io.DisplaySize.y;
                auto project = [&](double x, double y, double z, float* sx, float* sy) {
                    LegoVec3 p = { x, y, z };
                    return sharedMatsOk
                        ? WorldToScreen(p, sharedCam, sharedView, sharedProj, winW, winH, sx, sy)
                        : WorldToScreen_Angles(p, sharedCam, sharedYaw, sharedPitch,
                                               cpCamState.fov, winW, winH, sx, sy);
                };
                std::vector<aoko::ui::FireballTarget> targets;
                for (const auto& p : playerSnap) {
                    if (p.stableName.empty() || LooksLikeFakePlayerLine(p.stableName)) continue;
                    if (!lc::IsFireballHolderText(p.heldItem)) continue;
                    const LegoVec3 interpPos = interpolatePlayerPos(p);
                    aoko::ui::FireballTarget t;
                    t.x = interpPos.x; t.y = interpPos.y; t.z = interpPos.z;
                    t.name = p.name.c_str();
                    t.dist = p.dist;
                    targets.push_back(t);
                }
                aoko::ui::DrawFireballWarning(fg, winW, winH, overlayTheme,
                                              cfg.fireballWarningBox, cfg.fireballWarningArrow,
                                              targets, sharedCam.x, sharedCam.z, sharedYaw,
                                              project, cfg.fireballWarning3d);
            }

            if (!screenCoversWorld && lc::NeedsPlayerOverlays(cfg) && sharedCamFound) {
                const int winW = (int)io.DisplaySize.x;
                const int winH = (int)io.DisplaySize.y;
                static thread_local std::vector<aoko::ui::EspPlayerRenderData> espPlayers;
                espPlayers.clear();
                espPlayers.reserve(playerSnap.size());
                for (const auto& p : playerSnap) {
                    if (p.stableName.empty() || LooksLikeFakePlayerLine(p.stableName)) continue;
                    const LegoVec3 interpPos = interpolatePlayerPos(p);
                    aoko::ui::EspPlayerRenderData rec;
                    rec.x = interpPos.x;
                    rec.y = interpPos.y;
                    rec.z = interpPos.z;
                    rec.dist = p.dist;
                    rec.health = (float)(p.displayHealthValid ? p.displayHp : p.hp);
                    rec.healthValid = p.displayHealthValid || (p.healthAvailable && !p.rawSpoofed);
                    espPlayers.push_back(rec);
                }
                const aoko::ui::Theme uiTheme = BuildOverlayUiTheme(overlayTheme);
                aoko::ui::EspProjectFn project = [&](double x, double y, double z, float* sx, float* sy) {
                    LegoVec3 p = { x, y, z };
                    return sharedMatsOk
                        ? WorldToScreen(p, sharedCam, sharedView, sharedProj, winW, winH, sx, sy)
                        : WorldToScreen_Angles(p, sharedCam, sharedYaw, sharedPitch,
                                               cpCamState.fov, winW, winH, sx, sy);
                };
                aoko::ui::DrawPlayerOverlays(fg, winW, winH, espPlayers,
                                             sharedCam.x, sharedCam.z, sharedYaw,
                                             hudLayout, uiTheme, cfg, project);
            }

            {
                lc::freecam::FreecamPose fcPose;
                if (!screenCoversWorld && sharedCamFound &&
                    freecam_jvmti::GetPose(fcPose) && fcPose.showBody &&
                    fcPose.distanceFromBody >= lc::freecam::FreecamCore::kShowBodyMinDistance) {
                    const int winW = (int)io.DisplaySize.x;
                    const int winH = (int)io.DisplaySize.y;
                    const aoko::ui::Theme uiTheme = BuildOverlayUiTheme(overlayTheme);
                    aoko::ui::EspProjectFn project = [&](double x, double y, double z, float* sx, float* sy) {
                        LegoVec3 p = { x, y, z };
                        return sharedMatsOk
                            ? WorldToScreen(p, sharedCam, sharedView, sharedProj, winW, winH, sx, sy)
                            : WorldToScreen_Angles(p, sharedCam, sharedYaw, sharedPitch,
                                                   cpCamState.fov, winW, winH, sx, sy);
                    };
                    aoko::ui::DrawFreecamBodyMarker(fg, winW, winH,
                                                    fcPose.bodyX, fcPose.bodyY, fcPose.bodyZ,
                                                    fcPose.distanceFromBody, uiTheme, project);
                }
            }

            if (!g_realGuiOpen && (cfg.tntTimer || cfg.jumpCircles || cfg.hitParticles) && sharedCamFound) {
                const int winW = (int)io.DisplaySize.x;
                const int winH = (int)io.DisplaySize.y;
                std::vector<ModernTntRecord> tntSnap;
                if (cfg.tntTimer) {
                    LockGuard lk(g_modernTntMutex);
                    tntSnap = g_modernTntRecords;
                }
                auto project = [&](double x, double y, double z, float* sx, float* sy) {
                    LegoVec3 pos = { x, y, z };
                    return sharedMatsOk
                        ? WorldToScreen(pos, sharedCam, sharedView, sharedProj, winW, winH, sx, sy)
                        : WorldToScreen_Angles(pos, sharedCam, sharedYaw, sharedPitch, cpCamState.fov, winW, winH, sx, sy);
                };
                aoko::ui::TntTimerOptions options;
                options.cullToViewport = true;
                options.theme = BuildOverlayUiTheme(overlayTheme);
                options.now = GetTickCount64();
                options.pulse = cfg.tntTimerPulse;
                if (cfg.hitParticles || cfg.jumpCircles)
                    aoko::ui::DrawWorldEffects(ImGui::GetBackgroundDrawList(), options.theme, g_visuals.snapshot(),
                        options.now, cfg.hitParticles ? cfg.hitParticleCount : 0, cfg.hitParticleShape,
                        cfg.jumpCircles ? (float)cfg.jumpCircleRadius : 0.0f, project);
                aoko::ui::DrawTntTimer(ImGui::GetBackgroundDrawList(), winW, winH,
                                       tntSnap, options, project);
            }

            // ── Beta overlays: Trajectories, Murder Mystery, Break Progress (draw-only) ──
            if (!g_realGuiOpen && sharedCamFound && (cfg.trajectories || cfg.murderMystery || cfg.breakProgress)) {
                const int vw = (int)io.DisplaySize.x;
                const int vh = (int)io.DisplaySize.y;
                auto project = [&](double x, double y, double z, float* sx, float* sy) {
                    const LegoVec3 p = { x, y, z };
                    return sharedMatsOk
                        ? WorldToScreen(p, sharedCam, sharedView, sharedProj, vw, vh, sx, sy)
                        : WorldToScreen_Angles(p, sharedCam, sharedYaw, sharedPitch, cpCamState.fov, vw, vh, sx, sy);
                };
                static thread_local ModernTrajectorySnap trajSnap;
                static thread_local std::vector<aoko::ui::MurderTag> murderSnap;
                static thread_local std::vector<aoko::ui::BreakTag> breakSnap;
                aoko::ui::BetaOverlayInput input;
                if (cfg.trajectories) {
                    { LockGuard lk(g_modernTrajMutex); trajSnap = g_modernTraj; }
                    if (trajSnap.active) {
                        input.trajectoryPoints = &trajSnap.points;
                        input.trajectoryGlow = cfg.trajectoryGlow;
                        input.trajectoryActive = true;
                        input.trajectoryHitBlock = trajSnap.hitBlock;
                        input.trajectoryImpact = trajSnap.impact;
                    }
                }
                if (cfg.murderMystery) {
                    { LockGuard lk(g_modernMurderMutex); murderSnap = g_modernMurder; }
                    input.murderTags = &murderSnap;
                }
                if (cfg.breakProgress) {
                    { LockGuard lk(g_modernBreaksMutex); breakSnap = g_modernBreaks; }
                    input.breakTags = &breakSnap;
                }
                aoko::ui::DrawBetaOverlays(fg, ImGui::GetBackgroundDrawList(), vw, vh,
                                           BuildOverlayUiTheme(overlayTheme), input, project);
            }

            bool renderGtbHelper = TRACE261_IF("renderGtbHelper",
                (!screenCoversWorld && cfg.gtbHelper));
            bool renderModuleList = TRACE261_IF("renderModuleList",
                (!screenCoversWorld && cfg.showModuleList));
            if (renderGtbHelper || renderModuleList) {
                std::string cpsTag;
                if (cfg.armed) cpsTag = aoko::ui::CpsTag(cfg.minCPS, cfg.maxCPS);

                static thread_local std::vector<aoko::ui::ModuleEntryState> mods;
                aoko::ui::ModuleListBridgeFlags listFlags;
                listFlags.closestPlayer = cfg.closestPlayer;
                listFlags.jitter = cfg.jitter;
                listFlags.reachMax = cfg.reachMax;
                listFlags.includeModernOnly = true;
                listFlags.triggerbot = cfg.triggerbot;
                listFlags.autoMace = cfg.autoMaceEnabled;
                listFlags.autoCrystal = cfg.autoCrystalEnabled;
                listFlags.anchorAura = cfg.anchorAuraEnabled;
                listFlags.autoTotem = cfg.autoTotemEnabled;
                listFlags.baseFinderCount = (int)g_baseFinder121.siteCount;
                aoko::ui::BuildSharedModuleEntries(cfg, cpsTag.c_str(), listFlags, mods);

                aoko::ui::Theme uiTheme = BuildOverlayUiTheme(overlayTheme);
                aoko::ui::HudFrameInput frame;
                frame.renderModuleList = renderModuleList;
                frame.renderGtb = renderGtbHelper;
                frame.moduleListGatesGtb = false;
                frame.order = aoko::ui::kGtbThenModuleList;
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
                    g_moduleListBaseWidth121 = result.baseWidth;
                    g_moduleListBaseHeight121 = result.baseHeight;
                }
            }

}

// ── Renderer-neutral ImGui init ──────────────────────────────────────────────
// Creates the ImGui context, loads the (DPI-aware) font atlas, and initializes the
// Win32 platform backend. Performs NO OpenGL/Vulkan calls, so it is safe to run on
// either present path. Idempotent: returns true once the context/platform is ready.
// 'forOpenGL' selects the Win32 init variant (the OpenGL path uses the *ForOpenGL flavor
// for viewport/context bookkeeping; the Vulkan path uses the plain init).
static bool EnsureImGuiContextNeutral(HWND hwnd, bool forOpenGL) {
    if (g_imguiPhase1Done) return true;
    if (!hwnd) return false;

    g_hwnd = hwnd;

    ImGui::CreateContext();
    aoko::ui::ConfigureOverlayImGuiFontAndStyle(
        g_hwnd, GetBridgeDir(), true, false,
        [](const std::string& msg) { Log(msg); });

    if (forOpenGL) ImGui_ImplWin32_InitForOpenGL(g_hwnd);
    else           ImGui_ImplWin32_Init(g_hwnd);

    g_imguiPhase1Done = true;
    Log(std::string("ImGui context + Win32 platform initialized (neutral, ") +
        (forOpenGL ? "OpenGL" : "Vulkan") + " variant).");
    return true;
}

bool Bridge_OverlayRenderingDisabled() {
    static const bool disabled = []() {
        char value[16] = {};
        DWORD n = GetEnvironmentVariableA("AOKO_BRIDGE261_NO_OVERLAY", value, sizeof(value));
        return n > 0 && value[0] != '0';
    }();
    return disabled;
}

// Renderer-neutral seams consumed by the Vulkan backend (render_backend.cpp).
bool Bridge_EnsureImGuiPlatform(HWND hwnd) {
    return EnsureImGuiContextNeutral(hwnd, /*forOpenGL=*/false);
}

// Build one overlay frame. MUST be called after the active renderer backend's NewFrame().
// Runs platform NewFrame + ImGui::NewFrame + game-state update + panel draw + ImGui::Render().
// Returns the finalized draw data, or nullptr when the frame should be skipped.
ImDrawData* Bridge_BuildOverlayDrawData(int winW, int winH) {
    if (Bridge_OverlayRenderingDisabled()) return nullptr;
    if (!g_imguiPhase1Done) return nullptr;
    if (IsWorldTransitionActive()) return nullptr;

    StartBackgroundThreadsIfNeeded();
    UpdateRealGuiState();

    PublishOverlayViewport121(winW, winH);
    ImGui_ImplWin32_NewFrame();
    ImGuiIO& io = ImGui::GetIO();
    // The renderer's target extent is authoritative. On Linux/Vulkan the platform
    // backend's window query can lag or read a non-pixel size; a zero/small
    // DisplaySize would silently drop every ImGui draw call.
    if (winW > 1 && winH > 1) io.DisplaySize = ImVec2((float)winW, (float)winH);
    ImGui::NewFrame();
    UpdateHudEditor(winW, winH);

    int w = (int)io.DisplaySize.x;
    int h = (int)io.DisplaySize.y;

    Config cfg;
    lc::HudLayout hudLayout;
    {
        LockGuard hudLock(g_hudEditorMutex);
        LockGuard lk(g_configMutex);
        cfg = g_config;
        hudLayout = g_hudLayout;
    }
    OverlayTheme overlayTheme = ResolveOverlayTheme(cfg.guiTheme);
    bool inWorld = false;
    { LockGuard lk(g_jniStateMtx); inWorld = g_jniInWorld; }
    RenderOverlayPanels(inWorld, cfg, overlayTheme, hudLayout, w, h);
    if (inWorld && !IsWorldTransitionActive()) {
        RenderMascots121(winW, winH, cfg, overlayTheme, hudLayout);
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
            const aoko::ui::Theme notifTheme = BuildOverlayUiTheme(overlayTheme);
            aoko::ui::DrawNotifications(ImGui::GetForegroundDrawList(), notifTheme, w, h, notifToasts);
        }
    }

    ImGui::Render();
    ImDrawData* out = ImGui::GetDrawData();
    {
        static bool s_diagNonZero = false, s_diagZero = false;
        const bool hasVerts = out && out->TotalVtxCount > 0;
        if ((hasVerts && !s_diagNonZero) || (!hasVerts && !s_diagZero)) {
            if (hasVerts) s_diagNonZero = true; else s_diagZero = true;
            Log(std::string("Overlay draw data: window=") + std::to_string(winW) + "x" + std::to_string(winH)
                + " display=" + std::to_string((int)io.DisplaySize.x) + "x" + std::to_string((int)io.DisplaySize.y)
                + " inWorld=" + (inWorld ? "1" : "0")
                + " showModuleList=" + (cfg.showModuleList ? "1" : "0")
                + " vtx=" + std::to_string(out ? out->TotalVtxCount : 0)
                + " idx=" + std::to_string(out ? out->TotalIdxCount : 0));
        }
    }
    if (io.DisplaySize.x <= 1.0f || io.DisplaySize.y <= 1.0f) return nullptr;
    return out;
}

void Bridge_BeginOverlayImGuiFrame(int winW, int winH) {
    if (Bridge_OverlayRenderingDisabled()) return;
    PublishOverlayViewport121(winW, winH);
    ImGui_ImplOpenGL3_NewFrame();
    ImGui_ImplWin32_NewFrame();
    ImGui::NewFrame();
    UpdateHudEditor(winW, winH);
}

void Bridge_EndOverlayImGuiFrame_OpenGL() {
    ImGui::Render();
    ImGuiIO& io = ImGui::GetIO();
    if (io.DisplaySize.x > 1.0f && io.DisplaySize.y > 1.0f) {
        ImGui_ImplOpenGL3_RenderDrawData(ImGui::GetDrawData());
    }
    glFlush();
}

// The former Vulkan aux-OpenGL overlay path (Bridge_EndOverlayImGuiFrame_VulkanAuxGL,
// FindGlfwGameWindowForOverlay, Bridge_RenderVulkanOverlayFrame) has been removed. Vulkan
// sessions now render through the real Vulkan ImGui backend in render_backend.cpp, which
// composites into the game's own swapchain images (no secondary GL context / no GL-over-
// Vulkan race).

// ===================== HOOKED SwapBuffers =====================
// Frame counter: skip first few frames after GL backend init to let driver stabilize.
// Two-phase init: phase 1 = ImGui context + Win32 (no GL), phase 2 = GL backend (deferred).

BOOL WINAPI hwglSwapBuffers(HDC hDc) {
    ModernRenderCallbackLease renderLease;
    if (!renderLease.Active()) return o_wglSwapBuffers(hDc);
    if (Bridge_OverlayRenderingDisabled()) {
        static bool logged = false;
        if (!logged) {
            logged = true;
            Log("AOKO_BRIDGE261_NO_OVERLAY set; overlay rendering disabled.");
        }
        // The overlay is off, so nothing below runs - but the viewport the state
        // line publishes is this window, and the panel is the only place it comes
        // from. Without this the published viewport stays at the 1920x1080 fallback
        // and aim assist projects into the wrong space for the whole session.
        if (hDc) {
            HWND viewportWindow = WindowFromDC(hDc);
            if (viewportWindow && IsWindow(viewportWindow)) g_hwnd = viewportWindow;
        }
        return o_wglSwapBuffers(hDc);
    }
    TRACE261_PATH("enter");
    bool hasHdc = TRACE261_IF("hasHdc", hDc != nullptr);
    if (!hasHdc) return o_wglSwapBuffers(hDc);

    // If there is no current GL context, do not touch OpenGL/ImGui.
    HGLRC currentRc = wglGetCurrentContext();
    bool hasCurrentGlrc = TRACE261_IF("hasCurrentGlrc", currentRc != nullptr);
    if (!hasCurrentGlrc) {
        static bool s_loggedNoGlrc = false;
        if (!s_loggedNoGlrc) { s_loggedNoGlrc = true; Log("wglSwapBuffers: no current GLRC (Vulkan or not yet bound); skipping overlay init."); }
        return o_wglSwapBuffers(hDc);
    }

    HWND window = WindowFromDC(hDc);
    bool hasWindow = TRACE261_IF("windowValid", (window && IsWindow(window)));
    if (!hasWindow) return o_wglSwapBuffers(hDc);

    // Only run on the main game window. Minecraft <= 26.2 uses a GLFW window ("GLFW30");
    // 26.3+ uses SDL3 ("SDL_app"). Unknown classes fall back to a process-based lookup.
    char cls[256] = {};
    bool classReadOk = TRACE261_IF("windowClassRead", GetClassNameA(window, cls, sizeof(cls)-1) != 0);
    if (!classReadOk)
        return o_wglSwapBuffers(hDc);
    bool isGameWindow = TRACE261_IF("isGameWindow", RenderBackend_IsGameWindow(window));
    if (!isGameWindow) {
        static bool s_loggedNonGameWindow = false;
        if (!s_loggedNonGameWindow) { s_loggedNonGameWindow = true; Log(std::string("wglSwapBuffers: non-game window class '") + cls + "'; skipping overlay."); }
        return o_wglSwapBuffers(hDc);
    }

    // Backend arbitration: if the Vulkan present path already owns this session, never run
    // the OpenGL overlay (avoids two backends fighting over one ImGui context). Otherwise
    // claim OpenGL now so the Vulkan present hook bails from its very first frame.
    if (RenderBackend_GetActiveKind() == GfxBackendKind::Vulkan) {
        static bool s_loggedVkActive = false;
        if (!s_loggedVkActive) { s_loggedVkActive = true; Log("wglSwapBuffers: Vulkan backend owns the session; OpenGL overlay disabled."); }
        return o_wglSwapBuffers(hDc);
    }
    if (!RenderBackend_NotifyOpenGlFrame(window)) return o_wglSwapBuffers(hDc);

    // ── Phase 1: ImGui context + Win32 backend (NO OpenGL calls at all) ──
    // Runs on the very first GLFW swap call.  We must not touch GL here so the
    // NVIDIA driver's internal swap-chain state is completely undisturbed.
    if (!g_imguiPhase1Done) {
        TRACE261_PATH("imgui-phase1-init");
        g_imguiGlrc = currentRc;
        EnsureImGuiContextNeutral(window, /*forOpenGL=*/true);
        g_imguiWarmupFrames = 3; // let 3 clean frames pass before touching GL
        Log("ImGui phase-1 done (context + Win32). GL backend deferred.");
        return o_wglSwapBuffers(hDc);
    }

    // Warmup: let clean frames pass between phases / after GL init.
    if (g_imguiWarmupFrames > 0) {
        TRACE261_PATH("imgui-warmup-frame-skip");
        g_imguiWarmupFrames--;
        return o_wglSwapBuffers(hDc);
    }

    // If the GL context was recreated, defer a safe OpenGL backend reset.
    // Do NOT shutdown/reinit immediately: doing glDelete* on stale IDs in a different
    // context can corrupt Minecraft/Lunar rendering and may trigger nvoglv64.dll crashes.
    if (g_imguiInitialized && g_imguiGlBackendReady && g_imguiGlrc && currentRc != g_imguiGlrc) {
        TRACE261_PATH("imgui-glrc-changed-schedule-reset");
        Log("OpenGL context changed; scheduling ImGui OpenGL backend reset.");
        g_imguiPendingBackendReset = true;
        g_imguiPendingGlrc = currentRc;
        g_imguiWarmupFrames = 3;
        return o_wglSwapBuffers(hDc);
    }

    // Execute the pending reset on a clean frame, then defer actual Init to a later frame.
    if (g_imguiPendingBackendReset) {
        TRACE261_PATH("imgui-execute-deferred-reset");
        Log("ImGui: executing deferred OpenGL backend shutdown (skip GL deletes)");
        ImGui_ImplOpenGL3_SetSkipGLDeletes(true);
        ImGui_ImplOpenGL3_Shutdown();
        ImGui_ImplOpenGL3_SetSkipGLDeletes(false);

        g_imguiGlBackendReady = false;
        g_imguiInitialized = false;
        g_imguiGlrc = g_imguiPendingGlrc;
        g_imguiPendingBackendReset = false;
        g_imguiWarmupFrames = 3;
        return o_wglSwapBuffers(hDc);
    }

    // ── Phase 2: OpenGL 3.3 backend init (compiles shaders, uploads font atlas) ──
    // Runs on a SEPARATE frame well after phase 1.  We return immediately after
    // so the driver only sees our GL init work, with no rendering or ImGui draw
    // calls mixed in.
    if (!g_imguiInitialized) {
        TRACE261_PATH("imgui-phase2-init");
        static bool glModernLoadedLogged = false;
        if (!glModernLoadedLogged) {
            bool ok = LoadModernOpenGL();
            Log(std::string("Modern OpenGL loader: ") + (ok ? "ok" : "FAILED"));
            glModernLoadedLogged = true;
        }

        // ImGui init can touch GL bindings. Backup/restore the critical state so we don't
        // leave Minecraft/Lunar in a weird state for the next frame.
        GLint last_program = 0;
        GLint last_active_texture = 0;
        GLint last_texture_2d = 0;
        GLint last_array_buffer = 0;
        GLint last_element_array_buffer = 0;
        GLint last_vertex_array = 0;
    #ifdef GL_PIXEL_UNPACK_BUFFER_BINDING
        GLint last_pixel_unpack_buffer = 0;
    #endif

        glGetIntegerv(GL_CURRENT_PROGRAM, &last_program);
        glGetIntegerv(GL_ACTIVE_TEXTURE, &last_active_texture);
        glGetIntegerv(GL_TEXTURE_BINDING_2D, &last_texture_2d);
        glGetIntegerv(GL_ARRAY_BUFFER_BINDING, &last_array_buffer);
        glGetIntegerv(GL_ELEMENT_ARRAY_BUFFER_BINDING, &last_element_array_buffer);
    #ifdef GL_VERTEX_ARRAY_BINDING
        glGetIntegerv(GL_VERTEX_ARRAY_BINDING, &last_vertex_array);
    #endif
    #ifdef GL_PIXEL_UNPACK_BUFFER_BINDING
        glGetIntegerv(GL_PIXEL_UNPACK_BUFFER_BINDING, &last_pixel_unpack_buffer);
    #endif

        ImGui_ImplOpenGL3_Init("#version 330 core");

        if (glUseProgram_)
            glUseProgram_((GLuint)last_program);
        if (glActiveTexture_)
            glActiveTexture_((GLenum)last_active_texture);
        glBindTexture(GL_TEXTURE_2D, (GLuint)last_texture_2d);
        if (glBindBuffer_) {
            glBindBuffer_(GL_ARRAY_BUFFER, (GLuint)last_array_buffer);
            glBindBuffer_(GL_ELEMENT_ARRAY_BUFFER, (GLuint)last_element_array_buffer);
        }
    #ifdef GL_VERTEX_ARRAY_BINDING
        if (glBindVertexArray_)
            glBindVertexArray_((GLuint)last_vertex_array);
    #endif
    #ifdef GL_PIXEL_UNPACK_BUFFER_BINDING
        if (glBindBuffer_)
            glBindBuffer_(GL_PIXEL_UNPACK_BUFFER, (GLuint)last_pixel_unpack_buffer);
    #endif

        g_imguiGlBackendReady = true;
        g_imguiInitialized = true;
        g_imguiGlrc = currentRc;
        g_imguiWarmupFrames = 3; // 3 more clean frames before rendering
        Log("ImGui phase-2 done (OpenGL 3.3 core GL backend). Ready to render.");
        return o_wglSwapBuffers(hDc);
    }

    // JNI game state (screen name, holdingBlock etc.) is updated by the background thread.
    // Start chest scan background thread once as soon as the JVM is available.
    StartBackgroundThreadsIfNeeded();

    // During world/server transitions, skip all ImGui/GL overlay work. Chunk maps and GL
    // contexts are unstable here; drawing overlays caused nvoglv64 access violations.
    if (IsWorldTransitionActive()) {
        return o_wglSwapBuffers(hDc);
    }

    // Update closest player / nametags modules — MOVED to background thread (ChestScanThreadProc).
    // Calling CallObjectMethod on the render thread causes nvoglv64.dll crashes (see 1.21_MAPPINGS.md).

    // Update inventory detection
    UpdateRealGuiState();

    int winW = (int)ImGui::GetIO().DisplaySize.x;
    int winH = (int)ImGui::GetIO().DisplaySize.y;
    Bridge_BeginOverlayImGuiFrame(winW, winH);

    {
        Config cfg;
        lc::HudLayout hudLayout;
        {
            LockGuard hudLock(g_hudEditorMutex);
            LockGuard lk(g_configMutex);
            cfg = g_config;
            hudLayout = g_hudLayout;
        }
        OverlayTheme overlayTheme = ResolveOverlayTheme(cfg.guiTheme);
        bool inWorld = false;
        { LockGuard lk(g_jniStateMtx); inWorld = g_jniInWorld; }

        static bool s_overlayDiagLogged = false;
        if (!s_overlayDiagLogged) {
            s_overlayDiagLogged = true;
            Log(std::string("Overlay render check: inWorld=") + (inWorld ? "true" : "false") +
                " showModuleList=" + (cfg.showModuleList ? "true" : "false"));
        }

        RenderOverlayPanels(inWorld, cfg, overlayTheme, hudLayout, winW, winH);
        if (inWorld && !IsWorldTransitionActive()) {
            RenderMascots121(winW, winH, cfg, overlayTheme, hudLayout);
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
                const aoko::ui::Theme notifTheme = BuildOverlayUiTheme(overlayTheme);
                aoko::ui::DrawNotifications(ImGui::GetForegroundDrawList(), notifTheme, winW, winH, notifToasts);
            }
        }
        if (!inWorld) {
            TRACE261_PATH("overlay-render-skipped");
        }
    }

    Bridge_EndOverlayImGuiFrame_OpenGL();

    return o_wglSwapBuffers(hDc);
}

// ===================== MAIN THREAD =====================
DWORD WINAPI MainThread(LPVOID) {
    TRACE261_PATH("enter");
#ifdef _WIN32
    // Request 1 ms Windows timer resolution dynamically so FastPollThread's
    // Sleep(5) updates g_bgCamState near 200 Hz instead of the default ~64 Hz.
    {
        typedef unsigned int (WINAPI *TimePeriodFn)(unsigned int);
        static bool s_timerRequested = false;
        if (!s_timerRequested) {
            if (HMODULE winmm = LoadLibraryA("winmm.dll")) {
                TimePeriodFn beginPeriod = reinterpret_cast<TimePeriodFn>(
                    GetProcAddress(winmm, "timeBeginPeriod"));
                if (beginPeriod && beginPeriod(1) == 0) {
                    s_timerRequested = true;
                }
            }
        }
    }
#endif
    g_bridgeContext.configureLog(g_logPath.c_str(), "");
    Log("=== modern bridge loaded ===");

#ifdef _WIN32
    // Wait for JVM
    HMODULE hJvm = nullptr;
    for (int i = 0; i < 60 && !hJvm; i++) {
        hJvm = GetModuleHandleA("jvm.dll");
        if (!hJvm) Sleep(500);
    }
    TRACE261_BRANCH("jvmModuleFound", hJvm != nullptr);
    if (!hJvm) { Log("ERROR: jvm.dll not found."); return 0; }

    typedef jint (JNICALL* FnGetVMs)(JavaVM**, jsize, jsize*);
    FnGetVMs fn = (FnGetVMs)GetProcAddress(hJvm, "JNI_GetCreatedJavaVMs");
    TRACE261_BRANCH("jniGetCreatedVmsFound", fn != nullptr);
    if (!fn) { Log("ERROR: JNI_GetCreatedJavaVMs not found."); return 0; }

    JavaVM* jvm = nullptr; jsize cnt = 0;
    for (int i = 0; i < 10; i++) {
        fn(&jvm, 1, &cnt);
        if (jvm && cnt > 0) break;
        Sleep(1000);
    }
    TRACE261_BRANCH("jvmInstanceFound", (jvm && cnt > 0));
    if (!jvm || cnt == 0) { Log("ERROR: No JVM."); return 0; }
    g_jvm = jvm;
    Log("JVM found.");

    // Install MinHook
    if (MH_Initialize() != MH_OK) { Log("ERROR: MinHook init failed."); return 0; }

    // Hook wglSwapBuffers (for ImGui rendering)
    HMODULE hOgl = GetModuleHandleA("opengl32.dll");
    void* pSwap = hOgl ? (void*)GetProcAddress(hOgl, "wglSwapBuffers") : nullptr;
    TRACE261_BRANCH("swapBuffersSymbolFound", pSwap != nullptr);
    const bool glReady = pSwap &&
        MH_CreateHook(pSwap, (void*)hwglSwapBuffers, (void**)&o_wglSwapBuffers) == MH_OK &&
        MH_EnableHook(pSwap) == MH_OK;
    Log(glReady ? "wglSwapBuffers hooked." : "OpenGL hook unavailable.");
    RenderBackend_SetLogFn([](const char* msg) { Log(msg); });
    const bool vkReady = RenderBackend_InitHooks();
    Log(vkReady ? "Vulkan present-path hooks armed." : "Vulkan present-path hooks unavailable or disabled.");
    if (!glReady && !vkReady) { Log("ERROR: No render hooks available."); return 0; }

    // ---- Load GLFW function pointers (no hook needed; just direct calls) ----
    // Minecraft 26.3+ ships SDL3 instead of GLFW; detect it up front so we do not wait
    // 15 seconds for a glfw.dll that will never load.
    for (int attempt = 0; attempt < 30; attempt++) {
        if (!GetModuleHandleA("glfw.dll") && !GetModuleHandleA("glfw64.dll") &&
            ProcessHasModuleContaining("sdl3")) {
            g_sdlInputBackend = true;
            Log("SDL3 input backend detected (Minecraft 26.3+): GLFW is not used. "
                "Bound-key reads map SDL scancodes to Windows virtual keys; cursor state uses the OS cursor.");
            goto glfw_done;
        }
        const char* names[] = { "glfw.dll", "glfw64.dll", nullptr };
        for (int i = 0; names[i]; i++) {
            HMODULE hGlfw = GetModuleHandleA(names[i]);
            if (!hGlfw) continue;
            glfwGetCurrentContext_fn = (PFN_glfwGetCurrentContext)GetProcAddress(hGlfw, "glfwGetCurrentContext");
            glfwSetInputMode_fn      = (PFN_glfwSetInputMode)     GetProcAddress(hGlfw, "glfwSetInputMode");
            glfwGetInputMode_fn      = (PFN_glfwGetInputMode)     GetProcAddress(hGlfw, "glfwGetInputMode");
            glfwGetKey_fn            = (PFN_glfwGetKey)           GetProcAddress(hGlfw, "glfwGetKey");
            if (glfwGetCurrentContext_fn && glfwSetInputMode_fn) {
                Log("GLFW function pointers loaded from: " + std::string(names[i]));
                goto glfw_done;
            }
        }
        Sleep(500);
    }
    Log("WARNING: GLFW not found. Cursor control will use fallback.");
glfw_done:;

#else
    if (!g_jvm) g_jvm = FindLinuxJvm([](const char* msg) { Log(msg); });
    if (!g_jvm) { Log("ERROR: No JVM found on Linux."); return 0; }
    Log("JVM found.");

    const bool frameReady = InstallLinuxFrameHooks([](const char* msg) { Log(msg); });
    LinuxSetRightClickHandler(QueueHostRightClick121);
    RenderBackend_SetLogFn([](const char* msg) { Log(msg); });
    const bool vkReady = RenderBackend_InitHooks();
    Log(frameReady ? "Linux frame hooks installed." : "Linux frame hooks pending (libraries not yet loaded).");
    Log(vkReady ? "Vulkan present-path hooks armed." : "Vulkan present-path hooks unavailable or disabled.");

    for (int attempt = 0; attempt < 8; ++attempt) {
        if (LinuxIsSdlBackend()) {
            g_sdlInputBackend = true;
            Log("SDL3 input backend detected on Linux.");
            break;
        }
        glfwGetCurrentContext_fn = (PFN_glfwGetCurrentContext)LinuxGetGlfwSymbol("glfwGetCurrentContext");
        glfwSetInputMode_fn      = (PFN_glfwSetInputMode)     LinuxGetGlfwSymbol("glfwSetInputMode");
        glfwGetInputMode_fn      = (PFN_glfwGetInputMode)     LinuxGetGlfwSymbol("glfwGetInputMode");
        glfwGetKey_fn            = (PFN_glfwGetKey)           LinuxGetGlfwSymbol("glfwGetKey");
        if (glfwGetCurrentContext_fn && glfwSetInputMode_fn) {
            Log("GLFW function pointers loaded on Linux.");
            break;
        }
        Sleep(100);
    }
    if (!glfwGetCurrentContext_fn && !g_sdlInputBackend) {
        g_sdlInputBackend = true;
        Log("Using Linux frame-snapshot key/cursor state fallback.");
    }
#endif
    // ---- JNI Discovery (JVMTI class scan, like 1.8.9 bridge) ----
    // Run on this thread which we attach to the JVM.
#ifdef _WIN32
    // Wait a bit for Minecraft to finish initializing.
    Sleep(5000);
#endif
    {
        // Attach through JniEnv so the thread's env cache is owned by the same helper
        // that detaches. This block used to attach and detach raw: the JVMTI install
        // below reaches JniEnv::Get() (RefreshNickHiderJvmtiTargets) and cached that
        // env, the raw DetachCurrentThread then freed it, and the socket thread's
        // first account/server command dereferenced the freed JNI function table.
        JNIEnv* denv = JniEnv::AttachThisThread(g_jvm, "AokoBridge261");
        if (denv) {
            lc::InstallNickHiderJvmti(g_jvm, lc::NickHiderJvmtiGeneration::Modern121, Log);
            anti_debuff_jvmti::Install(g_jvm, Log);
            freecam_jvmti::Install(g_jvm, freecam_jvmti::Generation::Modern121, Log);
            lc::render_frame::Install(g_jvm, lc::render_frame::Generation::Auto, Log);
            ka_premotion::Install(g_jvm, Log);
            ka_premotion::SetAttackHandler(KillAuraPremotionAttackHandler121);
            ka_premotion::SetAttackGate(KillAuraPremotionTickGate);
            // Retry discovery a few times (MC may not be fully loaded yet)
            for (int attempt = 0; attempt < 5; attempt++) {
                {
                    LockGuard remapGuard(g_jniRemapMtx);
                    if (DiscoverJniMappings(denv)) {
                        StartBackgroundThreadsIfNeeded();
                        break;
                    }
                }
                Log("Discovery attempt " + std::to_string(attempt+1) + " failed, retrying in 3s...");
                Sleep(3000);
            }
        }
        JniEnv::DetachThisThread(g_jvm);
    }

    // TCP Server
    lc::transport::LoopbackServer server(&g_serverSocket, &g_clientSocket);
    if (server.Open(Log)) {
        Log("TCP server listening on 127.0.0.1:25590.");
    }

#ifdef _WIN32
    setlocale(LC_NUMERIC, "C");
#else
    // Keep the game process locale intact when writing JSON from this worker.
    static locale_t numericLocale = newlocale(LC_NUMERIC_MASK, "C", nullptr);
    if (numericLocale) uselocale(numericLocale);
#endif

    while (IsBridgeRunning121()) {
        SOCKET cli = server.AcceptClient();
        TRACE261_BRANCH("clientAccepted", cli != INVALID_SOCKET);
        if (cli == INVALID_SOCKET) { Sleep(100); continue; }
        {
            LockGuard lk(g_configMutex);
            // State-patch support is negotiated by the current loader config;
            // never carry an opt-in from a previous TCP client into a new one.
            g_config.supportsStatePatches = false;
        }
        Log("C# Loader connected.");
        g_lastActionState.Reset();
        ClearPendingSlotClicks121();
        AccountCommandRouter::ClearReplies();
        u_long nb = 1; ioctlsocket(cli, FIONBIO, &nb);

        lc::transport::ConnectionFramer framer(4096);
        lc::transport::CapabilitySender capabilitySender;
        bool capabilitiesSent = false;
        bool capabilitiesAttempted = false;
        DWORD lastFullStateMs = 0;
        while (IsBridgeRunning121()) {
            unsigned int stateIntervalMs = lc::kModernStateNormalIntervalMs;
            bool fastState = false;
            bool includeFastEntities = false;
            int aimArea = 0;
            bool sendFullState = true;
            {
                LockGuard lk(g_configMutex);
                fastState = g_config.supportsStatePatches && lc::ModernStateNeedsFast(
                    g_config.clicking,
                    g_config.aimAssist,
                    g_config.triggerbot,
                    g_config.pixelPartyAutoLook,
                    g_config.pixelPartyAutoWalk,
                    g_config.hudEditor);
                aimArea = g_config.aimAssist ? g_config.aimAssistArea : 0;
                includeFastEntities = g_config.aimAssist || g_config.triggerbot;
                stateIntervalMs = fastState
                    ? lc::kModernStateFastIntervalMs
                    : lc::kModernStateNormalIntervalMs;
            }
            const DWORD stateNowMs = GetTickCount();
            sendFullState = lc::ModernFullStateDue(stateNowMs, lastFullStateMs, fastState);
            if (sendFullState) lastFullStateMs = stateNowMs;
            TRACE261_PATH("client-loop-iteration");
            if (!capabilitiesSent) {
                const int capabilitiesResult = capabilitySender.TrySend(
                    cli, lc::ModernCapabilitiesJson(), !capabilitiesAttempted, Log);
                capabilitiesSent = capabilitiesResult > 0;
                capabilitiesAttempted = true;
                TRACE261_BRANCH("capabilitiesSent", capabilitiesSent);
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

            // Send state
            {
                const unsigned long long statePublishPerfStarted =
                    lc::NativePerfDiagnosticsShared().Enabled() ? lc::NativePerfTimestamp() : 0;
                std::string sn;
                std::string actionBar;
                bool jniGui;
                bool inWorld;
                bool lookBlock;
                bool lookEntity;
                bool lookEntityLatched;
                int lookEntityHurtTime = 0;
                std::string moduleStatusJson;
                bool breakBlock;
                bool holdBlock;
                float attackCooldown;
                float attackCooldownPerTick;
                float fallDistance = 0.0f;
                bool onGround = true;
                float healthVal = 20.0f;
                std::string killAuraUnavailableReason;
                bool killAuraHasTarget = false;
                bool killAuraBlocking = false;
                bool blockInActive = false;
                std::string chestStealerStateJson;
                std::string refillStateJson;
                unsigned long long stateMs;
                { LockGuard lk(g_jniStateMtx);
                    sn = g_jniScreenName;
                    if (sendFullState) actionBar = g_jniActionBar;
                    jniGui = g_jniGuiOpen;
                    inWorld = g_jniInWorld;
                    lookBlock = g_jniLookingAtBlock;
                    lookEntity = g_jniLookingAtEntity;
                    lookEntityLatched = g_jniLookingAtEntityLatched;
                    lookEntityHurtTime = g_jniLookingAtEntityHurtTime;
                    breakBlock = g_jniBreakingBlock;
                    holdBlock = g_jniHoldingBlock;
                    healthVal = g_jniHealth;
                    attackCooldown = g_jniAttackCooldown;
                    attackCooldownPerTick = g_jniAttackCooldownPerTick;
                    fallDistance = g_jniFallDistance;
                    onGround = g_jniOnGround;
                    if (sendFullState) {
                        killAuraUnavailableReason = g_jniKillAuraUnavailableReason;
                    }
                    if (sendFullState || jniGui) {
                        chestStealerStateJson = g_jniChestStealerStateJson;
                        refillStateJson = g_jniRefillStateJson;
                    }
                    stateMs = g_jniStateMs;
                }
                { LockGuard lk(g_killAuraRenderMutex_121);
                    killAuraHasTarget = g_killAuraRenderSnapshot_121.hasTarget;
                    killAuraBlocking = g_killAuraRenderSnapshot_121.blocking;
                }
                blockInActive = g_blockInModule.active();

                // guiOpen follows real Minecraft screens; ChatScreen is treated as non-blocking for gameplay modules.
                bool anyGui = (jniGui && !ScreenChainContainsClass121(sn, "ChatScreen"));
                TRACE261_BRANCH("stateAnyGui", anyGui);

                const bool includeEntities = sendFullState || includeFastEntities;
                static const std::vector<PlayerData121> kEmptyStatePlayers121;
                std::shared_ptr<const std::vector<PlayerData121>> playersPtr;
                if (includeEntities) playersPtr = g_playerSnapSlot121.load();
                const std::vector<PlayerData121>& players = playersPtr ? *playersPtr : kEmptyStatePlayers121;

                BgCamState camState;
                lc::RenderFrameSnapshot stateRfSnap;
                const uint64_t stateRfEpoch = g_renderWorldEpoch121.load(std::memory_order_acquire);
                const bool hasStateRf = lc::render_frame::ReadLatest(stateRfSnap) &&
                    (stateRfSnap.worldId == 0 || stateRfSnap.worldId == stateRfEpoch);
                if (hasStateRf) {
                    camState.camX = stateRfSnap.camX;
                    camState.camY = stateRfSnap.camY;
                    camState.camZ = stateRfSnap.camZ;
                    camState.yaw = stateRfSnap.yaw;
                    camState.pitch = stateRfSnap.pitch;
                    camState.fov = stateRfSnap.fov > 1.0f ? stateRfSnap.fov : 70.0f;
                    camState.camFound = true;
                    if (lc::FrameHasMatrix(stateRfSnap.flags)) {
                        std::memset(camState.view.m, 0, sizeof(camState.view.m));
                        camState.view.m[0] = camState.view.m[5] = camState.view.m[10] = camState.view.m[15] = 1.0f;
                        std::memcpy(camState.proj.m, stateRfSnap.viewProj, sizeof(camState.proj.m));
                        camState.matsOk = true;
                    }
                } else {
                    LockGuard lk(g_bgCamMutex);
                    camState = g_bgCamState;
                }

                int winW = 1920, winH = 1080;
                if (g_hwnd && IsWindow(g_hwnd)) {
                    RECT rc{};
                    if (GetClientRect(g_hwnd, &rc)) {
                        winW = (std::max)(1, (int)(rc.right - rc.left));
                        winH = (std::max)(1, (int)(rc.bottom - rc.top));
                    }
                }

                lc::transport::JsonObjectWriter state;
#ifdef __linux__
                WriteLinuxWindow(state);
#endif
                state.Raw("type", "\"state\"");
                if (fastState) state.Bool("partial", true);
                state.Bool("inWorld", inWorld);
                state.Bool("guiOpen", anyGui);
                if (sendFullState) {
                    state.String("screenName", sn);
                    state.String("actionBar", actionBar);
                    char healthBuf[32];
                    snprintf(healthBuf, sizeof(healthBuf), "%.1f",
                             lc::JsonFiniteNumber(healthVal, 20.0));
                    state.Raw("health", healthBuf);
                    char posBuf[32];
                    snprintf(posBuf, sizeof(posBuf), "%.3f",
                             lc::JsonFiniteNumber(camState.camX, 0.0));
                    state.Raw("posX", posBuf);
                    snprintf(posBuf, sizeof(posBuf), "%.3f",
                             lc::JsonFiniteNumber(camState.camY, 0.0));
                    state.Raw("posY", posBuf);
                    snprintf(posBuf, sizeof(posBuf), "%.3f",
                             lc::JsonFiniteNumber(camState.camZ, 0.0));
                    state.Raw("posZ", posBuf);
                    snprintf(posBuf, sizeof(posBuf), "%.2f",
                             lc::JsonFiniteNumber(camState.pitch, 0.0));
                    state.Raw("pitch", posBuf);
                    // A camera frame that has not been polled yet holds zeroes, and a
                    // world change clears it again: a zero FOV is not a usable FOV, so
                    // publish the game default until the real one arrives.
                    const double publishedFov = camState.fov > 0.0f
                        ? lc::JsonFiniteNumber(camState.fov, 70.0)
                        : 70.0;
                    char fovBuf[32];
                    snprintf(fovBuf, sizeof(fovBuf), "%.2f", publishedFov);
                    state.Raw("fov", fovBuf);
                    state.Int("viewportWidth", winW);
                    state.Int("viewportHeight", winH);
                }
                state.Bool("holdingBlock", holdBlock);
                state.Bool("lookingAtBlock", lookBlock);
                state.Bool("lookingAtEntity", lookEntity);
                state.Bool("lookingAtEntityLatched", lookEntityLatched);
                state.Int("lookingAtEntityHurtTime", lookEntityHurtTime);
                if (sendFullState) {
                    moduleStatusJson = ModuleStatusJson121();
                    state.Raw("moduleStatus", moduleStatusJson);
                }
                state.Bool("breakingBlock", breakBlock);
                state.UInt64("stateMs", stateMs);
                state.Bool("autoMaceSmashActive", lc::game::AutoMaceSmashActive121());
                char attackCooldownBuf[32];
                snprintf(attackCooldownBuf, sizeof(attackCooldownBuf), "%.3f",
                         lc::JsonFiniteNumber(attackCooldown, 1.0));
                state.Raw("attackCooldown", attackCooldownBuf);
                char attackCooldownPerTickBuf[32];
                snprintf(attackCooldownPerTickBuf, sizeof(attackCooldownPerTickBuf), "%.3f",
                         lc::JsonFiniteNumber(attackCooldownPerTick, 0.08));
                state.Raw("attackCooldownPerTick", attackCooldownPerTickBuf);
                // Triggerbot v2 crit window. Carried on both the full frame and
                // the fast patch, because the loop reads it every iteration and a
                // value that only lands with the full frame would gate attacks
                // against a state older than the 35 ms freshness window allows.
                char fallDistanceBuf[32];
                snprintf(fallDistanceBuf, sizeof(fallDistanceBuf), "%.3f",
                         lc::JsonFiniteNumber(fallDistance, 0.0));
                state.Raw("fallDistance", fallDistanceBuf);
                state.Bool("onGround", onGround);
                if (sendFullState) {
                    state.String("killAuraUnavailableReason", killAuraUnavailableReason);
                }
                state.Bool("killAuraHasTarget", killAuraHasTarget);
                state.Bool("killAuraBlocking", killAuraBlocking);
                state.Bool("blockInActive", blockInActive);
                state.Bool("clutchActive", g_clutchModule.active());
                state.RawMembers(g_lastActionState.LastActionJson());
                if (sendFullState || (!chestStealerStateJson.empty() && chestStealerStateJson != "null")) {
                    state.Raw("chestStealerState",
                              chestStealerStateJson.empty() ? "null" : chestStealerStateJson);
                }
                if (sendFullState || (!refillStateJson.empty() && refillStateJson != "null")) {
                    state.Raw("refillState",
                              refillStateJson.empty() ? "null" : refillStateJson);
                }

                bool ppFound = false;
                float ppYaw = 0.0f;
                float ppDist = -1.0f;
                { LockGuard lk(g_pixelPartyMutex);
                    ppFound = g_pixelPartySnap.targetFound;
                    ppYaw = g_pixelPartySnap.targetYaw;
                    ppDist = (float)g_pixelPartySnap.dist;
                }
                float ppYawDelta = 0.0f;
                if (ppFound && camState.camFound) {
                    ppYawDelta = ppYaw - camState.yaw;
                    while (ppYawDelta > 180.0f) ppYawDelta -= 360.0f;
                    while (ppYawDelta < -180.0f) ppYawDelta += 360.0f;
                }
                state.Bool("pixelPartyTargetFound", ppFound);
                char ppYawBuf[32];
                snprintf(ppYawBuf, sizeof(ppYawBuf), "%.2f", ppYaw);
                state.Raw("pixelPartyTargetYaw", ppYawBuf);
                char ppDistBuf[32];
                snprintf(ppDistBuf, sizeof(ppDistBuf), "%.2f", ppDist);
                state.Raw("pixelPartyTargetDist", ppDistBuf);
                char ppDeltaBuf[32];
                snprintf(ppDeltaBuf, sizeof(ppDeltaBuf), "%.2f", ppYawDelta);
                state.Raw("pixelPartyYawDelta", ppDeltaBuf);
                {
                    float sens = g_silentAuraMouseSens_121;
                    if (!std::isfinite(sens) || sens < 0.0f || sens > 1.0f) sens = 0.5f;
                    char sensBuf[32];
                    snprintf(sensBuf, sizeof(sensBuf), "%.4f", sens);
                    state.Raw("mouseSensitivity", sensBuf);
                }

                if (includeEntities) {
                    std::string entitiesJson = "[";
                    bool first = true;
                    LegoVec3 camPos = { camState.camX, camState.camY, camState.camZ };
                    int sentEntities = 0;
                    for (const auto& p : players) {
                        if (sentEntities >= 32) break; // Limit JSON size
                        double px = p.ex, py = p.ey, pz = p.ez;
                        if (hasStateRf && lc::FrameSource(stateRfSnap.flags) != lc::WorkerFallback && p.hasPrevPos) {
                            const double dx = p.ex - p.prevX, dy = p.ey - p.prevY, dz = p.ez - p.prevZ;
                            if (dx * dx + dy * dy + dz * dz <= 64.0) {
                                const double t = lc::ResolveInterpPartialTicks(
                                    true, lc::FrameHasTickId(stateRfSnap.flags),
                                    stateRfSnap.tickId, stateRfSnap.partialTicks,
                                    p.hasWorldTick, p.worldTick, 0u, 0u);
                                px = p.prevX + dx * t; py = p.prevY + dy * t; pz = p.prevZ + dz * t;
                            }
                        }
                        float sx = -1.0f, sy = -1.0f;
                        bool projected = !hasStateRf && (p.hasManagedScreenPoint || p.hasScreenPoint);
                        if (projected) {
                            sx = p.hasManagedScreenPoint ? p.managedScreenX : p.screenX;
                            sy = p.hasManagedScreenPoint ? p.managedScreenY : p.screenY;
                        }

                        bool canProject = TRACE261_IF("entityProjectionCamFound", camState.camFound);
                        float ax = p.aimX, ay = p.aimY;
                        bool hasAimPoint = !hasStateRf && p.hasAimPoint;
                        if ((!projected || (aimArea && !hasAimPoint && p.dist <= 12.0)) && canProject) {
                            auto projectPoint = [&](const LegoVec3& pos, float* outX, float* outY) -> bool {
                                bool useMatrices = TRACE261_IF("entityProjectionUseMatrices", camState.matsOk);
                                return useMatrices
                                    ? WorldToScreen(pos, camPos, camState.view, camState.proj, winW, winH, outX, outY)
                                    : WorldToScreen_Angles(pos, camPos, camState.yaw, camState.pitch, camState.fov, winW, winH, outX, outY);
                            };

                            // Aim-assist target point: closest projected point on player's body box.
                            auto projectAimBodyPoint = [&](double worldX, double worldY, double worldZ,
                                                           float* outX, float* outY) -> bool {
                                LegoVec3 bodyPoint = { worldX, worldY, worldZ };
                                return projectPoint(bodyPoint, outX, outY);
                            };
                            if (aimArea && !hasAimPoint && p.dist <= 12.0)
                                hasAimPoint = lc::aimassist::SelectClosestBodyPoint(px, py, pz,
                                    winW, winH, projectAimBodyPoint, &ax, &ay, aimArea);
                            if (!projected) {
                                float bestSx = -1.0f;
                                float bestSy = -1.0f;
                                bool bestFound = lc::aimassist::SelectClosestBodyPoint(
                                    px, py, pz, winW, winH, projectAimBodyPoint,
                                    &bestSx, &bestSy);

                                TRACE261_BRANCH("entityProjectionBodySampleHit", bestFound);
                                if (bestFound) {
                                    sx = bestSx;
                                    sy = bestSy;
                                    projected = true;
                                } else {
                                    TRACE261_PATH("entityProjectionHeadFallback");
                                    LegoVec3 fallbackPos = { px, py + 1.575, pz };
                                    projected = projectPoint(fallbackPos, &sx, &sy);
                                }
                            }
                        }

                        if (!first) entitiesJson += ",";
                        first = false;
                        entitiesJson += "{\"sx\":";
                        entitiesJson += std::to_string(projected ? sx : -1.0f);
                        entitiesJson += ",\"sy\":";
                        entitiesJson += std::to_string(projected ? sy : -1.0f);
                        entitiesJson += ",\"dist\":";
                        entitiesJson += std::to_string(p.dist);
                        entitiesJson += ",\"name\":\"";
                        entitiesJson += p.jsonEscapedName;
                        entitiesJson += "\",\"hp\":";
                        entitiesJson += std::to_string(p.healthAvailable ? p.hp : 0.0);
                        if (p.armorAvailable) entitiesJson += ",\"armor\":" + std::to_string(p.armor);
                        if (p.aimChecks) entitiesJson += ",\"aimChecks\":" + std::to_string(p.aimChecks);
                        if (aimArea && hasAimPoint)
                            entitiesJson += ",\"aimPoint\":[" + std::to_string(ax) + "," + std::to_string(ay) + "]";
                        entitiesJson += "}";
                        sentEntities++;
                    }
                    entitiesJson += "]";
                    state.Raw("entities", entitiesJson);
                }
                if (sendFullState) {
                    LockGuard hudLock(g_hudEditorMutex);
                    LockGuard lk(g_configMutex);
                    if (g_hudEditor.layoutDirty) {
                        state.Raw("hudLayout", lc::SerializeHudLayout(g_hudLayout));
                        g_hudEditor.layoutDirty = false;
                        g_hudEditor.layoutEchoPending = true;
                        g_hudEditor.layoutEchoDeadlineMs = lc::HudSteadyNowMs() + 1500;
                    }
                }
                std::string stateLine = state.FinishLine();
                if (lc::SendJsonLine(cli, stateLine) < 0) break;
                lc::RecordNativePerfSince(
                    lc::PERF_STATE_PUBLISH,
                    statePublishPerfStarted,
                    static_cast<unsigned long long>(stateLine.size()));
            }

            // Receive config from C#
            {
                const lc::transport::ReceiveStatus recvStatus =
                    framer.Receive(cli,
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
            // only after a recv, so a reply that hit backpressure is retried
            // instead of waiting for the client to speak again.
            lc::transport::DrainCommandReplies(lc::SendJsonLine, cli);
#ifdef __linux__
            if (TakeHostRightClick121()) {
                (void)lc::SendJsonLine(cli, "{\"type\":\"hostAction\",\"action\":\"rightClick\"}\n");
            }
            static DWORD lastHookRetryMs = 0;
            static bool hooksReady = false;
            const DWORD retryNow = GetTickCount();
            if (!hooksReady && IsBridgeRunning121() && retryNow - lastHookRetryMs >= 2000) {
                lastHookRetryMs = retryNow;
                hooksReady = InstallLinuxFrameHooks(nullptr);
            }
#endif

            MaybeLogNativePerfDiagnostics();
            Sleep(stateIntervalMs);
        }
        {
            LockGuard lk(g_configMutex);
            g_config.backtrackEnabled = false;
            g_sharedModules.disableOnDisconnect(g_config);
            g_config.freecam = false;
        }
        g_autoRodModule.cancelRequests();
        g_throwPotModule.cancel();
        ClearPendingSlotClicks121();
        lc::transport::LoopbackServer::CloseOwned(&g_clientSocket);
        Log("C# Loader disconnected.");
    }

    lc::transport::LoopbackServer::CloseOwned(&g_serverSocket);
    WSACleanup();
    // Account commands were the only JNI users on this thread; release that
    // attachment (and the TLS slot behind it) before the thread dies, so a
    // re-inject does not inherit a stale JNIEnv trampoline.
    JniEnv::DetachThisThread(g_jvm);
    AccountCommandRouter::ClearReplies();
    return 0;
}

// ===================== DLL ENTRY =====================
extern "C" __declspec(dllexport) void Dummy261() {}

BOOL APIENTRY DllMain(HMODULE hModule, DWORD reason, LPVOID) {
    if (reason == DLL_PROCESS_ATTACH) {
        g_hModule121 = hModule;
        DisableThreadLibraryCalls(hModule);
        
        char path[MAX_PATH];
        if (GetModuleFileNameA(hModule, path, MAX_PATH)) {
            std::string fullPath(path);
            size_t  pos = fullPath.find_last_of("\\/");
            if (pos != std::string::npos) {
                g_bridgeDir = fullPath.substr(0, pos);
                g_logPath = lc::PrepareBridgeLogPath(g_bridgeDir, "bridge_261_debug.log");
                g_bridgeContext.configureLog(g_logPath.c_str(), "");
            }
        }

        char traceEnv[16] = {};
        DWORD traceLen = GetEnvironmentVariableA("LC_BRIDGE_TRACE", traceEnv, sizeof(traceEnv));
        if (traceLen > 0) {
            g_trace261Enabled = (traceEnv[0] == '1'
                || traceEnv[0] == 'y' || traceEnv[0] == 'Y'
                || traceEnv[0] == 't' || traceEnv[0] == 'T');
        }
        
        std::ofstream(g_logPath, std::ios_base::trunc)
            << "=== bridge_261.dll DLL_PROCESS_ATTACH ===\n";
        g_mainThreadHandle = CreateThread(nullptr, 0, MainThread, nullptr, 0, nullptr);
    } else if (reason == DLL_PROCESS_DETACH) {
        // Detach() already cancels casts. Do not wait on a worker under the loader lock.
#ifdef __linux__
        ShutdownLinuxFrameHooks();
#endif
        InterlockedExchange(&g_running, 0);
    }
    return TRUE;
}

#ifdef __linux__
bool StartLinuxBridge(JavaVM* vm) {
    if (vm) g_jvm = vm;
    return DllMain(nullptr, DLL_PROCESS_ATTACH, nullptr) && g_mainThreadHandle;
}

void RenderLinuxFrame(HWND window) {
    if (InterlockedCompareExchange(&g_running, 0, 0))
        hwglSwapBuffers(window);
}
#endif
