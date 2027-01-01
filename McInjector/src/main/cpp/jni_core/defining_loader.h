#pragma once
#include <jni.h>

namespace lc {

// A worker's context loader may not see Minecraft's dependencies. Returns a
// local reference, or null for a bootstrap class or failed lookup.
inline jobject DefiningLoader(JNIEnv* env, jobject instance) {
    jclass type = env->GetObjectClass(instance);
    if (env->ExceptionCheck() || !type) { env->ExceptionClear(); return nullptr; }
    jclass cls = env->GetObjectClass(type);
    jobject loader = nullptr;
    if (!env->ExceptionCheck() && cls) {
        jmethodID getLoader = env->GetMethodID(cls, "getClassLoader", "()Ljava/lang/ClassLoader;");
        if (!env->ExceptionCheck() && getLoader)
            loader = env->CallObjectMethod(type, getLoader);
    }
    if (env->ExceptionCheck()) { env->ExceptionClear(); loader = nullptr; }
    if (cls) env->DeleteLocalRef(cls);
    env->DeleteLocalRef(type);
    return loader;
}

} // namespace lc
