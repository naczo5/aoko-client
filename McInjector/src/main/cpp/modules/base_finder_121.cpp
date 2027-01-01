// modules/base_finder_121.cpp
// Modern 1.21.x / 26.x JNI adapter for Base Finder (HashMap.table/iterator BE scan,
// entity clues, underground tunnel scan, per-world cache tag, and client-thread /rtp drain).

#include "base_finder_module.h"

#include "../jni_core/lookup.h"

#include <algorithm>
#include <cmath>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

namespace lc {

namespace {

Mutex g_drainMtx121;
BaseFinderModernHost g_drainHost121;
jfieldID g_bfPlayerConnField121 = nullptr;
jmethodID g_bfSendCmdMethod121 = nullptr;
jmethodID g_bfServerBrandMethod121 = nullptr;
unsigned long long g_bfRtpMappingGen121 = 0;
jobject g_activeMc121 = nullptr;

// Cached palette / light / signal-block mappings (cleared on mapping generation change).
struct SignalBlockCacheEntry {
    jobject block;
    BaseBlockKind kind;
    uint8_t flags; // bit0=air, bit1=budStage1..3 in bits 1..2, bit3=honeyNest
};

struct ExtendedMappings121 {
    unsigned long long gen = 0;
    std::vector<SignalBlockCacheEntry> blockCache;
    bool paletteAttempted = false;
    bool paletteReady = false;
    jfieldID secStatesField = nullptr;
    jfieldID containerDataField = nullptr;
    jfieldID dataPaletteField = nullptr;
    jmethodID palGetSize = nullptr;
    jmethodID palValueFor = nullptr;

    bool honeyAttempted = false;
    jobject honeyLevelProp = nullptr;
    jmethodID stateHasProp = nullptr;
    jmethodID stateGetProp = nullptr;
    jmethodID intVal = nullptr;

    bool facingAttempted = false;
    jobject facingProp = nullptr;
    jmethodID dirGetStepX = nullptr;
    jmethodID dirGetStepY = nullptr;
    jmethodID dirGetStepZ = nullptr;
    jmethodID dirGetOpposite = nullptr;

    bool lightAttempted = false;
    bool lightReady = false;
    jmethodID worldGetLightEngine = nullptr;
    jmethodID lightGetLayerListener = nullptr;
    jobject lightLayerBlock = nullptr;
    jclass sectionPosClass = nullptr;
    jmethodID sectionPosOf = nullptr;
    jmethodID listenerGetDataLayer = nullptr;
    jmethodID dataLayerIsEmpty = nullptr;
    jmethodID dataLayerGetData = nullptr;

