#include "render_frame_jvmti.h"

#include "jni_core/calamus_189.h"
#include "jni_core/lookup.h"
#include "nick_hider_jvmti.h"
#include "render_backend.h"
#include "render_frame_injector.h"
#include "render_frame_snapshot.h"
#include "win_sync.h"

#include <windows.h>
#include <GL/gl.h>
#include <jvmti.h>

#include <atomic>
#include <cmath>
#include <cstring>
#include <string>
#include <vector>

namespace lc {
namespace render_frame {
namespace {

const char* const kHelperClassName = "lc/aoko/RenderFrameHook";
const char* const kHelperClassDotted = "lc.aoko.RenderFrameHook";
const DWORD kArmRetryMs = 15000;
const DWORD kDrainTimeoutMs = 2000;

JavaVM* s_vm = nullptr;
void (*s_log)(const std::string&) = nullptr;
Generation s_generation = Generation::Auto;
std::atomic<bool> s_installed{false};
std::atomic<bool> s_shuttingDown{false};
std::atomic<bool> s_hookActive{false};
std::atomic<bool> s_captureAllowed{false};
std::atomic<uint64_t> s_worldId{0};
std::atomic<uint32_t> s_frameCounter{0};
std::atomic<unsigned long long> s_lastFrameMs{0};
std::atomic<long> s_callbacksInFlight{0};
RenderFrameSeqlock s_seqlock;

std::atomic<bool> s_everInjected{false};
std::atomic<bool> s_injected26{false};
std::atomic<bool> s_injected21{false};
std::atomic<bool> s_injectedLegacy{false};
int s_hookToken = 0;
jclass s_helperClass = nullptr;
jobject s_mcGlobal = nullptr;
jobject s_loaderGlobal = nullptr;

Mutex s_armMutex;
bool s_attempted = false;
DWORD s_nextArmAttemptMs = 0;
bool s_loggedArmFailure = false;
bool s_loggedKillSwitch = false;
int s_killSwitch = -1;

// Cached JNI IDs for the render-thread callbacks. Written once on the first
// callback (or arm) while the render thread owns the callback, read-only after.
struct Modern26Ids {
    bool attempted;
    bool resolved;
    jfieldID camPos;
    jfieldID camXRot;
    jfieldID camYRot;
    jfieldID camViewRot;
    jfieldID camProj;
    jfieldID vecX;
    jfieldID vecY;
    jfieldID vecZ;
    jfieldID mat[16];
    bool playerTickAttempted;
    bool tickFieldAttempted;
    jfieldID mcPlayerField;
    jfieldID playerTickCountField;

    Modern26Ids()
        : attempted(false), resolved(false), camPos(nullptr), camXRot(nullptr),
          camYRot(nullptr), camViewRot(nullptr), camProj(nullptr),
          vecX(nullptr), vecY(nullptr), vecZ(nullptr),
          playerTickAttempted(false), tickFieldAttempted(false),
          mcPlayerField(nullptr), playerTickCountField(nullptr) {
        for (int i = 0; i < 16; ++i) mat[i] = nullptr;
    }

    void Reset() {
        attempted = false;
        resolved = false;
        camPos = camXRot = camYRot = camViewRot = camProj = nullptr;
        vecX = vecY = vecZ = nullptr;
        playerTickAttempted = false;
        tickFieldAttempted = false;
        mcPlayerField = nullptr;
        playerTickCountField = nullptr;
        for (int i = 0; i < 16; ++i) mat[i] = nullptr;
    }
};

struct LegacyModernIds {
    bool attempted;
    bool resolved;
    jmethodID tickProgressBool;
    jmethodID tickProgressNoArg;
    jfieldID tickProgressField;
    jfieldID cameraField;
    jfieldID camPos;
    jfieldID camYaw;
    jfieldID camPitch;
    jfieldID vecX;
    jfieldID vecY;
    jfieldID vecZ;
    jmethodID camGetYaw;
    jmethodID camGetPitch;
    jfieldID mat[16];
    jmethodID camViewRotProj;
    jclass matrix4fClass;
    jmethodID matrix4fCtor;
    jclass renderSystemClass;
    jmethodID rsGetProjection;
    jmethodID rsGetModelView;
    jfieldID rsProjectionField;
    jfieldID rsModelViewField;
    jfieldID mcOptionsField;
    jfieldID optionsFovField;
    jmethodID optionGetMethod;
    jfieldID optionValueField;
    jmethodID numberDoubleValue;
    bool playerTickAttempted;
    bool tickFieldAttempted;
    jfieldID mcPlayerField;
    jfieldID playerTickCountField;

    LegacyModernIds()
        : attempted(false), resolved(false), tickProgressBool(nullptr),
          tickProgressNoArg(nullptr), tickProgressField(nullptr),
          cameraField(nullptr), camPos(nullptr), camYaw(nullptr), camPitch(nullptr),
          vecX(nullptr), vecY(nullptr), vecZ(nullptr),
          camGetYaw(nullptr), camGetPitch(nullptr),
          camViewRotProj(nullptr), matrix4fClass(nullptr), matrix4fCtor(nullptr),
          renderSystemClass(nullptr),
          rsGetProjection(nullptr), rsGetModelView(nullptr),
          rsProjectionField(nullptr), rsModelViewField(nullptr),
          mcOptionsField(nullptr), optionsFovField(nullptr),
          optionGetMethod(nullptr), optionValueField(nullptr),
          numberDoubleValue(nullptr),
          playerTickAttempted(false), tickFieldAttempted(false),
          mcPlayerField(nullptr), playerTickCountField(nullptr) {
        for (int i = 0; i < 16; ++i) mat[i] = nullptr;
    }

    void Reset(JNIEnv* env) {
        if (env && renderSystemClass) env->DeleteGlobalRef(renderSystemClass);
        if (env && matrix4fClass) env->DeleteGlobalRef(matrix4fClass);
        attempted = false;
        resolved = false;
        tickProgressBool = tickProgressNoArg = nullptr;
        tickProgressField = nullptr;
        cameraField = nullptr;
        camPos = camYaw = camPitch = nullptr;
        vecX = vecY = vecZ = nullptr;
        camGetYaw = camGetPitch = nullptr;
        camViewRotProj = nullptr;
        matrix4fClass = nullptr;
        matrix4fCtor = nullptr;
        for (int i = 0; i < 16; ++i) mat[i] = nullptr;
        renderSystemClass = nullptr;
        rsGetProjection = rsGetModelView = nullptr;
        rsProjectionField = rsModelViewField = nullptr;
        mcOptionsField = optionsFovField = nullptr;
        optionGetMethod = nullptr;
        optionValueField = nullptr;
        numberDoubleValue = nullptr;
        playerTickAttempted = false;
        tickFieldAttempted = false;
        mcPlayerField = nullptr;
        playerTickCountField = nullptr;
    }
};

struct LegacyIds {
    bool attempted;
    bool resolved;
    bool tickFieldAttempted;
    bool glGetAttempted;
    jfieldID renderManagerField;
    jfieldID thePlayerField;
    jfieldID gameSettingsField;
    jfieldID viewerPosX;
    jfieldID viewerPosY;
    jfieldID viewerPosZ;
    jfieldID rotationYaw;
    jfieldID rotationPitch;
    jfieldID fovSetting;
    jfieldID ticksExistedField;
    jclass glGetClass;
    jmethodID glGetFloatMethod;
    jobject mvByteBuf;
    jobject mvFloatBuf;
    float* mvPtr;
    jobject projByteBuf;
    jobject projFloatBuf;
    float* projPtr;

    LegacyIds()
        : attempted(false), resolved(false), tickFieldAttempted(false),
          glGetAttempted(false), renderManagerField(nullptr),
          thePlayerField(nullptr), gameSettingsField(nullptr),
          viewerPosX(nullptr), viewerPosY(nullptr), viewerPosZ(nullptr),
          rotationYaw(nullptr), rotationPitch(nullptr), fovSetting(nullptr),
          ticksExistedField(nullptr), glGetClass(nullptr), glGetFloatMethod(nullptr),
          mvByteBuf(nullptr), mvFloatBuf(nullptr), mvPtr(nullptr),
          projByteBuf(nullptr), projFloatBuf(nullptr), projPtr(nullptr) {}

