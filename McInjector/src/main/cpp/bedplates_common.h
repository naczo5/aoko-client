#pragma once

// Pure BedPlates helpers (Vape V4.21 BedPlates port). Header-only, no JNI/ImGui.
// Layer shell sampling + frequency aggregation around a bed head/foot pair.
// Facing indices match Minecraft EnumFacing.getIndex(): NORTH=2 SOUTH=3 WEST=4 EAST=5.

#include <algorithm>
#include <cmath>
#include <string>
#include <utility>
#include <vector>
#include <map>
#include <cctype>

#include "block_esp_common.h"

namespace lc {

enum BedFacingIndex {
    kBedFacingNorth = 2,
    kBedFacingSouth = 3,
    kBedFacingWest  = 4,
    kBedFacingEast  = 5
};

inline bool IsBedBlockId(const std::string& rawId) {
    std::string id = BlockEspNormalizeId(rawId);
    if (id == "bed" || id == "bedblock" || id == "bed_name") return true;
    if (id.size() <= 4 || id.compare(id.size() - 4, 4, "_bed") != 0) return false;
    static const char* const beds[] = {
        "white_bed", "orange_bed", "magenta_bed", "light_blue_bed",
        "yellow_bed", "lime_bed", "pink_bed", "gray_bed",
        "light_gray_bed", "cyan_bed", "purple_bed", "blue_bed",
        "brown_bed", "green_bed", "red_bed", "black_bed"
    };
    for (const char* bed : beds) {
        if (id == bed) return true;
    }
    return false;
}

// Class.getName() includes the package. FlowerBedBlock is a separate block.
inline bool IsBedBlockClassName(const std::string& name) {
    const size_t dot = name.rfind('.');
    const size_t start = dot == std::string::npos ? 0 : dot + 1;
    return name.compare(start, std::string::npos, "BedBlock") == 0
        || name.compare(start, std::string::npos, "Bed") == 0;
}

// Blocks that must never appear on a BedPlate (air variants, empty).
// 1.8.9 Forge sometimes surfaces "tile.air.name" → normalized "air_name" ("Air Name").
inline bool IsIgnorableBedPlateBlockId(const std::string& rawId) {
    std::string id = BlockEspNormalizeId(rawId);
    if (id.empty()) return true;
    if (id == "air" || id == "air_name" || id == "cave_air" || id == "void_air") return true;
    if (id == "empty" || id == "null" || id == "none") return true;
    // Catch any remaining air* token without eating unrelated ids like "stairs".
    if (id.size() >= 3 && id.compare(0, 3, "air") == 0
        && (id.size() == 3 || id[3] == '_')) return true;
    if (id.size() > 4 && id.compare(id.size() - 4, 4, "_air") == 0) return true;
    return false;
}

// Map foot offset (relative to head) to Vape/Minecraft facing index.
// Returns 2..5, or 2 (NORTH) when offset is zero/unknown.
inline int BedFacingFromFootOffset(int ox, int oz) {
    if (oz > 0) return kBedFacingNorth;
    if (oz < 0) return kBedFacingSouth;
    if (ox > 0) return kBedFacingWest;
    if (ox < 0) return kBedFacingEast;
    return kBedFacingNorth;
}

inline void BedFootOffsetFromFacing(int facing, int* outOx, int* outOz) {
    int ox = 0, oz = 0;
    if (facing == kBedFacingNorth) oz = 1;
    else if (facing == kBedFacingSouth) oz = -1;
    else if (facing == kBedFacingWest) ox = 1;
    else if (facing == kBedFacingEast) ox = -1;
    // facing == 0 (or anything else): unpaired / unknown — no foot offset.
    if (outOx) *outOx = ox;
    if (outOz) *outOz = oz;
}

// Prefer the "canonical" half of a bed pair so each bed is counted once.
// Keep the block that has no adjacent bed at -X/-Z (lower key of the pair).
inline bool BedPlatesIsCanonicalHalf(bool hasNegXBed, bool hasNegZBed) {
    return !(hasNegXBed || hasNegZBed);
}

inline double BedPlatesHorizDist(int x0, int z0, int x1, int z1) {
    double dx = (double)(x0 - x1);
    double dz = (double)(z0 - z1);
    return std::sqrt(dx * dx + dz * dz);
}

struct BedPlateSample {
    int x, y, z;
    int layer;
};

// Generate hollow-shell samples around a bed for layers 1..3 (Vape updateCountStates).
// headX/Y/Z is the canonical bed position; facing expands the AABB over the foot.
inline void CollectBedPlateSamples(int headX, int headY, int headZ, int facing,
                                   std::vector<BedPlateSample>& out) {
    out.clear();
    int bedOffsetX = 0, bedOffsetZ = 0;
    BedFootOffsetFromFacing(facing, &bedOffsetX, &bedOffsetZ);

    const int layerLimit = 4;
    for (int radius = 1; radius < layerLimit; ++radius) {
        int minX = -radius;
        int minZ = -radius;
        int maxX = radius;
        int maxZ = radius;
        int ox = bedOffsetX;
        int oz = bedOffsetZ;
        if (facing == kBedFacingNorth) { ++maxZ; }
        if (facing == kBedFacingSouth) { --minZ; }
        if (facing == kBedFacingWest)  { ++maxX; }
        if (facing == kBedFacingEast)  { --minX; }

        for (int offsetY = 0; offsetY <= radius; ++offsetY) {
            for (int offsetX = minX; offsetX <= maxX; ++offsetX) {
                for (int offsetZ = minZ; offsetZ <= maxZ; ++offsetZ) {
                    if (offsetX != minX && offsetX != maxX
                        && offsetZ != minZ && offsetZ != maxZ
                        && std::abs(offsetY) != radius) {
                        continue;
                    }
                    double distanceFromFoot =
                        BedPlatesHorizDist(headX, headZ, headX + offsetX, headZ + offsetZ)
                        + (double)offsetY;
                    double distanceFromHead =
                        BedPlatesHorizDist(headX + ox, headZ + oz,
                                           headX + offsetX, headZ + offsetZ)
                        + (double)offsetY;
                    bool belongsToOuterLayer =
                        distanceFromFoot > (double)radius && distanceFromHead > (double)radius;
                    int targetLayer = belongsToOuterLayer ? radius + 1 : radius;
                    if (targetLayer >= layerLimit) continue;
                    BedPlateSample s;
                    s.x = headX + offsetX;
                    s.y = headY + offsetY;
                    s.z = headZ + offsetZ;
                    s.layer = targetLayer;
                    out.push_back(s);
                }
            }
        }
    }
}

struct BedPlateCountState {
    int x = 0, y = 0, z = 0;
    // layer -> (blockId -> count)
    std::map<int, std::map<std::string, int> > layerCounts;
    // layer -> ids sorted by descending frequency
    std::map<int, std::vector<std::string> > sortedLayers;