    void clear(JNIEnv* env) {
        if (env) {
            for (size_t i = 0; i < blockCache.size(); ++i) {
                if (blockCache[i].block) env->DeleteGlobalRef(blockCache[i].block);
            }
            if (honeyLevelProp) env->DeleteGlobalRef(honeyLevelProp);
            if (facingProp) env->DeleteGlobalRef(facingProp);
            if (lightLayerBlock) env->DeleteGlobalRef(lightLayerBlock);
            if (sectionPosClass) env->DeleteGlobalRef(sectionPosClass);
        }
        blockCache.clear();
        honeyLevelProp = nullptr;
        facingProp = nullptr;
        lightLayerBlock = nullptr;
        sectionPosClass = nullptr;
        paletteAttempted = paletteReady = false;
        honeyAttempted = facingAttempted = false;
        lightAttempted = lightReady = false;
        secStatesField = containerDataField = dataPaletteField = nullptr;
        palGetSize = palValueFor = nullptr;
        stateHasProp = stateGetProp = intVal = nullptr;
        dirGetStepX = dirGetStepY = dirGetStepZ = dirGetOpposite = nullptr;
        worldGetLightEngine = lightGetLayerListener = nullptr;
        sectionPosOf = listenerGetDataLayer = dataLayerIsEmpty = dataLayerGetData = nullptr;
        gen = 0;
    }
};

ExtendedMappings121 g_extMap121;

void SyncExtMapGen121(JNIEnv* env, unsigned long long curGen) {
    if (g_extMap121.gen != curGen) {
        g_extMap121.clear(env);
        g_extMap121.gen = curGen;
    }
}

void LogBfOnce121(const BaseFinderModernHost& host, bool& flag, const std::string& msg) {
    if (flag || !host.logFn) return;
    flag = true;
    host.logFn(msg);
}

std::string ReadFieldName121(JNIEnv* env, jobject fieldObj, jmethodID mName) {
    jstring jf = static_cast<jstring>(env->CallObjectMethod(fieldObj, mName));
    if (env->ExceptionCheck()) { env->ExceptionClear(); return ""; }
    if (!jf) return "";
    const char* cs = env->GetStringUTFChars(jf, nullptr);
    std::string out = cs ? cs : "";
    if (cs) env->ReleaseStringUTFChars(jf, cs);
    env->DeleteLocalRef(jf);
    return out;
}

jclass FindGameClass121(JNIEnv* env, const BaseFinderModernHost& host,
                       std::initializer_list<const char*> names) {
    if (!env || !host.loadGameClass) return nullptr;
    for (const char* name : names) {
        if (!name) continue;
        jclass cls = host.loadGameClass(env, name);
        if (env->ExceptionCheck()) { env->ExceptionClear(); cls = nullptr; }
        if (cls) return cls;
    }
    return nullptr;
}

void PruneTimestampMap121(std::unordered_map<uint64_t, DWORD>& map, DWORD nowMs,
                          DWORD staleMs, size_t maxEntries) {
    if (map.size() < maxEntries) return;
    for (std::unordered_map<uint64_t, DWORD>::iterator it = map.begin(); it != map.end(); ) {
        if (static_cast<DWORD>(nowMs - it->second) >= staleMs) it = map.erase(it);
        else ++it;
    }
    if (map.size() >= maxEntries) {
        size_t drop = map.size() / 2;
        for (std::unordered_map<uint64_t, DWORD>::iterator it = map.begin();
             it != map.end() && drop > 0; --drop) {
            it = map.erase(it);
        }
    }
}

bool RecomputeChunkSignalLocked121(BaseFinderRuntime& rt, int cx, int cz,
                                   unsigned int nowMs, const BaseFinderSettings& settings) {
    const uint64_t key = BaseChunkKey(cx, cz);
    std::unordered_map<uint64_t, BaseFinderChunkSignalState>::iterator it =
        rt.chunkSignalState.find(key);
    if (it == rt.chunkSignalState.end()) {
        return rt.tracker.upsertChunkSignals(
            cx, cz, BaseCounts(), cx * 16.0 + 8.0, 0.0, cz * 16.0 + 8.0,
            BaseBounds3i(), nowMs, settings);
    }
    const BaseFinderChunkSignalState& st = it->second;
    BaseCounts merged = st.sectionCounts;
    merged.amethystHeat = st.amethystHeat;
    merged.lightAnomalies = st.lightAnomalies;
    BaseBounds3i bounds;
    bounds.merge(st.sectionBounds);
    bounds.merge(st.lightBounds);
    if (st.amethystHeat > 0) bounds.include(cx * 16 + 8, -20, cz * 16 + 8);
    double sumWX = st.sectionWX + st.lightWX;
    double sumWY = st.sectionWY + st.lightWY;
    double sumWZ = st.sectionWZ + st.lightWZ;
    double sumW = st.sectionW + st.lightW;
    if (st.amethystHeat > 0) {
        const double aw = static_cast<double>((std::min)(st.amethystHeat, 10));
        sumWX += (cx * 16.0 + 8.0) * aw;
        sumWY += (-20.0) * aw;
        sumWZ += (cz * 16.0 + 8.0) * aw;
        sumW += aw;
    }
    if (!merged.hasExtendedSignal()) {
        rt.chunkSignalState.erase(it);
    }
    const double cxw = sumW > 0.0 ? sumWX / sumW : (cx * 16.0 + 8.0);
    const double cyw = sumW > 0.0 ? sumWY / sumW : 0.0;
    const double czw = sumW > 0.0 ? sumWZ / sumW : (cz * 16.0 + 8.0);
    return rt.tracker.upsertChunkSignals(cx, cz, merged, cxw, cyw, czw, bounds, nowMs, settings);
}

void EvictDistantLiveCaches121(BaseFinderRuntime& rt, int pcx, int pcz,
                               int keepRadius, int amethystKeepRadius) {
    auto tooFar = [pcx, pcz, keepRadius](uint64_t key) -> bool {
        const int dx = BaseChunkKeyX(key) - pcx;
        const int dz = BaseChunkKeyZ(key) - pcz;
        return dx < -keepRadius || dx > keepRadius || dz < -keepRadius || dz > keepRadius;
    };
    {
        LockGuard lk(rt.mutex);
        if (rt.chunkBeMarkers.size() > 256) {
            for (auto it = rt.chunkBeMarkers.begin(); it != rt.chunkBeMarkers.end(); ) {
                if (tooFar(it->first)) {
                    it = rt.chunkBeMarkers.erase(it);
                    rt.liveMarkersDirty = true;
                } else ++it;
            }
        }
        if (rt.chunkEntMarkers.size() > 256) {
            for (auto it = rt.chunkEntMarkers.begin(); it != rt.chunkEntMarkers.end(); ) {
                if (tooFar(it->first)) {
                    it = rt.chunkEntMarkers.erase(it);
                    rt.liveMarkersDirty = true;
                } else ++it;
            }
        }
        if (rt.chunkSignalCells.size() > 256) {
            for (auto it = rt.chunkSignalCells.begin(); it != rt.chunkSignalCells.end(); ) {
                if (tooFar(it->first)) {
                    it = rt.chunkSignalCells.erase(it);
                    rt.liveMarkersDirty = true;
                } else ++it;
            }
        }
        if (rt.chunkLightHits.size() > 256) {
            for (auto it = rt.chunkLightHits.begin(); it != rt.chunkLightHits.end(); ) {
                if (tooFar(it->first)) {
                    it = rt.chunkLightHits.erase(it);
                    rt.liveMarkersDirty = true;
                } else ++it;
            }
        }
        if (rt.chunkSignalState.size() > 256) {
            for (auto it = rt.chunkSignalState.begin(); it != rt.chunkSignalState.end(); ) {
                if (tooFar(it->first) && !rt.tracker.hasChunk(it->first)) {
                    it = rt.chunkSignalState.erase(it);
                } else ++it;
            }
        }
    }
    if (rt.amethystHeat.trackedChunkCount() > 512) {
        std::vector<uint64_t> evicted;
        rt.amethystHeat.evictOutside(pcx, pcz, amethystKeepRadius, &evicted);
        if (!evicted.empty() && !rt.lastAmethystPeakKeys.empty()) {
            std::unordered_set<uint64_t> dropSet(evicted.begin(), evicted.end());
            std::vector<uint64_t> kept;
            kept.reserve(rt.lastAmethystPeakKeys.size());
            for (size_t i = 0; i < rt.lastAmethystPeakKeys.size(); ++i) {
                if (dropSet.find(rt.lastAmethystPeakKeys[i]) == dropSet.end()) {
                    kept.push_back(rt.lastAmethystPeakKeys[i]);
                }
            }
            rt.lastAmethystPeakKeys.swap(kept);
        }
    }
}

jfieldID FindFieldByNamesOrType121(JNIEnv* env, jclass cls,
                                   std::initializer_list<const char*> exactNames,
                                   const char* typeSubstr,
                                   std::initializer_list<const char*> excludeNames,
                                   const BaseFinderModernHost& host) {
    if (!env || !cls) return nullptr;
    if (env->PushLocalFrame(32) < 0) { env->ExceptionClear(); return nullptr; }
    jfieldID found = nullptr;
    jclass cClass = env->FindClass("java/lang/Class");
    if (env->ExceptionCheck()) { env->ExceptionClear(); cClass = nullptr; }
    jclass cField = env->FindClass("java/lang/reflect/Field");
    if (env->ExceptionCheck()) { env->ExceptionClear(); cField = nullptr; }
    jmethodID mDecl = cClass ? env->GetMethodID(cClass, "getDeclaredFields", "()[Ljava/lang/reflect/Field;") : nullptr;
    if (env->ExceptionCheck()) { env->ExceptionClear(); mDecl = nullptr; }
    jmethodID mName = cField ? env->GetMethodID(cField, "getName", "()Ljava/lang/String;") : nullptr;
    if (env->ExceptionCheck()) { env->ExceptionClear(); mName = nullptr; }
    jmethodID mType = cField ? env->GetMethodID(cField, "getType", "()Ljava/lang/Class;") : nullptr;
    if (env->ExceptionCheck()) { env->ExceptionClear(); mType = nullptr; }
    jmethodID mSuper = cClass ? env->GetMethodID(cClass, "getSuperclass", "()Ljava/lang/Class;") : nullptr;
    if (env->ExceptionCheck()) { env->ExceptionClear(); mSuper = nullptr; }
    auto buildFieldSig = [](const std::string& tName) -> std::string {
        std::string sig;
        if (tName.empty()) return sig;
        if (tName[0] == '[') sig = tName;
        else if (tName.find('.') != std::string::npos) sig = "L" + tName + ";";
        for (size_t k = 0; k < sig.size(); ++k) if (sig[k] == '.') sig[k] = '/';
        return sig;
    };
    auto isExcluded = [&](const std::string& fName) -> bool {
        for (const char* ex : excludeNames) {
            if (ex && fName == ex) return true;
        }
        return false;
    };
    jclass cur = cls;
    for (int depth = 0; cur && mDecl && mName && mType && depth < 4 && !found; ++depth) {
        jobjectArray fields = static_cast<jobjectArray>(env->CallObjectMethod(cur, mDecl));
        if (env->ExceptionCheck()) { env->ExceptionClear(); fields = nullptr; }
        if (fields) {
            const jsize n = env->GetArrayLength(fields);
            jfieldID typeFallback = nullptr;
            for (jsize i = 0; i < n && !found; ++i) {
                jobject f = env->GetObjectArrayElement(fields, i);
                if (!f) continue;
                const std::string fName = ReadFieldName121(env, f, mName);
                jclass tCls = static_cast<jclass>(env->CallObjectMethod(f, mType));
                if (env->ExceptionCheck()) { env->ExceptionClear(); tCls = nullptr; }
                const std::string tName = tCls ? host.getClassName(env, tCls) : "";
                if (tCls) env->DeleteLocalRef(tCls);
                env->DeleteLocalRef(f);
                if (tName.empty() || isExcluded(fName)) continue;
                bool matchName = false;
                for (const char* wanted : exactNames) {
                    if (wanted && fName == wanted) { matchName = true; break; }
                }
                if (matchName) {
                    const std::string sig = buildFieldSig(tName);
                    if (!sig.empty()) {
                        found = env->GetFieldID(cur, fName.c_str(), sig.c_str());
                        if (env->ExceptionCheck()) { env->ExceptionClear(); found = nullptr; }
                    }
                } else if (!typeFallback && typeSubstr && tName.find(typeSubstr) != std::string::npos) {
                    const std::string sig = buildFieldSig(tName);
                    if (!sig.empty()) {
                        typeFallback = env->GetFieldID(cur, fName.c_str(), sig.c_str());
                        if (env->ExceptionCheck()) { env->ExceptionClear(); typeFallback = nullptr; }
                    }
                }
            }
            if (!found) found = typeFallback;
            env->DeleteLocalRef(fields);
        }
        if (!found && mSuper) {
            jclass nxt = static_cast<jclass>(env->CallObjectMethod(cur, mSuper));
            if (env->ExceptionCheck()) { env->ExceptionClear(); nxt = nullptr; }
            if (cur != cls) env->DeleteLocalRef(cur);
            cur = nxt;
        } else {
            break;
        }
    }
    env->PopLocalFrame(nullptr);
    return found;
}

void EnsureBlockStateProps121(JNIEnv* env, jobject sampleState, const BaseFinderModernHost& host) {
    if (!sampleState) return;
    if (!g_extMap121.stateHasProp) {
        jclass sCls = env->GetObjectClass(sampleState);
        if (sCls) {
            EnsureMethodIDAnySig(env, sCls, &g_extMap121.stateHasProp,
                {"contains", "method_28498", "hasProperty"},
                {"(Lnet/minecraft/state/property/Property;)Z",
                 "(Lnet/minecraft/class_2769;)Z",
                 "(Lnet/minecraft/world/level/block/state/properties/Property;)Z"});
            EnsureMethodIDAnySig(env, sCls, &g_extMap121.stateGetProp,
                {"get", "method_11654", "getValue"},
                {"(Lnet/minecraft/state/property/Property;)Ljava/lang/Comparable;",
                 "(Lnet/minecraft/class_2769;)Ljava/lang/Comparable;",
                 "(Lnet/minecraft/world/level/block/state/properties/Property;)Ljava/lang/Comparable;"});
            env->DeleteLocalRef(sCls);
        }
    }
    if (!g_extMap121.honeyAttempted) {
        jclass propsCls = FindGameClass121(env, host, {
            "net.minecraft.state.property.Properties",
            "net.minecraft.class_2741",
            "net.minecraft.world.level.block.state.properties.BlockStateProperties"
        });
        if (propsCls) {
            g_extMap121.honeyAttempted = true;
            jfieldID fHoney = nullptr;
            EnsureStaticFieldIDAnySig(env, propsCls, &fHoney,
                {"HONEY_LEVEL", "field_20461", "LEVEL_HONEY"},
                {"Lnet/minecraft/state/property/IntProperty;",
                 "Lnet/minecraft/class_2758;",
                 "Lnet/minecraft/world/level/block/state/properties/IntegerProperty;"});
            if (fHoney) {
                jobject p = env->GetStaticObjectField(propsCls, fHoney);
                if (env->ExceptionCheck()) { env->ExceptionClear(); p = nullptr; }
                if (p) { g_extMap121.honeyLevelProp = env->NewGlobalRef(p); env->DeleteLocalRef(p); }
            }
            env->DeleteLocalRef(propsCls);
        }
        jclass intCls = env->FindClass("java/lang/Integer");
        if (env->ExceptionCheck()) { env->ExceptionClear(); intCls = nullptr; }
        if (intCls) {
            g_extMap121.intVal = env->GetMethodID(intCls, "intValue", "()I");
            if (env->ExceptionCheck()) { env->ExceptionClear(); g_extMap121.intVal = nullptr; }
            env->DeleteLocalRef(intCls);
        }
    }
    if (!g_extMap121.facingAttempted) {
        jclass propsCls = FindGameClass121(env, host, {
            "net.minecraft.state.property.Properties",
            "net.minecraft.class_2741",
            "net.minecraft.world.level.block.state.properties.BlockStateProperties"
        });
        jclass dirCls = FindGameClass121(env, host, {
            "net.minecraft.util.math.Direction",
            "net.minecraft.class_2350",
            "net.minecraft.core.Direction"
        });
        if (propsCls && dirCls) {
            g_extMap121.facingAttempted = true;
            jfieldID fFace = nullptr;
            EnsureStaticFieldIDAnySig(env, propsCls, &fFace,
                {"FACING", "field_12525"},
                {"Lnet/minecraft/state/property/EnumProperty;",
                 "Lnet/minecraft/class_2753;",
                 "Lnet/minecraft/world/level/block/state/properties/EnumProperty;"});
            if (fFace) {
                jobject p = env->GetStaticObjectField(propsCls, fFace);
                if (env->ExceptionCheck()) { env->ExceptionClear(); p = nullptr; }
                if (p) { g_extMap121.facingProp = env->NewGlobalRef(p); env->DeleteLocalRef(p); }
            }
            EnsureMethodID(env, dirCls, &g_extMap121.dirGetStepX, {"getOffsetX", "method_10148", "getStepX"}, "()I");
            EnsureMethodID(env, dirCls, &g_extMap121.dirGetStepY, {"getOffsetY", "method_10164", "getStepY"}, "()I");
            EnsureMethodID(env, dirCls, &g_extMap121.dirGetStepZ, {"getOffsetZ", "method_10165", "getStepZ"}, "()I");
            EnsureMethodIDAnySig(env, dirCls, &g_extMap121.dirGetOpposite,
                {"getOpposite", "method_10153"},
                {"()Lnet/minecraft/util/math/Direction;",
                 "()Lnet/minecraft/class_2350;",
                 "()Lnet/minecraft/core/Direction;"});
        }
        if (propsCls) env->DeleteLocalRef(propsCls);
        if (dirCls) env->DeleteLocalRef(dirCls);
    }
}

void ClassifySignalBlock121(JNIEnv* env, jobject block, const BaseFinderModernHost& host,
                            BaseBlockKind& outKind, uint8_t& outFlags) {
    outKind = BaseBlockKind::None;
    outFlags = 0;
    if (!env || !block) return;
    for (size_t i = 0; i < g_extMap121.blockCache.size(); ++i) {
        if (g_extMap121.blockCache[i].block && env->IsSameObject(g_extMap121.blockCache[i].block, block)) {
            outKind = g_extMap121.blockCache[i].kind;
            outFlags = g_extMap121.blockCache[i].flags;
            return;
        }
    }
    if (!*host.blockGetTranslationKey) return;
    jstring jKey = static_cast<jstring>(env->CallObjectMethod(block, *host.blockGetTranslationKey));
    if (env->ExceptionCheck()) { env->ExceptionClear(); return; }
    if (!jKey) return;
    const char* cKey = env->GetStringUTFChars(jKey, nullptr);
    const std::string id = BlockEspNormalizeId(cKey ? cKey : "");
    if (cKey) env->ReleaseStringUTFChars(jKey, cKey);
    env->DeleteLocalRef(jKey);
    if (id.empty()) return;

    if (id == "air" || id == "cave_air" || id == "void_air") {
        outFlags |= 1u; // isAir
    } else {
        outKind = ClassifyBaseSignalBlockId(id);
        if (outKind == BaseBlockKind::AmethystBud) {
            outFlags |= static_cast<uint8_t>((BaseAmethystBudStage(id) & 3) << 1);
        } else if (outKind == BaseBlockKind::HoneyNest) {
            outFlags |= 8u;
        }
    }
    if (g_extMap121.blockCache.size() < 512) {
        jobject gblk = env->NewGlobalRef(block);
        if (gblk) {
            SignalBlockCacheEntry ent;
            ent.block = gblk;
            ent.kind = outKind;
            ent.flags = outFlags;
            g_extMap121.blockCache.push_back(ent);
        }
    }
}

bool EnsurePaletteMappings121(JNIEnv* env, jobject section, const BaseFinderModernHost& host,
                              BaseFinderRuntime& rt) {
    if (g_extMap121.paletteReady) return true;
    if (g_extMap121.paletteAttempted || !section) return false;
    if (env->PushLocalFrame(32) < 0) { env->ExceptionClear(); return false; }
    bool inspectedPalette = false;
    jclass secCls = env->GetObjectClass(section);
    if (secCls) {
        g_extMap121.secStatesField = FindFieldByNamesOrType121(
            env, secCls, {"blockStateContainer", "field_12714", "states"},
            "class_2841", {"biomeContainer", "biomes"}, host);
        if (!g_extMap121.secStatesField) {
            g_extMap121.secStatesField = FindFieldByNamesOrType121(
                env, secCls, {"blockStateContainer", "field_12714", "states"},
                "PalettedContainer", {"biomeContainer", "biomes"}, host);
        }
    }
    if (g_extMap121.secStatesField) {
        jobject container = env->GetObjectField(section, g_extMap121.secStatesField);
        if (env->ExceptionCheck()) { env->ExceptionClear(); container = nullptr; }
        if (container) {
            jclass cCls = env->GetObjectClass(container);
            g_extMap121.containerDataField = FindFieldByNamesOrType121(
                env, cCls, {"data", "field_34560"}, "class_6561", {}, host);
            if (!g_extMap121.containerDataField) {
                g_extMap121.containerDataField = FindFieldByNamesOrType121(
                    env, cCls, {"data", "field_34560"}, "PalettedContainer$Data", {}, host);
            }
            if (g_extMap121.containerDataField) {
                jobject dataObj = env->GetObjectField(container, g_extMap121.containerDataField);
                if (env->ExceptionCheck()) { env->ExceptionClear(); dataObj = nullptr; }
                if (dataObj) {
                    jclass dCls = env->GetObjectClass(dataObj);
                    g_extMap121.dataPaletteField = FindFieldByNamesOrType121(
                        env, dCls, {"palette", "comp_119"}, "class_2837", {}, host);
                    if (!g_extMap121.dataPaletteField) {
                        g_extMap121.dataPaletteField = FindFieldByNamesOrType121(
                            env, dCls, {"palette", "comp_119"}, "Palette", {}, host);
                    }
                    if (g_extMap121.dataPaletteField) {
                        jobject palObj = env->GetObjectField(dataObj, g_extMap121.dataPaletteField);
                        if (env->ExceptionCheck()) { env->ExceptionClear(); palObj = nullptr; }
                        if (palObj) {
                            inspectedPalette = true;
                            // Resolve on the Palette interface so SingleValue/Linear/HashMap/Global all dispatch safely.
                            jclass palIface = FindGameClass121(env, host, {
                                "net.minecraft.world.chunk.Palette",
                                "net.minecraft.class_2837",
                                "net.minecraft.world.level.chunk.Palette"
                            });
                            if (palIface) {
                                EnsureMethodID(env, palIface, &g_extMap121.palGetSize, {"getSize", "method_12289"}, "()I");
                                EnsureMethodID(env, palIface, &g_extMap121.palValueFor, {"get", "method_12288", "valueFor"}, "(I)Ljava/lang/Object;");
                            }
                        }
                    }
                }
            }
        }
    }
    env->PopLocalFrame(nullptr);
    if (inspectedPalette) g_extMap121.paletteAttempted = true;
    g_extMap121.paletteReady = (g_extMap121.secStatesField && g_extMap121.containerDataField &&
                                g_extMap121.dataPaletteField && g_extMap121.palGetSize && g_extMap121.palValueFor);
    if (g_extMap121.paletteReady) {
        LogBfOnce121(host, rt.paletteDiagLogged, "BaseFinder: section palette fast-path ready.");
    } else if (inspectedPalette) {
        LogBfOnce121(host, rt.paletteDiagLogged, "BaseFinder: section palette mappings unavailable; palette-gated clues idle.");
    }
    return g_extMap121.paletteReady;
}

bool EnsureLightMappings121(JNIEnv* env, jobject worldObj, const BaseFinderModernHost& host,
                            BaseFinderRuntime& rt) {
    if (g_extMap121.lightReady) return true;
    if (g_extMap121.lightAttempted || !worldObj) return false;
    if (env->PushLocalFrame(32) < 0) { env->ExceptionClear(); return false; }
    bool inspectedListener = false;
    jclass wCls = env->GetObjectClass(worldObj);
    if (wCls) {
        EnsureMethodIDAnySig(env, wCls, &g_extMap121.worldGetLightEngine,
            {"getLightingProvider", "method_22336", "getLightEngine"},
            {"()Lnet/minecraft/world/chunk/light/LightingProvider;",
             "()Lnet/minecraft/class_3568;",
             "()Lnet/minecraft/world/level/lighting/LevelLightEngine;"});
    }
    jclass llCls = FindGameClass121(env, host, {
        "net.minecraft.world.LightType",
        "net.minecraft.class_1944",
        "net.minecraft.world.level.LightLayer"
    });
    if (llCls && !g_extMap121.lightLayerBlock) {
        jfieldID fBlk = nullptr;
        EnsureStaticFieldIDAnySig(env, llCls, &fBlk,
            {"BLOCK", "field_9282"},
            {"Lnet/minecraft/world/LightType;",
             "Lnet/minecraft/class_1944;",
             "Lnet/minecraft/world/level/LightLayer;"});
        if (fBlk) {
            jobject obj = env->GetStaticObjectField(llCls, fBlk);
            if (env->ExceptionCheck()) { env->ExceptionClear(); obj = nullptr; }
            if (obj) g_extMap121.lightLayerBlock = env->NewGlobalRef(obj);
        }
    }
    jclass spCls = FindGameClass121(env, host, {
        "net.minecraft.util.math.ChunkSectionPos",
        "net.minecraft.class_4076",
        "net.minecraft.core.SectionPos"
    });
    if (spCls && !g_extMap121.sectionPosClass) {
        g_extMap121.sectionPosClass = static_cast<jclass>(env->NewGlobalRef(spCls));
        jmethodID mOf = env->GetStaticMethodID(spCls, "from", "(III)Lnet/minecraft/util/math/ChunkSectionPos;");
        if (env->ExceptionCheck()) { env->ExceptionClear(); mOf = nullptr; }
        if (!mOf) {
            mOf = env->GetStaticMethodID(spCls, "method_18675", "(III)Lnet/minecraft/class_4076;");
            if (env->ExceptionCheck()) { env->ExceptionClear(); mOf = nullptr; }
        }
        if (!mOf) {
            mOf = env->GetStaticMethodID(spCls, "of", "(III)Lnet/minecraft/core/SectionPos;");
            if (env->ExceptionCheck()) { env->ExceptionClear(); mOf = nullptr; }
        }
        g_extMap121.sectionPosOf = mOf;
    }
    if (g_extMap121.worldGetLightEngine && g_extMap121.lightLayerBlock) {
        jobject eng = env->CallObjectMethod(worldObj, g_extMap121.worldGetLightEngine);
        if (env->ExceptionCheck()) { env->ExceptionClear(); eng = nullptr; }
        if (eng) {
            jclass eCls = env->GetObjectClass(eng);
            EnsureMethodIDAnySig(env, eCls, &g_extMap121.lightGetLayerListener,
                {"get", "method_15562", "getLayerListener"},
                {"(Lnet/minecraft/world/LightType;)Lnet/minecraft/world/chunk/light/ChunkLightingView;",
                 "(Lnet/minecraft/class_1944;)Lnet/minecraft/class_3562;",
                 "(Lnet/minecraft/world/level/LightLayer;)Lnet/minecraft/world/level/lighting/LayerLightEventListener;"});
            if (g_extMap121.lightGetLayerListener) {
                jobject listener = env->CallObjectMethod(eng, g_extMap121.lightGetLayerListener, g_extMap121.lightLayerBlock);
                if (env->ExceptionCheck()) { env->ExceptionClear(); listener = nullptr; }
                if (listener) {
                    inspectedListener = true;
                    // Resolve on the interface rather than the first concrete listener class.
                    jclass lIface = FindGameClass121(env, host, {
                        "net.minecraft.world.chunk.light.ChunkLightingView",
                        "net.minecraft.class_3562",
                        "net.minecraft.world.level.lighting.LayerLightEventListener"
                    });
                    if (lIface) {
                        EnsureMethodIDAnySig(env, lIface, &g_extMap121.listenerGetDataLayer,
                            {"getLightSection", "method_15544", "getDataLayerData"},
                            {"(Lnet/minecraft/util/math/ChunkSectionPos;)Lnet/minecraft/world/chunk/ChunkNibbleArray;",
                             "(Lnet/minecraft/class_4076;)Lnet/minecraft/class_2804;",
                             "(Lnet/minecraft/core/SectionPos;)Lnet/minecraft/world/level/chunk/DataLayer;"});
                    }
                }
            }
        }
    }
    jclass dlCls = FindGameClass121(env, host, {
        "net.minecraft.world.chunk.ChunkNibbleArray",
        "net.minecraft.class_2804",
        "net.minecraft.world.level.chunk.DataLayer"
    });
    if (dlCls) {
        EnsureMethodID(env, dlCls, &g_extMap121.dataLayerIsEmpty, {"isUninitialized", "method_15563", "isEmpty"}, "()Z");
        EnsureMethodID(env, dlCls, &g_extMap121.dataLayerGetData, {"asByteArray", "method_15561", "getData"}, "()[B");
    }
    env->PopLocalFrame(nullptr);
    if (inspectedListener) g_extMap121.lightAttempted = true;
    g_extMap121.lightReady = (g_extMap121.worldGetLightEngine && g_extMap121.lightLayerBlock &&
                              g_extMap121.lightGetLayerListener && g_extMap121.sectionPosClass &&
                              g_extMap121.sectionPosOf && g_extMap121.listenerGetDataLayer &&
                              g_extMap121.dataLayerGetData);
    if (g_extMap121.lightReady) {
        LogBfOnce121(host, rt.lightDiagLogged, "BaseFinder: block-light edge scanner ready.");
    } else if (inspectedListener) {
        LogBfOnce121(host, rt.lightDiagLogged, "BaseFinder: light engine mappings unavailable; light-anomaly scan idle.");
    }
    return g_extMap121.lightReady;
}

// Caller must hold g_drainMtx121.
bool EnsureConnFieldLocked121(JNIEnv* env, jobject player, const BaseFinderModernHost& host) {
    if (g_bfPlayerConnField121) return true;
    if (!env || !player) return false;
    if (env->PushLocalFrame(32) < 0) { env->ExceptionClear(); return false; }
    jclass pCls = env->GetObjectClass(player);
    jclass cClass = env->FindClass("java/lang/Class");
    if (env->ExceptionCheck()) { env->ExceptionClear(); cClass = nullptr; }
    jclass cField = env->FindClass("java/lang/reflect/Field");
    if (env->ExceptionCheck()) { env->ExceptionClear(); cField = nullptr; }
    jmethodID mDecl = cClass ? env->GetMethodID(cClass, "getDeclaredFields", "()[Ljava/lang/reflect/Field;") : nullptr;
    if (env->ExceptionCheck()) { env->ExceptionClear(); mDecl = nullptr; }
    jmethodID mSuper = cClass ? env->GetMethodID(cClass, "getSuperclass", "()Ljava/lang/Class;") : nullptr;
    if (env->ExceptionCheck()) { env->ExceptionClear(); mSuper = nullptr; }
    jmethodID mName = cField ? env->GetMethodID(cField, "getName", "()Ljava/lang/String;") : nullptr;
    if (env->ExceptionCheck()) { env->ExceptionClear(); mName = nullptr; }
    jmethodID mType = cField ? env->GetMethodID(cField, "getType", "()Ljava/lang/Class;") : nullptr;
    if (env->ExceptionCheck()) { env->ExceptionClear(); mType = nullptr; }
    jclass curCls = pCls;
    for (int depth = 0; curCls && mDecl && mName && mType && depth < 6 && !g_bfPlayerConnField121; ++depth) {
        jobjectArray fields = static_cast<jobjectArray>(env->CallObjectMethod(curCls, mDecl));
        if (env->ExceptionCheck()) { env->ExceptionClear(); fields = nullptr; }
        if (fields) {
            const jsize n = env->GetArrayLength(fields);
            for (jsize i = 0; i < n && !g_bfPlayerConnField121; ++i) {
                jobject f = env->GetObjectArrayElement(fields, i);
                if (!f) continue;
                jclass tCls = static_cast<jclass>(env->CallObjectMethod(f, mType));
                if (env->ExceptionCheck()) { env->ExceptionClear(); tCls = nullptr; }
                const std::string tName = tCls ? host.getClassName(env, tCls) : "";
                if (tCls) env->DeleteLocalRef(tCls);
                const std::string fName = ReadFieldName121(env, f, mName);
                env->DeleteLocalRef(f);
                const bool matchName = (fName == "networkHandler" || fName == "field_3944" ||
                                        fName == "connection" || fName == "f_108617_");
                const bool matchType =
                    tName.find("ClientPlayNetworkHandler") != std::string::npos ||
                    tName.find("ClientPacketListener") != std::string::npos;
                if ((matchName || matchType) && tName.find('.') != std::string::npos) {
                    std::string sig = "L" + tName + ";";
                    for (size_t k = 0; k < sig.size(); ++k) if (sig[k] == '.') sig[k] = '/';
                    g_bfPlayerConnField121 = env->GetFieldID(curCls, fName.c_str(), sig.c_str());
                    if (env->ExceptionCheck()) { env->ExceptionClear(); g_bfPlayerConnField121 = nullptr; }
                }
            }
            env->DeleteLocalRef(fields);
        }
        if (!g_bfPlayerConnField121 && mSuper) {
            jclass nextCls = static_cast<jclass>(env->CallObjectMethod(curCls, mSuper));
            if (env->ExceptionCheck()) { env->ExceptionClear(); nextCls = nullptr; }
            if (curCls != pCls) env->DeleteLocalRef(curCls);
            curCls = nextCls;
        } else {
            break;
        }
    }
    env->PopLocalFrame(nullptr);
    return g_bfPlayerConnField121 != nullptr;
}

// Caller holds rt.jniMutex; locks g_drainMtx121 in strict order (rt.jniMutex -> g_drainMtx121).
void CheckServerBrand121(JNIEnv* env, const BaseFinderModernHost& host, BaseFinderRuntime& rt) {
    if (rt.brandCheckedForWorld || rt.brandCheckAttempts >= 5 ||
        !host.mcInstance || !host.playerField || !*host.playerField) {
        return;
    }
    if (env->PushLocalFrame(16) < 0) { env->ExceptionClear(); return; }
    jobject player = env->GetObjectField(host.mcInstance, *host.playerField);
    if (env->ExceptionCheck()) { env->ExceptionClear(); player = nullptr; }
    if (player) {
        std::string brand;
        bool gotBrand = false;
        {
            LockGuard dlk(g_drainMtx121);
            const unsigned long long gen = host.currentMappingGen();
            if (g_bfRtpMappingGen121 != gen) {
                g_bfPlayerConnField121 = nullptr;
                g_bfSendCmdMethod121 = nullptr;
                g_bfServerBrandMethod121 = nullptr;
                g_bfRtpMappingGen121 = gen;
            }
            if (EnsureConnFieldLocked121(env, player, host)) {
                jobject conn = env->GetObjectField(player, g_bfPlayerConnField121);
                if (env->ExceptionCheck()) { env->ExceptionClear(); conn = nullptr; }
                if (conn) {
                    if (!g_bfServerBrandMethod121) {
                        jclass cCls = env->GetObjectClass(conn);
                        if (cCls) {
                            EnsureMethodID(env, cCls, &g_bfServerBrandMethod121,
                                {"getServerBrand", "method_52790", "serverBrand"}, "()Ljava/lang/String;");
                        }
                    }
                    if (g_bfServerBrandMethod121) {
                        jstring jBrand = static_cast<jstring>(env->CallObjectMethod(conn, g_bfServerBrandMethod121));
                        if (env->ExceptionCheck()) { env->ExceptionClear(); jBrand = nullptr; }
                        if (jBrand) {
                            const char* cs = env->GetStringUTFChars(jBrand, nullptr);
                            if (cs) { brand = cs; env->ReleaseStringUTFChars(jBrand, cs); }
                            gotBrand = !brand.empty();
                        }
                    }
                }
            }
        }
        if (gotBrand) {
            rt.brandCheckedForWorld = true;
            rt.isDonutFolia = brand.find("DonutFolia") != std::string::npos;
            if (host.logFn && rt.isDonutFolia) {
                host.logFn("BaseFinder: DonutFolia server brand detected (palette-only amethyst heat enabled).");
            }
        } else {
            ++rt.brandCheckAttempts;
        }
    }
    env->PopLocalFrame(nullptr);
}

bool IsEmptyChunk121(JNIEnv* env, jobject chunkObj, const BaseFinderModernHost& host) {
    if (!env || !chunkObj) return true;
    BaseFinderRuntime& rt = *host.runtime;
    SyncBaseFinderEmptyChunkGen(env, rt.emptyChunkClass, rt.emptyChunkClassGen,
                                host.currentMappingGen());
    if (rt.emptyChunkClass && env->IsInstanceOf(chunkObj, rt.emptyChunkClass)) {
        return true;
    }
    jclass cls = env->GetObjectClass(chunkObj);
    if (!cls) {
        if (env->ExceptionCheck()) env->ExceptionClear();
        return false;
    }
    const std::string name = host.getClassName(env, cls);
    const bool isEmpty = (name == "net.minecraft.class_2812") ||
                         (name.find("EmptyChunk") != std::string::npos) ||
                         (name.find("EmptyLevelChunk") != std::string::npos);
    if (isEmpty && !rt.emptyChunkClass) {
        rt.emptyChunkClass = static_cast<jclass>(env->NewGlobalRef(cls));
    }
    env->DeleteLocalRef(cls);
    return isEmpty;
}

BaseBlockKind ClassifyBE121(JNIEnv* env, jobject be, const BaseFinderModernHost& host) {
    if (!env || !be) return BaseBlockKind::None;
    BaseFinderRuntime& rt = *host.runtime;
    SyncBaseFinderClassCacheGen(env, rt.classCache, rt.classCacheGen, host.currentMappingGen());

    jclass beCls = env->GetObjectClass(be);
    if (!beCls) {
        if (env->ExceptionCheck()) env->ExceptionClear();
        return BaseBlockKind::None;
    }
    BaseBlockKind kind = BaseBlockKind::None;
    bool cached = false;
    for (size_t i = 0; i < rt.classCache.size(); ++i) {
        if (rt.classCache[i].cls && env->IsSameObject(rt.classCache[i].cls, beCls)) {
            kind = rt.classCache[i].kind;
            cached = true;
            break;
        }
    }
    if (!cached) {
        kind = ClassifyBaseBlockEntityClassName(host.getClassName(env, beCls));
        bool cacheResult = true;
        if (kind == BaseBlockKind::None) {
            host.ensureChestStateCaches(env, be);
            if (*host.beGetCachedState && *host.stateGetBlock && *host.blockGetTranslationKey) {
                jobject stateObj = env->CallObjectMethod(be, *host.beGetCachedState);
                if (env->ExceptionCheck()) { env->ExceptionClear(); stateObj = nullptr; }
                if (stateObj) {
                    jobject blockObj = env->CallObjectMethod(stateObj, *host.stateGetBlock);
                    if (env->ExceptionCheck()) { env->ExceptionClear(); blockObj = nullptr; }
                    if (blockObj) {
                        jstring jKey = static_cast<jstring>(
                            env->CallObjectMethod(blockObj, *host.blockGetTranslationKey));
                        if (env->ExceptionCheck()) { env->ExceptionClear(); jKey = nullptr; }
                        if (jKey) {
                            const char* cKey = env->GetStringUTFChars(jKey, nullptr);
                            const std::string key = cKey ? cKey : "";
                            if (cKey) env->ReleaseStringUTFChars(jKey, cKey);
                            env->DeleteLocalRef(jKey);
                            kind = ClassifyBaseBlockId(key);
                        } else {
                            cacheResult = false;
                        }
                        env->DeleteLocalRef(blockObj);
                    } else {
                        cacheResult = false;
                    }
                    env->DeleteLocalRef(stateObj);
                } else {
                    cacheResult = false;
                }
            } else {
                cacheResult = false;
            }
        }
        if (cacheResult && rt.classCache.size() < 128) {
            jclass globalCls = static_cast<jclass>(env->NewGlobalRef(beCls));
            if (globalCls) rt.classCache.push_back({ globalCls, kind });
        }
    }
    env->DeleteLocalRef(beCls);
    return kind;
}

bool ReadBEPos121(JNIEnv* env, jobject be, jobject keyBp,
                  int& outX, int& outY, int& outZ, const BaseFinderModernHost& host) {
    host.ensureBlockPosCache(env, be);
    double dx = 0.0, dy = 0.0, dz = 0.0;
    bool got = false;
    if (keyBp && *host.blockPosClass && env->IsInstanceOf(keyBp, *host.blockPosClass)) {
        got = host.readBlockPosCoords(env, keyBp, dx, dy, dz);
    }
    if (!got && *host.beBlockPosField) {
        jobject bp = env->GetObjectField(be, *host.beBlockPosField);
        if (env->ExceptionCheck()) { env->ExceptionClear(); bp = nullptr; }
        if (bp) {
            got = host.readBlockPosCoords(env, bp, dx, dy, dz);
            env->DeleteLocalRef(bp);
        }
    }
    if (!got && *host.beGetPos) {
        jobject bp = env->CallObjectMethod(be, *host.beGetPos);
        if (env->ExceptionCheck()) { env->ExceptionClear(); bp = nullptr; }
        if (bp) {
            got = host.readBlockPosCoords(env, bp, dx, dy, dz);
            env->DeleteLocalRef(bp);
        }
    }
    if (!got) return false;
    outX = static_cast<int>(std::floor(dx));
    outY = static_cast<int>(std::floor(dy));
    outZ = static_cast<int>(std::floor(dz));
    return true;
}

std::string ResolveWorldTag121(JNIEnv* env, jobject worldObj) {
    if (!env || !g_activeMc121 || !worldObj) return "";
    if (env->PushLocalFrame(64) < 0) { env->ExceptionClear(); return ""; }
    std::string serverPart;
    jclass mcCls = env->GetObjectClass(g_activeMc121);
    if (mcCls) {
        jmethodID mSingle = nullptr;
        EnsureMethodID(env, mcCls, &mSingle,
            {"isSingleplayer", "isInSingleplayer", "isLocalServer", "method_1542"}, "()Z");
        if (mSingle) {
            jboolean sp = env->CallBooleanMethod(g_activeMc121, mSingle);
            if (env->ExceptionCheck()) { env->ExceptionClear(); sp = JNI_FALSE; }
            if (sp == JNI_TRUE) serverPart = "singleplayer";
        }
        if (serverPart.empty()) {
            jmethodID mSrv = nullptr;
            EnsureMethodIDAnySig(env, mcCls, &mSrv,
                {"getCurrentServerEntry", "getCurrentServer", "method_1558"},
                {"()Lnet/minecraft/class_642;",
                 "()Lnet/minecraft/client/multiplayer/ServerData;",
                 "()Lnet/minecraft/client/network/ServerInfo;"});
            if (mSrv) {
                jobject srv = env->CallObjectMethod(g_activeMc121, mSrv);
                if (env->ExceptionCheck()) { env->ExceptionClear(); srv = nullptr; }
                if (srv) {
                    jclass sCls = env->GetObjectClass(srv);
                    jfieldID fIp = nullptr;
                    if (sCls) {
                        EnsureFieldID(env, sCls, &fIp,
                            {"address", "ip", "field_3761", "f_105371_"}, "Ljava/lang/String;");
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
    jclass wCls = env->GetObjectClass(worldObj);
    if (wCls) {
        jmethodID mDim = nullptr;
        EnsureMethodIDAnySig(env, wCls, &mDim,
            {"getRegistryKey", "dimension", "method_27983"},
            {"()Lnet/minecraft/class_5321;", "()Lnet/minecraft/resources/ResourceKey;"});
        if (mDim) {
            jobject key = env->CallObjectMethod(worldObj, mDim);
            if (env->ExceptionCheck()) { env->ExceptionClear(); key = nullptr; }
            if (key) {
                jclass kCls = env->GetObjectClass(key);
                jmethodID mToStr = kCls ? env->GetMethodID(kCls, "toString", "()Ljava/lang/String;") : nullptr;
                if (env->ExceptionCheck()) { env->ExceptionClear(); mToStr = nullptr; }
                if (mToStr) {
                    jstring js = static_cast<jstring>(env->CallObjectMethod(key, mToStr));
                    if (env->ExceptionCheck()) { env->ExceptionClear(); js = nullptr; }
                    if (js) {
                        const char* cs = env->GetStringUTFChars(js, nullptr);
                        if (cs) {
                            const std::string s = ToLowerBaseAscii(cs);
                            env->ReleaseStringUTFChars(js, cs);
                            if (s.find("the_nether") != std::string::npos) dimPart = "nether";
                            else if (s.find("the_end") != std::string::npos) dimPart = "end";
                            else if (s.find("overworld") != std::string::npos) dimPart = "ow";
                            else dimPart = SanitizeWorldTag(s);
                        }
                    }
                }
            }
        }
    }
    env->PopLocalFrame(nullptr);
    const std::string cleanSrv = SanitizeWorldTag(serverPart);
    if (cleanSrv.empty()) return "";
    return cleanSrv + "_" + (dimPart.empty() ? std::string("ow") : dimPart);
}

BaseBlockKind ClassifyEntity121(JNIEnv* env, jobject ent, const BaseFinderModernHost& host) {
    if (!env || !ent) return BaseBlockKind::None;
    BaseFinderRuntime& rt = *host.runtime;
    SyncBaseFinderClassCacheGen(env, rt.entityClassCache, rt.entityClassCacheGen,
                                host.currentMappingGen());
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

uint8_t ClassifySolidBlock121(JNIEnv* env, jobject block, const BaseFinderModernHost& host) {
    if (!env || !block) return 2;
    BaseFinderRuntime& rt = *host.runtime;
    SyncBaseFinderSolidCacheGen(env, rt.solidCache, rt.solidCacheGen, host.currentMappingGen());
    for (size_t i = 0; i < rt.solidCache.size(); ++i) {
        if (rt.solidCache[i].block && env->IsSameObject(rt.solidCache[i].block, block)) {
            return rt.solidCache[i].kind;
        }
    }
    uint8_t kind = 1;
    bool resolved = false;
    if (*host.blockGetTranslationKey) {
        jstring jKey = static_cast<jstring>(
            env->CallObjectMethod(block, *host.blockGetTranslationKey));
        if (env->ExceptionCheck()) { env->ExceptionClear(); jKey = nullptr; }
        if (jKey) {
            const char* cKey = env->GetStringUTFChars(jKey, nullptr);
            const std::string id = BlockEspNormalizeId(cKey ? cKey : "");
            if (cKey) env->ReleaseStringUTFChars(jKey, cKey);
            env->DeleteLocalRef(jKey);
            if (!id.empty()) {
                kind = ClassifyTunnelBlockId(id);
                resolved = true;
            }
        }
    }
    if (resolved && rt.solidCache.size() < 256) {
        jobject gblk = env->NewGlobalRef(block);
        if (gblk) rt.solidCache.push_back({ gblk, kind });
    }
    return kind;
}

void DrainBaseFinderRtpClientThread121(JNIEnv* env) {
    if (!env) return;
    LockGuard dlk(g_drainMtx121);
    BaseFinderRuntime* rt = g_drainHost121.runtime;
    if (!rt || InterlockedExchange(&rt->rtpPending, 0) == 0) return;
    if (!g_drainHost121.mcInstance || !g_drainHost121.playerField || !*g_drainHost121.playerField) {
        InterlockedExchange(&rt->rtpFailed, 1);
        return;
    }
    const unsigned long long gen = g_drainHost121.currentMappingGen();
    if (g_bfRtpMappingGen121 != gen) {
        g_bfPlayerConnField121 = nullptr;
        g_bfSendCmdMethod121 = nullptr;
        g_bfServerBrandMethod121 = nullptr;
        g_bfRtpMappingGen121 = gen;
    }
    jobject player = env->GetObjectField(g_drainHost121.mcInstance, *g_drainHost121.playerField);
    if (env->ExceptionCheck() || !player) {
        if (env->ExceptionCheck()) env->ExceptionClear();
        InterlockedExchange(&rt->rtpFailed, 1);
        return;
    }
    if (!EnsureConnFieldLocked121(env, player, g_drainHost121)) {
        env->DeleteLocalRef(player);
        InterlockedExchange(&rt->rtpFailed, 1);
        return;
    }
    jobject conn = env->GetObjectField(player, g_bfPlayerConnField121);
    env->DeleteLocalRef(player);
    if (env->ExceptionCheck() || !conn) {
        if (env->ExceptionCheck()) env->ExceptionClear();
        InterlockedExchange(&rt->rtpFailed, 1);
        return;
    }
    if (!g_bfSendCmdMethod121) {
        jclass cCls = env->GetObjectClass(conn);
        if (cCls) {
            EnsureMethodID(env, cCls, &g_bfSendCmdMethod121,
                {"sendChatCommand", "sendCommand", "sendUnsignedCommand", "method_45730"},
                "(Ljava/lang/String;)V");
            env->DeleteLocalRef(cCls);
        }
    }
    if (!g_bfSendCmdMethod121) {
        env->DeleteLocalRef(conn);
        InterlockedExchange(&rt->rtpFailed, 1);
        return;
    }
    jstring jCmd = env->NewStringUTF("rtp");
    if (!jCmd) {
        if (env->ExceptionCheck()) env->ExceptionClear();
        InterlockedExchange(&rt->rtpFailed, 1);
        env->DeleteLocalRef(conn);
        return;
    }
    env->CallVoidMethod(conn, g_bfSendCmdMethod121, jCmd);
    env->DeleteLocalRef(jCmd);
    if (env->ExceptionCheck()) {
        env->ExceptionClear();
        InterlockedExchange(&rt->rtpFailed, 1);
    }
    env->DeleteLocalRef(conn);
}

bool ScheduleRtp121(JNIEnv* env) {
    LockGuard dlk(g_drainMtx121);
    if (!g_drainHost121.runtime || !g_drainHost121.runtime->drainRegistered ||
        !g_drainHost121.scheduleClientDrain) {
        return false;
    }
    return g_drainHost121.scheduleClientDrain(env);
}

} // namespace

void ResetBaseFinder121(JNIEnv* env, BaseFinderRuntime& rt, bool clearClasses,
                        const std::string& logPath,
                        void (*setClientDrainHook)(void (*)(JNIEnv*))) {
    if (clearClasses) {
        // Strict lock discipline: never hold g_drainMtx121 while acquiring rt.jniMutex.
        {
            LockGuard dlk(g_drainMtx121);
            if (rt.drainRegistered && setClientDrainHook) {
                setClientDrainHook(nullptr);
                rt.drainRegistered = false;
            }
            g_drainHost121 = BaseFinderModernHost();
            g_bfPlayerConnField121 = nullptr;
            g_bfSendCmdMethod121 = nullptr;
            g_bfServerBrandMethod121 = nullptr;
            g_bfRtpMappingGen121 = 0;
            g_activeMc121 = nullptr;
        }
        {
            LockGuard jniLk(rt.jniMutex);
            g_extMap121.clear(env);
        }
    }
    rt.resetAll(env, clearClasses, logPath);
}

void UpdateBaseFinder121(JNIEnv* env, const SharedConfig& cfg, const BaseFinderModernHost& host) {
    if (!env || !cfg.baseFinder || !host.runtime || !host.ctx || !host.logPath ||
        !host.mcInstance || !host.worldField || !*host.worldField ||
        !host.worldGetChunkMethod || !*host.worldGetChunkMethod ||
        host.isWorldTransitionActive()) {
        return;
    }
    if (!std::isfinite(host.camX) || !std::isfinite(host.camY) || !std::isfinite(host.camZ)) {
        return;
    }

    BaseFinderRuntime& rt = *host.runtime;
    LockGuard jniLk(rt.jniMutex);
    if (host.isWorldTransitionActive()) return;

    rt.persistEnabled = cfg.baseFinderPersist;
    {
        LockGuard dlk(g_drainMtx121);
        g_drainHost121 = host;
        g_activeMc121 = host.mcInstance;
    }

    jobject worldObj = env->GetObjectField(host.mcInstance, *host.worldField);
    if (env->ExceptionCheck()) { env->ExceptionClear(); worldObj = nullptr; }
    if (!worldObj) return;

    const bool worldChanged = rt.handleWorldSwitch(env, worldObj, *host.logPath, ResolveWorldTag121);
    if (worldChanged) {
        LockGuard dlk(g_drainMtx121);
        g_bfPlayerConnField121 = nullptr;
        g_bfSendCmdMethod121 = nullptr;
        g_bfServerBrandMethod121 = nullptr;
    }
    SyncExtMapGen121(env, host.currentMappingGen());
    CheckServerBrand121(env, host, rt);

    BaseFinderSettings settings;
    settings.rangeChunks = ClampBaseFinderRange(cfg.baseFinderRange);
    settings.minScore = ClampBaseFinderMinScore(cfg.baseFinderMinScore);
    settings.minSpawnDist = ClampBaseFinderMinSpawnDist(cfg.baseFinderMinSpawnDist);
    settings.ignoreNatural = cfg.baseFinderIgnoreNatural;

    const bool wasLoaded = rt.loadedCacheForWorld;
    if (cfg.baseFinderPersist && !wasLoaded) {
        rt.loadCacheForWorld(*host.logPath, settings, host.camX, host.camY, host.camZ);
    }
    const bool cacheLoaded = (!wasLoaded && rt.loadedCacheForWorld);
    bool settingsChanged = false;
    {
        LockGuard lk(rt.mutex);
        settingsChanged = rt.syncSettingsLocked(settings);
    }

    const int pcx = static_cast<int>(std::floor(host.camX)) >> 4;
    const int pcz = static_cast<int>(std::floor(host.camZ)) >> 4;
    const DWORD nowMs = GetTickCount();
    const int budget = BaseFinderChunkScanBudget();
    std::vector<std::pair<int, int> > chunkOrder;
    BuildBaseFinderChunkOffsets(settings.rangeChunks, chunkOrder);

    jclass mapCls = nullptr, colCls = nullptr, itCls = nullptr, entryCls = nullptr;
    jmethodID mEntrySet = nullptr, mIter = nullptr, mHN = nullptr, mNxt2 = nullptr, mGetKey = nullptr, mGetVal = nullptr;
    auto ensureFallbackIds = [&]() -> bool {
        if (mEntrySet && mIter && mHN && mNxt2 && mGetKey && mGetVal) return true;
        if (!mapCls) { mapCls = env->FindClass("java/util/Map"); if (env->ExceptionCheck()) { env->ExceptionClear(); mapCls = nullptr; } }
        if (!colCls) { colCls = env->FindClass("java/util/Collection"); if (env->ExceptionCheck()) { env->ExceptionClear(); colCls = nullptr; } }
        if (!itCls) { itCls = env->FindClass("java/util/Iterator"); if (env->ExceptionCheck()) { env->ExceptionClear(); itCls = nullptr; } }
        if (!entryCls) { entryCls = env->FindClass("java/util/Map$Entry"); if (env->ExceptionCheck()) { env->ExceptionClear(); entryCls = nullptr; } }
        if (mapCls && !mEntrySet) { mEntrySet = env->GetMethodID(mapCls, "entrySet", "()Ljava/util/Set;"); if (env->ExceptionCheck()) { env->ExceptionClear(); mEntrySet = nullptr; } }
        if (colCls && !mIter) { mIter = env->GetMethodID(colCls, "iterator", "()Ljava/util/Iterator;"); if (env->ExceptionCheck()) { env->ExceptionClear(); mIter = nullptr; } }
        if (itCls && !mHN) { mHN = env->GetMethodID(itCls, "hasNext", "()Z"); if (env->ExceptionCheck()) { env->ExceptionClear(); mHN = nullptr; } }
        if (itCls && !mNxt2) { mNxt2 = env->GetMethodID(itCls, "next", "()Ljava/lang/Object;"); if (env->ExceptionCheck()) { env->ExceptionClear(); mNxt2 = nullptr; } }
        if (entryCls && !mGetKey) { mGetKey = env->GetMethodID(entryCls, "getKey", "()Ljava/lang/Object;"); if (env->ExceptionCheck()) { env->ExceptionClear(); mGetKey = nullptr; } }
        if (entryCls && !mGetVal) { mGetVal = env->GetMethodID(entryCls, "getValue", "()Ljava/lang/Object;"); if (env->ExceptionCheck()) { env->ExceptionClear(); mGetVal = nullptr; } }
        return mEntrySet && mIter && mHN && mNxt2 && mGetKey && mGetVal;
    };

    int scanned = 0;
    bool dataChanged = false;
    for (size_t ci = 0; ci < chunkOrder.size() && scanned < budget; ++ci) {
        if (host.isWorldTransitionActive()) break;
        const int ccx = pcx + chunkOrder[ci].first;
        const int ccz = pcz + chunkOrder[ci].second;
        bool due = false;
        {
            LockGuard lk(rt.mutex);
            due = rt.tracker.needsScan(ccx, ccz, static_cast<unsigned int>(nowMs), pcx, pcz);
        }
        if (!due) continue;

        if (env->PushLocalFrame(128) < 0) {
            env->ExceptionClear();
            LockGuard lk(rt.mutex);
            rt.tracker.markScanned(ccx, ccz, static_cast<unsigned int>(nowMs));
            continue;
        }
        jobject chunkObj = env->CallObjectMethod(worldObj, *host.worldGetChunkMethod, ccx, ccz);
        if (env->ExceptionCheck()) { env->ExceptionClear(); env->PopLocalFrame(nullptr); continue; }
        if (!chunkObj) {
            env->PopLocalFrame(nullptr);
            LockGuard lk(rt.mutex);
            rt.tracker.markScanned(ccx, ccz, static_cast<unsigned int>(nowMs));
            continue;
        }
        ++scanned;
        if (IsEmptyChunk121(env, chunkObj, host)) {
            env->PopLocalFrame(nullptr);
            LockGuard lk(rt.mutex);
            rt.tracker.markScanned(ccx, ccz, static_cast<unsigned int>(nowMs));
            continue;
        }
        if (!*host.chunkBlockEntitiesMapField) {
            host.ensureChunkBEMap(env, chunkObj);
        }
        if (!*host.chunkBlockEntitiesMapField) {
            env->PopLocalFrame(nullptr);
            LockGuard lk(rt.mutex);
            rt.tracker.markScanned(ccx, ccz, static_cast<unsigned int>(nowMs));
            continue;
        }

        std::vector<BaseObservation> obs;
        jobject mapObj = env->GetObjectField(chunkObj, *host.chunkBlockEntitiesMapField);
        if (env->ExceptionCheck()) { env->ExceptionClear(); mapObj = nullptr; }
        bool scanOk = false;
        if (mapObj) {
            bool iterated = false;
            const bool isHashMap = *host.javaHashMapClass &&
                env->IsInstanceOf(mapObj, *host.javaHashMapClass) == JNI_TRUE;
            if (isHashMap && *host.javaHashMapTableField &&
                *host.javaHMNodeValueField && *host.javaHMNodeNextField) {
                bool tableExc = false;
                jobjectArray tbl = static_cast<jobjectArray>(
                    env->GetObjectField(mapObj, *host.javaHashMapTableField));
                if (env->ExceptionCheck()) { env->ExceptionClear(); tbl = nullptr; tableExc = true; }
                if (tbl) {
                    const jsize tlen = env->GetArrayLength(tbl);
                    if (env->ExceptionCheck()) {
                        env->ExceptionClear();
                        env->DeleteLocalRef(tbl);
                        tbl = nullptr;
                        tableExc = true;
                    }
                    if (tbl) {
                        iterated = true;
                        scanOk = true;
                        for (jsize ti = 0; ti < tlen; ++ti) {
                            jobject node = env->GetObjectArrayElement(tbl, ti);
                            if (env->ExceptionCheck()) { env->ExceptionClear(); node = nullptr; scanOk = false; }
                            while (node) {
                                jobject be = env->GetObjectField(node, *host.javaHMNodeValueField);
                                if (env->ExceptionCheck()) { env->ExceptionClear(); be = nullptr; scanOk = false; }
                                if (be) {
                                    const BaseBlockKind kind = ClassifyBE121(env, be, host);
                                    if (kind != BaseBlockKind::None) {
                                        jobject keyBp = *host.javaHMNodeKeyField
                                            ? env->GetObjectField(node, *host.javaHMNodeKeyField)
                                            : nullptr;
                                        if (env->ExceptionCheck()) { env->ExceptionClear(); keyBp = nullptr; scanOk = false; }
                                        int bx = 0, by = 0, bz = 0;
                                        if (ReadBEPos121(env, be, keyBp, bx, by, bz, host)) {
                                            BaseObservation o;
                                            o.x = bx; o.y = by; o.z = bz; o.kind = kind;
                                            obs.push_back(o);
                                        }
                                        if (keyBp) env->DeleteLocalRef(keyBp);
                                    }
                                    env->DeleteLocalRef(be);
                                }
                                jobject nxt = env->GetObjectField(node, *host.javaHMNodeNextField);
                                if (env->ExceptionCheck()) { env->ExceptionClear(); nxt = nullptr; scanOk = false; }
                                env->DeleteLocalRef(node);
                                node = nxt;
                            }
                        }
                        env->DeleteLocalRef(tbl);
                    }
                } else if (!tableExc) {
                    iterated = true;
                    scanOk = true;
                }
            }
            if (!iterated && ensureFallbackIds()) {
                jobject col = env->CallObjectMethod(mapObj, mEntrySet);
                if (env->ExceptionCheck()) { env->ExceptionClear(); col = nullptr; }
                if (col) {
                    jobject it = env->CallObjectMethod(col, mIter);
                    if (env->ExceptionCheck()) { env->ExceptionClear(); it = nullptr; }
                    if (it) {
                        scanOk = true;
                        while (true) {
                            jboolean hn = env->CallBooleanMethod(it, mHN);
                            if (env->ExceptionCheck()) { env->ExceptionClear(); scanOk = false; break; }
                            if (!hn) break;
                            jobject entryObj = env->CallObjectMethod(it, mNxt2);
                            if (env->ExceptionCheck()) { env->ExceptionClear(); scanOk = false; break; }
                            if (!entryObj) continue;
                            jobject keyBp = env->CallObjectMethod(entryObj, mGetKey);
                            if (env->ExceptionCheck()) { env->ExceptionClear(); keyBp = nullptr; }
                            jobject be = env->CallObjectMethod(entryObj, mGetVal);
                            if (env->ExceptionCheck()) {
                                env->ExceptionClear();
                                if (keyBp) env->DeleteLocalRef(keyBp);
                                env->DeleteLocalRef(entryObj);
                                scanOk = false;
                                break;
                            }
                            env->DeleteLocalRef(entryObj);
                            if (be) {
                                const BaseBlockKind kind = ClassifyBE121(env, be, host);
                                if (kind != BaseBlockKind::None) {
                                    int bx = 0, by = 0, bz = 0;
                                    if (ReadBEPos121(env, be, keyBp, bx, by, bz, host)) {
                                        BaseObservation o;
                                        o.x = bx; o.y = by; o.z = bz; o.kind = kind;
                                        obs.push_back(o);
                                    }
                                }
                                env->DeleteLocalRef(be);
                            }
                            if (keyBp) env->DeleteLocalRef(keyBp);
                        }
                        env->DeleteLocalRef(it);
                    }
                    env->DeleteLocalRef(col);
                }
            }
            env->DeleteLocalRef(mapObj);
        }
        env->PopLocalFrame(nullptr);

        if (!scanOk) {
            LockGuard lk(rt.mutex);
            rt.tracker.markScanned(ccx, ccz, static_cast<unsigned int>(nowMs));
            continue;
        }
        if (BaseObservationShouldProbeSupport(obs, settings.ignoreNatural)) {
            int probes = 0;
            for (size_t k = 0; k < obs.size() && probes < 6; ++k) {
                if (!IsSupportProbeCandidate(obs[k].kind)) continue;
                std::string belowDesc;
                if (host.getBlockAtIsNonAir(env, obs[k].x, obs[k].y - 1, obs[k].z, &belowDesc)) {
                    obs[k].naturalSupport = IsNaturalSupportBlockId(belowDesc);
                }
                ++probes;
            }
        }
        LockGuard lk(rt.mutex);
        const uint64_t ckey = BaseChunkKey(ccx, ccz);
        if (obs.empty()) {
            rt.chunkBeMarkers.erase(ckey);
            if (rt.tracker.removeEmptyInRangeChunk(ccx, ccz, static_cast<unsigned int>(nowMs))) {
                dataChanged = true;
            }
        } else {
            rt.chunkBeMarkers[ckey] = obs;
            if (rt.tracker.upsertChunk(ccx, ccz, obs, static_cast<unsigned int>(nowMs), settings)) {
                dataChanged = true;
            }
        }
        rt.liveMarkersDirty = true;
    }

    if (mapCls) env->DeleteLocalRef(mapCls);
    if (colCls) env->DeleteLocalRef(colCls);
    if (itCls) env->DeleteLocalRef(itCls);
    if (entryCls) env->DeleteLocalRef(entryCls);

    if (cfg.baseFinderEntities && !host.isWorldTransitionActive()) {
        if (host.clientWorldGetEntities && !*host.clientWorldGetEntities) {
            jclass wCls = env->GetObjectClass(worldObj);
            if (wCls) {
                EnsureMethodID(env, wCls, host.clientWorldGetEntities,
                    {"method_18112", "getEntities", "entitiesForRendering", "m_104812_"},
                    "()Ljava/lang/Iterable;");
                env->DeleteLocalRef(wCls);
            }
        }
        if (host.iterableIterator && host.iteratorHasNext && host.iteratorNext &&
            (!*host.iterableIterator || !*host.iteratorHasNext || !*host.iteratorNext)) {
            jclass iCls = env->FindClass("java/lang/Iterable");
            if (env->ExceptionCheck()) { env->ExceptionClear(); iCls = nullptr; }
            if (iCls) {
                *host.iterableIterator = env->GetMethodID(iCls, "iterator", "()Ljava/util/Iterator;");
                if (env->ExceptionCheck()) { env->ExceptionClear(); *host.iterableIterator = nullptr; }
                env->DeleteLocalRef(iCls);
            }
            jclass itc = env->FindClass("java/util/Iterator");
            if (env->ExceptionCheck()) { env->ExceptionClear(); itc = nullptr; }
            if (itc) {
                *host.iteratorHasNext = env->GetMethodID(itc, "hasNext", "()Z");
                if (env->ExceptionCheck()) { env->ExceptionClear(); *host.iteratorHasNext = nullptr; }
                *host.iteratorNext = env->GetMethodID(itc, "next", "()Ljava/lang/Object;");
                if (env->ExceptionCheck()) { env->ExceptionClear(); *host.iteratorNext = nullptr; }
                env->DeleteLocalRef(itc);
            }
        }
        if (host.clientWorldGetEntities && *host.clientWorldGetEntities &&
            host.iterableIterator && *host.iterableIterator &&
            host.iteratorHasNext && *host.iteratorHasNext &&
            host.iteratorNext && *host.iteratorNext &&
            *host.getX && *host.getY && *host.getZ) {
            std::unordered_map<uint64_t, std::vector<BaseObservation> > entByChunk;
            bool entScanOk = false;
            if (env->PushLocalFrame(64) >= 0) {
                jobject iterable = env->CallObjectMethod(worldObj, *host.clientWorldGetEntities);
                if (env->ExceptionCheck()) { env->ExceptionClear(); iterable = nullptr; }
                if (iterable) {
                    jobject it = env->CallObjectMethod(iterable, *host.iterableIterator);
                    if (env->ExceptionCheck()) { env->ExceptionClear(); it = nullptr; }
                    if (it) {
                        entScanOk = true;
                        int seen = 0;
                        while (true) {
                            jboolean hn = env->CallBooleanMethod(it, *host.iteratorHasNext);
                            if (env->ExceptionCheck()) { env->ExceptionClear(); entScanOk = false; break; }
                            if (!hn) break;
                            jobject ent = env->CallObjectMethod(it, *host.iteratorNext);
                            if (env->ExceptionCheck()) { env->ExceptionClear(); entScanOk = false; break; }
                            if (!ent) continue;
                            if (seen >= 4096) {
                                env->DeleteLocalRef(ent);
                                entScanOk = false;
                                break;
                            }
                            ++seen;
                            const BaseBlockKind kind = ClassifyEntity121(env, ent, host);
                            if (kind != BaseBlockKind::None) {
                                const double ex = env->CallDoubleMethod(ent, *host.getX);
                                const double ey = env->CallDoubleMethod(ent, *host.getY);
                                const double ez = env->CallDoubleMethod(ent, *host.getZ);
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
                    }
                }
                env->PopLocalFrame(nullptr);
            } else {
                env->ExceptionClear();
            }
            if (entScanOk) {
                LockGuard lk(rt.mutex);
                for (std::unordered_map<uint64_t, std::vector<BaseObservation> >::iterator eit =
                         rt.chunkEntMarkers.begin();
                     eit != rt.chunkEntMarkers.end(); ) {
                    const int dx = BaseChunkKeyX(eit->first) - pcx;
                    const int dz = BaseChunkKeyZ(eit->first) - pcz;
                    if (dx >= -settings.rangeChunks && dx <= settings.rangeChunks &&
                        dz >= -settings.rangeChunks && dz <= settings.rangeChunks) {
                        eit = rt.chunkEntMarkers.erase(eit);
                    } else {
                        ++eit;
                    }
                }
                for (std::unordered_map<uint64_t, std::vector<BaseObservation> >::const_iterator eit =
                         entByChunk.begin();
                     eit != entByChunk.end(); ++eit) {
                    rt.chunkEntMarkers[eit->first] = eit->second;
                }
                rt.liveMarkersDirty = true;
                if (rt.tracker.replaceEntitiesInRange(
                        entByChunk, pcx, pcz, settings.rangeChunks,
                        static_cast<unsigned int>(nowMs), settings)) {
                    dataChanged = true;
                }
            }
        }
    }

    // Clear stale signal layers when a scanner toggle is turned off, and trigger
    // immediate rescan when growth clues toggle on/off.
    if (rt.lastSectionClues && !cfg.baseFinderSectionClues) {
        rt.amethystHeat.clear();
        rt.lastAmethystPeakKeys.clear();
        rt.sectionLastMs.clear();
        LockGuard lk(rt.mutex);
        std::vector<uint64_t> keys;
        keys.reserve(rt.chunkSignalState.size());
        for (auto it = rt.chunkSignalState.begin(); it != rt.chunkSignalState.end(); ++it) {
            it->second.sectionCounts = BaseCounts();
            it->second.sectionBounds = BaseBounds3i();
            it->second.sectionWX = it->second.sectionWY = it->second.sectionWZ = it->second.sectionW = 0.0;
            it->second.amethystHeat = 0;
            keys.push_back(it->first);
        }
        for (size_t i = 0; i < keys.size(); ++i) {
            if (RecomputeChunkSignalLocked121(rt, BaseChunkKeyX(keys[i]), BaseChunkKeyZ(keys[i]),
                                               static_cast<unsigned int>(nowMs), settings)) {
                dataChanged = true;
            }
        }
        if (!cfg.baseFinderGrowthClues) {
            rt.chunkSignalCells.clear();
            rt.liveMarkersDirty = true;
        }
    }
    if (rt.lastLightScan && !cfg.baseFinderLightScan) {
        rt.lightLastMs.clear();
        LockGuard lk(rt.mutex);
        rt.chunkLightHits.clear();
        rt.liveMarkersDirty = true;
        std::vector<uint64_t> keys;
        keys.reserve(rt.chunkSignalState.size());
        for (auto it = rt.chunkSignalState.begin(); it != rt.chunkSignalState.end(); ++it) {
            it->second.lightAnomalies = 0;
            it->second.lightBounds = BaseBounds3i();
            it->second.lightWX = it->second.lightWY = it->second.lightWZ = it->second.lightW = 0.0;
            keys.push_back(it->first);
        }
        for (size_t i = 0; i < keys.size(); ++i) {
            if (RecomputeChunkSignalLocked121(rt, BaseChunkKeyX(keys[i]), BaseChunkKeyZ(keys[i]),
                                               static_cast<unsigned int>(nowMs), settings)) {
                dataChanged = true;
            }
        }
    }
    if (rt.lastGrowthClues != cfg.baseFinderGrowthClues) {
        rt.sectionLastMs.clear();
        if (!cfg.baseFinderGrowthClues && !cfg.baseFinderSectionClues) {
            LockGuard lk(rt.mutex);
            rt.chunkSignalCells.clear();
            rt.liveMarkersDirty = true;
        }
    }
    rt.lastSectionClues = cfg.baseFinderSectionClues;
    rt.lastLightScan = cfg.baseFinderLightScan;
    rt.lastGrowthClues = cfg.baseFinderGrowthClues;

    // Palette-gated section scan: redstone, pistons/observers, beehives/honey nests,
    // amethyst heat + immature-bud veto (Classic / DonutFolia palette fast-path), and growth clues.
    if ((cfg.baseFinderSectionClues || cfg.baseFinderGrowthClues) && !host.isWorldTransitionActive()) {
        host.ensureChestStateCaches(env, nullptr);
        int bottomY = -64;
        if (*host.worldGetBottomY) {
            const int b = env->CallIntMethod(worldObj, *host.worldGetBottomY);
            if (env->ExceptionCheck()) env->ExceptionClear();
            else if (b > -512 && b < 512) bottomY = b;
        }
        const int secRange = (std::min)(settings.rangeChunks, 8);
        std::vector<std::pair<int, int> > sOrder;
        BuildBaseFinderChunkOffsets(secRange, sOrder);
        int secScanned = 0;
        bool amethystDirty = false;
        for (size_t ci = 0; ci < sOrder.size() && secScanned < 2; ++ci) {
            if (host.isWorldTransitionActive()) break;
            const int scx = pcx + sOrder[ci].first;
            const int scz = pcz + sOrder[ci].second;
            const uint64_t skey = BaseChunkKey(scx, scz);
            std::unordered_map<uint64_t, DWORD>::const_iterator lit = rt.sectionLastMs.find(skey);
            if (lit != rt.sectionLastMs.end() && static_cast<DWORD>(nowMs - lit->second) < 15000u) {
                continue;
            }
            if (env->PushLocalFrame(64) < 0) { env->ExceptionClear(); break; }
            jobject chunkObj = env->CallObjectMethod(worldObj, *host.worldGetChunkMethod, scx, scz);
            if (env->ExceptionCheck() || !chunkObj || IsEmptyChunk121(env, chunkObj, host)) {
                if (env->ExceptionCheck()) env->ExceptionClear();
                env->PopLocalFrame(nullptr);
                continue;
            }
            host.ensureSectionMappings(env, chunkObj, worldObj);
            if (!*host.chunkGetSectionArray || !*host.sectionGetBlockState ||
                !*host.stateGetBlock || !*host.blockGetTranslationKey) {
                env->PopLocalFrame(nullptr);
                break;
            }
            jobjectArray sections = static_cast<jobjectArray>(
                env->CallObjectMethod(chunkObj, *host.chunkGetSectionArray));
            if (env->ExceptionCheck() || !sections) {
                if (env->ExceptionCheck()) env->ExceptionClear();
                env->PopLocalFrame(nullptr);
                break;
            }
            const jsize nsec = env->GetArrayLength(sections);
            bool paletteOk = g_extMap121.paletteReady;
            std::vector<BaseSignalCell> cells;
            BaseCounts sigCounts;
            BaseBounds3i sigBounds;
            double sigWX = 0.0, sigWY = 0.0, sigWZ = 0.0, sigW = 0.0;
            bool hasMidBlocks = false;
            bool sawBud = false, sawCluster = false;
            int grownAmethyst = 0, ungrownAmethyst = 0;

            for (jsize si = 0; si < nsec; ++si) {
                jobject sec = env->GetObjectArrayElement(sections, si);
                if (env->ExceptionCheck() || !sec) {
                    if (env->ExceptionCheck()) env->ExceptionClear();
                    continue;
                }
                if (!paletteOk) {
                    paletteOk = EnsurePaletteMappings121(env, sec, host, rt);
                    if (!paletteOk) {
                        env->DeleteLocalRef(sec);
                        break;
                    }
                }
                bool empty = false;
                if (*host.sectionIsEmpty) {
                    empty = env->CallBooleanMethod(sec, *host.sectionIsEmpty) == JNI_TRUE;
                    if (env->ExceptionCheck()) { env->ExceptionClear(); empty = false; }
                }
                if (empty) { env->DeleteLocalRef(sec); continue; }
                const int secMinY = bottomY + static_cast<int>(si) * 16;
                const bool overlapsMid = (secMinY + 15 >= -16 && secMinY <= 30);

                jobject container = env->GetObjectField(sec, g_extMap121.secStatesField);
                if (env->ExceptionCheck()) { env->ExceptionClear(); container = nullptr; }
                jobject dataObj = container ? env->GetObjectField(container, g_extMap121.containerDataField) : nullptr;
                if (env->ExceptionCheck()) { env->ExceptionClear(); dataObj = nullptr; }
                jobject palObj = dataObj ? env->GetObjectField(dataObj, g_extMap121.dataPaletteField) : nullptr;
                if (env->ExceptionCheck()) { env->ExceptionClear(); palObj = nullptr; }

                bool needScan = false;
                bool secHasNonAir = false;
                if (palObj) {
                    const jint pSize = env->CallIntMethod(palObj, g_extMap121.palGetSize);
                    if (!env->ExceptionCheck() && pSize > 0) {
                        if (pSize > 256) {
                            // Dense GlobalPalette section: cannot shortcut via palette, scan directly.
                            secHasNonAir = true;
                            needScan = true;
                        } else {
                            for (jint pi = 0; pi < pSize; ++pi) {
                                jobject pState = env->CallObjectMethod(palObj, g_extMap121.palValueFor, pi);
                                if (env->ExceptionCheck() || !pState) {
                                    if (env->ExceptionCheck()) env->ExceptionClear();
                                    continue;
                                }
                                jobject pBlk = env->CallObjectMethod(pState, *host.stateGetBlock);
                                if (env->ExceptionCheck() || !pBlk) {
                                    if (env->ExceptionCheck()) env->ExceptionClear();
                                    env->DeleteLocalRef(pState);
                                    continue;
                                }
                                BaseBlockKind pk = BaseBlockKind::None;
                                uint8_t pf = 0;
                                ClassifySignalBlock121(env, pBlk, host, pk, pf);
                                if ((pf & 1u) == 0) secHasNonAir = true;
                                if (pk == BaseBlockKind::AmethystBud) {
                                    sawBud = true;
                                    if (!rt.isDonutFolia || cfg.baseFinderGrowthClues) needScan = true;
                                } else if (pk == BaseBlockKind::AmethystCluster) {
                                    sawCluster = true;
                                    if (!rt.isDonutFolia || cfg.baseFinderGrowthClues) needScan = true;
                                } else if (pk == BaseBlockKind::BuddingAmethyst) {
                                    if ((!rt.isDonutFolia && cfg.baseFinderSectionClues) || cfg.baseFinderGrowthClues) {
                                        needScan = true;
                                    }
                                } else if (BaseIsGrowthPlantKind(pk) || pk == BaseBlockKind::Cocoa) {
                                    if (cfg.baseFinderGrowthClues) needScan = true;
                                } else if (pk != BaseBlockKind::None && cfg.baseFinderSectionClues) {
                                    needScan = true;
                                }
                                env->DeleteLocalRef(pBlk);
                                env->DeleteLocalRef(pState);
                            }
                        }
                    } else if (env->ExceptionCheck()) {
                        env->ExceptionClear();
                    }
                    env->DeleteLocalRef(palObj);
                }
                if (dataObj) env->DeleteLocalRef(dataObj);
                if (container) env->DeleteLocalRef(container);
                if (overlapsMid && secHasNonAir) hasMidBlocks = true;

                if (needScan) {
                    for (int ly = 0; ly < 16; ++ly) {
                        for (int lz = 0; lz < 16; ++lz) {
                            for (int lx = 0; lx < 16; ++lx) {
                                jobject st = env->CallObjectMethod(sec, *host.sectionGetBlockState, lx, ly, lz);
                                if (env->ExceptionCheck() || !st) {
                                    if (env->ExceptionCheck()) env->ExceptionClear();
                                    continue;
                                }
                                jobject blk = env->CallObjectMethod(st, *host.stateGetBlock);
                                if (env->ExceptionCheck() || !blk) {
                                    if (env->ExceptionCheck()) env->ExceptionClear();
                                    env->DeleteLocalRef(st);
                                    continue;
                                }
                                BaseBlockKind bk = BaseBlockKind::None;
                                uint8_t bf = 0;
                                ClassifySignalBlock121(env, blk, host, bk, bf);
                                env->DeleteLocalRef(blk);
                                if (bk != BaseBlockKind::None) {
                                    const int wx = (scx << 4) + lx;
                                    const int wy = secMinY + ly;
                                    const int wz = (scz << 4) + lz;
                                    uint8_t sub = static_cast<uint8_t>((bf >> 1) & 3u);
                                    if (bk == BaseBlockKind::HoneyNest) {
                                        EnsureBlockStateProps121(env, st, host);
                                        if (g_extMap121.honeyLevelProp && g_extMap121.stateHasProp &&
                                            g_extMap121.stateGetProp && g_extMap121.intVal) {
                                            jboolean has = env->CallBooleanMethod(st, g_extMap121.stateHasProp, g_extMap121.honeyLevelProp);
                                            if (!env->ExceptionCheck() && has) {
                                                jobject valObj = env->CallObjectMethod(st, g_extMap121.stateGetProp, g_extMap121.honeyLevelProp);
                                                if (!env->ExceptionCheck() && valObj) {
                                                    const jint lvl = env->CallIntMethod(valObj, g_extMap121.intVal);
                                                    if (!env->ExceptionCheck() && lvl > 0) sub = static_cast<uint8_t>((std::min)(static_cast<int>(lvl), 5));
                                                    else if (env->ExceptionCheck()) env->ExceptionClear();
                                                    env->DeleteLocalRef(valObj);
                                                } else if (env->ExceptionCheck()) env->ExceptionClear();
                                            } else if (env->ExceptionCheck()) env->ExceptionClear();
                                        }
                                        if (sub > 0 && cfg.baseFinderSectionClues) {
                                            ++sigCounts.honeyNests;
                                            sigBounds.include(wx, wy, wz);
                                            sigWX += wx + 0.5; sigWY += wy + 0.5; sigWZ += wz + 0.5; sigW += 1.0;
                                            if (cells.size() < 512) {
                                                BaseSignalCell sc;
                                                sc.x = wx; sc.y = wy; sc.z = wz; sc.kind = bk; sc.subStage = sub;
                                                cells.push_back(sc);
                                            }
                                        }
                                    } else if (bk == BaseBlockKind::AmethystCluster || bk == BaseBlockKind::AmethystBud) {
                                        if (cfg.baseFinderSectionClues && !rt.isDonutFolia) {
                                            if (bk == BaseBlockKind::AmethystCluster) {
                                                ++grownAmethyst;
                                            } else {
                                                EnsureBlockStateProps121(env, st, host);
                                                bool attachedBudding = false;
                                                if (g_extMap121.facingProp && g_extMap121.stateHasProp &&
                                                    g_extMap121.stateGetProp && g_extMap121.dirGetOpposite &&
                                                    g_extMap121.dirGetStepX && g_extMap121.dirGetStepY && g_extMap121.dirGetStepZ) {
                                                    jboolean has = env->CallBooleanMethod(st, g_extMap121.stateHasProp, g_extMap121.facingProp);
                                                    if (!env->ExceptionCheck() && has) {
                                                        jobject dirObj = env->CallObjectMethod(st, g_extMap121.stateGetProp, g_extMap121.facingProp);
                                                        if (!env->ExceptionCheck() && dirObj) {
                                                            jobject opp = env->CallObjectMethod(dirObj, g_extMap121.dirGetOpposite);
                                                            if (!env->ExceptionCheck() && opp) {
                                                                const int sx = env->CallIntMethod(opp, g_extMap121.dirGetStepX);
                                                                const int sy = env->CallIntMethod(opp, g_extMap121.dirGetStepY);
                                                                const int sz = env->CallIntMethod(opp, g_extMap121.dirGetStepZ);
                                                                if (!env->ExceptionCheck()) {
                                                                    std::string supDesc;
                                                                    if (host.getBlockAtIsNonAir(env, wx + sx, wy + sy, wz + sz, &supDesc)) {
                                                                        attachedBudding = (ClassifyBaseSignalBlockId(supDesc) == BaseBlockKind::BuddingAmethyst);
                                                                    }
                                                                } else env->ExceptionClear();
                                                                env->DeleteLocalRef(opp);
                                                            } else if (env->ExceptionCheck()) env->ExceptionClear();
                                                            env->DeleteLocalRef(dirObj);
                                                        } else if (env->ExceptionCheck()) env->ExceptionClear();
                                                    } else if (env->ExceptionCheck()) env->ExceptionClear();
                                                }
                                                if (attachedBudding) ++ungrownAmethyst;
                                                else ++grownAmethyst;
                                            }
                                        }
                                        if (cells.size() < 768) {
                                            BaseSignalCell sc;
                                            sc.x = wx; sc.y = wy; sc.z = wz; sc.kind = bk; sc.subStage = sub;
                                            cells.push_back(sc);
                                        }
                                    } else if (bk == BaseBlockKind::BuddingAmethyst) {
                                        if (((!rt.isDonutFolia && cfg.baseFinderSectionClues) || cfg.baseFinderGrowthClues) &&
                                            cells.size() < 768) {
                                            BaseSignalCell sc;
                                            sc.x = wx; sc.y = wy; sc.z = wz; sc.kind = bk; sc.subStage = sub;
                                            cells.push_back(sc);
                                        }
                                    } else if (BaseIsGrowthPlantKind(bk) || bk == BaseBlockKind::Cocoa) {
                                        if (cfg.baseFinderGrowthClues && cells.size() < 768) {
                                            BaseSignalCell sc;
                                            sc.x = wx; sc.y = wy; sc.z = wz; sc.kind = bk; sc.subStage = sub;
                                            cells.push_back(sc);
                                        }
                                    } else if (cfg.baseFinderSectionClues) {
                                        sigCounts.add(bk);
                                        sigBounds.include(wx, wy, wz);
                                        const double wt = static_cast<double>((std::max)(1, BaseBlockWeight(bk)));
                                        sigWX += (wx + 0.5) * wt; sigWY += (wy + 0.5) * wt; sigWZ += (wz + 0.5) * wt; sigW += wt;
                                        if (cells.size() < 512) {
                                            BaseSignalCell sc;
                                            sc.x = wx; sc.y = wy; sc.z = wz; sc.kind = bk; sc.subStage = sub;
                                            cells.push_back(sc);
                                        }
                                    }
                                }
                                env->DeleteLocalRef(st);
                            }
                        }
                    }
                }
                env->DeleteLocalRef(sec);
            }
            env->PopLocalFrame(nullptr);
            if (!paletteOk) break;
            ++secScanned;
            PruneTimestampMap121(rt.sectionLastMs, nowMs, 60000u, 1024);
            rt.sectionLastMs[skey] = nowMs;

            if (cfg.baseFinderSectionClues) {
                BaseAmethystChunkInfo aInfo;
                aInfo.hasMidBlocks = hasMidBlocks;
                if (rt.isDonutFolia) {
                    aInfo.hasUngrownBud = sawBud;
                    aInfo.selfHeat = (!sawBud && sawCluster) ? 1 : 0;
                } else {
                    aInfo.hasUngrownBud = ungrownAmethyst > 0;
                    aInfo.selfHeat = grownAmethyst;
                }
                rt.amethystHeat.upsertChunk(scx, scz, aInfo);
                amethystDirty = true;
            }
            {
                LockGuard lk(rt.mutex);
                if (cells.empty()) rt.chunkSignalCells.erase(skey);
                else rt.chunkSignalCells[skey] = std::move(cells);
                rt.liveMarkersDirty = true;
                if (cfg.baseFinderSectionClues) {
                    BaseFinderChunkSignalState& st = rt.chunkSignalState[skey];
                    st.sectionCounts = sigCounts;
                    st.sectionBounds = sigBounds;
                    st.sectionWX = sigWX;
                    st.sectionWY = sigWY;
                    st.sectionWZ = sigWZ;
                    st.sectionW = sigW;
                    if (RecomputeChunkSignalLocked121(rt, scx, scz, static_cast<unsigned int>(nowMs), settings)) {
                        dataChanged = true;
                    }
                }
            }
        }
        if (amethystDirty) {
            const std::vector<BaseAmethystPeak> peaks = rt.amethystHeat.computePeaks(6);
            std::unordered_map<uint64_t, int> peakMap;
            std::vector<uint64_t> affected = rt.lastAmethystPeakKeys;
            rt.lastAmethystPeakKeys.clear();
            for (size_t pi = 0; pi < peaks.size(); ++pi) {
                const uint64_t pk = BaseChunkKey(peaks[pi].cx, peaks[pi].cz);
                peakMap[pk] = peaks[pi].heat;
                rt.lastAmethystPeakKeys.push_back(pk);
                affected.push_back(pk);
            }
            std::sort(affected.begin(), affected.end());
            affected.erase(std::unique(affected.begin(), affected.end()), affected.end());

            LockGuard lk(rt.mutex);
            for (size_t ai = 0; ai < affected.size(); ++ai) {
                const uint64_t pk = affected[ai];
                const int pcxA = BaseChunkKeyX(pk);
                const int pczA = BaseChunkKeyZ(pk);
                std::unordered_map<uint64_t, int>::const_iterator pmit = peakMap.find(pk);
                const int nextHeat = (pmit != peakMap.end()) ? pmit->second : 0;
                rt.chunkSignalState[pk].amethystHeat = nextHeat;
                if (RecomputeChunkSignalLocked121(rt, pcxA, pczA, static_cast<unsigned int>(nowMs), settings)) {
                    dataChanged = true;
                }
            }
        }
    }

    // Block-light edge anomaly scan (ANBS+ style, Y=-58..30): reads DataLayer byte arrays via GetByteArrayRegion.
    if (cfg.baseFinderLightScan && !host.isWorldTransitionActive()) {
        host.ensureChestStateCaches(env, nullptr);
        if (EnsureLightMappings121(env, worldObj, host, rt)) {
            int bottomY = -64;
            if (*host.worldGetBottomY) {
                const int b = env->CallIntMethod(worldObj, *host.worldGetBottomY);
                if (env->ExceptionCheck()) env->ExceptionClear();
                else if (b > -512 && b < 512) bottomY = b;
            }
            const int lightRange = (std::min)(settings.rangeChunks, 8);
            std::vector<std::pair<int, int> > lOrder;
            BuildBaseFinderChunkOffsets(lightRange, lOrder);
            for (size_t li = 0; li < lOrder.size(); ++li) {
                const int lcx = pcx + lOrder[li].first;
                const int lcz = pcz + lOrder[li].second;
                const uint64_t lkey = BaseChunkKey(lcx, lcz);
                std::unordered_map<uint64_t, DWORD>::const_iterator it = rt.lightLastMs.find(lkey);
                if (it != rt.lightLastMs.end() && static_cast<DWORD>(nowMs - it->second) < 30000u) {
                    continue;
                }
                if (env->PushLocalFrame(64) < 0) { env->ExceptionClear(); break; }
                jobject eng = env->CallObjectMethod(worldObj, g_extMap121.worldGetLightEngine);
                jobject listener = (eng && !env->ExceptionCheck())
                    ? env->CallObjectMethod(eng, g_extMap121.lightGetLayerListener, g_extMap121.lightLayerBlock)
                    : nullptr;
                if (env->ExceptionCheck()) { env->ExceptionClear(); listener = nullptr; }
                if (!listener) { env->PopLocalFrame(nullptr); break; }

                std::vector<uint8_t> bufPool(static_cast<size_t>(9 * LightEdgeGrid::kSectionCount * 2048), 0);
                LightEdgeGrid grid;
                bool anyLight = false;
                for (int dx = -1; dx <= 1; ++dx) {
                    for (int dz = -1; dz <= 1; ++dz) {
                        for (int sIdx = 0; sIdx < LightEdgeGrid::kSectionCount; ++sIdx) {
                            const int sy = LightEdgeGrid::kFirstSection + sIdx;
                            jobject spos = env->CallStaticObjectMethod(
                                g_extMap121.sectionPosClass, g_extMap121.sectionPosOf,
                                lcx + dx, sy, lcz + dz);
                            if (env->ExceptionCheck() || !spos) {
                                if (env->ExceptionCheck()) env->ExceptionClear();
                                continue;
                            }
                            jobject dl = env->CallObjectMethod(listener, g_extMap121.listenerGetDataLayer, spos);
                            env->DeleteLocalRef(spos);
                            if (env->ExceptionCheck() || !dl) {
                                if (env->ExceptionCheck()) env->ExceptionClear();
                                continue;
                            }
                            bool empty = false;
                            if (g_extMap121.dataLayerIsEmpty) {
                                empty = env->CallBooleanMethod(dl, g_extMap121.dataLayerIsEmpty) == JNI_TRUE;
                                if (env->ExceptionCheck()) { env->ExceptionClear(); empty = false; }
                            }
                            if (!empty) {
                                jbyteArray barr = static_cast<jbyteArray>(
                                    env->CallObjectMethod(dl, g_extMap121.dataLayerGetData));
                                if (!env->ExceptionCheck() && barr && env->GetArrayLength(barr) == 2048) {
                                    const int slot = LightEdgeGrid::layerSlot(dx, dz, sIdx);
                                    uint8_t* dst = &bufPool[static_cast<size_t>(slot * 2048)];
                                    env->GetByteArrayRegion(barr, 0, 2048, reinterpret_cast<jbyte*>(dst));
                                    if (!env->ExceptionCheck()) {
                                        grid.layers[slot] = dst;
                                        anyLight = true;
                                    } else {
                                        env->ExceptionClear();
                                    }
                                    env->DeleteLocalRef(barr);
                                } else {
                                    if (env->ExceptionCheck()) env->ExceptionClear();
                                    if (barr) env->DeleteLocalRef(barr);
                                }
                            }
                            env->DeleteLocalRef(dl);
                        }
                    }
                }
                std::vector<LightEdgePos> hits;
                bool lightScanOk = !anyLight;
                if (anyLight) {
                    // Pure-C++ pre-pass over light layers only so we query block states ONLY
                    // on rare light-0 beside light-4 candidate cells and their light-4 neighbors.
                    std::vector<LightEdgePos> candidates;
                    CollectLightEdgeCandidates(grid, candidates, 4096);
                    if (candidates.empty()) {
                        lightScanOk = true;
                    } else {
                        jobject centerChunk = env->CallObjectMethod(worldObj, *host.worldGetChunkMethod, lcx, lcz);
                        if (env->ExceptionCheck() || !centerChunk || IsEmptyChunk121(env, centerChunk, host)) {
                            if (env->ExceptionCheck()) env->ExceptionClear();
                            centerChunk = nullptr;
                        }
                        if (centerChunk) host.ensureSectionMappings(env, centerChunk, worldObj);
                        if (centerChunk && *host.chunkGetSectionArray && *host.sectionGetBlockState && *host.stateGetBlock) {
                            jobjectArray sections = static_cast<jobjectArray>(
                                env->CallObjectMethod(centerChunk, *host.chunkGetSectionArray));
                            if (!env->ExceptionCheck() && sections) {
                                lightScanOk = true;
                                const jsize nsec = env->GetArrayLength(sections);
                                const int bottomSec = FloorDiv16(bottomY);
                                bool borderChecked[4] = { false, false, false, false }; // -X, +X, -Z, +Z
                                bool borderLoaded[4] = { false, false, false, false };
                                auto isBorderChunkLoaded = [&](int lx, int lz) -> bool {
                                    int bi = -1, ncx = lcx, ncz = lcz;
                                    if (lx < 0) { bi = 0; ncx = lcx - 1; }
                                    else if (lx >= 16) { bi = 1; ncx = lcx + 1; }
                                    else if (lz < 0) { bi = 2; ncz = lcz - 1; }
                                    else if (lz >= 16) { bi = 3; ncz = lcz + 1; }
                                    if (bi < 0) return true;
                                    if (!borderChecked[bi]) {
                                        borderChecked[bi] = true;
                                        jobject nc = env->CallObjectMethod(worldObj, *host.worldGetChunkMethod, ncx, ncz);
                                        if (env->ExceptionCheck()) { env->ExceptionClear(); nc = nullptr; }
                                        if (nc) {
                                            borderLoaded[bi] = !IsEmptyChunk121(env, nc, host);
                                            env->DeleteLocalRef(nc);
                                        }
                                    }
                                    return borderLoaded[bi];
                                };
                                auto isCellOpen = [&](int lx, int wy, int lz) -> bool {
                                    if (wy < LightEdgeGrid::kMinY || wy > LightEdgeGrid::kMaxY) return false;
                                    if (lx >= 0 && lx < 16 && lz >= 0 && lz < 16) {
                                        const int si = FloorDiv16(wy) - bottomSec;
                                        if (si < 0 || si >= nsec) return false;
                                        jobject sec = env->GetObjectArrayElement(sections, si);
                                        if (env->ExceptionCheck() || !sec) {
                                            if (env->ExceptionCheck()) env->ExceptionClear();
                                            return false;
                                        }
                                        bool secEmpty = false;
                                        if (*host.sectionIsEmpty) {
                                            secEmpty = env->CallBooleanMethod(sec, *host.sectionIsEmpty) == JNI_TRUE;
                                            if (env->ExceptionCheck()) { env->ExceptionClear(); secEmpty = false; }
                                        }
                                        bool open = secEmpty;
                                        if (!secEmpty) {
                                            jobject st = env->CallObjectMethod(sec, *host.sectionGetBlockState, lx, wy & 15, lz);
                                            if (!env->ExceptionCheck() && st) {
                                                jobject blk = env->CallObjectMethod(st, *host.stateGetBlock);
                                                env->DeleteLocalRef(st);
                                                if (!env->ExceptionCheck() && blk) {
                                                    BaseBlockKind bk = BaseBlockKind::None;
                                                    uint8_t bf = 0;
                                                    ClassifySignalBlock121(env, blk, host, bk, bf);
                                                    env->DeleteLocalRef(blk);
                                                    open = ((bf & 1u) != 0 || bk == BaseBlockKind::AmethystCluster);
                                                } else if (env->ExceptionCheck()) env->ExceptionClear();
                                            } else if (env->ExceptionCheck()) env->ExceptionClear();
                                        }
                                        env->DeleteLocalRef(sec);
                                        return open;
                                    }
                                    if (!isBorderChunkLoaded(lx, lz)) return false;
                                    std::string desc;
                                    const bool nonAir = host.getBlockAtIsNonAir(
                                        env, (lcx << 4) + lx, wy, (lcz << 4) + lz, &desc);
                                    const std::string id = BlockEspNormalizeId(desc);
                                    return id == "air" || id == "cave_air" || id == "void_air" ||
                                           (nonAir && id == "amethyst_cluster");
                                };

                                static const int kDirs[6][3] = {
                                    {1, 0, 0}, {-1, 0, 0}, {0, 1, 0}, {0, -1, 0}, {0, 0, 1}, {0, 0, -1}
                                };
                                std::unordered_set<int> queriedOpen;
                                std::unordered_set<int> queriedChecked;
                                auto checkOpenCached = [&](int lx, int wy, int lz) -> bool {
                                    const int key = ((wy - LightEdgeGrid::kMinY) * LightEdgeGrid::kPadW + (lz + 1)) * LightEdgeGrid::kPadW + (lx + 1);
                                    if (queriedChecked.find(key) != queriedChecked.end()) {
                                        return queriedOpen.find(key) != queriedOpen.end();
                                    }
                                    queriedChecked.insert(key);
                                    const bool ok = isCellOpen(lx, wy, lz);
                                    if (ok) {
                                        queriedOpen.insert(key);
                                        grid.setOpen(lx, wy, lz, true);
                                    }
                                    return ok;
                                };
                                for (size_t ci = 0; ci < candidates.size(); ++ci) {
                                    const LightEdgePos& cp = candidates[ci];
                                    if (!checkOpenCached(cp.x, cp.y, cp.z)) continue;
                                    for (int d = 0; d < 6; ++d) {
                                        const int nx = cp.x + kDirs[d][0];
                                        const int ny = cp.y + kDirs[d][1];
                                        const int nz = cp.z + kDirs[d][2];
                                        if (grid.lightAtLocal(nx, ny, nz) == LightEdgeGrid::kEdgeLight) {
                                            if (checkOpenCached(nx, ny, nz)) break;
                                        }
                                    }
                                }
                            } else if (env->ExceptionCheck()) env->ExceptionClear();
                        }
                        if (lightScanOk) {
                            DetectBlockLightAnomalies(grid, lcx, lcz, hits, 256);
                        }
                    }
                }
                env->PopLocalFrame(nullptr);
                if (!lightScanOk) break;
                PruneTimestampMap121(rt.lightLastMs, nowMs, 60000u, 1024);
                rt.lightLastMs[lkey] = nowMs;
                {
                    LockGuard lk(rt.mutex);
                    BaseFinderChunkSignalState& st = rt.chunkSignalState[lkey];
                    st.lightAnomalies = static_cast<int>(hits.size());
                    st.lightBounds = BaseBounds3i();
                    st.lightWX = st.lightWY = st.lightWZ = st.lightW = 0.0;
                    if (!hits.empty()) {
                        for (size_t hi = 0; hi < hits.size(); ++hi) {
                            st.lightBounds.include(hits[hi].x, hits[hi].y, hits[hi].z);
                            st.lightWX += hits[hi].x + 0.5;
                            st.lightWY += hits[hi].y + 0.5;
                            st.lightWZ += hits[hi].z + 0.5;
                        }
                        st.lightW = static_cast<double>(hits.size());
                        rt.chunkLightHits[lkey] = std::move(hits);
                        rt.liveMarkersDirty = true;
                    } else {
                        if (rt.chunkLightHits.erase(lkey) > 0) rt.liveMarkersDirty = true;
                    }
                    if (RecomputeChunkSignalLocked121(rt, lcx, lcz, static_cast<unsigned int>(nowMs), settings)) {
                        dataChanged = true;
                    }
                }
                break;
            }
        }
    }

    EvictDistantLiveCaches121(
        rt, pcx, pcz, settings.rangeChunks + 4,
        (std::min)(settings.rangeChunks, 8) + BaseAmethystHeatTracker::kDefaultSimRadius + 1);

    if (cfg.baseFinderTunnels && !host.isWorldTransitionActive()) {
        host.ensureChestStateCaches(env, nullptr);
        int bottomY = -64;
        if (*host.worldGetBottomY) {
            const int b = env->CallIntMethod(worldObj, *host.worldGetBottomY);
            if (env->ExceptionCheck()) env->ExceptionClear();
            else if (b > -512 && b < 512) bottomY = b;
        }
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
            jobject chunkObj = env->CallObjectMethod(worldObj, *host.worldGetChunkMethod, tcx, tcz);
            if (env->ExceptionCheck() || !chunkObj || IsEmptyChunk121(env, chunkObj, host)) {
                if (env->ExceptionCheck()) env->ExceptionClear();
                env->PopLocalFrame(nullptr);
                continue;
            }
            host.ensureSectionMappings(env, chunkObj, worldObj);
            if (!*host.chunkGetSectionArray || !*host.sectionGetBlockState || !*host.stateGetBlock) {
                env->PopLocalFrame(nullptr);
                break;
            }
            if (*host.worldGetBottomY && bottomY == -64) {
                const int b = env->CallIntMethod(worldObj, *host.worldGetBottomY);
                if (env->ExceptionCheck()) env->ExceptionClear();
                else if (b > -512 && b < 512) bottomY = b;
            }
            jobjectArray sections = static_cast<jobjectArray>(
                env->CallObjectMethod(chunkObj, *host.chunkGetSectionArray));
            if (env->ExceptionCheck() || !sections) {
                if (env->ExceptionCheck()) env->ExceptionClear();
                env->PopLocalFrame(nullptr);
                break;
            }
            const int baseY = bottomY + 4;
            const int height = 44;
            std::vector<uint8_t> grid(static_cast<size_t>(16 * 16 * height), 1);
            const jsize nsec = env->GetArrayLength(sections);
            for (jsize si = 0; si < nsec; ++si) {
                const int secMinY = bottomY + static_cast<int>(si) * 16;
                const int secMaxY = secMinY + 16;
                if (secMaxY <= baseY || secMinY >= baseY + height) continue;
                jobject sec = env->GetObjectArrayElement(sections, si);
                if (env->ExceptionCheck() || !sec) {
                    if (env->ExceptionCheck()) env->ExceptionClear();
                    continue;
                }
                bool empty = false;
                if (*host.sectionIsEmpty) {
                    empty = env->CallBooleanMethod(sec, *host.sectionIsEmpty) == JNI_TRUE;
                    if (env->ExceptionCheck()) { env->ExceptionClear(); empty = false; }
                }
                const int yStart = (std::max)(0, baseY - secMinY);
                const int yEnd = (std::min)(16, baseY + height - secMinY);
                if (empty) {
                    for (int ly = yStart; ly < yEnd; ++ly) {
                        const int gy = secMinY + ly - baseY;
                        for (int lz = 0; lz < 16; ++lz)
                            for (int lx = 0; lx < 16; ++lx)
                                grid[static_cast<size_t>((gy * 16 + lz) * 16 + lx)] = 0;
                    }
                } else {
                    for (int ly = yStart; ly < yEnd; ++ly) {
                        const int gy = secMinY + ly - baseY;
                        for (int lz = 0; lz < 16; ++lz) {
                            for (int lx = 0; lx < 16; ++lx) {
                                jobject st = env->CallObjectMethod(sec, *host.sectionGetBlockState, lx, ly, lz);
                                if (env->ExceptionCheck() || !st) {
                                    if (env->ExceptionCheck()) env->ExceptionClear();
                                    continue;
                                }
                                jobject blk = env->CallObjectMethod(st, *host.stateGetBlock);
                                if (env->ExceptionCheck() || !blk) {
                                    if (env->ExceptionCheck()) env->ExceptionClear();
                                    env->DeleteLocalRef(st);
                                    continue;
                                }
                                grid[static_cast<size_t>((gy * 16 + lz) * 16 + lx)] =
                                    ClassifySolidBlock121(env, blk, host);
                                env->DeleteLocalRef(blk);
                                env->DeleteLocalRef(st);
                            }
                        }
                    }
                }
                env->DeleteLocalRef(sec);
            }
            env->PopLocalFrame(nullptr);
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

    env->DeleteLocalRef(worldObj);

    if (cfg.baseFinderAutoRtp && host.setClientDrainHook) {
        LockGuard dlk(g_drainMtx121);
        if (!rt.drainRegistered) {
            host.setClientDrainHook(DrainBaseFinderRtpClientThread121);
            rt.drainRegistered = true;
        }
    }

    rt.finalizeTick(*host.ctx, cfg, settings, *host.logPath,
                    dataChanged, worldChanged || cacheLoaded, settingsChanged,
                    host.camX, host.camY, host.camZ, nowMs,
                    host.screenOpen, host.health, host.healthValid, 0,
                    ScheduleRtp121, env);
}

} // namespace lc
