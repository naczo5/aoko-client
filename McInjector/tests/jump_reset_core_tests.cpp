// Native harness tests for jump_reset_core.h.

#include <iostream>

#include "../src/main/cpp/jump_reset_core.h"

static int g_failures = 0;

static void ExpectTrue(bool cond, const char* message) {
    if (!cond) {
        std::cerr << "FAIL: " << message << std::endl;
        ++g_failures;
    }
}

static jumpreset::JumpResetTriggerInput ReadyTrigger() {
    jumpreset::JumpResetTriggerInput in;
    in.enabled = true;
    in.inWorld = true;
    in.focused = true;
    in.alive = true;
    in.onGround = true;
    in.hurtTime = 10;
    in.prevHurtTime = 0;
    in.movingForward = true;
    in.requireForward = true;
    in.chance = 100;
    in.roll = 99;
    return in;
}

static jumpreset::JumpResetPendingInput ReadyPending() {
    jumpreset::JumpResetPendingInput in;
    in.enabled = true;
    in.inWorld = true;
    in.focused = true;
    in.alive = true;
    in.movingForward = true;
    in.requireForward = true;
    in.tickKnown = true;
    in.triggerTick = 10;
    in.currentTick = 10;
    in.triggerMs = 1000;
    in.nowMs = 1000;
    return in;
}

static jumpreset::JumpResetReleaseInput ReadyRelease() {
    jumpreset::JumpResetReleaseInput in;
    in.holding = true;
    in.enabled = true;
    in.inWorld = true;
    in.focused = true;
    in.alive = true;
    in.holdMs = 70;
    in.tickKnown = true;
    in.pressTickKnown = true;
    in.currentTick = 11;
    in.pressTick = 10;
    in.nowMs = 1100;
    in.pressMs = 1000;
    return in;
}

