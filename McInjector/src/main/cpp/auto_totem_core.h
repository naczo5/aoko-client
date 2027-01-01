#pragma once

// Decision logic for the AutoTotem v2 behaviors, shared by the modern bridge
// (`bridge_261.cpp`). No JNI lives here: the bridge reads the game and hands
// plain values in, and `McInjector/tests/auto_totem_core_tests.cpp` drives the
// sequences (single SWAP transaction, skipped ticks, readable pop, refill cap).
//
// Three decisions:
//
//   * damage-spike prediction - a millisecond lookback over the largest single
//     drop observed, so the totem moves into the offhand *before* the next hit
//     lands instead of after health crosses the threshold;
//   * smart offhand - at full RAW health with prediction off, put a gapple or a
//     shield into an empty offhand;
//   * post-pop refill - after the offhand loses its totem, keep trying to fill
//     it even though the totem's absorption hearts put health back above the
//     threshold.
//
// Every default here is the legacy behavior. "Off" is structural, not a flag
// test buried in JNI: with every v2 setting at its default, `ShouldPopTotem`
// reduces to the shipping `effectiveHealth <= threshold`, `SmartOffhandPlacement`
// returns `OFFHAND_OTHER`, `TotemRefillTracker` is never armed, and
// `DamageWindow` is never sampled.

namespace autototem {

// ---------------------------------------------------------------------------
// Damage-spike prediction
// ---------------------------------------------------------------------------

// Lookback in milliseconds, not ticks. `UpdateAutoTotem` is driven by the scan
// loop's own interval and then throttled, so a "tick" there is not a game tick;
// a window counted in samples would silently shrink or grow with the cadence.
// 500 ms is the ten 20 tps ticks the feature is meant to mean.
static const unsigned long long kDefaultSpikeWindowMs = 500;

// Drops are only stored when they are positive, so this is a burst ceiling, not
// a tick count. It is sized so that the ring can never evict a live sample: the
// fastest cadence the wrapper allows is one evaluation per 5 ms, so a 500 ms
// window holds at most 100 stores, and the ring only ever drops the OLDEST.
// (A smaller ring lost the worst spike of a dense exchange to younger, smaller
// ones, which is the one sample the prediction needs.)
static const int kSpikeCapacity = 128;

struct DamageWindow {
    DamageWindow() { Reset(); }

    void Reset()
    {
        for (int i = 0; i < kSpikeCapacity; ++i) {
            drop_[i] = 0.0f;
            atMs_[i] = 0;
        }
        head_ = 0;
        count_ = 0;
        windowMs_ = kDefaultSpikeWindowMs;
    }

    void SetWindowMs(unsigned long long windowMs)
    {
        if (windowMs > 0) windowMs_ = windowMs;
    }

    // Records one sample. `drop` <= 0 (healing, regen, a skipped read, or a
    // totem pop the caller has already classified) stores nothing: a spike the
    // window must not see is a spike it must not remember either.
    void Tick(unsigned long long nowMs, float drop)
    {
        if (!(drop > 0.0f)) return;
        drop_[head_] = drop;
        atMs_[head_] = nowMs;
        head_ = (head_ + 1) % kSpikeCapacity;
        if (count_ < kSpikeCapacity) ++count_;
    }

    // Worst single stored drop still inside the window; 0 when nothing is left.
    float MaxSpike(unsigned long long nowMs) const
    {
        float worst = 0.0f;
        unsigned long long age = 0;
        for (int i = 0; i < count_; ++i) {
            // A stamp in the future is a clock that stepped backwards: treat it
            // as current rather than trusting an unsigned subtraction.
            if (nowMs >= atMs_[i]) age = nowMs - atMs_[i];
            else age = 0;
            if (age > windowMs_) continue;
            if (drop_[i] > worst) worst = drop_[i];
        }
        return worst;
    }

