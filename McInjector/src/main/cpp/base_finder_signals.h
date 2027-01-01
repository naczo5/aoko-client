#pragma once

// Pure Base Finder extended signal helpers (clean-room C++11, zero JNI/ImGui):
//   - Category taxonomy & block-ID classifiers for redstone, pistons/observers,
//     beehives/honey nests, amethyst buds/clusters, growth plants, and light anomalies.
//   - Amethyst maturity heat tracker (neighbor propagation, immature-bud veto,
//     empty-band sensitivity fallback, local-peak selection).
//   - Block-light edge anomaly scanner (Y = -58..30, light 0 beside open light 4).
//   - Cross-chunk amethyst formation BFS & vertical plant-length column analysis.
//   - Crosshair ray-AABB focus selection for the live inspect card.

#include "base_finder_common.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <deque>
#include <map>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace lc {

enum class BaseObjectCategory : uint8_t {
    Containers = 0,
    EnderChests = 1,
    Hoppers = 2,
    Machines = 3,
    Redstone = 4,
    Spawners = 5,
    Displays = 6,
    Amethyst = 7,
    Growth = 8,
    Anomalies = 9,
    Count = 10
};

inline const char* BaseObjectCategoryLabel(BaseObjectCategory cat) {
    switch (cat) {
        case BaseObjectCategory::Containers:  return "Containers";
        case BaseObjectCategory::EnderChests: return "Ender chests";
        case BaseObjectCategory::Hoppers:     return "Hoppers";
        case BaseObjectCategory::Machines:    return "Machines";
        case BaseObjectCategory::Redstone:    return "Redstone";
        case BaseObjectCategory::Spawners:    return "Spawners";
        case BaseObjectCategory::Displays:    return "Displays";
        case BaseObjectCategory::Amethyst:    return "Amethyst";
        case BaseObjectCategory::Growth:      return "Growth / bees";
        case BaseObjectCategory::Anomalies:   return "Light anomalies";
        case BaseObjectCategory::Count:
        default:                              return "Objects";
    }
}

inline const char* BaseKindDisplayLabel(BaseBlockKind kind) {
    switch (kind) {
        case BaseBlockKind::Chest:            return "Chest";
        case BaseBlockKind::TrappedChest:     return "Trapped chest";
        case BaseBlockKind::EnderChest:       return "Ender chest";
        case BaseBlockKind::Barrel:           return "Barrel";
        case BaseBlockKind::ShulkerBox:       return "Shulker box";
        case BaseBlockKind::Furnace:          return "Furnace";
        case BaseBlockKind::Hopper:           return "Hopper";
        case BaseBlockKind::DispenserDropper: return "Dispenser/Dropper";
        case BaseBlockKind::BrewingStand:     return "Brewing stand";
        case BaseBlockKind::Beacon:           return "Beacon";
        case BaseBlockKind::EnchantingTable:  return "Enchanting table";
        case BaseBlockKind::Bed:              return "Bed";
        case BaseBlockKind::Spawner:          return "Spawner";
        case BaseBlockKind::TrialSpawner:     return "Trial spawner";
        case BaseBlockKind::Vault:            return "Vault";
        case BaseBlockKind::MinecartChest:    return "Minecart chest";
        case BaseBlockKind::MinecartHopper:   return "Minecart hopper";
        case BaseBlockKind::ItemFrame:        return "Item frame";
        case BaseBlockKind::ArmorStand:       return "Armor stand";
        case BaseBlockKind::Villager:         return "Villager";
        case BaseBlockKind::Tunnel:           return "Tunnel";
        case BaseBlockKind::Machine:          return "Piston/Observer";
        case BaseBlockKind::Redstone:         return "Redstone";
        case BaseBlockKind::Beehive:          return "Beehive";
        case BaseBlockKind::HoneyNest:        return "Honey nest";
        case BaseBlockKind::AmethystCluster:  return "Amethyst cluster";
        case BaseBlockKind::AmethystBud:      return "Amethyst bud";
        case BaseBlockKind::BuddingAmethyst:  return "Budding amethyst";
        case BaseBlockKind::Kelp:             return "Kelp";
        case BaseBlockKind::CaveVine:         return "Cave vines";
        case BaseBlockKind::Vine:             return "Vines";
        case BaseBlockKind::Bamboo:           return "Bamboo";
        case BaseBlockKind::Cocoa:            return "Cocoa";
        case BaseBlockKind::LightAnomaly:     return "Light anomaly";
        case BaseBlockKind::None:
        default:                              return "Block";
    }
}

