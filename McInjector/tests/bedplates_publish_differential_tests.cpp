// tests/bedplates_publish_differential_tests.cpp
// Differential test for the PublishBedPlatesFromCache consolidation.
//
// The OLD per-bridge publishers are copied verbatim from bridge.cpp (1.8.9) and
// bridge_261.cpp (26.1) at the consolidation base and run against the same stub
// world as the NEW shared lc::PublishBedPlatesFromCache (bedplates_common.h).
// The sweep feeds synthetic bed layouts, player positions, scan clocks, stub
// worlds and diagnostics flags, and asserts byte-identical plate lists and
// diagnostics lines from the old and new sides of each bridge.
//
// The JNI block-id lookups are stubbed as a pure function of (x, y, z), which is
// exactly the seam the shared function parameterizes: the bridge supplies a
// resolver, a log sink, a diagnostics suffix and the publish step.

#include <cstdio>
#include <cstring>
#include <map>
#include <string>
#include <vector>

#include "bedplates_common.h"
#include "chunk_scan_common.h"

// Win32 DWORD as the bridges see it (unsigned long on x64), without windows.h.
typedef unsigned long DWORD;

struct JNIEnv; // opaque: the stubs never touch JNI

// ==== the bridge environment, stubbed ====

// Verbatim from bridge.cpp / bridge_261.cpp.
struct BedPlateRenderData {
    int x, y, z;
    double dist;
    std::vector<std::string> blocks; // visible unique ids already sorted
};
struct Mutex { void lock() {} void unlock() {} };
struct LockGuard { explicit LockGuard(Mutex&) {} };

static std::vector<BedPlateRenderData> g_bedPlateList;
static Mutex g_bedPlateListMutex;

// Sink swap so the old and new sides log into separate streams.
static std::vector<std::string>* gLogSink = nullptr;
static void Log(const std::string& msg) {
    if (gLogSink) gLogSink->push_back(msg);
}

// bridge_261.cpp's translation-key accessor flag (jmethodID, used as a boolean).
static void* g_blockGetTranslationKey_121 = nullptr;

// Deterministic stub worlds: a pure function of (x, y, z) plus a world selector.
static int gStubWorld = 0;
static const char* kBlockNames[] = {
    "white_wool", "end_stone", "obsidian", "stained_clay", "cobblestone",
    "air", "bed", "tile.air.name", "red_bed", "oak_planks", " ", "lava",
};
static const int kBlockNameCount = (int)(sizeof(kBlockNames) / sizeof(kBlockNames[0]));

static int BlockHash(int x, int y, int z) {
    unsigned int h = (unsigned int)(x * 73856093) ^ (unsigned int)(y * 19349663)
        ^ (unsigned int)(z * 83492791);
    h ^= (unsigned int)gStubWorld * 2654435761u;
    h = h * 16777619u + 13u;
    return (int)(h % 977);
}

// bridge.cpp's 1.8.9 lookup: returns a block id to count.
static bool LegacyGetBlockIdAtAny(JNIEnv* /*env*/, int x, int y, int z, std::string* outId) {
    const int h = BlockHash(x, y, z);
    *outId = kBlockNames[h % kBlockNameCount];
    return (h % 16) != 3; // occasional "not found"
}

// bridge_261.cpp's modern lookup: returns a raw descriptor id the caller must
// normalize (namespaced and tile.<name>.name forms both occur).
static bool GetBlockAt121IsNonAir(JNIEnv* /*env*/, int x, int y, int z,
                                  void** /*outBlock*/, std::string* outDescId) {
    const int h = BlockHash(x, y, z);
    const std::string name = kBlockNames[h % kBlockNameCount];
    *outDescId = ((h % 2) == 0) ? ("minecraft:" + name) : ("tile." + name + ".name");
    return (h % 16) != 3;
}

// ==== old bridge cache types (verbatim shapes) ====

struct BedPlateCandidate18 { int x, y, z; };
struct BedPlatesChunkCache18 { std::vector<BedPlateCandidate18> beds; };
static std::map<long long, BedPlatesChunkCache18> g_bedPlatesChunkCache18;

