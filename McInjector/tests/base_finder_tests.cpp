// Unit tests for lc::BaseFinderTracker and Base Finder classification/filtering helpers.
// Compiled by McInjector/run_tests.bat and directly via g++ -std=c++11 on Linux.

#include "base_finder_common.h"
#include "base_finder_extras.h"
#include "base_finder_signals.h"

#include <cassert>
#include <cmath>
#include <cstdio>
#include <fstream>
#include <iostream>
#include <string>
#include <vector>

using namespace lc;

static BaseObservation MakeObs(int x, int y, int z, BaseBlockKind kind, bool naturalSupport = false) {
    BaseObservation o;
    o.x = x;
    o.y = y;
    o.z = z;
    o.kind = kind;
    o.naturalSupport = naturalSupport;
    return o;
}

static void TestClassification() {
    assert(ClassifyBaseBlockId("minecraft:chest") == BaseBlockKind::Chest);
    assert(ClassifyBaseBlockId("tile.chest") == BaseBlockKind::Chest);
    assert(ClassifyBaseBlockId("tile.chestTrap") == BaseBlockKind::TrappedChest);
    assert(ClassifyBaseBlockId("block.minecraft.trapped_chest") == BaseBlockKind::TrappedChest);
    assert(ClassifyBaseBlockId("tile.enderChest") == BaseBlockKind::EnderChest);
    assert(ClassifyBaseBlockId("block.minecraft.light_blue_shulker_box") == BaseBlockKind::ShulkerBox);
    assert(ClassifyBaseBlockId("minecraft:shulker_box") == BaseBlockKind::ShulkerBox);
    assert(ClassifyBaseBlockId("minecraft:barrel") == BaseBlockKind::Barrel);
    assert(ClassifyBaseBlockId("minecraft:blast_furnace") == BaseBlockKind::Furnace);
    assert(ClassifyBaseBlockId("minecraft:smoker") == BaseBlockKind::Furnace);
    assert(ClassifyBaseBlockId("minecraft:lit_furnace") == BaseBlockKind::Furnace);
    assert(ClassifyBaseBlockId("minecraft:hopper") == BaseBlockKind::Hopper);
    assert(ClassifyBaseBlockId("minecraft:crafter") == BaseBlockKind::DispenserDropper);
    assert(ClassifyBaseBlockId("tile.brewingStand") == BaseBlockKind::BrewingStand);
    assert(ClassifyBaseBlockId("minecraft:beacon") == BaseBlockKind::Beacon);
    assert(ClassifyBaseBlockId("tile.enchantmentTable") == BaseBlockKind::EnchantingTable);
    assert(ClassifyBaseBlockId("block.minecraft.red_bed") == BaseBlockKind::Bed);
    assert(ClassifyBaseBlockId("tile.bed") == BaseBlockKind::Bed);
    assert(ClassifyBaseBlockId("tile.mobSpawner") == BaseBlockKind::Spawner);
    assert(ClassifyBaseBlockId("minecraft:trial_spawner") == BaseBlockKind::TrialSpawner);
    assert(ClassifyBaseBlockId("minecraft:vault") == BaseBlockKind::Vault);

    // Non-base tokens must not false-match.
    assert(ClassifyBaseBlockId("minecraft:bedrock") == BaseBlockKind::None);
    assert(ClassifyBaseBlockId("minecraft:diamond_chestplate") == BaseBlockKind::None);
    assert(ClassifyBaseBlockId("minecraft:stone") == BaseBlockKind::None);

    // Class-name ordering checks: specific subclasses before general substrings.
    assert(ClassifyBaseBlockEntityClassName("net.minecraft.world.level.block.entity.TrappedChestBlockEntity") == BaseBlockKind::TrappedChest);
    assert(ClassifyBaseBlockEntityClassName("net.minecraft.world.level.block.entity.EnderChestBlockEntity") == BaseBlockKind::EnderChest);
    assert(ClassifyBaseBlockEntityClassName("net.minecraft.world.level.block.entity.ChestBlockEntity") == BaseBlockKind::Chest);
    assert(ClassifyBaseBlockEntityClassName("net.minecraft.world.level.block.entity.TrialSpawnerBlockEntity") == BaseBlockKind::TrialSpawner);
    assert(ClassifyBaseBlockEntityClassName("net.minecraft.world.level.block.entity.SpawnerBlockEntity") == BaseBlockKind::Spawner);
    assert(ClassifyBaseBlockEntityClassName("net.minecraft.world.level.block.entity.VaultBlockEntity") == BaseBlockKind::Vault);
    assert(ClassifyBaseBlockEntityClassName("net.minecraft.world.level.block.entity.ShulkerBoxBlockEntity") == BaseBlockKind::ShulkerBox);
    assert(ClassifyBaseBlockEntityClassName("net.minecraft.tileentity.TileEntityHopper") == BaseBlockKind::Hopper);
    assert(ClassifyBaseBlockEntityClassName("net.minecraft.world.level.block.entity.SignBlockEntity") == BaseBlockKind::None);
    assert(ClassifyBaseBlockEntityClassName("com.example.vault.CustomBlockEntity") == BaseBlockKind::None);
    assert(ClassifyBaseBlockEntityClassName("com.example.Vault") == BaseBlockKind::Vault);

    assert(IsNaturalSupportBlockId("minecraft:oxidized_copper"));
    assert(IsNaturalSupportBlockId("minecraft:tuff_bricks"));
    assert(IsNaturalSupportBlockId("minecraft:waxed_copper_bulb"));
    assert(!IsNaturalSupportBlockId("minecraft:cobblestone"));
    assert(!IsNaturalSupportBlockId("minecraft:oak_planks"));
}

static void TestChunkKeysAndOffsets() {
    const int coords[][2] = { {0, 0}, {-1, -1}, {-512, 1024}, {12345, -67890} };
    for (size_t i = 0; i < sizeof(coords) / sizeof(coords[0]); ++i) {
        const uint64_t k = BaseChunkKey(coords[i][0], coords[i][1]);
        assert(BaseChunkKeyX(k) == coords[i][0]);
        assert(BaseChunkKeyZ(k) == coords[i][1]);
    }
    std::vector<std::pair<int, int> > offsets;
    BuildBaseFinderChunkOffsets(1, offsets); // clamps to 2
    assert(offsets.size() == 25);
    assert(offsets[0].first == 0 && offsets[0].second == 0);
}

