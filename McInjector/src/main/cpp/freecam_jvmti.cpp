// freecam_jvmti.cpp
// Shared JVMTI camera/turn/input hook backend for Freecam on both 1.8.9 and 1.21+/26.x.
//
// Threading model:
// - The worker thread calls Tick() (~50 Hz) to arm hooks lazily, observe GameView
//   state, drive FreecamCore lifecycle & Ownership leases, and publish active/restore
//   intent flags.
// - Native callbacks (onCameraSetup / onCameraUpdate, onEntityTurnD / onEntityTurnF,
//   onMovementInputTick) execute on the game client/render thread, advancing camera
//   flight at full framerate with zero JNI calls while disabled (~1 atomic load).

#include "freecam_jvmti.h"

#include "freecam_bytecode.h"
#include "jni_core/calamus_189.h"
#include "nick_hider_jvmti.h"
#include "win_sync.h"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstring>
#include <string>
#include <vector>

namespace freecam_jvmti {
namespace {

static const DWORD kArmRetryMs = 15000;
static const DWORD kIdsRetryMs = 2000;
static const int kMaxIdsResolveAttempts = 10;
static const DWORD kDrainTimeoutMs = 2000;
static const char* const kHelperClassName = "lc/aoko/NativeFreecamHook";
static const char* const kHelperClassDotted = "lc.aoko.NativeFreecamHook";

void (*s_log)(const std::string&) = nullptr;
JavaVM* s_vm = nullptr;
Generation s_generation = Generation::Modern121;
std::atomic<bool> s_installed{false};
std::atomic<bool> s_shuttingDown{false};
std::atomic<bool> s_activeFast{false};
std::atomic<bool> s_allowInteractFast{false};
std::atomic<bool> s_staySneakingFast{false};
std::atomic<bool> s_pendingRestore{false};
std::atomic<unsigned long long> s_sessionGen{0};
std::atomic<bool> s_hooksArmed{false};
std::atomic<bool> s_everInjected{false};
std::atomic<long> s_callbacksInFlight{0};

std::atomic<bool> s_injectedCamera{false};
std::atomic<bool> s_injectedTurn{false};
std::atomic<bool> s_injectedInput{false};

int s_hookToken = 0;
jclass s_helperClass = nullptr;

Mutex s_refMutex;
jobject s_mcGlobal = nullptr;
jobject s_loaderGlobal = nullptr;
DWORD s_nextArmAttemptMs = 0;
std::string s_lastArmFailure;

// Shared module coordinator (owns FreecamCore + Ownership leases).
lc::game::FreecamModule s_module;

// High-resolution frame timer for smooth flight.
Mutex s_timeMutex;
bool s_hasLastFrameQpc = false;
LONGLONG s_lastFrameQpc = 0;
LONGLONG s_qpcFreq = 0;

// Cached Modern (1.21+ / 26.x) JNI references and option restore state.
struct ModernState {
    bool idsResolved = false;
    int idsResolveAttempts = 0;
    DWORD nextIdsResolveMs = 0;
    unsigned long long appliedSessionGen = 0;
    bool smartCullApplied = false;
    bool bobViewApplied = false;
    bool fovScaleApplied = false;

    jfieldID playerField = nullptr;
    jfieldID optionsField = nullptr;
    jfieldID smartCullField = nullptr;
    jmethodID getWindowMethod = nullptr;
    jmethodID windowHandleMethod = nullptr;
    bool usesSdlInput = false;
    jclass glfwClass = nullptr;
    jmethodID glfwGetKeyMethod = nullptr;
    jmethodID glfwGetMouseButtonMethod = nullptr;

    jmethodID camSetPos = nullptr;
    jmethodID camSetRot = nullptr;
    jfieldID camDetachedField = nullptr;

    jfieldID bobViewField = nullptr;
    jfieldID fovEffectScaleField = nullptr;
    jfieldID optionValueField = nullptr;
    jmethodID getCameraTypeMethod = nullptr;
    jmethodID enumOrdinalMethod = nullptr;
    jmethodID enumNameMethod = nullptr;
    jclass doubleClass = nullptr;
    jmethodID doubleValueOf = nullptr;
    jmethodID doubleValue = nullptr;
    jclass booleanClass = nullptr;
    jobject boolFalse = nullptr;
    jobject boolTrue = nullptr;

    jfieldID keyForward = nullptr;
    jfieldID keyBack = nullptr;
    jfieldID keyLeft = nullptr;
    jfieldID keyRight = nullptr;
    jfieldID keyJump = nullptr;
    jfieldID keySneak = nullptr;
    jfieldID keySprint = nullptr;
    jfieldID keyAttack = nullptr;
    jfieldID keyUse = nullptr;
    jmethodID keySetDown = nullptr;
    jmethodID keyGetBoundKey = nullptr;
    jfieldID keyBoundKeyField = nullptr;
    jfieldID keyClickCountField = nullptr;
    jmethodID inputKeyGetValue = nullptr;
    jmethodID inputKeyGetType = nullptr;
    jfieldID inputKeyTypeField = nullptr;

    // 1.21.2+ Input record & 1.21.5+ Vec2
    bool checkedNewInput = false;
    int inputResolveAttempts = 0;
    DWORD nextInputIdsResolveMs = 0;
    bool usesNewInput = false;
    jfieldID inputKeyPressesField = nullptr;
    jfieldID inputMoveVectorField = nullptr;
    jobject emptyInputObj = nullptr;
    jobject sneakInputObj = nullptr;
    jobject zeroVec2Obj = nullptr;
    // 1.21.0-1.21.4 mutable fields
    jfieldID inputForwardImpulse = nullptr;
    jfieldID inputLeftImpulse = nullptr;
    jfieldID inputUp = nullptr;
    jfieldID inputDown = nullptr;
    jfieldID inputLeft = nullptr;
    jfieldID inputRight = nullptr;
    jfieldID inputJumping = nullptr;
    jfieldID inputShift = nullptr;

    // Saved option state (restored on exit only if still matching owned value).
    bool savedSmartCull = false;
    bool oldSmartCull = true;
    bool savedBobView = false;
    bool oldBobView = true;
    bool savedFovScale = false;
    double oldFovScale = 1.0;

    bool hasRefs() const {
        return glfwClass || doubleClass || booleanClass || boolFalse || boolTrue ||
               emptyInputObj || sneakInputObj || zeroVec2Obj;
    }

    void clearRefs(JNIEnv* env) {
        if (env) {
            if (glfwClass) env->DeleteGlobalRef(glfwClass);
            if (doubleClass) env->DeleteGlobalRef(doubleClass);
            if (booleanClass) env->DeleteGlobalRef(booleanClass);
            if (boolFalse) env->DeleteGlobalRef(boolFalse);
            if (boolTrue) env->DeleteGlobalRef(boolTrue);
            if (emptyInputObj) env->DeleteGlobalRef(emptyInputObj);
            if (sneakInputObj) env->DeleteGlobalRef(sneakInputObj);
            if (zeroVec2Obj) env->DeleteGlobalRef(zeroVec2Obj);
        }
        *this = ModernState();
    }
} s_modern;

// Cached Legacy (1.8.9) JNI references and camera/option restore state.
struct LegacyState {
    bool idsResolved = false;
    int idsResolveAttempts = 0;
    DWORD nextIdsResolveMs = 0;
    unsigned long long appliedSessionGen = 0;

    jfieldID playerField = nullptr;
    jfieldID worldField = nullptr;
    jfieldID settingsField = nullptr;
    jfieldID renderViewField = nullptr;
    jfieldID entityRendererField = nullptr;
    jfieldID renderGlobalField = nullptr;
    jfieldID currentScreenField = nullptr;
    jfieldID renderHandField = nullptr;
    jfieldID viewBobbingField = nullptr;
    jfieldID thirdPersonViewField = nullptr;

    jfieldID keyForward = nullptr;
    jfieldID keyBack = nullptr;
    jfieldID keyLeft = nullptr;
    jfieldID keyRight = nullptr;
    jfieldID keyJump = nullptr;
    jfieldID keySneak = nullptr;
    jfieldID keySprint = nullptr;
    jfieldID keyAttack = nullptr;
    jfieldID keyUse = nullptr;
    jfieldID keyCodeField = nullptr;
    jfieldID keyPressedField = nullptr;
    jfieldID keyPressTimeField = nullptr;
    jclass lwjglKeyboard = nullptr;
    jmethodID keyboardIsKeyDown = nullptr;
    jclass lwjglMouse = nullptr;
    jmethodID mouseIsButtonDown = nullptr;

    jfieldID moveForwardField = nullptr;
    jfieldID moveStrafeField = nullptr;
    jfieldID moveJumpField = nullptr;
    jfieldID moveSneakField = nullptr;

    jclass otherPlayerClass = nullptr;
    jmethodID otherPlayerCtor = nullptr;
    jmethodID getGameProfile = nullptr;
    jfieldID posX = nullptr, posY = nullptr, posZ = nullptr;
    jfieldID prevPosX = nullptr, prevPosY = nullptr, prevPosZ = nullptr;
    jfieldID lastTickPosX = nullptr, lastTickPosY = nullptr, lastTickPosZ = nullptr;
    jfieldID rotYaw = nullptr, rotPitch = nullptr;
    jfieldID prevRotYaw = nullptr, prevRotPitch = nullptr;
    jfieldID rotYawHead = nullptr, prevRotYawHead = nullptr;
    jfieldID noClipField = nullptr;
    jfieldID chunkXField = nullptr, chunkZField = nullptr;
    jmethodID setInvisible = nullptr;
    jmethodID getEyeHeight = nullptr;
    jmethodID markBlockRange = nullptr;

    jobject freeEntity = nullptr;
    jobject savedRenderView = nullptr;
    bool savedViewBobbing = false;
    bool oldViewBobbing = true;
    bool savedThirdPerson = false;
    int oldThirdPerson = 0;
    bool savedRenderHand = false;
    bool oldRenderHand = true;
    int lastChunkX = 0x7fffffff;
    int lastChunkZ = 0x7fffffff;

    bool hasRefs() const {
        return lwjglKeyboard || lwjglMouse || otherPlayerClass || freeEntity || savedRenderView;
    }

    void clearRefs(JNIEnv* env) {
        if (env) {
            if (lwjglKeyboard) env->DeleteGlobalRef(lwjglKeyboard);
            if (lwjglMouse) env->DeleteGlobalRef(lwjglMouse);
            if (otherPlayerClass) env->DeleteGlobalRef(otherPlayerClass);
            if (freeEntity) env->DeleteGlobalRef(freeEntity);
            if (savedRenderView) env->DeleteGlobalRef(savedRenderView);
        }
        *this = LegacyState();
    }
} s_legacy;

// Snapshots copied under s_stateMutex so callbacks never read cleared globals or IDs.
struct ModernFrameSnapshot {
    jfieldID optionsField = nullptr;
    jmethodID getWindowMethod = nullptr;
    jmethodID windowHandleMethod = nullptr;
    bool usesSdlInput = false;
    jclass glfwClass = nullptr; // local ref owned by caller
    jmethodID glfwGetKeyMethod = nullptr;
    jmethodID glfwGetMouseButtonMethod = nullptr;
    jfieldID keyForward = nullptr;
    jfieldID keyBack = nullptr;
    jfieldID keyLeft = nullptr;
    jfieldID keyRight = nullptr;
    jfieldID keyJump = nullptr;
    jfieldID keySneak = nullptr;
    jfieldID keySprint = nullptr;
    jfieldID keyAttack = nullptr;
    jfieldID keyUse = nullptr;
    jmethodID keySetDown = nullptr;
    jmethodID keyGetBoundKey = nullptr;
    jfieldID keyBoundKeyField = nullptr;
    jfieldID keyClickCountField = nullptr;
    jmethodID inputKeyGetValue = nullptr;
    jmethodID inputKeyGetType = nullptr;
    jfieldID inputKeyTypeField = nullptr;
    jmethodID enumNameMethod = nullptr;
    jmethodID camSetPos = nullptr;
    jmethodID camSetRot = nullptr;
    jfieldID camDetachedField = nullptr;

    void release(JNIEnv* env) {
        if (env && glfwClass) env->DeleteLocalRef(glfwClass);
        glfwClass = nullptr;
    }
};

struct LegacyFrameSnapshot {
    jfieldID settingsField = nullptr;
    jclass lwjglKeyboard = nullptr; // local ref owned by caller
    jmethodID keyboardIsKeyDown = nullptr;
    jclass lwjglMouse = nullptr; // local ref owned by caller
    jmethodID mouseIsButtonDown = nullptr;
    jfieldID keyForward = nullptr;
    jfieldID keyBack = nullptr;
    jfieldID keyLeft = nullptr;
    jfieldID keyRight = nullptr;
    jfieldID keyJump = nullptr;
    jfieldID keySneak = nullptr;
    jfieldID keySprint = nullptr;
    jfieldID keyAttack = nullptr;
    jfieldID keyUse = nullptr;
    jfieldID keyCodeField = nullptr;
    jfieldID keyPressedField = nullptr;
    jfieldID keyPressTimeField = nullptr;