inline BaseObjectCategory BaseObjectCategoryOf(BaseBlockKind kind) {
    switch (kind) {
        case BaseBlockKind::EnderChest:
            return BaseObjectCategory::EnderChests;
        case BaseBlockKind::Hopper:
        case BaseBlockKind::MinecartHopper:
            return BaseObjectCategory::Hoppers;
        case BaseBlockKind::Furnace:
        case BaseBlockKind::DispenserDropper:
        case BaseBlockKind::BrewingStand:
        case BaseBlockKind::Machine:
            return BaseObjectCategory::Machines;
        case BaseBlockKind::Redstone:
            return BaseObjectCategory::Redstone;
        case BaseBlockKind::Spawner:
        case BaseBlockKind::TrialSpawner:
        case BaseBlockKind::Vault:
            return BaseObjectCategory::Spawners;
        case BaseBlockKind::ItemFrame:
        case BaseBlockKind::ArmorStand:
        case BaseBlockKind::MinecartChest:
            return BaseObjectCategory::Displays;
        case BaseBlockKind::AmethystCluster:
        case BaseBlockKind::AmethystBud:
        case BaseBlockKind::BuddingAmethyst:
            return BaseObjectCategory::Amethyst;
        case BaseBlockKind::Beehive:
        case BaseBlockKind::HoneyNest:
        case BaseBlockKind::Kelp:
        case BaseBlockKind::CaveVine:
        case BaseBlockKind::Vine:
        case BaseBlockKind::Bamboo:
        case BaseBlockKind::Cocoa:
            return BaseObjectCategory::Growth;
        case BaseBlockKind::LightAnomaly:
            return BaseObjectCategory::Anomalies;
        case BaseBlockKind::Chest:
        case BaseBlockKind::TrappedChest:
        case BaseBlockKind::Barrel:
        case BaseBlockKind::ShulkerBox:
        case BaseBlockKind::Beacon:
        case BaseBlockKind::EnchantingTable:
        case BaseBlockKind::Bed:
        default:
            return BaseObjectCategory::Containers;
    }
}

inline bool BaseIsAmethystKind(BaseBlockKind kind) {
    return kind == BaseBlockKind::AmethystCluster ||
           kind == BaseBlockKind::AmethystBud ||
           kind == BaseBlockKind::BuddingAmethyst;
}

inline bool BaseIsGrowthPlantKind(BaseBlockKind kind) {
    return kind == BaseBlockKind::Kelp ||
           kind == BaseBlockKind::CaveVine ||
           kind == BaseBlockKind::Vine ||
           kind == BaseBlockKind::Bamboo;
}

inline bool BaseIsGrowthAnyKind(BaseBlockKind kind) {
    return BaseIsGrowthPlantKind(kind) ||
           kind == BaseBlockKind::Cocoa ||
           kind == BaseBlockKind::Beehive ||
           kind == BaseBlockKind::HoneyNest;
}

// Classifies regular (non-block-entity) section blocks used for DonutSMP-style
// underground base detection (redstone, pistons/observers, beehives, amethyst, growth).
inline BaseBlockKind ClassifyBaseSignalBlockId(const std::string& rawId) {
    const std::string id = BlockEspNormalizeId(rawId);
    if (id.empty()) return BaseBlockKind::None;

    if (id == "piston" || id == "sticky_piston" || id == "observer") {
        return BaseBlockKind::Machine;
    }
    if (id == "redstone_wire" || id == "redstone_dust" ||
        id == "repeater" || id == "comparator" ||
        id == "redstone_torch" || id == "redstone_wall_torch" ||
        id == "lever" || id == "tripwire_hook" ||
        id == "redstone_block" || id == "redstone_lamp" ||
        id == "daylight_detector" || id == "target") {
        return BaseBlockKind::Redstone;
    }
    if (id.size() > 7 && id.compare(id.size() - 7, 7, "_button") == 0) {
        return BaseBlockKind::Redstone;
    }
    if (id.size() > 15 && id.compare(id.size() - 15, 15, "_pressure_plate") == 0) {
        return BaseBlockKind::Redstone;
    }
    if (id == "beehive") return BaseBlockKind::Beehive;
    if (id == "bee_nest") return BaseBlockKind::HoneyNest;

    if (id == "amethyst_cluster") return BaseBlockKind::AmethystCluster;
    if (id == "small_amethyst_bud" || id == "medium_amethyst_bud" ||
        id == "large_amethyst_bud") {
        return BaseBlockKind::AmethystBud;
    }
    if (id == "budding_amethyst") return BaseBlockKind::BuddingAmethyst;

    if (id == "kelp" || id == "kelp_plant") return BaseBlockKind::Kelp;
    if (id == "cave_vines" || id == "cave_vines_plant") return BaseBlockKind::CaveVine;
    if (id == "vine") return BaseBlockKind::Vine;
    if (id == "bamboo" || id == "bamboo_sapling") return BaseBlockKind::Bamboo;
    if (id == "cocoa") return BaseBlockKind::Cocoa;

    return BaseBlockKind::None;
}

inline int BaseAmethystBudStage(const std::string& rawId) {
    const std::string id = BlockEspNormalizeId(rawId);
    if (id == "small_amethyst_bud") return 1;
    if (id == "medium_amethyst_bud") return 2;
    if (id == "large_amethyst_bud") return 3;
    return 0;
}

struct BaseSignalCell {
    int x = 0;
    int y = 0;
    int z = 0;
    BaseBlockKind kind = BaseBlockKind::None;
    uint8_t subStage = 0; // bud stage 1..3 for AmethystBud; honey level for HoneyNest
};

