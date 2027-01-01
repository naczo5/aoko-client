// Native harness for auto_crystal_core.h.
//
// Build and run (Linux/WSL, no game, no JNI):
//   g++ -std=c++11 -Wall -Wextra -pedantic McInjector/tests/auto_crystal_core_tests.cpp
//       -o /tmp/aoko-autocrystal-core-tests && /tmp/aoko-autocrystal-core-tests
//
// Every case derives its inputs from world coordinates: candidate cells are
// computed from the target's feet position and occupancy comes from the same
// geometric query the bridge asks the game for, so a base-cell off-by-one
// changes an assertion instead of hiding behind a hand-set bool. Exposures are
// the values the bridge reads out of the game (0..1 seen-percent), never damage.

#include <cmath>
#include <cstdio>
#include <cstdlib>

#include "../src/main/cpp/auto_crystal_core.h"
#include "../src/main/cpp/anchor_aura_core.h"

using namespace autocrystal;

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
                int armor = 0, double toughness = 0.0, int resistance = -1,
                int enchantmentProtection = 0)
{
    Actor actor;
    actor.feet.x = x; actor.feet.y = y; actor.feet.z = z;
    actor.eyes.x = x; actor.eyes.y = y + eyeHeight; actor.eyes.z = z;
    actor.defense.armor = armor;
    actor.defense.toughness = toughness;
    actor.defense.resistanceAmplifier = resistance;
    actor.defense.enchantmentProtection = enchantmentProtection;
    actor.health = health;
    return actor;
}

// Vanilla EndCrystalItem.useOnBlock builds new Box(x, y+1, z, x+1, y+3, z+1)
// from the base block and refuses placement when getOtherEntities finds
// anything inside it. This is that same box, so occupancy here is derived from
// coordinates rather than asserted.
bool CellOccupied(const BlockPosition& base, const Position& feet)
{
    return feet.x >= base.x && feet.x <= base.x + 1 &&
           feet.y >= base.y + 1 && feet.y <= base.y + 3 &&
           feet.z >= base.z && feet.z <= base.z + 1;
}

// The base cell directly beneath a standing entity: one block below its feet.
BlockPosition BaseUnder(const Position& feet)
{
    const BlockPosition base = {
        static_cast<int>(std::floor(feet.x)),
        static_cast<int>(std::floor(feet.y)) - 1,
        static_cast<int>(std::floor(feet.z)),
    };
    return base;
}

Candidate MakeBaseCandidate(const BlockPosition& base, const Position& targetFeet)
{
    const Position explosion = { base.x + 0.5, base.y + 1.0, base.z + 0.5 };
    Candidate candidate = MakeCandidate(explosion, explosion, base, 0);
    if (CellOccupied(base, targetFeet)) RecordOccupant(candidate);
    return candidate;
}

Candidate MakeCrystalCandidate(long long id, double x, double y, double z)
{
    const Position position = { x, y, z };
    const BlockPosition base = {
        static_cast<int>(std::floor(x)), static_cast<int>(std::floor(y)) - 1,
        static_cast<int>(std::floor(z)) };
    return MakeCandidate(position, position, base, id);
}

void candidateRawTie();

void ExplosionFormula()
{
    g_case = "explosion formula";
    // ExplosionBehavior.calculateDamage with f = power * 2 = 12 for a crystal.
    // No truncation: the game returns the float of the double expression.
    CHECK(Near(ExplosionDamage(0.0, 1.0), 85.0));
    CHECK(Near(ExplosionDamage(6.0, 1.0), 32.5));
    CHECK(Near(ExplosionDamage(12.0, 1.0), 1.0));
    CHECK(Near(ExplosionDamage(12.01, 1.0), 0.0));
    CHECK(Near(ExplosionDamage(0.0, 0.5), 32.5));
    CHECK(Near(ExplosionDamage(0.0, 0.0), 1.0));
    // Exposure is a fraction: values outside 0..1 clamp instead of scaling.
    CHECK(Near(ExplosionDamage(6.0, 1.5), ExplosionDamage(6.0, 1.0)));
    CHECK(Near(ExplosionDamage(6.0, -0.5), ExplosionDamage(6.0, 0.0)));
    // Monotonic in exposure, which is what makes the prefilter sound.
    CHECK(ExplosionDamage(3.0, 0.2) > ExplosionDamage(3.0, 0.1));
    CHECK(ExplosionDamage(3.0, 1.0) > ExplosionDamage(3.0, 0.9));
}

void Mitigation()
{
    g_case = "mitigation";
    // DamageUtil.getDamageLeft: kept = clamp(armor - d/(2+tough/4), armor*0.2, 20),
    // result = d * (1 - kept/25).
    Defense full; full.armor = 20; full.toughness = 8.0;
    CHECK(Near(MitigateDamage(20.0, full), 8.0));
    CHECK(Near(MitigateDamage(69.0, full), 57.96));
    Defense none;
    CHECK(Near(MitigateDamage(20.0, none), 20.0));
    // Resistance I keeps 20/25, II keeps 15/25, V keeps nothing.
    Defense resist = full; resist.resistanceAmplifier = 0;
    CHECK(Near(MitigateDamage(20.0, resist), 6.4));
    resist.resistanceAmplifier = 1;
    CHECK(Near(MitigateDamage(20.0, resist), 4.8));
    resist.resistanceAmplifier = 4;
    CHECK(Near(MitigateDamage(20.0, resist), 0.0));
    CHECK(Near(MitigateDamage(0.0, full), 0.0));
}

void EpfMitigation()
{
    g_case = "enchantment protection mitigation";
    // CombatRules.getDamageAfterMagicAbsorb(amount, epf): clamped to 0..20,
    // then amount *= 1 - epf/25. EPF 4 keeps 21/25, 16 keeps 9/25, 20 keeps 5/25.
    Defense epf;
    epf.enchantmentProtection = 0;
    CHECK(Near(MitigateDamage(20.0, epf), 20.0));
    epf.enchantmentProtection = 4;
    CHECK(Near(MitigateDamage(20.0, epf), 16.8));
    epf.enchantmentProtection = 16;
    CHECK(Near(MitigateDamage(20.0, epf), 7.2));
    epf.enchantmentProtection = 20;
    CHECK(Near(MitigateDamage(20.0, epf), 4.0));
    epf.enchantmentProtection = 32;
    CHECK(Near(MitigateDamage(20.0, epf), 4.0));
    epf.enchantmentProtection = -4;
    CHECK(Near(MitigateDamage(20.0, epf), 20.0));
    // Armour (8.0), Resistance I (6.4), EPF 10 (3.84) compose in vanilla order.
    Defense combined;
    combined.armor = 20; combined.toughness = 8.0;
    combined.resistanceAmplifier = 0; combined.enchantmentProtection = 10;
    CHECK(Near(MitigateDamage(20.0, combined), 3.84));
}

void AnchorAuraUsesSharedMitigation()
{
    g_case = "anchor aura shares mitigation";
    anchoraura::Candidate anchor = anchoraura::MakeAnchor(BlockPosition{0, 0, 0}, 4);
    anchor.exposureSelf = 0.2;
    // Anchor explosion power 5 at distance 0, exposure 0.2: 9.4 raw. Armour,
    // Resistance I and EPF 10 reduce it to 1.326528 through the shared core.
    const Actor actor = MakeActor(0.5, 0.5, 0.5, 1.6, 20.0, 20, 8.0, 0, 10);
    CHECK(Near(anchoraura::SelfDamage(anchor, actor), 1.326528));
}

// The bridge feeds the game's seen-percent per actor. This is the wiring that
// matters: exposure in, vanilla impact formula, vanilla mitigation, gates out.
void ExposureEndToEnd()
{
    g_case = "exposure end to end";
    Settings settings;                       // minDamage 6, maxSelfDamage 6
    const Actor self = MakeActor(0.5, 0.0, 0.5, 1.6, 20.0, 20, 8.0);
    const Actor target = MakeActor(4.0, 0.0, 0.5, 1.6, 20.0, 20, 8.0);
    const BlockPosition base = { 2, -1, 0 };
    Candidate candidate = MakeBaseCandidate(base, target.feet);
    CHECK(!candidate.occupied);
    CHECK(Near(std::sqrt(DistanceSquared(self.feet, candidate.explosion)), 2.0));
    CHECK(Near(std::sqrt(DistanceSquared(target.feet, candidate.explosion)), 1.5));
    CHECK(Near(candidate.exposureSelf, 1.0));   // worst case until the bridge fills it
    CHECK(Near(candidate.exposureTarget, 1.0));

    // Total exposure: 65.17 raw at the feet, 54.74 through full armour, so the
    // self gate refuses. This is the state the module was in when the game value
    // was misread as damage; here it stands for "no exposure information".
    CHECK(Near(SelfDamage(candidate, self), 54.74));
    CHECK(Decide(settings, self, target, nullptr, 0, &candidate, 1, true).action == NONE);

    // The game's seen-percent for the same cell: a partly shielded explosion.
    candidate.exposureSelf = 0.30;
    candidate.exposureTarget = 0.55;
    CHECK(Near(SelfDamage(candidate, self), 4.82015625));
    CHECK(Near(TargetDamage(candidate, target), 15.76064409429932));
    const Decision decision = Decide(settings, self, target, nullptr, 0, &candidate, 1, true);
    CHECK(decision.action == PLACE);
    CHECK(decision.base.x == base.x && decision.base.y == base.y && decision.base.z == base.z);

    // The same candidate against a minimum the estimate cannot reach.
    Settings picky = settings;
    picky.minDamage = 16.0;
    CHECK(Decide(picky, self, target, nullptr, 0, &candidate, 1, true).action == NONE);
}

