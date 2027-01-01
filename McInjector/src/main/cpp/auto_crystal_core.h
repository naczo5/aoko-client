#pragma once

#include "rotation_math.h"

#include <algorithm>
#include <cmath>
#include <cstddef>

// Pure decision logic shared by the modern bridge and the g++ harness in
// McInjector/tests. No JNI, no game types: the bridge resolves positions,
// health and defence values and this header decides.
//
// Damage model, verified against the 1.21.11 bytecode (see the module page for
// the citations):
//   * exposure comes from the game: `ExplosionImpl.calculateReceivedDamage(Vec3d,
//     Entity)` (class_9892 method_61731, `getSeenPercent` in 26.x) steps the
//     entity's box with spacing 1/(2*size+1) per axis, so floor(2*size+1)+1
//     samples per axis — 3x5x3 = 45 for a player box, more for a larger entity —
//     raycasts each sample and returns hits/samples, a 0..1 fraction. It is not
//     damage.
//   * `ExplosionDamage` is vanilla's impact formula from
//     `ExplosionBehavior.calculateDamage`: f = power * 2 (12 for a crystal),
//     impact = (1 - distance/f) * exposure,
//     damage = ((impact^2 + impact) / 2) * 7 * f + 1. Vanilla returns a float
//     from a double expression and does not truncate; Meteor casts to int, and
//     this module follows vanilla.
//   * `MitigateDamage` applies `CombatRules.getDamageAfterAbsorb` with a null
//     weapon stack (the client case, so no enchantment effectiveness term) and
//     then `LivingEntity.getDamageAfterMagicAbsorb`: Resistance, then
//     `CombatRules.getDamageAfterMagicAbsorb(amount, protection)` for the
//     armour-enchantment EPF (Protection adds 1/level to all damage, Blast
//     Protection adds 2/level to explosions), clamped to 0..20.
//   Not modelled: player-attacker difficulty scaling, which only removes
//   further damage, so every estimate is an upper bound.

namespace autocrystal {

struct Settings {
    double minDamage = 6.0;
    double maxSelfDamage = 6.0;
    double placeRange = 4.5;
    double breakRange = 4.5;
    bool antiSuicide = true;
    bool facePlace = false;
    bool sequential = false;
    // Server-side rotation towards every crystal broken and every point placed on.
    bool rotate = true;
    // Meteor's `yaw-steps` default and range (CrystalAura.java:137-144): 180
    // degrees per tick, clamped to 1..180 by the config layer.
    double maxRotationDegrees = 180.0;
    // Place an obsidian support block when the chosen cell has none. On by
    // default here: Meteor's `support` starts Disabled because its users build on
    // pre-placed obsidian, while this module is meant to work from a bare crystal
    // and an obsidian stack.
    bool obsidianBase = true;
};

// Meteor CrystalAura's `face-place-health` default; not a setting here.
const double FACE_PLACE_HEALTH = 8.0;
// Meteor clamps the target minimum to this while face placing.
const double FACE_PLACE_MIN_DAMAGE = 1.5;

struct Position { double x, y, z; };
struct BlockPosition { int x, y, z; };

// A selected placement only. The worker bounds its lifetime even when
// the game stops ticking during a slot change.
struct PlacementPreview {
    BlockPosition base;
    bool blockFirst;
    unsigned long long expiresMs;

    Position ClickPoint() const {
        return Position{base.x + 0.5, base.y + (blockFirst ? 0.0 : 1.0), base.z + 0.5};
    }