struct BaseLiveMarker {
    double minX = 0.0, minY = 0.0, minZ = 0.0;
    double maxX = 0.0, maxY = 0.0, maxZ = 0.0;
    BaseObjectCategory category = BaseObjectCategory::Containers;
    BaseBlockKind kind = BaseBlockKind::None;
    int count = 1;
    char label[48] = {0};
    char detail[96] = {0};
};

inline void SetMarkerText(char* dst, size_t cap, const char* src) {
    if (!dst || cap == 0) return;
    if (!src) { dst[0] = '\0'; return; }
    snprintf(dst, cap, "%s", src);
}

inline BaseLiveMarker MakeUnitMarker(int x, int y, int z, BaseBlockKind kind,
                                     const char* customLabel = nullptr,
                                     const char* customDetail = nullptr) {
    BaseLiveMarker m;
    m.minX = static_cast<double>(x);
    m.minY = static_cast<double>(y);
    m.minZ = static_cast<double>(z);
    m.maxX = static_cast<double>(x) + 1.0;
    m.maxY = static_cast<double>(y) + 1.0;
    m.maxZ = static_cast<double>(z) + 1.0;
    m.category = BaseObjectCategoryOf(kind);
    m.kind = kind;
    m.count = 1;
    SetMarkerText(m.label, sizeof(m.label),
                  customLabel ? customLabel : BaseKindDisplayLabel(kind));
    if (customDetail) SetMarkerText(m.detail, sizeof(m.detail), customDetail);
    return m;
}

// ── 1. Amethyst maturity heat tracker ───────────────────────────────────────

struct BaseAmethystChunkInfo {
    int selfHeat = 0;
    bool hasUngrownBud = false;
    bool hasMidBlocks = true; // true if any non-air block exists in Y = -16..30
};

struct BaseAmethystPeak {
    int cx = 0;
    int cz = 0;
    int heat = 0;
    bool hasMidBlocks = true;
};

class BaseAmethystHeatTracker {
public:
    enum {
        kDefaultSimRadius = 5,
        kDefaultSensitivity = 6,
        kMinScannedNeighbors = 3,
        kNoMidBlocksSensitivity = 1
    };

    void clear() {
        info_.clear();
        heat_.clear();
        vetoes_.clear();
        appliedRadius_ = kDefaultSimRadius;
    }

    void setRadius(int radius) {
        if (radius < 2) radius = 2;
        if (radius > 16) radius = 16;
        if (radius == appliedRadius_) return;
        appliedRadius_ = radius;
        recomputeField();
    }

    void upsertChunk(int cx, int cz, const BaseAmethystChunkInfo& next) {
        const uint64_t key = BaseChunkKey(cx, cz);
        std::unordered_map<uint64_t, BaseAmethystChunkInfo>::iterator it = info_.find(key);
        if (it != info_.end()) {
            const BaseAmethystChunkInfo prev = it->second;
            if (prev.selfHeat > 0) addArea(cx, cz, -prev.selfHeat, heat_);
            if (prev.hasUngrownBud) addArea(cx, cz, -1, vetoes_);
        }
        info_[key] = next;
        if (next.selfHeat > 0) addArea(cx, cz, next.selfHeat, heat_);
        if (next.hasUngrownBud) addArea(cx, cz, 1, vetoes_);
    }

    void forgetChunk(int cx, int cz) {
        const uint64_t key = BaseChunkKey(cx, cz);
        std::unordered_map<uint64_t, BaseAmethystChunkInfo>::iterator it = info_.find(key);
        if (it == info_.end()) return;
        if (it->second.selfHeat > 0) addArea(cx, cz, -it->second.selfHeat, heat_);
        if (it->second.hasUngrownBud) addArea(cx, cz, -1, vetoes_);
        info_.erase(it);
    }

    // Evicts tracked chunks outside [pcx-keepRadius, pcx+keepRadius] x [pcz-keepRadius, pcz+keepRadius]
    // and optionally reports the evicted chunk keys so callers can retire stale peak indices
    // without wiping persisted site records.
    void evictOutside(int pcx, int pcz, int keepRadius, std::vector<uint64_t>* evictedKeys) {
        if (keepRadius < 0) keepRadius = 0;
        std::vector<uint64_t> drop;
        for (std::unordered_map<uint64_t, BaseAmethystChunkInfo>::const_iterator it = info_.begin();
             it != info_.end(); ++it) {
            const int dx = BaseChunkKeyX(it->first) - pcx;
            const int dz = BaseChunkKeyZ(it->first) - pcz;
            if (dx < -keepRadius || dx > keepRadius || dz < -keepRadius || dz > keepRadius) {
                drop.push_back(it->first);
            }
        }
        for (size_t i = 0; i < drop.size(); ++i) {
            forgetChunk(BaseChunkKeyX(drop[i]), BaseChunkKeyZ(drop[i]));
            if (evictedKeys) evictedKeys->push_back(drop[i]);
        }
    }

