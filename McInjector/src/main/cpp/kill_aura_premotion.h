#pragma once

#include <jni.h>
#include <string>

namespace lc { namespace game { class Ownership; } }

namespace ka_premotion {

// PreMotion Silent for KillAura — OpenMyau-Plus aligned
// (https://github.com/IamNespola/OpenMyau-Plus):
// OpenMyau Silent temporarily overrides look only while the walking/motion
// packet is built, then restores the client camera. LockView alone moves the camera.
//
// Shared neutral JVMTI broker: use a walking-method breakpoint when available;
// late-attached JVMs use a schema-preserving outbound packet retransformation.
// The tiny native callback class is generated in memory (no Java-agent artifact).

typedef bool (*AttackHandler)(JNIEnv* env, jobject selfPlayer, jobject target);

// Per-tick resource gate invoked once per outbound movement packet, strictly
// between two C03s, before a queued attack fires. The bridge executes its
// auto-block / slot actions here and returns false to deny the attack on that
// tick (Rise-style discipline: an attack never shares a server tick with
// use-item/dig/slot packets).
typedef bool (*AttackGateHandler)(JNIEnv* env, jobject selfPlayer);

enum HookBackend {
    HOOK_UNAVAILABLE = 0,
    HOOK_BREAKPOINT = 1,
    HOOK_PACKET_RETRANSFORM = 2
};

void Install(JavaVM* vm, void (*logger)(const std::string&));
// Bounded callback drain. Returns false when callbacks are still in flight;
// the suspended flag stays set and JNI globals stay intact for a later retry.
bool Shutdown(JNIEnv* env);
void RefreshTargets(JNIEnv* env);

// Bind rotation field IDs resolved by the bridge (may be null for optional head/body).
void BindRotationFields(jfieldID yaw, jfieldID pitch, jfieldID yawHead, jfieldID renderYawOffset);

// Optional player position fields (1.8.9) for tick-level teleport-jump fallback.
void BindPlayerPositionFields(jfieldID posX, jfieldID posY, jfieldID posZ);

// Modern bridges expose getX/getY/getZ methods instead of raw position fields.
// Used by the same tick-level teleport-jump fallback when fields are absent.
void BindPlayerPositionMethods(jmethodID getX, jmethodID getY, jmethodID getZ);

// Optional vanilla movement cache fields (lastYawClient / lastPitchClient).
// When bound, a near-camera silent look that the server has not observed yet
// dirties the yaw cache so vanilla emits a look packet instead of status-only.
void BindPlayerLookSyncFields(jfieldID lastYaw, jfieldID lastPitch);

// Modern bridges often expose getYRot/setYRot instead of raw fields.
// Used when BindRotationFields yaw/pitch are null.
void BindRotationMethods(jmethodID getYaw, jmethodID getPitch,
                         jmethodID setYaw, jmethodID setPitch,
                         jmethodID setBodyYaw /* may be null */);

// When local-variable JVMTI access is unavailable, walking Premotion reads MC.thePlayer.
void BindMcPlayerLookup(jobject mcInstanceGlobal, jfieldID thePlayerField);

// Retained adapter binding for mapping diagnostics; the clean broker stamps the player.
void BindC03LookFields(jclass c03ClassGlobal, jfieldID yawField, jfieldID pitchField,
                       jfieldID hasRotField /* may be null */);

// Bridge registers attack handler (1.8.9: OpenMyau C0A→sync→C02→local;
// modern: MultiPlayerGameMode.attack).
void SetAttackHandler(AttackHandler handler);

// Bridge registers the per-tick auto-block/attack permission gate. May be null.
void SetAttackGate(AttackGateHandler handler);

// Resolves/arms the breakpoint or packet-retransformation backend.
bool ArmSendQueueHook(JNIEnv* env, jclass netHandlerClass, bool modern = false);

// Called from the KillAura update loop (TCP/JNI thread). Not from JVMTI callbacks.
void SetSilentCombatAngles(bool silentEngaged, float yaw, float pitch, float bodyYaw, bool valid);
// Visible rotation (Legit/LockView): publish the desired look from the worker;
// the client tick hook applies it before MovementInput/travel (after the
// previous C03), never from the 50 ms worker thread.
void SetVisibleCombatAngles(bool engaged, float yaw, float pitch, float bodyYaw, bool valid);
// MoveFix: when enabled, silent combat angles are stamped on the local player
// at tick entry before MovementInput/travel so movement prediction matches C03.
void SetSilentTickStamp(bool enabled);
// Modern Silent corrects the sampled keyboard direction before sprint/travel.
void SetMoveFix(int mode);
bool ArmMoveFix(JNIEnv* env, jclass keyboard, lc::game::Ownership& ownership);
// Last look observed on an outbound movement packet / walking tick.
bool LastObservedLook(float* yaw, float* pitch);

// Auxiliary server-side angle channel for a module that needs a rotation without
// owning KillAura's silent state (AutoCrystal). The outbound packet hook rewrites
// the look of a movement packet with these angles only while KillAura's silent
// state is not engaged, so KillAura always wins when both want the packet.
// Returns the sequence immediately before publication.
// `engaged` false clears the claim; a world change clears it too.
long long SetAuxiliaryAngles(bool engaged, float yaw, float pitch);
// True when at least one backend can deliver an auxiliary angle: the walking
// stamp (breakpoint backend) or the outbound packet rewrite (send-queue backend).
bool IsAuxiliaryAngleReady();
// Last command observed by the chosen backend. The send hook runs at
// method entry, so the caller still has to wait for dispatch to finish.
long long AuxiliaryAppliedSequence();
// Complete a near-camera auxiliary command only when the published command
// and requested angle agree; false means the caller must force a look packet.
bool TryCompleteAuxiliaryAngle(float yaw, float pitch);

// Queue a packet attack to fire on the next outbound look/move packet (or walking entry).
// The attack is held until a movement packet has delivered the current rotation
// (see ResetAttackReadiness), so the first hit after acquisition/switch cannot
// precede the look packet that justifies it.
bool QueueAttack(JNIEnv* env, jobject target);
bool AttackPending();
void NoteBlockReleased();
void ClearPendingAttack(JNIEnv* env);
// Clear the delivered-rotation latch. Call from KillAura when target/rotation
// state resets; queued attacks wait one movement packet for delivery.
void ResetAttackReadiness();
// Whether the active rotation mode depends on movement/use look packets
// (all modes except Rotations=None). The packet backend needs it to know
// whether a status-only/position-only packet can arm a queued attack.
void SetRotationDependent(bool dependent);

// World/server switches (config phase, loading screens) tear down player/C03 JNI
// while the send-queue hook can still fire. Suspend stops accepting callbacks
// immediately and drains in-flight callbacks with a bounded wait. Returns true
// only when the drain completed and the JNI-bound state was cleared; false
// means the suspended flag is set but cleanup is deferred (callers must not
// delete/null bridge globals Premotion callbacks may still read) and should be
// retried later. Remove g_jniRemapMtx before calling.
bool SuspendForWorldChange(JNIEnv* env);
// Non-blocking retry for an earlier deferred suspend cleanup: completes the
// cleanup as soon as the callback count reaches zero.
bool RetrySuspendCleanup(JNIEnv* env);
// Re-opens Premotion callbacks after a world-change resume. Returns false when
// teardown is still busy/deferred (suspend drain, pending cleanup or shutdown);
// callers must not resume while the bridge transition gate is active and may
// retry when this returns false.
bool ResumeAfterWorldChange();
bool IsSuspended();
bool IsSuspendCleanupPending();

bool IsReady();
bool IsOperational();
HookBackend GetBackend();
unsigned long long LastMovementCallbackMs();
bool InstallFailed();
bool IsSendQueueHookReady();

} // namespace ka_premotion