static void TestNaturalSuppressionAndLiveToggle() {
    BaseFinderTracker tracker;
    BaseFinderSettings s;
    s.minScore = 2;
    s.ignoreNatural = true;

    // Classic dungeon: spawner + 2 chests -> suppressed when ignoreNatural=true.
    std::vector<BaseObservation> dungeon;
    dungeon.push_back(MakeObs(10, 20, 10, BaseBlockKind::Spawner));
    dungeon.push_back(MakeObs(11, 20, 10, BaseBlockKind::Chest));
    dungeon.push_back(MakeObs(12, 20, 10, BaseBlockKind::Chest));
    tracker.upsertChunk(0, 0, dungeon, 100, s);

    std::vector<BaseFinderAlert> alerts;
    tracker.rebuildSites(s, 0, 20, 0, &alerts);
    assert(tracker.activeSiteCount() == 0);
    assert(alerts.empty());

    // Flipping ignoreNatural off immediately surfaces the chunk without rescanning.
    s.ignoreNatural = false;
    tracker.rebuildSites(s, 0, 20, 0, &alerts);
    assert(tracker.activeSiteCount() == 1);
    assert(alerts.size() == 1);

    // Trial chamber with oxidized copper support -> suppressed, unless shulker is added.
    s.ignoreNatural = true;
    std::vector<BaseObservation> trial;
    trial.push_back(MakeObs(100, 10, 100, BaseBlockKind::Barrel, true));
    trial.push_back(MakeObs(101, 10, 100, BaseBlockKind::Barrel, true));
    trial.push_back(MakeObs(102, 10, 100, BaseBlockKind::DispenserDropper, true));
    trial.push_back(MakeObs(103, 10, 100, BaseBlockKind::Hopper, true));
    assert(BaseObservationShouldProbeSupport(trial, true));
    tracker.upsertChunk(6, 6, trial, 200, s);
    tracker.rebuildSites(s, 100, 10, 100, &alerts);
    assert(tracker.activeSiteCount() == 0);

    // Player conquers the trial chamber and drops a shulker box -> MUST be detected.
    trial.push_back(MakeObs(104, 10, 100, BaseBlockKind::ShulkerBox, true));
    assert(!BaseObservationShouldProbeSupport(trial, true));
    tracker.upsertChunk(6, 6, trial, 300, s);
    tracker.rebuildSites(s, 100, 10, 100, &alerts);
    assert(tracker.activeSiteCount() == 1);
    assert(tracker.snapshotSites(100, 10, 100)[0].tier == BaseTier::High);
    // Player storage hall on tuff bricks / oxidized copper must NOT be suppressed.
    std::vector<BaseObservation> copperHall;
    for (int i = 0; i < 8; ++i) {
        copperHall.push_back(MakeObs(200 + i, 40, 200, BaseBlockKind::Chest, true));
    }
    copperHall.push_back(MakeObs(209, 40, 200, BaseBlockKind::Furnace, true));
    assert(!BaseObservationShouldProbeSupport(copperHall, true));
    tracker.upsertChunk(12, 12, copperHall, 350, s);
    tracker.rebuildSites(s, 200, 40, 200, &alerts);
    assert(tracker.activeSiteCount() == 2);

    // Conquered trial chamber with 1 leftover trial spawner + 2 furnaces + bed -> NOT suppressed.
    std::vector<BaseObservation> conquered;
    conquered.push_back(MakeObs(300, 10, 300, BaseBlockKind::TrialSpawner));
    conquered.push_back(MakeObs(301, 10, 300, BaseBlockKind::Bed));
    conquered.push_back(MakeObs(302, 10, 300, BaseBlockKind::Furnace));
    conquered.push_back(MakeObs(303, 10, 300, BaseBlockKind::Furnace));
    conquered.push_back(MakeObs(304, 10, 300, BaseBlockKind::Chest));
    tracker.upsertChunk(18, 18, conquered, 360, s);
    tracker.rebuildSites(s, 300, 10, 300, &alerts);
    assert(tracker.activeSiteCount() == 3);

    // Unconquered trial chamber with trial spawner + barrels/dispensers -> suppressed.
    std::vector<BaseObservation> rawTrial;
    rawTrial.push_back(MakeObs(400, 10, 400, BaseBlockKind::TrialSpawner));
    rawTrial.push_back(MakeObs(401, 10, 400, BaseBlockKind::Barrel, true));
    rawTrial.push_back(MakeObs(402, 10, 400, BaseBlockKind::DispenserDropper, true));
    tracker.upsertChunk(25, 25, rawTrial, 370, s);
    tracker.rebuildSites(s, 400, 10, 400, &alerts);
    assert(tracker.activeSiteCount() == 3);
}

static void TestClusteringAlertsAndRemoval() {
    BaseFinderTracker tracker;
    BaseFinderSettings s;
    s.minScore = 6;
    s.ignoreNatural = true;

    // Two adjacent chunks each below threshold individually (3 + 3 = 6),
    // plus variety/underground bonuses -> merges into a single site!
    std::vector<BaseObservation> c1;
    c1.push_back(MakeObs(4, 30, 4, BaseBlockKind::Chest));
    c1.push_back(MakeObs(5, 30, 4, BaseBlockKind::Chest));
    c1.push_back(MakeObs(6, 30, 4, BaseBlockKind::Furnace));
    std::vector<BaseObservation> c2;
    c2.push_back(MakeObs(36, 30, 4, BaseBlockKind::Barrel)); // chunk x=2, dx=2 from chunk x=0
    c2.push_back(MakeObs(37, 30, 4, BaseBlockKind::Hopper));

    tracker.upsertChunk(0, 0, c1, 1000, s);
    tracker.upsertChunk(2, 0, c2, 1000, s);

    std::vector<BaseFinderAlert> alerts;
    tracker.rebuildSites(s, 0, 30, 0, &alerts);
    assert(tracker.activeSiteCount() == 1);
    assert(alerts.size() == 1);
    assert(!alerts[0].upgraded);

    std::vector<BaseSite> sites = tracker.snapshotSites(0, 30, 0);
    assert(sites[0].chunkCount == 2);
    assert(sites[0].score >= 11); // raw 6 + variety 3 + underground 2 = 11 -> Medium
    assert(sites[0].tier == BaseTier::Medium);

    // Refreshing the same site does NOT emit duplicate alerts.
    tracker.rebuildSites(s, 0, 30, 0, &alerts);
    assert(alerts.empty());

    // Upgrading the site with a beacon triggers exactly one upgrade alert to Mega.
    c2.push_back(MakeObs(38, 30, 4, BaseBlockKind::Beacon));
    tracker.upsertChunk(2, 0, c2, 2000, s);
    tracker.rebuildSites(s, 0, 30, 0, &alerts);
    assert(alerts.size() == 1);
    assert(alerts[0].upgraded);
    assert(alerts[0].tier == BaseTier::Mega);

    // Removing both chunks clears the site and alert memory so rebuilding re-alerts.
    tracker.removeEmptyInRangeChunk(0, 0, 3000);
    tracker.removeEmptyInRangeChunk(2, 0, 3000);
    tracker.rebuildSites(s, 0, 30, 0, &alerts);
    assert(tracker.activeSiteCount() == 0);

    tracker.upsertChunk(0, 0, c2, 4000, s);
    tracker.rebuildSites(s, 0, 30, 0, &alerts);
    assert(tracker.activeSiteCount() == 1);
    assert(alerts.size() == 1);
    assert(!alerts[0].upgraded);
    assert(alerts[0].summary.find(", 30, ") != std::string::npos);

    // Chained chunks spaced 2 apart must split cleanly once span hits kMaxClusterSpanChunks (6).
    BaseFinderTracker chain;
    BaseFinderSettings cs;
    cs.minScore = 2;
    for (int cx = 0; cx <= 18; cx += 2) {
        std::vector<BaseObservation> chunk;
        chunk.push_back(MakeObs(cx * 16 + 4, 20, 4, BaseBlockKind::Chest));
        chunk.push_back(MakeObs(cx * 16 + 5, 20, 4, BaseBlockKind::Chest));
        chain.upsertChunk(cx, 0, chunk, 1000, cs);
    }
    chain.rebuildSites(cs, 0, 20, 0, nullptr);
    std::vector<BaseSite> chainSites = chain.snapshotSites(0, 20, 0);
    assert(chainSites.size() >= 2);
    for (size_t i = 0; i < chainSites.size(); ++i) {
        assert(chainSites[i].maxCx - chainSites[i].minCx < BaseFinderTracker::kMaxClusterSpanChunks);
        assert(chainSites[i].maxCz - chainSites[i].minCz < BaseFinderTracker::kMaxClusterSpanChunks);
    }
}