    std::vector<BaseAmethystPeak> computePeaks(int sensitivity = kDefaultSensitivity) const {
        if (sensitivity < 1) sensitivity = 1;
        std::unordered_map<uint64_t, int> eligible;
        for (std::unordered_map<uint64_t, int>::const_iterator it = heat_.begin();
             it != heat_.end(); ++it) {
            if (it->second <= 0) continue;
            if (vetoes_.find(it->first) != vetoes_.end()) continue;
            const int cx = BaseChunkKeyX(it->first);
            const int cz = BaseChunkKeyZ(it->first);
            if (info_.find(it->first) == info_.end()) continue;
            if (scannedNeighbors(cx, cz) < kMinScannedNeighbors) continue;
            eligible[it->first] = it->second;
        }

        std::vector<BaseAmethystPeak> out;
        for (std::unordered_map<uint64_t, int>::const_iterator it = eligible.begin();
             it != eligible.end(); ++it) {
            const uint64_t key = it->first;
            const int val = it->second;
            const int cx = BaseChunkKeyX(key);
            const int cz = BaseChunkKeyZ(key);
            std::unordered_map<uint64_t, BaseAmethystChunkInfo>::const_iterator ci = info_.find(key);
            const bool hasMid = (ci == info_.end()) ? true : ci->second.hasMidBlocks;
            const int threshold = hasMid ? sensitivity : kNoMidBlocksSensitivity;
            if (val < threshold) continue;
            std::unordered_map<uint64_t, BaseAmethystChunkInfo>::const_iterator selfIt = info_.find(key);
            const int selfHeatVal = (selfIt == info_.end()) ? 0 : selfIt->second.selfHeat;
            bool peak = true;
            for (int dx = -appliedRadius_; dx <= appliedRadius_ && peak; ++dx) {
                for (int dz = -appliedRadius_; dz <= appliedRadius_; ++dz) {
                    if (dx == 0 && dz == 0) continue;
                    const int ncx = cx + dx;
                    const int ncz = cz + dz;
                    const uint64_t nk = BaseChunkKey(ncx, ncz);
                    std::unordered_map<uint64_t, int>::const_iterator nit = eligible.find(nk);
                    if (nit == eligible.end()) continue;
                    if (nit->second > val) {
                        peak = false;
                        break;
                    }
                    if (nit->second == val) {
                        // Break equal-heat plateau ties deterministically (higher selfHeat, then smaller cx, cz).
                        std::unordered_map<uint64_t, BaseAmethystChunkInfo>::const_iterator nInfo = info_.find(nk);
                        const int nSelf = (nInfo == info_.end()) ? 0 : nInfo->second.selfHeat;
                        if (nSelf > selfHeatVal ||
                            (nSelf == selfHeatVal && (ncx < cx || (ncx == cx && ncz < cz)))) {
                            peak = false;
                            break;
                        }
                    }
                }
            }
            if (peak) {
                BaseAmethystPeak p;
                p.cx = cx;
                p.cz = cz;
                p.heat = val;
                p.hasMidBlocks = hasMid;
                out.push_back(p);
            }
        }
        return out;
    }

    size_t trackedChunkCount() const { return info_.size(); }

private:
    void addArea(int cx, int cz, int delta, std::unordered_map<uint64_t, int>& target) {
        if (delta == 0) return;
        for (int dx = -appliedRadius_; dx <= appliedRadius_; ++dx) {
            for (int dz = -appliedRadius_; dz <= appliedRadius_; ++dz) {
                const uint64_t k = BaseChunkKey(cx + dx, cz + dz);
                const int next = target[k] + delta;
                if (next > 0) target[k] = next;
                else target.erase(k);
            }
        }
    }

    void recomputeField() {
        heat_.clear();
        vetoes_.clear();
        for (std::unordered_map<uint64_t, BaseAmethystChunkInfo>::const_iterator it = info_.begin();
             it != info_.end(); ++it) {
            const int cx = BaseChunkKeyX(it->first);
            const int cz = BaseChunkKeyZ(it->first);
            if (it->second.selfHeat > 0) addArea(cx, cz, it->second.selfHeat, heat_);
            if (it->second.hasUngrownBud) addArea(cx, cz, 1, vetoes_);
        }
    }

    int scannedNeighbors(int cx, int cz) const {
        int count = 0;
        for (int dx = -1; dx <= 1; ++dx) {
            for (int dz = -1; dz <= 1; ++dz) {
                if (dx == 0 && dz == 0) continue;
                if (info_.find(BaseChunkKey(cx + dx, cz + dz)) != info_.end()) {
                    ++count;
                }
            }
        }
        return count;
    }

    int appliedRadius_ = kDefaultSimRadius;
    std::unordered_map<uint64_t, BaseAmethystChunkInfo> info_;
    std::unordered_map<uint64_t, int> heat_;
    std::unordered_map<uint64_t, int> vetoes_;
};

// ── 2. Block-light edge anomaly detector (Y = -58..30) ──────────────────────

