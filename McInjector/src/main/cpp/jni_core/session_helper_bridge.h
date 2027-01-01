#pragma once
// jni_core/session_helper_bridge.h
// Loads SessionSwitcher and its companion classes through the game loader
// and exposes typed wrappers for account/server commands.
//
// Usage (once, as soon as a game ClassLoader is known — see
// AccountCommandRouter::LoadHelper):
//   SessionHelperBridge::Load(env, gameClassLoader);
//
// Usage (per inbound command, on the loader socket thread):
//   SessionHelperBridge::SessionInfo info;
//   if (!SessionHelperBridge::GetSessionInfo(env, info)) { /* info.error */ }
//
// All wrappers return the helper's own protocol string:
//   "ok", "ok:<detail>" or "error:<code>" (error:jni_exception on a JNI failure).
// Returned strings never contain the access token.

#include <jni.h>
#include <string>

namespace SessionHelperBridge {

// Decoded SessionSwitcher.getSessionInfo() payload.
struct SessionInfo {
    bool        ok = false;
    bool        inWorld = false;
    bool        ready = false;
    std::string username;
    std::string uuid;
    std::string error;   // machine-readable code or diagnostic when ok == false
};

// Define com.aoko.helper.SessionSwitcher in the JVM behind classLoader and cache
// its jmethodIDs. Idempotent: a second call is a no-op once loaded. A second call
// after Unload(), or after a first attempt that failed on a jmethodID, recovers
// the already-defined class through classLoader.loadClass() instead of trying to
// define it twice. Returns true when every required jmethodID resolved. When a
// client-drain handler was registered before Load(), nativeDrain is bound right
// after the class global ref is stored. scheduleNativeDrain is resolved
// optionally: a missing method leaves session commands working and makes
// ScheduleClientDrain() return false.
bool Load(JNIEnv* env, jobject classLoader);

// Bind the independent combat helper on a module worker before queueing
// actions. A failed bind is retried after a short cooldown.
bool EnsureCombat(JNIEnv* env, jobject minecraft);

// One sampled input, scoped to the local player's movement and input sync.
bool ApplyMoveFix(JNIEnv* env, jobject player, jobject keyboard, float camera, float combat);
void RestoreMoveFix(JNIEnv* env);

// True once Load() has succeeded and the class is still cached.
bool IsLoaded();

// Disarm the helper and release the class global ref and cached IDs, including
// the scheduleNativeDrain id. setNativeDrainArmed(false) waits for any in-flight
// nativeDrain() call to return before the class ref is deleted, so no native
// drain can enter after Unload() returns. The registered client-drain handler is
// retained for the next Load(). Call during DLL detach. ScheduleClientDrain()
// returns false until Load() runs again.
void Unload(JNIEnv* env);

// Optional class-name hints. Null/empty entries are ignored. Resets the helper's
// ready cache, so only call after Load() and when the names actually changed.
bool SetHints(JNIEnv* env, const char* mcClassName, const char* sessionClassName);
bool SetConnectHints(JNIEnv* env, const char* connectClassName,
                     const char* serverAddressClassName, const char* serverDataClassName);

// Minecraft/current-session discovery. "ok" or a diagnostic string.
// hint() captures the launch session as soon as warm-load discovery resolves the
// game classes, before external account mods can replace it; init() fills the rest
// and is retried by getSessionInfo().
std::string Init(JNIEnv* env);

// Fill out from getSessionInfo(). Returns out.ok.
bool GetSessionInfo(JNIEnv* env, SessionInfo& out);

// Decode the helper's getSessionInfo() string:
//   "ok|username|uuid|inWorld|ready"
//   "error|<diagnostic, may contain '|'>|inWorld|ready"
// Exposed so tests/session_helper_format_tests.cpp can guard the Java/C++ format
// contract without a JVM.
void ParseSessionInfo(const std::string& raw, SessionInfo& out);

// UTF-16 (a Java String) to UTF-8, the conversion every helper string goes
// through. Lone surrogates become U+FFFD. Exposed so the tests can guard it
// without a JVM.
std::string Utf16ToUtf8(const jchar* chars, jsize length);

// Replace the in-game session. "ok:<username>" or "error:<code>".
std::string SetSession(JNIEnv* env, const std::string& name,
                       const std::string& uuid, const std::string& token);

// Restore the launcher session captured by hint()/init(). "ok:<username>" or "error:<code>".
std::string RestoreSession(JNIEnv* env);

// Join host:port through ConnectScreen / GuiConnecting. "ok:<host>:<port>" or "error:<code>".
std::string JoinServer(JNIEnv* env, const std::string& host, int port);

// True when the helper resolved Minecraft and the current session.
bool IsReady(JNIEnv* env);

// Called on Minecraft's client thread from the helper's private static native
// void nativeDrain(). The handler runs on that thread; env is only valid for the
// duration of the call.
typedef void (*ClientDrainHandler)(JNIEnv* env, jclass helperClass);

// Store the client-drain handler. Safe before or after Load(): before Load the
// handler is remembered and nativeDrain is bound when Load() defines the class;
// once loaded nativeDrain is bound immediately. A null handler is rejected.
// Replacing an already bound handler simply changes what the native thunk calls.
// Returns true when the handler is stored (and bound, if the helper was loaded);
// returns false when a loaded helper could not bind nativeDrain or env was null
// while loaded, leaving the handler stored and ScheduleClientDrain() unavailable.
bool RegisterClientDrainHandler(JNIEnv* env, ClientDrainHandler handler);

// Ask the helper to run the registered drain on Minecraft's client thread.
// Fire-and-forget: returns true when scheduleNativeDrain() accepted the task,
// false when the helper is unloaded, nativeDrain was not bound, the helper lacks
// scheduleNativeDrain, or scheduling threw. Never leaves a JNI exception pending.
// Holds a local class ref across the Java call so a concurrent Unload() cannot
// invalidate the class reference in use.
bool ScheduleClientDrain(JNIEnv* env);

// Synchronous on the caller's client callback. A partial swing failure must
// never cause an already delivered attack to be retried.
enum class AttackResult { Refused, Attacked, SwingFailed };
AttackResult Attack(JNIEnv* env, jobject mode, jobject player, jobject target,
                    jmethodID attack, jmethodID swing, jobject hand);
// Final live checks for the offhand SWAP on the game thread.
bool CanSwapOffhand(JNIEnv* env, jobject player, jobject menu, int slot,
                    jobject expectedItem, bool replace);
// Returns a local interaction result, or null on refusal. Invocation failures
// leave an exception for the client drain to report and clear.
jobject Place(JNIEnv* env, jobject world, jobject volume, jmethodID entities,
              jobject mode, jmethodID use, jobject player, jobject hand, jobject hit);

} // namespace SessionHelperBridge
