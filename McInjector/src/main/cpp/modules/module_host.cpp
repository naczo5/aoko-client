// modules/module_host.cpp
// Shared lifecycle, scheduling and teardown host for self-contained GameView
// modules used by both native bridges.

#include "module_host.h"

#include "../telemetry_schedule.h"

namespace lc {
namespace game {

bool SharedModuleHost::needsTick(const lc::SharedConfig& cfg,
                                 unsigned int nowMs) const {
    const bool noJumpDelayDue = (cfg.noJumpDelay || noJumpDelayWasEnabled_) &&
        (!cfg.noJumpDelay ||
         lc::IsTelemetryIntervalDue(nowMs, lastNoJumpDelayMs_, lc::kNoJumpDelayIntervalMs));
    const bool fullbrightDue = (cfg.fullbright || fullbright_.active()) &&
        lc::IsTelemetryIntervalDue(nowMs, lastFullbrightMs_, lc::kFullbrightIntervalMs);
    return noJumpDelayDue || fullbrightDue;
}

void SharedModuleHost::tick(BridgeContext& ctx, GameView& view,
                            const lc::SharedConfig& cfg, unsigned int nowMs) {
    const bool noJumpDelayDue = (cfg.noJumpDelay || noJumpDelayWasEnabled_) &&
        (!cfg.noJumpDelay ||
         lc::IsTelemetryIntervalDue(nowMs, lastNoJumpDelayMs_, lc::kNoJumpDelayIntervalMs));
    if (noJumpDelayDue) {
        noJumpDelay_.tick(ctx, view, cfg);
        lastNoJumpDelayMs_ = nowMs;
        noJumpDelayWasEnabled_ = cfg.noJumpDelay;
    }

    const bool fullbrightDue = (cfg.fullbright || fullbright_.active()) &&
        lc::IsTelemetryIntervalDue(nowMs, lastFullbrightMs_, lc::kFullbrightIntervalMs);
    if (fullbrightDue) {
        fullbright_.tick(ctx, view, cfg, nowMs);
        lastFullbrightMs_ = nowMs;
    }
}

void SharedModuleHost::considerSleep(unsigned int* sleepMs, unsigned int nowMs,
                                     const lc::SharedConfig& cfg) const {
    lc::ConsiderJobSleep(
        sleepMs, nowMs, lastNoJumpDelayMs_, lc::kNoJumpDelayIntervalMs,
        cfg.noJumpDelay || noJumpDelayWasEnabled_);
    lc::ConsiderJobSleep(
        sleepMs, nowMs, lastFullbrightMs_, lc::kFullbrightIntervalMs,
        cfg.fullbright || fullbright_.active());
}

void SharedModuleHost::resetAll(BridgeContext& ctx, GameView& view) {
    fullbright_.reset(ctx, view);
    noJumpDelayWasEnabled_ = false;
    ctx.setModuleStatus("nojumpdelay", "");
}

void SharedModuleHost::disableOnDisconnect(lc::SharedConfig& cfg) const {
    // Both placement workers read this config. The modern one keeps
    // running without a loader and must unwind any outstanding selection.
    cfg.clutchEnabled = false;
    cfg.fullbright = false;
    cfg.noJumpDelay = false;
}

bool SharedModuleHost::hasActiveWork() const {
    return fullbright_.active() || noJumpDelayWasEnabled_;
}

} // namespace game
} // namespace lc
