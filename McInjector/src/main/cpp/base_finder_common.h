#pragma once

// Shared, pure Base Finder classification, natural-structure filtering,
// persistent chunk memory, cluster merging, scoring, alert deduplication,
// and CSV formatting helpers. Header-only with zero JNI or ImGui dependencies
// so both native bridges and the native test harness share the exact logic.

#include "block_esp_common.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <fstream>
#include <map>
#include <sstream>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

namespace lc {

enum class BaseBlockKind : uint8_t {
    None = 0,
    Chest,
    TrappedChest,
    EnderChest,
    Barrel,
    ShulkerBox,
    Furnace,
    Hopper,
    DispenserDropper,
    BrewingStand,
    Beacon,
    EnchantingTable,
    Bed,
    Spawner,
    TrialSpawner,
    Vault,
    MinecartChest,
    MinecartHopper,
    ItemFrame,
    ArmorStand,
    Villager,
    Tunnel,
    // Extended section-scan / light-scan kinds appended to preserve cache JSON IDs 1..21.
    Machine,
    Redstone,
    Beehive,
    HoneyNest,
    AmethystCluster,
    AmethystBud,
    BuddingAmethyst,
    Kelp,
    CaveVine,
    Vine,
    Bamboo,
    Cocoa,
    LightAnomaly
};

enum class BaseTier : uint8_t {
    Low = 0,
    Medium = 1,
    High = 2,
    Mega = 3
};

inline uint64_t BaseChunkKey(int cx, int cz) {
    return (static_cast<uint64_t>(static_cast<uint32_t>(cx)) << 32) |
           static_cast<uint64_t>(static_cast<uint32_t>(cz));
}

inline int BaseChunkKeyX(uint64_t key) {
    return static_cast<int>(static_cast<uint32_t>(key >> 32));
}

inline int BaseChunkKeyZ(uint64_t key) {
    return static_cast<int>(static_cast<uint32_t>(key & 0xffffffffu));
}

inline int ClampBaseFinderRange(int range) {
    if (range < 2) return 2;
    if (range > 16) return 16;
    return range;
}

inline int ClampBaseFinderMinScore(int minScore) {
    if (minScore < 2) return 2;
    if (minScore > 100) return 100;
    return minScore;
}

inline int ClampBaseFinderMinSpawnDist(int dist) {
    if (dist < 0) return 0;
    if (dist > 20000) return 20000;
    return dist;
}

inline int ClampBaseFinderRtpDelaySec(int sec) {
    if (sec < 10) return 10;
    if (sec > 120) return 120;
    return sec;
}

inline int BaseFinderChunkScanBudget() {
    return 16;
}

inline void BuildBaseFinderChunkOffsets(int range, std::vector<std::pair<int, int> >& out) {
    range = ClampBaseFinderRange(range);
    out.clear();
    const size_t side = static_cast<size_t>(2 * range + 1);
    out.reserve(side * side);
    for (int dx = -range; dx <= range; ++dx) {
        for (int dz = -range; dz <= range; ++dz) {
            out.push_back(std::make_pair(dx, dz));
        }
    }
    std::sort(out.begin(), out.end(),
              [](const std::pair<int, int>& a, const std::pair<int, int>& b) {
                  const int da = (a.first < 0 ? -a.first : a.first) +
                                 (a.second < 0 ? -a.second : a.second);
                  const int db = (b.first < 0 ? -b.first : b.first) +
                                 (b.second < 0 ? -b.second : b.second);
                  if (da != db) return da < db;
                  if (a.first != b.first) return a.first < b.first;
                  return a.second < b.second;
              });
}

inline std::string ToLowerBaseAscii(const std::string& raw) {
    std::string out;
    out.reserve(raw.size());
    for (size_t i = 0; i < raw.size(); ++i) {
        unsigned char c = static_cast<unsigned char>(raw[i]);
        if (c >= 'A' && c <= 'Z') c = static_cast<unsigned char>(c - 'A' + 'a');
        out.push_back(static_cast<char>(c));
    }
    return out;
}

inline BaseBlockKind ClassifyBaseBlockId(const std::string& rawId) {
    const std::string id = BlockEspNormalizeId(rawId);
    if (id.empty()) return BaseBlockKind::None;

    if (id == "beacon") return BaseBlockKind::Beacon;
    if (id == "shulker_box" || id == "shulkerbox" ||
        (id.size() > 12 && id.compare(id.size() - 12, 12, "_shulker_box") == 0)) {
        return BaseBlockKind::ShulkerBox;
    }
    if (id == "ender_chest" || id == "enderchest") return BaseBlockKind::EnderChest;
    if (id == "trapped_chest" || id == "chesttrap" || id == "trappedchest") {
        return BaseBlockKind::TrappedChest;
    }
    if (id == "chest") return BaseBlockKind::Chest;
    if (id == "barrel") return BaseBlockKind::Barrel;
    if (id == "furnace" || id == "lit_furnace" || id == "blast_furnace" || id == "smoker") {
        return BaseBlockKind::Furnace;
    }
    if (id == "hopper") return BaseBlockKind::Hopper;
    if (id == "dispenser" || id == "dropper" || id == "crafter") {
        return BaseBlockKind::DispenserDropper;
    }
    if (id == "brewing_stand" || id == "brewingstand") return BaseBlockKind::BrewingStand;
    if (id == "enchanting_table" || id == "enchantment_table" || id == "enchantmenttable") {
        return BaseBlockKind::EnchantingTable;
    }
    if (id == "bed" || (id.size() > 4 && id.compare(id.size() - 4, 4, "_bed") == 0)) {
        return BaseBlockKind::Bed;
    }
    if (id == "trial_spawner" || id == "trialspawner") return BaseBlockKind::TrialSpawner;
    if (id == "vault") return BaseBlockKind::Vault;
    if (id == "spawner" || id == "mob_spawner" || id == "mobspawner") {
        return BaseBlockKind::Spawner;
    }
    return BaseBlockKind::None;
}

inline BaseBlockKind ClassifyBaseBlockEntityClassName(const std::string& rawClass) {
    const std::string cls = ToLowerBaseAscii(rawClass);
    if (cls.empty()) return BaseBlockKind::None;

    // Order matters: check specific subclasses before broader tokens.
    if (cls.find("trialspawner") != std::string::npos) return BaseBlockKind::TrialSpawner;
    if (cls.find("vaultblockentity") != std::string::npos) {
        return BaseBlockKind::Vault;
    }
    if ((cls.size() >= 6 && cls.compare(cls.size() - 6, 6, ".vault") == 0) ||
        (cls.size() >= 6 && cls.compare(cls.size() - 6, 6, "/vault") == 0) ||
        cls == "vault") {
        return BaseBlockKind::Vault;
    }
    if (cls.find("mobspawner") != std::string::npos ||
        cls.find("spawnerblockentity") != std::string::npos) {
        return BaseBlockKind::Spawner;
    }
    if (cls.find("shulkerbox") != std::string::npos) return BaseBlockKind::ShulkerBox;
    if (cls.find("beacon") != std::string::npos) return BaseBlockKind::Beacon;
    if (cls.find("enderchest") != std::string::npos) return BaseBlockKind::EnderChest;
    if (cls.find("trappedchest") != std::string::npos) return BaseBlockKind::TrappedChest;
    if (cls.find("chestblockentity") != std::string::npos ||
        cls.find("tileentitychest") != std::string::npos) {
        return BaseBlockKind::Chest;
    }
    if (cls.find("barrelblockentity") != std::string::npos) return BaseBlockKind::Barrel;
    if (cls.find("furnace") != std::string::npos ||
        cls.find("smokerblockentity") != std::string::npos) {
        return BaseBlockKind::Furnace;
    }
    if (cls.find("hopper") != std::string::npos) return BaseBlockKind::Hopper;
    if (cls.find("dispenser") != std::string::npos ||
        cls.find("dropper") != std::string::npos ||
        cls.find("crafter") != std::string::npos) {
        return BaseBlockKind::DispenserDropper;
    }
    if (cls.find("brewingstand") != std::string::npos) return BaseBlockKind::BrewingStand;
    if (cls.find("enchantingtable") != std::string::npos ||
        cls.find("enchantmenttable") != std::string::npos) {
        return BaseBlockKind::EnchantingTable;
    }
    if (cls.find("bedblockentity") != std::string::npos ||
        cls.find("tileentitybed") != std::string::npos) {
        return BaseBlockKind::Bed;
    }
    return BaseBlockKind::None;
}

inline bool IsNaturalSupportBlockId(const std::string& rawId) {
    const std::string id = BlockEspNormalizeId(rawId);
    if (id.empty()) return false;
    return id == "oxidized_copper" ||
           id == "oxidized_cut_copper" ||
           id == "waxed_copper_block" ||
           id == "waxed_oxidized_copper" ||
           id == "waxed_oxidized_cut_copper" ||
           id == "tuff_bricks" ||
           id == "copper_bulb" ||
           id == "waxed_copper_bulb" ||
           id == "barrel" ||
           id == "mossy_cobblestone" ||
           id == "trial_spawner" ||
           id == "vault" ||
           id == "spawner" ||
           id == "mob_spawner";
}

inline BaseBlockKind ClassifyBaseEntityClassName(const std::string& rawClass) {
    const std::string cls = ToLowerBaseAscii(rawClass);
    if (cls.empty()) return BaseBlockKind::None;
    if (cls.find("minecartchest") != std::string::npos ||
        cls.find("chestminecart") != std::string::npos ||
        cls.find("storage_minecart") != std::string::npos) {
        return BaseBlockKind::MinecartChest;
    }
    if (cls.find("minecarthopper") != std::string::npos ||
        cls.find("hopperminecart") != std::string::npos) {
        return BaseBlockKind::MinecartHopper;
    }
    if (cls.find("itemframe") != std::string::npos) return BaseBlockKind::ItemFrame;
    if (cls.find("armorstand") != std::string::npos) return BaseBlockKind::ArmorStand;
    if (cls.find("villager") != std::string::npos &&
        cls.find("zombie") == std::string::npos) {
        return BaseBlockKind::Villager;
    }
    return BaseBlockKind::None;
}

inline int BaseBlockWeight(BaseBlockKind kind) {
    switch (kind) {
        case BaseBlockKind::Beacon:           return 8;
        case BaseBlockKind::ShulkerBox:       return 6;
        case BaseBlockKind::EnchantingTable:  return 3;
        case BaseBlockKind::MinecartChest:    return 3;
        case BaseBlockKind::MinecartHopper:   return 3;
        case BaseBlockKind::TrappedChest:     return 2;
        case BaseBlockKind::Hopper:           return 2;
        case BaseBlockKind::BrewingStand:     return 2;
        case BaseBlockKind::Bed:              return 2;
        case BaseBlockKind::ArmorStand:       return 2;
        case BaseBlockKind::Chest:            return 1;
        case BaseBlockKind::EnderChest:       return 1;
        case BaseBlockKind::Barrel:           return 1;
        case BaseBlockKind::Furnace:          return 1;
        case BaseBlockKind::DispenserDropper: return 1;
        case BaseBlockKind::ItemFrame:        return 1;
        case BaseBlockKind::Beehive:          return 4;
        case BaseBlockKind::HoneyNest:        return 2;
        case BaseBlockKind::Machine:          return 1;
        case BaseBlockKind::Redstone:         return 1;
        case BaseBlockKind::AmethystCluster:  return 1;
        case BaseBlockKind::LightAnomaly:     return 1;
        case BaseBlockKind::Villager:
        case BaseBlockKind::Tunnel:
        case BaseBlockKind::Spawner:
        case BaseBlockKind::TrialSpawner:
        case BaseBlockKind::Vault:
        case BaseBlockKind::AmethystBud:
        case BaseBlockKind::BuddingAmethyst:
        case BaseBlockKind::Kelp:
        case BaseBlockKind::CaveVine:
        case BaseBlockKind::Vine:
        case BaseBlockKind::Bamboo:
        case BaseBlockKind::Cocoa:
        case BaseBlockKind::None:
        default:                              return 0;
    }
}

inline bool IsEntityBaseKind(BaseBlockKind kind) {
    return kind == BaseBlockKind::MinecartChest ||
           kind == BaseBlockKind::MinecartHopper ||
           kind == BaseBlockKind::ItemFrame ||
           kind == BaseBlockKind::ArmorStand ||
           kind == BaseBlockKind::Villager;
}

inline bool IsStorageBaseBlock(BaseBlockKind kind) {
    return BaseBlockWeight(kind) > 0;
}

inline bool IsSupportProbeCandidate(BaseBlockKind kind) {
    return kind == BaseBlockKind::Chest ||
           kind == BaseBlockKind::Barrel ||
           kind == BaseBlockKind::Hopper ||
           kind == BaseBlockKind::DispenserDropper;
}

inline const char* BaseTierLabel(BaseTier tier) {
    switch (tier) {
        case BaseTier::Mega:   return "MEGA";
        case BaseTier::High:   return "HIGH";
        case BaseTier::Medium: return "MED";
        case BaseTier::Low:
        default:               return "LOW";
    }
}

struct BaseCounts {
    int chests = 0;
    int trappedChests = 0;
    int enderChests = 0;
    int barrels = 0;
    int shulkers = 0;
    int furnaces = 0;
    int hoppers = 0;
    int dispensers = 0;
    int brewingStands = 0;
    int beacons = 0;
    int enchantingTables = 0;
    int beds = 0;
    int spawners = 0;
    int trialSpawners = 0;
    int vaults = 0;
    int minecartChests = 0;
    int minecartHoppers = 0;
    int itemFrames = 0;
    int armorStands = 0;
    int villagers = 0;
    int tunnelBlocks = 0;
    int redstone = 0;
    int machines = 0;
    int beehives = 0;
    int honeyNests = 0;
    int amethystHeat = 0;
    int lightAnomalies = 0;

