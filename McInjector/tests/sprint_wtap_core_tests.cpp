// Native harness tests for sprint_wtap_core.h.

#include <iostream>

#include "../src/main/cpp/sprint_wtap_core.h"

static int g_failures = 0;

static void ExpectTrue(bool cond, const char* message) {
    if (!cond) {
        std::cerr << "FAIL: " << message << std::endl;
        ++g_failures;
    }
}

static sprintwtap::WTapTriggerInput ReadyTrigger() {
    sprintwtap::WTapTriggerInput in;
    in.enabled = true;
    in.inWorld = true;
    in.focused = true;
    in.alive = true;
    in.movingForward = true;
    in.attackEdge = true;
    in.lookingAtEntity = true;
    in.wasSprinting = true;
    in.sprintingKnown = true;
    in.chance = 100;
    in.roll = 99;
    return in;
}

static sprintwtap::WTapPendingInput ReadyPending() {
    sprintwtap::WTapPendingInput in;
    in.enabled = true;
    in.inWorld = true;
    in.focused = true;
    in.alive = true;
    in.forwardPhysicallyDown = true;
    in.stillSprinting = true;
    in.sprintingKnown = true;
    in.tickKnown = true;
    in.triggerTick = 10;
    in.currentTick = 11;
    in.triggerMs = 1000;
    in.nowMs = 1050;
    in.onlyOnGround = false;
    in.grounded = true;
    return in;
}

static sprintwtap::WTapReleaseInput ReadyRelease() {
    sprintwtap::WTapReleaseInput in;
    in.resetActive = true;
    in.enabled = true;
    in.inWorld = true;
    in.focused = true;
    in.alive = true;
    in.forwardPhysicallyDown = true;
    in.stillSprinting = true;
    in.sprintingKnown = true;
    in.tickKnown = true;
    in.releaseTick = 10;
    in.currentTick = 10;
    in.releaseMs = 1000;
    in.nowMs = 1000;
    in.holdTicks = 2;
    return in;
}

static void TestWTapTriggerGate() {
    ExpectTrue(sprintwtap::ShouldTriggerWTap(ReadyTrigger()), "attack edge while sprinting triggers");

    sprintwtap::WTapTriggerInput in = ReadyTrigger();
    in.attackEdge = false;
    ExpectTrue(!sprintwtap::ShouldTriggerWTap(in), "held click without fresh edge does not trigger");

    in = ReadyTrigger();
    in.wasSprinting = false;
    ExpectTrue(!sprintwtap::ShouldTriggerWTap(in), "walking player does not trigger");

    in = ReadyTrigger();
    in.sprintingKnown = false;
    ExpectTrue(!sprintwtap::ShouldTriggerWTap(in), "unknown sprint state does not trigger");

    in = ReadyTrigger();
    in.enabled = false;
    ExpectTrue(!sprintwtap::ShouldTriggerWTap(in), "disabled module does not trigger");

    in = ReadyTrigger();
    in.guiOpen = true;
    ExpectTrue(!sprintwtap::ShouldTriggerWTap(in), "gui open blocks trigger");

    in = ReadyTrigger();
    in.inWorld = false;
    ExpectTrue(!sprintwtap::ShouldTriggerWTap(in), "out of world blocks trigger");

    in = ReadyTrigger();
    in.focused = false;
    ExpectTrue(!sprintwtap::ShouldTriggerWTap(in), "unfocused window blocks trigger");

    in = ReadyTrigger();
    in.worldTransitionActive = true;
    ExpectTrue(!sprintwtap::ShouldTriggerWTap(in), "world transition blocks trigger");

    in = ReadyTrigger();
    in.alive = false;
    ExpectTrue(!sprintwtap::ShouldTriggerWTap(in), "dead player blocks trigger");

    in = ReadyTrigger();
    in.movementUnsafe = true;
    ExpectTrue(!sprintwtap::ShouldTriggerWTap(in), "flying/climbing/riding/fluid blocks trigger");

    in = ReadyTrigger();
    in.movingForward = false;
    ExpectTrue(!sprintwtap::ShouldTriggerWTap(in), "requires forward input");

    in = ReadyTrigger();
    in.lookingAtEntity = false;
    ExpectTrue(!sprintwtap::ShouldTriggerWTap(in), "requires living entity under crosshair");

    in = ReadyTrigger();
    in.onlyOnGround = true;
    in.grounded = false;
    ExpectTrue(!sprintwtap::ShouldTriggerWTap(in), "only-on-ground blocks airborne trigger");
    in.grounded = true;
    ExpectTrue(sprintwtap::ShouldTriggerWTap(in), "only-on-ground allows grounded trigger");

    in = ReadyTrigger();
    in.playersOnly = true;
    in.targetIsPlayerKnown = true;
    in.targetIsPlayer = false;
    ExpectTrue(!sprintwtap::ShouldTriggerWTap(in), "players-only blocks mob target");
    in.targetIsPlayer = true;
    ExpectTrue(sprintwtap::ShouldTriggerWTap(in), "players-only allows player target");
    in.targetIsPlayerKnown = false;
    ExpectTrue(!sprintwtap::ShouldTriggerWTap(in), "players-only skips unknown target mapping");

    in = ReadyTrigger();
    in.requireWeapon = true;
    in.holdingWeapon = false;
    ExpectTrue(!sprintwtap::ShouldTriggerWTap(in), "require-weapon blocks empty hand");
    in.holdingWeapon = true;
    ExpectTrue(sprintwtap::ShouldTriggerWTap(in), "require-weapon allows held weapon");

    in = ReadyTrigger();
    in.chance = 0;
    in.roll = 0;
    ExpectTrue(!sprintwtap::ShouldTriggerWTap(in), "chance 0 never triggers");
    in.chance = 50;
    in.roll = 49;
    ExpectTrue(sprintwtap::ShouldTriggerWTap(in), "chance passes below threshold");
    in.roll = 50;
    ExpectTrue(!sprintwtap::ShouldTriggerWTap(in), "chance fails at threshold");
    in.chance = 100;
    in.roll = 99;
    ExpectTrue(sprintwtap::ShouldTriggerWTap(in), "chance 100 always triggers");
}