    void release(JNIEnv* env) {
        if (env && lwjglKeyboard) env->DeleteLocalRef(lwjglKeyboard);
        if (env && lwjglMouse) env->DeleteLocalRef(lwjglMouse);
        lwjglKeyboard = nullptr;
        lwjglMouse = nullptr;
    }
};

Mutex s_stateMutex;

// Double-checked lease matching nick_hider_jvmti.cpp so Shutdown() never frees
// the DLL between checking s_shuttingDown and incrementing s_callbacksInFlight.
class CallbackLease {
public:
    CallbackLease() : active_(false) {
        if (s_shuttingDown.load(std::memory_order_acquire)) return;
        s_callbacksInFlight.fetch_add(1, std::memory_order_acq_rel);
        if (!s_shuttingDown.load(std::memory_order_acquire)) {
            active_ = true;
        } else {
            s_callbacksInFlight.fetch_sub(1, std::memory_order_acq_rel);
        }
    }
    ~CallbackLease() {
        if (active_) s_callbacksInFlight.fetch_sub(1, std::memory_order_acq_rel);
    }
    bool Active() const { return active_; }

private:
    bool active_;
};

void Log(const std::string& msg) {
    if (s_log) s_log(msg);
}

void ClearExc(JNIEnv* env) {
    if (env && env->ExceptionCheck()) env->ExceptionClear();
}

std::string DescribePendingException(JNIEnv* env) {
    if (!env || !env->ExceptionCheck()) return {};
    jthrowable ex = env->ExceptionOccurred();
    env->ExceptionClear();
    if (!ex) return "unknown exception";

    std::string result = "exception";
    jclass throwableClass = env->FindClass("java/lang/Throwable");
    if (throwableClass && !env->ExceptionCheck()) {
        jmethodID toString = env->GetMethodID(
            throwableClass, "toString", "()Ljava/lang/String;");
        if (toString && !env->ExceptionCheck()) {
            jstring text = static_cast<jstring>(env->CallObjectMethod(ex, toString));
            if (!env->ExceptionCheck() && text) {
                const char* utf = env->GetStringUTFChars(text, nullptr);
                if (utf) {
                    result = utf;
                    env->ReleaseStringUTFChars(text, utf);
                }
                env->DeleteLocalRef(text);
            } else {
                ClearExc(env);
            }
        } else {
            ClearExc(env);
        }
        env->DeleteLocalRef(throwableClass);
    } else {
        ClearExc(env);
    }
    env->DeleteLocalRef(ex);
    return result;
}

bool TimeReached(DWORD now, DWORD target) {
    return target == 0 || static_cast<int>(now - target) >= 0;
}

bool IsCurrentProcessForeground() {
    HWND fg = GetForegroundWindow();
    if (!fg) return false;
    DWORD pid = 0;
    GetWindowThreadProcessId(fg, &pid);
    return pid == GetCurrentProcessId();
}

std::vector<std::string> LegacyHookMethodNames(const char* ownerMcp,
                                               const char* mcpName,
                                               const char* srgName,
                                               const char* sig) {
    std::vector<std::string> names;
    auto pushUnique = [&](const char* s) {
        if (!s || !*s) return;
        for (size_t i = 0; i < names.size(); ++i) {
            if (names[i] == s) return;
        }
        names.push_back(s);
    };
    if (calamus189::Active()) {
        const std::string calSig = calamus189::TranslateDescriptor(sig);
        const char* ownerCal = ownerMcp ? calamus189::TranslateClass(ownerMcp) : nullptr;
        const char* inputs[2] = { mcpName, srgName };
        for (int k = 0; k < 2; ++k) {
            if (!inputs[k]) continue;
            const char* cands[16] = {};
            const std::size_t n = calamus189::MemberCandidates(
                inputs[k], calSig.c_str(), true, cands, 16, ownerCal);
            for (std::size_t i = 0; i < n; ++i) pushUnique(cands[i]);
        }
    }
    pushUnique(mcpName);
    pushUnique(srgName);
    return names;
}

int TargetSlotForName(const char* name) {
    if (!name) return -1;
    if (s_generation == Generation::Modern121) {
        static const char* const kCamera[] = {
            "net/minecraft/client/render/Camera", "net/minecraft/class_4184",
            "net/minecraft/client/Camera", nullptr
        };
        static const char* const kEntity[] = {
            "net/minecraft/entity/Entity", "net/minecraft/class_1297",
            "net/minecraft/world/entity/Entity", nullptr
        };
        static const char* const kInput[] = {
            "net/minecraft/client/input/KeyboardInput", "net/minecraft/class_743",
            "net/minecraft/client/player/KeyboardInput", nullptr
        };
        for (int i = 0; kCamera[i]; ++i) if (std::strcmp(name, kCamera[i]) == 0) return 0;
        for (int i = 0; kEntity[i]; ++i) if (std::strcmp(name, kEntity[i]) == 0) return 1;
        for (int i = 0; kInput[i]; ++i) if (std::strcmp(name, kInput[i]) == 0) return 2;
        return -1;
    }
    if (calamus189::MatchesClass(name, "net/minecraft/client/renderer/EntityRenderer")) return 0;
    if (calamus189::MatchesClass(name, "net/minecraft/entity/Entity")) return 1;
    if (calamus189::MatchesClass(name, "net/minecraft/util/MovementInputFromOptions")) return 2;
    return -1;
}

bool IsTargetSignature(const char* signature) {
    if (!signature || signature[0] != 'L') return false;
    std::string name(signature + 1);
    if (!name.empty() && name[name.size() - 1] == ';') name.resize(name.size() - 1);
    return TargetSlotForName(name.c_str()) >= 0;
}

bool RestoreLoadedTargetsToVanilla() {
    jvmtiEnv* jvmti = lc::SharedJvmtiEnv();
    if (!jvmti || !lc::HasJvmtiRetransform()) return false;

    jint classCount = 0;
    jclass* classes = nullptr;
    if (jvmti->GetLoadedClasses(&classCount, &classes) != JVMTI_ERROR_NONE || !classes) {
        return false;
    }
    std::vector<jclass> targets;
    for (jint i = 0; i < classCount; ++i) {
        char* signature = nullptr;
        if (jvmti->GetClassSignature(classes[i], &signature, nullptr) == JVMTI_ERROR_NONE &&
            signature) {
            if (IsTargetSignature(signature)) targets.push_back(classes[i]);
            jvmti->Deallocate(reinterpret_cast<unsigned char*>(signature));
        }
    }
    const bool restored = targets.empty() ||
        lc::SharedJvmtiRetransformClasses(targets.data(), static_cast<jint>(targets.size()));
    jvmti->Deallocate(reinterpret_cast<unsigned char*>(classes));
    return restored;
}

bool WaitForCallbacksToDrain(DWORD timeoutMs) {
    const DWORD started = GetTickCount();
    while (s_callbacksInFlight.load(std::memory_order_acquire) != 0) {
        if (GetTickCount() - started >= timeoutMs) return false;
        Sleep(1);
    }
    return true;
}

bool HasTargetFrames(JNIEnv* env, jvmtiEnv* jvmti, bool& queryOk) {
    queryOk = false;
    if (!env || !jvmti) return true;

    jint threadCount = 0;
    jthread* threads = nullptr;
    if (jvmti->GetAllThreads(&threadCount, &threads) != JVMTI_ERROR_NONE || !threads) {
        return true;
    }

    bool found = false;
    bool failed = false;
    for (jint i = 0; i < threadCount && !found; ++i) {
        jvmtiFrameInfo frames[128] = {};
        jint frameCount = 0;
        const jvmtiError stackError =
            jvmti->GetStackTrace(threads[i], 0, 128, frames, &frameCount);
        if (stackError != JVMTI_ERROR_NONE) {
            if (stackError != JVMTI_ERROR_THREAD_NOT_ALIVE) failed = true;
            continue;
        }
        for (jint f = 0; f < frameCount; ++f) {
            jclass declaringClass = nullptr;
            if (jvmti->GetMethodDeclaringClass(frames[f].method, &declaringClass) !=
                    JVMTI_ERROR_NONE || !declaringClass) {
                failed = true;
                continue;
            }
            char* signature = nullptr;
            if (jvmti->GetClassSignature(declaringClass, &signature, nullptr) ==
                    JVMTI_ERROR_NONE && signature) {
                found = IsTargetSignature(signature);
                jvmti->Deallocate(reinterpret_cast<unsigned char*>(signature));
            } else {
                failed = true;
            }
            env->DeleteLocalRef(declaringClass);
            if (found) break;
        }
    }
    for (jint i = 0; i < threadCount; ++i) {
        env->DeleteLocalRef(threads[i]);
    }
    jvmti->Deallocate(reinterpret_cast<unsigned char*>(threads));
    queryOk = !failed;
    return found;
}

bool WaitForTargetFramesToDrain(JNIEnv* env, DWORD timeoutMs) {
    jvmtiEnv* jvmti = lc::SharedJvmtiEnv();
    if (!env || !jvmti) return false;
    const DWORD started = GetTickCount();
    while (true) {
        bool queryOk = false;
        const bool hasTargetFrame = HasTargetFrames(env, jvmti, queryOk);
        if (!queryOk) return false;
        if (!hasTargetFrame) return true;
        if (GetTickCount() - started >= timeoutMs) return false;
        Sleep(1);
    }
}

jfieldID FindFieldAny(JNIEnv* env, jclass cls, const char* const* names, const char* const* sigs) {
    if (!env || !cls) return nullptr;
    for (int ni = 0; names[ni]; ++ni) {
        for (int si = 0; sigs[si]; ++si) {
            jfieldID id = env->GetFieldID(cls, names[ni], sigs[si]);
            if (id && !env->ExceptionCheck()) return id;
            ClearExc(env);
        }
    }
    return nullptr;
}

jfieldID FindField(JNIEnv* env, jclass cls, const char* const* names, const char* sig) {
    const char* sigs[2] = { sig, nullptr };
    return FindFieldAny(env, cls, names, sigs);
}

jmethodID FindMethodAny(JNIEnv* env, jclass cls, const char* const* names, const char* const* sigs) {
    if (!env || !cls) return nullptr;
    for (int ni = 0; names[ni]; ++ni) {
        for (int si = 0; sigs[si]; ++si) {
            jmethodID id = env->GetMethodID(cls, names[ni], sigs[si]);
            if (id && !env->ExceptionCheck()) return id;
            ClearExc(env);
        }
    }
    return nullptr;
}

jmethodID FindMethod(JNIEnv* env, jclass cls, const char* const* names, const char* sig) {
    const char* sigs[2] = { sig, nullptr };
    return FindMethodAny(env, cls, names, sigs);
}

jfieldID FindLegacyField(JNIEnv* env, jclass cls, const char* ownerMcp,
                         const char* const* names, const char* sig) {
    if (!env || !cls) return nullptr;
    if (calamus189::Active()) {
        const std::string calSig = calamus189::TranslateDescriptor(sig);
        const char* ownerCal = ownerMcp ? calamus189::TranslateClass(ownerMcp) : nullptr;
        for (int ni = 0; names[ni]; ++ni) {
            const char* cands[16] = {};
            const std::size_t n = calamus189::MemberCandidates(
                names[ni], calSig.c_str(), false, cands, 16, ownerCal);
            for (std::size_t ci = 0; ci < n; ++ci) {
                jfieldID id = env->GetFieldID(cls, cands[ci], calSig.c_str());
                if (id && !env->ExceptionCheck()) return id;
                ClearExc(env);
            }
            if (calSig != sig) {
                jfieldID id = env->GetFieldID(cls, names[ni], calSig.c_str());
                if (id && !env->ExceptionCheck()) return id;
                ClearExc(env);
            }
        }
    }
    return FindField(env, cls, names, sig);
}

jmethodID FindLegacyMethod(JNIEnv* env, jclass cls, const char* ownerMcp,
                           const char* const* names, const char* sig) {
    if (!env || !cls) return nullptr;
    if (calamus189::Active()) {
        const std::string calSig = calamus189::TranslateDescriptor(sig);
        const char* ownerCal = ownerMcp ? calamus189::TranslateClass(ownerMcp) : nullptr;
        for (int ni = 0; names[ni]; ++ni) {
            const char* cands[16] = {};
            const std::size_t n = calamus189::MemberCandidates(
                names[ni], calSig.c_str(), true, cands, 16, ownerCal);
            for (std::size_t ci = 0; ci < n; ++ci) {
                jmethodID id = env->GetMethodID(cls, cands[ci], calSig.c_str());
                if (id && !env->ExceptionCheck()) return id;
                ClearExc(env);
            }
            if (calSig != sig) {
                jmethodID id = env->GetMethodID(cls, names[ni], calSig.c_str());
                if (id && !env->ExceptionCheck()) return id;
                ClearExc(env);
            }
        }
    }
    return FindMethod(env, cls, names, sig);
}

jclass LoadGameClass(JNIEnv* env, jobject loader, const char* dotted, const char* internal) {
    if (!env) return nullptr;
    if (loader && dotted) {
        jclass loaderCls = env->GetObjectClass(loader);
        if (loaderCls) {
            jmethodID loadClass = env->GetMethodID(
                loaderCls, "loadClass", "(Ljava/lang/String;)Ljava/lang/Class;");
            ClearExc(env);
            if (loadClass) {
                jstring jname = env->NewStringUTF(dotted);
                jobject cls = jname ? env->CallObjectMethod(loader, loadClass, jname) : nullptr;
                ClearExc(env);
                if (jname) env->DeleteLocalRef(jname);
                env->DeleteLocalRef(loaderCls);
                if (cls) return static_cast<jclass>(cls);
            } else {
                env->DeleteLocalRef(loaderCls);
            }
        }
        ClearExc(env);
    }
    if (internal) {
        jclass cls = env->FindClass(internal);
        if (cls && !env->ExceptionCheck()) return cls;
        ClearExc(env);
    }
    return nullptr;
}

jclass LoadLegacyGameClass(JNIEnv* env, jobject loader, const char* internalMcp) {
    if (!env || !internalMcp) return nullptr;
    if (calamus189::Active()) {
        const char* calInternal = calamus189::TranslateClass(internalMcp);
        if (calInternal && std::strcmp(calInternal, internalMcp) != 0) {
            std::string calDotted(calInternal);
            std::replace(calDotted.begin(), calDotted.end(), '/', '.');
            jclass cls = LoadGameClass(env, loader, calDotted.c_str(), calInternal);
            if (cls) return cls;
        }
    }
    std::string dotted(internalMcp);
    std::replace(dotted.begin(), dotted.end(), '/', '.');
    return LoadGameClass(env, loader, dotted.c_str(), internalMcp);
}

jobject LocalMcRef(JNIEnv* env) {
    LockGuard lock(s_refMutex);
    return (env && s_mcGlobal) ? env->NewLocalRef(s_mcGlobal) : nullptr;
}

jobject LocalLoaderRef(JNIEnv* env) {
    LockGuard lock(s_refMutex);
    return (env && s_loaderGlobal) ? env->NewLocalRef(s_loaderGlobal) : nullptr;
}

double ConsumeFrameDtSeconds() {
    LockGuard lock(s_timeMutex);
    if (s_qpcFreq <= 0) {
        LARGE_INTEGER freq = {};
        if (QueryPerformanceFrequency(&freq) && freq.QuadPart > 0) {
            s_qpcFreq = freq.QuadPart;
        } else {
            return 0.016;
        }
    }
    LARGE_INTEGER now = {};
    if (!QueryPerformanceCounter(&now)) return 0.016;
    if (!s_hasLastFrameQpc) {
        s_lastFrameQpc = now.QuadPart;
        s_hasLastFrameQpc = true;
        return 0.0;
    }
    const double dt = static_cast<double>(now.QuadPart - s_lastFrameQpc) /
                      static_cast<double>(s_qpcFreq);
    s_lastFrameQpc = now.QuadPart;
    if (!std::isfinite(dt) || dt < 0.0) return 0.0;
    const double maxStep = lc::freecam::FreecamCore::kMaxStepSeconds;
    return dt > maxStep ? maxStep : dt;
}

void ResetFrameTimer() {
    LockGuard lock(s_timeMutex);
    s_hasLastFrameQpc = false;
    s_lastFrameQpc = 0;
}

int GlfwKeyToVk(int code) {
    if (code >= 'A' && code <= 'Z') return code;
    if (code >= '0' && code <= '9') return code;
    switch (code) {
    case 32: return VK_SPACE;
    case 340: return VK_LSHIFT;
    case 341: return VK_LCONTROL;
    case 342: return VK_LMENU;
    case 344: return VK_RSHIFT;
    case 345: return VK_RCONTROL;
    case 346: return VK_RMENU;
    case 262: return VK_RIGHT;
    case 263: return VK_LEFT;
    case 264: return VK_DOWN;
    case 265: return VK_UP;
    default: return 0;
    }
}

// Minecraft 26.3+ replaced GLFW with SDL3, so InputConstants.Key.getValue()
// returns SDL scancodes (e.g. W=26, A=4, S=22, D=7, Space=44, LShift=225, LCtrl=224).
int SdlScancodeToVk(int sc) {
    if (sc >= 4 && sc <= 29) return 'A' + (sc - 4);
    if (sc >= 30 && sc <= 38) return '1' + (sc - 30);
    if (sc == 39) return '0';
    if (sc >= 58 && sc <= 69) return VK_F1 + (sc - 58);
    switch (sc) {
    case 40: return VK_RETURN;
    case 41: return VK_ESCAPE;
    case 42: return VK_BACK;
    case 43: return VK_TAB;
    case 44: return VK_SPACE;
    case 45: return VK_OEM_MINUS;
    case 46: return VK_OEM_PLUS;
    case 47: return VK_OEM_4;
    case 48: return VK_OEM_6;
    case 49: return VK_OEM_5;
    case 51: return VK_OEM_1;
    case 52: return VK_OEM_7;
    case 53: return VK_OEM_3;
    case 54: return VK_OEM_COMMA;
    case 55: return VK_OEM_PERIOD;
    case 56: return VK_OEM_2;
    case 57: return VK_CAPITAL;
    case 73: return VK_INSERT;
    case 74: return VK_HOME;
    case 75: return VK_PRIOR;
    case 76: return VK_DELETE;
    case 77: return VK_END;
    case 78: return VK_NEXT;
    case 79: return VK_RIGHT;
    case 80: return VK_LEFT;
    case 81: return VK_DOWN;
    case 82: return VK_UP;
    case 224: return VK_LCONTROL;
    case 225: return VK_LSHIFT;
    case 226: return VK_LMENU;
    case 228: return VK_RCONTROL;
    case 229: return VK_RSHIFT;
    case 230: return VK_RMENU;
    default: return 0;
    }
}

int SdlMouseButtonToVk(int button) {
    switch (button) {
    case 1: return VK_LBUTTON;
    case 2: return VK_MBUTTON;
    case 3: return VK_RBUTTON;
    case 4: return VK_XBUTTON1;
    case 5: return VK_XBUTTON2;
    default: return 0;
    }
}

int LwjglKeyToVk(int code) {
    switch (code) {
    case 17: return 'W';
    case 30: return 'A';
    case 31: return 'S';
    case 32: return 'D';
    case 42: return VK_LSHIFT;
    case 54: return VK_RSHIFT;
    case 29: return VK_LCONTROL;
    case 157: return VK_RCONTROL;
    case 56: return VK_LMENU;
    case 57: return VK_SPACE;
    case 200: return VK_UP;
    case 208: return VK_DOWN;
    case 203: return VK_LEFT;
    case 205: return VK_RIGHT;
    default: return 0;
    }
}

// ---------- Modern (1.21+ / 26.x) helpers ----------

void EnsureModernIds(JNIEnv* env, jobject mc, jobject loader) {
    if (!env || !mc || s_modern.idsResolved) return;
    const DWORD now = GetTickCount();
    if (!TimeReached(now, s_modern.nextIdsResolveMs)) return;

    jclass mcCls = env->GetObjectClass(mc);
    if (!mcCls) { ClearExc(env); s_modern.nextIdsResolveMs = now + kIdsRetryMs; return; }

    static const char* const kPlayerNames[] = { "player", "field_1724", "f_91074_", nullptr };
    static const char* const kPlayerSigs[] = {
        "Lnet/minecraft/client/network/ClientPlayerEntity;",
        "Lnet/minecraft/class_746;",
        "Lnet/minecraft/client/player/LocalPlayer;",
        nullptr
    };
    if (!s_modern.playerField) s_modern.playerField = FindFieldAny(env, mcCls, kPlayerNames, kPlayerSigs);

    static const char* const kOptionsNames[] = { "options", "field_1690", "f_91066_", nullptr };
    static const char* const kOptionsSigs[] = {
        "Lnet/minecraft/client/option/GameOptions;",
        "Lnet/minecraft/class_315;",
        "Lnet/minecraft/client/Options;",
        nullptr
    };
    if (!s_modern.optionsField) s_modern.optionsField = FindFieldAny(env, mcCls, kOptionsNames, kOptionsSigs);

    static const char* const kSmartCullNames[] = {
        "chunkCullingEnabled", "field_1730", "smartCull", "f_91015_", nullptr
    };
    if (!s_modern.smartCullField) s_modern.smartCullField = FindField(env, mcCls, kSmartCullNames, "Z");

    static const char* const kGetWinNames[] = { "getWindow", "method_22683", "m_91268_", nullptr };
    static const char* const kGetWinSigs[] = {
        "()Lnet/minecraft/client/util/Window;",
        "()Lnet/minecraft/class_1041;",
        "()Lcom/mojang/blaze3d/platform/Window;",
        nullptr
    };
    if (!s_modern.getWindowMethod) s_modern.getWindowMethod = FindMethodAny(env, mcCls, kGetWinNames, kGetWinSigs);
    env->DeleteLocalRef(mcCls);

    if (s_modern.getWindowMethod && (!s_modern.windowHandleMethod || !s_modern.usesSdlInput)) {
        jobject win = env->CallObjectMethod(mc, s_modern.getWindowMethod);
        ClearExc(env);
        if (win) {
            jclass winCls = env->GetObjectClass(win);
            if (winCls) {
                if (!s_modern.windowHandleMethod) {
                    static const char* const kHandleNames[] = { "getHandle", "method_4490", "handle", "m_85439_", nullptr };
                    s_modern.windowHandleMethod = FindMethod(env, winCls, kHandleNames, "()J");
                }
                if (!s_modern.usesSdlInput) {
                    jmethodID sdlEvt = env->GetMethodID(winCls, "handleEvent", "(Lorg/lwjgl/sdl/SDL_Event;)V");
                    if (sdlEvt && !env->ExceptionCheck()) {
                        s_modern.usesSdlInput = true;
                    }
                    ClearExc(env);
                }
                env->DeleteLocalRef(winCls);
            }
            env->DeleteLocalRef(win);
        }
    }

    if (!s_modern.usesSdlInput && !s_modern.glfwClass) {
        jclass glfwCls = LoadGameClass(env, loader, "org.lwjgl.glfw.GLFW", "org/lwjgl/glfw/GLFW");
        if (glfwCls) {
            s_modern.glfwGetKeyMethod = env->GetStaticMethodID(glfwCls, "glfwGetKey", "(JI)I");
            ClearExc(env);
            s_modern.glfwGetMouseButtonMethod = env->GetStaticMethodID(glfwCls, "glfwGetMouseButton", "(JI)I");
            ClearExc(env);
            if (s_modern.glfwGetKeyMethod || s_modern.glfwGetMouseButtonMethod) {
                s_modern.glfwClass = static_cast<jclass>(env->NewGlobalRef(glfwCls));
            }
            env->DeleteLocalRef(glfwCls);
        }
    }

    if (!s_modern.doubleClass) {
        jclass dCls = env->FindClass("java/lang/Double");
        if (dCls) {
            s_modern.doubleClass = static_cast<jclass>(env->NewGlobalRef(dCls));
            s_modern.doubleValueOf = env->GetStaticMethodID(dCls, "valueOf", "(D)Ljava/lang/Double;");
            s_modern.doubleValue = env->GetMethodID(dCls, "doubleValue", "()D");
            ClearExc(env);
            env->DeleteLocalRef(dCls);
        }
    }
    if (!s_modern.booleanClass) {
        jclass bCls = env->FindClass("java/lang/Boolean");
        if (bCls) {
            s_modern.booleanClass = static_cast<jclass>(env->NewGlobalRef(bCls));
            jfieldID fId = env->GetStaticFieldID(bCls, "FALSE", "Ljava/lang/Boolean;");
            jfieldID tId = env->GetStaticFieldID(bCls, "TRUE", "Ljava/lang/Boolean;");
            ClearExc(env);
            if (fId) {
                jobject fv = env->GetStaticObjectField(bCls, fId);
                ClearExc(env);
                if (fv) { s_modern.boolFalse = env->NewGlobalRef(fv); env->DeleteLocalRef(fv); }
            }
            if (tId) {
                jobject tv = env->GetStaticObjectField(bCls, tId);
                ClearExc(env);
                if (tv) { s_modern.boolTrue = env->NewGlobalRef(tv); env->DeleteLocalRef(tv); }
            }
            env->DeleteLocalRef(bCls);
        }
    }

    if (s_modern.optionsField) {
        jobject opts = env->GetObjectField(mc, s_modern.optionsField);
        ClearExc(env);
        if (opts) {
            jclass optsCls = env->GetObjectClass(opts);
            if (optsCls) {
                static const char* const kOptSigs[] = {
                    "Lnet/minecraft/client/option/SimpleOption;",
                    "Lnet/minecraft/class_7172;",
                    "Lnet/minecraft/client/OptionInstance;",
                    nullptr
                };
                static const char* const kBobNames[] = { "bobView", "field_1891", "f_92062_", nullptr };
                static const char* const kFovScaleNames[] = { "fovEffectScale", "field_26676", "f_231926_", nullptr };
                if (!s_modern.bobViewField) s_modern.bobViewField = FindFieldAny(env, optsCls, kBobNames, kOptSigs);
                if (!s_modern.fovEffectScaleField) s_modern.fovEffectScaleField = FindFieldAny(env, optsCls, kFovScaleNames, kOptSigs);

                static const char* const kPerspNames[] = { "getPerspective", "method_31044", "getCameraType", "m_92176_", nullptr };
                static const char* const kPerspSigs[] = {
                    "()Lnet/minecraft/client/option/Perspective;",
                    "()Lnet/minecraft/class_5498;",
                    "()Lnet/minecraft/client/CameraType;",
                    nullptr
                };
                if (!s_modern.getCameraTypeMethod) {
                    s_modern.getCameraTypeMethod = FindMethodAny(env, optsCls, kPerspNames, kPerspSigs);
                }

                static const char* const kKeySigs[] = {
                    "Lnet/minecraft/client/option/KeyBinding;",
                    "Lnet/minecraft/class_304;",
                    "Lnet/minecraft/client/KeyMapping;",
                    nullptr
                };
                static const char* const kFwd[] = { "forwardKey", "field_1894", "keyUp", "f_92086_", nullptr };
                static const char* const kBack[] = { "backKey", "field_1881", "keyDown", "f_92087_", nullptr };
                static const char* const kLeft[] = { "leftKey", "field_1913", "keyLeft", "f_92088_", nullptr };
                static const char* const kRight[] = { "rightKey", "field_1849", "keyRight", "f_92089_", nullptr };
                static const char* const kJump[] = { "jumpKey", "field_1903", "keyJump", "f_92090_", nullptr };
                static const char* const kSneak[] = { "sneakKey", "field_1832", "keyShift", "f_92091_", nullptr };
                static const char* const kSprint[] = { "sprintKey", "field_1867", "keySprint", "f_92083_", nullptr };
                static const char* const kAtk[] = { "attackKey", "field_1886", "keyAttack", "f_92095_", nullptr };
                static const char* const kUse[] = { "useKey", "field_1904", "keyUse", "f_92096_", nullptr };
                if (!s_modern.keyForward) s_modern.keyForward = FindFieldAny(env, optsCls, kFwd, kKeySigs);
                if (!s_modern.keyBack) s_modern.keyBack = FindFieldAny(env, optsCls, kBack, kKeySigs);
                if (!s_modern.keyLeft) s_modern.keyLeft = FindFieldAny(env, optsCls, kLeft, kKeySigs);
                if (!s_modern.keyRight) s_modern.keyRight = FindFieldAny(env, optsCls, kRight, kKeySigs);
                if (!s_modern.keyJump) s_modern.keyJump = FindFieldAny(env, optsCls, kJump, kKeySigs);
                if (!s_modern.keySneak) s_modern.keySneak = FindFieldAny(env, optsCls, kSneak, kKeySigs);
                if (!s_modern.keySprint) s_modern.keySprint = FindFieldAny(env, optsCls, kSprint, kKeySigs);
                if (!s_modern.keyAttack) s_modern.keyAttack = FindFieldAny(env, optsCls, kAtk, kKeySigs);
                if (!s_modern.keyUse) s_modern.keyUse = FindFieldAny(env, optsCls, kUse, kKeySigs);

                if (!s_modern.optionValueField) {
                    jfieldID sampleOptField = s_modern.bobViewField ? s_modern.bobViewField : s_modern.fovEffectScaleField;
                    if (sampleOptField) {
                        jobject opt = env->GetObjectField(opts, sampleOptField);
                        ClearExc(env);
                        if (opt) {
                            jclass oc = env->GetObjectClass(opt);
                            if (oc) {
                                static const char* const kValNames[] = { "value", "field_37868", "f_231481_", nullptr };
                                s_modern.optionValueField = FindField(env, oc, kValNames, "Ljava/lang/Object;");
                                env->DeleteLocalRef(oc);
                            }
                            env->DeleteLocalRef(opt);
                        }
                    }
                }

                if (!s_modern.keySetDown || !s_modern.inputKeyGetValue ||
                    !(s_modern.keyGetBoundKey || s_modern.keyBoundKeyField) ||
                    !s_modern.keyClickCountField ||
                    !(s_modern.inputKeyGetType || s_modern.inputKeyTypeField) ||
                    !s_modern.enumNameMethod) {
                    jfieldID keyFields[9] = {
                        s_modern.keyForward, s_modern.keyBack, s_modern.keyLeft,
                        s_modern.keyRight, s_modern.keyJump, s_modern.keySneak,
                        s_modern.keySprint, s_modern.keyAttack, s_modern.keyUse
                    };
                    jobject keyObj = nullptr;
                    for (int i = 0; i < 9 && !keyObj; ++i) {
                        if (!keyFields[i]) continue;
                        keyObj = env->GetObjectField(opts, keyFields[i]);
                        ClearExc(env);
                    }
                    if (keyObj) {
                        jclass kc = env->GetObjectClass(keyObj);
                        if (kc) {
                            static const char* const kSetDown[] = { "setPressed", "method_23481", "setDown", "m_7249_", nullptr };
                            if (!s_modern.keySetDown) s_modern.keySetDown = FindMethod(env, kc, kSetDown, "(Z)V");
                            // Note: method_1429 is getDefaultKey(), NOT getBoundKey(); omit it so
                            // Intermediary Fabric resolves the live boundKey field (field_1655).
                            static const char* const kGetKey[] = { "getBoundKey", "getKey", "m_90857_", nullptr };
                            static const char* const kGetKeySigs[] = {
                                "()Lnet/minecraft/client/util/InputUtil$Key;",
                                "()Lnet/minecraft/class_3675$class_306;",
                                "()Lcom/mojang/blaze3d/platform/InputConstants$Key;",
                                nullptr
                            };
                            if (!s_modern.keyGetBoundKey) {
                                s_modern.keyGetBoundKey = FindMethodAny(env, kc, kGetKey, kGetKeySigs);
                            }
                            static const char* const kKeyFieldNames[] = { "boundKey", "field_1655", "key", "f_90817_", nullptr };
                            static const char* const kKeyFieldSigs[] = {
                                "Lnet/minecraft/client/util/InputUtil$Key;",
                                "Lnet/minecraft/class_3675$class_306;",
                                "Lcom/mojang/blaze3d/platform/InputConstants$Key;",
                                nullptr
                            };
                            if (!s_modern.keyBoundKeyField) {
                                s_modern.keyBoundKeyField = FindFieldAny(env, kc, kKeyFieldNames, kKeyFieldSigs);
                            }
                            static const char* const kClickNames[] = { "timesPressed", "field_1661", "clickCount", "f_90818_", nullptr };
                            if (!s_modern.keyClickCountField) {
                                s_modern.keyClickCountField = FindField(env, kc, kClickNames, "I");
                            }
                            env->DeleteLocalRef(kc);
                        }
                        jobject boundKey = s_modern.keyGetBoundKey
                            ? env->CallObjectMethod(keyObj, s_modern.keyGetBoundKey)
                            : (s_modern.keyBoundKeyField ? env->GetObjectField(keyObj, s_modern.keyBoundKeyField) : nullptr);
                        ClearExc(env);
                        if (boundKey) {
                            jclass ikc = env->GetObjectClass(boundKey);
                            if (ikc) {
                                static const char* const kCodeNames[] = { "getCode", "method_1444", "getValue", "m_84873_", nullptr };
                                if (!s_modern.inputKeyGetValue) {
                                    s_modern.inputKeyGetValue = FindMethod(env, ikc, kCodeNames, "()I");
                                }
                                static const char* const kTypeMethodNames[] = { "getCategory", "method_1442", "getType", "m_84868_", nullptr };
                                static const char* const kTypeSigs[] = {
                                    "()Lnet/minecraft/client/util/InputUtil$Type;",
                                    "()Lnet/minecraft/class_3675$class_307;",
                                    "()Lcom/mojang/blaze3d/platform/InputConstants$Type;",
                                    nullptr
                                };
                                if (!s_modern.inputKeyGetType) {
                                    s_modern.inputKeyGetType = FindMethodAny(env, ikc, kTypeMethodNames, kTypeSigs);
                                }
                                static const char* const kTypeFieldNames[] = { "type", "field_1666", "f_84852_", nullptr };
                                static const char* const kTypeFieldSigs[] = {
                                    "Lnet/minecraft/client/util/InputUtil$Type;",
                                    "Lnet/minecraft/class_3675$class_307;",
                                    "Lcom/mojang/blaze3d/platform/InputConstants$Type;",
                                    nullptr
                                };
                                if (!s_modern.inputKeyTypeField) {
                                    s_modern.inputKeyTypeField = FindFieldAny(env, ikc, kTypeFieldNames, kTypeFieldSigs);
                                }
                                env->DeleteLocalRef(ikc);
                            }
                            if (!s_modern.enumNameMethod) {
                                jobject typeObj = s_modern.inputKeyGetType
                                    ? env->CallObjectMethod(boundKey, s_modern.inputKeyGetType)
                                    : (s_modern.inputKeyTypeField ? env->GetObjectField(boundKey, s_modern.inputKeyTypeField) : nullptr);
                                ClearExc(env);
                                if (typeObj) {
                                    jclass tc = env->GetObjectClass(typeObj);
                                    if (tc) {
                                        s_modern.enumNameMethod = env->GetMethodID(tc, "name", "()Ljava/lang/String;");
                                        ClearExc(env);
                                        env->DeleteLocalRef(tc);
                                    }
                                    env->DeleteLocalRef(typeObj);
                                }
                            }
                            env->DeleteLocalRef(boundKey);
                        }
                        env->DeleteLocalRef(keyObj);
                    }
                }
                env->DeleteLocalRef(optsCls);
            }
            env->DeleteLocalRef(opts);
        }
    }

    const bool inputBackendOk = s_modern.usesSdlInput ||
                              (s_modern.glfwClass && s_modern.glfwGetKeyMethod &&
                               s_modern.glfwGetMouseButtonMethod);
    const bool allOk = s_modern.playerField && s_modern.optionsField &&
                       s_modern.smartCullField &&
                       s_modern.getWindowMethod && s_modern.windowHandleMethod &&
                       inputBackendOk &&
                       s_modern.bobViewField && s_modern.fovEffectScaleField &&
                       s_modern.optionValueField && s_modern.getCameraTypeMethod &&
                       s_modern.doubleClass && s_modern.doubleValueOf && s_modern.doubleValue &&
                       s_modern.boolFalse && s_modern.boolTrue &&
                       s_modern.keyForward && s_modern.keyBack && s_modern.keyLeft &&
                       s_modern.keyRight && s_modern.keyJump && s_modern.keySneak &&
                       s_modern.keySprint && s_modern.keyAttack && s_modern.keyUse &&
                       s_modern.keySetDown &&
                       (s_modern.keyGetBoundKey || s_modern.keyBoundKeyField) &&
                       s_modern.keyClickCountField && s_modern.inputKeyGetValue &&
                       (s_modern.inputKeyGetType || s_modern.inputKeyTypeField) &&
                       s_modern.enumNameMethod;
    ++s_modern.idsResolveAttempts;
    if (allOk || s_modern.idsResolveAttempts >= kMaxIdsResolveAttempts) {
        s_modern.idsResolved = true;
    } else {
        s_modern.nextIdsResolveMs = now + kIdsRetryMs;
    }
}

void EnsureModernCameraIds(JNIEnv* env, jobject camera) {
    if (!env || !camera || (s_modern.camSetPos && s_modern.camSetRot && s_modern.camDetachedField)) {
        return;
    }
    jclass cls = env->GetObjectClass(camera);
    if (!cls) { ClearExc(env); return; }
    static const char* const kPosNames[] = { "setPos", "method_19327", "setPosition", "m_90584_", nullptr };
    static const char* const kRotNames[] = { "setRotation", "method_19325", "m_90572_", nullptr };
    static const char* const kDetNames[] = { "thirdPerson", "field_18719", "detached", "f_90555_", nullptr };
    if (!s_modern.camSetPos) s_modern.camSetPos = FindMethod(env, cls, kPosNames, "(DDD)V");
    if (!s_modern.camSetRot) s_modern.camSetRot = FindMethod(env, cls, kRotNames, "(FF)V");
    if (!s_modern.camDetachedField) s_modern.camDetachedField = FindField(env, cls, kDetNames, "Z");
    env->DeleteLocalRef(cls);
}

void EnsureModernInputIds(JNIEnv* env, jobject input, jobject loader) {
    if (!env || !input || s_modern.checkedNewInput) return;
    const DWORD now = GetTickCount();
    if (!TimeReached(now, s_modern.nextInputIdsResolveMs)) return;
    jclass cls = env->GetObjectClass(input);
    if (!cls) { ClearExc(env); s_modern.nextInputIdsResolveMs = now + kIdsRetryMs; return; }

    static const char* const kPressNames[] = { "playerInput", "field_54155", "keyPresses", nullptr };
    static const char* const kPressSigs[] = {
        "Lnet/minecraft/util/PlayerInput;",
        "Lnet/minecraft/class_10185;",
        "Lnet/minecraft/world/entity/player/Input;",
        nullptr
    };
    s_modern.inputKeyPressesField = FindFieldAny(env, cls, kPressNames, kPressSigs);
    if (s_modern.inputKeyPressesField) {
        static const char* const kVecNames[] = { "movementVector", "field_55868", "moveVector", nullptr };
        static const char* const kVecSigs[] = {
            "Lnet/minecraft/util/math/Vec2f;",
            "Lnet/minecraft/class_241;",
            "Lnet/minecraft/world/phys/Vec2;",
            nullptr
        };
        s_modern.inputMoveVectorField = FindFieldAny(env, cls, kVecNames, kVecSigs);

        const char* inputDotted[] = {
            "net.minecraft.util.PlayerInput",
            "net.minecraft.class_10185",
            "net.minecraft.world.entity.player.Input",
            nullptr
        };
        const char* inputInternal[] = {
            "net/minecraft/util/PlayerInput",
            "net/minecraft/class_10185",
            "net/minecraft/world/entity/player/Input",
            nullptr
        };
        for (int i = 0; inputDotted[i] && !s_modern.emptyInputObj; ++i) {
            jclass ic = LoadGameClass(env, loader, inputDotted[i], inputInternal[i]);
            if (!ic) continue;
            jmethodID ctor = env->GetMethodID(ic, "<init>", "(ZZZZZZZ)V");
            ClearExc(env);
            if (ctor) {
                jobject e = env->NewObject(ic, ctor,
                    JNI_FALSE, JNI_FALSE, JNI_FALSE, JNI_FALSE, JNI_FALSE, JNI_FALSE, JNI_FALSE);
                ClearExc(env);
                jobject s = env->NewObject(ic, ctor,
                    JNI_FALSE, JNI_FALSE, JNI_FALSE, JNI_FALSE, JNI_FALSE, JNI_TRUE, JNI_FALSE);
                ClearExc(env);
                if (e && s) {
                    s_modern.emptyInputObj = env->NewGlobalRef(e);
                    s_modern.sneakInputObj = env->NewGlobalRef(s);
                }
                if (e) env->DeleteLocalRef(e);
                if (s) env->DeleteLocalRef(s);
            }
            env->DeleteLocalRef(ic);
        }

        if (s_modern.inputMoveVectorField) {
            const char* vecDotted[] = {
                "net.minecraft.util.math.Vec2f",
                "net.minecraft.class_241",
                "net.minecraft.world.phys.Vec2",
                nullptr
            };
            const char* vecInternal[] = {
                "net/minecraft/util/math/Vec2f",
                "net/minecraft/class_241",
                "net/minecraft/world/phys/Vec2",
                nullptr
            };
            for (int i = 0; vecDotted[i] && !s_modern.zeroVec2Obj; ++i) {
                jclass vc = LoadGameClass(env, loader, vecDotted[i], vecInternal[i]);
                if (!vc) continue;
                jmethodID ctor = env->GetMethodID(vc, "<init>", "(FF)V");
                ClearExc(env);
                if (ctor) {
                    jobject z = env->NewObject(vc, ctor, 0.0f, 0.0f);
                    ClearExc(env);
                    if (z) {
                        s_modern.zeroVec2Obj = env->NewGlobalRef(z);
                        env->DeleteLocalRef(z);
                    }
                }
                env->DeleteLocalRef(vc);
            }
        }
        s_modern.usesNewInput = (s_modern.emptyInputObj != nullptr && s_modern.sneakInputObj != nullptr);
    }

    // MC 1.21.2-1.21.4 keeps mutable forwardImpulse/leftImpulse alongside Input record
    // before movementVector was added in 1.21.5.
    if (!s_modern.usesNewInput || !s_modern.inputMoveVectorField) {
        static const char* const kFwd[] = { "movementForward", "field_3905", "forwardImpulse", nullptr };
        static const char* const kLeft[] = { "movementSideways", "field_3907", "leftImpulse", nullptr };
        if (!s_modern.inputForwardImpulse) s_modern.inputForwardImpulse = FindField(env, cls, kFwd, "F");
        if (!s_modern.inputLeftImpulse) s_modern.inputLeftImpulse = FindField(env, cls, kLeft, "F");
    }

    if (!s_modern.usesNewInput) {
        static const char* const kUp[] = { "pressingForward", "field_3910", "up", nullptr };
        static const char* const kDown[] = { "pressingBack", "field_3906", "down", nullptr };
        static const char* const kL[] = { "pressingLeft", "field_3909", "left", nullptr };
        static const char* const kR[] = { "pressingRight", "field_3908", "right", nullptr };
        static const char* const kJ[] = { "jumping", "field_3904", nullptr };
        static const char* const kS[] = { "sneaking", "field_3903", "shiftKeyDown", nullptr };
        if (!s_modern.inputUp) s_modern.inputUp = FindField(env, cls, kUp, "Z");
        if (!s_modern.inputDown) s_modern.inputDown = FindField(env, cls, kDown, "Z");
        if (!s_modern.inputLeft) s_modern.inputLeft = FindField(env, cls, kL, "Z");
        if (!s_modern.inputRight) s_modern.inputRight = FindField(env, cls, kR, "Z");
        if (!s_modern.inputJumping) s_modern.inputJumping = FindField(env, cls, kJ, "Z");
        if (!s_modern.inputShift) s_modern.inputShift = FindField(env, cls, kS, "Z");
    }

    bool inputReady = false;
    if (s_modern.inputKeyPressesField) {
        const bool vecReady = s_modern.inputMoveVectorField
            ? (s_modern.zeroVec2Obj != nullptr)
            : (s_modern.inputForwardImpulse != nullptr && s_modern.inputLeftImpulse != nullptr);
        inputReady = s_modern.usesNewInput && vecReady;
    } else {
        inputReady = s_modern.inputForwardImpulse && s_modern.inputLeftImpulse &&
                     s_modern.inputUp && s_modern.inputDown &&
                     s_modern.inputLeft && s_modern.inputRight &&
                     s_modern.inputJumping && s_modern.inputShift;
    }
    ++s_modern.inputResolveAttempts;
    if (inputReady || s_modern.inputResolveAttempts >= kMaxIdsResolveAttempts) {
        s_modern.checkedNewInput = true;
    } else {
        s_modern.nextInputIdsResolveMs = now + kIdsRetryMs;
    }
    env->DeleteLocalRef(cls);
}

ModernFrameSnapshot SnapshotModernLocked(JNIEnv* env) {
    ModernFrameSnapshot s;
    s.optionsField = s_modern.optionsField;
    s.getWindowMethod = s_modern.getWindowMethod;
    s.windowHandleMethod = s_modern.windowHandleMethod;
    s.usesSdlInput = s_modern.usesSdlInput;
    if (env && s_modern.glfwClass) {
        s.glfwClass = static_cast<jclass>(env->NewLocalRef(s_modern.glfwClass));
    }
    s.glfwGetKeyMethod = s_modern.glfwGetKeyMethod;
    s.glfwGetMouseButtonMethod = s_modern.glfwGetMouseButtonMethod;
    s.keyForward = s_modern.keyForward;
    s.keyBack = s_modern.keyBack;
    s.keyLeft = s_modern.keyLeft;
    s.keyRight = s_modern.keyRight;
    s.keyJump = s_modern.keyJump;
    s.keySneak = s_modern.keySneak;
    s.keySprint = s_modern.keySprint;
    s.keyAttack = s_modern.keyAttack;
    s.keyUse = s_modern.keyUse;
    s.keySetDown = s_modern.keySetDown;
    s.keyGetBoundKey = s_modern.keyGetBoundKey;
    s.keyBoundKeyField = s_modern.keyBoundKeyField;
    s.keyClickCountField = s_modern.keyClickCountField;
    s.inputKeyGetValue = s_modern.inputKeyGetValue;
    s.inputKeyGetType = s_modern.inputKeyGetType;
    s.inputKeyTypeField = s_modern.inputKeyTypeField;
    s.enumNameMethod = s_modern.enumNameMethod;
    s.camSetPos = s_modern.camSetPos;
    s.camSetRot = s_modern.camSetRot;
    s.camDetachedField = s_modern.camDetachedField;
    return s;
}

bool IsModernMouseBoundKey(JNIEnv* env, const ModernFrameSnapshot& s, jobject boundKey) {
    if (!env || !boundKey || !s.enumNameMethod) return false;
    jobject typeObj = s.inputKeyGetType
        ? env->CallObjectMethod(boundKey, s.inputKeyGetType)
        : (s.inputKeyTypeField ? env->GetObjectField(boundKey, s.inputKeyTypeField) : nullptr);
    ClearExc(env);
    if (!typeObj) return false;
    bool isMouse = false;
    jstring jname = static_cast<jstring>(env->CallObjectMethod(typeObj, s.enumNameMethod));
    if (!env->ExceptionCheck() && jname) {
        const char* utf = env->GetStringUTFChars(jname, nullptr);
        if (utf) {
            isMouse = (std::strstr(utf, "MOUSE") != nullptr);
            env->ReleaseStringUTFChars(jname, utf);
        }
        env->DeleteLocalRef(jname);
    } else {
        ClearExc(env);
    }
    env->DeleteLocalRef(typeObj);
    return isMouse;
}

bool ModernKeyDownSnap(JNIEnv* env, const ModernFrameSnapshot& s,
                       jobject opts, jlong windowHandle, jfieldID keyField, int fallbackVk) {
    if (env && opts && keyField && s.inputKeyGetValue &&
        (s.usesSdlInput || (s.glfwClass && windowHandle != 0))) {
        jobject keyObj = env->GetObjectField(opts, keyField);
        ClearExc(env);
        if (keyObj) {
            jobject boundKey = s.keyGetBoundKey
                ? env->CallObjectMethod(keyObj, s.keyGetBoundKey)
                : (s.keyBoundKeyField ? env->GetObjectField(keyObj, s.keyBoundKeyField) : nullptr);
            ClearExc(env);
            if (boundKey) {
                const bool isMouse = IsModernMouseBoundKey(env, s, boundKey);
                const jint code = env->CallIntMethod(boundKey, s.inputKeyGetValue);
                const bool ok = !env->ExceptionCheck();
                ClearExc(env);
                env->DeleteLocalRef(boundKey);
                env->DeleteLocalRef(keyObj);
                if (ok) {
                    if (s.usesSdlInput) {
                        const int vk = isMouse ? SdlMouseButtonToVk(code) : SdlScancodeToVk(code);
                        return vk != 0 && IsCurrentProcessForeground() &&
                               (GetAsyncKeyState(vk) & 0x8000) != 0;
                    }
                    if (isMouse) {
                        if (code >= 0 && s.glfwGetMouseButtonMethod) {
                            const jint state = env->CallStaticIntMethod(
                                s.glfwClass, s.glfwGetMouseButtonMethod, windowHandle, code);
                            if (!env->ExceptionCheck()) return state == 1;
                            ClearExc(env);
                        }
                        // Never fall back to a keyboard VK for a mouse-bound key.
                        return false;
                    }
                    if (code >= 32 && s.glfwGetKeyMethod) {
                        const jint state = env->CallStaticIntMethod(
                            s.glfwClass, s.glfwGetKeyMethod, windowHandle, code);
                        if (!env->ExceptionCheck()) return state == 1;
                        ClearExc(env);
                        const int vk = GlfwKeyToVk(code);
                        if (vk != 0 && IsCurrentProcessForeground()) {
                            return (GetAsyncKeyState(vk) & 0x8000) != 0;
                        }
                    }
                    // Unknown / unbound code: do not poll an unrelated fallback VK.
                    return false;
                }
            } else {
                env->DeleteLocalRef(keyObj);
            }
        }
    }
    return fallbackVk != 0 && IsCurrentProcessForeground() &&
           (GetAsyncKeyState(fallbackVk) & 0x8000) != 0;
}

lc::freecam::FreecamInput SampleModernInputSnap(JNIEnv* env, const ModernFrameSnapshot& s,
                                                 jobject mc, bool screenOpen) {
    lc::freecam::FreecamInput in;
    in.screenOpen = screenOpen;
    if (screenOpen || !env || !mc || !s.optionsField) return in;

    jlong windowHandle = 0;
    if (s.getWindowMethod && s.windowHandleMethod) {
        jobject win = env->CallObjectMethod(mc, s.getWindowMethod);
        ClearExc(env);
        if (win) {
            windowHandle = env->CallLongMethod(win, s.windowHandleMethod);
            if (env->ExceptionCheck()) { env->ExceptionClear(); windowHandle = 0; }
            env->DeleteLocalRef(win);
        }
    }
    jobject opts = env->GetObjectField(mc, s.optionsField);
    ClearExc(env);
    if (!opts) return in;

    in.forward = ModernKeyDownSnap(env, s, opts, windowHandle, s.keyForward, 'W');
    in.backward = ModernKeyDownSnap(env, s, opts, windowHandle, s.keyBack, 'S');
    in.left = ModernKeyDownSnap(env, s, opts, windowHandle, s.keyLeft, 'A');
    in.right = ModernKeyDownSnap(env, s, opts, windowHandle, s.keyRight, 'D');
    in.up = ModernKeyDownSnap(env, s, opts, windowHandle, s.keyJump, VK_SPACE);
    in.down = ModernKeyDownSnap(env, s, opts, windowHandle, s.keySneak, VK_SHIFT);
    in.sprint = ModernKeyDownSnap(env, s, opts, windowHandle, s.keySprint, VK_CONTROL);
    env->DeleteLocalRef(opts);
    return in;
}

void SuppressModernActionKeysSnap(JNIEnv* env, const ModernFrameSnapshot& s, jobject mc) {
    if (!env || !mc || !s.optionsField) return;
    jobject opts = env->GetObjectField(mc, s.optionsField);
    ClearExc(env);
    if (!opts) return;
    jfieldID fields[2] = { s.keyAttack, s.keyUse };
    for (int i = 0; i < 2; ++i) {
        if (!fields[i]) continue;
        jobject keyObj = env->GetObjectField(opts, fields[i]);
        ClearExc(env);
        if (!keyObj) continue;
        if (s.keySetDown) {
            env->CallVoidMethod(keyObj, s.keySetDown, JNI_FALSE);
            ClearExc(env);
        }
        if (s.keyClickCountField) {
            env->SetIntField(keyObj, s.keyClickCountField, 0);
            ClearExc(env);
        }
        env->DeleteLocalRef(keyObj);
    }
    env->DeleteLocalRef(opts);
}

void SuppressModernActionKeys(JNIEnv* env, jobject mc) {
    if (!env || !mc || !s_modern.optionsField) return;
    jobject opts = env->GetObjectField(mc, s_modern.optionsField);
    ClearExc(env);
    if (!opts) return;
    jfieldID fields[2] = { s_modern.keyAttack, s_modern.keyUse };
    for (int i = 0; i < 2; ++i) {
        if (!fields[i]) continue;
        jobject keyObj = env->GetObjectField(opts, fields[i]);
        ClearExc(env);
        if (!keyObj) continue;
        if (s_modern.keySetDown) {
            env->CallVoidMethod(keyObj, s_modern.keySetDown, JNI_FALSE);
            ClearExc(env);
        }
        if (s_modern.keyClickCountField) {
            env->SetIntField(keyObj, s_modern.keyClickCountField, 0);
            ClearExc(env);
        }
        env->DeleteLocalRef(keyObj);
    }
    env->DeleteLocalRef(opts);
}

void ApplyModernStaticOptions(JNIEnv* env, jobject mc) {
    if (!env || !mc) return;
    if (s_modern.smartCullApplied && s_modern.bobViewApplied && s_modern.fovScaleApplied) {
        return;
    }
    if (!s_modern.smartCullApplied && s_modern.smartCullField) {
        const jboolean cur = env->GetBooleanField(mc, s_modern.smartCullField);
        if (!env->ExceptionCheck()) {
            if (!s_modern.savedSmartCull) {
                s_modern.oldSmartCull = (cur == JNI_TRUE);
                s_modern.savedSmartCull = true;
            }
            if (cur == JNI_TRUE) {
                env->SetBooleanField(mc, s_modern.smartCullField, JNI_FALSE);
                ClearExc(env);
            }
            s_modern.smartCullApplied = true;
        } else {
            env->ExceptionClear();
        }
    }
    if (!s_modern.optionsField || !s_modern.optionValueField) return;
    jobject opts = env->GetObjectField(mc, s_modern.optionsField);
    ClearExc(env);
    if (!opts) return;

    if (!s_modern.bobViewApplied && s_modern.bobViewField &&
        s_modern.boolFalse && s_modern.boolTrue) {
        jobject opt = env->GetObjectField(opts, s_modern.bobViewField);
        ClearExc(env);
        if (opt) {
            jobject cur = env->GetObjectField(opt, s_modern.optionValueField);
            ClearExc(env);
            if (cur) {
                if (!s_modern.savedBobView) {
                    s_modern.oldBobView = env->IsSameObject(cur, s_modern.boolTrue) == JNI_TRUE;
                    s_modern.savedBobView = true;
                }
                if (env->IsSameObject(cur, s_modern.boolFalse) != JNI_TRUE) {
                    env->SetObjectField(opt, s_modern.optionValueField, s_modern.boolFalse);
                    ClearExc(env);
                }
                s_modern.bobViewApplied = true;
                env->DeleteLocalRef(cur);
            }
            env->DeleteLocalRef(opt);
        }
    }
    if (!s_modern.fovScaleApplied && s_modern.fovEffectScaleField && s_modern.doubleClass &&
        s_modern.doubleValueOf && s_modern.doubleValue) {
        jobject opt = env->GetObjectField(opts, s_modern.fovEffectScaleField);
        ClearExc(env);
        if (opt) {
            jobject cur = env->GetObjectField(opt, s_modern.optionValueField);
            ClearExc(env);
            if (cur) {
                const jdouble val = env->CallDoubleMethod(cur, s_modern.doubleValue);
                const bool ok = !env->ExceptionCheck();
                ClearExc(env);
                if (ok) {
                    if (!s_modern.savedFovScale) {
                        s_modern.oldFovScale = val;
                        s_modern.savedFovScale = true;
                    }
                    if (std::fabs(val) > 1e-4) {
                        jobject zero = env->CallStaticObjectMethod(
                            s_modern.doubleClass, s_modern.doubleValueOf, 0.0);
                        ClearExc(env);
                        if (zero) {
                            env->SetObjectField(opt, s_modern.optionValueField, zero);
                            ClearExc(env);
                            env->DeleteLocalRef(zero);
                        }
                    }
                    s_modern.fovScaleApplied = true;
                }
                env->DeleteLocalRef(cur);
            }
            env->DeleteLocalRef(opt);
        }
    }
    env->DeleteLocalRef(opts);
}

void RestoreModernStaticOptions(JNIEnv* env, jobject mc) {
    s_modern.smartCullApplied = false;
    s_modern.bobViewApplied = false;
    s_modern.fovScaleApplied = false;
    if (!env || !mc) {
        s_modern.savedSmartCull = false;
        s_modern.savedBobView = false;
        s_modern.savedFovScale = false;
        return;
    }
    if (s_modern.savedSmartCull && s_modern.smartCullField) {
        const jboolean cur = env->GetBooleanField(mc, s_modern.smartCullField);
        if (!env->ExceptionCheck() && cur == JNI_FALSE) {
            env->SetBooleanField(mc, s_modern.smartCullField,
                                 s_modern.oldSmartCull ? JNI_TRUE : JNI_FALSE);
            ClearExc(env);
        } else {
            ClearExc(env);
        }
    }
    s_modern.savedSmartCull = false;

    if (s_modern.optionsField && s_modern.optionValueField) {
        jobject opts = env->GetObjectField(mc, s_modern.optionsField);
        ClearExc(env);
        if (opts) {
            if (s_modern.savedBobView && s_modern.bobViewField &&
                s_modern.boolFalse && s_modern.boolTrue) {
                jobject opt = env->GetObjectField(opts, s_modern.bobViewField);
                ClearExc(env);
                if (opt) {
                    jobject cur = env->GetObjectField(opt, s_modern.optionValueField);
                    ClearExc(env);
                    if (cur) {
                        if (env->IsSameObject(cur, s_modern.boolFalse) == JNI_TRUE) {
                            env->SetObjectField(opt, s_modern.optionValueField,
                                s_modern.oldBobView ? s_modern.boolTrue : s_modern.boolFalse);
                            ClearExc(env);
                        }
                        env->DeleteLocalRef(cur);
                    }
                    env->DeleteLocalRef(opt);
                }
            }
            if (s_modern.savedFovScale && s_modern.fovEffectScaleField &&
                s_modern.doubleClass && s_modern.doubleValueOf && s_modern.doubleValue) {
                jobject opt = env->GetObjectField(opts, s_modern.fovEffectScaleField);
                ClearExc(env);
                if (opt) {
                    jobject cur = env->GetObjectField(opt, s_modern.optionValueField);
                    ClearExc(env);
                    if (cur) {
                        const jdouble val = env->CallDoubleMethod(cur, s_modern.doubleValue);
                        const bool ok = !env->ExceptionCheck();
                        ClearExc(env);
                        if (ok && std::fabs(val) < 1e-3) {
                            jobject prev = env->CallStaticObjectMethod(
                                s_modern.doubleClass, s_modern.doubleValueOf, s_modern.oldFovScale);
                            ClearExc(env);
                            if (prev) {
                                env->SetObjectField(opt, s_modern.optionValueField, prev);
                                ClearExc(env);
                                env->DeleteLocalRef(prev);
                            }
                        }
                        env->DeleteLocalRef(cur);
                    }
                    env->DeleteLocalRef(opt);
                }
            }
            env->DeleteLocalRef(opts);
        }
    }
    s_modern.savedBobView = false;
    s_modern.savedFovScale = false;
}

// ---------- Legacy (1.8.9) helpers ----------

void EnsureLegacyIds(JNIEnv* env, jobject mc, jobject loader) {
    if (!env || !mc || s_legacy.idsResolved) return;
    const DWORD now = GetTickCount();
    if (!TimeReached(now, s_legacy.nextIdsResolveMs)) return;

    jclass mcCls = env->GetObjectClass(mc);
    if (!mcCls) { ClearExc(env); s_legacy.nextIdsResolveMs = now + kIdsRetryMs; return; }

    static const char* const kMcOwner = "net/minecraft/client/Minecraft";
    static const char* const kPlayer[] = { "thePlayer", "field_71439_g", nullptr };
    static const char* const kWorld[] = { "theWorld", "field_71441_e", nullptr };
    static const char* const kSettings[] = { "gameSettings", "field_71474_y", nullptr };
    static const char* const kRenderView[] = { "renderViewEntity", "field_175622_Z", nullptr };
    static const char* const kEntityRen[] = { "entityRenderer", "field_71460_t", nullptr };
    static const char* const kRenderGlobal[] = { "renderGlobal", "field_71438_f", nullptr };
    static const char* const kScreen[] = { "currentScreen", "field_71462_r", nullptr };

    if (!s_legacy.playerField) {
        s_legacy.playerField = FindLegacyField(env, mcCls, kMcOwner, kPlayer,
            "Lnet/minecraft/client/entity/EntityPlayerSP;");
    }
    if (!s_legacy.worldField) {
        s_legacy.worldField = FindLegacyField(env, mcCls, kMcOwner, kWorld,
            "Lnet/minecraft/client/multiplayer/WorldClient;");
    }
    if (!s_legacy.settingsField) {
        s_legacy.settingsField = FindLegacyField(env, mcCls, kMcOwner, kSettings,
            "Lnet/minecraft/client/settings/GameSettings;");
    }
    if (!s_legacy.renderViewField) {
        s_legacy.renderViewField = FindLegacyField(env, mcCls, kMcOwner, kRenderView,
            "Lnet/minecraft/entity/Entity;");
    }
    if (!s_legacy.entityRendererField) {
        s_legacy.entityRendererField = FindLegacyField(env, mcCls, kMcOwner, kEntityRen,
            "Lnet/minecraft/client/renderer/EntityRenderer;");
    }
    if (!s_legacy.renderGlobalField) {
        s_legacy.renderGlobalField = FindLegacyField(env, mcCls, kMcOwner, kRenderGlobal,
            "Lnet/minecraft/client/renderer/RenderGlobal;");
    }
    if (!s_legacy.currentScreenField) {
        s_legacy.currentScreenField = FindLegacyField(env, mcCls, kMcOwner, kScreen,
            "Lnet/minecraft/client/gui/GuiScreen;");
    }
    env->DeleteLocalRef(mcCls);

    if (s_legacy.entityRendererField && !s_legacy.renderHandField) {
        jobject er = env->GetObjectField(mc, s_legacy.entityRendererField);
        ClearExc(env);
        if (er) {
            jclass erCls = env->GetObjectClass(er);
            if (erCls) {
                static const char* const kRh[] = { "renderHand", "field_175074_C", nullptr };
                s_legacy.renderHandField = FindLegacyField(
                    env, erCls, "net/minecraft/client/renderer/EntityRenderer", kRh, "Z");
                env->DeleteLocalRef(erCls);
            }
            env->DeleteLocalRef(er);
        }
    }
    if (s_legacy.renderGlobalField && !s_legacy.markBlockRange) {
        jobject rg = env->GetObjectField(mc, s_legacy.renderGlobalField);
        ClearExc(env);
        if (rg) {
            jclass rgCls = env->GetObjectClass(rg);
            if (rgCls) {
                static const char* const kMark[] = { "markBlockRangeForRenderUpdate", "func_147585_a", nullptr };
                s_legacy.markBlockRange = FindLegacyMethod(
                    env, rgCls, "net/minecraft/client/renderer/RenderGlobal", kMark, "(IIIIII)V");
                env->DeleteLocalRef(rgCls);
            }
            env->DeleteLocalRef(rg);
        }
    }
    if (s_legacy.settingsField) {
        jobject gs = env->GetObjectField(mc, s_legacy.settingsField);
        ClearExc(env);
        if (gs) {
            jclass gsCls = env->GetObjectClass(gs);
            if (gsCls) {
                static const char* const kGsOwner = "net/minecraft/client/settings/GameSettings";
                static const char* const kBob[] = { "viewBobbing", "field_74336_f", nullptr };
                static const char* const kTpv[] = { "thirdPersonView", "field_74320_O", nullptr };
                if (!s_legacy.viewBobbingField) s_legacy.viewBobbingField = FindLegacyField(env, gsCls, kGsOwner, kBob, "Z");
                if (!s_legacy.thirdPersonViewField) s_legacy.thirdPersonViewField = FindLegacyField(env, gsCls, kGsOwner, kTpv, "I");
                const char* kbSig = "Lnet/minecraft/client/settings/KeyBinding;";
                static const char* const kFwd[] = { "keyBindForward", "field_74351_w", nullptr };
                static const char* const kBack[] = { "keyBindBack", "field_74368_y", nullptr };
                static const char* const kLeft[] = { "keyBindLeft", "field_74370_x", nullptr };
                static const char* const kRight[] = { "keyBindRight", "field_74366_z", nullptr };
                static const char* const kJump[] = { "keyBindJump", "field_74314_A", nullptr };
                static const char* const kSneak[] = { "keyBindSneak", "field_74311_E", nullptr };
                static const char* const kSprint[] = { "keyBindSprint", "field_151444_V", nullptr };
                static const char* const kAtk[] = { "keyBindAttack", "field_74312_F", nullptr };
                static const char* const kUse[] = { "keyBindUseItem", "field_74313_G", nullptr };
                if (!s_legacy.keyForward) s_legacy.keyForward = FindLegacyField(env, gsCls, kGsOwner, kFwd, kbSig);
                if (!s_legacy.keyBack) s_legacy.keyBack = FindLegacyField(env, gsCls, kGsOwner, kBack, kbSig);
                if (!s_legacy.keyLeft) s_legacy.keyLeft = FindLegacyField(env, gsCls, kGsOwner, kLeft, kbSig);
                if (!s_legacy.keyRight) s_legacy.keyRight = FindLegacyField(env, gsCls, kGsOwner, kRight, kbSig);
                if (!s_legacy.keyJump) s_legacy.keyJump = FindLegacyField(env, gsCls, kGsOwner, kJump, kbSig);
                if (!s_legacy.keySneak) s_legacy.keySneak = FindLegacyField(env, gsCls, kGsOwner, kSneak, kbSig);
                if (!s_legacy.keySprint) s_legacy.keySprint = FindLegacyField(env, gsCls, kGsOwner, kSprint, kbSig);
                if (!s_legacy.keyAttack) s_legacy.keyAttack = FindLegacyField(env, gsCls, kGsOwner, kAtk, kbSig);
                if (!s_legacy.keyUse) s_legacy.keyUse = FindLegacyField(env, gsCls, kGsOwner, kUse, kbSig);
                if (!s_legacy.keyCodeField || !s_legacy.keyPressedField || !s_legacy.keyPressTimeField) {
                    jfieldID keyFields[9] = {
                        s_legacy.keyForward, s_legacy.keyBack, s_legacy.keyLeft,
                        s_legacy.keyRight, s_legacy.keyJump, s_legacy.keySneak,
                        s_legacy.keySprint, s_legacy.keyAttack, s_legacy.keyUse
                    };
                    jobject kb = nullptr;
                    for (int i = 0; i < 9 && !kb; ++i) {
                        if (!keyFields[i]) continue;
                        kb = env->GetObjectField(gs, keyFields[i]);
                        ClearExc(env);
                    }
                    if (kb) {
                        jclass kbc = env->GetObjectClass(kb);
                        if (kbc) {
                            static const char* const kKbOwner = "net/minecraft/client/settings/KeyBinding";
                            static const char* const kCode[] = { "keyCode", "field_74512_d", nullptr };
                            static const char* const kPressed[] = { "pressed", "field_74513_e", nullptr };
                            static const char* const kPressTime[] = { "pressTime", "field_151474_i", nullptr };
                            if (!s_legacy.keyCodeField) s_legacy.keyCodeField = FindLegacyField(env, kbc, kKbOwner, kCode, "I");
                            if (!s_legacy.keyPressedField) s_legacy.keyPressedField = FindLegacyField(env, kbc, kKbOwner, kPressed, "Z");
                            if (!s_legacy.keyPressTimeField) s_legacy.keyPressTimeField = FindLegacyField(env, kbc, kKbOwner, kPressTime, "I");
                            env->DeleteLocalRef(kbc);
                        }
                        env->DeleteLocalRef(kb);
                    }
                }
                env->DeleteLocalRef(gsCls);
            }
            env->DeleteLocalRef(gs);
        }
    }

    if (!s_legacy.lwjglKeyboard) {
        jclass kbdCls = LoadGameClass(env, loader, "org.lwjgl.input.Keyboard", "org/lwjgl/input/Keyboard");
        if (kbdCls) {
            s_legacy.keyboardIsKeyDown = env->GetStaticMethodID(kbdCls, "isKeyDown", "(I)Z");
            ClearExc(env);
            if (s_legacy.keyboardIsKeyDown) {
                s_legacy.lwjglKeyboard = static_cast<jclass>(env->NewGlobalRef(kbdCls));
            }
            env->DeleteLocalRef(kbdCls);
        }
    }
    if (!s_legacy.lwjglMouse) {
        jclass mouseCls = LoadGameClass(env, loader, "org.lwjgl.input.Mouse", "org/lwjgl/input/Mouse");
        if (mouseCls) {
            s_legacy.mouseIsButtonDown = env->GetStaticMethodID(mouseCls, "isButtonDown", "(I)Z");
            ClearExc(env);
            if (s_legacy.mouseIsButtonDown) {
                s_legacy.lwjglMouse = static_cast<jclass>(env->NewGlobalRef(mouseCls));
            }
            env->DeleteLocalRef(mouseCls);
        }
    }

    if (!s_legacy.otherPlayerClass) {
        jclass otherCls = LoadLegacyGameClass(
            env, loader, "net/minecraft/client/entity/EntityOtherPlayerMP");
        if (otherCls) {
            s_legacy.otherPlayerClass = static_cast<jclass>(env->NewGlobalRef(otherCls));
            env->DeleteLocalRef(otherCls);
        }
    }
    if (s_legacy.otherPlayerClass) {
        jclass otherCls = s_legacy.otherPlayerClass;
        static const char* const kEntOwner = "net/minecraft/entity/Entity";
        if (!s_legacy.otherPlayerCtor) {
            const std::string ctorSig = calamus189::Active()
                ? calamus189::TranslateDescriptor("(Lnet/minecraft/world/World;Lcom/mojang/authlib/GameProfile;)V")
                : std::string("(Lnet/minecraft/world/World;Lcom/mojang/authlib/GameProfile;)V");
            s_legacy.otherPlayerCtor = env->GetMethodID(otherCls, "<init>", ctorSig.c_str());
            ClearExc(env);
        }
        static const char* const kProfile[] = { "getGameProfile", "func_146103_bH", nullptr };
        if (!s_legacy.getGameProfile) {
            s_legacy.getGameProfile = FindLegacyMethod(
                env, otherCls, "net/minecraft/entity/player/EntityPlayer",
                kProfile, "()Lcom/mojang/authlib/GameProfile;");
        }
        static const char* const kPx[] = { "posX", "field_70165_t", nullptr };
        static const char* const kPy[] = { "posY", "field_70163_u", nullptr };
        static const char* const kPz[] = { "posZ", "field_70161_v", nullptr };
        static const char* const kPpx[] = { "prevPosX", "field_70169_q", nullptr };
        static const char* const kPpy[] = { "prevPosY", "field_70167_r", nullptr };
        static const char* const kPpz[] = { "prevPosZ", "field_70166_s", nullptr };
        static const char* const kLpx[] = { "lastTickPosX", "field_70142_S", nullptr };
        static const char* const kLpy[] = { "lastTickPosY", "field_70137_T", nullptr };
        static const char* const kLpz[] = { "lastTickPosZ", "field_70136_U", nullptr };
        static const char* const kYaw[] = { "rotationYaw", "field_70177_z", nullptr };
        static const char* const kPitch[] = { "rotationPitch", "field_70125_A", nullptr };
        static const char* const kPYaw[] = { "prevRotationYaw", "field_70126_B", nullptr };
        static const char* const kPPitch[] = { "prevRotationPitch", "field_70127_C", nullptr };
        static const char* const kHead[] = { "rotationYawHead", "field_70759_as", nullptr };
        static const char* const kPHead[] = { "prevRotationYawHead", "field_70758_at", nullptr };
        static const char* const kNoClip[] = { "noClip", "field_70145_X", nullptr };
        static const char* const kCx[] = { "chunkCoordX", "field_70176_ah", nullptr };
        static const char* const kCz[] = { "chunkCoordZ", "field_70164_aj", nullptr };
        static const char* const kInvis[] = { "setInvisible", "func_82142_c", nullptr };
        static const char* const kEye[] = { "getEyeHeight", "func_70047_e", nullptr };
        if (!s_legacy.posX) s_legacy.posX = FindLegacyField(env, otherCls, kEntOwner, kPx, "D");
        if (!s_legacy.posY) s_legacy.posY = FindLegacyField(env, otherCls, kEntOwner, kPy, "D");
        if (!s_legacy.posZ) s_legacy.posZ = FindLegacyField(env, otherCls, kEntOwner, kPz, "D");
        if (!s_legacy.prevPosX) s_legacy.prevPosX = FindLegacyField(env, otherCls, kEntOwner, kPpx, "D");
        if (!s_legacy.prevPosY) s_legacy.prevPosY = FindLegacyField(env, otherCls, kEntOwner, kPpy, "D");
        if (!s_legacy.prevPosZ) s_legacy.prevPosZ = FindLegacyField(env, otherCls, kEntOwner, kPpz, "D");
        if (!s_legacy.lastTickPosX) s_legacy.lastTickPosX = FindLegacyField(env, otherCls, kEntOwner, kLpx, "D");
        if (!s_legacy.lastTickPosY) s_legacy.lastTickPosY = FindLegacyField(env, otherCls, kEntOwner, kLpy, "D");
        if (!s_legacy.lastTickPosZ) s_legacy.lastTickPosZ = FindLegacyField(env, otherCls, kEntOwner, kLpz, "D");
        if (!s_legacy.rotYaw) s_legacy.rotYaw = FindLegacyField(env, otherCls, kEntOwner, kYaw, "F");
        if (!s_legacy.rotPitch) s_legacy.rotPitch = FindLegacyField(env, otherCls, kEntOwner, kPitch, "F");
        if (!s_legacy.prevRotYaw) s_legacy.prevRotYaw = FindLegacyField(env, otherCls, kEntOwner, kPYaw, "F");
        if (!s_legacy.prevRotPitch) s_legacy.prevRotPitch = FindLegacyField(env, otherCls, kEntOwner, kPPitch, "F");
        if (!s_legacy.rotYawHead) s_legacy.rotYawHead = FindLegacyField(env, otherCls, "net/minecraft/entity/EntityLivingBase", kHead, "F");
        if (!s_legacy.prevRotYawHead) s_legacy.prevRotYawHead = FindLegacyField(env, otherCls, "net/minecraft/entity/EntityLivingBase", kPHead, "F");
        if (!s_legacy.noClipField) s_legacy.noClipField = FindLegacyField(env, otherCls, kEntOwner, kNoClip, "Z");
        if (!s_legacy.chunkXField) s_legacy.chunkXField = FindLegacyField(env, otherCls, kEntOwner, kCx, "I");
        if (!s_legacy.chunkZField) s_legacy.chunkZField = FindLegacyField(env, otherCls, kEntOwner, kCz, "I");
        if (!s_legacy.setInvisible) s_legacy.setInvisible = FindLegacyMethod(env, otherCls, kEntOwner, kInvis, "(Z)V");
        if (!s_legacy.getEyeHeight) s_legacy.getEyeHeight = FindLegacyMethod(env, otherCls, kEntOwner, kEye, "()F");
    }

    const bool allOk = s_legacy.playerField && s_legacy.worldField &&
                       s_legacy.settingsField && s_legacy.renderViewField &&
                       s_legacy.entityRendererField && s_legacy.renderGlobalField &&
                       s_legacy.currentScreenField && s_legacy.renderHandField &&
                       s_legacy.viewBobbingField && s_legacy.thirdPersonViewField &&
                       s_legacy.markBlockRange &&
                       s_legacy.keyForward && s_legacy.keyBack && s_legacy.keyLeft &&
                       s_legacy.keyRight && s_legacy.keyJump && s_legacy.keySneak &&
                       s_legacy.keySprint && s_legacy.keyAttack && s_legacy.keyUse &&
                       s_legacy.keyCodeField && s_legacy.keyPressedField &&
                       s_legacy.keyPressTimeField &&
                       s_legacy.lwjglKeyboard && s_legacy.keyboardIsKeyDown &&
                       s_legacy.lwjglMouse && s_legacy.mouseIsButtonDown &&
                       s_legacy.otherPlayerClass && s_legacy.otherPlayerCtor &&
                       s_legacy.getGameProfile && s_legacy.posX && s_legacy.posY &&
                       s_legacy.posZ && s_legacy.prevPosX && s_legacy.prevPosY &&
                       s_legacy.prevPosZ && s_legacy.lastTickPosX && s_legacy.lastTickPosY &&
                       s_legacy.lastTickPosZ && s_legacy.rotYaw && s_legacy.rotPitch &&
                       s_legacy.prevRotYaw && s_legacy.prevRotPitch &&
                       s_legacy.rotYawHead && s_legacy.prevRotYawHead &&
                       s_legacy.noClipField && s_legacy.chunkXField && s_legacy.chunkZField &&
                       s_legacy.setInvisible && s_legacy.getEyeHeight;
    ++s_legacy.idsResolveAttempts;
    if (allOk || s_legacy.idsResolveAttempts >= kMaxIdsResolveAttempts) {
        s_legacy.idsResolved = true;
    } else {
        s_legacy.nextIdsResolveMs = now + kIdsRetryMs;
    }
}

LegacyFrameSnapshot SnapshotLegacyLocked(JNIEnv* env) {
    LegacyFrameSnapshot s;
    s.settingsField = s_legacy.settingsField;
    if (env && s_legacy.lwjglKeyboard) {
        s.lwjglKeyboard = static_cast<jclass>(env->NewLocalRef(s_legacy.lwjglKeyboard));
    }
    s.keyboardIsKeyDown = s_legacy.keyboardIsKeyDown;
    if (env && s_legacy.lwjglMouse) {
        s.lwjglMouse = static_cast<jclass>(env->NewLocalRef(s_legacy.lwjglMouse));
    }
    s.mouseIsButtonDown = s_legacy.mouseIsButtonDown;
    s.keyForward = s_legacy.keyForward;
    s.keyBack = s_legacy.keyBack;
    s.keyLeft = s_legacy.keyLeft;
    s.keyRight = s_legacy.keyRight;
    s.keyJump = s_legacy.keyJump;
    s.keySneak = s_legacy.keySneak;
    s.keySprint = s_legacy.keySprint;
    s.keyAttack = s_legacy.keyAttack;
    s.keyUse = s_legacy.keyUse;
    s.keyCodeField = s_legacy.keyCodeField;
    s.keyPressedField = s_legacy.keyPressedField;
    s.keyPressTimeField = s_legacy.keyPressTimeField;
    return s;
}

bool LegacyKeyDownSnap(JNIEnv* env, const LegacyFrameSnapshot& s,
                       jobject gs, jfieldID keyField, int fallbackVk) {
    if (env && gs && keyField && s.keyCodeField) {
        jobject kb = env->GetObjectField(gs, keyField);
        ClearExc(env);
        if (kb) {
            const jint code = env->GetIntField(kb, s.keyCodeField);
            const bool ok = !env->ExceptionCheck();
            ClearExc(env);
            env->DeleteLocalRef(kb);
            if (ok) {
                if (code < 0) {
                    const jint btn = code + 100;
                    if (btn >= 0 && s.lwjglMouse && s.mouseIsButtonDown) {
                        const jboolean down = env->CallStaticBooleanMethod(
                            s.lwjglMouse, s.mouseIsButtonDown, btn);
                        if (!env->ExceptionCheck()) return down == JNI_TRUE;
                        ClearExc(env);
                    }
                    // Never fall back to a keyboard VK for a mouse-bound key.
                    return false;
                }
                if (code == 0) return false;
                if (s.lwjglKeyboard && s.keyboardIsKeyDown) {
                    const jboolean down = env->CallStaticBooleanMethod(
                        s.lwjglKeyboard, s.keyboardIsKeyDown, code);
                    if (!env->ExceptionCheck()) return down == JNI_TRUE;
                    ClearExc(env);
                }
                const int vk = LwjglKeyToVk(code);
                if (vk != 0 && IsCurrentProcessForeground()) {
                    return (GetAsyncKeyState(vk) & 0x8000) != 0;
                }
                return false;
            }
        }
    }
    return fallbackVk != 0 && IsCurrentProcessForeground() &&
           (GetAsyncKeyState(fallbackVk) & 0x8000) != 0;
}

lc::freecam::FreecamInput SampleLegacyInputSnap(JNIEnv* env, const LegacyFrameSnapshot& s,
                                                 jobject mc, bool screenOpen) {
    lc::freecam::FreecamInput in;
    in.screenOpen = screenOpen;
    if (screenOpen || !env || !mc || !s.settingsField) return in;
    jobject gs = env->GetObjectField(mc, s.settingsField);
    ClearExc(env);
    if (!gs) return in;
    in.forward = LegacyKeyDownSnap(env, s, gs, s.keyForward, 'W');
    in.backward = LegacyKeyDownSnap(env, s, gs, s.keyBack, 'S');
    in.left = LegacyKeyDownSnap(env, s, gs, s.keyLeft, 'A');
    in.right = LegacyKeyDownSnap(env, s, gs, s.keyRight, 'D');
    in.up = LegacyKeyDownSnap(env, s, gs, s.keyJump, VK_SPACE);
    in.down = LegacyKeyDownSnap(env, s, gs, s.keySneak, VK_SHIFT);
    in.sprint = LegacyKeyDownSnap(env, s, gs, s.keySprint, VK_CONTROL);
    env->DeleteLocalRef(gs);
    return in;
}

void SuppressLegacyActionKeysSnap(JNIEnv* env, const LegacyFrameSnapshot& s, jobject mc) {
    if (!env || !mc || !s.settingsField) return;
    jobject gs = env->GetObjectField(mc, s.settingsField);
    ClearExc(env);
    if (!gs) return;
    jfieldID fields[2] = { s.keyAttack, s.keyUse };
    for (int i = 0; i < 2; ++i) {
        if (!fields[i]) continue;
        jobject kb = env->GetObjectField(gs, fields[i]);
        ClearExc(env);
        if (!kb) continue;
        if (s.keyPressedField) {
            env->SetBooleanField(kb, s.keyPressedField, JNI_FALSE);
            ClearExc(env);
        }
        if (s.keyPressTimeField) {
            env->SetIntField(kb, s.keyPressTimeField, 0);
            ClearExc(env);
        }
        env->DeleteLocalRef(kb);
    }
    env->DeleteLocalRef(gs);
}

void SuppressLegacyActionKeys(JNIEnv* env, jobject mc) {
    if (!env || !mc || !s_legacy.settingsField) return;
    jobject gs = env->GetObjectField(mc, s_legacy.settingsField);
    ClearExc(env);
    if (!gs) return;
    jfieldID fields[2] = { s_legacy.keyAttack, s_legacy.keyUse };
    for (int i = 0; i < 2; ++i) {
        if (!fields[i]) continue;
        jobject kb = env->GetObjectField(gs, fields[i]);
        ClearExc(env);
        if (!kb) continue;
        if (s_legacy.keyPressedField) {
            env->SetBooleanField(kb, s_legacy.keyPressedField, JNI_FALSE);
            ClearExc(env);
        }
        if (s_legacy.keyPressTimeField) {
            env->SetIntField(kb, s_legacy.keyPressTimeField, 0);
            ClearExc(env);
        }
        env->DeleteLocalRef(kb);
    }
    env->DeleteLocalRef(gs);
}

void RestoreLegacyState(JNIEnv* env, jobject mc) {
    if (env && mc && s_legacy.renderViewField && s_legacy.freeEntity) {
        jobject cur = env->GetObjectField(mc, s_legacy.renderViewField);
        ClearExc(env);
        const bool ownsView = cur && env->IsSameObject(cur, s_legacy.freeEntity) == JNI_TRUE;
        if (cur) env->DeleteLocalRef(cur);
        if (ownsView) {
            jobject target = s_legacy.savedRenderView
                ? env->NewLocalRef(s_legacy.savedRenderView)
                : (s_legacy.playerField ? env->GetObjectField(mc, s_legacy.playerField) : nullptr);
            ClearExc(env);
            if (!target && s_legacy.playerField) {
                target = env->GetObjectField(mc, s_legacy.playerField);
                ClearExc(env);
            }
            if (target) {
                env->SetObjectField(mc, s_legacy.renderViewField, target);
                ClearExc(env);
                env->DeleteLocalRef(target);
            }
        }
    }
    if (env && s_legacy.freeEntity) {
        env->DeleteGlobalRef(s_legacy.freeEntity);
    }
    s_legacy.freeEntity = nullptr;
    if (env && s_legacy.savedRenderView) {
        env->DeleteGlobalRef(s_legacy.savedRenderView);
    }
    s_legacy.savedRenderView = nullptr;

    if (env && mc && s_legacy.settingsField) {
        jobject gs = env->GetObjectField(mc, s_legacy.settingsField);
        ClearExc(env);
        if (gs) {
            if (s_legacy.savedViewBobbing && s_legacy.viewBobbingField) {
                const jboolean cur = env->GetBooleanField(gs, s_legacy.viewBobbingField);
                if (!env->ExceptionCheck() && cur == JNI_FALSE) {
                    env->SetBooleanField(gs, s_legacy.viewBobbingField,
                                         s_legacy.oldViewBobbing ? JNI_TRUE : JNI_FALSE);
                    ClearExc(env);
                } else ClearExc(env);
            }
            if (s_legacy.savedThirdPerson && s_legacy.thirdPersonViewField) {
                const jint cur = env->GetIntField(gs, s_legacy.thirdPersonViewField);
                if (!env->ExceptionCheck() && cur == 0) {
                    env->SetIntField(gs, s_legacy.thirdPersonViewField, s_legacy.oldThirdPerson);
                    ClearExc(env);
                } else ClearExc(env);
            }
            env->DeleteLocalRef(gs);
        }
    }
    if (env && mc && s_legacy.savedRenderHand && s_legacy.entityRendererField && s_legacy.renderHandField) {
        jobject er = env->GetObjectField(mc, s_legacy.entityRendererField);
        ClearExc(env);
        if (er) {
            const jboolean cur = env->GetBooleanField(er, s_legacy.renderHandField);
            if (!env->ExceptionCheck() && cur == JNI_FALSE) {
                env->SetBooleanField(er, s_legacy.renderHandField,
                                     s_legacy.oldRenderHand ? JNI_TRUE : JNI_FALSE);
                ClearExc(env);
            } else ClearExc(env);
            env->DeleteLocalRef(er);
        }
    }
    s_legacy.savedViewBobbing = false;
    s_legacy.savedThirdPerson = false;
    s_legacy.savedRenderHand = false;
    s_legacy.lastChunkX = 0x7fffffff;
    s_legacy.lastChunkZ = 0x7fffffff;
}

void ApplyLegacyCameraEntity(JNIEnv* env, jobject mc, const lc::freecam::FreecamPose& pose) {
    if (!env || !mc || !s_legacy.otherPlayerClass || !s_legacy.otherPlayerCtor ||
        !s_legacy.worldField || !s_legacy.playerField || !s_legacy.renderViewField) {
        return;
    }

    if (!s_legacy.freeEntity) {
        jobject world = env->GetObjectField(mc, s_legacy.worldField);
        jobject player = env->GetObjectField(mc, s_legacy.playerField);
        ClearExc(env);
        if (!world || !player) {
            if (world) env->DeleteLocalRef(world);
            if (player) env->DeleteLocalRef(player);
            return;
        }
        jobject profile = s_legacy.getGameProfile
            ? env->CallObjectMethod(player, s_legacy.getGameProfile)
            : nullptr;
        ClearExc(env);
        if (profile) {
            jobject fake = env->NewObject(s_legacy.otherPlayerClass, s_legacy.otherPlayerCtor, world, profile);
            ClearExc(env);
            if (fake) {
                if (s_legacy.noClipField) {
                    env->SetBooleanField(fake, s_legacy.noClipField, JNI_TRUE);
                    ClearExc(env);
                }
                if (s_legacy.setInvisible) {
                    env->CallVoidMethod(fake, s_legacy.setInvisible, JNI_TRUE);
                    ClearExc(env);
                }
                s_legacy.freeEntity = env->NewGlobalRef(fake);
                env->DeleteLocalRef(fake);
            }
            env->DeleteLocalRef(profile);
        }
        env->DeleteLocalRef(world);
        env->DeleteLocalRef(player);
        if (!s_legacy.freeEntity) return;

        jobject curView = env->GetObjectField(mc, s_legacy.renderViewField);
        ClearExc(env);
        if (curView) {
            if (s_legacy.savedRenderView) env->DeleteGlobalRef(s_legacy.savedRenderView);
            s_legacy.savedRenderView = env->NewGlobalRef(curView);
            env->DeleteLocalRef(curView);
        }
        env->SetObjectField(mc, s_legacy.renderViewField, s_legacy.freeEntity);
        ClearExc(env);

        if (s_legacy.settingsField) {
            jobject gs = env->GetObjectField(mc, s_legacy.settingsField);
            ClearExc(env);
            if (gs) {
                if (s_legacy.viewBobbingField) {
                    const jboolean cur = env->GetBooleanField(gs, s_legacy.viewBobbingField);
                    if (!env->ExceptionCheck()) {
                        s_legacy.oldViewBobbing = (cur == JNI_TRUE);
                        s_legacy.savedViewBobbing = true;
                        env->SetBooleanField(gs, s_legacy.viewBobbingField, JNI_FALSE);
                        ClearExc(env);
                    } else ClearExc(env);
                }
                if (s_legacy.thirdPersonViewField) {
                    const jint cur = env->GetIntField(gs, s_legacy.thirdPersonViewField);
                    if (!env->ExceptionCheck()) {
                        s_legacy.oldThirdPerson = cur;
                        s_legacy.savedThirdPerson = true;
                        env->SetIntField(gs, s_legacy.thirdPersonViewField, 0);
                        ClearExc(env);
                    } else ClearExc(env);
                }
                env->DeleteLocalRef(gs);
            }
        }
        if (s_legacy.entityRendererField && s_legacy.renderHandField) {
            jobject er = env->GetObjectField(mc, s_legacy.entityRendererField);
            ClearExc(env);
            if (er) {
                const jboolean cur = env->GetBooleanField(er, s_legacy.renderHandField);
                if (!env->ExceptionCheck()) {
                    s_legacy.oldRenderHand = (cur == JNI_TRUE);
                    s_legacy.savedRenderHand = true;
                    env->SetBooleanField(er, s_legacy.renderHandField, JNI_FALSE);
                    ClearExc(env);
                } else ClearExc(env);
                env->DeleteLocalRef(er);
            }
        }
    }

    double eyeHeight = lc::freecam::FreecamCore::kDefaultEyeHeight;
    if (s_legacy.getEyeHeight) {
        const jfloat h = env->CallFloatMethod(s_legacy.freeEntity, s_legacy.getEyeHeight);
        if (!env->ExceptionCheck() && std::isfinite(h) && h > 0.1f && h < 4.0f) {
            eyeHeight = static_cast<double>(h);
        } else {
            ClearExc(env);
        }
    }
    const double feetY = pose.y - eyeHeight;
    auto setD = [&](jfieldID f, double v) {
        if (f) { env->SetDoubleField(s_legacy.freeEntity, f, v); ClearExc(env); }
    };
    auto setF = [&](jfieldID f, float v) {
        if (f) { env->SetFloatField(s_legacy.freeEntity, f, v); ClearExc(env); }
    };
    setD(s_legacy.posX, pose.x); setD(s_legacy.prevPosX, pose.x); setD(s_legacy.lastTickPosX, pose.x);
    setD(s_legacy.posY, feetY);  setD(s_legacy.prevPosY, feetY);  setD(s_legacy.lastTickPosY, feetY);
    setD(s_legacy.posZ, pose.z); setD(s_legacy.prevPosZ, pose.z); setD(s_legacy.lastTickPosZ, pose.z);
    setF(s_legacy.rotYaw, pose.yaw); setF(s_legacy.prevRotYaw, pose.yaw);
    setF(s_legacy.rotPitch, pose.pitch); setF(s_legacy.prevRotPitch, pose.pitch);
    setF(s_legacy.rotYawHead, pose.yaw); setF(s_legacy.prevRotYawHead, pose.yaw);

    const int cx = static_cast<int>(std::floor(pose.x)) >> 4;
    const int cz = static_cast<int>(std::floor(pose.z)) >> 4;
    if (s_legacy.chunkXField) { env->SetIntField(s_legacy.freeEntity, s_legacy.chunkXField, cx); ClearExc(env); }
    if (s_legacy.chunkZField) { env->SetIntField(s_legacy.freeEntity, s_legacy.chunkZField, cz); ClearExc(env); }

    if ((cx != s_legacy.lastChunkX || cz != s_legacy.lastChunkZ) &&
        s_legacy.renderGlobalField && s_legacy.markBlockRange) {
        s_legacy.lastChunkX = cx;
        s_legacy.lastChunkZ = cz;
        jobject rg = env->GetObjectField(mc, s_legacy.renderGlobalField);
        ClearExc(env);
        if (rg) {
            env->CallVoidMethod(rg, s_legacy.markBlockRange,
                                cx * 16 - 16, 0, cz * 16 - 16,
                                cx * 16 + 31, 256, cz * 16 + 31);
            ClearExc(env);
            env->DeleteLocalRef(rg);
        }
    }
}

// ---------- Native callbacks registered on lc/aoko/NativeFreecamHook ----------

void JNICALL NativeOnCameraSetup(JNIEnv* env, jclass, jobject camera) {
    CallbackLease lease;
    if (!lease.Active() || !env || !camera) return;
    if (!s_activeFast.load(std::memory_order_acquire)) {
        if (s_pendingRestore.exchange(false, std::memory_order_acq_rel)) {
            jobject mc = LocalMcRef(env);
            if (mc) {
                LockGuard lock(s_stateMutex);
                RestoreModernStaticOptions(env, mc);
                env->DeleteLocalRef(mc);
            }
            ResetFrameTimer();
        }
        return;
    }

    jobject mc = LocalMcRef(env);
    jobject loader = LocalLoaderRef(env);
    if (!mc) {
        if (loader) env->DeleteLocalRef(loader);
        return;
    }

    bool screenOpen = false;
    ModernFrameSnapshot snap;
    const unsigned long long curGen = s_sessionGen.load(std::memory_order_acquire);
    {
        LockGuard lock(s_stateMutex);
        EnsureModernIds(env, mc, loader);
        EnsureModernCameraIds(env, camera);
        if (s_modern.appliedSessionGen != curGen ||
            s_pendingRestore.exchange(false, std::memory_order_acq_rel)) {
            RestoreModernStaticOptions(env, mc);
            s_modern.appliedSessionGen = curGen;
        }
        ApplyModernStaticOptions(env, mc);
        snap = SnapshotModernLocked(env);
        screenOpen = s_module.pose().screenOpen;
    }
    if (loader) env->DeleteLocalRef(loader);

    if (!s_allowInteractFast.load(std::memory_order_acquire)) {
        SuppressModernActionKeysSnap(env, snap, mc);
    }

    const double dt = ConsumeFrameDtSeconds();
    const lc::freecam::FreecamInput in = SampleModernInputSnap(env, snap, mc, screenOpen);
    s_module.stepCamera(in, dt);
    const lc::freecam::FreecamPose pose = s_module.pose();
    env->DeleteLocalRef(mc);

    if (pose.active) {
        if (snap.camSetRot) {
            env->CallVoidMethod(camera, snap.camSetRot, pose.yaw, pose.pitch);
            ClearExc(env);
        }
        if (snap.camSetPos) {
            env->CallVoidMethod(camera, snap.camSetPos, pose.x, pose.y, pose.z);
            ClearExc(env);
        }
        if (snap.camDetachedField) {
            env->SetBooleanField(camera, snap.camDetachedField, JNI_TRUE);
            ClearExc(env);
        }
    }
    snap.release(env);
}

void JNICALL NativeOnCameraUpdate(JNIEnv* env, jclass) {
    CallbackLease lease;
    if (!lease.Active() || !env) return;
    if (!s_activeFast.load(std::memory_order_acquire)) {
        if (s_pendingRestore.exchange(false, std::memory_order_acq_rel)) {
            jobject mc = LocalMcRef(env);
            if (mc) {
                LockGuard lock(s_stateMutex);
                RestoreLegacyState(env, mc);
                env->DeleteLocalRef(mc);
            }
            ResetFrameTimer();
        }
        return;
    }

    jobject mc = LocalMcRef(env);
    jobject loader = LocalLoaderRef(env);
    if (!mc) {
        if (loader) env->DeleteLocalRef(loader);
        return;
    }

    bool screenOpen = false;
    LegacyFrameSnapshot snap;
    const unsigned long long curGen = s_sessionGen.load(std::memory_order_acquire);
    {
        LockGuard lock(s_stateMutex);
        EnsureLegacyIds(env, mc, loader);
        if (s_legacy.appliedSessionGen != curGen ||
            s_pendingRestore.exchange(false, std::memory_order_acq_rel)) {
            RestoreLegacyState(env, mc);
            s_legacy.appliedSessionGen = curGen;
        }
        snap = SnapshotLegacyLocked(env);
        screenOpen = s_module.pose().screenOpen;
    }
    if (loader) env->DeleteLocalRef(loader);

    if (!s_allowInteractFast.load(std::memory_order_acquire)) {
        SuppressLegacyActionKeysSnap(env, snap, mc);
    }

    const double dt = ConsumeFrameDtSeconds();
    const lc::freecam::FreecamInput in = SampleLegacyInputSnap(env, snap, mc, screenOpen);
    s_module.stepCamera(in, dt);
    const lc::freecam::FreecamPose pose = s_module.pose();
    snap.release(env);

    if (pose.active) {
        LockGuard lock(s_stateMutex);
        ApplyLegacyCameraEntity(env, mc, pose);
    }
    env->DeleteLocalRef(mc);
}

jboolean JNICALL NativeOnEntityTurnD(JNIEnv* env, jclass, jobject entity, jdouble dx, jdouble dy) {
    CallbackLease lease;
    if (!lease.Active() || !s_activeFast.load(std::memory_order_acquire) || !env || !entity) {
        return JNI_FALSE;
    }
    jobject mc = LocalMcRef(env);
    if (!mc) return JNI_FALSE;
    jfieldID pf = nullptr;
    {
        LockGuard lock(s_stateMutex);
        pf = s_modern.playerField;
    }
    if (!pf) { env->DeleteLocalRef(mc); return JNI_FALSE; }
    jobject player = env->GetObjectField(mc, pf);
    ClearExc(env);
    env->DeleteLocalRef(mc);
    if (!player) return JNI_FALSE;
    const bool isSelf = env->IsSameObject(entity, player) == JNI_TRUE;
    env->DeleteLocalRef(player);
    if (!isSelf) return JNI_FALSE;
    s_module.applyLookDelta(static_cast<double>(dx) * 0.15, static_cast<double>(dy) * 0.15);
    return JNI_TRUE;
}

jboolean JNICALL NativeOnEntityTurnF(JNIEnv* env, jclass, jobject entity, jfloat dx, jfloat dy) {
    CallbackLease lease;
    if (!lease.Active() || !s_activeFast.load(std::memory_order_acquire) || !env || !entity) {
        return JNI_FALSE;
    }
    jobject mc = LocalMcRef(env);
    if (!mc) return JNI_FALSE;
    jfieldID pf = nullptr;
    {
        LockGuard lock(s_stateMutex);
        pf = s_legacy.playerField;
    }
    if (!pf) { env->DeleteLocalRef(mc); return JNI_FALSE; }
    jobject player = env->GetObjectField(mc, pf);
    ClearExc(env);
    env->DeleteLocalRef(mc);
    if (!player) return JNI_FALSE;
    const bool isSelf = env->IsSameObject(entity, player) == JNI_TRUE;
    env->DeleteLocalRef(player);
    if (!isSelf) return JNI_FALSE;
    // 1.8.9 Entity.setAngles negates pitch delta because LWJGL Mouse DY points up.
    s_module.applyLookDelta(static_cast<double>(dx) * 0.15, -static_cast<double>(dy) * 0.15);
    return JNI_TRUE;
}

jboolean JNICALL NativeOnMovementInputTick(JNIEnv* env, jclass, jobject input) {
    CallbackLease lease;
    if (!lease.Active() || !s_activeFast.load(std::memory_order_acquire) || !env || !input) {
        return JNI_FALSE;
    }
    const bool staySneak = s_staySneakingFast.load(std::memory_order_acquire);
    const bool allowInteract = s_allowInteractFast.load(std::memory_order_acquire);
    jobject mc = LocalMcRef(env);
    jobject loader = LocalLoaderRef(env);

    if (s_generation == Generation::Modern121) {
        LockGuard lock(s_stateMutex);
        if (mc) EnsureModernIds(env, mc, loader);
        EnsureModernInputIds(env, input, loader);
        if (s_modern.usesNewInput && s_modern.inputKeyPressesField) {
            jobject target = staySneak ? s_modern.sneakInputObj : s_modern.emptyInputObj;
            if (target) {
                env->SetObjectField(input, s_modern.inputKeyPressesField, target);
                ClearExc(env);
            }
            if (s_modern.inputMoveVectorField && s_modern.zeroVec2Obj) {
                env->SetObjectField(input, s_modern.inputMoveVectorField, s_modern.zeroVec2Obj);
                ClearExc(env);
            }
            if (s_modern.inputForwardImpulse) {
                env->SetFloatField(input, s_modern.inputForwardImpulse, 0.0f);
                ClearExc(env);
            }
            if (s_modern.inputLeftImpulse) {
                env->SetFloatField(input, s_modern.inputLeftImpulse, 0.0f);
                ClearExc(env);
            }
        } else {
            if (s_modern.inputForwardImpulse) { env->SetFloatField(input, s_modern.inputForwardImpulse, 0.0f); ClearExc(env); }
            if (s_modern.inputLeftImpulse) { env->SetFloatField(input, s_modern.inputLeftImpulse, 0.0f); ClearExc(env); }
            if (s_modern.inputUp) { env->SetBooleanField(input, s_modern.inputUp, JNI_FALSE); ClearExc(env); }
            if (s_modern.inputDown) { env->SetBooleanField(input, s_modern.inputDown, JNI_FALSE); ClearExc(env); }
            if (s_modern.inputLeft) { env->SetBooleanField(input, s_modern.inputLeft, JNI_FALSE); ClearExc(env); }
            if (s_modern.inputRight) { env->SetBooleanField(input, s_modern.inputRight, JNI_FALSE); ClearExc(env); }
            if (s_modern.inputJumping) { env->SetBooleanField(input, s_modern.inputJumping, JNI_FALSE); ClearExc(env); }
            if (s_modern.inputShift) { env->SetBooleanField(input, s_modern.inputShift, staySneak ? JNI_TRUE : JNI_FALSE); ClearExc(env); }
        }
        if (!allowInteract && mc) SuppressModernActionKeys(env, mc);
    } else {
        LockGuard lock(s_stateMutex);
        if (mc) EnsureLegacyIds(env, mc, loader);
        if (!s_legacy.moveForwardField) {
            jclass ic = env->GetObjectClass(input);
            if (ic) {
                static const char* const kMiOwner = "net/minecraft/util/MovementInput";
                static const char* const kMf[] = { "moveForward", "field_78900_b", nullptr };
                static const char* const kMs[] = { "moveStrafe", "field_78902_a", nullptr };
                static const char* const kJ[] = { "jump", "field_78901_c", nullptr };
                static const char* const kS[] = { "sneak", "field_78899_d", nullptr };
                s_legacy.moveForwardField = FindLegacyField(env, ic, kMiOwner, kMf, "F");
                s_legacy.moveStrafeField = FindLegacyField(env, ic, kMiOwner, kMs, "F");
                s_legacy.moveJumpField = FindLegacyField(env, ic, kMiOwner, kJ, "Z");
                s_legacy.moveSneakField = FindLegacyField(env, ic, kMiOwner, kS, "Z");
                env->DeleteLocalRef(ic);
            }
        }
        if (s_legacy.moveForwardField) { env->SetFloatField(input, s_legacy.moveForwardField, 0.0f); ClearExc(env); }
        if (s_legacy.moveStrafeField) { env->SetFloatField(input, s_legacy.moveStrafeField, 0.0f); ClearExc(env); }
        if (s_legacy.moveJumpField) { env->SetBooleanField(input, s_legacy.moveJumpField, JNI_FALSE); ClearExc(env); }
        if (s_legacy.moveSneakField) { env->SetBooleanField(input, s_legacy.moveSneakField, staySneak ? JNI_TRUE : JNI_FALSE); ClearExc(env); }
        if (!allowInteract && mc) SuppressLegacyActionKeys(env, mc);
    }

    if (mc) env->DeleteLocalRef(mc);
    if (loader) env->DeleteLocalRef(loader);
    return JNI_TRUE;
}

// ---------- ClassFileLoadHook ----------

void EmitTransformed(const freecam_bc::RewriteResult& res,
                     jint* newLen, unsigned char** newData, const char* label) {
    if (!res.ok || !res.changed || res.bytes.empty()) return;
    unsigned char* mem = nullptr;
    if (!lc::SharedJvmtiAllocate(static_cast<jlong>(res.bytes.size()), &mem) || !mem) {
        Log(std::string("Freecam: JVMTI allocate failed for ") + label);
        return;
    }
    std::memcpy(mem, res.bytes.data(), res.bytes.size());
    *newData = mem;
    *newLen = static_cast<jint>(res.bytes.size());
}

void RecordRewrite(const freecam_bc::RewriteResult& res,
                   std::atomic<bool>& slotFlag,
                   jint* newLen, unsigned char** newData,
                   const char* name, const char* label) {
    if (res.ok && (res.changed || res.alreadyInjected)) {
        if (res.changed) {
            s_everInjected.store(true, std::memory_order_release);
            EmitTransformed(res, newLen, newData, name);
        }
        slotFlag.store(true, std::memory_order_release);
    } else if (!res.ok) {
        Log(std::string("Freecam: ") + label + " rewrite failed: " + res.error);
    }
}

void OnClassFileLoadHook(jvmtiEnv*, JNIEnv*, jclass, jobject, const char* name,
                         jobject, jint len, const unsigned char* data,
                         jint* newLen, unsigned char** newData) {
    if (!name || !data || len <= 0 || !newLen || !newData) return;
    const int slot = TargetSlotForName(name);
    if (slot < 0) return;

    if (s_generation == Generation::Modern121) {
        if (slot == 0) {
            freecam_bc::RewriteResult res = freecam_bc::InjectThisBeforeReturns(
                data, static_cast<size_t>(len),
                { "update", "method_19321", "setup", "m_90575_" },
                &freecam_bc::IsCameraSetupDescriptor,
                kHelperClassName, "onCameraSetup");
            if (!res.ok && res.matchedMethods == 0) {
                // Minecraft 26.3+ split Camera.setup into update(DeltaTracker) calling
                // alignWithEntity(float) right before prepareCullFrustum.
                res = freecam_bc::InjectThisBeforeReturns(
                    data, static_cast<size_t>(len),
                    { "alignWithEntity" },
                    &freecam_bc::IsCameraAlignDescriptor,
                    kHelperClassName, "onCameraSetup");
            }
            RecordRewrite(res, s_injectedCamera, newLen, newData, name, "Camera");
        } else if (slot == 1) {
            const auto res = freecam_bc::InjectEntryGuard(
                data, static_cast<size_t>(len),
                { "changeLookDirection", "method_5872", "turn", "m_19884_" },
                { "(DD)V" },
                freecam_bc::EntryGuardKind::ObjectDoubleDoubleBool,
                kHelperClassName, "onEntityTurnD");
            RecordRewrite(res, s_injectedTurn, newLen, newData, name, "Entity.turn");
        } else if (slot == 2) {
            const auto res = freecam_bc::InjectEntryGuard(
                data, static_cast<size_t>(len),
                { "tick", "method_3129", "m_214106_" },
                { "()V", "(ZF)V", "(Z)V" },
                freecam_bc::EntryGuardKind::ObjectBool,
                kHelperClassName, "onMovementInputTick");
            RecordRewrite(res, s_injectedInput, newLen, newData, name, "KeyboardInput.tick");
        }
    } else {
        if (slot == 0) {
            const auto res = freecam_bc::InjectEntryGuard(
                data, static_cast<size_t>(len),
                LegacyHookMethodNames("net/minecraft/client/renderer/EntityRenderer",
                                      "orientCamera", "func_78467_g", "(F)V"),
                { "(F)V" },
                freecam_bc::EntryGuardKind::VoidCall,
                kHelperClassName, "onCameraUpdate");
            RecordRewrite(res, s_injectedCamera, newLen, newData, name, "EntityRenderer.orientCamera");
        } else if (slot == 1) {
            const auto res = freecam_bc::InjectEntryGuard(
                data, static_cast<size_t>(len),
                LegacyHookMethodNames("net/minecraft/entity/Entity",
                                      "setAngles", "func_70082_c", "(FF)V"),
                { "(FF)V" },
                freecam_bc::EntryGuardKind::ObjectFloatFloatBool,
                kHelperClassName, "onEntityTurnF");
            RecordRewrite(res, s_injectedTurn, newLen, newData, name, "Entity.setAngles");
        } else if (slot == 2) {
            const auto res = freecam_bc::InjectEntryGuard(
                data, static_cast<size_t>(len),
                LegacyHookMethodNames("net/minecraft/util/MovementInputFromOptions",
                                      "updatePlayerMoveState", "func_78898_a", "()V"),
                { "()V" },
                freecam_bc::EntryGuardKind::ObjectBool,
                kHelperClassName, "onMovementInputTick");
            RecordRewrite(res, s_injectedInput, newLen, newData, name, "MovementInputFromOptions");
        }
    }
}

jclass FindOrDefineHelper(JNIEnv* env, jobject gameClassLoader) {
    if (!env) return nullptr;
    const std::vector<unsigned char> bytes = freecam_bc::BuildNativeFreecamCallbackClass(kHelperClassName);
    jclass helper = env->DefineClass(
        kHelperClassName, gameClassLoader,
        reinterpret_cast<const jbyte*>(bytes.data()), static_cast<jsize>(bytes.size()));
    if (!env->ExceptionCheck() && helper) return helper;

    const std::string defineError = DescribePendingException(env);
    if (!gameClassLoader) {
        Log(std::string("Freecam: helper definition failed: ") + defineError);
        return nullptr;
    }

    jclass loaderClass = env->FindClass("java/lang/ClassLoader");
    if (!loaderClass || env->ExceptionCheck()) {
        ClearExc(env);
        Log(std::string("Freecam: helper definition failed: ") + defineError);
        return nullptr;
    }
    jmethodID loadClass = env->GetMethodID(
        loaderClass, "loadClass", "(Ljava/lang/String;)Ljava/lang/Class;");
    jstring name = env->NewStringUTF(kHelperClassDotted);
    if (loadClass && name && !env->ExceptionCheck()) {
        helper = static_cast<jclass>(env->CallObjectMethod(gameClassLoader, loadClass, name));
    }
    if (name) env->DeleteLocalRef(name);
    env->DeleteLocalRef(loaderClass);
    if (env->ExceptionCheck()) {
        const std::string loadError = DescribePendingException(env);
        Log(std::string("Freecam: helper definition/load failed; define=") +
            defineError + "; load=" + loadError);
        return nullptr;
    }
    return helper;
}

bool EnsureHelperClass(JNIEnv* env, jobject loader) {
    if (s_helperClass) return true;
    jclass helper = FindOrDefineHelper(env, loader);
    if (!helper) return false;
    s_helperClass = static_cast<jclass>(env->NewGlobalRef(helper));
    env->DeleteLocalRef(helper);
    if (!s_helperClass) return false;

    JNINativeMethod methods[5] = {};
    methods[0].name = const_cast<char*>("onCameraSetup");
    methods[0].signature = const_cast<char*>("(Ljava/lang/Object;)V");
    methods[0].fnPtr = reinterpret_cast<void*>(&NativeOnCameraSetup);
    methods[1].name = const_cast<char*>("onEntityTurnD");
    methods[1].signature = const_cast<char*>("(Ljava/lang/Object;DD)Z");
    methods[1].fnPtr = reinterpret_cast<void*>(&NativeOnEntityTurnD);
    methods[2].name = const_cast<char*>("onEntityTurnF");
    methods[2].signature = const_cast<char*>("(Ljava/lang/Object;FF)Z");
    methods[2].fnPtr = reinterpret_cast<void*>(&NativeOnEntityTurnF);
    methods[3].name = const_cast<char*>("onMovementInputTick");
    methods[3].signature = const_cast<char*>("(Ljava/lang/Object;)Z");
    methods[3].fnPtr = reinterpret_cast<void*>(&NativeOnMovementInputTick);
    methods[4].name = const_cast<char*>("onCameraUpdate");
    methods[4].signature = const_cast<char*>("()V");
    methods[4].fnPtr = reinterpret_cast<void*>(&NativeOnCameraUpdate);

    if (env->RegisterNatives(s_helperClass, methods, 5) != 0 || env->ExceptionCheck()) {
        const std::string detail = DescribePendingException(env);
        Log(std::string("Freecam: RegisterNatives failed: ") + detail);
        env->UnregisterNatives(s_helperClass);
        ClearExc(env);
        env->DeleteGlobalRef(s_helperClass);
        s_helperClass = nullptr;
        return false;
    }
    return true;
}

class JvmtiFreecamBackend : public lc::game::FreecamBackend {
public:
    JvmtiFreecamBackend(JNIEnv* env, jobject mc, jobject loader)
        : env_(env), mc_(mc), loader_(loader) {}

