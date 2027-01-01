#pragma once

#include "rotation_math.h"

// Shared Block In decisions, planning and pacing.
//
// The bridge owns every JNI call and every OS input; this header only answers
// geometry, reach, collision, cover-block filtering, target planning, face aim
// selection and tick sequencing questions so both the native harness tests and
// the bridges execute the same rules.

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <string>

namespace blockin {

static const int kHotbarSlots = 9;
static const int kInvalidSlot = -1;
static const int kMaxTargets = 96;
static const int kMaxAimAttempts = 2;
static const int kSelectToUseTicks = 2;
static const int kAimSettleTicks = 2;
static const int kRestoreSettleTicks = 1;
static const double kReach = 4.5;
static const double kPlayerHalfWidth = 0.3;
static const double kPlayerHeight = 1.8;
static const double kDegreesPerRadian = 57.29577951308232;
static const int kMinDelayMs = 0;
static const int kMaxDelayMs = 1000;
static const int kDefaultDelayMs = 200;
static const int kClearCooldownBelowMs = 200;
static const int kFastDelayThresholdMs = 100;
static const double kInstantAimStep = 180.0;
static const int kCrosshairWaitTicks = 2;
static const int kRoofRadiusSquared = 24;
static const double kAimMinYawStep = 28.0;
static const double kAimMaxYawStep = 45.0;
static const double kAimMinPitchStep = 24.0;
static const double kAimMaxPitchStep = 42.0;

struct Vec3 {
    double x;
    double y;
    double z;
    Vec3() : x(0.0), y(0.0), z(0.0) {}
    Vec3(double px, double py, double pz) : x(px), y(py), z(pz) {}
};

struct BlockPos {
    int x;
    int y;
    int z;
    BlockPos() : x(0), y(0), z(0) {}
    BlockPos(int px, int py, int pz) : x(px), y(py), z(pz) {}
};

inline bool SamePos(const BlockPos& a, const BlockPos& b)
{
    return a.x == b.x && a.y == b.y && a.z == b.z;
}

struct Aabb {
    double minX;
    double minY;
    double minZ;
    double maxX;
    double maxY;
    double maxZ;
};

enum class Face {
    Down = 0,
    Up = 1,
    North = 2,
    South = 3,
    West = 4,
    East = 5
};

// One planned placement: click the exposed face of `support` at `hitPoint`
// to fill `placeCell`. The hit point is an off-centre point strictly inside
// the face away from the block edges and face centre.
struct PlacementTarget {
    BlockPos support;
    Face face;
    BlockPos placeCell;
    Vec3 hitPoint;
    PlacementTarget() : support(), face(Face::Up), placeCell(), hitPoint() {}
};

struct Angles {
    double yaw;
    double pitch;
    Angles() : yaw(0.0), pitch(0.0) {}
    Angles(double yawDegrees, double pitchDegrees) : yaw(yawDegrees), pitch(pitchDegrees) {}
};

inline double WrapYaw(double yaw)
{
    yaw = std::fmod(yaw + 180.0, 360.0);
    if (yaw < 0.0) yaw += 360.0;
    return yaw - 180.0;
}

inline double YawDifference(double a, double b)
{
    return WrapYaw(a - b);
}

inline BlockPos BlockPosFromVec(const Vec3& point)
{
    return BlockPos(
        static_cast<int>(std::floor(point.x)),
        static_cast<int>(std::floor(point.y)),
        static_cast<int>(std::floor(point.z)));
}

inline BlockPos AddPos(const BlockPos& cell, const BlockPos& offset)
{
    return BlockPos(cell.x + offset.x, cell.y + offset.y, cell.z + offset.z);
}

inline BlockPos FaceNormal(Face face)
{
    switch (face) {
    case Face::Down: return BlockPos(0, -1, 0);
    case Face::Up: return BlockPos(0, 1, 0);
    case Face::North: return BlockPos(0, 0, -1);
    case Face::South: return BlockPos(0, 0, 1);
    case Face::West: return BlockPos(-1, 0, 0);
    case Face::East: return BlockPos(1, 0, 0);
    }
    return BlockPos();
}

inline BlockPos PlaceCellForTarget(const BlockPos& support, Face face)
{
    return AddPos(support, FaceNormal(face));
}

// Face of `cell` that points toward the adjacent `neighbor`.
inline Face FaceToward(const BlockPos& cell, const BlockPos& neighbor)
{
    if (cell.x != neighbor.x) {
        return cell.x > neighbor.x ? Face::West : Face::East;
    }
    if (cell.z != neighbor.z) {
        return cell.z > neighbor.z ? Face::North : Face::South;
    }
    return cell.y <= neighbor.y ? Face::Up : Face::Down;
}

// Yaw quadrant matching the reference Block-In planner: yaw -180..-90 -> 0,
// -90..0 -> 1, 0..90 -> 2, 90..180 -> 3.
inline int YawQuadrant(double yaw)
{
    const double wrapped = WrapYaw(yaw);
    int quadrant = static_cast<int>(std::floor((wrapped + 180.0) / 90.0));
    if (quadrant < 0) quadrant = 0;
    if (quadrant > 3) quadrant = 3;
    return quadrant;
}

// Four cardinal wall columns ordered by yaw quadrant. The first column is the
// direction the player is facing.
inline BlockPos WallColumnOffset(int column, int quadrant)
{
    static const int dx[4] = { 0, 1, 0, -1 };
    static const int dz[4] = { 1, 0, -1, 0 };
    if (column < 0 || column >= 4) return BlockPos();
    int x = dx[column];
    int z = dz[column];
    switch (quadrant & 3) {
    case 0:
        x = -x;
        z = -z;
        break;
    case 1: {
        const int nx = z;
        const int nz = -x;
        x = nx;
        z = nz;
        break;
    }
    case 3: {
        const int nx = -z;
        const int nz = x;
        x = nx;
        z = nz;
        break;
    }
    default:
        break;
    }
    return BlockPos(x, 0, z);
}

// Off-centre local point on a support's top face. high/low keep the ray away
// from face centres, edges and corners.
inline Vec3 UpFaceLocalPoint(int dx, int dz, int quadrant, bool finishing)
{
    const double high = 0.9;
    const double low = 0.1;
    if (dx == 0) {
        return Vec3(high, 1.0, dz < 0 ? low : high);
    }
    if (dz == 0) {
        return Vec3(dx > 0 ? high : low, 1.0, high);
    }
    if ((quadrant & 1) == 0) {
        if (dx > 0) return Vec3(high, 1.0, high);
        return Vec3(low, 1.0, (dz < 0) == finishing ? high : low);
    }
    return Vec3(dx < 0 ? high : low, 1.0, dz > 0 ? high : low);
}

// Off-centre local point on any face, chosen from the support cell's position
// relative to the player's origin cell and the yaw quadrant.
inline Vec3 FaceLocalPoint(const BlockPos& cell, const BlockPos& origin,
                           Face face, int quadrant)
{
    const double high = 0.9;
    const double low = 0.1;
    const int x = cell.x - origin.x;
    const int y = cell.y - origin.y;
    const int z = cell.z - origin.z;
    switch (face) {
    case Face::Down:
        return Vec3(x > 0 ? high : low, 0.0, z > 0 ? high : low);
    case Face::Up:
        return UpFaceLocalPoint(x, z, quadrant, false);
    case Face::North:
        return Vec3(x < 0 ? high : low, y > 0 ? high : low, 0.0);
    case Face::South:
        return Vec3(x < 0 ? high : low, y > 0 ? high : low, 1.0);
    case Face::West:
        return Vec3(0.0, y > 0 ? high : low, z > 0 ? high : low);
    case Face::East:
        return Vec3(1.0, y > 0 ? high : low, z > 0 ? high : low);
    }
    return Vec3();
}

// Mirrors the tangent coordinates of a point on the face so retries aim at a
// different off-centre spot without leaving the intended face.
inline Vec3 NudgeFacePoint(const BlockPos& support, Face face,
                           const Vec3& base, int attempt)
{
    if (attempt <= 0) return base;
    double x = base.x - support.x;
    double y = base.y - support.y;
    double z = base.z - support.z;
    switch (face) {
    case Face::Down:
    case Face::Up:
        if ((attempt & 1) != 0) x = 1.0 - x;
        if ((attempt & 2) != 0) z = 1.0 - z;
        break;
    case Face::North:
    case Face::South:
        if ((attempt & 1) != 0) x = 1.0 - x;
        if ((attempt & 2) != 0) y = 1.0 - y;
        break;
    case Face::West:
    case Face::East:
        if ((attempt & 1) != 0) z = 1.0 - z;
        if ((attempt & 2) != 0) y = 1.0 - y;
        break;
    }
    return Vec3(support.x + x, support.y + y, support.z + z);
}

// Search outward and upward from the roof. In reverse, each placement
// clicks an inward side or an underside, both visible from below. A solid
// ends a candidate path. The live caller checks reach and obstruction before
// accepting it. Return -1 on query failure and -2 on capacity overflow.
struct AcceptRoofPath {
    int operator()(PlacementTarget*, int) const { return 1; }
};

template <typename CellKindFn, typename CheckPath = AcceptRoofPath>
int BuildRoofTargets(const BlockPos& origin, int quadrant, CellKindFn cellKind,
                     PlacementTarget* out, int capacity, CheckPath checkPath = CheckPath())
{
    if (!out) return -1;
    const BlockPos seed(origin.x, origin.y + 2, origin.z);
    const int seedKind = cellKind(seed);
    if (seedKind < 0) return -1;
    if (seedKind != 0) return 0;

    static const int width = 11;
    static const int layers = 5; // highest reachable underside is feet + 6
    static const int size = width * width * layers;
    BlockPos cells[size];
    int predecessor[size];
    bool visited[size];
    for (int i = 0; i < size; ++i) {
        predecessor[i] = -1;
        visited[i] = false;
    }
    int count = 0;
    const int centerSlot = (width * width) / 2;
    cells[count] = seed;
    predecessor[count] = -1;
    ++count;
    visited[centerSlot] = true;

    static const int dx[5] = { 1, -1, 0, 0, 0 };
    static const int dz[5] = { 0, 0, 1, -1, 0 };
    static const int kMaxRoofChecks = 16;
    int rejectedChecks = 0;

    for (int index = 0; index < count; ++index) {
        const BlockPos node = cells[index];
        const int kind = cellKind(node);
        if (kind < 0) return -1;
        if (kind != 0) {
            if (rejectedChecks >= kMaxRoofChecks) return 0;
            int written = 0;
            for (int current = index; current > 0; current = predecessor[current]) {
                if (written >= capacity) return -2;
                const BlockPos& edge = cells[current];
                const BlockPos& parent = cells[predecessor[current]];
                PlacementTarget target;
                target.support = edge;
                target.face = FaceToward(edge, parent);
                const Vec3 local = FaceLocalPoint(edge, origin, target.face, quadrant);
                target.hitPoint = Vec3(edge.x + local.x, edge.y + local.y, edge.z + local.z);
                target.placeCell = PlaceCellForTarget(edge, target.face);
                out[written++] = target;
            }
            const int valid = checkPath(out, written);
            if (valid < 0) return -1;
            if (valid) return written;
            ++rejectedChecks;
            continue; // A blocked support cannot be traversed as air.
        }
        for (int direction = 0; direction < 5; ++direction) {
            const BlockPos neighbor(node.x + dx[direction], node.y + (direction == 4), node.z + dz[direction]);
            const int x = neighbor.x - seed.x;
            const int z = neighbor.z - seed.z;
            const int y = neighbor.y - seed.y;
            if (y >= layers) continue;
            const int distance = x * x + y * y + z * z;
            if (distance > kRoofRadiusSquared) continue;
            if (x < -5 || x > 5 || z < -5 || z > 5) continue;
            const int slot = y * width * width + (x + 5) * width + (z + 5);
            if (visited[slot]) continue;
            if (count >= size) return -2;
            visited[slot] = true;
            cells[count] = neighbor;
            predecessor[count] = index;
            ++count;
        }
    }
    return 0;
}

// Wall pass: four cardinal columns from feet through head in yaw-quadrant
// order. Existing solid cells are skipped. Each target uses the top face of the
// cell below as support, so a column head only becomes usable once its feet
// cell exists (or was already solid).
template <typename CellKindFn>
int BuildWallTargets(const BlockPos& origin, int quadrant, CellKindFn cellKind,
                     PlacementTarget* out, int capacity)
{
    if (!out) return -1;
    int written = 0;
    for (int column = 0; column < 4; ++column) {
        const BlockPos offset = WallColumnOffset(column, quadrant);
        for (int level = 0; level <= 1; ++level) {
            const BlockPos cell(origin.x + offset.x, origin.y + level,
                                origin.z + offset.z);
            const int kind = cellKind(cell);
            if (kind < 0) return -1;
            if (kind != 0) continue;
            if (written >= capacity) return -2;
            PlacementTarget target;
            target.placeCell = cell;
            target.support = BlockPos(cell.x, cell.y - 1, cell.z);
            target.face = Face::Up;
            const Vec3 local = UpFaceLocalPoint(offset.x, offset.z, quadrant, true);
            target.hitPoint = Vec3(target.support.x + local.x,
                                   target.support.y + local.y,
                                   target.support.z + local.z);
            out[written++] = target;
        }
    }
    return written;
}

// Full plan: roof pass first (when a support is reachable), then walls.
template <typename CellKindFn, typename CheckPath = AcceptRoofPath>
int BuildBlockInPlan(const BlockPos& origin, double yaw, CellKindFn cellKind,
                     PlacementTarget* out, int capacity, CheckPath checkPath = CheckPath())
{
    if (!out) return -1;
    const int quadrant = YawQuadrant(yaw);
    const int roof = BuildRoofTargets(origin, quadrant, cellKind, out, capacity, checkPath);
    if (roof < 0) return roof;
    const int walls = BuildWallTargets(origin, quadrant, cellKind,
                                       out + roof, capacity - roof);
    if (walls < 0) return walls;
    return roof + walls;
}

inline bool IsWithinReach(const Vec3& eye, const Vec3& hit)
{
    const double dx = hit.x - eye.x;
    const double dy = hit.y - eye.y;
    const double dz = hit.z - eye.z;
    const double distanceSquared = dx * dx + dy * dy + dz * dz;
    return std::isfinite(distanceSquared) && distanceSquared <= kReach * kReach;
}

inline Aabb CellBox(const BlockPos& cell)
{
    Aabb box;
    box.minX = static_cast<double>(cell.x);
    box.minY = static_cast<double>(cell.y);
    box.minZ = static_cast<double>(cell.z);
    box.maxX = box.minX + 1.0;
    box.maxY = box.minY + 1.0;
    box.maxZ = box.minZ + 1.0;
    return box;
}

inline Aabb PlayerBox(const Vec3& feet)
{
    Aabb box;
    box.minX = feet.x - kPlayerHalfWidth;
    box.minY = feet.y;
    box.minZ = feet.z - kPlayerHalfWidth;
    box.maxX = feet.x + kPlayerHalfWidth;
    box.maxY = feet.y + kPlayerHeight;
    box.maxZ = feet.z + kPlayerHalfWidth;
    return box;
}

inline bool Intersects(const Aabb& a, const Aabb& b)
{
    return a.minX < b.maxX && a.maxX > b.minX &&
           a.minY < b.maxY && a.maxY > b.minY &&
           a.minZ < b.maxZ && a.maxZ > b.minZ;
}

inline bool CellCollidesWithPlayer(const BlockPos& cell, const Vec3& playerFeet)
{
    return Intersects(CellBox(cell), PlayerBox(playerFeet));
}

// Minecraft convention: yaw 0 faces south (+Z), yaw -90 faces east (+X); pitch
// is positive on the way down.
inline Angles AnglesTo(const Vec3& eye, const Vec3& point)
{
    const double dx = point.x - eye.x;
    const double dy = point.y - eye.y;
    const double dz = point.z - eye.z;
    const double horizontal = std::sqrt(dx * dx + dz * dz);
    Angles out;
    out.yaw = WrapYaw(std::atan2(dz, dx) * kDegreesPerRadian - 90.0);
    out.pitch = std::isfinite(horizontal) && horizontal > 1e-9
        ? WrapYaw(-std::atan2(dy, horizontal) * kDegreesPerRadian)
        : (dy >= 0.0 ? -90.0 : 90.0);
    if (out.pitch < -90.0) out.pitch = -90.0;
    if (out.pitch > 90.0) out.pitch = 90.0;
    return out;
}

inline double AngularDistance(const Angles& from, const Angles& to)
{
    return std::fabs(YawDifference(to.yaw, from.yaw)) +
           std::fabs(to.pitch - from.pitch);
}

// Smooth visible rotation: at most max*Step degrees per client tick. Returns
// true when the target angles are reached this step.
inline bool StepRotationToward(double currentYaw, double currentPitch,
                               double targetYaw, double targetPitch,
                               double maxYawStep, double maxPitchStep,
                               double* outYaw, double* outPitch)
{
    double nextYaw = currentYaw, nextPitch = currentPitch;
    rotation::Step(nextYaw, nextPitch, targetYaw, targetPitch, maxYawStep, maxPitchStep);
    const double clampedTargetPitch = (targetPitch < -90.0) ? -90.0 : ((targetPitch > 90.0) ? 90.0 : targetPitch);
    const bool reached =
        std::fabs(YawDifference(targetYaw, nextYaw)) <= 0.0001 &&
        std::fabs(clampedTargetPitch - nextPitch) <= 0.0001;
    if (outYaw) *outYaw = nextYaw;
    if (outPitch) *outPitch = nextPitch;
    return reached;
}

// Deterministic varied rotation speed per target/attempt so consecutive
// placements do not emit identical rotation deltas.
inline double VariedStepDegrees(double minStep, double maxStep, unsigned int seed)
{
    unsigned int h = seed * 2654435761u + 0x9e3779b9u;
    h ^= h >> 15;
    h *= 2246822519u;
    h ^= h >> 13;
    h *= 3266489917u;
    h ^= h >> 16;
    const double unit = static_cast<double>(h & 0xffffu) / 65535.0;
    return minStep + (maxStep - minStep) * unit;
}

inline void ChooseAimSteps(unsigned int seed, double* yawStep, double* pitchStep)
{
    if (yawStep) {
        *yawStep = VariedStepDegrees(kAimMinYawStep, kAimMaxYawStep, seed);
    }
    if (pitchStep) {
        *pitchStep = VariedStepDegrees(kAimMinPitchStep, kAimMaxPitchStep,
                                        seed ^ 0x5bd1e995u);
    }
}

// True when the eye is in the outward half-space of a full-cube support face.
inline bool IsEyeInFrontOfFace(const Vec3& eye, const BlockPos& support, Face face)
{
    static const double epsilon = 0.15;
    switch (face) {
    case Face::Down:
        return eye.y <= static_cast<double>(support.y) - epsilon;
    case Face::Up:
        return eye.y >= static_cast<double>(support.y + 1) + epsilon;
    case Face::North:
        return eye.z <= static_cast<double>(support.z) - epsilon;
    case Face::South:
        return eye.z >= static_cast<double>(support.z + 1) + epsilon;
    case Face::West:
        return eye.x <= static_cast<double>(support.x) - epsilon;
    case Face::East:
        return eye.x >= static_cast<double>(support.x + 1) + epsilon;
    }
    return false;
}

inline bool IsPointOnFace(const BlockPos& support, Face face, const Vec3& point)
{
    static const double epsilon = 1e-4;
    switch (face) {
    case Face::Down:
    case Face::Up: {
        const double plane = static_cast<double>(face == Face::Up ? support.y + 1 : support.y);
        return std::fabs(point.y - plane) <= epsilon &&
               point.x > support.x && point.x < support.x + 1 &&
               point.z > support.z && point.z < support.z + 1;
    }
    case Face::North:
    case Face::South: {
        const double plane = static_cast<double>(face == Face::South ? support.z + 1 : support.z);
        return std::fabs(point.z - plane) <= epsilon &&
               point.x > support.x && point.x < support.x + 1 &&
               point.y > support.y && point.y < support.y + 1;
    }
    case Face::West:
    case Face::East: {
        const double plane = static_cast<double>(face == Face::East ? support.x + 1 : support.x);
        return std::fabs(point.x - plane) <= epsilon &&
               point.z > support.z && point.z < support.z + 1 &&
               point.y > support.y && point.y < support.y + 1;
    }
    }
    return false;
}

inline bool IsIgnoredCell(const BlockPos& cell, const BlockPos* ignored, int ignoredCount)
{
    if (!ignored) return false;
    for (int i = 0; i < ignoredCount; ++i) {
        if (SamePos(cell, ignored[i])) return true;
    }
    return false;
}

// Walks the voxels between eye and the face point using Amanatides-Woo grid
// traversal. A solid cell before the endpoint blocks the intended face.
// solidFn(cell) returns 0 for air/replaceable, 1 for solid and -1 on query
// failure (treated as blocked, so an unresolved cell fails closed).
template <typename SolidFn>
bool SegmentBlockedByOtherSolid(const Vec3& eye, const Vec3& point,
                                const BlockPos& support,
                                const BlockPos* ignored, int ignoredCount,
                                SolidFn solidFn)
{
    const double dx = point.x - eye.x;
    const double dy = point.y - eye.y;
    const double dz = point.z - eye.z;
    int x = static_cast<int>(std::floor(eye.x));
    int y = static_cast<int>(std::floor(eye.y));
    int z = static_cast<int>(std::floor(eye.z));
    const int stepX = dx > 0.0 ? 1 : (dx < 0.0 ? -1 : 0);
    const int stepY = dy > 0.0 ? 1 : (dy < 0.0 ? -1 : 0);
    const int stepZ = dz > 0.0 ? 1 : (dz < 0.0 ? -1 : 0);
    const double inf = 1e30;
    double tMaxX = inf, tMaxY = inf, tMaxZ = inf;
    double tDeltaX = inf, tDeltaY = inf, tDeltaZ = inf;
    if (stepX != 0) {
        tMaxX = (stepX > 0 ? (x + 1 - eye.x) : (x - eye.x)) / dx;
        tDeltaX = 1.0 / std::fabs(dx);
    }
    if (stepY != 0) {
        tMaxY = (stepY > 0 ? (y + 1 - eye.y) : (y - eye.y)) / dy;
        tDeltaY = 1.0 / std::fabs(dy);
    }
    if (stepZ != 0) {
        tMaxZ = (stepZ > 0 ? (z + 1 - eye.z) : (z - eye.z)) / dz;
        tDeltaZ = 1.0 / std::fabs(dz);
    }

    for (int guard = 0; guard < 64; ++guard) {
        const BlockPos cell(x, y, z);
        if (!SamePos(cell, support) && !IsIgnoredCell(cell, ignored, ignoredCount)) {
            const int kind = solidFn(cell);
            if (kind != 0) return true;
        }
        const double next = std::min(tMaxX, std::min(tMaxY, tMaxZ));
        if (!(next < 0.999)) break;
        if (tMaxX <= tMaxY && tMaxX <= tMaxZ) {
            x += stepX;
            tMaxX += tDeltaX;
        } else if (tMaxY <= tMaxZ) {
            y += stepY;
            tMaxY += tDeltaY;
        } else {
            z += stepZ;
            tMaxZ += tDeltaZ;
        }
    }
    return false;
}

template <typename SolidFn>
bool RayHitsSupportFace(const Vec3& eye, const Vec3& point,
                        const BlockPos& support, Face face,
                        const BlockPos* ignored, int ignoredCount,
                        SolidFn solidFn)
{
    if (!IsEyeInFrontOfFace(eye, support, face)) return false;
    if (!IsPointOnFace(support, face, point)) return false;
    return !SegmentBlockedByOtherSolid(eye, point, support, ignored, ignoredCount, solidFn);
}

inline int ClampDelayMs(int delayMs)
{
    if (delayMs < kMinDelayMs) return kMinDelayMs;
    if (delayMs > kMaxDelayMs) return kMaxDelayMs;
    return delayMs;
}

// Delay ticks never fall below one, so two use clicks never share a tick.
inline int DelayTicksFromMs(int delayMs)
{
    const int clamped = ClampDelayMs(delayMs);
    int ticks = (clamped + 49) / 50;
    if (ticks < 1) ticks = 1;
    return ticks;
}

inline bool ShouldClearUseCooldown(int delayMs)
{
    return ClampDelayMs(delayMs) < kClearCooldownBelowMs;
}

inline int AimSettleTicksForDelay(int delayMs)
{
    const int clamped = ClampDelayMs(delayMs);
    if (clamped < kFastDelayThresholdMs) return 0;
    if (clamped < kClearCooldownBelowMs) return 1;
    return kAimSettleTicks;
}

inline bool ShouldInstantRestore(int delayMs)
{
    return ClampDelayMs(delayMs) < kFastDelayThresholdMs;
}

inline void ChooseAimStepsForDelay(unsigned int seed, int delayMs,
                                   double* yawStep, double* pitchStep)
{
    const int clamped = ClampDelayMs(delayMs);
    if (clamped < kFastDelayThresholdMs) {
        if (yawStep) *yawStep = kInstantAimStep;
        if (pitchStep) *pitchStep = kInstantAimStep;
        return;
    }
    if (clamped < kClearCooldownBelowMs) {
        if (yawStep) *yawStep = 90.0;
        if (pitchStep) *pitchStep = 90.0;
        return;
    }
    ChooseAimSteps(seed, yawStep, pitchStep);
}

// Keeps the current slot when it already holds a usable cover block to avoid
// an unnecessary hotbar packet; otherwise picks the lowest usable slot.
inline int SelectCoverSlot(int currentSlot, const bool usable[kHotbarSlots])
{
    if (!usable) return kInvalidSlot;
    if (currentSlot >= 0 && currentSlot < kHotbarSlots && usable[currentSlot]) {
        return currentSlot;
    }
    for (int slot = 0; slot < kHotbarSlots; ++slot) {
        if (usable[slot]) return slot;
    }
    return kInvalidSlot;
}

inline bool HasToken(const std::string& paddedLowerKey, const char* token)
{
    if (!token) return false;
    std::string needle = "_";
    needle += token;
    needle += "_";
    return paddedLowerKey.find(needle) != std::string::npos;
}

// A conservative filter for cover blocks. It rejects items that are not block
// items and block forms that cannot make a wall or roof (torches, doors,
// ladders, panes, plants, slabs, stairs and similar). An empty translation key
// is allowed because the bridge only calls this after the item already passed
// the BlockItem class check.
inline bool IsUsableCoverKey(const std::string& key)
{
    if (key.empty()) return true;
    std::string lower = key;
    for (size_t i = 0; i < lower.size(); ++i) {
        if (lower[i] >= 'A' && lower[i] <= 'Z') {
            lower[i] = static_cast<char>(lower[i] - 'A' + 'a');
        }
    }
    const bool blockName =
        lower.find("block.") != std::string::npos ||
        lower.find("tile.") != std::string::npos;
    if (!blockName) return false;

    std::string tokenKey = lower;
    for (size_t i = 0; i < tokenKey.size(); ++i) {
        if (tokenKey[i] == '.' || tokenKey[i] == '/') tokenKey[i] = '_';
    }
    std::string padded = "_";
    padded += tokenKey;
    padded += "_";
    static const char* excluded[] = {
        "ladder", "torch", "door", "trapdoor", "fence", "fence_gate", "wall",
        "pane", "slab", "stairs", "button", "pressure_plate", "lever", "rail",
        "sapling", "flower", "flower_pot", "tulip", "dandelion", "poppy",
        "orchid", "allium", "bluet", "daisy", "cornflower", "lily", "rose",
        "sunflower", "lilac", "peony", "bush", "mushroom", "fungus", "roots",
        "sprouts", "vine", "kelp", "seagrass", "carpet", "bed", "banner",
        "sign", "string", "tripwire", "redstone_wire", "cobweb", "sugar_cane",
        "bamboo", "cactus", "chorus", "berry", "coral", "cake", "candle",
        "lantern", "chain", "bell", "head", "skull", "anvil", "brewing_stand",
        "cauldron", "composter", "hopper", "dead_bush", "lichen", "vein",
        "dripleaf", "azalea", "powder_snow", "snow"
    };
    for (size_t i = 0; i < sizeof(excluded) / sizeof(excluded[0]); ++i) {
        if (HasToken(padded, excluded[i])) return false;
    }
    return true;
}

inline bool HasElapsedTicks(int currentTick, int phaseStartTick, int requiredTicks)
{
    if (requiredTicks < 0) return false;
    const long long delta = static_cast<long long>(currentTick) - phaseStartTick;
    return delta >= requiredTicks && delta < 1000000;
}

enum class Phase {
    Idle = 0,
    Selecting,
    Active,
    Restoring
};

// One Block In run. The bridge performs the JNI queries and OS input around
// these transitions; the state itself is deliberately free of game calls.
struct Sequence {
    Phase phase;
    int phaseStartTick;
    int originalSlot;
    int targetSlot;
    int targetIndex;
    int targetCount;
    PlacementTarget targets[kMaxTargets];
    int targetAttempts;
    unsigned int rotationSeed;
    BlockPos originFeet;
    Vec3 originPos;
    double originalYaw;
    double originalPitch;
    bool slotChanged;
    bool hasAim;
    PlacementTarget currentTarget;
    Vec3 hitPoint;
    double aimYaw;
    double aimPitch;
    double aimYawStep;
    double aimPitchStep;
    int lastLookChangeTick;
    bool lookChanged;
    double writtenYaw;
    double writtenPitch;
    bool awaitingAdvance;
    int lastUseTick;
    int postUseTicks;