static void TestWTapPendingGate() {
    sprintwtap::WTapPendingInput in = ReadyPending();
    ExpectTrue(!sprintwtap::ShouldReleaseWTapPending(in), "pending without attack signal does not release");
    in.attackConfirmed = true;
    in.confirmTickKnown = true;
    in.confirmTick = 11;
    in.confirmMs = 1050;
    ExpectTrue(sprintwtap::ShouldReleaseWTapPending(in), "confirmed attack releases with zero delay");

    // Reaction delay defers the release from the confirmation tick.
    in = ReadyPending();
    in.attackConfirmed = true;
    in.confirmTickKnown = true;
    in.confirmTick = 11;
    in.confirmMs = 1050;
    in.delayTicks = 2;
    in.currentTick = 11;
    in.nowMs = 1050;
    ExpectTrue(!sprintwtap::ShouldReleaseWTapPending(in), "delay keeps confirmed release pending");
    in.currentTick = 13;
    ExpectTrue(sprintwtap::ShouldReleaseWTapPending(in), "delay releases after two ticks");

    // Confirmed delay with tick mapping unavailable uses wall time.
    in = ReadyPending();
    in.attackConfirmed = true;
    in.confirmTickKnown = false;
    in.tickKnown = false;
    in.confirmMs = 2000;
    in.nowMs = 2000;
    in.delayTicks = 2;
    ExpectTrue(!sprintwtap::ShouldReleaseWTapPending(in), "wall delay keeps release pending");
    in.nowMs = 2100;
    ExpectTrue(sprintwtap::ShouldReleaseWTapPending(in), "wall delay releases after 100 ms");

    // Confirmed delay with stalled ticks falls back to a bounded wall wait.
    in = ReadyPending();
    in.attackConfirmed = true;
    in.confirmTickKnown = true;
    in.confirmTick = 11;
    in.currentTick = 11;
    in.confirmMs = 2000;
    in.nowMs = 2000 + 2 * 50 + 250;
    in.delayTicks = 2;
    ExpectTrue(sprintwtap::ShouldReleaseWTapPending(in), "stalled ticks release at wall bound");

    // Pending expiry before an attack signal by wall clock and by ticks.
    in = ReadyPending();
    in.nowMs = in.triggerMs + sprintwtap::WTapPendingTimeoutMs();
    ExpectTrue(sprintwtap::ShouldCancelWTapPending(in), "pending wall timeout cancels");
    in = ReadyPending();
    in.currentTick = in.triggerTick + sprintwtap::WTapPendingMaxWaitTicks();
    ExpectTrue(sprintwtap::ShouldCancelWTapPending(in), "pending tick limit cancels");

    // Confirmed pending is no longer cancelled by the pre-attack timeout.
    in = ReadyPending();
    in.attackConfirmed = true;
    in.nowMs = in.triggerMs + 10000;
    in.currentTick = in.triggerTick + 100;
    ExpectTrue(!sprintwtap::ShouldCancelWTapPending(in), "confirmed pending survives pre-attack timeout");

    // Ground filter is re-checked during the reaction delay.
    in = ReadyPending();
    in.delayTicks = 2;
    in.onlyOnGround = true;
    in.grounded = false;
    ExpectTrue(sprintwtap::ShouldCancelWTapPending(in), "airborne during pending cancels");

    // Cancel conditions.
    in = ReadyPending();
    in.enabled = false;
    ExpectTrue(sprintwtap::ShouldCancelWTapPending(in), "disable cancels pending");
    in = ReadyPending();
    in.guiOpen = true;
    ExpectTrue(sprintwtap::ShouldCancelWTapPending(in), "gui open cancels pending");
    in = ReadyPending();
    in.inWorld = false;
    ExpectTrue(sprintwtap::ShouldCancelWTapPending(in), "leaving world cancels pending");
    in = ReadyPending();
    in.focused = false;
    ExpectTrue(sprintwtap::ShouldCancelWTapPending(in), "focus loss cancels pending");
    in = ReadyPending();
    in.worldTransitionActive = true;
    ExpectTrue(sprintwtap::ShouldCancelWTapPending(in), "world transition cancels pending");
    in = ReadyPending();
    in.alive = false;
    ExpectTrue(sprintwtap::ShouldCancelWTapPending(in), "death cancels pending");
    in = ReadyPending();
    in.movementUnsafe = true;
    ExpectTrue(sprintwtap::ShouldCancelWTapPending(in), "unsafe movement cancels pending");
    in = ReadyPending();
    in.forwardPhysicallyDown = false;
    ExpectTrue(sprintwtap::ShouldCancelWTapPending(in), "releasing W cancels pending");
    in = ReadyPending();
    in.stillSprinting = false;
    ExpectTrue(sprintwtap::ShouldCancelWTapPending(in), "already stopped sprinting cancels pending");
}

