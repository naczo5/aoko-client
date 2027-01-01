// modules/auto_rod.cpp
// Shared AutoRod implementation used by both native bridges.

#include "auto_rod.h"

#include <algorithm>
#include <random>
#include <string>

namespace lc {
namespace game {

namespace {

const DWORD kAutoRodLogIntervalMs = 2000;

void LogAutoRodRateLimited(BridgeContext& ctx, const char* key,
                           const char* message) {
    ctx.logRateLimited(key, std::string("AutoRod: ") + message,
                       kAutoRodLogIntervalMs);
}

bool CrosshairClear(BridgeContext& ctx, GameView& view) {
    CrosshairInfo hit;
    if (!view.readCrosshair(hit) || !hit.valid) {
        ctx.setModuleStatus("autorod", "Missing crosshair mapping");
        return false;
    }
    ctx.setModuleStatus("autorod", "");
    return !hit.entityHit;
}

int RetractionSlot(GameView& view, int held) {
    for (int i = 1; i < autorod::kHotbarSlots; ++i) {
        const int slot = (held + i) % autorod::kHotbarSlots;
        ItemStackInfo info;
        if (view.readHotbarSlot(slot, info) && !info.fishingRod) return slot;
    }
    return autorod::kInvalidSlot;
}

int ExtraTicks(int limit) {
    if (limit <= 0) return 0;
    static thread_local std::minstd_rand rng(GetTickCount());
    return std::uniform_int_distribution<int>(0, limit)(rng);
}

} // namespace

void RodSelection::scan(GameView& view) {
    for (int slot = 0; slot < autorod::kHotbarSlots; ++slot) {
        ItemStackInfo info;
        if (!view.readHotbarSlot(slot, info)) continue;
        anyRead = true;
        if (info.empty) continue;
        hasPotion = hasPotion || info.healingSplashPotion;
        const RodItem kind = ClassifyRodItem(info);
        rods[slot] = kind == RodItem::Rod;
        if (throwable < 0 && (kind == RodItem::Snowball || kind == RodItem::Egg)) {
            throwable = slot;
            throwableKind = kind;
        }
    }
}

int RodSelection::choose(int original, const AutoRodRequest& request, int mode) const {
    const int rod = autorod::SelectTargetSlot(original, request.slotMode,
        request.verifyForcedSlot, rods);
    if (request.slotMode == autorod::kAutoSlotMode && throwable >= 0 &&
        (mode == 2 || (mode == 1 && rod < 0))) return throwable;
    return rod;
}

AutoRodModule::AutoRodModule(DWORD transactionTimeoutMs)
    : phase_(Phase::Idle),
      originalSlot_(autorod::kInvalidSlot), targetSlot_(autorod::kInvalidSlot),
      phaseStartTick_(0), startedAtMs_(0), cancelled_(false),
      extensionTicks_(autorod::kUseToRestoreTicks), holdToExtend_(false),
      worldIdentityValid_(false), worldIdentity_(0),
      timeoutMs_(transactionTimeoutMs), statusWasEnabled_(false) {}

void AutoRodModule::enqueue(const AutoRodRequest& request) {
    LockGuard lock(requestMutex_);
    if (!request.enabled) return;
    if (claimed_) {
        // Match Slinky's stage-3 re-press cancel: clicking again while a
        // non-hold cast is out retracts immediately instead of being ignored.
        // Keep this distinct from releaseRequested_, which also fires on
        // ordinary key-up for non-hold taps.
        if (usedRetractable_) repressRequested_ = true;
        return;
    }
    if (pending_.enabled) return;
    pending_ = request;
    releaseRequested_ = false;
    repressRequested_ = false;
}

void AutoRodModule::requestRelease() {
    releaseRequested_ = true;
}

void AutoRodModule::clearRequests() {
    LockGuard lock(requestMutex_);
    pending_.enabled = false;
}

void AutoRodModule::cancelRequests() {
    LockGuard lock(requestMutex_);
    pending_.enabled = false;
    if (claimed_) cancelled_ = true;
}

bool AutoRodModule::ownsHotbarSlotLocked() const {
    return phase_ == Phase::Selected || phase_ == Phase::Used ||
           phase_ == Phase::Retracting || phase_ == Phase::Aborting;
}

bool AutoRodModule::busy() const {
    LockGuard lock(requestMutex_);
    return claimed_;
}

bool AutoRodModule::hasPending() const {
    LockGuard lock(requestMutex_);
    return pending_.enabled;
}

bool AutoRodModule::peekPending(AutoRodRequest& out) const {
    LockGuard lock(requestMutex_);
    out = pending_;
    return out.enabled;
}

bool AutoRodModule::ownsHotbarSlot() const {
    LockGuard lock(transactionMutex_);
    return ownsHotbarSlotLocked();
}

bool AutoRodModule::holdActive() const {
    LockGuard lock(transactionMutex_);
    return phase_ == Phase::Used && holdToExtend_ && !cancelled_ && !releaseRequested_;
}

void AutoRodModule::resetTransactionLocked() {
    phase_ = Phase::Idle;
    originalSlot_ = autorod::kInvalidSlot;
    targetSlot_ = autorod::kInvalidSlot;
    phaseStartTick_ = 0;
    startedAtMs_ = 0;
    extensionTicks_ = autorod::kUseToRestoreTicks;
    holdToExtend_ = false;
    releaseOnHitMiss_ = false;
    bobberSeen_ = false;
    bobberHooked_ = false;
    bobberLanded_ = false;
    useItem_.release();
    hotbar_.release();
    LockGuard lock(requestMutex_);
    claimed_ = false;
    usedRetractable_ = false;
    cancelled_ = false;
    releaseRequested_ = false;
    repressRequested_ = false;
}

void AutoRodModule::observeWorld(BridgeContext&, GameView& view) {
    const RuntimeFlags flags = view.runtimeFlags();
    int identity = 0;
    const bool identified = view.readWorldIdentity(identity);

    LockGuard lock(transactionMutex_);
    worldReadFailed_ = !identified;
    if (!identified) {
        if (!flags.mapped || !flags.inWorld || flags.worldTransitionActive) {
            resetTransactionLocked();
            clearRequests();
            worldIdentityValid_ = false;
            worldIdentity_ = 0;
        }
        return;
    }
    if (worldIdentityValid_ && identity != worldIdentity_) {
        // A world swap invalidates pending work; never touch the new world with
        // the old transaction's slots.
        resetTransactionLocked();
        clearRequests();
    }
    worldIdentity_ = identity;
    worldIdentityValid_ = true;
}

void AutoRodModule::reset(BridgeContext& ctx, GameView& view) {
    LockGuard lock(transactionMutex_);
    int identity = 0;
    if (ownsHotbarSlotLocked() && hotbar_.current() &&
        (worldIdentityValid_ ? (view.readWorldIdentity(identity) && worldIdentity_ == identity)
                             : view.inWorld()) &&
        originalSlot_ != targetSlot_ && view.selectedSlot() == targetSlot_) {
        view.selectSlotField(originalSlot_);
    }
    resetTransactionLocked();
    clearRequests();
    worldIdentityValid_ = false;
    worldIdentity_ = 0;
    worldReadFailed_ = false;
    statusWasEnabled_ = false;
    ctx.setModuleStatus("autorod", "");
}

void AutoRodModule::clearState(BridgeContext& ctx) {
    LockGuard lock(transactionMutex_);
    resetTransactionLocked();
    clearRequests();
    worldIdentityValid_ = false;
    worldIdentity_ = 0;
    worldReadFailed_ = false;
    statusWasEnabled_ = false;
    ctx.setModuleStatus("autorod", "");
}

void AutoRodModule::tick(BridgeContext& ctx, GameView& view,
                         const lc::SharedConfig& cfg,
                         const AutoRodBusy& busy) {
    const RuntimeFlags flags = view.runtimeFlags();
    const DWORD nowMs = GetTickCount();
    LockGuard transactionLock(transactionMutex_);

    const bool eligible = cfg.autoRodEnabled && flags.mapped && flags.inWorld &&
        !flags.screenOpen && flags.focused && !flags.worldTransitionActive && !busy.any();
    if (phase_ != Phase::Idle) {
        if (!hotbar_.current() || !useItem_.current() || !flags.inWorld ||
            !flags.mapped || flags.worldTransitionActive) {
            resetTransactionLocked();
            return;
        }
        const bool timedOut = nowMs - startedAtMs_ >= timeoutMs_;
        if (!eligible || timedOut) cancelled_ = true;
        // A missing sample is not a world change. Never act while identity
        // is unknown and never restore into an unverified world on timeout.
        if (worldReadFailed_) {
            if (timedOut) resetTransactionLocked();
            return;
        }
        int tick = 0;
        const bool tickKnown = view.readPlayerTick(tick);
        if (tickKnown && tick < phaseStartTick_) {
            resetTransactionLocked();
            return;
        }
        if (phase_ == Phase::Restoring) {
            if (timedOut || (tickKnown && autorod::HasElapsedTicks(
                    tick, phaseStartTick_, autorod::kRestoreSettleTicks))) {
                resetTransactionLocked();
            }
            return;
        }

        // A scroll or number key ends our ownership, including after the click.
        const int slot = view.selectedSlot();
        if (slot != targetSlot_) {
            if (slot >= 0 || timedOut) resetTransactionLocked();
            else cancelled_ = true;
            return;
        }
        if (!tickKnown && !timedOut) return;
        if (phase_ == Phase::Selected && !timedOut) {
            if (!cancelled_ && !autorod::HasElapsedTicks(tick, phaseStartTick_, castDelay_)) return;
            if (cancelled_) {
                phase_ = Phase::Aborting;
                return;
            }
            if (adaptive_) extensionTicks_ = view.rodFlightTicks(extensionTicks_);
            if (!holdToExtend_) extensionTicks_ = (std::min)(
                autorod::kMaxExtensionTicks, extensionTicks_ + ExtraTicks(variation_));

            ItemStackInfo current;
            if ((skipOnEntity_ && !CrosshairClear(ctx, view)) ||
                (item_ != RodItem::Unchecked && (!view.readHotbarSlot(targetSlot_, current) ||
                    ClassifyRodItem(current) != item_))) {
                phase_ = Phase::Aborting;
                return;
            }
            if (cancelled_) {
                phase_ = Phase::Aborting;
                return;
            }
            // Do not retry a partial input or leave it waiting for a hold release.
            if (view.selectedSlot() != targetSlot_ || !hotbar_.current() || !useItem_.current()) {
                resetTransactionLocked();
                return;
            }
            phaseStartTick_ = tick;
            if (!view.rightClickInput()) {
                ctx.setModuleStatus("autorod", "Right-click input failed");
                phase_ = Phase::Aborting;
            } else {
                phase_ = Phase::Used;
                {
                    LockGuard lock(requestMutex_);
                    usedRetractable_ = !holdToExtend_;
                }
                const std::string castMsg =
                    "cast delay=" + std::to_string(castDelay_) +
                    " ext=" + std::to_string(extensionTicks_) +
                    " adaptive=" + (adaptive_ ? "1" : "0") +
                    " release=" + (releaseOnHitMiss_ ? "1" : "0") +
                    " hold=" + (holdToExtend_ ? "1" : "0");
                LogAutoRodRateLimited(ctx, "autorod-cast", castMsg.c_str());
            }
            return;
        }

        int destination = originalSlot_;
        const char* restoreReason = cancelled_ ? "cancelled" : "retract";
        if (phase_ == Phase::Used && !cancelled_) {
            const bool minElapsed = autorod::HasElapsedTicks(
                tick, phaseStartTick_, autorod::kMinExtensionTicks);
            const bool repressReady = !holdToExtend_ && repressRequested_ && minElapsed;
            const bool timedReady = repressReady || autorod::ShouldRestoreAfterUse(
                tick, phaseStartTick_, extensionTicks_, holdToExtend_, releaseRequested_);
            bool readyToRestore = timedReady;
            if (repressReady) {
                restoreReason = "repress";
            } else if (holdToExtend_) {
                restoreReason = "release";
            } else {
                restoreReason = "delay";
            }
            if (releaseOnHitMiss_ && !repressReady) {
                GameView::RodBobberState bobber;
                if (view.readRodBobber(bobber)) {
                    bobberSeen_ = bobberSeen_ || bobber.present;
                    const bool hit = bobber.present && bobber.hooked;
                    const bool miss = bobber.present ? bobber.landed : bobberSeen_;
                    bobberHooked_ = bobberHooked_ || hit;
                    bobberLanded_ = bobberLanded_ || (bobber.present && bobber.landed);
                    // Early retract on hit/miss, bounded by the configured or
                    // estimated extension delay so servers that never populate
                    // hookedIn/onGround cannot lock the hotbar for 40 ticks.
                    if (minElapsed && (hit || miss)) {
                        readyToRestore = true;
                        restoreReason = hit ? "hooked" : (bobber.present ? "landed" : "gone");
                    } else if (timedReady) {
                        readyToRestore = true;
                        restoreReason = "delay";
                    }
                }
            }
            if (!readyToRestore) return;
            const int heldTicks = tick - phaseStartTick_;
            const std::string restoreMsg =
                std::string("restore reason=") + restoreReason +
                " heldTicks=" + std::to_string(heldTicks) +
                " bobberSeen=" + (bobberSeen_ ? "1" : "0") +
                " hooked=" + (bobberHooked_ ? "1" : "0") +
                " landed=" + (bobberLanded_ ? "1" : "0");
            LogAutoRodRateLimited(ctx, "autorod-restore", restoreMsg.c_str());
            int weapon = -1;
            if (switchToWeapon_ && view.findBestWeaponSlot(weapon) &&
                weapon >= 0 && weapon < autorod::kHotbarSlots && weapon != targetSlot_) {
                destination = weapon;
            }
        }
        if (view.selectedSlot() != targetSlot_ || !hotbar_.current()) {
            resetTransactionLocked();
            return;
        }
        // Returning to an already held rod would leave the line out. Let a
        // different slot land for one player tick, then give the rod back.
        if (phase_ == Phase::Used && !cancelled_ && destination == targetSlot_) {
            ItemStackInfo held;
            const bool rod = item_ == RodItem::Rod || (item_ == RodItem::Unchecked &&
                view.readHotbarSlot(targetSlot_, held) && held.fishingRod);
            if (rod) {
                const int temporary = RetractionSlot(view, targetSlot_);
                if (temporary < 0) {
                    ctx.setModuleStatus("autorod", "No non-rod slot to retract");
                } else {
                    if (view.selectedSlot() != targetSlot_ || !hotbar_.current()) {
                        resetTransactionLocked();
                        return;
                    }
                    if (view.selectSlotField(temporary)) {
                        targetSlot_ = temporary;
                        phase_ = Phase::Retracting;
                        phaseStartTick_ = tick;
                        LockGuard lock(requestMutex_);
                        usedRetractable_ = false;
                    }
                    return;
                }
            }
        }
        if (phase_ == Phase::Retracting && !timedOut && tick == phaseStartTick_) return;
        if (destination == targetSlot_ || view.selectSlotField(destination)) {
            phase_ = Phase::Restoring;
            phaseStartTick_ = tick;
            LockGuard lock(requestMutex_);
            usedRetractable_ = false;
        } else if (timedOut) {
            ctx.setModuleStatus("autorod", "Slot restore failed");
        }
        if (timedOut) resetTransactionLocked();
        return;
    }

    // Clear a stale error when the module is enabled; do not wipe one-shot
    // press failures on the next idle tick before the loader can publish them.
    if (cfg.autoRodEnabled && !statusWasEnabled_) {
        ctx.setModuleStatus("autorod", "");
        statusWasEnabled_ = true;
    }

    if (!cfg.autoRodEnabled) {
        clearRequests();
        if (statusWasEnabled_) ctx.setModuleStatus("autorod", "");
        statusWasEnabled_ = false;
        return;
    }
    AutoRodRequest request;
    {
        LockGuard lock(requestMutex_);
        if (!pending_.enabled) return;
        request = pending_;
        pending_.enabled = false;
        claimed_ = true;
    }
    if (!eligible || worldReadFailed_ || ctx.ownership().ownerOf(Resource::Hotbar) != Owner::None ||
        ctx.ownership().ownerOf(Resource::UseItem) != Owner::None ||
        (cfg.autoRodSkipOnEntity && !CrosshairClear(ctx, view))) {
        resetTransactionLocked();
        return;
    }

    int selectTick = 0;
    if (!view.readPlayerTick(selectTick)) {
        LogAutoRodRateLimited(ctx, "autorod-tick",
            "Entity tick mapping unavailable");
        ctx.setModuleStatus("autorod", "Missing player tick mapping");
        resetTransactionLocked();
        return;
    }

    const int originalSlot = view.selectedSlot();
    if (originalSlot < 0 || originalSlot >= autorod::kHotbarSlots) {
        LogAutoRodRateLimited(ctx, "autorod-slot-read",
            "inventory mappings unavailable");
        ctx.setModuleStatus("autorod", "Missing inventory slot mapping");
        resetTransactionLocked();
        return;
    }

    const bool verify = request.slotMode == autorod::kAutoSlotMode || request.verifyForcedSlot;
    RodSelection selection;
    if (verify) selection.scan(view);
    const int targetSlot = selection.choose(originalSlot, request, cfg.autoRodProjectileMode);
    if (targetSlot == autorod::kInvalidSlot) {
        ctx.setModuleStatus("autorod", selection.anyRead ?
            "No valid target slot" : "Missing hotbar mappings");
        resetTransactionLocked();
        return;
    }

    hotbar_ = ctx.ownership().acquireLease(Resource::Hotbar, Owner::AutoRod);
    useItem_ = ctx.ownership().acquireLease(Resource::UseItem, Owner::AutoRod);
    if (cancelled_ || !hotbar_.current() || !useItem_.current() || view.selectedSlot() != originalSlot) {
        resetTransactionLocked();
        return;
    }
    if (targetSlot != originalSlot && !view.selectSlotField(targetSlot)) {
        resetTransactionLocked();
        ctx.setModuleStatus("autorod", "Slot selection failed");
        return;
    }

    const bool throwable = targetSlot == selection.throwable;
    item_ = !verify ? RodItem::Unchecked : throwable ? selection.throwableKind : RodItem::Rod;
    skipOnEntity_ = cfg.autoRodSkipOnEntity;
    switchToWeapon_ = cfg.autoRodSwitchToWeapon;
    variation_ = throwable ? 0 : cfg.autoRodDelayVariation;
    castDelay_ = cfg.autoRodCastDelayTicks + ExtraTicks(cfg.autoRodDelayVariation);
    adaptive_ = cfg.autoRodAdaptiveExtension && item_ == RodItem::Rod && !request.holdToExtend;
    releaseOnHitMiss_ = cfg.autoRodReleaseOnHitMiss &&
        (item_ == RodItem::Rod || item_ == RodItem::Unchecked) && !request.holdToExtend;
    bobberSeen_ = false;
    bobberHooked_ = false;
    bobberLanded_ = false;
    phase_ = Phase::Selected;
    originalSlot_ = originalSlot;
    targetSlot_ = targetSlot;
    phaseStartTick_ = selectTick;
    startedAtMs_ = GetTickCount();
    extensionTicks_ = throwable ? 1 : request.extensionTicks;
    holdToExtend_ = !throwable && request.holdToExtend;
    ctx.setModuleStatus("autorod", "");
}

} // namespace game
} // namespace lc
