// modules/auto_tool.cpp
// Shared AutoTool implementation used by both native bridges.

#include "auto_tool.h"

namespace lc {
namespace game {

bool AutoToolModule::busy() const {
    LockGuard lock(mutex_);
    return state_.swapped || state_.swapPending || state_.swapBackPending;
}

autotool::AutoToolState AutoToolModule::state() const {
    LockGuard lock(mutex_);
    return state_;
}

bool AutoToolModule::restoreOriginalSlot(BridgeContext& ctx, GameView& view) {
    if (!state_.swapped) return false;
    if (state_.originalSlot < 0 || state_.originalSlot >= autotool::kHotbarSlots) return false;
    if (state_.swappedSlot < 0 || state_.swappedSlot >= autotool::kHotbarSlots) return false;
    if (!ctx.ownership().holds(Resource::Hotbar, Owner::AutoTool)) return false;

    const RuntimeFlags flags = view.runtimeFlags();
    if (!flags.mapped || !flags.inWorld || flags.worldTransitionActive) return false;

    // Manual input wins: only restore if the hotbar is still on our swapped slot.
    const int currentSlot = view.selectedSlot();
    if (currentSlot != state_.swappedSlot) return false;
    if (state_.originalSlot == currentSlot) return false;

    // Do not reset the controller's carried-slot cache to -1: vanilla already
    // compares selectedSlot against its last-sent slot on the next tick and
    // sends C09 only on a real change. Forcing -1 can resend the same slot and
    // trigger Grim BadPacketsA (duplicate held-item change).
    return view.selectSlotField(state_.originalSlot);
}

void AutoToolModule::tick(BridgeContext& ctx, GameView& view,
                          const lc::SharedConfig& cfg, const AutoToolBusy& busy) {
    if (!cfg.autoToolEnabled) {
        reset(ctx, view);
        return;
    }

    const RuntimeFlags flags = view.runtimeFlags();
    if (!flags.mapped || !flags.inWorld || flags.screenOpen) return;

    // Auto Rod / ThrowPot / AutoHeal and similar owners keep the selected slot
    // for their whole transaction; freezing here prevents a held LMB from
    // snapping back to the weapon and flagging use/attack on the wrong item.
    if (busy.any()) return;

    const Owner hotbarOwner = ctx.ownership().ownerOf(Resource::Hotbar);
    if (hotbarOwner != Owner::None && hotbarOwner != Owner::AutoTool) return;

    autotool::AutoToolInput input;
    input.nowMs = static_cast<unsigned long long>(GetTickCount());
    input.inWorld = flags.inWorld;
    input.guiOpen = flags.screenOpen;
    input.mouseDown = view.rawKeyDown(RawKey::LeftMouse) || flags.breakingBlock;
    input.isSneaking = false;
    view.readSneaking(input.isSneaking);
    input.currentSlot = view.selectedSlot();
    input.pauseExclusive = false;
    input.isBlockHit = false;
    input.isChestHit = false;
    input.isEntityHit = false;
    input.bestToolSlot = autotool::kInvalidSlot;
    input.bestWeaponSlot = autotool::kInvalidSlot;

    CrosshairInfo crosshair;
    if (view.readCrosshair(crosshair)) {
        input.isBlockHit = crosshair.blockHit;
        input.isChestHit = crosshair.containerBlock;
        input.isEntityHit = crosshair.entityHit;
    }
    // Legacy pointed-entity / modern lookingAtEntity fallback: prefer a weapon
    // while an entity is under the crosshair even if the crosshair read missed it.
    if (!input.isEntityHit && flags.lookingAtEntity) {
        input.isEntityHit = true;
    }

    if (input.isBlockHit) {
        int bestToolSlot = autotool::kInvalidSlot;
        if (view.findBestToolSlotForLookedBlock(bestToolSlot)) {
            input.bestToolSlot = bestToolSlot;
        }
    }
    if (input.isEntityHit && cfg.autoToolSwapWeapon) {
        int bestWeaponSlot = autotool::kInvalidSlot;
        if (view.findBestWeaponSlot(bestWeaponSlot)) {
            input.bestWeaponSlot = bestWeaponSlot;
        }
    }

    autotool::AutoToolConfig coreCfg;
    coreCfg.enabled = cfg.autoToolEnabled;
    coreCfg.swapWeapon = cfg.autoToolSwapWeapon;
    coreCfg.instantSwap = cfg.autoToolInstantSwap;
    coreCfg.swapToDelayMs = cfg.autoToolSwapToDelay;
    coreCfg.swapBack = cfg.autoToolSwapBack;
    coreCfg.swapBackDelayMs = cfg.autoToolSwapBackDelay;
    coreCfg.requireMouseDown = cfg.autoToolRequireMouseDown;
    coreCfg.onlyWhileSneaking = cfg.autoToolOnlySneaking;
    coreCfg.bedwarsMode = cfg.autoToolBedwarsMode;

    LockGuard lock(mutex_);
    const autotool::AutoToolAction action =
        autotool::UpdateAutoToolState(state_, coreCfg, input);

    const bool needsOwnership =
        state_.swapped || state_.swapPending || state_.swapBackPending;
    if (needsOwnership) {
        if (!ctx.ownership().acquire(Resource::Hotbar, Owner::AutoTool)) {
            state_.Reset();
            return;
        }
    }

    if (action.switchSlot && action.targetSlot >= 0 &&
        action.targetSlot < autotool::kHotbarSlots) {
        // Let the vanilla client tick emit C09 from selected != last-sent;
        // invalidating the cache to -1 can emit duplicate slot packets when
        // targets flicker or restore returns to the already-synced slot.
        view.selectSlotField(action.targetSlot);
    }

    if (!state_.swapped && !state_.swapPending && !state_.swapBackPending) {
        ctx.ownership().release(Resource::Hotbar, Owner::AutoTool);
    }
}

void AutoToolModule::reset(BridgeContext& ctx, GameView& view) {
    LockGuard lock(mutex_);
    restoreOriginalSlot(ctx, view);
    state_.Reset();
    ctx.ownership().release(Resource::Hotbar, Owner::AutoTool);
}

void AutoToolModule::clearState(BridgeContext& ctx) {
    LockGuard lock(mutex_);
    state_.Reset();
    ctx.ownership().release(Resource::Hotbar, Owner::AutoTool);
}

} // namespace game
} // namespace lc
