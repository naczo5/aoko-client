#pragma once
// modules/auto_tool.h
// Shared AutoTool module: version-neutral tool/weapon selection over GameView,
// exclusive Hotbar ownership and slot-field application with carried-item cache
// invalidation.

#include "../auto_tool_core.h"
#include "../bridge_config.h"
#include "../game/bridge_context.h"
#include "../game/game_view.h"
#include "../win_sync.h"

namespace lc {
namespace game {

// Non-migrated owners that still drive the hand/hotbar themselves. Any active
// flag pauses AutoTool without advancing its state, matching both bridges.
struct AutoToolBusy {
    bool autoRod = false;
    bool throwPot = false;
    bool autoHeal = false;
    bool blockIn = false;
    bool autoCrystal = false;
    bool anchorAura = false;
    bool killAura = false; // KillAura auto-block owns the hand.
    bool killAuraBlocking = false; // Legacy spelling for the same gate.

    bool any() const {
        return autoRod || throwPot || autoHeal || blockIn || autoCrystal ||
               anchorAura || killAura || killAuraBlocking;
    }
};

class AutoToolModule {
public:
    void tick(BridgeContext& ctx, GameView& view, const lc::SharedConfig& cfg,
              const AutoToolBusy& busy);
    // World leave / detach: restore the original slot best-effort when the
    // player is still on the slot AutoTool chose, then clear state/ownership.
    void reset(BridgeContext& ctx, GameView& view);
    // Remap / JVM teardown: drop ownership and state without touching JNI.
    void clearState(BridgeContext& ctx);

    bool busy() const;
    autotool::AutoToolState state() const;

private:
    bool restoreOriginalSlot(BridgeContext& ctx, GameView& view);

    mutable Mutex mutex_;
    autotool::AutoToolState state_;
};

} // namespace game
} // namespace lc