static void TestSpawnFilterPersistenceAndEviction() {
    BaseFinderTracker tracker;
    BaseFinderSettings s;
    s.minScore = 6;
    s.minSpawnDist = 1000;
    s.maxChunksRemembered = 3;

    // Near spawn -> ignored.
    std::vector<BaseObservation> nearSpawn;
    nearSpawn.push_back(MakeObs(16, 64, 16, BaseBlockKind::Beacon));
    tracker.upsertChunk(1, 1, nearSpawn, 100, s);
    tracker.rebuildSites(s, 0, 64, 0, nullptr);
    assert(tracker.activeSiteCount() == 0);

    // Fill 4 far chunks with capacity 3: lowest score chunk must be evicted.
    std::vector<BaseObservation> small;
    small.push_back(MakeObs(2000, 64, 0, BaseBlockKind::Chest)); // score 1
    std::vector<BaseObservation> mega;
    mega.push_back(MakeObs(2200, 64, 0, BaseBlockKind::Beacon)); // score 8
    std::vector<BaseObservation> med1;
    med1.push_back(MakeObs(2400, 64, 0, BaseBlockKind::ShulkerBox)); // score 6
    std::vector<BaseObservation> med2;
    med2.push_back(MakeObs(2600, 64, 0, BaseBlockKind::ShulkerBox)); // score 6

    tracker.upsertChunk(125, 0, small, 100, s);
    tracker.upsertChunk(137, 0, mega, 200, s);
    tracker.upsertChunk(150, 0, med1, 300, s);
    tracker.upsertChunk(162, 0, med2, 400, s);
    assert(tracker.rememberedChunkCount() == 3);
    tracker.rebuildSites(s, 0, 64, 0, nullptr);
    assert(tracker.activeSiteCount() == 3);

    // Pending CSV logging does not mark logged until markCsvSiteLogged() is called,
    // and deduplicates per member chunk across merges.
    std::vector<PendingCsvSite> pending;
    tracker.collectPendingCsvSites(pending);
    assert(pending.size() == 3);
    // Simulate I/O failure on first item: next collect must still include it.
    for (size_t i = 1; i < pending.size(); ++i) {
        tracker.markCsvSiteLogged(pending[i]);
    }
    tracker.collectPendingCsvSites(pending);
    assert(pending.size() == 1);
    tracker.markCsvSiteLogged(pending[0]);
    tracker.collectPendingCsvSites(pending);
    assert(pending.empty());

    // Raising minSpawnDist hides sites non-destructively; lowering brings them back.
    s.minSpawnDist = 5000;
    tracker.upsertChunk(137, 0, mega, 500, s);
    tracker.rebuildSites(s, 0, 64, 0, nullptr);
    assert(tracker.activeSiteCount() == 0);
    s.minSpawnDist = 1000;
    tracker.rebuildSites(s, 0, 64, 0, nullptr);
    assert(tracker.activeSiteCount() == 3);

    // Remembered chunk persists far from the player.
    std::vector<BaseSite> farSites = tracker.snapshotSites(50000, 64, 50000);
    assert(farSites.size() == 3);
    assert(farSites[0].dist > 40000.0);

    // NaN player position must never produce NaN site distance.
    std::vector<BaseFinderAlert> nanAlerts;
    const double nanVal = 0.0 / 0.0;
    tracker.rebuildSites(s, nanVal, nanVal, nanVal, &nanAlerts);
    assert(tracker.snapshotSites(nanVal, 0, 0)[0].dist == 0.0);
}

static void TestCsvMergeDedupeAndRebuild() {
    BaseFinderTracker tracker;
    BaseFinderSettings s;
    s.minScore = 6;
    s.ignoreNatural = true;

    std::vector<BaseObservation> chunkA;
    chunkA.push_back(MakeObs(160, 64, 0, BaseBlockKind::ShulkerBox)); // chunk (10, 0), High
    tracker.upsertChunk(10, 0, chunkA, 100, s);
    tracker.rebuildSites(s, 160, 64, 0, nullptr);
    std::vector<PendingCsvSite> pending;
    tracker.collectPendingCsvSites(pending);
    assert(pending.size() == 1);
    tracker.markCsvSiteLogged(pending[0]);

    // Nearby chunk (8, 0) merges in and changes canonical ID from 10 to 8,
    // without changing tier (still High) -> must NOT emit duplicate CSV row.
    std::vector<BaseObservation> chunkB;
    chunkB.push_back(MakeObs(128, 64, 0, BaseBlockKind::Chest));
    tracker.upsertChunk(8, 0, chunkB, 200, s);
    tracker.rebuildSites(s, 160, 64, 0, nullptr);
    tracker.collectPendingCsvSites(pending);
    assert(pending.empty());

    // Clearing and rebuilding both chunks clears CSV dedup so the new base logs again.
    tracker.removeEmptyInRangeChunk(10, 0, 300);
    tracker.removeEmptyInRangeChunk(8, 0, 300);
    tracker.rebuildSites(s, 160, 64, 0, nullptr);
    tracker.upsertChunk(10, 0, chunkA, 400, s);
    tracker.rebuildSites(s, 160, 64, 0, nullptr);
    tracker.collectPendingCsvSites(pending);
    assert(pending.size() == 1);
}