    Sequence()
        : phase(Phase::Idle), phaseStartTick(0), originalSlot(kInvalidSlot),
          targetSlot(kInvalidSlot), targetIndex(0), targetCount(0),
          targetAttempts(0), rotationSeed(0), originFeet(), originPos(),
          originalYaw(0.0), originalPitch(0.0), slotChanged(false),
          hasAim(false), currentTarget(), hitPoint(), aimYaw(0.0), aimPitch(0.0),
          aimYawStep(kAimMaxYawStep), aimPitchStep(kAimMaxPitchStep),
          lastLookChangeTick(-1000000), lookChanged(false), writtenYaw(0.0),
          writtenPitch(0.0), awaitingAdvance(false), lastUseTick(0),
          postUseTicks(1) {}

    void Reset() { *this = Sequence(); }
};

inline void BeginRun(Sequence& state, int nowTick, int originalSlot, int targetSlot,
                     const BlockPos& originFeet, const Vec3& originPos,
                     double originalYaw, double originalPitch,
                     const PlacementTarget* targets, int targetCount)
{
    state = Sequence();
    if (targets && targetCount > 0) {
        const int count = targetCount < kMaxTargets ? targetCount : kMaxTargets;
        for (int i = 0; i < count; ++i) state.targets[i] = targets[i];
        state.targetCount = count;
    }
    state.originalSlot = originalSlot;
    state.targetSlot = targetSlot;
    state.originFeet = originFeet;
    state.originPos = originPos;
    state.originalYaw = originalYaw;
    state.originalPitch = originalPitch;
    state.writtenYaw = originalYaw;
    state.writtenPitch = originalPitch;
    state.slotChanged = targetSlot >= 0 && targetSlot < kHotbarSlots &&
                        targetSlot != originalSlot;
    state.phaseStartTick = nowTick;
    state.lastLookChangeTick = nowTick - kAimSettleTicks;
    state.rotationSeed = static_cast<unsigned int>(
        (originFeet.x * 73856093) ^ (originFeet.y * 19349663) ^
        (originFeet.z * 83492791) ^ (nowTick * 2654435761u));
    state.phase = state.slotChanged ? Phase::Selecting : Phase::Active;
}

// True once the held-item change has had the select-to-use settle window.
inline bool SelectingDone(Sequence& state, int nowTick)
{
    if (state.phase != Phase::Selecting) return false;
    if (!HasElapsedTicks(nowTick, state.phaseStartTick, kSelectToUseTicks)) return false;
    state.phase = Phase::Active;
    state.phaseStartTick = nowTick;
    return true;
}

inline void SetAim(Sequence& state, int nowTick, int targetIndex,
                   const PlacementTarget& target, const Vec3& hitPoint,
                   const Angles& angles, double yawStep, double pitchStep)
{
    state.targetIndex = targetIndex;
    state.currentTarget = target;
    state.hitPoint = hitPoint;
    state.aimYaw = angles.yaw;
    state.aimPitch = angles.pitch;
    state.aimYawStep = yawStep;
    state.aimPitchStep = pitchStep;
    state.lastLookChangeTick = nowTick;
    state.hasAim = true;
}

inline void ClearAim(Sequence& state)
{
    state.hasAim = false;
}

inline void RecordAimMiss(Sequence& state)
{
    if (state.targetAttempts < kMaxAimAttempts) ++state.targetAttempts;
}

inline void AdvanceTarget(Sequence& state)
{
    state.hasAim = false;
    state.targetAttempts = 0;
    if (state.targetIndex < state.targetCount) ++state.targetIndex;
}

// Bounded retry on the same target (alternate hit point/rotation); once the
// attempt budget is spent the target is skipped so the run never loops on a
// stale crosshair or an unreachable face.
inline void RetryAim(Sequence& state)
{
    state.hasAim = false;
    RecordAimMiss(state);
    if (state.targetAttempts >= kMaxAimAttempts) {
        AdvanceTarget(state);
    }
}

inline void RecordLookWrite(Sequence& state, int nowTick, double yaw, double pitch)
{
    state.writtenYaw = yaw;
    state.writtenPitch = pitch;
    state.lookChanged = true;
    state.lastLookChangeTick = nowTick;
}

// When settleTicks > 0, the look stays stable for that many ticks so the
// game's crosshair updates and the placement tick stays free of a rotation
// delta. Below 100 ms, settleTicks is 0: BlockIn relies on live crosshair
// confirmation and may place on the same tick as a direct rotation.
inline bool AimSettleComplete(const Sequence& state, int nowTick,
                              int settleTicks = kAimSettleTicks)
{
    return state.hasAim &&
           HasElapsedTicks(nowTick, state.lastLookChangeTick, settleTicks);
}

inline bool CanUseNow(const Sequence& state, int nowTick,
                      int settleTicks = kAimSettleTicks)
{
    return state.phase == Phase::Active && state.hasAim &&
           !state.awaitingAdvance &&
           AimSettleComplete(state, nowTick, settleTicks);
}

// The use click was issued. No server confirmation is awaited: the queue
// advances after the delay ticks even if the placement never registers.
inline void RecordUse(Sequence& state, int nowTick, int delayMs)
{
    state.awaitingAdvance = true;
    state.lastUseTick = nowTick;
    state.postUseTicks = DelayTicksFromMs(delayMs);
    state.hasAim = false;
    state.targetAttempts = 0;
}

inline bool PostUseDelayComplete(const Sequence& state, int nowTick)
{
    return state.awaitingAdvance &&
           HasElapsedTicks(nowTick, state.lastUseTick, state.postUseTicks);
}

inline void FinishPostUseDelay(Sequence& state)
{
    if (!state.awaitingAdvance) return;
    state.awaitingAdvance = false;
    AdvanceTarget(state);
}

inline void BeginRestore(Sequence& state, int nowTick)
{
    if (state.phase == Phase::Idle) return;
    state.hasAim = false;
    state.awaitingAdvance = false;
    state.phase = Phase::Restoring;
    state.phaseStartTick = nowTick;
}

inline bool RestoreReady(const Sequence& state, int nowTick)
{
    return state.phase == Phase::Restoring &&
           HasElapsedTicks(nowTick, state.phaseStartTick, kRestoreSettleTicks);
}

} // namespace blockin
