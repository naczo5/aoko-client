// jni_core/session_helper_bridge.cpp
#include "session_helper_bridge.h"
#include "session_switcher.inc"
#include "combat_helper.inc"
#include "defining_loader.h"
#include <chrono>
#include "../win_sync.h"
#include <cstddef>
#include <string>

namespace SessionHelperBridge {
namespace {

// ── State ─────────────────────────────────────────────────────────────────────

jclass    s_class             = nullptr; // global ref
jmethodID s_init              = nullptr;
jmethodID s_setSession        = nullptr;
jmethodID s_restoreSession    = nullptr;
jmethodID s_joinServer        = nullptr;
jmethodID s_getSessionInfo    = nullptr;
jmethodID s_isReady           = nullptr;
jmethodID s_hint              = nullptr;
jmethodID s_hintConnect       = nullptr;
jmethodID s_scheduleNativeDrain = nullptr;
jmethodID s_setNativeDrainArmed = nullptr;

// Client-thread drain state. The handler, its binding state and the schedule id
// are guarded by s_drainMutex; the handler is retained across Unload() so a
// later Load() can bind it again.
Mutex s_drainMutex;
jclass s_combat = nullptr;
std::chrono::steady_clock::time_point s_retryCombat;
unsigned s_combatGeneration = 0;
jmethodID s_attack = nullptr, s_place = nullptr, s_canSwapOffhand = nullptr;
jmethodID s_applyMoveFix = nullptr, s_restoreMoveFix = nullptr;
ClientDrainHandler s_drainHandler = nullptr;
bool s_nativeDrainRegistered = false;

const char* const kJniFailure = "error:jni_exception";

void ClearIds() {
    s_init = nullptr;
    s_setSession = nullptr;
    s_restoreSession = nullptr;
    s_joinServer = nullptr;
    s_getSessionInfo = nullptr;
    s_isReady = nullptr;
    s_hint = nullptr;
    s_hintConnect = nullptr;
    s_setNativeDrainArmed = nullptr;
}

void JNICALL NativeDrainThunk(JNIEnv* env, jclass helperClass) {
    ClientDrainHandler handler = nullptr;
    {
        LockGuard guard(s_drainMutex);
        handler = s_drainHandler;
    }
    if (handler) handler(env, helperClass);
}

// Caller holds s_drainMutex.
bool RegisterNativeDrainLocked(JNIEnv* env, jclass cls) {
    if (!env || !cls) return false;
    JNINativeMethod method = {};
    method.name = const_cast<char*>("nativeDrain");
    method.signature = const_cast<char*>("()V");
    method.fnPtr = reinterpret_cast<void*>(&NativeDrainThunk);
    const jint rc = env->RegisterNatives(cls, &method, 1);
    const jboolean hadException = env->ExceptionCheck();
    if (hadException) env->ExceptionClear();
    return rc == JNI_OK && !hadException;
}

// ── String marshalling ────────────────────────────────────────────────────────

// NewStringUTF() consumes modified UTF-8, so non-ASCII bytes would be mangled.
// Usernames, UUIDs, tokens and hostnames are ASCII; reject anything else instead
// of letting a corrupted string reach the JVM.
bool IsAsciiPrintable(const std::string& value) {
    for (std::size_t i = 0; i < value.size(); ++i) {
        const unsigned char c = static_cast<unsigned char>(value[i]);
        if (c < 0x20 || c > 0x7E) return false;
    }
    return true;
}

jstring NewAsciiString(JNIEnv* env, const std::string& value) {
    if (!IsAsciiPrintable(value)) return nullptr;
    jstring result = env->NewStringUTF(value.c_str());
    if (!result && env->ExceptionCheck()) env->ExceptionClear();
    return result;
}

// Copy a Java string and drop the local ref. Returns "" for null/exception.
// GetStringUTFChars would hand back modified UTF-8 (CESU-8, NUL as C0 80); the
// reply encoder expects real UTF-8, so the string is read as UTF-16 and converted.
std::string TakeString(JNIEnv* env, jstring value) {
    if (!value) {
        if (env->ExceptionCheck()) env->ExceptionClear();
        return std::string();
    }
    std::string result;
    const jchar* chars = env->GetStringChars(value, nullptr);
    if (chars) {
        result = Utf16ToUtf8(chars, env->GetStringLength(value));
        env->ReleaseStringChars(value, chars);
    } else if (env->ExceptionCheck()) {
        env->ExceptionClear();
    }
    env->DeleteLocalRef(value);
    return result;
}

// Shared tail for every "static String f(...)" call.
std::string CallString(JNIEnv* env, jstring result) {
    if (!result) {
        if (env->ExceptionCheck()) env->ExceptionClear();
        return std::string(kJniFailure);
    }
    const std::string text = TakeString(env, result);
    return text.empty() ? std::string(kJniFailure) : text;
}

} // namespace

// ── UTF-16 -> UTF-8 ───────────────────────────────────────────────────────────

namespace {

void AppendUtf8(std::string* out, unsigned int codePoint) {
    if (codePoint < 0x80) {
        *out += static_cast<char>(codePoint);
    } else if (codePoint < 0x800) {
        *out += static_cast<char>(0xC0 | (codePoint >> 6));
        *out += static_cast<char>(0x80 | (codePoint & 0x3F));
    } else if (codePoint < 0x10000) {
        *out += static_cast<char>(0xE0 | (codePoint >> 12));
        *out += static_cast<char>(0x80 | ((codePoint >> 6) & 0x3F));
        *out += static_cast<char>(0x80 | (codePoint & 0x3F));
    } else {
        *out += static_cast<char>(0xF0 | (codePoint >> 18));
        *out += static_cast<char>(0x80 | ((codePoint >> 12) & 0x3F));
        *out += static_cast<char>(0x80 | ((codePoint >> 6) & 0x3F));
        *out += static_cast<char>(0x80 | (codePoint & 0x3F));
    }
}

} // namespace

std::string Utf16ToUtf8(const jchar* chars, jsize length) {
    std::string out;
    if (!chars || length <= 0) return out;
    out.reserve(static_cast<std::size_t>(length));
    for (jsize i = 0; i < length; ++i) {
        unsigned int unit = chars[i];
        if (unit >= 0xD800 && unit <= 0xDBFF && i + 1 < length) {
            const unsigned int low = chars[i + 1];
            if (low >= 0xDC00 && low <= 0xDFFF) {
                AppendUtf8(&out, 0x10000 + ((unit - 0xD800) << 10) + (low - 0xDC00));
                ++i;
                continue;
            }
        }
        // A lone surrogate has no UTF-8 form; the replacement character keeps the
        // reply valid instead of emitting an invalid sequence.
        if (unit >= 0xD800 && unit <= 0xDFFF) unit = 0xFFFD;
        AppendUtf8(&out, unit);
    }
    return out;
}

// ── getSessionInfo parsing ────────────────────────────────────────────────────

// "ok|username|uuid|inWorld|ready"
// "error|<diagnostic, may contain '|'>|inWorld|ready"
void ParseSessionInfo(const std::string& raw, SessionInfo& out) {
    out = SessionInfo();

    const std::size_t npos = std::string::npos;
    const std::size_t first = raw.find('|');
    if (first == npos) {
        out.error = raw.empty() ? kJniFailure : raw;
        return;
    }

    // Anchor the two flag fields from the right: ready is the last field and
    // inWorld the one before it, so a diagnostic containing '|' cannot shift them.
    const std::size_t last = raw.rfind('|');
    const std::size_t prev = (last != npos && last > 0) ? raw.rfind('|', last - 1) : npos;

    const std::string kind = raw.substr(0, first);
    if (prev == npos || prev < first) {
        // No flag fields: everything after the kind is the diagnostic.
        out.error = raw.substr(first + 1);
        return;
    }

    const std::string payload = (prev > first) ? raw.substr(first + 1, prev - first - 1)
                                               : std::string();
    out.inWorld = raw.substr(prev + 1, last - prev - 1) == "true";
    out.ready = raw.substr(last + 1) == "true";

    if (kind == "ok") {
        const std::size_t nameBar = payload.find('|');
        out.ok = true;
        if (nameBar == std::string::npos) {
            out.username = payload;
        } else {
            out.username = payload.substr(0, nameBar);
            out.uuid = payload.substr(nameBar + 1);
        }
    } else {
        out.error = payload;
    }
}

// ── Load / Unload ─────────────────────────────────────────────────────────────

namespace {

// ClassLoader.defineClass / loadClass ids, resolved once per Load() attempt.
bool ResolveLoaderIds(JNIEnv* env, jmethodID* defineClass, jmethodID* loadClass) {
    jclass clClass = env->FindClass("java/lang/ClassLoader");
    if (!clClass) {
        if (env->ExceptionCheck()) env->ExceptionClear();
        return false;
    }
    *defineClass = env->GetMethodID(clClass, "defineClass",
                                    "(Ljava/lang/String;[BII)Ljava/lang/Class;");
    if (env->ExceptionCheck()) { env->ExceptionClear(); *defineClass = nullptr; }
    *loadClass = env->GetMethodID(clClass, "loadClass",
                                  "(Ljava/lang/String;)Ljava/lang/Class;");
    if (env->ExceptionCheck()) { env->ExceptionClear(); *loadClass = nullptr; }
    env->DeleteLocalRef(clClass);
    return *defineClass != nullptr && *loadClass != nullptr;
}

// ClassLoader requires dotted binary names for both definition and retry.
jclass DefineHelper(JNIEnv* env, jobject classLoader, jmethodID defineClass, jmethodID loadClass,
                    const char* binaryName, const unsigned char* data, int length) {
    jclass defined = nullptr;
    jbyteArray bytes = env->NewByteArray(static_cast<jsize>(length));
    if (bytes) {
        env->SetByteArrayRegion(bytes, 0, static_cast<jsize>(length),
                                reinterpret_cast<const jbyte*>(data));
        if (env->ExceptionCheck()) {
            env->ExceptionClear();
            env->DeleteLocalRef(bytes);
            bytes = nullptr;
        }
    } else if (env->ExceptionCheck()) {
        env->ExceptionClear();
    }

    jstring className = bytes ? env->NewStringUTF(binaryName) : nullptr;
    if (className) {
        defined = static_cast<jclass>(env->CallObjectMethod(
            classLoader, defineClass, className, bytes,
            static_cast<jint>(0), static_cast<jint>(length)));
        if (env->ExceptionCheck()) { env->ExceptionClear(); defined = nullptr; }
        // A previous attempt can have defined only part of the table.
        if (!defined) {
            defined = static_cast<jclass>(env->CallObjectMethod(classLoader, loadClass, className));
            if (env->ExceptionCheck()) { env->ExceptionClear(); defined = nullptr; }
        }
        env->DeleteLocalRef(className);
    } else if (env->ExceptionCheck()) {
        env->ExceptionClear();
    }
    if (bytes) env->DeleteLocalRef(bytes);

    return defined;
}

} // namespace

bool Load(JNIEnv* env, jobject classLoader) {
    if (IsLoaded()) return true;
    if (!env || !classLoader) return false;

    jmethodID defineClass = nullptr;
    jmethodID loadClass = nullptr;
    if (!ResolveLoaderIds(env, &defineClass, &loadClass)) return false;

    jclass defined = nullptr;
    for (const auto& entry : kSessionClasses) {
        jclass cls = DefineHelper(env, classLoader, defineClass, loadClass,
                                  entry.name, entry.bytes, entry.length);
        if (!cls) {
            if (defined) env->DeleteLocalRef(defined);
            return false;
        }
        if (!defined) defined = cls; // The outer class is always first.
        else env->DeleteLocalRef(cls);
    }

    // The eight lookups double as the identity check for the embedded class: these
    // exact signatures only resolve on the SessionSwitcher the .inc was built from.
    jmethodID init = env->GetStaticMethodID(defined, "init", "()Ljava/lang/String;");
    if (env->ExceptionCheck()) { env->ExceptionClear(); init = nullptr; }
    jmethodID setSession = env->GetStaticMethodID(defined, "setSession",
        "(Ljava/lang/String;Ljava/lang/String;Ljava/lang/String;)Ljava/lang/String;");
    if (env->ExceptionCheck()) { env->ExceptionClear(); setSession = nullptr; }
    jmethodID restoreSession = env->GetStaticMethodID(defined, "restoreSession",
        "()Ljava/lang/String;");
    if (env->ExceptionCheck()) { env->ExceptionClear(); restoreSession = nullptr; }
    jmethodID joinServer = env->GetStaticMethodID(defined, "joinServer",
        "(Ljava/lang/String;I)Ljava/lang/String;");
    if (env->ExceptionCheck()) { env->ExceptionClear(); joinServer = nullptr; }
    jmethodID getSessionInfo = env->GetStaticMethodID(defined, "getSessionInfo",
        "()Ljava/lang/String;");
    if (env->ExceptionCheck()) { env->ExceptionClear(); getSessionInfo = nullptr; }
    jmethodID isReady = env->GetStaticMethodID(defined, "isReady", "()Z");
    if (env->ExceptionCheck()) { env->ExceptionClear(); isReady = nullptr; }
    jmethodID hint = env->GetStaticMethodID(defined, "hint",
        "(Ljava/lang/String;Ljava/lang/String;)V");
    if (env->ExceptionCheck()) { env->ExceptionClear(); hint = nullptr; }
    jmethodID hintConnect = env->GetStaticMethodID(defined, "hintConnect",
        "(Ljava/lang/String;Ljava/lang/String;Ljava/lang/String;)V");
    if (env->ExceptionCheck()) { env->ExceptionClear(); hintConnect = nullptr; }
    // Optional: an older helper without client-thread drain still serves session
    // commands; ScheduleClientDrain() reports false when the id is absent.
    jmethodID scheduleNativeDrain = env->GetStaticMethodID(defined, "scheduleNativeDrain", "()Z");
    if (env->ExceptionCheck()) { env->ExceptionClear(); scheduleNativeDrain = nullptr; }
    jmethodID setNativeDrainArmed = env->GetStaticMethodID(defined, "setNativeDrainArmed", "(Z)V");
    if (env->ExceptionCheck()) { env->ExceptionClear(); setNativeDrainArmed = nullptr; }

    if (!init || !setSession || !restoreSession || !joinServer || !getSessionInfo || !isReady) {
        // Cache nothing on a partial load: the next attempt recovers the class
        // through loadClass() and resolves the ids again.
        env->DeleteLocalRef(defined);
        return false;
    }

    jclass globalClass = static_cast<jclass>(env->NewGlobalRef(defined));
    env->DeleteLocalRef(defined);
    if (!globalClass) return false;

    s_init           = init;
    s_setSession     = setSession;
    s_restoreSession = restoreSession;
    s_joinServer     = joinServer;
    s_getSessionInfo = getSessionInfo;
    s_isReady        = isReady;
    s_hint           = hint;
    s_hintConnect    = hintConnect;
    // Arm outside s_drainMutex: an old nativeDrain() in flight may take the
    // mutex in NativeDrainThunk while setNativeDrainArmed waits for it.
    if (setNativeDrainArmed) {
        env->CallStaticVoidMethod(globalClass, setNativeDrainArmed, JNI_TRUE);
        if (env->ExceptionCheck()) env->ExceptionClear();
    }

    {
        LockGuard guard(s_drainMutex);
        s_class = globalClass;
        s_setNativeDrainArmed = setNativeDrainArmed;
        s_scheduleNativeDrain = scheduleNativeDrain;
        s_nativeDrainRegistered = false;
        if (s_drainHandler) {
            s_nativeDrainRegistered = RegisterNativeDrainLocked(env, globalClass);
        }
    }
    return true;
}

bool EnsureCombat(JNIEnv* env, jobject minecraft) {
    if (!env || !minecraft) return false;
    unsigned generation;
    {
        LockGuard guard(s_drainMutex);
        if (s_combat) return true;
        const auto now = std::chrono::steady_clock::now();
        if (now < s_retryCombat) return false;
        s_retryCombat = now + std::chrono::seconds(2);
        generation = ++s_combatGeneration;
    }

    // Class loading may call back into Java. Never hold the drain lock here.
    jmethodID defineClass = nullptr, loadClass = nullptr;
    if (!ResolveLoaderIds(env, &defineClass, &loadClass)) return false;
    jobject classLoader = lc::DefiningLoader(env, minecraft);
    if (!classLoader) return false;
    jclass combat = DefineHelper(env, classLoader, defineClass, loadClass,
        "com.aoko.helper.CombatHelper", kCombatHelperClass, sizeof(kCombatHelperClass));
    env->DeleteLocalRef(classLoader);
    jclass combatGlobal = nullptr;
    jmethodID attack = nullptr, place = nullptr, canSwapOffhand = nullptr;
    jmethodID applyMoveFix = nullptr, restoreMoveFix = nullptr;
    if (combat) {
        attack = env->GetStaticMethodID(combat, "attack",
            "(Ljava/lang/Object;Ljava/lang/Object;Ljava/lang/Object;Ljava/lang/reflect/Method;"
            "Ljava/lang/reflect/Method;Ljava/lang/Object;)I");
        if (env->ExceptionCheck()) env->ExceptionClear();
        place = env->GetStaticMethodID(combat, "place",
            "(Ljava/lang/Object;Ljava/lang/Object;Ljava/lang/reflect/Method;Ljava/lang/Object;"
            "Ljava/lang/reflect/Method;Ljava/lang/Object;Ljava/lang/Object;Ljava/lang/Object;)Ljava/lang/Object;");
        if (env->ExceptionCheck()) env->ExceptionClear();
        // Optional for an older helper already defined in this game loader.
        canSwapOffhand = env->GetStaticMethodID(combat, "canSwapOffhand",
            "(Ljava/lang/Object;Ljava/lang/Object;ILjava/lang/Object;Z)Z");
        if (env->ExceptionCheck()) env->ExceptionClear();
        applyMoveFix = env->GetStaticMethodID(combat, "applyMoveFix",
            "(Ljava/lang/Object;Ljava/lang/Object;FF)Z");
        if (env->ExceptionCheck()) env->ExceptionClear();
        restoreMoveFix = env->GetStaticMethodID(combat, "restoreMoveFix", "()V");
        if (env->ExceptionCheck()) env->ExceptionClear();
        if (attack && place) combatGlobal = static_cast<jclass>(env->NewGlobalRef(combat));
        if (env->ExceptionCheck()) env->ExceptionClear();
        env->DeleteLocalRef(combat);
    }

    if (!combatGlobal) return false;
    LockGuard guard(s_drainMutex);
    if (generation != s_combatGeneration) {
        env->DeleteGlobalRef(combatGlobal);
        return false;
    }
    s_combat = combatGlobal;
    s_attack = attack;
    s_place = place;
    s_canSwapOffhand = canSwapOffhand;
    s_applyMoveFix = applyMoveFix;
    s_restoreMoveFix = restoreMoveFix;
    return true;
}

bool ApplyMoveFix(JNIEnv* env, jobject player, jobject keyboard, float camera, float combat) {
    jclass cls;
    jmethodID method;
    {
        LockGuard guard(s_drainMutex);
        if (!s_combat || !s_applyMoveFix || !s_restoreMoveFix) return false;
        cls = static_cast<jclass>(env->NewLocalRef(s_combat));
        method = s_applyMoveFix;
    }
    if (!cls) { env->ExceptionClear(); return false; }
    jboolean applied = env->CallStaticBooleanMethod(cls, method, player, keyboard, camera, combat);
    if (env->ExceptionCheck()) { env->ExceptionClear(); applied = JNI_FALSE; }
    env->DeleteLocalRef(cls);
    return applied == JNI_TRUE;
}

void RestoreMoveFix(JNIEnv* env) {
    jclass cls;
    jmethodID method;
    {
        LockGuard guard(s_drainMutex);
        if (!env || !s_combat || !s_restoreMoveFix) return;
        cls = static_cast<jclass>(env->NewLocalRef(s_combat));
        method = s_restoreMoveFix;
    }
    if (!cls) { env->ExceptionClear(); return; }
    env->CallStaticVoidMethod(cls, method);
    if (env->ExceptionCheck()) env->ExceptionClear();
    env->DeleteLocalRef(cls);
}

static jobject Reflect(JNIEnv* env, jobject receiver, jmethodID method) {
    if (!method || !receiver || env->ExceptionCheck()) return nullptr;
    jclass cls = env->GetObjectClass(receiver);
    if (!cls) return nullptr;
    jobject result = env->ToReflectedMethod(cls, method, JNI_FALSE);
    env->DeleteLocalRef(cls);
    return result;
}

AttackResult Attack(JNIEnv* env, jobject mode, jobject player, jobject target,
                    jmethodID attack, jmethodID swing, jobject hand) {
    if (env->PushLocalFrame(8) < 0) {
        env->ExceptionClear();
        return AttackResult::Refused;
    }
    jclass cls;
    jmethodID method;
    {
        LockGuard guard(s_drainMutex);
        cls = static_cast<jclass>(env->NewLocalRef(s_combat));
        method = s_attack;
    }
    jobject hit = Reflect(env, mode, attack);
    jobject animation = Reflect(env, player, swing);
    jint result = 0;
    if (cls && method && hit && (!swing || animation) && !env->ExceptionCheck())
        result = env->CallStaticIntMethod(cls, method, mode, player, target, hit, animation, hand);
    if (env->ExceptionCheck()) { env->ExceptionClear(); result = 0; }
    env->PopLocalFrame(nullptr);
    return result == 1 ? AttackResult::Attacked :
           result == 2 ? AttackResult::SwingFailed : AttackResult::Refused;
}

bool CanSwapOffhand(JNIEnv* env, jobject player, jobject menu, int slot,
                    jobject expectedItem, bool replace) {
    jclass cls;
    jmethodID method;
    {
        LockGuard guard(s_drainMutex);
        if (!s_combat || !s_canSwapOffhand) return false;
        cls = static_cast<jclass>(env->NewLocalRef(s_combat));
        method = s_canSwapOffhand;
    }
    if (env->ExceptionCheck() || !cls) { env->ExceptionClear(); return false; }
    const jboolean ok = env->CallStaticBooleanMethod(cls, method, player, menu,
        static_cast<jint>(slot), expectedItem, replace ? JNI_TRUE : JNI_FALSE);
    env->DeleteLocalRef(cls);
    if (env->ExceptionCheck()) { env->ExceptionClear(); return false; }
    return ok == JNI_TRUE;
}

jobject Place(JNIEnv* env, jobject world, jobject volume, jmethodID entities,
              jobject mode, jmethodID use, jobject player, jobject hand, jobject hit) {
    if (env->PushLocalFrame(8) < 0) return nullptr;
    jclass cls;
    jmethodID method;
    {
        LockGuard guard(s_drainMutex);
        cls = static_cast<jclass>(env->NewLocalRef(s_combat));
        method = s_place;
    }
    jobject query = Reflect(env, world, entities);
    jobject interact = Reflect(env, mode, use);
    jobject result = nullptr;
    if (cls && method && query && interact && !env->ExceptionCheck())
        result = env->CallStaticObjectMethod(cls, method, world, volume, query,
            mode, interact, player, hand, hit);
    return env->PopLocalFrame(result);
}

bool IsLoaded() {
    return s_class != nullptr && s_init != nullptr && s_getSessionInfo != nullptr;
}

void Unload(JNIEnv* env) {
    jclass cls = nullptr;
    jmethodID disarm = nullptr;
    {
        LockGuard guard(s_drainMutex);
        if (s_combat && env) env->DeleteGlobalRef(s_combat);
        ++s_combatGeneration;
        s_retryCombat = {};
        s_combat = nullptr;
        s_attack = s_place = s_canSwapOffhand = nullptr;
        s_applyMoveFix = s_restoreMoveFix = nullptr;
        cls = s_class;
        disarm = s_setNativeDrainArmed;
        s_class = nullptr;
        s_scheduleNativeDrain = nullptr;
        s_setNativeDrainArmed = nullptr;
        s_nativeDrainRegistered = false;
    }
    // Disarm outside s_drainMutex: setNativeDrainArmed waits for an in-flight
    // nativeDrain() to return, and NativeDrainThunk takes s_drainMutex first.
    if (cls && env && disarm) {
        env->CallStaticVoidMethod(cls, disarm, JNI_FALSE);
        if (env->ExceptionCheck()) env->ExceptionClear();
    }
    if (cls && env) env->DeleteGlobalRef(cls);
    ClearIds();
}

// ── Hints ─────────────────────────────────────────────────────────────────────

bool SetHints(JNIEnv* env, const char* mcClassName, const char* sessionClassName) {
    if (!IsLoaded() || !env || !s_hint) return false;
    if (!mcClassName && !sessionClassName) return false;

    jstring mc = mcClassName ? NewAsciiString(env, mcClassName) : nullptr;
    jstring session = sessionClassName ? NewAsciiString(env, sessionClassName) : nullptr;
    if ((mcClassName && !mc) || (sessionClassName && !session)) {
        if (mc) env->DeleteLocalRef(mc);
        if (session) env->DeleteLocalRef(session);
        return false;
    }

    env->CallStaticVoidMethod(s_class, s_hint, mc, session);
    bool ok = !env->ExceptionCheck();
    if (!ok) env->ExceptionClear();
    if (mc) env->DeleteLocalRef(mc);
    if (session) env->DeleteLocalRef(session);
    return ok;
}

bool SetConnectHints(JNIEnv* env, const char* connectClassName,
                     const char* serverAddressClassName, const char* serverDataClassName) {
    if (!IsLoaded() || !env || !s_hintConnect) return false;
    if (!connectClassName && !serverAddressClassName && !serverDataClassName) return false;

    jstring connect = connectClassName ? NewAsciiString(env, connectClassName) : nullptr;
    jstring address = serverAddressClassName ? NewAsciiString(env, serverAddressClassName) : nullptr;
    jstring data = serverDataClassName ? NewAsciiString(env, serverDataClassName) : nullptr;
    if ((connectClassName && !connect) || (serverAddressClassName && !address)
            || (serverDataClassName && !data)) {
        if (connect) env->DeleteLocalRef(connect);
        if (address) env->DeleteLocalRef(address);
        if (data) env->DeleteLocalRef(data);
        return false;
    }

    env->CallStaticVoidMethod(s_class, s_hintConnect, connect, address, data);
    bool ok = !env->ExceptionCheck();
    if (!ok) env->ExceptionClear();
    if (connect) env->DeleteLocalRef(connect);
    if (address) env->DeleteLocalRef(address);
    if (data) env->DeleteLocalRef(data);
    return ok;
}

// ── Calls ─────────────────────────────────────────────────────────────────────

std::string Init(JNIEnv* env) {
    if (!IsLoaded() || !env) return kJniFailure;
    return CallString(env, static_cast<jstring>(
        env->CallStaticObjectMethod(s_class, s_init)));
}

bool GetSessionInfo(JNIEnv* env, SessionInfo& out) {
    out = SessionInfo();
    if (!IsLoaded() || !env) {
        out.error = kJniFailure;
        return false;
    }
    jstring raw = static_cast<jstring>(env->CallStaticObjectMethod(s_class, s_getSessionInfo));
    if (!raw) {
        if (env->ExceptionCheck()) env->ExceptionClear();
        out.error = kJniFailure;
        return false;
    }
    ParseSessionInfo(TakeString(env, raw), out);
    return out.ok;
}

std::string SetSession(JNIEnv* env, const std::string& name,
                       const std::string& uuid, const std::string& token) {
    if (!IsLoaded() || !env) return kJniFailure;
    if (!IsAsciiPrintable(name) || !IsAsciiPrintable(uuid) || !IsAsciiPrintable(token))
        return "error:invalid_session_data";

    jstring jname = NewAsciiString(env, name);
    jstring juuid = NewAsciiString(env, uuid);
    jstring jtoken = NewAsciiString(env, token);
    if (!jname || !juuid || !jtoken) {
        if (jname) env->DeleteLocalRef(jname);
        if (juuid) env->DeleteLocalRef(juuid);
        if (jtoken) env->DeleteLocalRef(jtoken);
        return "error:invalid_session_data";
    }

    jstring result = static_cast<jstring>(
        env->CallStaticObjectMethod(s_class, s_setSession, jname, juuid, jtoken));

    // Drop the credential strings as soon as the call returns.
    env->DeleteLocalRef(jname);
    env->DeleteLocalRef(juuid);
    env->DeleteLocalRef(jtoken);

    return CallString(env, result);
}

std::string RestoreSession(JNIEnv* env) {
    if (!IsLoaded() || !env) return kJniFailure;
    return CallString(env, static_cast<jstring>(
        env->CallStaticObjectMethod(s_class, s_restoreSession)));
}

std::string JoinServer(JNIEnv* env, const std::string& host, int port) {
    if (!IsLoaded() || !env) return kJniFailure;
    if (port < 1 || port > 65535) return "error:invalid_address";

    jstring jhost = NewAsciiString(env, host);
    if (!jhost) return "error:invalid_address";

    jstring result = static_cast<jstring>(
        env->CallStaticObjectMethod(s_class, s_joinServer, jhost, static_cast<jint>(port)));
    env->DeleteLocalRef(jhost);
    return CallString(env, result);
}

bool IsReady(JNIEnv* env) {
    if (!IsLoaded() || !env) return false;
    jboolean ready = env->CallStaticBooleanMethod(s_class, s_isReady);
    if (env->ExceptionCheck()) { env->ExceptionClear(); return false; }
    return ready == JNI_TRUE;
}

// ── Client-thread drain ───────────────────────────────────────────────────────

bool RegisterClientDrainHandler(JNIEnv* env, ClientDrainHandler handler) {
    if (!handler) return false;
    LockGuard guard(s_drainMutex);
    s_drainHandler = handler;
    if (!s_class) return true;  // Load() will bind nativeDrain when it defines the class.
    if (s_nativeDrainRegistered) return true;
    if (!env) return false;
    if (!RegisterNativeDrainLocked(env, s_class)) return false;
    s_nativeDrainRegistered = true;
    return true;
}

bool ScheduleClientDrain(JNIEnv* env) {
    if (!env) return false;
    jclass cls = nullptr;
    jmethodID schedule = nullptr;
    {
        LockGuard guard(s_drainMutex);
        if (s_class && s_scheduleNativeDrain && s_nativeDrainRegistered && s_drainHandler) {
            // Pin the class in this thread's local-ref frame before releasing
            // the mutex: Unload() may delete the global ref before the Java call
            // below returns.
            cls = static_cast<jclass>(env->NewLocalRef(s_class));
            if (env->ExceptionCheck()) {
                env->ExceptionClear();
                cls = nullptr;
            }
            schedule = s_scheduleNativeDrain;
        }
    }
    if (!cls || !schedule) return false;
    const jboolean scheduled = env->CallStaticBooleanMethod(cls, schedule);
    const bool hadException = env->ExceptionCheck() != 0;
    if (hadException) env->ExceptionClear();
    env->DeleteLocalRef(cls);
    return !hadException && scheduled == JNI_TRUE;
}

} // namespace SessionHelperBridge