// Boundary: at three blocks, exposure 0.10 lands under the default minimum and
// 0.20 lands over it, so the gate is reachable and unreachable for real values.
void ExposureBoundary()
{
    g_case = "exposure boundary";
    Settings settings;
    settings.antiSuicide = false;
    settings.maxSelfDamage = 36.0;
    const Actor self = MakeActor(0.5, 0.0, 0.5, 1.6, 20.0);
    const Actor target = MakeActor(3.5, 0.0, 0.5, 1.6, 20.0);
    const BlockPosition base = { 0, -1, 0 };
    Candidate candidate = MakeBaseCandidate(base, target.feet);
    candidate.occupied = false;
    CHECK(Near(std::sqrt(DistanceSquared(target.feet, candidate.explosion)), 3.0));

    // Exposure 0 to the player: the +1 term still leaves 1.0 HP, not 0.
    candidate.exposureSelf = 0.0;
    candidate.exposureTarget = 0.10;
    CHECK(Near(TargetDamage(candidate, target), 4.38625));
    CHECK(TargetDamage(candidate, target) < 6.0);
    CHECK(Decide(settings, self, target, nullptr, 0, &candidate, 1, true).action == NONE);

    candidate.exposureTarget = 0.20;
    CHECK(Near(TargetDamage(candidate, target), 8.245));
    CHECK(Decide(settings, self, target, nullptr, 0, &candidate, 1, true).action == PLACE);
}

void PlacementRecovery()
{
    g_case = "placement scan resumes and wraps";
    ScanCursor cursor;
    for (size_t i = 0; i < 16; ++i) CHECK(cursor.Take(20) == i);
    CHECK(cursor.Take(20) == 16);
    CHECK(cursor.Take(3) == 0);
    cursor.Reset();
    CHECK(cursor.Take(20) == 0);

    g_case = "occluded best support does not starve visible fallback";
    Settings settings;
    const Actor self = MakeActor(.5, 0, .5, 1.6, 20);
    const Actor target = MakeActor(4, 0, .5, 1.6, 20);
    Candidate cells[] = {MakeBaseCandidate({2, -1, 0}, target.feet),
                         MakeBaseCandidate({1, -1, 0}, target.feet)};
    for (auto& cell : cells) {
        cell.exposureSelf = .05;
        cell.exposureTarget = .25;
    }
    CHECK(Decide(settings, self, target, nullptr, 0, cells, 2, true).base.x == 2);
    Decision visible = DecideVisible(settings, self, target, nullptr, 0, cells, 2, true,
        [](const Candidate& cell) { return cell.base.x == 1; });
    CHECK(visible.action == PLACE && visible.base.x == 1);
    CHECK(DecideVisible(settings, self, target, nullptr, 0, cells, 2, true,
        [](const Candidate&) { return false; }).action == NONE);

    g_case = "confirm only the requested cell within the spawn window";
    CHECK(MatchesPlacedCrystal(visible.base, {1.5, 0, .5}));
    CHECK(!MatchesPlacedCrystal(visible.base, {2.5, 0, .5}));
    CHECK(!MatchesPlacedCrystal(visible.base, {1.5, 1, .5}));
    CHECK(!SpawnWaitExpired(40, 49));
    CHECK(SpawnWaitExpired(40, 50));
    CHECK(SpawnWaitExpired(40, 0));
    BaseSequence sequence;
    DropBase(sequence, visible.base, 50, 4);
    CHECK(BaseDropped(sequence, visible.base, 53));
    CHECK(!BaseDropped(sequence, cells[0].base, 53));
    CHECK(!BaseDropped(sequence, visible.base, 54));
}

void IndependentGates()
{
    g_case = "independent gates";
    Settings settings;
    const Actor self = MakeActor(0.5, 0.0, 0.5, 1.6, 20.0);
    const Actor target = MakeActor(4.0, 0.0, 0.5, 1.6, 20.0);
    // The base under the target's feet is occupied; this one is clear and both
    // actors are inside reach of it.
    const BlockPosition clear = { 2, -1, 0 };
    Candidate candidate = MakeBaseCandidate(clear, target.feet);
    CHECK(!candidate.occupied);
    candidate.exposureSelf = 0.05;    // 2.82 HP to the player
    candidate.exposureTarget = 0.25;  // 12.20 HP to the target
    CHECK(Near(SelfDamage(candidate, self), 2.822916666666667));
    CHECK(Near(TargetDamage(candidate, target), 12.197265625));
    CHECK(Decide(settings, self, target, nullptr, 0, &candidate, 1, true).action == PLACE);

    // Target gate: below the minimum is rejected.
    Settings picky = settings;
    picky.minDamage = 13.0;
    CHECK(Decide(picky, self, target, nullptr, 0, &candidate, 1, true).action == NONE);
    // ... but a lethal hit bypasses the target minimum only.
    const Actor weak = MakeActor(4.0, 0.0, 0.5, 1.6, 6.0);
    CHECK(Decide(picky, self, weak, nullptr, 0, &candidate, 1, true).action == PLACE);

    // Self gate: the maximum blocks on its own.
    Settings careful = settings;
    careful.maxSelfDamage = 2.0;
    CHECK(Decide(careful, self, target, nullptr, 0, &candidate, 1, true).action == NONE);

    // Anti-suicide blocks on its own, and a lethal target does not re-enable it.
    const Actor fragile = MakeActor(2.0, 0.0, 0.5, 1.6, 2.5);
    Settings permissive = settings;
    permissive.maxSelfDamage = 36.0;
    CHECK(Decide(permissive, fragile, weak, nullptr, 0, &candidate, 1, true).action == NONE);
    permissive.antiSuicide = false;
    CHECK(Decide(permissive, fragile, weak, nullptr, 0, &candidate, 1, true).action == PLACE);
    // maxSelfDamage alone still refuses it.
    permissive.antiSuicide = true;
    permissive.maxSelfDamage = 2.0;
    CHECK(Decide(permissive, fragile, weak, nullptr, 0, &candidate, 1, true).action == NONE);
}

void FacePlaceFromCoordinates()
{
    g_case = "face place";
    Settings settings;
    settings.maxSelfDamage = 36.0;
    settings.antiSuicide = false;
    const Actor self = MakeActor(2.5, 0.0, 0.5, 1.6, 20.0);
    // Eleven blocks between the cell and the target, at exposure 0.80, puts the
    // estimate at 3.99: above Meteor's 1.5 face-place minimum and below the
    // default 6, so the setting is the only thing that can change the decision.
    const Position targetFeet = { 11.5, 0.0, 0.5 };
    const BlockPosition base = { 0, -1, 0 };
    Candidate candidate = MakeBaseCandidate(base, targetFeet);
    candidate.exposureSelf = 0.02;    // 1.71 HP to the player
    candidate.exposureTarget = 0.80;
    CHECK(!candidate.occupied);
    CHECK(Near(std::sqrt(DistanceSquared(targetFeet, candidate.explosion)), 11.0));
    const Actor healthy = MakeActor(11.5, 0.0, 0.5, 1.6, 20.0);
    CHECK(Near(TargetDamage(candidate, healthy), 3.9866666666666664));
    CHECK(Decide(settings, self, healthy, nullptr, 0, &candidate, 1, true).action == NONE);
    settings.facePlace = true;
    CHECK(Decide(settings, self, healthy, nullptr, 0, &candidate, 1, true).action == NONE);
    // Same cell, target at or below the 8-health threshold: the lowered minimum applies.
    const Actor hurt = MakeActor(11.5, 0.0, 0.5, 1.6, 8.0);
    CHECK(Decide(settings, self, hurt, nullptr, 0, &candidate, 1, true).action == PLACE);
    const Actor recovering = MakeActor(11.5, 0.0, 0.5, 1.6, 8.5);
    CHECK(Decide(settings, self, recovering, nullptr, 0, &candidate, 1, true).action == NONE);
    // Occupancy is not part of face place: an occupied cell stays refused.
    Candidate occupied = MakeBaseCandidate(BaseUnder(hurt.feet), hurt.feet);
    occupied.exposureSelf = 0.02;
    occupied.exposureTarget = 1.0;
    CHECK(occupied.occupied);
    CHECK(Decide(settings, self, hurt, nullptr, 0, &occupied, 1, true).action == NONE);
}

// Vanilla rejects a crystal whose box contains any entity, so a base directly
// beneath the target can never be used. Base cells are derived from the target
// position here, not passed in as a prepared flag.
void OccupancyFromBaseGeometry()
{
    g_case = "occupancy from base geometry";
    Settings settings;
    settings.maxSelfDamage = 36.0;
    settings.antiSuicide = false;
    const Actor self = MakeActor(0.5, 0.0, 0.5, 1.6, 20.0);
    const Actor target = MakeActor(4.0, 0.0, 0.5, 1.6, 20.0);
    Candidate under = MakeBaseCandidate(BaseUnder(target.feet), target.feet);
    under.exposureSelf = 0.02;
    under.exposureTarget = 1.0;
    CHECK(under.occupied);                      // base at feetY-1 is blocked
    CHECK(under.base.y == static_cast<int>(target.feet.y) - 1);
    CHECK(Decide(settings, self, target, nullptr, 0, &under, 1, true).action == NONE);

    // Two blocks back along x: same height, and the target no longer stands in
    // the placement box (vanilla's box covers x..x+1 of the base block).
    const BlockPosition aside = {
        static_cast<int>(std::floor(target.feet.x)) - 2, under.base.y,
        static_cast<int>(std::floor(target.feet.z)) };
    Candidate beside = MakeBaseCandidate(aside, target.feet);
    beside.exposureSelf = 0.02;
    beside.exposureTarget = 1.0;
    CHECK(!beside.occupied);
    CHECK(Near(beside.explosion.y, under.explosion.y));
    CHECK(Decide(settings, self, target, nullptr, 0, &beside, 1, true).action == PLACE);
}