    void add(BaseBlockKind kind) {
        switch (kind) {
            case BaseBlockKind::Chest:            ++chests; break;
            case BaseBlockKind::TrappedChest:     ++trappedChests; break;
            case BaseBlockKind::EnderChest:       ++enderChests; break;
            case BaseBlockKind::Barrel:           ++barrels; break;
            case BaseBlockKind::ShulkerBox:       ++shulkers; break;
            case BaseBlockKind::Furnace:          ++furnaces; break;
            case BaseBlockKind::Hopper:           ++hoppers; break;
            case BaseBlockKind::DispenserDropper: ++dispensers; break;
            case BaseBlockKind::BrewingStand:     ++brewingStands; break;
            case BaseBlockKind::Beacon:           ++beacons; break;
            case BaseBlockKind::EnchantingTable:  ++enchantingTables; break;
            case BaseBlockKind::Bed:              ++beds; break;
            case BaseBlockKind::Spawner:          ++spawners; break;
            case BaseBlockKind::TrialSpawner:     ++trialSpawners; break;
            case BaseBlockKind::Vault:            ++vaults; break;
            case BaseBlockKind::MinecartChest:    ++minecartChests; break;
            case BaseBlockKind::MinecartHopper:   ++minecartHoppers; break;
            case BaseBlockKind::ItemFrame:        ++itemFrames; break;
            case BaseBlockKind::ArmorStand:       ++armorStands; break;
            case BaseBlockKind::Villager:         ++villagers; break;
            case BaseBlockKind::Tunnel:           ++tunnelBlocks; break;
            case BaseBlockKind::Redstone:         ++redstone; break;
            case BaseBlockKind::Machine:          ++machines; break;
            case BaseBlockKind::Beehive:          ++beehives; break;
            case BaseBlockKind::HoneyNest:        ++honeyNests; break;
            case BaseBlockKind::AmethystCluster:  ++amethystHeat; break;
            case BaseBlockKind::LightAnomaly:     ++lightAnomalies; break;
            case BaseBlockKind::None:
            default:                              break;
        }
    }

    void merge(const BaseCounts& other) {
        chests += other.chests;
        trappedChests += other.trappedChests;
        enderChests += other.enderChests;
        barrels += other.barrels;
        shulkers += other.shulkers;
        furnaces += other.furnaces;
        hoppers += other.hoppers;
        dispensers += other.dispensers;
        brewingStands += other.brewingStands;
        beacons += other.beacons;
        enchantingTables += other.enchantingTables;
        beds += other.beds;
        spawners += other.spawners;
        trialSpawners += other.trialSpawners;
        vaults += other.vaults;
        minecartChests += other.minecartChests;
        minecartHoppers += other.minecartHoppers;
        itemFrames += other.itemFrames;
        armorStands += other.armorStands;
        villagers += other.villagers;
        tunnelBlocks += other.tunnelBlocks;
        redstone += other.redstone;
        machines += other.machines;
        beehives += other.beehives;
        honeyNests += other.honeyNests;
        if (other.amethystHeat > amethystHeat) amethystHeat = other.amethystHeat;
        lightAnomalies += other.lightAnomalies;
    }

