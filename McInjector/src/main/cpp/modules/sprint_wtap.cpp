// modules/sprint_wtap.cpp
// Shared WTap and Sprint implementations used by both native bridges.

#include "sprint_wtap.h"

#include "../sprint_wtap_core.h"

#include <cstdlib>
#include <string>

namespace lc {
namespace game {

SprintWTapModule::SprintWTapModule()
    : wtapPrevLmbDown_(false), wtapWasEnabled_(false), wtapPending_(false),
      wtapPendingConfirmed_(false), wtapConfirmTick_(0),
      wtapConfirmTickKnown_(false), wtapConfirmMs_(0),
      wtapInReset_(false), wtapForwardReleased_(false), wtapBackPressed_(false),
      wtapSneakPressed_(false), wtapTriggerTick_(0), wtapTriggerMs_(0),
      wtapReleaseTick_(0), wtapReleaseMs_(0), wtapRestoreFailSinceMs_(0),
      wtapHaveLastRestore_(false), wtapLastRestoreMs_(0),
      wtapPrevCounterValid_(false), wtapPrevCounter_(0),
      wtapPrevClickCounterValid_(false), wtapPrevClickCounter_(0),
      wtapPrevSwingValid_(false), wtapPrevSwinging_(false),
      wtapPrevSwingProgress_(0), sprintManaging_(false) {}

void SprintWTapModule::resetAttackSignal() {
    wtapPrevCounterValid_ = false;
    wtapPrevCounter_ = 0;
    wtapPrevClickCounterValid_ = false;
    wtapPrevClickCounter_ = 0;
    wtapPrevSwingValid_ = false;
    wtapPrevSwinging_ = false;
    wtapPrevSwingProgress_ = 0;
}

bool SprintWTapModule::sampleAttackSignal(GameView& view, bool& freshAttack,
                                           bool& ready) {
    freshAttack = false;
    ready = true;
    LocalAttackSignal signal;
    if (!view.readLocalAttackSignal(signal) || !signal.available) return false;
    bool fresh = false;
    if (signal.counterValid) {
        if (wtapPrevCounterValid_ && signal.counter < wtapPrevCounter_) {
            fresh = true;
        }
        wtapPrevCounter_ = signal.counter;
        wtapPrevCounterValid_ = true;
    } else if (signal.clickCounterValid) {
        if (signal.clickCounter != 0) ready = false;
        if (wtapPrevClickCounterValid_ && wtapPrevClickCounter_ == 0 &&
            signal.clickCounter > 0) {
            fresh = true;
        }
        wtapPrevClickCounter_ = signal.clickCounter;
        wtapPrevClickCounterValid_ = true;
    } else if (signal.swingValid) {
        const bool started = signal.swinging &&
            (!wtapPrevSwingValid_ || !wtapPrevSwinging_ ||
             signal.swingProgress < wtapPrevSwingProgress_);
        if (wtapPrevSwingValid_ && started) fresh = true;
        wtapPrevSwinging_ = signal.swinging;
        wtapPrevSwingProgress_ = signal.swingProgress;
        wtapPrevSwingValid_ = true;
    } else {
        return false;
    }
    freshAttack = fresh;
    return true;
}

bool SprintWTapModule::beginTap(BridgeContext& ctx, GameView& view, int mode) {
    auto applyKey = [&](BoundKey key, Resource resource, bool desired) -> bool {
        bool current = false;
        if (view.readBoundKeyState(key, current) && current == desired) {
            // Already in the desired state (for example Toggle Crouch is on):
            // do not write or claim ownership, so restore never toggles it back.
            return true;
        }
        if (!ctx.ownership().acquire(resource, Owner::WTap)) {
            ctx.setModuleStatus("wtap", std::string(ResourceName(resource)) +
                " key is held by another module");
            ctx.logRateLimited("wtap-key-busy", std::string("WTap: ") +
                ResourceName(resource) + " is held by another module.");
            return false;
        }
        if (!view.setBoundKeyPressed(key, desired)) {
            ctx.ownership().release(resource, Owner::WTap);
            ctx.setModuleStatus("wtap", "Missing movement key mapping");
            ctx.logRateLimited("wtap-key-missing", "WTap: movement key mapping missing.");
            return false;
        }
        if (key == BoundKey::Forward) wtapForwardReleased_ = true;
        if (key == BoundKey::Back) wtapBackPressed_ = true;
        if (key == BoundKey::Sneak) wtapSneakPressed_ = true;
        return true;
    };

    bool ok = true;
    if (mode == sprintwtap::kWTapModeWTap || mode == sprintwtap::kWTapModeSTap) {
        ok = applyKey(BoundKey::Forward, Resource::Forward, false);
    }
    if (ok && mode == sprintwtap::kWTapModeSTap) {
        ok = applyKey(BoundKey::Back, Resource::Back, true);
    }
    if (ok && mode == sprintwtap::kWTapModeSneak) {
        ok = applyKey(BoundKey::Sneak, Resource::Sneak, true);
    }
    if (!ok) {
        restoreTap(ctx, view);
        return false;
    }
    wtapInReset_ = wtapForwardReleased_ || wtapBackPressed_ || wtapSneakPressed_;
    if (!wtapInReset_) {
        ctx.setModuleStatus("wtap", "");
        return false;
    }
    ctx.setModuleStatus("wtap", "");
    const char* modeName = mode == sprintwtap::kWTapModeSTap ? "S-Tap" :
        (mode == sprintwtap::kWTapModeSneak ? "Sneak Tap" : "W-Tap");
    ctx.logRateLimited("wtap-start",
        std::string("WTap: ") + modeName + " started", 250);
    return true;
}

bool SprintWTapModule::restoreTap(BridgeContext& ctx, GameView& view) {
    bool ok = true;
    auto restoreKey = [&](BoundKey key, Resource resource, bool synthetic,
                          bool& flag) {
        if (!flag) return;
        bool current = false;
        const bool currentKnown = view.readBoundKeyState(key, current);
        if (currentKnown && current != synthetic) {
            // The user or another owner changed the key after we wrote it.
            // Manual input wins: release the claim without overwriting it.
            flag = false;
            ctx.ownership().release(resource, Owner::WTap);
            return;
        }
        const bool physical = view.boundKeyDown(key);
        if (view.setBoundKeyPressed(key, physical)) {
            flag = false;
            ctx.ownership().release(resource, Owner::WTap);
        } else {
            ok = false;
        }
    };
    restoreKey(BoundKey::Back, Resource::Back, true, wtapBackPressed_);
    restoreKey(BoundKey::Sneak, Resource::Sneak, true, wtapSneakPressed_);
    restoreKey(BoundKey::Forward, Resource::Forward, false, wtapForwardReleased_);
    wtapInReset_ = wtapForwardReleased_ || wtapBackPressed_ || wtapSneakPressed_;
    return ok && !wtapInReset_;
}

bool SprintWTapModule::attemptRestore(BridgeContext& ctx, GameView& view,
                                      DWORD nowMs) {
    if (restoreTap(ctx, view)) {
        wtapRestoreFailSinceMs_ = 0;
        ctx.setModuleStatus("wtap", "");
        ctx.logRateLimited("wtap-restored",
            "WTap: restored movement key(s)", 250);
        return true;
    }
    if (wtapRestoreFailSinceMs_ == 0) wtapRestoreFailSinceMs_ = nowMs;
    if (static_cast<DWORD>(nowMs - wtapRestoreFailSinceMs_) >=
        sprintwtap::kWTapRestoreGiveUpMs) {
        // Bounded cleanup: stop retrying forever if the mapping/JNI vanished.
        wtapForwardReleased_ = false;
        wtapBackPressed_ = false;
        wtapSneakPressed_ = false;
        wtapInReset_ = false;
        wtapRestoreFailSinceMs_ = 0;
        ctx.ownership().releaseAll(Owner::WTap);
        ctx.setModuleStatus("wtap", "Failed to restore movement key");
        ctx.logRateLimited("wtap-restore-giveup",
            "WTap: restoring movement keys failed; released ownership.");
        return false;
    }
    ctx.setModuleStatus("wtap", "Failed to restore movement key");
    ctx.logRateLimited("wtap-restore-fail",
        "WTap: restoring movement keys failed; retrying.");
    return false;
}

void SprintWTapModule::tickWTap(BridgeContext& ctx, GameView& view,
                                const lc::SharedConfig& cfg) {
    const bool lmbDown = view.rawKeyDown(RawKey::LeftMouse);
    const DWORD nowMs = GetTickCount();

    if (!cfg.wTap) {
        wtapWasEnabled_ = false;
        wtapPrevLmbDown_ = lmbDown;
        wtapPending_ = false;
        wtapPendingConfirmed_ = false;
        resetAttackSignal();
        if (wtapInReset_ || wtapForwardReleased_ || wtapBackPressed_ ||
            wtapSneakPressed_) {
            if (attemptRestore(ctx, view, nowMs)) {
                wtapHaveLastRestore_ = true;
                wtapLastRestoreMs_ = nowMs;
            }
        } else {
            ctx.setModuleStatus("wtap", "");
        }
        return;
    }

    if (!wtapWasEnabled_) {
        wtapWasEnabled_ = true;
        wtapPrevLmbDown_ = lmbDown;
        wtapPending_ = false;
        wtapPendingConfirmed_ = false;
        resetAttackSignal();
    }
    const bool attackEdge = lmbDown && !wtapPrevLmbDown_;
    wtapPrevLmbDown_ = lmbDown;

    const RuntimeFlags flags = view.runtimeFlags();
    PlayerState player;
    const bool playerOk = view.readPlayer(player) && player.available;
    if (!flags.mapped || !flags.inWorld || !playerOk) {
        wtapPending_ = false;
        wtapPendingConfirmed_ = false;
        wtapHaveLastRestore_ = false;
        wtapTriggerTick_ = 0;
        resetAttackSignal();
        if (wtapInReset_ || wtapForwardReleased_ || wtapBackPressed_ ||
            wtapSneakPressed_) {
            attemptRestore(ctx, view, nowMs);
        } else {
            ctx.setModuleStatus("wtap", "");
        }
        return;
    }

    if (flags.worldTransitionActive) {
        wtapHaveLastRestore_ = false;
        resetAttackSignal();
    }

    int tick = 0;
    const bool haveTick = view.readPlayerTick(tick);

    float health = 0.0f;
    const bool healthKnown = view.readHealth(health);
    const bool alive = !healthKnown || health > 0.0f;
    if (!alive) wtapHaveLastRestore_ = false;

    bool freshAttack = false;
    bool attackSignalReady = true;
    const bool attackSignalAvailable =
        sampleAttackSignal(view, freshAttack, attackSignalReady);
    if (wtapPending_ && freshAttack && !wtapPendingConfirmed_) {
        wtapPendingConfirmed_ = true;
        wtapConfirmTick_ = haveTick ? tick : 0;
        wtapConfirmTickKnown_ = haveTick;
        wtapConfirmMs_ = nowMs;
    }

    // Fail open when these rich movement mappings are unavailable, but do not
    // release movement keys while flying, climbing, riding, or in fluid.
    const auto movementUnsafe = [&view]() -> bool {
        GameView::FallGuards guards;
        if (view.readFallGuards(guards) &&
            (guards.flying || guards.climbing || guards.riding)) {
            return true;
        }
        bool inWater = false;
        bool inLava = false;
        if (view.readFluidState(inWater, inLava) && (inWater || inLava)) {
            return true;
        }
        return false;
    };

    if (wtapInReset_ || wtapForwardReleased_ || wtapBackPressed_ ||
        wtapSneakPressed_) {
        bool sprinting = false;
        const bool sprintKnown = view.readSprinting(sprinting);
        sprintwtap::WTapReleaseInput rel;
        rel.resetActive = true;
        rel.enabled = cfg.wTap;
        rel.guiOpen = view.screenOpen();
        rel.inWorld = flags.inWorld;
        rel.focused = flags.focused;
        rel.worldTransitionActive = flags.worldTransitionActive;
        rel.alive = alive;
        rel.forwardPhysicallyDown = view.boundKeyDown(BoundKey::Forward);
        rel.stillSprinting = sprinting;
        rel.sprintingKnown = sprintKnown;
        rel.tickKnown = haveTick;
        rel.currentTick = haveTick ? tick : wtapReleaseTick_;
        rel.releaseTick = wtapReleaseTick_;
        rel.nowMs = static_cast<unsigned int>(nowMs);
        rel.releaseMs = static_cast<unsigned int>(wtapReleaseMs_);
        rel.holdTicks = cfg.wTapHoldTicks;
        rel.movementUnsafe = movementUnsafe();
        if (sprintwtap::ShouldCancelWTapReset(rel) ||
            sprintwtap::ShouldRepressWTap(rel)) {
            if (attemptRestore(ctx, view, nowMs)) {
                wtapHaveLastRestore_ = true;
                wtapLastRestoreMs_ = nowMs;
            }
        }
        return;
    }

    if (wtapPending_) {
        bool sprinting = false;
        const bool sprintKnown = view.readSprinting(sprinting);
        bool grounded = true;
        if (cfg.wTapOnlyOnGround) {
            grounded = false;
            if (!view.readOnGround(grounded)) grounded = false;
        }
        sprintwtap::WTapPendingInput pend;
        pend.enabled = cfg.wTap;
        pend.guiOpen = view.screenOpen();
        pend.inWorld = flags.inWorld;
        pend.focused = flags.focused;
        pend.worldTransitionActive = flags.worldTransitionActive;
        pend.alive = alive;
        pend.forwardPhysicallyDown = view.boundKeyDown(BoundKey::Forward);
        pend.stillSprinting = sprinting;
        pend.sprintingKnown = sprintKnown;
        pend.tickKnown = haveTick;
        pend.currentTick = haveTick ? tick : 0;
        pend.triggerTick = wtapTriggerTick_;
        pend.nowMs = static_cast<unsigned int>(nowMs);
        pend.triggerMs = static_cast<unsigned int>(wtapTriggerMs_);
        pend.delayTicks = cfg.wTapDelayTicks;
        pend.movementUnsafe = movementUnsafe();
        pend.onlyOnGround = cfg.wTapOnlyOnGround;
        pend.grounded = grounded;
        pend.attackConfirmed = wtapPendingConfirmed_;
        pend.confirmTickKnown = wtapConfirmTickKnown_;
        pend.confirmTick = wtapConfirmTick_;
        pend.confirmMs = static_cast<unsigned int>(wtapConfirmMs_);
        if (sprintwtap::ShouldCancelWTapPending(pend)) {
            wtapPending_ = false;
            wtapPendingConfirmed_ = false;
            ctx.setModuleStatus("wtap", "");
            return;
        }
        if (!sprintwtap::ShouldReleaseWTapPending(pend)) return;
        wtapPending_ = false;
        wtapPendingConfirmed_ = false;
        if (!beginTap(ctx, view, cfg.wTapMode)) {
            if (wtapForwardReleased_ || wtapBackPressed_ || wtapSneakPressed_) {
                attemptRestore(ctx, view, nowMs);
            }
            return;
        }
        wtapReleaseTick_ = haveTick ? tick : wtapTriggerTick_;
        wtapReleaseMs_ = nowMs;
        return;
    }

    const bool canAct = !view.screenOpen() && flags.inWorld && flags.focused &&
        !flags.worldTransitionActive && alive;
    if (!canAct || !attackEdge || !attackSignalReady) return;
    if (!sprintwtap::WTapCooldownReady(static_cast<unsigned int>(nowMs),
            wtapHaveLastRestore_, static_cast<unsigned int>(wtapLastRestoreMs_),
            cfg.wTapCooldownTicks)) {
        return;
    }
    if (!attackSignalAvailable) {
        ctx.setModuleStatus("wtap", "Missing local attack mapping");
        ctx.logRateLimited("wtap-missing-attack",
            "WTap: missing local attack signal mapping.");
        return;
    }

    bool sprinting = false;
    const bool sprintKnown = view.readSprinting(sprinting);

    bool groundKnown = true;
    bool grounded = true;
    if (cfg.wTapOnlyOnGround) {
        grounded = false;
        groundKnown = view.readOnGround(grounded);
    }

    bool weaponReadable = true;
    bool holdingWeapon = false;
    if (cfg.wTapRequireWeapon) {
        int slot = -1;
        ItemStackInfo stack;
        if (view.readSelectedSlot(slot) && slot >= 0 && slot <= 8 &&
            view.readHotbarSlot(slot, stack)) {
            holdingWeapon = !stack.empty &&
                (stack.sword || stack.axe || stack.mace);
        } else {
            weaponReadable = false;
        }
    }

    CrosshairInfo cross;
    const bool crossKnown = view.readCrosshair(cross);
    const bool crossValid = crossKnown && cross.valid;
    const bool targetKnown = crossValid && cross.entityHit &&
        cross.entityIsLivingKnown;
    const bool targetLiving = crossValid && cross.entityHit &&
        (!cross.entityIsLivingKnown || cross.entityIsLiving);
    const bool lookingAtEntity =
        crossKnown ? targetLiving : flags.lookingAtEntity;
    const bool targetPlayerKnown =
        crossValid && cross.entityHit && cross.entityIsPlayerKnown;
    const bool targetPlayer =
        crossValid && cross.entityHit && cross.entityIsPlayer;

    sprintwtap::WTapTriggerInput trig;
    trig.enabled = cfg.wTap;
    trig.guiOpen = view.screenOpen();
    trig.inWorld = flags.inWorld;
    trig.focused = flags.focused;
    trig.worldTransitionActive = flags.worldTransitionActive;
    trig.alive = alive;
    trig.movingForward = view.boundKeyDown(BoundKey::Forward);
    trig.attackEdge = attackEdge;
    trig.lookingAtEntity = lookingAtEntity;
    trig.wasSprinting = sprinting;
    trig.sprintingKnown = sprintKnown;
    trig.grounded = cfg.wTapOnlyOnGround ? (groundKnown && grounded) : true;
    trig.onlyOnGround = cfg.wTapOnlyOnGround;
    trig.targetIsPlayer = targetPlayer;
    trig.targetIsPlayerKnown = targetPlayerKnown;
    trig.playersOnly = cfg.wTapPlayersOnly;
    trig.holdingWeapon = holdingWeapon;
    trig.requireWeapon = cfg.wTapRequireWeapon;
    trig.movementUnsafe = movementUnsafe();
    trig.chance = cfg.wTapChance;
    trig.roll = std::rand() % 100;
    if (!sprintwtap::ShouldTriggerWTap(trig)) {
        if (cfg.wTapOnlyOnGround && !groundKnown) {
            ctx.setModuleStatus("wtap", "Missing onGround mapping");
            ctx.logRateLimited("wtap-missing-ground",
                "WTap: missing onGround mapping.");
        } else if (cfg.wTapRequireWeapon && !weaponReadable) {
            ctx.setModuleStatus("wtap", "Missing weapon mapping");
            ctx.logRateLimited("wtap-missing-weapon",
                "WTap: missing selected-slot or hotbar mapping.");
        } else if (cfg.wTapPlayersOnly && lookingAtEntity && !targetPlayerKnown) {
            ctx.setModuleStatus("wtap", "Missing player target mapping");
            ctx.logRateLimited("wtap-missing-player",
                "WTap: missing player class mapping.");
        } else if (cfg.wTapPlayersOnly && lookingAtEntity && targetKnown &&
                   targetPlayerKnown && !targetPlayer) {
            ctx.logRateLimited("wtap-skip-player",
                "WTap: target is not a player.");
        }
        return;
    }

    wtapPending_ = true;
    wtapPendingConfirmed_ = freshAttack;
    if (freshAttack) {
        wtapConfirmTick_ = haveTick ? tick : 0;
        wtapConfirmTickKnown_ = haveTick;
        wtapConfirmMs_ = nowMs;
    } else {
        wtapConfirmTick_ = 0;
        wtapConfirmTickKnown_ = false;
        wtapConfirmMs_ = 0;
    }
    wtapTriggerTick_ = haveTick ? tick : 0;
    wtapTriggerMs_ = nowMs;
    ctx.setModuleStatus("wtap", "");
}

void SprintWTapModule::releaseSprint(BridgeContext& ctx, GameView& view) {
    if (!sprintManaging_) return;
    if (view.setBoundKeyPressed(BoundKey::Sprint, false)) {
        sprintManaging_ = false;
        ctx.ownership().release(Resource::Sprint, Owner::Sprint);
    }
}

void SprintWTapModule::tickSprint(BridgeContext& ctx, GameView& view,
                                  const lc::SharedConfig& cfg) {
    const bool isMovingForward = view.boundKeyDown(BoundKey::Forward);
    const RuntimeFlags flags = view.runtimeFlags();

    if (cfg.sprint) {
        ctx.setModuleStatus("sprint",
            view.canSetBoundKey(BoundKey::Sprint) ? "" : "Missing sprint key mapping");
    } else {
        ctx.setModuleStatus("sprint", "");
    }

    // WTap owns the sprint transition during its reset window: release the
    // synthetic press and keep it released until WTap restores its tapped keys.
    if (sprintwtap::ShouldSprintYieldToWTap(wtapInReset_)) {
        releaseSprint(ctx, view);
        return;
    }

    if (!cfg.sprint || !flags.mapped || view.screenOpen() || !flags.inWorld ||
        !flags.focused || flags.worldTransitionActive || !isMovingForward) {
        releaseSprint(ctx, view);
        return;
    }

    const bool hadOwnership = sprintManaging_;
    if (!ctx.ownership().acquire(Resource::Sprint, Owner::Sprint)) return;
    if (view.setBoundKeyPressed(BoundKey::Sprint, true)) {
        sprintManaging_ = true;
    } else if (!hadOwnership) {
        ctx.ownership().release(Resource::Sprint, Owner::Sprint);
    }
}

void SprintWTapModule::reset(BridgeContext& ctx, GameView& view) {
    wtapPending_ = false;
    wtapPendingConfirmed_ = false;
    wtapConfirmTick_ = 0;
    wtapConfirmTickKnown_ = false;
    wtapConfirmMs_ = 0;
    resetAttackSignal();
    wtapHaveLastRestore_ = false;
    if (wtapForwardReleased_ || wtapBackPressed_ || wtapSneakPressed_ ||
        wtapInReset_) {
        const DWORD nowMs = GetTickCount();
        if (!attemptRestore(ctx, view, nowMs)) {
            // Preserve tapped-key ownership and state so the next tick retries
            // restoring the player's physical input.
            wtapPrevLmbDown_ = false;
            wtapWasEnabled_ = false;
            releaseSprint(ctx, view);
            return;
        }
    }
    wtapForwardReleased_ = false;
    wtapBackPressed_ = false;
    wtapSneakPressed_ = false;
    wtapInReset_ = false;
    wtapPrevLmbDown_ = false;
    wtapWasEnabled_ = false;
    wtapTriggerTick_ = 0;
    wtapTriggerMs_ = 0;
    wtapReleaseTick_ = 0;
    wtapReleaseMs_ = 0;
    wtapRestoreFailSinceMs_ = 0;
    wtapHaveLastRestore_ = false;
    wtapLastRestoreMs_ = 0;

    releaseSprint(ctx, view);
    if (!sprintManaging_) {
        ctx.ownership().release(Resource::Sprint, Owner::Sprint);
    }
}

void SprintWTapModule::clearState(BridgeContext& ctx) {
    wtapPending_ = false;
    wtapPendingConfirmed_ = false;
    wtapConfirmTick_ = 0;
    wtapConfirmTickKnown_ = false;
    wtapConfirmMs_ = 0;
    resetAttackSignal();
    wtapInReset_ = false;
    wtapForwardReleased_ = false;
    wtapBackPressed_ = false;
    wtapSneakPressed_ = false;
    wtapPrevLmbDown_ = false;
    wtapWasEnabled_ = false;
    wtapTriggerTick_ = 0;
    wtapTriggerMs_ = 0;
    wtapReleaseTick_ = 0;
    wtapReleaseMs_ = 0;
    wtapRestoreFailSinceMs_ = 0;
    wtapHaveLastRestore_ = false;
    wtapLastRestoreMs_ = 0;
    sprintManaging_ = false;
    ctx.ownership().releaseAll(Owner::WTap);
    ctx.ownership().release(Resource::Sprint, Owner::Sprint);
}

} // namespace game
} // namespace lc