// Decodes a vanilla Minecraft DataLayer (2048-byte nibble array, index = (y<<8)|(z<<4)|x).
inline uint8_t ReadDataLayerNibble(const uint8_t* data, int lx, int ly, int lz) {
    if (!data) return 0;
    const int idx = ((ly & 15) << 8) | ((lz & 15) << 4) | (lx & 15);
    const uint8_t byteVal = data[idx >> 1];
    return static_cast<uint8_t>((idx & 1) ? ((byteVal >> 4) & 0x0f) : (byteVal & 0x0f));
}

struct LightEdgePos {
    int x = 0;
    int y = 0;
    int z = 0;
};

inline int FloorDiv16(int v) {
    return (v >= 0) ? (v / 16) : -(((-v) + 15) / 16);
}

struct LightEdgeGrid {
    enum {
        kMinY = -58,
        kMaxY = 30,
        kFirstSection = -5,
        kSectionCount = 8, // sections -5..2
        kEdgeLight = 4,
        kPadW = 18,
        kGridH = (kMaxY - kMinY + 1)
    };

    // Indexed by ((dx+1)*3 + (dz+1))*kSectionCount + (sy - kFirstSection).
    // nullptr means empty/dark section.
    const uint8_t* layers[9 * kSectionCount];
    // Open-cell mask for center chunk and its 1-block border:
    // x in [-1, 16], z in [-1, 16], y in [kMinY, kMaxY].
    // Stored as 1 byte per cell: 1 = air or amethyst_cluster, 0 = solid/other.
    std::vector<uint8_t> open;

    LightEdgeGrid() : open(static_cast<size_t>(kPadW * kPadW * kGridH), 0) {
        for (int i = 0; i < 9 * kSectionCount; ++i) layers[i] = nullptr;
    }

    static int layerSlot(int dx, int dz, int sIdx) {
        return ((dx + 1) * 3 + (dz + 1)) * kSectionCount + sIdx;
    }

    void setOpen(int lx, int wy, int lz, bool isOpen) {
        if (lx < -1 || lx > 16 || lz < -1 || lz > 16 || wy < kMinY || wy > kMaxY) return;
        const int gy = wy - kMinY;
        open[static_cast<size_t>((gy * kPadW + (lz + 1)) * kPadW + (lx + 1))] = isOpen ? 1 : 0;
    }

    bool isOpen(int lx, int wy, int lz) const {
        if (lx < -1 || lx > 16 || lz < -1 || lz > 16 || wy < kMinY || wy > kMaxY) return false;
        const int gy = wy - kMinY;
        return open[static_cast<size_t>((gy * kPadW + (lz + 1)) * kPadW + (lx + 1))] != 0;
    }

    uint8_t lightAtLocal(int lx, int wy, int lz) const {
        const int sy = FloorDiv16(wy);
        const int sIdx = sy - kFirstSection;
        if (sIdx < 0 || sIdx >= kSectionCount) return 0;
        const int dx = FloorDiv16(lx);
        const int dz = FloorDiv16(lz);
        if (dx < -1 || dx > 1 || dz < -1 || dz > 1) return 0;
        const uint8_t* ptr = layers[layerSlot(dx, dz, sIdx)];
        if (!ptr) return 0;
        return ReadDataLayerNibble(ptr, lx, wy, lz);
    }

    bool nearLightSection(int sy) const {
        for (int dx = -1; dx <= 1; ++dx) {
            for (int dz = -1; dz <= 1; ++dz) {
                for (int nsy = sy - 1; nsy <= sy + 1; ++nsy) {
                    const int sIdx = nsy - kFirstSection;
                    if (sIdx < 0 || sIdx >= kSectionCount) continue;
                    if (layers[layerSlot(dx, dz, sIdx)] != nullptr) return true;
                }
            }
        }
        return false;
    }
};

// Pure-C++ pre-pass over light layers only: collects (lx, wy, lz) cells that have
// block light 0, no neighbor > 4, and at least one neighbor at light 4, so the JNI
// caller only queries block states for these rare candidate cells.
inline void CollectLightEdgeCandidates(const LightEdgeGrid& grid,
                                       std::vector<LightEdgePos>& outCandidates,
                                       size_t maxCandidates = 4096) {
    outCandidates.clear();
    static const int kDirs[6][3] = {
        {1, 0, 0}, {-1, 0, 0}, {0, 1, 0}, {0, -1, 0}, {0, 0, 1}, {0, 0, -1}
    };
    for (int sy = -4; sy <= 1; ++sy) {
        if (!grid.nearLightSection(sy)) continue;
        const int kMinYVal = LightEdgeGrid::kMinY;
        const int kMaxYVal = LightEdgeGrid::kMaxY;
        const int yFrom = (std::max)(kMinYVal, sy << 4);
        const int yTo = (std::min)(kMaxYVal, (sy << 4) + 15);
        for (int wy = yFrom; wy <= yTo; ++wy) {
            for (int lz = 0; lz < 16; ++lz) {
                for (int lx = 0; lx < 16; ++lx) {
                    if (grid.lightAtLocal(lx, wy, lz) != 0) continue;
                    uint8_t brightest = 0;
                    bool rejected = false;
                    for (int d = 0; d < 6; ++d) {
                        const uint8_t v = grid.lightAtLocal(
                            lx + kDirs[d][0], wy + kDirs[d][1], lz + kDirs[d][2]);
                        if (v > LightEdgeGrid::kEdgeLight) { rejected = true; break; }
                        if (v > brightest) brightest = v;
                    }
                    if (!rejected && brightest == LightEdgeGrid::kEdgeLight) {
                        LightEdgePos p;
                        p.x = lx; p.y = wy; p.z = lz;
                        outCandidates.push_back(p);
                        if (outCandidates.size() >= maxCandidates) return;
                    }
                }
            }
        }
    }
}

