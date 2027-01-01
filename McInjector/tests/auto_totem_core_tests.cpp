// Sequence tests for the AutoTotem v2 decisions (auto_totem_core.h).
//
// These drive the sequences the bridge performs, not the predicates in
// isolation: a single SWAP click transaction (no cursor), a smart-offhand
// placement that refuses an occupied offhand, a skipped tick between two damage
// reads, and a refill arm that requires a readable offhand before a pop.
// Build with McInjector/run_tests.bat, or by hand:
//   g++ -std=c++11 -O2 -o auto_totem_core_tests auto_totem_core_tests.cpp

#include <cstring>
#include <iostream>

#include "../src/main/cpp/auto_totem_core.h"

static int g_failures = 0;

static void ExpectEq(int expected, int actual, const char* message)
{
    if (expected != actual) {
        std::cerr << "FAIL: " << message << " expected=" << expected
                  << " actual=" << actual << std::endl;
        ++g_failures;
    }
}

static void ExpectBool(bool expected, bool actual, const char* message)
{
    if (expected != actual) {
        std::cerr << "FAIL: " << message << " expected=" << (expected ? "true" : "false")
                  << " actual=" << (actual ? "true" : "false") << std::endl;
        ++g_failures;
    }
}

static void ExpectTrue(bool actual, const char* message)
{
    if (!actual) {
        std::cerr << "FAIL: " << message << std::endl;
        ++g_failures;
    }
}

static void ExpectFloat(float expected, float actual, const char* message)
{
    const float delta = expected - actual;
    if (delta > 0.0001f || delta < -0.0001f) {
        std::cerr << "FAIL: " << message << " expected=" << expected
                  << " actual=" << actual << std::endl;
        ++g_failures;
    }
}

// ---------------------------------------------------------------------------
// The pop gate
// ---------------------------------------------------------------------------

static void PredictionOffIsTheShippingCheck()
{
    ExpectBool(true, autototem::ShouldPopTotem(false, 10.0f, 10.0f, 40.0f, 20),
               "off: at the threshold pops");
    ExpectBool(true, autototem::ShouldPopTotem(false, 9.5f, 10.0f, 0.0f, 0),
               "off: below the threshold pops");
    ExpectBool(false, autototem::ShouldPopTotem(false, 10.5f, 10.0f, 40.0f, 20),
               "off: above the threshold does not pop, however large the spike");
}

static void PredictionPopsBeforeTheThresholdIsCrossed()
{
    ExpectBool(false, autototem::ShouldPopTotem(true, 18.0f, 10.0f, 7.0f, 0),
               "prediction: a survivable hit does not pop");
    ExpectBool(true, autototem::ShouldPopTotem(true, 17.0f, 10.0f, 7.0f, 0),
               "prediction: one hit early");
    ExpectBool(true, autototem::ShouldPopTotem(true, 20.0f, 10.0f, 7.0f, 4),
               "prediction: margin widens the band");
    ExpectBool(false, autototem::ShouldPopTotem(true, 20.0f, 10.0f, 0.0f, 4),
               "prediction: no spike, no early pop at full health");
}

// ---------------------------------------------------------------------------
// The damage window
// ---------------------------------------------------------------------------

static void TheWindowAgesByMillisecondsNotBySamples()
{
    autototem::DamageWindow window;
    window.SetWindowMs(500);
    window.Tick(1000, 6.0f);
    window.Tick(1200, 9.0f);
    for (unsigned long long t = 1220; t <= 1400; t += 20) window.Tick(t, 0.0f);
    ExpectFloat(9.0f, window.MaxSpike(1400), "window: both drops still inside 500 ms");
    ExpectEq(2, window.Count(), "window: zero drops are not stored");
    ExpectFloat(9.0f, window.MaxSpike(1500), "window: the boundary is inclusive");
    ExpectFloat(9.0f, window.MaxSpike(1700), "window: the later drop is still inside");
    ExpectFloat(0.0f, window.MaxSpike(1701), "window: both drops retired");
}

static void ASkippedTickContributesNoSample()
{
    autototem::DamageWindow window;
    window.SetWindowMs(500);
    window.Tick(2000, 12.0f);
    for (int i = 1; i <= 10; ++i) window.Tick(2000 + static_cast<unsigned long long>(i) * 5, 0.0f);
    ExpectFloat(12.0f, window.MaxSpike(2050), "window: skip ticks do not erase the spike");
    ExpectEq(1, window.Count(), "window: skip ticks store nothing");
}

