// modules/jump_reset.cpp
// Shared JumpReset implementation used by both native bridges.

#include "jump_reset.h"

#include "../jump_reset_core.h"

#include <cmath>
#include <cstdlib>
#include <string>

namespace lc {
namespace game {

namespace {

unsigned int NextTimingRoll() {
    unsigned int roll = static_cast<unsigned int>(std::rand()) & 0x7fffu;
    roll |= (static_cast<unsigned int>(std::rand()) & 0x7fffu) << 15;
    roll |= (static_cast<unsigned int>(std::rand()) & 0x3u) << 30;
    return roll;
}

} // namespace

JumpResetModule::JumpResetModule()
    : pending_(false), pendingKnockbackSatisfied_(false), holding_(false),
      prevHurt_(0), seenHurt_(0),
      triggerTick_(0), triggerTickKnown_(false), triggerMs_(0),
      triggerDelayTicks_(0), pendingHoldMs_(70),
      pressTick_(0), pressTickKnown_(false), pressMs_(0), pressHoldMs_(70),
      restoreFailSinceMs_(0), haveLastRestore_(false), lastRestoreMs_(0),
      statusSetMs_(0) {}

void JumpResetModule::setStatus(BridgeContext& ctx, const std::string& status,
                                DWORD nowMs) {
    if (status.empty()) {
        lastStatus_.clear();
        statusSetMs_ = 0;
        ctx.setModuleStatus("jumpreset", "");
        return;
    }
    statusSetMs_ = nowMs;
    if (lastStatus_ == status) return;
    lastStatus_ = status;
    ctx.setModuleStatus("jumpreset", status);
}

bool JumpResetModule::pressJump(BridgeContext& ctx, GameView& view,
                                DWORD nowMs, bool haveTick, int tick,
                                int holdMs) {
    if (!view.canSetBoundKey(BoundKey::Jump)) {
        setStatus(ctx, "Missing jump key mapping", nowMs);
        ctx.logRateLimited("jumpreset-key-missing",
            "JumpReset: missing jump key mapping.");
        return false;
    }
    bool jumpState = false;
    const bool jumpStateKnown = view.readBoundKeyState(BoundKey::Jump, jumpState);
    if (view.boundKeyDown(BoundKey::Jump) ||
        (jumpStateKnown && jumpState)) {
        // User is already holding jump: manual input wins.
        setStatus(ctx, "", nowMs);
        return false;
    }
    if (!ctx.ownership().acquire(Resource::Jump, Owner::JumpReset)) {
        setStatus(ctx, "Jump key is held by another module", nowMs);
        ctx.logRateLimited("jumpreset-key-busy",
            "JumpReset: jump key is held by another module.");
        return false;
    }
    if (!view.setBoundKeyPressed(BoundKey::Jump, true)) {
        ctx.ownership().release(Resource::Jump, Owner::JumpReset);
        setStatus(ctx, "Missing jump key mapping", nowMs);
        ctx.logRateLimited("jumpreset-key-missing",
            "JumpReset: missing jump key mapping.");
        return false;
    }
    holding_ = true;
    pending_ = false;
    pressMs_ = nowMs;
    pressTick_ = haveTick ? tick : 0;
    pressTickKnown_ = haveTick;
    pressHoldMs_ = jumpreset::ClampHoldMs(holdMs);
    restoreFailSinceMs_ = 0;
    setStatus(ctx, "", nowMs);
    ctx.logRateLimited("jumpreset-start", "JumpReset: jump pressed.", 250);
    return true;
}

bool JumpResetModule::attemptRelease(BridgeContext& ctx, GameView& view,
                                     DWORD nowMs) {
    if (!holding_) {
        ctx.ownership().release(Resource::Jump, Owner::JumpReset);
        return true;
    }
    bool current = false;
    const bool currentKnown = view.readBoundKeyState(BoundKey::Jump, current);
    if (currentKnown && !current) {
        // The user or another owner changed the key after our synthetic press.
        // Manual input wins: release ownership without overwriting it.
        holding_ = false;
        restoreFailSinceMs_ = 0;
        ctx.ownership().release(Resource::Jump, Owner::JumpReset);
        setStatus(ctx, "", nowMs);
        ctx.logRateLimited("jumpreset-restored",
            "JumpReset: jump key released externally.", 250);
        return true;
    }
    const bool physical = view.boundKeyDown(BoundKey::Jump);
    if (view.setBoundKeyPressed(BoundKey::Jump, physical)) {
        holding_ = false;
        restoreFailSinceMs_ = 0;
        ctx.ownership().release(Resource::Jump, Owner::JumpReset);
        setStatus(ctx, "", nowMs);
        ctx.logRateLimited("jumpreset-restored",
            "JumpReset: jump key restored.", 250);
        return true;
    }
    if (restoreFailSinceMs_ == 0) restoreFailSinceMs_ = nowMs;
    if (static_cast<DWORD>(nowMs - restoreFailSinceMs_) >=
        jumpreset::kRestoreGiveUpMs) {
        holding_ = false;
        restoreFailSinceMs_ = 0;
        ctx.ownership().release(Resource::Jump, Owner::JumpReset);
        setStatus(ctx, "Failed to restore jump key", nowMs);
        ctx.logRateLimited("jumpreset-restore-giveup",
            "JumpReset: restoring jump key failed; released ownership.");
        return false;
    }
    setStatus(ctx, "Failed to restore jump key", nowMs);
    ctx.logRateLimited("jumpreset-restore-fail",
        "JumpReset: restoring jump key failed; retrying.");
    return false;
}

void JumpResetModule::tick(BridgeContext& ctx, GameView& view,
                           const lc::SharedConfig& cfg) {
    const DWORD nowMs = GetTickCount();
    if (!lastStatus_.empty() && statusSetMs_ != 0 &&
        static_cast<DWORD>(nowMs - statusSetMs_) >= 500u) {
        setStatus(ctx, "", nowMs);
    }
    const RuntimeFlags flags = view.runtimeFlags();

    int tick = 0;
    const bool haveTick = view.readPlayerTick(tick);

    float health = 0.0f;
    const bool healthKnown = view.readHealth(health);
    const bool alive = !healthKnown || health > 0.0f;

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

    if (holding_) {
        jumpreset::JumpResetReleaseInput rel;
        rel.holding = true;
        rel.enabled = cfg.jumpReset;
        rel.guiOpen = view.screenOpen();
        rel.inWorld = flags.inWorld;
        rel.focused = flags.focused;
        rel.worldTransitionActive = flags.worldTransitionActive;
        rel.alive = alive;
        rel.movementUnsafe = movementUnsafe();
        rel.holdMs = pressHoldMs_;
        rel.tickKnown = haveTick;
        rel.pressTickKnown = pressTickKnown_;
        rel.currentTick = haveTick ? tick : pressTick_;
        rel.pressTick = pressTick_;
        rel.nowMs = static_cast<unsigned int>(nowMs);
        rel.pressMs = static_cast<unsigned int>(pressMs_);
        if (jumpreset::ShouldReleaseJumpReset(rel)) {
            if (attemptRelease(ctx, view, nowMs)) {
                haveLastRestore_ = true;
                lastRestoreMs_ = nowMs;
            }
        }
        if (cfg.jumpReset && flags.mapped && flags.inWorld) {
            int heldHurt = 0;
            if (view.readHurtTime(heldHurt)) {
                prevHurt_ = heldHurt;
                seenHurt_ = heldHurt;
            } else {
                seenHurt_ = 1000;
            }
        }
        if (holding_) return;
        if (!cfg.jumpReset) {
            pending_ = false;
            prevHurt_ = 0;
            seenHurt_ = 0;
            haveLastRestore_ = false;
            lastRestoreMs_ = 0;
            setStatus(ctx, "", nowMs);
            return;
        }
        // A completed release can still process a fresh edge in the same tick.
    }

    if (!cfg.jumpReset) {
        pending_ = false;
        prevHurt_ = 0;
        seenHurt_ = 0;
        haveLastRestore_ = false;
        setStatus(ctx, "", nowMs);
        return;
    }

    if (!flags.mapped || !flags.inWorld) {
        pending_ = false;
        prevHurt_ = 0;
        seenHurt_ = 0;
        haveLastRestore_ = false;
        setStatus(ctx, "", nowMs);
        return;
    }

    PlayerState player;
    if (!view.readPlayer(player) || !player.available) {
        pending_ = false;
        prevHurt_ = 0;
        seenHurt_ = 0;
        setStatus(ctx, "", nowMs);
        return;
    }

    if (flags.worldTransitionActive) {
        pending_ = false;
        prevHurt_ = 0;
        seenHurt_ = 0;
        haveLastRestore_ = false;
        setStatus(ctx, "", nowMs);
        return;
    }
    if (!alive) haveLastRestore_ = false;

    int hurtTime = 0;
    bool onGround = false;
    if (!view.readHurtTime(hurtTime) || !view.readOnGround(onGround)) {
        pending_ = false;
        prevHurt_ = 0;
        seenHurt_ = 1000;
        setStatus(ctx, "Missing hurtTime or onGround mapping", nowMs);
        ctx.logRateLimited("jumpreset-missing-hurt",
            "JumpReset: missing hurtTime or onGround mapping.");
        return;
    }

    const int prevHurtForEdge = prevHurt_;
    prevHurt_ = hurtTime;
    seenHurt_ = hurtTime;
    const bool newHurtEdge = hurtTime > 0 && hurtTime > prevHurtForEdge;

    if (!view.canSetBoundKey(BoundKey::Jump)) {
        pending_ = false;
        setStatus(ctx, "Missing jump key mapping", nowMs);
        ctx.logRateLimited("jumpreset-key-missing",
            "JumpReset: missing jump key mapping.");
        return;
    }

    const bool canAct = !view.screenOpen() && flags.focused &&
        !flags.worldTransitionActive && alive;

    if (pending_) {
        if (cfg.jumpResetRequireKnockback && !pendingKnockbackSatisfied_) {
            MotionState motion;
            if (view.readMotion(motion) && motion.valid &&
                std::isfinite(motion.x) && std::isfinite(motion.y) &&
                std::isfinite(motion.z)) {
                if (motion.y > 0.0) pendingKnockbackSatisfied_ = true;
            } else {
                // Fail open when the motion mapping is unavailable.
                pendingKnockbackSatisfied_ = true;
            }
        }
        bool sprinting = false;
        const bool sprintKnown = cfg.jumpResetRequireSprinting
            ? view.readSprinting(sprinting) : false;
        jumpreset::JumpResetPendingInput pend;
        pend.enabled = cfg.jumpReset;
        pend.guiOpen = view.screenOpen();
        pend.inWorld = flags.inWorld;
        pend.focused = flags.focused;
        pend.worldTransitionActive = flags.worldTransitionActive;
        pend.alive = alive;
        pend.movementUnsafe = movementUnsafe();
        pend.movingForward = cfg.jumpResetRequireForward
            ? view.boundKeyDown(BoundKey::Forward) : false;
        pend.requireForward = cfg.jumpResetRequireForward;
        pend.sprinting = sprinting;
        pend.sprintingKnown = sprintKnown;
        pend.requireSprinting = cfg.jumpResetRequireSprinting;
        pend.mouseDown = cfg.jumpResetRequireMouse
            ? view.rawKeyDown(RawKey::LeftMouse) : false;
        pend.requireMouse = cfg.jumpResetRequireMouse;
        pend.tickKnown = haveTick && triggerTickKnown_;
        pend.currentTick = haveTick ? tick : 0;
        pend.triggerTick = triggerTick_;
        pend.nowMs = static_cast<unsigned int>(nowMs);
        pend.triggerMs = static_cast<unsigned int>(triggerMs_);
        pend.delayTicks = triggerDelayTicks_;
        pend.requireKnockback = cfg.jumpResetRequireKnockback;
        pend.knockbackSatisfied = !cfg.jumpResetRequireKnockback ||
            pendingKnockbackSatisfied_;
        if (jumpreset::ShouldCancelJumpResetPending(pend)) {
            if (pend.requireKnockback && !pend.knockbackSatisfied &&
                jumpreset::HasElapsed(pend.nowMs, pend.triggerMs,
                                      jumpreset::kKnockbackWaitMs)) {
                ctx.logRateLimited("jumpreset-skip-knockback",
                    "JumpReset: hit without upward knockback.");
            }
            pending_ = false;
            setStatus(ctx, "", nowMs);
            return;
        }
        if (!jumpreset::ShouldApplyJumpResetPending(pend)) return;
        pending_ = false;
        pressJump(ctx, view, nowMs, haveTick, tick, pendingHoldMs_);
        return;
    }

    if (!canAct || !newHurtEdge || !onGround) return;
    if (!jumpreset::CooldownReady(static_cast<unsigned int>(nowMs),
            haveLastRestore_, static_cast<unsigned int>(lastRestoreMs_),
            cfg.jumpResetCooldownTicks)) {
        return;
    }

    bool movingForward = false;
    if (cfg.jumpResetRequireForward) {
        movingForward = view.boundKeyDown(BoundKey::Forward);
    }
    bool sprinting = false;
    bool sprintKnown = false;
    if (cfg.jumpResetRequireSprinting) {
        sprintKnown = view.readSprinting(sprinting);
    }

    CrosshairInfo cross;
    bool crossValid = false;
    bool targetPlayerKnown = false;
    bool targetPlayer = false;
    if (cfg.jumpResetRequireTarget) {
        const bool crossKnown = view.readCrosshair(cross);
        crossValid = crossKnown && cross.valid;
        targetPlayerKnown = crossValid && cross.entityHit &&
            cross.entityIsPlayerKnown;
        targetPlayer = crossValid && cross.entityHit && cross.entityIsPlayer;
    }

    bool weaponReadable = true;
    bool holdingWeapon = false;
    if (cfg.jumpResetRequireWeapon) {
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

    bool mouseDown = false;
    if (cfg.jumpResetRequireMouse) {
        mouseDown = view.rawKeyDown(RawKey::LeftMouse);
    }

    bool knockbackSatisfied = !cfg.jumpResetRequireKnockback;
    if (cfg.jumpResetRequireKnockback) {
        MotionState motion;
        if (view.readMotion(motion) && motion.valid &&
            std::isfinite(motion.x) && std::isfinite(motion.y) &&
            std::isfinite(motion.z)) {
            knockbackSatisfied = motion.y > 0.0;
        } else {
            // Fail open when the motion mapping is unavailable.
            knockbackSatisfied = true;
        }
    }

    bool jumpState = false;
    const bool jumpStateKnown = view.readBoundKeyState(BoundKey::Jump, jumpState);
    const bool jumpAlreadyDown = view.boundKeyDown(BoundKey::Jump) ||
        (jumpStateKnown && jumpState);

    jumpreset::JumpResetTriggerInput trig;
    trig.enabled = cfg.jumpReset;
    trig.guiOpen = view.screenOpen();
    trig.inWorld = flags.inWorld;
    trig.focused = flags.focused;
    trig.worldTransitionActive = flags.worldTransitionActive;
    trig.alive = alive;
    trig.movementUnsafe = movementUnsafe();
    trig.onGround = onGround;
    trig.hurtTime = hurtTime;
    trig.prevHurtTime = prevHurtForEdge;
    trig.movingForward = movingForward;
    trig.requireForward = cfg.jumpResetRequireForward;
    trig.sprinting = sprinting;
    trig.sprintingKnown = sprintKnown;
    trig.requireSprinting = cfg.jumpResetRequireSprinting;
    trig.targetIsPlayer = targetPlayer;
    trig.targetIsPlayerKnown = targetPlayerKnown;
    trig.requireTarget = cfg.jumpResetRequireTarget;
    trig.holdingWeapon = holdingWeapon;
    trig.requireWeapon = cfg.jumpResetRequireWeapon;
    trig.mouseDown = mouseDown;
    trig.requireMouse = cfg.jumpResetRequireMouse;
    trig.jumpAlreadyDown = jumpAlreadyDown;
    trig.chance = cfg.jumpResetChance;
    trig.roll = std::rand() % 100;
    if (!jumpreset::ShouldTriggerJumpReset(trig)) {
        if (cfg.jumpResetRequireSprinting && !sprintKnown && canAct) {
            setStatus(ctx, "Missing sprinting mapping", nowMs);
            ctx.logRateLimited("jumpreset-missing-sprint",
                "JumpReset: missing sprinting mapping.");
        } else if (cfg.jumpResetRequireTarget && canAct && crossValid &&
                   cross.entityHit && !targetPlayerKnown) {
            setStatus(ctx, "Missing player target mapping", nowMs);
            ctx.logRateLimited("jumpreset-missing-player",
                "JumpReset: missing player target mapping.");
        } else if (cfg.jumpResetRequireTarget && canAct && crossValid &&
                   cross.entityHit && targetPlayerKnown && !targetPlayer) {
            ctx.logRateLimited("jumpreset-skip-player",
                "JumpReset: target is not a player.");
        } else if (cfg.jumpResetRequireWeapon && !weaponReadable) {
            setStatus(ctx, "Missing weapon mapping", nowMs);
            ctx.logRateLimited("jumpreset-missing-weapon",
                "JumpReset: missing selected-slot or hotbar mapping.");
        } else if (jumpAlreadyDown) {
            ctx.logRateLimited("jumpreset-skip-jump-held",
                "JumpReset: jump key is already held.");
        }
        return;
    }

    const int sampledDelay = jumpreset::SampleDelayTicks(
        cfg.jumpResetDelayTicks, cfg.jumpResetRandomize, NextTimingRoll());
    const int sampledHold = jumpreset::SampleHoldMs(
        cfg.jumpResetHoldMs, cfg.jumpResetRandomize, NextTimingRoll());
    if (sampledDelay <= 0 && knockbackSatisfied) {
        pressJump(ctx, view, nowMs, haveTick, tick, sampledHold);
        return;
    }
    pending_ = true;
    pendingKnockbackSatisfied_ = knockbackSatisfied;
    triggerTick_ = haveTick ? tick : 0;
    triggerTickKnown_ = haveTick;
    triggerMs_ = nowMs;
    triggerDelayTicks_ = sampledDelay;
    pendingHoldMs_ = sampledHold;
    setStatus(ctx, "", nowMs);
}

void JumpResetModule::reset(BridgeContext& ctx, GameView& view) {
    const DWORD nowMs = GetTickCount();
    pending_ = false;
    pendingKnockbackSatisfied_ = false;
    if (holding_) {
        attemptRelease(ctx, view, nowMs);
        if (holding_) {
            // Preserve holding/ownership so the next tick retries the release.
            prevHurt_ = 0;
            seenHurt_ = 0;
            return;
        }
    } else {
        ctx.ownership().release(Resource::Jump, Owner::JumpReset);
    }
    holding_ = false;
    prevHurt_ = 0;
    seenHurt_ = 0;
    triggerTick_ = 0;
    triggerTickKnown_ = false;
    triggerMs_ = 0;
    triggerDelayTicks_ = 0;
    pendingHoldMs_ = 70;
    pressTick_ = 0;
    pressTickKnown_ = false;
    pressMs_ = 0;
    pressHoldMs_ = 70;
    restoreFailSinceMs_ = 0;
    haveLastRestore_ = false;
    lastRestoreMs_ = 0;
    setStatus(ctx, "", nowMs);
}

void JumpResetModule::clearState(BridgeContext& ctx) {
    ctx.ownership().release(Resource::Jump, Owner::JumpReset);
    pending_ = false;
    pendingKnockbackSatisfied_ = false;
    holding_ = false;
    prevHurt_ = 0;
    seenHurt_ = 0;
    triggerTick_ = 0;
    triggerTickKnown_ = false;
    triggerMs_ = 0;
    triggerDelayTicks_ = 0;
    pendingHoldMs_ = 70;
    pressTick_ = 0;
    pressTickKnown_ = false;
    pressMs_ = 0;
    pressHoldMs_ = 70;
    restoreFailSinceMs_ = 0;
    haveLastRestore_ = false;
    lastRestoreMs_ = 0;
    lastStatus_.clear();
    statusSetMs_ = 0;
}

} // namespace game
} // namespace lc