static void TestTriggerGate() {
    ExpectTrue(jumpreset::ShouldTriggerJumpReset(ReadyTrigger()),
               "fresh ground hurt edge triggers");

    jumpreset::JumpResetTriggerInput in = ReadyTrigger();
    in.hurtTime = 0;
    ExpectTrue(!jumpreset::ShouldTriggerJumpReset(in), "zero hurtTime does not trigger");
    in = ReadyTrigger();
    in.prevHurtTime = 10;
    ExpectTrue(!jumpreset::ShouldTriggerJumpReset(in), "same hit does not trigger twice");
    in = ReadyTrigger();
    in.onGround = false;
    ExpectTrue(!jumpreset::ShouldTriggerJumpReset(in), "airborne does not trigger");
    in = ReadyTrigger();
    in.enabled = false;
    ExpectTrue(!jumpreset::ShouldTriggerJumpReset(in), "disabled does not trigger");
    in = ReadyTrigger();
    in.guiOpen = true;
    ExpectTrue(!jumpreset::ShouldTriggerJumpReset(in), "gui open blocks trigger");
    in = ReadyTrigger();
    in.inWorld = false;
    ExpectTrue(!jumpreset::ShouldTriggerJumpReset(in), "out of world blocks trigger");
    in = ReadyTrigger();
    in.focused = false;
    ExpectTrue(!jumpreset::ShouldTriggerJumpReset(in), "unfocused blocks trigger");
    in = ReadyTrigger();
    in.worldTransitionActive = true;
    ExpectTrue(!jumpreset::ShouldTriggerJumpReset(in), "world transition blocks trigger");
    in = ReadyTrigger();
    in.alive = false;
    ExpectTrue(!jumpreset::ShouldTriggerJumpReset(in), "dead player blocks trigger");
    in = ReadyTrigger();
    in.movementUnsafe = true;
    ExpectTrue(!jumpreset::ShouldTriggerJumpReset(in), "flight/climb/ride/fluid blocks trigger");
    in = ReadyTrigger();
    in.jumpAlreadyDown = true;
    ExpectTrue(!jumpreset::ShouldTriggerJumpReset(in), "user-held jump blocks trigger");

    in = ReadyTrigger();
    in.movingForward = false;
    ExpectTrue(!jumpreset::ShouldTriggerJumpReset(in), "required forward blocks trigger");
    in.requireForward = false;
    ExpectTrue(jumpreset::ShouldTriggerJumpReset(in), "forward filter can be disabled");

    in = ReadyTrigger();
    in.requireSprinting = true;
    in.sprintingKnown = true;
    in.sprinting = false;
    ExpectTrue(!jumpreset::ShouldTriggerJumpReset(in), "required sprinting blocks trigger");
    in.sprinting = true;
    ExpectTrue(jumpreset::ShouldTriggerJumpReset(in), "required sprinting allows squeeze");
    in.sprintingKnown = false;
    in.sprinting = false;
    ExpectTrue(!jumpreset::ShouldTriggerJumpReset(in), "unknown sprint mapping blocks required filter");

    in = ReadyTrigger();
    in.requireTarget = true;
    in.targetIsPlayerKnown = true;
    in.targetIsPlayer = false;
    ExpectTrue(!jumpreset::ShouldTriggerJumpReset(in), "target filter blocks non-player");
    in.targetIsPlayer = true;
    ExpectTrue(jumpreset::ShouldTriggerJumpReset(in), "target filter allows player");
    in.targetIsPlayerKnown = false;
    in.targetIsPlayer = false;
    ExpectTrue(!jumpreset::ShouldTriggerJumpReset(in), "unknown target mapping blocks filter");

    in = ReadyTrigger();
    in.requireWeapon = true;
    in.holdingWeapon = false;
    ExpectTrue(!jumpreset::ShouldTriggerJumpReset(in), "weapon filter blocks empty hand");
    in.holdingWeapon = true;
    ExpectTrue(jumpreset::ShouldTriggerJumpReset(in), "weapon filter allows weapon");

    in = ReadyTrigger();
    in.requireMouse = true;
    in.mouseDown = false;
    ExpectTrue(!jumpreset::ShouldTriggerJumpReset(in), "mouse filter blocks released mouse");
    in.mouseDown = true;
    ExpectTrue(jumpreset::ShouldTriggerJumpReset(in), "mouse filter allows held mouse");

    in = ReadyTrigger();
    in.chance = 0;
    in.roll = 0;
    ExpectTrue(!jumpreset::ShouldTriggerJumpReset(in), "chance 0 never triggers");
    in.chance = 50;
    in.roll = 49;
    ExpectTrue(jumpreset::ShouldTriggerJumpReset(in), "chance passes below threshold");
    in.roll = 50;
    ExpectTrue(!jumpreset::ShouldTriggerJumpReset(in), "chance fails at threshold");
}

static void TestRandomizedTiming() {
    ExpectTrue(jumpreset::SampleDelayTicks(0, true, 0) == 0,
               "zero delay stays immediate when randomized");
    ExpectTrue(jumpreset::SampleDelayTicks(0, true, 2) == 0,
               "zero delay ignores delay roll when randomized");
    ExpectTrue(jumpreset::SampleDelayTicks(2, false, 2) == 2,
               "randomize off keeps exact delay");
    ExpectTrue(jumpreset::SampleDelayTicks(2, true, 0) == 2,
               "delay roll 0 adds no ticks");
    ExpectTrue(jumpreset::SampleDelayTicks(2, true, 1) == 3,
               "delay roll 1 adds one tick");
    ExpectTrue(jumpreset::SampleDelayTicks(2, true, 2) == 4,
               "delay roll 2 adds two ticks");
    ExpectTrue(jumpreset::SampleDelayTicks(10, true, 2) == 12,
               "max delay can jitter to 12 effective ticks");

    jumpreset::JumpResetPendingInput in = ReadyPending();
    in.delayTicks = 12;
    in.currentTick = 21;
    ExpectTrue(!jumpreset::ShouldApplyJumpResetPending(in),
               "12-tick effective delay waits before threshold");
    in.currentTick = 22;
    ExpectTrue(jumpreset::ShouldApplyJumpResetPending(in),
               "12-tick effective delay applies at threshold");
    ExpectTrue(jumpreset::PendingTimeoutMs(12) >=
                   static_cast<unsigned int>(12 * 50),
               "pending timeout covers jittered delay");

    ExpectTrue(jumpreset::SampleHoldMs(70, false, 0) == 70,
               "randomize off keeps exact hold");
    ExpectTrue(jumpreset::SampleHoldMs(70, true, 1554) == 70,
               "hold roll without rare branch keeps base");
    ExpectTrue(jumpreset::SampleHoldMs(70, true, 1553) == 50,
               "hold roll shortens by up to 20 ms");
    ExpectTrue(jumpreset::SampleHoldMs(20, true, 1553) == 20,
               "hold randomize clamps to minimum hold");
    ExpectTrue(jumpreset::SampleHoldMs(70, true, 0) == 80,
               "rare hold branch extends by 10-30 ms");
    ExpectTrue(jumpreset::SampleHoldMs(500, true, 0) == 500,
               "hold randomize clamps to maximum hold");
    ExpectTrue(jumpreset::SampleHoldMs(70, true, 1553) == 50,
               "non-rare hold roll keeps shortened value");
}