static void HealingAndNegativeDropsAreNotDamage()
{
    autototem::DamageWindow window;
    window.SetWindowMs(500);
    window.Tick(10, -4.0f);
    window.Tick(20, 0.0f);
    ExpectEq(0, window.Count(), "window: healing is not a spike");
    ExpectFloat(0.0f, window.MaxSpike(20), "window: healing leaves no spike");
}

static void AResetForgetsEverything()
{
    autototem::DamageWindow window;
    window.Tick(100, 8.0f);
    ExpectFloat(8.0f, window.MaxSpike(100), "window: stored");
    window.Reset();
    ExpectEq(0, window.Count(), "window: reset drops the samples");
    ExpectFloat(0.0f, window.MaxSpike(100), "window: reset leaves no spike");
    ExpectEq(static_cast<int>(autototem::kDefaultSpikeWindowMs),
             static_cast<int>(window.WindowMs()),
             "window: reset restores the default lookback");
}

static void APopExcludedFromTheWindowCannotRepopAtFullHealth()
{
    autototem::DamageWindow window;
    window.SetWindowMs(500);
    window.Tick(1000, 5.0f);
    window.Tick(1200, 0.0f);
    const float spike = window.MaxSpike(1250);
    ExpectFloat(5.0f, spike, "pop: the pop's own drop is not in the window");
    ExpectBool(false, autototem::ShouldPopTotem(true, 20.0f, 10.0f, spike, 4),
               "pop: full health after a pop does not re-pop");
}

// ---------------------------------------------------------------------------
// Smart offhand
// ---------------------------------------------------------------------------

static autototem::SmartOffhandInput SmartBase()
{
    autototem::SmartOffhandInput input;
    input.offhandMode = 1;
    input.predictionEnabled = false;
    input.rawHealth = 20.0f;
    input.fullHealth = 20.0f;
    input.currentOffhandClass = autototem::OFFHAND_EMPTY;
    input.gappleInInventory = false;
    input.shieldInInventory = false;
    return input;
}

static void SmartOffhandIsInertAtItsDefault()
{
    autototem::SmartOffhandInput input = SmartBase();
    input.offhandMode = 0;
    input.gappleInInventory = true;
    ExpectEq(autototem::OFFHAND_OTHER, autototem::SmartOffhandPlacement(input),
             "smart: mode 0 places nothing");
}

static void SmartOffhandNeedsFullRawHealth()
{
    autototem::SmartOffhandInput input = SmartBase();
    input.gappleInInventory = true;
    input.rawHealth = 19.5f;
    ExpectEq(autototem::OFFHAND_OTHER, autototem::SmartOffhandPlacement(input),
             "smart: 19.5 raw health is not full");
    input.rawHealth = 20.0f;
    ExpectEq(autototem::OFFHAND_GAPPLE, autototem::SmartOffhandPlacement(input),
             "smart: full raw health places");
}

static void SmartOffhandOnlyFillsAnEmptyOffhand()
{
    autototem::SmartOffhandInput input = SmartBase();
    input.gappleInInventory = true;
    input.currentOffhandClass = autototem::OFFHAND_TOTEM;
    ExpectEq(autototem::OFFHAND_OTHER, autototem::SmartOffhandPlacement(input),
             "smart: never displaces a totem");
    input.currentOffhandClass = autototem::OFFHAND_GAPPLE;
    ExpectEq(autototem::OFFHAND_OTHER, autototem::SmartOffhandPlacement(input),
             "smart: idempotent, a placed gapple is not re-clicked");
    input.currentOffhandClass = autototem::OFFHAND_SHIELD;
    input.shieldInInventory = true;
    ExpectEq(autototem::OFFHAND_OTHER, autototem::SmartOffhandPlacement(input),
             "smart: never displaces a shield");
}

static void SmartOffhandPrefersTheAppleThenTheShield()
{
    autototem::SmartOffhandInput input = SmartBase();
    input.shieldInInventory = true;
    ExpectEq(autototem::OFFHAND_SHIELD, autototem::SmartOffhandPlacement(input),
             "smart: shield when there is no apple");
    input.gappleInInventory = true;
    ExpectEq(autototem::OFFHAND_GAPPLE, autototem::SmartOffhandPlacement(input),
             "smart: apple beats shield");
    ExpectBool(true,
               autototem::OffhandPriority(autototem::OFFHAND_TOTEM) <
                   autototem::OffhandPriority(autototem::OFFHAND_GAPPLE) &&
               autototem::OffhandPriority(autototem::OFFHAND_GAPPLE) <
                   autototem::OffhandPriority(autototem::OFFHAND_SHIELD),
               "smart: totem > gapple > shield");
}

