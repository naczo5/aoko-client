#include <cmath>
#include <cstdlib>
#include <iostream>
#include <string>
#include <vector>
#include "../src/main/cpp/block_in_core.h"

static int g_failures = 0;

static void ExpectBool(bool expected, bool actual, const char* message)
{
    if (expected != actual) {
        std::cerr << "FAIL: " << message << " expected=" << (expected ? "true" : "false")
                  << " actual=" << (actual ? "true" : "false") << std::endl;
        ++g_failures;
    }
}

static void ExpectInt(int expected, int actual, const char* message)
{
    if (expected != actual) {
        std::cerr << "FAIL: " << message << " expected=" << expected
                  << " actual=" << actual << std::endl;
        ++g_failures;
    }
}

static void ExpectNear(double expected, double actual, double tolerance, const char* message)
{
    if (std::fabs(expected - actual) > tolerance) {
        std::cerr << "FAIL: " << message << " expected=" << expected
                  << " actual=" << actual << std::endl;
        ++g_failures;
    }
}

static bool NearPos(const blockin::BlockPos& a, const blockin::BlockPos& b)
{
    return blockin::SamePos(a, b);
}

static bool NearVec(const blockin::Vec3& a, const blockin::Vec3& b)
{
    return std::fabs(a.x - b.x) < 1e-9 && std::fabs(a.y - b.y) < 1e-9 &&
           std::fabs(a.z - b.z) < 1e-9;
}

static int KindWithSolid(const std::vector<blockin::BlockPos>& solids,
                         const blockin::BlockPos& cell)
{
    for (size_t i = 0; i < solids.size(); ++i) {
        if (blockin::SamePos(solids[i], cell)) return 1;
    }
    return 0;
}

static void AddFloorUnderWallColumns(std::vector<blockin::BlockPos>& solids,
                                     const blockin::BlockPos& origin)
{
    solids.push_back(blockin::BlockPos(origin.x, origin.y - 1, origin.z + 1));
    solids.push_back(blockin::BlockPos(origin.x + 1, origin.y - 1, origin.z));
    solids.push_back(blockin::BlockPos(origin.x - 1, origin.y - 1, origin.z));
    solids.push_back(blockin::BlockPos(origin.x, origin.y - 1, origin.z - 1));
}

