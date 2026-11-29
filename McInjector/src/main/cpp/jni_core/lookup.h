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
//
// Calamus gen2 (Ornithe 1.8.9)
// ----------------------------
// A Calamus gen2 client renamed every class, field and method to a stable hash,
// so the MCP and Notch spellings the callers pass exist nowhere in its metadata.
// TryCandidate() rewrites them through calamus189:: before the very same loop
// runs, which means every lookup in the bridge is translated at this one point
// instead of at each of the several hundred call sites. The rewrite is inert
// until calamus189::Active() is set, so a Vanilla Notch, Forge/MCP, Lunar,
// Badlion or 26.x client runs exactly the loop it ran before: one extra branch
// per candidate, no allocation, no extra JNI call. Only a Calamus client pays for
// the rewrite, and only once per lookup site, because every caller caches the id.

#include <jni.h>
#include <algorithm>
#include <cstring>
#include <initializer_list>
#include <string>

#include "calamus_189.h"

namespace lc {

namespace detail {

// Calamus gen2 resolves one spelling to every hash the table holds for that name,
// and the widest such list is emitted as kMaxMemberCandidates (getName answers 17
// hashes, getUnlocalizedName 19, getBlock 5, the field name 51). Sizing the buffer
// from the table is what keeps a candidate from being dropped: a fixed 4 truncated
// 28 of those keys, so a lookup whose hash sat past the fourth could only fail.
constexpr std::size_t kMaxCandidates = calamus189::detail::kMaxMemberCandidates;

// The name behind a jclass, used only to order candidates: the class a lookup runs
// on answers a member with its own hash first, which is what stops a superclass
// field from being returned for a subclass one. Reflection here costs two JNI calls
// on a path that runs once per lookup site (every caller caches the id), and any
// failure returns an empty name so the caller keeps the table order.
inline std::string ClassNameOf(JNIEnv* env, jclass cls) {
    if (!env || !cls) return std::string();
    jclass classClass = env->FindClass("java/lang/Class");
    if (!classClass) {
        if (env->ExceptionCheck()) env->ExceptionClear();
        return std::string();
    }
    jmethodID getName = env->GetMethodID(classClass, "getName", "()Ljava/lang/String;");
    if (!getName) {
        if (env->ExceptionCheck()) env->ExceptionClear();
        env->DeleteLocalRef(classClass);
        return std::string();
    }
    std::string name;
    jstring text = (jstring)env->CallObjectMethod(cls, getName);
    if (env->ExceptionCheck()) {
        env->ExceptionClear();
        text = nullptr;
    }
    if (text) {
        const char* chars = env->GetStringUTFChars(text, nullptr);
        if (chars) {
            name = chars;
            env->ReleaseStringUTFChars(text, chars);
        }
        env->DeleteLocalRef(text);
    }
    env->DeleteLocalRef(classClass);
    return name;
}

// One (name, descriptor) attempt, rewritten for the active mapping generation.
// `try_one` performs the actual JNI call and reports whether it resolved. When
// translation is off this calls try_one exactly once with the caller's own
// spelling, which is what keeps the non-Calamus path byte-for-byte unchanged.
template <typename TryOne>
inline bool TryCandidate(JNIEnv* env, jclass cls, const char* name, const char* sig, bool method,
                         TryOne try_one) {
    if (!calamus189::Active()) return try_one(name, sig);

    const std::string descriptor = calamus189::TranslateDescriptor(sig);
    const char* candidates[kMaxCandidates];
    std::size_t count = calamus189::MemberCandidates(name, descriptor.c_str(), method,
                                                    candidates, kMaxCandidates);
    if (count > 1) {
        // Several classes spell this member the same way. Put the rows declared on
        // the class being queried first so the first try is the one the caller
        // meant: a superclass shadow of the same name and descriptor cannot win.
        const std::string owner = ClassNameOf(env, cls);
        if (!owner.empty()) {
            count = calamus189::MemberCandidates(name, descriptor.c_str(), method,
                                                 candidates, kMaxCandidates, owner.c_str());
        }
    }
    if (count == 0) {
        // Not a renamed member - a constructor, an enum's values(), Object's
        // toString() - but its descriptor still carries game classes.
        return try_one(name, descriptor.c_str());
    }
    for (std::size_t i = 0; i < count; ++i) {
        if (try_one(candidates[i], descriptor.c_str())) return true;
    }
    // Last resort: the caller's own spelling against the rewritten descriptor. A
    // name can be a Calamus member on one class and an ordinary name on another -
    // "name" belongs to a GameProfile as much as to a 1.8.9 class - and the
    // translated candidates above would all miss for the ordinary one. One extra
    // failed call on a path that is already about to report "not found", and the
    // JDK and authlib lookups keep working.
    return try_one(name, descriptor.c_str());
}

// Same attempt for a lookup that carries no descriptor of its own (FindClass).
inline const char* TranslateClassForLookup(const char* name) {
    return calamus189::TranslateClass(name);
}

} // namespace detail

// Field on an instance class. names stay in the caller's order.
inline jfieldID EnsureFieldID(JNIEnv* env, jclass cls, jfieldID* cache,
                              std::initializer_list<const char*> names, const char* sig) {
    if (!cache) return nullptr;
    if (*cache) return *cache;
    if (!env || !cls) return nullptr;
    for (const char* name : names) {
        if (!name) break;
        jfieldID id = nullptr;
        const bool found = detail::TryCandidate(env, cls, name, sig, false,
            [&](const char* candidate, const char* descriptor) {
                id = env->GetFieldID(cls, candidate, descriptor);
                if (env->ExceptionCheck()) { env->ExceptionClear(); id = nullptr; }
                return id != nullptr;
            });
        if (found) { *cache = id; break; }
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
        jfieldID id = nullptr;
        const bool found = detail::TryCandidate(env, cls, name, sig, false,
            [&](const char* candidate, const char* descriptor) {
                id = env->GetStaticFieldID(cls, candidate, descriptor);
                if (env->ExceptionCheck()) { env->ExceptionClear(); id = nullptr; }
                return id != nullptr;
            });
        if (found) { *cache = id; break; }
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
            jfieldID id = nullptr;
            const bool found = detail::TryCandidate(env, cls, name, sig, false,
                [&](const char* candidate, const char* descriptor) {
                    id = env->GetFieldID(cls, candidate, descriptor);
                    if (env->ExceptionCheck()) { env->ExceptionClear(); id = nullptr; }
                    return id != nullptr;
                });
            if (found) { *cache = id; return *cache; }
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
            jfieldID id = nullptr;
            const bool found = detail::TryCandidate(env, cls, name, sig, false,
                [&](const char* candidate, const char* descriptor) {
                    id = env->GetStaticFieldID(cls, candidate, descriptor);
                    if (env->ExceptionCheck()) { env->ExceptionClear(); id = nullptr; }
                    return id != nullptr;
                });
            if (found) { *cache = id; return *cache; }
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
        jmethodID id = nullptr;
        const bool found = detail::TryCandidate(env, cls, name, sig, true,
            [&](const char* candidate, const char* descriptor) {
                id = env->GetMethodID(cls, candidate, descriptor);
                if (env->ExceptionCheck()) { env->ExceptionClear(); id = nullptr; }
                return id != nullptr;
            });
        if (found) { *cache = id; break; }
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
        jmethodID id = nullptr;
        const bool found = detail::TryCandidate(env, cls, name, sig, true,
            [&](const char* candidate, const char* descriptor) {
                id = env->GetStaticMethodID(cls, candidate, descriptor);
                if (env->ExceptionCheck()) { env->ExceptionClear(); id = nullptr; }
                return id != nullptr;
            });
        if (found) { *cache = id; break; }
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
            jmethodID id = nullptr;
            const bool found = detail::TryCandidate(env, cls, name, sig, true,
                [&](const char* candidate, const char* descriptor) {
                    id = env->GetMethodID(cls, candidate, descriptor);
                    if (env->ExceptionCheck()) { env->ExceptionClear(); id = nullptr; }
                    return id != nullptr;
                });
            if (found) { *cache = id; return *cache; }
        }
    }
    return *cache;
}