static void TestCsvHelpers() {
    assert(BaseFinderCsvPathFromLogPath("C:\\Aoko\\logs\\bridge_261_debug.log") ==
           "C:\\Aoko\\logs\\basefinder_finds.csv");
    assert(BaseFinderCsvPathFromLogPath("/tmp/aoko/bridge_debug.log") ==
           "/tmp/aoko/basefinder_finds.csv");
    assert(BaseFinderCsvPathFromLogPath("bridge_debug.log") ==
           "basefinder_finds.csv");

    const std::string tmpPath = "base_finder_unit_test_tmp.csv";
    std::remove(tmpPath.c_str());

    BaseSite site;
    site.id = 42;
    site.centerX = 123.5;
    site.centerY = 40.5;
    site.centerZ = -45.5;
    site.score = 18;
    site.tier = BaseTier::Medium;
    site.chunkCount = 2;
    site.lastSeenMs = 5555;
    site.counts.chests = 4;
    site.counts.shulkers = 2;

    assert(AppendBaseFinderCsvRow(tmpPath, site));
    assert(AppendBaseFinderCsvRow(tmpPath, site));

    std::ifstream in(tmpPath.c_str());
    std::vector<std::string> lines;
    std::string line;
    while (std::getline(in, line)) lines.push_back(line);
    in.close();
    std::remove(tmpPath.c_str());

    assert(lines.size() == 3);
    assert(lines[0] == BaseFinderCsvHeader());
    assert(lines[1].find(",42,123,40,-46,18,MED,2,6,4,0,0,0,2,") != std::string::npos);
}

static void TestEntityCluesAndLayerIndependence() {
    assert(ClassifyBaseEntityClassName("net.minecraft.entity.item.EntityMinecartChest") ==
           BaseBlockKind::MinecartChest);
    assert(ClassifyBaseEntityClassName("net.minecraft.world.entity.vehicle.MinecartHopper") ==
           BaseBlockKind::MinecartHopper);
    assert(ClassifyBaseEntityClassName("net.minecraft.entity.decoration.ItemFrameEntity") ==
           BaseBlockKind::ItemFrame);
    assert(ClassifyBaseEntityClassName("net.minecraft.entity.decoration.ArmorStandEntity") ==
           BaseBlockKind::ArmorStand);
    assert(ClassifyBaseEntityClassName("net.minecraft.entity.passive.VillagerEntity") ==
           BaseBlockKind::Villager);
    assert(ClassifyBaseEntityClassName("net.minecraft.entity.monster.ZombieVillagerEntity") ==
           BaseBlockKind::None);

    BaseFinderTracker tracker;
    BaseFinderSettings s;
    s.minScore = 2;
    s.ignoreNatural = true;

    // Villager-only chunk must NOT allocate a chunk entry or report dirty.
    std::unordered_map<uint64_t, std::vector<BaseObservation> > entOnlyVillagers;
    for (int i = 0; i < 6; ++i) {
        entOnlyVillagers[BaseChunkKey(4, 4)].push_back(MakeObs(65 + i, 64, 65, BaseBlockKind::Villager));
    }
    assert(!tracker.replaceEntitiesInRange(entOnlyVillagers, 4, 4, 4, 100, s));
    assert(tracker.rememberedChunkCount() == 0);

    // Adding storage (2 chests = 2) + 6 villagers (+4 trading hall bonus) -> score 6!
    std::vector<BaseObservation> chests;
    chests.push_back(MakeObs(66, 64, 66, BaseBlockKind::Chest));
    chests.push_back(MakeObs(67, 64, 66, BaseBlockKind::Chest));
    assert(tracker.upsertChunk(4, 4, chests, 200, s));
    // Rescanning identical BE data must report unchanged (no spurious disk rewrite).
    assert(!tracker.upsertChunk(4, 4, chests, 300, s));
    assert(tracker.replaceEntitiesInRange(entOnlyVillagers, 4, 4, 4, 400, s));
    assert(!tracker.replaceEntitiesInRange(entOnlyVillagers, 4, 4, 4, 500, s));

    tracker.rebuildSites(s, 64, 64, 64, nullptr);
    assert(tracker.activeSiteCount() == 1);
    assert(tracker.snapshotSites(64, 64, 64)[0].score == 6);

    // Add minecart chest and tunnel layer; removing BE layer must preserve entity & tunnel layers.
    entOnlyVillagers[BaseChunkKey(4, 4)].push_back(MakeObs(68, 64, 68, BaseBlockKind::MinecartChest));
    assert(tracker.replaceEntitiesInRange(entOnlyVillagers, 4, 4, 4, 600, s));
    BaseBounds3i tBounds;
    tBounds.include(64, 20, 64);
    tBounds.include(75, 21, 64);
    assert(tracker.upsertChunkTunnels(4, 4, 10, 70.0, 20.5, 64.5, tBounds, 700, s));
    assert(!tracker.upsertChunkTunnels(4, 4, 10, 70.0, 20.5, 64.5, tBounds, 800, s));

    assert(tracker.removeEmptyInRangeChunk(4, 4, 900));
    assert(!tracker.removeEmptyInRangeChunk(4, 4, 950));
    assert(tracker.rememberedChunkCount() == 1);
    tracker.rebuildSites(s, 64, 64, 64, nullptr);
    std::vector<BaseSite> sites = tracker.snapshotSites(64, 64, 64);
    assert(sites.size() == 1);
    assert(sites[0].counts.chests == 0);
    assert(sites[0].counts.minecartChests == 1);
    assert(sites[0].counts.tunnelBlocks == 10);
    assert(sites[0].score == 3 + 4); // cart (3) + tunnel>=8 (4)

    // Armor stand bypasses natural copper-supported room suppression.
    std::vector<BaseObservation> copperRoom;
    copperRoom.push_back(MakeObs(160, 40, 160, BaseBlockKind::Barrel, true));
    copperRoom.push_back(MakeObs(161, 40, 160, BaseBlockKind::Chest, true));
    assert(tracker.upsertChunk(10, 10, copperRoom, 1000, s));
    tracker.rebuildSites(s, 160, 40, 160, nullptr);
    assert(tracker.activeSiteCount() == 1); // copperRoom suppressed
    std::unordered_map<uint64_t, std::vector<BaseObservation> > standMap;
    standMap[BaseChunkKey(10, 10)].push_back(MakeObs(162, 40, 160, BaseBlockKind::ArmorStand));
    assert(tracker.replaceEntitiesInRange(standMap, 10, 10, 2, 1100, s));
    tracker.rebuildSites(s, 160, 40, 160, nullptr);
    assert(tracker.activeSiteCount() == 2); // armor stand clears suppression

    // 30 villagers ahead of a minecart chest must not truncate the minecart.
    std::unordered_map<uint64_t, std::vector<BaseObservation> > crowdedHall;
    for (int i = 0; i < 30; ++i) {
        crowdedHall[BaseChunkKey(20, 20)].push_back(MakeObs(321, 64, 321, BaseBlockKind::Villager));
    }
    crowdedHall[BaseChunkKey(20, 20)].push_back(MakeObs(322, 64, 322, BaseBlockKind::MinecartChest));
    assert(tracker.replaceEntitiesInRange(crowdedHall, 20, 20, 2, 1200, s));
    tracker.rebuildSites(s, 320, 64, 320, nullptr);
    bool foundCart = false;
    std::vector<BaseSite> afterCrowded = tracker.snapshotSites(320, 64, 320);
    for (size_t i = 0; i < afterCrowded.size(); ++i) {
        if (afterCrowded[i].counts.minecartChests == 1 && afterCrowded[i].counts.villagers == 30) {
            foundCart = true;
        }
    }
    assert(foundCart);

    // Dungeon and copper-supported rooms with tunnelBlocks >= 8 or itemFrame/armorStand are not suppressed.
    BaseCounts d;
    d.spawners = 1;
    d.chests = 2;
    assert(BaseChunkHasNaturalBlockers(d, false));
    d.itemFrames = 1;
    assert(!BaseChunkHasNaturalBlockers(d, false));
    d.itemFrames = 0;
    d.tunnelBlocks = 8;
    assert(!BaseChunkHasNaturalBlockers(d, false));
    BaseCounts sup;
    sup.chests = 2;
    sup.tunnelBlocks = 8;
    assert(!BaseChunkHasNaturalBlockers(sup, true));

    // Standalone ender chests are capped at 3 and do not count as high-value markers.
    BaseCounts ecOnly;
    ecOnly.enderChests = 18;
    assert(!ecOnly.hasHighValueMarker());
    assert(ComputeBaseSiteScore(ecOnly, 64.0) == 3);
    assert(BaseBlockWeight(BaseBlockKind::EnderChest) == 1);

    // Mixed with real storage, ender chests still contribute 1 point (raw 3 < 4 so no variety bonus yet).
    BaseCounts ecMixed;
    ecMixed.enderChests = 1;
    ecMixed.chests = 1;
    ecMixed.furnaces = 1;
    assert(ComputeBaseSiteScore(ecMixed, 64.0) == 3);
    assert(ecMixed.summaryTag(3).find("chest") < ecMixed.summaryTag(3).find("echest"));
}