void ReachAndDecide()
{
    g_case = "reach and decide";
    Settings settings;
    settings.maxSelfDamage = 36.0;
    settings.antiSuicide = false;
    const Actor self = MakeActor(0.5, 0.0, 0.5, 1.6, 20.0);
    const Actor target = MakeActor(4.0, 0.0, 0.5, 1.6, 20.0);
    Candidate near = MakeBaseCandidate(BaseUnder(target.feet), target.feet);
    near.occupied = false;
    near.exposureSelf = 0.02;
    near.exposureTarget = 1.0;
    CHECK(Decide(settings, self, target, nullptr, 0, &near, 1, true).action == PLACE);

    // Reach is measured from the eyes to the candidate, so an eye position far
    // away rejects a cell whose feet distance is unchanged.
    Actor distant = self;
    distant.eyes.x = 40.0;
    CHECK(Decide(settings, distant, target, nullptr, 0, &near, 1, true).action == NONE);
    // Range is the only difference between place and break gates.
    Candidate crystal = MakeCrystalCandidate(7, near.explosion.x, 0.0, near.explosion.z);
    crystal.exposureSelf = 0.02;
    crystal.exposureTarget = 1.0;
    Settings shortBreak = settings;
    shortBreak.breakRange = 0.5;
    CHECK(Decide(shortBreak, self, target, &crystal, 1, nullptr, 0, false).action == NONE);
    Settings longBreak = settings;
    longBreak.breakRange = 6.0;
    Decision decision = Decide(longBreak, self, target, &crystal, 1, nullptr, 0, false);
    CHECK(decision.action == BREAK && decision.entityId == 7);

    // No crystal item means no placement, even with a good cell.
    CHECK(Decide(settings, self, target, nullptr, 0, &near, 1, false).action == NONE);
    // Sequential breaks wait for a replacement placement.
    Settings sequential = settings;
    sequential.sequential = true;
    decision = Decide(sequential, self, target, &crystal, 1, nullptr, 0, true);
    CHECK(decision.action == NONE);
}

// A latched placed crystal is broken on reach + self safety alone; target
// damage gated the placement, not the break. A safe in-range crystal wins over
// a placement and an unsafe self-damage crystal is never broken.
void LatchedBreakSafety()
{
    g_case = "latched break safety";
    Settings settings;
    settings.minDamage = 20.0;
    settings.maxSelfDamage = 6.0;
    settings.antiSuicide = true;
    const Actor self = MakeActor(0.5, 0.0, 0.5, 1.6, 20.0);
    // Target strafed out of the blast: target damage is far below minDamage.
    const Actor target = MakeActor(40.0, 0.0, 0.5, 1.6, 20.0);
    const BlockPosition base = { 2, -1, 0 };
    Candidate crystal = MakeCrystalCandidate(11, 2.5, 0.0, 0.5);
    crystal.exposureSelf = 0.05;
    crystal.exposureTarget = 0.05;
    CHECK(TargetDamage(crystal, target) < settings.minDamage);
    CHECK(BreakSafe(settings, crystal, self));
    CHECK(Viable(settings, crystal, false, self, target));
    // A good placement must not replace breaking the existing crystal.
    Candidate place = MakeBaseCandidate(base, target.feet);
    place.occupied = false;
    place.exposureSelf = 0.05;
    place.exposureTarget = 1.0;
    Decision decision = Decide(settings, self, target, &crystal, 1, &place, 1, true);
    CHECK(decision.action == BREAK && decision.entityId == 11);
    // The placement gate itself still requires target damage.
    CHECK(TargetDamage(place, target) < settings.minDamage);
    CHECK(!Viable(settings, place, true, self, target));
    // Self-damage / anti-suicide still gate the break.
    Candidate unsafe = MakeCrystalCandidate(12, 0.7, 0.0, 0.5);
    unsafe.exposureSelf = 1.0;
    CHECK(!BreakSafe(settings, unsafe, self));
    CHECK(Decide(settings, self, target, &unsafe, 1, nullptr, 0, true).action == NONE);
    Settings noAnti = settings;
    noAnti.antiSuicide = false;
    noAnti.maxSelfDamage = 1.0;
    CHECK(!BreakSafe(noAnti, unsafe, self));
}

void candidateRawTie()
{
    g_case = "break preferred on equal damage";
    Settings settings;
    settings.maxSelfDamage = 36.0;
    settings.antiSuicide = false;
    const Actor self = MakeActor(0.5, 0.0, 0.5, 1.6, 20.0);
    const Actor target = MakeActor(4.0, 0.0, 0.5, 1.6, 20.0);
    Candidate crystal = MakeCrystalCandidate(3, 4.5, 0.0, 0.5);
    crystal.exposureSelf = 0.02;
    crystal.exposureTarget = 1.0;
    Candidate base = MakeBaseCandidate(BaseUnder(target.feet), target.feet);
    base.occupied = false;
    base.exposureSelf = 0.02;
    base.exposureTarget = 1.0;
    CHECK(Near(TargetDamage(crystal, target), TargetDamage(base, target)));
    const Decision decision = Decide(settings, self, target, &crystal, 1, &base, 1, true);
    CHECK(decision.action == BREAK && decision.entityId == 3);
}

void UpperBoundPrefilter()
{
    g_case = "upper bound prefilter";
    Settings settings;
    const Actor self = MakeActor(0.5, 0.0, 0.5, 1.6, 20.0);
    const BlockPosition base = { 0, -1, 0 };
    // Walk the target away from one fixed cell. Wherever the prefilter rejects,
    // the ordinary gates with the same exposure-1.0 estimate must reject too:
    // the prefilter may only skip work, never a placement the gates would take.
    int rejected = 0;
    for (int step = 1; step <= 30; ++step) {
        const Actor target = MakeActor(0.5 + step * 0.5, 0.0, 0.5, 1.6, 20.0);
        Candidate candidate = MakeBaseCandidate(base, target.feet);
        candidate.occupied = false;
        candidate.exposureSelf = 0.0;
        if (PlausibleByUpperBound(settings, candidate, target)) {
            CHECK(Viable(settings, candidate, true, self, target));
            continue;
        }
        ++rejected;
        CHECK(!Viable(settings, candidate, true, self, target));
    }
    CHECK(rejected > 0);
    // A cell past the 12-block radius is rejected with no exact query at all.
    const Actor distant = MakeActor(40.0, 0.0, 0.5, 1.6, 20.0);
    Candidate far = MakeBaseCandidate(base, distant.feet);
    far.exposureSelf = 0.0;
    CHECK(Near(ExplosionDamage(
        std::sqrt(DistanceSquared(distant.feet, far.explosion)), 1.0), 0.0));
    CHECK(!PlausibleByUpperBound(settings, far, distant));
    CHECK(Decide(settings, self, distant, nullptr, 0, &far, 1, true).action == NONE);
}

