#pragma once

// modules/base_finder_module.h
// Shared runtime, persistence, Auto-RTP, alert, and CSV coordination for Base Finder,
// plus thin versioned JNI entry points implemented in base_finder_189.cpp and
// base_finder_121.cpp so bridge.cpp and bridge_261.cpp stay slim.

#include "../base_finder_common.h"
#include "../base_finder_extras.h"
#include "../base_finder_signals.h"
#include "../bridge_config.h"
#include "../game/bridge_context.h"
#include "../win_sync.h"

#include <jni.h>
#include <windows.h>

#include <map>
#include <string>
#include <unordered_map>
#include <vector>

namespace lc {

struct BaseFinderClassCacheEntry {
    jclass cls;
    BaseBlockKind kind;
};

struct BaseFinderSolidCacheEntry {
    jobject block;
    uint8_t kind;
};

struct BaseFinderPosKey {
    int x;
    int y;
    int z;
    bool operator<(const BaseFinderPosKey& o) const {
        if (x != o.x) return x < o.x;
        if (y != o.y) return y < o.y;
        return z < o.z;
    }
};

struct BaseFinderChunkSignalState {
    BaseCounts sectionCounts;
    BaseBounds3i sectionBounds;
    double sectionWX = 0.0;
    double sectionWY = 0.0;
    double sectionWZ = 0.0;
    double sectionW = 0.0;
    int amethystHeat = 0;
    int lightAnomalies = 0;
    BaseBounds3i lightBounds;
    double lightWX = 0.0;
    double lightWY = 0.0;
    double lightWZ = 0.0;
    double lightW = 0.0;
};

struct BaseFinderRuntime {
    BaseFinderTracker tracker;
    std::vector<BaseSite> sites;
    Mutex mutex;
    Mutex jniMutex;
    volatile LONG siteCount = 0;
    volatile LONG resetPending = 0;

    jobject lastWorld = nullptr;
    std::vector<BaseFinderClassCacheEntry> classCache;
    unsigned long long classCacheGen = 0;
    std::vector<BaseFinderClassCacheEntry> entityClassCache;
    unsigned long long entityClassCacheGen = 0;
    std::vector<BaseFinderSolidCacheEntry> solidCache;
    unsigned long long solidCacheGen = 0;
    jclass emptyChunkClass = nullptr;
    unsigned long long emptyChunkClassGen = 0;
    std::map<BaseFinderPosKey, bool> chestTrappedCache;

    int lastMinScore = -1;
    bool lastIgnoreNatural = true;
    std::string worldTag;
    bool cacheDirty = false;
    bool persistEnabled = true;
    bool loadedCacheForWorld = false;
    DWORD lastSaveMs = 0;
    std::unordered_map<uint64_t, DWORD> tunnelLastMs;
    std::unordered_map<uint64_t, DWORD> sectionLastMs;
    std::unordered_map<uint64_t, DWORD> lightLastMs;
    std::unordered_map<uint64_t, std::vector<BaseObservation> > chunkBeMarkers;
    std::unordered_map<uint64_t, std::vector<BaseObservation> > chunkEntMarkers;
    std::unordered_map<uint64_t, std::vector<BaseSignalCell> > chunkSignalCells;
    std::unordered_map<uint64_t, std::vector<LightEdgePos> > chunkLightHits;
    std::unordered_map<uint64_t, BaseFinderChunkSignalState> chunkSignalState;
    BaseAmethystHeatTracker amethystHeat;
    std::vector<uint64_t> lastAmethystPeakKeys;
    bool isDonutFolia = false;
    bool brandCheckedForWorld = false;
    int brandCheckAttempts = 0;
    bool paletteDiagLogged = false;
    bool lightDiagLogged = false;
    bool lastSectionClues = false;
    bool lastLightScan = false;
    bool lastGrowthClues = false;
    bool liveMarkersDirty = false;
    std::vector<BaseLiveMarker> liveMarkers;
    bool liveMarkersLimited = false;
    DWORD lastLiveRebuildMs = 0;

    BaseFinderRtpController rtp;
    bool autoRtpWasEnabled = false;
    volatile LONG rtpPending = 0;
    volatile LONG rtpFailed = 0;
    bool drainRegistered = false;

    void clearData();
    void flushCacheLocked(const std::string& logPath);
    void releaseClassCachesLocked(JNIEnv* env);
    void resetAll(JNIEnv* env, bool clearClasses, const std::string& logPath);

    bool handleWorldSwitch(JNIEnv* env, jobject worldObj, const std::string& logPath,
                           std::string (*resolveWorldTag)(JNIEnv*, jobject));
    void loadCacheForWorld(const std::string& logPath, const BaseFinderSettings& settings,
                           double px, double py, double pz);
    bool syncSettingsLocked(const BaseFinderSettings& settings);

    void finalizeTick(game::BridgeContext& ctx,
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
                      JNIEnv* env);