static void TestTunnelDetectionAndScoring() {
    const int kH = 12;
    auto setCell = [kH](std::vector<uint8_t>& g, int x, int y, int z, uint8_t v) {
        g[static_cast<size_t>((y * 16 + z) * 16 + x)] = v;
    };

    // Solid rock with an E-W 1x2 tunnel at z=8, y=4..5, x=0..15.
    std::vector<uint8_t> ew(static_cast<size_t>(16 * 16 * kH), 1);
    for (int x = 0; x < 16; ++x) {
        setCell(ew, x, 4, 8, 0);
        setCell(ew, x, 5, 8, 0);
    }
    BaseTunnelSummary ewRes = DetectChunkTunnels(ew, kH, 32, 10, 64);
    assert(ewRes.count == 14); // x=1..14 (x=0 and x=15 are chunk borders)
    assert(std::fabs(ewRes.centerY - 14.5) < 0.01);
    assert(std::fabs(ewRes.centerZ - 72.5) < 0.01);

    // N-S 1x2 tunnel at x=6, y=4..5, z=0..15.
    std::vector<uint8_t> ns(static_cast<size_t>(16 * 16 * kH), 1);
    for (int z = 0; z < 16; ++z) {
        setCell(ns, 6, 4, z, 0);
        setCell(ns, 6, 5, z, 0);
    }
    BaseTunnelSummary nsRes = DetectChunkTunnels(ns, kH, 0, 0, 0);
    assert(nsRes.count == 14); // z=1..14

    // Wide 3x3 cavern must produce zero tunnel blocks.
    std::vector<uint8_t> cavern(static_cast<size_t>(16 * 16 * kH), 1);
    for (int z = 5; z <= 9; ++z) {
        for (int x = 5; x <= 9; ++x) {
            for (int y = 4; y <= 6; ++y) {
                setCell(cavern, x, y, z, 0);
            }
        }
    }
    assert(DetectChunkTunnels(cavern, kH, 0, 0, 0).count == 0);

    // Isolated 1-block pocket must be pruned.
    std::vector<uint8_t> pocket(static_cast<size_t>(16 * 16 * kH), 1);
    setCell(pocket, 7, 4, 7, 0);
    setCell(pocket, 7, 5, 7, 0);
    setCell(pocket, 6, 4, 7, 0);
    setCell(pocket, 6, 5, 7, 0);
    setCell(pocket, 8, 4, 7, 0);
    setCell(pocket, 8, 5, 7, 0);
    // Only (7,4,7) has walkable E/W neighbors, so it is isolated and pruned.
    assert(DetectChunkTunnels(pocket, kH, 0, 0, 0).count == 0);

    BaseCounts c8;
    c8.tunnelBlocks = 8;
    assert(ComputeBaseSiteScore(c8, 20.0) == 4);
    BaseCounts c20;
    c20.tunnelBlocks = 20;
    assert(ComputeBaseSiteScore(c20, 20.0) == 6);

    assert(ClassifyTunnelBlockId("minecraft:air") == 0);
    assert(ClassifyTunnelBlockId("minecraft:wall_torch") == 0);
    assert(ClassifyTunnelBlockId("minecraft:powered_rail") == 0);
    assert(ClassifyTunnelBlockId("minecraft:red_carpet") == 0);
    assert(ClassifyTunnelBlockId("minecraft:oak_sign") == 0);
    assert(ClassifyTunnelBlockId("minecraft:ladder") == 0);
    assert(ClassifyTunnelBlockId("minecraft:water") == 2);
    assert(ClassifyTunnelBlockId("minecraft:flowing_lava") == 2);
    assert(ClassifyTunnelBlockId("minecraft:deepslate") == 1);
}