    void clearCounts() {
        layerCounts.clear();
        sortedLayers.clear();
    }

    void incrementBlock(int layer, const std::string& blockId) {
        if (IsIgnorableBedPlateBlockId(blockId)) return;
        if (IsBedBlockId(blockId)) return;
        std::string id = BlockEspNormalizeId(blockId);
        if (id.empty()) return;
        layerCounts[layer][id] += 1;
    }

    void sortLayersByFrequency() {
        sortedLayers.clear();
        for (std::map<int, std::map<std::string, int> >::const_iterator it = layerCounts.begin();
             it != layerCounts.end(); ++it) {
            std::vector<std::pair<std::string, int> > entries(
                it->second.begin(), it->second.end());
            std::sort(entries.begin(), entries.end(),
                      [](const std::pair<std::string, int>& a,
                         const std::pair<std::string, int>& b) {
                          if (a.second != b.second) return a.second > b.second;
                          return a.first < b.first;
                      });
            std::vector<std::string>& sorted = sortedLayers[it->first];
            sorted.reserve(entries.size());
            for (size_t i = 0; i < entries.size(); ++i)
                sorted.push_back(entries[i].first);
        }
    }

    // Unique block ids across layers 1..3 (first appearance wins), matching Vape renderPlate.
    void collectVisibleBlockIds(std::vector<std::string>& out) const {
        out.clear();
        for (int layer = 1; layer < 4; ++layer) {
            std::map<int, std::vector<std::string> >::const_iterator it = sortedLayers.find(layer);
            if (it == sortedLayers.end()) break;
            int visibleInLayer = 0;
            for (size_t i = 0; i < it->second.size(); ++i) {
                const std::string& id = it->second[i];
                if (id.empty()) continue;
                ++visibleInLayer;
                bool already = false;
                for (size_t j = 0; j < out.size(); ++j) {
                    if (out[j] == id) { already = true; break; }
                }
                if (!already) out.push_back(id);
            }
            if (visibleInLayer == 0) break;
        }
    }
};

// "white_wool" -> "White Wool", "end_stone" -> "End Stone", "bed" -> "Bed"
inline std::string BedPlatePrettyLabel(const std::string& rawId) {
    std::string id = BlockEspNormalizeId(rawId);
    if (id.empty()) return "?";
    std::string out;
    out.reserve(id.size() + 4);
    bool cap = true;
    for (size_t i = 0; i < id.size(); ++i) {
        char c = id[i];
        if (c == '_') {
            out.push_back(' ');
            cap = true;
            continue;
        }
        if (cap) {
            out.push_back((char)std::toupper((unsigned char)c));
            cap = false;
        } else {
            out.push_back(c);
        }
    }
    return out;
}

// Compact plate chip label (readable without textures). Prefer known bedwars blocks.
inline std::string BedPlateShortLabel(const std::string& rawId) {
    std::string id = BlockEspNormalizeId(rawId);
    if (id.empty()) return "?";
    if (id.find("obsidian") != std::string::npos) return "Obs";
    if (id.find("end_stone") != std::string::npos || id == "whitestone") return "ES";
    if (id.find("glass") != std::string::npos) return "Gls";
    if (id.find("ladder") != std::string::npos) return "Ldr";
    if (id.find("water") != std::string::npos) return "H2O";
    if (id.find("lava") != std::string::npos) return "Lav";
    if (id.find("sandstone") != std::string::npos) return "SS";
    if (id.find("concrete") != std::string::npos) return "Cnc";
    if (id.find("terracotta") != std::string::npos || id.find("hardenedclay") != std::string::npos
        || id.find("stainedclay") != std::string::npos || id.find("clayhardened") != std::string::npos)
        return "Ter";
    if (id.find("plank") != std::string::npos || id.find("wood") != std::string::npos
        || id.find("log") != std::string::npos) return "Wd";
    if (id.find("iron") != std::string::npos) return "Irn";
    if (id.find("wool") != std::string::npos || id == "cloth") {
        if (id.find("white") != std::string::npos) return "WWl";
        if (id.find("red") != std::string::npos) return "RWl";
        if (id.find("blue") != std::string::npos) return "BWl";
        if (id.find("green") != std::string::npos) return "GWl";
        if (id.find("yellow") != std::string::npos) return "YWl";
        if (id.find("orange") != std::string::npos) return "OWl";
        if (id.find("pink") != std::string::npos) return "PWl";
        if (id.find("black") != std::string::npos) return "KWl";
        if (id.find("cyan") != std::string::npos) return "CWl";
        if (id.find("lime") != std::string::npos) return "LWl";
        return "Wl";
    }
    if (IsBedBlockId(id)) return "Bed";
    if (id == "flower_bed" || id == "flowerbed") return "Flw";
    if (id.find("stone") != std::string::npos) return "Stn";
    if (id.find("dirt") != std::string::npos) return "Drt";
    if (id.find("sand") != std::string::npos) return "Snd";
    if (id.find("gravel") != std::string::npos) return "Grv";
    if (id.find("slab") != std::string::npos) return "Slb";
    if (id.find("stair") != std::string::npos) return "Str";
    // Fallback: last underscore token, first 3 chars, capitalized.
    size_t us = id.find_last_of('_');
    std::string tok = (us == std::string::npos) ? id : id.substr(us + 1);
    if (tok.empty()) tok = id;
    std::string out;
    for (size_t i = 0; i < tok.size() && out.size() < 3; ++i) {
        char c = tok[i];
        if ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9'))
            out.push_back(out.empty() ? (char)std::toupper((unsigned char)c) : (char)std::tolower((unsigned char)c));
    }
    return out.empty() ? "?" : out;
}

// A bed head/foot pair as recorded by a chunk scan. Both bridges store these
// in their per-chunk caches with the same shape.
struct BedPlateCandidate {
    int x, y, z;
};

// Per-chunk bed candidate list, keyed by lc::ChunkKey in each bridge's
// std::map<long long, BedPlatesChunkCache>.
struct BedPlatesChunkCache {
    std::vector<BedPlateCandidate> beds;
};

// Shared body of the per-bridge PublishBedPlatesFromCache{18,121} publishers:
// canonicalize the cached bed pairs, sort by distance, cap the plate count,
// then sample the shell blocks around each bed and aggregate the visible ids.
// Still no JNI here - the bridge supplies a block-id resolver for its runtime,
// the log sink, the optional diagnostics suffix and the publish step (the swap
// under the bridge's list mutex). RenderDataT is the bridge's plate record
// (int x, y, z; double dist; std::vector<std::string> blocks).
template <typename RenderDataT, typename ResolveBlockId, typename LogFn, typename PublishFn>
inline void PublishBedPlatesFromCache(const std::map<long long, BedPlatesChunkCache>& cache,
                                      double px, double py, double pz,
                                      unsigned long now, int scanned,
                                      const std::string& diagSuffix,
                                      ResolveBlockId resolveBlockId,
                                      LogFn log,
                                      PublishFn publish) {
    static thread_local std::vector<BedPlateCandidate> allBeds;
    allBeds.clear();
    for (auto& kv : cache)
        for (auto& b : kv.second.beds) allBeds.push_back(b);

    auto hasBedAt = [&](int x, int y, int z) -> bool {
        for (auto& b : allBeds) if (b.x == x && b.y == y && b.z == z) return true;
        return false;
    };

    struct CanonicalBed { int x, y, z; int facing; double dist; };
    static thread_local std::vector<CanonicalBed> canonical;
    canonical.clear();
    for (auto& b : allBeds) {
        bool hasNegX = hasBedAt(b.x - 1, b.y, b.z);
        bool hasNegZ = hasBedAt(b.x, b.y, b.z - 1);
        if (!BedPlatesIsCanonicalHalf(hasNegX, hasNegZ)) continue;
        int ox = 0, oz = 0;
        if (hasBedAt(b.x + 1, b.y, b.z)) ox = 1;
        else if (hasBedAt(b.x - 1, b.y, b.z)) ox = -1;
        else if (hasBedAt(b.x, b.y, b.z + 1)) oz = 1;
        else if (hasBedAt(b.x, b.y, b.z - 1)) oz = -1;
        int facing = (ox == 0 && oz == 0) ? 0 : BedFacingFromFootOffset(ox, oz);
        double ddx = ((double)b.x + 0.5) - px;
        double ddy = (double)b.y - py;
        double ddz = ((double)b.z + 0.5) - pz;
        CanonicalBed cb;
        cb.x = b.x; cb.y = b.y; cb.z = b.z; cb.facing = facing;
        cb.dist = std::sqrt(ddx * ddx + ddy * ddy + ddz * ddz);
        canonical.push_back(cb);
    }
    std::sort(canonical.begin(), canonical.end(),
              [](const CanonicalBed& a, const CanonicalBed& b) { return a.dist < b.dist; });
    const size_t kMaxBedPlates = 32;
    if (canonical.size() > kMaxBedPlates) canonical.resize(kMaxBedPlates);

    std::vector<RenderDataT> result;
    result.reserve(canonical.size());
    static thread_local std::vector<BedPlateSample> samples;
    for (auto& bed : canonical) {
        CollectBedPlateSamples(bed.x, bed.y, bed.z, bed.facing, samples);
        BedPlateCountState counts;
        for (auto& s : samples) {
            std::string id;
            if (resolveBlockId(s.x, s.y, s.z, id)) {
                counts.incrementBlock(s.layer, id);
            }
        }
        counts.sortLayersByFrequency();
        std::vector<std::string> visible;
        counts.collectVisibleBlockIds(visible);
        RenderDataT d;
        d.x = bed.x; d.y = bed.y; d.z = bed.z;
        d.dist = bed.dist;
        d.blocks = visible;
        result.push_back(std::move(d));
    }

    // Diagnostics, not telemetry: this publisher runs every scan tick while a bed is
    // in range, and the old form logged every 2 s regardless of whether anything had
    // changed - identical "BedPlates: halves=.." repeats dominated both bridges' logs.
    // Log a change only (nametag logger's static last-logged value) with the 2 s floor,
    // so a flapping count cannot spam. Not behind the perf switch: a user's log is the
    // only evidence we get from a session we cannot reproduce.
    static unsigned long s_lastBedDiagMs = 0;
    static int s_lastBedHalves = -1;
    static int s_lastBedPlates = -1;
    static int s_lastBedChunks = -1;
    static int s_lastBedScanned = -1;
    if (now - s_lastBedDiagMs > 2000) {
        const int halves = (int)allBeds.size();
        const int plates = (int)result.size();
        const int chunks = (int)cache.size();
        if (halves != s_lastBedHalves || plates != s_lastBedPlates ||
            chunks != s_lastBedChunks || scanned != s_lastBedScanned) {
            s_lastBedDiagMs = now;
            s_lastBedHalves = halves;
            s_lastBedPlates = plates;
            s_lastBedChunks = chunks;
            s_lastBedScanned = scanned;
            log("BedPlates: halves=" + std::to_string(halves)
                + " plates=" + std::to_string(plates)
                + " cachedChunks=" + std::to_string(chunks)
                + " scannedThisTick=" + std::to_string(scanned)
                + diagSuffix);
        }
    }

    publish(result);
}

} // namespace lc