// Returns up to `maxHits` light-anomaly cells in the center chunk (cx, cz).
inline int DetectBlockLightAnomalies(const LightEdgeGrid& grid,
                                     int chunkX, int chunkZ,
                                     std::vector<LightEdgePos>& outHits,
                                     size_t maxHits = 256) {
    outHits.clear();
    int count = 0;
    const int baseX = chunkX << 4;
    const int baseZ = chunkZ << 4;
    static const int kDirs[6][3] = {
        {1, 0, 0}, {-1, 0, 0}, {0, 1, 0}, {0, -1, 0}, {0, 0, 1}, {0, 0, -1}
    };

    for (int sy = -4; sy <= 1; ++sy) {
        if (!grid.nearLightSection(sy)) continue;
        const int kMinYVal = LightEdgeGrid::kMinY;
        const int kMaxYVal = LightEdgeGrid::kMaxY;
        const int yFrom = (std::max)(kMinYVal, sy << 4);
        const int yTo = (std::min)(kMaxYVal, (sy << 4) + 15);
        for (int wy = yFrom; wy <= yTo; ++wy) {
            for (int lz = 0; lz < 16; ++lz) {
                for (int lx = 0; lx < 16; ++lx) {
                    if (!grid.isOpen(lx, wy, lz)) continue;
                    if (grid.lightAtLocal(lx, wy, lz) != 0) continue;
                    uint8_t brightest = 0;
                    bool litOpening = false;
                    bool rejected = false;
                    for (int d = 0; d < 6; ++d) {
                        const int nx = lx + kDirs[d][0];
                        const int ny = wy + kDirs[d][1];
                        const int nz = lz + kDirs[d][2];
                        const uint8_t v = grid.lightAtLocal(nx, ny, nz);
                        if (v > LightEdgeGrid::kEdgeLight) {
                            rejected = true;
                            break;
                        }
                        if (v > brightest) brightest = v;
                        if (v == LightEdgeGrid::kEdgeLight && !litOpening &&
                            grid.isOpen(nx, ny, nz)) {
                            litOpening = true;
                        }
                    }
                    if (!rejected && brightest == LightEdgeGrid::kEdgeLight && litOpening) {
                        ++count;
                        if (outHits.size() < maxHits) {
                            LightEdgePos p;
                            p.x = baseX + lx;
                            p.y = wy;
                            p.z = baseZ + lz;
                            outHits.push_back(p);
                        }
                    }
                }
            }
        }
    }
    return count;
}

// ── 3. Amethyst formation & plant-length analyzers ──────────────────────────

struct BaseBlockPos3i {
    int x, y, z;
    bool operator==(const BaseBlockPos3i& o) const {
        return x == o.x && y == o.y && z == o.z;
    }
};

struct BaseBlockPos3iHash {
    size_t operator()(const BaseBlockPos3i& p) const {
        uint64_t h = static_cast<uint64_t>(static_cast<uint32_t>(p.x)) * 0x9e3779b97f4a7c15ull;
        h ^= static_cast<uint64_t>(static_cast<uint32_t>(p.y)) * 0xbf58476d1ce4e5b9ull;
        h ^= static_cast<uint64_t>(static_cast<uint32_t>(p.z)) * 0x94d049bb133111ebull;
        return static_cast<size_t>(h ^ (h >> 30));
    }
};

