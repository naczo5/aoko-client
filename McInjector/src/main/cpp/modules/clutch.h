#pragma once

#include "../block_in_core.h"
#include "../bridge_config.h"
#include "../game/bridge_context.h"
#include "../game/game_view.h"

#include <atomic>

namespace lc {
namespace game {

// Worker-owned. The bridge may also cancel during a remap or teardown.
class ClutchModule {
public:
    bool active() const { return active_.load(); }
    void setManualHold(bool held) { manualHold_.store(held); }
    void tick(BridgeContext& ctx, GameView& view, const SharedConfig& cfg,
              DWORD now, bool busy);
    void reset(GameView& view);
    void clearState();

private:
    void finish(GameView* view, BridgeContext* ctx = nullptr, const char* reason = nullptr);
    void abandonPlan(GameView* view, BridgeContext* ctx = nullptr, const char* reason = nullptr);
    void beginRestore(GameView& view, int tick, bool fresh);
    bool stepRestore(GameView& view, int tick, bool fresh);
    void clearGround();
    void restore(GameView& view);
    bool ownsControls() const;
    bool ownsLook(GameView& view) const;
    bool sameWorld(GameView& view) const;
    DWORD timeoutMs() const;

    Mutex mutex_;
    std::atomic<bool> active_{false};
    std::atomic<bool> manualHold_{false};
    Ownership::Lease slotLease_, useLease_, lookLease_;
    bool spent_ = false;
    bool retried_ = false;
    bool hasLastGroundY_ = false;
    double lastGroundY_ = 0.0;
    int lastGroundWorld_ = 0;
    bool hasPrevFeetY_ = false;
    double prevFeetY_ = 0.0;
    int dropFloor_ = 0;
    double refY_ = 0.0;
    bool manualRun_ = false;
    bool selected_ = false;
    bool turned_ = false;
    bool returnSlot_ = true;
    bool returnLook_ = false;
    bool slotPending_ = false;
    bool lookPending_ = false;
    int slotReturnDelay_ = 0;
    int snapbackDelay_ = 0;
    int snapbackSpeed_ = 180;
    int maxBlocks_ = 1;
    int blocksPlaced_ = 0;
    int confirmTick_ = 0;
    int world_ = 0;
    int originalSlot_ = -1;
    int slot_ = -1;
    blockin::Angles original_, written_;
    double bodyYaw_ = 0;
    blockin::PlacementTarget target_;
    enum class Phase { Aim, Confirm, Restore, Settle };
    Phase phase_ = Phase::Aim;
    DWORD started_ = 0;
    int phaseTick_ = 0;
    int lastTick_ = -1;
};
} // namespace game
} // namespace lc