    bool operator==(const BaseCounts& o) const {
        return chests == o.chests &&
               trappedChests == o.trappedChests &&
               enderChests == o.enderChests &&
               barrels == o.barrels &&
               shulkers == o.shulkers &&
               furnaces == o.furnaces &&
               hoppers == o.hoppers &&
               dispensers == o.dispensers &&
               brewingStands == o.brewingStands &&
               beacons == o.beacons &&
               enchantingTables == o.enchantingTables &&
               beds == o.beds &&
               spawners == o.spawners &&
               trialSpawners == o.trialSpawners &&
               vaults == o.vaults &&
               minecartChests == o.minecartChests &&
               minecartHoppers == o.minecartHoppers &&
               itemFrames == o.itemFrames &&
               armorStands == o.armorStands &&
               villagers == o.villagers &&
               tunnelBlocks == o.tunnelBlocks &&
               redstone == o.redstone &&
               machines == o.machines &&
               beehives == o.beehives &&
               honeyNests == o.honeyNests &&
               amethystHeat == o.amethystHeat &&
               lightAnomalies == o.lightAnomalies;
    }

    bool operator!=(const BaseCounts& o) const { return !(*this == o); }

    int totalStorage() const {
        return chests + trappedChests + enderChests + barrels + shulkers +
               furnaces + hoppers + dispensers + brewingStands + beacons +
               enchantingTables + beds;
    }

    int totalEntities() const {
        return minecartChests + minecartHoppers + itemFrames + armorStands;
    }

    bool hasExtendedSignal() const {
        // Require >=2 honey nests when standalone so a single wild flower-forest nest
        // never creates a base site or bypasses the ender-chest cap on its own.
        return redstone >= 3 || machines >= 1 || beehives >= 1 || honeyNests >= 2 ||
               amethystHeat >= 1 || lightAnomalies >= 12;
    }

    bool hasSignal() const {
        return totalStorage() > 0 || totalEntities() > 0 || tunnelBlocks >= 8 ||
               hasExtendedSignal();
    }

    int distinctStorageKinds() const {
        int d = 0;
        if (chests > 0) ++d;
        if (trappedChests > 0) ++d;
        if (enderChests > 0) ++d;
        if (barrels > 0) ++d;
        if (shulkers > 0) ++d;
        if (furnaces > 0) ++d;
        if (hoppers > 0) ++d;
        if (dispensers > 0) ++d;
        if (brewingStands > 0) ++d;
        if (beacons > 0) ++d;
        if (enchantingTables > 0) ++d;
        if (beds > 0) ++d;
        if (minecartChests > 0 || minecartHoppers > 0) ++d;
        if (itemFrames > 0 || armorStands > 0) ++d;
        if (machines > 0 || redstone >= 3) ++d;
        if (beehives > 0 || honeyNests >= 2) ++d;
        return d;
    }

    int rawScore() const {
        const int rsScore = (std::min)(redstone / 3, 6);
        const int machScore = (std::min)(machines, 8);
        const int hiveScore = (std::min)(beehives * 4, 4);
        const int nestScore = (std::min)(honeyNests * 2, 4);
        const int ameScore = (std::min)(amethystHeat, 10);
        const int anomScore = lightAnomalies >= 12 ? (std::min)(lightAnomalies / 12, 8) : 0;
        return chests * 1 +
               trappedChests * 2 +
               enderChests * 1 +
               barrels * 1 +
               shulkers * 6 +
               furnaces * 1 +
               hoppers * 2 +
               dispensers * 1 +
               brewingStands * 2 +
               beacons * 8 +
               enchantingTables * 3 +
               beds * 2 +
               minecartChests * 3 +
               minecartHoppers * 3 +
               itemFrames * 1 +
               armorStands * 2 +
               rsScore + machScore + hiveScore + nestScore + ameScore + anomScore;
    }

    bool hasHighValueMarker() const {
        return shulkers > 0 || beacons > 0 ||
               minecartChests > 0 || minecartHoppers > 0;
    }

    std::string summaryTag(int maxItems = 3) const {
        struct Item { int count; const char* singular; const char* plural; };
        const Item items[] = {
            { beacons,          "beacon",  "beacons"  },
            { shulkers,         "shulker", "shulkers" },
            { minecartChests,   "cart",    "carts"    },
            { minecartHoppers,  "hcart",   "hcarts"   },
            { enchantingTables, "ench",    "ench"     },
            { brewingStands,    "brew",    "brews"    },
            { hoppers,          "hopper",  "hoppers"  },
            { chests + trappedChests, "chest", "chests" },
            { barrels,          "barrel",  "barrels"  },
            { furnaces,         "furnace", "furnaces" },
            { dispensers,       "disp",    "disps"    },
            { armorStands,      "stand",   "stands"   },
            { itemFrames,       "frame",   "frames"   },
            { beds,             "bed",     "beds"     },
            { beehives,         "beehive", "beehives" },
            { honeyNests,       "honey",   "honey"    },
            { machines,         "machine", "machines" },
            { redstone >= 3 ? redstone : 0, "redstone", "redstone" },
            { amethystHeat,     "amethyst", "amethyst" },
            { lightAnomalies >= 12 ? lightAnomalies : 0, "light", "light" },
            { enderChests,      "echest",  "echests"  },
            { villagers >= 5 ? villagers : 0, "villager", "villagers" },
            { tunnelBlocks >= 8 ? tunnelBlocks : 0, "tunnel", "tunnel" },
        };
        std::string out;
        int added = 0;
        for (size_t i = 0; i < sizeof(items) / sizeof(items[0]) && added < maxItems; ++i) {
            if (items[i].count <= 0) continue;
            if (!out.empty()) out += " · ";
            out += std::to_string(items[i].count);
            out += ' ';
            out += (items[i].count == 1 ? items[i].singular : items[i].plural);
            ++added;
        }
        return out;
    }
};

struct BaseObservation {
    int x = 0;
    int y = 0;
    int z = 0;
    BaseBlockKind kind = BaseBlockKind::None;
    bool naturalSupport = false;
};

inline bool BaseChunkHasNaturalBlockers(const BaseCounts& c, bool allNaturalSupport) {
    if (c.hasHighValueMarker()) return false;
    const bool hasPlayerWorkstations =
        c.enchantingTables > 0 || c.brewingStands > 0 || c.beds > 0 || c.armorStands > 0 ||
        c.machines >= 2 || c.redstone >= 12 || c.beehives > 0 || c.amethystHeat > 0;
    const bool hasSubstantialBase =
        hasPlayerWorkstations ||
        (c.chests + c.trappedChests) >= 8 ||
        c.furnaces >= 1 ||
        c.tunnelBlocks >= 8;
    if (c.trialSpawners > 0 || c.vaults > 0) {
        return !hasSubstantialBase;
    }
    const bool dungeonOnly =
        c.spawners > 0 &&
        (c.chests + c.trappedChests) <= 2 &&
        c.barrels == 0 &&
        c.furnaces == 0 &&
        c.hoppers == 0 &&
        c.dispensers == 0 &&
        c.itemFrames == 0 &&
        c.tunnelBlocks < 8 &&
        !hasPlayerWorkstations;
    if (dungeonOnly) return true;
    // Support-block suppression only applies to small un-furnished rooms so
    // player storage halls built on copper or tuff bricks are never hidden.
    return allNaturalSupport &&
           c.totalStorage() > 0 &&
           c.totalStorage() <= 6 &&
           !hasPlayerWorkstations &&
           c.furnaces == 0 &&
           c.tunnelBlocks < 8;
}

inline BaseTier ComputeBaseTier(int score, const BaseCounts& c) {
    if (score >= 40 || c.beacons >= 1 || c.shulkers >= 4) return BaseTier::Mega;
    if (score >= 20 || c.shulkers >= 1) return BaseTier::High;
    if (score >= 10) return BaseTier::Medium;
    return BaseTier::Low;
}

inline int ComputeBaseSiteScore(const BaseCounts& c, double centerY) {
    int score = c.rawScore();
    const int distinct = c.distinctStorageKinds();
    if (distinct >= 3 && score >= 4) score += 3;
    if ((centerY < 50.0 || centerY > 140.0) && distinct >= 2) score += 2;
    if (c.villagers >= 5 && c.totalStorage() >= 2) score += 4;
    if (c.tunnelBlocks >= 20) score += 6;
    else if (c.tunnelBlocks >= 8) score += 4;
    // Ender chests are not lootable and players scatter them across SMP/anarchy routes;
    // cap standalone echest-only clusters so they never trigger base alerts on their own.
    if (c.enderChests > 0 && c.totalStorage() == c.enderChests &&
        c.totalEntities() == 0 && c.tunnelBlocks < 8 && !c.hasExtendedSignal() && score > 3) {
        score = 3;
    }
    return score;
}

struct BaseFinderSettings {
    int rangeChunks = 8;
    int minScore = 6;
    int minSpawnDist = 0;
    bool ignoreNatural = true;
    size_t maxChunksRemembered = 512;
};

struct BaseBounds3i {
    bool valid = false;
    int minX = 0, maxX = 0;
    int minY = 0, maxY = 0;
    int minZ = 0, maxZ = 0;

