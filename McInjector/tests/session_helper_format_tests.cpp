// tests/session_helper_format_tests.cpp
// Guards the SessionSwitcher.getSessionInfo() string contract between
// src/main/java/com/aoko/helper/SessionSwitcher.java and
// src/main/cpp/jni_core/session_helper_bridge.cpp.
//
// Links the real session_helper_bridge.cpp (no JVM is needed: every JNI call goes
// through the JNIEnv function table, which is never dereferenced here) so a format
// drift on either side fails this test instead of silently reporting an empty
// username or the wrong in-world flag.
#include <cstdarg>
#include <cstdio>
#include <cstring>
#include <string>

#include "jni_core/session_helper_bridge.h"

namespace {

int failures = 0;

void Check(const char* raw, bool ok, const char* username, const char* uuid,
           bool inWorld, bool ready, const char* error, bool expectedOk) {
    SessionHelperBridge::SessionInfo info;
    SessionHelperBridge::ParseSessionInfo(raw, info);

    const bool good = info.ok == ok
        && info.username == username
        && info.uuid == uuid
        && info.inWorld == inWorld
        && info.ready == ready
        && info.error == error
        && info.ok == expectedOk;

    std::printf("%s %-58s ok=%d user=[%s] uuid=[%s] inWorld=%d ready=%d err=[%s]\n",
                good ? "PASS" : "FAIL", raw, info.ok ? 1 : 0, info.username.c_str(),
                info.uuid.c_str(), info.inWorld ? 1 : 0, info.ready ? 1 : 0,
                info.error.c_str());
    if (!good) ++failures;
}

// The helper's strings are read as UTF-16 and must reach the reply encoder as real
// UTF-8: GetStringUTFChars (modified UTF-8) plus per-byte escaping produced
// mojibake for any non-ASCII username or diagnostic.
void CheckUtf8Name(const jchar* chars, jsize length, const std::string& expected,
                   const char* label) {
    const std::string actual = SessionHelperBridge::Utf16ToUtf8(chars, length);
    const bool good = actual == expected;
    std::printf("%s %-52s [%s]\n", good ? "PASS" : "FAIL", label, actual.c_str());
    if (!good) ++failures;
}

void CheckUtf8() {
    // ASCII is one byte per unit.
    const jchar ascii[] = { 'N', 'o', 't', 'c', 'h' };
    CheckUtf8Name(ascii, 5, "Notch", "ASCII stays one byte per unit");

    // 'Ü' U+00DC -> C3 9C (two bytes), 'n' U+006E.
    const jchar latin[] = { 0x00DC, 'n' };
    CheckUtf8Name(latin, 2, "\xc3\x9cn", "U+00DC becomes two UTF-8 bytes");

    // U+20AC '€' -> E2 82 AC (three bytes).
    const jchar euro[] = { 0x20AC };
    CheckUtf8Name(euro, 1, "\xe2\x82\xac", "U+20AC becomes three UTF-8 bytes");

    // U+1F600 as a surrogate pair -> F0 9F 98 80 (four bytes, one character).
    const jchar emoji[] = { 0xD83D, 0xDE00 };
    CheckUtf8Name(emoji, 2, "\xf0\x9f\x98\x80", "surrogate pair becomes one 4-byte sequence");

    // A lone high surrogate has no UTF-8 form; U+FFFD instead of invalid bytes.
    const jchar lone[] = { 0xD83D };
    CheckUtf8Name(lone, 1, "\xef\xbf\xbd", "lone surrogate becomes U+FFFD");

    // U+0000 stays a single NUL byte (modified UTF-8 would emit C0 80).
    const jchar nul[] = { 'a', 0x0000, 'b' };
    CheckUtf8Name(nul, 3, std::string("a\0b", 3), "NUL stays one byte");

    CheckUtf8Name(nullptr, 0, "", "null input is empty");
}

// Minimal JNI function table for Load/Unload/ScheduleClientDrain. It records
// the call order and requires ScheduleClientDrain to pass a local class ref
// (not the bare global ref) to CallStaticBooleanMethod.
char kLoaderClassTag;
char kDefinedClassTag;
char kGlobalClassTag;
char kLocalClassTag;
char kByteArrayTag;
char kStringTag;
char kDefineIdTag;
char kLoadIdTag;
char kInitIdTag;
char kSetSessionIdTag;
char kRestoreSessionIdTag;
char kJoinServerIdTag;
char kGetSessionInfoIdTag;
char kIsReadyIdTag;
char kHintIdTag;
char kHintConnectIdTag;
char kScheduleIdTag;
char kSetNativeDrainArmedIdTag;

int g_armTrueCalls;
int g_armFalseCalls;
int g_registerNativesCalls;
int g_newLocalRefCalls;
int g_classLocalDeletedCalls;
int g_deleteGlobalRefCalls;
int g_scheduleCalls;
bool g_globalAlive;
bool g_localAlive;
bool g_globalDeletedBeforeDisarm;
bool g_sawLocalRefInSchedule;
bool g_fakeFailure;

template <typename T>
T AsJniTag(char* tag) {
    return reinterpret_cast<T>(tag);
}

jclass JNICALL FakeFindClass(JNIEnv*, const char* name) {
    if (std::strcmp(name, "java/lang/ClassLoader") != 0) g_fakeFailure = true;
    return AsJniTag<jclass>(&kLoaderClassTag);
}

jmethodID JNICALL FakeGetMethodID(JNIEnv*, jclass, const char* name, const char*) {
    if (std::strcmp(name, "defineClass") == 0) return AsJniTag<jmethodID>(&kDefineIdTag);
    if (std::strcmp(name, "loadClass") == 0) return AsJniTag<jmethodID>(&kLoadIdTag);
    g_fakeFailure = true;
    return nullptr;
}

jbyteArray JNICALL FakeNewByteArray(JNIEnv*, jsize) {
    return AsJniTag<jbyteArray>(&kByteArrayTag);
}

void JNICALL FakeSetByteArrayRegion(JNIEnv*, jbyteArray, jsize, jsize, const jbyte*) {}

jstring JNICALL FakeNewStringUTF(JNIEnv*, const char*) {
    return AsJniTag<jstring>(&kStringTag);
}

jobject JNICALL FakeCallObjectMethodV(JNIEnv*, jobject, jmethodID, va_list) {
    return AsJniTag<jobject>(&kDefinedClassTag);
}

jmethodID JNICALL FakeGetStaticMethodID(JNIEnv*, jclass, const char* name, const char*) {
    if (std::strcmp(name, "init") == 0) return AsJniTag<jmethodID>(&kInitIdTag);
    if (std::strcmp(name, "setSession") == 0) return AsJniTag<jmethodID>(&kSetSessionIdTag);
    if (std::strcmp(name, "restoreSession") == 0) return AsJniTag<jmethodID>(&kRestoreSessionIdTag);
    if (std::strcmp(name, "joinServer") == 0) return AsJniTag<jmethodID>(&kJoinServerIdTag);
    if (std::strcmp(name, "getSessionInfo") == 0) return AsJniTag<jmethodID>(&kGetSessionInfoIdTag);
    if (std::strcmp(name, "isReady") == 0) return AsJniTag<jmethodID>(&kIsReadyIdTag);
    if (std::strcmp(name, "hint") == 0) return AsJniTag<jmethodID>(&kHintIdTag);
    if (std::strcmp(name, "hintConnect") == 0) return AsJniTag<jmethodID>(&kHintConnectIdTag);
    if (std::strcmp(name, "scheduleNativeDrain") == 0) {
        return AsJniTag<jmethodID>(&kScheduleIdTag);
    }
    if (std::strcmp(name, "setNativeDrainArmed") == 0) {
        return AsJniTag<jmethodID>(&kSetNativeDrainArmedIdTag);
    }
    g_fakeFailure = true;
    return nullptr;
}

jobject JNICALL FakeNewGlobalRef(JNIEnv*, jobject ref) {
    if (ref != AsJniTag<jobject>(&kDefinedClassTag)) g_fakeFailure = true;
    g_globalAlive = true;
    return AsJniTag<jobject>(&kGlobalClassTag);
}

void JNICALL FakeDeleteGlobalRef(JNIEnv*, jobject ref) {
    if (ref != AsJniTag<jobject>(&kGlobalClassTag) || !g_globalAlive) g_fakeFailure = true;
    if (g_armFalseCalls == 0) g_globalDeletedBeforeDisarm = true;
    g_globalAlive = false;
    ++g_deleteGlobalRefCalls;
}

jobject JNICALL FakeNewLocalRef(JNIEnv*, jobject ref) {
    ++g_newLocalRefCalls;
    if (ref != AsJniTag<jobject>(&kGlobalClassTag) || !g_globalAlive) {
        g_fakeFailure = true;
        return nullptr;
    }
    g_localAlive = true;
    return AsJniTag<jobject>(&kLocalClassTag);
}

void JNICALL FakeDeleteLocalRef(JNIEnv*, jobject ref) {
    if (ref == AsJniTag<jobject>(&kLocalClassTag)) {
        if (!g_localAlive) g_fakeFailure = true;
        g_localAlive = false;
        ++g_classLocalDeletedCalls;
    }
}

jboolean JNICALL FakeExceptionCheck(JNIEnv*) { return JNI_FALSE; }
void JNICALL FakeExceptionClear(JNIEnv*) {}

void JNICALL FakeCallStaticVoidMethodV(JNIEnv*, jclass cls, jmethodID methodID, va_list args) {
    if (cls != AsJniTag<jclass>(&kGlobalClassTag)
            || methodID != AsJniTag<jmethodID>(&kSetNativeDrainArmedIdTag)) {
        g_fakeFailure = true;
        return;
    }
    const int armed = va_arg(args, int);
    if (armed) ++g_armTrueCalls;
    else ++g_armFalseCalls;
}

jboolean JNICALL FakeCallStaticBooleanMethodV(JNIEnv*, jclass cls, jmethodID methodID,
                                              va_list) {
    ++g_scheduleCalls;
    if (methodID != AsJniTag<jmethodID>(&kScheduleIdTag)) {
        g_fakeFailure = true;
        return JNI_FALSE;
    }
    if (cls == AsJniTag<jclass>(&kLocalClassTag) && g_localAlive) {
        g_sawLocalRefInSchedule = true;
    } else {
        g_fakeFailure = true;
    }
    return JNI_TRUE;
}

jint JNICALL FakeRegisterNatives(JNIEnv*, jclass cls, const JNINativeMethod* methods,
                                 jint count) {
    if (cls != AsJniTag<jclass>(&kGlobalClassTag) || !g_globalAlive || !methods
            || count != 1 || !methods[0].name || !methods[0].signature
            || !methods[0].fnPtr || std::strcmp(methods[0].name, "nativeDrain") != 0
            || std::strcmp(methods[0].signature, "()V") != 0) {
        g_fakeFailure = true;
        return JNI_ERR;
    }
    ++g_registerNativesCalls;
    return JNI_OK;
}

void FakeDrainHandler(JNIEnv*, jclass) {}

void ResetFakeJni() {
    g_armTrueCalls = 0;
    g_armFalseCalls = 0;
    g_registerNativesCalls = 0;
    g_newLocalRefCalls = 0;
    g_classLocalDeletedCalls = 0;
    g_deleteGlobalRefCalls = 0;
    g_scheduleCalls = 0;
    g_globalAlive = false;
    g_localAlive = false;
    g_globalDeletedBeforeDisarm = false;
    g_sawLocalRefInSchedule = false;
    g_fakeFailure = false;
}

void CheckFlag(bool condition, const char* label) {
    std::printf("%s %s\n", condition ? "PASS" : "FAIL", label);
    if (!condition) ++failures;
}

void CheckDrainUnloadLifetime() {
    ResetFakeJni();
    JNINativeInterface_ table;
    std::memset(&table, 0, sizeof(table));
    table.FindClass = &FakeFindClass;
    table.GetMethodID = &FakeGetMethodID;
    table.NewByteArray = &FakeNewByteArray;
    table.SetByteArrayRegion = &FakeSetByteArrayRegion;
    table.NewStringUTF = &FakeNewStringUTF;
    table.CallObjectMethodV = &FakeCallObjectMethodV;
    table.GetStaticMethodID = &FakeGetStaticMethodID;
    table.NewGlobalRef = &FakeNewGlobalRef;
    table.DeleteGlobalRef = &FakeDeleteGlobalRef;
    table.NewLocalRef = &FakeNewLocalRef;
    table.DeleteLocalRef = &FakeDeleteLocalRef;
    table.ExceptionCheck = &FakeExceptionCheck;
    table.ExceptionClear = &FakeExceptionClear;
    table.CallStaticVoidMethodV = &FakeCallStaticVoidMethodV;
    table.CallStaticBooleanMethodV = &FakeCallStaticBooleanMethodV;
    table.RegisterNatives = &FakeRegisterNatives;

    JNIEnv env;
    std::memset(&env, 0, sizeof(env));
    env.functions = &table;

    const bool loaded = SessionHelperBridge::Load(
        &env, AsJniTag<jobject>(&kLoaderClassTag));
    CheckFlag(loaded, "Load succeeds through the fake JNI table");
    CheckFlag(g_armTrueCalls == 1, "Load arms the helper before publishing s_class");
    CheckFlag(!SessionHelperBridge::ScheduleClientDrain(&env),
              "Schedule before handler registration returns false");
    CheckFlag(SessionHelperBridge::RegisterClientDrainHandler(&env, FakeDrainHandler),
              "RegisterClientDrainHandler binds nativeDrain");
    CheckFlag(g_registerNativesCalls == 1, "nativeDrain registered once");

    CheckFlag(SessionHelperBridge::ScheduleClientDrain(&env),
              "ScheduleClientDrain succeeds while loaded");
    CheckFlag(g_newLocalRefCalls == 1 && g_sawLocalRefInSchedule,
              "Schedule pins the class with a local ref before calling Java");
    CheckFlag(!g_localAlive && g_classLocalDeletedCalls == 1,
              "Schedule releases its local class ref");

    SessionHelperBridge::Unload(&env);
    CheckFlag(g_armFalseCalls == 1, "Unload disarms the helper");
    CheckFlag(!g_globalDeletedBeforeDisarm,
              "Unload disarms before deleting the class global ref");
    CheckFlag(g_deleteGlobalRefCalls == 1 && !g_globalAlive,
              "Unload deletes the class global ref once");
    const int scheduleCallsBefore = g_scheduleCalls;
    CheckFlag(!SessionHelperBridge::ScheduleClientDrain(&env),
              "ScheduleClientDrain returns false after Unload");
    CheckFlag(g_scheduleCalls == scheduleCallsBefore,
              "post-Unload schedule does not touch the JVM");
    SessionHelperBridge::Unload(&env);
    CheckFlag(g_deleteGlobalRefCalls == 1 && g_armFalseCalls == 1,
              "second Unload is a no-op");
    CheckFlag(!g_fakeFailure, "fake JNI observed only the expected call order");
}

} // namespace

