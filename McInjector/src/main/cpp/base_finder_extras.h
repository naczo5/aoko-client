#pragma once

// Pure Base Finder extensions:
//   1. Underground 1x2 tunnel corridor detector (grid-only, Meteor TunnelESP geometry).
//   2. Per-world cross-session JSON cache load/save (zero external JSON dependency, atomic write).
//   3. Opt-in Auto-RTP state machine (stop on new base / damage, pause on open screen).
// Header-only and free of JNI/ImGui so tests run directly with g++ -std=c++11.

#include "base_finder_common.h"

#include <climits>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <map>
#include <sstream>
#include <string>
#include <unordered_set>
#include <utility>
#include <vector>
#ifdef _WIN32
#include <windows.h>
#else
#include <unistd.h>
#endif

namespace lc {

// ── 1. Underground tunnel detector ──────────────────────────────────────────

struct BaseTunnelSummary {
    int count = 0;
    double centerX = 0.0;
    double centerY = 0.0;
    double centerZ = 0.0;
    BaseBounds3i bounds;
};

// Classifies a normalized block ID for underground tunnel detection:
// 0 = passable (air, torches, rails, ladders, carpets, signs, etc.),
// 1 = solid, 2 = fluid/unknown (never walkable).
inline uint8_t ClassifyTunnelBlockId(const std::string& rawId) {
    const std::string id = BlockEspNormalizeId(rawId);
    if (id.empty()) return 1;
    if (id == "water" || id == "lava" || id == "flowing_water" || id == "flowing_lava") {
        return 2;
    }
    if (id == "air" || id == "cave_air" || id == "void_air" ||
        id == "torch" || id == "wall_torch" || id == "soul_torch" || id == "soul_wall_torch" ||
        id == "redstone_torch" || id == "redstone_wall_torch" ||
        id == "rail" || id == "powered_rail" || id == "detector_rail" ||
        id == "activator_rail" || id == "golden_rail" ||
        id == "ladder" || id == "lever" || id == "carpet" ||
        id == "snow" || id == "snow_layer" || id == "web" || id == "cobweb" ||
        id == "tallgrass" || id == "grass" || id == "short_grass" ||
        id == "fern" || id == "deadbush" || id == "dead_bush" ||
        id == "sign" || id == "wall_sign" || id == "standing_sign" ||
        id == "redstone_wire" || id == "redstone_dust" || id == "repeater" || id == "comparator") {
        return 0;
    }
    auto endsWith = [&id](const char* suffix) -> bool {
        const std::string s(suffix);
        return id.size() >= s.size() && id.compare(id.size() - s.size(), s.size(), s) == 0;
    };
    if (endsWith("_torch") || endsWith("_rail") || endsWith("_button") ||
        endsWith("_pressure_plate") || endsWith("_carpet") ||
        endsWith("_sign") || endsWith("_banner")) {
        return 0;
    }
    return 1;
}

// Grid encoding: 0 = passable/air, 1 = solid, 2 = fluid/unknown (never walkable).
inline BaseTunnelSummary DetectChunkTunnels(const std::vector<uint8_t>& grid,
                                            int height,
                                            int baseX, int baseY, int baseZ) {
    BaseTunnelSummary out;
    const int kW = 16;
    const int kD = 16;
    if (height < 4 || grid.size() < static_cast<size_t>(kW * kD * height)) {
        return out;
    }

    auto cellAt = [&](int x, int y, int z) -> uint8_t {
        if (x < 0 || x >= kW || z < 0 || z >= kD || y < 0 || y >= height) {
            return 2; // treat borders as unknown/non-walkable for side checks
        }
        return grid[static_cast<size_t>((y * kD + z) * kW + x)];
    };

    auto canWalkOn = [&](int x, int y, int z) -> bool {
        return cellAt(x, y, z) == 1;
    };
    auto canWalkThrough = [&](int x, int y, int z) -> bool {
        return cellAt(x, y, z) == 0;
    };
    auto canWalkIn = [&](int x, int y, int z) -> bool {
        return canWalkOn(x, y - 1, z) &&
               canWalkThrough(x, y, z) &&
               canWalkThrough(x, y + 1, z) &&
               !canWalkThrough(x, y + 2, z);
    };
    auto sideKind = [&](int x, int y, int z) -> int {
        // 0 = walkable, 1 = partially blocked, 2 = fully blocked
        if (canWalkIn(x, y, z)) return 0;
        if (!canWalkThrough(x, y, z) && !canWalkThrough(x, y + 1, z)) return 2;
        return 1;
    };

    const size_t total = static_cast<size_t>(kW * kD * height);
    std::vector<uint8_t> raw(total, 0);
    for (int y = 1; y + 2 < height; ++y) {
        for (int z = 1; z + 1 < kD; ++z) {
            for (int x = 1; x + 1 < kW; ++x) {
                if (!canWalkIn(x, y, z)) continue;
                const int sE = sideKind(x + 1, y, z);
                const int sW = sideKind(x - 1, y, z);
                const int sS = sideKind(x, y, z + 1);
                const int sN = sideKind(x, y, z - 1);
                if (sE == 1 || sW == 1 || sS == 1 || sN == 1) continue;
                const bool ewTunnel = (sE == 0 && sW == 0 && sS == 2 && sN == 2);
                const bool nsTunnel = (sS == 0 && sN == 0 && sE == 2 && sW == 2);
                if (ewTunnel || nsTunnel) {
                    raw[static_cast<size_t>((y * kD + z) * kW + x)] = 1;
                }
            }
        }
    }

    // Prune isolated 1-block pockets (require at least one horizontal neighbor).
    double sumX = 0.0, sumY = 0.0, sumZ = 0.0;
    for (int y = 1; y + 2 < height; ++y) {
        for (int z = 1; z + 1 < kD; ++z) {
            for (int x = 1; x + 1 < kW; ++x) {
                const size_t idx = static_cast<size_t>((y * kD + z) * kW + x);
                if (!raw[idx]) continue;
                const bool hasNbr =
                    raw[static_cast<size_t>((y * kD + z) * kW + (x + 1))] ||
                    raw[static_cast<size_t>((y * kD + z) * kW + (x - 1))] ||
                    raw[static_cast<size_t>((y * kD + (z + 1)) * kW + x)] ||
                    raw[static_cast<size_t>((y * kD + (z - 1)) * kW + x)];
                if (!hasNbr) continue;
                const int wx = baseX + x;
                const int wy = baseY + y;
                const int wz = baseZ + z;
                sumX += static_cast<double>(wx) + 0.5;
                sumY += static_cast<double>(wy) + 0.5;
                sumZ += static_cast<double>(wz) + 0.5;
                out.bounds.include(wx, wy, wz);
                ++out.count;
            }
        }
    }
    if (out.count > 0) {
        out.centerX = sumX / static_cast<double>(out.count);
        out.centerY = sumY / static_cast<double>(out.count);
        out.centerZ = sumZ / static_cast<double>(out.count);
    }
    return out;
}

// ── 2. Cross-session per-world JSON cache ───────────────────────────────────

inline std::string SanitizeWorldTag(const std::string& raw) {
    std::string out;
    out.reserve(48);
    for (size_t i = 0; i < raw.size() && out.size() < 48; ++i) {
        unsigned char c = static_cast<unsigned char>(raw[i]);
        if (c >= 'A' && c <= 'Z') c = static_cast<unsigned char>(c - 'A' + 'a');
        if ((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') ||
            c == '.' || c == '_' || c == '-') {
            out.push_back(static_cast<char>(c));
        } else if (c == ':' || c == '/' || c == '\\' || c == ' ') {
            if (!out.empty() && out.back() != '_') out.push_back('_');
        }
    }
    while (!out.empty() && out.back() == '_') out.pop_back();
    return out;
}

inline std::string BaseFinderCachePathFromLogPath(const std::string& logPath) {
    if (logPath.empty()) return "basefinder_cache.json";
    const size_t sep = logPath.find_last_of("/\\");
    if (sep == std::string::npos) return "basefinder_cache.json";
    return logPath.substr(0, sep + 1) + "basefinder_cache.json";
}

namespace base_cache_detail {

inline void AppendEscapedJsonString(std::string& out, const std::string& s) {
    out.push_back('"');
    for (size_t i = 0; i < s.size(); ++i) {
        const char c = s[i];
        if (c == '"' || c == '\\') {
            out.push_back('\\');
            out.push_back(c);
        } else if (static_cast<unsigned char>(c) >= 0x20) {
            out.push_back(c);
        }
    }
    out.push_back('"');
}

inline void SkipWs(const std::string& s, size_t& pos) {
    while (pos < s.size()) {
        const char c = s[pos];
        if (c == ' ' || c == '\t' || c == '\r' || c == '\n') ++pos;
        else break;
    }
}

inline bool ParseJsonString(const std::string& s, size_t& pos, std::string& out) {
    SkipWs(s, pos);
    if (pos >= s.size() || s[pos] != '"') return false;
    ++pos;
    out.clear();
    while (pos < s.size()) {
        const char c = s[pos++];
        if (c == '"') return true;
        if (c == '\\' && pos < s.size()) {
            const char esc = s[pos++];
            if (esc == 'n') out.push_back('\n');
            else if (esc == 'r') out.push_back('\r');
            else if (esc == 't') out.push_back('\t');
            else out.push_back(esc);
        } else {
            out.push_back(c);
        }
    }
    return false;
}

inline bool ParseJsonNumber(const std::string& s, size_t& pos, double& out) {
    SkipWs(s, pos);
    const size_t start = pos;
    while (pos < s.size()) {
        const char c = s[pos];
        if ((c >= '0' && c <= '9') || c == '-' || c == '+' || c == '.' || c == 'e' || c == 'E') {
            ++pos;
        } else {
            break;
        }
    }
    if (pos == start) return false;
    const std::string token = s.substr(start, pos - start);
    char* endPtr = nullptr;
    const double val = std::strtod(token.c_str(), &endPtr);
    if (endPtr != token.c_str() + token.size() || !std::isfinite(val)) return false;
    out = val;
    return true;
}

inline bool ParseJsonInt(const std::string& s, size_t& pos, int& out) {
    double v = 0.0;
    if (!ParseJsonNumber(s, pos, v)) return false;
    if (v < static_cast<double>(INT_MIN) || v > static_cast<double>(INT_MAX)) return false;
    out = static_cast<int>(std::llround(v));
    return true;
}

inline bool ParseJsonBool(const std::string& s, size_t& pos, bool& out) {
    SkipWs(s, pos);
    if (s.compare(pos, 4, "true") == 0) {
        pos += 4;
        out = true;
        return true;
    }
    if (s.compare(pos, 5, "false") == 0) {
        pos += 5;
        out = false;
        return true;
    }
    return false;
}

inline void SkipJsonValue(const std::string& s, size_t& pos) {
    SkipWs(s, pos);
    if (pos >= s.size()) return;
    const char c = s[pos];
    if (c == '"') {
        std::string tmp;
        ParseJsonString(s, pos, tmp);
        return;
    }
    if (c == '{' || c == '[') {
        const char close = (c == '{') ? '}' : ']';
        int depth = 1;
        ++pos;
        while (pos < s.size() && depth > 0) {
            if (s[pos] == '"') {
                std::string tmp;
                ParseJsonString(s, pos, tmp);
                continue;
            }
            if (s[pos] == c) ++depth;
            else if (s[pos] == close) --depth;
            ++pos;
        }
        return;
    }
    while (pos < s.size() && s[pos] != ',' && s[pos] != '}' && s[pos] != ']') ++pos;
}

inline void SerializeCountsArray(std::string& out, const BaseCounts& c) {
    char buf[384];
    snprintf(buf, sizeof(buf),
             "[%d,%d,%d,%d,%d,%d,%d,%d,%d,%d,%d,%d,%d,%d,%d,%d,%d,%d,%d,%d,%d,%d,%d,%d,%d,%d,%d]",
             c.chests, c.trappedChests, c.enderChests, c.barrels, c.shulkers,
             c.furnaces, c.hoppers, c.dispensers, c.brewingStands, c.beacons,
             c.enchantingTables, c.beds, c.spawners, c.trialSpawners, c.vaults,
             c.minecartChests, c.minecartHoppers, c.itemFrames, c.armorStands,
             c.villagers, c.tunnelBlocks,
             c.redstone, c.machines, c.beehives, c.honeyNests, c.amethystHeat, c.lightAnomalies);
    out += buf;
}

inline bool ParseCountsArray(const std::string& s, size_t& pos, BaseCounts& c) {
    SkipWs(s, pos);
    if (pos >= s.size() || s[pos] != '[') return false;
    ++pos;
    int vals[27] = {0};
    int idx = 0;
    while (pos < s.size()) {
        SkipWs(s, pos);
        if (pos < s.size() && s[pos] == ']') { ++pos; break; }
        int v = 0;
        if (!ParseJsonInt(s, pos, v)) return false;
        if (idx < 27) vals[idx] = v < 0 ? 0 : v;
        ++idx;
        SkipWs(s, pos);
        if (pos < s.size() && s[pos] == ',') ++pos;
        else if (pos < s.size() && s[pos] == ']') { ++pos; break; }
        else return false;
    }
    c = BaseCounts();
    c.chests = vals[0]; c.trappedChests = vals[1]; c.enderChests = vals[2];
    c.barrels = vals[3]; c.shulkers = vals[4]; c.furnaces = vals[5];
    c.hoppers = vals[6]; c.dispensers = vals[7]; c.brewingStands = vals[8];
    c.beacons = vals[9]; c.enchantingTables = vals[10]; c.beds = vals[11];
    c.spawners = vals[12]; c.trialSpawners = vals[13]; c.vaults = vals[14];
    c.minecartChests = vals[15]; c.minecartHoppers = vals[16]; c.itemFrames = vals[17];
    c.armorStands = vals[18]; c.villagers = vals[19]; c.tunnelBlocks = vals[20];
    c.redstone = vals[21]; c.machines = vals[22]; c.beehives = vals[23];
    c.honeyNests = vals[24]; c.amethystHeat = vals[25]; c.lightAnomalies = vals[26];
    return true;
}

inline void SerializeBoundsArray(std::string& out, const BaseBounds3i& b) {
    char buf[128];
    snprintf(buf, sizeof(buf), "[%d,%d,%d,%d,%d,%d,%d]",
             b.valid ? 1 : 0, b.minX, b.maxX, b.minY, b.maxY, b.minZ, b.maxZ);
    out += buf;
}

inline bool ParseBoundsArray(const std::string& s, size_t& pos, BaseBounds3i& b) {
    SkipWs(s, pos);
    if (pos >= s.size() || s[pos] != '[') return false;
    ++pos;
    int vals[7] = {0};
    for (int i = 0; i < 7; ++i) {
        if (!ParseJsonInt(s, pos, vals[i])) return false;
        SkipWs(s, pos);
        if (i < 6) {
            if (pos >= s.size() || s[pos] != ',') return false;
            ++pos;
        }
    }
    SkipWs(s, pos);
    if (pos >= s.size() || s[pos] != ']') return false;
    ++pos;
    b.valid = vals[0] != 0;
    b.minX = vals[1]; b.maxX = vals[2];
    b.minY = vals[3]; b.maxY = vals[4];
    b.minZ = vals[5]; b.maxZ = vals[6];
    return true;
}

inline void SerializeHighlights(std::string& out, const std::vector<BaseObservation>& hs) {
    out.push_back('[');
    for (size_t i = 0; i < hs.size(); ++i) {
        if (i > 0) out.push_back(',');
        char buf[96];
        snprintf(buf, sizeof(buf), "[%d,%d,%d,%d]",
                 hs[i].x, hs[i].y, hs[i].z, static_cast<int>(hs[i].kind));
        out += buf;
    }
    out.push_back(']');
}

inline bool ParseHighlights(const std::string& s, size_t& pos, std::vector<BaseObservation>& out) {
    out.clear();
    SkipWs(s, pos);
    if (pos >= s.size() || s[pos] != '[') return false;
    ++pos;
    while (pos < s.size()) {
        SkipWs(s, pos);
        if (pos < s.size() && s[pos] == ']') { ++pos; return true; }
        if (pos >= s.size() || s[pos] != '[') return false;
        ++pos;
        int vals[4] = {0};
        for (int i = 0; i < 4; ++i) {
            if (!ParseJsonInt(s, pos, vals[i])) return false;
            SkipWs(s, pos);
            if (i < 3) {
                if (pos >= s.size() || s[pos] != ',') return false;
                ++pos;
            }
        }
        SkipWs(s, pos);
        if (pos >= s.size() || s[pos] != ']') return false;
        ++pos;
        if (vals[3] > 0 && vals[3] <= static_cast<int>(BaseBlockKind::Tunnel) && out.size() < 16) {
            BaseObservation o;
            o.x = vals[0]; o.y = vals[1]; o.z = vals[2];
            o.kind = static_cast<BaseBlockKind>(vals[3]);
            out.push_back(o);
        }
        SkipWs(s, pos);
        if (pos < s.size() && s[pos] == ',') ++pos;
        else if (pos < s.size() && s[pos] == ']') { ++pos; return true; }
        else return false;
    }
    return false;
}

inline void SerializeRecord(std::string& out, const BaseChunkRecord& r) {
    char buf[1024];
    const int n = snprintf(
        buf, sizeof(buf),
        "{\"cx\":%d,\"cz\":%d,\"ans\":%s,\"tb\":%d,\"fs\":%u,\"ls\":%u,"
        "\"bs\":[%.3f,%.3f,%.3f,%.3f],\"es\":[%.3f,%.3f,%.3f,%.3f],\"ts\":[%.3f,%.3f,%.3f,%.3f],",
        r.cx, r.cz, r.allNaturalSupport ? "true" : "false", r.tunnelBlocks,
        r.firstSeenMs, r.lastSeenMs,
        r.beSumWX, r.beSumWY, r.beSumWZ, r.beSumW,
        r.entSumWX, r.entSumWY, r.entSumWZ, r.entSumW,
        r.tunnelSumWX, r.tunnelSumWY, r.tunnelSumWZ, r.tunnelSumW);
    if (n > 0 && static_cast<size_t>(n) < sizeof(buf)) {
        out.append(buf, static_cast<size_t>(n));
    } else {
        out += "{\"cx\":0,\"cz\":0,\"ans\":false,\"tb\":0,\"fs\":0,\"ls\":0,"
               "\"bs\":[0,0,0,0],\"es\":[0,0,0,0],\"ts\":[0,0,0,0],";
    }
    out += "\"bc\":"; SerializeCountsArray(out, r.beCounts);
    out += ",\"ec\":"; SerializeCountsArray(out, r.entCounts);
    out += ",\"sc\":"; SerializeCountsArray(out, r.signalCounts);
    char sigBuf[128];
    snprintf(sigBuf, sizeof(sigBuf), ",\"ss\":[%.3f,%.3f,%.3f,%.3f]",
             r.signalSumWX, r.signalSumWY, r.signalSumWZ, r.signalSumW);
    out += sigBuf;
    out += ",\"bb\":"; SerializeBoundsArray(out, r.beBounds);
    out += ",\"eb\":"; SerializeBoundsArray(out, r.entBounds);
    out += ",\"tbb\":"; SerializeBoundsArray(out, r.tunnelBounds);
    out += ",\"sbb\":"; SerializeBoundsArray(out, r.signalBounds);
    out += ",\"bh\":"; SerializeHighlights(out, r.beHighlights);
    out += ",\"eh\":"; SerializeHighlights(out, r.entHighlights);
    out.push_back('}');
}

inline bool ParseDouble4(const std::string& s, size_t& pos,
                         double& a, double& b, double& c, double& d) {
    SkipWs(s, pos);
    if (pos >= s.size() || s[pos] != '[') return false;
    ++pos;
    double* dst[4] = { &a, &b, &c, &d };
    for (int i = 0; i < 4; ++i) {
        if (!ParseJsonNumber(s, pos, *dst[i])) return false;
        SkipWs(s, pos);
        if (i < 3) {
            if (pos >= s.size() || s[pos] != ',') return false;
            ++pos;
        }
    }
    SkipWs(s, pos);
    if (pos >= s.size() || s[pos] != ']') return false;
    ++pos;
    return true;
}

inline bool ParseRecord(const std::string& s, size_t& pos, BaseChunkRecord& r) {
    r = BaseChunkRecord();
    SkipWs(s, pos);
    if (pos >= s.size() || s[pos] != '{') return false;
    ++pos;
    while (pos < s.size()) {
        SkipWs(s, pos);
        if (pos < s.size() && s[pos] == '}') { ++pos; r.recompute(); return true; }
        std::string key;
        if (!ParseJsonString(s, pos, key)) return false;
        SkipWs(s, pos);
        if (pos >= s.size() || s[pos] != ':') return false;
        ++pos;
        if (key == "cx") { if (!ParseJsonInt(s, pos, r.cx)) return false; }
        else if (key == "cz") { if (!ParseJsonInt(s, pos, r.cz)) return false; }
        else if (key == "ans") { if (!ParseJsonBool(s, pos, r.allNaturalSupport)) return false; }
        else if (key == "tb") { if (!ParseJsonInt(s, pos, r.tunnelBlocks)) return false; }
        else if (key == "fs") {
            double v = 0.0;
            if (!ParseJsonNumber(s, pos, v)) return false;
            if (v <= 0.0) r.firstSeenMs = 0u;
            else if (v >= 4294967295.0) r.firstSeenMs = 4294967295u;
            else r.firstSeenMs = static_cast<unsigned int>(v);
        } else if (key == "ls") {
            double v = 0.0;
            if (!ParseJsonNumber(s, pos, v)) return false;
            if (v <= 0.0) r.lastSeenMs = 0u;
            else if (v >= 4294967295.0) r.lastSeenMs = 4294967295u;
            else r.lastSeenMs = static_cast<unsigned int>(v);
        } else if (key == "bs") {
            if (!ParseDouble4(s, pos, r.beSumWX, r.beSumWY, r.beSumWZ, r.beSumW)) return false;
        } else if (key == "es") {
            if (!ParseDouble4(s, pos, r.entSumWX, r.entSumWY, r.entSumWZ, r.entSumW)) return false;
        } else if (key == "ts") {
            if (!ParseDouble4(s, pos, r.tunnelSumWX, r.tunnelSumWY, r.tunnelSumWZ, r.tunnelSumW)) return false;
        } else if (key == "ss") {
            if (!ParseDouble4(s, pos, r.signalSumWX, r.signalSumWY, r.signalSumWZ, r.signalSumW)) return false;
        } else if (key == "bc") { if (!ParseCountsArray(s, pos, r.beCounts)) return false; }
        else if (key == "ec") { if (!ParseCountsArray(s, pos, r.entCounts)) return false; }
        else if (key == "sc") { if (!ParseCountsArray(s, pos, r.signalCounts)) return false; }
        else if (key == "bb") { if (!ParseBoundsArray(s, pos, r.beBounds)) return false; }
        else if (key == "eb") { if (!ParseBoundsArray(s, pos, r.entBounds)) return false; }
        else if (key == "tbb") { if (!ParseBoundsArray(s, pos, r.tunnelBounds)) return false; }
        else if (key == "sbb") { if (!ParseBoundsArray(s, pos, r.signalBounds)) return false; }
        else if (key == "bh") { if (!ParseHighlights(s, pos, r.beHighlights)) return false; }
        else if (key == "eh") { if (!ParseHighlights(s, pos, r.entHighlights)) return false; }
        else { SkipJsonValue(s, pos); }
        SkipWs(s, pos);
        if (pos < s.size() && s[pos] == ',') ++pos;
        else if (pos < s.size() && s[pos] == '}') { ++pos; r.recompute(); return true; }
        else return false;
    }
    return false;
}

} // namespace base_cache_detail

inline std::string SerializeBaseFinderCacheJson(
    const std::map<std::string, std::vector<BaseChunkRecord> >& allWorlds) {
    std::string out = "{\"worlds\":{";
    bool firstWorld = true;
    for (std::map<std::string, std::vector<BaseChunkRecord> >::const_iterator it = allWorlds.begin();
         it != allWorlds.end(); ++it) {
        if (it->first.empty()) continue;
        if (!firstWorld) out.push_back(',');
        firstWorld = false;
        base_cache_detail::AppendEscapedJsonString(out, it->first);
        out += ":[";
        for (size_t i = 0; i < it->second.size(); ++i) {
            if (i > 0) out.push_back(',');
            base_cache_detail::SerializeRecord(out, it->second[i]);
        }
        out.push_back(']');
    }
    out += "}}\n";
    return out;
}

inline bool ParseBaseFinderCacheJson(
    const std::string& json,
    std::map<std::string, std::vector<BaseChunkRecord> >& outWorlds) {
    outWorlds.clear();
    size_t pos = 0;
    base_cache_detail::SkipWs(json, pos);
    if (pos >= json.size() || json[pos] != '{') return false;
    ++pos;
    while (pos < json.size()) {
        base_cache_detail::SkipWs(json, pos);
        if (pos < json.size() && json[pos] == '}') {
            ++pos;
            base_cache_detail::SkipWs(json, pos);
            return pos == json.size();
        }
        std::string topKey;
        if (!base_cache_detail::ParseJsonString(json, pos, topKey)) return false;
        base_cache_detail::SkipWs(json, pos);
        if (pos >= json.size() || json[pos] != ':') return false;
        ++pos;
        if (topKey != "worlds") {
            base_cache_detail::SkipJsonValue(json, pos);
        } else {
            base_cache_detail::SkipWs(json, pos);
            if (pos >= json.size() || json[pos] != '{') return false;
            ++pos;
            while (pos < json.size()) {
                base_cache_detail::SkipWs(json, pos);
                if (pos < json.size() && json[pos] == '}') { ++pos; break; }
                std::string wKey;
                if (!base_cache_detail::ParseJsonString(json, pos, wKey)) return false;
                base_cache_detail::SkipWs(json, pos);
                if (pos >= json.size() || json[pos] != ':') return false;
                ++pos;
                base_cache_detail::SkipWs(json, pos);
                if (pos >= json.size() || json[pos] != '[') return false;
                ++pos;
                std::vector<BaseChunkRecord> recs;
                while (pos < json.size()) {
                    base_cache_detail::SkipWs(json, pos);
                    if (pos < json.size() && json[pos] == ']') { ++pos; break; }
                    BaseChunkRecord rec;
                    if (!base_cache_detail::ParseRecord(json, pos, rec)) return false;
                    if (recs.size() < 512) recs.push_back(std::move(rec));
                    base_cache_detail::SkipWs(json, pos);
                    if (pos < json.size() && json[pos] == ',') ++pos;
                    else if (pos < json.size() && json[pos] == ']') { ++pos; break; }
                    else return false;
                }
                const std::string sanitized = SanitizeWorldTag(wKey);
                if (!sanitized.empty()) {
                    outWorlds[sanitized] = std::move(recs);
                }
                base_cache_detail::SkipWs(json, pos);
                if (pos < json.size() && json[pos] == ',') ++pos;
                else if (pos < json.size() && json[pos] == '}') { ++pos; break; }
                else return false;
            }
        }
        base_cache_detail::SkipWs(json, pos);
        if (pos < json.size() && json[pos] == ',') ++pos;
        else if (pos < json.size() && json[pos] == '}') {
            ++pos;
            base_cache_detail::SkipWs(json, pos);
            return pos == json.size();
        }
        else return false;
    }
    return false;
}

inline bool LoadBaseFinderCacheFile(const std::string& path,
                                    const std::string& rawWorldTag,
                                    std::vector<BaseChunkRecord>& outRecords) {
    outRecords.clear();
    const std::string tag = SanitizeWorldTag(rawWorldTag);
    if (path.empty() || tag.empty()) return false;
    std::ifstream in(path.c_str(), std::ios::binary);
    if (!in.good()) return false;
    std::ostringstream ss;
    ss << in.rdbuf();
    std::map<std::string, std::vector<BaseChunkRecord> > allWorlds;
    if (!ParseBaseFinderCacheJson(ss.str(), allWorlds)) return false;
    std::map<std::string, std::vector<BaseChunkRecord> >::iterator it = allWorlds.find(tag);
    if (it == allWorlds.end()) return false;
    outRecords = std::move(it->second);
    return true;
}

inline bool SaveBaseFinderCacheFile(const std::string& path,
                                    const std::string& rawWorldTag,
                                    const std::vector<BaseChunkRecord>& records) {
    const std::string tag = SanitizeWorldTag(rawWorldTag);
    if (path.empty() || tag.empty()) return false;
    std::map<std::string, std::vector<BaseChunkRecord> > allWorlds;
    bool fileExisted = false;
    {
        std::ifstream in(path.c_str(), std::ios::binary);
        if (in.good()) {
            fileExisted = true;
            std::ostringstream ss;
            ss << in.rdbuf();
            if (!ParseBaseFinderCacheJson(ss.str(), allWorlds)) {
                return false;
            }
        }
    }
    if (records.empty()) {
        allWorlds.erase(tag);
        if (!fileExisted && allWorlds.empty()) return true;
    } else {
        allWorlds[tag] = records;
    }
    const std::string serialized = SerializeBaseFinderCacheJson(allWorlds);
#ifdef _WIN32
    const unsigned long pid = static_cast<unsigned long>(GetCurrentProcessId());
#else
    const unsigned long pid = static_cast<unsigned long>(getpid());
#endif
    const std::string tmpPath = path + "." + std::to_string(pid) + ".tmp";
    {
        std::ofstream out(tmpPath.c_str(), std::ios::binary | std::ios::trunc);
        if (!out.good()) return false;
        out.write(serialized.data(), static_cast<std::streamsize>(serialized.size()));
        out.flush();
        out.close();
        if (!out) {
            std::remove(tmpPath.c_str());
            return false;
        }
    }
#ifdef _WIN32
    if (!MoveFileExA(tmpPath.c_str(), path.c_str(), MOVEFILE_REPLACE_EXISTING)) {
        std::remove(tmpPath.c_str());
        return false;
    }
#else
    if (std::rename(tmpPath.c_str(), path.c_str()) != 0) {
        std::remove(tmpPath.c_str());
        return false;
    }
#endif
    return true;
}

// ── 3. Opt-in Auto-RTP controller ───────────────────────────────────────────

enum class BaseFinderRtpState : uint8_t {
    Idle = 0,
    WaitingTeleport,
    LoadingChunks,
    Stopped
};

struct BaseFinderRtpInput {
    bool enabled = false;
    bool inWorld = false;
    bool screenOpen = false;
    float health = 20.0f;
    bool healthValid = false;
    int hurtTime = 0;
    double playerX = 0.0;
    double playerZ = 0.0;
    unsigned int nowMs = 0;
    int delaySec = 20;
    const std::vector<BaseSite>* activeSites = nullptr;
};

struct BaseFinderRtpStep {
    bool sendCommand = false;
    bool stopped = false;
    std::string stopReason;
};

class BaseFinderRtpController {
public:
    static const unsigned int kInitialSettleMs = 1000u;
    static const unsigned int kPostTeleportSettleMs = 4000u;
    static constexpr double kTeleportDistanceBlocks = 64.0;

    void reset() {
        armed_ = false;
        state_ = BaseFinderRtpState::Idle;
        startedAtMs_ = 0;
        lastCommandMs_ = 0;
        teleportAtMs_ = 0;
        lastX_ = 0.0;
        lastZ_ = 0.0;
        prevHealth_ = -1.0f;
        baselineSiteIds_.clear();
        baselineChunkBoxes_.clear();
        stopReason_.clear();
    }

    void stop(const std::string& reason) {
        armed_ = true;
        state_ = BaseFinderRtpState::Stopped;
        stopReason_ = reason;
    }

    BaseFinderRtpState state() const { return state_; }
    const std::string& stopReason() const { return stopReason_; }

    BaseFinderRtpStep tick(const BaseFinderRtpInput& in) {
        BaseFinderRtpStep out;
        if (!in.enabled || !in.inWorld) {
            reset();
            return out;
        }
        if (state_ == BaseFinderRtpState::Stopped) {
            return out;
        }
        if (!armed_) {
            armed_ = true;
            state_ = BaseFinderRtpState::Idle;
            startedAtMs_ = in.nowMs;
            lastCommandMs_ = 0;
            lastX_ = in.playerX;
            lastZ_ = in.playerZ;
            prevHealth_ = (in.healthValid && std::isfinite(in.health)) ? in.health : -1.0f;
            baselineSiteIds_.clear();
            baselineChunkBoxes_.clear();
            if (in.activeSites) {
                for (size_t i = 0; i < in.activeSites->size(); ++i) {
                    const BaseSite& s = (*in.activeSites)[i];
                    baselineSiteIds_.insert(s.id);
                    if (s.chunkCount > 0) {
                        ChunkBox box;
                        box.minCx = s.minCx;
                        box.maxCx = s.maxCx;
                        box.minCz = s.minCz;
                        box.maxCz = s.maxCz;
                        baselineChunkBoxes_.push_back(box);
                    }
                }
            }
        }

        // Immediate stop on damage.
        const bool healthDropped =
            in.healthValid && std::isfinite(in.health) &&
            prevHealth_ >= 0.0f && in.health < prevHealth_ - 0.1f;
        if (in.hurtTime > 0 || healthDropped) {
            state_ = BaseFinderRtpState::Stopped;
            stopReason_ = "Stopped Auto-RTP: took damage";
            out.stopped = true;
            out.stopReason = stopReason_;
            return out;
        }
        if (in.healthValid && std::isfinite(in.health)) {
            prevHealth_ = in.health;
        }

        // Immediate stop when a brand-new base site is found.
        if (in.activeSites) {
            for (size_t i = 0; i < in.activeSites->size(); ++i) {
                const BaseSite& s = (*in.activeSites)[i];
                if (baselineSiteIds_.find(s.id) != baselineSiteIds_.end()) continue;
                bool overlapsBaseline = false;
                if (s.chunkCount > 0) {
                    for (size_t b = 0; b < baselineChunkBoxes_.size(); ++b) {
                        const ChunkBox& box = baselineChunkBoxes_[b];
                        if (s.maxCx >= box.minCx && s.minCx <= box.maxCx &&
                            s.maxCz >= box.minCz && s.minCz <= box.maxCz) {
                            overlapsBaseline = true;
                            break;
                        }
                    }
                }
                if (overlapsBaseline) continue;
                state_ = BaseFinderRtpState::Stopped;
                stopReason_ = "Stopped Auto-RTP: new base found";
                out.stopped = true;
                out.stopReason = stopReason_;
                return out;
            }
        }

        // Pause while any GUI screen (chat, inventory, menu) is open.
        if (in.screenOpen) {
            return out;
        }

        const unsigned int delayMs =
            static_cast<unsigned int>(ClampBaseFinderRtpDelaySec(in.delaySec)) * 1000u;

        if (state_ == BaseFinderRtpState::Idle) {
            if (static_cast<unsigned int>(in.nowMs - startedAtMs_) >= kInitialSettleMs) {
                state_ = BaseFinderRtpState::WaitingTeleport;
                lastCommandMs_ = in.nowMs;
                lastX_ = in.playerX;
                lastZ_ = in.playerZ;
                out.sendCommand = true;
            }
            return out;
        }

        if (state_ == BaseFinderRtpState::WaitingTeleport) {
            if (std::isfinite(in.playerX) && std::isfinite(in.playerZ) &&
                std::isfinite(lastX_) && std::isfinite(lastZ_)) {
                const double moved = std::hypot(in.playerX - lastX_, in.playerZ - lastZ_);
                if (moved >= kTeleportDistanceBlocks) {
                    state_ = BaseFinderRtpState::LoadingChunks;
                    teleportAtMs_ = in.nowMs;
                    lastX_ = in.playerX;
                    lastZ_ = in.playerZ;
                    return out;
                }
            }
            if (static_cast<unsigned int>(in.nowMs - lastCommandMs_) >= delayMs) {
                lastCommandMs_ = in.nowMs;
                lastX_ = in.playerX;
                lastZ_ = in.playerZ;
                out.sendCommand = true;
            }
            return out;
        }

        if (state_ == BaseFinderRtpState::LoadingChunks) {
            const bool settled =
                static_cast<unsigned int>(in.nowMs - teleportAtMs_) >= kPostTeleportSettleMs;
            const bool cooldownReady =
                static_cast<unsigned int>(in.nowMs - lastCommandMs_) >= delayMs;
            if (settled && cooldownReady) {
                state_ = BaseFinderRtpState::WaitingTeleport;
                lastCommandMs_ = in.nowMs;
                lastX_ = in.playerX;
                lastZ_ = in.playerZ;
                out.sendCommand = true;
            }
            return out;
        }

        return out;
    }

private:
    struct ChunkBox {
        int minCx;
        int maxCx;
        int minCz;
        int maxCz;
    };

    bool armed_ = false;
    BaseFinderRtpState state_ = BaseFinderRtpState::Idle;
    unsigned int startedAtMs_ = 0;
    unsigned int lastCommandMs_ = 0;
    unsigned int teleportAtMs_ = 0;
    double lastX_ = 0.0;
    double lastZ_ = 0.0;
    float prevHealth_ = -1.0f;
    std::unordered_set<uint64_t> baselineSiteIds_;
    std::vector<ChunkBox> baselineChunkBoxes_;
    std::string stopReason_;
};

} // namespace lc