    void include(int x, int y, int z) {
        if (!valid) {
            minX = maxX = x;
            minY = maxY = y;
            minZ = maxZ = z;
            valid = true;
        } else {
            if (x < minX) minX = x;
            if (x > maxX) maxX = x;
            if (y < minY) minY = y;
            if (y > maxY) maxY = y;
            if (z < minZ) minZ = z;
            if (z > maxZ) maxZ = z;
        }
    }

    void merge(const BaseBounds3i& o) {
        if (!o.valid) return;
        include(o.minX, o.minY, o.minZ);
        include(o.maxX, o.maxY, o.maxZ);
    }

    bool operator==(const BaseBounds3i& o) const {
        if (valid != o.valid) return false;
        if (!valid) return true;
        return minX == o.minX && maxX == o.maxX &&
               minY == o.minY && maxY == o.maxY &&
               minZ == o.minZ && maxZ == o.maxZ;
    }

    bool operator!=(const BaseBounds3i& o) const { return !(*this == o); }
};

struct BaseChunkRecord {
    int cx = 0;
    int cz = 0;

    // Independent observation layers so entity/tunnel scans never overwrite block entities.
    BaseCounts beCounts;
    double beSumWX = 0.0, beSumWY = 0.0, beSumWZ = 0.0, beSumW = 0.0;
    BaseBounds3i beBounds;
    std::vector<BaseObservation> beHighlights;

    BaseCounts entCounts;
    double entSumWX = 0.0, entSumWY = 0.0, entSumWZ = 0.0, entSumW = 0.0;
    BaseBounds3i entBounds;
    std::vector<BaseObservation> entHighlights;

    int tunnelBlocks = 0;
    double tunnelSumWX = 0.0, tunnelSumWY = 0.0, tunnelSumWZ = 0.0, tunnelSumW = 0.0;
    BaseBounds3i tunnelBounds;

    BaseCounts signalCounts;
    double signalSumWX = 0.0, signalSumWY = 0.0, signalSumWZ = 0.0, signalSumW = 0.0;
    BaseBounds3i signalBounds;

    // Derived aggregate fields maintained by recompute().
    BaseCounts counts;
    double sumWX = 0.0;
    double sumWY = 0.0;
    double sumWZ = 0.0;
    double sumW = 0.0;
    int minX = 0, maxX = 0;
    int minY = 0, maxY = 0;
    int minZ = 0, maxZ = 0;
    bool hasBounds = false;
    bool allNaturalSupport = false;
    bool naturalCandidate = false;
    int score = 0;
    unsigned int firstSeenMs = 0;
    unsigned int lastSeenMs = 0;
    std::vector<BaseObservation> highlights;

    void recompute() {
        counts = beCounts;
        counts.merge(entCounts);
        counts.tunnelBlocks = tunnelBlocks;
        counts.redstone = signalCounts.redstone;
        counts.machines = signalCounts.machines;
        counts.beehives = signalCounts.beehives;
        counts.honeyNests = signalCounts.honeyNests;
        counts.amethystHeat = signalCounts.amethystHeat;
        counts.lightAnomalies = signalCounts.lightAnomalies;

        sumWX = beSumWX + entSumWX + tunnelSumWX + signalSumWX;
        sumWY = beSumWY + entSumWY + tunnelSumWY + signalSumWY;
        sumWZ = beSumWZ + entSumWZ + tunnelSumWZ + signalSumWZ;
        sumW = beSumW + entSumW + tunnelSumW + signalSumW;

        BaseBounds3i merged;
        merged.merge(beBounds);
        merged.merge(entBounds);
        merged.merge(tunnelBounds);
        merged.merge(signalBounds);
        hasBounds = merged.valid;
        minX = merged.minX; maxX = merged.maxX;
        minY = merged.minY; maxY = merged.maxY;
        minZ = merged.minZ; maxZ = merged.maxZ;

        naturalCandidate = BaseChunkHasNaturalBlockers(counts, allNaturalSupport);
        score = ComputeBaseSiteScore(counts, sumW > 0.0 ? sumWY / sumW : 64.0);

        highlights = beHighlights;
        highlights.insert(highlights.end(), entHighlights.begin(), entHighlights.end());
        std::sort(highlights.begin(), highlights.end(),
                  [](const BaseObservation& a, const BaseObservation& b) {
                      const int wa = BaseBlockWeight(a.kind);
                      const int wb = BaseBlockWeight(b.kind);
                      if (wa != wb) return wa > wb;
                      if (a.y != b.y) return a.y < b.y;
                      if (a.x != b.x) return a.x < b.x;
                      return a.z < b.z;
                  });
        if (highlights.size() > 16) highlights.resize(16);
    }

    bool hasAnyLayerData() const {
        return beCounts.totalStorage() > 0 ||
               entCounts.totalEntities() > 0 ||
               tunnelBlocks >= 8 ||
               signalCounts.hasExtendedSignal();
    }
};

struct BaseSite {
    uint64_t id = 0;
    double centerX = 0.0;
    double centerY = 0.0;
    double centerZ = 0.0;
    int minX = 0, maxX = 0;
    int minY = 0, maxY = 0;
    int minZ = 0, maxZ = 0;
    int minCx = 0, maxCx = 0;
    int minCz = 0, maxCz = 0;
    int chunkCount = 0;
    BaseCounts counts;
    int score = 0;
    BaseTier tier = BaseTier::Low;
    double dist = 0.0;
    unsigned int firstSeenMs = 0;
    unsigned int lastSeenMs = 0;
    std::vector<BaseObservation> highlights;
};

struct BaseFinderAlert {
    uint64_t siteId = 0;
    int x = 0;
    int y = 0;
    int z = 0;
    int score = 0;
    int totalCount = 0;
    BaseTier tier = BaseTier::Low;
    bool upgraded = false;
    std::string summary;
};

inline bool BaseObservationShouldProbeSupport(const std::vector<BaseObservation>& obs,
                                              bool ignoreNatural) {
    if (!ignoreNatural) return false;
    bool hasProbeCandidate = false;
    int totalStorage = 0;
    for (size_t i = 0; i < obs.size(); ++i) {
        const BaseBlockKind k = obs[i].kind;
        if (k == BaseBlockKind::ShulkerBox ||
            k == BaseBlockKind::Beacon ||
            k == BaseBlockKind::EnchantingTable ||
            k == BaseBlockKind::BrewingStand ||
            k == BaseBlockKind::Bed ||
            k == BaseBlockKind::Furnace ||
            k == BaseBlockKind::TrialSpawner ||
            k == BaseBlockKind::Vault) {
            return false;
        }
        if (IsStorageBaseBlock(k)) {
            ++totalStorage;
            if (totalStorage > 6) return false;
        }
        if (IsSupportProbeCandidate(k)) hasProbeCandidate = true;
    }
    return hasProbeCandidate;
}

inline std::string FormatBaseAlertMessage(const BaseSite& site, double dist) {
    char buf[192];
    const int bx = static_cast<int>(std::floor(site.centerX));
    const int by = static_cast<int>(std::floor(site.centerY));
    const int bz = static_cast<int>(std::floor(site.centerZ));
    const std::string tag = site.counts.summaryTag(3);
    snprintf(buf, sizeof(buf), "%s (score %d) %s at %d, %d, %d (%.0fm)",
             BaseTierLabel(site.tier), site.score,
             tag.empty() ? "storage" : tag.c_str(),
             bx, by, bz, dist);
    return std::string(buf);
}

inline std::string BaseFinderCsvHeader() {
    return "timestamp_ms,site_id,x,y,z,score,tier,chunks,total,chests,trapped,ender,"
           "barrels,shulkers,furnaces,hoppers,dispensers,brewing,beacons,enchanting,beds,spawners";
}

inline std::string FormatBaseFinderCsvRow(const BaseSite& site) {
    char buf[320];
    snprintf(buf, sizeof(buf),
             "%u,%llu,%d,%d,%d,%d,%s,%d,%d,%d,%d,%d,%d,%d,%d,%d,%d,%d,%d,%d,%d,%d",
             site.lastSeenMs,
             static_cast<unsigned long long>(site.id),
             static_cast<int>(std::floor(site.centerX)),
             static_cast<int>(std::floor(site.centerY)),
             static_cast<int>(std::floor(site.centerZ)),
             site.score,
             BaseTierLabel(site.tier),
             site.chunkCount,
             site.counts.totalStorage(),
             site.counts.chests,
             site.counts.trappedChests,
             site.counts.enderChests,
             site.counts.barrels,
             site.counts.shulkers,
             site.counts.furnaces,
             site.counts.hoppers,
             site.counts.dispensers,
             site.counts.brewingStands,
             site.counts.beacons,
             site.counts.enchantingTables,
             site.counts.beds,
             site.counts.spawners);
    return std::string(buf);
}

inline std::string BaseFinderCsvPathFromLogPath(const std::string& logPath) {
    if (logPath.empty()) return "basefinder_finds.csv";
    const size_t sep = logPath.find_last_of("/\\");
    if (sep == std::string::npos) return "basefinder_finds.csv";
    return logPath.substr(0, sep + 1) + "basefinder_finds.csv";
}

inline bool AppendBaseFinderCsvRow(const std::string& csvPath, const BaseSite& site) {
    if (csvPath.empty()) return false;
    bool needHeader = true;
    {
        std::ifstream check(csvPath.c_str(), std::ios::binary | std::ios::ate);
        if (check.good() && check.tellg() > 0) needHeader = false;
    }
    std::ofstream out(csvPath.c_str(), std::ios::app | std::ios::binary);
    if (!out.good()) return false;
    if (needHeader) {
        out << BaseFinderCsvHeader() << "\n";
    }
    out << FormatBaseFinderCsvRow(site) << "\n";
    return out.good();
}

struct PendingCsvSite {
    BaseSite site;
    std::vector<uint64_t> chunkKeys;
};

class BaseFinderTracker {
public:
    static const unsigned int kNearRescanMs = 2000u;
    static const unsigned int kFarRescanMs = 10000u;
    static const size_t kMaxHighlightsPerChunk = 16;
    static const size_t kMaxHighlightsPerSite = 32;
    static const int kMaxClusterSpanChunks = 6;
    static const size_t kMaxScanTimestamps = 2048;