    bool ensureArmed(std::string& outReason) override {
        if (s_hooksArmed.load(std::memory_order_acquire)) return true;
        if (s_shuttingDown.load(std::memory_order_acquire)) {
            outReason = "Bridge shutting down";
            return false;
        }
        if (!lc::IsNickHiderJvmtiInstalled() || !lc::HasJvmtiRetransform()) {
            outReason = "JVMTI retransform unavailable";
            return false;
        }
        {
            LockGuard lock(s_refMutex);
            const DWORD now = GetTickCount();
            if (s_nextArmAttemptMs != 0 && !TimeReached(now, s_nextArmAttemptMs)) {
                outReason = s_lastArmFailure.empty() ? "Camera hooks unavailable" : s_lastArmFailure;
                return false;
            }
            s_nextArmAttemptMs = now + kArmRetryMs;
        }

        if (!s_hookToken) {
            s_hookToken = lc::RegisterClassFileLoadHook(&OnClassFileLoadHook);
            if (!s_hookToken) {
                LockGuard lock(s_refMutex);
                s_lastArmFailure = "Failed to register class-file hook";
                outReason = s_lastArmFailure;
                return false;
            }
        }
        if (!EnsureHelperClass(env_, loader_)) {
            LockGuard lock(s_refMutex);
            s_lastArmFailure = "Failed to define Freecam callback class";
            outReason = s_lastArmFailure;
            return false;
        }

        jvmtiEnv* jvmti = lc::SharedJvmtiEnv();
        if (!jvmti) {
            LockGuard lock(s_refMutex);
            s_lastArmFailure = "JVMTI environment unavailable";
            outReason = s_lastArmFailure;
            return false;
        }

        jint classCount = 0;
        jclass* classes = nullptr;
        if (jvmti->GetLoadedClasses(&classCount, &classes) != JVMTI_ERROR_NONE || !classes) {
            LockGuard lock(s_refMutex);
            s_lastArmFailure = "Failed to enumerate loaded classes";
            outReason = s_lastArmFailure;
            return false;
        }

        jclass slotClass[3] = { nullptr, nullptr, nullptr };
        bool slotPreferred[3] = { false, false, false };
        for (jint i = 0; i < classCount; ++i) {
            char* signature = nullptr;
            if (jvmti->GetClassSignature(classes[i], &signature, nullptr) == JVMTI_ERROR_NONE &&
                signature) {
                if (signature[0] == 'L') {
                    std::string name(signature + 1);
                    if (!name.empty() && name[name.size() - 1] == ';') {
                        name.resize(name.size() - 1);
                    }
                    const int slot = TargetSlotForName(name.c_str());
                    if (slot >= 0) {
                        bool isPreferred = false;
                        if (loader_) {
                            jobject clsLoader = nullptr;
                            if (jvmti->GetClassLoader(classes[i], &clsLoader) == JVMTI_ERROR_NONE) {
                                isPreferred = clsLoader && env_->IsSameObject(clsLoader, loader_) == JNI_TRUE;
                                if (clsLoader) env_->DeleteLocalRef(clsLoader);
                            }
                        }
                        if (!slotClass[slot] || (isPreferred && !slotPreferred[slot])) {
                            slotClass[slot] = classes[i];
                            slotPreferred[slot] = isPreferred;
                        }
                    }
                }
                jvmti->Deallocate(reinterpret_cast<unsigned char*>(signature));
            }
        }
        std::vector<jclass> targets;
        int foundMask = 0;
        for (int s = 0; s < 3; ++s) {
            if (slotClass[s]) {
                targets.push_back(slotClass[s]);
                foundMask |= (1 << s);
            }
        }

        const bool haveAll = (foundMask == 0x7);
        bool ok = false;
        if (haveAll) {
            s_injectedCamera.store(false, std::memory_order_release);
            s_injectedTurn.store(false, std::memory_order_release);
            s_injectedInput.store(false, std::memory_order_release);
            ok = lc::SharedJvmtiRetransformClasses(
                targets.data(), static_cast<jint>(targets.size()));
        }
        jvmti->Deallocate(reinterpret_cast<unsigned char*>(classes));

        const bool armed = ok &&
            s_injectedCamera.load(std::memory_order_acquire) &&
            s_injectedTurn.load(std::memory_order_acquire) &&
            s_injectedInput.load(std::memory_order_acquire);
        if (armed) {
            s_hooksArmed.store(true, std::memory_order_release);
            {
                LockGuard lock(s_refMutex);
                s_lastArmFailure.clear();
            }
            Log("Freecam: armed camera, turn, and movement-input hooks.");
            return true;
        }
        const std::string reason = !haveAll ? "Missing camera/entity/input classes"
            : (!s_injectedCamera.load(std::memory_order_acquire) ? "Camera hook rewrite failed"
            : (!s_injectedTurn.load(std::memory_order_acquire) ? "Entity turn hook rewrite failed"
            : "Movement input hook rewrite failed"));
        {
            LockGuard lock(s_refMutex);
            s_lastArmFailure = reason;
        }
        outReason = reason;
        Log("Freecam: arm failed: " + reason);
        return false;
    }

