// modules/base_finder_runtime.cpp
// Shared Base Finder runtime lifecycle, cache persistence, Auto-RTP coordination,
// alerts, CSV logging, and render snapshot sorting for both native bridges.

#include "base_finder_module.h"

#include <algorithm>
#include <cmath>

namespace lc {

void BaseFinderRuntime::clearData() {
    LockGuard lk(mutex);
    tracker.clear();
    sites.clear();
    InterlockedExchange(&siteCount, 0);
    lastMinScore = -1;
    lastIgnoreNatural = true;
}

void BaseFinderRuntime::flushCacheLocked(const std::string& logPath) {
    if (!persistEnabled || !cacheDirty || worldTag.empty()) return;
    std::vector<BaseChunkRecord> recs;
    {
        LockGuard lk(mutex);
        recs = tracker.exportRecords();
    }
    if (SaveBaseFinderCacheFile(BaseFinderCachePathFromLogPath(logPath), worldTag, recs)) {
        cacheDirty = false;
        lastSaveMs = GetTickCount();
    }
}

void BaseFinderRuntime::releaseClassCachesLocked(JNIEnv* env) {
    if (env) {
        for (size_t i = 0; i < classCache.size(); ++i) {
            if (classCache[i].cls) env->DeleteGlobalRef(classCache[i].cls);
        }
        for (size_t i = 0; i < entityClassCache.size(); ++i) {
            if (entityClassCache[i].cls) env->DeleteGlobalRef(entityClassCache[i].cls);
        }
        for (size_t i = 0; i < solidCache.size(); ++i) {
            if (solidCache[i].block) env->DeleteGlobalRef(solidCache[i].block);
        }
        if (emptyChunkClass) {
            env->DeleteGlobalRef(emptyChunkClass);
            emptyChunkClass = nullptr;
        }
    }
    classCache.clear();
    classCacheGen = 0;
    entityClassCache.clear();
    entityClassCacheGen = 0;
    solidCache.clear();
    solidCacheGen = 0;
    emptyChunkClassGen = 0;
}

void BaseFinderRuntime::resetAll(JNIEnv* env, bool clearClasses, const std::string& logPath) {
    LockGuard jniLk(jniMutex);
    bool hadData = false;
    {
        LockGuard lk(mutex);
        hadData = tracker.hasAnyState() || siteCount != 0 || !sites.empty() || lastMinScore != -1;
    }
    if (hadData) flushCacheLocked(logPath);
    if (!hadData && !lastWorld && worldTag.empty() &&
        (!clearClasses || (classCache.empty() && entityClassCache.empty() &&
                           solidCache.empty() && !emptyChunkClass))) {
        return;
    }
    clearData();
    worldTag.clear();
    cacheDirty = false;
    loadedCacheForWorld = false;
    tunnelLastMs.clear();
    sectionLastMs.clear();
    lightLastMs.clear();
    chunkBeMarkers.clear();
    chunkEntMarkers.clear();
    chunkSignalCells.clear();
    chunkLightHits.clear();
    chunkSignalState.clear();
    amethystHeat.clear();
    lastAmethystPeakKeys.clear();
    isDonutFolia = false;
    brandCheckedForWorld = false;
    brandCheckAttempts = 0;
    paletteDiagLogged = false;
    lightDiagLogged = false;
    lastSectionClues = false;
    lastLightScan = false;
    lastGrowthClues = false;
    liveMarkersDirty = false;
    lastLiveRebuildMs = 0;
    {
        LockGuard lk(mutex);
        liveMarkers.clear();
        liveMarkersLimited = false;
    }
    chestTrappedCache.clear();
    rtp.reset();
    autoRtpWasEnabled = false;
    InterlockedExchange(&rtpPending, 0);
    InterlockedExchange(&rtpFailed, 0);
    if (env && lastWorld) {
        env->DeleteGlobalRef(lastWorld);
        lastWorld = nullptr;
    }
    if (clearClasses) {
        releaseClassCachesLocked(env);
    }
}

bool BaseFinderRuntime::handleWorldSwitch(JNIEnv* env, jobject worldObj,
                                          const std::string& logPath,
                                          std::string (*resolveWorldTag)(JNIEnv*, jobject)) {
    if (lastWorld && env->IsSameObject(lastWorld, worldObj)) {
        return false;
    }
    flushCacheLocked(logPath);
    if (lastWorld) env->DeleteGlobalRef(lastWorld);
    lastWorld = env->NewGlobalRef(worldObj);
    worldTag = resolveWorldTag ? resolveWorldTag(env, worldObj) : std::string();
    cacheDirty = false;
    loadedCacheForWorld = false;
    tunnelLastMs.clear();
    sectionLastMs.clear();
    lightLastMs.clear();
    chunkBeMarkers.clear();
    chunkEntMarkers.clear();
    chunkSignalCells.clear();
    chunkLightHits.clear();
    chunkSignalState.clear();
    amethystHeat.clear();
    lastAmethystPeakKeys.clear();
    isDonutFolia = false;
    brandCheckedForWorld = false;
    brandCheckAttempts = 0;
    paletteDiagLogged = false;
    lightDiagLogged = false;
    lastSectionClues = false;
    lastLightScan = false;
    lastGrowthClues = false;
    liveMarkersDirty = false;
    lastLiveRebuildMs = 0;
    {
        LockGuard lk(mutex);
        liveMarkers.clear();
        liveMarkersLimited = false;
    }
    chestTrappedCache.clear();
    rtp.reset();
    clearData();
    return true;
}

void BaseFinderRuntime::loadCacheForWorld(const std::string& logPath,
                                          const BaseFinderSettings& settings,
                                          double px, double py, double pz) {
    if (!persistEnabled || worldTag.empty() || loadedCacheForWorld) return;
    loadedCacheForWorld = true;
    std::vector<BaseChunkRecord> loaded;
    if (LoadBaseFinderCacheFile(BaseFinderCachePathFromLogPath(logPath), worldTag, loaded)) {
        LockGuard lk(mutex);
        tracker.importRecords(loaded, settings, px, py, pz, true);
    }
}

bool BaseFinderRuntime::syncSettingsLocked(const BaseFinderSettings& settings) {
    if (lastMinScore == settings.minScore && lastIgnoreNatural == settings.ignoreNatural) {
        return false;
    }
    if (!lastIgnoreNatural && settings.ignoreNatural) {
        tracker.resetScanTimers();
    }
    lastMinScore = settings.minScore;
    lastIgnoreNatural = settings.ignoreNatural;
    return true;
}

void BaseFinderRuntime::finalizeTick(game::BridgeContext& ctx,
                                     const SharedConfig& cfg,
                                     const BaseFinderSettings& settings,
                                     const std::string& logPath,
                                     bool dataChanged,
                                     bool worldChanged,
                                     bool settingsChanged,
                                     double px, double py, double pz,
                                     DWORD nowMs,
                                     bool screenOpen,
                                     float health,
                                     bool healthValid,
                                     int hurtTime,
                                     bool (*scheduleRtp)(JNIEnv*),
                                     JNIEnv* env) {
    if (dataChanged) cacheDirty = true;

    std::vector<BaseFinderAlert> alerts;
    std::vector<PendingCsvSite> csvSites;
    std::vector<BaseSite> activeSnap;
    if (dataChanged || worldChanged || settingsChanged) {
        LockGuard lk(mutex);
        tracker.rebuildSites(settings, px, py, pz, &alerts);
        sites = tracker.snapshotSites(px, py, pz);
        activeSnap = sites;
        InterlockedExchange(&siteCount, static_cast<LONG>(sites.size()));
        if (cfg.baseFinderSaveLog) {
            tracker.collectPendingCsvSites(csvSites);
        }
    } else if (cfg.baseFinderAutoRtp) {
        LockGuard lk(mutex);
        activeSnap = sites;
    }

    if (cfg.baseFinderPersist && cacheDirty &&
        static_cast<DWORD>(nowMs - lastSaveMs) >= 5000u) {
        flushCacheLocked(logPath);
    }

    if (cfg.baseFinderAutoRtp != autoRtpWasEnabled) {
        autoRtpWasEnabled = cfg.baseFinderAutoRtp;
        rtp.reset();
        InterlockedExchange(&rtpPending, 0);
        InterlockedExchange(&rtpFailed, 0);
    }
    if (cfg.baseFinderAutoRtp) {
        if (InterlockedExchange(&rtpFailed, 0) != 0) {
            InterlockedExchange(&rtpPending, 0);
            const std::string reason = "Stopped Auto-RTP: failed to send /rtp command on client thread";
            rtp.stop(reason);
            ctx.notify(NotifyLevel::Warning, "basefinder", "Auto-RTP", reason);
        } else {
            if (screenOpen) {
                InterlockedExchange(&rtpPending, 0);
            }
            BaseFinderRtpInput rtpIn;
            rtpIn.enabled = true;
            rtpIn.inWorld = true;
            rtpIn.screenOpen = screenOpen;
            rtpIn.health = health;
            rtpIn.healthValid = healthValid;
            rtpIn.hurtTime = hurtTime;
            rtpIn.playerX = px;
            rtpIn.playerZ = pz;
            rtpIn.nowMs = static_cast<unsigned int>(nowMs);
            rtpIn.delaySec = cfg.baseFinderRtpDelaySec;
            rtpIn.activeSites = &activeSnap;
            const BaseFinderRtpStep step = rtp.tick(rtpIn);
            if (step.stopped) {
                InterlockedExchange(&rtpPending, 0);
                ctx.notify(NotifyLevel::Warning, "basefinder", "Auto-RTP", step.stopReason);
            } else if (step.sendCommand) {
                InterlockedExchange(&rtpPending, 1);
                if (!scheduleRtp || !scheduleRtp(env)) {
                    InterlockedExchange(&rtpPending, 0);
                    ctx.notify(NotifyLevel::Warning, "basefinder", "Auto-RTP",
                               "Client drain unavailable; /rtp skipped");
                }
            }
        }
    }

    if (cfg.baseFinderNotify) {
        for (size_t i = 0; i < alerts.size(); ++i) {
            ctx.notify(NotifyLevel::Warning, "basefinder",
                       alerts[i].upgraded ? "Base Upgraded" : "Base Found",
                       alerts[i].summary);
        }
    }
    if (cfg.baseFinderInspectCard) {
        if (liveMarkersDirty || dataChanged || worldChanged ||
            static_cast<DWORD>(nowMs - lastLiveRebuildMs) >= 1250u) {
            rebuildLiveMarkersLocked(px, py, pz, cfg, nowMs);
            liveMarkersDirty = false;
            lastLiveRebuildMs = nowMs;
        }
    } else {
        LockGuard lk(mutex);
        if (!liveMarkers.empty() || liveMarkersLimited) {
            liveMarkers.clear();
            liveMarkersLimited = false;
        }
    }

    if (cfg.baseFinderSaveLog && !csvSites.empty()) {
        const std::string csvPath = BaseFinderCsvPathFromLogPath(logPath);
        for (size_t i = 0; i < csvSites.size(); ++i) {
            if (AppendBaseFinderCsvRow(csvPath, csvSites[i].site)) {
                LockGuard lk(mutex);
                tracker.markCsvSiteLogged(csvSites[i]);
            }
        }
    }
}

void BaseFinderRuntime::snapshotRenderSites(double camX, double camY, double camZ,
                                            std::vector<BaseSite>& outSites) {
    {
        LockGuard lk(mutex);
        outSites = sites;
    }
    for (size_t i = 0; i < outSites.size(); ++i) {
        const double dx = outSites[i].centerX - camX;
        const double dy = outSites[i].centerY - camY;
        const double dz = outSites[i].centerZ - camZ;
        const double d = std::sqrt(dx * dx + dy * dy + dz * dz);
        outSites[i].dist = std::isfinite(d) ? d : 0.0;
    }
    std::sort(outSites.begin(), outSites.end(),
              [](const BaseSite& a, const BaseSite& b) {
                  if (a.dist != b.dist) return a.dist < b.dist;
                  return a.score > b.score;
              });
}

void BaseFinderRuntime::rebuildLiveMarkersLocked(double eyeX, double eyeY, double eyeZ,
                                                 const SharedConfig& cfg, DWORD nowMs) {
    (void)nowMs;
    const double maxRange = 128.0;
    const size_t kMaxLiveMarkers = 2048;
    std::vector<BaseLiveMarker> next;
    std::vector<BaseSignalCell> formationCells;

    auto withinRange = [eyeX, eyeY, eyeZ, maxRange](double x, double y, double z) -> bool {
        const double dx = x + 0.5 - eyeX;
        const double dy = y + 0.5 - eyeY;
        const double dz = z + 0.5 - eyeZ;
        return (dx * dx + dy * dy + dz * dz) <= (maxRange * maxRange);
    };

    for (std::unordered_map<uint64_t, std::vector<BaseObservation> >::const_iterator it =
             chunkBeMarkers.begin();
         it != chunkBeMarkers.end(); ++it) {
        for (size_t i = 0; i < it->second.size(); ++i) {
            const BaseObservation& o = it->second[i];
            if (!withinRange(static_cast<double>(o.x), static_cast<double>(o.y), static_cast<double>(o.z))) continue;
            next.push_back(MakeUnitMarker(o.x, o.y, o.z, o.kind));
        }
    }
    for (std::unordered_map<uint64_t, std::vector<BaseObservation> >::const_iterator it =
             chunkEntMarkers.begin();
         it != chunkEntMarkers.end(); ++it) {
        for (size_t i = 0; i < it->second.size(); ++i) {
            const BaseObservation& o = it->second[i];
            if (o.kind == BaseBlockKind::Villager) continue;
            if (!withinRange(static_cast<double>(o.x), static_cast<double>(o.y), static_cast<double>(o.z))) continue;
            next.push_back(MakeUnitMarker(o.x, o.y, o.z, o.kind));
        }
    }
    for (std::unordered_map<uint64_t, std::vector<BaseSignalCell> >::const_iterator it =
             chunkSignalCells.begin();
         it != chunkSignalCells.end(); ++it) {
        for (size_t i = 0; i < it->second.size(); ++i) {
            const BaseSignalCell& c = it->second[i];
            if (!withinRange(static_cast<double>(c.x), static_cast<double>(c.y), static_cast<double>(c.z))) continue;
            if (BaseIsAmethystKind(c.kind) || BaseIsGrowthPlantKind(c.kind)) {
                formationCells.push_back(c);
            } else if (c.kind == BaseBlockKind::Cocoa && !cfg.baseFinderGrowthClues) {
                continue;
            } else {
                char detail[96] = {0};
                if (c.kind == BaseBlockKind::HoneyNest && c.subStage > 0) {
                    snprintf(detail, sizeof(detail), "Honey level %u", static_cast<unsigned>(c.subStage));
                }
                next.push_back(MakeUnitMarker(c.x, c.y, c.z, c.kind, nullptr, detail[0] ? detail : nullptr));
            }
        }
    }
    if (!formationCells.empty()) {
        // Always surface mature amethyst formations; include immature/plant lengths only when growth clues are on.
        AnalyzeAmethystFormations(formationCells, 12, 75, cfg.baseFinderGrowthClues, next);
        if (cfg.baseFinderGrowthClues) {
            AnalyzePlantColumns(formationCells, false, next);
        }
    }
    for (std::unordered_map<uint64_t, std::vector<LightEdgePos> >::const_iterator it =
             chunkLightHits.begin();
         it != chunkLightHits.end(); ++it) {
        for (size_t i = 0; i < it->second.size(); ++i) {
            const LightEdgePos& p = it->second[i];
            if (!withinRange(static_cast<double>(p.x), static_cast<double>(p.y), static_cast<double>(p.z))) continue;
            next.push_back(MakeUnitMarker(p.x, p.y, p.z, BaseBlockKind::LightAnomaly,
                                          "Light anomaly", "Block light 0 beside open 4"));
        }
    }

    std::sort(next.begin(), next.end(),
              [eyeX, eyeY, eyeZ](const BaseLiveMarker& a, const BaseLiveMarker& b) {
                  return AabbDistanceToPoint(a, eyeX, eyeY, eyeZ) <
                         AabbDistanceToPoint(b, eyeX, eyeY, eyeZ);
              });
    bool limited = false;
    if (next.size() > kMaxLiveMarkers) {
        next.resize(kMaxLiveMarkers);
        limited = true;
    }
    LockGuard lk(mutex);
    liveMarkers.swap(next);
    liveMarkersLimited = limited;
}

void BaseFinderRuntime::snapshotLiveMarkers(std::vector<BaseLiveMarker>& outMarkers, bool& outLimited) {
    LockGuard lk(mutex);
    outMarkers = liveMarkers;
    outLimited = liveMarkersLimited;
}

void SyncBaseFinderClassCacheGen(JNIEnv* env,
                                 std::vector<BaseFinderClassCacheEntry>& cache,
                                 unsigned long long& cachedGen,
                                 unsigned long long currentGen) {
    if (cachedGen == currentGen) return;
    if (env) {
        for (size_t i = 0; i < cache.size(); ++i) {
            if (cache[i].cls) env->DeleteGlobalRef(cache[i].cls);
        }
    }
    cache.clear();
    cachedGen = currentGen;
}

void SyncBaseFinderSolidCacheGen(JNIEnv* env,
                                 std::vector<BaseFinderSolidCacheEntry>& cache,
                                 unsigned long long& cachedGen,
                                 unsigned long long currentGen) {
    if (cachedGen == currentGen) return;
    if (env) {
        for (size_t i = 0; i < cache.size(); ++i) {
            if (cache[i].block) env->DeleteGlobalRef(cache[i].block);
        }
    }
    cache.clear();
    cachedGen = currentGen;
}

void SyncBaseFinderEmptyChunkGen(JNIEnv* env,
                                 jclass& cachedCls,
                                 unsigned long long& cachedGen,
                                 unsigned long long currentGen) {
    if (cachedGen == currentGen) return;
    if (env && cachedCls) {
        env->DeleteGlobalRef(cachedCls);
        cachedCls = nullptr;
    }
    cachedGen = currentGen;
}

} // namespace lc