static void TestCachePersistenceAndImportDedup() {
    assert(SanitizeWorldTag("Play.Example.COM:25565/Lobby") == "play.example.com_25565_lobby");
    assert(SanitizeWorldTag("  My Server!  ") == "my_server");
    assert(BaseFinderCachePathFromLogPath("/tmp/aoko/logs/bridge_261_debug.log") ==
           "/tmp/aoko/logs/basefinder_cache.json");

    const std::string tmpPath = "base_finder_cache_unit_test_tmp.json";
    std::remove(tmpPath.c_str());

    // Empty save when file does not exist must not create an empty JSON file.
    std::vector<BaseChunkRecord> emptyRecs;
    assert(SaveBaseFinderCacheFile(tmpPath, "srv_a_ow", emptyRecs));
    {
        std::ifstream chk(tmpPath.c_str());
        assert(!chk.good());
    }

    BaseFinderTracker t1;
    BaseFinderSettings s;
    s.minScore = 6;
    std::vector<BaseObservation> obs;
    obs.push_back(MakeObs(160, 40, 320, BaseBlockKind::ShulkerBox));
    obs.push_back(MakeObs(161, 40, 320, BaseBlockKind::Chest));
    t1.upsertChunk(10, 20, obs, 1234, s);
    t1.rebuildSites(s, 0, 64, 0, nullptr);
    const std::vector<BaseChunkRecord> exportedA = t1.exportRecords();
    assert(exportedA.size() == 1);

    BaseFinderTracker t2;
    std::vector<BaseObservation> obsB;
    obsB.push_back(MakeObs(-32, 70, -48, BaseBlockKind::Beacon));
    t2.upsertChunk(-2, -3, obsB, 5678, s);
    const std::vector<BaseChunkRecord> exportedB = t2.exportRecords();

    // Saving world B must preserve world A.
    assert(SaveBaseFinderCacheFile(tmpPath, "Play.Test:25565_ow", exportedA));
    assert(SaveBaseFinderCacheFile(tmpPath, "singleplayer_nether", exportedB));

    std::vector<BaseChunkRecord> loadedA;
    std::vector<BaseChunkRecord> loadedB;
    assert(LoadBaseFinderCacheFile(tmpPath, "play.test:25565_ow", loadedA));
    assert(LoadBaseFinderCacheFile(tmpPath, "singleplayer_nether", loadedB));
    std::remove(tmpPath.c_str());

    assert(loadedA.size() == 1);
    assert(loadedA[0].cx == 10 && loadedA[0].cz == 20);
    assert(loadedA[0].beCounts.shulkers == 1);
    assert(loadedA[0].beCounts.chests == 1);
    assert(loadedB.size() == 1);
    assert(loadedB[0].beCounts.beacons == 1);

    // importRecords must NOT fire duplicate alerts or pending CSV rows.
    BaseFinderTracker restored;
    restored.importRecords(loadedA, s, 160, 40, 320);
    assert(restored.activeSiteCount() == 1);
    std::vector<BaseFinderAlert> alerts;
    restored.rebuildSites(s, 160, 40, 320, &alerts);
    assert(alerts.empty());
    std::vector<PendingCsvSite> pendingCsv;
    restored.collectPendingCsvSites(pendingCsv);
    assert(pendingCsv.empty());

    // Merge import keeps live-scanned chunk at (10,20) while adding persisted (-2,-3).
    restored.importRecords(loadedB, s, 160, 40, 320, true);
    assert(restored.rememberedChunkCount() == 2);

    // Large world-border coords (~29M) must serialize without truncating JSON.
    BaseFinderTracker borderTracker;
    std::vector<BaseObservation> borderObs;
    borderObs.push_back(MakeObs(29000000, 120, -29000000, BaseBlockKind::Beacon));
    borderObs.push_back(MakeObs(29000001, 120, -29000001, BaseBlockKind::ShulkerBox));
    borderTracker.upsertChunk(1812500, -1812500, borderObs, 4000000000u, s);
    std::map<std::string, std::vector<BaseChunkRecord> > bigMap;
    bigMap["anarchy_ow"] = borderTracker.exportRecords();
    const std::string bigJson = SerializeBaseFinderCacheJson(bigMap);
    std::map<std::string, std::vector<BaseChunkRecord> > parsedBig;
    assert(ParseBaseFinderCacheJson(bigJson, parsedBig));
    assert(parsedBig["anarchy_ow"].size() == 1);
    assert(parsedBig["anarchy_ow"][0].cx == 1812500);
    assert(parsedBig["anarchy_ow"][0].cz == -1812500);
    assert(parsedBig["anarchy_ow"][0].beCounts.beacons == 1);

    // Trailing garbage and invalid numbers must be rejected.
    std::map<std::string, std::vector<BaseChunkRecord> > badOut;
    assert(!ParseBaseFinderCacheJson("{\"worlds\":{}} garbage", badOut));

    // Corrupt existing cache file must NOT be overwritten by SaveBaseFinderCacheFile.
    const std::string corruptPath = "base_finder_corrupt_test_tmp.json";
    {
        std::ofstream cf(corruptPath.c_str(), std::ios::binary | std::ios::trunc);
        cf << "{not valid json";
    }
    assert(!SaveBaseFinderCacheFile(corruptPath, "srv_a_ow", exportedA));
    std::remove(corruptPath.c_str());
}

static void TestAutoRtpController() {
    assert(ClampBaseFinderRtpDelaySec(1) == 10);
    assert(ClampBaseFinderRtpDelaySec(999) == 120);

    BaseFinderRtpController ctrl;
    std::vector<BaseSite> baseline;
    BaseSite oldSite;
    oldSite.id = 111;
    baseline.push_back(oldSite);

    BaseFinderRtpInput in;
    in.enabled = true;
    in.inWorld = true;
    in.health = 20.0f;
    in.healthValid = true;
    in.playerX = 0.0;
    in.playerZ = 0.0;
    in.nowMs = 1000;
    in.delaySec = 5; // clamps to 10s
    in.activeSites = &baseline;

    // Initial arm & settle window (1000 ms).
    assert(!ctrl.tick(in).sendCommand);
    in.nowMs = 1999;
    assert(!ctrl.tick(in).sendCommand);
    in.screenOpen = true;
    in.nowMs = 2500;
    assert(!ctrl.tick(in).sendCommand); // paused while screen open
    in.screenOpen = false;
    assert(ctrl.tick(in).sendCommand);
    assert(ctrl.state() == BaseFinderRtpState::WaitingTeleport);

    // Small walk does not trigger teleport settle; >= 64 blocks does.
    in.nowMs = 4000;
    in.playerX = 20.0;
    assert(!ctrl.tick(in).sendCommand);
    in.nowMs = 5000;
    in.playerX = 100.0;
    assert(!ctrl.tick(in).sendCommand);
    assert(ctrl.state() == BaseFinderRtpState::LoadingChunks);

    // Must wait both post-teleport settle (4s) AND clamped delay (10s from t=2500).
    in.nowMs = 9500;
    assert(!ctrl.tick(in).sendCommand);
    in.nowMs = 12500;
    assert(ctrl.tick(in).sendCommand);

    // Baseline site id does NOT stop; a new site id stops immediately.
    in.nowMs = 13000;
    assert(!ctrl.tick(in).stopped);
    BaseSite newSite;
    newSite.id = 222;
    baseline.push_back(newSite);
    BaseFinderRtpStep stopBase = ctrl.tick(in);
    assert(stopBase.stopped);
    assert(ctrl.state() == BaseFinderRtpState::Stopped);

    // Reset re-arms; damage stops immediately via hurtTime or health drop.
    ctrl.reset();
    baseline.pop_back();
    in.nowMs = 20000;
    assert(!ctrl.tick(in).stopped);
    in.nowMs = 20500;
    in.hurtTime = 5;
    assert(ctrl.tick(in).stopped);

    ctrl.reset();
    in.hurtTime = 0;
    in.health = 20.0f;
    in.nowMs = 30000;
    assert(!ctrl.tick(in).stopped);
    in.nowMs = 30200;
    in.health = 18.0f;
    assert(ctrl.tick(in).stopped);

    // Explicit stop() (e.g. failed /rtp command) must stay stopped without retry loop.
    ctrl.reset();
    ctrl.stop("Stopped Auto-RTP: failed to send /rtp command on client thread");
    assert(ctrl.state() == BaseFinderRtpState::Stopped);
    in.nowMs = 40000;
    BaseFinderRtpStep afterStop = ctrl.tick(in);
    assert(!afterStop.sendCommand);
    assert(!afterStop.stopped);

    // Expanding a baseline site so its canonical chunk ID shifts must NOT falsely stop Auto-RTP.
    ctrl.reset();
    std::vector<BaseSite> expanding;
    BaseSite existing;
    existing.id = BaseChunkKey(10, 10);
    existing.chunkCount = 1;
    existing.minCx = existing.maxCx = 10;
    existing.minCz = existing.maxCz = 10;
    expanding.push_back(existing);
    in.activeSites = &expanding;
    in.hurtTime = 0;
    in.health = 20.0f;
    in.nowMs = 50000;
    assert(!ctrl.tick(in).stopped);
    expanding[0].id = BaseChunkKey(9, 10);
    expanding[0].chunkCount = 2;
    expanding[0].minCx = 9;
    in.nowMs = 50500;
    assert(!ctrl.tick(in).stopped);
    // A disjoint new site must still stop immediately.
    BaseSite farNew;
    farNew.id = BaseChunkKey(50, 50);
    farNew.chunkCount = 1;
    farNew.minCx = farNew.maxCx = 50;
    farNew.minCz = farNew.maxCz = 50;
    expanding.push_back(farNew);
    in.nowMs = 51000;
    assert(ctrl.tick(in).stopped);
}