static void TestPendingGate() {
    jumpreset::JumpResetPendingInput in = ReadyPending();
    ExpectTrue(jumpreset::ShouldApplyJumpResetPending(in), "zero delay applies immediately");
    in.delayTicks = 2;
    in.currentTick = 10;
    ExpectTrue(!jumpreset::ShouldApplyJumpResetPending(in), "delay keeps pending");
    in.currentTick = 11;
    ExpectTrue(!jumpreset::ShouldApplyJumpResetPending(in), "delay waits two ticks");
    in.currentTick = 12;
    ExpectTrue(jumpreset::ShouldApplyJumpResetPending(in), "delay applies at tick threshold");

    // Missing tick mapping uses wall delay.
    in = ReadyPending();
    in.delayTicks = 2;
    in.tickKnown = false;
    in.nowMs = 1000;
    ExpectTrue(!jumpreset::ShouldApplyJumpResetPending(in), "wall delay keeps pending");
    in.nowMs = 1100;
    ExpectTrue(jumpreset::ShouldApplyJumpResetPending(in), "wall delay applies after two ticks");

    // Stalled tick fallback still applies before pending timeout.
    in = ReadyPending();
    in.delayTicks = 2;
    in.currentTick = 10;
    in.nowMs = 1000 + 2 * 50 + 500;
    ExpectTrue(jumpreset::ShouldApplyJumpResetPending(in), "stalled ticks apply at wall backstop");

    // Pending expiry.
    in = ReadyPending();
    in.nowMs = 1000 + jumpreset::PendingTimeoutMs(0);
    ExpectTrue(jumpreset::ShouldCancelJumpResetPending(in), "pending wall timeout cancels");
    in = ReadyPending();
    in.currentTick = 10 + jumpreset::PendingMaxWaitTicks(0);
    ExpectTrue(jumpreset::ShouldCancelJumpResetPending(in), "pending tick limit cancels");

    // Knockback latch waits briefly for an upward motion update.
    in = ReadyPending();
    in.requireKnockback = true;
    in.knockbackSatisfied = false;
    ExpectTrue(!jumpreset::ShouldApplyJumpResetPending(in),
               "knockback filter waits for upward motion");
    in.nowMs = 1000 + jumpreset::kKnockbackWaitMs;
    ExpectTrue(jumpreset::ShouldCancelJumpResetPending(in),
               "knockback wait cancels without upward motion");
    in = ReadyPending();
    in.requireKnockback = true;
    in.knockbackSatisfied = true;
    ExpectTrue(jumpreset::ShouldApplyJumpResetPending(in),
               "satisfied knockback applies");

    // Guards re-checked during delay.
    in = ReadyPending();
    in.guiOpen = true;
    ExpectTrue(jumpreset::ShouldCancelJumpResetPending(in), "gui open cancels pending");
    in = ReadyPending();
    in.focused = false;
    ExpectTrue(jumpreset::ShouldCancelJumpResetPending(in), "focus loss cancels pending");
    in = ReadyPending();
    in.worldTransitionActive = true;
    ExpectTrue(jumpreset::ShouldCancelJumpResetPending(in), "world transition cancels pending");
    in = ReadyPending();
    in.alive = false;
    ExpectTrue(jumpreset::ShouldCancelJumpResetPending(in), "death cancels pending");
    in = ReadyPending();
    in.movementUnsafe = true;
    ExpectTrue(jumpreset::ShouldCancelJumpResetPending(in), "unsafe movement cancels pending");
    in = ReadyPending();
    in.movingForward = false;
    ExpectTrue(jumpreset::ShouldCancelJumpResetPending(in), "forward release cancels pending");
    in = ReadyPending();
    in.requireSprinting = true;
    in.sprintingKnown = true;
    in.sprinting = false;
    ExpectTrue(jumpreset::ShouldCancelJumpResetPending(in), "sprint stop cancels pending");
    in = ReadyPending();
    in.requireMouse = true;
    in.mouseDown = false;
    ExpectTrue(jumpreset::ShouldCancelJumpResetPending(in), "mouse release cancels pending");
}