    void Reset(JNIEnv* env) {
        if (env) {
            if (glGetClass) env->DeleteGlobalRef(glGetClass);
            if (mvFloatBuf) env->DeleteGlobalRef(mvFloatBuf);
            if (mvByteBuf) env->DeleteGlobalRef(mvByteBuf);
            if (projFloatBuf) env->DeleteGlobalRef(projFloatBuf);
            if (projByteBuf) env->DeleteGlobalRef(projByteBuf);
        }
        attempted = false;
        resolved = false;
        tickFieldAttempted = false;
        glGetAttempted = false;
        renderManagerField = thePlayerField = gameSettingsField = nullptr;
        viewerPosX = viewerPosY = viewerPosZ = nullptr;
        rotationYaw = rotationPitch = fovSetting = nullptr;
        ticksExistedField = nullptr;
        glGetClass = nullptr;
        glGetFloatMethod = nullptr;
        mvByteBuf = mvFloatBuf = nullptr;
        mvPtr = nullptr;
        projByteBuf = projFloatBuf = nullptr;
        projPtr = nullptr;
    }
};

Modern26Ids s_m26;
LegacyModernIds s_lm;
LegacyIds s_legacy;

void Log(const std::string& message) {
    if (s_log) s_log(message);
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

bool RenderHookKillSwitchEnabled() {
    if (s_killSwitch >= 0) return s_killSwitch != 0;
    char buf[16] = {};
    const DWORD n = GetEnvironmentVariableA("AOKO_BRIDGE_NO_RENDER_HOOK", buf, sizeof(buf));
    s_killSwitch = (n == 1 && buf[0] == '1') ? 1 : 0;
    return s_killSwitch != 0;
}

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

bool EmitTransformed(const render_frame_bc::RewriteResult& res,
                     jint* newLen, unsigned char** newData, const char* label) {
    if (!res.ok || !res.changed || res.bytes.empty()) return false;
    unsigned char* mem = nullptr;
    if (!lc::SharedJvmtiAllocate(static_cast<jlong>(res.bytes.size()), &mem) || !mem) {
        Log(std::string("RenderFrame: JVMTI allocate failed for ") + label);
        return false;
    }
    std::memcpy(mem, res.bytes.data(), res.bytes.size());
    *newData = mem;
    *newLen = static_cast<jint>(res.bytes.size());
    return true;
}

// ---------- Target class / method names ----------

std::string InternalNameFromSignature(const char* signature) {
    if (!signature || signature[0] != 'L') return std::string();
    std::string name(signature + 1);
    if (!name.empty() && name[name.size() - 1] == ';') name.resize(name.size() - 1);
    return name;
}

bool IsModernTargetClassName(const char* name) {
    if (!name) return false;
    return std::strcmp(name, "net/minecraft/client/renderer/GameRenderer") == 0 ||
           std::strcmp(name, "net/minecraft/class_757") == 0 ||
           std::strcmp(name, "net/minecraft/client/GameRenderer") == 0;
}

bool IsLegacyTargetClassName(const char* name) {
    if (!name) return false;
    if (std::strcmp(name, "net/minecraft/client/renderer/EntityRenderer") == 0) return true;
    if (std::strcmp(name, "bfk") == 0) return true;
    return calamus189::MatchesClass(name, "net/minecraft/client/renderer/EntityRenderer");
}

bool IsAnyRenderTargetClassName(const char* name) {
    return IsModernTargetClassName(name) || IsLegacyTargetClassName(name);
}

bool IsModernTargetSignature(const char* signature) {
    return IsModernTargetClassName(InternalNameFromSignature(signature).c_str());
}

bool IsAnyRenderTargetSignature(const char* signature) {
    return IsAnyRenderTargetClassName(InternalNameFromSignature(signature).c_str());
}

std::string TypeDescriptorFromClassName(const std::string& typeName) {
    if (typeName == "float") return "F";
    if (typeName == "double") return "D";
    if (typeName == "int") return "I";
    if (typeName == "long") return "J";
    if (typeName == "boolean") return "Z";
    if (typeName == "byte") return "B";
    if (typeName == "short") return "S";
    if (typeName == "char") return "C";
    if (!typeName.empty() && typeName[0] == '[') {
        std::string out = typeName;
        for (size_t i = 0; i < out.size(); ++i) if (out[i] == '.') out[i] = '/';
        return out;
    }
    std::string out = "L";
    for (size_t i = 0; i < typeName.size(); ++i) {
        out.push_back(typeName[i] == '.' ? '/' : typeName[i]);
    }
    out.push_back(';');
    return out;
}

std::string LowerAscii(const std::string& value) {
    std::string out(value);
    for (size_t i = 0; i < out.size(); ++i) {
        if (out[i] >= 'A' && out[i] <= 'Z') out[i] = static_cast<char>(out[i] - 'A' + 'a');
    }
    return out;
}

bool ContainsAscii(const std::string& value, const char* token) {
    return token && *token && value.find(token) != std::string::npos;
}

// Reflection fallback for fields whose runtime names are hashed by Yarn /
// Intermediary. Runs at most once per session inside the first callback.
struct ReflectedField {
    std::string name;
    std::string typeName;
    std::string descriptor;
};

bool ListDeclaredFields(JNIEnv* env, jclass cls, std::vector<ReflectedField>& out) {
    out.clear();
    if (!env || !cls) return false;
    jclass classCls = env->FindClass("java/lang/Class");
    jclass fieldCls = env->FindClass("java/lang/reflect/Field");
    if (!classCls || !fieldCls) {
        ClearExc(env);
        if (classCls) env->DeleteLocalRef(classCls);
        if (fieldCls) env->DeleteLocalRef(fieldCls);
        return false;
    }
    jmethodID getDeclaredFields = env->GetMethodID(
        classCls, "getDeclaredFields", "()[Ljava/lang/reflect/Field;");
    jmethodID getName = env->GetMethodID(classCls, "getName", "()Ljava/lang/String;");
    jmethodID fieldGetName = env->GetMethodID(
        fieldCls, "getName", "()Ljava/lang/String;");
    jmethodID getType = env->GetMethodID(fieldCls, "getType", "()Ljava/lang/Class;");
    if (!getDeclaredFields || !getName || !fieldGetName || !getType || env->ExceptionCheck()) {
        ClearExc(env);
        env->DeleteLocalRef(classCls);
        env->DeleteLocalRef(fieldCls);
        return false;
    }
    jobjectArray fields = static_cast<jobjectArray>(
        env->CallObjectMethod(cls, getDeclaredFields));
    if (env->ExceptionCheck() || !fields) {
        ClearExc(env);
        env->DeleteLocalRef(classCls);
        env->DeleteLocalRef(fieldCls);
        return false;
    }
    const jsize count = env->GetArrayLength(fields);
    for (jsize i = 0; i < count; ++i) {
        jobject field = env->GetObjectArrayElement(fields, i);
        if (!field || env->ExceptionCheck()) {
            ClearExc(env);
            if (field) env->DeleteLocalRef(field);
            continue;
        }
        std::string name;
        jstring jname = static_cast<jstring>(env->CallObjectMethod(field, fieldGetName));
        if (!env->ExceptionCheck() && jname) {
            const char* utf = env->GetStringUTFChars(jname, nullptr);
            if (utf) { name = utf; env->ReleaseStringUTFChars(jname, utf); }
            env->DeleteLocalRef(jname);
        } else {
            ClearExc(env);
        }
        std::string typeName;
        jclass typeCls = static_cast<jclass>(env->CallObjectMethod(field, getType));
        if (!env->ExceptionCheck() && typeCls) {
            jstring jtype = static_cast<jstring>(env->CallObjectMethod(typeCls, getName));
            if (!env->ExceptionCheck() && jtype) {
                const char* utf = env->GetStringUTFChars(jtype, nullptr);
                if (utf) { typeName = utf; env->ReleaseStringUTFChars(jtype, utf); }
                env->DeleteLocalRef(jtype);
            } else {
                ClearExc(env);
            }
            env->DeleteLocalRef(typeCls);
        } else {
            ClearExc(env);
            if (typeCls) env->DeleteLocalRef(typeCls);
        }
        env->DeleteLocalRef(field);
        if (!name.empty() && !typeName.empty()) {
            ReflectedField rf;
            rf.name = name;
            rf.typeName = typeName;
            rf.descriptor = TypeDescriptorFromClassName(typeName);
            out.push_back(rf);
        }
    }
    env->DeleteLocalRef(fields);
    env->DeleteLocalRef(classCls);
    env->DeleteLocalRef(fieldCls);
    ClearExc(env);
    return !out.empty();
}

jfieldID EnsureFieldReflectiveOrCandidate(JNIEnv* env, jclass cls, jfieldID* cache,
                                         const char* const* names,
                                         const char* const* sigs,
                                         const char* typeToken) {
    if (!cache) return nullptr;
    if (*cache) return *cache;
    if (!env || !cls) return nullptr;
    for (int ni = 0; names && names[ni]; ++ni) {
        for (int si = 0; sigs && sigs[si]; ++si) {
            jfieldID id = lc::FieldID(env, cls, names[ni], sigs[si]);
            if (id) { *cache = id; return *cache; }
        }
    }
    if (*cache) return *cache;
    std::vector<ReflectedField> fields;
    if (ListDeclaredFields(env, cls, fields)) {
        if (typeToken && *typeToken) {
            for (size_t i = 0; i < fields.size(); ++i) {
                if (fields[i].typeName.find(typeToken) == std::string::npos) continue;
                jfieldID id = env->GetFieldID(cls, fields[i].name.c_str(),
                                              fields[i].descriptor.c_str());
                if (id && !env->ExceptionCheck()) {
                    *cache = id;
                    return *cache;
                }
                ClearExc(env);
            }
        }
        // Notch/obfuscated runtime fields carry the right candidate name but a
        // different runtime type descriptor; resolve with the declared type.
        for (int ni = 0; names && names[ni]; ++ni) {
            for (size_t i = 0; i < fields.size(); ++i) {
                if (fields[i].name != names[ni]) continue;
                jfieldID id = env->GetFieldID(cls, fields[i].name.c_str(),
                                              fields[i].descriptor.c_str());
                if (id && !env->ExceptionCheck()) {
                    *cache = id;
                    return *cache;
                }
                ClearExc(env);
            }
        }
    }
    ClearExc(env);
    return nullptr;
}

// ---------- Helper class & callbacks ----------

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

jclass FindOrDefineHelper(JNIEnv* env, jobject gameClassLoader) {
    if (!env) return nullptr;
    const std::vector<unsigned char> bytes =
        render_frame_bc::BuildRenderFrameHookClass(kHelperClassName);
    jclass helper = env->DefineClass(
        kHelperClassName, gameClassLoader,
        reinterpret_cast<const jbyte*>(bytes.data()), static_cast<jsize>(bytes.size()));
    if (!env->ExceptionCheck() && helper) return helper;

    const std::string defineError = DescribePendingException(env);
    if (!gameClassLoader) {
        Log(std::string("RenderFrame: helper definition failed: ") + defineError);
        return nullptr;
    }
    jclass loaderClass = env->FindClass("java/lang/ClassLoader");
    if (!loaderClass || env->ExceptionCheck()) {
        ClearExc(env);
        Log(std::string("RenderFrame: helper definition failed: ") + defineError);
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
        Log(std::string("RenderFrame: helper definition/load failed; define=") +
            defineError + "; load=" + loadError);
        return nullptr;
    }
    return helper;
}

// ---------- Modern 26.x callback ----------

bool ReadMatrix4fFields(JNIEnv* env, jobject matrix, const jfieldID ids[16], float out[16]) {
    if (!env || !matrix) return false;
    for (int i = 0; i < 16; ++i) {
        if (!ids[i]) return false;
        out[i] = env->GetFloatField(matrix, ids[i]);
    }
    if (env->ExceptionCheck()) {
        ClearExc(env);
        return false;
    }
    return true;
}

float FovFromProjection(const float m[16]) {
    // Column-major projection: m[5] = f = 1 / tan(fov / 2).
    if (std::isfinite(m[5]) && m[5] > 0.01f) {
        const float fov = 2.0f * std::atan(1.0f / m[5]) *
                          (180.0f / 3.14159265358979323846f);
        if (std::isfinite(fov) && fov > 1.0f && fov < 179.0f) return fov;
    }
    return 70.0f;
}

bool ResolveModern26Ids(JNIEnv* env, jobject cam, jobject proj) {
    Modern26Ids& ids = s_m26;
    if (ids.resolved) return true;
    if (ids.attempted) return false;
    ids.attempted = true;
    if (!env || !cam || !proj) return false;

    jclass camCls = env->GetObjectClass(cam);
    if (!camCls) { ClearExc(env); return false; }

    const char* posNames[] = { "pos", "position", "field_53022", "field_53023", nullptr };
    const char* posSigs[] = {
        "Lnet/minecraft/world/phys/Vec3;",
        "Lnet/minecraft/class_243;",
        "Lnet/minecraft/util/math/Vec3d;",
        nullptr
    };
    EnsureFieldReflectiveOrCandidate(env, camCls, &ids.camPos, posNames, posSigs, "Vec3");
    if (!ids.camPos) {
        EnsureFieldReflectiveOrCandidate(env, camCls, &ids.camPos, posNames, posSigs, "class_243");
    }

    const char* xRotNames[] = { "xRot", "pitch", "xRotation", "field_18717", nullptr };
    const char* yRotNames[] = { "yRot", "yaw", "yRotation", "field_18718", nullptr };
    const char* rotSigs[] = { "F", nullptr };
    EnsureFieldReflectiveOrCandidate(env, camCls, &ids.camXRot, xRotNames, rotSigs, nullptr);
    EnsureFieldReflectiveOrCandidate(env, camCls, &ids.camYRot, yRotNames, rotSigs, nullptr);

    const char* viewNames[] = {
        "viewRotationMatrix", "viewRotation", "rotationMatrix", "field_53032", nullptr
    };
    const char* projNames[] = {
        "projectionMatrix", "projection", "field_53033", nullptr
    };
    const char* matrixSigs[] = { "Lorg/joml/Matrix4f;", nullptr };
    EnsureFieldReflectiveOrCandidate(env, camCls, &ids.camViewRot, viewNames, matrixSigs, nullptr);
    EnsureFieldReflectiveOrCandidate(env, camCls, &ids.camProj, projNames, matrixSigs, nullptr);

    if (!ids.camPos || !ids.camXRot || !ids.camYRot || !ids.camViewRot || !ids.camProj) {
        std::vector<ReflectedField> fields;
        if (ListDeclaredFields(env, camCls, fields)) {
            int matrixCount = 0;
            jfieldID matrixIds[4] = { nullptr, nullptr, nullptr, nullptr };
            std::string matrixNames[4];
            for (size_t i = 0; i < fields.size(); ++i) {
                const std::string lower = LowerAscii(fields[i].name);
                if (!ids.camPos &&
                    (fields[i].typeName.find("Vec3") != std::string::npos ||
                     fields[i].typeName.find("class_243") != std::string::npos)) {
                    jfieldID id = env->GetFieldID(camCls, fields[i].name.c_str(),
                                                  fields[i].descriptor.c_str());
                    if (id && !env->ExceptionCheck()) ids.camPos = id;
                    ClearExc(env);
                } else if (!ids.camXRot && fields[i].descriptor == "F" &&
                           (ContainsAscii(lower, "xrot") || ContainsAscii(lower, "pitch"))) {
                    jfieldID id = env->GetFieldID(camCls, fields[i].name.c_str(), "F");
                    if (id && !env->ExceptionCheck()) ids.camXRot = id;
                    ClearExc(env);
                } else if (!ids.camYRot && fields[i].descriptor == "F" &&
                           (ContainsAscii(lower, "yrot") || ContainsAscii(lower, "yaw"))) {
                    jfieldID id = env->GetFieldID(camCls, fields[i].name.c_str(), "F");
                    if (id && !env->ExceptionCheck()) ids.camYRot = id;
                    ClearExc(env);
                } else if (fields[i].descriptor == "Lorg/joml/Matrix4f;" && matrixCount < 4) {
                    jfieldID id = env->GetFieldID(camCls, fields[i].name.c_str(),
                                                  "Lorg/joml/Matrix4f;");
                    if (id && !env->ExceptionCheck()) {
                        matrixIds[matrixCount] = id;
                        matrixNames[matrixCount] = lower;
                        ++matrixCount;
                    }
                    ClearExc(env);
                }
            }
            for (int i = 0; i < matrixCount; ++i) {
                if (!ids.camViewRot &&
                    (ContainsAscii(matrixNames[i], "view") || ContainsAscii(matrixNames[i], "rot"))) {
                    ids.camViewRot = matrixIds[i];
                }
                if (!ids.camProj && ContainsAscii(matrixNames[i], "proj")) {
                    ids.camProj = matrixIds[i];
                }
            }
            // CameraRenderState declares projectionMatrix before
            // viewRotationMatrix; use that order only when the runtime field
            // names carry no descriptive token (hashed intermediary names).
            if (!ids.camProj && !ids.camViewRot && matrixCount == 2) {
                ids.camProj = matrixIds[0];
                ids.camViewRot = matrixIds[1];
            }
        }
    }

    if (ids.camPos) {
        jobject posObj = env->GetObjectField(cam, ids.camPos);
        if (!env->ExceptionCheck() && posObj) {
            jclass vecCls = env->GetObjectClass(posObj);
            if (vecCls) {
                const char* vecXNames[] = { "x", "field_1352", "f_82479_", "xCoord", nullptr };
                const char* vecYNames[] = { "y", "field_1351", "f_82480_", "yCoord", nullptr };
                const char* vecZNames[] = { "z", "field_1350", "field_1353", "f_82481_", "zCoord", nullptr };
                const char* vecSigs[] = { "D", nullptr };
                EnsureFieldReflectiveOrCandidate(env, vecCls, &ids.vecX, vecXNames, vecSigs, nullptr);
                EnsureFieldReflectiveOrCandidate(env, vecCls, &ids.vecY, vecYNames, vecSigs, nullptr);
                EnsureFieldReflectiveOrCandidate(env, vecCls, &ids.vecZ, vecZNames, vecSigs, nullptr);
                if (!ids.vecX || !ids.vecY || !ids.vecZ) {
                    std::vector<ReflectedField> fields;
                    if (ListDeclaredFields(env, vecCls, fields)) {
                        std::vector<jfieldID> doubles;
                        for (size_t i = 0; i < fields.size(); ++i) {
                            if (fields[i].descriptor != "D") continue;
                            jfieldID id = env->GetFieldID(vecCls, fields[i].name.c_str(), "D");
                            if (id && !env->ExceptionCheck()) doubles.push_back(id);
                            ClearExc(env);
                        }
                        if (doubles.size() >= 3) {
                            if (!ids.vecX) ids.vecX = doubles[0];
                            if (!ids.vecY) ids.vecY = doubles[1];
                            if (!ids.vecZ) ids.vecZ = doubles[2];
                        }
                    }
                }
                env->DeleteLocalRef(vecCls);
            }
            env->DeleteLocalRef(posObj);
        }
        ClearExc(env);
    }

    jclass matCls = env->GetObjectClass(proj);
    if (matCls) {
        for (int i = 0; i < 16; ++i) {
            char name[4] = { 'm', static_cast<char>('0' + (i / 4)),
                             static_cast<char>('0' + (i % 4)), '\0' };
            ids.mat[i] = env->GetFieldID(matCls, name, "F");
            if (env->ExceptionCheck() || !ids.mat[i]) {
                ClearExc(env);
                ids.mat[i] = nullptr;
                break;
            }
        }
        env->DeleteLocalRef(matCls);
    }
    ClearExc(env);
    env->DeleteLocalRef(camCls);

    bool matOk = true;
    for (int i = 0; i < 16; ++i) if (!ids.mat[i]) matOk = false;
    // xRot/yRot are only needed for stepped angle fallback and metadata; a
    // valid matrix path still publishes if hashed runtime names hide them.
    ids.resolved = ids.camPos && ids.camViewRot && ids.camProj &&
                   ids.vecX && ids.vecY && ids.vecZ && matOk;
    if (!ids.resolved) {
        Log("RenderFrame: modern26 JNI mapping incomplete (camPos=" +
            std::string(ids.camPos ? "1" : "0") + " xRot=" +
            std::string(ids.camXRot ? "1" : "0") + " yRot=" +
            std::string(ids.camYRot ? "1" : "0") + " view=" +
            std::string(ids.camViewRot ? "1" : "0") + " proj=" +
            std::string(ids.camProj ? "1" : "0") + " vec=" +
            std::string((ids.vecX && ids.vecY && ids.vecZ) ? "1" : "0") + " mat=" +
            std::string(matOk ? "1" : "0") + ")");
    } else if (!ids.camXRot || !ids.camYRot) {
        Log("RenderFrame: modern26 rotation fields unavailable; matrix path active");
    }
    return ids.resolved;
}

bool ReadLocalPlayerTick(JNIEnv* env, bool* attempted, bool* tickAttempted,
                         jfieldID* mcPlayerField, jfieldID* tickField,
                         int32_t& outTick) {
    outTick = 0;
    if (!env || !s_mcGlobal || !attempted || !tickAttempted || !mcPlayerField || !tickField) {
        return false;
    }
    if (!*mcPlayerField && !*attempted) {
        *attempted = true;
        jclass mcCls = env->GetObjectClass(s_mcGlobal);
        if (mcCls) {
            const char* playerNames[] = { "field_1724", "player", "f_91074_", nullptr };
            const char* playerSigs[] = {
                "Lnet/minecraft/client/player/LocalPlayer;",
                "Lnet/minecraft/client/network/ClientPlayerEntity;",
                "Lnet/minecraft/class_746;",
                nullptr
            };
            EnsureFieldReflectiveOrCandidate(env, mcCls, mcPlayerField,
                                             playerNames, playerSigs, nullptr);
            env->DeleteLocalRef(mcCls);
        }
        ClearExc(env);
    }
    if (!*mcPlayerField) return false;
    jobject player = env->GetObjectField(s_mcGlobal, *mcPlayerField);
    if (env->ExceptionCheck() || !player) {
        ClearExc(env);
        if (player) env->DeleteLocalRef(player);
        return false;
    }
    if (!*tickField && !*tickAttempted) {
        *tickAttempted = true;
        jclass playerCls = env->GetObjectClass(player);
        if (playerCls) {
            lc::EnsureFieldID(env, playerCls, tickField,
                              { "field_6012", "f_19797_", "tickCount", "age" }, "I");
            env->DeleteLocalRef(playerCls);
        }
        ClearExc(env);
    }
    bool ok = false;
    if (*tickField) {
        const jint tick = env->GetIntField(player, *tickField);
        if (!env->ExceptionCheck()) {
            outTick = static_cast<int32_t>(tick);
            ok = true;
        } else {
            ClearExc(env);
        }
    }
    env->DeleteLocalRef(player);
    return ok;
}

void PublishHookSnapshot(RenderFrameSnapshot& snapshot, RenderFrameSource source,
                         bool matrixValid, uint64_t worldId,
                         bool hasTickId = false) {
    snapshot.worldId = worldId;
    snapshot.flags = MakeFrameFlags(source, matrixValid, hasTickId);
    snapshot.frameId = s_frameCounter.fetch_add(1, std::memory_order_acq_rel) + 1u;
    if (s_seqlock.write(snapshot)) {
        s_lastFrameMs.store(static_cast<unsigned long long>(GetTickCount64()),
                            std::memory_order_release);
    }
}

bool ReadCaptureWorld(uint64_t& worldId) {
    if (!s_captureAllowed.load(std::memory_order_acquire)) return false;
    const uint64_t value = s_worldId.load(std::memory_order_acquire);
    if (!value) return false;
    worldId = value;
    return true;
}

void JNICALL NativeOnRenderLevel(JNIEnv* env, jclass, jobject cam, jobject proj,
                                 jfloat partialTicks) {
    CallbackLease lease;
    if (!lease.Active()) return;
    if (!s_hookActive.load(std::memory_order_acquire)) return;
    if (!env || !cam || !proj) return;
    uint64_t worldId = 0;
    if (!ReadCaptureWorld(worldId)) return;
    if (!ResolveModern26Ids(env, cam, proj)) return;

    const Modern26Ids& ids = s_m26;
    jobject posObj = env->GetObjectField(cam, ids.camPos);
    if (!posObj || env->ExceptionCheck()) {
        ClearExc(env);
        if (posObj) env->DeleteLocalRef(posObj);
        return;
    }
    const double camX = env->GetDoubleField(posObj, ids.vecX);
    const double camY = env->GetDoubleField(posObj, ids.vecY);
    const double camZ = env->GetDoubleField(posObj, ids.vecZ);
    env->DeleteLocalRef(posObj);
    const float yaw = ids.camYRot ? env->GetFloatField(cam, ids.camYRot) : 0.0f;
    const float pitch = ids.camXRot ? env->GetFloatField(cam, ids.camXRot) : 0.0f;
    jobject viewRotObj = env->GetObjectField(cam, ids.camViewRot);
    jobject camProjObj = env->GetObjectField(cam, ids.camProj);
    if (!viewRotObj || !camProjObj || env->ExceptionCheck()) {
        ClearExc(env);
        if (viewRotObj) env->DeleteLocalRef(viewRotObj);
        if (camProjObj) env->DeleteLocalRef(camProjObj);
        return;
    }
    float viewRot[16];
    float camProj[16];
    float finalProj[16];
    const bool viewOk = ReadMatrix4fFields(env, viewRotObj, ids.mat, viewRot);
    const bool camProjOk = ReadMatrix4fFields(env, camProjObj, ids.mat, camProj);
    const bool finalProjOk = ReadMatrix4fFields(env, proj, ids.mat, finalProj);
    env->DeleteLocalRef(viewRotObj);
    env->DeleteLocalRef(camProjObj);
    if (!viewOk || !finalProjOk) return;

    RenderFrameSnapshot snapshot;
    std::memset(&snapshot, 0, sizeof(snapshot));
    MultiplyMat4(finalProj, viewRot, snapshot.viewProj);
    snapshot.camX = camX;
    snapshot.camY = camY;
    snapshot.camZ = camZ;
    snapshot.partialTicks = ClampPartialTicks(partialTicks);
    snapshot.yaw = yaw;
    snapshot.pitch = pitch;
    snapshot.fov = camProjOk ? FovFromProjection(camProj) : FovFromProjection(finalProj);
    int32_t tickId = 0;
    const bool hasTickId = ReadLocalPlayerTick(env, &s_m26.playerTickAttempted,
                                               &s_m26.tickFieldAttempted,
                                               &s_m26.mcPlayerField,
                                               &s_m26.playerTickCountField,
                                               tickId);
    snapshot.tickId = tickId;
    const bool matrixOk = IsValidWorldMatrix(snapshot.viewProj);
    PublishHookSnapshot(snapshot, Modern26Hook, matrixOk, worldId, hasTickId);
}

// ---------- Legacy-modern (pre-26 1.21.x) callback ----------

bool ResolveLegacyModernIds(JNIEnv* env, jobject gameRenderer, jobject deltaTracker) {
    LegacyModernIds& ids = s_lm;
    if (ids.resolved) return true;
    if (ids.attempted) return false;
    ids.attempted = true;
    if (!env || !gameRenderer || !deltaTracker) return false;

    jclass deltaCls = env->GetObjectClass(deltaTracker);
    if (deltaCls) {
        lc::EnsureMethodID(env, deltaCls, &ids.tickProgressBool,
            { "getGameTimeDeltaPartialTick", "getTickProgress", "method_60637",
              "getRealtimeDeltaPartialTick", "m_338527_" }, "(Z)F");
        if (!ids.tickProgressBool) {
            lc::EnsureMethodID(env, deltaCls, &ids.tickProgressNoArg,
                { "getTickDelta", "getTickProgress", "getGameTimeDeltaPartialTick",
                  "getRealtimeDeltaTicks", "method_60636", "method_60637", "m_339005_" },
                "()F");
        }
        if (!ids.tickProgressBool && !ids.tickProgressNoArg) {
            lc::EnsureFieldID(env, deltaCls, &ids.tickProgressField,
                { "tickProgress", "field_51959", "f_337227_", "partialTicks",
                  "renderPartialTicks", "field_74281_c", "elapsedPartialTicks" }, "F");
        }
        env->DeleteLocalRef(deltaCls);
    }
    ClearExc(env);

    jclass grCls = env->GetObjectClass(gameRenderer);
    if (grCls) {
        const char* cameraNames[] = { "mainCamera", "camera", "field_18765", "f_109099_", nullptr };
        const char* cameraSigs[] = {
            "Lnet/minecraft/client/Camera;",
            "Lnet/minecraft/client/render/Camera;",
            "Lnet/minecraft/client/renderer/Camera;",
            "Lnet/minecraft/class_4184;",
            nullptr
        };
        EnsureFieldReflectiveOrCandidate(env, grCls, &ids.cameraField,
                                         cameraNames, cameraSigs, nullptr);
        if (ids.cameraField) {
            jobject cam = env->GetObjectField(gameRenderer, ids.cameraField);
            if (!env->ExceptionCheck() && cam) {
                jclass camCls = env->GetObjectClass(cam);
                if (camCls) {
                    const char* posNames[] = { "pos", "position", "field_18712", nullptr };
                    const char* posSigs[] = {
                        "Lnet/minecraft/class_243;",
                        "Lnet/minecraft/world/phys/Vec3;",
                        "Lnet/minecraft/util/math/Vec3d;",
                        nullptr
                    };
                    EnsureFieldReflectiveOrCandidate(env, camCls, &ids.camPos,
                                                     posNames, posSigs, "Vec3");
                    if (!ids.camPos) {
                        EnsureFieldReflectiveOrCandidate(env, camCls, &ids.camPos,
                                                         posNames, posSigs, "class_243");
                    }
                    const char* yawNames[] = { "yaw", "yRot", "field_18718", "f_90571_", nullptr };
                    const char* pitchNames[] = { "pitch", "xRot", "field_18717", "f_90572_", nullptr };
                    const char* fSigs[] = { "F", nullptr };
                    EnsureFieldReflectiveOrCandidate(env, camCls, &ids.camYaw,
                                                     yawNames, fSigs, nullptr);
                    EnsureFieldReflectiveOrCandidate(env, camCls, &ids.camPitch,
                                                     pitchNames, fSigs, nullptr);
                    lc::EnsureMethodID(env, camCls, &ids.camGetYaw,
                        { "getYaw", "yRot", "method_19330" }, "()F");
                    lc::EnsureMethodID(env, camCls, &ids.camGetPitch,
                        { "getPitch", "xRot", "method_19329" }, "()F");
                    lc::EnsureMethodID(env, camCls, &ids.camViewRotProj,
                        { "getViewRotationProjectionMatrix" },
                        "(Lorg/joml/Matrix4f;)Lorg/joml/Matrix4f;");
                    if (ids.camPos) {
                        jobject posObj = env->GetObjectField(cam, ids.camPos);
                        if (!env->ExceptionCheck() && posObj) {
                            jclass vecCls = env->GetObjectClass(posObj);
                            if (vecCls) {
                                const char* xNames[] = { "x", "field_1352", "f_82479_", "xCoord", nullptr };
                                const char* yNames[] = { "y", "field_1351", "f_82480_", "yCoord", nullptr };
                                const char* zNames[] = { "z", "field_1350", "field_1353", "f_82481_", "zCoord", nullptr };
                                const char* dSigs[] = { "D", nullptr };
                                EnsureFieldReflectiveOrCandidate(env, vecCls, &ids.vecX, xNames, dSigs, nullptr);
                                EnsureFieldReflectiveOrCandidate(env, vecCls, &ids.vecY, yNames, dSigs, nullptr);
                                EnsureFieldReflectiveOrCandidate(env, vecCls, &ids.vecZ, zNames, dSigs, nullptr);
                                env->DeleteLocalRef(vecCls);
                            }
                            env->DeleteLocalRef(posObj);
                        }
                        ClearExc(env);
                    }
                    env->DeleteLocalRef(camCls);
                }
                env->DeleteLocalRef(cam);
            }
            ClearExc(env);
        }
        env->DeleteLocalRef(grCls);
    }
    ClearExc(env);

    // RenderSystem projection/modelview matrices.
    jclass rsCls = LoadGameClass(env, s_loaderGlobal,
                                 "com.mojang.blaze3d.systems.RenderSystem",
                                 "com/mojang/blaze3d/systems/RenderSystem");
    if (rsCls) {
        lc::EnsureStaticMethodID(env, rsCls, &ids.rsGetProjection,
            { "getProjectionMatrix", "getProjectionMatrixCopy" },
            "()Lorg/joml/Matrix4f;");
        if (!ids.rsGetProjection) {
            lc::EnsureStaticFieldID(env, rsCls, &ids.rsProjectionField,
                { "projectionMatrix" }, "Lorg/joml/Matrix4f;");
        }
        lc::EnsureStaticMethodID(env, rsCls, &ids.rsGetModelView,
            { "getModelViewMatrix", "getModelViewMatrixCopy" },
            "()Lorg/joml/Matrix4f;");
        if (!ids.rsGetModelView) {
            lc::EnsureStaticFieldID(env, rsCls, &ids.rsModelViewField,
                { "modelViewMatrix" }, "Lorg/joml/Matrix4f;");
        }
        if (ids.rsGetProjection || ids.rsProjectionField ||
            ids.rsGetModelView || ids.rsModelViewField) {
            ids.renderSystemClass = static_cast<jclass>(env->NewGlobalRef(rsCls));
        }
        env->DeleteLocalRef(rsCls);
    }
    ClearExc(env);

    jclass matCls = LoadGameClass(env, s_loaderGlobal, "org.joml.Matrix4f", "org/joml/Matrix4f");
    if (matCls) {
        ids.matrix4fCtor = env->GetMethodID(matCls, "<init>", "()V");
        if (env->ExceptionCheck() || !ids.matrix4fCtor) {
            ClearExc(env);
            ids.matrix4fCtor = nullptr;
        } else {
            ids.matrix4fClass = static_cast<jclass>(env->NewGlobalRef(matCls));
        }
        for (int i = 0; i < 16; ++i) {
            char name[4] = { 'm', static_cast<char>('0' + (i / 4)),
                             static_cast<char>('0' + (i % 4)), '\0' };
            ids.mat[i] = env->GetFieldID(matCls, name, "F");
            if (env->ExceptionCheck() || !ids.mat[i]) {
                ClearExc(env);
                ids.mat[i] = nullptr;
                break;
            }
        }
        env->DeleteLocalRef(matCls);
    }
    ClearExc(env);

    // Optional FOV from Minecraft.options.fov (OptionInstance/SimpleOption).
    if (s_mcGlobal) {
        jclass mcCls = env->GetObjectClass(s_mcGlobal);
        if (mcCls) {
            const char* optNames[] = { "options", "field_1690", "f_91066_", nullptr };
            const char* optSigs[] = {
                "Lnet/minecraft/client/Options;",
                "Lnet/minecraft/client/option/GameOptions;",
                "Lnet/minecraft/class_315;",
                nullptr
            };
            EnsureFieldReflectiveOrCandidate(env, mcCls, &ids.mcOptionsField,
                                             optNames, optSigs, nullptr);
            env->DeleteLocalRef(mcCls);
        }
        ClearExc(env);
        if (ids.mcOptionsField) {
            jobject options = env->GetObjectField(s_mcGlobal, ids.mcOptionsField);
            if (!env->ExceptionCheck() && options) {
                jclass optionsCls = env->GetObjectClass(options);
                if (optionsCls) {
                    const char* fovNames[] = { "fov", "field_1903", nullptr };
                    const char* fovSigs[] = {
                        "Lnet/minecraft/client/OptionInstance;",
                        "Lnet/minecraft/client/option/SimpleOption;",
                        "Lnet/minecraft/class_7172;",
                        nullptr
                    };
                    EnsureFieldReflectiveOrCandidate(env, optionsCls, &ids.optionsFovField,
                                                     fovNames, fovSigs, nullptr);
                    if (ids.optionsFovField) {
                        jobject fovOpt = env->GetObjectField(options, ids.optionsFovField);
                        if (!env->ExceptionCheck() && fovOpt) {
                            jclass optCls = env->GetObjectClass(fovOpt);
                            if (optCls) {
                                lc::EnsureMethodID(env, optCls, &ids.optionGetMethod,
                                    { "get", "method_41753" }, "()Ljava/lang/Object;");
                                if (!ids.optionGetMethod) {
                                    lc::EnsureFieldID(env, optCls, &ids.optionValueField,
                                        { "value", "field_37868", "f_231481_" }, "Ljava/lang/Object;");
                                }
                                env->DeleteLocalRef(optCls);
                            }
                            env->DeleteLocalRef(fovOpt);
                        }
                        ClearExc(env);
                    }
                    env->DeleteLocalRef(optionsCls);
                }
                env->DeleteLocalRef(options);
            }
            ClearExc(env);
        }
        jclass numberCls = env->FindClass("java/lang/Number");
        if (numberCls) {
            ids.numberDoubleValue = env->GetMethodID(numberCls, "doubleValue", "()D");
            ClearExc(env);
            env->DeleteLocalRef(numberCls);
        }
        ClearExc(env);
    }

    bool matOk = true;
    for (int i = 0; i < 16; ++i) if (!ids.mat[i]) matOk = false;
    const bool tickOk = ids.tickProgressBool || ids.tickProgressNoArg || ids.tickProgressField;
    ids.resolved = tickOk && ids.cameraField && ids.camPos && ids.vecX && ids.vecY &&
                   ids.vecZ && (ids.camYaw || ids.camGetYaw) && (ids.camPitch || ids.camGetPitch) &&
                   matOk;
    Log("RenderFrame: legacy-modern JNI mapping tick=" + std::string(tickOk ? "1" : "0") +
        " cam=" + std::string(ids.cameraField ? "1" : "0") +
        " pos=" + std::string((ids.camPos && ids.vecX && ids.vecY && ids.vecZ) ? "1" : "0") +
        " yaw=" + std::string((ids.camYaw || ids.camGetYaw) ? "1" : "0") +
        " pitch=" + std::string((ids.camPitch || ids.camGetPitch) ? "1" : "0") +
        " rsProj=" + std::string((ids.rsGetProjection || ids.rsProjectionField) ? "1" : "0") +
        " rsView=" + std::string((ids.rsGetModelView || ids.rsModelViewField) ? "1" : "0") +
        " camVrp=" + std::string((ids.camViewRotProj && ids.matrix4fClass && ids.matrix4fCtor) ? "1" : "0") +
        " mat=" + std::string(matOk ? "1" : "0"));
    return ids.resolved;
}

float ReadDeltaPartialTicks(JNIEnv* env, jobject deltaTracker, const LegacyModernIds& ids) {
    if (!env || !deltaTracker) return 0.0f;
    float value = 0.0f;
    bool got = false;
    if (ids.tickProgressBool) {
        const jfloat v = env->CallFloatMethod(deltaTracker, ids.tickProgressBool, JNI_FALSE);
        if (env->ExceptionCheck()) {
            ClearExc(env);
        } else if (std::isfinite(v)) {
            value = v;
            got = true;
        }
    } else if (ids.tickProgressNoArg) {
        const jfloat v = env->CallFloatMethod(deltaTracker, ids.tickProgressNoArg);
        if (env->ExceptionCheck()) {
            ClearExc(env);
        } else if (std::isfinite(v)) {
            value = v;
            got = true;
        }
    } else if (ids.tickProgressField) {
        const jfloat v = env->GetFloatField(deltaTracker, ids.tickProgressField);
        if (env->ExceptionCheck()) {
            ClearExc(env);
        } else if (std::isfinite(v)) {
            value = v;
            got = true;
        }
    }
    return got ? ClampPartialTicks(value) : 0.0f;
}

bool ReadOptionFov(JNIEnv* env, const LegacyModernIds& ids, float& outFov) {
    outFov = 70.0f;
    if (!env || !s_mcGlobal || !ids.mcOptionsField || !ids.optionsFovField ||
        !ids.numberDoubleValue || (!ids.optionGetMethod && !ids.optionValueField)) {
        return false;
    }
    jobject options = env->GetObjectField(s_mcGlobal, ids.mcOptionsField);
    if (env->ExceptionCheck() || !options) {
        ClearExc(env);
        if (options) env->DeleteLocalRef(options);
        return false;
    }
    jobject fovOpt = env->GetObjectField(options, ids.optionsFovField);
    env->DeleteLocalRef(options);
    if (env->ExceptionCheck() || !fovOpt) {
        ClearExc(env);
        if (fovOpt) env->DeleteLocalRef(fovOpt);
        return false;
    }
    jobject number = ids.optionGetMethod
        ? env->CallObjectMethod(fovOpt, ids.optionGetMethod)
        : env->GetObjectField(fovOpt, ids.optionValueField);
    env->DeleteLocalRef(fovOpt);
    if (env->ExceptionCheck() || !number) {
        ClearExc(env);
        if (number) env->DeleteLocalRef(number);
        return false;
    }
    const jdouble v = env->CallDoubleMethod(number, ids.numberDoubleValue);
    env->DeleteLocalRef(number);
    if (env->ExceptionCheck() || !std::isfinite(v) || v < 30.0 || v > 170.0) {
        ClearExc(env);
        return false;
    }
    outFov = static_cast<float>(v);
    return true;
}

bool ReadMatrixObject(JNIEnv* env, jclass rsClass, jmethodID getter, jfieldID field,
                      const jfieldID matIds[16], float out[16]) {
    if (!rsClass || !matIds) return false;
    jobject matrix = nullptr;
    if (getter) {
        matrix = env->CallStaticObjectMethod(rsClass, getter);
    } else if (field) {
        matrix = env->GetStaticObjectField(rsClass, field);
    }
    if (env->ExceptionCheck() || !matrix) {
        ClearExc(env);
        if (matrix) env->DeleteLocalRef(matrix);
        return false;
    }
    const bool ok = ReadMatrix4fFields(env, matrix, matIds, out);
    env->DeleteLocalRef(matrix);
    return ok;
}

void JNICALL NativeOnLegacyModernFrame(JNIEnv* env, jclass, jobject gameRenderer,
                                       jobject deltaTracker) {
    CallbackLease lease;
    if (!lease.Active()) return;
    if (!s_hookActive.load(std::memory_order_acquire)) return;
    if (!env || !gameRenderer || !deltaTracker) return;
    uint64_t worldId = 0;
    if (!ReadCaptureWorld(worldId)) return;
    if (!ResolveLegacyModernIds(env, gameRenderer, deltaTracker)) return;

    const LegacyModernIds& ids = s_lm;
    const float partialTicks = ReadDeltaPartialTicks(env, deltaTracker, ids);

    double camX = 0.0, camY = 0.0, camZ = 0.0;
    float yaw = 0.0f, pitch = 0.0f;
    bool gotCam = false;
    jobject cam = env->GetObjectField(gameRenderer, ids.cameraField);
    if (!env->ExceptionCheck() && cam) {
        bool gotPos = false;
        if (ids.camPos) {
            jobject posObj = env->GetObjectField(cam, ids.camPos);
            if (!env->ExceptionCheck() && posObj) {
                camX = env->GetDoubleField(posObj, ids.vecX);
                camY = env->GetDoubleField(posObj, ids.vecY);
                camZ = env->GetDoubleField(posObj, ids.vecZ);
                if (!env->ExceptionCheck() && std::isfinite(camX) &&
                    std::isfinite(camY) && std::isfinite(camZ)) {
                    gotPos = true;
                }
                env->DeleteLocalRef(posObj);
            }
            ClearExc(env);
        }
        if (ids.camYaw) {
            yaw = env->GetFloatField(cam, ids.camYaw);
            ClearExc(env);
        } else if (ids.camGetYaw) {
            yaw = env->CallFloatMethod(cam, ids.camGetYaw);
            ClearExc(env);
        }
        if (ids.camPitch) {
            pitch = env->GetFloatField(cam, ids.camPitch);
            ClearExc(env);
        } else if (ids.camGetPitch) {
            pitch = env->CallFloatMethod(cam, ids.camGetPitch);
            ClearExc(env);
        }
        gotCam = gotPos && std::isfinite(yaw) && std::isfinite(pitch);
    }
    ClearExc(env);
    if (!gotCam) {
        if (cam) env->DeleteLocalRef(cam);
        return;
    }

    float proj[16];
    float view[16];
    bool gotProj = ReadMatrixObject(env, ids.renderSystemClass, ids.rsGetProjection,
                                    ids.rsProjectionField, ids.mat, proj);
    bool gotView = ReadMatrixObject(env, ids.renderSystemClass, ids.rsGetModelView,
                                    ids.rsModelViewField, ids.mat, view);

    RenderFrameSnapshot snapshot;
    std::memset(&snapshot, 0, sizeof(snapshot));
    bool matrixOk = false;
    if (gotProj && gotView) {
        MultiplyMat4(proj, view, snapshot.viewProj);
        matrixOk = IsValidWorldMatrix(snapshot.viewProj);
    } else if (gotProj) {
        struct RawMat { float m[16]; } builtView;
        BuildCameraViewMatrix(yaw, pitch, builtView);
        MultiplyMat4(proj, builtView.m, snapshot.viewProj);
        matrixOk = IsValidWorldMatrix(snapshot.viewProj);
    }
    if (!matrixOk && cam && ids.camViewRotProj && ids.matrix4fClass && ids.matrix4fCtor) {
        jobject dest = env->NewObject(ids.matrix4fClass, ids.matrix4fCtor);
        if (!env->ExceptionCheck() && dest) {
            jobject returned = env->CallObjectMethod(cam, ids.camViewRotProj, dest);
            if (!env->ExceptionCheck()) {
                jobject target = returned ? returned : dest;
                if (ReadMatrix4fFields(env, target, ids.mat, snapshot.viewProj)) {
                    matrixOk = IsValidWorldMatrix(snapshot.viewProj);
                }
            } else {
                ClearExc(env);
            }
            if (returned) env->DeleteLocalRef(returned);
            env->DeleteLocalRef(dest);
        } else {
            ClearExc(env);
        }
    }
    if (cam) env->DeleteLocalRef(cam);

    // Do not publish a matrixless hook snapshot that would downgrade a working
    // worker-fallback matrix to static options.fov angle projection (causes
    // boxes/nametags to drift when dynamic sprint/speed/zoom FOV changes).
    if (!matrixOk) return;

    float fov = 70.0f;
    if (!ReadOptionFov(env, ids, fov) && gotProj) {
        fov = FovFromProjection(proj);
    }
    snapshot.camX = camX;
    snapshot.camY = camY;
    snapshot.camZ = camZ;
    snapshot.partialTicks = partialTicks;
    snapshot.yaw = yaw;
    snapshot.pitch = pitch;
    snapshot.fov = fov;
    int32_t tickId = 0;
    const bool hasTickId = ReadLocalPlayerTick(env, &s_lm.playerTickAttempted,
                                               &s_lm.tickFieldAttempted,
                                               &s_lm.mcPlayerField,
                                               &s_lm.playerTickCountField,
                                               tickId);
    snapshot.tickId = tickId;
    PublishHookSnapshot(snapshot, Modern21Hook, true, worldId, hasTickId);
}

// ---------- Legacy 1.8.9 callback ----------

jfieldID EnsureLegacyField(JNIEnv* env, jclass cls, jfieldID* cache,
                           const char* const* names, const char* sig) {
    if (!cache) return nullptr;
    if (*cache) return *cache;
    if (!env || !cls) return nullptr;
    const char* sigs[2] = { sig, nullptr };
    EnsureFieldReflectiveOrCandidate(env, cls, cache, names, sigs, nullptr);
    return *cache;
}

bool ResolveLegacyIds(JNIEnv* env) {
    LegacyIds& ids = s_legacy;
    if (ids.resolved) return true;
    if (ids.attempted) return false;
    ids.attempted = true;
    if (!env || !s_mcGlobal) return false;

    jclass mcCls = env->GetObjectClass(s_mcGlobal);
    if (!mcCls) {
        ClearExc(env);
        return false;
    }
    const char* rmNames[] = { "renderManager", "field_175616_W", "aa", nullptr };
    EnsureLegacyField(env, mcCls, &ids.renderManagerField, rmNames,
                      "Lnet/minecraft/client/renderer/entity/RenderManager;");
    const char* playerNames[] = { "thePlayer", "field_71439_g", "h", nullptr };
    EnsureLegacyField(env, mcCls, &ids.thePlayerField, playerNames,
                      "Lnet/minecraft/client/entity/EntityPlayerSP;");
    if (!ids.thePlayerField) {
        EnsureLegacyField(env, mcCls, &ids.thePlayerField, playerNames,
                          "Lnet/minecraft/entity/player/EntityPlayer;");
    }
    const char* settingsNames[] = { "gameSettings", "field_71474_y", "t", nullptr };
    EnsureLegacyField(env, mcCls, &ids.gameSettingsField, settingsNames,
                      "Lnet/minecraft/client/settings/GameSettings;");
    env->DeleteLocalRef(mcCls);
    ClearExc(env);

    if (ids.renderManagerField) {
        jobject rm = env->GetObjectField(s_mcGlobal, ids.renderManagerField);
        if (!env->ExceptionCheck() && rm) {
            jclass rmCls = env->GetObjectClass(rm);
            if (rmCls) {
                const char* xNames[] = { "viewerPosX", "field_78730_l", "h", nullptr };
                const char* yNames[] = { "viewerPosY", "field_78731_m", "i", nullptr };
                const char* zNames[] = { "viewerPosZ", "field_78728_n", "j", nullptr };
                EnsureLegacyField(env, rmCls, &ids.viewerPosX, xNames, "D");
                EnsureLegacyField(env, rmCls, &ids.viewerPosY, yNames, "D");
                EnsureLegacyField(env, rmCls, &ids.viewerPosZ, zNames, "D");
                env->DeleteLocalRef(rmCls);
            }
            env->DeleteLocalRef(rm);
        }
        ClearExc(env);
    }

    if (ids.thePlayerField) {
        jobject player = env->GetObjectField(s_mcGlobal, ids.thePlayerField);
        if (!env->ExceptionCheck() && player) {
            jclass pCls = env->GetObjectClass(player);
            if (pCls) {
                const char* yawNames[] = { "rotationYaw", "field_70177_z", "y", nullptr };
                const char* pitchNames[] = { "rotationPitch", "field_70125_A", "z", nullptr };
                EnsureLegacyField(env, pCls, &ids.rotationYaw, yawNames, "F");
                EnsureLegacyField(env, pCls, &ids.rotationPitch, pitchNames, "F");
                env->DeleteLocalRef(pCls);
            }
            env->DeleteLocalRef(player);
        }
        ClearExc(env);
    }

    if (ids.gameSettingsField) {
        jobject settings = env->GetObjectField(s_mcGlobal, ids.gameSettingsField);
        if (!env->ExceptionCheck() && settings) {
            jclass gsCls = env->GetObjectClass(settings);
            if (gsCls) {
                const char* fovNames[] = { "fovSetting", "field_74334_X", "aI", nullptr };
                EnsureLegacyField(env, gsCls, &ids.fovSetting, fovNames, "F");
                env->DeleteLocalRef(gsCls);
            }
            env->DeleteLocalRef(settings);
        }
        ClearExc(env);
    }

    ids.resolved = ids.renderManagerField && ids.viewerPosX && ids.viewerPosY &&
                   ids.viewerPosZ && ids.thePlayerField && ids.rotationYaw &&
                   ids.rotationPitch;
    Log("RenderFrame: legacy JNI mapping rm=" +
        std::string((ids.renderManagerField && ids.viewerPosX && ids.viewerPosY && ids.viewerPosZ) ? "1" : "0") +
        " player=" + std::string((ids.thePlayerField && ids.rotationYaw && ids.rotationPitch) ? "1" : "0") +
        " fov=" + std::string(ids.fovSetting ? "1" : "0"));
    return ids.resolved;
}

bool EnsureLegacyDirectFloatBuf(JNIEnv* env, jobject& outByteGlobal,
                                jobject& outFloatGlobal, float*& outPtr) {
    if (outByteGlobal && outFloatGlobal && outPtr) return true;
    jclass bbCls = env->FindClass("java/nio/ByteBuffer");
    if (env->ExceptionCheck() || !bbCls) {
        ClearExc(env);
        if (bbCls) env->DeleteLocalRef(bbCls);
        return false;
    }
    jclass boCls = env->FindClass("java/nio/ByteOrder");
    if (env->ExceptionCheck() || !boCls) {
        ClearExc(env);
        if (boCls) env->DeleteLocalRef(boCls);
        env->DeleteLocalRef(bbCls);
        return false;
    }
    jmethodID allocDirect = env->GetStaticMethodID(bbCls, "allocateDirect", "(I)Ljava/nio/ByteBuffer;");
    if (env->ExceptionCheck() || !allocDirect) {
        ClearExc(env);
        env->DeleteLocalRef(bbCls);
        env->DeleteLocalRef(boCls);
        return false;
    }
    jmethodID nativeOrder = env->GetStaticMethodID(boCls, "nativeOrder", "()Ljava/nio/ByteOrder;");
    if (env->ExceptionCheck() || !nativeOrder) {
        ClearExc(env);
        env->DeleteLocalRef(bbCls);
        env->DeleteLocalRef(boCls);
        return false;
    }
    jmethodID setOrder = env->GetMethodID(bbCls, "order", "(Ljava/nio/ByteOrder;)Ljava/nio/ByteBuffer;");
    if (env->ExceptionCheck() || !setOrder) {
        ClearExc(env);
        env->DeleteLocalRef(bbCls);
        env->DeleteLocalRef(boCls);
        return false;
    }
    jmethodID asFloat = env->GetMethodID(bbCls, "asFloatBuffer", "()Ljava/nio/FloatBuffer;");
    if (env->ExceptionCheck() || !asFloat) {
        ClearExc(env);
        env->DeleteLocalRef(bbCls);
        env->DeleteLocalRef(boCls);
        return false;
    }
    jobject orderObj = env->CallStaticObjectMethod(boCls, nativeOrder);
    if (env->ExceptionCheck() || !orderObj) {
        ClearExc(env);
        if (orderObj) env->DeleteLocalRef(orderObj);
        env->DeleteLocalRef(bbCls);
        env->DeleteLocalRef(boCls);
        return false;
    }
    jobject byteBuf = env->CallStaticObjectMethod(bbCls, allocDirect, 64);
    if (env->ExceptionCheck() || !byteBuf) {
        ClearExc(env);
        if (byteBuf) env->DeleteLocalRef(byteBuf);
        env->DeleteLocalRef(orderObj);
        env->DeleteLocalRef(bbCls);
        env->DeleteLocalRef(boCls);
        return false;
    }
    jobject ordered = env->CallObjectMethod(byteBuf, setOrder, orderObj);
    env->DeleteLocalRef(orderObj);
    if (env->ExceptionCheck() || !ordered) {
        ClearExc(env);
        if (ordered && ordered != byteBuf) env->DeleteLocalRef(ordered);
        env->DeleteLocalRef(byteBuf);
        env->DeleteLocalRef(bbCls);
        env->DeleteLocalRef(boCls);
        return false;
    }
    jobject floatBuf = env->CallObjectMethod(ordered, asFloat);
    if (ordered != byteBuf) env->DeleteLocalRef(ordered);
    env->DeleteLocalRef(bbCls);
    env->DeleteLocalRef(boCls);
    if (env->ExceptionCheck() || !floatBuf) {
        ClearExc(env);
        if (floatBuf) env->DeleteLocalRef(floatBuf);
        env->DeleteLocalRef(byteBuf);
        return false;
    }
    const jlong cap = env->GetDirectBufferCapacity(byteBuf);
    void* addr = env->GetDirectBufferAddress(byteBuf);
    if (env->ExceptionCheck() || cap < 64 || !addr) {
        ClearExc(env);
        env->DeleteLocalRef(floatBuf);
        env->DeleteLocalRef(byteBuf);
        return false;
    }
    jobject byteGlobal = env->NewGlobalRef(byteBuf);
    if (env->ExceptionCheck() || !byteGlobal) {
        ClearExc(env);
        if (byteGlobal) env->DeleteGlobalRef(byteGlobal);
        env->DeleteLocalRef(floatBuf);
        env->DeleteLocalRef(byteBuf);
        return false;
    }
    jobject floatGlobal = env->NewGlobalRef(floatBuf);
    env->DeleteLocalRef(floatBuf);
    env->DeleteLocalRef(byteBuf);
    if (env->ExceptionCheck() || !floatGlobal) {
        ClearExc(env);
        if (floatGlobal) env->DeleteGlobalRef(floatGlobal);
        env->DeleteGlobalRef(byteGlobal);
        return false;
    }
    outByteGlobal = byteGlobal;
    outFloatGlobal = floatGlobal;
    outPtr = static_cast<float*>(addr);
    return true;
}

bool ReadLegacyGlMatricesVulkan(JNIEnv* env, float model[16], float proj[16]) {
    if (!env) return false;
    LegacyIds& ids = s_legacy;
    if (!ids.glGetAttempted) {
        ids.glGetAttempted = true;
        struct Candidate {
            const char* dotted;
            const char* internal;
            const char* method;
        };
        const Candidate cands[] = {
            { "net.minecraft.unmapped.C_37925375", "net/minecraft/unmapped/C_37925375", "m_29750671" },
            { "net.minecraft.client.renderer.GlStateManager", "net/minecraft/client/renderer/GlStateManager", "getFloat" },
            { "net.minecraft.client.renderer.GlStateManager", "net/minecraft/client/renderer/GlStateManager", "func_179111_a" },
            { "org.lwjgl.opengl.GL11", "org/lwjgl/opengl/GL11", "glGetFloat" },
        };
        for (size_t i = 0; i < sizeof(cands) / sizeof(cands[0]) && !ids.glGetFloatMethod; ++i) {
            jclass cls = LoadGameClass(env, s_loaderGlobal, cands[i].dotted, cands[i].internal);
            if (!cls) continue;
            jmethodID mid = env->GetStaticMethodID(cls, cands[i].method, "(ILjava/nio/FloatBuffer;)V");
            if (!env->ExceptionCheck() && mid) {
                ids.glGetClass = static_cast<jclass>(env->NewGlobalRef(cls));
                if (ids.glGetClass && !env->ExceptionCheck()) {
                    ids.glGetFloatMethod = mid;
                } else {
                    ClearExc(env);
                    if (ids.glGetClass) {
                        env->DeleteGlobalRef(ids.glGetClass);
                        ids.glGetClass = nullptr;
                    }
                }
            }
            ClearExc(env);
            env->DeleteLocalRef(cls);
        }
        if (ids.glGetClass && ids.glGetFloatMethod &&
            EnsureLegacyDirectFloatBuf(env, ids.mvByteBuf, ids.mvFloatBuf, ids.mvPtr) &&
            EnsureLegacyDirectFloatBuf(env, ids.projByteBuf, ids.projFloatBuf, ids.projPtr)) {
            Log("RenderFrame: legacy Vulkan GL-matrix capture ready");
        } else {
            Log("RenderFrame: legacy Vulkan GL-matrix capture unavailable");
        }
    }
    if (!ids.glGetClass || !ids.glGetFloatMethod || !ids.mvFloatBuf || !ids.projFloatBuf ||
        !ids.mvPtr || !ids.projPtr) {
        return false;
    }
    env->CallStaticVoidMethod(ids.glGetClass, ids.glGetFloatMethod,
                              static_cast<jint>(GL_MODELVIEW_MATRIX), ids.mvFloatBuf);
    if (env->ExceptionCheck()) {
        ClearExc(env);
        return false;
    }
    env->CallStaticVoidMethod(ids.glGetClass, ids.glGetFloatMethod,
                              static_cast<jint>(GL_PROJECTION_MATRIX), ids.projFloatBuf);
    if (env->ExceptionCheck()) {
        ClearExc(env);
        return false;
    }
    std::memcpy(model, ids.mvPtr, sizeof(float) * 16);
    std::memcpy(proj, ids.projPtr, sizeof(float) * 16);
    return true;
}

bool ReadLegacyCameraState(JNIEnv* env, RenderFrameSnapshot& snapshot, bool& outHasTick) {
    outHasTick = false;
    if (!env || !s_mcGlobal) return false;
    if (!ResolveLegacyIds(env)) return false;
    const LegacyIds& ids = s_legacy;

    jobject rm = env->GetObjectField(s_mcGlobal, ids.renderManagerField);
    if (!env->ExceptionCheck() && rm) {
        snapshot.camX = env->GetDoubleField(rm, ids.viewerPosX);
        snapshot.camY = env->GetDoubleField(rm, ids.viewerPosY);
        snapshot.camZ = env->GetDoubleField(rm, ids.viewerPosZ);
        env->DeleteLocalRef(rm);
    } else {
        ClearExc(env);
        if (rm) env->DeleteLocalRef(rm);
        return false;
    }
    if (env->ExceptionCheck() || !std::isfinite(snapshot.camX) ||
        !std::isfinite(snapshot.camY) || !std::isfinite(snapshot.camZ)) {
        ClearExc(env);
        return false;
    }

    jobject player = env->GetObjectField(s_mcGlobal, ids.thePlayerField);
    if (!env->ExceptionCheck() && player) {
        snapshot.yaw = env->GetFloatField(player, ids.rotationYaw);
        snapshot.pitch = env->GetFloatField(player, ids.rotationPitch);
        if (!env->ExceptionCheck() && !s_legacy.ticksExistedField && !s_legacy.tickFieldAttempted) {
            s_legacy.tickFieldAttempted = true;
            jclass pCls = env->GetObjectClass(player);
            if (pCls) {
                const char* tickNames[] = { "ticksExisted", "field_70173_aa", nullptr };
                EnsureLegacyField(env, pCls, &s_legacy.ticksExistedField, tickNames, "I");
                env->DeleteLocalRef(pCls);
            }
            ClearExc(env);
        }
        if (!env->ExceptionCheck() && s_legacy.ticksExistedField) {
            const jint tick = env->GetIntField(player, s_legacy.ticksExistedField);
            if (!env->ExceptionCheck()) {
                snapshot.tickId = static_cast<int32_t>(tick);
                outHasTick = true;
            } else {
                ClearExc(env);
            }
        }
        env->DeleteLocalRef(player);
    } else {
        ClearExc(env);
        if (player) env->DeleteLocalRef(player);
        return false;
    }
    if (env->ExceptionCheck() || !std::isfinite(snapshot.yaw) ||
        !std::isfinite(snapshot.pitch)) {
        ClearExc(env);
        return false;
    }

    snapshot.fov = 70.0f;
    if (ids.fovSetting) {
        jobject settings = env->GetObjectField(s_mcGlobal, ids.gameSettingsField);
        if (!env->ExceptionCheck() && settings) {
            const jfloat fov = env->GetFloatField(settings, ids.fovSetting);
            env->DeleteLocalRef(settings);
            if (!env->ExceptionCheck() && std::isfinite(fov) && fov > 1.0f && fov < 179.0f) {
                snapshot.fov = fov;
            }
        }
        ClearExc(env);
    }
    return true;
}

void JNICALL NativeOnLegacyCameraSetup(JNIEnv* env, jclass, jfloat partialTicks) {
    CallbackLease lease;
    if (!lease.Active()) return;
    if (!s_hookActive.load(std::memory_order_acquire)) return;
    uint64_t worldId = 0;
    if (!ReadCaptureWorld(worldId)) return;

    float model[16] = {};
    float proj[16] = {};
    const GfxBackendKind backend = RenderBackend_GetActiveKind();
    if (backend == GfxBackendKind::OpenGL) {
        if (!wglGetCurrentContext()) return;
        glGetFloatv(GL_MODELVIEW_MATRIX, model);
        glGetFloatv(GL_PROJECTION_MATRIX, proj);
    } else if (backend == GfxBackendKind::Vulkan) {
        if (!ReadLegacyGlMatricesVulkan(env, model, proj)) return;
    } else {
        return;
    }

    RenderFrameSnapshot snapshot;
    std::memset(&snapshot, 0, sizeof(snapshot));
    MultiplyMat4(proj, model, snapshot.viewProj);
    snapshot.partialTicks = ClampPartialTicks(partialTicks);
    bool hasTickId = false;
    if (!ReadLegacyCameraState(env, snapshot, hasTickId)) return;
    const bool matrixOk = IsValidWorldMatrix(snapshot.viewProj);
    if (!matrixOk) {
        static volatile LONG s_loggedBadMatrix = 0;
        if (InterlockedCompareExchange(&s_loggedBadMatrix, 1, 0) == 0) {
            Log("RenderFrame: legacy viewProj rejected (wRow=" +
                std::to_string(snapshot.viewProj[3]) + "," +
                std::to_string(snapshot.viewProj[7]) + "," +
                std::to_string(snapshot.viewProj[11]) + "," +
                std::to_string(snapshot.viewProj[15]) + ")");
        }
    }
    PublishHookSnapshot(snapshot, LegacyHook, matrixOk, worldId, hasTickId);
}

// ---------- Class-file hooks ----------

std::vector<std::string> LegacyCameraMethodNames() {
    std::vector<std::string> names;
    auto pushUnique = [&](const char* value) {
        if (!value || !*value) return;
        for (size_t i = 0; i < names.size(); ++i) {
            if (names[i] == value) return;
        }
        names.push_back(value);
    };
    if (calamus189::Active()) {
        const char* ownerCal = calamus189::TranslateClass(
            "net/minecraft/client/renderer/EntityRenderer");
        const char* inputs[2] = { "setupCameraTransform", "func_78479_a" };
        for (int k = 0; k < 2; ++k) {
            const char* cands[16] = {};
            const size_t count = calamus189::MemberCandidates(
                inputs[k], "(FI)V", true, cands, 16, ownerCal);
            for (size_t i = 0; i < count; ++i) pushUnique(cands[i]);
        }
    }
    pushUnique("setupCameraTransform");
    pushUnique("func_78479_a");
    pushUnique("a");
    return names;
}

void OnModernClassFileLoadHook(jvmtiEnv*, JNIEnv*, jclass classBeingRedefined,
                               jobject, const char* name, jobject,
                               jint classDataLen, const unsigned char* classData,
                               jint* newClassDataLen, unsigned char** newClassData) {
    if (!name || !classData || classDataLen <= 0 || !newClassDataLen || !newClassData) return;
    if (!IsModernTargetClassName(name)) return;

    const size_t len = static_cast<size_t>(classDataLen);
    render_frame_bc::RewriteResult res = render_frame_bc::InjectModernRenderLevel(
        classData, len, { "renderLevel", "renderWorld" });
    std::string namedErr = res.error;
    bool modern26 = res.ok && (res.changed || res.alreadyInjected);
    if (!modern26) {
        res = render_frame_bc::InjectModernRenderLevel(
            classData, len, std::vector<std::string>());
        modern26 = res.ok && (res.changed || res.alreadyInjected);
    }
    if (!modern26) {
        static volatile LONG s_loggedFallback = 0;
        if (InterlockedCompareExchange(&s_loggedFallback, 1, 0) == 0) {
            Log(std::string("RenderFrame: 26.x anchor rewrite fell back (named='") +
                namedErr + "' struct='" + res.error + "')");
        }
        render_frame_bc::RewriteResult legacy = render_frame_bc::InjectLegacyModernFrame(
            classData, len, { "renderLevel", "renderWorld" });
        if (legacy.ok && (legacy.changed || legacy.alreadyInjected)) {
            res = legacy;
            modern26 = false;
        } else {
            legacy = render_frame_bc::InjectLegacyModernFrame(
                classData, len, std::vector<std::string>());
            if (legacy.ok && (legacy.changed || legacy.alreadyInjected)) {
                res = legacy;
                modern26 = false;
            } else {
                return; // unsupported shape: leave vanilla bytecode untouched
            }
        }
    }

    if (res.changed) {
        if (!EmitTransformed(res, newClassDataLen, newClassData, name)) return;
    }
    s_everInjected.store(true, std::memory_order_release);
    if (modern26) {
        s_injected26.store(true, std::memory_order_release);
    } else {
        s_injected21.store(true, std::memory_order_release);
    }
    if (classBeingRedefined == nullptr) {
        s_hookActive.store(true, std::memory_order_release);
    }
}

void OnLegacyClassFileLoadHook(jvmtiEnv*, JNIEnv*, jclass classBeingRedefined,
                               jobject, const char* name, jobject,
                               jint classDataLen, const unsigned char* classData,
                               jint* newClassDataLen, unsigned char** newClassData) {
    if (!name || !classData || classDataLen <= 0 || !newClassDataLen || !newClassData) return;
    if (!IsLegacyTargetClassName(name)) return;

    render_frame_bc::RewriteResult res = render_frame_bc::InjectLegacyCameraSetup(
        classData, static_cast<size_t>(classDataLen), LegacyCameraMethodNames());
    if (!res.ok || (!res.changed && !res.alreadyInjected)) return;
    if (res.changed) {
        if (!EmitTransformed(res, newClassDataLen, newClassData, name)) return;
    }
    s_everInjected.store(true, std::memory_order_release);
    s_injectedLegacy.store(true, std::memory_order_release);
    if (classBeingRedefined == nullptr) {
        s_hookActive.store(true, std::memory_order_release);
    }
}

// ---------- Teardown helpers ----------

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
            if (IsAnyRenderTargetSignature(signature)) targets.push_back(classes[i]);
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

bool HasTargetRendererFrames(JNIEnv* env, jvmtiEnv* jvmti, bool& queryOk) {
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
                found = IsAnyRenderTargetSignature(signature);
                jvmti->Deallocate(reinterpret_cast<unsigned char*>(signature));
            } else {
                failed = true;
            }
            env->DeleteLocalRef(declaringClass);
            if (found) break;
        }
    }
    for (jint i = 0; i < threadCount; ++i) env->DeleteLocalRef(threads[i]);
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
        const bool hasTargetFrame = HasTargetRendererFrames(env, jvmti, queryOk);
        if (!queryOk) return false;
        if (!hasTargetFrame) return true;
        if (GetTickCount() - started >= timeoutMs) return false;
        Sleep(1);
    }
}