    void clear() {
        chunks_.clear();
        sites_.clear();
        siteMemberKeys_.clear();
        lastScannedMs_.clear();
        alertedChunkTier_.clear();
        csvLoggedChunkTier_.clear();
    }

    void resetScanTimers() {
        lastScannedMs_.clear();
    }

    bool hasRememberedChunk(int cx, int cz) const {
        return chunks_.find(BaseChunkKey(cx, cz)) != chunks_.end();
    }

    bool needsScan(int cx, int cz, unsigned int nowMs, int pcx, int pcz) const {
        const uint64_t key = BaseChunkKey(cx, cz);
        std::unordered_map<uint64_t, unsigned int>::const_iterator it = lastScannedMs_.find(key);
        if (it == lastScannedMs_.end()) return true;
        const int dx = cx - pcx;
        const int dz = cz - pcz;
        const bool isNear = (dx >= -2 && dx <= 2) && (dz >= -2 && dz <= 2);
        const unsigned int interval = isNear ? kNearRescanMs : kFarRescanMs;
        return static_cast<unsigned int>(nowMs - it->second) >= interval;
    }

    void markScanned(int cx, int cz, unsigned int nowMs) {
        if (lastScannedMs_.size() >= kMaxScanTimestamps) {
            for (std::unordered_map<uint64_t, unsigned int>::iterator it = lastScannedMs_.begin();
                 it != lastScannedMs_.end(); ) {
                if (static_cast<unsigned int>(nowMs - it->second) >= kFarRescanMs * 2u) {
                    it = lastScannedMs_.erase(it);
                } else {
                    ++it;
                }
            }
            if (lastScannedMs_.size() >= kMaxScanTimestamps) {
                lastScannedMs_.clear();
            }
        }
        lastScannedMs_[BaseChunkKey(cx, cz)] = nowMs;
    }

    // Stores block-entity observations for one live-scanned chunk while preserving
    // any entity and tunnel layers already stored for that chunk.
    // Returns true when persistent chunk data actually changed.
    bool upsertChunk(int cx, int cz,
                     const std::vector<BaseObservation>& obs,
                     unsigned int nowMs,
                     const BaseFinderSettings& settings) {
        markScanned(cx, cz, nowMs);
        const uint64_t key = BaseChunkKey(cx, cz);

        std::unordered_map<uint64_t, BaseChunkRecord>::iterator existing = chunks_.find(key);
        const bool hadChunk = (existing != chunks_.end());
        BaseChunkRecord rec = hadChunk ? existing->second : BaseChunkRecord();
        const BaseCounts prevBeCounts = rec.beCounts;
        const BaseBounds3i prevBeBounds = rec.beBounds;
        const bool prevNatural = rec.allNaturalSupport;
        const bool isNew = !hadChunk;
        rec.cx = cx;
        rec.cz = cz;
        if (isNew) rec.firstSeenMs = nowMs;
        rec.lastSeenMs = nowMs;

        rec.beCounts = BaseCounts();
        rec.beSumWX = rec.beSumWY = rec.beSumWZ = rec.beSumW = 0.0;
        rec.beBounds = BaseBounds3i();
        rec.beHighlights.clear();

        int supportProbedStorage = 0;
        int naturalSupportedStorage = 0;
        std::vector<BaseObservation> storageObs;
        storageObs.reserve(obs.size());

        for (size_t i = 0; i < obs.size(); ++i) {
            const BaseObservation& o = obs[i];
            if (o.kind == BaseBlockKind::None) continue;
            rec.beCounts.add(o.kind);
            const int w = BaseBlockWeight(o.kind);
            if (w <= 0) continue;

            const double dw = static_cast<double>(w);
            rec.beSumWX += (static_cast<double>(o.x) + 0.5) * dw;
            rec.beSumWY += (static_cast<double>(o.y) + 0.5) * dw;
            rec.beSumWZ += (static_cast<double>(o.z) + 0.5) * dw;
            rec.beSumW += dw;
            rec.beBounds.include(o.x, o.y, o.z);

            if (IsSupportProbeCandidate(o.kind)) {
                ++supportProbedStorage;
                if (o.naturalSupport) ++naturalSupportedStorage;
            }
            storageObs.push_back(o);
        }

        rec.allNaturalSupport =
            supportProbedStorage > 0 && naturalSupportedStorage == supportProbedStorage;

        std::sort(storageObs.begin(), storageObs.end(),
                  [](const BaseObservation& a, const BaseObservation& b) {
                      const int wa = BaseBlockWeight(a.kind);
                      const int wb = BaseBlockWeight(b.kind);
                      if (wa != wb) return wa > wb;
                      if (a.y != b.y) return a.y < b.y;
                      if (a.x != b.x) return a.x < b.x;
                      return a.z < b.z;
                  });
        if (storageObs.size() > kMaxHighlightsPerChunk) {
            storageObs.resize(kMaxHighlightsPerChunk);
        }
        rec.beHighlights = std::move(storageObs);

        if (!rec.hasAnyLayerData()) {
            if (hadChunk) {
                chunks_.erase(existing);
                alertedChunkTier_.erase(key);
                csvLoggedChunkTier_.erase(key);
                return true;
            }
            return false;
        }
        const bool changed = !hadChunk ||
                             prevBeCounts != rec.beCounts ||
                             prevBeBounds != rec.beBounds ||
                             prevNatural != rec.allNaturalSupport;
        rec.recompute();
        chunks_[key] = std::move(rec);

        evictIfOverCapacity(settings.maxChunksRemembered,
                            ClampBaseFinderMinSpawnDist(settings.minSpawnDist));
        return changed;
    }

    bool removeEmptyInRangeChunk(int cx, int cz, unsigned int nowMs) {
        markScanned(cx, cz, nowMs);
        const uint64_t key = BaseChunkKey(cx, cz);
        std::unordered_map<uint64_t, BaseChunkRecord>::iterator it = chunks_.find(key);
        if (it == chunks_.end()) return false;
        const bool hadBe = it->second.beCounts.totalStorage() > 0 ||
                           it->second.beBounds.valid ||
                           it->second.allNaturalSupport;
        it->second.beCounts = BaseCounts();
        it->second.beSumWX = it->second.beSumWY = it->second.beSumWZ = it->second.beSumW = 0.0;
        it->second.beBounds = BaseBounds3i();
        it->second.beHighlights.clear();
        it->second.allNaturalSupport = false;
        if (!it->second.hasAnyLayerData()) {
            chunks_.erase(it);
            alertedChunkTier_.erase(key);
            csvLoggedChunkTier_.erase(key);
            return true;
        }
        it->second.recompute();
        return hadBe;
    }