static void SmartOffhandYieldsToPrediction()
{
    autototem::SmartOffhandInput input = SmartBase();
    input.gappleInInventory = true;
    input.predictionEnabled = true;
    ExpectEq(autototem::OFFHAND_OTHER, autototem::SmartOffhandPlacement(input),
             "smart: prediction on means the offhand is reserved for totems");
}

// ---------------------------------------------------------------------------
// Post-pop refill
// ---------------------------------------------------------------------------

static void AnAbsorbedHitDoesNotArmTheRefill()
{
    autototem::TotemRefillTracker tracker;
    ExpectBool(false, tracker.ObserveOffhand(true, true, true, autototem::OFFHAND_TOTEM),
               "refill: first sighting is not a pop");
    ExpectBool(false, tracker.Armed(), "refill: watching, not armed");
    for (int i = 0; i < 3; ++i) {
        ExpectBool(false, tracker.ObserveOffhand(true, true, true, autototem::OFFHAND_TOTEM),
                   "refill: an absorbed hit is not a pop");
    }
    ExpectBool(false, tracker.Armed(), "refill: an absorbed hit never arms the refill");
}

static void LosingTheTotemArmsTheRefillUntilItIsBack()
{
    autototem::TotemRefillTracker tracker;
    tracker.ObserveOffhand(true, true, true, autototem::OFFHAND_TOTEM);
    ExpectBool(true, tracker.ObserveOffhand(true, false, true, autototem::OFFHAND_EMPTY),
               "refill: losing the totem is the pop");
    ExpectBool(true, tracker.Armed(), "refill: armed after the pop");
    ExpectBool(false, tracker.ObserveOffhand(true, false, true, autototem::OFFHAND_EMPTY),
               "refill: still empty, still armed");
    ExpectBool(true, tracker.Armed(), "refill: a retry keeps the arm");
    ExpectBool(false, tracker.ObserveOffhand(true, true, true, autototem::OFFHAND_TOTEM),
               "refill: the totem is back");
    ExpectBool(false, tracker.Armed(), "refill: success disarms");
}

static void TheFirstSightingCannotArmWithoutAPreviousTotem()
{
    autototem::TotemRefillTracker tracker;
    ExpectBool(false, tracker.ObserveOffhand(true, false, true, autototem::OFFHAND_EMPTY),
               "refill: no previous totem, no pop");
    ExpectBool(false, tracker.Armed(), "refill: an empty offhand at enable is not a pop");
}

static void AnUnreadableOffhandDoesNotDeclareAPop()
{
    autototem::TotemRefillTracker tracker;
    tracker.ObserveOffhand(true, true, true, autototem::OFFHAND_TOTEM);
    ExpectBool(false, tracker.ObserveOffhand(false, false, false, autototem::OFFHAND_OTHER),
               "refill: an unreadable offhand is not a pop");
    ExpectBool(false, tracker.Armed(), "refill: an unreadable offhand does not arm");
    ExpectBool(true, tracker.ObserveOffhand(true, false, true, autototem::OFFHAND_EMPTY),
               "refill: a later readable loss still pops");
}

static void AWorldChangeDisarmsWithoutAPlacement()
{
    autototem::TotemRefillTracker tracker;
    tracker.ObserveOffhand(true, true, true, autototem::OFFHAND_TOTEM);
    tracker.ObserveOffhand(true, false, true, autototem::OFFHAND_EMPTY);
    ExpectBool(true, tracker.Armed(), "refill: armed");
    tracker.Clear();
    ExpectBool(false, tracker.Armed(), "refill: clear disarms");
    ExpectBool(false, tracker.ObserveOffhand(true, false, true, autototem::OFFHAND_EMPTY),
               "refill: after a clear the state is fresh");
}