struct BedPlateCandidate121 { int x, y, z; };
struct BedPlatesChunkCache121 { std::vector<BedPlateCandidate121> beds; };
static std::map<long long, BedPlatesChunkCache121> g_bedPlatesChunkCache;

// ==== the OLD implementations, copied verbatim from HEAD ====

static void OldPublish18(JNIEnv* env, double px, double py, double pz, DWORD now, int scanned) {
    static thread_local std::vector<BedPlateCandidate18> allBeds;
    allBeds.clear();
    for (auto& kv : g_bedPlatesChunkCache18)
        for (auto& b : kv.second.beds) allBeds.push_back(b);

    auto hasBedAt = [&](int x, int y, int z) -> bool {
        for (auto& b : allBeds) if (b.x == x && b.y == y && b.z == z) return true;
        return false;
    };

    struct CanonicalBed18 { int x, y, z; int facing; double dist; };
    static thread_local std::vector<CanonicalBed18> canonical;
    canonical.clear();
    for (auto& b : allBeds) {
        bool hasNegX = hasBedAt(b.x - 1, b.y, b.z);
        bool hasNegZ = hasBedAt(b.x, b.y, b.z - 1);
        if (!lc::BedPlatesIsCanonicalHalf(hasNegX, hasNegZ)) continue;
        int ox = 0, oz = 0;
        if (hasBedAt(b.x + 1, b.y, b.z)) ox = 1;
        else if (hasBedAt(b.x - 1, b.y, b.z)) ox = -1;
        else if (hasBedAt(b.x, b.y, b.z + 1)) oz = 1;
        else if (hasBedAt(b.x, b.y, b.z - 1)) oz = -1;
        int facing = (ox == 0 && oz == 0) ? 0 : lc::BedFacingFromFootOffset(ox, oz);
        double ddx = ((double)b.x + 0.5) - px;
        double ddy = (double)b.y - py;
        double ddz = ((double)b.z + 0.5) - pz;
        CanonicalBed18 cb;
        cb.x = b.x; cb.y = b.y; cb.z = b.z; cb.facing = facing;
        cb.dist = std::sqrt(ddx * ddx + ddy * ddy + ddz * ddz);
        canonical.push_back(cb);
    }
    std::sort(canonical.begin(), canonical.end(),
              [](const CanonicalBed18& a, const CanonicalBed18& b) { return a.dist < b.dist; });
    const size_t kMaxBedPlates = 32;
    if (canonical.size() > kMaxBedPlates) canonical.resize(kMaxBedPlates);

    std::vector<BedPlateRenderData> result;
    result.reserve(canonical.size());
    static thread_local std::vector<lc::BedPlateSample> samples;
    for (auto& bed : canonical) {
        lc::CollectBedPlateSamples(bed.x, bed.y, bed.z, bed.facing, samples);
        lc::BedPlateCountState counts;
        for (auto& s : samples) {
            std::string id;
            if (LegacyGetBlockIdAtAny(env, s.x, s.y, s.z, &id)) {
                counts.incrementBlock(s.layer, id);
            }
        }
        counts.sortLayersByFrequency();
        std::vector<std::string> visible;
        counts.collectVisibleBlockIds(visible);
        BedPlateRenderData d;
        d.x = bed.x; d.y = bed.y; d.z = bed.z;
        d.dist = bed.dist;
        d.blocks = visible;
        result.push_back(std::move(d));
    }

    static DWORD s_lastBedDiagMs = 0;
    static int s_lastBedHalves = -1;
    static int s_lastBedPlates = -1;
    static int s_lastBedChunks = -1;
    static int s_lastBedScanned = -1;
    if (now - s_lastBedDiagMs > 2000) {
        const int halves = (int)allBeds.size();
        const int plates = (int)result.size();
        const int chunks = (int)g_bedPlatesChunkCache18.size();
        if (halves != s_lastBedHalves || plates != s_lastBedPlates ||
            chunks != s_lastBedChunks || scanned != s_lastBedScanned) {
            s_lastBedDiagMs = now;
            s_lastBedHalves = halves;
            s_lastBedPlates = plates;
            s_lastBedChunks = chunks;
            s_lastBedScanned = scanned;
            Log("BedPlates: halves=" + std::to_string(halves)
                + " plates=" + std::to_string(plates)
                + " cachedChunks=" + std::to_string(chunks)
                + " scannedThisTick=" + std::to_string(scanned));
        }
    }

    { LockGuard lk(g_bedPlateListMutex); g_bedPlateList.swap(result); }
}