    void snapshotRenderSites(double camX, double camY, double camZ,
                             std::vector<BaseSite>& outSites);
    void rebuildLiveMarkersLocked(double eyeX, double eyeY, double eyeZ,
                                  const SharedConfig& cfg, DWORD nowMs);
    void snapshotLiveMarkers(std::vector<BaseLiveMarker>& outMarkers, bool& outLimited);
};

// Removes stale global refs from a generation-gated class cache when mappings reload.
void SyncBaseFinderClassCacheGen(JNIEnv* env,
                                 std::vector<BaseFinderClassCacheEntry>& cache,
                                 unsigned long long& cachedGen,
                                 unsigned long long currentGen);

void SyncBaseFinderSolidCacheGen(JNIEnv* env,
                                 std::vector<BaseFinderSolidCacheEntry>& cache,
                                 unsigned long long& cachedGen,
                                 unsigned long long currentGen);

void SyncBaseFinderEmptyChunkGen(JNIEnv* env,
                                 jclass& cachedCls,
                                 unsigned long long& cachedGen,
                                 unsigned long long currentGen);

struct BaseFinderLegacyHost {
    BaseFinderRuntime* runtime = nullptr;
    game::BridgeContext* ctx = nullptr;
    const std::string* logPath = nullptr;
    jobject mcInstance = nullptr;
    jfieldID theWorldField = nullptr;
    jfieldID thePlayerField = nullptr;
    jfieldID loadedTileEntityListField = nullptr;
    jfieldID loadedEntityListField = nullptr;
    jfieldID tileEntityPosField = nullptr;
    jfieldID posXField = nullptr;
    jfieldID posYField = nullptr;
    jfieldID posZField = nullptr;
    jfieldID hurtTimeField = nullptr;
    jmethodID listSizeMethod = nullptr;
    jmethodID listGetMethod = nullptr;
    jmethodID blockPosGetX = nullptr;
    jmethodID blockPosGetY = nullptr;
    jmethodID blockPosGetZ = nullptr;
    jmethodID* worldGetChunk = nullptr;
    jmethodID* chunkGetStorageArray = nullptr;
    jmethodID* storageGet = nullptr;
    jmethodID* blockStateGetBlock = nullptr;
    jmethodID* blockGetUnlocalizedName = nullptr;
    bool screenOpen = false;
    std::string (*getClassName)(JNIEnv*, jclass) = nullptr;
    bool (*getBlockIdAt)(JNIEnv*, int, int, int, std::string*) = nullptr;
    bool (*isSessionHelperLoaded)() = nullptr;
    bool (*registerClientDrain)(JNIEnv*, void (*)(JNIEnv*, jclass)) = nullptr;
    bool (*scheduleClientDrain)(JNIEnv*) = nullptr;
};

void UpdateBaseFinder189(JNIEnv* env, const SharedConfig& cfg, const BaseFinderLegacyHost& host);
void ResetBaseFinder189(JNIEnv* env, BaseFinderRuntime& rt, bool clearClasses,
                        const std::string& logPath);

struct BaseFinderModernHost {
    BaseFinderRuntime* runtime = nullptr;
    game::BridgeContext* ctx = nullptr;
    const std::string* logPath = nullptr;
    jobject mcInstance = nullptr;
    double camX = 0.0;
    double camY = 0.0;
    double camZ = 0.0;
    bool screenOpen = false;
    float health = 20.0f;
    bool healthValid = false;

    const jfieldID* worldField = nullptr;
    const jfieldID* playerField = nullptr;
    const jfieldID* chunkBlockEntitiesMapField = nullptr;
    const jfieldID* beBlockPosField = nullptr;
    const jclass* javaHashMapClass = nullptr;
    const jfieldID* javaHashMapTableField = nullptr;
    const jfieldID* javaHMNodeValueField = nullptr;
    const jfieldID* javaHMNodeNextField = nullptr;
    const jfieldID* javaHMNodeKeyField = nullptr;
    const jclass* blockPosClass = nullptr;
    const jmethodID* worldGetChunkMethod = nullptr;
    const jmethodID* beGetPos = nullptr;
    const jmethodID* beGetCachedState = nullptr;
    const jmethodID* stateGetBlock = nullptr;
    const jmethodID* blockGetTranslationKey = nullptr;
    jmethodID* clientWorldGetEntities = nullptr;
    jmethodID* iterableIterator = nullptr;
    jmethodID* iteratorHasNext = nullptr;
    jmethodID* iteratorNext = nullptr;
    const jmethodID* getX = nullptr;
    const jmethodID* getY = nullptr;
    const jmethodID* getZ = nullptr;
    const jmethodID* chunkGetSectionArray = nullptr;
    const jmethodID* sectionGetBlockState = nullptr;
    const jmethodID* sectionIsEmpty = nullptr;
    const jmethodID* worldGetBottomY = nullptr;

    unsigned long long (*currentMappingGen)() = nullptr;
    bool (*isWorldTransitionActive)() = nullptr;
    std::string (*getClassName)(JNIEnv*, jclass) = nullptr;
    void (*ensureChestStateCaches)(JNIEnv*, jobject) = nullptr;
    void (*ensureChunkBEMap)(JNIEnv*, jobject) = nullptr;
    void (*ensureBlockPosCache)(JNIEnv*, jobject) = nullptr;
    bool (*readBlockPosCoords)(JNIEnv*, jobject, double&, double&, double&) = nullptr;
    void (*ensureSectionMappings)(JNIEnv*, jobject, jobject) = nullptr;
    bool (*getBlockAtIsNonAir)(JNIEnv*, int, int, int, std::string*) = nullptr;
    void (*setClientDrainHook)(void (*)(JNIEnv*)) = nullptr;
    bool (*scheduleClientDrain)(JNIEnv*) = nullptr;
    jclass (*loadGameClass)(JNIEnv*, const char*) = nullptr;
    void (*logFn)(const std::string&) = nullptr;
};

void UpdateBaseFinder121(JNIEnv* env, const SharedConfig& cfg, const BaseFinderModernHost& host);
void ResetBaseFinder121(JNIEnv* env, BaseFinderRuntime& rt, bool clearClasses,
                        const std::string& logPath,
                        void (*setClientDrainHook)(void (*)(JNIEnv*)));

} // namespace lc