    bool readThirdPersonView(int& outView) override {
        outView = 0;
        if (!env_ || !mc_) return false;
        LockGuard lock(s_stateMutex);
        if (s_generation == Generation::Modern121) {
            EnsureModernIds(env_, mc_, loader_);
            if (!s_modern.optionsField || !s_modern.getCameraTypeMethod) return false;
            jobject opts = env_->GetObjectField(mc_, s_modern.optionsField);
            ClearExc(env_);
            if (!opts) return false;
            jobject mode = env_->CallObjectMethod(opts, s_modern.getCameraTypeMethod);
            ClearExc(env_);
            env_->DeleteLocalRef(opts);
            if (!mode) return false;
            if (!s_modern.enumNameMethod || !s_modern.enumOrdinalMethod) {
                jclass modeCls = env_->GetObjectClass(mode);
                if (modeCls) {
                    if (!s_modern.enumNameMethod) {
                        s_modern.enumNameMethod = env_->GetMethodID(modeCls, "name", "()Ljava/lang/String;");
                        ClearExc(env_);
                    }
                    if (!s_modern.enumOrdinalMethod) {
                        s_modern.enumOrdinalMethod = env_->GetMethodID(modeCls, "ordinal", "()I");
                        ClearExc(env_);
                    }
                    env_->DeleteLocalRef(modeCls);
                }
            }
            bool ok = false;
            if (s_modern.enumNameMethod) {
                jstring jname = static_cast<jstring>(env_->CallObjectMethod(mode, s_modern.enumNameMethod));
                if (!env_->ExceptionCheck() && jname) {
                    const char* utf = env_->GetStringUTFChars(jname, nullptr);
                    if (utf) {
                        if (std::strcmp(utf, "FIRST_PERSON") == 0) { outView = 0; ok = true; }
                        else if (std::strcmp(utf, "THIRD_PERSON_BACK") == 0) { outView = 1; ok = true; }
                        else if (std::strcmp(utf, "THIRD_PERSON_FRONT") == 0) { outView = 2; ok = true; }
                        env_->ReleaseStringUTFChars(jname, utf);
                    }
                    env_->DeleteLocalRef(jname);
                } else {
                    ClearExc(env_);
                }
            }
            if (!ok && s_modern.enumOrdinalMethod) {
                const jint ord = env_->CallIntMethod(mode, s_modern.enumOrdinalMethod);
                if (!env_->ExceptionCheck() && ord >= 0 && ord <= 2) {
                    outView = ord;
                    ok = true;
                } else ClearExc(env_);
            }
            env_->DeleteLocalRef(mode);
            return ok;
        }
        EnsureLegacyIds(env_, mc_, loader_);
        if (!s_legacy.settingsField || !s_legacy.thirdPersonViewField) return false;
        jobject gs = env_->GetObjectField(mc_, s_legacy.settingsField);
        ClearExc(env_);
        if (!gs) return false;
        const jint v = env_->GetIntField(gs, s_legacy.thirdPersonViewField);
        const bool ok = !env_->ExceptionCheck() && v >= 0 && v <= 2;
        ClearExc(env_);
        env_->DeleteLocalRef(gs);
        if (ok) outView = v;
        return ok;
    }