void ResetCaches(JNIEnv* env) {
    s_m26.Reset();
    s_lm.Reset(env);
    s_legacy.Reset(env);
}

bool EnsureHelperClass(JNIEnv* env, jobject gameClassLoader) {
    if (s_helperClass) return true;
    jclass helper = FindOrDefineHelper(env, gameClassLoader);
    if (!helper) return false;
    s_helperClass = static_cast<jclass>(env->NewGlobalRef(helper));
    env->DeleteLocalRef(helper);
    if (!s_helperClass) return false;

    JNINativeMethod methods[3] = {};
    methods[0].name = const_cast<char*>("onRenderLevel");
    methods[0].signature = const_cast<char*>("(Ljava/lang/Object;Ljava/lang/Object;F)V");
    methods[0].fnPtr = reinterpret_cast<void*>(&NativeOnRenderLevel);
    methods[1].name = const_cast<char*>("onLegacyModernFrame");
    methods[1].signature = const_cast<char*>("(Ljava/lang/Object;Ljava/lang/Object;)V");
    methods[1].fnPtr = reinterpret_cast<void*>(&NativeOnLegacyModernFrame);
    methods[2].name = const_cast<char*>("onLegacyCameraSetup");
    methods[2].signature = const_cast<char*>("(F)V");
    methods[2].fnPtr = reinterpret_cast<void*>(&NativeOnLegacyCameraSetup);

    if (env->RegisterNatives(s_helperClass, methods, 3) != 0 || env->ExceptionCheck()) {
        const std::string detail = DescribePendingException(env);
        Log("RenderFrame: RegisterNatives failed: " + detail);
        env->UnregisterNatives(s_helperClass);
        ClearExc(env);
        env->DeleteGlobalRef(s_helperClass);
        s_helperClass = nullptr;
        return false;
    }
    return true;
}

