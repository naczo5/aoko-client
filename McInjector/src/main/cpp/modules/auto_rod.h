#pragma once
// modules/auto_rod.h
// Shared AutoRod module: queued cast requests, tick-paced slot swap/use/restore
// transaction over GameView, world-change cleanup and exclusive Hotbar ownership.

#include "../auto_rod_core.h"
#include "../bridge_config.h"
#include "../game/bridge_context.h"
#include "../game/game_view.h"

#include <windows.h>
#include <atomic>

namespace lc {
namespace game {

struct AutoRodRequest {
    bool enabled;
    int slotMode;
    bool verifyForcedSlot;
    int extensionTicks;
    bool holdToExtend;

    AutoRodRequest(bool enabledValue = false, int slotModeValue = 0, bool verifyValue = true,
                   int extensionTicksValue = autorod::kUseToRestoreTicks,
                   bool holdToExtendValue = false)
        : enabled(enabledValue), slotMode(slotModeValue), verifyForcedSlot(verifyValue),
          extensionTicks(extensionTicksValue), holdToExtend(holdToExtendValue) {}
};

enum class RodItem { Unchecked, Rod, Snowball, Egg, Other };

inline RodItem ClassifyRodItem(const ItemStackInfo& info) {
    if (info.empty) return RodItem::Other;
    if (info.fishingRod) return RodItem::Rod;
    const std::string& key = info.itemKey.empty() ? info.coverKey : info.itemKey;
    if (key == "item.snowball" || key == "item.minecraft.snowball") return RodItem::Snowball;
    if (key == "item.egg" || key == "item.minecraft.egg") return RodItem::Egg;
    return RodItem::Other;
}

// AutoRod and shared-bind arbitration must agree on which items qualify.
struct RodSelection {
    bool rods[autorod::kHotbarSlots] = {};
    int throwable = -1;
    RodItem throwableKind = RodItem::Other;
    bool anyRead = false;
    bool hasPotion = false;

    void scan(GameView& view);
    int choose(int original, const AutoRodRequest& request, int mode) const;
};

// Conflicting actions veto a new cast and cancel any pending use.
struct AutoRodBusy {
    bool blockIn = false;
    bool throwPot = false;
    bool autoHeal = false;
    bool anchorAura = false;
    bool combat = false;

    bool any() const {
        return blockIn || throwPot || autoHeal || anchorAura || combat;
    }
};

class AutoRodModule {
public:
    enum {
        kLegacyTransactionTimeoutMs = 10000,
        kModernTransactionSafetyTimeoutMs = 15000
    };

    // Defaults to the modern safety timeout; the legacy bridge can pass
    // kLegacyTransactionTimeoutMs to keep its shorter 10 s deadline.
    explicit AutoRodModule(DWORD transactionTimeoutMs = kModernTransactionSafetyTimeoutMs);

    AutoRodModule(const AutoRodModule&) = delete;
    AutoRodModule& operator=(const AutoRodModule&) = delete;

    // One pending press. Repeated presses cannot erase a release during a cast.
    void enqueue(const AutoRodRequest& request);
    void requestRelease();
    // Cancel queued presses and suppress the use of an in-flight selection.
    void cancelRequests();
    // Drop queued presses only (used when the module becomes ineligible).
    void clearRequests();

    // World tracking: a changed world aborts pending work without restoring,
    // while leaving the world drops the saved identity.
    void observeWorld(BridgeContext& ctx, GameView& view);

    // Main worker tick. Runs the transaction state machine while busy and
    // starts one queued request when idle; debug builds can omit busy.
    void tick(BridgeContext& ctx, GameView& view, const lc::SharedConfig& cfg,
              const AutoRodBusy& busy = AutoRodBusy());

    // World leave / disconnect cleanup: restore the original slot best-effort,
    // clear the transaction/queue and release Hotbar ownership.
    void reset(BridgeContext& ctx, GameView& view);
    // Remap / JVM teardown: drop state, ownership and world tracking without
    // touching JNI.
    void clearState(BridgeContext& ctx);

    // Transaction in flight (Selected/Used/Retracting/Restoring/Aborting), including the
    // settle tick after restoration.
    bool busy() const;
    // At least one queued cast request is waiting to start.
    bool hasPending() const;
    // Peeks at the next queued request without popping it.
    bool peekPending(AutoRodRequest& out) const;
    // The selected hotbar slot still contains AutoRod's target slot.
    bool ownsHotbarSlot() const;
    // A hold-to-extend cast is still holding the slot open for release.
    bool holdActive() const;

private:
    enum class Phase {
        Idle = 0,
        Selected,
        Used,
        Retracting,
        Restoring,
        Aborting
    };

    bool ownsHotbarSlotLocked() const;
    void resetTransactionLocked();

    mutable Mutex transactionMutex_;
    // Socket-side controls never wait on a worker doing JNI or input.
    mutable Mutex requestMutex_;
    AutoRodRequest pending_;
    bool claimed_ = false;
    bool usedRetractable_ = false;
    std::atomic<bool> releaseRequested_{false};
    std::atomic<bool> repressRequested_{false};
    Ownership::Lease hotbar_;
    Ownership::Lease useItem_;
    RodItem item_ = RodItem::Unchecked;
    bool skipOnEntity_ = false;
    bool switchToWeapon_ = false;
    bool adaptive_ = false;
    bool releaseOnHitMiss_ = false;
    bool bobberSeen_ = false;
    bool bobberHooked_ = false;
    bool bobberLanded_ = false;
    int castDelay_ = 0;
    int variation_ = 0;

    Phase phase_;
    int originalSlot_;
    int targetSlot_;
    int phaseStartTick_;
    DWORD startedAtMs_;
    std::atomic<bool> cancelled_;
    int extensionTicks_;
    bool holdToExtend_;

    bool worldReadFailed_ = false;
    bool worldIdentityValid_;
    int worldIdentity_;
    DWORD timeoutMs_;
    bool statusWasEnabled_;
};

} // namespace game
} // namespace lc