    void onEntered(const lc::freecam::FreecamPose& pose,
                   const lc::freecam::FreecamConfig& cfg) override {
        ResetFrameTimer();
        s_sessionGen.fetch_add(1, std::memory_order_acq_rel);
        s_allowInteractFast.store(cfg.allowInteract, std::memory_order_release);
        s_staySneakingFast.store(pose.staySneaking, std::memory_order_release);
        s_activeFast.store(true, std::memory_order_release);
    }

    void onActiveTick(const lc::freecam::FreecamPose& pose,
                      const lc::freecam::FreecamConfig& cfg) override {
        s_allowInteractFast.store(cfg.allowInteract, std::memory_order_release);
        s_staySneakingFast.store(pose.staySneaking, std::memory_order_release);
    }

    void onExited() override {
        s_activeFast.store(false, std::memory_order_release);
        s_staySneakingFast.store(false, std::memory_order_release);
        s_allowInteractFast.store(false, std::memory_order_release);
        s_pendingRestore.store(true, std::memory_order_release);
    }

    void onReset(bool inWorld) override {
        s_activeFast.store(false, std::memory_order_release);
        s_staySneakingFast.store(false, std::memory_order_release);
        s_allowInteractFast.store(false, std::memory_order_release);
        if (s_hooksArmed.load(std::memory_order_acquire) &&
            !s_shuttingDown.load(std::memory_order_acquire) &&
            inWorld) {
            // Defer option/entity restore to the active game/render thread callback.
            s_pendingRestore.store(true, std::memory_order_release);
        } else {
            s_pendingRestore.store(false, std::memory_order_release);
            if (env_ && mc_) {
                LockGuard lock(s_stateMutex);
                if (s_generation == Generation::Modern121) RestoreModernStaticOptions(env_, mc_);
                else RestoreLegacyState(env_, mc_);
            }
        }
        ResetFrameTimer();
    }

private:
    JNIEnv* env_;
    jobject mc_;
    jobject loader_;
};

} // namespace

void Install(JavaVM* vm, Generation gen, void (*logger)(const std::string&)) {
    s_vm = vm;
    s_generation = gen;
    s_log = logger;
    s_shuttingDown.store(false, std::memory_order_release);
    s_installed.store(vm != nullptr, std::memory_order_release);
}

void Tick(JNIEnv* env, jobject mcInstance, jobject gameClassLoader,
          lc::game::BridgeContext& ctx, lc::game::GameView& view,
          const lc::SharedConfig& cfg) {
    if (!s_installed.load(std::memory_order_acquire) ||
        s_shuttingDown.load(std::memory_order_acquire) || !env || !mcInstance) {
        return;
    }
    {
        LockGuard lock(s_refMutex);
        if (!s_mcGlobal || env->IsSameObject(s_mcGlobal, mcInstance) != JNI_TRUE) {
            if (s_mcGlobal) env->DeleteGlobalRef(s_mcGlobal);
            s_mcGlobal = env->NewGlobalRef(mcInstance);
        }
        if (gameClassLoader &&
            (!s_loaderGlobal || env->IsSameObject(s_loaderGlobal, gameClassLoader) != JNI_TRUE)) {
            if (s_loaderGlobal) env->DeleteGlobalRef(s_loaderGlobal);
            s_loaderGlobal = env->NewGlobalRef(gameClassLoader);
        }
    }
    JvmtiFreecamBackend backend(env, mcInstance, gameClassLoader);
    s_module.tick(ctx, view, backend, cfg);
}

void Reset(JNIEnv* env, lc::game::BridgeContext& ctx,
           bool preserveDisarm, bool inWorld) {
    jobject mc = env ? LocalMcRef(env) : nullptr;
    JvmtiFreecamBackend backend(env, mc, nullptr);
    s_module.reset(ctx, backend, preserveDisarm, inWorld);
    if (mc) env->DeleteLocalRef(mc);
}

void InvalidateMappings(JNIEnv* env) {
    if (!env) {
        LockGuard lock(s_refMutex);
        s_nextArmAttemptMs = 0;
        s_lastArmFailure.clear();
        return;
    }
    jobject mc = LocalMcRef(env);
    {
        LockGuard lock(s_stateMutex);
        if (mc) {
            if (s_generation == Generation::Modern121) RestoreModernStaticOptions(env, mc);
            else RestoreLegacyState(env, mc);
        }
        if (s_generation == Generation::Modern121) s_modern.clearRefs(env);
        else s_legacy.clearRefs(env);
    }
    if (mc) env->DeleteLocalRef(mc);
    {
        LockGuard lock(s_refMutex);
        if (s_mcGlobal) env->DeleteGlobalRef(s_mcGlobal);
        if (s_loaderGlobal) env->DeleteGlobalRef(s_loaderGlobal);
        s_mcGlobal = nullptr;
        s_loaderGlobal = nullptr;
        s_nextArmAttemptMs = 0;
        s_lastArmFailure.clear();
    }
}

bool Shutdown(JNIEnv* env) {
    s_shuttingDown.store(true, std::memory_order_release);
    s_activeFast.store(false, std::memory_order_release);
    s_staySneakingFast.store(false, std::memory_order_release);
    s_allowInteractFast.store(false, std::memory_order_release);
    s_pendingRestore.store(false, std::memory_order_release);

    if (s_hookToken) {
        lc::UnregisterClassFileLoadHook(s_hookToken);
        s_hookToken = 0;
    }

    const bool hasInjectedBytecode =
        s_hooksArmed.load(std::memory_order_acquire) ||
        s_everInjected.load(std::memory_order_acquire) ||
        s_injectedCamera.load(std::memory_order_acquire) ||
        s_injectedTurn.load(std::memory_order_acquire) ||
        s_injectedInput.load(std::memory_order_acquire);
    if (hasInjectedBytecode && !RestoreLoadedTargetsToVanilla()) {
        Log("Freecam: vanilla restoration failed; keeping native bridge loaded for safety");
        return false;
    }
    if (hasInjectedBytecode && !WaitForTargetFramesToDrain(env, kDrainTimeoutMs)) {
        Log("Freecam: obsolete target frame did not drain; keeping native bridge loaded for safety");
        return false;
    }
    if (!WaitForCallbacksToDrain(kDrainTimeoutMs)) {
        Log("Freecam: callback did not drain; keeping native bridge loaded for safety");
        return false;
    }

    bool needsJniCleanup = false;
    {
        LockGuard lock(s_stateMutex);
        needsJniCleanup = s_modern.hasRefs() || s_legacy.hasRefs();
    }
    {
        LockGuard lock(s_refMutex);
        needsJniCleanup = needsJniCleanup || s_mcGlobal != nullptr || s_loaderGlobal != nullptr;
    }
    needsJniCleanup = needsJniCleanup || (s_helperClass != nullptr);
    if (!env && needsJniCleanup) {
        Log("Freecam: JNI cleanup unavailable; keeping native bridge loaded for safety");
        return false;
    }

    jobject mc = env ? LocalMcRef(env) : nullptr;
    {
        LockGuard lock(s_stateMutex);
        if (env && mc) {
            if (s_generation == Generation::Modern121) RestoreModernStaticOptions(env, mc);
            else RestoreLegacyState(env, mc);
        }
        s_modern.clearRefs(env);
        s_legacy.clearRefs(env);
    }
    if (mc) env->DeleteLocalRef(mc);
    {
        LockGuard lock(s_refMutex);
        if (env && s_mcGlobal) env->DeleteGlobalRef(s_mcGlobal);
        if (env && s_loaderGlobal) env->DeleteGlobalRef(s_loaderGlobal);
        s_mcGlobal = nullptr;
        s_loaderGlobal = nullptr;
        s_nextArmAttemptMs = 0;
        s_lastArmFailure.clear();
    }
    if (env && s_helperClass) {
        env->UnregisterNatives(s_helperClass);
        ClearExc(env);
        env->DeleteGlobalRef(s_helperClass);
        s_helperClass = nullptr;
    }
    s_hooksArmed.store(false, std::memory_order_release);
    s_everInjected.store(false, std::memory_order_release);
    s_injectedCamera.store(false, std::memory_order_release);
    s_injectedTurn.store(false, std::memory_order_release);
    s_injectedInput.store(false, std::memory_order_release);
    s_installed.store(false, std::memory_order_release);
    s_vm = nullptr;
    s_log = nullptr;
    return true;
}

bool IsActive() {
    return s_activeFast.load(std::memory_order_acquire);
}

bool IsDisarmed() {
    return s_module.disarmed();
}

bool BlocksInteraction() {
    return s_activeFast.load(std::memory_order_acquire) &&
           !s_allowInteractFast.load(std::memory_order_acquire);
}

bool GetPose(lc::freecam::FreecamPose& out) {
    out = s_module.pose();
    return out.active;
}

} // namespace freecam_jvmti
