#pragma once
// modules/trigger_conflict.h
// Resolves simultaneous pending AutoRod + ThrowPot trigger presses when both
// modules are bound to the same key and enabled at the same time.
//
// Rules:
// - Only one hotbar item present -> run that module silently (Debug notice),
//   dropping the other pending press so no bogus "missing item" warning fires.
// - Both an AutoRod item and a healing splash potion present -> run AutoRod
//   deterministically and emit a Warning notification about the conflict.
// - Neither present -> drop both pending presses and emit one Warning notice.

#include "../bridge_config.h"
#include "../game/bridge_context.h"
#include "../game/game_view.h"
#include "auto_rod.h"
#include "throw_pot.h"

namespace lc {
namespace game {

inline void ResolveSharedRodPotTrigger(BridgeContext& ctx,
                                       GameView& view,
                                       const lc::SharedConfig& cfg,
                                       AutoRodModule& autoRod,
                                       ThrowPotModule& throwPot) {
    if (!cfg.autoRodEnabled || !cfg.throwpotEnabled) return;
    if (autoRod.busy() || (throwPot.busy() && !throwPot.requestPending())) return;
    if (!autoRod.hasPending() || !throwPot.requestPending()) return;

    const RuntimeFlags flags = view.runtimeFlags();
    if (!flags.mapped || !flags.inWorld || flags.screenOpen ||
        !flags.focused || flags.worldTransitionActive) {
        return;
    }

    AutoRodRequest rodReq;
    if (!autoRod.peekPending(rodReq) || !rodReq.enabled) return;

    const int originalSlot = view.selectedSlot();
    if (originalSlot < 0 || originalSlot >= autorod::kHotbarSlots) return;

    RodSelection selection;
    selection.scan(view);
    if (!selection.anyRead) return;
    const bool hasPot = selection.hasPotion;
    const bool hasRod = selection.choose(originalSlot, rodReq, cfg.autoRodProjectileMode)
        != autorod::kInvalidSlot;

    if (hasRod && hasPot) {
        throwPot.clearRequest();
        ctx.notify(
            NotifyLevel::Warning,
            "keybinds",
            "Trigger conflict",
            "AutoRod & ThrowPot both ready (both items in hotbar) - using AutoRod");
    } else if (!hasRod && hasPot) {
        autoRod.clearRequests();
        ctx.notify(
            NotifyLevel::Debug,
            "keybinds",
            "Shared trigger",
            "No AutoRod item in hotbar - running ThrowPot");
    } else if (hasRod && !hasPot) {
        throwPot.clearRequest();
        ctx.notify(
            NotifyLevel::Debug,
            "keybinds",
            "Shared trigger",
            "No healing potion in hotbar - running AutoRod");
    } else {
        autoRod.clearRequests();
        throwPot.clearRequest();
        ctx.notify(
            NotifyLevel::Warning,
            "keybinds",
            "Shared trigger",
            "Neither an AutoRod item nor a healing potion is in your hotbar");
    }
}

} // namespace game
} // namespace lc