static void TestWTapReleaseGate() {
    sprintwtap::WTapReleaseInput in = ReadyRelease();
    ExpectTrue(!sprintwtap::ShouldCancelWTapReset(in), "active reset stays released");
    ExpectTrue(!sprintwtap::ShouldRepressWTap(in), "no re-press on release tick");
    in.currentTick = 11;
    in.nowMs = 1050;
    ExpectTrue(!sprintwtap::ShouldRepressWTap(in), "no re-press before two ticks");
    in.currentTick = 12;
    in.nowMs = 1100;
    ExpectTrue(!sprintwtap::ShouldRepressWTap(in), "waits for vanilla to stop sprinting");
    in.stillSprinting = false;
    ExpectTrue(sprintwtap::ShouldRepressWTap(in), "re-presses after stop and hold");

    // Bounded restore when sprinting never clears.
    in = ReadyRelease();
    in.stillSprinting = true;
    in.currentTick = in.releaseTick + sprintwtap::WTapMaxReleaseTicks(2);
    ExpectTrue(sprintwtap::ShouldRepressWTap(in), "bounded release restores forward key");

    // Unknown sprint mapping waits for the bounded restore instead of assuming stop.
    in = ReadyRelease();
    in.sprintingKnown = false;
    in.stillSprinting = false;
    in.currentTick = 12;
    ExpectTrue(!sprintwtap::ShouldRepressWTap(in), "unknown sprint state waits for timeout");
    in.currentTick = in.releaseTick + sprintwtap::WTapMaxReleaseTicks(2);
    ExpectTrue(sprintwtap::ShouldRepressWTap(in), "unknown sprint state restores at max");

    // Wall-clock liveness when player ticks stop advancing.
    in = ReadyRelease();
    in.tickKnown = false;
    in.sprintingKnown = false;
    in.releaseMs = 1000;
    in.nowMs = 1000 + sprintwtap::WTapMaxReleaseMs(2);
    ExpectTrue(sprintwtap::ShouldRepressWTap(in), "wall deadline restores when ticks stall");

    // Custom hold length requires more ticks before restoring.
    in = ReadyRelease();
    in.holdTicks = 5;
    in.stillSprinting = false;
    in.currentTick = 14;
    ExpectTrue(!sprintwtap::ShouldRepressWTap(in), "custom hold waits minimum ticks");
    in.currentTick = 15;
    ExpectTrue(sprintwtap::ShouldRepressWTap(in), "custom hold restores at hold ticks");

    // Cancel conditions.
    in = ReadyRelease();
    in.enabled = false;
    ExpectTrue(sprintwtap::ShouldCancelWTapReset(in), "disable cancels reset");
    in = ReadyRelease();
    in.guiOpen = true;
    ExpectTrue(sprintwtap::ShouldCancelWTapReset(in), "gui open cancels reset");
    in = ReadyRelease();
    in.inWorld = false;
    ExpectTrue(sprintwtap::ShouldCancelWTapReset(in), "leaving world cancels reset");
    in = ReadyRelease();
    in.focused = false;
    ExpectTrue(sprintwtap::ShouldCancelWTapReset(in), "focus loss cancels reset");
    in = ReadyRelease();
    in.worldTransitionActive = true;
    ExpectTrue(sprintwtap::ShouldCancelWTapReset(in), "world transition cancels reset");
    in = ReadyRelease();
    in.alive = false;
    ExpectTrue(sprintwtap::ShouldCancelWTapReset(in), "death cancels reset");
    in = ReadyRelease();
    in.movementUnsafe = true;
    ExpectTrue(sprintwtap::ShouldCancelWTapReset(in), "unsafe movement cancels reset");
    in = ReadyRelease();
    in.forwardPhysicallyDown = false;
    ExpectTrue(sprintwtap::ShouldCancelWTapReset(in), "releasing W cancels reset");
    in = ReadyRelease();
    in.resetActive = false;
    ExpectTrue(!sprintwtap::ShouldCancelWTapReset(in), "inactive reset has nothing to cancel");
    ExpectTrue(!sprintwtap::ShouldRepressWTap(in), "inactive reset never re-presses");
}

