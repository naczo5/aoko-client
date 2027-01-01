// Native harness for anchor_aura_core.h.
//
// Build and run (Linux/WSL, no game, no JNI):
//   g++ -std=c++11 -Wall -Wextra -pedantic McInjector/tests/anchor_aura_core_tests.cpp
//       -o /tmp/aoko-anchor-aura-core-tests && /tmp/aoko-anchor-aura-core-tests
//
// Coordinates are derived from the block centers the bridge reads, so a cell
// offset change fails an assertion instead of hiding behind a hand-set value.

#include <cmath>
#include <cstdio>
#include <cstdlib>

#include "../src/main/cpp/anchor_aura_core.h"

using namespace anchoraura;

namespace {

int g_failures = 0;
const char* g_case = "";

void Fail(const char* what, int line)
{
    std::printf("FAIL %s (line %d): %s\n", g_case, line, what);
    ++g_failures;
}

#define CHECK(cond) do { if (!(cond)) Fail(#cond, __LINE__); } while (0)

bool Near(double a, double b) { return std::fabs(a - b) < 1e-6; }

Actor MakeActor(double x, double y, double z, double eyeHeight, double health,
                int armor = 0, double toughness = 0.0, int resistance = -1)
{
    Actor actor;
    actor.feet.x = x; actor.feet.y = y; actor.feet.z = z;
    actor.eyes.x = x; actor.eyes.y = y + eyeHeight; actor.eyes.z = z;
    actor.defense.armor = armor;
    actor.defense.toughness = toughness;
    actor.defense.resistanceAmplifier = resistance;
    actor.health = health;
    return actor;
}

BlockPosition Block(int x, int y, int z)
{
    BlockPosition pos = { x, y, z };
    return pos;
}

// The explosion point the bridge reports for a respawn anchor block is the
// block center (x+0.5, y+0.5, z+0.5); MakeAnchor/MakePlace carry it.

void DimensionGuard()
{
    g_case = "dimension guard";
    CHECK(IsExplosiveDimension("minecraft:overworld"));
    CHECK(IsExplosiveDimension("minecraft:the_end"));
    CHECK(!IsExplosiveDimension("custom:arena"));
    CHECK(!IsExplosiveDimension("custom:overworld"));
    CHECK(!IsExplosiveDimension("minecraft:the_nether"));
    CHECK(!IsExplosiveDimension(""));
    CHECK(!IsExplosiveDimension(nullptr));
}

void AnchorFormula()
{
    g_case = "anchor formula";
    // Vanilla respawn anchor power is 5, so f = power * 2 = 10.
    CHECK(Near(ExplosionDamage(0.0, 1.0), 71.0));
    CHECK(Near(ExplosionDamage(5.0, 1.0), 27.25));
    CHECK(Near(ExplosionDamage(10.0, 1.0), 1.0));
    CHECK(Near(ExplosionDamage(10.01, 1.0), 0.0));
    CHECK(Near(ExplosionDamage(0.0, 0.5), 27.25));
    CHECK(Near(ExplosionDamage(5.0, 0.5), 11.9375));
    CHECK(Near(ExplosionDamage(0.0, 0.0), 1.0));
    // Exposure clamps into 0..1 instead of scaling linearly past it.
    CHECK(Near(ExplosionDamage(5.0, 1.5), ExplosionDamage(5.0, 1.0)));
    CHECK(Near(ExplosionDamage(5.0, -0.5), ExplosionDamage(5.0, 0.0)));
    // The anchor blast is weaker than a crystal at the same point.
    CHECK(ExplosionDamage(0.0, 1.0) < autocrystal::ExplosionDamage(0.0, 1.0));
    CHECK(Near(autocrystal::ExplosionDamage(0.0, 1.0), 85.0));
    CHECK(Near(autocrystal::ExplosionDamage(6.0, 1.0), 32.5));
}

void GeometryAndGates()
{
    g_case = "geometry and gates";
    Settings settings;
    const Actor self = MakeActor(0.5, 0.0, 0.5, 1.6, 20.0, 0, 0.0);
    const Actor target = MakeActor(3.5, 0.0, 0.5, 1.6, 20.0, 0, 0.0);
    const BlockPosition pos = Block(1, 0, 0);
    Candidate anchor = MakeAnchor(pos, 0);
    CHECK(Near(anchor.explosion.x, 1.5));
    CHECK(Near(anchor.explosion.y, 0.5));
    CHECK(Near(anchor.explosion.z, 0.5));

    SetExposure(anchor, 0.1, 0.6);
    CHECK(SelfDamage(anchor, self) > 4.3 && SelfDamage(anchor, self) < 4.5);
    CHECK(TargetDamage(anchor, target) > settings.minDamage);
    CHECK(Viable(settings, anchor, self, target));

    // Reach is measured from the eyes to the block center.
    Candidate far = MakeAnchor(Block(8, 0, 0), 0);
    SetExposure(far, 0.0, 1.0);
    CHECK(!Viable(settings, far, self, target));
    settings.breakRange = 20.0;
    CHECK(Viable(settings, far, self, target));
    settings.breakRange = 4.5;

    // Placement cells require support and a free box.
    Candidate place = MakePlace(Block(2, 0, 0));
    SetExposure(place, 0.1, 0.6);
    CHECK(!Viable(settings, place, self, target));
    SetSupported(place, true);
    CHECK(Viable(settings, place, self, target));
    RecordOccupant(place);
    CHECK(!Viable(settings, place, self, target));

    // Selection and execution both measure reach to the support-face click
    // point, not only the block center. Here the center is inside placeRange
    // while the far-side support face is outside it.
    Candidate farFace = MakePlace(Block(4, 0, 0));
    SetSupported(farFace, true);
    SetExposure(farFace, 0.1, 0.6);
    CHECK(Viable(settings, farFace, self, target));
    Position farFacePoint;
    farFacePoint.x = 5.0; farFacePoint.y = 0.5; farFacePoint.z = 0.5;
    SetReachPoint(farFace, farFacePoint);
    CHECK(!Viable(settings, farFace, self, target));

    // Existing anchors use the top face click point for reach too.
    Candidate topFace = MakeAnchor(Block(4, 0, 0), 0);
    SetExposure(topFace, 0.1, 0.6);
    CHECK(Near(topFace.reachPoint.y, 1.0));
    CHECK(Viable(settings, topFace, self, target));
    topFace.reachPoint.x = 8.5;
    CHECK(!Viable(settings, topFace, self, target));

    // A placement cell uses placeRange, an existing anchor uses breakRange.
    Settings shortPlace = settings;
    shortPlace.placeRange = 1.0;
    Candidate nearPlace = MakePlace(Block(2, 0, 0));
    SetSupported(nearPlace, true);
    SetExposure(nearPlace, 0.1, 0.6);
    CHECK(!Viable(shortPlace, nearPlace, self, target));

    // Target minimum rejects, a lethal hit bypasses only the target minimum.
    Settings picky = settings;
    picky.minDamage = 30.0;
    Candidate lethal = MakeAnchor(Block(4, 0, 0), 0);
    SetExposure(lethal, 0.0, 1.0);
    // 2.5-block target distance: 27.25? distance from (3.5,0,0.5) to (4.5,0.5,0.5) is sqrt(1.25).
    CHECK(TargetDamage(lethal, target) > 30.0);
    Candidate edge = MakeAnchor(Block(5, 0, 0), 0);
    SetExposure(edge, 0.0, 1.0);
    // A block center is half a block above the target's feet, so a 5-block
    // horizontal gap is sqrt(5.25) away: damage lands below 30 but above 20.
    const Actor farTarget = MakeActor(10.5, 0.0, 0.5, 1.6, 40.0, 0, 0.0);
    Candidate atFive = MakeAnchor(Block(5, 0, 0), 0); // center (5.5,0.5,0.5)
    SetExposure(atFive, 0.0, 1.0);
    CHECK(TargetDamage(atFive, farTarget) > 25.0);
    CHECK(TargetDamage(atFive, farTarget) < 30.0);
    picky.breakRange = 20.0;
    picky.placeRange = 20.0;
    CHECK(!Viable(picky, atFive, self, farTarget));
    const Actor weak = MakeActor(10.5, 0.0, 0.5, 1.6, 5.0, 0, 0.0);
    CHECK(Viable(picky, atFive, self, weak));
}

void SelfDamageGuards()
{
    g_case = "self damage guards";
    Settings settings;
    settings.maxSelfDamage = 100.0;
    const Actor self = MakeActor(0.5, 0.0, 0.5, 1.6, 10.0, 0, 0.0);
    const Actor target = MakeActor(5.0, 0.0, 0.5, 1.6, 20.0, 0, 0.0);
    Candidate candidate = MakeAnchor(Block(0, 0, 0), 1);
    SetExposure(candidate, 0.5, 1.0);
    CHECK(SelfDamage(candidate, self) > self.health);
    CHECK(TargetDamage(candidate, target) > settings.minDamage);
    CHECK(!Viable(settings, candidate, self, target));
    settings.antiSuicide = false;
    CHECK(Viable(settings, candidate, self, target));

    // Meteor's AnchorAura only applies max-self when anti-suicide is enabled.
    settings.maxSelfDamage = 1.0;
    CHECK(Viable(settings, candidate, self, target));
    settings.antiSuicide = true;
    CHECK(!Viable(settings, candidate, self, target));
}

void LatchedSequenceActions()
{
    g_case = "latched sequence actions";
    // PLACE_ANCHOR -> CHARGE_ANCHOR -> DETONATE on one fixed cell.
    Action stage = PLACE;
    stage = LatchedAction(stage, false, 0);
    CHECK(stage == PLACE);
    stage = LatchedAction(stage, true, 0);
    CHECK(stage == CHARGE);
    stage = LatchedAction(stage, true, 1);
    CHECK(stage == DETONATE);
    stage = LatchedAction(stage, false, 0);
    CHECK(stage == NONE);
    // Existing charged anchors detonate; empty ones charge; vanished ones stop.
    CHECK(LatchedAction(DETONATE, true, 2) == DETONATE);
    CHECK(LatchedAction(CHARGE, true, 0) == CHARGE);
    CHECK(LatchedAction(CHARGE, true, 3) == DETONATE);
    CHECK(LatchedAction(DETONATE, true, 0) == CHARGE);
    CHECK(LatchedAction(CHARGE, false, 0) == NONE);
    CHECK(LatchedAction(NONE, true, 1) == NONE);
}

void DecisionOrdering()
{
    g_case = "decision ordering";
    Settings settings;
    const Actor self = MakeActor(0.5, 0.0, 0.5, 1.6, 20.0, 0, 0.0);
    const Actor target = MakeActor(3.5, 0.0, 0.5, 1.6, 20.0, 0, 0.0);
    const BlockPosition nearPos = Block(2, 0, 0);
    const BlockPosition weakerPos = Block(2, 0, 2);

    Candidate chargedNear = MakeAnchor(nearPos, 2);
    SetExposure(chargedNear, 0.05, 0.9);
    Candidate chargedWeak = MakeAnchor(weakerPos, 1);
    SetExposure(chargedWeak, 0.05, 0.4);
    Candidate empty = MakeAnchor(Block(1, 0, 0), 0);
    SetExposure(empty, 0.05, 0.3);
    Candidate place = MakePlace(Block(2, 0, -1));
    SetSupported(place, true);
    SetExposure(place, 0.05, 0.9);
    Candidate badCharges = MakeAnchor(Block(2, 1, 1), 9);
    SetExposure(badCharges, 0.05, 1.0);

    Inventory all = { true, true, true };
    Candidate existing[4] = { chargedWeak, empty, badCharges, chargedNear };
    const Candidate places[1] = { place };
    Decision decision = Decide(settings, self, target, existing, 4, places, 1, all);
    CHECK(decision.action == DETONATE);
    CHECK(SameBlock(decision.pos, nearPos));
    CHECK(decision.previousCharges == 2);

    // Existing anchors are preferred over placing even when the placement deals more.
    Candidate onlyEmpty[1] = { empty };
    decision = Decide(settings, self, target, onlyEmpty, 1, places, 1, all);
    CHECK(decision.action == CHARGE);
    CHECK(SameBlock(decision.pos, empty.pos));

    // Without a detonator the charged anchor is not actionable; an empty one can charge.
    Inventory noDetonator = { true, true, false };
    Candidate chargedOnly[1] = { chargedNear };
    decision = Decide(settings, self, target, chargedOnly, 1, places, 1, noDetonator);
    CHECK(decision.action == PLACE);
    CHECK(SameBlock(decision.pos, place.pos));

    // Without glowstone neither an empty anchor nor a placement can run.
    Inventory noGlow = { true, false, true };
    decision = Decide(settings, self, target, onlyEmpty, 1, places, 1, noGlow);
    CHECK(decision.action == NONE);
    // A charged anchor still detonates without glowstone.
    decision = Decide(settings, self, target, chargedOnly, 1, places, 1, noGlow);
    CHECK(decision.action == DETONATE);

    // Placement requires the anchor item.
    Inventory noAnchor = { false, true, true };
    decision = Decide(settings, self, target, nullptr, 0, places, 1, noAnchor);
    CHECK(decision.action == NONE);
    decision = Decide(settings, self, target, nullptr, 0, places, 1, all);
    CHECK(decision.action == PLACE);
    CHECK(SameBlock(decision.pos, place.pos));

    // Occupied/unsupported placement cells never become a decision.
    Candidate badPlace = MakePlace(Block(2, 0, -1));
    SetSupported(badPlace, false);
    SetExposure(badPlace, 0.05, 0.9);
    const Candidate badPlaces[1] = { badPlace };
    decision = Decide(settings, self, target, nullptr, 0, badPlaces, 1, all);
    CHECK(decision.action == NONE);
}

void PendingVerification()
{
    g_case = "pending verification";
    const BlockPosition pos = Block(1, 2, 3);
    Pending pending;
    BeginPending(pending, PLACE, pos, 0, 10);
    CHECK(pending.Active());
    CHECK(ConfirmPending(pending, false, 0, 11) == CONFIRM_PENDING);
    CHECK(ConfirmPending(pending, true, 0, 12) == CONFIRM_DONE);
    CHECK(!pending.Active());

    BeginPending(pending, PLACE, pos, 0, 20);
    CHECK(ConfirmPending(pending, false, 0, 20 + PENDING_TIMEOUT_TICKS - 1) == CONFIRM_PENDING);
    CHECK(ConfirmPending(pending, false, 0, 20 + PENDING_TIMEOUT_TICKS) == CONFIRM_FAILED);
    CHECK(!pending.Active());

    // Charging needs the live charge count to rise, not merely the anchor to exist.
    BeginPending(pending, CHARGE, pos, 0, 30);
    CHECK(ConfirmPending(pending, true, 0, 31) == CONFIRM_PENDING);
    CHECK(ConfirmPending(pending, false, 0, 32) == CONFIRM_PENDING);
    CHECK(ConfirmPending(pending, true, 1, 34) == CONFIRM_DONE);

    BeginPending(pending, CHARGE, pos, 0, 40);
    CHECK(ConfirmPending(pending, true, 0, 40 + PENDING_TIMEOUT_TICKS) == CONFIRM_FAILED);

    // Detonation is confirmed by the anchor disappearing or emptying.
    BeginPending(pending, DETONATE, pos, 2, 50);
    CHECK(ConfirmPending(pending, true, 2, 51) == CONFIRM_PENDING);
    CHECK(ConfirmPending(pending, true, 1, 52) == CONFIRM_PENDING);
    CHECK(ConfirmPending(pending, false, 0, 53) == CONFIRM_DONE);

    BeginPending(pending, DETONATE, pos, 1, 60);
    CHECK(ConfirmPending(pending, true, 0, 61) == CONFIRM_DONE);

    BeginPending(pending, DETONATE, pos, 1, 70);
    CHECK(ConfirmPending(pending, true, 1, 70 + PENDING_TIMEOUT_TICKS) == CONFIRM_FAILED);

    Pending idle;
    CHECK(ConfirmPending(idle, true, 1, 80) == CONFIRM_NONE);
}

void DropListExpiry()
{
    g_case = "drop list";
    DropList drops;
    const BlockPosition pos = Block(4, 5, 6);
    const BlockPosition other = Block(4, 5, 7);
    CHECK(!IsDropped(drops, pos, 0));
    DropCell(drops, pos, 100);
    CHECK(IsDropped(drops, pos, 100));
    CHECK(IsDropped(drops, pos, 100 + DROP_EXPIRY_TICKS - 1));
    CHECK(!IsDropped(drops, other, 110));
    CHECK(!IsDropped(drops, pos, 100 + DROP_EXPIRY_TICKS));
    drops.Clear();
    CHECK(!IsDropped(drops, pos, 100));
}

void TransactionSequencing()
{
    g_case = "transaction sequencing";
    Transaction tx;
    TransactionInput in;
    in.enabled = true;
    in.inWorld = true;
    in.request = true;
    in.wantedSlot = 3;
    in.currentSlot = 1;
    in.tick = 10;
    in.delayTicks = 0; // swap wait still floors at 2 ticks
    TransactionStep step = StepTransaction(tx, in);
    CHECK(step.selectSlot && step.slot == 3);
    CHECK(!step.useItem && !step.restoreSlot);
    CHECK(step.pending && tx.Pending());
    CHECK(tx.originalSlot == 1 && tx.managedSlot == 3);
    CHECK(SwapWaitTicks(0) >= 2);

    // Tick 11 is still inside the two-tick wait; tick 12 may use.
    in.request = false;
    in.currentSlot = 3;
    in.tick = 11;
    step = StepTransaction(tx, in);
    CHECK(step.prepareLook && !step.useItem && step.pending);
    Transaction interrupted = tx;
    TransactionInput scrolled = in;
    scrolled.currentSlot = 5;
    CHECK(StepTransaction(interrupted, scrolled).cancelled && !interrupted.Pending());
    in.tick = 12;
    step = StepTransaction(tx, in);
    CHECK(step.useItem && !step.restoreSlot && step.pending);

    Transaction deliveredLate = tx;
    deliveredLate.usedTick = 13;
    TransactionInput afterDrain = in;
    afterDrain.tick = 13;
    CHECK(!StepTransaction(deliveredLate, afterDrain).restoreSlot);
    afterDrain.tick = 14;
    CHECK(StepTransaction(deliveredLate, afterDrain).restoreSlot);

    Transaction waiting = tx;
    DeferUse(waiting);
    CHECK(waiting.Pending() && waiting.swapped && waiting.originalSlot == 1);
    TransactionInput retry = in;
    CHECK(!StepTransaction(waiting, retry).useItem && waiting.Pending());
    retry.tick = 13;
    CHECK(StepTransaction(waiting, retry).useItem);
    DeferUse(waiting);
    retry.currentSlot = 5;
    CHECK(StepTransaction(waiting, retry).cancelled && !waiting.Pending());

    Transaction same;
    retry.request = true;
    retry.wantedSlot = retry.currentSlot;
    retry.delayTicks = 20;
    CHECK(StepTransaction(same, retry).useItem);
    DeferUse(same);
    retry.request = false;
    CHECK(!StepTransaction(same, retry).useItem && same.Pending());
    ++retry.tick;
    CHECK(StepTransaction(same, retry).useItem && !same.swapped);

    // The restore waits for a later tick and never overwrites the user's slot.
    in.tick = 12;
    step = StepTransaction(tx, in);
    CHECK(!step.restoreSlot && step.pending);
    in.tick = 13;
    step = StepTransaction(tx, in);
    CHECK(step.restoreSlot && step.restoreTo == 1 && step.pending);
    CHECK(tx.phase == TX_RESTORE_REQUIRED);
    CHECK(CompleteRestore(tx, in.tick));
    in.currentSlot = 1;
    in.tick = 13;
    step = StepTransaction(tx, in);
    CHECK(!step.restoreSlot && step.pending);
    in.tick = 14;
    step = StepTransaction(tx, in);
    CHECK(!step.pending && !tx.Pending());
}

void TransactionNoSwapAndDelay()
{
    g_case = "transaction no-swap and delay";
    Transaction tx;
    TransactionInput in;
    in.enabled = true;
    in.inWorld = true;
    in.request = true;
    in.wantedSlot = 2;
    in.currentSlot = 2;
    in.tick = 20;
    in.lastActionTick = 18;
    in.delayTicks = 3;
    TransactionStep step = StepTransaction(tx, in);
    CHECK(!step.useItem && !step.pending);
    in.tick = 21;
    step = StepTransaction(tx, in);
    CHECK(step.useItem && step.pending && !step.selectSlot && !step.restoreSlot);
    in.request = false;
    in.tick = 22;
    step = StepTransaction(tx, in);
    CHECK(!step.pending && !tx.Pending());

    // If the wanted slot is already selected there is no swap wait.
    tx.Reset();
    in.tick = 30;
    in.lastActionTick = -1;
    in.request = true;
    step = StepTransaction(tx, in);
    CHECK(step.useItem && step.pending);
}

void TransactionCancelPaths()
{
    g_case = "transaction cancel paths";
    Transaction tx;
    TransactionInput in;
    in.enabled = true;
    in.inWorld = true;
    in.request = true;
    in.wantedSlot = 4;
    in.currentSlot = 1;
    in.tick = 10;
    StepTransaction(tx, in);
    in.request = false;
    in.currentSlot = 4;
    in.tick = 11;
    StepTransaction(tx, in);
    in.tick = 12;
    in.cancel = true;
    TransactionStep step = StepTransaction(tx, in);
    CHECK(step.cancelled);
    CHECK(step.restoreSlot && step.restoreTo == 1);
    CHECK(step.pending && tx.Pending());
    CHECK(CompleteRestore(tx, in.tick));

    // If the user changed the slot while the transaction was waiting, cancel
    // without clobbering their new slot.
    tx.Reset();
    in.cancel = false;
    in.request = true;
    in.tick = 20;
    in.currentSlot = 1;
    in.wantedSlot = 4;
    StepTransaction(tx, in);
    in.request = false;
    in.currentSlot = 7;
    in.tick = 21;
    step = StepTransaction(tx, in);
    CHECK(step.cancelled);
    CHECK(!step.restoreSlot);
    CHECK(!tx.Pending());

    // Disabled mid-wait restores the original slot.
    tx.Reset();
    in.cancel = false;
    in.request = true;
    in.tick = 30;
    in.currentSlot = 2;
    in.wantedSlot = 6;
    StepTransaction(tx, in);
    in.request = false;
    in.enabled = false;
    in.currentSlot = 6;
    in.tick = 31;
    step = StepTransaction(tx, in);
    CHECK(step.cancelled && step.restoreSlot && step.restoreTo == 2);
    CHECK(step.pending && tx.Pending());
    CHECK(CompleteRestore(tx, in.tick));

    // Cancelling during the restore settle must not emit a second restore.
    tx.Reset();
    in.enabled = true;
    in.request = true;
    in.tick = 40;
    in.currentSlot = 0;
    in.wantedSlot = 5;
    StepTransaction(tx, in);
    in.request = false;
    in.currentSlot = 5;
    in.tick = 42;
    StepTransaction(tx, in);
    in.tick = 43;
    step = StepTransaction(tx, in);
    CHECK(step.restoreSlot && step.restoreTo == 0);
    in.currentSlot = 0;
    in.tick = 44;
    in.cancel = true;
    step = StepTransaction(tx, in);
    CHECK(step.cancelled);
    CHECK(!step.restoreSlot);
    CHECK(!tx.Pending());

    // A backwards tick (respawn/rejoin) cancels and restores rather than using
    // stale timing.
    tx.Reset();
    in.cancel = false;
    in.enabled = true;
    in.request = true;
    in.tick = 50;
    in.currentSlot = 0;
    in.wantedSlot = 5;
    StepTransaction(tx, in);
    in.request = false;
    in.currentSlot = 5;
    in.tick = 49;
    step = StepTransaction(tx, in);
    CHECK(step.cancelled && step.restoreSlot && step.restoreTo == 0);
}

void RestoreRetryPreservesSlots()
{
    g_case = "restore retry preserves slots";
    Transaction tx;
    TransactionInput in;
    in.enabled = true;
    in.inWorld = true;
    in.request = true;
    in.wantedSlot = 4;
    in.currentSlot = 1;
    in.tick = 10;
    StepTransaction(tx, in);
    in.request = false;
    in.currentSlot = 4;
    in.tick = 12;
    StepTransaction(tx, in); // use
    in.tick = 13;
    TransactionStep step = StepTransaction(tx, in);
    CHECK(step.restoreSlot && step.restoreTo == 1);
    CHECK(tx.phase == TX_RESTORE_REQUIRED);

    // Simulated failed restore write: slots survive and the next pass retries.
    in.tick = 14;
    step = StepTransaction(tx, in);
    CHECK(step.restoreSlot && step.restoreTo == 1);
    CHECK(tx.originalSlot == 1 && tx.managedSlot == 4);
    CHECK(CompleteRestore(tx, in.tick));
    CHECK(tx.phase == TX_RESTORE_SETTLE);

    // User changes the slot while a restore is pending: drop ownership cleanly.
    tx.Reset();
    in.request = true;
    in.currentSlot = 0;
    in.wantedSlot = 4;
    in.tick = 20;
    StepTransaction(tx, in);
    in.request = false;
    in.currentSlot = 4;
    in.tick = 22;
    StepTransaction(tx, in);
    in.tick = 23;
    step = StepTransaction(tx, in);
    CHECK(step.restoreSlot);
    in.currentSlot = 7;
    in.tick = 24;
    step = StepTransaction(tx, in);
    CHECK(!step.restoreSlot && !step.pending && !tx.Pending());

    // A persistently failing restore hits a bounded retry budget.
    tx.Reset();
    in.enabled = true;
    in.cancel = false;
    in.request = true;
    in.currentSlot = 0;
    in.wantedSlot = 3;
    in.tick = 40;
    StepTransaction(tx, in);
    in.request = false;
    in.currentSlot = 3;
    in.tick = 42;
    StepTransaction(tx, in);
    in.tick = 43;
    step = StepTransaction(tx, in);
    CHECK(step.restoreSlot && tx.phase == TX_RESTORE_REQUIRED);
    for (int attempt = 0; attempt < MAX_RESTORE_ATTEMPTS - 1; ++attempt) {
        CHECK(!NoteRestoreFailure(tx));
    }
    CHECK(NoteRestoreFailure(tx));
    CHECK(tx.restoreAttempts == MAX_RESTORE_ATTEMPTS);

    // Cancellation keeps ownership only while the player still holds our slot.
    tx.Reset();
    in.enabled = true;
    in.request = true;
    in.currentSlot = 2;
    in.wantedSlot = 5;
    in.tick = 30;
    StepTransaction(tx, in);
    in.request = false;
    in.currentSlot = 5;
    in.tick = 31;
    in.cancel = true;
    step = StepTransaction(tx, in);
    CHECK(step.cancelled && step.restoreSlot && step.restoreTo == 2);
    CHECK(tx.Pending() && tx.phase == TX_RESTORE_REQUIRED);
}

void ChargeStateValidation()
{
    g_case = "charge state validation";
    CHECK(ChargeStateStillValid(CHARGE, 0, 0));
    CHECK(!ChargeStateStillValid(CHARGE, 0, 4));
    CHECK(!ChargeStateStillValid(CHARGE, 0, 1));
    CHECK(ChargeStateStillValid(DETONATE, 2, 2));
    CHECK(!ChargeStateStillValid(DETONATE, 2, 0));
    CHECK(!ChargeStateStillValid(DETONATE, 2, 1));
    CHECK(!ChargeStateStillValid(DETONATE, 0, 0));
    CHECK(ChargeStateStillValid(PLACE, 0, 0));
    CHECK(ChargeCountInRange(0, 0, 3));
    CHECK(!ChargeCountInRange(4, 0, 3));
    CHECK(!ChargeCountInRange(0, 2, 1));
}

void DeferBudgetAndTransactionAge()
{
    g_case = "defer budget and transaction age";
    Transaction tx;
    TransactionInput in;
    in.enabled = true;
    in.inWorld = true;
    in.request = true;
    in.wantedSlot = 3;
    in.currentSlot = 1;
    in.tick = 10;
    in.delayTicks = 2;
    StepTransaction(tx, in);
    in.request = false;
    in.currentSlot = 3;
    in.tick = 12;
    CHECK(StepTransaction(tx, in).useItem);
    int allowed = 0;
    for (int i = 0; i < MAX_DEFER_ATTEMPTS + 5; ++i) {
        if (DeferUse(tx, 12 + i)) ++allowed;
    }
    CHECK(allowed == MAX_DEFER_ATTEMPTS);
    CHECK(!DeferUse(tx, 13));

    // Age timeout is reachable even with defer attempts left.
    Transaction aged;
    in.request = true;
    in.currentSlot = 1;
    in.wantedSlot = 4;
    in.tick = 100;
    StepTransaction(aged, in);
    in.request = false;
    in.currentSlot = 4;
    in.tick = 102;
    CHECK(StepTransaction(aged, in).useItem);
    CHECK(!TransactionTimedOut(aged, 100 + TX_MAX_AGE_TICKS));
    CHECK(TransactionTimedOut(aged, 100 + TX_MAX_AGE_TICKS + 1));
    CHECK(DeferUse(aged, 100 + TX_MAX_AGE_TICKS));
    CHECK(!DeferUse(aged, 100 + TX_MAX_AGE_TICKS + 1));
}

void HeuristicAndSingleTickConflict()
{
    g_case = "candidate heuristic and single-tick conflict policy";
    const Position selfFeet = { 0.0, 64.0, 0.0 };
    const Position targetFeet = { 4.0, 64.0, 0.0 };
    const double nearTarget = CandidateHeuristicScore(Position{ 3.5, 64.0, 0.0 }, selfFeet, targetFeet);
    const double nearSelf = CandidateHeuristicScore(Position{ 0.5, 64.0, 0.0 }, selfFeet, targetFeet);
    CHECK(nearTarget < nearSelf);
    CHECK(!ShouldCancelForOtherOwner(false, true));
    CHECK(ShouldCancelForOtherOwner(true, false));
}

void TransactionInFlightSelect()
{
    g_case = "in-flight hotbar selection";
    Transaction tx;
    TransactionInput in;
    in.enabled = true;
    in.inWorld = true;
    in.request = true;
    in.wantedSlot = 4;
    in.currentSlot = 1;
    in.tick = 10;
    in.delayTicks = 2;
    TransactionStep step = StepTransaction(tx, in);
    CHECK(step.selectSlot && step.slot == 4 && tx.Pending());
    CHECK(tx.originalSlot == 1 && tx.managedSlot == 4 && tx.swapped);
    CHECK(NoteSelectInFlight(tx, 10));
    CHECK(tx.selectPending);
    in.request = false;

    // Committed select browsing old live slot: wait, keep ownership.
    in.currentSlot = 1;
    in.tick = 11;
    step = StepTransaction(tx, in);
    CHECK(step.pending && !step.cancelled && !step.useItem && !step.restoreSlot);
    CHECK(tx.Pending() && tx.selectPending && tx.originalSlot == 1 && tx.managedSlot == 4);
    CHECK(!TransactionTimedOut(tx, 10 + TX_MAX_AGE_TICKS + 5));
    // Cancel/disable during the wait also keeps ownership until observed.
    TransactionInput cancelWait = in;
    cancelWait.cancel = true;
    cancelWait.tick = 12;
    step = StepTransaction(tx, cancelWait);
    CHECK(step.pending && !step.cancelled && !step.restoreSlot && tx.selectPending);

    // Handler applies the wanted slot: swap wait starts from observation.
    in.currentSlot = 4;
    in.tick = 12;
    step = StepTransaction(tx, in);
    CHECK(step.pending && !step.cancelled && !step.useItem && !step.restoreSlot);
    CHECK(!tx.selectPending && tx.Pending() && tx.selectedTick == 12);
    in.tick = 13;
    CHECK(!StepTransaction(tx, in).useItem);
    in.tick = 14;
    step = StepTransaction(tx, in);
    CHECK(step.useItem && tx.Pending() && tx.originalSlot == 1 && tx.managedSlot == 4);
    in.tick = 15;
    step = StepTransaction(tx, in);
    CHECK(step.restoreSlot && step.restoreTo == 1 && tx.phase == TX_RESTORE_REQUIRED);
    CHECK(CompleteRestore(tx, in.tick));

    // A third live slot is the player's choice: cancel, never restore over it.
    Transaction userChanged;
    in.request = true;
    in.cancel = false;
    in.wantedSlot = 4;
    in.currentSlot = 1;
    in.tick = 20;
    step = StepTransaction(userChanged, in);
    CHECK(step.selectSlot);
    CHECK(NoteSelectInFlight(userChanged, 20));
    in.request = false;
    in.currentSlot = 2;
    in.tick = 21;
    step = StepTransaction(userChanged, in);
    CHECK(step.cancelled && !step.restoreSlot && !step.pending);
    CHECK(!userChanged.Pending() && !userChanged.selectPending);
    CHECK(ObservePendingSelect(userChanged, 2, 22) == PENDING_SELECT_NONE);

    // Wait is bounded: still on the original slot eventually times out with
    // no restore needed because the live slot is already the original.
    Transaction stalled;
    in.request = true;
    in.currentSlot = 1;
    in.tick = 30;
    step = StepTransaction(stalled, in);
    CHECK(step.selectSlot);
    CHECK(NoteSelectInFlight(stalled, 30));
    in.request = false;
    in.tick = 30 + SELECT_IN_FLIGHT_MAX_TICKS;
    step = StepTransaction(stalled, in);
    CHECK(step.pending && stalled.selectPending);
    in.tick = 30 + SELECT_IN_FLIGHT_MAX_TICKS + 1;
    step = StepTransaction(stalled, in);
    CHECK(step.cancelled && !step.restoreSlot && !step.pending);
    CHECK(!stalled.Pending() && !stalled.selectPending);

    // Disabled mid-wait: once the committed slot is observed the cancel path
    // restores the original slot instead of forgetting ownership.
    Transaction disabled;
    in.request = true;
    in.cancel = false;
    in.currentSlot = 0;
    in.wantedSlot = 5;
    in.tick = 40;
    step = StepTransaction(disabled, in);
    CHECK(step.selectSlot && NoteSelectInFlight(disabled, 40));
    in.request = false;
    in.currentSlot = 0;
    in.tick = 41;
    in.enabled = false;
    step = StepTransaction(disabled, in);
    CHECK(step.pending && !step.cancelled && disabled.selectPending);
    in.currentSlot = 5;
    in.tick = 42;
    step = StepTransaction(disabled, in);
    CHECK(step.cancelled && step.restoreSlot && step.restoreTo == 0);
    CHECK(disabled.Pending() && disabled.phase == TX_RESTORE_REQUIRED);

    // Paused/disabled restore path: the game tick can be unavailable/frozen.
    // The wall-clock bound still has to time out the committed select.
    Transaction paused;
    TransactionInput pauseIn;
    pauseIn.enabled = true;
    pauseIn.inWorld = true;
    pauseIn.request = true;
    pauseIn.wantedSlot = 4;
    pauseIn.currentSlot = 1;
    pauseIn.tick = 50;
    pauseIn.delayTicks = 2;
    step = StepTransaction(paused, pauseIn);
    CHECK(step.selectSlot && NoteSelectInFlight(paused, 50, 9000ULL));
    pauseIn.request = false;
    pauseIn.tick = -1; // tick unavailable while paused/disabled
    pauseIn.nowMs = 9000ULL;
    step = StepTransaction(paused, pauseIn);
    CHECK(step.pending && paused.selectPending);
    pauseIn.nowMs = 9000ULL + SELECT_IN_FLIGHT_MAX_MS;
    step = StepTransaction(paused, pauseIn);
    CHECK(step.pending && paused.selectPending);
    pauseIn.nowMs = 9000ULL + SELECT_IN_FLIGHT_MAX_MS + 1;
    step = StepTransaction(paused, pauseIn);
    CHECK(step.cancelled && !step.restoreSlot && !step.pending);
    CHECK(!paused.Pending() && !paused.selectPending);

    // Same wall bound for a frozen tick reported as 0.
    Transaction frozenTick;
    pauseIn.request = true;
    pauseIn.tick = 60;
    pauseIn.nowMs = 0;
    step = StepTransaction(frozenTick, pauseIn);
    CHECK(step.selectSlot && NoteSelectInFlight(frozenTick, 60, 12000ULL));
    pauseIn.request = false;
    CHECK(ObservePendingSelect(frozenTick, 1, 0, SELECT_IN_FLIGHT_MAX_TICKS, 12000ULL) ==
          PENDING_SELECT_WAIT);
    CHECK(ObservePendingSelect(frozenTick, 1, 0, SELECT_IN_FLIGHT_MAX_TICKS,
          12000ULL + SELECT_IN_FLIGHT_MAX_MS) == PENDING_SELECT_WAIT);
    CHECK(ObservePendingSelect(frozenTick, 1, 0, SELECT_IN_FLIGHT_MAX_TICKS,
          12000ULL + SELECT_IN_FLIGHT_MAX_MS + 1) == PENDING_SELECT_TIMED_OUT);
    CHECK(!frozenTick.Pending() && !frozenTick.selectPending);
}

void FaceNormalDirectionMapping()
{
    g_case = "direction enum maps to outward face normal";
    const struct {
        int dir;
        int nx, ny, nz;
        autocrystal::Position eyes;
        autocrystal::Position target;
    } kCases[FACE_COUNT] = {
        { FACE_DOWN,   0, -1,  0, { 4.5, 61.5, 0.5 }, { 4.5, 63.0, 0.5 } },
        { FACE_UP,     0,  1,  0, { 4.5, 66.0, 0.5 }, { 4.5, 64.0, 0.5 } },
        { FACE_NORTH,  0,  0, -1, { 4.5, 63.5, -2.0 }, { 4.5, 63.5, 0.0 } },
        { FACE_SOUTH,  0,  0,  1, { 4.5, 63.5,  3.0 }, { 4.5, 63.5, 1.0 } },
        { FACE_WEST,  -1,  0,  0, { 2.0, 63.5, 0.5 }, { 4.0, 63.5, 0.5 } },
        { FACE_EAST,   1,  0,  0, { 7.0, 63.5, 0.5 }, { 5.0, 63.5, 0.5 } },
    };
    const BlockPosition block = { 4, 63, 0 };
    for (int i = 0; i < FACE_COUNT; ++i) {
        int nx = 9, ny = 9, nz = 9;
        CHECK(FaceNormalForDir(kCases[i].dir, &nx, &ny, &nz));
        CHECK(nx == kCases[i].nx && ny == kCases[i].ny && nz == kCases[i].nz);
        const autocrystal::Angles look = autocrystal::AnglesTo(kCases[i].eyes, kCases[i].target);
        CHECK(autocrystal::HitsBlockFace(kCases[i].eyes, look, 4.5, block, true, nx, ny, nz));
        CHECK(!autocrystal::HitsBlockFace(kCases[i].eyes, look, 4.5, block, true, -nx, -ny, -nz));
    }
    int nx = 0, ny = 0, nz = 0;
    CHECK(!FaceNormalForDir(-1, &nx, &ny, &nz));
    CHECK(!FaceNormalForDir(FACE_COUNT, &nx, &ny, &nz));
}

} // namespace