int main()
{
    using namespace blockin;

    // Roof pass, straight path: support two cells east of the seed. The queue
    // is reconstructed from support toward the seed and the last target places
    // the cell directly above the player's head.
    {
        std::vector<BlockPos> solids;
        solids.push_back(BlockPos(2, 66, 0));
        auto kind = [&](const BlockPos& c) { return KindWithSolid(solids, c); };
        PlacementTarget out[kMaxTargets];
        const int count = BuildRoofTargets(BlockPos(0, 64, 0), 2, kind, out, kMaxTargets);
        ExpectInt(2, count, "straight roof path has two targets");
        if (count == 2) {
            ExpectBool(true, NearPos(out[0].support, BlockPos(2, 66, 0)), "roof starts at support");
            ExpectInt(static_cast<int>(Face::West), static_cast<int>(out[0].face), "roof support faces toward seed");
            ExpectBool(true, NearPos(out[0].placeCell, BlockPos(1, 66, 0)), "first roof target fills toward seed");
            ExpectBool(true, NearPos(out[1].support, BlockPos(1, 66, 0)), "second roof support is previous cell");
            ExpectBool(true, NearPos(out[1].placeCell, BlockPos(0, 66, 0)), "final roof target places above head seed");
            ExpectBool(true, NearVec(out[0].hitPoint, Vec3(2.0, 66.9, 0.1)), "roof hit point is off-centre");
            ExpectBool(true, IsPointOnFace(out[0].support, out[0].face, out[0].hitPoint), "roof hit point on face");
            ExpectBool(true, IsPointOnFace(out[1].support, out[1].face, out[1].hitPoint), "last roof hit point on face");
        }
    }

    // Roof pass, L-shaped path: diagonal support via east then north.
    {
        std::vector<BlockPos> solids;
        solids.push_back(BlockPos(1, 66, 1));
        auto kind = [&](const BlockPos& c) { return KindWithSolid(solids, c); };
        PlacementTarget out[kMaxTargets];
        const int count = BuildRoofTargets(BlockPos(0, 64, 0), 2, kind, out, kMaxTargets);
        ExpectInt(2, count, "L roof path has two targets");
        if (count == 2) {
            ExpectBool(true, NearPos(out[0].support, BlockPos(1, 66, 1)), "L support first");
            ExpectInt(static_cast<int>(Face::North), static_cast<int>(out[0].face), "L first face toward path");
            ExpectBool(true, NearPos(out[0].placeCell, BlockPos(1, 66, 0)), "L first place cell");
            ExpectBool(true, NearPos(out[1].support, BlockPos(1, 66, 0)), "L second support");
            ExpectInt(static_cast<int>(Face::West), static_cast<int>(out[1].face), "L second face toward seed");
            ExpectBool(true, NearPos(out[1].placeCell, BlockPos(0, 66, 0)), "L final place seed");
            ExpectBool(true, IsPointOnFace(out[0].support, out[0].face, out[0].hitPoint), "L hit point on face");
        }
    }

    // A higher support must be extended downward before bridging inward.
    {
        const BlockPos origin(0, 64, 0);
        auto kind = [](const BlockPos& c) { return SamePos(c, BlockPos(1, 68, 0)) ? 1 : 0; };
        PlacementTarget path[3];
        const int count = BuildRoofTargets(origin, 2, kind, path, 3);
        ExpectInt(3, count, "overhang to roof path length");
        if (count == 3) {
            ExpectBool(true, path[0].face == Face::Down && path[1].face == Face::Down &&
                       path[2].face == Face::West, "two undersides then an inward face");
            ExpectBool(true, SamePos(path[0].placeCell, path[1].support) &&
                       SamePos(path[1].placeCell, path[2].support) &&
                       SamePos(path[2].placeCell, BlockPos(0, 66, 0)), "chain reaches roof");
        }
        ExpectInt(-2, BuildRoofTargets(origin, 2, kind, path, 2), "overhang path capacity");
        auto failed = [](PlacementTarget*, int) { return -1; };
        ExpectInt(-1, BuildRoofTargets(origin, 2, kind, path, 3, failed),
                  "failed live query stops planning");
    }

    // Roof pass, adjacent support ("blocked" straight path) and no support.
    {
        std::vector<BlockPos> blocked;
        blocked.push_back(BlockPos(1, 66, 0));
        auto blockedKind = [&](const BlockPos& c) { return KindWithSolid(blocked, c); };
        PlacementTarget out[kMaxTargets];
        int count = BuildRoofTargets(BlockPos(0, 64, 0), 2, blockedKind, out, kMaxTargets);
        ExpectInt(1, count, "adjacent roof support needs one target");
        if (count == 1) {
            ExpectBool(true, NearPos(out[0].support, BlockPos(1, 66, 0)), "adjacent support");
            ExpectBool(true, NearPos(out[0].placeCell, BlockPos(0, 66, 0)), "adjacent support places seed");
        }
        std::vector<BlockPos> empty;
        auto emptyKind = [&](const BlockPos& c) { return KindWithSolid(empty, c); };
        ExpectInt(0, BuildRoofTargets(BlockPos(0, 64, 0), 2, emptyKind, out, kMaxTargets),
                  "no roof support skips roof");
        std::vector<BlockPos> closed;
        closed.push_back(BlockPos(0, 66, 0));
        auto closedKind = [&](const BlockPos& c) { return KindWithSolid(closed, c); };
        ExpectInt(0, BuildRoofTargets(BlockPos(0, 64, 0), 2, closedKind, out, kMaxTargets),
                  "already solid seed skips roof");
        auto failKind = [&](const BlockPos&) { return -1; };
        ExpectInt(-1, BuildRoofTargets(BlockPos(0, 64, 0), 2, failKind, out, kMaxTargets),
                  "roof query failure reported");
    }

    // Wall column order follows the yaw quadrant; the first column is the
    // facing direction.
    ExpectInt(0, YawQuadrant(-135.0), "quadrant -135");
    ExpectInt(1, YawQuadrant(-45.0), "quadrant -45");
    ExpectInt(2, YawQuadrant(0.0), "quadrant 0");
    ExpectInt(2, YawQuadrant(45.0), "quadrant 45");
    ExpectInt(3, YawQuadrant(135.0), "quadrant 135");
    const int expectedOrder[4][4][2] = {
        { { 0, -1 }, { -1, 0 }, { 0, 1 }, { 1, 0 } },
        { { 1, 0 }, { 0, -1 }, { -1, 0 }, { 0, 1 } },
        { { 0, 1 }, { 1, 0 }, { 0, -1 }, { -1, 0 } },
        { { -1, 0 }, { 0, 1 }, { 1, 0 }, { 0, -1 } }
    };
    for (int q = 0; q < 4; ++q) {
        for (int col = 0; col < 4; ++col) {
            const BlockPos off = WallColumnOffset(col, q);
            ExpectInt(expectedOrder[q][col][0], off.x, "wall column x order");
            ExpectInt(expectedOrder[q][col][1], off.z, "wall column z order");
        }
    }

    // Wall targets: feet then head per column, top-face support, off-centre
    // hit points, solid cells skipped.
    {
        const BlockPos origin(10, 64, -3);
        std::vector<BlockPos> floors;
        AddFloorUnderWallColumns(floors, origin);
        auto floorKind = [&](const BlockPos& c) { return KindWithSolid(floors, c); };
        PlacementTarget out[kMaxTargets];
        int count = BuildWallTargets(origin, YawQuadrant(0.0), floorKind, out, kMaxTargets);
        ExpectInt(8, count, "four columns from feet through head");
        if (count == 8) {
            ExpectBool(true, NearPos(out[0].placeCell, BlockPos(10, 64, -2)), "south column feet first");
            ExpectBool(true, NearPos(out[0].support, BlockPos(10, 63, -2)), "feet support below");
            ExpectInt(static_cast<int>(Face::Up), static_cast<int>(out[0].face), "wall support uses top face");
            ExpectBool(true, NearVec(out[0].hitPoint, Vec3(10.9, 64.0, -1.1)), "south off-centre hit point");
            ExpectBool(true, NearPos(out[1].placeCell, BlockPos(10, 65, -2)), "south head second");
            ExpectBool(true, NearPos(out[1].support, BlockPos(10, 64, -2)), "head support is feet cell");
            ExpectBool(true, NearPos(out[2].placeCell, BlockPos(11, 64, -3)), "east feet third");
            ExpectBool(true, NearVec(out[2].hitPoint, Vec3(11.9, 64.0, -2.1)), "east off-centre hit point");
            ExpectBool(true, NearPos(out[4].placeCell, BlockPos(10, 64, -4)), "north feet fifth");
            ExpectBool(true, NearVec(out[4].hitPoint, Vec3(10.9, 64.0, -3.9)), "north off-centre hit point");
            ExpectBool(true, NearPos(out[6].placeCell, BlockPos(9, 64, -3)), "west feet seventh");
            ExpectBool(true, NearVec(out[6].hitPoint, Vec3(9.1, 64.0, -2.1)), "west off-centre hit point");
            for (int i = 0; i < count; ++i) {
                ExpectBool(true, IsPointOnFace(out[i].support, out[i].face, out[i].hitPoint),
                           "wall hit point strictly inside face");
                const double lx = out[i].hitPoint.x - out[i].support.x;
                const double lz = out[i].hitPoint.z - out[i].support.z;
                ExpectBool(true, std::fabs(lx - 0.5) > 0.2 || std::fabs(lz - 0.5) > 0.2,
                           "wall hit point away from face centre");
            }
        }
        std::vector<BlockPos> withSolid = floors;
        withSolid.push_back(BlockPos(10, 64, -2));
        auto solidKind = [&](const BlockPos& c) { return KindWithSolid(withSolid, c); };
        count = BuildWallTargets(origin, YawQuadrant(0.0), solidKind, out, kMaxTargets);
        ExpectInt(7, count, "existing solid wall cell skipped");
        if (count == 7) {
            ExpectBool(true, NearPos(out[0].placeCell, BlockPos(10, 65, -2)), "skipped feet leaves head first");
        }
        auto failKind = [&](const BlockPos&) { return -1; };
        ExpectInt(-1, BuildWallTargets(origin, 2, failKind, out, kMaxTargets),
                  "wall query failure reported");
    }

    // Full plan: roof targets first, then walls; no roof support still yields
    // the wall plan instead of failing.
    {
        std::vector<BlockPos> solids;
        solids.push_back(BlockPos(1, 66, 0));
        AddFloorUnderWallColumns(solids, BlockPos(0, 64, 0));
        auto kind = [&](const BlockPos& c) { return KindWithSolid(solids, c); };
        PlacementTarget out[kMaxTargets];
        int count = BuildBlockInPlan(BlockPos(0, 64, 0), -90.0, kind, out, kMaxTargets);
        ExpectInt(9, count, "roof then walls plan");
        if (count == 9) {
            ExpectBool(true, NearPos(out[0].placeCell, BlockPos(0, 66, 0)), "roof target precedes walls");
            ExpectBool(true, NearPos(out[1].placeCell, BlockPos(1, 64, 0)), "yaw east wall first after roof");
            ExpectBool(true, NearVec(out[1].hitPoint, Vec3(1.9, 64.0, 0.9)), "wall hit uses quadrant point");
        }
        std::vector<BlockPos> wallsOnly;
        AddFloorUnderWallColumns(wallsOnly, BlockPos(0, 64, 0));
        auto wallKind = [&](const BlockPos& c) { return KindWithSolid(wallsOnly, c); };
        count = BuildBlockInPlan(BlockPos(0, 64, 0), -90.0, wallKind, out, kMaxTargets);
        ExpectInt(8, count, "no roof support falls back to walls");
        if (count == 8) {
            ExpectBool(true, NearPos(out[0].placeCell, BlockPos(1, 64, 0)), "wall plan starts at facing column");
        }
    }

    // Off-centre hit point retry mirrors tangent coordinates while staying on
    // the face; rotation speeds vary per seed within bounds.
    {
        const BlockPos support(10, 63, -2);
        const Vec3 base(10.9, 64.0, -1.1);
        ExpectBool(true, NearVec(base, NudgeFacePoint(support, Face::Up, base, 0)),
                   "attempt zero keeps planned point");
        const Vec3 retry = NudgeFacePoint(support, Face::Up, base, 1);
        ExpectBool(true, NearVec(Vec3(10.1, 64.0, -1.1), retry), "retry mirrors tangent coordinate");
        ExpectBool(true, IsPointOnFace(support, Face::Up, retry), "retry point stays on face");
        const BlockPos roofSupport(1, 66, 0);
        const Vec3 roofBase(1.0, 66.9, 0.1);
        const Vec3 roofRetry = NudgeFacePoint(roofSupport, Face::West, roofBase, 1);
        ExpectBool(true, NearVec(Vec3(1.0, 66.9, 0.9), roofRetry), "roof side retry stays off-centre");
        ExpectBool(true, IsPointOnFace(roofSupport, Face::West, roofRetry), "roof retry point stays on face");

        double yaw1 = 0.0, pitch1 = 0.0, yaw2 = 0.0, pitch2 = 0.0;
        ChooseAimSteps(1, &yaw1, &pitch1);
        ChooseAimSteps(2, &yaw2, &pitch2);
        ExpectBool(true, yaw1 >= kAimMinYawStep && yaw1 <= kAimMaxYawStep, "yaw step in range");
        ExpectBool(true, pitch1 >= kAimMinPitchStep && pitch1 <= kAimMaxPitchStep, "pitch step in range");
        ExpectBool(true, std::fabs(yaw1 - yaw2) > 1e-6 || std::fabs(pitch1 - pitch2) > 1e-6,
                   "rotation speed varies by seed");
    }

    // Face exposure and ray validation.
    {
        std::vector<BlockPos> none;
        auto solid = [&](const BlockPos& c) { return KindWithSolid(none, c); };
        const Vec3 eye(0.5, 1.62, 0.5);
        const BlockPos ground(1, 0, 0);
        ExpectBool(true, RayHitsSupportFace(eye, Vec3(1.5, 1.0, 0.5), ground,
                                            Face::Up, nullptr, 0, solid),
                   "exposed ground top reachable");
        const BlockPos headSupport(1, 1, 0);
        ExpectBool(false, RayHitsSupportFace(eye, Vec3(1.5, 2.0, 0.5), headSupport,
                                             Face::Up, nullptr, 0, solid),
                   "head wall top occluded from below");
        ExpectBool(true, RayHitsSupportFace(Vec3(0.5, 2.82, 0.5), Vec3(1.5, 2.0, 0.5),
                                            headSupport, Face::Up, nullptr, 0, solid),
                   "head wall top reachable from above");
        std::vector<BlockPos> blocker;
        blocker.push_back(BlockPos(1, 2, 0));
        auto blocked = [&](const BlockPos& c) { return KindWithSolid(blocker, c); };
        ExpectBool(false, RayHitsSupportFace(Vec3(0.5, 2.82, 0.5), Vec3(1.5, 2.0, 0.5),
                                             headSupport, Face::Up, nullptr, 0, blocked),
                   "solid cell blocks ray");
        ExpectBool(false, RayHitsSupportFace(Vec3(0.5, 2.82, 0.5), Vec3(1.5, 2.0, 0.5),
                                             headSupport, Face::Up, nullptr, 0,
                                             [&](const BlockPos&) { return -1; }),
                   "ray query failure fails closed");
    }

    // Reach, player collision and angle helpers.
    {
        const Vec3 eye(0.5, 1.62, 0.5);
        ExpectBool(true, IsWithinReach(eye, Vec3(4.0, 1.0, 0.5)), "inside reach");
        ExpectBool(false, IsWithinReach(eye, Vec3(5.0, 1.0, 0.5)), "outside reach");
        ExpectBool(false, IsWithinReach(eye, Vec3(NAN, 1.0, 0.5)), "NaN reach rejected");
        ExpectBool(false, CellCollidesWithPlayer(BlockPos(1, 0, 0), Vec3(0.5, 0.0, 0.5)),
                   "centered player leaves adjacent cell free");
        ExpectBool(true, CellCollidesWithPlayer(BlockPos(1, 0, 0), Vec3(0.95, 0.0, 0.5)),
                   "edge player overlaps adjacent cell");
        ExpectBool(true, CellCollidesWithPlayer(BlockPos(0, 1, 0), Vec3(0.5, 0.0, 0.5)),
                   "player head cell collides");
        const Angles south = AnglesTo(eye, Vec3(0.5, 1.62, 5.0));
        ExpectNear(0.0, south.yaw, 1e-6, "south yaw");
        const Angles east = AnglesTo(eye, Vec3(5.0, 1.62, 0.5));
        ExpectNear(-90.0, east.yaw, 1e-6, "east yaw");
        const Angles down = AnglesTo(eye, Vec3(0.5, 0.0, 0.5));
        ExpectNear(90.0, down.pitch, 1e-6, "straight down pitch");
        double outYaw = 0.0, outPitch = 0.0;
        bool reached = StepRotationToward(170.0, 0.0, -170.0, 0.0, 15.0, 15.0,
                                          &outYaw, &outPitch);
        ExpectBool(false, reached, "large turn steps instead of snapping");
        ExpectNear(15.0, std::fabs(YawDifference(outYaw, 170.0)), 1e-6, "yaw step capped");
        reached = StepRotationToward(175.0, 0.0, -170.0, 0.0, 15.0, 15.0,
                                     &outYaw, &outPitch);
        ExpectBool(true, reached, "shortest wrap reaches target");
        ExpectNear(190, outYaw, 1e-6, "no interpolation seam");
        StepRotationToward(720, 0, 90, 30, 30, 30, &outYaw, &outPitch);
        ExpectNear(750, outYaw, 1e-6, "preserve accumulated turns");
        ExpectNear(10, outPitch, 1e-6, "pitch advances in proportion to yaw");
    }

    // Delay mapping: 0..1000ms, at least one tick, ceil(ms/50), no 4-tick
    // floor. Sub-200ms delays clear the vanilla use cooldown.
    ExpectInt(1, DelayTicksFromMs(0), "0ms is one tick");
    ExpectInt(1, DelayTicksFromMs(1), "1ms is one tick");
    ExpectInt(1, DelayTicksFromMs(50), "50ms is one tick");
    ExpectInt(2, DelayTicksFromMs(51), "51ms rounds up to two ticks");
    ExpectInt(4, DelayTicksFromMs(200), "200ms is four ticks");
    ExpectInt(20, DelayTicksFromMs(1000), "1000ms is twenty ticks");
    ExpectInt(1, DelayTicksFromMs(-100), "negative delay clamps to min");
    ExpectInt(20, DelayTicksFromMs(99999), "oversized delay clamps to max");
    ExpectBool(true, ShouldClearUseCooldown(0), "0ms clears cooldown");
    ExpectBool(true, ShouldClearUseCooldown(50), "50ms clears cooldown");
    ExpectBool(true, ShouldClearUseCooldown(199), "199ms clears cooldown");
    ExpectBool(false, ShouldClearUseCooldown(200), "200ms keeps cooldown");
    ExpectInt(0, AimSettleTicksForDelay(0), "0ms needs no extra aim settle ticks");
    ExpectInt(0, AimSettleTicksForDelay(50), "50ms needs no extra aim settle ticks");
    ExpectInt(0, AimSettleTicksForDelay(99), "99ms needs no extra aim settle ticks");
    ExpectInt(1, AimSettleTicksForDelay(100), "100ms uses one aim settle tick");
    ExpectInt(1, AimSettleTicksForDelay(199), "199ms uses one aim settle tick");
    ExpectInt(kAimSettleTicks, AimSettleTicksForDelay(200), "200ms keeps two aim settle ticks");
    ExpectInt(kAimSettleTicks, AimSettleTicksForDelay(1000), "1000ms keeps two aim settle ticks");
    ExpectBool(true, ShouldInstantRestore(0), "0ms restores look immediately");
    ExpectBool(true, ShouldInstantRestore(50), "50ms restores look immediately");
    ExpectBool(true, ShouldInstantRestore(99), "99ms restores look immediately");
    ExpectBool(false, ShouldInstantRestore(100), "100ms eases look back");
    ExpectBool(false, ShouldInstantRestore(199), "199ms eases look back");
    {
        double fastYaw = 0.0, fastPitch = 0.0;
        ChooseAimStepsForDelay(7, 0, &fastYaw, &fastPitch);
        ExpectNear(kInstantAimStep, fastYaw, 1e-9, "0ms uses direct yaw aim");
        ExpectNear(kInstantAimStep, fastPitch, 1e-9, "0ms uses direct pitch aim");
        ChooseAimStepsForDelay(7, 50, &fastYaw, &fastPitch);
        ExpectNear(kInstantAimStep, fastYaw, 1e-9, "50ms uses direct yaw aim");
        ChooseAimStepsForDelay(7, 99, &fastYaw, &fastPitch);
        ExpectNear(kInstantAimStep, fastYaw, 1e-9, "99ms uses direct yaw aim");
        double midYaw = 0.0, midPitch = 0.0;
        ChooseAimStepsForDelay(7, 100, &midYaw, &midPitch);
        ExpectNear(90.0, midYaw, 1e-9, "100ms finishes 90-degree yaw turn in one tick");
        ExpectNear(90.0, midPitch, 1e-9, "100ms finishes 90-degree pitch turn in one tick");
        ChooseAimStepsForDelay(7, 199, &midYaw, &midPitch);
        ExpectNear(90.0, midYaw, 1e-9, "199ms uses 90-degree yaw turn");
        double slowYaw = 0.0, slowPitch = 0.0;
        ChooseAimStepsForDelay(7, 200, &slowYaw, &slowPitch);
        ExpectBool(true, slowYaw >= kAimMinYawStep && slowYaw <= kAimMaxYawStep,
                   "200ms keeps smooth yaw step range");
        ExpectBool(true, slowPitch >= kAimMinPitchStep && slowPitch <= kAimMaxPitchStep,
                   "200ms keeps smooth pitch step range");
        ChooseAimStepsForDelay(7, 1000, &slowYaw, &slowPitch);
        ExpectBool(true, slowYaw >= kAimMinYawStep && slowYaw <= kAimMaxYawStep,
                   "1000ms keeps smooth yaw step range");
    }

    // Sequence pacing: select settle, aim settle, delayed advance without
    // confirmation, bounded retry, restore settle.
    {
        PlacementTarget plan[2];
        plan[0].support = BlockPos(1, 0, 0);
        plan[0].face = Face::Up;
        plan[0].placeCell = BlockPos(1, 1, 0);
        plan[0].hitPoint = Vec3(1.9, 1.0, 0.9);
        plan[1].support = BlockPos(0, 0, 1);
        plan[1].face = Face::Up;
        plan[1].placeCell = BlockPos(0, 1, 1);
        plan[1].hitPoint = Vec3(0.9, 1.0, 1.9);
        const BlockPos feet(10, 64, -3);
        Sequence seq;
        BeginRun(seq, 10, 2, 5, feet, Vec3(10.5, 64.0, -2.5), 12.0, 4.0,
                 plan, 2);
        ExpectInt(static_cast<int>(Phase::Selecting), static_cast<int>(seq.phase),
                  "swap starts in select settle");
        ExpectInt(2, seq.targetCount, "plan copied into sequence");
        ExpectBool(true, seq.slotChanged, "slot change recorded");
        ExpectBool(false, SelectingDone(seq, 11), "select settle not ready at one tick");
        ExpectBool(true, SelectingDone(seq, 12), "select settle ready at two ticks");
        ExpectInt(static_cast<int>(Phase::Active), static_cast<int>(seq.phase), "moves to active");

        const Angles aim(-90.0, 20.0);
        SetAim(seq, 12, 0, plan[0], Vec3(1.9, 1.0, 0.9), aim, 30.0, 28.0);
        ExpectBool(true, seq.hasAim, "aim active");
        ExpectBool(false, AimSettleComplete(seq, 12), "aim settle not ready same tick");
        ExpectBool(false, AimSettleComplete(seq, 13), "aim settle not ready after one tick");
        ExpectBool(true, AimSettleComplete(seq, 14), "aim settle ready after two ticks");
        ExpectBool(true, CanUseNow(seq, 14), "use allowed after settle");
        RecordLookWrite(seq, 13, -45.0, 10.0);
        ExpectBool(false, AimSettleComplete(seq, 14), "later look write restarts settle");
        ExpectBool(true, AimSettleComplete(seq, 15), "settle completes two ticks after last write");
        ExpectBool(true, seq.lookChanged, "visible look change recorded");

        RecordUse(seq, 15, 200);
        ExpectBool(true, seq.awaitingAdvance, "use starts delay advance");
        ExpectInt(4, seq.postUseTicks, "post-use delay ticks mapped");
        ExpectBool(false, seq.hasAim, "aim cleared after use");
        ExpectBool(false, PostUseDelayComplete(seq, 18), "advance waits full delay");
        ExpectBool(true, PostUseDelayComplete(seq, 19), "advance due after delay ticks");
        FinishPostUseDelay(seq);
        ExpectBool(false, seq.awaitingAdvance, "delay finished");
        ExpectInt(1, seq.targetIndex, "queue advances without server confirmation");
        ExpectInt(static_cast<int>(Phase::Active), static_cast<int>(seq.phase),
                  "still active after unconfirmed click");

        RetryAim(seq);
        ExpectInt(1, seq.targetAttempts, "miss increments attempts");
        ExpectInt(1, seq.targetIndex, "first miss retries same target");
        RetryAim(seq);
        ExpectInt(2, seq.targetIndex, "second miss skips target");
        ExpectInt(0, seq.targetAttempts, "skip resets attempts");
        AdvanceTarget(seq);
        ExpectInt(2, seq.targetIndex, "advance never passes queue end");

        Sequence zero;
        BeginRun(zero, 30, 3, 3, feet, Vec3(10.5, 64.0, -2.5), 0.0, 0.0, plan, 2);
        ExpectInt(static_cast<int>(Phase::Active), static_cast<int>(zero.phase),
                  "same slot starts active immediately");
        ExpectBool(false, zero.slotChanged, "same slot needs no swap");
        SetAim(zero, 31, 0, plan[0], plan[0].hitPoint, aim, 30.0, 28.0);
        ExpectBool(true, AimSettleComplete(zero, 33), "zero-swap aim settles");
        RecordUse(zero, 33, 0);
        ExpectInt(1, zero.postUseTicks, "0ms delay still waits one tick");
        ExpectBool(false, PostUseDelayComplete(zero, 33), "0ms delay not due same tick");
        ExpectBool(true, PostUseDelayComplete(zero, 34), "0ms delay due next tick");

        RecordLookWrite(seq, 20, -80.0, 10.0);
        BeginRestore(seq, 22);
        ExpectInt(static_cast<int>(Phase::Restoring), static_cast<int>(seq.phase), "restoring");
        ExpectBool(true, seq.lookChanged, "restore look flag readable by caller");
        ExpectBool(false, RestoreReady(seq, 22), "restore settle not ready same tick");
        ExpectBool(true, RestoreReady(seq, 23), "restore settle ready at one tick");
    }

    // Cover-block filter and slot selection.
    ExpectBool(true, IsUsableCoverKey("block.minecraft.stone"), "stone usable");
    ExpectBool(true, IsUsableCoverKey("tile.obsidian"), "legacy tile key usable");
    ExpectBool(false, IsUsableCoverKey("block.minecraft.ladder"), "ladder rejected");
    ExpectBool(false, IsUsableCoverKey("block.minecraft.oak_slab"), "slab rejected");
    ExpectBool(false, IsUsableCoverKey("item.minecraft.iron_sword"), "non-block rejected");
    ExpectBool(true, IsUsableCoverKey(""), "missing key allowed after BlockItem check");
    bool usable[kHotbarSlots] = {};
    ExpectInt(kInvalidSlot, SelectCoverSlot(2, usable), "no usable slot");
    usable[1] = true;
    usable[4] = true;
    ExpectInt(1, SelectCoverSlot(2, usable), "lowest usable slot when held slot fails");
    ExpectInt(4, SelectCoverSlot(4, usable), "held usable slot kept");
    ExpectInt(1, SelectCoverSlot(9, usable), "out-of-range current slot ignored");

    if (g_failures != 0) {
        std::cerr << g_failures << " block_in_core test(s) failed." << std::endl;
        return 1;
    }
    std::cout << "Block In core tests passed." << std::endl;
    return 0;
}