static void OldPublish121(JNIEnv* env, double sx, double sy, double sz, DWORD now, int scanned) {
    std::vector<BedPlateCandidate121> allBeds;
    for (auto& kv : g_bedPlatesChunkCache)
        for (auto& b : kv.second.beds) allBeds.push_back(b);

    auto hasBedAt = [&](int x, int y, int z) -> bool {
        for (auto& b : allBeds) if (b.x == x && b.y == y && b.z == z) return true;
        return false;
    };

    struct CanonicalBed121 { int x, y, z; int facing; double dist; };
    std::vector<CanonicalBed121> canonical;
    for (auto& b : allBeds) {
        bool hasNegX = hasBedAt(b.x - 1, b.y, b.z);
        bool hasNegZ = hasBedAt(b.x, b.y, b.z - 1);
        if (!lc::BedPlatesIsCanonicalHalf(hasNegX, hasNegZ)) continue;
        int ox = 0, oz = 0;
        if (hasBedAt(b.x + 1, b.y, b.z)) ox = 1;
        else if (hasBedAt(b.x - 1, b.y, b.z)) ox = -1;
        else if (hasBedAt(b.x, b.y, b.z + 1)) oz = 1;
        else if (hasBedAt(b.x, b.y, b.z - 1)) oz = -1;
        int facing = (ox == 0 && oz == 0) ? 0 : lc::BedFacingFromFootOffset(ox, oz);
        double ddx = ((double)b.x + 0.5) - sx;
        double ddy = (double)b.y - sy;
        double ddz = ((double)b.z + 0.5) - sz;
        CanonicalBed121 cb;
        cb.x = b.x; cb.y = b.y; cb.z = b.z; cb.facing = facing;
        cb.dist = std::sqrt(ddx * ddx + ddy * ddy + ddz * ddz);
        canonical.push_back(cb);
    }
    std::sort(canonical.begin(), canonical.end(),
              [](const CanonicalBed121& a, const CanonicalBed121& b) { return a.dist < b.dist; });
    const size_t kMaxBedPlates = 32;
    if (canonical.size() > kMaxBedPlates) canonical.resize(kMaxBedPlates);

    std::vector<BedPlateRenderData> result;
    result.reserve(canonical.size());
    std::vector<lc::BedPlateSample> samples;
    for (auto& bed : canonical) {
        lc::CollectBedPlateSamples(bed.x, bed.y, bed.z, bed.facing, samples);
        lc::BedPlateCountState counts;
        for (auto& s : samples) {
            std::string descId;
            if (GetBlockAt121IsNonAir(env, s.x, s.y, s.z, nullptr, &descId)) {
                std::string id = lc::BlockEspNormalizeId(descId);
                if (!id.empty()) counts.incrementBlock(s.layer, id);
            }
        }
        counts.sortLayersByFrequency();
        std::vector<std::string> visible;
        counts.collectVisibleBlockIds(visible);
        BedPlateRenderData d;
        d.x = bed.x; d.y = bed.y; d.z = bed.z;
        d.dist = bed.dist;
        d.blocks = visible;
        result.push_back(std::move(d));
    }

    static DWORD s_lastBedDiagMs = 0;
    static int s_lastBedHalves = -1;
    static int s_lastBedPlates = -1;
    static int s_lastBedChunks = -1;
    static int s_lastBedScanned = -1;
    if (now - s_lastBedDiagMs > 2000) {
        const int halves = (int)allBeds.size();
        const int plates = (int)result.size();
        const int chunks = (int)g_bedPlatesChunkCache.size();
        if (halves != s_lastBedHalves || plates != s_lastBedPlates ||
            chunks != s_lastBedChunks || scanned != s_lastBedScanned) {
            s_lastBedDiagMs = now;
            s_lastBedHalves = halves;
            s_lastBedPlates = plates;
            s_lastBedChunks = chunks;
            s_lastBedScanned = scanned;
            Log("BedPlates: halves=" + std::to_string(halves)
                + " plates=" + std::to_string(plates)
                + " cachedChunks=" + std::to_string(chunks)
                + " scannedThisTick=" + std::to_string(scanned)
                + " translationKey=" + (g_blockGetTranslationKey_121 ? "1" : "0"));
        }
    }

    { LockGuard lk(g_bedPlateListMutex); g_bedPlateList.swap(result); }
}