inline void AnalyzeAmethystFormations(const std::vector<BaseSignalCell>& cells,
                                      int minClusters,
                                      int minMaturityPct,
                                      bool includeImmature,
                                      std::vector<BaseLiveMarker>& outMarkers) {
    std::unordered_map<BaseBlockPos3i, BaseSignalCell, BaseBlockPos3iHash> byPos;
    for (size_t i = 0; i < cells.size(); ++i) {
        if (!BaseIsAmethystKind(cells[i].kind)) continue;
        BaseBlockPos3i p = { cells[i].x, cells[i].y, cells[i].z };
        byPos[p] = cells[i];
    }
    static const int kDirs[6][3] = {
        {1, 0, 0}, {-1, 0, 0}, {0, 1, 0}, {0, -1, 0}, {0, 0, 1}, {0, 0, -1}
    };
    while (!byPos.empty()) {
        std::deque<BaseBlockPos3i> todo;
        todo.push_back(byPos.begin()->first);
        int mature = 0, smallBuds = 0, medBuds = 0, largeBuds = 0, budding = 0, total = 0;
        BaseBounds3i b;
        while (!todo.empty()) {
            const BaseBlockPos3i cur = todo.front();
            todo.pop_front();
            std::unordered_map<BaseBlockPos3i, BaseSignalCell, BaseBlockPos3iHash>::iterator it =
                byPos.find(cur);
            if (it == byPos.end()) continue;
            const BaseSignalCell cell = it->second;
            byPos.erase(it);
            b.include(cell.x, cell.y, cell.z);
            ++total;
            if (cell.kind == BaseBlockKind::AmethystCluster) ++mature;
            else if (cell.kind == BaseBlockKind::AmethystBud) {
                if (cell.subStage == 1) ++smallBuds;
                else if (cell.subStage == 2) ++medBuds;
                else ++largeBuds;
            } else if (cell.kind == BaseBlockKind::BuddingAmethyst) {
                ++budding;
            }
            for (int d = 0; d < 6; ++d) {
                BaseBlockPos3i nb = { cur.x + kDirs[d][0], cur.y + kDirs[d][1], cur.z + kDirs[d][2] };
                if (byPos.find(nb) != byPos.end()) todo.push_back(nb);
            }
        }
        const int buds = smallBuds + medBuds + largeBuds;
        const int maturity = (mature + buds == 0) ? 0 : (100 * mature) / (mature + buds);
        if (includeImmature || (budding > 0 && mature >= minClusters && maturity >= minMaturityPct)) {
            BaseLiveMarker m;
            m.minX = static_cast<double>(b.minX);
            m.minY = static_cast<double>(b.minY);
            m.minZ = static_cast<double>(b.minZ);
            m.maxX = static_cast<double>(b.maxX) + 1.0;
            m.maxY = static_cast<double>(b.maxY) + 1.0;
            m.maxZ = static_cast<double>(b.maxZ) + 1.0;
            m.category = BaseObjectCategory::Amethyst;
            m.kind = BaseBlockKind::AmethystCluster;
            m.count = total;
            SetMarkerText(m.label, sizeof(m.label), "Amethyst formation");
            snprintf(m.detail, sizeof(m.detail), "%d mature / %d buds (%d%%)",
                     mature, buds, maturity);
            outMarkers.push_back(m);
        }
    }
}

inline int BasePlantLengthThreshold(BaseBlockKind kind) {
    switch (kind) {
        case BaseBlockKind::Kelp:     return 16;
        case BaseBlockKind::Vine:     return 16;
        case BaseBlockKind::CaveVine: return 20;
        case BaseBlockKind::Bamboo:   return 14;
        default:                      return 99999;
    }
}

inline void AnalyzePlantColumns(const std::vector<BaseSignalCell>& cells,
                                bool includeShort,
                                std::vector<BaseLiveMarker>& outMarkers) {
    std::unordered_map<BaseBlockPos3i, BaseBlockKind, BaseBlockPos3iHash> byPos;
    for (size_t i = 0; i < cells.size(); ++i) {
        if (!BaseIsGrowthPlantKind(cells[i].kind)) continue;
        BaseBlockPos3i p = { cells[i].x, cells[i].y, cells[i].z };
        byPos[p] = cells[i].kind;
    }
    for (std::unordered_map<BaseBlockPos3i, BaseBlockKind, BaseBlockPos3iHash>::const_iterator it =
             byPos.begin();
         it != byPos.end(); ++it) {
        const BaseBlockPos3i start = it->first;
        const BaseBlockKind kind = it->second;
        BaseBlockPos3i below = { start.x, start.y - 1, start.z };
        std::unordered_map<BaseBlockPos3i, BaseBlockKind, BaseBlockPos3iHash>::const_iterator bit =
            byPos.find(below);
        if (bit != byPos.end() && bit->second == kind) continue;
        int len = 0;
        BaseBlockPos3i cur = start;
        while (true) {
            std::unordered_map<BaseBlockPos3i, BaseBlockKind, BaseBlockPos3iHash>::const_iterator cit =
                byPos.find(cur);
            if (cit == byPos.end() || cit->second != kind) break;
            ++len;
            ++cur.y;
        }
        const int thresh = BasePlantLengthThreshold(kind);
        if (!includeShort && len < thresh) continue;
        BaseLiveMarker m;
        m.minX = static_cast<double>(start.x);
        m.minY = static_cast<double>(start.y);
        m.minZ = static_cast<double>(start.z);
        m.maxX = static_cast<double>(start.x) + 1.0;
        m.maxY = static_cast<double>(cur.y);
        m.maxZ = static_cast<double>(start.z) + 1.0;
        m.category = BaseObjectCategory::Growth;
        m.kind = kind;
        m.count = len;
        char lbl[48];
        snprintf(lbl, sizeof(lbl), "%s growth", BaseKindDisplayLabel(kind));
        SetMarkerText(m.label, sizeof(m.label), lbl);
        snprintf(m.detail, sizeof(m.detail), "%d blocks long (threshold %d)", len, thresh);
        outMarkers.push_back(m);
    }
}