static void TestReleaseGate() {
    jumpreset::JumpResetReleaseInput in = ReadyRelease();
    ExpectTrue(jumpreset::ShouldReleaseJumpReset(in), "release after hold and observed tick");
    in.currentTick = 10;
    in.nowMs = 1000;
    ExpectTrue(!jumpreset::ShouldReleaseJumpReset(in), "waits for hold and tick");

    in = ReadyRelease();
    in.tickKnown = true;
    in.pressTickKnown = true;
    in.currentTick = 10;
    in.nowMs = 1100;
    ExpectTrue(!jumpreset::ShouldReleaseJumpReset(in), "hold elapsed still waits for a tick");
    in.nowMs = 1000 + jumpreset::HoldStallReleaseMs(70);
    ExpectTrue(jumpreset::ShouldReleaseJumpReset(in), "stalled ticks release at bounded deadline");

    in = ReadyRelease();
    in.tickKnown = false;
    in.pressTickKnown = false;
    in.currentTick = 10;
    in.nowMs = 1030;
    ExpectTrue(!jumpreset::ShouldReleaseJumpReset(in), "unknown tick waits hold/wall tick");
    in.nowMs = 1070;
    ExpectTrue(jumpreset::ShouldReleaseJumpReset(in), "unknown tick releases at hold ms");

    in = ReadyRelease();
    in.holdMs = 500;
    in.currentTick = 20;
    in.nowMs = 1300;
    ExpectTrue(!jumpreset::ShouldReleaseJumpReset(in), "custom hold length is honored");
    in.nowMs = 1500;
    ExpectTrue(jumpreset::ShouldReleaseJumpReset(in), "custom hold releases at boundary");

    in = ReadyRelease();
    in.enabled = false;
    ExpectTrue(jumpreset::ShouldReleaseJumpReset(in), "disable releases immediately");
    in = ReadyRelease();
    in.guiOpen = true;
    ExpectTrue(jumpreset::ShouldReleaseJumpReset(in), "gui open releases immediately");
    in = ReadyRelease();
    in.focused = false;
    ExpectTrue(jumpreset::ShouldReleaseJumpReset(in), "focus loss releases immediately");
    in = ReadyRelease();
    in.worldTransitionActive = true;
    ExpectTrue(jumpreset::ShouldReleaseJumpReset(in), "world transition releases immediately");
    in = ReadyRelease();
    in.alive = false;
    ExpectTrue(jumpreset::ShouldReleaseJumpReset(in), "death releases immediately");
    in = ReadyRelease();
    in.movementUnsafe = true;
    ExpectTrue(jumpreset::ShouldReleaseJumpReset(in), "unsafe movement releases immediately");
    in = ReadyRelease();
    in.holding = false;
    ExpectTrue(!jumpreset::ShouldReleaseJumpReset(in), "inactive hold has nothing to release");
}

