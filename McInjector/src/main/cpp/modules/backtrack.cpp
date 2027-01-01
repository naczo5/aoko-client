#include "backtrack.h"
#include "../jni_core/backtrack.inc"
#include <cmath>

namespace lc {
namespace game {

namespace {

std::string DescribeAndClearException(JNIEnv* env) {
    if (!env || !env->ExceptionCheck()) return std::string();
    std::string detail;
    if (env->functions && env->functions->ExceptionOccurred &&
        env->functions->GetObjectClass && env->functions->GetMethodID &&
        env->functions->CallObjectMethodV && env->functions->GetStringUTFChars &&
        env->functions->ReleaseStringUTFChars) {
        jthrowable ex = env->ExceptionOccurred();
        env->ExceptionClear();
        if (ex) {
            jclass cls = env->GetObjectClass(ex);
            jmethodID toStr = cls ? env->GetMethodID(cls, "toString", "()Ljava/lang/String;") : nullptr;
            if (env->ExceptionCheck()) { env->ExceptionClear(); toStr = nullptr; }
            if (toStr) {
                jstring js = static_cast<jstring>(env->CallObjectMethod(ex, toStr));
                if (env->ExceptionCheck()) { env->ExceptionClear(); js = nullptr; }
                if (js) {
                    const char* utf = env->GetStringUTFChars(js, nullptr);
                    if (utf) {
                        detail = utf;
                        env->ReleaseStringUTFChars(js, utf);
                    }
                    if (env->functions->DeleteLocalRef) env->DeleteLocalRef(js);
                }
            }
            if (cls && env->functions->DeleteLocalRef) env->DeleteLocalRef(cls);
            if (env->functions->DeleteLocalRef) env->DeleteLocalRef(ex);
        }
    } else {
        env->ExceptionClear();
    }
    return detail;
}

} // namespace

bool BacktrackModule::canTrack(GameView& view, const SharedConfig& cfg) {
    if (!cfg.backtrackWeaponOnly) return true;
    ItemStackInfo held;
    const int slot = view.selectedSlot();
    return slot >= 0 && slot < 9 && view.readHotbarSlot(slot, held) &&
           !held.empty && (held.sword || held.axe || held.mace);
}

bool BacktrackModule::isRemotePlayerTarget(JNIEnv* env, jobject target) {
    if (!env || !target) return false;
    if (!env->functions || !env->functions->GetObjectClass || !env->functions->GetSuperclass ||
        !env->functions->GetMethodID || !env->functions->CallObjectMethodV ||
        !env->functions->GetStringUTFChars || !env->functions->ReleaseStringUTFChars) {
        return true; // minimal fake JNI table in unit tests
    }
    if (remotePlayerClass_ && env->functions->IsInstanceOf) {
        const jboolean match = env->IsInstanceOf(target, remotePlayerClass_);
        if (env->ExceptionCheck()) { env->ExceptionClear(); return false; }
        return match == JNI_TRUE;
    }
    jclass cls = env->GetObjectClass(target);
    if (env->ExceptionCheck() || !cls) { env->ExceptionClear(); return false; }
    jclass classCls = env->GetObjectClass(cls);
    jmethodID getSimpleName = classCls
        ? env->GetMethodID(classCls, "getSimpleName", "()Ljava/lang/String;")
        : nullptr;
    if (env->ExceptionCheck()) { env->ExceptionClear(); getSimpleName = nullptr; }
    if (classCls && env->functions->DeleteLocalRef) env->DeleteLocalRef(classCls);
    if (!getSimpleName) {
        if (env->functions->DeleteLocalRef) env->DeleteLocalRef(cls);
        return true;
    }
    bool isRemote = false;
    jclass cur = cls;
    while (cur) {
        jstring js = static_cast<jstring>(env->CallObjectMethod(cur, getSimpleName));
        if (env->ExceptionCheck()) { env->ExceptionClear(); js = nullptr; }
        if (js) {
            const char* utf = env->GetStringUTFChars(js, nullptr);
            if (utf) {
                const std::string name(utf);
                env->ReleaseStringUTFChars(js, utf);
                if (name == "RemotePlayer" || name == "OtherClientPlayerEntity" ||
                    name == "EntityOtherPlayerMP" || name == "class_745" ||
                    name == "C_54810664" || name == "bex") {
                    isRemote = true;
                    if (!remotePlayerClass_ && env->functions->NewGlobalRef) {
                        jobject ref = env->NewGlobalRef(cur);
                        if (env->ExceptionCheck()) { env->ExceptionClear(); ref = nullptr; }
                        remotePlayerClass_ = static_cast<jclass>(ref);
                    }
                }
            }
            if (env->functions->DeleteLocalRef) env->DeleteLocalRef(js);
        }
        jclass parent = isRemote ? nullptr : env->GetSuperclass(cur);
        if (env->ExceptionCheck()) { env->ExceptionClear(); parent = nullptr; }
        if (env->functions->DeleteLocalRef) env->DeleteLocalRef(cur);
        cur = parent;
    }
    return isRemote;
}

void BacktrackModule::setTrackedTarget(JNIEnv* env, jobject target, int id, ULONGLONG now) {
    bool sameObject = false;
    if (trackedTarget_ && trackedId_ == id) {
        if (!env || !env->functions || !env->functions->IsSameObject) {
            sameObject = true;
        } else {
            sameObject = env->IsSameObject(trackedTarget_, target) == JNI_TRUE;
            if (env->ExceptionCheck()) { env->ExceptionClear(); sameObject = false; }
        }
    }
    if (sameObject) {
        lastEngageMs_ = now;
        return;
    }
    clearTrackedTarget(env);
    if (!env || !target) return;
    jobject global = env->NewGlobalRef(target);
    if (env->ExceptionCheck() || !global) {
        env->ExceptionClear();
        return;
    }
    trackedTarget_ = global;
    trackedId_ = id;
    lastEngageMs_ = now;
}

void BacktrackModule::clearTrackedTarget(JNIEnv* env) {
    if (trackedTarget_ && env) {
        env->DeleteGlobalRef(trackedTarget_);
    }
    trackedTarget_ = nullptr;
    trackedId_ = 0;
    lastEngageMs_ = 0;
}

bool BacktrackModule::load(JNIEnv* env, jobject loader) {
    if (helper_) return true;
    if (!loader) return false;
    // The game loader retains the helper across DLL reloads. No native
    // callbacks are registered, so queued releases never enter an unloaded DLL.
    jclass cls = env->DefineClass("com/aoko/helper/Backtrack", loader,
        reinterpret_cast<const jbyte*>(kBacktrackClass), sizeof(kBacktrackClass));
    if (env->ExceptionCheck()) { env->ExceptionClear(); cls = nullptr; }
    if (!cls) {
        jclass cl = env->GetObjectClass(loader);
        if (env->ExceptionCheck() || !cl) { env->ExceptionClear(); return false; }
        jmethodID loadClass = env->GetMethodID(cl, "loadClass", "(Ljava/lang/String;)Ljava/lang/Class;");
        if (env->ExceptionCheck() || !loadClass) { env->ExceptionClear(); return false; }
        jstring name = env->NewStringUTF("com.aoko.helper.Backtrack");
        if (env->ExceptionCheck() || !name) { env->ExceptionClear(); return false; }
        cls = static_cast<jclass>(env->CallObjectMethod(loader, loadClass, name));
        if (env->ExceptionCheck() || !cls) { env->ExceptionClear(); return false; }
    }
    poll_ = env->GetStaticMethodID(cls, "poll", "(Ljava/lang/Object;Ljava/lang/Object;IDDDIIDDZZ)[D");
    if (env->ExceptionCheck() || !poll_) { env->ExceptionClear(); return false; }
    helper_ = static_cast<jclass>(env->NewGlobalRef(cls));
    if (env->ExceptionCheck()) { env->ExceptionClear(); helper_ = nullptr; }
    return helper_ != nullptr;
}

void BacktrackModule::update(JNIEnv* env, BridgeContext& ctx, jobject loader,
        jobject player, jobject target, int id, const PlayerState& me, const SharedConfig& cfg) {
    BacktrackMarker next;
    std::string exDetail;
    bool ok = load(env, loader);
    if (ok) {
        if (!polling_)
            ctx.logRateLimited("backtrack.target", "Backtrack tracking combat target", 5000);
        polling_ = true;
        jdoubleArray pos = static_cast<jdoubleArray>(env->CallStaticObjectMethod(
            helper_, poll_, player, target, id, me.x, me.y, me.z, cfg.backtrackDelayMs,
            cfg.backtrackCooldownMs, cfg.backtrackMinRange, cfg.backtrackMaxRange,
            cfg.backtrackRetreatOnly, cfg.backtrackReleaseOnHit));
        if (env->ExceptionCheck()) { exDetail = DescribeAndClearException(env); ok = false; }
        const bool nowHolding = ok && pos;
        if (nowHolding && !observedHold_) {
            holdStartedMs_ = GetTickCount64();
            ctx.logRateLimited("backtrack.hold", "Backtrack holding movement, configured delay " +
                std::to_string(cfg.backtrackDelayMs) + " ms", 5000);
        } else if (!nowHolding && observedHold_) {
            const ULONGLONG heldMs = holdStartedMs_ ? (GetTickCount64() - holdStartedMs_) : 0;
            holdStartedMs_ = 0;
            ctx.logRateLimited("backtrack.release", "Backtrack released hold after " +
                std::to_string(heldMs) + " ms (queue empty)", 2000);
        }
        observedHold_ = nowHolding;
        if (observedHold_ && cfg.backtrackShowPosition) {
            jdouble xyz[3] = {};
            env->GetDoubleArrayRegion(pos, 0, 3, xyz);
            if (env->ExceptionCheck()) { exDetail = DescribeAndClearException(env); ok = false; }
            else if (std::isfinite(xyz[0]) && std::isfinite(xyz[1]) && std::isfinite(xyz[2])) {
                next.x = xyz[0]; next.y = xyz[1]; next.z = xyz[2];
                next.sampled = GetTickCount64();
            }
        }
    }
    if (!ok) {
        reset(env, ctx);
        failed_ = true;
        failureMs_ = GetTickCount();
        const char* reason = helper_ ? "Movement mapping or game channel unavailable"
                                     : "Java helper or Netty unavailable";
        std::string msg = std::string("Backtrack: ") + reason;
        if (!exDetail.empty()) msg += " (" + exDetail + ")";
        ctx.logRateLimited("backtrack.failure", msg, 5000);
        ctx.setModuleStatus("backtrack", reason);
        return;
    }
    if (failed_) ctx.setModuleStatus("backtrack", "");
    failed_ = false;
    LockGuard lock(mutex_);
    marker_ = next;
}

bool BacktrackModule::marker(BacktrackMarker& out) {
    LockGuard lock(mutex_);
    out = marker_;
    return out.sampled && GetTickCount64() - out.sampled < 150;
}

void BacktrackModule::reset(JNIEnv* env, BridgeContext& ctx) {
    if (observedHold_) {
        const ULONGLONG heldMs = holdStartedMs_ ? (GetTickCount64() - holdStartedMs_) : 0;
        holdStartedMs_ = 0;
        ctx.logRateLimited("backtrack.release", "Backtrack released hold after " +
            std::to_string(heldMs) + " ms (reset)", 2000);
    }
    if (polling_ && helper_) {
        env->CallStaticObjectMethod(helper_, poll_, nullptr, nullptr, 0, 0., 0., 0., 0, 0, 0., 0., 0, 0);
        if (env->ExceptionCheck()) {
            std::string exDetail = DescribeAndClearException(env);
            if (!exDetail.empty()) {
                ctx.logRateLimited("backtrack.reset-failure",
                    "Backtrack release error: " + exDetail, 5000);
            }
        }
    }
    clearTrackedTarget(env);
    if (failed_) ctx.setModuleStatus("backtrack", "");
    polling_ = observedHold_ = failed_ = false;
    holdStartedMs_ = 0;
    LockGuard lock(mutex_);
    marker_ = BacktrackMarker();
}

void BacktrackModule::shutdown(JNIEnv* env, BridgeContext& ctx) {
    reset(env, ctx);
    if (remotePlayerClass_ && env) env->DeleteGlobalRef(remotePlayerClass_);
    remotePlayerClass_ = nullptr;
    if (helper_ && env) env->DeleteGlobalRef(helper_);
    helper_ = nullptr;
    poll_ = nullptr;
}

} // namespace game
} // namespace lc
