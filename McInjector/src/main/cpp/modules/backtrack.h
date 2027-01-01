#pragma once

#include "../bridge_config.h"
#include "../game/bridge_context.h"
#include "../game/game_view.h"
#include "../jni_core/defining_loader.h"
#include <jni.h>

namespace lc {
namespace game {

struct BacktrackMarker {
    double x = 0, y = 0, z = 0;
    ULONGLONG sampled = 0;
};

// One worker per bridge. Only the marker is shared with the present thread.
class BacktrackModule {
public:
    // Bridge brief click gaps (1.9+ sword cooldown taps, 1.8.9 jitter/autoclicker)
    // and crosshair slips / knockback beyond 3.0 blocks while actively fighting.
    // Matches the one-second combat retention used by peer clients.
    static constexpr ULONGLONG kEngagementWindowMs = 1000;

    bool active() const { return polling_ || failed_ || trackedTarget_ != nullptr; }
    void reset(JNIEnv* env, BridgeContext& ctx);
    void shutdown(JNIEnv* env, BridgeContext& ctx);
    bool marker(BacktrackMarker& out);

    template<class View>
    void tick(JNIEnv* env, BridgeContext& ctx, View& view, const SharedConfig& cfg,
              jobject loader, jobject mc, jfieldID playerField, bool blocked) {
        const RuntimeFlags flags = view.runtimeFlags();
        if (!cfg.backtrackEnabled || blocked || !flags.mapped || !flags.inWorld ||
            !flags.focused || flags.screenOpen || flags.worldTransitionActive ||
            flags.breakingBlock || !mc || !playerField) {
            reset(env, ctx);
            return;
        }
        if (failed_ && GetTickCount() - failureMs_ < 2000) return;
        PlayerState me;
        if (!canTrack(view, cfg) || !view.readPlayer(me) || !me.positionValid) {
            reset(env, ctx);
            return;
        }
        if (env->PushLocalFrame(16) < 0) {
            env->ExceptionClear();
            reset(env, ctx);
            return;
        }
        CrosshairInfo hit;
        jobject target = nullptr;
        jobject player = env->GetObjectField(mc, playerField);
        if (env->ExceptionCheck()) { env->ExceptionClear(); player = nullptr; }
        const bool attackDown = view.rawKeyDown(RawKey::LeftMouse);
        const bool hitEntity = player && view.readCrosshairTarget(hit, &target) && target &&
            hit.entityHit && hit.entityIdValid && !hit.blockHit;
        const ULONGLONG now = GetTickCount64();
        const bool hitRemotePlayer = attackDown && hitEntity && isRemotePlayerTarget(env, target);
        if (hitRemotePlayer) {
            setTrackedTarget(env, target, hit.entityId, now);
        } else if (trackedTarget_ && now - lastEngageMs_ > kEngagementWindowMs) {
            reset(env, ctx);
        }
        if (player && trackedTarget_) {
            jobject gameLoader = helper_ ? nullptr : DefiningLoader(env, mc);
            update(env, ctx, gameLoader ? gameLoader : loader, player, trackedTarget_, trackedId_, me, cfg);
        } else {
            reset(env, ctx);
        }
        env->PopLocalFrame(nullptr);
    }

private:
    bool canTrack(GameView& view, const SharedConfig& cfg);
    bool isRemotePlayerTarget(JNIEnv* env, jobject target);
    void setTrackedTarget(JNIEnv* env, jobject target, int id, ULONGLONG now);
    void clearTrackedTarget(JNIEnv* env);
    bool load(JNIEnv* env, jobject loader);
    void update(JNIEnv* env, BridgeContext& ctx, jobject loader, jobject player,
                jobject target, int id, const PlayerState& me, const SharedConfig& cfg);
    jclass helper_ = nullptr;
    jmethodID poll_ = nullptr;
    jclass remotePlayerClass_ = nullptr;
    jobject trackedTarget_ = nullptr;
    int trackedId_ = 0;
    ULONGLONG lastEngageMs_ = 0;
    ULONGLONG holdStartedMs_ = 0;
    bool polling_ = false, observedHold_ = false, failed_ = false;
    DWORD failureMs_ = 0;
    Mutex mutex_;
    BacktrackMarker marker_;
};

} // namespace game
} // namespace lc