// The look a client computes for a point, exercised on the angles the server
// would see, then the per-tick cap: a crystal 90 degrees away takes three passes
// at a 30 degree cap and may only be acted on one pass after the look arrives.
void RotationStepping()
{
    g_case = "rotation stepping";
    const Position eyes = { 0.0, 1.62, 0.0 };
    // Vanilla look: yaw grows clockwise from -Z, pitch is positive downwards.
    Angles look = AnglesTo(eyes, Position { 3.0, 1.62, 0.0 });
    CHECK(Near(look.yaw, -90.0));
    CHECK(Near(look.pitch, 0.0));
    look = AnglesTo(eyes, Position { 0.0, 1.62, -3.0 });
    CHECK(Near(std::fabs(look.yaw), 180.0));
    CHECK(Near(look.pitch, 0.0));
    CHECK(Near(AnglesTo(eyes, Position { 0.0, 4.62, 0.0 }).pitch, -90.0));
    CHECK(Near(AnglesTo(eyes, Position { 0.0, -1.38, 0.0 }).pitch, 90.0));
    CHECK(Near(AnglesTo(eyes, Position { 0.0, -1.38, -3.0 }).pitch, 45.0));
    // Wrapping is shortest-way: 179 and -179 are two degrees apart.
    CHECK(Near(std::fabs(AngleDifference(179.0, -179.0)), 2.0));
    CHECK(Near(WrapDegrees(370.0), 10.0));
    CHECK(Near(WrapDegrees(-190.0), 170.0));

    RotationState state;
    const Angles desired = { 90.0, 20.0 };
    // `applied` is the backend's count of packets that carried an angle. One extra
    // per simulated pass is what a live stamp does.
    long long applied = 0;
    // First pass: no commanded look is known yet, so it starts on target but
    // cannot act — nothing has carried that rotation yet.
    RotationStep step = StepRotation(state, desired, 30.0, ROTATION_TOLERANCE_DEGREES, 100, applied);
    CHECK(step.apply);
    CHECK(step.settled);
    CHECK(!step.act);
    CHECK(Near(step.angles.yaw, 90.0) && Near(step.angles.pitch, 20.0));
    ++applied;
    step = StepRotation(state, desired, 30.0, ROTATION_TOLERANCE_DEGREES, 101, applied);
    CHECK(step.act);
    // New target 90 degrees away with a 30 degree cap: 60, 30, 0.
    step = StepRotation(state, Angles { 0.0, 0.0 }, 30.0, ROTATION_TOLERANCE_DEGREES, 102, applied);
    CHECK(!step.act);
    CHECK(Near(step.angles.yaw, 60.0));
    CHECK(Near(step.angles.pitch, 40.0 / 3.0));
    ++applied;
    step = StepRotation(state, Angles { 0.0, 0.0 }, 30.0, ROTATION_TOLERANCE_DEGREES, 103, applied);
    CHECK(Near(step.angles.yaw, 30.0));
    CHECK(!step.act);
    ++applied;
    step = StepRotation(state, Angles { 0.0, 0.0 }, 30.0, ROTATION_TOLERANCE_DEGREES, 104, applied);
    CHECK(Near(step.angles.yaw, 0.0));
    CHECK(step.settled);
    CHECK(!step.act);   // settled this pass, so nothing has carried it yet
    ++applied;
    step = StepRotation(state, Angles { 0.0, 0.0 }, 30.0, ROTATION_TOLERANCE_DEGREES, 105, applied);
    CHECK(step.act);
    // The configured default cap (180) reaches any target in one pass, and still
    // takes the short way round.
    RotationState fast;
    StepRotation(fast, Angles { 90.0, 20.0 }, 180.0, ROTATION_TOLERANCE_DEGREES, 200, applied);
    ++applied;
    step = StepRotation(fast, Angles { -170.0, -60.0 }, 180.0, ROTATION_TOLERANCE_DEGREES, 201, applied);
    CHECK(Near(step.angles.yaw, 190.0));
    CHECK(Near(step.angles.pitch, -60.0));
    // Pitch never leaves the vanilla -90..90.
    RotationState low;
    StepRotation(low, Angles { 0.0, 80.0 }, 180.0, ROTATION_TOLERANCE_DEGREES, 300, applied);
    ++applied;
    step = StepRotation(low, Angles { 0.0, 89.0 }, 180.0, ROTATION_TOLERANCE_DEGREES, 301, applied);
    CHECK(step.angles.pitch <= 90.0 && step.settled);
    // The cap is per axis and it is ours: Meteor caps yaw only and sets pitch
    // straight to the target, so this pins the difference.
    RotationState pitchCap;
    StepRotation(pitchCap, Angles { 0.0, 0.0 }, 180.0, ROTATION_TOLERANCE_DEGREES, 400, applied);
    ++applied;
    step = StepRotation(pitchCap, Angles { 0.0, 60.0 }, 10.0, ROTATION_TOLERANCE_DEGREES, 401, applied);
    CHECK(Near(step.angles.pitch, 10.0));
    CHECK(!step.settled);
}

// A target that moves re-anchors instead of inheriting the settled tick, and an
// abandoned rotation (cell out of reach, crystal gone) starts over.
void RotationMovedAndAbandoned()
{
    g_case = "rotation moved and abandoned";
    RotationState state;
    long long applied = 0;
    const Angles first = { 90.0, 0.0 };
    StepRotation(state, first, 45.0, ROTATION_TOLERANCE_DEGREES, 10, applied);
    ++applied;
    RotationStep step = StepRotation(state, first, 45.0, ROTATION_TOLERANCE_DEGREES, 11, applied);
    CHECK(step.act);
    const Angles second = AnglesTo(Position { 0.5, 1.62, 0.5 }, Position { 4.5, 1.0, 0.5 });
    step = StepRotation(state, second, 45.0, ROTATION_TOLERANCE_DEGREES, 12, applied);
    CHECK(!step.act);
    CHECK(!step.settled);
    long long tick = 13;
    int guard = 0;
    while (!step.settled && guard++ < 10) {
        ++applied;
        step = StepRotation(state, second, 45.0, ROTATION_TOLERANCE_DEGREES, tick++, applied);
    }
    CHECK(step.settled);
    CHECK(guard <= 4);
    ++applied;
    step = StepRotation(state, second, 45.0, ROTATION_TOLERANCE_DEGREES, tick, applied);
    CHECK(step.act);
    // A move inside the tolerance is not a new target, but the delivery the action
    // consumed was for the previous command: a second action needs a fresh one.
    Angles nudged = second;
    nudged.yaw += 0.5;
    step = StepRotation(state, nudged, 45.0, ROTATION_TOLERANCE_DEGREES, tick, applied);
    CHECK(step.settled && !step.act);
    ++applied;
    step = StepRotation(state, nudged, 45.0, ROTATION_TOLERANCE_DEGREES, tick + 1, applied);
    CHECK(step.act);
    ++tick;
    AbandonRotation(state);
    CHECK(!state.active && !state.valid);
    step = StepRotation(state, first, 45.0, ROTATION_TOLERANCE_DEGREES, tick + 1, applied);
    CHECK(step.settled && !step.act);
}

// The action waits for a packet, not for a tick: a look that was only commanded
// never counts, which is the stationary-player and in-flight-packet case.
void RotationNeedsAppliedPacket()
{
    g_case = "rotation needs an applied packet";
    RotationState state;
    const Angles desired = { 40.0, -10.0 };
    long long applied = 7;
    RotationStep step = StepRotation(state, desired, 180.0, ROTATION_TOLERANCE_DEGREES, 10, applied);
    CHECK(step.apply && step.settled);
    CHECK(!step.act);
    // Many ticks later with no delivery: still no action.
    for (long long tick = 11; tick <= 30; ++tick) {
        step = StepRotation(state, desired, 180.0, ROTATION_TOLERANCE_DEGREES, tick, applied);
        CHECK(!step.act);
    }
    // One packet carrying the final angle is what unlocks it.
    ++applied;
    step = StepRotation(state, desired, 180.0, ROTATION_TOLERANCE_DEGREES, 31, applied);
    CHECK(step.act);
    // A target that moves resets the requirement: the packet that carried the old
    // angle must not satisfy the new one.
    const Angles moved = { 90.0, -10.0 };
    step = StepRotation(state, moved, 180.0, ROTATION_TOLERANCE_DEGREES, 32, applied);
    CHECK(step.settled);
    CHECK(!step.act);
    ++applied;
    step = StepRotation(state, moved, 180.0, ROTATION_TOLERANCE_DEGREES, 33, applied);
    CHECK(step.act);
}

// A target that never settles is abandoned instead of rotating forever, and stays
// abandoned for the cooldown.
void RotationDeadlineAbandons()
{
    g_case = "rotation deadline abandons";
    RotationState state;
    long long applied = 0;
    long long tick = 10;
    int passes = 0;
    bool abandoned = false;
    for (int i = 0; i < 200 && !abandoned; ++i) {
        // The target slides three degrees per pass while the cap allows one, so
        // the error never closes and the anchor keeps moving.
        const Angles desired = { i * 3.0, 0.0 };
        const RotationStep step = StepRotation(state, desired, 1.0, ROTATION_TOLERANCE_DEGREES, tick++, applied);
        ++applied;
        if (step.abandoned) abandoned = true;
        else if (step.apply) ++passes;
    }
    CHECK(abandoned);
    // The deadline counts stepping passes, not anchors: a target that re-anchors
    // every pass still runs out.
    CHECK(passes >= ROTATION_MAX_STEPPING_PASSES - 1);
    CHECK(passes <= ROTATION_MAX_STEPPING_PASSES + 1);
    // During the cooldown nothing is commanded and nothing may act.
    const RotationStep cooling = StepRotation(state, Angles { 0.0, 0.0 }, 180.0,
                                             ROTATION_TOLERANCE_DEGREES, tick, applied);
    CHECK(!cooling.apply);
    CHECK(!cooling.act);
    CHECK(!cooling.abandoned);
    // After it, a reachable target works again from scratch.
    const long long after = tick + ROTATION_COOLDOWN_PASSES;
    RotationStep fresh = StepRotation(state, Angles { 0.0, 0.0 }, 180.0,
                                      ROTATION_TOLERANCE_DEGREES, after, applied);
    CHECK(fresh.apply && fresh.settled && !fresh.act);
    ++applied;
    fresh = StepRotation(state, Angles { 0.0, 0.0 }, 180.0, ROTATION_TOLERANCE_DEGREES,
                         after + 1, applied);
    CHECK(fresh.act);
}