    // Stored samples, aged out or not. Diagnostics and tests only.
    int Count() const { return count_; }
    unsigned long long WindowMs() const { return windowMs_; }

private:
    float drop_[kSpikeCapacity];
    unsigned long long atMs_[kSpikeCapacity];
    int head_;
    int count_;
    unsigned long long windowMs_;
};

// The pop gate.
//
// `predictionEnabled == false` is the shipping check, character for character:
// `effectiveHealth <= threshold`. With prediction on, the worst recent drop plus
// the configured margin is subtracted first, so the totem is already in the
// offhand when the hit that would have crossed the threshold arrives.
inline bool ShouldPopTotem(bool predictionEnabled,
                          float effectiveHealth,
                          float threshold,
                          float maxSpike,
                          int predictionMargin)
{
    if (!predictionEnabled) return effectiveHealth <= threshold;
    const float margin = predictionMargin > 0 ? static_cast<float>(predictionMargin) : 0.0f;
    const float predicted = (maxSpike > 0.0f ? maxSpike : 0.0f) + margin;
    return (effectiveHealth - predicted) <= threshold;
}

// Compare health at an immediate landing with the existing Smart threshold.
inline bool FallCrossesThreshold(float effectiveHealth, float threshold, int damage)
{
    return damage > 0 && effectiveHealth > 0.0f && effectiveHealth - damage <= threshold;
}

// ---------------------------------------------------------------------------
// Offhand classification and the smart-offhand placement
// ---------------------------------------------------------------------------

enum OffhandClass {
    OFFHAND_EMPTY = 0,
    OFFHAND_TOTEM = 1,
    OFFHAND_GAPPLE = 2,
    OFFHAND_SHIELD = 3,
    OFFHAND_OTHER = 4
};

// Lower wins: a totem beats a gapple, which beats a shield.
inline int OffhandPriority(int offhandClass)
{
    switch (offhandClass) {
    case OFFHAND_TOTEM:  return 0;
    case OFFHAND_GAPPLE: return 1;
    case OFFHAND_SHIELD: return 2;
    case OFFHAND_OTHER:  return 3;
    default:             return 4;
    }
}

struct SmartOffhandInput {
    // `autoTotemOffhandMode`: 0 is TotemOnly, the shipping behavior.
    int offhandMode;
    // `autoTotemPrediction`. The two features contradict each other - prediction
    // means "expect damage", smart offhand means "health is full, hold utility" -
    // so smart offhand stays inert while prediction is on.
    bool predictionEnabled;
    // Raw health, NOT health plus absorption: absorption from a recent pop must
    // not read as "not full" and suppress the placement.
    float rawHealth;
    // 20.0 in this game; a parameter so a test can state the boundary.
    float fullHealth;
    int currentOffhandClass;
    bool gappleInInventory;
    bool shieldInInventory;
};

// Returns the class to place, or `OFFHAND_OTHER` for "place nothing".
//
// Only an EMPTY offhand is ever filled: nothing is swapped out, and a class that
// is already in the offhand is not re-clicked, so the decision is idempotent
// across ticks.
inline int SmartOffhandPlacement(const SmartOffhandInput& input)
{
    if (input.offhandMode != 1) return OFFHAND_OTHER;
    if (input.predictionEnabled) return OFFHAND_OTHER;
    if (!(input.rawHealth >= input.fullHealth)) return OFFHAND_OTHER;
    if (input.currentOffhandClass != OFFHAND_EMPTY) return OFFHAND_OTHER;
    if (input.gappleInInventory) return OFFHAND_GAPPLE;
    if (input.shieldInInventory) return OFFHAND_SHIELD;
    return OFFHAND_OTHER;
}

// ---------------------------------------------------------------------------
// Post-pop refill
// ---------------------------------------------------------------------------

// The only pop signature the module can trust without a packet hook: the offhand
// held a totem last evaluation and does not hold one now. A hit absorbed by the
// totem's absorption hearts does not touch the offhand, so it cannot arm this -
// which is the false positive that makes "health dropped a lot" heuristics wrong.
//
// Arming is not permanent. A totem loss is also what a manual swap looks like, so
// an arm that nothing can satisfy would pin `shouldLock` on forever and suppress
// the smart offhand with it. Two bounded exits: the offhand is READ to hold
// something that is neither empty nor a totem (nothing to place into), or the
// placement has failed for `kMaxFailedPlacements` evaluations in a row.
struct TotemRefillTracker {
    TotemRefillTracker() { Reset(); }

    // 2 s at the 50 ms throttle. Long enough for a rejected click to be retried
    // across a lag spike, short enough that a foreign offhand cannot hold the
    // module locked through a whole fight.
    static const int kMaxFailedPlacements = 40;

    void Reset()
    {
        sawOffhandTotem_ = false;
        armed_ = false;
        failed_ = 0;
        notice_ = false;
    }