static void TestSprintYieldAndCooldown() {
    ExpectTrue(sprintwtap::ShouldSprintYieldToWTap(true), "sprint yields during wtap reset");
    ExpectTrue(!sprintwtap::ShouldSprintYieldToWTap(false), "sprint owns state outside reset");

    ExpectTrue(sprintwtap::WTapCooldownReady(1000, false, 0, 20), "no prior restore is ready");
    ExpectTrue(sprintwtap::WTapCooldownReady(1000, true, 0, 0), "zero cooldown is ready");
    ExpectTrue(!sprintwtap::WTapCooldownReady(1100, true, 1000, 4), "cooldown blocks early retrigger");
    ExpectTrue(sprintwtap::WTapCooldownReady(1200, true, 1000, 4), "cooldown allows at boundary");
    ExpectTrue(sprintwtap::WTapCooldownReady(1000, true, 0xFFFFFF00u, 4),
               "cooldown handles GetTickCount wrap");
    ExpectTrue(sprintwtap::WTapCooldownReady(1000000000u, true, 10u, 40),
               "long session cooldown is not stuck");

    ExpectTrue(sprintwtap::ClampWTapDelayTicks(-1) == 0, "delay below min clamps");
    ExpectTrue(sprintwtap::ClampWTapDelayTicks(50) == 10, "delay above max clamps");
    ExpectTrue(sprintwtap::ClampWTapHoldTicks(0) == 1, "hold below min clamps");
    ExpectTrue(sprintwtap::ClampWTapHoldTicks(50) == 10, "hold above max clamps");
    ExpectTrue(sprintwtap::ClampWTapCooldownTicks(-1) == 0, "cooldown below min clamps");
    ExpectTrue(sprintwtap::ClampWTapCooldownTicks(90) == 40, "cooldown above max clamps");
}

static void TestElapsed() {
    // GetTickCount wraps at 2^32; unsigned subtraction keeps ms checks correct.
    ExpectTrue(sprintwtap::HasElapsed(10, 0xFFFFFFF0u, 25), "elapsed across wrap");
    ExpectTrue(!sprintwtap::HasElapsed(5, 0xFFFFFFF0u, 25), "not elapsed across wrap");
    ExpectTrue(sprintwtap::HasElapsedTicks(12, 10, 2), "tick elapsed boundary");
    ExpectTrue(!sprintwtap::HasElapsedTicks(11, 10, 2), "tick not elapsed before boundary");
    ExpectTrue(!sprintwtap::HasElapsedTicks(10, 10, -1), "negative tick requirement rejected");
}

int main() {
    TestWTapTriggerGate();
    TestWTapPendingGate();
    TestWTapReleaseGate();
    TestSprintYieldAndCooldown();
    TestElapsed();
    if (g_failures == 0) {
        std::cout << "sprint_wtap_core_tests: all passed" << std::endl;
        return 0;
    }
    std::cerr << "sprint_wtap_core_tests: " << g_failures << " failure(s)" << std::endl;
    return 1;
}