    // Updates non-BE entity clues for chunks in the active scan range without
    // touching block-entity or tunnel layers. Returns true if persistent data changed.
    bool replaceEntitiesInRange(
        const std::unordered_map<uint64_t, std::vector<BaseObservation> >& byChunk,
        int pcx, int pcz, int rangeChunks,
        unsigned int nowMs,
        const BaseFinderSettings& settings) {
        const int r = ClampBaseFinderRange(rangeChunks);
        bool changed = false;
        std::vector<uint64_t> toErase;
        for (std::unordered_map<uint64_t, BaseChunkRecord>::iterator it = chunks_.begin();
             it != chunks_.end(); ++it) {
            const int dx = it->second.cx - pcx;
            const int dz = it->second.cz - pcz;
            if (dx < -r || dx > r || dz < -r || dz > r) continue;
            if (byChunk.find(it->first) != byChunk.end()) continue;
            if (it->second.entCounts.totalEntities() == 0 && it->second.entCounts.villagers == 0) {
                continue;
            }
            changed = true;
            it->second.entCounts = BaseCounts();
            it->second.entSumWX = it->second.entSumWY = it->second.entSumWZ = it->second.entSumW = 0.0;
            it->second.entBounds = BaseBounds3i();
            it->second.entHighlights.clear();
            if (!it->second.hasAnyLayerData()) {
                toErase.push_back(it->first);
            } else {
                it->second.recompute();
            }
        }
        for (size_t i = 0; i < toErase.size(); ++i) {
            chunks_.erase(toErase[i]);
            alertedChunkTier_.erase(toErase[i]);
            csvLoggedChunkTier_.erase(toErase[i]);
        }

        for (std::unordered_map<uint64_t, std::vector<BaseObservation> >::const_iterator it = byChunk.begin();
             it != byChunk.end(); ++it) {
            const uint64_t key = it->first;
            const int cx = BaseChunkKeyX(key);
            const int cz = BaseChunkKeyZ(key);

            BaseCounts newCounts;
            double newSumWX = 0.0, newSumWY = 0.0, newSumWZ = 0.0, newSumW = 0.0;
            BaseBounds3i newBounds;
            std::vector<BaseObservation> highlights;
            for (size_t i = 0; i < it->second.size(); ++i) {
                const BaseObservation& o = it->second[i];
                if (!IsEntityBaseKind(o.kind)) continue;
                newCounts.add(o.kind);
                const int w = BaseBlockWeight(o.kind);
                if (w > 0) {
                    const double dw = static_cast<double>(w);
                    newSumWX += (static_cast<double>(o.x) + 0.5) * dw;
                    newSumWY += (static_cast<double>(o.y) + 0.5) * dw;
                    newSumWZ += (static_cast<double>(o.z) + 0.5) * dw;
                    newSumW += dw;
                    newBounds.include(o.x, o.y, o.z);
                    highlights.push_back(o);
                } else if (o.kind == BaseBlockKind::Villager) {
                    newBounds.include(o.x, o.y, o.z);
                }
            }

            std::unordered_map<uint64_t, BaseChunkRecord>::iterator existing = chunks_.find(key);
            // Do not allocate chunk records solely for villager entities; they only
            // add a trading-hall bonus to chunks that already hold storage/entities/tunnels.
            if (existing == chunks_.end() && newCounts.totalEntities() == 0) {
                continue;
            }
            std::sort(highlights.begin(), highlights.end(),
                      [](const BaseObservation& a, const BaseObservation& b) {
                          return BaseBlockWeight(a.kind) > BaseBlockWeight(b.kind);
                      });
            if (highlights.size() > 8) highlights.resize(8);

            const bool hadChunk = (existing != chunks_.end());
            BaseChunkRecord rec = hadChunk ? existing->second : BaseChunkRecord();
            if (!hadChunk) rec.firstSeenMs = nowMs;
            const bool layerChanged = !hadChunk ||
                                      rec.entCounts != newCounts ||
                                      rec.entBounds != newBounds;
            rec.cx = cx;
            rec.cz = cz;
            rec.lastSeenMs = nowMs;
            rec.entCounts = newCounts;
            rec.entSumWX = newSumWX;
            rec.entSumWY = newSumWY;
            rec.entSumWZ = newSumWZ;
            rec.entSumW = newSumW;
            rec.entBounds = newBounds;
            rec.entHighlights = std::move(highlights);

            if (!rec.hasAnyLayerData()) {
                if (hadChunk) {
                    chunks_.erase(existing);
                    alertedChunkTier_.erase(key);
                    csvLoggedChunkTier_.erase(key);
                    changed = true;
                }
            } else {
                rec.recompute();
                chunks_[key] = std::move(rec);
                if (layerChanged) changed = true;
            }
        }
        evictIfOverCapacity(settings.maxChunksRemembered,
                            ClampBaseFinderMinSpawnDist(settings.minSpawnDist));
        return changed;
    }

    // Stores detected tunnel block count and bounds for one chunk while
    // preserving block-entity and entity layers. Returns true if persistent data changed.
    bool upsertChunkTunnels(int cx, int cz,
                            int tunnelCount,
                            double centerWX, double centerWY, double centerWZ,
                            const BaseBounds3i& bounds,
                            unsigned int nowMs,
                            const BaseFinderSettings& settings) {
        const uint64_t key = BaseChunkKey(cx, cz);
        std::unordered_map<uint64_t, BaseChunkRecord>::iterator existing = chunks_.find(key);
        if (tunnelCount < 8) {
            if (existing == chunks_.end()) return false;
            const bool hadTunnel = existing->second.tunnelBlocks > 0;
            existing->second.tunnelBlocks = 0;
            existing->second.tunnelSumWX = existing->second.tunnelSumWY =
                existing->second.tunnelSumWZ = existing->second.tunnelSumW = 0.0;
            existing->second.tunnelBounds = BaseBounds3i();
            if (!existing->second.hasAnyLayerData()) {
                chunks_.erase(existing);
                alertedChunkTier_.erase(key);
                csvLoggedChunkTier_.erase(key);
                return true;
            }
            existing->second.recompute();
            return hadTunnel;
        }
        const bool hadChunk = (existing != chunks_.end());
        BaseChunkRecord rec = hadChunk ? existing->second : BaseChunkRecord();
        if (!hadChunk) rec.firstSeenMs = nowMs;
        const bool changed = !hadChunk ||
                             rec.tunnelBlocks != tunnelCount ||
                             rec.tunnelBounds != bounds;
        rec.cx = cx;
        rec.cz = cz;
        rec.lastSeenMs = nowMs;
        rec.tunnelBlocks = tunnelCount;
        rec.tunnelSumW = 2.0;
        rec.tunnelSumWX = centerWX * 2.0;
        rec.tunnelSumWY = centerWY * 2.0;
        rec.tunnelSumWZ = centerWZ * 2.0;
        rec.tunnelBounds = bounds;
        rec.recompute();
        chunks_[key] = std::move(rec);
        evictIfOverCapacity(settings.maxChunksRemembered,
                            ClampBaseFinderMinSpawnDist(settings.minSpawnDist));
        return changed;
    }

    bool hasChunk(uint64_t key) const {
        return chunks_.find(key) != chunks_.end();
    }

    // Stores section-scan / amethyst-heat / light-anomaly signal counts for one chunk
    // without touching block-entity, entity, or tunnel layers.
    bool upsertChunkSignals(int cx, int cz,
                            const BaseCounts& sigCounts,
                            double centerWX, double centerWY, double centerWZ,
                            const BaseBounds3i& bounds,
                            unsigned int nowMs,
                            const BaseFinderSettings& settings) {
        const uint64_t key = BaseChunkKey(cx, cz);
        std::unordered_map<uint64_t, BaseChunkRecord>::iterator existing = chunks_.find(key);
        if (!sigCounts.hasExtendedSignal()) {
            if (existing == chunks_.end()) return false;
            const bool hadSig = existing->second.signalCounts.hasExtendedSignal();
            existing->second.signalCounts = BaseCounts();
            existing->second.signalSumWX = existing->second.signalSumWY =
                existing->second.signalSumWZ = existing->second.signalSumW = 0.0;
            existing->second.signalBounds = BaseBounds3i();
            if (!existing->second.hasAnyLayerData()) {
                chunks_.erase(existing);
                alertedChunkTier_.erase(key);
                csvLoggedChunkTier_.erase(key);
                return true;
            }
            existing->second.recompute();
            return hadSig;
        }
        const bool hadChunk = (existing != chunks_.end());
        BaseChunkRecord rec = hadChunk ? existing->second : BaseChunkRecord();
        if (!hadChunk) rec.firstSeenMs = nowMs;
        const bool changed = !hadChunk ||
                             rec.signalCounts != sigCounts ||
                             rec.signalBounds != bounds;
        rec.cx = cx;
        rec.cz = cz;
        rec.lastSeenMs = nowMs;
        rec.signalCounts = sigCounts;
        const double w = static_cast<double>((std::max)(1, sigCounts.rawScore()));
        rec.signalSumW = w;
        rec.signalSumWX = centerWX * w;
        rec.signalSumWY = centerWY * w;
        rec.signalSumWZ = centerWZ * w;
        rec.signalBounds = bounds;
        rec.recompute();
        chunks_[key] = std::move(rec);
        evictIfOverCapacity(settings.maxChunksRemembered,
                            ClampBaseFinderMinSpawnDist(settings.minSpawnDist));
        return changed;
    }