int main() {
    // getSessionInfo() success: "ok|username|uuid|inWorld|ready".
    Check("ok|Notch|069a79f444e94726a5befca90e38aaf5|false|true",
          true, "Notch", "069a79f444e94726a5befca90e38aaf5", false, true, "", true);
    Check("ok|Notch|069a79f4-44e9-4726-a5be-fca90e38aaf5|true|true",
          true, "Notch", "069a79f4-44e9-4726-a5be-fca90e38aaf5", true, true, "", true);
    // Null session object: empty name and uuid, flags intact.
    Check("ok|||false|true", true, "", "", false, true, "", true);

    // getSessionInfo() failure: "error|message|inWorld|ready".
    Check("error|Minecraft class not found|false|false",
          false, "", "", false, false, "Minecraft class not found", false);
    Check("error|session/user field failed structural validation|false|false",
          false, "", "", false, false, "session/user field failed structural validation", false);
    // A describeThrowable chain may itself contain '|'.
    Check("error|init failed: Foo: a|b caused by Bar|false|false",
          false, "", "", false, false, "init failed: Foo: a|b caused by Bar", false);
    // Too few fields: everything after the kind is the diagnostic.
    Check("error|no flags here", false, "", "", false, false, "no flags here", false);
    // No separator at all: fail closed, the whole string becomes the diagnostic.
    Check("ok", false, "", "", false, false, "ok", false);
    Check("", false, "", "", false, false, "error:jni_exception", false);

    CheckUtf8();
    CheckDrainUnloadLifetime();

    if (failures == 0) {
        std::printf("session_helper_format_tests: all checks passed.\n");
        return 0;
    }
    std::fprintf(stderr, "session_helper_format_tests: %d failure(s).\n", failures);
    return 1;
}