void EnsureGlobalRefs(JNIEnv* env, jobject gameClassLoader, jobject mcInstance) {
    if (mcInstance && (!s_mcGlobal || env->IsSameObject(s_mcGlobal, mcInstance) != JNI_TRUE)) {
        if (s_mcGlobal) env->DeleteGlobalRef(s_mcGlobal);
        s_mcGlobal = env->NewGlobalRef(mcInstance);
    }
    if (gameClassLoader &&
        (!s_loaderGlobal || env->IsSameObject(s_loaderGlobal, gameClassLoader) != JNI_TRUE)) {
        if (s_loaderGlobal) env->DeleteGlobalRef(s_loaderGlobal);
        s_loaderGlobal = env->NewGlobalRef(gameClassLoader);
    }
}

} // namespace

// ---------- Public API ----------

void Install(JavaVM* vm, Generation generation, void (*logger)(const std::string&)) {
    LockGuard lock(s_armMutex);
    s_vm = vm;
    s_generation = generation;
    s_log = logger;
    s_shuttingDown.store(false, std::memory_order_release);
    s_installed.store(vm != nullptr, std::memory_order_release);
}

bool ArmModern(JNIEnv* env, JavaVM* vm, jobject gameClassLoader, jobject mcInstance,
               const Config& config) {
    LockGuard lock(s_armMutex);
    if (config.logger) s_log = config.logger;
    if (RenderHookKillSwitchEnabled()) {
        if (!s_loggedKillSwitch) {
            s_loggedKillSwitch = true;
            Log("RenderFrame: AOKO_BRIDGE_NO_RENDER_HOOK=1; bytecode hook disabled, worker fallback remains active");
        }
        return false;
    }
    if (!env || !vm || !mcInstance) return false;
    s_vm = vm;
    if (config.generation != Generation::Auto) s_generation = config.generation;
    s_installed.store(true, std::memory_order_release);
    if (s_shuttingDown.load(std::memory_order_acquire)) return false;
    if (s_hookActive.load(std::memory_order_acquire)) return true;
    if (!lc::IsNickHiderJvmtiInstalled() || !lc::HasJvmtiRetransform()) {
        if (!s_loggedArmFailure) {
            s_loggedArmFailure = true;
            Log("RenderFrame: JVMTI retransformation unavailable; worker fallback remains active");
        }
        return false;
    }
    const DWORD now = GetTickCount();
    if (s_attempted && !TimeReached(now, s_nextArmAttemptMs)) return false;
    s_nextArmAttemptMs = now + kArmRetryMs;
    s_attempted = true;

    if (!EnsureHelperClass(env, gameClassLoader)) return false;
    EnsureGlobalRefs(env, gameClassLoader, mcInstance);

    if (!s_hookToken) {
        s_hookToken = lc::RegisterClassFileLoadHook(&OnModernClassFileLoadHook);
        if (!s_hookToken) {
            if (!s_loggedArmFailure) {
                s_loggedArmFailure = true;
                Log("RenderFrame: class-file broker registration failed");
            }
            return false;
        }
    }

    jvmtiEnv* jvmti = lc::SharedJvmtiEnv();
    if (!jvmti) return false;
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
            if (IsModernTargetSignature(signature)) targets.push_back(classes[i]);
            jvmti->Deallocate(reinterpret_cast<unsigned char*>(signature));
        }
    }
    if (targets.empty()) {
        jvmti->Deallocate(reinterpret_cast<unsigned char*>(classes));
        if (!s_loggedArmFailure) {
            s_loggedArmFailure = true;
            Log("RenderFrame: GameRenderer not loaded yet; waiting for class-file hook");
        }
        return false;
    }

    s_injected26.store(false, std::memory_order_release);
    s_injected21.store(false, std::memory_order_release);
    const bool transformed = lc::SharedJvmtiRetransformClasses(
        targets.data(), static_cast<jint>(targets.size()));
    jvmti->Deallocate(reinterpret_cast<unsigned char*>(classes));

    const bool injected = transformed &&
        (s_injected26.load(std::memory_order_acquire) ||
         s_injected21.load(std::memory_order_acquire));
    if (!injected) {
        if (!s_loggedArmFailure) {
            s_loggedArmFailure = true;
            Log("RenderFrame: modern GameRenderer rewrite did not apply (unsupported shape or retransform failed)");
        }
        return false;
    }
    s_hookActive.store(true, std::memory_order_release);
    Log(std::string("RenderFrame: armed modern hook (") +
        (s_injected26.load(std::memory_order_acquire) ? "26.x CameraRenderState anchor"
                                                       : "1.21 renderLevel return") + ")");
    return true;
}

