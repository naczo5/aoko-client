#pragma once
// modules/throw_pot.h
// Shared ThrowPot and AutoHeal modules: hotbar splash-potion transactions
// driven through GameView under exclusive Hotbar and UseItem ownership.

#include "../bridge_config.h"
#include "../game/bridge_context.h"
#include "../game/game_view.h"
#include "../throwpot_core.h"
#include "../win_sync.h"

#include <windows.h>

namespace lc {
namespace game {

namespace detail {

struct PotionTransaction {
    enum Phase {
        Idle = 0,
        Selected,
        Used,
        Restoring,
        Aborting
    };

    Phase phase = Idle;
    int originalSlot = -1;
    int targetSlot = -1;
    int world = 0;
    int phaseStartTick = 0;
    int lastObservation = -1;
    DWORD startedAtMs = 0;
    int mode = throwpot::Single;
    bool requireLookDown = false;
    int remaining = 1;
    int interval = throwpot::kMinimumIntervalTicks;
    int dose = 0;
    int countBefore = 0;
    float healthBefore = 0;
    Ownership::Lease hotbar;
    Ownership::Lease use;

    bool current() const { return hotbar.current() && use.current(); }
    bool busy() const { return phase != Idle; }
    // Selected/Used/Aborting still have the potion slot written into the
    // player's inventory; Restoring is the only phase that has put it back.
    bool ownsHotbarSlot() const {
        return phase == Selected || phase == Used || phase == Aborting;
    }
};

} // namespace detail

class ThrowPotModule {
public:
    enum {
        kLegacyTransactionTimeoutMs = 10000,
        kModernTransactionSafetyTimeoutMs = 15000
    };

    explicit ThrowPotModule(DWORD transactionTimeoutMs = kModernTransactionSafetyTimeoutMs);

    // One-shot host press. Returns false when dropped because a throw is
    // already pending or in flight; presses are never queued.
    bool request();
    bool requestThrow();
    void clearRequest();
    // Also stop an active sequence on disconnect or disable.
    void cancel();
    bool requestPending() const;

    bool busy() const;
    bool ownsHotbarSlot() const;

    // Disable / world reset: restore the owned slot best-effort, then clear.
    void reset(BridgeContext& ctx, GameView& view);
    // Remap / JVM teardown: drop ownership and state without touching the game.
    void clearState(BridgeContext& ctx);

    void tick(BridgeContext& ctx, GameView& view, const lc::SharedConfig& cfg,
              bool busyGate = false);

private:
    mutable Mutex mutex_;
    bool requestPending_;
    detail::PotionTransaction transaction_;
    DWORD timeoutMs_;
    bool statusWasEnabled_;
};

class AutoHealModule {
public:
    enum {
        kLegacyTransactionTimeoutMs = 10000,
        kModernTransactionSafetyTimeoutMs = 15000
    };

    explicit AutoHealModule(DWORD transactionTimeoutMs = kModernTransactionSafetyTimeoutMs);

    bool busy() const;
    bool ownsHotbarSlot() const;

    // Disable / world reset: restore the owned slot best-effort, then clear.
    void reset(BridgeContext& ctx, GameView& view);
    // Remap / JVM teardown: drop ownership and state without touching the game.
    void clearState(BridgeContext& ctx);

    void tick(BridgeContext& ctx, GameView& view, const lc::SharedConfig& cfg,
              bool busyGate = false);

private:
    mutable Mutex mutex_;
    detail::PotionTransaction transaction_;
    DWORD lastHealMs_;
    DWORD timeoutMs_;
};

} // namespace game
} // namespace lc