// The single-shot lookups, for the call sites that name one member and keep the
// result in a local instead of a cache cell. They behave like the raw JNIEnv call
// except that the Calamus gen2 rewrite happens first and a failure clears the
// pending exception, which is what the `if (env->ExceptionCheck())` dance after
// each of those sites did by hand.
inline jfieldID FieldID(JNIEnv* env, jclass cls, const char* name, const char* sig) {
    if (!env || !cls || !name || !sig) return nullptr;
    jfieldID id = nullptr;
    detail::TryCandidate(env, cls, name, sig, false, [&](const char* candidate, const char* descriptor) {
        id = env->GetFieldID(cls, candidate, descriptor);
        if (env->ExceptionCheck()) { env->ExceptionClear(); id = nullptr; }
        return id != nullptr;
    });
    return id;
}

inline jfieldID StaticFieldID(JNIEnv* env, jclass cls, const char* name, const char* sig) {
    if (!env || !cls || !name || !sig) return nullptr;
    jfieldID id = nullptr;
    detail::TryCandidate(env, cls, name, sig, false, [&](const char* candidate, const char* descriptor) {
        id = env->GetStaticFieldID(cls, candidate, descriptor);
        if (env->ExceptionCheck()) { env->ExceptionClear(); id = nullptr; }
        return id != nullptr;
    });
    return id;
}

inline jmethodID MethodID(JNIEnv* env, jclass cls, const char* name, const char* sig) {
    if (!env || !cls || !name || !sig) return nullptr;
    jmethodID id = nullptr;
    detail::TryCandidate(env, cls, name, sig, true, [&](const char* candidate, const char* descriptor) {
        id = env->GetMethodID(cls, candidate, descriptor);
        if (env->ExceptionCheck()) { env->ExceptionClear(); id = nullptr; }
        return id != nullptr;
    });
    return id;
}

inline jmethodID StaticMethodID(JNIEnv* env, jclass cls, const char* name, const char* sig) {
    if (!env || !cls || !name || !sig) return nullptr;
    jmethodID id = nullptr;
    detail::TryCandidate(env, cls, name, sig, true, [&](const char* candidate, const char* descriptor) {
        id = env->GetStaticMethodID(cls, candidate, descriptor);
        if (env->ExceptionCheck()) { env->ExceptionClear(); id = nullptr; }
        return id != nullptr;
    });
    return id;
}

// FindClass for a game class. Java, JDK and LWJGL names are not in the Calamus
// table and reach FindClass unchanged, so this is safe for every caller; it
// exists so the game-class sites do not each have to remember the rewrite.
inline jclass FindClass(JNIEnv* env, const char* name) {
    if (!env || !name) return nullptr;
    jclass cls = env->FindClass(detail::TranslateClassForLookup(name));
    if (env->ExceptionCheck()) { env->ExceptionClear(); cls = nullptr; }
    return cls;
}

} // namespace lc