// The obsidian step is derived from the same coordinates the bridge reads: a
// cell whose support block is air needs one, a cell that already sits on
// obsidian does not, and no block is spent when the crystal could not go there.
void ObsidianBaseSequence()
{
    g_case = "obsidian base sequence";
    Settings settings;
    settings.maxSelfDamage = 36.0;
    settings.antiSuicide = false;
    const Actor self = MakeActor(0.5, 0.0, 0.5, 1.6, 20.0);
    const Actor target = MakeActor(4.0, 0.0, 0.5, 1.6, 20.0);
    const BlockPosition airCell = { 2, 0, 0 };      // support air, ground at y=-1
    const BlockPosition obbyCell = { 1, 0, 0 };
    Candidate air = MakeBaseCandidate(airCell, target.feet);
    air.exposureSelf = 0.02;
    air.exposureTarget = 1.0;
    SetSupport(air, SUPPORT_AIR);
    Candidate obby = MakeBaseCandidate(obbyCell, target.feet);
    obby.exposureSelf = 0.02;
    obby.exposureTarget = 1.0;
    SetSupport(obby, SUPPORT_OBSIDIAN);
    CHECK(!air.occupied && !obby.occupied);
    CHECK(Viable(settings, air, true, self, target));
    CHECK(Viable(settings, obby, true, self, target));

    BaseSequence sequence;
    // No support block, obsidian in the hotbar, crystal cell free and past the
    // gates: place the block.
    CHECK(PlanBaseStep(sequence, settings, false, true, true, true, airCell, 10, 2) == BASE_STEP_PLACE_BLOCK);
    RecordBasePlaced(sequence, airCell, 10);
    CHECK(sequence.pending);
    CHECK(sequence.attempts == 1);
    // The crystal never shares the block's tick: one pass of delay at minimum.
    CHECK(PlanBaseStep(sequence, settings, false, true, true, true, airCell, 11, 2) == BASE_STEP_NONE);
    // Still air after the delay: the server refused it. One retry, then done.
    CHECK(PlanBaseStep(sequence, settings, false, true, true, true, airCell, 12, 2) == BASE_STEP_PLACE_BLOCK);
    RecordBasePlaced(sequence, airCell, 12);
    CHECK(sequence.attempts == 2);
    CHECK(PlanBaseStep(sequence, settings, false, true, true, true, airCell, 15, 2) == BASE_STEP_NONE);
    CHECK(!sequence.pending);
    // The cell is now refused for a while and a transient Reset does not forget it:
    // forgetting is what turned a server-refused cell into an endless retry loop.
    sequence.Reset();
    CHECK(PlanBaseStep(sequence, settings, false, true, true, true, airCell, 16, 2) == BASE_STEP_NONE);
    CHECK(PlanBaseStep(sequence, settings, false, true, true, true, airCell, 17, 2) == BASE_STEP_NONE);
    // A neighbour is not affected by that cell's refusal.
    const BlockPosition neighbour = { airCell.x + 1, airCell.y, airCell.z };
    CHECK(PlanBaseStep(sequence, settings, false, true, true, true, neighbour, 18, 2) == BASE_STEP_PLACE_BLOCK);
    sequence.Reset();
    // After the expiry the cell is eligible again.
    CHECK(PlanBaseStep(sequence, settings, false, true, true, true, airCell,
       19 + BASE_DROP_EXPIRY_PASSES, 2) == BASE_STEP_PLACE_BLOCK);
    sequence.Reset();
    // Clear() is the reset that forgets drops: world change, disable, cache reset.
    DropBase(sequence, airCell, 200);
    CHECK(BaseDropped(sequence, airCell, 201));
    sequence.Clear();
    CHECK(!BaseDropped(sequence, airCell, 201));
    CHECK(PlanBaseStep(sequence, settings, false, true, true, true, airCell, 201, 2) == BASE_STEP_PLACE_BLOCK);
    sequence.Reset();
    // A different cell mid-sequence drops the old one instead of mixing delays.
    const BlockPosition otherCell = { 3, 0, 0 };
    CHECK(PlanBaseStep(sequence, settings, false, true, true, true, otherCell, 300, 2) == BASE_STEP_PLACE_BLOCK);
    RecordBasePlaced(sequence, otherCell, 300);
    CHECK(SameBase(sequence.base, otherCell));
    CHECK(PlanBaseStep(sequence, settings, false, true, true, true, airCell, 301, 2) == BASE_STEP_PLACE_BLOCK);
    CHECK(!SameBase(sequence.base, airCell));   // Reset kept no stale base.
    // The block landed: the next pass is the crystal step and the sequence ends.
    CHECK(PlanBaseStep(sequence, settings, true, true, true, true, airCell, 302, 2) == BASE_STEP_READY_FOR_CRYSTAL);
    CHECK(!sequence.pending);
    // No obsidian in the hotbar: skip, spend nothing.
    CHECK(PlanBaseStep(sequence, settings, false, false, true, true, airCell, 303, 2) == BASE_STEP_NONE);
    CHECK(!sequence.pending);
    // The future crystal would not pass the damage gates: do not spend a block.
    CHECK(PlanBaseStep(sequence, settings, false, true, true, false, airCell, 304, 2) == BASE_STEP_NONE);
    // The crystal cell's placement box is occupied: same answer.
    CHECK(PlanBaseStep(sequence, settings, false, true, false, true, airCell, 305, 2) == BASE_STEP_NONE);
    // The setting off means the module only uses pre-existing support blocks.
    Settings noObby = settings;
    noObby.obsidianBase = false;
    CHECK(PlanBaseStep(sequence, noObby, false, true, true, true, airCell, 306, 2) == BASE_STEP_NONE);

    // Decide prefers the cell that costs no block, even when the air cell would
    // hit harder; with only the air cell left it asks for the base step.
    Candidate both[2] = { air, obby };
    Decision decision = Decide(settings, self, target, nullptr, 0, both, 2, true);
    CHECK(decision.action == PLACE);
    CHECK(SameBase(decision.base, obbyCell));
    CHECK(!decision.needsBase);
    decision = Decide(settings, self, target, nullptr, 0, both, 1, true);
    CHECK(decision.action == PLACE);
    CHECK(SameBase(decision.base, airCell));
    CHECK(decision.needsBase);
    // With the setting off, an air cell is not a placement at all.
    decision = Decide(noObby, self, target, nullptr, 0, both, 1, true);
    CHECK(decision.action == NONE);
    // Target damage is what ranks the cells, so the preference above is a
    // preference and not a tie.
    CHECK(TargetDamage(air, target) > TargetDamage(obby, target));
}

// The exact consumer loop: the claim has to stay armed on the settling pass, or
// the counter never advances and the action never fires. This is the regression
// the round-7 review found (`stepping = !settled` released the claim before the
// final angle could be stamped).
void RotationSequenceKeepsClaim()
{
    g_case = "rotation sequence keeps the claim";
    RotationState state;
    const Angles desired = { 120.0, 15.0 };
    long long applied = 0;
    // Pass 1 commands the final angle (the first pass snaps it) and must keep the
    // claim: apply, settled, not yet allowed to act.
    RotationStep step = StepRotation(state, desired, 180.0, ROTATION_TOLERANCE_DEGREES, 10, applied);
    CHECK(step.apply && step.settled && !step.act);
    // Released claim, modelled as no delivery: the counter cannot advance, so the
    // action stays blocked. This is what the bug did.
    for (long long tick = 11; tick < 20; ++tick) {
        step = StepRotation(state, desired, 180.0, ROTATION_TOLERANCE_DEGREES, tick, applied);
        CHECK(!step.act);
    }
    // Kept claim, modelled as the walking frame stamping the angle.
    ++applied;
    step = StepRotation(state, desired, 180.0, ROTATION_TOLERANCE_DEGREES, 20, applied);
    CHECK(step.act);
    // One delivered packet authorizes exactly one action: the next pass has to
    // wait for a new stamp instead of reusing the same counter value.
    step = StepRotation(state, desired, 180.0, ROTATION_TOLERANCE_DEGREES, 21, applied);
    CHECK(step.apply && step.settled && !step.act);
    ++applied;
    step = StepRotation(state, desired, 180.0, ROTATION_TOLERANCE_DEGREES, 22, applied);
    CHECK(step.act);
}

// The state survives an action, so a second target steps from the last commanded
// angle at the same cap instead of snapping to the new target.
void RotationKeepsCapAcrossTargets()
{
    g_case = "rotation keeps the cap across targets";
    RotationState state;
    long long applied = 0;
    const Angles first = { 0.0, 0.0 };
    StepRotation(state, first, 10.0, ROTATION_TOLERANCE_DEGREES, 10, applied);
    ++applied;
    RotationStep step = StepRotation(state, first, 10.0, ROTATION_TOLERANCE_DEGREES, 11, applied);
    CHECK(step.act);
    // A second target 90 degrees away is stepped, never snapped: 10 per pass.
    const Angles second = { 90.0, 0.0 };
    step = StepRotation(state, second, 10.0, ROTATION_TOLERANCE_DEGREES, 12, applied);
    CHECK(!step.settled);
    CHECK(Near(step.angles.yaw, 10.0));
    int guard = 0;
    while (!step.settled && guard++ < 20) {
        ++applied;
        step = StepRotation(state, second, 10.0, ROTATION_TOLERANCE_DEGREES, 13 + guard, applied);
    }
    CHECK(step.settled);
    CHECK(guard >= 8 && guard <= 9);   // 90 degrees at 10 per pass
    ++applied;
    step = StepRotation(state, second, 10.0, ROTATION_TOLERANCE_DEGREES, 40, applied);
    CHECK(step.act);
}

// A pending selection only completes if the caller still wants that slot: an
// obsidian step that turns into a crystal step must not use the obsidian.
void TransactionSlotFlip()
{
    g_case = "transaction slot flip";
    Transaction tx;
    // Obsidian selected for the block step.
    CHECK(AdvanceTransaction(tx, true, true, false, 10, 0, 3, 2) == SELECT_SLOT);
    CHECK(tx.Pending() && tx.slot == 3);
    // The plan flipped to the crystal slot before the use: refuse, do not use.
    CHECK(AdvanceTransaction(tx, true, true, false, 12, 3, 5, 2) == WAIT);
    CHECK(!tx.Pending());
    // Reverse: crystal selected, the caller now wants the obsidian.
    CHECK(AdvanceTransaction(tx, true, true, false, 20, 0, 5, 2) == SELECT_SLOT);
    CHECK(tx.Pending() && tx.slot == 5);
    CHECK(AdvanceTransaction(tx, true, true, false, 22, 5, 3, 2) == WAIT);
    CHECK(!tx.Pending());
    // The same intent still completes after the delay.
    CHECK(AdvanceTransaction(tx, true, true, false, 30, 0, 3, 2) == SELECT_SLOT);
    CHECK(AdvanceTransaction(tx, true, true, false, 32, 3, 3, 2) == USE_ITEM);
}