static void AForeignOffhandDisarmsTheRefill()
{
    autototem::TotemRefillTracker tracker;
    tracker.ObserveOffhand(true, true, true, autototem::OFFHAND_TOTEM);
    tracker.ObserveOffhand(true, false, true, autototem::OFFHAND_OTHER);
    ExpectBool(false, tracker.Armed(), "refill: a foreign offhand disarms instead of looping");
    ExpectBool(true, tracker.TakeDisarmNotice(), "refill: the disarm is announced once");
    ExpectBool(false, tracker.TakeDisarmNotice(), "refill: the notice is not repeated");
}

static void AnUnreadableClassKeepsTheArmAndFailsOpen()
{
    autototem::TotemRefillTracker tracker;
    tracker.ObserveOffhand(true, true, true, autototem::OFFHAND_TOTEM);
    tracker.ObserveOffhand(true, false, true, autototem::OFFHAND_EMPTY);
    tracker.ObserveOffhand(true, false, false, autototem::OFFHAND_OTHER);
    ExpectBool(true, tracker.Armed(), "refill: an unknown class keeps the arm");
}

static void AForeignOffhandPlacedBySmartOffhandDisarmsToo()
{
    autototem::TotemRefillTracker tracker;
    tracker.ObserveOffhand(true, true, true, autototem::OFFHAND_TOTEM);
    tracker.ObserveOffhand(true, false, true, autototem::OFFHAND_GAPPLE);
    ExpectBool(false, tracker.Armed(), "refill: a gapple the module placed still disarms");
}

static void RepeatedFailedPlacementsDisarm()
{
    autototem::TotemRefillTracker tracker;
    tracker.ObserveOffhand(true, true, true, autototem::OFFHAND_TOTEM);
    tracker.ObserveOffhand(true, false, true, autototem::OFFHAND_EMPTY);
    int ticks = 0;
    while (tracker.Armed() && ticks < 1000) {
        tracker.NoteAttempt(false);
        ++ticks;
    }
    ExpectEq(autototem::TotemRefillTracker::kMaxFailedPlacements, ticks,
             "refill: the arm is bounded by the failed-placement cap");
    ExpectBool(true, tracker.TakeDisarmNotice(), "refill: the cap announces its disarm");
}

static void ASuccessfulPlacementResetsTheFailureCount()
{
    autototem::TotemRefillTracker tracker;
    tracker.ObserveOffhand(true, true, true, autototem::OFFHAND_TOTEM);
    tracker.ObserveOffhand(true, false, true, autototem::OFFHAND_EMPTY);
    for (int i = 0; i < autototem::TotemRefillTracker::kMaxFailedPlacements - 1; ++i) {
        tracker.NoteAttempt(false);
    }
    tracker.NoteAttempt(true);
    ExpectEq(0, tracker.FailedPlacements(), "refill: a click resets the failure count");
    ExpectBool(true, tracker.Armed(), "refill: a click keeps the arm");
}

// ---------------------------------------------------------------------------
// Behaviour modes and the single SWAP transaction
// ---------------------------------------------------------------------------

struct TxRun {
    autototem::TotemTx tx;
    unsigned long long nowMs;
    autototem::TotemTickInput in;

    TxRun(autototem::TotemMode mode, unsigned roll,
          int wantedClass = autototem::OFFHAND_TOTEM)
    {
        autototem::ResetTotemTx(&tx);
        const autototem::TotemStepTiming timing =
            autototem::RollTotemTiming(mode, roll, roll + 7, roll + 13, roll + 23, roll + 31);
        autototem::BeginTotemTx(&tx, mode, timing, 9, wantedClass, 0);
        nowMs = 0;
        in.nowMs = 0;
        in.offhandEmpty = true;
    }

    autototem::TotemPlan Step(unsigned long long advanceMs = 25)
    {
        if (advanceMs > 0) {
            nowMs += advanceMs;
            in.nowMs = nowMs;
        }
        return autototem::PlanTotemStep(&tx, in);
    }

    autototem::TotemPlan StepUntilAction(int maxSteps, unsigned long long advanceMs = 20)
    {
        autototem::TotemPlan plan;
        plan.action = autototem::TOTEM_ACTION_NONE;
        plan.slot = -1;
        plan.completesPlacement = false;
        plan.clearSite = autototem::PENDING_CLEAR_COUNT;
        plan.suppressKeys = false;
        for (int i = 0; i < maxSteps; ++i) {
            plan = Step(advanceMs);
            if (plan.action != autototem::TOTEM_ACTION_NONE) return plan;
        }
        return plan;
    }
};