bool ArmLegacy(JNIEnv* env, JavaVM* vm, jobject gameClassLoader, jobject mcInstance,
               const Config& config) {
    LockGuard lock(s_armMutex);
    if (config.logger) s_log = config.logger;
    if (RenderHookKillSwitchEnabled()) {
        if (!s_loggedKillSwitch) {
            s_loggedKillSwitch = true;
            Log("RenderFrame: AOKO_BRIDGE_NO_RENDER_HOOK=1; bytecode hook disabled, worker fallback remains active");
        }
        return false;
    }
    if (!env || !vm || !mcInstance) return false;
    s_vm = vm;
    s_generation = Generation::Legacy189;
    s_installed.store(true, std::memory_order_release);
    if (s_shuttingDown.load(std::memory_order_acquire)) return false;
    if (s_hookActive.load(std::memory_order_acquire)) return true;
    if (!lc::IsNickHiderJvmtiInstalled() || !lc::HasJvmtiRetransform()) {
        if (!s_loggedArmFailure) {
            s_loggedArmFailure = true;
            Log("RenderFrame: JVMTI retransformation unavailable; worker fallback remains active");
        }
        return false;
    }
    const DWORD now = GetTickCount();
    if (s_attempted && !TimeReached(now, s_nextArmAttemptMs)) return false;
    s_nextArmAttemptMs = now + kArmRetryMs;
    s_attempted = true;

    if (!EnsureHelperClass(env, gameClassLoader)) return false;
    EnsureGlobalRefs(env, gameClassLoader, mcInstance);

    if (!s_hookToken) {
        s_hookToken = lc::RegisterClassFileLoadHook(&OnLegacyClassFileLoadHook);
        if (!s_hookToken) {
            if (!s_loggedArmFailure) {
                s_loggedArmFailure = true;
                Log("RenderFrame: class-file broker registration failed");
            }
            return false;
        }
    }

    jvmtiEnv* jvmti = lc::SharedJvmtiEnv();
    if (!jvmti) return false;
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
            if (IsLegacyTargetClassName(InternalNameFromSignature(signature).c_str())) {
                targets.push_back(classes[i]);
            }
            jvmti->Deallocate(reinterpret_cast<unsigned char*>(signature));
        }
    }
    if (targets.empty()) {
        jvmti->Deallocate(reinterpret_cast<unsigned char*>(classes));
        if (!s_loggedArmFailure) {
            s_loggedArmFailure = true;
            Log("RenderFrame: EntityRenderer not loaded yet; waiting for class-file hook");
        }
        return false;
    }

    s_injectedLegacy.store(false, std::memory_order_release);
    const bool transformed = lc::SharedJvmtiRetransformClasses(
        targets.data(), static_cast<jint>(targets.size()));
    jvmti->Deallocate(reinterpret_cast<unsigned char*>(classes));

    if (!transformed || !s_injectedLegacy.load(std::memory_order_acquire)) {
        if (!s_loggedArmFailure) {
            s_loggedArmFailure = true;
            Log("RenderFrame: legacy EntityRenderer.setupCameraTransform rewrite did not apply");
        }
        return false;
    }
    s_hookActive.store(true, std::memory_order_release);
    Log("RenderFrame: armed legacy 1.8.9 EntityRenderer.setupCameraTransform hook");
    return true;
}