void PlacementPreviewGeometry()
{
    g_case = "placement preview follows the active click face";
    PlacementPreview plan = {};
    CHECK(!plan.Visible(0));
    plan = PlacementPreview{{-4, -12, 9}, true, 250};
    CHECK(plan.Visible(249));
    CHECK(!plan.Visible(250));
    CHECK(Near(plan.ClickPoint().x, -3.5));
    CHECK(Near(plan.ClickPoint().y, -12.0));
    CHECK(Near(plan.ClickPoint().z, 9.5));
    plan.blockFirst = false;
    CHECK(Near(plan.ClickPoint().y, -11.0));
}

void PrepareDuringSwap()
{
    g_case = "look overlaps selection but use waits for delivery";
    for (int delay : {0, 1, 2, 5}) {
        Transaction tx;
        RotationState look;
        const Angles aim(45, 20);
        const int ready = 10 + std::max(2, delay);
        CHECK(AdvanceTransaction(tx, true, true, false, 10, 0, 3, delay) == SELECT_SLOT);
        for (int tick = 11; tick < ready; ++tick) {
            CHECK(AdvanceTransaction(tx, true, true, false, tick, 3, 3, delay) == WAIT);
            CHECK(PrepareSwapLook(tx.selectedTick, tick, delay) == (tick == ready - 1));
            if (PrepareSwapLook(tx.selectedTick, tick, delay))
                CHECK(!StepRotation(look, aim, 180, 1, tick, 8).act);
        }
        CHECK(AdvanceTransaction(tx, true, true, false, ready, 3, 3, delay) == USE_ITEM);
        CHECK(!StepRotation(look, aim, 180, 1, ready, 8).act);
        CHECK(StepRotation(look, aim, 180, 1, ready, 9).act);
        CHECK(DeferUse(tx, 3, ready));
        CHECK(AdvanceTransaction(tx, true, true, false, ready, 3, 3, delay) == WAIT);
        CHECK(AdvanceTransaction(tx, true, true, false, ready + 1, 3, 3, delay) == USE_ITEM);
    }
}

void SlotTransaction()
{
    g_case = "slot transaction";
    Transaction tx;
    CHECK(AdvanceTransaction(tx, true, true, true, 10, 0, 3, 0) == WAIT);
    CHECK(!tx.Pending());
    CHECK(AdvanceTransaction(tx, true, true, false, 10, 0, 3, 0) == SELECT_SLOT);
    CHECK(tx.Pending());
    CHECK(AdvanceTransaction(tx, true, true, false, 10, 3, 3, 0) == WAIT);
    CHECK(AdvanceTransaction(tx, true, true, false, 11, 3, 3, 0) == WAIT);
    CHECK(AdvanceTransaction(tx, true, true, true, 12, 3, 3, 0) == WAIT);
    CHECK(tx.Pending());   // A conflict does not drop ownership.
    CHECK(AdvanceTransaction(tx, true, true, false, 13, 3, 3, 0) == USE_ITEM);
    CHECK(!tx.Pending());
    CHECK(AdvanceTransaction(tx, true, true, false, 13, 3, 3, 0) == WAIT);
    CHECK(AdvanceTransaction(tx, true, true, false, 14, 0, 3, 0) == SELECT_SLOT);
    CHECK(AdvanceTransaction(tx, true, true, false, 15, 2, 3, 0) == WAIT);
    CHECK(!tx.Pending());  // Lost selection cancels instead of using the wrong item.
    CHECK(AdvanceTransaction(tx, true, true, false, 16, 0, 3, 0) == SELECT_SLOT);
    CHECK(AdvanceTransaction(tx, false, true, false, 17, 3, 3, 0) == WAIT);
    CHECK(!tx.Pending());
    CHECK(AdvanceTransaction(tx, true, true, false, 18, 0, 3, 0) == SELECT_SLOT);
    CHECK(AdvanceTransaction(tx, true, false, false, 19, 3, 3, 0) == WAIT);
    CHECK(!tx.Pending());
    CHECK(AdvanceTransaction(tx, true, true, false, 20, 0, 3, 0) == SELECT_SLOT);
    CHECK(AdvanceTransaction(tx, true, true, false, 1, 3, 3, 0) == WAIT);
    CHECK(!tx.Pending());  // Tick counter wrapped or the world was replaced.
    CHECK(AdvanceTransaction(tx, true, true, false, 21, 0, -1, 0) == WAIT);
    CHECK(!tx.Pending());  // No crystal in the hotbar.
    CHECK(AdvanceTransaction(tx, true, true, false, 22, 3, 3, 5) == USE_ITEM);
    CHECK(AdvanceTransaction(tx, true, true, false, 23, 3, 3, 5) == USE_ITEM);
    CHECK(AdvanceTransaction(tx, true, true, false, 28, 3, 3, 5) == USE_ITEM);
}

void LatchedPlacementTargetDamageGate()
{
    g_case = "latched placement target damage gate";
    Settings settings;
    const Actor target = MakeActor(4.0, 0.0, 0.5, 1.6, 20.0, 20, 8.0);
    const BlockPosition base = { 2, -1, 0 };
    Candidate check = MakeBaseCandidate(base, target.feet);
    check.exposureSelf = 0.05;
    check.exposureTarget = 0.55;
    CHECK(TargetPassesGate(settings, check, target));
    // Target stepped behind cover: live exposure drops below the damage gate.
    check.exposureTarget = 0.05;
    CHECK(TargetDamage(check, target) < settings.minDamage);
    CHECK(!TargetPassesGate(settings, check, target));
    // Target moved out of the blast radius.
    check.exposureTarget = 0.55;
    const Actor far = MakeActor(30.0, 0.0, 0.5, 1.6, 20.0, 20, 8.0);
    CHECK(!TargetPassesGate(settings, check, far));
    // Face place lowers the gate only while the live target is hurt.
    Settings face = settings;
    face.facePlace = true;
    face.antiSuicide = false;
    face.maxSelfDamage = 36.0;
    Candidate farCell = MakeBaseCandidate(BlockPosition{ 0, -1, 0 }, Position{ 11.5, 0.0, 0.5 });
    farCell.exposureSelf = 0.02;
    farCell.exposureTarget = 0.80;
    const Actor healthy = MakeActor(11.5, 0.0, 0.5, 1.6, 20.0);
    const Actor hurt = MakeActor(11.5, 0.0, 0.5, 1.6, 8.0);
    CHECK(!TargetPassesGate(face, farCell, healthy));
    CHECK(TargetPassesGate(face, farCell, hurt));
}

void PlacementAimAndRestorePolicy()
{
    g_case = "placement aim face, heuristic score, defer use, and restore policy";
    const BlockPosition base = { 1, 64, 1 };
    const Position obsAim = PreferredPlaceAim(Position{ 1.5, 66.0, 1.5 }, base, true);
    CHECK(std::fabs(obsAim.x - 1.5) < 1e-6 && std::fabs(obsAim.y - 64.0) < 1e-6 && std::fabs(obsAim.z - 1.5) < 1e-6);
    const Position topAim = PreferredPlaceAim(Position{ 1.5, 66.0, 1.5 }, base, false);
    CHECK(std::fabs(topAim.y - 65.0) < 1e-6);
    const Position sideAim = PreferredPlaceAim(Position{ 4.5, 64.5, 1.5 }, base, false);
    CHECK(std::fabs(sideAim.x - 2.0) < 1e-6 && std::fabs(sideAim.y - 64.5) < 1e-6);

    const Position selfFeet = { 0.0, 64.0, 0.0 };
    const Position targetFeet = { 4.0, 64.0, 0.0 };
    const double nearTarget = CandidateHeuristicScore(Position{ 4.0, 64.0, 0.0 }, selfFeet, targetFeet);
    const double nearSelf = CandidateHeuristicScore(Position{ 0.5, 64.0, 0.0 }, selfFeet, targetFeet);
    CHECK(nearTarget < nearSelf);

    CHECK(!ShouldRestoreOwnedSlot(0, 4, true, false, false, 20, 10, 2));
    CHECK(!ShouldRestoreOwnedSlot(0, 4, false, true, false, 20, 10, 2));
    CHECK(!ShouldRestoreOwnedSlot(0, 4, false, false, true, 20, 10, 2));
    CHECK(!ShouldRestoreOwnedSlot(0, 4, false, false, false, 12, 10, 2));
    CHECK(ShouldRestoreOwnedSlot(0, 4, false, false, false, 14, 10, 2));
    CHECK(!ShouldRestoreOwnedSlot(9, 4, false, false, false, 14, 10, 2));
    CHECK(!ShouldRestoreOwnedSlot(0, 9, false, false, false, 14, 10, 2));
    CHECK(OwnershipMismatchClearsRestore(0, 4, 2));
    CHECK(!OwnershipMismatchClearsRestore(0, 4, 4));
    CHECK(!OwnershipMismatchClearsRestore(0, 4, -1));

    Transaction tx;
    CHECK(AdvanceTransaction(tx, true, true, false, 10, 0, 4, 2) == SELECT_SLOT);
    CHECK(AdvanceTransaction(tx, true, true, false, 12, 4, 4, 2) == USE_ITEM);
    CHECK(!tx.Pending());
    CHECK(DeferUse(tx, 4, 12));
    CHECK(tx.Pending() && tx.slot == 4 && tx.lastDeferTick == 12);
    CHECK(!AgeGuardResetsPending(tx, true, 13, 2));
    CHECK(AgeGuardResetsPending(tx, true, 17, 2));
    CHECK(AdvanceTransaction(tx, true, true, false, 13, 4, 4, 2) == USE_ITEM);
    CompleteTransactionUse(tx);
    CHECK(tx.deferCount == 0 && tx.lastDeferTick == -1);
}