int main()
{
    g_case = "anchor exposure ignores the source but preserves intervening cover";
    const double bounds[] = {0, 0, 0, .6, 1.8, .6};
    int rays = 0;
    const double visible = SampleExposure(bounds, [&](double, double y, double) {
        ++rays;
        return y > 1 ? 1 : 0;
    });
    CHECK(rays == 45);
    CHECK(std::fabs(visible - 0.4) < 1e-6);
    CHECK(SampleExposure(bounds, [](double, double, double) { return -1; }) < 0);
    DimensionGuard();
    AnchorFormula();
    GeometryAndGates();
    SelfDamageGuards();
    LatchedSequenceActions();
    DecisionOrdering();
    PendingVerification();
    DropListExpiry();
    TransactionSequencing();
    TransactionNoSwapAndDelay();
    TransactionCancelPaths();
    RestoreRetryPreservesSlots();
    ChargeStateValidation();
    DeferBudgetAndTransactionAge();
    HeuristicAndSingleTickConflict();
    TransactionInFlightSelect();
    FaceNormalDirectionMapping();
    if (g_failures != 0) {
        std::printf("anchor_aura_core_tests: %d failure(s)\n", g_failures);
        return 1;
    }
    std::printf("anchor_aura_core_tests: all passed\n");
    return 0;
}