    // One call per evaluated tick, before the placement decision. `readable`
    // must be true before a totem loss can arm the refill: an offhand read that
    // failed is not evidence the totem popped.
    // Returns true on the tick the pop is observed.
    bool ObserveOffhand(bool offhandReadable, bool offhandHasTotem,
                        bool offhandClassKnown, int offhandClass)
    {
        if (notice_) notice_ = false;
        if (!offhandReadable) return false;
        const bool popped = sawOffhandTotem_ && !offhandHasTotem;
        sawOffhandTotem_ = offhandHasTotem;
        if (offhandHasTotem) {
            // Success path: the offhand holds a totem, so nothing is pending.
            armed_ = false;
            failed_ = 0;
            return false;
        }
        if (popped) {
            armed_ = true;
            failed_ = 0;
        }
        // A stack the placement can never displace (a gapple the smart offhand
        // put there, a sword, a piece of armour) is a disarm, not a wait. Only a
        // readable class counts: an unreadable offhand keeps the arm and fails
        // open, exactly like the placement guards.
        if (armed_ && offhandClassKnown &&
            offhandClass != OFFHAND_EMPTY && offhandClass != OFFHAND_TOTEM) {
            armed_ = false;
            failed_ = 0;
            notice_ = true;
        }
        return popped;
    }

    // True while the offhand is empty because a totem was consumed and no
    // placement has succeeded yet.
    bool Armed() const { return armed_; }

    // One call per evaluated tick while armed: `clicked` is whether this tick
    // actually sent the placement. Consecutive failures past the cap disarm.
    void NoteAttempt(bool clicked)
    {
        if (!armed_) return;
        if (clicked) {
            failed_ = 0;
            return;
        }
        if (++failed_ >= kMaxFailedPlacements) {
            armed_ = false;
            failed_ = 0;
            notice_ = true;
        }
    }

    // True once per disarm that was not a successful placement, so the bridge logs
    // every arm it gives up on without knowing which exit fired.
    bool TakeDisarmNotice()
    {
        const bool notice = notice_;
        notice_ = false;
        return notice;
    }

    int FailedPlacements() const { return failed_; }