static void LegitTimingIsRandomizedInsideItsRanges()
{
    const autototem::TotemStepTiming a =
        autototem::RollTotemTiming(autototem::TOTEM_MODE_LEGIT, 0, 300, 600, 900, 120);
    const autototem::TotemStepTiming b =
        autototem::RollTotemTiming(autototem::TOTEM_MODE_LEGIT, 55, 55, 55, 55, 55);
    ExpectTrue(a.openMs >= 150 && a.openMs <= 260, "legit: open dwell inside its band");
    ExpectTrue(a.hoverMs >= 160 && a.hoverMs <= 320, "legit: hover dwell inside its band");
    ExpectTrue(a.closeMs >= 180 && a.closeMs <= 350, "legit: close dwell inside its band");
    ExpectEq(0, a.swapDelayMs, "legit: no packet-only swap delay");
    ExpectTrue(a.openMs != b.openMs && a.hoverMs != b.hoverMs && a.closeMs != b.closeMs,
               "legit: different rolls give different delays");
}

static void PacketTimingIsFasterButStillRandomized()
{
    const autototem::TotemStepTiming a =
        autototem::RollTotemTiming(autototem::TOTEM_MODE_PACKET, 0, 0, 0, 0, 0);
    const autototem::TotemStepTiming b =
        autototem::RollTotemTiming(autototem::TOTEM_MODE_PACKET, 999, 0, 0, 0, 0);
    ExpectTrue(a.swapDelayMs >= 45 && a.swapDelayMs <= 95, "packet: swap delay inside its band");
    ExpectTrue(a.swapDelayMs != b.swapDelayMs, "packet: different rolls give different delays");
    ExpectEq(0, a.openMs, "packet: never opens a screen");
    ExpectEq(0, a.hoverMs, "packet: no visible hover dwell");
    ExpectEq(0, a.closeMs, "packet: no close dwell");
}

static void LegitWalksOpenSettleHoverSwapClose()
{
    TxRun run(autototem::TOTEM_MODE_LEGIT, 40);
    autototem::TotemPlan plan = run.Step(0);
    ExpectEq(autototem::TOTEM_ACTION_OPEN_SCREEN, plan.action, "legit: opens the screen");
    ExpectEq(autototem::TOTEM_STAGE_SETTLE, run.tx.stage, "legit: the open settles before hover");
    ExpectBool(false, plan.suppressKeys, "legit: a real screen needs no key muting");

    plan = run.Step(20);
    ExpectEq(autototem::TOTEM_ACTION_NONE, plan.action, "legit: the open dwell holds");
    const unsigned long long settleDue = run.tx.dueMs;
    ExpectTrue(settleDue > run.nowMs, "legit: the open dwell has time left");

    plan = run.StepUntilAction(80);
    ExpectEq(autototem::TOTEM_ACTION_CLICK, plan.action, "legit: the swap fires after hover");
    ExpectEq(9, plan.slot, "legit: the swap clicks the source slot");
    ExpectTrue(run.nowMs >= settleDue, "legit: not before the dwell elapsed");
    ExpectEq(autototem::TOTEM_STAGE_CLOSE, run.tx.stage, "legit: close is next");
    ExpectBool(true, plan.completesPlacement, "legit: the single swap completes placement");

    plan = run.Step(40);
    ExpectEq(autototem::TOTEM_ACTION_NONE, plan.action, "legit: the close dwell waits");
    plan = run.StepUntilAction(80, 40);
    ExpectEq(autototem::TOTEM_ACTION_CLOSE_SCREEN, plan.action, "legit: the last step closes");
    ExpectEq(autototem::TOTEM_STAGE_IDLE, run.tx.stage, "legit: the transaction is over");
    plan = run.Step(20);
    ExpectEq(autototem::TOTEM_ACTION_NONE, plan.action, "legit: nothing happens after the close");
}

