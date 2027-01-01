#pragma once
// modules/block_in.h
// Shared BlockIn module: user-triggered cover placement driven through GameView
// under exclusive Hotbar/UseItem/Look ownership. A roof without existing
// support needs one Jump pulse after the walls are built.

#include "../block_in_core.h"
#include "../bridge_config.h"
#include "../game/bridge_context.h"
#include "../game/game_view.h"
#include "../win_sync.h"

#include <windows.h>

#include <atomic>

namespace lc {
namespace game {

// Actions that can hold the hand, hotbar, or a competing transaction. Any
// active flag keeps BlockIn from starting a new run; the subset that owns the
// hotbar also clears an in-flight selection through the bridges.
struct BlockInBusy {
    bool killAuraBlocking = false;
    bool autoRod = false;
    bool throwPot = false;
    bool autoHeal = false;
    bool autoTool = false;
    bool autoCrystal = false;
    bool autoCrystalPlacePending = false;
    bool anchorAura = false;
    bool autoTotem = false;
    bool autoMace = false;

    bool any() const {
        return killAuraBlocking || autoRod || throwPot || autoHeal ||
               autoTool || autoCrystal || autoCrystalPlacePending ||
               anchorAura || autoTotem || autoMace;
    }
};

// Shared BlockIn state machine on GameView + block_in_core.h. The sequence,
// timing, trigger and ownership state live behind a mutex; active_, the queued
// request flag and the pending-wait flag are atomic for cross-thread
// status/overlay/socket readers and cancellation. Only the worker thread calls
// tick.
class BlockInModule {
public:
    BlockInModule();

    BlockInModule(const BlockInModule&) = delete;
    BlockInModule& operator=(const BlockInModule&) = delete;

    // Socket-thread safe: requests one BlockIn run, or cancels the active run
    // when consumed while one is already in flight. The tick consumes it.
    void requestRun();
    // Socket-thread safe: drops any queued or waiting trigger and its idle
    // status. An active run keeps its ownership/restore sequence untouched.
    void cancelPending(BridgeContext& ctx);

    // True while a run is active or a requested run is waiting for a busy
    // owner / unavailable precondition.
    bool active() const;
    bool pending() const;

    void tick(BridgeContext& ctx, GameView& view, const lc::SharedConfig& cfg,
              const BlockInBusy& busy = BlockInBusy());

    // World leave / disable / detach: restore the owned slot and look best-
    // effort, release ownership, clear the run and any pending trigger.
    void reset(BridgeContext& ctx, GameView& view);

    // Remap / JVM teardown: drop state, ownership and pending trigger without
    // touching JNI.
    void clearState(BridgeContext& ctx);

    // Drops cached BlockIn mapping ids in the view (JNI teardown path).
    void resetMappings(GameView& view);

private:
    void releaseOwnership(BridgeContext& ctx);
    void beginRestore(GameView& view, int tick);
    void finishRun(BridgeContext& ctx, const char* status = "");
    void abortRun(BridgeContext& ctx, GameView& view);

    bool aimNextTarget(BridgeContext& ctx, GameView& view,
                       const lc::SharedConfig& cfg, int tick,
                       const blockin::BlockPos& origin,
                       const blockin::Vec3& feet,
                       const blockin::Vec3& eye,
                       double yaw, double pitch,
                       const blockin::BlockPos* ignored, int ignoredCount);
    bool preAimTarget(GameView& view, const lc::SharedConfig& cfg, int tick,
                      const blockin::PlacementTarget& target,
                      const blockin::Vec3& aimEye,
                      double yaw, double pitch);
    void tryClickCurrentTarget(BridgeContext& ctx, GameView& view,
                               const lc::SharedConfig& cfg, int tick,
                               const blockin::BlockPos& origin,
                               const blockin::Vec3& feet,
                               const blockin::Vec3& eye,
                               const blockin::BlockPos* ignored,
                               int ignoredCount,
                               bool fastCrosshairPoll = false);

    bool startRoof(GameView& view, BridgeContext& ctx, int tick);
    void releaseJump(GameView& view);

    Ownership::Lease lookLease_;
    Ownership::Lease jumpLease_;
    bool roofAttempted_ = false;
    DWORD roofWaitStartMs_ = 0;
    int roofWaitStartTick_ = 0;
    bool roofEdgeClicked_ = false;
    int jumpTick_ = 0;
    DWORD jumpMs_ = 0;
    bool hasClicked_ = false;
    int lastClickTick_ = 0;
    bool advancedCurrentUse_ = false;
    bool hasLastPlaceCell_ = false;
    blockin::BlockPos lastPlaceCell_;
    bool awaitingCrosshair_ = false;
    int crosshairWaitStartTick_ = 0;
    mutable Mutex mutex_;
    blockin::Sequence state_;
    std::atomic<bool> active_;
    std::atomic<bool> triggerRequested_;
    std::atomic<bool> pendingTrigger_;
    DWORD startedAtMs_;
    DWORD waitStartMs_;
    int lastTick_;
    bool hasBodyYaw_;
    double originalBodyYaw_;
};

} // namespace game
} // namespace lc