void TransactionInFlightSelect()
{
    g_case = "in-flight hotbar select";
    // SELECT_SLOT committed on the client thread but the live slot still reads
    // the old value: wait without dropping the transaction or restore ownership.
    Transaction tx;
    CHECK(AdvanceTransaction(tx, true, true, false, 10, 0, 4, 2) == SELECT_SLOT);
    CHECK(tx.Pending() && tx.slot == 4 && tx.originalSlot == 0);
    CHECK(NoteSelectInFlight(tx, 10));
    CHECK(tx.selectPending);
    CHECK(AdvanceTransaction(tx, true, true, false, 11, 0, 4, 2) == WAIT);
    CHECK(tx.Pending() && tx.selectPending);
    CHECK(ObservePendingSelect(tx, 0, 12) == PENDING_SELECT_WAIT);
    CHECK(tx.Pending() && tx.selectPending);

    // The handler finally writes the wanted slot: ownership is confirmed and
    // the swap delay counts from the observation tick.
    Transaction observed = tx;
    CHECK(ObservePendingSelect(observed, 4, 12) == PENDING_SELECT_OBSERVED);
    CHECK(!observed.selectPending && observed.Pending() && observed.selectedTick == 12);
    CHECK(!OwnershipMismatchClearsRestore(0, 4, 4));
    CHECK(AdvanceTransaction(observed, true, true, false, 13, 4, 4, 2) == WAIT);
    CHECK(AdvanceTransaction(observed, true, true, false, 14, 4, 4, 2) == USE_ITEM);
    CHECK(!observed.Pending());
    CHECK(ShouldRestoreOwnedSlot(0, 4, false, false, false, 18, 14, 2));

    // AdvanceTransaction itself observes the committed slot too.
    Transaction autoObserved = tx;
    CHECK(AdvanceTransaction(autoObserved, true, true, false, 12, 4, 4, 2) == WAIT);
    CHECK(!autoObserved.selectPending && autoObserved.Pending());
    CHECK(AdvanceTransaction(autoObserved, true, true, false, 13, 4, 4, 2) == WAIT);
    CHECK(AdvanceTransaction(autoObserved, true, true, false, 14, 4, 4, 2) == USE_ITEM);

    // A third live slot is the player's manual choice: cancel the pending
    // transaction and give up restore ownership instead of overwriting it.
    Transaction userChanged = tx;
    CHECK(ObservePendingSelect(userChanged, 2, 12) == PENDING_SELECT_USER_CHANGED);
    CHECK(!userChanged.Pending() && !userChanged.selectPending && userChanged.slot == -1);
    CHECK(OwnershipMismatchClearsRestore(0, 4, 2));
    Transaction advancedUser = tx;
    CHECK(AdvanceTransaction(advancedUser, true, true, false, 12, 2, 4, 2) == WAIT);
    CHECK(!advancedUser.Pending() && !advancedUser.selectPending);

    // Waiting forever is bounded: still on the original slot times out.
    Transaction stalled = tx;
    CHECK(ObservePendingSelect(stalled, 0, 10 + SELECT_IN_FLIGHT_MAX_TICKS) == PENDING_SELECT_WAIT);
    CHECK(ObservePendingSelect(stalled, 0, 10 + SELECT_IN_FLIGHT_MAX_TICKS + 1) ==
          PENDING_SELECT_TIMED_OUT);
    CHECK(!stalled.Pending() && stalled.slot == -1);

    // Paused/disabled cleanup can run with the game tick unavailable or frozen:
    // the wall-clock bound still releases the pending select.
    Transaction paused;
    CHECK(AdvanceTransaction(paused, true, true, false, 10, 0, 4, 2) == SELECT_SLOT);
    CHECK(NoteSelectInFlight(paused, 10, 5000ULL));
    CHECK(ObservePendingSelect(paused, 0, 0, SELECT_IN_FLIGHT_MAX_TICKS, 5000ULL) ==
          PENDING_SELECT_WAIT);
    CHECK(ObservePendingSelect(paused, 0, 0, SELECT_IN_FLIGHT_MAX_TICKS,
          5000ULL + SELECT_IN_FLIGHT_MAX_MS) == PENDING_SELECT_WAIT);
    CHECK(ObservePendingSelect(paused, 0, 0, SELECT_IN_FLIGHT_MAX_TICKS,
          5000ULL + SELECT_IN_FLIGHT_MAX_MS + 1) == PENDING_SELECT_TIMED_OUT);
    CHECK(!paused.Pending() && !paused.selectPending);

    // Disabled restore retries are bounded so a rejected write cannot wedge.
    Transaction restore;
    for (int attempt = 0; attempt < DISABLED_RESTORE_MAX_ATTEMPTS - 1; ++attempt) {
        CHECK(!NoteRestoreFailure(restore));
    }
    CHECK(NoteRestoreFailure(restore));
    CHECK(restore.restoreAttempts == DISABLED_RESTORE_MAX_ATTEMPTS);
    restore.Reset();
    CHECK(restore.restoreAttempts == 0);
}

void CrystalEdgeAimHitsBox()
{
    g_case = "crystal edge aim hits the live box";
    // Manual aim can land on the crystal AABB edge far more than the 3-degree
    // center tolerance away from its center, while still hitting the box
    // within reach. The client-thread attack validation must accept this.
    const Position eyes = { 0.0, 1.6, 1.0 };
    const double box[] = { 2.0, 0.0, 0.0, 4.0, 2.0, 2.0 };
    const Position center = { 3.0, 1.0, 1.0 };
    const Position edge = { 2.0, 1.9, 1.0 };
    const Angles toCenter = AnglesTo(eyes, center);
    const Angles toEdge = AnglesTo(eyes, edge);
    CHECK(std::fabs(AngleDifference(toCenter.yaw, toEdge.yaw)) > 3.0 ||
          std::fabs(toCenter.pitch - toEdge.pitch) > 3.0);
    CHECK(HitsBox(eyes, toCenter, 5.0, box));
    CHECK(HitsBox(eyes, toEdge, 5.0, box));
    CHECK(!HitsBox(eyes, Angles{ 0.0, 0.0 }, 5.0, box));
    // A stale worker look can miss while the live camera look hits (or the
    // reverse). Manual aim validation must therefore test the live look ray.
    const Angles staleAway = AnglesTo(eyes, Position{ 0.0, 1.6, 10.0 });
    CHECK(!HitsBox(eyes, staleAway, 5.0, box));
    CHECK(HitsBox(eyes, toEdge, 5.0, box));
}

void RotationDriftAt180CapAbandons()
{
    g_case = "drifting target at 180 cap still hits abandon deadline";
    RotationState state;
    long long applied = 0;
    long long tick = 10;
    bool abandoned = false;
    int snapped = 0;
    for (int i = 0; i < 100 && !abandoned; ++i) {
        const Angles desired = { i * 3.0, 0.0 };
        const RotationStep step = StepRotation(state, desired, 180.0,
                                               ROTATION_TOLERANCE_DEGREES, tick++, applied);
        ++applied;
        CHECK(!step.act);
        if (step.abandoned) abandoned = true;
        else if (step.settled) ++snapped;
    }
    CHECK(abandoned);
    CHECK(snapped == ROTATION_MAX_STEPPING_PASSES);
    const RotationStep cooling = StepRotation(state, Angles { 0.0, 0.0 }, 180.0,
                                              ROTATION_TOLERANCE_DEGREES, tick, applied);
    CHECK(!cooling.apply && !cooling.act && !cooling.abandoned);
    const long long after = tick + ROTATION_COOLDOWN_PASSES;
    RotationStep fresh = StepRotation(state, Angles { 0.0, 0.0 }, 180.0,
                                      ROTATION_TOLERANCE_DEGREES, after, applied);
    CHECK(fresh.apply && fresh.settled && !fresh.act);
    ++applied;
    fresh = StepRotation(state, Angles { 0.0, 0.0 }, 180.0,
                         ROTATION_TOLERANCE_DEGREES, after + 1, applied);
    CHECK(fresh.act);
}