// ==== the NEW shared implementations, wrapped the way the bridges wrap them ====

static std::map<long long, lc::BedPlatesChunkCache> g_newCache18;
static std::map<long long, lc::BedPlatesChunkCache> g_newCache121;

static void NewPublish18(JNIEnv* env, double px, double py, double pz, DWORD now, int scanned) {
    lc::PublishBedPlatesFromCache<BedPlateRenderData>(
        g_newCache18, px, py, pz, now, scanned, std::string(),
        [&](int x, int y, int z, std::string& outId) {
            return LegacyGetBlockIdAtAny(env, x, y, z, &outId);
        },
        [](const std::string& msg) { Log(msg); },
        [](std::vector<BedPlateRenderData>& result) {
            { LockGuard lk(g_bedPlateListMutex); g_bedPlateList.swap(result); }
        });
}

static void NewPublish121(JNIEnv* env, double sx, double sy, double sz, DWORD now, int scanned) {
    const std::string diagSuffix =
        std::string(" translationKey=") + (g_blockGetTranslationKey_121 ? "1" : "0");
    lc::PublishBedPlatesFromCache<BedPlateRenderData>(
        g_newCache121, sx, sy, sz, now, scanned, diagSuffix,
        [&](int x, int y, int z, std::string& outId) {
            std::string descId;
            if (!GetBlockAt121IsNonAir(env, x, y, z, nullptr, &descId)) return false;
            outId = lc::BlockEspNormalizeId(descId);
            return !outId.empty();
        },
        [](const std::string& msg) { Log(msg); },
        [](std::vector<BedPlateRenderData>& result) {
            { LockGuard lk(g_bedPlateListMutex); g_bedPlateList.swap(result); }
        });
}

// ==== the differential sweep ====

static int failures = 0;

static void ExpectEq(const std::string& expected, const std::string& actual, const char* label) {
    if (expected == actual) return;
    std::fprintf(stderr, "FAIL %s:\n  expected: %s\n  actual:   %s\n",
                 label, expected.c_str(), actual.c_str());
    ++failures;
}

static std::string SnapshotPlates() {
    std::string out;
    char buf[96];
    for (size_t i = 0; i < g_bedPlateList.size(); ++i) {
        const BedPlateRenderData& p = g_bedPlateList[i];
        std::snprintf(buf, sizeof(buf), "%d,%d,%d,%.9f;", p.x, p.y, p.z, p.dist);
        out += buf;
        for (size_t j = 0; j < p.blocks.size(); ++j) {
            out += p.blocks[j];
            out += ",";
        }
        out += "|";
    }
    return out;
}

static std::string SnapshotLog(const std::vector<std::string>& log) {
    std::string out;
    for (size_t i = 0; i < log.size(); ++i) {
        out += log[i];
        out += "\n";
    }
    return out;
}

struct BedTriple { int x, y, z; };

template <typename CacheMap, typename Cand>
static void FillCache(CacheMap& cache, const std::vector<BedTriple>& beds) {
    cache.clear();
    for (size_t i = 0; i < beds.size(); ++i) {
        const long long key = lc::ChunkKey(beds[i].x >> 4, beds[i].z >> 4);
        Cand c;
        c.x = beds[i].x;
        c.y = beds[i].y;
        c.z = beds[i].z;
        cache[key].beds.push_back(c);
    }
}

