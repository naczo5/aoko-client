#pragma once
// modules/jump_reset.h
// Shared JumpReset module: hurt-edge trigger, configurable delay/hold/cooldown,
// optional filters, synthetic jump press with bounded release retry and
// exclusive Jump ownership.

#include "../bridge_config.h"
#include "../game/bridge_context.h"
#include "../game/game_view.h"

#include <windows.h>

#include <string>

namespace lc {
namespace game {

class JumpResetModule {
public:
    JumpResetModule();

    void tick(BridgeContext& ctx, GameView& view, const lc::SharedConfig& cfg);
    void reset(BridgeContext& ctx, GameView& view);
    void clearState(BridgeContext& ctx);

    bool busy() const {
        return pending_ || holding_ || prevHurt_ != 0 || seenHurt_ != 0 ||
            !lastStatus_.empty();
    }
    bool holding() const { return holding_; }
    bool pending() const { return pending_; }
    int prevHurt() const { return prevHurt_; }
    int seenHurt() const { return seenHurt_; }

private:
    bool pressJump(BridgeContext& ctx, GameView& view, DWORD nowMs,
                   bool haveTick, int tick, int holdMs);
    bool attemptRelease(BridgeContext& ctx, GameView& view, DWORD nowMs);
    void setStatus(BridgeContext& ctx, const std::string& status, DWORD nowMs);

    bool pending_;
    bool pendingKnockbackSatisfied_;
    bool holding_;
    int prevHurt_;
    int seenHurt_;
    int triggerTick_;
    bool triggerTickKnown_;
    DWORD triggerMs_;
    int triggerDelayTicks_;
    int pendingHoldMs_;
    int pressTick_;
    bool pressTickKnown_;
    DWORD pressMs_;
    int pressHoldMs_;
    DWORD restoreFailSinceMs_;
    bool haveLastRestore_;
    DWORD lastRestoreMs_;
    std::string lastStatus_;
    DWORD statusSetMs_;
};

} // namespace game
} // namespace lc
