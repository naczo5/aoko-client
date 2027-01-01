// modules/speed_bridge.cpp
// Shared SpeedBridge implementation used by both native bridges.

#include "speed_bridge.h"

#include <cmath>
#include <string>

namespace lc {
namespace game {

namespace {

double SupportProbeDistance(const lc::SharedConfig& cfg) {
    // Safety 20..250 -> edge probe distance (linear). Lower = sneak later = faster.
    double t = (static_cast<double>(cfg.speedBridgeDelayMs) - 20.0) / 230.0;
    if (t < 0.0) t = 0.0;
    if (t > 1.0) t = 1.0;
    return 0.09 + (0.36 * t);
}

} // namespace

void SpeedBridgeModule::resetTracking() {
    haveLastPos_ = false;
    lastX_ = 0.0;
    lastZ_ = 0.0;
    dirX_ = 0;
    dirZ_ = 0;
    wasEdge_ = false;
    lastEdgeMs_ = 0;
}

void SpeedBridgeModule::updateDirection(double posX, double posZ) {
    if (!haveLastPos_) {
        haveLastPos_ = true;
        lastX_ = posX;
        lastZ_ = posZ;
        return;
    }
    const double dx = posX - lastX_;
    const double dz = posZ - lastZ_;
    lastX_ = posX;
    lastZ_ = posZ;

    const double movementEpsilon = 0.0008;
    const double ax = std::fabs(dx);
    const double az = std::fabs(dz);
    if (ax < movementEpsilon && az < movementEpsilon) return;

    int dirX = 0;
    int dirZ = 0;
    if (ax >= az * 0.65) dirX = (dx > 0.0) ? 1 : -1;
    if (az >= ax * 0.65) dirZ = (dz > 0.0) ? 1 : -1;
    dirX_ = dirX;
    dirZ_ = dirZ;
}

bool SpeedBridgeModule::edgeUnsupported(GameView& view,
                                        const lc::SharedConfig& cfg,
                                        const PlayerState& player) {
    if (dirX_ == 0 && dirZ_ == 0) {
        wasEdge_ = false;
        return false;
    }
    const double probe = SupportProbeDistance(cfg);
    const double sx = player.x + static_cast<double>(dirX_) * probe;
    const double sz = player.z + static_cast<double>(dirZ_) * probe;
    const double sy = player.y - 0.05;
    const bool atEdge = !view.isSolidBlockAt(sx, sy, sz);

    const DWORD nowMs = GetTickCount();
    const DWORD edgeHoldMs = 40;
    if (atEdge) {
        wasEdge_ = true;
        lastEdgeMs_ = nowMs;
        return true;
    }
    if (wasEdge_ && (nowMs - lastEdgeMs_) < edgeHoldMs) {
        return true;
    }
    wasEdge_ = false;
    return false;
}

void SpeedBridgeModule::setSneak(BridgeContext& ctx, GameView& view, bool shouldSneak) {
    if (shouldSneak) {
        const bool hadOwnership = managingSneak_;
        if (!ctx.ownership().acquire(Resource::Sneak, Owner::SpeedBridge)) return;
        if (!view.setBoundKeyPressed(BoundKey::Sneak, true)) {
            if (!hadOwnership) ctx.ownership().release(Resource::Sneak, Owner::SpeedBridge);
            return;
        }
        managingSneak_ = true;
        releasePending_ = false;
        return;
    }
    if (!managingSneak_) {
        releasePending_ = false;
        return;
    }
    if (view.setBoundKeyPressed(BoundKey::Sneak, false)) {
        managingSneak_ = false;
        releasePending_ = false;
        ctx.ownership().release(Resource::Sneak, Owner::SpeedBridge);
        return;
    }
    if (!releasePending_) {
        releasePending_ = true;
        ctx.log("SpeedBridge: sneak release pending; retrying on the next tick.");
    }
}

void SpeedBridgeModule::releaseSneak(BridgeContext& ctx, GameView& view) {
    if (!managingSneak_) {
        releasePending_ = false;
        return;
    }
    if (view.boundKeyDown(BoundKey::Sneak)) {
        managingSneak_ = false;
        releasePending_ = false;
        ctx.ownership().release(Resource::Sneak, Owner::SpeedBridge);
        return;
    }
    if (view.setBoundKeyPressed(BoundKey::Sneak, false)) {
        managingSneak_ = false;
        releasePending_ = false;
        ctx.ownership().release(Resource::Sneak, Owner::SpeedBridge);
        return;
    }
    if (!releasePending_) {
        releasePending_ = true;
        ctx.log("SpeedBridge: sneak release pending; retrying on the next tick.");
    }
}

void SpeedBridgeModule::tick(BridgeContext& ctx, GameView& view,
                             const lc::SharedConfig& cfg) {
    const RuntimeFlags flags = view.runtimeFlags();
    bool shouldRun = cfg.speedBridge && flags.mapped && flags.inWorld &&
                     !view.screenOpen() &&
                     (!cfg.speedBridgeBlockOnly || flags.holdingBlock);
    if (shouldRun && cfg.speedBridgeHoldingShiftOnly &&
        !view.boundKeyDown(BoundKey::Sneak)) {
        shouldRun = false;
    }

    if (!shouldRun) {
        resetTracking();
        releaseSneak(ctx, view);
        if (!haveLogged_ || loggedSneak_) {
            haveLogged_ = true;
            loggedSneak_ = false;
            ctx.log("SpeedBridge: idle (released)");
        }
        return;
    }

    PlayerState player;
    if (!view.readPlayer(player) || !player.available ||
        !player.positionValid || !player.rotationValid) {
        resetTracking();
        releaseSneak(ctx, view);
        return;
    }

    if (cfg.speedBridgeLookingDownOnly && player.pitch < 60.0f) {
        resetTracking();
        releaseSneak(ctx, view);
        return;
    }

    // Fail open: if the onGround mapping is unavailable, assume grounded.
    // While airborne the edge probe is unreliable: keep tracking direction but
    // leave the sneak key untouched; the probe resumes on landing.
    bool onGround = true;
    const bool haveGround = view.readOnGround(onGround);
    if (haveGround && !onGround) {
        updateDirection(player.x, player.z);
        return;
    }

    updateDirection(player.x, player.z);
    const bool shouldSneak = edgeUnsupported(view, cfg, player);
    setSneak(ctx, view, shouldSneak);

    if (!haveLogged_ || shouldSneak != loggedSneak_) {
        haveLogged_ = true;
        loggedSneak_ = shouldSneak;
        ctx.log(std::string("SpeedBridge: sneak=") + (shouldSneak ? "1" : "0"));
    }
}

void SpeedBridgeModule::shutdown(BridgeContext& ctx, GameView& view) {
    releaseSneak(ctx, view);
    resetTracking();
}

void SpeedBridgeModule::clearState(BridgeContext& ctx) {
    ctx.ownership().release(Resource::Sneak, Owner::SpeedBridge);
    managingSneak_ = false;
    releasePending_ = false;
    resetTracking();
}

} // namespace game
} // namespace lc