    // Clears the arm without a placement (the world changed, the module turned
    // off, the player died). `ObserveOffhand(true, ...)` is the success path.
    void Clear()
    {
        armed_ = false;
        sawOffhandTotem_ = false;
        failed_ = 0;
        notice_ = false;
    }

private:
    bool sawOffhandTotem_;
    bool armed_;
    int failed_;
    bool notice_;
};

// ---------------------------------------------------------------------------
// Behaviour modes and the totem transaction
// ---------------------------------------------------------------------------

// Every place the bridge abandons or resets a transaction. The list is closed
// on purpose: a site that is not here is a site nobody decided about.
// `PENDING_CLEAR_COUNT` is the "do not clear" sentinel.
enum PendingClearSite {
    PENDING_CLEAR_GUI_CLOSED = 0,
    PENDING_CLEAR_MENU_CHANGED,
    PENDING_CLEAR_OFFHAND_OCCUPIED,
    PENDING_CLEAR_NOT_TRIGGERED,
    PENDING_CLEAR_INVALID_SLOT,
    PENDING_CLEAR_NO_CLICK_MAPPING,
    PENDING_CLEAR_MODULE_DISABLED,
    PENDING_CLEAR_CACHE_RESET,
    PENDING_CLEAR_MODE_SWITCH,
    PENDING_CLEAR_TX_ABORTED,
    PENDING_CLEAR_COUNT
};

// ---------------------------------------------------------------------------
// Behaviour modes and the totem transaction
// ---------------------------------------------------------------------------

// `autoTotemBehaviorMode`. The two integers are the ones the old Ghost/Anarchy
// modes used, so an existing profile keeps its value and the meaning is remapped:
// 0 is LEGIT (it was Ghost, the visible-inventory mode and the default), 1 is
// PACKET (it was Anarchy, the invisible one). Both are documented in the docs
// migration note and the body.
enum TotemMode {
    TOTEM_MODE_LEGIT = 0,   // open the real inventory, humanized dwells, close it
    TOTEM_MODE_PACKET = 1   // no screen, silent inventory click
};

// One placement is a transaction, not a tick. The swap itself is a single
// ContainerInput.SWAP click on the source slot with button 40, which exchanges
// that slot with the offhand directly; the player's cursor stack is never used.
// LEGIT walks OPEN -> SETTLE -> HOVER -> CLICK -> CLOSE; PACKET waits its
// randomized swap delay and sends the click without opening a screen.
enum TotemStage {
    TOTEM_STAGE_IDLE = 0,
    TOTEM_STAGE_OPEN,   // ask the game to open the inventory
    TOTEM_STAGE_SETTLE, // `openMs`: let the screen be visibly there
    TOTEM_STAGE_HOVER,  // `hoverMs`: humanized dwell before the swap
    TOTEM_STAGE_CLOSE,  // `closeMs`: dwell, then close the screen we opened
    // PACKET: after a silent SWAP, wait for the local offhand to reflect the
    // swap or for a bounded settle cooldown before another SWAP may start.
    TOTEM_STAGE_PACKET_SETTLE
};

enum TotemAction {
    TOTEM_ACTION_NONE = 0,
    TOTEM_ACTION_OPEN_SCREEN,
    TOTEM_ACTION_CLICK,         // SWAP click on `TotemPlan.slot` with button 40
    TOTEM_ACTION_CLOSE_SCREEN,
    TOTEM_ACTION_ABORT
};

// Button value of ContainerInput.SWAP for the offhand slot in 1.21 / 26.x.
static const int kOffhandSwapButton = 40;

// PACKET mode waits this long after sending SWAP for the local offhand/menu to
// reflect it before allowing a retry, so a high-RTT server update cannot make
// the next evaluation send a duplicate SWAP. Bounded so a rejected swap retries.
static const unsigned long long kPacketSwapSettleMs = 250;

// Expected/actual tick window shared by the client-thread action revalidation:
// a queued action may execute on its expected tick or the next client tick.
inline bool TickInActionWindow(long long liveTick, long long expectedTick)
{
    if (expectedTick < 0) return true;
    return liveTick >= expectedTick && liveTick <= expectedTick + 1;
}

// Every delay in this file comes from a caller-supplied roll in 0..999, so the
// ranges are testable without a clock and the bridge can feed them whatever
// randomness it already owns. Nothing here reads a clock or a RNG.
inline int RollRange(int roll, int lo, int hi)
{
    if (hi < lo) {
        const int swap = lo;
        lo = hi;
        hi = swap;
    }
    if (roll < 0) roll = -roll;
    const int span = hi - lo + 1;
    return lo + (roll % span);
}

struct TotemStepTiming {
    int openMs;      // LEGIT: visible settle after opening the screen
    int hoverMs;     // LEGIT: humanized dwell before the swap click
    int closeMs;     // LEGIT: dwell after the swap before closing
    int swapDelayMs; // PACKET: randomized delay before the silent swap
};

// The ranges, and where they come from:
//
//   LEGIT  - Prestige's `AutoTotem` exposes `hoverDelay`, `mouseMoveDelay` and an
//            `inventoryOpenTimer` StopWatch whose comparison draws from
//            `mouseMoveDelay`. The numbers here bracket the behaviour it has:
//            settle after opening, hover before the swap, pause before closing.
//   PACKET - Vape's `Delay` (`AutoTotem.java:127`, "how long to wait before
//            equipping a totem", 50..200 ms), low half 45..95 ms, quantized to
//            the ~50 ms evaluation interval so a roll lands as one or two ticks
//            (50..100 ms). Silent mode never opens a screen or changes keys.
inline TotemStepTiming RollTotemTiming(TotemMode mode, int r1, int r2, int r3, int r4, int r5)
{
    (void)r3;
    (void)r5;
    TotemStepTiming timing;
    timing.openMs = 0;
    timing.hoverMs = 0;
    timing.closeMs = 0;
    timing.swapDelayMs = 0;
    if (mode == TOTEM_MODE_PACKET) {
        timing.swapDelayMs = RollRange(r1, 45, 95);
        return timing;
    }
    timing.openMs = RollRange(r1, 150, 260);
    timing.hoverMs = RollRange(r2, 160, 320);
    timing.closeMs = RollRange(r4, 180, 350);
    return timing;
}

struct TotemTx {
    TotemMode mode;
    TotemStage stage;
    unsigned long long dueMs;
    int fromSlot;
    // The class this transaction was started for. It is latched at Begin and not
    // re-evaluated by the planner: a live transaction is driven to completion or
    // aborted only on an explicit safe condition in the bridge.
    int desiredClass;
    TotemStepTiming timing;
};

inline void ResetTotemTx(TotemTx* tx)
{
    if (!tx) return;
    tx->mode = TOTEM_MODE_LEGIT;
    tx->stage = TOTEM_STAGE_IDLE;
    tx->dueMs = 0;
    tx->fromSlot = -1;
    tx->desiredClass = OFFHAND_OTHER;
    tx->timing = RollTotemTiming(TOTEM_MODE_LEGIT, 0, 0, 0, 0, 0);
}

// Entering a stage always re-arms its dwell, so `openMs`/`hoverMs`/`closeMs`
// are each waited out exactly once and no stage can be skipped by a late tick.
inline void EnterTotemStage(TotemTx* tx, TotemStage stage, unsigned long long nowMs)
{
    if (!tx) return;
    tx->stage = stage;
    switch (stage) {
    case TOTEM_STAGE_SETTLE:
        tx->dueMs = nowMs + static_cast<unsigned long long>(tx->timing.openMs);
        break;
    case TOTEM_STAGE_HOVER:
        tx->dueMs = nowMs + static_cast<unsigned long long>(tx->timing.hoverMs);
        break;
    case TOTEM_STAGE_CLOSE:
        tx->dueMs = nowMs + static_cast<unsigned long long>(tx->timing.closeMs);
        break;
    default:
        tx->dueMs = nowMs;
        break;
    }
}

// Starts one transaction. LEGIT begins by opening the screen and settling;
// PACKET begins in HOVER with its randomized swap delay and never opens a screen.
inline void BeginTotemTx(TotemTx* tx, TotemMode mode, const TotemStepTiming& timing,
                         int fromSlot, int desiredClass, unsigned long long nowMs)
{
    if (!tx) return;
    tx->mode = mode;
    tx->timing = timing;
    tx->fromSlot = fromSlot;
    tx->desiredClass = desiredClass;
    if (mode == TOTEM_MODE_LEGIT) {
        EnterTotemStage(tx, TOTEM_STAGE_OPEN, nowMs);
    } else {
        tx->stage = TOTEM_STAGE_HOVER;
        tx->dueMs = nowMs + static_cast<unsigned long long>(timing.swapDelayMs);
    }
}

struct TotemTickInput {
    unsigned long long nowMs;
    // The offhand stack is empty (unknown counts as empty: fail open).
    bool offhandEmpty;
    // PACKET settle: the local offhand now holds the class this transaction
    // placed (the server update has reached the client).
    bool swapReflected = false;
};

struct TotemPlan {
    TotemAction action;
    int slot;
    // The SWAP click completed the placement.
    bool completesPlacement;
    PendingClearSite clearSite;
    // Both modes leave the player input bindings alone.
    bool suppressKeys;
};

// Grim MultiActionsC (1.21.9+ / 26.3) rejects CLICK_WINDOW whenever the player
// is sprinting, sneaking, or carrying any moving input bit in PlayerInput.
inline bool InputBlocksContainerClick(bool sprinting, bool sneaking, bool movingInput)
{
    return sprinting || sneaking || movingInput;
}

// Only adjacent player ticks qualify. Failed observations, skipped ticks
// and movement cannot count as the first half of a later idle pair.
struct IdleTicks {
    long long last = -1;
    bool Observe(long long tick, bool idle) {
        const bool stable = idle && last >= 0 && tick == last + 1;
        last = idle ? tick : -1;
        return stable;
    }
};

// A pending utility swap must never win over Strict or a newly equipped totem.
inline bool CancelBeforeSwap(const TotemTx& tx, bool strict, bool hasTotem, bool idle)
{
    if (tx.stage != TOTEM_STAGE_OPEN && tx.stage != TOTEM_STAGE_SETTLE &&
        tx.stage != TOTEM_STAGE_HOVER) return false;
    return hasTotem || (strict && tx.desiredClass != OFFHAND_TOTEM) ||
        (!idle && tx.mode == TOTEM_MODE_PACKET);
}

// A world-state reset drops the transaction and samples, but an exact
// module-owned screen still needs its object identity for a later close retry.
// Only a full mapping/teardown reset may drop that global reference.
inline bool PreserveOwnedScreenAcrossWorldReset(bool haveOwnedScreen, bool fullTeardown)
{
    return haveOwnedScreen && !fullTeardown;
}

// One call per evaluated tick, exactly one action out.
//
// The swap is a single ContainerInput.SWAP click (button 40) on the source slot,
// so there is no cursor choreography: no pickup wait, no return click and no
// cursor state to read or restore.
inline TotemPlan PlanTotemStep(TotemTx* tx, const TotemTickInput& in)
{
    TotemPlan plan;
    plan.action = TOTEM_ACTION_NONE;
    plan.slot = -1;
    plan.completesPlacement = false;
    plan.clearSite = PENDING_CLEAR_COUNT;
    plan.suppressKeys = false;
    if (!tx || tx->stage == TOTEM_STAGE_IDLE) return plan;

    const bool legit = (tx->mode == TOTEM_MODE_LEGIT);

    // A smart-offhand placement only ever targets an EMPTY offhand, so an occupied
    // one means somebody else filled it while this transaction was opening the
    // screen. A totem placement is the exception the swap exists for: it may
    // displace what is there.
    if (tx->stage != TOTEM_STAGE_CLOSE && tx->stage != TOTEM_STAGE_PACKET_SETTLE &&
        !in.offhandEmpty && tx->desiredClass != OFFHAND_TOTEM) {
        plan.action = TOTEM_ACTION_ABORT;
        plan.clearSite = PENDING_CLEAR_OFFHAND_OCCUPIED;
        EnterTotemStage(tx, legit ? TOTEM_STAGE_CLOSE : TOTEM_STAGE_IDLE, in.nowMs);
        return plan;
    }

    switch (tx->stage) {
    case TOTEM_STAGE_OPEN:
        plan.action = TOTEM_ACTION_OPEN_SCREEN;
        EnterTotemStage(tx, TOTEM_STAGE_SETTLE, in.nowMs);
        return plan;

    case TOTEM_STAGE_SETTLE:
        if (in.nowMs < tx->dueMs) return plan;
        EnterTotemStage(tx, TOTEM_STAGE_HOVER, in.nowMs);
        return plan;

    case TOTEM_STAGE_HOVER:
        if (in.nowMs < tx->dueMs) return plan;
        plan.action = TOTEM_ACTION_CLICK;
        plan.slot = tx->fromSlot;
        plan.completesPlacement = true;
        if (legit) {
            EnterTotemStage(tx, TOTEM_STAGE_CLOSE, in.nowMs);
        } else {
            tx->stage = TOTEM_STAGE_PACKET_SETTLE;
            tx->dueMs = in.nowMs + kPacketSwapSettleMs;
        }
        return plan;

    case TOTEM_STAGE_PACKET_SETTLE:
        // Never send a second SWAP while the first may still be in flight: wait
        // for the local offhand to show the placed class, or for the bounded
        // settle window to expire. Finishing returns to IDLE without an action.
        if (!in.swapReflected && in.nowMs < tx->dueMs) return plan;
        tx->stage = TOTEM_STAGE_IDLE;
        tx->dueMs = in.nowMs;
        return plan;

    case TOTEM_STAGE_CLOSE:
        if (in.nowMs < tx->dueMs) return plan;
        plan.action = TOTEM_ACTION_CLOSE_SCREEN;
        tx->stage = TOTEM_STAGE_IDLE;
        tx->dueMs = in.nowMs;
        return plan;

    case TOTEM_STAGE_IDLE:
    default:
        return plan;
    }
}

// For the resolve/enable log line and for test failure messages.
inline const char* PendingClearSiteName(PendingClearSite site)
{
    switch (site) {
    case PENDING_CLEAR_GUI_CLOSED:       return "gui-closed";
    case PENDING_CLEAR_MENU_CHANGED:     return "menu-changed";
    case PENDING_CLEAR_OFFHAND_OCCUPIED: return "offhand-occupied";
    case PENDING_CLEAR_NOT_TRIGGERED:    return "not-triggered";
    case PENDING_CLEAR_INVALID_SLOT:     return "invalid-slot";
    case PENDING_CLEAR_NO_CLICK_MAPPING: return "no-click-mapping";
    case PENDING_CLEAR_MODULE_DISABLED:  return "module-disabled";
    case PENDING_CLEAR_CACHE_RESET:      return "cache-reset";
    case PENDING_CLEAR_MODE_SWITCH:      return "mode-switch";
    case PENDING_CLEAR_TX_ABORTED:       return "tx-aborted";
    case PENDING_CLEAR_COUNT:            return "do-not-clear";
    default:                             return "unknown";
    }
}

} // namespace autototem
