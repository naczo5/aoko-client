// modules/velocity.cpp
// Shared Velocity implementation used by both native bridges.

#include "velocity.h"

#include <cmath>
#include <cstdlib>
#include <string>

namespace lc {
namespace game {

namespace {

const unsigned long long kVelocityPendingWindowMs = 120;

} // namespace

VelocityModule::VelocityModule(VelocityMode mode)
    : mode_(mode), lastHurtTime_(0), pendingUntilMs_(0),
      pendingHScale_(1.0), pendingVScale_(1.0),
      baselineX_(0.0), baselineY_(0.0), baselineZ_(0.0),
      prevX_(0.0), prevY_(0.0), prevZ_(0.0), prevValid_(false) {}

int VelocityModule::lastHurtTime() const {
    LockGuard lock(mutex_);
    return lastHurtTime_;
}

bool VelocityModule::hasPending() const {
    LockGuard lock(mutex_);
    return pendingUntilMs_ != 0 || lastHurtTime_ != 0;
}

bool VelocityModule::pendingWindowActive() const {
    LockGuard lock(mutex_);
    return pendingUntilMs_ != 0;
}

void VelocityModule::resetAllLocked() {
    lastHurtTime_ = 0;
    pendingUntilMs_ = 0;
    pendingHScale_ = 1.0;
    pendingVScale_ = 1.0;
    baselineX_ = 0.0;
    baselineY_ = 0.0;
    baselineZ_ = 0.0;
    prevX_ = 0.0;
    prevY_ = 0.0;
    prevZ_ = 0.0;
    prevValid_ = false;
}

void VelocityModule::tick(BridgeContext& ctx, GameView& view,
                          const lc::SharedConfig& cfg) {
    LockGuard lock(mutex_);
    if (mode_ == VelocityMode::ModernPending) {
        tickModernLocked(ctx, view, cfg);
        return;
    }
    tickLegacyLocked(view, cfg);
}

void VelocityModule::tickLegacyLocked(GameView& view,
                                      const lc::SharedConfig& cfg) {
    if (!cfg.velocityEnabled) {
        lastHurtTime_ = 0;
        return;
    }

    int hurtTime = 0;
    if (!view.readHurtTime(hurtTime)) {
        // Mapping missing / player unavailable: do not overwrite the last
        // sampled hurtTime, otherwise No Hurt Cam and the next hit edge see a
        // fabricated baseline.
        return;
    }

    const bool newHit = (hurtTime > 0 && hurtTime > lastHurtTime_);
    if (newHit && (std::rand() % 100) < cfg.velocityChance) {
        MotionState motion;
        if (view.readMotion(motion)) {
            const double horizMag =
                std::sqrt(motion.x * motion.x + motion.z * motion.z);
            const bool looksLikeKnockback = (horizMag > 0.04 || std::fabs(motion.y) > 0.04);
            if (looksLikeKnockback &&
                (cfg.velocityHorizontal != 100 || cfg.velocityVertical != 100)) {
                const double hScale =
                    static_cast<double>(cfg.velocityHorizontal) / 100.0;
                const double vScale =
                    static_cast<double>(cfg.velocityVertical) / 100.0;
                motion.x *= hScale;
                motion.y *= vScale;
                motion.z *= hScale;
                motion.valid = true;
                view.writeMotion(motion);
            }
        }
    }

    lastHurtTime_ = hurtTime;
}

void VelocityModule::tickModernLocked(BridgeContext& ctx, GameView& view,
                                      const lc::SharedConfig& cfg) {
    const RuntimeFlags flags = view.runtimeFlags();
    // A pending knockback scale belongs to one hit only. Disabling the module
    // or crossing a world boundary must not let it survive into a later hit.
    if (!cfg.velocityEnabled || flags.worldTransitionActive) {
        pendingUntilMs_ = 0;
        prevValid_ = false;
    }

    int hurtTime = 0;
    if (!view.readHurtTime(hurtTime)) {
        // Mapping missing / player unavailable: keep the last sampled hurtTime.
        return;
    }

    double vx = 0.0;
    double vy = 0.0;
    double vz = 0.0;
    bool haveVelocity = false;
    MotionState motion;
    if (view.readMotion(motion) &&
        std::isfinite(motion.x) && std::isfinite(motion.y) &&
        std::isfinite(motion.z)) {
        vx = motion.x;
        vy = motion.y;
        vz = motion.z;
        haveVelocity = true;
    }

    const bool newHit = (hurtTime > 0 && hurtTime > lastHurtTime_);
    const unsigned long long nowMs = GetTickCount64();
    if (cfg.velocityEnabled && newHit) {
        const int rv = std::rand() % 100;
        const bool applyThisHit = (rv < cfg.velocityChance);
        if (applyThisHit && haveVelocity &&
            (cfg.velocityHorizontal != 100 || cfg.velocityVertical != 100)) {
            pendingUntilMs_ = nowMs + kVelocityPendingWindowMs;
            pendingHScale_ = static_cast<double>(cfg.velocityHorizontal) / 100.0;
            pendingVScale_ = static_cast<double>(cfg.velocityVertical) / 100.0;
            baselineX_ = prevValid_ ? prevX_ : vx;
            baselineY_ = prevValid_ ? prevY_ : vy;
            baselineZ_ = prevValid_ ? prevZ_ : vz;
        } else {
            pendingUntilMs_ = 0;
        }
    }

    if (cfg.velocityEnabled && haveVelocity && pendingUntilMs_ != 0) {
        if (nowMs <= pendingUntilMs_) {
            const double dx = vx - baselineX_;
            const double dy = vy - baselineY_;
            const double dz = vz - baselineZ_;
            const double deltaHorizSq = dx * dx + dz * dz;
            // Scale only the incoming delta relative to the pre-hit sample. A
            // glancing knockback with resistance can be tiny, and scaling the
            // delta keeps ordinary walking momentum untouched.
            const bool looksLikeKnockback =
                (deltaHorizSq > 1.0e-6 || std::fabs(dy) > 1.0e-4);
            if (looksLikeKnockback) {
                const double outX = baselineX_ + dx * pendingHScale_;
                const double outY = baselineY_ + dy * pendingVScale_;
                const double outZ = baselineZ_ + dz * pendingHScale_;

                MotionState out;
                out.x = outX;
                out.y = outY;
                out.z = outZ;
                out.valid = true;
                view.writeMotion(out);

                ctx.log("Velocity: Applied knockback reduction: H=" +
                        std::to_string(pendingHScale_) +
                        " V=" + std::to_string(pendingVScale_) +
                        " (deltaHoriz=" + std::to_string(std::sqrt(deltaHorizSq)) +
                        ", dvy=" + std::to_string(dy) + ")");
                pendingUntilMs_ = 0;
                vx = outX;
                vy = outY;
                vz = outZ;
            }
        } else {
            pendingUntilMs_ = 0;
        }
    }

    if (cfg.velocityEnabled && haveVelocity) {
        prevX_ = vx;
        prevY_ = vy;
        prevZ_ = vz;
        prevValid_ = true;
    } else if (!cfg.velocityEnabled) {
        prevValid_ = false;
    }

    // No Hurt Cam zeroes hurtTime, so it must not be used to cancel the pending
    // window; the time window above is the lifetime. Keep the next hit
    // detectable when the field is cleared.
    if (hurtTime == 0 && !cfg.noHurtCam) {
        pendingUntilMs_ = 0;
    }

    lastHurtTime_ = hurtTime;
}

void VelocityModule::reset(BridgeContext& ctx, GameView& view) {
    (void)ctx;
    (void)view;
    LockGuard lock(mutex_);
    resetAllLocked();
}

void VelocityModule::clearState(BridgeContext& ctx) {
    (void)ctx;
    LockGuard lock(mutex_);
    resetAllLocked();
}

} // namespace game
} // namespace lc
