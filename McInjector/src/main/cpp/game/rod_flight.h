#pragma once

#include "../auto_rod_core.h"
#include "../jni_core/lookup.h"
#include "game_view.h"

namespace lc {
namespace game {

// Called once at use time under the version adapter's mapping lock. Snapshot
// the list before iterating so a departing player cannot shift the indices.
struct RodPlayerList {
    jfieldID players = nullptr;
    jmethodID toArray = nullptr;

    template<class ReadPosition>
    int estimate(JNIEnv* env, jobject world, jobject self, const PlayerState& eye,
                 int fallback, bool modern, ReadPosition readPosition) {
        if (!world || !self) return fallback;
        if (!players) {
            jclass cls = env->GetObjectClass(world);
            if (env->ExceptionCheck()) { env->ExceptionClear(); return fallback; }
            if (!cls) return fallback;
            if (modern) {
                for (const char* sig : {"Ljava/util/List;", "Lit/unimi/dsi/fastutil/objects/ObjectList;"}) {
                    if (lc::EnsureFieldID(env, cls, &players,
                        {"field_24730", "field_44861", "players", "f_104595_"}, sig)) break;
                }
            } else {
                lc::EnsureFieldID(env, cls, &players,
                    {"playerEntities", "field_73010_i"}, "Ljava/util/List;");
            }
            env->DeleteLocalRef(cls);
        }
        if (!players) return fallback;
        if (!toArray) {
            jclass cls = env->FindClass("java/util/Collection");
            if (env->ExceptionCheck()) { env->ExceptionClear(); return fallback; }
            if (!cls) return fallback;
            lc::EnsureMethodID(env, cls, &toArray, {"toArray"}, "()[Ljava/lang/Object;");
            env->DeleteLocalRef(cls);
        }
        if (!toArray) return fallback;
        jobject list = env->GetObjectField(world, players);
        if (env->ExceptionCheck()) { env->ExceptionClear(); return fallback; }
        if (!list) return fallback;
        jobjectArray snapshot = static_cast<jobjectArray>(env->CallObjectMethod(list, toArray));
        if (env->ExceptionCheck()) { env->ExceptionClear(); return fallback; }
        if (!snapshot) return fallback;
        const jsize count = env->GetArrayLength(snapshot);
        if (env->ExceptionCheck()) { env->ExceptionClear(); return fallback; }
        autorod::FlightEstimate estimate;
        for (jsize i = 0; i < count && i < 128; ++i) {
            jobject other = env->GetObjectArrayElement(snapshot, i);
            if (env->ExceptionCheck()) { env->ExceptionClear(); return fallback; }
            if (!other) continue;
            double x, y, z;
            if (!env->IsSameObject(other, self) && readPosition(other, x, y, z)) {
                estimate.consider(x - eye.x, y - eye.eyeY, z - eye.z, eye.yaw, eye.pitch);
            }
            env->DeleteLocalRef(other);
        }
        return estimate.ticks(modern, fallback);
    }
};

} // namespace game
} // namespace lc