    bool Visible(unsigned long long nowMs) const { return nowMs < expiresMs; }
};

// What the block under a placement cell is. `SUPPORT_AIR` means the cell itself
// is air with something solid under it: a crystal can only go there after an
// obsidian support block, which is the `obsidianBase` setting.
enum BaseSupport { SUPPORT_NONE = 0, SUPPORT_OBSIDIAN = 1, SUPPORT_BEDROCK = 2, SUPPORT_AIR = 3 };

inline double Clamp(double value, double low, double high)
{
    return value < low ? low : (value > high ? high : value);
}

inline double DistanceSquared(const Position& a, const Position& b)
{
    const double x = a.x - b.x, y = a.y - b.y, z = a.z - b.z;
    return x * x + y * y + z * z;
}

// ---------------------------------------------------------------------------
// Server-side rotation
// ---------------------------------------------------------------------------
// Angle math only: the bridge owns the packet. Angles follow the game's own
// convention (`Entity.getYaw`/`getPitch`): yaw grows clockwise from -Z and pitch
// is positive downwards, both in degrees.

const double DEGREES_PER_RADIAN = 57.29577951308232;

struct Angles {
    double yaw;
    double pitch;
    Angles() : yaw(0.0), pitch(0.0) {}
    Angles(double yawDegrees, double pitchDegrees) : yaw(yawDegrees), pitch(pitchDegrees) {}
};


inline double WrapDegrees(double angle)
{
    angle = std::fmod(angle + 180.0, 360.0);
    if (angle < 0.0) angle += 360.0;
    return angle - 180.0;
}

// Shortest signed difference a - b, in (-180, 180].
inline double AngleDifference(double a, double b)
{
    return WrapDegrees(a - b);
}

// The look the game would compute from `eyes` towards `point`.
inline Angles AnglesTo(const Position& eyes, const Position& point)
{
    const double dx = point.x - eyes.x, dy = point.y - eyes.y, dz = point.z - eyes.z;
    const double horizontal = std::sqrt(dx * dx + dz * dz);
    Angles out;
    out.yaw = WrapDegrees(std::atan2(dz, dx) * DEGREES_PER_RADIAN - 90.0);
    out.pitch = WrapDegrees(-std::atan2(dy, horizontal) * DEGREES_PER_RADIAN);
    return out;
}

inline bool PlacementHitAligned(const Position& eyes, const Position& hit, const Angles& look,
                                double reach, double tolerance)
{
    const Angles ray = AnglesTo(eyes, hit);
    return DistanceSquared(eyes, hit) <= reach * reach + 1e-6 &&
        std::fabs(AngleDifference(ray.yaw, look.yaw)) <= tolerance &&
        std::fabs(ray.pitch - look.pitch) <= tolerance;
}

// Trace the delivered look, including any residual error from the turn cap.
inline Position RayEnd(const Position& eyes, const Angles& look, double reach)
{
    const double yaw = look.yaw / DEGREES_PER_RADIAN;
    const double pitch = look.pitch / DEGREES_PER_RADIAN;
    const double horizontal = reach * std::cos(pitch);
    return Position{eyes.x - horizontal * std::sin(yaw), eyes.y - reach * std::sin(pitch),
                    eyes.z + horizontal * std::cos(yaw)};
}

// Slab intersection with the live entity bounds, limited to interaction reach.
inline bool HitsBox(const Position& eyes, const Angles& look, double reach, const double b[6])
{
    const Position end = RayEnd(eyes, look, reach);
    const double start[] = {eyes.x, eyes.y, eyes.z};
    const double delta[] = {end.x - eyes.x, end.y - eyes.y, end.z - eyes.z};
    double nearT = 0.0, farT = 1.0;
    for (int i = 0; i < 3; ++i) {
        if (!std::isfinite(delta[i]) || !(b[i] < b[i+3])) return false;
        if (std::fabs(delta[i]) < 1e-9) {
            if (start[i] < b[i] || start[i] > b[i+3]) return false;
            continue;
        }
        const double a = (b[i] - start[i]) / delta[i], z = (b[i+3] - start[i]) / delta[i];
        nearT = std::max(nearT, std::min(a, z));
        farT = std::min(farT, std::max(a, z));
        if (nearT > farT) return false;
    }
    return true;
}

// Unit-cube slab intersection fallback complementing the worker's ClipContext
// outline raycast. Rejects rays starting inside the cube (hitAxis < 0) and
// breaks exact entry-plane ties toward the requested face normal when given.
inline bool HitsBlockFace(const Position& eyes, const Angles& look, double reach,
                          const BlockPosition& block, bool hasFaceNormal,
                          int faceNx, int faceNy, int faceNz)
{
    const Position end = RayEnd(eyes, look, reach);
    const double start[] = {eyes.x, eyes.y, eyes.z};
    const double delta[] = {end.x - eyes.x, end.y - eyes.y, end.z - eyes.z};
    const double lo[] = {static_cast<double>(block.x), static_cast<double>(block.y),
                         static_cast<double>(block.z)};
    const double hi[] = {lo[0] + 1.0, lo[1] + 1.0, lo[2] + 1.0};
    const int n[] = {faceNx, faceNy, faceNz};
    auto matchesNormal = [&](int axis, int sign) {
        return axis >= 0 && axis < 3 && n[axis] == sign &&
            n[(axis + 1) % 3] == 0 && n[(axis + 2) % 3] == 0;
    };
    double nearT = 0.0, farT = 1.0;
    int hitAxis = -1;
    int hitSign = 0;
    for (int i = 0; i < 3; ++i) {
        if (!std::isfinite(delta[i])) return false;
        if (std::fabs(delta[i]) < 1e-9) {
            if (start[i] < lo[i] || start[i] > hi[i]) return false;
            continue;
        }
        const double t0 = (lo[i] - start[i]) / delta[i];
        const double t1 = (hi[i] - start[i]) / delta[i];
        const double entryT = t0 < t1 ? t0 : t1;
        const double exitT = t0 < t1 ? t1 : t0;
        const int entrySign = t0 < t1 ? -1 : 1;
        if (entryT > nearT + 1e-9) {
            nearT = entryT;
            hitAxis = i;
            hitSign = entrySign;
        } else if (std::fabs(entryT - nearT) <= 1e-9 && entryT > 0.0) {
            if (hitAxis < 0 || (hasFaceNormal && matchesNormal(i, entrySign))) {
                nearT = entryT > nearT ? entryT : nearT;
                hitAxis = i;
                hitSign = entrySign;
            }
        }
        if (exitT < farT) farT = exitT;
        if (nearT > farT) return false;
    }
    if (hitAxis < 0) return false;
    if (!hasFaceNormal) return true;
    return matchesNormal(hitAxis, hitSign);
}

// One degree: an action needs the commanded angles this close to the target.
const double ROTATION_TOLERANCE_DEGREES = 1.0;
// A target that cannot be reached within this many passes is abandoned instead of
// keeping the module rotating forever: 40 passes is two seconds at 20 tps, and at
// the default 180 degree cap this never triggers.
const int ROTATION_MAX_STEPPING_PASSES = 40;
// How long a target stays abandoned, so a low cap on a moving target cannot turn
// into a per-pass retry loop.
const int ROTATION_COOLDOWN_PASSES = 20;

struct RotationState {
    bool active = false;   // a target is being tracked
    bool valid = false;    // `current` holds a known commanded angle
    Angles current;        // what the last pass commanded
    Angles target;         // the target this pass stepped towards
    long long settledTick = -1;
    // The delivery counter when the final angle was first commanded. The action is
    // only allowed after the backend has applied at least one packet since then.
    long long settledSequence = 0;
    int passes = 0;        // passes spent on the current anchor
    int unactedPasses = 0; // consecutive re-anchored passes without acting
    long long cooldownUntilTick = -1;
    void Reset()
    {
        active = false;
        valid = false;
        current = Angles();
        target = Angles();
        settledTick = -1;
        settledSequence = 0;
        passes = 0;
        unactedPasses = 0;
    }
    // Also forgets the cooldown: world change, module disable, cache reset.
    void ResetAll()
    {
        Reset();
        cooldownUntilTick = -1;
    }
};

struct RotationStep {
    // `apply` is false when there is nothing to command: the deadline already gave
    // up, or the target is in its cooldown. The caller must release its claim
    // instead of writing `angles` (a default step carries {0, 0}, which would pin
    // the server-side look north).
    bool apply = false;    // write `angles` for this pass
    bool settled = false;  // within tolerance right now
    // Safe to act: settled, and the backend carried the final angle *after* it was
    // commanded. The delivery is consumed when `act` is set, so one stamped frame
    // cannot authorize two actions.
    bool act = false;
    bool abandoned = false; // the deadline passed; drop this target
    Angles angles;
};

// One pass of a speed-capped rotation. Yaw and pitch advance together, each by
// at most `maxDegreesPerTick`; the cap is this module's, the setting name, default
// and range are Meteor's (Meteor caps yaw only and sets pitch straight to the
// target, CrystalAura.java:1078-1096).
//
// `act` is only true once `appliedSequence` — the backend's count of packets that
// actually carried an auxiliary angle — has advanced past the value it had when
// the final angle was commanded, and that delivery is consumed by the action. A
// command alone proves nothing: vanilla sends nothing for a stationary player, and
// a packet already in flight carries the older angle. The caller therefore has to
// keep the claim armed on the settling pass (`apply && !act`) so the next frame
// can deliver the angle, and only then act on the following pass.
//
// The state survives an action on purpose. `current` is the module's last
// commanded angle, so a second target steps from there at the same per-pass cap
// instead of snapping, and the cap keeps throttling across targets.
inline RotationStep StepRotation(RotationState& state, const Angles& desired,
                                 double maxDegreesPerTick, double toleranceDegrees,
                                 long long tick, long long appliedSequence)
{
    RotationStep step;
    if (tick < state.cooldownUntilTick) return step;
    const double tolerance = toleranceDegrees < 0.0 ? 0.0 : toleranceDegrees;
    const double cap = maxDegreesPerTick < 1.0 ? 1.0 : (maxDegreesPerTick > 180.0 ? 180.0 : maxDegreesPerTick);
    const bool moved = !state.active || !state.valid ||
        std::fabs(AngleDifference(desired.yaw, state.target.yaw)) > tolerance ||
        std::fabs(desired.pitch - state.target.pitch) > tolerance;
    if (moved) {
        state.active = true;
        state.target = desired;
        state.settledTick = -1;
        // `passes` deliberately survives a re-anchor: a target that keeps moving
        // is exactly the case the deadline exists for.
    }
    if (!state.valid) {
        // No commanded angle known yet (first pass after enabling): start at the
        // target. The bridge seeds nothing else, so this costs one pass, and the
        // cap governs every later target.
        state.current = desired;
        state.valid = true;
    } else {
        rotation::Step(state.current.yaw, state.current.pitch, desired.yaw, desired.pitch, cap, cap);
    }
    const bool settled = std::fabs(AngleDifference(desired.yaw, state.current.yaw)) <= tolerance &&
        std::fabs(desired.pitch - state.current.pitch) <= tolerance;
    if (settled) {
        state.passes = 0;
        if (state.settledTick < 0) {
            state.settledTick = tick;
            state.settledSequence = appliedSequence;
        }
    } else {
        state.settledTick = -1;
        if (++state.passes > ROTATION_MAX_STEPPING_PASSES) {
            // Unreachable at the configured cap (or the cap is too low for a target
            // that keeps moving): give up instead of rotating forever.
            state.Reset();
            state.cooldownUntilTick = tick + ROTATION_COOLDOWN_PASSES;
            step.abandoned = true;
            return step;
        }
    }
    step.apply = true;
    step.settled = settled;
    step.act = settled && tick > state.settledTick && appliedSequence > state.settledSequence;
    if (step.act) {
        // Consume the delivery: the next action needs a packet that carried the
        // angle after this one, so a counter value cannot authorize two actions.
        state.settledSequence = appliedSequence;
        state.unactedPasses = 0;
    } else if (moved && settled && ++state.unactedPasses > ROTATION_MAX_STEPPING_PASSES) {
        // A drifting target at a 180-degree cap snaps to `settled` every tick
        // without ever advancing `tick > settledTick`; abandon instead of
        // holding the look claim indefinitely.
        state.Reset();
        state.cooldownUntilTick = tick + ROTATION_COOLDOWN_PASSES;
        step.apply = false;
        step.settled = false;
        step.abandoned = true;
        return step;
    }
    step.angles = state.current;
    return step;
}

// Drops the tracked target: the crystal vanished, the cell stopped being
// reachable, or the module stopped wanting to act. The cooldown is kept.
inline void AbandonRotation(RotationState& state)
{
    state.Reset();
}

// Vanilla's `ExplosionBehavior.calculateDamage` for a generic explosion power:
// f = power * 2 (12 for a crystal, 10 for a respawn anchor). `exposure` is the
// game's 0..1 seen-percent. No truncation: the game returns the float of the
// full double expression, so this must not floor either or the estimate stops
// being an upper bound.
inline double ExplosionDamageWithPower(double distance, double exposure, double power)
{
    const double f = power * 2.0;
    if (!(distance >= 0.0) || distance > f) return 0.0;
    const double impact = (1.0 - distance / f) * Clamp(exposure, 0.0, 1.0);
    return ((impact * impact + impact) / 2.0) * 7.0 * f + 1.0;
}

// Vanilla's `ExplosionBehavior.calculateDamage` for a crystal: power 6, so
// f = power * 2 = 12.
inline double ExplosionDamage(double distance, double exposure)
{
    return ExplosionDamageWithPower(distance, exposure, 6.0);
}

// Armour, armour toughness, Resistance and enchantment protection as the game
// holds them for one entity.
struct Defense {
    int armor = 0;
    double toughness = 0.0;
    // -1 means "no Resistance effect"; 0 is Resistance I.
    int resistanceAmplifier = -1;
    // Enchantment protection points (EPF) from the four armour slots.
    int enchantmentProtection = 0;
};

// CombatRules.getDamageAfterAbsorb(amount, armor, toughness), then
// LivingEntity.getDamageAfterMagicAbsorb's Resistance and EPF reductions.
// Vanilla floors neither, and the caller compares the double it returns.
inline double MitigateDamage(double raw, const Defense& defense)
{
    double amount = raw;
    if (amount <= 0.0) return 0.0;
    const double factor = 2.0 + defense.toughness / 4.0;
    const double kept = Clamp(defense.armor - amount / factor,
                              defense.armor * 0.2, 20.0);
    amount *= 1.0 - kept / 25.0;
    if (defense.resistanceAmplifier >= 0) {
        const double scale = (25.0 - (defense.resistanceAmplifier + 1) * 5.0) / 25.0;
        amount *= std::max(0.0, scale);
    }
    const double protection = Clamp(static_cast<double>(defense.enchantmentProtection), 0.0, 20.0);
    amount *= 1.0 - protection / 25.0;
    return amount;
}

// One actor: the player or the target. `health` already includes absorption,
// which is how vanilla applies both gates.
struct Actor {
    Position feet;
    Position eyes;
    Defense defense;
    double health = 0.0;
};

struct Candidate {
    Position explosion;   // where the crystal sits (or would sit)
    Position reachPoint;  // the point the reach gate measures to
    BlockPosition base;   // support block for a placement
    long long entityId;   // index into the bridge's crystal list; 0 for bases
    bool occupied;        // vanilla's placement-space query found an entity
    // The game's seen-percent for this explosion position, 0..1, one per actor.
    // 1.0 is the worst case: total exposure. The bridge fills these from the
    // game; the default is what the upper-bound prefilter and the tests use.
    double exposureSelf;
    double exposureTarget;
    // What the block under the crystal cell is. Only placement candidates care.
    BaseSupport support;
};

inline Candidate MakeCandidate(const Position& explosion, const Position& reachPoint,
                               const BlockPosition& base, long long entityId)
{
    Candidate candidate;
    candidate.explosion = explosion;
    candidate.reachPoint = reachPoint;
    candidate.base = base;
    candidate.entityId = entityId;
    candidate.occupied = false;
    candidate.exposureSelf = 1.0;
    candidate.exposureTarget = 1.0;
    // Placement candidates default to a cell that needs no support block, which
    // is the case that costs nothing and the one the tests assert by default.
    candidate.support = SUPPORT_OBSIDIAN;
    return candidate;
}

// Called with the world's answer for the block under a placement cell.
inline void SetSupport(Candidate& candidate, BaseSupport support)
{
    candidate.support = support;
}

// Called when the world's placement-space query finds an entity.
inline void RecordOccupant(Candidate& candidate)
{
    candidate.occupied = true;
}

inline double SelfDamage(const Candidate& candidate, const Actor& self)
{
    return MitigateDamage(
        ExplosionDamage(std::sqrt(DistanceSquared(self.feet, candidate.explosion)),
                        candidate.exposureSelf),
        self.defense);
}

inline double TargetDamage(const Candidate& candidate, const Actor& target)
{
    return MitigateDamage(
        ExplosionDamage(std::sqrt(DistanceSquared(target.feet, candidate.explosion)),
                        candidate.exposureTarget),
        target.defense);
}

// Meteor lowers the target minimum while the target is under its health
// threshold (CrystalAura.java:256-294, 803-804, 1104-1113). CrystalAura also
// force-places on low armour durability or a missing piece; that needs item
// stacks the bridge does not read here, so only the health rule is modelled.
inline double MinimumDamage(const Settings& settings, const Actor& target)
{
    if (!settings.facePlace) return settings.minDamage;
    if (target.health <= 0.0 || target.health > FACE_PLACE_HEALTH) return settings.minDamage;
    return std::min(settings.minDamage, FACE_PLACE_MIN_DAMAGE);
}

// Cheap rejection before the exact (raycast-backed) exposure query: exposure is
// at most 1.0 and ExplosionDamage rises with it, so this estimate can only
// overstate the damage. A candidate it rejects cannot pass the target gate
// later; one it keeps still has to.
inline bool PlausibleByUpperBound(const Settings& settings, const Candidate& candidate,
                                  const Actor& target)
{
    const double worst = ExplosionDamage(
        std::sqrt(DistanceSquared(target.feet, candidate.explosion)), 1.0);
    if (worst >= MinimumDamage(settings, target)) return true;
    return target.health > 0.0 && worst >= target.health;
}

// Breaking an existing crystal is gated by reach and self-damage safety only.
// Target damage is gated when a new placement is chosen; a crystal already in
// the world is still broken after the target strafes out of its blast estimate
// (OpenGrim's breakCrystals has no target-damage gate, and OpenPrestige's
// breakCrystal only rechecks ray hit and self safety).
inline bool BreakSafe(const Settings& settings, const Candidate& candidate, const Actor& self)
{
    if (DistanceSquared(self.eyes, candidate.reachPoint) > settings.breakRange * settings.breakRange)
        return false;
    const double selfDamage = SelfDamage(candidate, self);
    if (selfDamage > settings.maxSelfDamage) return false;
    if (settings.antiSuicide && selfDamage >= self.health) return false;
    return true;
}

// Live target-damage gate shared by the placement scan and the latched-place
// recheck: a lethal hit may bypass the target minimum, never the self gates.
// Face-place lowering and the target's live health/defence are applied here.
inline bool TargetPassesGate(const Settings& settings, const Candidate& candidate,
                             const Actor& target)
{
    const double damage = TargetDamage(candidate, target);
    if (damage >= MinimumDamage(settings, target)) return true;
    return target.health > 0.0 && damage >= target.health;
}

// A lethal hit may bypass the target minimum, never either self-damage gate.
// Placement candidates keep the target-damage gate; break candidates use
// BreakSafe so an existing crystal is not left alive when the target moves.
inline bool Viable(const Settings& settings, const Candidate& candidate, bool place,
                   const Actor& self, const Actor& target)
{
    if (!place) return BreakSafe(settings, candidate, self);
    const double reach = settings.placeRange;
    if (DistanceSquared(self.eyes, candidate.reachPoint) > reach * reach) return false;
    if (candidate.occupied) return false;
    const double selfDamage = SelfDamage(candidate, self);
    if (selfDamage > settings.maxSelfDamage) return false;
    // Anti-suicide is absolute: absorption is already part of self.health and
    // nothing below can re-enable an action this gate rejected.
    if (settings.antiSuicide && selfDamage >= self.health) return false;
    return TargetPassesGate(settings, candidate, target);
}

enum Action { NONE, BREAK, PLACE };
struct Decision {
    Action action;
    long long entityId;
    BlockPosition base;
    // The chosen placement cell has no support block yet: it needs the obsidian
    // step before a crystal can go there.
    bool needsBase;
};

inline Decision NoDecision()
{
    Decision none = { NONE, 0, {0, 0, 0}, false };
    return none;
}

// A bounded pass resumes at the next rank. No JNI refs or coordinates survive
// a pass, so a moving target is always evaluated against fresh world data.
struct ScanCursor {
    std::size_t next = 0;
    void Reset() { next = 0; }
    std::size_t Take(std::size_t count) {
        if (next >= count) next = 0;
        return next++;
    }
};

inline bool SpawnWaitExpired(long long placed, long long now) {
    return placed < 0 || now < placed || now - placed >= 10;
}

inline bool MatchesPlacedCrystal(const BlockPosition& base, const Position& pos) {
    return std::fabs(pos.x - (base.x + .5)) < .5 &&
           std::fabs(pos.z - (base.z + .5)) < .5 &&
           std::fabs(pos.y - (base.y + 1.0)) < .5;
}

// Breaking an existing crystal is picked over placing when it deals at least as
// much damage: it costs one action and no hotbar change. A cell that already has
// obsidian or bedrock is preferred over one that costs an obsidian, exactly as
// Meteor only falls back to a support block when nothing else fits
// (CrystalAura.java:238-244, 1056-1062).
template<class CanClick>
inline Decision DecideVisible(const Settings& settings, const Actor& self, const Actor& target,
                       const Candidate* crystals, std::size_t crystalCount,
                       const Candidate* bases, std::size_t baseCount, bool hasCrystal, CanClick canClick)
{
    const Candidate* bestPlace = nullptr;
    const Candidate* bestBare = nullptr;
    const Candidate* bestBreak = nullptr;
    double placeDamage = -1.0, bareDamage = -1.0, breakDamage = -1.0;
    for (std::size_t i = 0; hasCrystal && bases && i < baseCount; ++i) {
        if (!Viable(settings, bases[i], true, self, target)) continue;
        const double damage = TargetDamage(bases[i], target);
        if (bases[i].support == SUPPORT_AIR) {
            if (!settings.obsidianBase) continue;
            if (!bestPlace && damage > bareDamage && canClick(bases[i])) { bestBare = &bases[i]; bareDamage = damage; }
        } else if (damage > placeDamage && canClick(bases[i])) {
            bestPlace = &bases[i];
            placeDamage = damage;
        }
    }
    bool needsBase = false;
    if (!bestPlace && bestBare) {
        bestPlace = bestBare;
        placeDamage = bareDamage;
        needsBase = true;
    }
    for (std::size_t i = 0; crystals && i < crystalCount; ++i) {
        if (!BreakSafe(settings, crystals[i], self)) continue;
        const double damage = TargetDamage(crystals[i], target);
        if (damage > breakDamage) { bestBreak = &crystals[i]; breakDamage = damage; }
    }
    // Breaking an existing crystal is preferred over placing a new one: it
    // costs no hotbar change, removes a threat, and a strafing target must not
    // make the module churn placements while a safe crystal sits in reach.
    // Sequential still means "only break when a replacement can be placed".
    const bool canBreak = bestBreak && (!settings.sequential || bestPlace != nullptr);
    if (canBreak) {
        Decision decision = { BREAK, bestBreak->entityId, bestBreak->base, false };
        return decision;
    }
    if (bestPlace) {
        Decision decision = { PLACE, 0, bestPlace->base, needsBase };
        return decision;
    }
    return NoDecision();
}

inline Decision Decide(const Settings& settings, const Actor& self, const Actor& target,
                       const Candidate* crystals, std::size_t crystalCount,
                       const Candidate* bases, std::size_t baseCount, bool hasCrystal)
{
    return DecideVisible(settings, self, target, crystals, crystalCount, bases, baseCount,
                         hasCrystal, [](const Candidate&) { return true; });
}

// ---------------------------------------------------------------------------
// Obsidian support block
// ---------------------------------------------------------------------------
// Two steps, never one tick: place the support block, wait, then the crystal.
// Meteor does the same with `supportDelay` (default 1 tick, CrystalAura.java:245-253,
// 1056-1062) and Prestige with its PLACE_OBSIDIAN -> PLACE_CRYSTAL stage timer.
// The block step spends an obsidian only after the future crystal already passed
// the damage gates and the crystal cell's placement box is free, so a rejected
// spot never costs a block.

enum BaseStep { BASE_STEP_NONE = 0, BASE_STEP_PLACE_BLOCK = 1, BASE_STEP_READY_FOR_CRYSTAL = 2 };

// The minimum spacing between the two steps, matching the slot transaction.
inline int BaseStepDelayTicks(int delayTicks)
{
    return delayTicks < 2 ? 2 : delayTicks;
}

// How long a cell stays refused after the server refused its support block: five
// seconds at 20 tps, long enough that a cell the server rejects cannot turn into
// a place/retry loop that starves the break scan.
const int BASE_DROP_EXPIRY_PASSES = 100;

inline bool SameBase(const BlockPosition& a, const BlockPosition& b)
{
    return a.x == b.x && a.y == b.y && a.z == b.z;
}

struct BaseSequence {
    bool pending = false;   // a block was placed for `base` and is being waited on
    BlockPosition base;
    long long placedTick = -1;
    int attempts = 0;
    // A cell that already used its retry. Survives Reset() on purpose: forgetting
    // it is what made a server-refused cell retry forever.
    bool dropped = false;
    BlockPosition droppedBase;
    long long droppedUntilTick = -1;
    void Reset() { pending = false; base = BlockPosition {0, 0, 0}; placedTick = -1; attempts = 0; }
    // Also forgets the dropped cells: world change, module disable, cache reset.
    void Clear()
    {
        Reset();
        dropped = false;
        droppedBase = BlockPosition {0, 0, 0};
        droppedUntilTick = -1;
    }
};

inline bool BaseDropped(const BaseSequence& sequence, const BlockPosition& cell, long long tick)
{
    return sequence.dropped && SameBase(sequence.droppedBase, cell) && tick < sequence.droppedUntilTick;
}

// Block refusals have a longer retry window than a transient crystal miss.
inline void DropBase(BaseSequence& sequence, const BlockPosition& cell, long long tick,
                     int retryTicks = BASE_DROP_EXPIRY_PASSES)
{
    sequence.Reset();
    sequence.dropped = true;
    sequence.droppedBase = cell;
    sequence.droppedUntilTick = tick + retryTicks;
}

// `supported` is the world's answer for the block under the crystal cell,
// `haveObsidian` is "an obsidian stack is in the hotbar", `crystalSpaceFree` is
// vanilla's placement-box query for the crystal cell and `futureViable` is the
// damage gate evaluated for the crystal this cell would hold.
inline BaseStep PlanBaseStep(BaseSequence& sequence, const Settings& settings, bool supported,
                            bool haveObsidian, bool crystalSpaceFree, bool futureViable,
                            const BlockPosition& cell, long long tick, int delayTicks)
{
    if (!settings.obsidianBase) { sequence.Reset(); return BASE_STEP_NONE; }
    if (supported) { sequence.Reset(); return BASE_STEP_READY_FOR_CRYSTAL; }
    // A cell that already burned its retry stays refused, even across a Reset.
    if (BaseDropped(sequence, cell, tick)) { sequence.pending = false; return BASE_STEP_NONE; }
    if (!haveObsidian || !crystalSpaceFree || !futureViable) { sequence.Reset(); return BASE_STEP_NONE; }
    if (sequence.pending && !SameBase(sequence.base, cell)) sequence.Reset();
    if (!sequence.pending) return BASE_STEP_PLACE_BLOCK;
    if (tick - sequence.placedTick < BaseStepDelayTicks(delayTicks)) return BASE_STEP_NONE;
    // The block is still not there after its delay: the server refused it, or
    // something removed it. One retry, then the cell is refused for a while.
    if (sequence.attempts >= 2) {
        DropBase(sequence, cell, tick);
        return BASE_STEP_NONE;
    }
    return BASE_STEP_PLACE_BLOCK;
}

// Call right after the block step's use packet is issued.
inline void RecordBasePlaced(BaseSequence& sequence, const BlockPosition& cell, long long tick)
{
    if (!sequence.pending || !SameBase(sequence.base, cell)) sequence.attempts = 0;
    sequence.pending = true;
    sequence.base = cell;
    sequence.placedTick = tick;
    ++sequence.attempts;
}

// Start the look on the last waiting tick. A separate pass must observe
// delivery and revalidate the slot, target and damage before use.
inline bool PrepareSwapLook(long long selectedTick, long long tick, int delayTicks)
{
    const int wait = delayTicks < 2 ? 2 : delayTicks;
    return selectedTick >= 0 && tick > selectedTick && tick - selectedTick == wait - 1;
}

// Multi-tick swap pre-aiming for AutoCrystal: start stepping/delivering look on
// every waiting tick after slot selection so long turns finish before USE_ITEM.
inline bool ShouldPrepareSwapLook(long long selectedTick, long long tick, int delayTicks)
{
    const int wait = delayTicks < 2 ? 2 : delayTicks;
    return selectedTick >= 0 && tick > selectedTick && tick - selectedTick < wait;
}

// A slot selection is an action too. Retain ownership until use is issued or
// the transaction is cancelled; the bridge can use Pending() to pause AutoTool.
enum TransactionAction { WAIT, SELECT_SLOT, USE_ITEM };
// A committed client-thread select can return CLIENT_ACTION_IN_FLIGHT before
// its handler has written the live hotbar slot. Keep the transaction and restore
// ownership alive until the live slot is observed (or the player changes it).
const int SELECT_IN_FLIGHT_MAX_TICKS = 40;
// Wall-clock bound for the same wait when the game tick is unavailable or
// paused (40 ticks at 20 tps).
const unsigned long long SELECT_IN_FLIGHT_MAX_MS = 2000ULL;
// Bounded retries for restoring an owned slot after the module is disabled;
// a persistently rejected write must not wedge the hotbar forever.
const int DISABLED_RESTORE_MAX_ATTEMPTS = 20;
enum PendingSelectState {
    PENDING_SELECT_NONE = 0,
    PENDING_SELECT_WAIT,
    PENDING_SELECT_OBSERVED,
    PENDING_SELECT_USER_CHANGED,
    PENDING_SELECT_TIMED_OUT,
};
struct Transaction {
    bool pending = false;
    int slot = -1;
    int originalSlot = -1; // live slot when SELECT_SLOT was issued
    bool selectPending = false; // SELECT_SLOT returned IN_FLIGHT; live slot unobserved
    long long selectPendingSince = 0;
    unsigned long long selectPendingSinceMs = 0;
    int restoreAttempts = 0;
    long long selectedTick = 0;
    long long lastActionTick = -1;
    // Deferred rotation has its own age and bounded retry budget. selectedTick
    // remains the slot-swap delay reference and is not refreshed by DeferUse.
    int deferCount = 0;
    long long lastDeferTick = -1;