static void TestNoHurtCamGuard() {
    ExpectTrue(!jumpreset::NoHurtCamClearAllowed(0, false, 0, false, 0),
               "zero hurtTime never clears");
    ExpectTrue(jumpreset::NoHurtCamClearAllowed(10, false, 0, false, 0),
               "no filters allows clear");
    ExpectTrue(!jumpreset::NoHurtCamClearAllowed(10, true, 9, false, 0),
               "velocity must sample first");
    ExpectTrue(jumpreset::NoHurtCamClearAllowed(10, true, 10, false, 0),
               "velocity sampled allows clear");
    ExpectTrue(!jumpreset::NoHurtCamClearAllowed(10, false, 0, true, 0),
               "jump reset must sample first");
    ExpectTrue(jumpreset::NoHurtCamClearAllowed(10, false, 0, true, 10),
               "jump reset sampled allows clear");
    ExpectTrue(!jumpreset::NoHurtCamClearAllowed(10, true, 10, true, 9),
               "both modules must sample before clear");
    ExpectTrue(jumpreset::NoHurtCamClearAllowed(10, true, 10, true, 10),
               "both modules sampled allows clear");
    ExpectTrue(jumpreset::NoHurtCamClearAllowed(10, true, 10, true, 1000),
               "missing jump mapping sentinel allows clear");
}

static void TestCooldownAndClamps() {
    ExpectTrue(jumpreset::CooldownReady(1000, false, 0, 10), "no prior restore is ready");
    ExpectTrue(jumpreset::CooldownReady(1000, true, 0, 0), "zero cooldown is ready");
    ExpectTrue(!jumpreset::CooldownReady(1100, true, 1000, 4), "cooldown blocks early retrigger");
    ExpectTrue(jumpreset::CooldownReady(1200, true, 1000, 4), "cooldown allows at boundary");
    ExpectTrue(jumpreset::CooldownReady(1000, true, 0xFFFFFF00u, 4),
               "cooldown handles GetTickCount wrap");
    ExpectTrue(jumpreset::CooldownReady(1000000000u, true, 10u, 40),
               "long session cooldown is not stuck");

    ExpectTrue(jumpreset::ClampDelayTicks(-1) == 0, "delay below min clamps");
    ExpectTrue(jumpreset::ClampDelayTicks(50) == 10, "delay above max clamps");
    ExpectTrue(jumpreset::ClampHoldMs(0) == 20, "hold below min clamps");
    ExpectTrue(jumpreset::ClampHoldMs(900) == 500, "hold above max clamps");
    ExpectTrue(jumpreset::ClampCooldownTicks(-1) == 0, "cooldown below min clamps");
    ExpectTrue(jumpreset::ClampCooldownTicks(90) == 40, "cooldown above max clamps");
    ExpectTrue(jumpreset::HasElapsed(10, 0xFFFFFFF0u, 25), "elapsed across wrap");
    ExpectTrue(!jumpreset::HasElapsed(5, 0xFFFFFFF0u, 25), "not elapsed across wrap");
    ExpectTrue(jumpreset::HasElapsedTicks(12, 10, 2), "tick elapsed boundary");
    ExpectTrue(!jumpreset::HasElapsedTicks(11, 10, 2), "tick not elapsed before boundary");
}

int main() {
    TestTriggerGate();
    TestRandomizedTiming();
    TestPendingGate();
    TestReleaseGate();
    TestNoHurtCamGuard();
    TestCooldownAndClamps();
    if (g_failures == 0) {
        std::cout << "jump_reset_core_tests: all passed" << std::endl;
        return 0;
    }
    std::cerr << "jump_reset_core_tests: " << g_failures << " failure(s)" << std::endl;
    return 1;
}