static void PacketIsSilentAndSwapsAfterItsDelay()
{
    TxRun run(autototem::TOTEM_MODE_PACKET, 10);
    autototem::TotemPlan plan = run.Step(0);
    ExpectBool(false, plan.suppressKeys, "packet: keys stay untouched");
    ExpectEq(autototem::TOTEM_ACTION_NONE, plan.action, "packet: delay holds the swap");
    ExpectTrue(run.tx.dueMs > run.nowMs, "packet: the delay is armed");

    plan = run.StepUntilAction(80, 10);
    ExpectEq(autototem::TOTEM_ACTION_CLICK, plan.action, "packet: the swap fires after delay");
    ExpectEq(9, plan.slot, "packet: on the source slot");
    ExpectBool(true, plan.completesPlacement, "packet: the swap completes the transaction");
    ExpectEq(autototem::TOTEM_STAGE_PACKET_SETTLE, run.tx.stage,
             "packet: settles without a screen before another swap may start");
    ExpectTrue(run.nowMs >= static_cast<unsigned long long>(run.tx.timing.swapDelayMs), "packet: not before its delay elapsed");
    plan = run.Step(20);
    ExpectEq(autototem::TOTEM_ACTION_NONE, plan.action, "packet: nothing after the swap");
}

static void PacketSwapWaitsForReflectionOrCooldown()
{
    TxRun run(autototem::TOTEM_MODE_PACKET, 10);
    autototem::TotemPlan plan = run.StepUntilAction(80, 10);
    ExpectEq(autototem::TOTEM_ACTION_CLICK, plan.action, "settle: swap sent");
    ExpectEq(autototem::TOTEM_STAGE_PACKET_SETTLE, run.tx.stage, "settle: cooldown armed");
    for (int i = 0; i < 3; ++i) {
        plan = run.Step(20);
        ExpectEq(autototem::TOTEM_ACTION_NONE, plan.action,
                 "settle: no duplicate swap before offhand reflects or cooldown expires");
        ExpectEq(autototem::TOTEM_STAGE_PACKET_SETTLE, run.tx.stage,
                 "settle: transaction stays in bounded settle");
    }
    const unsigned long long remaining =
        run.tx.dueMs > run.nowMs ? run.tx.dueMs - run.nowMs : 0;
    plan = run.Step(remaining + 1);
    ExpectEq(autototem::TOTEM_ACTION_NONE, plan.action,
             "settle: cooldown expiry only re-enables the next transaction");
    ExpectEq(autototem::TOTEM_STAGE_IDLE, run.tx.stage,
             "settle: cooldown is bounded and cannot wedge");

    TxRun reflected(autototem::TOTEM_MODE_PACKET, 20);
    reflected.StepUntilAction(80, 10);
    reflected.in.swapReflected = true;
    plan = reflected.Step(1);
    ExpectEq(autototem::TOTEM_ACTION_NONE, plan.action, "settle: reflection ends quietly");
    ExpectEq(autototem::TOTEM_STAGE_IDLE, reflected.tx.stage,
             "settle: local offhand reflection ends the wait early");
}

static void TickWindowUsesActualExecutionTick()
{
    ExpectBool(true, autototem::TickInActionWindow(10, 10),
               "tick window: same expected tick is valid");
    ExpectBool(true, autototem::TickInActionWindow(11, 10),
               "tick window: next client tick is valid");
    ExpectBool(false, autototem::TickInActionWindow(12, 10),
               "tick window: two ticks late is stale");
    ExpectBool(false, autototem::TickInActionWindow(9, 10),
               "tick window: earlier tick is stale");
    ExpectBool(true, autototem::TickInActionWindow(-1, -1),
               "tick window: legacy negative expected tick skips the check");
    ExpectBool(false, autototem::TickInActionWindow(-1, 10),
               "tick window: unreadable live tick is rejected for a timed request");
}

static void OnlyOneSwapClickFires()
{
    TxRun run(autototem::TOTEM_MODE_LEGIT, 70);
    run.Step(0);
    int clicks = 0;
    for (int i = 0; i < 200; ++i) {
        const autototem::TotemPlan plan = run.Step(20);
        if (plan.action == autototem::TOTEM_ACTION_CLICK) ++clicks;
    }
    ExpectEq(1, clicks, "swap: a transaction sends exactly one SWAP click");
    ExpectEq(autototem::TOTEM_STAGE_IDLE, run.tx.stage, "swap: and ends after closing");
}

static void ADesiredClassIsLatchedAtBegin()
{
    TxRun run(autototem::TOTEM_MODE_LEGIT, 30, autototem::OFFHAND_GAPPLE);
    ExpectEq(autototem::OFFHAND_GAPPLE, run.tx.desiredClass, "latch: class kept at begin");
    run.Step(0);
    run.StepUntilAction(80, 20);
    ExpectEq(autototem::OFFHAND_GAPPLE, run.tx.desiredClass,
             "latch: transaction never re-decides its class");
}