// Runs one case: identical stub world and inputs into the old and new sides of
// each bridge, then byte-compares the plate list and the diagnostics stream.
static void RunCase(const char* label, int world, const std::vector<BedTriple>& beds,
                    double px, double py, double pz, unsigned long now, int scanned,
                    bool translationKey) {
    gStubWorld = world;
    g_blockGetTranslationKey_121 = translationKey ? (void*)1 : nullptr;

    FillCache<std::map<long long, BedPlatesChunkCache18>, BedPlateCandidate18>(
        g_bedPlatesChunkCache18, beds);
    FillCache<std::map<long long, BedPlatesChunkCache121>, BedPlateCandidate121>(
        g_bedPlatesChunkCache, beds);
    FillCache<std::map<long long, lc::BedPlatesChunkCache>, lc::BedPlateCandidate>(
        g_newCache18, beds);
    FillCache<std::map<long long, lc::BedPlatesChunkCache>, lc::BedPlateCandidate>(
        g_newCache121, beds);

    std::vector<std::string> logOld18, logNew18, logOld121, logNew121;

    g_bedPlateList.clear();
    gLogSink = &logOld18;
    OldPublish18(nullptr, px, py, pz, now, scanned);
    const std::string platesOld18 = SnapshotPlates();

    g_bedPlateList.clear();
    gLogSink = &logNew18;
    NewPublish18(nullptr, px, py, pz, now, scanned);
    const std::string platesNew18 = SnapshotPlates();

    g_bedPlateList.clear();
    gLogSink = &logOld121;
    OldPublish121(nullptr, px, py, pz, now, scanned);
    const std::string platesOld121 = SnapshotPlates();

    g_bedPlateList.clear();
    gLogSink = &logNew121;
    NewPublish121(nullptr, px, py, pz, now, scanned);
    const std::string platesNew121 = SnapshotPlates();

    gLogSink = nullptr;

    const std::string tag18 = std::string(label) + " [18]";
    const std::string tag121 = std::string(label) + " [121]";
    ExpectEq(platesOld18, platesNew18, (tag18 + " plates").c_str());
    ExpectEq(SnapshotLog(logOld18), SnapshotLog(logNew18), (tag18 + " diag").c_str());
    ExpectEq(platesOld121, platesNew121, (tag121 + " plates").c_str());
    ExpectEq(SnapshotLog(logOld121), SnapshotLog(logNew121), (tag121 + " diag").c_str());
}

