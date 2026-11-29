#pragma once
// jni_core/lookup.h
// The "try each candidate name until one resolves" JNI lookup, in one place.
//
// Every helper takes the cache cell plus the candidate names in the order the
// caller wrote them, tries index 0 first, and clears the pending JNI exception
// after each failed candidate - the exact shape of the hand-written loop it
// replaces:
//
//     for (int i = 0; names[i] && !cache; ++i) {
//         cache = env->GetFieldID(cls, names[i], sig);
//         if (env->ExceptionCheck()) { env->ExceptionClear(); cache = nullptr; }
//     }
//
// Three rules this header exists to keep:
//   * candidate order is the caller's order. Never sorted, deduped or reordered:
//     the 1.8.9 Yarn name comes first and the obfuscated fallback after it.
//   * JNIEnv* stays a parameter. It is thread-local, so nothing here stores it.
//   * no side effects. A helper writes the cache cell and nothing else. A site
//     that logs, records a resolved name, or picks between two cache cells keeps
//     its own loop.
//
// The helpers return early when the cache is already set, so replacing the
// enclosing `if (!cache)` guard with a plain call keeps the call sequence
// identical: a cached id costs zero JNI calls either way. A null env or cls
// resolves to "not found" without touching the JVM, which is what the enclosing
// `if (cls && ...)` / `for (int i = 0; pc && ...)` guards did before.

#include <jni.h>
#include <initializer_list>

namespace lc {

// Field on an instance class. names stay in the caller's order.
inline jfieldID EnsureFieldID(JNIEnv* env, jclass cls, jfieldID* cache,
                              std::initializer_list<const char*> names, const char* sig) {
    if (!cache) return nullptr;
    if (*cache) return *cache;
    if (!env || !cls) return nullptr;
    for (const char* name : names) {
        if (!name) break;
        jfieldID id = env->GetFieldID(cls, name, sig);
        if (env->ExceptionCheck()) { env->ExceptionClear(); id = nullptr; }
        if (id) { *cache = id; break; }
    }
    return *cache;
}

// Static field on a class. names stay in the caller's order.
inline jfieldID EnsureStaticFieldID(JNIEnv* env, jclass cls, jfieldID* cache,
                                    std::initializer_list<const char*> names, const char* sig) {
    if (!cache) return nullptr;
    if (*cache) return *cache;
    if (!env || !cls) return nullptr;
    for (const char* name : names) {
        if (!name) break;
        jfieldID id = env->GetStaticFieldID(cls, name, sig);
        if (env->ExceptionCheck()) { env->ExceptionClear(); id = nullptr; }
        if (id) { *cache = id; break; }
    }
    return *cache;
}

// The name x signature cross product for fields: for each name in order, try
// every signature in order. Both lists keep the caller's order. Used where the
// same field is looked up under a deobfuscated descriptor and an obfuscated one,
// e.g. Minecraft.level typed as class_638, ClientLevel or Level.
inline jfieldID EnsureFieldIDAnySig(JNIEnv* env, jclass cls, jfieldID* cache,
                                    std::initializer_list<const char*> names,
                                    std::initializer_list<const char*> sigs) {
    if (!cache) return nullptr;
    if (*cache) return *cache;
    if (!env || !cls) return nullptr;
    for (const char* name : names) {
        if (!name) break;
        for (const char* sig : sigs) {
            if (!sig) break;
            jfieldID id = env->GetFieldID(cls, name, sig);
            if (env->ExceptionCheck()) { env->ExceptionClear(); id = nullptr; }
            if (id) { *cache = id; return *cache; }
        }
    }
    return *cache;
}

// The same cross product for a static field on a class.
inline jfieldID EnsureStaticFieldIDAnySig(JNIEnv* env, jclass cls, jfieldID* cache,
                                          std::initializer_list<const char*> names,
                                          std::initializer_list<const char*> sigs) {
    if (!cache) return nullptr;
    if (*cache) return *cache;
    if (!env || !cls) return nullptr;
    for (const char* name : names) {
        if (!name) break;
        for (const char* sig : sigs) {
            if (!sig) break;
            jfieldID id = env->GetStaticFieldID(cls, name, sig);
            if (env->ExceptionCheck()) { env->ExceptionClear(); id = nullptr; }
            if (id) { *cache = id; return *cache; }
        }
    }
    return *cache;
}

// Method on an instance class. names stay in the caller's order.
inline jmethodID EnsureMethodID(JNIEnv* env, jclass cls, jmethodID* cache,
                                std::initializer_list<const char*> names, const char* sig) {
    if (!cache) return nullptr;
    if (*cache) return *cache;
    if (!env || !cls) return nullptr;
    for (const char* name : names) {
        if (!name) break;
        jmethodID id = env->GetMethodID(cls, name, sig);
        if (env->ExceptionCheck()) { env->ExceptionClear(); id = nullptr; }
        if (id) { *cache = id; break; }
    }
    return *cache;
}

// Static method on a class. names stay in the caller's order.
inline jmethodID EnsureStaticMethodID(JNIEnv* env, jclass cls, jmethodID* cache,
                                      std::initializer_list<const char*> names, const char* sig) {
    if (!cache) return nullptr;
    if (*cache) return *cache;
    if (!env || !cls) return nullptr;
    for (const char* name : names) {
        if (!name) break;
        jmethodID id = env->GetStaticMethodID(cls, name, sig);
        if (env->ExceptionCheck()) { env->ExceptionClear(); id = nullptr; }
        if (id) { *cache = id; break; }
    }
    return *cache;
}

// The name x signature cross product: for each name in order, try every signature
// in order. Both lists keep the caller's order. Used where the same member is
// looked up under a deobfuscated descriptor and an obfuscated one, e.g.
// Scoreboard.getTeam(String) returning ScorePlayerTeam vs aul.
inline jmethodID EnsureMethodIDAnySig(JNIEnv* env, jclass cls, jmethodID* cache,
                                      std::initializer_list<const char*> names,
                                      std::initializer_list<const char*> sigs) {
    if (!cache) return nullptr;
    if (*cache) return *cache;
    if (!env || !cls) return nullptr;
    for (const char* name : names) {
        if (!name) break;
        for (const char* sig : sigs) {
            if (!sig) break;
            jmethodID id = env->GetMethodID(cls, name, sig);
            if (env->ExceptionCheck()) { env->ExceptionClear(); id = nullptr; }
            if (id) { *cache = id; return *cache; }
        }
    }
    return *cache;
}

} // namespace lc