    std::vector<BaseChunkRecord> exportRecords() const {
        std::vector<BaseChunkRecord> out;
        out.reserve(chunks_.size());
        for (std::unordered_map<uint64_t, BaseChunkRecord>::const_iterator it = chunks_.begin();
             it != chunks_.end(); ++it) {
            out.push_back(it->second);
        }
        return out;
    }

    // Restores persisted chunk records without firing duplicate alerts or CSV rows.
    // When merge is true, keeps any live-scanned chunk already present in memory.
    void importRecords(const std::vector<BaseChunkRecord>& records,
                       const BaseFinderSettings& settings,
                       double playerX, double playerY, double playerZ,
                       bool merge = false) {
        if (!merge) {
            chunks_.clear();
            sites_.clear();
            siteMemberKeys_.clear();
            alertedChunkTier_.clear();
            csvLoggedChunkTier_.clear();
        }
        for (size_t i = 0; i < records.size(); ++i) {
            BaseChunkRecord rec = records[i];
            rec.recompute();
            if (!rec.hasAnyLayerData()) continue;
            const uint64_t key = BaseChunkKey(rec.cx, rec.cz);
            if (merge && chunks_.find(key) != chunks_.end()) continue;
            chunks_[key] = std::move(rec);
        }
        evictIfOverCapacity(settings.maxChunksRemembered,
                            ClampBaseFinderMinSpawnDist(settings.minSpawnDist));
        rebuildSites(settings, playerX, playerY, playerZ, nullptr);
        for (size_t i = 0; i < sites_.size(); ++i) {
            const uint8_t tierVal = static_cast<uint8_t>(sites_[i].tier);
            std::unordered_map<uint64_t, std::vector<uint64_t> >::const_iterator mit =
                siteMemberKeys_.find(sites_[i].id);
            if (mit == siteMemberKeys_.end()) continue;
            for (size_t k = 0; k < mit->second.size(); ++k) {
                uint8_t& recorded = csvLoggedChunkTier_[mit->second[k]];
                if (tierVal > recorded) recorded = tierVal;
            }
        }
    }

    void rebuildSites(const BaseFinderSettings& settings,
                      double playerX, double playerY, double playerZ,
                      std::vector<BaseFinderAlert>* outAlerts) {
        if (outAlerts) outAlerts->clear();
        const int minScore = ClampBaseFinderMinScore(settings.minScore);
        const int minSpawn = ClampBaseFinderMinSpawnDist(settings.minSpawnDist);

        std::vector<const BaseChunkRecord*> active;
        active.reserve(chunks_.size());
        for (std::unordered_map<uint64_t, BaseChunkRecord>::const_iterator it = chunks_.begin();
             it != chunks_.end(); ++it) {
            const BaseChunkRecord& rec = it->second;
            if (!rec.counts.hasSignal()) continue;
            if (settings.ignoreNatural && rec.naturalCandidate) continue;
            if (minSpawn > 0) {
                const double midX = static_cast<double>(rec.cx) * 16.0 + 8.0;
                const double midZ = static_cast<double>(rec.cz) * 16.0 + 8.0;
                if (std::hypot(midX, midZ) < static_cast<double>(minSpawn)) continue;
            }
            active.push_back(&rec);
        }

        std::vector<BaseSite> nextSites;
        std::vector<std::pair<uint64_t, std::vector<uint64_t> > > nextMemberKeys;
        if (!active.empty()) {
            // Sort deterministically so bounded cluster splits never depend on hash order.
            std::sort(active.begin(), active.end(),
                      [](const BaseChunkRecord* a, const BaseChunkRecord* b) {
                          if (a->cx != b->cx) return a->cx < b->cx;
                          return a->cz < b->cz;
                      });
            const size_t n = active.size();
            std::vector<size_t> parent(n);
            std::vector<int> compMinCx(n), compMaxCx(n), compMinCz(n), compMaxCz(n);
            for (size_t i = 0; i < n; ++i) {
                parent[i] = i;
                compMinCx[i] = compMaxCx[i] = active[i]->cx;
                compMinCz[i] = compMaxCz[i] = active[i]->cz;
            }

            auto findRoot = [&parent](size_t x) -> size_t {
                while (parent[x] != x) {
                    parent[x] = parent[parent[x]];
                    x = parent[x];
                }
                return x;
            };

            for (size_t i = 0; i < n; ++i) {
                for (size_t j = i + 1; j < n; ++j) {
                    const int dx = active[i]->cx - active[j]->cx;
                    const int dz = active[i]->cz - active[j]->cz;
                    if (dx >= -2 && dx <= 2 && dz >= -2 && dz <= 2) {
                        const size_t ri = findRoot(i);
                        const size_t rj = findRoot(j);
                        if (ri == rj) continue;
                        const int uMinCx = (std::min)(compMinCx[ri], compMinCx[rj]);
                        const int uMaxCx = (std::max)(compMaxCx[ri], compMaxCx[rj]);
                        const int uMinCz = (std::min)(compMinCz[ri], compMinCz[rj]);
                        const int uMaxCz = (std::max)(compMaxCz[ri], compMaxCz[rj]);
                        if (uMaxCx - uMinCx >= kMaxClusterSpanChunks ||
                            uMaxCz - uMinCz >= kMaxClusterSpanChunks) {
                            continue;
                        }
                        parent[rj] = ri;
                        compMinCx[ri] = uMinCx;
                        compMaxCx[ri] = uMaxCx;
                        compMinCz[ri] = uMinCz;
                        compMaxCz[ri] = uMaxCz;
                    }
                }
            }

            std::map<size_t, std::vector<size_t> > groups;
            for (size_t i = 0; i < n; ++i) {
                groups[findRoot(i)].push_back(i);
            }

            for (std::map<size_t, std::vector<size_t> >::const_iterator git = groups.begin();
                 git != groups.end(); ++git) {
                const std::vector<size_t>& idxs = git->second;
                BaseSite site;
                int bestCx = active[idxs[0]]->cx;
                int bestCz = active[idxs[0]]->cz;
                double sumWX = 0.0, sumWY = 0.0, sumWZ = 0.0, sumW = 0.0;
                bool firstBounds = true;
                bool firstChunk = true;
                bool anyAlerted = false;
                uint8_t maxPrevTier = 0;
                std::vector<BaseObservation> mergedHighlights;
                std::vector<uint64_t> memberKeys;
                memberKeys.reserve(idxs.size());

                for (size_t k = 0; k < idxs.size(); ++k) {
                    const BaseChunkRecord& c = *active[idxs[k]];
                    const uint64_t ckey = BaseChunkKey(c.cx, c.cz);
                    memberKeys.push_back(ckey);
                    if (c.cx < bestCx || (c.cx == bestCx && c.cz < bestCz)) {
                        bestCx = c.cx;
                        bestCz = c.cz;
                    }

                    site.counts.merge(c.counts);
                    sumWX += c.sumWX;
                    sumWY += c.sumWY;
                    sumWZ += c.sumWZ;
                    sumW += c.sumW;

                    if (firstChunk) {
                        site.minCx = site.maxCx = c.cx;
                        site.minCz = site.maxCz = c.cz;
                        site.firstSeenMs = c.firstSeenMs;
                        site.lastSeenMs = c.lastSeenMs;
                        firstChunk = false;
                    } else {
                        if (c.cx < site.minCx) site.minCx = c.cx;
                        if (c.cx > site.maxCx) site.maxCx = c.cx;
                        if (c.cz < site.minCz) site.minCz = c.cz;
                        if (c.cz > site.maxCz) site.maxCz = c.cz;
                        if (c.firstSeenMs < site.firstSeenMs) site.firstSeenMs = c.firstSeenMs;
                        if (c.lastSeenMs > site.lastSeenMs) site.lastSeenMs = c.lastSeenMs;
                    }

                    if (c.hasBounds) {
                        if (firstBounds) {
                            site.minX = c.minX; site.maxX = c.maxX;
                            site.minY = c.minY; site.maxY = c.maxY;
                            site.minZ = c.minZ; site.maxZ = c.maxZ;
                            firstBounds = false;
                        } else {
                            if (c.minX < site.minX) site.minX = c.minX;
                            if (c.maxX > site.maxX) site.maxX = c.maxX;
                            if (c.minY < site.minY) site.minY = c.minY;
                            if (c.maxY > site.maxY) site.maxY = c.maxY;
                            if (c.minZ < site.minZ) site.minZ = c.minZ;
                            if (c.maxZ > site.maxZ) site.maxZ = c.maxZ;
                        }
                    }

                    std::unordered_map<uint64_t, uint8_t>::const_iterator ait =
                        alertedChunkTier_.find(ckey);
                    if (ait != alertedChunkTier_.end()) {
                        anyAlerted = true;
                        if (ait->second > maxPrevTier) maxPrevTier = ait->second;
                    }

                    mergedHighlights.insert(
                        mergedHighlights.end(), c.highlights.begin(), c.highlights.end());
                    ++site.chunkCount;
                }

                if (sumW <= 0.0) continue;
                site.id = BaseChunkKey(bestCx, bestCz);
                site.centerX = sumWX / sumW;
                site.centerY = sumWY / sumW;
                site.centerZ = sumWZ / sumW;
                site.score = ComputeBaseSiteScore(site.counts, site.centerY);
                if (site.score < minScore) continue;

                site.tier = ComputeBaseTier(site.score, site.counts);
                const double dx = site.centerX - playerX;
                const double dy = site.centerY - playerY;
                const double dz = site.centerZ - playerZ;
                const double dist = std::sqrt(dx * dx + dy * dy + dz * dz);
                site.dist = std::isfinite(dist) ? dist : 0.0;

                std::sort(mergedHighlights.begin(), mergedHighlights.end(),
                          [](const BaseObservation& a, const BaseObservation& b) {
                              const int wa = BaseBlockWeight(a.kind);
                              const int wb = BaseBlockWeight(b.kind);
                              if (wa != wb) return wa > wb;
                              if (a.y != b.y) return a.y < b.y;
                              if (a.x != b.x) return a.x < b.x;
                              return a.z < b.z;
                          });
                if (mergedHighlights.size() > kMaxHighlightsPerSite) {
                    mergedHighlights.resize(kMaxHighlightsPerSite);
                }
                site.highlights = std::move(mergedHighlights);

                const uint8_t tierVal = static_cast<uint8_t>(site.tier);
                if (!anyAlerted || tierVal > maxPrevTier) {
                    if (outAlerts) {
                        BaseFinderAlert alert;
                        alert.siteId = site.id;
                        alert.x = static_cast<int>(std::floor(site.centerX));
                        alert.y = static_cast<int>(std::floor(site.centerY));
                        alert.z = static_cast<int>(std::floor(site.centerZ));
                        alert.score = site.score;
                        alert.totalCount = site.counts.totalStorage() + site.counts.totalEntities();
                        alert.tier = site.tier;
                        alert.upgraded = anyAlerted;
                        alert.summary = FormatBaseAlertMessage(site, site.dist);
                        outAlerts->push_back(alert);
                    }
                    for (size_t k = 0; k < memberKeys.size(); ++k) {
                        uint8_t& recorded = alertedChunkTier_[memberKeys[k]];
                        if (tierVal > recorded) recorded = tierVal;
                    }
                } else {
                    for (size_t k = 0; k < memberKeys.size(); ++k) {
                        if (alertedChunkTier_.find(memberKeys[k]) == alertedChunkTier_.end()) {
                            alertedChunkTier_[memberKeys[k]] = maxPrevTier;
                        }
                    }
                }

                nextMemberKeys.push_back(std::make_pair(site.id, std::move(memberKeys)));
                nextSites.push_back(std::move(site));
            }
        }

        std::sort(nextSites.begin(), nextSites.end(),
                  [](const BaseSite& a, const BaseSite& b) {
                      if (a.dist != b.dist) return a.dist < b.dist;
                      return a.score > b.score;
                  });
        sites_.swap(nextSites);
        siteMemberKeys_.clear();
        for (size_t i = 0; i < nextMemberKeys.size(); ++i) {
            siteMemberKeys_[nextMemberKeys[i].first] = std::move(nextMemberKeys[i].second);
        }
    }

