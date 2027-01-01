#pragma once

#include <cmath>
#include <cstring>
#include "auto_crystal_core.h"

// Pure sequencing and decision logic for Anchor Aura, shared by the modern
// bridge (bridge_261.cpp) and the g++ harness in McInjector/tests. No JNI and
// no game types: the bridge reads positions, block state, inventory slots,
// explosion exposure and defence values, and this header decides.
//
// Respawn-anchor explosion model: vanilla `RespawnAnchorBlock.explode` uses
// power 5.0, so vanilla's impact formula (reused from auto_crystal_core.h)
// runs with f = power * 2 = 10. Exposure comes from the game's seen-percent
// and mitigation from vanilla armour/toughness/Resistance, exactly as the
// AutoCrystal core does for crystals.
//
// Respawn anchors explode in every dimension except the Nether (they set
// spawn there instead), and custom dimensions can opt out of explosions.
// 26.x reads the exact environment attribute in the bridge. Fallback callers
// that only have the dimension id act only in the vanilla Overworld and End
// so an unresolvable or custom dimension stays safe.

namespace anchoraura {

using autocrystal::Actor;
using autocrystal::BlockPosition;
using autocrystal::Defense;
using autocrystal::Position;

const double ANCHOR_EXPLOSION_POWER = 5.0;
const int MAX_CHARGES = 4;
// A hotbar selection needs at least two ticks before the use packet, matching
// the exclusive-resource rule shared with AutoRod/AutoCrystal.
const int MIN_SWAP_TICKS = 2;
// One settled tick after the restore before another module may start.
const int RESTORE_SETTLE_TICKS = 1;
// How long a server acknowledgement may take before the cell is dropped.
const int PENDING_TIMEOUT_TICKS = 40;
// A refused cell stays refused for five seconds at 20 tps.
const int DROP_EXPIRY_TICKS = 100;
// A restore that keeps failing (JNI exception, missing mapping, unreadable
// selection) must not hold the hotbar busy forever.
const int MAX_RESTORE_ATTEMPTS = 20;
// Bounded WAIT_USE deferral while rotation is still stepping, so a live look
// claim can never keep the hotbar/use-item transaction alive forever.
const int MAX_DEFER_ATTEMPTS = 40;
const int TX_MAX_AGE_TICKS = 200;

struct Settings {
    double targetRange = 10.0;
    double minDamage = 6.0;
    double maxSelfDamage = 6.0;
    double placeRange = 4.5;
    double breakRange = 4.5;
    bool antiSuicide = true;
    int delayTicks = 2;
};

enum Action { NONE = 0, PLACE = 1, CHARGE = 2, DETONATE = 3 };

// Which of the three anchor items are available in the hotbar.
struct Inventory {
    bool haveAnchor;
    bool haveGlowstone;
    bool haveDetonator;
    Inventory() : haveAnchor(false), haveGlowstone(false), haveDetonator(false) {}
    Inventory(bool anchor, bool glowstone, bool detonator)
        : haveAnchor(anchor), haveGlowstone(glowstone), haveDetonator(detonator) {}
};

inline double ClampDouble(double value, double low, double high)
{
    return value < low ? low : (value > high ? high : value);
}

// The Nether and custom dimensions can use anchors as spawn points.
inline bool IsExplosiveDimension(const char* dimension)
{
    return dimension &&
        (std::strcmp(dimension, "minecraft:overworld") == 0 ||
         std::strcmp(dimension, "minecraft:the_end") == 0);
}

// ServerExplosion.getSeenPercent sample grid. A failed ray invalidates the
// estimate. Never count an unreadable ray as protection from self damage.
template<class Trace>
inline double SampleExposure(const double (&b)[6], Trace trace)
{
    double step[3];
    for (int i = 0; i < 3; ++i) {
        const double size = b[i + 3] - b[i];
        if (!std::isfinite(size) || size < 0 || size > 4) return -1;
        step[i] = 1.0 / (2 * size + 1);
    }
    const double dx = (1 - std::floor(1 / step[0]) * step[0]) / 2;
    const double dz = (1 - std::floor(1 / step[2]) * step[2]) / 2;
    int seen = 0, total = 0;
    for (double x = 0; x <= 1; x += step[0])
        for (double y = 0; y <= 1; y += step[1])
            for (double z = 0; z <= 1; z += step[2]) {
                const int clear = trace(b[0] + x * (b[3] - b[0]) + dx,
                    b[1] + y * (b[4] - b[1]), b[2] + z * (b[5] - b[2]) + dz);
                if (clear < 0) return -1;
                seen += clear;
                ++total;
            }
    return static_cast<double>(seen) / total;
}

// Explosion damage for one respawn anchor at `distance` with `exposure` 0..1.
inline double ExplosionDamage(double distance, double exposure)
{
    return autocrystal::ExplosionDamageWithPower(
        distance, exposure, ANCHOR_EXPLOSION_POWER);
}

// One anchor position: either an existing anchor block (`existing == true`)
// or a candidate placement cell whose block center is the same explosion
// point. `supported`/`occupied` only matter for placement cells.
struct Candidate {
    Position explosion;
    // Point the bridge actually clicks/useItemOn reaches for. Placement uses
    // the support-face hit point; existing anchors use the top face. Reach is
    // measured to this point so selection and execution use the same gate.
    Position reachPoint;
    BlockPosition pos;
    bool existing = false;
    int charges = 0;
    bool occupied = false;
    bool supported = false;
    double exposureSelf = 1.0;
    double exposureTarget = 1.0;
};

inline Candidate MakeAnchor(const BlockPosition& pos, int charges)
{
    Candidate candidate;
    candidate.explosion.x = pos.x + 0.5;
    candidate.explosion.y = pos.y + 0.5;
    candidate.explosion.z = pos.z + 0.5;
    candidate.reachPoint.x = pos.x + 0.5;
    candidate.reachPoint.y = pos.y + 1.0;
    candidate.reachPoint.z = pos.z + 0.5;
    candidate.pos = pos;
    candidate.existing = true;
    candidate.charges = charges;
    return candidate;
}

inline Candidate MakePlace(const BlockPosition& pos)
{
    Candidate candidate;
    candidate.explosion.x = pos.x + 0.5;
    candidate.explosion.y = pos.y + 0.5;
    candidate.explosion.z = pos.z + 0.5;
    candidate.reachPoint = candidate.explosion;
    candidate.pos = pos;
    candidate.existing = false;
    return candidate;
}

inline void SetSupported(Candidate& candidate, bool supported)
{
    candidate.supported = supported;
}

inline void SetReachPoint(Candidate& candidate, const Position& reachPoint)
{
    candidate.reachPoint = reachPoint;
}

inline void RecordOccupant(Candidate& candidate)
{
    candidate.occupied = true;
}

inline void SetExposure(Candidate& candidate, double selfExposure, double targetExposure)
{
    candidate.exposureSelf = ClampDouble(selfExposure, 0.0, 1.0);
    candidate.exposureTarget = ClampDouble(targetExposure, 0.0, 1.0);
}

inline bool SameBlock(const BlockPosition& a, const BlockPosition& b)
{
    return a.x == b.x && a.y == b.y && a.z == b.z;
}

// Client-thread charge revalidation for AnchorAura: an anchor planned at
// `plannedCharges` must still hold exactly that charge count when the action
// commits. This rejects a stale CHARGE on a now-full anchor and a stale
// DETONATE on an anchor that is now empty.
inline bool ChargeCountInRange(int charges, int minCharges, int maxCharges)
{
    if (minCharges < 0 || maxCharges > MAX_CHARGES || minCharges > maxCharges) return false;
    return charges >= minCharges && charges <= maxCharges;
}

inline bool ChargeStateStillValid(Action action, int plannedCharges, int liveCharges)
{
    if (action == CHARGE) {
        return plannedCharges >= 0 && plannedCharges < MAX_CHARGES &&
            ChargeCountInRange(liveCharges, plannedCharges, plannedCharges);
    }
    if (action == DETONATE) {
        return plannedCharges > 0 && plannedCharges <= MAX_CHARGES &&
            ChargeCountInRange(liveCharges, plannedCharges, plannedCharges);
    }
    return true;
}

inline double SelfDamage(const Candidate& candidate, const Actor& self)
{
    return autocrystal::MitigateDamage(
        ExplosionDamage(std::sqrt(autocrystal::DistanceSquared(self.feet, candidate.explosion)),
                        candidate.exposureSelf),
        self.defense);
}

inline double TargetDamage(const Candidate& candidate, const Actor& target)
{
    return autocrystal::MitigateDamage(
        ExplosionDamage(std::sqrt(autocrystal::DistanceSquared(target.feet, candidate.explosion)),
                        candidate.exposureTarget),
        target.defense);
}

// Cheap rejection before the raycast-backed exposure query: exposure is at
// most 1.0 and the damage formula rises with it, so a rejected candidate can
// never pass the target gate later.
inline bool PlausibleByUpperBound(const Settings& settings, const Candidate& candidate,
                                  const Actor& target)
{
    const double worst = ExplosionDamage(
        std::sqrt(autocrystal::DistanceSquared(target.feet, candidate.explosion)), 1.0);
    if (worst >= settings.minDamage) return true;
    return target.health > 0.0 && worst >= target.health;
}

// Reach, placement validity, self-damage cap, anti-suicide and the target
// damage/lethal gate. A lethal hit may bypass the minimum target damage, never
// the self-damage gate. As in Meteor's AnchorAura, the max-self cap and the
// suicide guard are both part of the anti-suicide setting: with anti-suicide
// disabled neither self-damage limit rejects a candidate.
inline bool Viable(const Settings& settings, const Candidate& candidate,
                   const Actor& self, const Actor& target)
{
    const double reach = candidate.existing ? settings.breakRange : settings.placeRange;
    if (autocrystal::DistanceSquared(self.eyes, candidate.reachPoint) > reach * reach) return false;
    if (!candidate.existing) {
        if (!candidate.supported || candidate.occupied) return false;
    } else if (candidate.charges < 0 || candidate.charges > MAX_CHARGES) {
        return false;
    }
    if (settings.antiSuicide) {
        const double selfDamage = SelfDamage(candidate, self);
        if (selfDamage > settings.maxSelfDamage) return false;
        if (selfDamage >= self.health) return false;
    }
    const double damage = TargetDamage(candidate, target);
    if (damage >= settings.minDamage) return true;
    return target.health > 0.0 && damage >= target.health;
}

struct Decision {
    Action action = NONE;
    BlockPosition pos = {0, 0, 0};
    int previousCharges = 0;
};

inline Decision NoDecision()
{
    Decision none;
    none.action = NONE;
    return none;
}

// The latched sequence advances from the live block state without re-ranking
// a target or cell: PLACE_ANCHOR -> CHARGE_ANCHOR -> DETONATE. Target damage
// was gated when the placement was chosen; once an anchor is latched the
// bridge only follows its cell and checks self safety before detonation.
inline Action LatchedAction(Action stage, bool anchorExists, int charges)
{
    if (stage == PLACE) {
        if (!anchorExists) return PLACE;
        return charges > 0 ? DETONATE : CHARGE;
    }
    if (stage == CHARGE) {
        if (!anchorExists) return NONE;
        return charges > 0 ? DETONATE : CHARGE;
    }
    if (stage == DETONATE) {
        if (!anchorExists) return NONE;
        return charges > 0 ? DETONATE : CHARGE;
    }
    return NONE;
}

// Existing anchors take priority over placing a new one, as in Meteor's
// AnchorAura. A charged anchor detonates; an empty one is charged first. An
// existing anchor that cannot be acted on with the current hotbar is skipped
// rather than starving a possible placement. Among actionable anchors the
// highest target damage wins.
inline Decision Decide(const Settings& settings, const Actor& self, const Actor& target,
                       const Candidate* existing, std::size_t existingCount,
                       const Candidate* places, std::size_t placeCount,
                       const Inventory& inventory)
{
    const Candidate* bestExisting = nullptr;
    double bestExistingDamage = -1.0;
    for (std::size_t i = 0; existing && i < existingCount; ++i) {
        const Candidate& candidate = existing[i];
        if (!candidate.existing) continue;
        if (candidate.charges < 0 || candidate.charges > MAX_CHARGES) continue;
        if (candidate.charges == 0 && !inventory.haveGlowstone) continue;
        if (candidate.charges > 0 && !inventory.haveDetonator) continue;
        if (!Viable(settings, candidate, self, target)) continue;
        const double damage = TargetDamage(candidate, target);
        if (damage > bestExistingDamage) {
            bestExisting = &candidate;
            bestExistingDamage = damage;
        }
    }
    if (bestExisting) {
        Decision decision;
        decision.action = bestExisting->charges > 0 ? DETONATE : CHARGE;
        decision.pos = bestExisting->pos;
        decision.previousCharges = bestExisting->charges;
        return decision;
    }

    if (!inventory.haveAnchor || !inventory.haveGlowstone) return NoDecision();
    const Candidate* bestPlace = nullptr;
    double bestPlaceDamage = -1.0;
    for (std::size_t i = 0; places && i < placeCount; ++i) {
        const Candidate& candidate = places[i];
        if (candidate.existing) continue;
        if (!Viable(settings, candidate, self, target)) continue;
        const double damage = TargetDamage(candidate, target);
        if (damage > bestPlaceDamage) {
            bestPlace = &candidate;
            bestPlaceDamage = damage;
        }
    }
    if (!bestPlace) return NoDecision();
    Decision place;
    place.action = PLACE;
    place.pos = bestPlace->pos;
    place.previousCharges = 0;
    return place;
}

// ---------------------------------------------------------------------------
// Server acknowledgement and cell cooldown
// ---------------------------------------------------------------------------
// One action is in flight until the live block state confirms it: the anchor
// appeared after a placement, charges rose after charging, or the anchor
// vanished/emptied after detonation. A timeout drops the cell instead of
// retrying forever.
enum PendingKind { PENDING_NONE = 0, PENDING_PLACE, PENDING_CHARGE, PENDING_DETONATE };

struct Pending {
    PendingKind kind = PENDING_NONE;
    BlockPosition pos = {0, 0, 0};
    int previousCharges = 0;
    long long sentTick = -1;
    bool Active() const { return kind != PENDING_NONE; }
    void Reset()
    {
        kind = PENDING_NONE;
        pos = BlockPosition {0, 0, 0};
        previousCharges = 0;
        sentTick = -1;
    }
};

inline PendingKind PendingKindForAction(Action action)
{
    switch (action) {
    case PLACE: return PENDING_PLACE;
    case CHARGE: return PENDING_CHARGE;
    case DETONATE: return PENDING_DETONATE;
    default: return PENDING_NONE;
    }
}

inline void BeginPending(Pending& pending, Action action, const BlockPosition& pos,
                         int previousCharges, long long tick)
{
    pending.kind = PendingKindForAction(action);
    pending.pos = pos;
    pending.previousCharges = previousCharges;
    pending.sentTick = tick;
}

enum ConfirmResult { CONFIRM_NONE = 0, CONFIRM_PENDING, CONFIRM_DONE, CONFIRM_FAILED };

inline ConfirmResult ConfirmPending(Pending& pending, bool anchorExists, int charges,
                                    long long tick, int timeoutTicks = PENDING_TIMEOUT_TICKS)
{
    if (!pending.Active()) return CONFIRM_NONE;
    bool done = false;
    switch (pending.kind) {
    case PENDING_PLACE:
        done = anchorExists;
        break;
    case PENDING_CHARGE:
        done = anchorExists && charges > pending.previousCharges;
        break;
    case PENDING_DETONATE:
        done = !anchorExists || charges == 0;
        break;
    default:
        break;
    }
    if (done) {
        pending.Reset();
        return CONFIRM_DONE;
    }
    if (pending.sentTick >= 0 && tick - pending.sentTick >= timeoutTicks) {
        pending.Reset();
        return CONFIRM_FAILED;
    }
    return CONFIRM_PENDING;
}

// Reuse AutoCrystal's candidate scoring so bounded exposure budgets test
// target-adjacent cells before corner or self-lethal positions without ADL ambiguity.
using autocrystal::CandidateHeuristicScore;

// A single-tick action from another module (e.g. AutoTotem click or AutoCrystal
// action on this tick) only requires yielding for this tick, not cancelling a
// live anchor confirmation or hotbar transaction.
inline bool ShouldCancelForOtherOwner(bool persistentOwner, bool actedThisTick)
{
    return persistentOwner && !actedThisTick ? true : persistentOwner;
}

// One refused cell at a time, mirroring AutoCrystal's BaseSequence drop list.
struct DropList {
    bool active = false;
    BlockPosition pos = {0, 0, 0};
    long long untilTick = -1;
    void Clear()
    {
        active = false;
        pos = BlockPosition {0, 0, 0};
        untilTick = -1;
    }
};

inline bool IsDropped(const DropList& drops, const BlockPosition& pos, long long tick)
{
    return drops.active && SameBlock(drops.pos, pos) && tick < drops.untilTick;
}

inline void DropCell(DropList& drops, const BlockPosition& pos, long long tick,
                     int expiryTicks = DROP_EXPIRY_TICKS)
{
    drops.active = true;
    drops.pos = pos;
    drops.untilTick = tick + expiryTicks;
}

// ---------------------------------------------------------------------------
// Exclusive hotbar transaction: select -> wait >= 2 ticks -> use -> restore
// -> settle. No slot write clobbers a slot the user changed in the meantime.
// ---------------------------------------------------------------------------
enum TxPhase { TX_IDLE = 0, TX_WAIT_USE, TX_AFTER_USE, TX_RESTORE_REQUIRED, TX_RESTORE_SETTLE };
const int SELECT_IN_FLIGHT_MAX_TICKS = 40;
// Wall-clock bound for the same wait when the game tick is unavailable or
// paused (40 ticks at 20 tps).
const unsigned long long SELECT_IN_FLIGHT_MAX_MS = 2000ULL;

struct Transaction {
    TxPhase phase = TX_IDLE;
    int originalSlot = -1;
    int managedSlot = -1;
    bool swapped = false;
    bool selectPending = false; // committed SELECT_SLOT returned IN_FLIGHT
    long long selectPendingSince = 0;
    unsigned long long selectPendingSinceMs = 0;
    long long selectedTick = 0;
    long long usedTick = -1;
    long long restoredTick = 0;
    int restoreAttempts = 0;
    long long startedTick = 0;
    int deferAttempts = 0;
    bool Pending() const { return phase != TX_IDLE; }
    void Reset()
    {
        phase = TX_IDLE;
        originalSlot = -1;
        managedSlot = -1;
        swapped = false;
        selectPending = false;
        selectPendingSince = 0;
        selectPendingSinceMs = 0;
        selectedTick = 0;
        usedTick = -1;
        restoredTick = 0;
        restoreAttempts = 0;
        startedTick = 0;
        deferAttempts = 0;
    }
};

enum PendingSelectResult {
    PENDING_SELECT_NONE = 0,
    PENDING_SELECT_WAIT,
    PENDING_SELECT_OBSERVED,
    PENDING_SELECT_USER_CHANGED,
    PENDING_SELECT_TIMED_OUT,
};

// Mark a committed client-thread SELECT_SLOT (IN_FLIGHT) until its live slot
// write is observed. The transaction and its restore ownership stay alive.
inline bool NoteSelectInFlight(Transaction& tx, long long tick,
                               unsigned long long nowMs = 0)
{
    if (!tx.Pending() || tx.phase != TX_WAIT_USE || !tx.swapped) return false;
    tx.selectPending = true;
    tx.selectPendingSince = tick;
    tx.selectPendingSinceMs = nowMs;
    return true;
}

inline bool SelectPendingExpired(const Transaction& tx, long long tick,
                                 int maxWaitTicks, unsigned long long nowMs,
                                 unsigned long long maxWaitMs)
{
    const bool tickExpired = tick >= tx.selectPendingSince &&
        tick - tx.selectPendingSince > maxWaitTicks;
    const bool wallExpired = nowMs > 0 && tx.selectPendingSinceMs > 0 &&
        nowMs >= tx.selectPendingSinceMs &&
        nowMs - tx.selectPendingSinceMs > maxWaitMs;
    return tickExpired || wallExpired;
}

// The old (original) slot means the committed handler has not written yet.
// The managed slot means it landed; the swap wait starts from this observation.
// A third valid slot is the player's choice and gives up restore ownership.
// `nowMs` bounds the wait even while the game tick is paused or unavailable.
inline PendingSelectResult ObservePendingSelect(Transaction& tx, int liveSlot,
                                                long long tick,
                                                int maxWaitTicks = SELECT_IN_FLIGHT_MAX_TICKS,
                                                unsigned long long nowMs = 0,
                                                unsigned long long maxWaitMs = SELECT_IN_FLIGHT_MAX_MS)
{
    if (!tx.Pending() || !tx.selectPending) return PENDING_SELECT_NONE;
    if (nowMs > 0 && tx.selectPendingSinceMs == 0)
        tx.selectPendingSinceMs = nowMs;
    if (tx.originalSlot < 0 || tx.originalSlot >= 9 ||
        tx.managedSlot < 0 || tx.managedSlot >= 9) {
        tx.Reset();
        return PENDING_SELECT_TIMED_OUT;
    }
    if (liveSlot < 0 || liveSlot >= 9) {
        if (SelectPendingExpired(tx, tick, maxWaitTicks, nowMs, maxWaitMs)) {
            tx.Reset();
            return PENDING_SELECT_TIMED_OUT;
        }
        return PENDING_SELECT_WAIT;
    }
    if (liveSlot == tx.managedSlot) {
        tx.selectPending = false;
        tx.selectPendingSince = 0;
        tx.selectPendingSinceMs = 0;
        tx.selectedTick = tick;
        return PENDING_SELECT_OBSERVED;
    }
    if (liveSlot == tx.originalSlot) {
        if (!SelectPendingExpired(tx, tick, maxWaitTicks, nowMs, maxWaitMs))
            return PENDING_SELECT_WAIT;
        tx.Reset();
        return PENDING_SELECT_TIMED_OUT;
    }
    tx.Reset();
    return PENDING_SELECT_USER_CHANGED;
}

// The slot is ready but the look has not settled. Keep the original selection
// and revalidate the managed slot on every retry, including same-slot uses.
// Returns false once the bounded defer budget or transaction age is spent, so
// the caller can drop the cell and restore/release the hotbar.
inline bool DeferUse(Transaction& tx, long long tick = -1)
{
    if (!tx.Pending()) return false;
    if (tx.deferAttempts >= MAX_DEFER_ATTEMPTS) return false;
    if (tick >= 0 && (tick < tx.startedTick ||
                      tick - tx.startedTick > TX_MAX_AGE_TICKS)) return false;
    tx.phase = TX_WAIT_USE;
    ++tx.deferAttempts;
    return true;
}

// True when a live transaction has outlived its bounded age (or the tick
// counter reset). Restore retries have their own MAX_RESTORE_ATTEMPTS budget.
inline bool TransactionTimedOut(const Transaction& tx, long long tick,
                                int maxAgeTicks = TX_MAX_AGE_TICKS)
{
    if (!tx.Pending()) return false;
    // A committed select wait has its own bound in ObservePendingSelect; do
    // not time out the whole transaction before the slot write is observed.
    if (tx.selectPending) return false;
    if (tick < tx.startedTick) return true;
    return tick - tx.startedTick > maxAgeTicks;
}

struct TransactionInput {
    bool enabled = false;
    bool inWorld = false;
    bool cancel = false;   // pause / conflict: restore then clear
    bool request = false;  // idle only: caller wants to start an action now
    int wantedSlot = -1;
    int currentSlot = -1;
    long long tick = 0;
    unsigned long long nowMs = 0;
    long long lastActionTick = -1;
    int delayTicks = 2;
};

struct TransactionStep {
    bool pending = false;
    bool selectSlot = false;
    int slot = -1;
    bool restoreSlot = false;
    int restoreTo = -1;
    bool prepareLook = false;
    bool useItem = false;
    bool cancelled = false;
};

inline int SwapWaitTicks(int delayTicks)
{
    return delayTicks < MIN_SWAP_TICKS ? MIN_SWAP_TICKS : delayTicks;
}

inline int ActionDelayTicks(int delayTicks)
{
    return delayTicks < 1 ? 1 : delayTicks;
}

// Put a swapped transaction into the retryable restore state without losing
// the original/managed slot pair. The bridge calls CompleteRestore only after
// the slot write is observed.
inline void RequireRestore(Transaction& tx)
{
    if (!tx.swapped || tx.originalSlot < 0 || tx.originalSlot >= 9 ||
        tx.managedSlot < 0 || tx.managedSlot >= 9) {
        tx.Reset();
        return;
    }
    if (tx.phase != TX_RESTORE_REQUIRED) tx.restoreAttempts = 0;
    tx.phase = TX_RESTORE_REQUIRED;
}

// Records one failed restore write. Returns true once the bounded retry budget
// is spent so the caller can release the hotbar instead of wedging every owner.
inline bool NoteRestoreFailure(Transaction& tx, int maxAttempts = MAX_RESTORE_ATTEMPTS)
{
    if (!tx.Pending() || !tx.swapped) return false;
    ++tx.restoreAttempts;
    return tx.restoreAttempts >= maxAttempts;
}

inline bool CompleteRestore(Transaction& tx, long long tick)
{
    if (tx.phase != TX_RESTORE_REQUIRED) return false;
    tx.phase = TX_RESTORE_SETTLE;
    tx.restoredTick = tick;
    return true;
}

inline void CancelTransaction(Transaction& tx, int currentSlot, TransactionStep& step)
{
    const bool ownsSlot = (tx.phase == TX_WAIT_USE || tx.phase == TX_AFTER_USE) &&
        tx.swapped && tx.originalSlot >= 0 && tx.originalSlot < 9 &&
        tx.managedSlot >= 0 && tx.managedSlot < 9 &&
        currentSlot == tx.managedSlot;
    if (ownsSlot) {
        RequireRestore(tx);
        step.restoreSlot = true;
        step.restoreTo = tx.originalSlot;
        step.cancelled = true;
        step.pending = true;
        return;
    }
    if (tx.Pending()) step.cancelled = true;
    tx.Reset();
    step.pending = false;
}

inline TransactionStep StepTransaction(Transaction& tx, const TransactionInput& in)
{
    TransactionStep step;
    step.pending = tx.Pending();
    if (tx.selectPending) {
        if (in.tick < 0 && in.nowMs == 0) {
            step.pending = true;
            return step;
        }
        const PendingSelectResult observed =
            ObservePendingSelect(tx, in.currentSlot, in.tick,
                SELECT_IN_FLIGHT_MAX_TICKS, in.nowMs);
        if (observed == PENDING_SELECT_WAIT) {
            step.pending = true;
            return step;
        }
        if (observed == PENDING_SELECT_USER_CHANGED ||
            observed == PENDING_SELECT_TIMED_OUT) {
            step.cancelled = true;
            step.pending = false;
            return step;
        }
        // PENDING_SELECT_OBSERVED cleared selectPending and set selectedTick.
        // Fall through so a cancel/disable path can now restore the slot.
        step.pending = tx.Pending();
        if (!tx.Pending()) return step;
    }
    if (tx.phase == TX_RESTORE_REQUIRED) {
        if (in.currentSlot != tx.managedSlot) {
            // The user now owns a different slot: nothing of ours to restore.
            tx.Reset();
            step.cancelled = true;
            step.pending = false;
            return step;
        }
        step.restoreSlot = true;
        step.restoreTo = tx.originalSlot;
        step.pending = true;
        return step;
    }
    if (!in.enabled || !in.inWorld || in.cancel) {
        CancelTransaction(tx, in.currentSlot, step);
        return step;
    }
    if (in.tick < 0) {
        CancelTransaction(tx, in.currentSlot, step);
        return step;
    }
    if (tx.phase == TX_IDLE) {
        if (!in.request) {
            step.pending = false;
            return step;
        }
        if (in.wantedSlot < 0 || in.wantedSlot >= 9 ||
            in.currentSlot < 0 || in.currentSlot >= 9) {
            step.pending = false;
            return step;
        }
        if (in.lastActionTick >= 0 &&
            (in.tick == in.lastActionTick ||
             in.tick - in.lastActionTick < ActionDelayTicks(in.delayTicks))) {
            step.pending = false;
            return step;
        }
        tx.originalSlot = in.currentSlot;
        tx.managedSlot = in.wantedSlot;
        tx.selectedTick = in.tick;
        tx.startedTick = in.tick;
        tx.deferAttempts = 0;
        if (in.currentSlot != in.wantedSlot) {
            tx.swapped = true;
            tx.phase = TX_WAIT_USE;
            step.selectSlot = true;
            step.slot = in.wantedSlot;
            step.pending = true;
        } else {
            tx.swapped = false;
            tx.usedTick = in.tick;
            tx.phase = TX_AFTER_USE;
            step.useItem = true;
            step.pending = true;
        }
        return step;
    }
    if (tx.phase == TX_WAIT_USE) {
        if (in.tick < tx.selectedTick || in.currentSlot != tx.managedSlot) {
            CancelTransaction(tx, in.currentSlot, step);
            return step;
        }
        if (in.tick <= tx.usedTick || (tx.swapped && in.tick - tx.selectedTick < SwapWaitTicks(in.delayTicks))) {
            step.prepareLook = tx.swapped && tx.usedTick < 0 &&
                autocrystal::PrepareSwapLook(tx.selectedTick, in.tick, in.delayTicks);
            step.pending = true;
            return step;
        }
        tx.usedTick = in.tick;
        tx.phase = TX_AFTER_USE;
        step.useItem = true;
        step.pending = true;
        return step;
    }
    if (tx.phase == TX_AFTER_USE) {
        if (!tx.swapped) {
            tx.Reset();
            step.pending = false;
            return step;
        }
        if (in.tick < tx.usedTick || in.currentSlot != tx.managedSlot) {
            CancelTransaction(tx, in.currentSlot, step);
            return step;
        }
        if (in.tick <= tx.usedTick) {
            step.pending = true;
            return step;
        }
        tx.phase = TX_RESTORE_REQUIRED;
        step.restoreSlot = true;
        step.restoreTo = tx.originalSlot;
        step.pending = true;
        return step;
    }
    // TX_RESTORE_SETTLE: the original slot was already restored.
    if (in.tick < tx.restoredTick ||
        in.tick - tx.restoredTick < RESTORE_SETTLE_TICKS) {
        step.pending = true;
        return step;
    }
    tx.Reset();
    step.pending = false;
    return step;
}

// Outward unit normal for vanilla Direction enum values used by AnchorAura's
// direction cache (0=DOWN, 1=UP, 2=NORTH, 3=SOUTH, 4=WEST, 5=EAST).
enum FaceDir {
    FACE_DOWN = 0,
    FACE_UP = 1,
    FACE_NORTH = 2,
    FACE_SOUTH = 3,
    FACE_WEST = 4,
    FACE_EAST = 5,
    FACE_COUNT = 6,
};

inline bool FaceNormalForDir(int dir, int* nx, int* ny, int* nz)
{
    static const int kNormals[FACE_COUNT][3] = {
        { 0, -1, 0 }, // DOWN
        { 0,  1, 0 }, // UP
        { 0,  0, -1 }, // NORTH
        { 0,  0,  1 }, // SOUTH
        { -1, 0,  0 }, // WEST
        {  1, 0,  0 }, // EAST
    };
    if (dir < 0 || dir >= FACE_COUNT) return false;
    if (nx) *nx = kNormals[dir][0];
    if (ny) *ny = kNormals[dir][1];
    if (nz) *nz = kNormals[dir][2];
    return true;
}

} // namespace anchoraura
