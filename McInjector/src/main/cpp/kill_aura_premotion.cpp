#include "kill_aura_premotion.h"
#include "nick_hider_jvmti.h"
#include "kill_aura_core.h"
#include "kill_aura_move_fix.h"
#include "jni_core/session_helper_bridge.h"
#include "freecam_bytecode.h"
#include "classfile_entry_injector.h"
#include "jni_core/calamus_189.h"

#include <jvmti.h>
#include <windows.h>
#include <cmath>
#include <cstring>

namespace ka_premotion {
namespace {

static void (*s_log)(const std::string&) = nullptr;
static AttackHandler s_attackHandler = nullptr;
static AttackGateHandler s_attackGate = nullptr;

static AttackHandler LoadAttackHandler() {
    return reinterpret_cast<AttackHandler>(InterlockedCompareExchangePointer(
        reinterpret_cast<PVOID volatile*>(&s_attackHandler), nullptr, nullptr));
}

static AttackGateHandler LoadAttackGate() {
    return reinterpret_cast<AttackGateHandler>(InterlockedCompareExchangePointer(
        reinterpret_cast<PVOID volatile*>(&s_attackGate), nullptr, nullptr));
}

static void StoreAttackHandler(AttackHandler handler) {
    InterlockedExchangePointer(reinterpret_cast<PVOID volatile*>(&s_attackHandler),
        reinterpret_cast<PVOID>(handler));
}

static void StoreAttackGate(AttackGateHandler handler) {
    InterlockedExchangePointer(reinterpret_cast<PVOID volatile*>(&s_attackGate),
        reinterpret_cast<PVOID>(handler));
}

static volatile LONG s_handlersRegistered = 0;
static volatile LONG s_ready = 0; // walking-player breakpoint path
static volatile LONG s_sendQueueReady = 0;
static volatile LONG s_sendQueueHookRegistered = 0;
static volatile LONG s_suspended = 0; // world-change / reconfig: NativeOnPacket no-ops
static volatile LONG s_suspendCleanupPending = 0; // drain timed out; JNI state not cleared yet
static volatile LONG s_suspendInProgress = 0;
static volatile LONG s_shutdownRequested = 0;
static SRWLOCK s_suspendLock = SRWLOCK_INIT;
static volatile LONG s_lastSuspendDeferLogMs = 0;
static volatile LONG s_lastShutdownDeferLogMs = 0;
static volatile LONG s_lastResumeDeferLogMs = 0;
// Never wait without a bound: a stalled JVMTI/packet callback must not turn a
// world change or detach into an unbounded hang under a bridge lock.
static const DWORD kCallbackDrainTimeoutMs = 250;
static const DWORD kShutdownDrainTimeoutMs = 1000;
static int s_sendQueueHookToken = 0;
static volatile LONG s_sendQueueInjected = 0;
static volatile LONG s_inSendQueueNative = 0;
static volatile LONG s_loggedSendQueueReady = 0;
static volatile LONGLONG s_sendQueueArmedMs = 0;
static volatile LONGLONG s_lastMovementCallbackMs = 0;
static volatile LONG s_installFailed = 0;
static volatile LONG s_loggedFail = 0;
static volatile LONG s_loggedReady = 0;
static volatile LONG s_loggedNoLocals = 0;
static volatile LONG s_loggedReturnSites = 0;
static volatile LONG s_loggedTickHook = 0;
static volatile LONG s_loggedTeleportHook = 0;
static volatile LONG s_loggedHeartbeat = 0;
static volatile LONG s_loggedQueuedAttack = 0;
static volatile LONG s_loggedFiredAttack = 0;

static jclass s_c03Class = nullptr; // global
static jfieldID s_c03Yaw = nullptr;
static jfieldID s_c03Pitch = nullptr;
static jfieldID s_c03HasRot = nullptr;
static jclass s_hookClass = nullptr; // global
static jclass s_walkingHookClass = nullptr; // global
static jclass s_tickHookClass = nullptr; // global
static jclass s_teleportHookClass = nullptr; // global
static volatile LONG s_walkingHookInjected = 0;
static volatile LONG s_tickHookInjected = 0;
static volatile LONG s_teleportHookInjected = 0;

static jmethodID s_walkingMethod = nullptr;
static jmethodID s_tickMethod = nullptr;
static jmethodID s_teleportMethod = nullptr;
static jfieldID s_yawField = nullptr;
static jfieldID s_pitchField = nullptr;
static jfieldID s_yawHeadField = nullptr;
static jfieldID s_bodyField = nullptr;
static jmethodID s_getYawMethod = nullptr;
static jmethodID s_getPitchMethod = nullptr;
static jmethodID s_setYawMethod = nullptr;
static jmethodID s_setPitchMethod = nullptr;
static jmethodID s_setBodyYawMethod = nullptr;

static jobject s_mcInstance = nullptr; // global ref owned by bridge; do not delete
static jfieldID s_thePlayerField = nullptr;

static volatile LONG s_silentEngaged = 0;
struct CombatLook { float yaw, pitch, body; bool active; };
static SRWLOCK s_combatLock = SRWLOCK_INIT;
static CombatLook s_combatLook = {};
static CombatLook ReadCombatLook() {
    AcquireSRWLockShared(&s_combatLock);
    const CombatLook look = s_combatLook;
    ReleaseSRWLockShared(&s_combatLock);
    return look;
}
// Visible rotation published by the worker and applied on the client tick.
static SRWLOCK s_visibleLock = SRWLOCK_INIT;
static volatile LONG s_visibleEngaged = 0;
static volatile LONG s_visibleValid = 0;
static float s_visibleYaw = 0.0f;
static float s_visiblePitch = 0.0f;
static float s_visibleBody = 0.0f;
static volatile LONG s_moveFix = killaura::MOVE_FIX_NONE;
static volatile LONG s_inputInjected = 0, s_exitInjected = 0;
static jclass s_inputHookClass = nullptr, s_exitHookClass = nullptr;
static lc::game::Ownership* s_ownership = nullptr;
static MoveFixTick s_input;

// Both versions sync the input record before sendPosition. On 26.3 this
// happens in sendChanges, outside LocalPlayer.tick. Keep the sample until then.
static void FinishInput(JNIEnv* env) {
    if (s_input.claimed()) SessionHelperBridge::RestoreMoveFix(env);
    s_input.finish();
}
static jfieldID s_posXField = nullptr;
static jfieldID s_posYField = nullptr;
static jfieldID s_posZField = nullptr;
static jmethodID s_getPosXMethod = nullptr;
static jmethodID s_getPosYMethod = nullptr;
static jmethodID s_getPosZMethod = nullptr;
static jfieldID s_playerLastYawField = nullptr;
static jfieldID s_playerLastPitchField = nullptr;
static volatile LONG s_hasLastTickPos = 0;
static double s_lastTickX = 0.0, s_lastTickY = 0.0, s_lastTickZ = 0.0;
// Immediate server teleport (S08) guard: skip stamping/patching the response
// C06 and resync the last-sent look/readiness from the server angles.
static volatile LONG s_teleportSkipTick = 0;
static volatile LONG s_teleportSkipWalking = 0;
static volatile LONG s_teleportSkipMotionPatch = 0;
static volatile LONGLONG s_teleportAtMs = 0;
// A queued attack must not fire on the same movement packet that first
// delivers the rotation it depends on. Set at the end of a movement callback
// whose packet carries the rotation (or a non-rotating mode's next tick).
static volatile LONG s_attackReady = 0;
// True unless KillAura is in Rotations=None.
static volatile LONG s_rotationDependent = 1;
// Packet-retransform walking stamp: the walking method stamps look at entry so
// vanilla emits a move/look packet even while standing still. The camera is
// restored when that packet reaches the send hook, before vanilla updates its
// last-reported look, so the next tick stamps and sends again.
static volatile LONG s_packetStamp = 0;
static float s_packetStampYaw = 0.0f;
static float s_packetStampPitch = 0.0f;
static float s_packetStampBody = 0.0f;
static float s_packetStampHead = 0.0f;
static float s_packetStampWriteYaw = 0.0f;
static float s_packetStampWritePitch = 0.0f;
static volatile LONG s_packetStampHeadValid = 0;
static volatile LONG s_packetStampBodyValid = 0;
static jobject s_packetStampPlayer = nullptr; // global ref while packet stamp active
static SRWLOCK s_packetStampLock = SRWLOCK_INIT;
// Last rotation actually put on the wire (or observed from an unpatched look
// packet), used to keep silent yaw unwrapped (avoiding AimModulo360) and to
// suppress redundant identical rotation stamps (avoiding AimDuplicateLook).
static volatile LONG s_hasLastSentLook = 0;
static float s_lastSentYaw = 0.0f;
static float s_lastSentPitch = 0.0f;
static SRWLOCK s_lastSentLock = SRWLOCK_INIT;
static volatile LONGLONG s_lastCompletedAuxId = 0;

// Auxiliary claim (AutoCrystal). Only applied while KillAura's silent state is
// not engaged, so the two never fight over one packet.
static volatile LONG s_auxEngaged = 0;
// A late walking exit must never acknowledge a newer command. Publish both
// coordinates together and keep the lock out of JNI and the walking frame.
struct AuxCommand {
    float yaw, pitch;
    LONGLONG id;
};
static SRWLOCK s_auxLock = SRWLOCK_INIT;
static AuxCommand s_aux = {};
static LONGLONG s_walkingCommand = 0;
static volatile LONGLONG s_auxAppliedSeq = 0;

static AuxCommand ReadAuxCommand() {
    AcquireSRWLockShared(&s_auxLock);
    AuxCommand command = s_aux;
    if (!InterlockedCompareExchange(&s_auxEngaged, 0, 0)) command.id = 0;
    ReleaseSRWLockShared(&s_auxLock);
    return command;
}

static bool CompleteAuxCommand(LONGLONG id) {
    AcquireSRWLockShared(&s_auxLock);
    const bool completed = id && id == s_aux.id;
    if (completed) {
        InterlockedExchange64(&s_auxAppliedSeq, id);
        InterlockedExchange64(&s_lastCompletedAuxId, id);
    }
    ReleaseSRWLockShared(&s_auxLock);
    return completed;
}

static void ResetLastSentLook() {
    AcquireSRWLockExclusive(&s_lastSentLock);
    InterlockedExchange(&s_hasLastSentLook, 0);
    s_lastSentYaw = 0.0f;
    s_lastSentPitch = 0.0f;
    InterlockedExchange64(&s_lastCompletedAuxId, 0);
    ReleaseSRWLockExclusive(&s_lastSentLock);
}

static float ComputeContinuousYaw(float desiredYaw) {
    AcquireSRWLockShared(&s_lastSentLock);
    const bool hasLast = InterlockedCompareExchange(&s_hasLastSentLook, 0, 0) != 0;
    const float lastYaw = s_lastSentYaw;
    ReleaseSRWLockShared(&s_lastSentLock);
    return hasLast ? killaura::UnwrapYawNear(lastYaw, desiredYaw)
                   : killaura::Wrap(desiredYaw);
}

static void RecordSentLook(float yaw, float pitch) {
    if (!std::isfinite(yaw) || !std::isfinite(pitch)) return;
    AcquireSRWLockExclusive(&s_lastSentLock);
    s_lastSentYaw = yaw;
    s_lastSentPitch = killaura::Clamp(pitch, -90.0f, 90.0f);
    InterlockedExchange(&s_hasLastSentLook, 1);
    ReleaseSRWLockExclusive(&s_lastSentLock);
}

static bool ReadLastSentLook(float* yaw, float* pitch) {
    if (!yaw || !pitch) return false;
    AcquireSRWLockShared(&s_lastSentLock);
    const bool hasLast = InterlockedCompareExchange(&s_hasLastSentLook, 0, 0) != 0;
    const float lastYaw = s_lastSentYaw;
    const float lastPitch = s_lastSentPitch;
    ReleaseSRWLockShared(&s_lastSentLock);
    if (!hasLast || !std::isfinite(lastYaw) || !std::isfinite(lastPitch)) return false;
    *yaw = lastYaw;
    *pitch = lastPitch;
    return true;
}

static bool MatchesLastSentLook(float yaw, float pitch) {
    float lastYaw = 0.0f, lastPitch = 0.0f;
    if (!ReadLastSentLook(&lastYaw, &lastPitch)) return false;
    if (!std::isfinite(yaw) || !std::isfinite(pitch)) return false;
    const float continuousYaw = killaura::UnwrapYawNear(lastYaw, yaw);
    const float clampedPitch = killaura::Clamp(pitch, -90.0f, 90.0f);
    return killaura::IsDuplicateLook(lastYaw, lastPitch, continuousYaw, clampedPitch);
}

// Compare an actual packet/camera angle with the desired angle, including
// +/-180 yaw continuity and the same pitch clamp used by WriteLook.
static bool AnglesCarry(float actualYaw, float actualPitch,
                        float desiredYaw, float desiredPitch) {
    if (!std::isfinite(actualYaw) || !std::isfinite(actualPitch) ||
        !std::isfinite(desiredYaw) || !std::isfinite(desiredPitch)) return false;
    const float continuousYaw = killaura::UnwrapYawNear(actualYaw, desiredYaw);
    const float clampedPitch = killaura::Clamp(desiredPitch, -90.0f, 90.0f);
    return killaura::IsDuplicateLook(actualYaw, actualPitch, continuousYaw, clampedPitch);
}

// Who owns the current stamp: 0 none, 1 KillAura silent, 2 auxiliary.
static volatile LONG s_stampOwner = 0;

static volatile LONG s_inStamp = 0;
static jobject s_stampedPlayer = nullptr; // global ref while stamp active
static volatile LONG s_callbacksInFlight = 0;
static float s_savedYaw = 0.0f;
static float s_savedPitch = 0.0f;
static float s_savedHead = 0.0f;
static float s_savedBody = 0.0f;
static volatile LONG s_savedHeadValid = 0;
static volatile LONG s_savedBodyValid = 0;
static float s_stampWriteYaw = 0.0f;
static float s_stampWritePitch = 0.0f;
static volatile LONG s_stampExitArmed = 0;

static CRITICAL_SECTION s_pendingCs;
static volatile LONG s_pendingCsInit = 0;
static jobject s_pendingTarget = nullptr; // global ref
static volatile LONG s_pendingAttack = 0;
static volatile LONG s_firingAttack = 0;
static volatile LONGLONG s_pendingQueuedMs = 0;
static LONGLONG s_pendingMaxAgeMs = killaura::kPendingAttackMaxAgeMs; // under s_pendingCs

static const int kMaxReturnSites = 32;
static jlocation s_returnSites[kMaxReturnSites] = {};
static int s_returnSiteCount = 0;

static void EnsurePendingCs()
{
    if (InterlockedCompareExchange(&s_pendingCsInit, 1, 0) == 0)
        InitializeCriticalSection(&s_pendingCs);
}

static void Log(const std::string& msg)
{
    if (s_log) s_log(msg);
}

static void LogRateLimited(volatile LONG* lastMs, const std::string& msg, DWORD intervalMs = 1000)
{
    const DWORD now = GetTickCount();
    const DWORD last = (DWORD)InterlockedCompareExchange(lastMs, 0, 0);
    if (last != 0 && now - last < intervalMs) return;
    if (InterlockedCompareExchange(lastMs, (LONG)now, (LONG)last) != (LONG)last) return;
    Log(msg);
}

// JVMTI/packet callbacks can enter concurrently with a world remap or bridge
// shutdown.  The owner sets s_suspended first, then waits for this short-lived
// lease to drain before deleting the globals the callback reads.
class CallbackLease {
public:
    CallbackLease() : active_(false) {
        InterlockedIncrement(&s_callbacksInFlight);
        if (InterlockedCompareExchange(&s_suspended, 0, 0) == 0) {
            active_ = true;
        } else {
            InterlockedDecrement(&s_callbacksInFlight);
        }
    }

    ~CallbackLease() {
        if (active_) InterlockedDecrement(&s_callbacksInFlight);
    }

