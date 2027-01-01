// modules/throw_pot.cpp
// Shared ThrowPot and AutoHeal implementation used by both native bridges.

#include "throw_pot.h"
#include "../json_config_reader.h"

#include <utility>
#include <string>

namespace lc {
namespace game {

namespace {

const DWORD kLogIntervalMs = 5000;

struct ModuleSpec {
    const char* name;
    const char* logKey;
    const char* statusId;
};

const ModuleSpec kThrowPotSpec = { "Throwpot", "throwpot-log", "throwpot" };
const ModuleSpec kAutoHealSpec = { "AutoHeal", "autoheal-log", "autoheal" };

void LogModule(BridgeContext& ctx, const ModuleSpec& spec, const char* message) {
    ctx.logRateLimited(spec.logKey,
        std::string(spec.name) + ": " + (message ? message : "unknown"),
        kLogIntervalMs);
}

bool IsContextEligible(const RuntimeFlags& flags, bool enabled) {
    return enabled && flags.mapped && flags.inWorld && !flags.screenOpen &&
           !flags.worldTransitionActive && flags.focused;
}

using detail::PotionTransaction;

bool MatchesWorld(GameView& view, const PotionTransaction& tx) {
    int world = 0;
    return view.readWorldIdentity(world) && world == tx.world;
}

bool SameWorld(GameView& view, const PotionTransaction& tx) {
    const RuntimeFlags flags = view.runtimeFlags();
    return flags.mapped && flags.inWorld && !flags.worldTransitionActive && MatchesWorld(view, tx);
}

bool RestoreSlot(GameView& view, const PotionTransaction& tx) {
    // A disconnect reset has no telemetry flags. Verify the live world directly.
    if (!tx.ownsHotbarSlot() || tx.targetSlot == tx.originalSlot ||
        !tx.current() || !MatchesWorld(view, tx) || view.selectedSlot() != tx.targetSlot) {
        return true;
    }
    return view.selectSlotField(tx.originalSlot);
}

void CleanupDisabled(BridgeContext& ctx, GameView& view, PotionTransaction& tx,
                     const ModuleSpec& spec) {
    if (tx.busy()) {
        if (!RestoreSlot(view, tx)) LogModule(ctx, spec, "slot restore failed");
        tx = PotionTransaction();
    }
    ctx.setModuleStatus(spec.statusId, "");
}

bool CheckLookDown(GameView& view, const char*& reason) {
    PlayerState player;
    if (!view.readPlayer(player) || !player.available || !player.rotationValid) {
        reason = "player look unavailable";
        return false;
    }
    if (!throwpot::IsLookingSteeplyDown(player.pitch) || player.pitch > 90.0f) {
        reason = "not looking down (75-90 deg)";
        return false;
    }
    return true;
}

bool ReadDeficit(GameView& view, bool requireLookDown, float& health, float& missing,
                 const char*& reason) {
    if (requireLookDown && !CheckLookDown(view, reason)) return false;
    float maximum = 0;
    if (!view.readHealth(health)) {
        reason = "health mapping unavailable";
        return false;
    }
    if (!view.readMaxHealth(maximum)) {
        reason = "max health mapping unavailable";
        return false;
    }
    if (!std::isfinite(health) || !std::isfinite(maximum) || health <= 0 ||
        maximum < health) {
        reason = "invalid health reading";
        return false;
    }
    missing = maximum - health;
    return true;
}

bool SelectHealingSplashSlot(GameView& view, int mode, float missing,
                             int& targetSlot, int& dose) {
    bool pots[autorod::kHotbarSlots] = {};
    int hp[autorod::kHotbarSlots] = {};
    for (int slot = 0; slot < autorod::kHotbarSlots; ++slot) {
        ItemStackInfo info;
        if (!view.readHotbarSlot(slot, info) || info.empty || !info.healingSplashPotion) continue;
        pots[slot] = true;
        if (info.count > 0) hp[slot] = info.instantHealHp;
    }
    targetSlot = mode == throwpot::Single ? throwpot::SelectPotSlot(pots)
                                          : throwpot::SelectDose(hp, missing, mode);
    if (targetSlot == autorod::kInvalidSlot) return false;
    dose = hp[targetSlot];
    return true;
}

bool SelectSlot(GameView& view, PotionTransaction& tx, int slot, int dose, int tick) {
    if (!tx.current() || !SameWorld(view, tx) || view.selectedSlot() != tx.targetSlot) return false;
    if (slot != tx.targetSlot && !view.selectSlotField(slot)) return false;
    tx.phase = PotionTransaction::Selected;
    tx.targetSlot = slot;
    tx.dose = dose;
    tx.phaseStartTick = tick;
    return true;
}

bool BeginTransaction(BridgeContext& ctx, GameView& view, PotionTransaction& tx, Owner owner,
                      int originalSlot, int tick, DWORD nowMs, const ModuleSpec& spec,
                      const lc::SharedConfig& cfg) {
    PotionTransaction next;
    if (!view.readWorldIdentity(next.world)) {
        ctx.setModuleStatus(spec.statusId, "Missing world identity mapping");
        return false;
    }
    if (owner == Owner::ThrowPot) {
        next.mode = cfg.throwpotMode;
        if (next.mode != throwpot::Single) {
            next.remaining = lc::ClampInt(cfg.throwpotMaxThrows, 1, 9);
            next.interval = lc::ClampInt(cfg.throwpotIntervalTicks, throwpot::kMinimumIntervalTicks, 10);
        }
    }
    next.requireLookDown = (owner == Owner::AutoHeal) ? true : cfg.throwpotRequireLookDown;
    if (next.requireLookDown) {
        const char* reason = nullptr;
        if (!CheckLookDown(view, reason)) {
            if (owner == Owner::ThrowPot) LogModule(ctx, spec, reason);
            return false;
        }
    }
    float hp = 0, missing = 0;
    if (next.mode != throwpot::Single) {
        const char* reason = nullptr;
        if (!ReadDeficit(view, false, hp, missing, reason)) {
            if (owner == Owner::ThrowPot) LogModule(ctx, spec, reason);
            return false;
        }
        if (missing <= 0) {
            if (owner == Owner::ThrowPot) LogModule(ctx, spec, "already at full health");
            return false;
        }
    }
    int slot = -1, dose = 0;
    if (!SelectHealingSplashSlot(view, next.mode, missing, slot, dose)) {
        if (owner == Owner::ThrowPot) LogModule(ctx, spec, "no suitable healing splash in hotbar");
        return false;
    }
    if (ctx.ownership().ownerOf(Resource::Hotbar) != Owner::None ||
        ctx.ownership().ownerOf(Resource::UseItem) != Owner::None) {
        if (owner == Owner::ThrowPot) LogModule(ctx, spec, "hotbar or use resource busy");
        return false;
    }
    next.hotbar = ctx.ownership().acquireLease(Resource::Hotbar, owner);
    next.use = ctx.ownership().acquireLease(Resource::UseItem, owner);
    next.originalSlot = next.targetSlot = originalSlot;
    next.startedAtMs = nowMs;
    if (!SelectSlot(view, next, slot, dose, tick)) {
        LogModule(ctx, spec, "target selection failed");
        return false;
    }
    tx = std::move(next);
    return true;
}

// Recheck the live stack and health immediately before each input, including
// the first one. A changed item or failed click never arms another throw.
bool ThrowSelected(GameView& view, PotionTransaction& tx, int tick, const char*& reason) {
    ItemStackInfo current;
    if (!view.readHotbarSlot(tx.targetSlot, current) || current.empty ||
        !current.healingSplashPotion || current.instantHealHp != tx.dose) {
        reason = "target slot changed before throw";
        return false;
    }
    if (tx.requireLookDown && !CheckLookDown(view, reason)) return false;
    if (tx.mode != throwpot::Single) {
        float missing = 0;
        if (current.count <= 0) {
            reason = "target potion stack empty";
            return false;
        }
        if (!ReadDeficit(view, false, tx.healthBefore, missing, reason)) return false;
        if (missing <= 0 || (tx.mode == throwpot::Efficient && tx.dose > missing)) {
            reason = "not enough missing health before throw";
            return false;
        }
    }
    if (!tx.current() || !SameWorld(view, tx) || view.selectedSlot() != tx.targetSlot) {
        reason = "lost slot or world ownership before throw";
        return false;
    }
    if (!view.rightClickInput()) {
        reason = "right-click input failed";
        return false;
    }
    tx.countBefore = current.count;
    --tx.remaining;
    tx.phase = PotionTransaction::Used;
    tx.phaseStartTick = tick;
    return true;
}

// Wait for both inventory consumption and a health gain. A click alone is
// insufficient evidence, and a delayed or missed splash must not drain a bar.
void TryNextPotion(GameView& view, PotionTransaction& tx, int tick) {
    float health = 0, missing = 0;
    const char* reason = nullptr;
    ItemStackInfo after;
    if (!ReadDeficit(view, tx.requireLookDown, health, missing, reason) || missing <= 0 ||
        !view.readHotbarSlot(tx.targetSlot, after)) {
        tx.remaining = 0;
        return;
    }
    const bool consumed = tx.countBefore == 1 ? after.empty :
        !after.empty && after.instantHealHp == tx.dose && after.count == tx.countBefore - 1;
    const bool unchanged = !after.empty && after.instantHealHp == tx.dose &&
        after.count == tx.countBefore;
    if ((!consumed && !unchanged) ||
        throwpot::HasElapsedTicks(tick, tx.phaseStartTick, throwpot::kConfirmationTicks + 1)) {
        tx.remaining = 0;
        return;
    }
    if (!consumed || health <= tx.healthBefore) {
        if (throwpot::HasElapsedTicks(tick, tx.phaseStartTick, throwpot::kConfirmationTicks))
            tx.remaining = 0;
        return;
    }
    int slot = -1, dose = 0;
    if (!SelectHealingSplashSlot(view, tx.mode, missing, slot, dose) ||
        !SelectSlot(view, tx, slot, dose, tick)) tx.remaining = 0;
}

void ProcessTransaction(BridgeContext& ctx, GameView& view, PotionTransaction& tx,
                        const ModuleSpec& spec, DWORD timeoutMs, bool busyGate) {
    const bool timedOut = GetTickCount() - tx.startedAtMs >= timeoutMs;
    const RuntimeFlags flags = view.runtimeFlags();
    if (!tx.current() || !flags.inWorld || !flags.mapped || flags.worldTransitionActive) {
        tx = PotionTransaction();
        return;
    }
    int tick = 0;
    const bool known = view.readPlayerTick(tick);
    if (known && (tick < tx.phaseStartTick || tick < tx.lastObservation)) {
        tx = PotionTransaction();
        return;
    }
    if (tx.phase == PotionTransaction::Restoring) {
        if (timedOut || (known && throwpot::HasElapsedTicks(
                tick, tx.phaseStartTick, autorod::kRestoreSettleTicks))) tx = PotionTransaction();
        return;
    }
    if (view.selectedSlot() != tx.targetSlot) {
        tx = PotionTransaction();
        return;
    }
    if (!known || timedOut || busyGate || !IsContextEligible(flags, true))
        tx.phase = PotionTransaction::Aborting;
    if (tx.phase != PotionTransaction::Aborting) {
        if (tick == tx.lastObservation) return;
        tx.lastObservation = tick;
        if (tx.phase == PotionTransaction::Selected) {
            if (!throwpot::HasElapsedTicks(tick, tx.phaseStartTick, autorod::kSelectToUseTicks)) return;
            const char* abortReason = nullptr;
            if (ThrowSelected(view, tx, tick, abortReason)) return;
            if (abortReason) LogModule(ctx, spec, abortReason);
            tx.phase = PotionTransaction::Aborting;
        } else {
            if (tx.remaining > 0) {
                if (!throwpot::HasElapsedTicks(tick, tx.phaseStartTick,
                        tx.interval - autorod::kSelectToUseTicks)) return;
                TryNextPotion(view, tx, tick);
                if (tx.remaining > 0) return;
            }
            if (!throwpot::HasElapsedTicks(tick, tx.phaseStartTick, throwpot::kUseToRestoreTicks)) return;
        }
    }
    if (RestoreSlot(view, tx)) {
        tx.phase = PotionTransaction::Restoring;
        tx.phaseStartTick = tick;
    } else {
        tx.phase = PotionTransaction::Aborting;
        LogModule(ctx, spec, "restore slot failed");
    }
    if (timedOut || !known) tx = PotionTransaction();
}

} // namespace

ThrowPotModule::ThrowPotModule(DWORD transactionTimeoutMs)
    : mutex_(), requestPending_(false), transaction_(),
      timeoutMs_(transactionTimeoutMs), statusWasEnabled_(false) {}

bool ThrowPotModule::request() {
    LockGuard lock(mutex_);
    if (transaction_.busy()) {
        // A press while a throw is already running is dropped, never queued.
        return false;
    }
    if (requestPending_) return false;
    requestPending_ = true;
    return true;
}

bool ThrowPotModule::requestThrow() {
    return request();
}

void ThrowPotModule::clearRequest() {
    LockGuard lock(mutex_);
    requestPending_ = false;
}

void ThrowPotModule::cancel() {
    LockGuard lock(mutex_);
    requestPending_ = false;
    if (transaction_.ownsHotbarSlot()) transaction_.phase = PotionTransaction::Aborting;
}

bool ThrowPotModule::requestPending() const {
    LockGuard lock(mutex_);
    return requestPending_;
}

bool ThrowPotModule::busy() const {
    LockGuard lock(mutex_);
    return transaction_.busy() || requestPending_;
}

bool ThrowPotModule::ownsHotbarSlot() const {
    LockGuard lock(mutex_);
    return transaction_.ownsHotbarSlot();
}

void ThrowPotModule::reset(BridgeContext& ctx, GameView& view) {
    LockGuard lock(mutex_);
    requestPending_ = false;
    CleanupDisabled(ctx, view, transaction_, kThrowPotSpec);
    statusWasEnabled_ = false;
}

void ThrowPotModule::clearState(BridgeContext& ctx) {
    LockGuard lock(mutex_);
    requestPending_ = false;
    transaction_ = PotionTransaction();
    statusWasEnabled_ = false;
    ctx.setModuleStatus(kThrowPotSpec.statusId, "");
}

void ThrowPotModule::tick(BridgeContext& ctx, GameView& view,
                          const lc::SharedConfig& cfg, bool busyGate) {
    LockGuard lock(mutex_);

    if (!cfg.throwpotEnabled) {
        requestPending_ = false;
        statusWasEnabled_ = false;
        CleanupDisabled(ctx, view, transaction_, kThrowPotSpec);
        return;
    }
    if (!statusWasEnabled_) {
        ctx.setModuleStatus(kThrowPotSpec.statusId, "");
        statusWasEnabled_ = true;
    }

    if (transaction_.busy()) {
        // Drop a press that arrived while this throw was already in flight.
        requestPending_ = false;
        ProcessTransaction(ctx, view, transaction_, kThrowPotSpec, timeoutMs_, busyGate);
        return;
    }

    const bool requested = requestPending_;
    requestPending_ = false;
    if (!requested) return;

    // A one-shot press is consumed even when ineligible; it never replays later.
    const RuntimeFlags flags = view.runtimeFlags();
    if (!IsContextEligible(flags, true)) {
        LogModule(ctx, kThrowPotSpec, "press ignored while ineligible");
        return;
    }
    if (busyGate) {
        LogModule(ctx, kThrowPotSpec, "press ignored while another module is busy");
        return;
    }

    const Owner hotbarOwner = ctx.ownership().ownerOf(Resource::Hotbar);
    if (hotbarOwner != Owner::None && hotbarOwner != Owner::ThrowPot) {
        LogModule(ctx, kThrowPotSpec, "press ignored while hotbar is owned");
        return;
    }

    int selectedTick = 0;
    if (!view.readPlayerTick(selectedTick)) {
        LogModule(ctx, kThrowPotSpec, "Entity tick mapping unavailable");
        ctx.setModuleStatus(kThrowPotSpec.statusId, "Missing entity tick mapping");
        return;
    }
    ctx.setModuleStatus(kThrowPotSpec.statusId, "");

    const int originalSlot = view.selectedSlot();
    if (originalSlot < 0 || originalSlot >= autorod::kHotbarSlots) {
        LogModule(ctx, kThrowPotSpec, "inventory selected slot unavailable");
        return;
    }

    const DWORD nowMs = GetTickCount();
    BeginTransaction(ctx, view, transaction_, Owner::ThrowPot, originalSlot,
                     selectedTick, nowMs, kThrowPotSpec, cfg);
}

AutoHealModule::AutoHealModule(DWORD transactionTimeoutMs)
    : mutex_(), transaction_(), lastHealMs_(0),
      timeoutMs_(transactionTimeoutMs) {}

bool AutoHealModule::busy() const {
    LockGuard lock(mutex_);
    return transaction_.busy();
}

bool AutoHealModule::ownsHotbarSlot() const {
    LockGuard lock(mutex_);
    return transaction_.ownsHotbarSlot();
}

void AutoHealModule::reset(BridgeContext& ctx, GameView& view) {
    LockGuard lock(mutex_);
    CleanupDisabled(ctx, view, transaction_, kAutoHealSpec);
    lastHealMs_ = 0;
}

void AutoHealModule::clearState(BridgeContext& ctx) {
    LockGuard lock(mutex_);
    transaction_ = PotionTransaction();
    lastHealMs_ = 0;
    ctx.setModuleStatus(kAutoHealSpec.statusId, "");
}

void AutoHealModule::tick(BridgeContext& ctx, GameView& view,
                          const lc::SharedConfig& cfg, bool busyGate) {
    LockGuard lock(mutex_);

    if (!cfg.autoHealEnabled) {
        CleanupDisabled(ctx, view, transaction_, kAutoHealSpec);
        return;
    }
    ctx.setModuleStatus(kAutoHealSpec.statusId, "");

    if (transaction_.busy()) {
        ProcessTransaction(ctx, view, transaction_, kAutoHealSpec, timeoutMs_, busyGate);
        return;
    }

    const RuntimeFlags flags = view.runtimeFlags();
    if (!IsContextEligible(flags, true) || busyGate) return;

    const Owner hotbarOwner = ctx.ownership().ownerOf(Resource::Hotbar);
    if (hotbarOwner != Owner::None && hotbarOwner != Owner::AutoHeal) return;

    const DWORD nowMs = GetTickCount();
    const DWORD delayMs = cfg.autoHealDelayMs > 0
        ? static_cast<DWORD>(cfg.autoHealDelayMs) : 0;
    if (nowMs - lastHealMs_ < delayMs) return;

    // Only heal while already looking steeply down so the splash lands at the
    // player's feet, never toward an opponent. No silent rotation is applied.
    PlayerState player;
    if (!view.readPlayer(player) || !player.available ||
        !throwpot::IsLookingSteeplyDown(player.pitch)) {
        return;
    }

    float health = 0.0f;
    if (!view.readHealth(health)) {
        LogModule(ctx, kAutoHealSpec, "health mapping unavailable");
        ctx.setModuleStatus(kAutoHealSpec.statusId, "Missing health mapping");
        return;
    }
    ctx.setModuleStatus(kAutoHealSpec.statusId, "");
    if (!(health > 0.0f) || health > static_cast<float>(cfg.autoHealHealth)) {
        return;
    }

    int selectedTick = 0;
    if (!view.readPlayerTick(selectedTick)) {
        LogModule(ctx, kAutoHealSpec, "Entity tick mapping unavailable");
        ctx.setModuleStatus(kAutoHealSpec.statusId, "Missing entity tick mapping");
        return;
    }

    const int originalSlot = view.selectedSlot();
    if (originalSlot < 0 || originalSlot >= autorod::kHotbarSlots) {
        LogModule(ctx, kAutoHealSpec, "inventory selected slot unavailable");
        return;
    }

    if (!BeginTransaction(ctx, view, transaction_, Owner::AutoHeal,
                          originalSlot, selectedTick, nowMs,
                          kAutoHealSpec, cfg)) {
        return;
    }
    lastHealMs_ = nowMs;
}

} // namespace game
} // namespace lc