static void AFilledOffhandCancelsASmartPlacement()
{
    TxRun run(autototem::TOTEM_MODE_LEGIT, 55, autototem::OFFHAND_GAPPLE);
    autototem::TotemPlan plan = run.Step(0);
    ExpectEq(autototem::TOTEM_ACTION_OPEN_SCREEN, plan.action, "occupied: opens");
    run.in.offhandEmpty = false;
    plan = run.Step(20);
    ExpectEq(autototem::TOTEM_ACTION_ABORT, plan.action,
             "occupied: a gapple placement into a filled offhand aborts");
    ExpectEq(autototem::PENDING_CLEAR_OFFHAND_OCCUPIED, plan.clearSite, "occupied: with its site");
    ExpectEq(autototem::TOTEM_STAGE_CLOSE, run.tx.stage,
             "occupied: legit still closes the screen it opened");
}

static void ATotemSwapReplacesAnOccupiedOffhand()
{
    TxRun run(autototem::TOTEM_MODE_LEGIT, 65, autototem::OFFHAND_TOTEM);
    autototem::TotemPlan plan = run.Step(0);
    ExpectEq(autototem::TOTEM_ACTION_OPEN_SCREEN, plan.action, "swap: opens");
    run.in.offhandEmpty = false;
    plan = run.StepUntilAction(80, 20);
    ExpectEq(autototem::TOTEM_ACTION_CLICK, plan.action, "swap: the swap still happens");
    ExpectEq(9, plan.slot, "swap: from the totem's slot");
}

static void PendingClearSitesAreNamed()
{
    ExpectBool(true, std::strcmp("offhand-occupied",
        autototem::PendingClearSiteName(autototem::PENDING_CLEAR_OFFHAND_OCCUPIED)) == 0,
        "clear sites: offhand-occupied named");
    ExpectBool(true, std::strcmp("tx-aborted",
        autototem::PendingClearSiteName(autototem::PENDING_CLEAR_TX_ABORTED)) == 0,
        "clear sites: tx-aborted named");
    ExpectBool(true, std::strcmp("do-not-clear",
        autototem::PendingClearSiteName(autototem::PENDING_CLEAR_COUNT)) == 0,
        "clear sites: sentinel named");
    ExpectEq(0, static_cast<int>(autototem::PENDING_CLEAR_GUI_CLOSED),
             "clear sites: starts at GUI_CLOSED");
}

static void DangerousFallsUseTheSmartHealthThreshold()
{
    ExpectBool(false, autototem::FallCrossesThreshold(20.0f, 10.0f, 0), "no fall damage");
    ExpectBool(false, autototem::FallCrossesThreshold(20.0f, 10.0f, 9), "safe landing");
    ExpectBool(true, autototem::FallCrossesThreshold(20.0f, 10.0f, 10), "landing at threshold");
    ExpectBool(true, autototem::FallCrossesThreshold(20.0f, 0.0f, 20), "lethal landing");
    ExpectBool(false, autototem::FallCrossesThreshold(24.0f, 10.0f, 10), "absorption cushions landing");
    ExpectBool(false, autototem::FallCrossesThreshold(0.0f, 10.0f, 20), "dead player");
}

static void ContainerClickBlockedWhileMovingSprintingOrSneaking()
{
    ExpectBool(false, autototem::InputBlocksContainerClick(false, false, false), "idle input allows click");
    ExpectBool(true, autototem::InputBlocksContainerClick(true, false, false), "sprinting blocks click");
    ExpectBool(true, autototem::InputBlocksContainerClick(false, true, false), "sneaking blocks click");
    ExpectBool(true, autototem::InputBlocksContainerClick(false, false, true), "moving input blocks click");
}

static void WorldResetPreservesOwnedScreenForCloseRetry()
{
    ExpectBool(true, autototem::PreserveOwnedScreenAcrossWorldReset(true, false),
               "world reset keeps an owned screen for its close retry");
    ExpectBool(false, autototem::PreserveOwnedScreenAcrossWorldReset(false, false),
               "world reset without an owned screen leaves nothing to preserve");
    ExpectBool(false, autototem::PreserveOwnedScreenAcrossWorldReset(true, true),
               "full teardown drops the owned screen global reference");
}