    bool Active() const { return active_; }

private:
    bool active_;
};

static bool WaitForCallbacksToDrain(DWORD timeoutMs)
{
    if (timeoutMs == INFINITE || timeoutMs > kShutdownDrainTimeoutMs)
        timeoutMs = kShutdownDrainTimeoutMs;
    const ULONGLONG started = GetTickCount64();
    while (InterlockedCompareExchange(&s_callbacksInFlight, 0, 0) != 0) {
        if (GetTickCount64() - started >= timeoutMs) return false;
        Sleep(1);
    }
    return true;
}

// True when it is safe to publish new JNI ids into the callback-visible
// globals. A deferred suspend/shutdown cleanup keeps the old bindings intact
// until callbacks drain, so rebinding must wait for that cleanup first.
// Caller holds s_suspendLock exclusively so a concurrent suspend cannot begin
// clearing the bindings while they are being replaced.
static bool CanBindPremotionJniLocked()
{
    return InterlockedCompareExchange(&s_shutdownRequested, 0, 0) == 0 &&
        InterlockedCompareExchange(&s_suspendCleanupPending, 0, 0) == 0 &&
        InterlockedCompareExchange(&s_suspendInProgress, 0, 0) == 0;
}

static bool SignatureIsClientPlayer(const char* signature)
{
    if (!signature) return false;
    return std::strcmp(signature, "Lnet/minecraft/client/entity/EntityPlayerSP;") == 0
        || std::strcmp(signature, "Lnet/minecraft/client/network/ClientPlayerEntity;") == 0
        || std::strcmp(signature, "Lnet/minecraft/class_746;") == 0
        || std::strcmp(signature, "Lnet/minecraft/client/player/LocalPlayer;") == 0;
}

static bool MethodIsSendMovementPackets(const char* name, const char* signature)
{
    if (!name || !signature) return false;
    if (std::strcmp(signature, "()V") != 0) return false;
    return std::strcmp(name, "onUpdateWalkingPlayer") == 0
        || std::strcmp(name, "func_175161_p") == 0
        || std::strcmp(name, "sendMovementPackets") == 0
        || std::strcmp(name, "method_3136") == 0
        || std::strcmp(name, "sendPosition") == 0;
}

static bool MethodIsLivingUpdate(const char* name, const char* signature)
{
    if (!name || !signature) return false;
    if (std::strcmp(signature, "()V") != 0) return false;
    return std::strcmp(name, "onLivingUpdate") == 0
        || std::strcmp(name, "func_70636_d") == 0
        || std::strcmp(name, "func_190706_p") == 0
        || std::strcmp(name, "tick") == 0
        || std::strcmp(name, "method_5773") == 0;
}

static bool HasLookWriters()
{
    return (s_yawField && s_pitchField) || (s_setYawMethod && s_setPitchMethod);
}

static bool HasLookReaders()
{
    return (s_yawField && s_pitchField) || (s_getYawMethod && s_getPitchMethod);
}

static bool ReadLook(JNIEnv* env, jobject player, float* yaw, float* pitch)
{
    if (!env || !player || !yaw || !pitch) return false;
    if (s_yawField && s_pitchField) {
        *yaw = env->GetFloatField(player, s_yawField);
        *pitch = env->GetFloatField(player, s_pitchField);
        if (env->ExceptionCheck()) {
            env->ExceptionClear();
            return false;
        }
        return true;
    }
    if (s_getYawMethod && s_getPitchMethod) {
        *yaw = env->CallFloatMethod(player, s_getYawMethod);
        if (env->ExceptionCheck()) { env->ExceptionClear(); return false; }
        *pitch = env->CallFloatMethod(player, s_getPitchMethod);
        if (env->ExceptionCheck()) { env->ExceptionClear(); return false; }
        return true;
    }
    return false;
}

static bool WriteLook(JNIEnv* env, jobject player, float yaw, float pitch,
                      float bodyYaw, bool writeBody, bool writeHead = true)
{
    if (!env || !player) return false;
    float writeYaw = 0.0f, writePitch = 0.0f, writeBodyYaw = 0.0f;
    if (!killaura::SanitizeLookForWrite(yaw, pitch, bodyYaw,
            &writeYaw, &writePitch, &writeBodyYaw)) return false;
    bool ok = true;
    if (s_yawField) {
        env->SetFloatField(player, s_yawField, writeYaw);
        if (env->ExceptionCheck()) { env->ExceptionClear(); ok = false; }
    } else if (s_setYawMethod) {
        env->CallVoidMethod(player, s_setYawMethod, writeYaw);
        if (env->ExceptionCheck()) { env->ExceptionClear(); ok = false; }
    }
    if (s_pitchField) {
        env->SetFloatField(player, s_pitchField, writePitch);
        if (env->ExceptionCheck()) { env->ExceptionClear(); ok = false; }
    } else if (s_setPitchMethod) {
        env->CallVoidMethod(player, s_setPitchMethod, writePitch);
        if (env->ExceptionCheck()) { env->ExceptionClear(); ok = false; }
    }
    if (writeHead && s_yawHeadField) {
        env->SetFloatField(player, s_yawHeadField, writeYaw);
        if (env->ExceptionCheck()) { env->ExceptionClear(); ok = false; }
    }
    if (writeBody && (s_bodyField || s_setBodyYawMethod)) {
        if (!std::isfinite(writeBodyYaw)) {
            ok = false;
        } else if (s_bodyField) {
            env->SetFloatField(player, s_bodyField, writeBodyYaw);
            if (env->ExceptionCheck()) { env->ExceptionClear(); ok = false; }
        } else {
            env->CallVoidMethod(player, s_setBodyYawMethod, writeBodyYaw);
            if (env->ExceptionCheck()) { env->ExceptionClear(); ok = false; }
        }
    }
    return ok;
}

// Mark vanilla's movement look cache dirty so the next movement packet carries
// the current look even when the camera angle itself did not change. Mirrors
// CombatLook121::RequestLook without touching the camera or sending ourselves.
static bool RequestPlayerLookPacket(JNIEnv* env, jobject player)
{
    if (!env || !player || !s_playerLastYawField) return false;
    float yaw = 0.0f, pitch = 0.0f;
    if (!ReadLook(env, player, &yaw, &pitch) || !std::isfinite(yaw)) return false;
    env->SetFloatField(player, s_playerLastYawField, yaw + 1.0f);
    if (env->ExceptionCheck()) { env->ExceptionClear(); return false; }
    return true;
}

static bool ReadVisibleCommand(float* yaw, float* pitch, float* bodyYaw)
{
    if (!yaw || !pitch || !bodyYaw) return false;
    AcquireSRWLockShared(&s_visibleLock);
    const bool active = InterlockedCompareExchange(&s_visibleEngaged, 0, 0) != 0
        && InterlockedCompareExchange(&s_visibleValid, 0, 0) != 0;
    const float y = s_visibleYaw, p = s_visiblePitch, b = s_visibleBody;
    ReleaseSRWLockShared(&s_visibleLock);
    if (!active || !std::isfinite(y) || !std::isfinite(p) || !std::isfinite(b))
        return false;
    *yaw = y; *pitch = p; *bodyYaw = b;
    return true;
}

static bool VisibleCombatActive()
{
    float y = 0.0f, p = 0.0f, b = 0.0f;
    return ReadVisibleCommand(&y, &p, &b);
}

// Apply Legit/LockView look on the client thread. Yaw stays continuous near the
// current camera yaw so mouse/teleport resyncs keep the shortest path and never
// fold a >180 camera yaw back into [-180,180].
static bool ApplyVisibleCombatAngle(JNIEnv* env, jobject player)
{
    if (!env || !player) return false;
    float desiredYaw = 0.0f, desiredPitch = 0.0f, desiredBody = 0.0f;
    if (!ReadVisibleCommand(&desiredYaw, &desiredPitch, &desiredBody)) return false;
    float curYaw = desiredYaw, curPitch = 0.0f;
    if (!ReadLook(env, player, &curYaw, &curPitch) || !std::isfinite(curYaw))
        curYaw = desiredYaw;
    const float continuousYaw = killaura::UnwrapYawNear(curYaw, desiredYaw);
    const float continuousBody = killaura::UnwrapYawNear(continuousYaw, desiredBody);
    return WriteLook(env, player, continuousYaw, desiredPitch, continuousBody, true, true);
}

// The caller holds s_packetStampLock. Restore only the saved player; a
// replacement Minecraft.thePlayer must never receive the old camera values.
static bool RestorePacketStampLocked(JNIEnv* env)
{
    jobject saved = s_packetStampPlayer;
    if (!saved) {
        InterlockedExchange(&s_packetStamp, 0);
        InterlockedExchange(&s_packetStampHeadValid, 0);
        InterlockedExchange(&s_packetStampBodyValid, 0);
        return true;
    }
    if (!env) return false;
    if (InterlockedCompareExchange(&s_packetStamp, 0, 0) != 0) {
        const bool bodyValid = InterlockedCompareExchange(&s_packetStampBodyValid, 0, 0) != 0;
        const bool headValid = InterlockedCompareExchange(&s_packetStampHeadValid, 0, 0) != 0;
        bool ok = WriteLook(env, saved, s_packetStampYaw, s_packetStampPitch,
                            bodyValid ? s_packetStampBody : s_packetStampYaw,
                            bodyValid, headValid);
        if (s_yawHeadField && headValid) {
            env->SetFloatField(saved, s_yawHeadField, s_packetStampHead);
            if (env->ExceptionCheck()) { env->ExceptionClear(); ok = false; }
        }
        if (!ok) return false; // retain flag and ref for a later retry
    }
    InterlockedExchange(&s_packetStampBodyValid, 0);
    InterlockedExchange(&s_packetStampHeadValid, 0);
    InterlockedExchange(&s_packetStamp, 0);
    s_packetStampWriteYaw = 0.0f;
    s_packetStampWritePitch = 0.0f;
    s_packetStampPlayer = nullptr;
    env->DeleteGlobalRef(saved);
    return true;
}

static bool RestorePacketStamp(JNIEnv* env, jobject /* legacy fallback */ = nullptr)
{
    if (!env) return false;
    AcquireSRWLockExclusive(&s_packetStampLock);
    const bool restored = RestorePacketStampLocked(env);
    ReleaseSRWLockExclusive(&s_packetStampLock);
    return restored;
}

static bool ActivePacketStampLook(float* yaw, float* pitch)
{
    if (!yaw || !pitch) return false;
    AcquireSRWLockShared(&s_packetStampLock);
    const bool active = InterlockedCompareExchange(&s_packetStamp, 0, 0) != 0;
    const float y = s_packetStampWriteYaw;
    const float p = s_packetStampWritePitch;
    ReleaseSRWLockShared(&s_packetStampLock);
    if (!active || !std::isfinite(y) || !std::isfinite(p)) return false;
    *yaw = y; *pitch = p;
    return true;
}

static bool BeginPacketStamp(JNIEnv* env, jobject player, float yaw, float pitch, float bodyYaw)
{
    if (!env || !player || !HasLookWriters() || !HasLookReaders()) return false;
    if (InterlockedCompareExchange(&s_inStamp, 0, 0) != 0) return false;
    if (!std::isfinite(yaw) || !std::isfinite(pitch) || !std::isfinite(bodyYaw)) return false;

    AcquireSRWLockExclusive(&s_packetStampLock);
    if (s_packetStampPlayer && !RestorePacketStampLocked(env)) {
        ReleaseSRWLockExclusive(&s_packetStampLock);
        return false;
    }

    float curYaw = 0.0f, curPitch = 0.0f;
    if (!ReadLook(env, player, &curYaw, &curPitch) ||
        !std::isfinite(curYaw) || !std::isfinite(curPitch)) {
        ReleaseSRWLockExclusive(&s_packetStampLock);
        return false;
    }
    float curHead = 0.0f, curBody = 0.0f;
    bool headValid = false, bodyValid = false;
    if (s_yawHeadField) {
        curHead = env->GetFloatField(player, s_yawHeadField);
        if (env->ExceptionCheck()) {
            env->ExceptionClear();
            ReleaseSRWLockExclusive(&s_packetStampLock);
            return false;
        }
        if (!std::isfinite(curHead)) {
            ReleaseSRWLockExclusive(&s_packetStampLock);
            return false;
        }
        headValid = true;
    }
    if (s_bodyField) {
        curBody = env->GetFloatField(player, s_bodyField);
        if (env->ExceptionCheck()) {
            env->ExceptionClear();
            ReleaseSRWLockExclusive(&s_packetStampLock);
            return false;
        }
        if (!std::isfinite(curBody)) {
            ReleaseSRWLockExclusive(&s_packetStampLock);
            return false;
        }
        bodyValid = true;
    }

    jobject saved = env->NewGlobalRef(player);
    if (env->ExceptionCheck()) { env->ExceptionClear(); saved = nullptr; }
    if (!saved) {
        ReleaseSRWLockExclusive(&s_packetStampLock);
        return false;
    }
    s_packetStampPlayer = saved;
    s_packetStampYaw = curYaw;
    s_packetStampPitch = curPitch;
    s_packetStampHead = curHead;
    s_packetStampBody = curBody;
    InterlockedExchange(&s_packetStampHeadValid, headValid ? 1 : 0);
    InterlockedExchange(&s_packetStampBodyValid, bodyValid ? 1 : 0);

    // Seed continuity from the actual camera before the first silent packet.
    AcquireSRWLockShared(&s_lastSentLock);
    const bool hasLast = InterlockedCompareExchange(&s_hasLastSentLook, 0, 0) != 0;
    ReleaseSRWLockShared(&s_lastSentLock);
    if (!hasLast) RecordSentLook(curYaw, curPitch);

    const float continuousYaw = ComputeContinuousYaw(yaw);
    const float continuousBody = bodyValid ? ComputeContinuousYaw(bodyYaw) : continuousYaw;
    const float clampedPitch = killaura::Clamp(pitch, -90.0f, 90.0f);
    if (!std::isfinite(continuousYaw) || !std::isfinite(continuousBody) ||
        !std::isfinite(clampedPitch)) {
        env->DeleteGlobalRef(saved);
        s_packetStampPlayer = nullptr;
        InterlockedExchange(&s_packetStampHeadValid, 0);
        InterlockedExchange(&s_packetStampBodyValid, 0);
        ReleaseSRWLockExclusive(&s_packetStampLock);
        return false;
    }

    InterlockedExchange(&s_packetStamp, 1);
    s_packetStampWriteYaw = continuousYaw;
    s_packetStampWritePitch = clampedPitch;
    const bool stamped = WriteLook(env, player, continuousYaw, clampedPitch,
                                   continuousBody, bodyValid, headValid);
    if (!stamped) {
        // Best-effort rollback. If that also fails, retain the active flag and
        // saved ref so a later callback can restore the partial write.
        bool rollbackOk = WriteLook(env, player, curYaw, curPitch,
                                    bodyValid ? curBody : curYaw, bodyValid, headValid);
        if (s_yawHeadField && headValid) {
            env->SetFloatField(player, s_yawHeadField, curHead);
            if (env->ExceptionCheck()) { env->ExceptionClear(); rollbackOk = false; }
        }
        if (!rollbackOk) {
            ReleaseSRWLockExclusive(&s_packetStampLock);
            return false;
        }
        env->DeleteGlobalRef(saved);
        s_packetStampPlayer = nullptr;
        InterlockedExchange(&s_packetStamp, 0);
        InterlockedExchange(&s_packetStampHeadValid, 0);
        InterlockedExchange(&s_packetStampBodyValid, 0);
        s_packetStampWriteYaw = 0.0f;
        s_packetStampWritePitch = 0.0f;
        ReleaseSRWLockExclusive(&s_packetStampLock);
        return false;
    }
    ReleaseSRWLockExclusive(&s_packetStampLock);
    return true;
}

// Terminal teardown is deliberately best-effort: world replacement/shutdown
// must not leak the saved global ref or leave a stale pointer behind.
static void AbandonPacketStamp(JNIEnv* env)
{
    AcquireSRWLockExclusive(&s_packetStampLock);
    jobject saved = s_packetStampPlayer;
    if (saved && env && InterlockedCompareExchange(&s_packetStamp, 0, 0) != 0) {
        const bool bodyValid = InterlockedCompareExchange(&s_packetStampBodyValid, 0, 0) != 0;
        const bool headValid = InterlockedCompareExchange(&s_packetStampHeadValid, 0, 0) != 0;
        WriteLook(env, saved, s_packetStampYaw, s_packetStampPitch,
                  bodyValid ? s_packetStampBody : s_packetStampYaw, bodyValid, headValid);
        if (s_yawHeadField && headValid) {
            env->SetFloatField(saved, s_yawHeadField, s_packetStampHead);
            if (env->ExceptionCheck()) env->ExceptionClear();
        }
    }
    s_packetStampPlayer = nullptr;
    InterlockedExchange(&s_packetStamp, 0);
    InterlockedExchange(&s_packetStampHeadValid, 0);
    InterlockedExchange(&s_packetStampBodyValid, 0);
    s_packetStampWriteYaw = 0.0f;
    s_packetStampWritePitch = 0.0f;
    if (saved && env) env->DeleteGlobalRef(saved);
    ReleaseSRWLockExclusive(&s_packetStampLock);
}

static jobject TakePendingTarget(JNIEnv* env, LONGLONG& queuedMs, LONGLONG& maxAgeMs)
{
    if (!env) return nullptr;
    EnsurePendingCs();
    EnterCriticalSection(&s_pendingCs);
    jobject target = nullptr;
    if (InterlockedExchange(&s_pendingAttack, 0) != 0 && s_pendingTarget) {
        InterlockedExchange(&s_firingAttack, 1);
        queuedMs = s_pendingQueuedMs;
        maxAgeMs = s_pendingMaxAgeMs;
        target = s_pendingTarget;
        s_pendingTarget = nullptr;
    }
    LeaveCriticalSection(&s_pendingCs);
    return target;
}

static volatile LONG s_lastRejectLogMs = 0;

static bool FirePendingAttack(JNIEnv* env, jobject player)
{
    const AttackHandler handler = LoadAttackHandler();
    if (!env || !player || !handler) return false;
    LONGLONG queuedMs = 0, maxAgeMs = 0;
    jobject targetGlobal = TakePendingTarget(env, queuedMs, maxAgeMs);
    if (!targetGlobal) return false;
    struct FinishAttack {
        ~FinishAttack() { InterlockedExchange(&s_firingAttack, 0); }
    } finish;

    if (killaura::PendingAttackStale(queuedMs, (LONGLONG)GetTickCount64(), maxAgeMs)) {
        // Target likely lost or gate kept denying; do not attack on stale state.
        LogRateLimited(&s_lastRejectLogMs,
            "KillAura PreMotion: dropped stale queued attack (>" +
            std::to_string((long long)maxAgeMs) + "ms)");
        env->DeleteGlobalRef(targetGlobal);
        return false;
    }

    const bool fired = handler(env, player, targetGlobal);
    if (!fired) {
        LogRateLimited(&s_lastRejectLogMs,
            "KillAura PreMotion: queued attack rejected before movement send (live target/ray gate)");
    } else if (InterlockedCompareExchange(&s_loggedFiredAttack, 1, 0) == 0) {
        Log("KillAura PreMotion: attack completed at walking entry");
    }
    env->DeleteGlobalRef(targetGlobal);
    return fired;
}

// Prefer JVMTI locals (this); fall back to Minecraft.thePlayer when local-vars cap is missing.
static jobject ResolvePlayer(jvmtiEnv* jvmti, JNIEnv* env, jthread thread)
{
    if (!env) return nullptr;

    if (lc::HasJvmtiLocalVariables() && jvmti && thread) {
        jobject player = nullptr;
        if (jvmti->GetLocalObject(thread, 0, 0, &player) == JVMTI_ERROR_NONE && player)
            return player;
        if (env->ExceptionCheck()) env->ExceptionClear();
    } else if (InterlockedCompareExchange(&s_loggedNoLocals, 1, 0) == 0) {
        Log("KillAura PreMotion: resolving player via Minecraft.thePlayer (no JVMTI local-vars)");
    }

    if (!s_mcInstance || !s_thePlayerField) return nullptr;
    jobject player = env->GetObjectField(s_mcInstance, s_thePlayerField);
    if (env->ExceptionCheck()) {
        env->ExceptionClear();
        return nullptr;
    }
    return player;
}

static void ClearReturnSiteBreakpoints()
{
    if (!s_walkingMethod) {
        s_returnSiteCount = 0;
        return;
    }
    for (int i = 0; i < s_returnSiteCount; ++i)
        lc::SharedJvmtiClearBreakpoint(s_walkingMethod, s_returnSites[i]);
    s_returnSiteCount = 0;
}

static bool InstallReturnSiteBreakpoints(jvmtiEnv* jvmti, jmethodID method)
{
    ClearReturnSiteBreakpoints();
    if (!jvmti || !method || !lc::HasJvmtiGetBytecodes()) return false;

    jint bytecodeCount = 0;
    unsigned char* bytecodes = nullptr;
    if (jvmti->GetBytecodes(method, &bytecodeCount, &bytecodes) != JVMTI_ERROR_NONE || !bytecodes)
        return false;

    // Void method: look for return (0xb1) and athrow (0xbf) opcodes.
    // Skip wide prefixes / multi-byte opcodes with a minimal walker.
    int installed = 0;
    for (jint i = 0; i < bytecodeCount; ) {
        const unsigned char op = bytecodes[i];
        if (op == 0xb1 || op == 0xbf) {
            if (installed < kMaxReturnSites &&
                lc::SharedJvmtiSetBreakpoint(method, (jlocation)i)) {
                s_returnSites[installed++] = (jlocation)i;
            }
            ++i;
            continue;
        }
        // Minimal opcode size table for common 1.8 bytecodes (enough to not skip returns).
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
        if (op == 0xc4) { // wide
            if (i + 1 >= bytecodeCount) break;
            const unsigned char wop = bytecodes[i + 1];
            step = (wop == 0x84) ? 6 : 4; // iinc vs load/store
        } else if (op == 0xaa) { // tableswitch — align + skip; rare in walking player
            break;
        } else if (op == 0xab) { // lookupswitch
            break;
        }
        if (step < 1) step = 1;
        i += step;
    }

    jvmti->Deallocate(bytecodes);
    s_returnSiteCount = installed;
    return installed > 0;
}

static void RestoreBreakpointSavedFields(JNIEnv* env, jobject player)
{
    if (!env || !player || !HasLookWriters()) return;
    WriteLook(env, player, s_savedYaw, s_savedPitch,
              s_savedBodyValid ? s_savedBody : s_savedYaw, false);
    if (s_yawHeadField && s_savedHeadValid) {
        env->SetFloatField(player, s_yawHeadField, s_savedHead);
        if (env->ExceptionCheck()) env->ExceptionClear();
    }
    if (s_bodyField && s_savedBodyValid) {
        env->SetFloatField(player, s_bodyField, s_savedBody);
        if (env->ExceptionCheck()) env->ExceptionClear();
    }
}

static bool HasBreakpointRestorePath()
{
    return lc::HasJvmtiFramePop() || s_returnSiteCount > 0;
}

static bool ArmWalkingRestore(jvmtiEnv* jvmti, JNIEnv* /*env*/, jthread thread)
{
    if (InterlockedCompareExchange(&s_stampExitArmed, 0, 0) != 0) return true;
    // Prefer frame-pop restore for the walking frame; otherwise return-site
    // breakpoints on the walking method handle the restore.
    bool armed = lc::SharedJvmtiNotifyFramePop(thread, 0);
    if (!armed && s_returnSiteCount > 0) armed = true;
    if (armed) InterlockedExchange(&s_stampExitArmed, 1);
    return armed;
}

// Stamps `yaw`/`pitch` onto the player object, collecting the original camera
// (including continuous yaw) for a raw restore at walking/tick exit. `owner`
// records who stamped (1 KillAura silent, 2 auxiliary). When armExit is false
// (tick-entry stamp) the walking entry arms the frame-pop/return restore.
static bool BeginStampInternal(jvmtiEnv* jvmti, JNIEnv* env, jthread thread, jobject player,
                               float yaw, float pitch, float bodyYaw, LONG owner, bool armExit)
{
    if (!HasLookWriters() || !HasLookReaders()) return false;
    if (InterlockedCompareExchange(&s_inStamp, 0, 0)) return false;
    if (!std::isfinite(yaw) || !std::isfinite(pitch) || !std::isfinite(bodyYaw))
        return false;

    float curYaw = 0.0f, curPitch = 0.0f;
    if (!ReadLook(env, player, &curYaw, &curPitch) ||
        !std::isfinite(curYaw) || !std::isfinite(curPitch))
        return false;
    if (InterlockedCompareExchange(&s_hasLastSentLook, 0, 0) == 0)
        RecordSentLook(curYaw, curPitch);
    const float continuousYaw = ComputeContinuousYaw(yaw);
    const float clampedPitch = killaura::Clamp(pitch, -90.0f, 90.0f);
    const bool hasBodyWriter = s_bodyField != nullptr || s_setBodyYawMethod != nullptr;
    const float continuousBody = hasBodyWriter ? ComputeContinuousYaw(bodyYaw) : continuousYaw;
    if (!std::isfinite(continuousYaw) || !std::isfinite(continuousBody) ||
        !std::isfinite(clampedPitch))
        return false;

    s_savedYaw = curYaw;
    s_savedPitch = curPitch;
    s_savedHeadValid = 0;
    s_savedBodyValid = 0;
    if (s_yawHeadField) {
        s_savedHead = env->GetFloatField(player, s_yawHeadField);
        if (env->ExceptionCheck()) env->ExceptionClear();
        else s_savedHeadValid = 1;
    }
    if (s_bodyField) {
        s_savedBody = env->GetFloatField(player, s_bodyField);
        if (env->ExceptionCheck()) env->ExceptionClear();
        else s_savedBodyValid = 1;
    }

    const bool wrote = WriteLook(env, player, continuousYaw, clampedPitch,
                                 continuousBody, true, true);
    if (!wrote) {
        RestoreBreakpointSavedFields(env, player);
        return false;
    }
    s_stampWriteYaw = continuousYaw;
    s_stampWritePitch = clampedPitch;
    InterlockedExchange(&s_stampExitArmed, 0);

    const bool exitOk = armExit ? ArmWalkingRestore(jvmti, env, thread)
                                : HasBreakpointRestorePath();
    if (!exitOk) {
        // No reliable restore path - undo stamp so camera is not left on combat angles.
        RestoreBreakpointSavedFields(env, player);
        return false;
    }

    jobject stored = env->NewGlobalRef(player);
    if (!stored || env->ExceptionCheck()) {
        if (env->ExceptionCheck()) env->ExceptionClear();
        RestoreBreakpointSavedFields(env, player);
        return false;
    }
    if (s_stampedPlayer) {
        env->DeleteGlobalRef(s_stampedPlayer);
        s_stampedPlayer = nullptr;
    }
    s_stampedPlayer = stored;
    InterlockedExchange(&s_stampOwner, owner);
    InterlockedExchange(&s_inStamp, 1);
    return true;
}

static bool BeginStamp(jvmtiEnv* jvmti, JNIEnv* env, jthread thread, jobject player,
                       float yaw, float pitch, float bodyYaw, LONG owner)
{
    return BeginStampInternal(jvmti, env, thread, player, yaw, pitch, bodyYaw, owner, true);
}

static bool TryBeginSilentStamp(jvmtiEnv* jvmti, JNIEnv* env, jthread thread, jobject player)
{
    const CombatLook look = ReadCombatLook();
    if (!look.active) return false;
    return BeginStamp(jvmti, env, thread, player, look.yaw, look.pitch, look.body, 1);
}

// Auxiliary stamp for the walking backend: this is the backend that is live on
// every tick for an attached JVM, whether or not KillAura ever ran, and a stamp
// makes vanilla send the rotation even when the player is standing still.
static bool TryBeginAuxStamp(jvmtiEnv* jvmti, JNIEnv* env, jthread thread, jobject player)
{
    if (!InterlockedCompareExchange(&s_auxEngaged, 0, 0)) return false;
    // KillAura's silent rotation keeps priority over the auxiliary claim.
    if (InterlockedCompareExchange(&s_silentEngaged, 0, 0)) return false;
    const AuxCommand command = ReadAuxCommand();
    if (!command.id || !BeginStamp(jvmti, env, thread, player,
            command.yaw, command.pitch, command.yaw, 2)) return false;
    s_walkingCommand = command.id;
    return true;
}

static volatile LONG s_lastTeleportLogMs = 0;
static volatile LONG s_lastTickLogMs = 0;

static bool CheckTickTeleport(JNIEnv* env, jobject player)
{
    if (!env || !player) return false;
    double x = 0.0, y = 0.0, z = 0.0;
    if (s_posXField && s_posYField && s_posZField) {
        x = env->GetDoubleField(player, s_posXField);
        if (env->ExceptionCheck()) { env->ExceptionClear(); return false; }
        y = env->GetDoubleField(player, s_posYField);
        if (env->ExceptionCheck()) { env->ExceptionClear(); return false; }
        z = env->GetDoubleField(player, s_posZField);
        if (env->ExceptionCheck()) { env->ExceptionClear(); return false; }
    } else if (s_getPosXMethod && s_getPosYMethod && s_getPosZMethod) {
        x = env->CallDoubleMethod(player, s_getPosXMethod);
        if (env->ExceptionCheck()) { env->ExceptionClear(); return false; }
        y = env->CallDoubleMethod(player, s_getPosYMethod);
        if (env->ExceptionCheck()) { env->ExceptionClear(); return false; }
        z = env->CallDoubleMethod(player, s_getPosZMethod);
        if (env->ExceptionCheck()) { env->ExceptionClear(); return false; }
    } else {
        return false;
    }
    if (!std::isfinite(x) || !std::isfinite(y) || !std::isfinite(z)) return false;
    bool teleported = false;
    if (InterlockedCompareExchange(&s_hasLastTickPos, 0, 0) != 0) {
        const double dx = x - s_lastTickX, dy = y - s_lastTickY, dz = z - s_lastTickZ;
        if (dx * dx + dy * dy + dz * dz > 16.0) teleported = true;
    }
    s_lastTickX = x; s_lastTickY = y; s_lastTickZ = z;
    InterlockedExchange(&s_hasLastTickPos, 1);
    return teleported;
}

static void RestoreBreakpointStamp(JNIEnv* env, bool recordLook)
{
    if (!env) return;
    if (InterlockedCompareExchange(&s_inStamp, 0, 0) == 0) return;
    jobject player = s_stampedPlayer;
    if (player && HasLookWriters())
        RestoreBreakpointSavedFields(env, player);
    if (s_stampedPlayer) {
        env->DeleteGlobalRef(s_stampedPlayer);
        s_stampedPlayer = nullptr;
    }
    const LONG owner = InterlockedExchange(&s_stampOwner, 0);
    if (recordLook) {
        if (owner == 1) {
            RecordSentLook(s_stampWriteYaw, s_stampWritePitch);
        } else if (owner == 2) {
            const AuxCommand command = ReadAuxCommand();
            if (command.id == s_walkingCommand)
                RecordSentLook(ComputeContinuousYaw(command.yaw), command.pitch);
            CompleteAuxCommand(s_walkingCommand);
        }
    }
    InterlockedExchange(&s_stampExitArmed, 0);
    InterlockedExchange(&s_inStamp, 0);
}

static void OnServerTeleportDetected(JNIEnv* env)
{
    // Runs from the packet-handling thread (usually the client thread after
    // PacketThreadUtil, but possibly the netty thread if the hook runs before
    // it). No player-field JNI writes belong here; the tick/send hooks restore
    // the camera on the client thread.
    InterlockedExchange(&s_teleportSkipTick, 1);
    InterlockedExchange(&s_teleportSkipWalking, 0);
    InterlockedExchange(&s_teleportSkipMotionPatch, 1);
    InterlockedExchange64(&s_teleportAtMs, (LONGLONG)GetTickCount());
    ResetLastSentLook();
    InterlockedExchange(&s_attackReady, 0);
    ClearPendingAttack(env);
    LogRateLimited(&s_lastTeleportLogMs,
        "KillAura PreMotion: server teleport guard (skip C06 look patch, resync angles/readiness)");
}

static bool ConsumeTeleportSkipTick(JNIEnv* env, jobject player)
{
    if (InterlockedCompareExchange64(&s_teleportAtMs, 0, 0) != 0) {
        const LONGLONG now = (LONGLONG)GetTickCount();
        if (now - InterlockedCompareExchange64(&s_teleportAtMs, 0, 0) > 500)
            InterlockedExchange(&s_teleportSkipMotionPatch, 0);
    }
    if (InterlockedExchange(&s_teleportSkipTick, 0) == 0) return false;
    InterlockedExchange(&s_teleportSkipWalking, 1);
    InterlockedExchange(&s_attackReady, 0);
    // Also skip patching the skipped tick's own C03 if the immediate C06
    // response did not pass through the send hook.
    InterlockedExchange(&s_teleportSkipMotionPatch, 1);
    InterlockedExchange64(&s_teleportAtMs, (LONGLONG)GetTickCount());
    RestorePacketStamp(env);
    RestoreBreakpointStamp(env, false);
    // Seed continuity from the post-teleport server camera look.
    float cy = 0.0f, cp = 0.0f;
    if (player && ReadLook(env, player, &cy, &cp) &&
        std::isfinite(cy) && std::isfinite(cp)) {
        RecordSentLook(cy, cp);
    }
    return true;
}

static void OnTickEntry(jvmtiEnv* jvmti, JNIEnv* env, jthread thread)
{
    if (!env || !jvmti) return;
    if (InterlockedCompareExchange(&s_suspended, 0, 0) != 0) return;
    FinishInput(env);
    if (InterlockedCompareExchange64(&s_teleportAtMs, 0, 0) != 0) {
        const LONGLONG now = (LONGLONG)GetTickCount();
        if (now - InterlockedCompareExchange64(&s_teleportAtMs, 0, 0) > 500)
            InterlockedExchange(&s_teleportSkipMotionPatch, 0);
    }
    jobject player = ResolvePlayer(jvmti, env, thread);
    if (!player) {
        RestoreBreakpointStamp(env, false);
        return;
    }
    if (CheckTickTeleport(env, player)) OnServerTeleportDetected(env);
    if (ConsumeTeleportSkipTick(env, player)) {
        env->DeleteLocalRef(player);
        return;
    }
    if (InterlockedCompareExchange(&s_inStamp, 0, 0) != 0)
        RestoreBreakpointStamp(env, false); // leftover without a walking tick

    const CombatLook look = ReadCombatLook();
    const bool silentWanted = look.active;
    if (silentWanted) {
        if (s_input.begin(InterlockedCompareExchange(&s_moveFix, 0, 0)) &&
            HasBreakpointRestorePath()) {
            const float yaw = look.yaw, pitch = look.pitch, body = look.body;
            if (!BeginStampInternal(jvmti, env, thread, player, yaw, pitch, body, 1, false)) {
                LogRateLimited(&s_lastTickLogMs,
                    "KillAura PreMotion: tick-entry silent stamp failed; movement uses camera look");
            }
        }
    } else if (VisibleCombatActive()) {
        ApplyVisibleCombatAngle(env, player);
    }
    env->DeleteLocalRef(player);
}

static void OnWalkingEntry(jvmtiEnv* jvmti, JNIEnv* env, jthread thread)
{
    if (!env || !thread || !jvmti) return;
    if (InterlockedCompareExchange(&s_suspended, 0, 0) != 0) return;
    FinishInput(env);
    if (InterlockedExchange(&s_teleportSkipWalking, 0) != 0 ||
        InterlockedExchange(&s_teleportSkipTick, 0) != 0) {
        InterlockedExchange(&s_teleportSkipWalking, 0);
        InterlockedExchange(&s_teleportSkipMotionPatch, 1);
        RestorePacketStamp(env);
        RestoreBreakpointStamp(env, false);
        InterlockedExchange(&s_attackReady, 0);
        return;
    }

    const CombatLook look = ReadCombatLook();
    const bool silentWanted = look.active;
    const bool pendingWanted = InterlockedCompareExchange(&s_pendingAttack, 0, 0) != 0;
    const bool auxWanted = !silentWanted &&
        InterlockedCompareExchange(&s_auxEngaged, 0, 0) != 0;
    const bool visibleWanted = !silentWanted && VisibleCombatActive();
    const AttackGateHandler gate = LoadAttackGate();
    if (!silentWanted) RestoreBreakpointStamp(env, false);
    if (!silentWanted && !pendingWanted && !auxWanted && !visibleWanted && !gate) return;

    jobject player = ResolvePlayer(jvmti, env, thread);
    if (!player) {
        RestoreBreakpointStamp(env, false);
        return;
    }

    bool stamped = false;
    if (silentWanted) {
        if (InterlockedCompareExchange(&s_inStamp, 0, 0) != 0 &&
            InterlockedCompareExchange(&s_stampOwner, 0, 0) == 1) {
            stamped = ArmWalkingRestore(jvmti, env, thread);
            if (!stamped) {
                RestoreBreakpointStamp(env, false);
                stamped = TryBeginSilentStamp(jvmti, env, thread, player);
            }
        } else {
            stamped = TryBeginSilentStamp(jvmti, env, thread, player);
        }
        if (!MatchesLastSentLook(look.yaw, look.pitch))
            RequestPlayerLookPacket(env, player);
    } else if (!s_tickMethod && visibleWanted) {
        // No tick hook: apply visible look before C03 as the best available
        // client-thread fallback (tick hook normally applied it at tick entry).
        ApplyVisibleCombatAngle(env, player);
    }

    // Per-tick resource gate: auto-block actions execute here, exactly once per
    // movement tick, and may deny this tick's queued attack. The silent stamp
    // runs first so a use-item packet built by the gate reads the same look as
    // this tick's C03.
    const bool gateOpen = gate ? gate(env, player) : true;

    if (!silentWanted && auxWanted && gateOpen) {
        TryBeginAuxStamp(jvmti, env, thread, player);
    }

    // OpenMyau: attack in pre-motion (before this method sends C0B/C03). The
    // server-side rotation justifying the hit must already have been
    // delivered by an earlier movement packet.
    const bool readyToAttack = InterlockedCompareExchange(&s_attackReady, 0, 0) != 0;
    if (pendingWanted && readyToAttack) {
        if ((!silentWanted || stamped) && gateOpen)
            FirePendingAttack(env, player);
    }

    // This movement method will carry the silent stamp (or the visible look)
    // once the callback returns. Arm attacks for the next movement tick.
    const bool deliveredLook = silentWanted ? stamped : true;
    if (deliveredLook) InterlockedExchange(&s_attackReady, 1);

    // Breakpoint backend has no outbound packet hook: record the look this C03
    // will carry for the next tick's fire validation. Silent stamps record the
    // exact stamped angle on walking exit instead.
    if (!silentWanted || !stamped) {
        float ly = 0.0f, lp = 0.0f;
        if (ReadLook(env, player, &ly, &lp) && std::isfinite(ly) && std::isfinite(lp))
            RecordSentLook(ly, lp);
    }

    env->DeleteLocalRef(player);
}

static void OnWalkingExit(JNIEnv* env)
{
    if (!env) return;
    RestoreBreakpointStamp(env, true);
}

static bool IsReturnSite(jlocation location)
{
    for (int i = 0; i < s_returnSiteCount; ++i)
        if (s_returnSites[i] == location) return true;
    return false;
}

static void JNICALL OnBreakpoint(jvmtiEnv* jvmti, JNIEnv* env, jthread thread,
                                 jmethodID method, jlocation location)
{
    CallbackLease lease;
    if (!lease.Active()) return;
    if (s_teleportMethod && method == s_teleportMethod && location == 0) {
        OnServerTeleportDetected(env);
        return;
    }
    if (s_tickMethod && method == s_tickMethod && location == 0) {
        OnTickEntry(jvmti, env, thread);
        return;
    }
    if (!s_walkingMethod || method != s_walkingMethod) return;
    if (location == 0)
        OnWalkingEntry(jvmti, env, thread);
    else if (IsReturnSite(location))
        OnWalkingExit(env);
}

static void JNICALL OnFramePop(jvmtiEnv*, JNIEnv* env, jthread,
                               jmethodID method, jboolean)
{
    CallbackLease lease;
    if (!lease.Active()) return;
    if (!s_walkingMethod || method != s_walkingMethod) return;
    OnWalkingExit(env);
}

#if 1 // Retransformation backend for JVMs that deny late-attach breakpoint capabilities.
static bool IsMotionLookPacket(JNIEnv* env, jobject packet)
{
    if (!env || !packet || !s_c03Class) return false;
    return env->IsInstanceOf(packet, s_c03Class) == JNI_TRUE;
}

static bool MotionPacketCarriesLook(JNIEnv* env, jobject packet)
{
    if (!env || !packet) return false;
    // The concrete movement packet codec is fixed before this hook runs:
    // setting hasRot/rotating on a position-only or status-only packet cannot
    // add yaw/pitch to its bytes. Only patch packets that already serialize look.
    if (!s_c03HasRot) return true;
    jboolean hasRot = env->GetBooleanField(packet, s_c03HasRot);
    if (env->ExceptionCheck()) { env->ExceptionClear(); return false; }
    return hasRot == JNI_TRUE;
}

static bool ReadPacketLook(JNIEnv* env, jobject packet, float* yaw, float* pitch)
{
    if (!env || !packet || !s_c03Yaw || !s_c03Pitch || !yaw || !pitch) return false;
    *yaw = env->GetFloatField(packet, s_c03Yaw);
    if (env->ExceptionCheck()) { env->ExceptionClear(); return false; }
    *pitch = env->GetFloatField(packet, s_c03Pitch);
    if (env->ExceptionCheck()) { env->ExceptionClear(); return false; }
    return std::isfinite(*yaw) && std::isfinite(*pitch);
}

static void ObservePacketLook(JNIEnv* env, jobject packet)
{
    float yaw = 0.0f, pitch = 0.0f;
    if (ReadPacketLook(env, packet, &yaw, &pitch)) RecordSentLook(yaw, pitch);
}

// Patch only the packet fields, not the last-sent snapshot. The caller records
// the final packet state after all command-id races are resolved, so an
// in-flight patch cannot be mistaken for a rotation already on the wire.
static bool PatchMotionLook(JNIEnv* env, jobject packet, float yaw, float pitch)
{
    if (!env || !packet || !s_c03Yaw || !s_c03Pitch) return false;
    const float continuousYaw = ComputeContinuousYaw(yaw);
    const float clampedPitch = killaura::Clamp(pitch, -90.0f, 90.0f);
    if (!std::isfinite(continuousYaw) || !std::isfinite(clampedPitch)) return false;
    float origYaw = 0.0f, origPitch = 0.0f;
    const bool haveOrig = ReadPacketLook(env, packet, &origYaw, &origPitch);
    env->SetFloatField(packet, s_c03Yaw, continuousYaw);
    if (env->ExceptionCheck()) { env->ExceptionClear(); return false; }
    env->SetFloatField(packet, s_c03Pitch, clampedPitch);
    if (env->ExceptionCheck()) {
        env->ExceptionClear();
        if (haveOrig) {
            env->SetFloatField(packet, s_c03Yaw, origYaw);
            if (env->ExceptionCheck()) env->ExceptionClear();
        }
        return false;
    }
    return true;
}

// Restore the exact original packet angles after a lost auxiliary command-id
// race. No yaw unwrapping, pitch clamping, or last-sent recording belongs here.
static bool RestorePacketLookRaw(JNIEnv* env, jobject packet, float origYaw, float origPitch)
{
    if (!env || !packet || !s_c03Yaw || !s_c03Pitch ||
        !std::isfinite(origYaw) || !std::isfinite(origPitch)) return false;
    float curYaw = 0.0f, curPitch = 0.0f;
    const bool haveCur = ReadPacketLook(env, packet, &curYaw, &curPitch);
    env->SetFloatField(packet, s_c03Yaw, origYaw);
    if (env->ExceptionCheck()) { env->ExceptionClear(); return false; }
    env->SetFloatField(packet, s_c03Pitch, origPitch);
    if (env->ExceptionCheck()) {
        env->ExceptionClear();
        if (haveCur) {
            env->SetFloatField(packet, s_c03Yaw, curYaw);
            if (env->ExceptionCheck()) env->ExceptionClear();
        }
        return false;
    }
    return true;
}

static jobject ResolveMcPlayer(JNIEnv* env)
{
    if (!env || !s_mcInstance || !s_thePlayerField) return nullptr;
    jobject player = env->GetObjectField(s_mcInstance, s_thePlayerField);
    if (env->ExceptionCheck() || !player) {
        env->ExceptionClear();
        return nullptr;
    }
    return player;
}

static void JNICALL NativeInputSample(JNIEnv* env, jclass, jobject keyboard)
{
    CallbackLease lease;
    if (!lease.Active() || !env || !keyboard ||
        InterlockedCompareExchange(&s_moveFix, 0, 0) != killaura::MOVE_FIX_SILENT ||
        !InterlockedCompareExchange(&s_silentEngaged, 0, 0) ||
        InterlockedCompareExchange(&s_teleportSkipTick, 0, 0) || !s_ownership) return;
    const bool breakpoint = GetBackend() == HOOK_BREAKPOINT;
    if (breakpoint ? !HasBreakpointRestorePath() : !InterlockedCompareExchange(&s_exitInjected, 0, 0))
        return;
    if (!s_input.claim(*s_ownership)) return;
    jobject player = ResolveMcPlayer(env);
    const CombatLook look = ReadCombatLook();
    float camera = 0, pitch = 0;
    bool applied = false;
    if (look.active && player && ReadLook(env, player, &camera, &pitch) &&
        SessionHelperBridge::ApplyMoveFix(env, player, keyboard, camera, look.yaw) &&
        s_input.current() && InterlockedCompareExchange(&s_silentEngaged, 0, 0) &&
        InterlockedCompareExchange(&s_moveFix, 0, 0) == killaura::MOVE_FIX_SILENT) {
        applied = breakpoint
            ? BeginStampInternal(nullptr, env, nullptr, player, look.yaw, look.pitch, look.body, 1, false)
            : BeginPacketStamp(env, player, look.yaw, look.pitch, look.body);
    }
    if (!applied) FinishInput(env);
    if (player) env->DeleteLocalRef(player);
}

// A stationary player can return without emitting any movement packet.
static void JNICALL NativeWalkingExit(JNIEnv* env, jclass)
{
    CallbackLease lease;
    if (lease.Active() && env && InterlockedCompareExchange(&s_packetStamp, 0, 0))
        RestorePacketStamp(env);
}

static bool TickHookAvailable()
{
    return s_tickMethod != nullptr ||
        InterlockedCompareExchange(&s_tickHookInjected, 0, 0) != 0;
}

static void JNICALL NativeOnServerTeleport(JNIEnv* env, jclass, jobject /*packet*/)
{
    if (!env) return;
    CallbackLease lease;
    if (!lease.Active()) return;
    if (InterlockedCompareExchange(&s_suspended, 0, 0) != 0) return;
    OnServerTeleportDetected(env);
}

static void JNICALL NativeOnPacket(JNIEnv* env, jclass, jobject packet)
{
    if (!env || !packet) return;
    CallbackLease lease;
    if (!lease.Active()) return;
    // World/reconfig transitions delete C03/player JNI while this hook stays
    // injected into ClientPacketListener.send - bail before any IsInstanceOf.
    if (InterlockedCompareExchange(&s_suspended, 0, 0) != 0) return;
    if (InterlockedCompareExchange(&s_inSendQueueNative, 1, 0) != 0)
        return; // ignore re-entrant packets we enqueue ourselves

    const bool isLookPkt = IsMotionLookPacket(env, packet);
    const CombatLook look = isLookPkt ? ReadCombatLook() : CombatLook{};
    const bool silentWanted = look.active;
    const bool carriesLook = isLookPkt && MotionPacketCarriesLook(env, packet);

    if (isLookPkt) {
        InterlockedExchange64(&s_lastMovementCallbackMs, (LONGLONG)GetTickCount64());
        if (InterlockedCompareExchange(&s_loggedHeartbeat, 1, 0) == 0)
            Log("KillAura PreMotion: movement callback heartbeat received");
    }

    // Immediate server teleport response (C06): never stamp/patch its look.
    // Observe the vanilla/server angles, restore any camera stamp, drop
    // readiness and let the next tick resync.
    if (isLookPkt && InterlockedExchange(&s_teleportSkipMotionPatch, 0) != 0) {
        RestorePacketStamp(env);
        if (carriesLook) ObservePacketLook(env, packet);
        InterlockedExchange(&s_attackReady, 0);
        InterlockedExchange(&s_inSendQueueNative, 0);
        return;
    }

    bool silentPatched = false;
    if (isLookPkt && silentWanted) {
        if (carriesLook) {
            // When a tick/walking stamp is active, the packet must keep the
            // angle that movement this tick actually used, not a newer worker
            // angle published mid-tick.
            float desiredYaw = look.yaw, desiredPitch = look.pitch;
            float stampYaw = 0.0f, stampPitch = 0.0f;
            if (ActivePacketStampLook(&stampYaw, &stampPitch)) {
                desiredYaw = stampYaw;
                desiredPitch = stampPitch;
            }
            float pktYaw = 0.0f, pktPitch = 0.0f;
            if (ReadPacketLook(env, packet, &pktYaw, &pktPitch)) {
                if (AnglesCarry(pktYaw, pktPitch, desiredYaw, desiredPitch)) {
                    ObservePacketLook(env, packet);
                    silentPatched = true;
                } else {
                    silentPatched = PatchMotionLook(env, packet, desiredYaw, desiredPitch);
                    if (silentPatched) ObservePacketLook(env, packet);
                }
            } else {
                // Invalid packet data is observe-only, never proof of delivery.
                ObservePacketLook(env, packet);
            }
        } else {
            // Status/position-only packet cannot carry look. If the active
            // stamp angle (or the camera, when no stamp was needed) is already
            // the server's last observed look, delivery is still satisfied.
            float stampYaw = 0.0f, stampPitch = 0.0f;
            if (ActivePacketStampLook(&stampYaw, &stampPitch)) {
                if (MatchesLastSentLook(stampYaw, stampPitch)) silentPatched = true;
            } else if (MatchesLastSentLook(look.yaw, look.pitch)) {
                silentPatched = true;
            }
        }
    } else if (isLookPkt && !silentWanted && GetBackend() == HOOK_PACKET_RETRANSFORM &&
               InterlockedCompareExchange(&s_auxEngaged, 0, 0) != 0) {
        // The concrete movement codec is fixed before this callback. Setting
        // hasRot on a position-only packet cannot add yaw/pitch to its bytes.
        if (carriesLook) {
            const AuxCommand command = ReadAuxCommand();
            float pktYaw = 0.0f, pktPitch = 0.0f;
            const bool readOk = ReadPacketLook(env, packet, &pktYaw, &pktPitch);
            const LONGLONG lastCompleted =
                InterlockedCompareExchange64(&s_lastCompletedAuxId, 0, 0);
            const bool commandActive = command.id && command.id != lastCompleted;
            if (commandActive && readOk &&
                std::isfinite(command.yaw) && std::isfinite(command.pitch)) {
                if (AnglesCarry(pktYaw, pktPitch, command.yaw, command.pitch)) {
                    // The vanilla-built packet already carries the command. A
                    // newer command may win the id race; never complete it here.
                    ObservePacketLook(env, packet);
                    CompleteAuxCommand(command.id);
                } else if (PatchMotionLook(env, packet, command.yaw, command.pitch)) {
                    if (!CompleteAuxCommand(command.id)) {
                        // The hook runs before dispatch. If a newer command was
                        // published during the patch, re-patch to that command or
                        // restore the exact original angles; never leave a stale
                        // angle on the wire and never mark the newer id complete.
                        bool resolved = false;
                        for (int attempt = 0; attempt < 3 && !resolved; ++attempt) {
                            const AuxCommand current = ReadAuxCommand();
                            const LONGLONG lastCompletedNow =
                                InterlockedCompareExchange64(&s_lastCompletedAuxId, 0, 0);
                            if (current.id == command.id) {
                                resolved = true;
                            } else if (!current.id || current.id == lastCompletedNow ||
                                       !std::isfinite(current.yaw) ||
                                       !std::isfinite(current.pitch)) {
                                resolved = RestorePacketLookRaw(env, packet, pktYaw, pktPitch);
                            } else if (PatchMotionLook(env, packet, current.yaw, current.pitch)) {
                                resolved = CompleteAuxCommand(current.id);
                            } else {
                                resolved = RestorePacketLookRaw(env, packet, pktYaw, pktPitch);
                            }
                        }
                        if (!resolved)
                            RestorePacketLookRaw(env, packet, pktYaw, pktPitch);
                    }
                    // Commit only the final resolved packet state. PatchMotionLook
                    // deliberately does not publish a speculative last-sent look.
                    ObservePacketLook(env, packet);
                }
            } else {
                // No active command, an already-completed command, or invalid
                // packet data is observe-only and never proof of delivery.
                ObservePacketLook(env, packet);
            }
        }
    } else if (isLookPkt && carriesLook) {
        ObservePacketLook(env, packet);
    }

    if (isLookPkt) {
        // Restore the camera after the movement packet was constructed with the
        // stamped look. The walking method's tail then records the real camera
        // as last-reported, so the next tick stamps a difference again even
        // while standing still.
        if (InterlockedCompareExchange(&s_packetStamp, 0, 0) != 0) {
            RestorePacketStamp(env);
        }
        // Arm queued attacks only after this movement packet has (or will have,
        // as it returns to send()) delivered the rotation. Status-only packets
        // still arm when the camera already matches the last observed look.
        const bool rotationDependent =
            InterlockedCompareExchange(&s_rotationDependent, 0, 0) != 0;
        bool deliveredLook = silentWanted
            ? silentPatched
            : (!rotationDependent || carriesLook);
        if (!silentWanted && !deliveredLook) {
            float py = 0.0f, pp = 0.0f;
            jobject player = ResolveMcPlayer(env);
            if (player) {
                const bool readOk = ReadLook(env, player, &py, &pp);
                env->DeleteLocalRef(player);
                if (readOk && MatchesLastSentLook(py, pp)) deliveredLook = true;
            }
        }
        if (deliveredLook) InterlockedExchange(&s_attackReady, 1);
    }

    InterlockedExchange(&s_inSendQueueNative, 0);
}

static void JNICALL NativeTickEntry(JNIEnv* env, jclass)
{
    if (!env) return;
    CallbackLease lease;
    if (!lease.Active()) return;
    if (InterlockedCompareExchange(&s_suspended, 0, 0) != 0) return;
    FinishInput(env);
    if (InterlockedCompareExchange64(&s_teleportAtMs, 0, 0) != 0) {
        const LONGLONG now = (LONGLONG)GetTickCount();
        if (now - InterlockedCompareExchange64(&s_teleportAtMs, 0, 0) > 500)
            InterlockedExchange(&s_teleportSkipMotionPatch, 0);
    }
    const CombatLook look = ReadCombatLook();
    const bool silentWanted = look.active;
    const bool auxWanted = InterlockedCompareExchange(&s_auxEngaged, 0, 0) != 0;
    const bool visibleWanted = VisibleCombatActive();
    const bool anyActive = silentWanted || auxWanted || visibleWanted;
    if (!anyActive && InterlockedCompareExchange(&s_packetStamp, 0, 0) == 0 &&
        InterlockedCompareExchange(&s_teleportSkipTick, 0, 0) == 0)
        return;

    jobject player = ResolveMcPlayer(env);
    if (!player) {
        RestorePacketStamp(env);
        return;
    }
    if (CheckTickTeleport(env, player)) OnServerTeleportDetected(env);
    if (ConsumeTeleportSkipTick(env, player)) {
        env->DeleteLocalRef(player);
        return;
    }
    // Never carry a previous tick's stamp into a new tick before re-stamping.
    RestorePacketStamp(env);

    if (silentWanted) {
        if (s_input.begin(InterlockedCompareExchange(&s_moveFix, 0, 0))) {
            const float yaw = look.yaw, pitch = look.pitch, body = look.body;
            if (!BeginPacketStamp(env, player, yaw, pitch, body)) {
                LogRateLimited(&s_lastTickLogMs,
                    "KillAura PreMotion: tick-entry silent packet stamp failed; movement uses camera look");
            }
        }
    } else if (visibleWanted) {
        ApplyVisibleCombatAngle(env, player);
    }
    env->DeleteLocalRef(player);
}

static void JNICALL NativeWalkingEntry(JNIEnv* env, jclass)
{
    if (!env) return;
    CallbackLease lease;
    if (!lease.Active()) return;
    if (InterlockedCompareExchange(&s_suspended, 0, 0) != 0) return;
    FinishInput(env);
    if (InterlockedExchange(&s_teleportSkipWalking, 0) != 0 ||
        InterlockedExchange(&s_teleportSkipTick, 0) != 0) {
        InterlockedExchange(&s_teleportSkipWalking, 0);
        InterlockedExchange(&s_teleportSkipMotionPatch, 1);
        RestorePacketStamp(env);
        RestoreBreakpointStamp(env, false);
        InterlockedExchange(&s_attackReady, 0);
        return;
    }

    const CombatLook look = ReadCombatLook();
    const bool silentWanted = look.active;
    const bool auxWanted = !silentWanted &&
        InterlockedCompareExchange(&s_auxEngaged, 0, 0) != 0;
    const bool visibleWanted = !silentWanted && VisibleCombatActive();
    const bool pendingWanted = InterlockedCompareExchange(&s_pendingAttack, 0, 0) != 0;
    const AttackGateHandler gate = LoadAttackGate();
    if (!silentWanted && !auxWanted && !visibleWanted && !pendingWanted && !gate) {
        if (InterlockedCompareExchange(&s_packetStamp, 0, 0) != 0)
            RestorePacketStamp(env);
        return;
    }

    jobject player = ResolveMcPlayer(env);
    if (!player) {
        // A previous stamp still owns its saved player and must be restored
        // before returning when the current lookup is unavailable.
        RestorePacketStamp(env);
        return;
    }
    float cameraYaw = 0.0f, cameraPitch = 0.0f;
    if ((silentWanted || auxWanted) &&
        (!ReadLook(env, player, &cameraYaw, &cameraPitch) ||
         !std::isfinite(cameraYaw) || !std::isfinite(cameraPitch))) {
        RestorePacketStamp(env);
        env->DeleteLocalRef(player);
        return;
    }
    bool stampedSilent = false;
    if (silentWanted) {
        if (InterlockedCompareExchange(&s_packetStamp, 0, 0) != 0) {
            // Tick-entry stamp already applied before MovementInput/travel and
            // matches this tick's movement; keep it through C03.
            stampedSilent = true;
        } else {
            if (!AnglesCarry(cameraYaw, cameraPitch, look.yaw, look.pitch)) {
                stampedSilent =
                    BeginPacketStamp(env, player, look.yaw, look.pitch, look.body);
                if (!stampedSilent) RestorePacketStamp(env);
            } else {
                RestorePacketStamp(env);
                stampedSilent = true;
            }
        }
    } else if (auxWanted) {
        if (InterlockedCompareExchange(&s_packetStamp, 0, 0) != 0)
            RestorePacketStamp(env);
        const AuxCommand command = ReadAuxCommand();
        const LONGLONG lastCompleted =
            InterlockedCompareExchange64(&s_lastCompletedAuxId, 0, 0);
        const bool commandActive = command.id && command.id != lastCompleted;
        if (commandActive) {
            const bool cameraCarries =
                AnglesCarry(cameraYaw, cameraPitch, command.yaw, command.pitch);
            if (cameraCarries && MatchesLastSentLook(command.yaw, command.pitch)) {
                // Both the camera and the last observed wire look carry the
                // command; vanilla need not emit another look packet.
                if (RestorePacketStamp(env)) CompleteAuxCommand(command.id);
            } else if (!cameraCarries) {
                const bool stamped = BeginPacketStamp(
                    env, player, command.yaw, command.pitch, command.yaw);
                if (!stamped) RestorePacketStamp(env);
            } else {
                // Camera-only equality is not proof the server received it.
                RestorePacketStamp(env);
            }
        } else {
            RestorePacketStamp(env);
        }
    } else {
        RestorePacketStamp(env);
        if (visibleWanted && !TickHookAvailable())
            ApplyVisibleCombatAngle(env, player);
    }
    if (silentWanted && !MatchesLastSentLook(look.yaw, look.pitch))
        RequestPlayerLookPacket(env, player);

    // Per-tick resource gate runs once per movement tick at walking entry,
    // before vanilla emits C0B sprint/sneak or C03.
    bool gateOpen = true;
    if (gate) gateOpen = gate(env, player);

    // Pending attack fires here, before C0B/C03, matching the breakpoint path.
    const bool readyToAttack = InterlockedCompareExchange(&s_attackReady, 0, 0) != 0;
    if (pendingWanted && gateOpen && readyToAttack && (!silentWanted || stampedSilent)) {
        FirePendingAttack(env, player);
    }
    env->DeleteLocalRef(player);
}

static bool IsWalkingHookTargetClass(const char* name)
{
    if (!name) return false;
    static const char* targets[] = {
        "net/minecraft/client/entity/EntityPlayerSP",
        "net/minecraft/client/network/ClientPlayerEntity",
        "net/minecraft/class_746",
        "net/minecraft/client/player/LocalPlayer",
        "bew",
        nullptr
    };
    for (int i = 0; targets[i]; ++i) {
        if (std::strcmp(name, targets[i]) == 0) return true;
        if (calamus189::MatchesClass(name, targets[i])) return true;
    }
    return false;
}

static std::vector<std::string> ExpandCalamusMethodNames(
    const std::vector<std::string>& names, const char* desc, const char* owner);

static cfinject::InjectResult TryInjectWalkingHook(const unsigned char* classData, size_t classDataLen)
{
    const std::vector<std::string> methods = ExpandCalamusMethodNames({
        "onUpdateWalkingPlayer", "func_175161_p", "sendMovementPackets",
        "method_3136", "sendPosition"
    }, "()V", "net/minecraft/client/entity/EntityPlayerSP");
    return cfinject::InjectVoidMethodCallbackAtEntry(
        classData, classDataLen, methods, "lc/aoko/NativeWalkingHook", "onEntry", "()V");
}

static cfinject::InjectResult TryInjectTickHook(const unsigned char* classData, size_t classDataLen)
{
    const std::vector<std::string> methods = ExpandCalamusMethodNames({
        "onLivingUpdate", "func_70636_d", "func_190706_p", "tick", "method_5773"
    }, "()V", "net/minecraft/client/entity/EntityPlayerSP");
    return cfinject::InjectVoidMethodCallbackAtEntry(
        classData, classDataLen, methods, "lc/aoko/NativeTickHook", "onEntry", "()V");
}

static bool IsSendHookTargetClass(const char* name)
{
    if (!name) return false;
    static const char* targets[] = {
        "net/minecraft/client/network/NetHandlerPlayClient",
        "net/minecraft/client/network/ClientPlayNetworkHandler",
        "net/minecraft/client/network/ClientCommonNetworkHandler",
        "net/minecraft/class_634",
        "net/minecraft/client/multiplayer/ClientCommonPacketListenerImpl",
        "net/minecraft/client/multiplayer/ClientPacketListener",
        "net/minecraft/network/ClientConnection",
        "net/minecraft/class_2535",
        "net/minecraft/network/Connection",
        "net/minecraft/client/network/NetHandlerPlayClient",
        "bcy",
        nullptr
    };
    for (int i = 0; targets[i]; ++i) {
        if (std::strcmp(name, targets[i]) == 0) return true;
        if (calamus189::MatchesClass(name, targets[i])) return true;
    }
    return false;
}

static std::vector<std::string> ExpandCalamusMethodNames(
    const std::vector<std::string>& names, const char* desc, const char* owner)
{
    std::vector<std::string> expanded = names;
    if (!calamus189::Active()) return expanded;
    const std::string translated = calamus189::TranslateDescriptor(desc);
    for (size_t i = 0; i < names.size(); ++i) {
        const char* candidates[calamus189::detail::kMaxMemberCandidates];
        const size_t count = calamus189::MemberCandidates(names[i].c_str(),
            translated.c_str(), true, candidates, calamus189::detail::kMaxMemberCandidates,
            owner);
        for (size_t j = 0; j < count; ++j) expanded.push_back(candidates[j]);
    }
    return expanded;
}

static cfinject::InjectResult TryInjectSendHook(const unsigned char* classData, size_t classDataLen)
{
    const std::vector<std::string> methods = ExpandCalamusMethodNames({
        "addToSendQueue", "func_147297_a", "sendPacket", "method_2883",
        "send", "m_129507_"
    }, "(Lnet/minecraft/network/Packet;)V", "net/minecraft/client/network/NetHandlerPlayClient");
    return cfinject::InjectPacketCallbackAtEntry(
        classData, classDataLen, methods, "lc/aoko/NativePacketHook");
}

static cfinject::InjectResult TryInjectTeleportHook(const unsigned char* classData, size_t classDataLen)
{
    const std::vector<std::string> methods = ExpandCalamusMethodNames({
        "handlePlayerPosLook", "func_147258_a",
        "handleMovePlayer", "handlePlayerPosition",
        "onPlayerPositionLook", "onPlayerPosLook", "method_11145"
    }, "(Lnet/minecraft/network/play/server/S08PacketPlayerPosLook;)V",
        "net/minecraft/client/network/NetHandlerPlayClient");
    return cfinject::InjectPacketCallbackAtEntry(
        classData, classDataLen, methods, "lc/aoko/NativeTeleportHook");
}

static void OnClassFileLoadHook(jvmtiEnv* /*jvmti*/, JNIEnv* /*env*/, jclass /*classBeingRedefined*/,
                                jobject /*loader*/, const char* name, jobject /*protectionDomain*/,
                                jint classDataLen, const unsigned char* classData,
                                jint* newClassDataLen, unsigned char** newClassData)
{
    if (!name || !classData || classDataLen <= 0 || !newClassDataLen || !newClassData)
        return;

    if (s_inputHookClass && (std::strcmp(name, "net/minecraft/client/input/KeyboardInput") == 0 ||
            std::strcmp(name, "net/minecraft/class_743") == 0 ||
            std::strcmp(name, "net/minecraft/client/player/KeyboardInput") == 0)) {
        auto result = freecam_bc::InjectThisBeforeReturns(classData, classDataLen,
            {"method_3129", "tick"}, [](const std::string& desc) { return desc == "()V"; },
            "lc/aoko/NativeMoveFix", "onSample");
        unsigned char* mem = nullptr;
        if (!result.ok || !lc::SharedJvmtiAllocate(result.bytes.size(), &mem) || !mem) return;
        std::memcpy(mem, result.bytes.data(), result.bytes.size());
        *newClassData = mem;
        *newClassDataLen = (jint)result.bytes.size();
        InterlockedExchange(&s_inputInjected, 1);
        return;
    }
    if (IsWalkingHookTargetClass(name)) {
        if (!s_walkingHookClass) return;
        cfinject::InjectResult injected = TryInjectWalkingHook(classData, (size_t)classDataLen);
        if (!injected.ok) {
            Log(std::string("KillAura PreMotion: walking-hook inject failed on ") + name + ": " + injected.error);
            return;
        }
        if (s_tickHookClass) {
            cfinject::InjectResult tick = TryInjectTickHook(
                injected.bytes.data(), injected.bytes.size());
            if (tick.ok) {
                injected.bytes.swap(tick.bytes);
                InterlockedExchange(&s_tickHookInjected, 1);
                if (InterlockedCompareExchange(&s_loggedTickHook, 1, 0) == 0)
                    Log(std::string("KillAura PreMotion: tick-entry hook injected into ") + name);
            }
        }
        if (s_exitHookClass) {
            auto exit = freecam_bc::InjectThisBeforeReturns(injected.bytes.data(), injected.bytes.size(),
                {"sendMovementPackets", "method_3136", "sendPosition"},
                [](const std::string& desc) { return desc == "()V"; },
                "lc/aoko/NativeWalkingExit", "onExit", false);
            InterlockedExchange(&s_exitInjected, exit.ok ? 1 : 0);
            if (exit.ok) injected.bytes.swap(exit.bytes);
        }
        unsigned char* mem = nullptr;
        if (!lc::SharedJvmtiAllocate((jlong)injected.bytes.size(), &mem) || !mem) {
            Log("KillAura PreMotion: JVMTI Allocate failed for rewritten walking class");
            return;
        }
        std::memcpy(mem, injected.bytes.data(), injected.bytes.size());
        *newClassData = mem;
        *newClassDataLen = (jint)injected.bytes.size();
        InterlockedExchange(&s_walkingHookInjected, 1);
        Log(std::string("KillAura PreMotion: walking-hook injected into ") + name);
        return;
    }

    if (!IsSendHookTargetClass(name))
        return;
    if (!s_hookClass && !s_teleportHookClass) return;

    cfinject::InjectResult send;
    const bool sendAttempted = s_hookClass != nullptr;
    if (sendAttempted) {
        send = TryInjectSendHook(classData, (size_t)classDataLen);
        if (!send.ok && !s_teleportHookClass) {
            Log(std::string("KillAura PreMotion: send-hook inject failed on ") + name + ": " + send.error);
            return;
        }
    }
    const bool sendOk = sendAttempted && send.ok;
    std::vector<unsigned char> injectedBytes;
    const unsigned char* baseData = classData;
    size_t baseLen = (size_t)classDataLen;
    if (sendOk) {
        injectedBytes = send.bytes;
        baseData = injectedBytes.data();
        baseLen = injectedBytes.size();
    }
    bool teleportOk = false;
    if (s_teleportHookClass) {
        cfinject::InjectResult tp = TryInjectTeleportHook(baseData, baseLen);
        if (tp.ok) {
            injectedBytes.swap(tp.bytes);
            teleportOk = true;
            InterlockedExchange(&s_teleportHookInjected, 1);
            if (InterlockedCompareExchange(&s_loggedTeleportHook, 1, 0) == 0)
                Log(std::string("KillAura PreMotion: teleport-hook injected into ") + name);
        }
    }
    if (!sendOk && !teleportOk) {
        Log(std::string("KillAura PreMotion: send-hook inject failed on ") + name + ": " + send.error);
        return;
    }

    unsigned char* mem = nullptr;
    if (!lc::SharedJvmtiAllocate((jlong)injectedBytes.size(), &mem) || !mem) {
        Log("KillAura PreMotion: JVMTI Allocate failed for rewritten class");
        return;
    }
    std::memcpy(mem, injectedBytes.data(), injectedBytes.size());
    *newClassData = mem;
    *newClassDataLen = (jint)injectedBytes.size();
    if (sendOk) InterlockedExchange(&s_sendQueueInjected, 1);
}

static bool DescriptorIsSingleRefVoid(const char* signature)
{
    if (!signature) return false;
    const size_t len = std::strlen(signature);
    if (len < 6 || signature[0] != '(' || signature[1] != 'L' ||
        signature[len - 2] != ')' || signature[len - 1] != 'V') return false;
    const char* semi = std::strchr(signature + 2, ';');
    return semi && (size_t)(semi - signature) == len - 3;
}

static bool IsTeleportHandlerName(const char* name)
{
    if (!name) return false;
    static const char* names[] = {
        "handlePlayerPosLook", "func_147258_a",
        "handleMovePlayer", "handlePlayerPosition",
        "onPlayerPositionLook", "onPlayerPosLook", "method_11145",
        nullptr
    };
    for (int i = 0; names[i]; ++i) {
        if (std::strcmp(name, names[i]) == 0) return true;
    }
    if (!calamus189::Active()) return false;
    const std::vector<std::string> candidates = ExpandCalamusMethodNames({
        "handlePlayerPosLook", "func_147258_a"
    }, "(Lnet/minecraft/network/play/server/S08PacketPlayerPosLook;)V",
        "net/minecraft/client/network/NetHandlerPlayClient");
    for (size_t i = 0; i < candidates.size(); ++i) {
        if (std::strcmp(name, candidates[i].c_str()) == 0) return true;
    }
    return false;
}

static bool ClassLooksLikeTeleportOwner(const char* signature)
{
    if (!signature) return false;
    static const char* tokens[] = {
        "ClientPacketListener", "ClientPlayNetworkHandler", "NetHandlerPlayClient",
        "ClientCommonPacketListener", "ClientCommonNetworkHandler", "class_634",
        nullptr
    };
    for (int i = 0; tokens[i]; ++i) {
        if (std::strstr(signature, tokens[i])) return true;
    }
    return false;
}

static jmethodID FindTeleportMethodInClass(jvmtiEnv* jvmti, jclass cls)
{
    if (!jvmti || !cls) return nullptr;
    jint methodCount = 0;
    jmethodID* methods = nullptr;
    if (jvmti->GetClassMethods(cls, &methodCount, &methods) != JVMTI_ERROR_NONE ||
        !methods) return nullptr;
    jmethodID found = nullptr;
    for (jint i = 0; i < methodCount && !found; ++i) {
        char* name = nullptr;
        char* signature = nullptr;
        if (jvmti->GetMethodName(methods[i], &name, &signature, nullptr) != JVMTI_ERROR_NONE)
            continue;
        if (IsTeleportHandlerName(name) && DescriptorIsSingleRefVoid(signature))
            found = methods[i];
        if (name) jvmti->Deallocate(reinterpret_cast<unsigned char*>(name));
        if (signature) jvmti->Deallocate(reinterpret_cast<unsigned char*>(signature));
    }
    jvmti->Deallocate(reinterpret_cast<unsigned char*>(methods));
    return found;
}

static bool FindTeleportHandlerClass(JNIEnv* env, jclass preferred, jclass* outClass, jmethodID* outMethod)
{
    if (outClass) *outClass = nullptr;
    if (outMethod) *outMethod = nullptr;
    jvmtiEnv* jvmti = lc::SharedJvmtiEnv();
    if (!env || !jvmti) return false;
    if (preferred) {
        jmethodID method = FindTeleportMethodInClass(jvmti, preferred);
        if (method) {
            if (outClass) *outClass = preferred;
            if (outMethod) *outMethod = method;
            return true;
        }
    }
    jint classCount = 0;
    jclass* classes = nullptr;
    if (jvmti->GetLoadedClasses(&classCount, &classes) != JVMTI_ERROR_NONE || !classes)
        return false;
    bool found = false;
    for (jint i = 0; i < classCount && !found; ++i) {
        char* signature = nullptr;
        if (jvmti->GetClassSignature(classes[i], &signature, nullptr) != JVMTI_ERROR_NONE ||
            !signature) continue;
        if (ClassLooksLikeTeleportOwner(signature)) {
            jmethodID method = FindTeleportMethodInClass(jvmti, classes[i]);
            if (method) {
                if (outClass) *outClass = classes[i];
                if (outMethod) *outMethod = method;
                found = true;
            }
        }
        jvmti->Deallocate(reinterpret_cast<unsigned char*>(signature));
    }
    jvmti->Deallocate(reinterpret_cast<unsigned char*>(classes));
    return found && outClass && *outClass && outMethod && *outMethod;
}

static bool RetransformTeleportHandler(JNIEnv* env)
{
    if (!env || !s_teleportHookClass) return false;
    if (InterlockedCompareExchange(&s_teleportHookInjected, 0, 0) != 0) return true;
    jclass owner = nullptr;
    jmethodID method = nullptr;
    if (!FindTeleportHandlerClass(env, nullptr, &owner, &method) || !owner)
        return false;
    InterlockedExchange(&s_teleportHookInjected, 0);
    const bool ok = lc::SharedJvmtiRetransformClasses(&owner, 1);
    const bool changed = ok &&
        InterlockedCompareExchange(&s_teleportHookInjected, 0, 0) != 0;
    if (changed && InterlockedCompareExchange(&s_loggedTeleportHook, 1, 0) == 0)
        Log("KillAura PreMotion: modern teleport handler retransformed for guard");
    return changed;
}

#endif

static bool TryBindWalkingMethod(JNIEnv* env, jclass playerSpCls)
{
    if (!env || !playerSpCls) return false;
    jvmtiEnv* jvmti = lc::SharedJvmtiEnv();
    if (!jvmti || !lc::HasJvmtiBreakpoints()) return false;

    jint methodCount = 0;
    jmethodID* methods = nullptr;
    if (jvmti->GetClassMethods(playerSpCls, &methodCount, &methods) != JVMTI_ERROR_NONE || !methods)
        return false;

    jmethodID found = nullptr;
    jmethodID tickFound = nullptr;
    for (jint i = 0; i < methodCount; ++i) {
        char* name = nullptr;
        char* signature = nullptr;
        if (jvmti->GetMethodName(methods[i], &name, &signature, nullptr) != JVMTI_ERROR_NONE) continue;
        const bool match = !found && MethodIsSendMovementPackets(name, signature);
        const bool tickMatch = !tickFound && MethodIsLivingUpdate(name, signature);
        if (name) jvmti->Deallocate(reinterpret_cast<unsigned char*>(name));
        if (signature) jvmti->Deallocate(reinterpret_cast<unsigned char*>(signature));
        if (match) found = methods[i];
        else if (tickMatch) tickFound = methods[i];
        if (found && tickFound) break;
    }
    jvmti->Deallocate(reinterpret_cast<unsigned char*>(methods));
    if (!found) return false;

    if (s_walkingMethod && s_walkingMethod != found) {
        ClearReturnSiteBreakpoints();
        lc::SharedJvmtiClearBreakpoint(s_walkingMethod, 0);
    }

    if (!lc::SharedJvmtiSetBreakpoint(found, 0))
        return false;

    if (s_tickMethod && s_tickMethod != tickFound)
        lc::SharedJvmtiClearBreakpoint(s_tickMethod, 0);
    s_tickMethod = nullptr;
    if (tickFound && lc::SharedJvmtiSetBreakpoint(tickFound, 0)) {
        s_tickMethod = tickFound;
        if (InterlockedCompareExchange(&s_loggedTickHook, 1, 0) == 0)
            Log("KillAura PreMotion: hooked onLivingUpdate tick entry");
    }

    s_walkingMethod = found;

    // Frame-pop is preferred; otherwise plant return-site breakpoints for restore.
    if (!lc::HasJvmtiFramePop()) {
        if (InstallReturnSiteBreakpoints(jvmti, found)) {
            if (InterlockedCompareExchange(&s_loggedReturnSites, 1, 0) == 0)
                Log("KillAura PreMotion: using return-site breakpoints (no frame-pop cap)");
        } else if (InterlockedCompareExchange(&s_loggedFail, 1, 0) == 0) {
            Log("KillAura PreMotion: no frame-pop and no return-site breakpoints — Silent stamp disabled");
        }
    }

    InterlockedExchange(&s_ready, 1);
    InterlockedExchange(&s_installFailed, 0);
    if (InterlockedCompareExchange(&s_loggedReady, 1, 0) == 0)
        Log("KillAura PreMotion: hooked client sendMovementPackets / onUpdateWalkingPlayer");
    return true;
}

static bool TryBindTeleportMethod(JNIEnv* env, jclass netHandlerCls)
{
    if (!env) return false;
    if (s_teleportMethod) return true;
    jvmtiEnv* jvmti = lc::SharedJvmtiEnv();
    if (!jvmti || !lc::HasJvmtiBreakpoints()) return false;
    jclass owner = nullptr;
    jmethodID found = nullptr;
    if (!FindTeleportHandlerClass(env, netHandlerCls, &owner, &found) || !found)
        return false;
    if (!lc::SharedJvmtiSetBreakpoint(found, 0)) return false;
    s_teleportMethod = found;
    if (InterlockedCompareExchange(&s_loggedTeleportHook, 1, 0) == 0)
        Log("KillAura PreMotion: teleport handler breakpoint bound for guard");
    return true;
}

} // namespace

void Install(JavaVM* /*vm*/, void (*logger)(const std::string&))
{
    s_log = logger;
    EnsurePendingCs();
    if (!lc::IsNickHiderJvmtiInstalled()) {
        if (InterlockedCompareExchange(&s_loggedFail, 1, 0) == 0)
            Log("KillAura PreMotion: JVMTI host unavailable");
        InterlockedExchange(&s_installFailed, 1);
        InterlockedExchange(&s_ready, 0);
        InterlockedExchange(&s_sendQueueReady, 0);
        return;
    }

    if (!lc::HasJvmtiBreakpoints() && !lc::HasJvmtiRetransform()) {
        if (InterlockedCompareExchange(&s_loggedFail, 1, 0) == 0)
            Log("KillAura PreMotion: neither breakpoints nor retransform available");
        InterlockedExchange(&s_installFailed, 1);
        return;
    }

    if (lc::HasJvmtiBreakpoints() && InterlockedCompareExchange(&s_handlersRegistered, 1, 0) == 0) {
        lc::RegisterJvmtiBreakpointHandler(OnBreakpoint);
        lc::RegisterJvmtiFramePopHandler(OnFramePop);
    }
    InterlockedExchange(&s_installFailed, 0);
}

bool Shutdown(JNIEnv* env)
{
    AcquireSRWLockExclusive(&s_suspendLock);
    InterlockedExchange(&s_suspendInProgress, 1);
    InterlockedExchange(&s_shutdownRequested, 1);
    InterlockedExchange(&s_suspended, 1);
    InterlockedExchange(&s_pendingAttack, 0);
    InterlockedExchange(&s_attackReady, 0);
    // Cleanup follows immediately after this call, so never delete JNI globals
    // while a callback is still in flight. Wait with a bound; if callbacks do
    // not finish in time, keep all JNI state intact and let the caller abort
    // or retry the teardown instead of hanging or risking a use-after-free.
    if (!WaitForCallbacksToDrain(kShutdownDrainTimeoutMs)) {
        InterlockedExchange(&s_suspendCleanupPending, 1);
        LogRateLimited(&s_lastShutdownDeferLogMs,
            "KillAura PreMotion: shutdown deferred; callback drain timed out");
        InterlockedExchange(&s_suspendInProgress, 0);
        ReleaseSRWLockExclusive(&s_suspendLock);
        return false;
    }
    FinishInput(env);
    s_ownership = nullptr;
    for (jclass* cls : {&s_inputHookClass, &s_exitHookClass}) {
        if (env && *cls) env->DeleteGlobalRef(*cls);
        *cls = nullptr;
    }
    InterlockedExchange(&s_inputInjected, 0);
    InterlockedExchange(&s_exitInjected, 0);
    ClearReturnSiteBreakpoints();
    if (s_walkingMethod)
        lc::SharedJvmtiClearBreakpoint(s_walkingMethod, 0);
    if (s_tickMethod)
        lc::SharedJvmtiClearBreakpoint(s_tickMethod, 0);
    if (s_teleportMethod)
        lc::SharedJvmtiClearBreakpoint(s_teleportMethod, 0);
    s_walkingMethod = nullptr;
    s_tickMethod = nullptr;
    s_teleportMethod = nullptr;
    if (InterlockedCompareExchange(&s_inStamp, 0, 0) != 0) OnWalkingExit(env);
    AbandonPacketStamp(env);
    if (env && s_stampedPlayer) {
        env->DeleteGlobalRef(s_stampedPlayer);
        s_stampedPlayer = nullptr;
    }
    if (env && s_hookClass) {
        env->DeleteGlobalRef(s_hookClass);
        s_hookClass = nullptr;
    }
    if (env && s_walkingHookClass) {
        env->DeleteGlobalRef(s_walkingHookClass);
        s_walkingHookClass = nullptr;
    }
    if (env && s_tickHookClass) {
        env->DeleteGlobalRef(s_tickHookClass);
        s_tickHookClass = nullptr;
    }
    if (env && s_teleportHookClass) {
        env->DeleteGlobalRef(s_teleportHookClass);
        s_teleportHookClass = nullptr;
    }
    // s_c03Class is owned by bridge (global) — do not delete here.
    s_c03Class = nullptr;
    s_c03Yaw = nullptr;
    s_c03Pitch = nullptr;
    s_c03HasRot = nullptr;
    if (s_sendQueueHookToken) {
        lc::UnregisterClassFileLoadHook(s_sendQueueHookToken);
        s_sendQueueHookToken = 0;
    }
    s_getYawMethod = nullptr;
    s_getPitchMethod = nullptr;
    s_setYawMethod = nullptr;
    s_setPitchMethod = nullptr;
    s_setBodyYawMethod = nullptr;
    s_getPosXMethod = nullptr;
    s_getPosYMethod = nullptr;
    s_getPosZMethod = nullptr;
    s_playerLastYawField = nullptr;
    s_playerLastPitchField = nullptr;
    ClearPendingAttack(env);
    InterlockedExchange(&s_ready, 0);
    InterlockedExchange(&s_sendQueueReady, 0);
    // Keep callbacks disabled after shutdown.  The injected callback class can
    // remain reachable until the JVM unloads it, so reopening the gate here
    // would permit it to touch cleared JNI globals during bridge teardown.
    InterlockedExchange(&s_suspended, 1);
    InterlockedExchange64(&s_sendQueueArmedMs, 0);
    InterlockedExchange64(&s_lastMovementCallbackMs, 0);
    SetSilentCombatAngles(false, 0, 0, 0, false);
    InterlockedExchange(&s_visibleEngaged, 0);
    InterlockedExchange(&s_visibleValid, 0);
    InterlockedExchange(&s_moveFix, killaura::MOVE_FIX_NONE);
    InterlockedExchange(&s_teleportSkipTick, 0);
    InterlockedExchange(&s_teleportSkipWalking, 0);
    InterlockedExchange(&s_teleportSkipMotionPatch, 0);
    InterlockedExchange64(&s_teleportAtMs, 0);
    InterlockedExchange(&s_hasLastTickPos, 0);
    InterlockedExchange(&s_inStamp, 0);
    InterlockedExchange(&s_inSendQueueNative, 0);
    InterlockedExchange(&s_attackReady, 0);
    InterlockedExchange(&s_rotationDependent, 1);
    InterlockedExchange(&s_walkingHookInjected, 0);
    InterlockedExchange(&s_tickHookInjected, 0);
    InterlockedExchange(&s_teleportHookInjected, 0);
    InterlockedExchange(&s_loggedHeartbeat, 0);
    InterlockedExchange(&s_loggedQueuedAttack, 0);
    InterlockedExchange(&s_loggedFiredAttack, 0);
    InterlockedExchange(&s_loggedTeleportHook, 0);
    InterlockedExchange(&s_suspendCleanupPending, 0);
    InterlockedExchange(&s_suspendInProgress, 0);
    ReleaseSRWLockExclusive(&s_suspendLock);
    return true;
}

void RefreshTargets(JNIEnv* env)
{
    if (!env) return;
    if (!lc::IsNickHiderJvmtiInstalled()) {
        InterlockedExchange(&s_installFailed, 1);
        InterlockedExchange(&s_ready, 0);
        return;
    }
    // Walking stamp is OpenMyau-faithful; keep trying even when send-queue is armed.
    if (!lc::HasJvmtiBreakpoints())
        return;
    if (InterlockedCompareExchange(&s_handlersRegistered, 1, 0) == 0) {
        lc::RegisterJvmtiBreakpointHandler(OnBreakpoint);
        lc::RegisterJvmtiFramePopHandler(OnFramePop);
    }
    if (InterlockedCompareExchange(&s_ready, 0, 0) && s_walkingMethod)
        return;

    jvmtiEnv* jvmti = lc::SharedJvmtiEnv();
    if (!jvmti) return;

    jint classCount = 0;
    jclass* classes = nullptr;
    if (jvmti->GetLoadedClasses(&classCount, &classes) != JVMTI_ERROR_NONE || !classes) return;

    bool bound = false;
    for (jint i = 0; i < classCount && !bound; ++i) {
        char* signature = nullptr;
        if (jvmti->GetClassSignature(classes[i], &signature, nullptr) != JVMTI_ERROR_NONE || !signature)
            continue;
        if (SignatureIsClientPlayer(signature))
            bound = TryBindWalkingMethod(env, classes[i]);
        jvmti->Deallocate(reinterpret_cast<unsigned char*>(signature));
    }
    jvmti->Deallocate(reinterpret_cast<unsigned char*>(classes));
}

void BindRotationFields(jfieldID yaw, jfieldID pitch, jfieldID yawHead, jfieldID renderYawOffset)
{
    AcquireSRWLockExclusive(&s_suspendLock);
    if (CanBindPremotionJniLocked()) {
        s_yawField = yaw;
        s_pitchField = pitch;
        s_yawHeadField = yawHead;
        s_bodyField = renderYawOffset;
    }
    ReleaseSRWLockExclusive(&s_suspendLock);
}

void BindRotationMethods(jmethodID getYaw, jmethodID getPitch,
                         jmethodID setYaw, jmethodID setPitch,
                         jmethodID setBodyYaw)
{
    AcquireSRWLockExclusive(&s_suspendLock);
    if (CanBindPremotionJniLocked()) {
        s_getYawMethod = getYaw;
        s_getPitchMethod = getPitch;
        s_setYawMethod = setYaw;
        s_setPitchMethod = setPitch;
        s_setBodyYawMethod = setBodyYaw;
    }
    ReleaseSRWLockExclusive(&s_suspendLock);
}

void BindPlayerPositionFields(jfieldID posX, jfieldID posY, jfieldID posZ)
{
    AcquireSRWLockExclusive(&s_suspendLock);
    if (CanBindPremotionJniLocked()) {
        s_posXField = posX;
        s_posYField = posY;
        s_posZField = posZ;
        InterlockedExchange(&s_hasLastTickPos, 0);
    }
    ReleaseSRWLockExclusive(&s_suspendLock);
}

void BindPlayerPositionMethods(jmethodID getX, jmethodID getY, jmethodID getZ)
{
    AcquireSRWLockExclusive(&s_suspendLock);
    if (!CanBindPremotionJniLocked()) {
        ReleaseSRWLockExclusive(&s_suspendLock);
        return;
    }
    if (s_getPosXMethod == getX && s_getPosYMethod == getY &&
        s_getPosZMethod == getZ) {
        ReleaseSRWLockExclusive(&s_suspendLock);
        return;
    }
    s_getPosXMethod = getX;
    s_getPosYMethod = getY;
    s_getPosZMethod = getZ;
    InterlockedExchange(&s_hasLastTickPos, 0);
    ReleaseSRWLockExclusive(&s_suspendLock);
}

void BindPlayerLookSyncFields(jfieldID lastYaw, jfieldID lastPitch)
{
    AcquireSRWLockExclusive(&s_suspendLock);
    if (CanBindPremotionJniLocked()) {
        s_playerLastYawField = lastYaw;
        s_playerLastPitchField = lastPitch;
    }
    ReleaseSRWLockExclusive(&s_suspendLock);
}

void BindMcPlayerLookup(jobject mcInstanceGlobal, jfieldID thePlayerField)
{
    AcquireSRWLockExclusive(&s_suspendLock);
    if (CanBindPremotionJniLocked()) {
        s_mcInstance = mcInstanceGlobal;
        s_thePlayerField = thePlayerField;
    }
    ReleaseSRWLockExclusive(&s_suspendLock);
}

void BindC03LookFields(jclass c03ClassGlobal, jfieldID yawField, jfieldID pitchField, jfieldID hasRotField)
{
    AcquireSRWLockExclusive(&s_suspendLock);
    if (CanBindPremotionJniLocked()) {
        s_c03Class = c03ClassGlobal;
        s_c03Yaw = yawField;
        s_c03Pitch = pitchField;
        s_c03HasRot = hasRotField;
    }
    ReleaseSRWLockExclusive(&s_suspendLock);
}

static std::string DescribePendingException(JNIEnv* env)
{
    if (!env || !env->ExceptionCheck()) return {};
    jthrowable ex = env->ExceptionOccurred();
    env->ExceptionClear();
    if (!ex) return "unknown";

    std::string msg = "exception";
    jclass throwableCls = env->FindClass("java/lang/Throwable");
    if (throwableCls && !env->ExceptionCheck()) {
        jmethodID toString = env->GetMethodID(throwableCls, "toString", "()Ljava/lang/String;");
        if (toString && !env->ExceptionCheck()) {
            jstring jmsg = (jstring)env->CallObjectMethod(ex, toString);
            if (!env->ExceptionCheck() && jmsg) {
                const char* utf = env->GetStringUTFChars(jmsg, nullptr);
                if (utf) {
                    msg = utf;
                    env->ReleaseStringUTFChars(jmsg, utf);
                }
                env->DeleteLocalRef(jmsg);
            } else if (env->ExceptionCheck()) {
                env->ExceptionClear();
            }
        } else if (env->ExceptionCheck()) {
            env->ExceptionClear();
        }
        env->DeleteLocalRef(throwableCls);
    } else if (env->ExceptionCheck()) {
        env->ExceptionClear();
    }
    env->DeleteLocalRef(ex);
    return msg;
}

static jclass DefineNativeHookClass(JNIEnv* env, jclass anchorClass,
                                    const char* className, const char* methodName,
                                    const char* methodSig, void* fnPtr, const char* label)
{
    if (!env || !anchorClass) return nullptr;
    jobject loader = nullptr;
    jclass classCls = env->FindClass("java/lang/Class");
    if (classCls) {
        jmethodID getCl = env->GetMethodID(classCls, "getClassLoader", "()Ljava/lang/ClassLoader;");
        if (getCl && !env->ExceptionCheck())
            loader = env->CallObjectMethod(anchorClass, getCl);
        if (env->ExceptionCheck()) { env->ExceptionClear(); loader = nullptr; }
        env->DeleteLocalRef(classCls);
    }

    const std::vector<unsigned char> helperBytes =
        cfinject::BuildNativeCallbackClass(className, methodName, methodSig);
    jclass defined = env->DefineClass(
        className, loader,
        reinterpret_cast<const jbyte*>(helperBytes.data()),
        (jsize)helperBytes.size());
    if (env->ExceptionCheck() || !defined) {
        const std::string detail = DescribePendingException(env);
        defined = nullptr;
        defined = env->DefineClass(
            className, nullptr,
            reinterpret_cast<const jbyte*>(helperBytes.data()),
            (jsize)helperBytes.size());
        if (env->ExceptionCheck() || !defined) {
            const std::string detail2 = DescribePendingException(env);
            if (loader) env->DeleteLocalRef(loader);
            Log(std::string("KillAura PreMotion: DefineClass(") + label + ") failed"
                + (detail.empty() ? "" : ("; loader=" + detail))
                + (detail2.empty() ? "" : ("; bootstrap=" + detail2)));
            return nullptr;
        }
        Log(std::string("KillAura PreMotion: DefineClass(") + label + ") via bootstrap"
            + (detail.empty() ? "" : (" (game loader failed: " + detail + ")")));
    }
    if (loader) env->DeleteLocalRef(loader);
    jclass global = (jclass)env->NewGlobalRef(defined);
    env->DeleteLocalRef(defined);
    if (!global) return nullptr;

    JNINativeMethod nm = {};
    nm.name = const_cast<char*>(methodName);
    nm.signature = const_cast<char*>(methodSig);
    nm.fnPtr = fnPtr;
    if (env->RegisterNatives(global, &nm, 1) != 0 || env->ExceptionCheck()) {
        const std::string detail = DescribePendingException(env);
        Log(std::string("KillAura PreMotion: RegisterNatives(") + label + ") failed"
            + (detail.empty() ? "" : (": " + detail)));
        env->DeleteGlobalRef(global);
        return nullptr;
    }
    return global;
}

static bool RetransformClientPlayerClass(JNIEnv* env)
{
    if (!env) return false;
    if (s_mcInstance && s_thePlayerField) {
        jobject player = ResolveMcPlayer(env);
        if (player) {
            jclass cls = env->GetObjectClass(player);
            env->DeleteLocalRef(player);
            if (cls) {
                InterlockedExchange(&s_walkingHookInjected, 0);
                const bool ok = lc::SharedJvmtiRetransformClasses(&cls, 1);
                const bool changed = InterlockedCompareExchange(&s_walkingHookInjected, 0, 0) != 0;
                env->DeleteLocalRef(cls);
                if (ok && changed) return true;
                if (ok && !changed)
                    Log("KillAura PreMotion: player retransform completed but walking method was not rewritten");
            }
        }
    }
    jvmtiEnv* jvmti = lc::SharedJvmtiEnv();
    if (!jvmti) return false;
    jint classCount = 0;
    jclass* classes = nullptr;
    if (jvmti->GetLoadedClasses(&classCount, &classes) != JVMTI_ERROR_NONE || !classes) return false;
    bool changed = false;
    for (jint i = 0; i < classCount && !changed; ++i) {
        char* signature = nullptr;
        if (jvmti->GetClassSignature(classes[i], &signature, nullptr) != JVMTI_ERROR_NONE || !signature)
            continue;
        if (SignatureIsClientPlayer(signature)) {
            InterlockedExchange(&s_walkingHookInjected, 0);
            const bool ok = lc::SharedJvmtiRetransformClasses(&classes[i], 1);
            if (ok && InterlockedCompareExchange(&s_walkingHookInjected, 0, 0) != 0) changed = true;
        }
        jvmti->Deallocate(reinterpret_cast<unsigned char*>(signature));
    }
    jvmti->Deallocate(reinterpret_cast<unsigned char*>(classes));
    if (!changed)
        Log("KillAura PreMotion: could not rewrite the client-player walking method; standing-still silent rotation stays on the send hook only");
    return changed;
}

bool ArmSendQueueHook(JNIEnv* env, jclass netHandlerClass, bool modern)
{
    if (!env || !netHandlerClass) return false;
    // Prefer the exact walking-method breakpoint backend when the JVM grants
    // late-attach breakpoint capabilities. Otherwise use packet retransformation.
    RefreshTargets(env);
    if (IsReady()) {
        TryBindTeleportMethod(env, netHandlerClass);
        return true;
    }
#if 1
    if (InterlockedCompareExchange(&s_sendQueueReady, 0, 0)) return true;
    if (!lc::IsNickHiderJvmtiInstalled() || !lc::HasJvmtiRetransform()) {
        Log("KillAura PreMotion: retransform unavailable; cannot arm send-queue hook");
        return false;
    }

    if (InterlockedCompareExchange(&s_sendQueueHookRegistered, 1, 0) == 0) {
        s_sendQueueHookToken = lc::RegisterClassFileLoadHook(OnClassFileLoadHook);
        if (!s_sendQueueHookToken) {
            Log("KillAura PreMotion: class-file broker registration failed");
            return false;
        }
    }

    if (!s_hookClass) {
        s_hookClass = DefineNativeHookClass(env, netHandlerClass, "lc/aoko/NativePacketHook",
            "onPacket", "(Ljava/lang/Object;)V", (void*)&NativeOnPacket, "NativePacketHook");
        if (!s_hookClass) return false;
    }
    if (!s_walkingHookClass) {
        s_walkingHookClass = DefineNativeHookClass(env, netHandlerClass, "lc/aoko/NativeWalkingHook",
            "onEntry", "()V", (void*)&NativeWalkingEntry, "NativeWalkingHook");
    }
    if (!s_tickHookClass) {
        s_tickHookClass = DefineNativeHookClass(env, netHandlerClass, "lc/aoko/NativeTickHook",
            "onEntry", "()V", (void*)&NativeTickEntry, "NativeTickHook");
    }
    if (!s_exitHookClass && modern) {
        s_exitHookClass = DefineNativeHookClass(env, netHandlerClass, "lc/aoko/NativeWalkingExit",
            "onExit", "()V", (void*)&NativeWalkingExit, "NativeWalkingExit");
    }
    if (!s_teleportHookClass) {
        s_teleportHookClass = DefineNativeHookClass(env, netHandlerClass, "lc/aoko/NativeTeleportHook",
            "onPacket", "(Ljava/lang/Object;)V", (void*)&NativeOnServerTeleport, "NativeTeleportHook");
    }

    jclass globalNh = (jclass)env->NewGlobalRef(netHandlerClass);
    if (!globalNh) return false;
    InterlockedExchange(&s_sendQueueInjected, 0);
    const bool ok = lc::SharedJvmtiRetransformClasses(&globalNh, 1);
    env->DeleteGlobalRef(globalNh);
    if (!ok) {
        Log("KillAura PreMotion: RetransformClasses(NetHandlerPlayClient) failed");
        return false;
    }
    if (!InterlockedCompareExchange(&s_sendQueueInjected, 0, 0)) {
        Log("KillAura PreMotion: retransform completed but send method was not rewritten");
        return false;
    }
    if (s_walkingHookClass) RetransformClientPlayerClass(env);
    else Log("KillAura PreMotion: NativeWalkingHook unavailable; standing-still silent rotation stays on the send hook only");
    RetransformTeleportHandler(env);

    InterlockedExchange(&s_sendQueueReady, 1);
    InterlockedExchange64(&s_sendQueueArmedMs, (LONGLONG)GetTickCount64());
    InterlockedExchange(&s_installFailed, 0);
    if (InterlockedCompareExchange(&s_loggedSendQueueReady, 1, 0) == 0)
        Log("KillAura PreMotion: packet retransformation backend armed");
    return true;
#endif
}

bool ArmMoveFix(JNIEnv* env, jclass keyboard, lc::game::Ownership& ownership)
{
    if (!env || !keyboard || !lc::HasJvmtiRetransform()) return false;
    if (InterlockedCompareExchange(&s_inputInjected, 0, 0)) return true;
    if (!s_sendQueueHookToken) {
        s_sendQueueHookToken = lc::RegisterClassFileLoadHook(OnClassFileLoadHook);
        if (!s_sendQueueHookToken) return false;
        InterlockedExchange(&s_sendQueueHookRegistered, 1);
    }
    if (!s_inputHookClass)
        s_inputHookClass = DefineNativeHookClass(env, keyboard, "lc/aoko/NativeMoveFix",
            "onSample", "(Ljava/lang/Object;)V", (void*)&NativeInputSample, "NativeMoveFix");
    if (!s_inputHookClass) return false;
    s_ownership = &ownership;
    if (!lc::SharedJvmtiRetransformClasses(&keyboard, 1) ||
        !InterlockedCompareExchange(&s_inputInjected, 0, 0)) return false;
    Log("KillAura: Silent MoveFix keyboard hook armed");
    return true;
}

void SetAttackHandler(AttackHandler handler)
{
    StoreAttackHandler(handler);
}

void SetAttackGate(AttackGateHandler handler)
{
    StoreAttackGate(handler);
}

void SetSilentCombatAngles(bool silentEngaged, float yaw, float pitch, float bodyYaw, bool valid)
{
    const bool wasEngaged = InterlockedCompareExchange(&s_silentEngaged, 0, 0) != 0;
    const bool finiteValid = valid && std::isfinite(yaw) && std::isfinite(pitch) &&
        std::isfinite(bodyYaw);
    const bool engaged = silentEngaged && finiteValid;
    AcquireSRWLockExclusive(&s_combatLock);
    s_combatLook = {yaw, pitch, bodyYaw, engaged};
    InterlockedExchange(&s_silentEngaged, engaged ? 1 : 0);
    ReleaseSRWLockExclusive(&s_combatLock);
    if (engaged && !wasEngaged)
        InterlockedExchange(&s_attackReady, 0);
    // An in-flight walking stamp still owns the original camera and global
    // reference. OnWalkingExit must restore them even after an aim handoff.
}

void SetVisibleCombatAngles(bool engaged, float yaw, float pitch, float bodyYaw, bool valid)
{
    const bool wasEngaged = InterlockedCompareExchange(&s_visibleEngaged, 0, 0) != 0;
    const bool finiteValid = valid && std::isfinite(yaw) && std::isfinite(pitch) &&
        std::isfinite(bodyYaw);
    AcquireSRWLockExclusive(&s_visibleLock);
    s_visibleYaw = yaw;
    s_visiblePitch = pitch;
    s_visibleBody = bodyYaw;
    InterlockedExchange(&s_visibleValid, finiteValid ? 1 : 0);
    InterlockedExchange(&s_visibleEngaged, (engaged && finiteValid) ? 1 : 0);
    ReleaseSRWLockExclusive(&s_visibleLock);
    if (engaged && finiteValid && !wasEngaged)
        InterlockedExchange(&s_attackReady, 0);
}

void SetSilentTickStamp(bool enabled)
{
    SetMoveFix(enabled ? killaura::MOVE_FIX_STRICT : killaura::MOVE_FIX_NONE);
}

void SetMoveFix(int mode)
{
    InterlockedExchange(&s_moveFix, mode);
}

bool LastObservedLook(float* yaw, float* pitch)
{
    if (!yaw || !pitch) return false;
    return ReadLastSentLook(yaw, pitch);
}

void ResetAttackReadiness()
{
    InterlockedExchange(&s_attackReady, 0);
}

void SetRotationDependent(bool dependent)
{
    InterlockedExchange(&s_rotationDependent, dependent ? 1 : 0);
}

long long SetAuxiliaryAngles(bool engaged, float yaw, float pitch)
{
    AcquireSRWLockExclusive(&s_auxLock);
    s_aux.yaw = yaw;
    s_aux.pitch = pitch;
    const long long baseline = s_aux.id++;
    InterlockedExchange(&s_auxEngaged, engaged ? 1 : 0);
    ReleaseSRWLockExclusive(&s_auxLock);
    return baseline;
}

bool IsAuxiliaryAngleReady()
{
    if (InterlockedCompareExchange(&s_suspended, 0, 0) != 0) return false;
    // Two backends can deliver an auxiliary angle: the walking stamp (live on the
    // breakpoint backend) and the outbound packet rewrite (send-queue backend).
    // Either one is enough; this deliberately does not require the packet hook.
    const bool stampPath = InterlockedCompareExchange(&s_ready, 0, 0) != 0 &&
        HasLookWriters() && HasLookReaders();
    const bool patchPath = InterlockedCompareExchange(&s_sendQueueReady, 0, 0) != 0 &&
        s_c03Yaw != nullptr && s_c03Pitch != nullptr && s_c03HasRot != nullptr;
    return stampPath || patchPath;
}

long long AuxiliaryAppliedSequence()
{
    return (long long)InterlockedCompareExchange64(&s_auxAppliedSeq, 0, 0);
}

bool TryCompleteAuxiliaryAngle(float yaw, float pitch)
{
    if (InterlockedCompareExchange(&s_suspended, 0, 0) != 0) return false;
    // Hold one coherent command snapshot while checking completion. The
    // last-sent lock is leaf-ordered after the aux lock and performs no JNI.
    AcquireSRWLockShared(&s_auxLock);
    const AuxCommand command = s_aux;
    const bool engaged = InterlockedCompareExchange(&s_auxEngaged, 0, 0) != 0;
    const LONGLONG lastCompleted = InterlockedCompareExchange64(&s_lastCompletedAuxId, 0, 0);
    bool result = false;
    if (engaged && command.id) {
        if (command.id == lastCompleted) {
            result = AnglesCarry(command.yaw, command.pitch, yaw, pitch);
        } else if (MatchesLastSentLook(command.yaw, command.pitch) &&
                   AnglesCarry(command.yaw, command.pitch, yaw, pitch)) {
            InterlockedExchange64(&s_auxAppliedSeq, command.id);
            InterlockedExchange64(&s_lastCompletedAuxId, command.id);
            result = true;
        }
    }
    ReleaseSRWLockShared(&s_auxLock);
    return result;
}

void NoteBlockReleased()
{
    EnsurePendingCs();
    EnterCriticalSection(&s_pendingCs);
    if (s_pendingTarget && AttackPending() &&
        !killaura::PendingAttackStale(s_pendingQueuedMs, (LONGLONG)GetTickCount64()))
        s_pendingMaxAgeMs = killaura::kAfterBlockReleaseMaxAgeMs;
    LeaveCriticalSection(&s_pendingCs);
}

bool AttackPending()
{
    return InterlockedCompareExchange(&s_pendingAttack, 0, 0) != 0;
}

bool QueueAttack(JNIEnv* env, jobject target)
{
    if (!env || !target) return false;
    if (InterlockedCompareExchange(&s_suspended, 0, 0) != 0) return false;
    jobject global = env->NewGlobalRef(target);
    if (!global) { env->ExceptionClear(); return false; }

    EnsurePendingCs();
    EnterCriticalSection(&s_pendingCs);
    // Recheck under the pending lock: SuspendForWorldChange may have armed
    // s_suspended after the unlocked fast-path check above.
    if (InterlockedCompareExchange(&s_suspended, 0, 0) != 0) {
        LeaveCriticalSection(&s_pendingCs);
        env->DeleteGlobalRef(global);
        return false;
    }
    // Keep the original deadline. A scan must never replace a target in
    // flight or refresh an indefinitely blocked attack.
    if (s_pendingTarget || InterlockedCompareExchange(&s_firingAttack, 0, 0)) {
        LeaveCriticalSection(&s_pendingCs);
        env->DeleteGlobalRef(global);
        return false;
    }
    s_pendingTarget = global;
    s_pendingMaxAgeMs = killaura::kPendingAttackMaxAgeMs;
    InterlockedExchange(&s_pendingAttack, 1);
    InterlockedExchange64(&s_pendingQueuedMs, (LONGLONG)GetTickCount64());
    if (InterlockedCompareExchange(&s_suspended, 0, 0) != 0) {
        // Lost the race with suspend: undo before exposing the queued attack.
        if (s_pendingTarget) {
            env->DeleteGlobalRef(s_pendingTarget);
            s_pendingTarget = nullptr;
        }
        InterlockedExchange(&s_pendingAttack, 0);
        InterlockedExchange64(&s_pendingQueuedMs, 0);
        LeaveCriticalSection(&s_pendingCs);
        return false;
    }
    LeaveCriticalSection(&s_pendingCs);
    if (InterlockedCompareExchange(&s_loggedQueuedAttack, 1, 0) == 0)
        Log("KillAura PreMotion: queued attack for next movement packet");
    return true;
}

void ClearPendingAttack(JNIEnv* env)
{
    EnsurePendingCs();
    EnterCriticalSection(&s_pendingCs);
    if (env && s_pendingTarget) {
        env->DeleteGlobalRef(s_pendingTarget);
        s_pendingTarget = nullptr;
    } else {
        s_pendingTarget = nullptr;
    }
    InterlockedExchange(&s_pendingAttack, 0);
    InterlockedExchange64(&s_pendingQueuedMs, 0);
    InterlockedExchange(&s_attackReady, 0);
    LeaveCriticalSection(&s_pendingCs);
}

static bool SuspendForWorldChangeLocked(JNIEnv* env)
{
    InterlockedExchange(&s_suspendInProgress, 1);
    if (InterlockedCompareExchange(&s_shutdownRequested, 0, 0) != 0) {
        InterlockedExchange(&s_suspendInProgress, 0);
        return false;
    }
    // Arm first so in-flight callbacks see suspended before we clear JNI.
    const bool wasSuspended = InterlockedCompareExchange(&s_suspended, 1, 0) != 0;
    // Stop new work immediately even if the drain below times out. In-flight
    // callbacks keep their valid JNI bindings until the bounded wait succeeds.
    SetSilentCombatAngles(false, 0.0f, 0.0f, 0.0f, false);
    SetVisibleCombatAngles(false, 0.0f, 0.0f, 0.0f, false);
    SetSilentTickStamp(false);
    SetAuxiliaryAngles(false, 0.0f, 0.0f);
    // Disarm queued attacks without taking s_pendingCs (a stalled callback
    // must not block the bounded suspend path). The target global ref stays
    // alive until ClearPendingAttack runs after the drain succeeds.
    InterlockedExchange(&s_pendingAttack, 0);
    InterlockedExchange(&s_attackReady, 0);

    const bool cleanupPending =
        InterlockedCompareExchange(&s_suspendCleanupPending, 0, 0) != 0;
    if (cleanupPending &&
        InterlockedCompareExchange(&s_callbacksInFlight, 0, 0) != 0) {
        // A previous bounded drain already timed out; fail fast instead of
        // stalling every retry loop until the stuck callback exits.
        InterlockedExchange(&s_suspendInProgress, 0);
        return false;
    }
    if (!WaitForCallbacksToDrain(kCallbackDrainTimeoutMs)) {
        InterlockedExchange(&s_pendingAttack, 0); // worker enqueue race during the wait
        InterlockedExchange(&s_suspendCleanupPending, 1);
        LogRateLimited(&s_lastSuspendDeferLogMs,
            "KillAura PreMotion: suspend deferred; callback drain timed out");
        InterlockedExchange(&s_suspendInProgress, 0);
        return false;
    }

    // No callback can be in flight here, and new callbacks are rejected by
    // s_suspended until ResumeAfterWorldChange; all JNI state can be cleared.
    ClearPendingAttack(env);
    FinishInput(env);
    RestoreBreakpointStamp(env, false);
    AbandonPacketStamp(env);
    ResetLastSentLook();
    s_playerLastYawField = nullptr;
    s_playerLastPitchField = nullptr;
    InterlockedExchange(&s_teleportSkipTick, 0);
    InterlockedExchange(&s_teleportSkipWalking, 0);
    InterlockedExchange(&s_teleportSkipMotionPatch, 0);
    InterlockedExchange64(&s_teleportAtMs, 0);
    InterlockedExchange(&s_hasLastTickPos, 0);
    InterlockedExchange(&s_stampExitArmed, 0);

    // Drop stamp player global we own; do not DeleteGlobalRef C03 (bridge-owned).
    if (env && s_stampedPlayer) {
        env->DeleteGlobalRef(s_stampedPlayer);
        s_stampedPlayer = nullptr;
    }
    InterlockedExchange(&s_inStamp, 0);

    s_c03Class = nullptr;
    s_c03Yaw = nullptr;
    s_c03Pitch = nullptr;
    s_c03HasRot = nullptr;
    s_mcInstance = nullptr;
    s_thePlayerField = nullptr;
    InterlockedExchange(&s_suspendCleanupPending, 0);

    if (cleanupPending)
        Log("KillAura PreMotion: deferred suspend cleanup completed");
    else if (!wasSuspended)
        Log("KillAura PreMotion: suspended for world change");
    InterlockedExchange(&s_suspendInProgress, 0);
    return true;
}

bool SuspendForWorldChange(JNIEnv* env)
{
    AcquireSRWLockExclusive(&s_suspendLock);
    const bool ok = SuspendForWorldChangeLocked(env);
    ReleaseSRWLockExclusive(&s_suspendLock);
    return ok;
}

bool RetrySuspendCleanup(JNIEnv* env)
{
    AcquireSRWLockExclusive(&s_suspendLock);
    if (InterlockedCompareExchange(&s_suspendCleanupPending, 0, 0) == 0) {
        ReleaseSRWLockExclusive(&s_suspendLock);
        return true;
    }
    if (InterlockedCompareExchange(&s_shutdownRequested, 0, 0) != 0) {
        ReleaseSRWLockExclusive(&s_suspendLock);
        return false;
    }
    // Non-blocking: only complete once the in-flight callbacks have exited.
    if (InterlockedCompareExchange(&s_callbacksInFlight, 0, 0) != 0) {
        ReleaseSRWLockExclusive(&s_suspendLock);
        return false;
    }
    const bool ok = SuspendForWorldChangeLocked(env);
    ReleaseSRWLockExclusive(&s_suspendLock);
    return ok;
}

bool ResumeAfterWorldChange()
{
    bool deferred = false;
    bool wasSuspended = false;
    AcquireSRWLockExclusive(&s_suspendLock);
    if (InterlockedCompareExchange(&s_shutdownRequested, 0, 0) != 0) {
        ReleaseSRWLockExclusive(&s_suspendLock);
        return false;
    }
    if (InterlockedCompareExchange(&s_suspendInProgress, 0, 0) != 0 ||
        InterlockedCompareExchange(&s_suspendCleanupPending, 0, 0) != 0) {
        deferred = true;
    } else {
        wasSuspended = InterlockedCompareExchange(&s_suspended, 0, 1) != 0;
    }
    ReleaseSRWLockExclusive(&s_suspendLock);
    if (deferred) {
        LogRateLimited(&s_lastResumeDeferLogMs,
            "KillAura PreMotion: resume deferred; suspend cleanup still pending");
        return false;
    }
    if (wasSuspended)
        Log("KillAura PreMotion: resumed after world change");
    return true;
}

bool IsSuspended()
{
    return InterlockedCompareExchange(&s_suspended, 0, 0) != 0;
}

bool IsSuspendCleanupPending()
{
    return InterlockedCompareExchange(&s_suspendCleanupPending, 0, 0) != 0;
}

bool IsReady()
{
    if (InterlockedCompareExchange(&s_suspended, 0, 0) != 0) return false;
    return InterlockedCompareExchange(&s_sendQueueReady, 0, 0) != 0
        || InterlockedCompareExchange(&s_ready, 0, 0) != 0;
}

HookBackend GetBackend()
{
    if (InterlockedCompareExchange(&s_ready, 0, 0) != 0) return HOOK_BREAKPOINT;
    if (InterlockedCompareExchange(&s_sendQueueReady, 0, 0) != 0) return HOOK_PACKET_RETRANSFORM;
    return HOOK_UNAVAILABLE;
}

unsigned long long LastMovementCallbackMs()
{
    return (unsigned long long)InterlockedCompareExchange64(&s_lastMovementCallbackMs, 0, 0);
}

bool IsOperational()
{
    if (InterlockedCompareExchange(&s_suspended, 0, 0) != 0) return false;
    const HookBackend backend = GetBackend();
    if (backend == HOOK_BREAKPOINT) return true;
    if (backend != HOOK_PACKET_RETRANSFORM) return false;
    const unsigned long long now = GetTickCount64();
    const unsigned long long armed = (unsigned long long)InterlockedCompareExchange64(&s_sendQueueArmedMs, 0, 0);
    const unsigned long long callback = LastMovementCallbackMs();
    if (callback != 0) return now - callback <= 2500ULL;
    return armed != 0 && now - armed <= 4000ULL;
}

bool IsSendQueueHookReady()
{
    return InterlockedCompareExchange(&s_sendQueueReady, 0, 0) != 0;
}

bool InstallFailed()
{
    return InterlockedCompareExchange(&s_installFailed, 0, 0) != 0
        && !IsReady();
}

} // namespace ka_premotion
