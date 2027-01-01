#pragma once
// Shared placement observations. Each cache lasts for one planning pass only.
#include "../block_in_core.h"
#include "../game/game_view.h"

namespace lc {
namespace game {

inline bool IsUsableCoverStack(const ItemStackInfo& info) {
    if (info.empty) return false;
    if (info.blockItem) {
        return info.coverKey.empty() ? true : blockin::IsUsableCoverKey(info.coverKey);
    }
    // Modern fallback when the BlockItem class did not resolve: a non-empty
    // translation key that passes the cover-block filter is still usable.
    if (!info.blockItemClassKnown && !info.coverKey.empty()) {
        return blockin::IsUsableCoverKey(info.coverKey);
    }
    return false;
}

struct BlockInCellCache {
    static const int kCapacity = 256;
    blockin::BlockPos keys[kCapacity];
    signed char kinds[kCapacity];
    int count;

    BlockInCellCache() : count(0) {}

    bool Lookup(GameView& view, const blockin::BlockPos& cell, int* kindOut) {
        if (!kindOut) return false;
        for (int i = 0; i < count; ++i) {
            if (blockin::SamePos(keys[i], cell)) {
                *kindOut = static_cast<int>(kinds[i]);
                return true;
            }
        }
        int kind = -1;
        if (!view.readBlockCell(cell.x, cell.y, cell.z, kind)) return false;
        if (count < kCapacity) {
            keys[count] = cell;
            kinds[count] = static_cast<signed char>(kind);
            ++count;
        }
        *kindOut = kind;
        return true;
    }
};

// 1 = empty, 0 = occupied, -1 = query failed.
inline int BlockInEntityQuery(GameView& view, const blockin::BlockPos& cell) {
    bool empty = false;
    if (!view.readCellEntitiesEmpty(cell.x, cell.y, cell.z, empty)) return -1;
    return empty ? 1 : 0;
}

// 1 = exposed face reachable at point, 0 = invalid, -1 = query failed.
inline int BlockInCheckTargetHit(GameView& view, BlockInCellCache& cache,
                          const blockin::PlacementTarget& target,
                          const blockin::Vec3& point,
                          const blockin::Vec3& eye,
                          const blockin::BlockPos* ignored, int ignoredCount) {
    if (!blockin::IsWithinReach(eye, point)) return 0;
    if (!blockin::IsEyeInFrontOfFace(eye, target.support, target.face)) return 0;
    if (!blockin::IsPointOnFace(target.support, target.face, point)) return 0;
    bool queryFailed = false;
    auto solidFn = [&](const blockin::BlockPos& cell) -> int {
        int kind = -1;
        if (!cache.Lookup(view, cell, &kind)) {
            queryFailed = true;
            return -1;
        }
        return kind == 0 ? 0 : (kind == 1 ? 1 : -1);
    };
    const bool hits = blockin::RayHitsSupportFace(
        eye, point, target.support, target.face, ignored, ignoredCount, solidFn);
    if (queryFailed) return -1;
    return hits ? 1 : 0;
}

} // namespace game
} // namespace lc