static void StrictSwapRechecksIdleAndDemand()
{
    using namespace autototem;
    IdleTicks idle;
    ExpectBool(false, idle.Observe(10, true), "first idle tick");
    ExpectBool(false, idle.Observe(12, true), "a missed tick breaks the idle pair");
    ExpectBool(true, idle.Observe(13, true), "adjacent idle ticks allow click");
    ExpectBool(false, idle.Observe(14, false), "movement clears idle pair");
    ExpectBool(false, idle.Observe(15, true), "must settle again");
    TotemTx tx;
    BeginTotemTx(&tx, TOTEM_MODE_PACKET, RollTotemTiming(TOTEM_MODE_PACKET, 0, 0, 0, 0, 0),
                 38, OFFHAND_TOTEM, 750);
    ExpectBool(true, CancelBeforeSwap(tx, true, false, false), "moving yields the reservation");
    ExpectBool(true, CancelBeforeSwap(tx, true, true, true), "manual totem wins");
    ExpectBool(false, CancelBeforeSwap(tx, true, false, true), "Strict keeps demand while idle");
    TotemTickInput in;
    in.nowMs = 800;
    in.offhandEmpty = false;
    ExpectTrue(idle.Observe(16, true), "second idle sample also satisfies short packet dwell");
    ExpectEq(TOTEM_ACTION_CLICK, PlanTotemStep(&tx, in).action, "replace shield once");
    ExpectBool(false, CancelBeforeSwap(tx, true, true, false), "settle even when moving");
    BeginTotemTx(&tx, TOTEM_MODE_LEGIT, RollTotemTiming(TOTEM_MODE_LEGIT, 0, 0, 0, 0, 0),
                 10, OFFHAND_GAPPLE, 900);
    ExpectBool(true, CancelBeforeSwap(tx, true, false, true), "Strict cancels pending Smart utility");
    tx.stage = TOTEM_STAGE_CLOSE;
    ExpectBool(false, CancelBeforeSwap(tx, true, true, false), "finish closing owned inventory");
}

int main()
{
    StrictSwapRechecksIdleAndDemand();
    PredictionOffIsTheShippingCheck();
    PredictionPopsBeforeTheThresholdIsCrossed();
    DangerousFallsUseTheSmartHealthThreshold();

    TheWindowAgesByMillisecondsNotBySamples();
    ASkippedTickContributesNoSample();
    HealingAndNegativeDropsAreNotDamage();
    AResetForgetsEverything();
    APopExcludedFromTheWindowCannotRepopAtFullHealth();

    SmartOffhandIsInertAtItsDefault();
    SmartOffhandNeedsFullRawHealth();
    SmartOffhandOnlyFillsAnEmptyOffhand();
    SmartOffhandPrefersTheAppleThenTheShield();
    SmartOffhandYieldsToPrediction();

    AnAbsorbedHitDoesNotArmTheRefill();
    LosingTheTotemArmsTheRefillUntilItIsBack();
    TheFirstSightingCannotArmWithoutAPreviousTotem();
    AnUnreadableOffhandDoesNotDeclareAPop();
    AWorldChangeDisarmsWithoutAPlacement();
    AForeignOffhandDisarmsTheRefill();
    AnUnreadableClassKeepsTheArmAndFailsOpen();
    AForeignOffhandPlacedBySmartOffhandDisarmsToo();
    RepeatedFailedPlacementsDisarm();
    ASuccessfulPlacementResetsTheFailureCount();

    LegitTimingIsRandomizedInsideItsRanges();
    PacketTimingIsFasterButStillRandomized();
    LegitWalksOpenSettleHoverSwapClose();
    PacketIsSilentAndSwapsAfterItsDelay();
    PacketSwapWaitsForReflectionOrCooldown();
    TickWindowUsesActualExecutionTick();
    OnlyOneSwapClickFires();
    ADesiredClassIsLatchedAtBegin();
    AFilledOffhandCancelsASmartPlacement();
    ATotemSwapReplacesAnOccupiedOffhand();
    PendingClearSitesAreNamed();
    ContainerClickBlockedWhileMovingSprintingOrSneaking();
    WorldResetPreservesOwnedScreenForCloseRetry();

    if (g_failures != 0) {
        std::cerr << g_failures << " assertion(s) failed" << std::endl;
        return 1;
    }
    std::cout << "auto_totem_core_tests: all assertions passed" << std::endl;
    return 0;
}
