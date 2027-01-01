// modules/base_finder_189.cpp
// Legacy 1.8.9 JNI adapter for Base Finder (tile entities, entity clues,
// underground tunnel scan, per-world cache tag, and client-thread /rtp drain).

#include "base_finder_module.h"

#include "../jni_core/calamus_189.h"
#include "../jni_core/lookup.h"

#include <algorithm>
#include <cmath>
#include <unordered_map>
#include <utility>
#include <vector>

namespace lc {

namespace {

Mutex g_drainMtx18;
BaseFinderLegacyHost g_drainHost18;
jmethodID g_sendChatMsg18 = nullptr;

bool IsEmptyChunk18(JNIEnv* env, jobject chunkObj, const BaseFinderLegacyHost& host) {
    if (!env || !chunkObj) return true;
    BaseFinderRuntime& rt = *host.runtime;
    if (rt.emptyChunkClass && env->IsInstanceOf(chunkObj, rt.emptyChunkClass)) {
        return true;
    }
    jclass cls = env->GetObjectClass(chunkObj);
    if (!cls) {
        if (env->ExceptionCheck()) env->ExceptionClear();
        return false;
    }
    const std::string name = host.getClassName(env, cls);
    const bool isUnmappedCalamus = (name.find("net.minecraft.unmapped.") != std::string::npos);
    const bool isEmpty = (name.find("EmptyChunk") != std::string::npos) ||
                         calamus189::MatchesClass(name.c_str(), "net/minecraft/world/chunk/EmptyChunk") ||
                         isUnmappedCalamus;
    if (!isUnmappedCalamus && isEmpty && !rt.emptyChunkClass) {
        rt.emptyChunkClass = static_cast<jclass>(env->NewGlobalRef(cls));
    }
    env->DeleteLocalRef(cls);
    return isEmpty;
}

BaseBlockKind ClassifyTile18(JNIEnv* env, jobject te, int bx, int by, int bz,
                             const BaseFinderLegacyHost& host) {
    if (!env || !te) return BaseBlockKind::None;
    BaseFinderRuntime& rt = *host.runtime;
    jclass teCls = env->GetObjectClass(te);
    if (!teCls) {
        if (env->ExceptionCheck()) env->ExceptionClear();
        return BaseBlockKind::None;
    }

    BaseBlockKind kind = BaseBlockKind::None;
    bool cached = false;
    for (size_t i = 0; i < rt.classCache.size(); ++i) {
        if (rt.classCache[i].cls && env->IsSameObject(rt.classCache[i].cls, teCls)) {
            kind = rt.classCache[i].kind;
            cached = true;
            break;
        }
    }

    if (!cached) {
        const std::string clsName = host.getClassName(env, teCls);
        if (calamus189::MatchesClass(clsName.c_str(), "net/minecraft/tileentity/TileEntityChest")) {
            kind = BaseBlockKind::Chest;
        } else if (calamus189::MatchesClass(clsName.c_str(), "net/minecraft/tileentity/TileEntityEnderChest")) {
            kind = BaseBlockKind::EnderChest;
        } else {
            kind = ClassifyBaseBlockEntityClassName(clsName);
        }

        bool cacheResult = true;
        if (kind == BaseBlockKind::None) {
            std::string blockId;
            if (host.getBlockIdAt(env, bx, by, bz, &blockId) && !blockId.empty()) {
                kind = ClassifyBaseBlockId(blockId);
                if (kind == BaseBlockKind::TrappedChest) kind = BaseBlockKind::Chest;
            } else {
                cacheResult = false;
            }
        }
        if (cacheResult && rt.classCache.size() < 128) {
            jclass globalCls = static_cast<jclass>(env->NewGlobalRef(teCls));
            if (globalCls) rt.classCache.push_back({ globalCls, kind });
        }
    }
    env->DeleteLocalRef(teCls);

    if (kind == BaseBlockKind::Chest) {
        const BaseFinderPosKey pkey = { bx, by, bz };
        std::map<BaseFinderPosKey, bool>::const_iterator cit = rt.chestTrappedCache.find(pkey);
        if (cit != rt.chestTrappedCache.end()) {
            if (cit->second) kind = BaseBlockKind::TrappedChest;
        } else {
            std::string blockId;
            if (host.getBlockIdAt(env, bx, by, bz, &blockId)) {
                const bool isTrapped = ClassifyBaseBlockId(blockId) == BaseBlockKind::TrappedChest;
                if (rt.chestTrappedCache.size() >= 4096) rt.chestTrappedCache.clear();
                rt.chestTrappedCache[pkey] = isTrapped;
                if (isTrapped) kind = BaseBlockKind::TrappedChest;
            }
        }
    }
    return kind;
}

jobject g_activeMc18 = nullptr;

std::string ResolveWorldTag18(JNIEnv* env, jobject world) {
    if (!env || !g_activeMc18 || !world) return "";
    if (env->PushLocalFrame(64) < 0) { env->ExceptionClear(); return ""; }
    std::string serverPart;
    jclass mcCls = env->GetObjectClass(g_activeMc18);
    if (mcCls) {
        jmethodID mSingle = nullptr;
        EnsureMethodID(env, mcCls, &mSingle, {"isSingleplayer", "func_71356_B"}, "()Z");
        if (mSingle) {
            jboolean sp = env->CallBooleanMethod(g_activeMc18, mSingle);
            if (env->ExceptionCheck()) { env->ExceptionClear(); sp = JNI_FALSE; }
            if (sp == JNI_TRUE) serverPart = "singleplayer";
        }
        if (serverPart.empty()) {
            jmethodID mSrv = nullptr;
            EnsureMethodID(env, mcCls, &mSrv,
                {"getCurrentServerData", "func_147104_D"},
                "()Lnet/minecraft/client/multiplayer/ServerData;");
            if (mSrv) {
                jobject srv = env->CallObjectMethod(g_activeMc18, mSrv);
                if (env->ExceptionCheck()) { env->ExceptionClear(); srv = nullptr; }
                if (srv) {
                    jclass sCls = env->GetObjectClass(srv);
                    jfieldID fIp = nullptr;
                    if (sCls) {
                        EnsureFieldID(env, sCls, &fIp,
                            {"serverIP", "field_78845_b"}, "Ljava/lang/String;");
                    }
                    if (fIp) {
                        jstring jIp = static_cast<jstring>(env->GetObjectField(srv, fIp));
                        if (env->ExceptionCheck()) { env->ExceptionClear(); jIp = nullptr; }
                        if (jIp) {
                            const char* cIp = env->GetStringUTFChars(jIp, nullptr);
                            if (cIp) { serverPart = cIp; env->ReleaseStringUTFChars(jIp, cIp); }
                        }
                    }
                }
            }
        }
    }
    std::string dimPart = "ow";
    jclass wCls = env->GetObjectClass(world);
    if (wCls) {
        jfieldID fProv = nullptr;
        EnsureFieldID(env, wCls, &fProv,
            {"provider", "field_73011_w"}, "Lnet/minecraft/world/WorldProvider;");
        if (fProv) {
            jobject prov = env->GetObjectField(world, fProv);
            if (env->ExceptionCheck()) { env->ExceptionClear(); prov = nullptr; }
            if (prov) {
                jclass pCls = env->GetObjectClass(prov);
                jfieldID fDim = nullptr;
                if (pCls) {
                    EnsureFieldID(env, pCls, &fDim, {"dimensionId", "field_76574_g"}, "I");
                }
                if (fDim) {
                    const jint id = env->GetIntField(prov, fDim);
                    if (!env->ExceptionCheck()) {
                        if (id == -1) dimPart = "nether";
                        else if (id == 1) dimPart = "end";
                        else if (id == 0) dimPart = "ow";
                        else dimPart = "d" + std::to_string(id);
                    } else {
                        env->ExceptionClear();
                    }
                }
            }
        }
    }
    env->PopLocalFrame(nullptr);
    const std::string cleanSrv = SanitizeWorldTag(serverPart);
    if (cleanSrv.empty()) return "";
    return cleanSrv + "_" + dimPart;
}

BaseBlockKind ClassifyEntity18(JNIEnv* env, jobject ent, const BaseFinderLegacyHost& host) {
    if (!env || !ent) return BaseBlockKind::None;
    BaseFinderRuntime& rt = *host.runtime;
    jclass cls = env->GetObjectClass(ent);
    if (!cls) { if (env->ExceptionCheck()) env->ExceptionClear(); return BaseBlockKind::None; }
    for (size_t i = 0; i < rt.entityClassCache.size(); ++i) {
        if (rt.entityClassCache[i].cls && env->IsSameObject(rt.entityClassCache[i].cls, cls)) {
            const BaseBlockKind k = rt.entityClassCache[i].kind;
            env->DeleteLocalRef(cls);
            return k;
        }
    }
    const BaseBlockKind kind = ClassifyBaseEntityClassName(host.getClassName(env, cls));
    if (rt.entityClassCache.size() < 128) {
        jclass gcls = static_cast<jclass>(env->NewGlobalRef(cls));
        if (gcls) rt.entityClassCache.push_back({ gcls, kind });
    }
    env->DeleteLocalRef(cls);
    return kind;
}

uint8_t ClassifySolidBlock18(JNIEnv* env, jobject block, const BaseFinderLegacyHost& host) {
    if (!env || !block) return 2;
    BaseFinderRuntime& rt = *host.runtime;
    for (size_t i = 0; i < rt.solidCache.size(); ++i) {
        if (rt.solidCache[i].block && env->IsSameObject(rt.solidCache[i].block, block)) {
            return rt.solidCache[i].kind;
        }
    }
    uint8_t kind = 1;
    bool resolved = false;
    jclass bCls = env->GetObjectClass(block);
    if (bCls) {
        if (host.blockGetUnlocalizedName && !*host.blockGetUnlocalizedName) {
            EnsureMethodID(env, bCls, host.blockGetUnlocalizedName,
                {"getUnlocalizedName", "func_149732_F"}, "()Ljava/lang/String;");
        }
        if (host.blockGetUnlocalizedName && *host.blockGetUnlocalizedName) {
            jstring js = static_cast<jstring>(env->CallObjectMethod(block, *host.blockGetUnlocalizedName));
            if (env->ExceptionCheck()) { env->ExceptionClear(); js = nullptr; }
            if (js) {
                const char* cs = env->GetStringUTFChars(js, nullptr);
                const std::string id = BlockEspNormalizeId(cs ? cs : "");
                if (cs) env->ReleaseStringUTFChars(js, cs);
                env->DeleteLocalRef(js);
                if (!id.empty()) {
                    kind = ClassifyTunnelBlockId(id);
                    resolved = true;
                }
            }
        }
        env->DeleteLocalRef(bCls);
    }
    if (resolved && rt.solidCache.size() < 256) {
        jobject gblk = env->NewGlobalRef(block);
        if (gblk) rt.solidCache.push_back({ gblk, kind });
    }
    return kind;
}

void OnClientDrainMainThread18(JNIEnv* env, jclass helperClass) {
    (void)helperClass;
    if (!env) return;
    LockGuard dlk(g_drainMtx18);
    BaseFinderRuntime* rt = g_drainHost18.runtime;
    if (!rt || InterlockedExchange(&rt->rtpPending, 0) == 0) return;
    if (!g_drainHost18.mcInstance || !g_drainHost18.thePlayerField) {
        InterlockedExchange(&rt->rtpFailed, 1);
        return;
    }
    jobject player = env->GetObjectField(g_drainHost18.mcInstance, g_drainHost18.thePlayerField);
    if (env->ExceptionCheck() || !player) {
        if (env->ExceptionCheck()) env->ExceptionClear();
        InterlockedExchange(&rt->rtpFailed, 1);
        return;
    }
    if (!g_sendChatMsg18) {
        jclass pCls = env->GetObjectClass(player);
        if (pCls) {
            EnsureMethodID(env, pCls, &g_sendChatMsg18,
                {"sendChatMessage", "func_71165_d"}, "(Ljava/lang/String;)V");
            env->DeleteLocalRef(pCls);
        }
    }
    if (!g_sendChatMsg18) {
        env->DeleteLocalRef(player);
        InterlockedExchange(&rt->rtpFailed, 1);
        return;
    }
    jstring jCmd = env->NewStringUTF("/rtp");
    if (!jCmd) {
        if (env->ExceptionCheck()) env->ExceptionClear();
        InterlockedExchange(&rt->rtpFailed, 1);
        env->DeleteLocalRef(player);
        return;
    }
    env->CallVoidMethod(player, g_sendChatMsg18, jCmd);
    env->DeleteLocalRef(jCmd);
    if (env->ExceptionCheck()) {
        env->ExceptionClear();
        InterlockedExchange(&rt->rtpFailed, 1);
    }
    env->DeleteLocalRef(player);
}

bool ScheduleRtp18(JNIEnv* env) {
    LockGuard dlk(g_drainMtx18);
    if (!g_drainHost18.runtime || !g_drainHost18.runtime->drainRegistered ||
        !g_drainHost18.scheduleClientDrain) {
        return false;
    }
    return g_drainHost18.scheduleClientDrain(env);
}

} // namespace

void ResetBaseFinder189(JNIEnv* env, BaseFinderRuntime& rt, bool clearClasses,
                        const std::string& logPath) {
    {
        LockGuard dlk(g_drainMtx18);
        g_drainHost18 = BaseFinderLegacyHost();
        g_sendChatMsg18 = nullptr;
        g_activeMc18 = nullptr;
    }
    rt.resetAll(env, clearClasses, logPath);
}

void UpdateBaseFinder189(JNIEnv* env, const SharedConfig& cfg, const BaseFinderLegacyHost& host) {
    if (!env || !cfg.baseFinder || !host.runtime || !host.ctx || !host.logPath || !host.mcInstance) {
        return;
    }
    if (!host.theWorldField || !host.loadedTileEntityListField || !host.listSizeMethod ||
        !host.listGetMethod || !host.thePlayerField || !host.posXField || !host.posYField ||
        !host.posZField || !host.tileEntityPosField || !host.blockPosGetX ||
        !host.blockPosGetY || !host.blockPosGetZ) {
        return;
    }

    BaseFinderRuntime& rt = *host.runtime;
    LockGuard scanLk(rt.jniMutex);
    rt.persistEnabled = cfg.baseFinderPersist;
    {
        LockGuard dlk(g_drainMtx18);
        g_drainHost18 = host;
        g_activeMc18 = host.mcInstance;
    }

    if (env->ExceptionCheck()) { env->ExceptionClear(); return; }
    if (env->PushLocalFrame(256) < 0) { env->ExceptionClear(); return; }

    jobject world = env->GetObjectField(host.mcInstance, host.theWorldField);
    if (env->ExceptionCheck()) { env->ExceptionClear(); world = nullptr; }
    if (!world) { env->PopLocalFrame(nullptr); return; }

    const bool worldChanged = rt.handleWorldSwitch(env, world, *host.logPath, ResolveWorldTag18);
    if (worldChanged) {
        LockGuard dlk(g_drainMtx18);
        g_sendChatMsg18 = nullptr;
    }

    if (host.worldGetChunk && !*host.worldGetChunk) {
        jclass wcls = env->GetObjectClass(world);
        if (wcls) {
            EnsureMethodID(env, wcls, host.worldGetChunk,
                {"getChunkFromChunkCoords", "func_72964_e", "getChunk"},
                "(II)Lnet/minecraft/world/chunk/Chunk;");
            env->DeleteLocalRef(wcls);
        }
    }

    jobject player = env->GetObjectField(host.mcInstance, host.thePlayerField);
    if (env->ExceptionCheck()) { env->ExceptionClear(); player = nullptr; }
    if (!player) { env->PopLocalFrame(nullptr); return; }
    const double px = env->GetDoubleField(player, host.posXField);
    const double py = env->GetDoubleField(player, host.posYField);
    const double pz = env->GetDoubleField(player, host.posZField);
    if (env->ExceptionCheck()) { env->ExceptionClear(); env->PopLocalFrame(nullptr); return; }
    int hurtTime = 0;
    if (host.hurtTimeField) {
        hurtTime = env->GetIntField(player, host.hurtTimeField);
        if (env->ExceptionCheck()) { env->ExceptionClear(); hurtTime = 0; }
    }
    if (!std::isfinite(px) || !std::isfinite(py) || !std::isfinite(pz)) {
        env->PopLocalFrame(nullptr);
        return;
    }

    jobject tileList = env->GetObjectField(world, host.loadedTileEntityListField);
    if (env->ExceptionCheck()) { env->ExceptionClear(); tileList = nullptr; }
    if (!tileList) { env->PopLocalFrame(nullptr); return; }

    const int size = env->CallIntMethod(tileList, host.listSizeMethod);
    if (env->ExceptionCheck() || size < 0) {
        if (env->ExceptionCheck()) env->ExceptionClear();
        env->PopLocalFrame(nullptr);
        return;
    }

    BaseFinderSettings settings;
    settings.rangeChunks = ClampBaseFinderRange(cfg.baseFinderRange);
    settings.minScore = ClampBaseFinderMinScore(cfg.baseFinderMinScore);
    settings.minSpawnDist = ClampBaseFinderMinSpawnDist(cfg.baseFinderMinSpawnDist);
    settings.ignoreNatural = cfg.baseFinderIgnoreNatural;

    const int pcx = static_cast<int>(std::floor(px)) >> 4;
    const int pcz = static_cast<int>(std::floor(pz)) >> 4;
    const DWORD nowMs = GetTickCount();

    const bool wasLoaded = rt.loadedCacheForWorld;
    if (cfg.baseFinderPersist && !wasLoaded) {
        rt.loadCacheForWorld(*host.logPath, settings, px, py, pz);
    }
    const bool cacheLoaded = (!wasLoaded && rt.loadedCacheForWorld);
    bool settingsChanged = false;
    {
        LockGuard lk(rt.mutex);
        settingsChanged = rt.syncSettingsLocked(settings);
    }

    bool scanOk = true;
    std::unordered_map<uint64_t, std::vector<BaseObservation> > byChunk;
    for (int i = 0; i < size; ++i) {
        jobject te = env->CallObjectMethod(tileList, host.listGetMethod, i);
        if (env->ExceptionCheck()) { env->ExceptionClear(); scanOk = false; break; }
        if (!te) continue;

        jobject posObj = env->GetObjectField(te, host.tileEntityPosField);
        if (env->ExceptionCheck()) { env->ExceptionClear(); posObj = nullptr; scanOk = false; }
        if (!posObj) { env->DeleteLocalRef(te); continue; }

        const int bx = env->CallIntMethod(posObj, host.blockPosGetX);
        const int by = env->CallIntMethod(posObj, host.blockPosGetY);
        const int bz = env->CallIntMethod(posObj, host.blockPosGetZ);
        env->DeleteLocalRef(posObj);
        if (env->ExceptionCheck()) {
            env->ExceptionClear();
            env->DeleteLocalRef(te);
            scanOk = false;
            continue;
        }

        const int ccx = bx >> 4;
        const int ccz = bz >> 4;
        const int dx = ccx - pcx;
        const int dz = ccz - pcz;
        if (dx < -settings.rangeChunks || dx > settings.rangeChunks ||
            dz < -settings.rangeChunks || dz > settings.rangeChunks) {
            env->DeleteLocalRef(te);
            continue;
        }

        const BaseBlockKind kind = ClassifyTile18(env, te, bx, by, bz, host);
        env->DeleteLocalRef(te);
        if (kind == BaseBlockKind::None) continue;

        BaseObservation obs;
        obs.x = bx; obs.y = by; obs.z = bz; obs.kind = kind;
        byChunk[BaseChunkKey(ccx, ccz)].push_back(obs);
    }

    std::vector<std::pair<int, int> > confirmedEmptyChunks;
    if (scanOk && host.worldGetChunk && *host.worldGetChunk) {
        std::vector<std::pair<int, int> > candidates;
        {
            LockGuard lk(rt.mutex);
            for (int dx = -settings.rangeChunks; dx <= settings.rangeChunks; ++dx) {
                for (int dz = -settings.rangeChunks; dz <= settings.rangeChunks; ++dz) {
                    const int ccx = pcx + dx;
                    const int ccz = pcz + dz;
                    if (byChunk.find(BaseChunkKey(ccx, ccz)) == byChunk.end() &&
                        rt.tracker.hasRememberedChunk(ccx, ccz)) {
                        candidates.push_back(std::make_pair(ccx, ccz));
                    }
                }
            }
        }
        for (size_t i = 0; i < candidates.size(); ++i) {
            jobject chunk = env->CallObjectMethod(
                world, *host.worldGetChunk, candidates[i].first, candidates[i].second);
            if (env->ExceptionCheck()) { env->ExceptionClear(); chunk = nullptr; continue; }
            if (chunk && !IsEmptyChunk18(env, chunk, host)) {
                confirmedEmptyChunks.push_back(candidates[i]);
            }
            if (chunk) env->DeleteLocalRef(chunk);
        }
    }
    env->PopLocalFrame(nullptr);

    if (settings.ignoreNatural && scanOk) {
        for (std::unordered_map<uint64_t, std::vector<BaseObservation> >::iterator it = byChunk.begin();
             it != byChunk.end(); ++it) {
            if (!BaseObservationShouldProbeSupport(it->second, true)) continue;
            int probes = 0;
            for (size_t k = 0; k < it->second.size() && probes < 6; ++k) {
                if (!IsSupportProbeCandidate(it->second[k].kind)) continue;
                std::string belowId;
                if (host.getBlockIdAt(env, it->second[k].x, it->second[k].y - 1, it->second[k].z, &belowId)) {
                    it->second[k].naturalSupport = IsNaturalSupportBlockId(belowId);
                }
                ++probes;
            }
        }
    }

    bool dataChanged = false;
    if (cfg.baseFinderEntities && host.loadedEntityListField) {
        if (env->PushLocalFrame(64) >= 0) {
            jobject w2 = env->GetObjectField(host.mcInstance, host.theWorldField);
            if (env->ExceptionCheck()) { env->ExceptionClear(); w2 = nullptr; }
            jobject eList = w2 ? env->GetObjectField(w2, host.loadedEntityListField) : nullptr;
            if (env->ExceptionCheck()) { env->ExceptionClear(); eList = nullptr; }
            const int eSize = eList ? env->CallIntMethod(eList, host.listSizeMethod) : -1;
            if (env->ExceptionCheck()) { env->ExceptionClear(); }
            else if (eSize >= 0 && eSize <= 4096) {
                std::unordered_map<uint64_t, std::vector<BaseObservation> > entByChunk;
                bool entScanOk = true;
                for (int i = 0; i < eSize; ++i) {
                    jobject ent = env->CallObjectMethod(eList, host.listGetMethod, i);
                    if (env->ExceptionCheck()) { env->ExceptionClear(); entScanOk = false; break; }
                    if (!ent) continue;
                    const BaseBlockKind kind = ClassifyEntity18(env, ent, host);
                    if (kind != BaseBlockKind::None) {
                        const double ex = env->GetDoubleField(ent, host.posXField);
                        const double ey = env->GetDoubleField(ent, host.posYField);
                        const double ez = env->GetDoubleField(ent, host.posZField);
                        if (!env->ExceptionCheck() &&
                            std::isfinite(ex) && std::isfinite(ey) && std::isfinite(ez)) {
                            const int bx = static_cast<int>(std::floor(ex));
                            const int by = static_cast<int>(std::floor(ey));
                            const int bz = static_cast<int>(std::floor(ez));
                            const int ccx = bx >> 4;
                            const int ccz = bz >> 4;
                            const int dx = ccx - pcx;
                            const int dz = ccz - pcz;
                            if (dx >= -settings.rangeChunks && dx <= settings.rangeChunks &&
                                dz >= -settings.rangeChunks && dz <= settings.rangeChunks) {
                                BaseObservation o;
                                o.x = bx; o.y = by; o.z = bz; o.kind = kind;
                                entByChunk[BaseChunkKey(ccx, ccz)].push_back(o);
                            }
                        } else if (env->ExceptionCheck()) {
                            env->ExceptionClear();
                        }
                    }
                    env->DeleteLocalRef(ent);
                }
                if (entScanOk) {
                    LockGuard lk(rt.mutex);
                    if (rt.tracker.replaceEntitiesInRange(
                            entByChunk, pcx, pcz, settings.rangeChunks,
                            static_cast<unsigned int>(nowMs), settings)) {
                        dataChanged = true;
                    }
                }
            }
            env->PopLocalFrame(nullptr);
        } else {
            env->ExceptionClear();
        }
    }

    if (cfg.baseFinderTunnels && host.worldGetChunk && *host.worldGetChunk &&
        host.chunkGetStorageArray && host.storageGet && host.blockStateGetBlock) {
        const int tunnelRange = (std::min)(settings.rangeChunks, 6);
        std::vector<std::pair<int, int> > tOrder;
        BuildBaseFinderChunkOffsets(tunnelRange, tOrder);
        for (size_t ti = 0; ti < tOrder.size(); ++ti) {
            const int tcx = pcx + tOrder[ti].first;
            const int tcz = pcz + tOrder[ti].second;
            const uint64_t tkey = BaseChunkKey(tcx, tcz);
            std::unordered_map<uint64_t, DWORD>::const_iterator lit = rt.tunnelLastMs.find(tkey);
            if (lit != rt.tunnelLastMs.end() && static_cast<DWORD>(nowMs - lit->second) < 30000u) {
                continue;
            }

            if (env->PushLocalFrame(64) < 0) { env->ExceptionClear(); break; }
            jobject w2 = env->GetObjectField(host.mcInstance, host.theWorldField);
            if (env->ExceptionCheck() || !w2) {
                if (env->ExceptionCheck()) env->ExceptionClear();
                env->PopLocalFrame(nullptr);
                break;
            }
            jobject chunk = env->CallObjectMethod(w2, *host.worldGetChunk, tcx, tcz);
            if (env->ExceptionCheck() || !chunk || IsEmptyChunk18(env, chunk, host)) {
                if (env->ExceptionCheck()) env->ExceptionClear();
                env->PopLocalFrame(nullptr);
                continue;
            }
            if (!*host.chunkGetStorageArray) {
                jclass ccls = env->GetObjectClass(chunk);
                if (ccls) {
                    EnsureMethodID(env, ccls, host.chunkGetStorageArray,
                        {"getBlockStorageArray", "func_76587_i"},
                        "()[Lnet/minecraft/world/chunk/storage/ExtendedBlockStorage;");
                    env->DeleteLocalRef(ccls);
                }
            }
            if (!*host.chunkGetStorageArray) {
                env->PopLocalFrame(nullptr);
                break;
            }
            jobjectArray storages = static_cast<jobjectArray>(
                env->CallObjectMethod(chunk, *host.chunkGetStorageArray));
            if (env->ExceptionCheck() || !storages) {
                if (env->ExceptionCheck()) env->ExceptionClear();
                env->PopLocalFrame(nullptr);
                break;
            }
            const int baseY = 6;
            const int height = 44;
            std::vector<uint8_t> grid(static_cast<size_t>(16 * 16 * height), 1);
            const jsize nsec = env->GetArrayLength(storages);
            bool scannedAnySection = false;
            for (jsize si = 0; si < nsec; ++si) {
                const int secMinY = static_cast<int>(si) * 16;
                const int secMaxY = secMinY + 16;
                if (secMaxY <= baseY || secMinY >= baseY + height) continue;
                jobject sec = env->GetObjectArrayElement(storages, si);
                if (env->ExceptionCheck()) { env->ExceptionClear(); continue; }
                const int yStart = (std::max)(0, baseY - secMinY);
                const int yEnd = (std::min)(16, baseY + height - secMinY);
                if (!sec) {
                    scannedAnySection = true;
                    for (int ly = yStart; ly < yEnd; ++ly) {
                        const int gy = secMinY + ly - baseY;
                        for (int lz = 0; lz < 16; ++lz)
                            for (int lx = 0; lx < 16; ++lx)
                                grid[static_cast<size_t>((gy * 16 + lz) * 16 + lx)] = 0;
                    }
                    continue;
                }
                if (!*host.storageGet) {
                    jclass scls = env->GetObjectClass(sec);
                    if (scls) {
                        EnsureMethodID(env, scls, host.storageGet,
                            {"get", "func_177485_a"},
                            "(III)Lnet/minecraft/block/state/IBlockState;");
                        env->DeleteLocalRef(scls);
                    }
                }
                if (!*host.storageGet) {
                    env->DeleteLocalRef(sec);
                    scannedAnySection = false;
                    break;
                }
                scannedAnySection = true;
                for (int ly = yStart; ly < yEnd; ++ly) {
                    const int gy = secMinY + ly - baseY;
                    for (int lz = 0; lz < 16; ++lz) {
                        for (int lx = 0; lx < 16; ++lx) {
                            jobject st = env->CallObjectMethod(sec, *host.storageGet, lx, ly, lz);
                            if (env->ExceptionCheck() || !st) {
                                if (env->ExceptionCheck()) env->ExceptionClear();
                                continue;
                            }
                            if (!*host.blockStateGetBlock) {
                                jclass stcls = env->GetObjectClass(st);
                                if (stcls) {
                                    EnsureMethodID(env, stcls, host.blockStateGetBlock,
                                        {"getBlock", "func_177230_c"},
                                        "()Lnet/minecraft/block/Block;");
                                    env->DeleteLocalRef(stcls);
                                }
                            }
                            if (!*host.blockStateGetBlock) {
                                env->DeleteLocalRef(st);
                                continue;
                            }
                            jobject blk = env->CallObjectMethod(st, *host.blockStateGetBlock);
                            if (env->ExceptionCheck() || !blk) {
                                if (env->ExceptionCheck()) env->ExceptionClear();
                                env->DeleteLocalRef(st);
                                continue;
                            }
                            grid[static_cast<size_t>((gy * 16 + lz) * 16 + lx)] =
                                ClassifySolidBlock18(env, blk, host);
                            env->DeleteLocalRef(blk);
                            env->DeleteLocalRef(st);
                        }
                    }
                }
                env->DeleteLocalRef(sec);
            }
            env->PopLocalFrame(nullptr);
            if (!scannedAnySection) break;
            if (rt.tunnelLastMs.size() >= 1024) rt.tunnelLastMs.clear();
            rt.tunnelLastMs[tkey] = nowMs;
            const BaseTunnelSummary ts = DetectChunkTunnels(grid, height, tcx * 16, baseY, tcz * 16);
            {
                LockGuard lk(rt.mutex);
                if (rt.tracker.upsertChunkTunnels(
                        tcx, tcz, ts.count, ts.centerX, ts.centerY, ts.centerZ,
                        ts.bounds, static_cast<unsigned int>(nowMs), settings)) {
                    dataChanged = true;
                }
            }
            break;
        }
    }

    if (scanOk) {
        LockGuard lk(rt.mutex);
        for (std::unordered_map<uint64_t, std::vector<BaseObservation> >::const_iterator it = byChunk.begin();
             it != byChunk.end(); ++it) {
            if (rt.tracker.upsertChunk(
                    BaseChunkKeyX(it->first), BaseChunkKeyZ(it->first),
                    it->second, static_cast<unsigned int>(nowMs), settings)) {
                dataChanged = true;
            }
        }
        for (size_t i = 0; i < confirmedEmptyChunks.size(); ++i) {
            if (rt.tracker.removeEmptyInRangeChunk(
                    confirmedEmptyChunks[i].first, confirmedEmptyChunks[i].second,
                    static_cast<unsigned int>(nowMs))) {
                dataChanged = true;
            }
        }
    }

    if (cfg.baseFinderAutoRtp && host.isSessionHelperLoaded &&
        host.isSessionHelperLoaded() && host.registerClientDrain) {
        LockGuard dlk(g_drainMtx18);
        if (!rt.drainRegistered) {
            rt.drainRegistered = host.registerClientDrain(env, OnClientDrainMainThread18);
        }
    }

    rt.finalizeTick(*host.ctx, cfg, settings, *host.logPath,
                    dataChanged, worldChanged || cacheLoaded, settingsChanged,
                    px, py, pz, nowMs, host.screenOpen, 20.0f, false, hurtTime,
                    ScheduleRtp18, env);
}

} // namespace lc