// ── 4. Crosshair ray-AABB focus for the live inspect card ───────────────────

struct BaseInspectFocus {
    bool valid = false;
    size_t targetIndex = 0;
    double distance = 0.0;
    std::vector<size_t> nearbyIndices;
};

inline bool RayIntersectsAabb(double ox, double oy, double oz,
                              double dx, double dy, double dz,
                              double maxT,
                              double minX, double minY, double minZ,
                              double maxX, double maxY, double maxZ,
                              double& outT) {
    double tMin = 0.0;
    double tMax = maxT;
    const double orig[3] = { ox, oy, oz };
    const double dir[3] = { dx, dy, dz };
    const double bMin[3] = { minX, minY, minZ };
    const double bMax[3] = { maxX, maxY, maxZ };
    for (int i = 0; i < 3; ++i) {
        if (std::fabs(dir[i]) < 1e-8) {
            if (orig[i] < bMin[i] || orig[i] > bMax[i]) return false;
        } else {
            const double inv = 1.0 / dir[i];
            double t1 = (bMin[i] - orig[i]) * inv;
            double t2 = (bMax[i] - orig[i]) * inv;
            if (t1 > t2) std::swap(t1, t2);
            if (t1 > tMin) tMin = t1;
            if (t2 < tMax) tMax = t2;
            if (tMin > tMax) return false;
        }
    }
    outT = tMin;
    return true;
}

inline double AabbDistanceToPoint(const BaseLiveMarker& m, double px, double py, double pz) {
    const double dx = px < m.minX ? m.minX - px : (px > m.maxX ? px - m.maxX : 0.0);
    const double dy = py < m.minY ? m.minY - py : (py > m.maxY ? py - m.maxY : 0.0);
    const double dz = pz < m.minZ ? m.minZ - pz : (pz > m.maxZ ? pz - m.maxZ : 0.0);
    return std::sqrt(dx * dx + dy * dy + dz * dz);
}

inline BaseInspectFocus FindCrosshairFocus(const std::vector<BaseLiveMarker>& markers,
                                           double eyeX, double eyeY, double eyeZ,
                                           double dirX, double dirY, double dirZ,
                                           double maxRange = 128.0) {
    BaseInspectFocus focus;
    if (!std::isfinite(eyeX) || !std::isfinite(eyeY) || !std::isfinite(eyeZ)) return focus;
    const double dLen = std::sqrt(dirX * dirX + dirY * dirY + dirZ * dirZ);
    if (dLen < 1e-6 || !std::isfinite(dLen)) return focus;
    const double nx = dirX / dLen;
    const double ny = dirY / dLen;
    const double nz = dirZ / dLen;

    bool exactBest = false;
    double bestT = maxRange + 1.0;
    for (size_t i = 0; i < markers.size(); ++i) {
        const BaseLiveMarker& m = markers[i];
        const double dist = AabbDistanceToPoint(m, eyeX, eyeY, eyeZ);
        if (dist > maxRange) continue;
        double tExact = 0.0;
        const bool inside =
            eyeX >= m.minX && eyeX <= m.maxX &&
            eyeY >= m.minY && eyeY <= m.maxY &&
            eyeZ >= m.minZ && eyeZ <= m.maxZ;
        const bool hit = inside || RayIntersectsAabb(
            eyeX, eyeY, eyeZ, nx, ny, nz, maxRange,
            m.minX, m.minY, m.minZ, m.maxX, m.maxY, m.maxZ, tExact);
        double tUse = tExact;
        if (!hit) {
            const double pad = (std::min)(2.0, dist * 0.035) + 0.15;
            if (!RayIntersectsAabb(
                    eyeX, eyeY, eyeZ, nx, ny, nz, maxRange,
                    m.minX - pad, m.minY - pad, m.minZ - pad,
                    m.maxX + pad, m.maxY + pad, m.maxZ + pad, tUse)) {
                continue;
            }
        }
        if (!focus.valid || (hit && !exactBest) || (hit == exactBest && tUse < bestT)) {
            focus.valid = true;
            focus.targetIndex = i;
            focus.distance = dist;
            exactBest = hit;
            bestT = tUse;
        }
    }
    if (!focus.valid) return focus;

    const BaseLiveMarker& target = markers[focus.targetIndex];
    const double pad = 12.0;
    for (size_t i = 0; i < markers.size(); ++i) {
        const BaseLiveMarker& m = markers[i];
        if (AabbDistanceToPoint(m, eyeX, eyeY, eyeZ) > maxRange) continue;
        if (m.maxX >= target.minX - pad && m.minX <= target.maxX + pad &&
            m.maxY >= target.minY - pad && m.minY <= target.maxY + pad &&
            m.maxZ >= target.minZ - pad && m.minZ <= target.maxZ + pad) {
            focus.nearbyIndices.push_back(i);
        }
    }
    return focus;
}

} // namespace lc