void SetCaptureContext(uint64_t worldId, bool captureAllowed) {
    if (!captureAllowed) {
        s_captureAllowed.store(false, std::memory_order_release);
        s_worldId.store(0, std::memory_order_release);
    } else {
        s_worldId.store(worldId, std::memory_order_release);
        s_captureAllowed.store(true, std::memory_order_release);
    }
}

void PublishFallback(const RenderFrameSnapshot& snapshot) {
    if (s_shuttingDown.load(std::memory_order_acquire)) return;
    RenderFrameSnapshot copy = snapshot;
    if (copy.worldId == 0) copy.worldId = s_worldId.load(std::memory_order_acquire);
    if (copy.flags == 0) copy.flags = MakeFrameFlags(WorkerFallback, false);
    copy.frameId = s_frameCounter.fetch_add(1, std::memory_order_acq_rel) + 1u;
    s_seqlock.write(copy);
}

bool ReadLatest(RenderFrameSnapshot& out) {
    return s_seqlock.read(out);
}

bool IsHookActive() {
    return s_hookActive.load(std::memory_order_acquire);
}

unsigned long long LastFrameMs() {
    return s_lastFrameMs.load(std::memory_order_acquire);
}

bool Shutdown(JNIEnv* env) {
    LockGuard lock(s_armMutex);
    s_shuttingDown.store(true, std::memory_order_release);
    s_hookActive.store(false, std::memory_order_release);
    s_captureAllowed.store(false, std::memory_order_release);
    s_worldId.store(0, std::memory_order_release);

    if (s_hookToken) {
        lc::UnregisterClassFileLoadHook(s_hookToken);
        s_hookToken = 0;
    }

    const bool hasInjectedBytecode =
        s_everInjected.load(std::memory_order_acquire) ||
        s_injected26.load(std::memory_order_acquire) ||
        s_injected21.load(std::memory_order_acquire) ||
        s_injectedLegacy.load(std::memory_order_acquire);
    if (hasInjectedBytecode && !RestoreLoadedTargetsToVanilla()) {
        Log("RenderFrame: vanilla restoration failed; keeping native bridge loaded for safety");
        return false;
    }
    if (hasInjectedBytecode && !WaitForTargetFramesToDrain(env, kDrainTimeoutMs)) {
        Log("RenderFrame: obsolete renderer frame did not drain; keeping native bridge loaded for safety");
        return false;
    }
    if (!WaitForCallbacksToDrain(kDrainTimeoutMs)) {
        Log("RenderFrame: callback did not drain; keeping native bridge loaded for safety");
        return false;
    }

    const bool needsJniCleanup =
        s_helperClass != nullptr || s_mcGlobal != nullptr || s_loaderGlobal != nullptr ||
        s_lm.renderSystemClass != nullptr || s_lm.matrix4fClass != nullptr ||
        s_legacy.glGetClass != nullptr || s_legacy.mvByteBuf != nullptr ||
        s_legacy.mvFloatBuf != nullptr || s_legacy.projByteBuf != nullptr ||
        s_legacy.projFloatBuf != nullptr;
    if (!env && needsJniCleanup) {
        Log("RenderFrame: JNI cleanup unavailable; keeping native bridge loaded for safety");
        return false;
    }

    if (env) {
        if (s_helperClass) {
            env->UnregisterNatives(s_helperClass);
            ClearExc(env);
            env->DeleteGlobalRef(s_helperClass);
            s_helperClass = nullptr;
        }
        if (s_mcGlobal) {
            env->DeleteGlobalRef(s_mcGlobal);
            s_mcGlobal = nullptr;
        }
        if (s_loaderGlobal) {
            env->DeleteGlobalRef(s_loaderGlobal);
            s_loaderGlobal = nullptr;
        }
    }
    ResetCaches(env);

    RenderFrameSnapshot empty;
    std::memset(&empty, 0, sizeof(empty));
    s_seqlock.write(empty);

    s_everInjected.store(false, std::memory_order_release);
    s_injected26.store(false, std::memory_order_release);
    s_injected21.store(false, std::memory_order_release);
    s_injectedLegacy.store(false, std::memory_order_release);
    s_frameCounter.store(0, std::memory_order_release);
    s_lastFrameMs.store(0, std::memory_order_release);
    s_attempted = false;
    s_nextArmAttemptMs = 0;
    s_loggedArmFailure = false;
    s_installed.store(false, std::memory_order_release);
    s_shuttingDown.store(false, std::memory_order_release);
    s_vm = nullptr;
    s_log = nullptr;
    return true;
}

} // namespace render_frame
} // namespace lc