void PlaceAimPointsAndBlockFace()
{
    g_case = "multi-point placement aims and face ray validation";
    const BlockPosition base = { 4, 64, 0 };
    const Position eyes = { 0.5, 66.0, 0.5 };
    Position obsPoints[12];
    const std::size_t obsCount = CollectPlaceAimPoints(eyes, base, true, obsPoints, 12);
    CHECK(obsCount == 5);
    CHECK(Near(obsPoints[0].x, 4.5) && Near(obsPoints[0].y, 64.0) && Near(obsPoints[0].z, 0.5));
    for (std::size_t i = 0; i < obsCount; ++i) {
        CHECK(Near(obsPoints[i].y, 64.0));
        CHECK(obsPoints[i].x > 4.0 && obsPoints[i].x < 5.0);
        CHECK(obsPoints[i].z > 0.0 && obsPoints[i].z < 1.0);
    }

    Position crystalPoints[12];
    const std::size_t crystalCount = CollectPlaceAimPoints(eyes, base, false, crystalPoints, 12);
    CHECK(crystalCount >= 6);
    const Position preferred = PreferredPlaceAim(eyes, base, false);
    CHECK(Near(crystalPoints[0].x, preferred.x) &&
          Near(crystalPoints[0].y, preferred.y) &&
          Near(crystalPoints[0].z, preferred.z));
    for (std::size_t i = 0; i < crystalCount; ++i) {
        for (std::size_t j = i + 1; j < crystalCount; ++j) {
            const bool dup = Near(crystalPoints[i].x, crystalPoints[j].x) &&
                             Near(crystalPoints[i].y, crystalPoints[j].y) &&
                             Near(crystalPoints[i].z, crystalPoints[j].z);
            CHECK(!dup);
        }
    }

    // Normal strafe (~3 deg yaw shift at ~4 blocks) keeps the previous tick's
    // delivered angle hitting the UP face even when PlacementHitAligned fails.
    const BlockPosition support = { 4, 63, 0 };
    const Position oldContact = { 4.5, 64.0, 0.5 };
    const Angles delivered = AnglesTo(eyes, oldContact);
    const Position strafedEyes = { 0.5, 66.0, 0.72 };
    CHECK(HitsBlockFace(eyes, delivered, 5.0, support, true, 0, 1, 0));
    CHECK(HitsBlockFace(strafedEyes, delivered, 5.0, support, true, 0, 1, 0));
    CHECK(!HitsBlockFace(strafedEyes, delivered, 2.0, support, true, 0, 1, 0));
    // Side-face hit is accepted when no specific normal is required, rejected for UP.
    const Position sideEyes = { 2.0, 63.5, 0.5 };
    const Angles sideLook = AnglesTo(sideEyes, Position{ 4.0, 63.5, 0.5 });
    CHECK(HitsBlockFace(sideEyes, sideLook, 4.5, support, false, 0, 0, 0));
    CHECK(!HitsBlockFace(sideEyes, sideLook, 4.5, support, true, 0, 1, 0));
    // Negative-axis face normals (-X, -Y, -Z) and +X/+Z.
    CHECK(HitsBlockFace(sideEyes, sideLook, 4.5, support, true, -1, 0, 0));
    CHECK(!HitsBlockFace(sideEyes, sideLook, 4.5, support, true, 1, 0, 0));
    const Position underEyes = { 4.5, 61.5, 0.5 };
    const Angles underLook = AnglesTo(underEyes, Position{ 4.5, 63.0, 0.5 });
    CHECK(HitsBlockFace(underEyes, underLook, 4.5, support, true, 0, -1, 0));
    const Position northEyes = { 4.5, 63.5, -2.0 };
    const Angles northLook = AnglesTo(northEyes, Position{ 4.5, 63.5, 0.0 });
    CHECK(HitsBlockFace(northEyes, northLook, 4.5, support, true, 0, 0, -1));
    // Exact edge tie where -X and +Y enter at the same ray parameter prefers UP.
    const Position edgeEyes = { 3.0, 65.0, 0.5 };
    const Angles edgeLook = AnglesTo(edgeEyes, Position{ 4.0, 64.0, 0.5 });
    CHECK(HitsBlockFace(edgeEyes, edgeLook, 4.5, support, true, 0, 1, 0));
    // Ray starting inside the block has no exterior entry face.
    CHECK(!HitsBlockFace(Position{ 4.5, 63.5, 0.5 }, Angles{ 0.0, 0.0 }, 4.5, support, false, 0, 0, 0));
    CHECK(!HitsBlockFace(sideEyes, Angles{ 0.0, 0.0 }, 4.5, support, false, 0, 0, 0));
}

void RotationActionResetsUnactedAndCooldownSurvivesReset()
{
    g_case = "unacted pass reset, cooldown survives Reset, and multi-tick swap prepare";
    RotationState state;
    long long applied = 0;
    long long tick = 100;
    // Complete > ROTATION_MAX_STEPPING_PASSES distinct actions: each act resets
    // unactedPasses so legitimate repeated retargets never enter cooldown.
    for (int i = 0; i < ROTATION_MAX_STEPPING_PASSES + 10; ++i) {
        const Angles target = { (i % 2 == 0) ? 0.0 : 20.0, 0.0 };
        RotationStep s = StepRotation(state, target, 180.0, ROTATION_TOLERANCE_DEGREES, tick++, applied);
        CHECK(!s.abandoned && s.apply && s.settled && !s.act);
        ++applied;
        s = StepRotation(state, target, 180.0, ROTATION_TOLERANCE_DEGREES, tick++, applied);
        CHECK(!s.abandoned && s.act);
        CHECK(state.unactedPasses == 0);
    }
    // Abandon via continuous drift, then verify Reset() keeps cooldownUntilTick.
    bool abandoned = false;
    for (int i = 0; i < ROTATION_MAX_STEPPING_PASSES + 5 && !abandoned; ++i) {
        const Angles drift = { i * 5.0, 0.0 };
        RotationStep s = StepRotation(state, drift, 180.0, ROTATION_TOLERANCE_DEGREES, tick++, applied);
        ++applied;
        abandoned = s.abandoned;
    }
    CHECK(abandoned);
    const long long coolUntil = state.cooldownUntilTick;
    CHECK(coolUntil > tick);
    AbandonRotation(state); // calls Reset(), must preserve cooldownUntilTick
    CHECK(state.cooldownUntilTick == coolUntil);
    const RotationStep blocked = StepRotation(state, Angles{ 0.0, 0.0 }, 180.0,
                                              ROTATION_TOLERANCE_DEGREES, tick, applied);
    CHECK(!blocked.apply && !blocked.act && !blocked.abandoned);

    // Multi-tick pre-aim helper used by AutoCrystal during delay > 2 ticks.
    CHECK(!ShouldPrepareSwapLook(10, 10, 4));
    CHECK(ShouldPrepareSwapLook(10, 11, 4));
    CHECK(ShouldPrepareSwapLook(10, 12, 4));
    CHECK(ShouldPrepareSwapLook(10, 13, 4));
    CHECK(!ShouldPrepareSwapLook(10, 14, 4));
    CHECK(ShouldPrepareSwapLook(10, 11, 0));
    CHECK(!ShouldPrepareSwapLook(10, 12, 0));

    // A 4-8 degree off-center delivered ray still intersects the live crystal
    // AABB within reach measured to the nearest box point (break hitMatches).
    const Position eyes = { 0.0, 1.62, 0.0 };
    const double box[] = { 3.0, 0.0, -1.0, 5.0, 2.0, 1.0 };
    const Position center = { 4.0, 1.0, 0.0 };
    const Position offCenter = { 3.0, 1.0, 0.45 };
    const Angles toCenter = AnglesTo(eyes, center);
    const Angles delivered = AnglesTo(eyes, offCenter);
    const double yawDelta = std::fabs(AngleDifference(toCenter.yaw, delivered.yaw));
    CHECK(yawDelta > 4.0 && yawDelta < 12.0);
    const Position nearestEye = {
        Clamp(eyes.x, box[0], box[3]),
        Clamp(eyes.y, box[1], box[4]),
        Clamp(eyes.z, box[2], box[5]),
    };
    CHECK(DistanceSquared(eyes, nearestEye) <= 4.5 * 4.5);
    CHECK(HitsBox(eyes, delivered, 4.5, box));
}

} // namespace

int main()
{
    g_case = "placement uses the ray contact, including manual edge hits";
    const Position origin = {0.5, 2.62, 0.5}, edge = {2.02, 1, .95}, center = {2.5, 1, .5};
    const Angles manual = AnglesTo(origin, edge);
    CHECK(PlacementHitAligned(origin, edge, manual, 4.5, 3));
    CHECK(!PlacementHitAligned(origin, center, manual, 4.5, 3));
    CHECK(!PlacementHitAligned(origin, edge, manual, 1, 3));
    CHECK(!PlacementHitAligned(Position{.5, 2.62, 1.5}, edge, manual, 4.5, 3));

    g_case = "live crystal bounds and delivered ray";
    const Position eyes = {1, 3, 0};
    const double box[] = {2, 0, 1, 4, 2, 3};
    const Angles look = AnglesTo(eyes, Position{3, 1, 2});
    CHECK(HitsBox(eyes, look, 4, box));
    CHECK(!HitsBox(eyes, look, 1, box));
    CHECK(!HitsBox(eyes, Angles{0, 0}, 5, box));
    const double moved[] = {2, 0, -3, 4, 2, -1};
    CHECK(!HitsBox(eyes, look, 4, moved));
    RotationState delivery;
    StepRotation(delivery, look, 180, 1, 4, 8);
    CHECK(!StepRotation(delivery, look, 180, 1, 4, 9).act);
    CHECK(StepRotation(delivery, look, 180, 1, 5, 9).act);
    ExplosionFormula();
    Mitigation();
    EpfMitigation();
    AnchorAuraUsesSharedMitigation();
    ExposureEndToEnd();
    ExposureBoundary();
    PlacementRecovery();
    IndependentGates();
    FacePlaceFromCoordinates();
    OccupancyFromBaseGeometry();
    ReachAndDecide();
    LatchedBreakSafety();
    candidateRawTie();
    UpperBoundPrefilter();
    RotationStepping();
    RotationMovedAndAbandoned();
    RotationNeedsAppliedPacket();
    RotationDeadlineAbandons();
    RotationSequenceKeepsClaim();
    RotationKeepsCapAcrossTargets();
    ObsidianBaseSequence();
    TransactionSlotFlip();
    PlacementPreviewGeometry();
    PrepareDuringSwap();
    SlotTransaction();
    PlacementAimAndRestorePolicy();
    TransactionInFlightSelect();
    CrystalEdgeAimHitsBox();
    LatchedPlacementTargetDamageGate();
    RotationDriftAt180CapAbandons();
    PlaceAimPointsAndBlockFace();
    RotationActionResetsUnactedAndCooldownSurvivesReset();

    if (g_failures != 0) {
        std::printf("%d assertion(s) failed\n", g_failures);
        return 1;
    }
    std::printf("auto_crystal_core: all cases passed\n");
    return 0;
}