int main() {
    // A spread of layouts: canonicalization, cap, sort order, duplicates, chunk
    // borders, negative coords, empty cache, cross-chunk pairs.
    std::vector<BedTriple> empty;
    std::vector<BedTriple> single = { { 0, 64, 0 } };
    std::vector<BedTriple> pairX = { { 0, 64, 0 }, { 1, 64, 0 } };
    std::vector<BedTriple> pairNegX = { { 0, 64, 0 }, { -1, 64, 0 } };
    std::vector<BedTriple> pairZ = { { 0, 64, 0 }, { 0, 64, 1 } };
    std::vector<BedTriple> pairNegZ = { { 0, 64, 0 }, { 0, 64, -1 } };
    std::vector<BedTriple> cluster = { { 0, 64, 0 }, { 1, 64, 0 }, { 0, 64, 1 }, { 1, 64, 1 } };
    std::vector<BedTriple> chunkBorder = { { 15, 64, 3 }, { 16, 64, 3 } };
    std::vector<BedTriple> vertical = { { 5, 60, 5 }, { 5, 61, 5 }, { 5, 70, 5 } };
    std::vector<BedTriple> duplicates = { { 7, 64, 7 }, { 7, 64, 7 }, { 9, 64, 7 } };
    std::vector<BedTriple> mixedDist;
    for (int i = 0; i < 8; ++i) mixedDist.push_back({ i * 3 - 10, 64, (i % 4) * 5 - 6 });
    std::vector<BedTriple> many;
    for (int i = 0; i < 40; ++i) many.push_back({ i * 4, 64, (i % 3) * 4 });
    std::vector<BedTriple> farAway;
    for (int i = 0; i < 6; ++i) farAway.push_back({ 900 + i * 2, 64, -900 + i * 3 });
    std::vector<BedTriple> manyChunks;
    for (int i = 0; i < 12; ++i) manyChunks.push_back({ i * 48, 64, i * 32 });
    std::vector<BedTriple> negative = { { -3, 64, -3 }, { -2, 64, -3 }, { -3, 64, -2 } };

    struct Layout { const char* name; const std::vector<BedTriple>* beds; };
    const Layout layouts[] = {
        { "empty", &empty },         { "single", &single },     { "pair+X", &pairX },
        { "pair-X", &pairNegX },     { "pair+Z", &pairZ },      { "pair-Z", &pairNegZ },
        { "cluster", &cluster },     { "chunkBorder", &chunkBorder }, { "vertical", &vertical },
        { "duplicates", &duplicates }, { "mixedDist", &mixedDist }, { "many40", &many },
        { "farAway", &farAway },     { "manyChunks", &manyChunks }, { "negative", &negative },
    };

    struct PlayerSpot { const char* name; double x, y, z; };
    const PlayerSpot spots[] = {
        { "atBed", 0.5, 64.0, 0.5 },
        { "between", 8.5, 64.0, -3.5 },
        { "below", 0.5, 40.0, 0.5 },
        { "far", 120.75, 64.0, -60.25 },
        { "negative", -40.5, 64.0, -40.5 },
    };

    int caseIndex = 0;
    for (int world = 0; world < 3; ++world) {
        for (size_t l = 0; l < sizeof(layouts) / sizeof(layouts[0]); ++l) {
            for (size_t s = 0; s < sizeof(spots) / sizeof(spots[0]); ++s) {
                char label[96];
                std::snprintf(label, sizeof(label), "case%03d %s/%s/w%d",
                              caseIndex++, layouts[l].name, spots[s].name, world);
                const unsigned long now = (unsigned long)(caseIndex * 977);
                RunCase(label, world, *layouts[l].beds, spots[s].x, spots[s].y, spots[s].z,
                        now, (int)(caseIndex % 7), (caseIndex % 2) == 0);
            }
        }
    }

    // Diagnostics cadence: same layout, walking the clock and the scan counts so
    // the 2 s floor is exercised, including a clock that goes backwards and a
    // flip of the translationKey flag.
    {
        const std::vector<BedTriple> beds = { { 0, 64, 0 }, { 1, 64, 0 }, { 0, 64, 1 } };
        const unsigned long nows[] = { 0, 1000, 2000, 2500, 3000, 6000, 6100, 6000, 9000, 12000 };
        for (size_t i = 0; i < sizeof(nows) / sizeof(nows[0]); ++i) {
            char label[64];
            std::snprintf(label, sizeof(label), "diagCadence %d", (int)i);
            RunCase(label, 1, beds, 0.5, 64.0, 0.5, nows[i], (int)i, (i % 3) == 0);
        }
    }

    // Change-only gate: identical inputs, only the clock advances. No value
    // changes, so the gate must suppress the log line even past the 2 s floor.
    {
        const std::vector<BedTriple> beds = { { 0, 64, 0 }, { 1, 64, 0 } };
        const unsigned long nows[] = { 20000, 23000, 26000 };
        for (size_t i = 0; i < 3; ++i) {
            char label[64];
            std::snprintf(label, sizeof(label), "diagNoChange %d", (int)i);
            RunCase(label, 1, beds, 0.5, 64.0, 0.5, nows[i], 7, false);
        }
    }

    if (failures == 0) {
        std::printf("bedplates_publish_differential: all cases byte-identical\n");
        return 0;
    }
    std::fprintf(stderr, "bedplates_publish_differential: %d failure(s)\n", failures);
    return 1;
}