    void Reset()
    {
        pending = false;
        slot = -1;
        originalSlot = -1;
        selectPending = false;
        selectPendingSince = 0;
        selectPendingSinceMs = 0;
        restoreAttempts = 0;
        selectedTick = 0;
        lastActionTick = -1;
        deferCount = 0;
        lastDeferTick = -1;
    }
    bool Pending() const { return pending; }
};

// Choose a visible face center on the support block for crystal/obsidian
// placement. Obsidian requires the UP face of the block below; crystals can
// click any visible face of the base block.
inline Position PreferredPlaceAim(const Position& eyes, const BlockPosition& base, bool blockStep)
{
    if (blockStep) return Position{base.x + 0.5, base.y + 0.0, base.z + 0.5};
    const double cx = base.x + 0.5, cy = base.y + 0.5, cz = base.z + 0.5;
    if (eyes.y > base.y + 1.0) return Position{cx, base.y + 1.0, cz};
    const double dx = eyes.x - cx, dy = eyes.y - cy, dz = eyes.z - cz;
    const double ax = std::fabs(dx), ay = std::fabs(dy), az = std::fabs(dz);
    if (ay >= ax && ay >= az) return Position{cx, cy + (dy >= 0.0 ? 0.5 : -0.5), cz};
    if (ax >= az) return Position{cx + (dx >= 0.0 ? 0.5 : -0.5), cy, cz};
    return Position{cx, cy, cz + (dz >= 0.0 ? 0.5 : -0.5)};
}

// Ordered candidate click points for a placement cell. Obsidian placement must
// click the UP face of the block below; crystal placement may click any visible
// face of the base block. inset points recover partial occlusion without aiming
// outside the block face.
inline std::size_t CollectPlaceAimPoints(const Position& eyes, const BlockPosition& base,
                                         bool blockStep, Position* out, std::size_t maxOut)
{
    if (!out || maxOut == 0) return 0;
    std::size_t count = 0;
    auto push = [&](double x, double y, double z) {
        if (count >= maxOut) return;
        for (std::size_t i = 0; i < count; ++i) {
            if (std::fabs(out[i].x - x) < 1e-6 &&
                std::fabs(out[i].y - y) < 1e-6 &&
                std::fabs(out[i].z - z) < 1e-6) return;
        }
        out[count++] = Position{x, y, z};
    };
    if (blockStep) {
        const double y = static_cast<double>(base.y);
        push(base.x + 0.5, y, base.z + 0.5);
        push(base.x + 0.2, y, base.z + 0.2);
        push(base.x + 0.8, y, base.z + 0.2);
        push(base.x + 0.2, y, base.z + 0.8);
        push(base.x + 0.8, y, base.z + 0.8);
        return count;
    }
    const Position preferred = PreferredPlaceAim(eyes, base, false);
    push(preferred.x, preferred.y, preferred.z);
    const double bx = static_cast<double>(base.x);
    const double by = static_cast<double>(base.y);
    const double bz = static_cast<double>(base.z);
    if (eyes.y > by + 1.0) push(bx + 0.5, by + 1.0, bz + 0.5);
    if (eyes.y < by) push(bx + 0.5, by, bz + 0.5);
    if (eyes.x > bx + 1.0) push(bx + 1.0, by + 0.5, bz + 0.5);
    if (eyes.x < bx) push(bx, by + 0.5, bz + 0.5);
    if (eyes.z > bz + 1.0) push(bx + 0.5, by + 0.5, bz + 1.0);
    if (eyes.z < bz) push(bx + 0.5, by + 0.5, bz);
    // Add inset corners on the preferred face for partial-occlusion recovery.
    if (std::fabs(preferred.y - (by + 1.0)) < 1e-6 || std::fabs(preferred.y - by) < 1e-6) {
        push(bx + 0.25, preferred.y, bz + 0.25);
        push(bx + 0.75, preferred.y, bz + 0.25);
        push(bx + 0.25, preferred.y, bz + 0.75);
        push(bx + 0.75, preferred.y, bz + 0.75);
    } else if (std::fabs(preferred.x - (bx + 1.0)) < 1e-6 || std::fabs(preferred.x - bx) < 1e-6) {
        push(preferred.x, by + 0.25, bz + 0.25);
        push(preferred.x, by + 0.75, bz + 0.25);
        push(preferred.x, by + 0.25, bz + 0.75);
        push(preferred.x, by + 0.75, bz + 0.75);
    } else {
        push(bx + 0.25, by + 0.25, preferred.z);
        push(bx + 0.75, by + 0.25, preferred.z);
        push(bx + 0.25, by + 0.75, preferred.z);
        push(bx + 0.75, by + 0.75, preferred.z);
    }
    return count;
}

// Lower is better: prioritize cells near the target while slightly penalizing
// cells right on top of self so bounded exposure budgets evaluate useful cells
// before corner cells or self-lethal positions.
inline double CandidateHeuristicScore(const Position& cell,
                                      const Position& selfFeet,
                                      const Position& targetFeet)
{
    const double targetDist = std::sqrt(DistanceSquared(cell, targetFeet));
    const double selfDist = std::sqrt(DistanceSquared(cell, selfFeet));
    const double selfPenalty = selfDist < 2.5 ? (2.5 - selfDist) * 1.5 : 0.0;
    return targetDist + selfPenalty;
}

// Only restore an owned hotbar slot once the transaction, look claim, and
// reservation are all idle and the module has stayed quiet long enough that
// consecutive placements do not thrash select -> restore -> select.
inline bool ShouldRestoreOwnedSlot(int originalSlot, int ownedSlot,
                                   bool txPending, bool lookActive, bool placePending,
                                   long long tick, long long lastActionTick, int delayTicks)
{
    if (originalSlot < 0 || originalSlot >= 9 || ownedSlot < 0 || ownedSlot >= 9) return false;
    if (txPending || lookActive || placePending) return false;
    if (lastActionTick < 0) return false;
    const int idleTicks = delayTicks + 2 < 4 ? 4 : delayTicks + 2;
    return tick - lastActionTick >= idleTicks;
}

// Retain the selected slot while rotation delivery is still pending so the
// slot is neither restored nor re-selected on the next tick. DeferUse records
// lastDeferTick rather than selectedTick: refreshing selectedTick would restart
// the swap delay and drop the look session during a long rotation. The bounded
// budget prevents a failed rotation from deferring forever.
inline bool DeferUse(Transaction& state, int wantedSlot, long long tick)
{
    if (wantedSlot < 0 || wantedSlot >= 9) return false;
    if (state.deferCount >= ROTATION_MAX_STEPPING_PASSES) return false;
    state.pending = true;
    state.slot = wantedSlot;
    state.lastDeferTick = tick;
    ++state.deferCount;
    return true;
}

// Production age-guard decision for a pending transaction. Once deferred, age
// is measured from the latest defer; otherwise it is measured from selection.
inline bool AgeGuardResetsPending(const Transaction& state, bool valid,
                                  long long now, int delayTicks)
{
    if (!state.pending) return false;
    if (!valid) return true;
    const long long reference = state.deferCount > 0 ? state.lastDeferTick : state.selectedTick;
    const long long age = now - reference;
    const int bound = (delayTicks < 2 ? 2 : delayTicks) + 1;
    return age < 0 || age > bound;
}

// A valid live slot different from the owned slot is a manual choice: give up
// restore ownership. Invalid reads clear nothing and are retried later.
inline bool OwnershipMismatchClearsRestore(int originalSlot, int ownedSlot, int liveSlot)
{
    if (originalSlot < 0 || originalSlot >= 9 || ownedSlot < 0 || ownedSlot >= 9) return false;
    if (liveSlot < 0 || liveSlot >= 9) return false;
    return liveSlot != ownedSlot;
}

// Reset only the defer budget after a confirmed successful use. The caller
// owns pending/slot/restore state and must not call this for a rejected use.
inline void CompleteTransactionUse(Transaction& state)
{
    state.deferCount = 0;
    state.lastDeferTick = -1;
}

// Mark a transaction whose SELECT_SLOT action committed on the client thread
// (IN_FLIGHT) but has not yet been observed in the live hotbar slot.
inline bool NoteSelectInFlight(Transaction& state, long long tick,
                               unsigned long long nowMs = 0)
{
    if (!state.pending) return false;
    state.selectPending = true;
    state.selectPendingSince = tick;
    state.selectPendingSinceMs = nowMs;
    return true;
}

inline bool SelectPendingExpired(const Transaction& state, long long tick,
                                 int maxWaitTicks, unsigned long long nowMs,
                                 unsigned long long maxWaitMs)
{
    const bool tickExpired = tick >= state.selectPendingSince &&
        tick - state.selectPendingSince > maxWaitTicks;
    const bool wallExpired = nowMs > 0 && state.selectPendingSinceMs > 0 &&
        nowMs >= state.selectPendingSinceMs &&
        nowMs - state.selectPendingSinceMs > maxWaitMs;
    return tickExpired || wallExpired;
}

// Observe the live hotbar slot while a committed select is in flight. The old
// slot means the handler has not written yet: wait and keep ownership. The
// wanted slot means it landed: count the swap wait from this observation. A
// third valid slot is the player's manual choice and drops restore ownership;
// an invalid read retries. `nowMs` bounds the wait even while the game tick is
// paused or unavailable.
inline PendingSelectState ObservePendingSelect(Transaction& state, int liveSlot,
                                               long long tick,
                                               int maxWaitTicks = SELECT_IN_FLIGHT_MAX_TICKS,
                                               unsigned long long nowMs = 0,
                                               unsigned long long maxWaitMs = SELECT_IN_FLIGHT_MAX_MS)
{
    if (!state.pending || !state.selectPending) return PENDING_SELECT_NONE;
    if (nowMs > 0 && state.selectPendingSinceMs == 0)
        state.selectPendingSinceMs = nowMs;
    if (liveSlot < 0 || liveSlot >= 9) {
        if (SelectPendingExpired(state, tick, maxWaitTicks, nowMs, maxWaitMs)) {
            state.Reset();
            return PENDING_SELECT_TIMED_OUT;
        }
        return PENDING_SELECT_WAIT;
    }
    if (liveSlot == state.slot) {
        state.selectPending = false;
        state.selectPendingSince = 0;
        state.selectPendingSinceMs = 0;
        state.selectedTick = tick;
        return PENDING_SELECT_OBSERVED;
    }
    if (liveSlot == state.originalSlot) {
        if (!SelectPendingExpired(state, tick, maxWaitTicks, nowMs, maxWaitMs))
            return PENDING_SELECT_WAIT;
        state.Reset();
        return PENDING_SELECT_TIMED_OUT;
    }
    state.Reset();
    return PENDING_SELECT_USER_CHANGED;
}

// A disabled/paused restore that cannot write keeps ownership and reports one
// failure; the caller retries until this budget is spent instead of wedging.
inline bool NoteRestoreFailure(Transaction& state,
                               int maxAttempts = DISABLED_RESTORE_MAX_ATTEMPTS)
{
    ++state.restoreAttempts;
    return state.restoreAttempts >= maxAttempts;
}

inline TransactionAction AdvanceTransaction(Transaction& state, bool enabled,
                                            bool inWorld, bool conflict,
                                            long long tick, int currentSlot,
                                            int crystalSlot, int delayTicks,
                                            unsigned long long nowMs = 0)
{
    if (!enabled || !inWorld) { state.Reset(); return WAIT; }
    if (tick < state.lastActionTick) { state.Reset(); return WAIT; }
    // An invalid live slot is a failed read, not permission to write or to
    // discard an otherwise valid pending transaction.
    if (currentSlot < 0 || currentSlot >= 9) return WAIT;
    if (state.pending && state.selectPending) {
        const PendingSelectState observed =
            ObservePendingSelect(state, currentSlot, tick,
                SELECT_IN_FLIGHT_MAX_TICKS, nowMs);
        if (observed == PENDING_SELECT_WAIT) return WAIT;
        if (observed == PENDING_SELECT_USER_CHANGED ||
            observed == PENDING_SELECT_TIMED_OUT) return WAIT;
        // PENDING_SELECT_OBSERVED cleared selectPending and selectedTick; the
        // normal pending path below enforces the swap delay from this tick.
    }
    if (state.pending && currentSlot != state.slot) { state.Reset(); return WAIT; }
    // The caller's intent moved (obsidian step <-> crystal step) while a selection
    // was still pending: never use the wrong item into the wrong cell.
    if (state.pending && crystalSlot != state.slot) { state.Reset(); return WAIT; }
    if (conflict || tick == state.lastActionTick) return WAIT;
    if (state.pending) {
        const int delay = delayTicks < 2 ? 2 : delayTicks;
        if (tick - state.selectedTick < delay) return WAIT;
        state.pending = false;
        state.slot = -1;
        state.lastActionTick = tick;
        return USE_ITEM;
    }
    if (crystalSlot < 0 || crystalSlot >= 9) return WAIT;
    if (currentSlot != crystalSlot) {
        state.pending = true;
        state.slot = crystalSlot;
        state.originalSlot = currentSlot;
        state.selectPending = false;
        state.selectPendingSince = 0;
        state.selectPendingSinceMs = 0;
        state.restoreAttempts = 0;
        state.selectedTick = tick;
        state.deferCount = 0;
        state.lastDeferTick = -1;
        state.lastActionTick = tick;
        return SELECT_SLOT;
    }
    state.lastActionTick = tick;
    return USE_ITEM;
}

} // namespace autocrystal