    // Collects sites not yet CSV-logged at their current tier (deduped per member chunk).
    // Call markCsvSiteLogged() only after AppendBaseFinderCsvRow() returns true.
    void collectPendingCsvSites(std::vector<PendingCsvSite>& outSites) const {
        outSites.clear();
        for (size_t i = 0; i < sites_.size(); ++i) {
            const BaseSite& s = sites_[i];
            std::unordered_map<uint64_t, std::vector<uint64_t> >::const_iterator mit =
                siteMemberKeys_.find(s.id);
            if (mit == siteMemberKeys_.end() || mit->second.empty()) continue;

            bool anyLogged = false;
            uint8_t maxPrevTier = 0;
            for (size_t k = 0; k < mit->second.size(); ++k) {
                std::unordered_map<uint64_t, uint8_t>::const_iterator it =
                    csvLoggedChunkTier_.find(mit->second[k]);
                if (it != csvLoggedChunkTier_.end()) {
                    anyLogged = true;
                    if (it->second > maxPrevTier) maxPrevTier = it->second;
                }
            }
            const uint8_t tierVal = static_cast<uint8_t>(s.tier);
            if (!anyLogged || tierVal > maxPrevTier) {
                PendingCsvSite item;
                item.site = s;
                item.chunkKeys = mit->second;
                outSites.push_back(std::move(item));
            }
        }
    }

    void markCsvSiteLogged(const PendingCsvSite& item) {
        const uint8_t tierVal = static_cast<uint8_t>(item.site.tier);
        for (size_t k = 0; k < item.chunkKeys.size(); ++k) {
            uint8_t& recorded = csvLoggedChunkTier_[item.chunkKeys[k]];
            if (tierVal > recorded) recorded = tierVal;
        }
    }

    std::vector<BaseSite> snapshotSites(double camX, double camY, double camZ) const {
        std::vector<BaseSite> out = sites_;
        for (size_t i = 0; i < out.size(); ++i) {
            const double dx = out[i].centerX - camX;
            const double dy = out[i].centerY - camY;
            const double dz = out[i].centerZ - camZ;
            const double d = std::sqrt(dx * dx + dy * dy + dz * dz);
            out[i].dist = std::isfinite(d) ? d : 0.0;
        }
        std::sort(out.begin(), out.end(),
                  [](const BaseSite& a, const BaseSite& b) {
                      if (a.dist != b.dist) return a.dist < b.dist;
                      return a.score > b.score;
                  });
        return out;
    }

    int activeSiteCount() const {
        return static_cast<int>(sites_.size());
    }

    size_t rememberedChunkCount() const {
        return chunks_.size();
    }

    bool hasAnyState() const {
        return !chunks_.empty() ||
               !sites_.empty() ||
               !lastScannedMs_.empty() ||
               !alertedChunkTier_.empty() ||
               !csvLoggedChunkTier_.empty();
    }

private:
    void evictIfOverCapacity(size_t maxChunks, int minSpawnDist) {
        if (maxChunks == 0) maxChunks = 64;
        const double minSpawnD = static_cast<double>(minSpawnDist);
        while (chunks_.size() > maxChunks) {
            std::unordered_map<uint64_t, BaseChunkRecord>::iterator victim = chunks_.end();
            for (std::unordered_map<uint64_t, BaseChunkRecord>::iterator it = chunks_.begin();
                 it != chunks_.end(); ++it) {
                if (victim == chunks_.end()) {
                    victim = it;
                    continue;
                }
                const BaseChunkRecord& a = it->second;
                const BaseChunkRecord& b = victim->second;
                const bool aInSpawn = minSpawnDist > 0 &&
                    std::hypot(static_cast<double>(a.cx) * 16.0 + 8.0,
                               static_cast<double>(a.cz) * 16.0 + 8.0) < minSpawnD;
                const bool bInSpawn = minSpawnDist > 0 &&
                    std::hypot(static_cast<double>(b.cx) * 16.0 + 8.0,
                               static_cast<double>(b.cz) * 16.0 + 8.0) < minSpawnD;
                // Evict spawn-filtered chunks first, then natural-flagged,
                // then lowest score, then oldest lastSeenMs.
                if (aInSpawn != bInSpawn) {
                    if (aInSpawn) victim = it;
                } else if (a.naturalCandidate != b.naturalCandidate) {
                    if (a.naturalCandidate) victim = it;
                } else if (a.score != b.score) {
                    if (a.score < b.score) victim = it;
                } else if (static_cast<int>(a.lastSeenMs - b.lastSeenMs) < 0) {
                    victim = it;
                }
            }
            if (victim == chunks_.end()) break;
            alertedChunkTier_.erase(victim->first);
            csvLoggedChunkTier_.erase(victim->first);
            chunks_.erase(victim);
        }
    }

    std::unordered_map<uint64_t, BaseChunkRecord> chunks_;
    std::vector<BaseSite> sites_;
    std::unordered_map<uint64_t, std::vector<uint64_t> > siteMemberKeys_;
    std::unordered_map<uint64_t, unsigned int> lastScannedMs_;
    std::unordered_map<uint64_t, uint8_t> alertedChunkTier_;
    std::unordered_map<uint64_t, uint8_t> csvLoggedChunkTier_;
};

} // namespace lc
