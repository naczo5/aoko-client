#include <jni.h>
#include "freecam_bytecode.h"

extern "C" JNIEXPORT jbyteArray JNICALL Java_MoveFixTest_transform(
    JNIEnv* env, jclass, jbyteArray bytes, jboolean keyboard) {
    std::vector<unsigned char> data(env->GetArrayLength(bytes));
    env->GetByteArrayRegion(bytes, 0, data.size(), reinterpret_cast<jbyte*>(data.data()));
    if (env->ExceptionCheck()) return nullptr;
    if (!keyboard) {
        for (const char* method : {"sendPosition", "tick"}) {
            auto result = cfinject::InjectVoidMethodCallbackAtEntry(data.data(), data.size(),
                {method}, std::string(method) == "tick" ? "lc/aoko/NativeTickHook" :
                "lc/aoko/NativeWalkingHook", "onEntry");
            if (!result.ok) return nullptr;
            data.swap(result.bytes);
        }
    }
    auto result = freecam_bc::InjectThisBeforeReturns(data.data(), data.size(),
        {keyboard ? "tick" : "sendPosition"}, [](const std::string& desc) { return desc == "()V"; },
        keyboard ? "lc/aoko/NativeMoveFix" : "lc/aoko/NativeWalkingExit", keyboard ? "onSample" : "onExit", keyboard);
    if (!result.ok || result.injectedMethods != 1) return nullptr;
    jbyteArray out = env->NewByteArray(result.bytes.size());
    if (out) env->SetByteArrayRegion(out, 0, result.bytes.size(), reinterpret_cast<jbyte*>(result.bytes.data()));
    return out;
}
