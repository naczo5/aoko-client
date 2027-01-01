#pragma once
// modules/sprint_wtap.h
// Shared Sprint and WTap modules. WTap owns the tapped movement key(s) during
// its reset window; Sprint yields while that reset is active and owns the
// synthetic Sprint key.

#include "../bridge_config.h"
#include "../game/bridge_context.h"
#include "../game/game_view.h"

#include <windows.h>

namespace lc {
namespace game {

class SprintWTapModule {
public:
    SprintWTapModule();

    void tickWTap(BridgeContext& ctx, GameView& view, const lc::SharedConfig& cfg);
    void tickSprint(BridgeContext& ctx, GameView& view, const lc::SharedConfig& cfg);

    // Restore any synthetic keys best-effort, clear ownership and transient state.
    void reset(BridgeContext& ctx, GameView& view);
    // Remap / JVM teardown: drop ownership and state without touching JNI.
    void clearState(BridgeContext& ctx);

    bool wtapInReset() const { return wtapInReset_; }
    bool wtapPending() const { return wtapPending_; }
    bool sprintManaging() const { return sprintManaging_; }
    bool wtapBusy() const {
        return wtapPending_ || wtapInReset_ || wtapForwardReleased_ ||
            wtapBackPressed_ || wtapSneakPressed_;
    }

private:
    bool beginTap(BridgeContext& ctx, GameView& view, int mode);
    bool restoreTap(BridgeContext& ctx, GameView& view);
    bool attemptRestore(BridgeContext& ctx, GameView& view, DWORD nowMs);
    bool sampleAttackSignal(GameView& view, bool& freshAttack, bool& ready);
    void resetAttackSignal();
    void releaseSprint(BridgeContext& ctx, GameView& view);

    bool wtapPrevLmbDown_;
    bool wtapWasEnabled_;
    bool wtapPending_;
    bool wtapPendingConfirmed_;
    int wtapConfirmTick_;
    bool wtapConfirmTickKnown_;
    DWORD wtapConfirmMs_;
    bool wtapInReset_;
    bool wtapForwardReleased_;
    bool wtapBackPressed_;
    bool wtapSneakPressed_;
    int wtapTriggerTick_;
    DWORD wtapTriggerMs_;
    int wtapReleaseTick_;
    DWORD wtapReleaseMs_;
    DWORD wtapRestoreFailSinceMs_;
    bool wtapHaveLastRestore_;
    DWORD wtapLastRestoreMs_;
    bool wtapPrevCounterValid_;
    int wtapPrevCounter_;
    bool wtapPrevClickCounterValid_;
    int wtapPrevClickCounter_;
    bool wtapPrevSwingValid_;
    bool wtapPrevSwinging_;
    int wtapPrevSwingProgress_;
    bool sprintManaging_;
};

} // namespace game
} // namespace lc
