// modules/fullbright.cpp
// Shared Fullbright implementation used by both native bridges.

#include "fullbright.h"

#include <algorithm>
#include <cmath>

namespace lc {
namespace game {

constexpr float FullbrightModule::kTargetGamma;

bool FullbrightModule::active() const {
    LockGuard lock(mutex_);
    return hasSaved_;
}

bool FullbrightModule::restoreImmediateLocked(GameView& view) {
    if (!hasSaved_) return true;

    float current = 0.0f;
    if (!view.readGamma(current) || !std::isfinite(current)) {
        return false;
    }

    // Manual input wins: only restore if gamma still matches what we wrote.
    const bool matchesOwned =
        std::fabs(current - lastWrittenGamma_) <= kManualEditEpsilon ||
        std::fabs(current - kTargetGamma) <= kManualEditEpsilon;
    if (!matchesOwned) {
        hasSaved_ = false;
        hasLastTickMs_ = false;
        return true;
    }

    if (!view.writeGamma(originalGamma_)) {
        return false;
    }
    hasSaved_ = false;
    hasLastTickMs_ = false;
    return true;
}

void FullbrightModule::reset(BridgeContext& ctx, GameView& view) {
    LockGuard lock(mutex_);
    if (!hasSaved_) {
        hasLastTickMs_ = false;
        ctx.setModuleStatus("fullbright", "");
        return;
    }
    // Best-effort restore on detach/world leave; clear state either way so we
    // never carry a stale saved gamma into a different world or session.
    restoreImmediateLocked(view);
    hasSaved_ = false;
    hasLastTickMs_ = false;
    ctx.setModuleStatus("fullbright", "");
}

void FullbrightModule::tick(BridgeContext& ctx, GameView& view,
                            const lc::SharedConfig& cfg, unsigned int nowMs) {
    LockGuard lock(mutex_);

    const double elapsedSec = hasLastTickMs_
        ? (std::min)(0.25, static_cast<double>(static_cast<unsigned int>(nowMs - lastTickMs_)) / 1000.0)
        : 0.0;
    lastTickMs_ = nowMs;
    hasLastTickMs_ = true;

    if (!cfg.fullbright) {
        if (!hasSaved_) {
            ctx.setModuleStatus("fullbright", "");
            return;
        }
        const RuntimeFlags flags = view.runtimeFlags();
        if (!flags.mapped) return;

        float current = 0.0f;
        if (!view.readGamma(current) || !std::isfinite(current)) {
            ctx.logRateLimited("fullbright-read",
                "Fullbright: could not read gamma during restore.", 5000);
            return;
        }

        const bool matchesOwned =
            std::fabs(current - lastWrittenGamma_) <= kManualEditEpsilon ||
            std::fabs(current - kTargetGamma) <= kManualEditEpsilon;
        if (!matchesOwned) {
            // User edited gamma directly; keep their choice.
            hasSaved_ = false;
            hasLastTickMs_ = false;
            ctx.setModuleStatus("fullbright", "");
            return;
        }

        const float next = lastWrittenGamma_ - static_cast<float>(elapsedSec * kRampPerSecond);
        if (next <= originalGamma_) {
            if (!view.writeGamma(originalGamma_)) {
                ctx.logRateLimited("fullbright-write",
                    "Fullbright: could not restore gamma.", 5000);
                return;
            }
            hasSaved_ = false;
            hasLastTickMs_ = false;
            ctx.setModuleStatus("fullbright", "");
            return;
        }

        if (!view.writeGamma(next)) {
            ctx.logRateLimited("fullbright-write",
                "Fullbright: could not step gamma down.", 5000);
            return;
        }
        lastWrittenGamma_ = next;
        return;
    }

    const RuntimeFlags flags = view.runtimeFlags();
    if (!flags.mapped) return;

    float current = 0.0f;
    if (!view.readGamma(current) || !std::isfinite(current)) {
        ctx.setModuleStatus("fullbright", "Missing options.gamma mapping");
        return;
    }
    ctx.setModuleStatus("fullbright", "");

    if (!hasSaved_) {
        originalGamma_ = current;
        lastWrittenGamma_ = current;
        hasSaved_ = true;
    }

    float next = lastWrittenGamma_;
    if (lastWrittenGamma_ < kTargetGamma) {
        next = (std::min)(kTargetGamma, lastWrittenGamma_ + static_cast<float>(elapsedSec * kRampPerSecond));
    }

    // Re-apply target if something outside lowered it while enabled.
    if (next != lastWrittenGamma_ || current < kTargetGamma - kManualEditEpsilon) {
        const float targetWrite = (next < kTargetGamma) ? next : kTargetGamma;
        if (std::fabs(targetWrite - current) > 1e-4f) {
            if (!view.writeGamma(targetWrite)) {
                ctx.logRateLimited("fullbright-write",
                    "Fullbright: could not write gamma.", 5000);
                return;
            }
        }
        lastWrittenGamma_ = targetWrite;
    }
}

} // namespace game
} // namespace lc