static void TestExtendedSignalsAmethystLightAndInspect() {
    // 1. Signal block classification & categories.
    assert(ClassifyBaseSignalBlockId("minecraft:sticky_piston") == BaseBlockKind::Machine);
    assert(ClassifyBaseSignalBlockId("minecraft:observer") == BaseBlockKind::Machine);
    assert(ClassifyBaseSignalBlockId("minecraft:repeater") == BaseBlockKind::Redstone);
    assert(ClassifyBaseSignalBlockId("minecraft:oak_button") == BaseBlockKind::Redstone);
    assert(ClassifyBaseSignalBlockId("minecraft:stone_pressure_plate") == BaseBlockKind::Redstone);
    assert(ClassifyBaseSignalBlockId("minecraft:beehive") == BaseBlockKind::Beehive);
    assert(ClassifyBaseSignalBlockId("minecraft:bee_nest") == BaseBlockKind::HoneyNest);
    assert(ClassifyBaseSignalBlockId("minecraft:amethyst_cluster") == BaseBlockKind::AmethystCluster);
    assert(ClassifyBaseSignalBlockId("minecraft:medium_amethyst_bud") == BaseBlockKind::AmethystBud);
    assert(BaseAmethystBudStage("minecraft:medium_amethyst_bud") == 2);
    assert(ClassifyBaseSignalBlockId("minecraft:budding_amethyst") == BaseBlockKind::BuddingAmethyst);
    assert(ClassifyBaseSignalBlockId("minecraft:kelp_plant") == BaseBlockKind::Kelp);
    assert(ClassifyBaseSignalBlockId("minecraft:cave_vines_plant") == BaseBlockKind::CaveVine);
    assert(ClassifyBaseSignalBlockId("minecraft:bamboo") == BaseBlockKind::Bamboo);
    assert(ClassifyBaseSignalBlockId("minecraft:stone") == BaseBlockKind::None);
    assert(BaseObjectCategoryOf(BaseBlockKind::Machine) == BaseObjectCategory::Machines);
    assert(BaseObjectCategoryOf(BaseBlockKind::Redstone) == BaseObjectCategory::Redstone);
    assert(BaseObjectCategoryOf(BaseBlockKind::LightAnomaly) == BaseObjectCategory::Anomalies);

    // 2. Amethyst heat propagation, immature-bud veto, and empty-band sensitivity fallback.
    BaseAmethystHeatTracker heat;
    heat.setRadius(2);
    for (int cx = 0; cx <= 4; ++cx) {
        for (int cz = 0; cz <= 4; ++cz) {
            BaseAmethystChunkInfo info;
            if (cx == 2 && cz == 2) info.selfHeat = 6;
            heat.upsertChunk(cx, cz, info);
        }
    }
    std::vector<BaseAmethystPeak> peaks = heat.computePeaks(6);
    assert(!peaks.empty());
    bool hitPeak = false;
    for (size_t i = 0; i < peaks.size(); ++i) {
        if (peaks[i].heat == 6) hitPeak = true;
    }
    assert(hitPeak);
    // An ungrown bud in radius vetoes the peak.
    BaseAmethystChunkInfo budInfo;
    budInfo.selfHeat = 6;
    budInfo.hasUngrownBud = true;
    heat.upsertChunk(2, 2, budInfo);
    assert(heat.computePeaks(6).empty());
    // Clear bud and verify empty-band (hasMidBlocks=false) lowers threshold to 1.
    BaseAmethystChunkInfo stripped;
    stripped.selfHeat = 1;
    stripped.hasMidBlocks = false;
    heat.upsertChunk(2, 2, stripped);
    assert(!heat.computePeaks(6).empty());

    // 3. Block-light edge anomaly detection (Y=-58..30, nibble array format).
    uint8_t data[2048] = {0};
    auto setNib = [&data](int lx, int ly, int lz, uint8_t v) {
        const int idx = ((ly & 15) << 8) | ((lz & 15) << 4) | (lx & 15);
        if (idx & 1) data[idx >> 1] = static_cast<uint8_t>((data[idx >> 1] & 0x0f) | ((v & 0x0f) << 4));
        else data[idx >> 1] = static_cast<uint8_t>((data[idx >> 1] & 0xf0) | (v & 0x0f));
    };
    setNib(5, 8, 5, 4); // y = -24 (section -2, local y = 8)
    LightEdgeGrid grid;
    grid.layers[LightEdgeGrid::layerSlot(0, 0, (-2) - LightEdgeGrid::kFirstSection)] = data;
    grid.setOpen(5, -24, 5, true);
    grid.setOpen(6, -24, 5, true);
    grid.setOpen(4, -24, 5, true);
    std::vector<LightEdgePos> hits;
    const int nHits = DetectBlockLightAnomalies(grid, 0, 0, hits);
    assert(nHits == 2); // (4,-24,5) and (6,-24,5)
    // A neighbor with light 5 rejects the edge.
    setNib(7, 8, 5, 5);
    assert(DetectBlockLightAnomalies(grid, 0, 0, hits) == 1);

    // 4. Cross-chunk amethyst formations & plant column length checks.
    std::vector<BaseSignalCell> cells;
    for (int i = 0; i < 12; ++i) {
        BaseSignalCell c;
        c.x = 15 + (i % 2); // crosses chunk border x=15 -> x=16
        c.y = -30 + (i / 2);
        c.z = 5;
        c.kind = BaseBlockKind::AmethystCluster;
        cells.push_back(c);
    }
    BaseSignalCell budd;
    budd.x = 14; budd.y = -30; budd.z = 5; budd.kind = BaseBlockKind::BuddingAmethyst;
    cells.push_back(budd);
    for (int y = 40; y < 58; ++y) {
        BaseSignalCell k;
        k.x = 2; k.y = y; k.z = 2; k.kind = BaseBlockKind::Kelp;
        cells.push_back(k);
    }
    for (int y = 40; y < 48; ++y) {
        BaseSignalCell shortK;
        shortK.x = 6; shortK.y = y; shortK.z = 2; shortK.kind = BaseBlockKind::Kelp;
        cells.push_back(shortK);
    }
    std::vector<BaseLiveMarker> markers;
    AnalyzeAmethystFormations(cells, 12, 75, false, markers);
    assert(markers.size() == 1);
    assert(markers[0].count == 13);
    AnalyzePlantColumns(cells, false, markers);
    assert(markers.size() == 2); // only the 18-block kelp, not the 8-block one

    // 5. Crosshair focus prefers exact hit and groups nearby markers within 12 blocks.
    std::vector<BaseLiveMarker> aimMarkers;
    aimMarkers.push_back(MakeUnitMarker(0, 64, 10, BaseBlockKind::Chest));
    aimMarkers.push_back(MakeUnitMarker(4, 64, 10, BaseBlockKind::Machine));
    aimMarkers.push_back(MakeUnitMarker(40, 64, 10, BaseBlockKind::Redstone));
    BaseInspectFocus f = FindCrosshairFocus(aimMarkers, 0.5, 64.5, 0.0, 0.0, 0.0, 1.0, 64.0);
    assert(f.valid && f.targetIndex == 0);
    assert(f.nearbyIndices.size() == 2);

    // 6. Signal layer independence, echest cap bypass with machines, and old 21-int JSON compat.
    BaseFinderTracker t;
    BaseFinderSettings s;
    s.minScore = 6;
    BaseCounts sig;
    sig.machines = 4;
    sig.redstone = 6;
    sig.beehives = 1;
    BaseBounds3i sb;
    sb.include(16, 20, 16);
    assert(t.upsertChunkSignals(1, 1, sig, 16.5, 20.5, 16.5, sb, 100, s));
    assert(t.hasChunk(BaseChunkKey(1, 1)));
    t.rebuildSites(s, 16.5, 20.5, 16.5, nullptr);
    assert(t.activeSiteCount() == 1);
    assert(t.snapshotSites(16.5, 20.5, 16.5)[0].score >= 10);

    // Single wild honey nest is not a standalone extended signal; 2+ honey nests are.
    BaseCounts oneNest;
    oneNest.honeyNests = 1;
    assert(!oneNest.hasExtendedSignal());
    BaseCounts twoNests;
    twoNests.honeyNests = 2;
    assert(twoNests.hasExtendedSignal());
    assert(twoNests.summaryTag().find("2 honey") != std::string::npos);

    // evictOutside keeps nearby veto/heat chunks and reports only distant evicted keys.
    std::vector<uint64_t> evicted;
    heat.evictOutside(2, 2, 2, &evicted);
    assert(evicted.empty());
    BaseAmethystChunkInfo farInfo;
    farInfo.selfHeat = 3;
    heat.upsertChunk(20, 20, farInfo);
    heat.evictOutside(2, 2, 2, &evicted);
    assert(evicted.size() == 1 && evicted[0] == BaseChunkKey(20, 20));
    assert(!heat.computePeaks(6).empty());

    std::vector<BaseObservation> ecObs;
    for (int i = 0; i < 6; ++i) ecObs.push_back(MakeObs(17 + i, 20, 16, BaseBlockKind::EnderChest));
    t.upsertChunk(1, 1, ecObs, 200, s);
    t.rebuildSites(s, 16.5, 20.5, 16.5, nullptr);
    assert(t.snapshotSites(16.5, 20.5, 16.5)[0].score > 3); // machines present -> not echest-capped

    // Round-trip new 27-int JSON & parse legacy 21-int JSON without errors.
    std::map<std::string, std::vector<BaseChunkRecord> > cacheMap;
    cacheMap["donut_ow"] = t.exportRecords();
    const std::string json = SerializeBaseFinderCacheJson(cacheMap);
    std::map<std::string, std::vector<BaseChunkRecord> > parsedNew;
    assert(ParseBaseFinderCacheJson(json, parsedNew));
    assert(parsedNew["donut_ow"][0].signalCounts.machines == 4);
    assert(parsedNew["donut_ow"][0].signalCounts.beehives == 1);

    const std::string legacyJson =
        "{\"worlds\":{\"old_ow\":[{\"cx\":1,\"cz\":1,\"ans\":false,\"tb\":0,\"fs\":1,\"ls\":2,"
        "\"bs\":[16,64,16,1],\"es\":[0,0,0,0],\"ts\":[0,0,0,0],"
        "\"bc\":[1,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0],"
        "\"ec\":[0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0],"
        "\"bb\":[1,16,16,64,64,16,16],\"eb\":[0,0,0,0,0,0,0],\"tbb\":[0,0,0,0,0,0,0],"
        "\"bh\":[],\"eh\":[]}]}}";
    std::map<std::string, std::vector<BaseChunkRecord> > parsedOld;
    assert(ParseBaseFinderCacheJson(legacyJson, parsedOld));
    assert(parsedOld["old_ow"].size() == 1);
    assert(parsedOld["old_ow"][0].beCounts.chests == 1);
    assert(parsedOld["old_ow"][0].signalCounts.machines == 0);
}

int main() {
    TestClassification();
    TestChunkKeysAndOffsets();
    TestNaturalSuppressionAndLiveToggle();
    TestClusteringAlertsAndRemoval();
    TestSpawnFilterPersistenceAndEviction();
    TestCsvMergeDedupeAndRebuild();
    TestCsvHelpers();
    TestEntityCluesAndLayerIndependence();
    TestTunnelDetectionAndScoring();
    TestCachePersistenceAndImportDedup();
    TestAutoRtpController();
    TestExtendedSignalsAmethystLightAndInspect();
    std::cout << "base_finder_tests: all passed" << std::endl;
    return 0;
}
