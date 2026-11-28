#pragma once
// jni_core/class_hints.h
// Runtime class-name hints for the embedded SessionSwitcher, resolved through JVMTI
// over the classes the client actually loaded.
//
// SessionSwitcher only guesses names: it tries the official, Yarn, MCP and a few
// obfuscated spellings and validates whatever it finds. That is enough when the
// client happens to match a guess, and it silently falls back to "connect path not
// found" when it does not - the normal case on a 1.8.9 notch client
// (ave/avm/awz/bdd/bde) and on some 26.x interim clients. The reference
// implementation (lunar-cookies Bridge/bridge.cpp, DiscoverClassHints) never
// guesses: it scans the loaded classes, keeps the names this client really uses for
// Minecraft, the session/user class, the connect screen, the address and the server
// entry, and pushes them into the helper through hint()/hintConnect().
//
// This header is that scan, shared by both bridges.

#include <jni.h>
#include <jvmti.h>
#include <cstring>
#include <string>

#include "session_helper_bridge.h"

namespace ClassHints {
namespace detail {

inline std::string SignatureToDotName(const char* signature) {
    if (!signature) return std::string();
    std::string name(signature);
    if (!name.empty() && name[0] == 'L') name.erase(0, 1);
    if (!name.empty() && name.back() == ';') name.pop_back();
    for (std::size_t i = 0; i < name.size(); ++i) {
        if (name[i] == '/') name[i] = '.';
    }
    return name;
}

// A namespaced name is a real (or remapped) class name; a bare one is the notch
// spelling an obfuscated client uses. Prefer the namespaced one so a client that has
// both keeps the same answer as the helper's own fast paths.
inline void PreferName(std::string* slot, const std::string& candidate) {
    if (!slot || candidate.empty()) return;
    if (slot->empty() || (slot->find('.') == std::string::npos
                          && candidate.find('.') != std::string::npos)) {
        *slot = candidate;
    }
}

inline bool Matches(const char* signature, const char* const* candidates) {
    if (!signature || !candidates) return false;
    for (int i = 0; candidates[i]; ++i) {
        if (std::strcmp(signature, candidates[i]) == 0) return true;
    }
    return false;
}

inline bool Contains(const char* signature, const char* const* fragments) {
    if (!signature || !fragments) return false;
    for (int i = 0; fragments[i]; ++i) {
        if (std::strstr(signature, fragments[i])) return true;
    }
    return false;
}

struct Resolved {
    std::string mc;
    std::string session;
    std::string connect;
    std::string address;
    std::string data;

    bool operator==(const Resolved& other) const {
        return mc == other.mc && session == other.session && connect == other.connect
            && address == other.address && data == other.data;
    }
};

inline Resolved& LastApplied() { static Resolved s_last; return s_last; }
inline bool& Applied() { static bool s_applied = false; return s_applied; }

// Same spellings the helper's own resolvers accept: official, Yarn, MCP, Spigot and
// the notch names of the 1.8.9/1.12/1.21 obfuscation generations.
inline const char* const* MinecraftNames() {
    static const char* const names[] = {
        "Lnet/minecraft/client/Minecraft;",
        "Lnet/minecraft/client/MinecraftClient;",
        "Lnet/minecraft/class_310;",
        "Lave;",
        nullptr
    };
    return names;
}

inline const char* const* SessionNames() {
    static const char* const names[] = {
        "Lnet/minecraft/client/User;",
        "Lnet/minecraft/client/session/Session;",
        "Lnet/minecraft/util/Session;",
        "Lnet/minecraft/class_320;",
        "Lavm;",
        "Lbhc;",
        "Lbhl;",
        "Lbhm;",
        nullptr
    };
    return names;
}

// Connect screens, server addresses and server entries are matched by fragment: the
// package moved between 1.8.9, 1.21 and 26.x, the simple name did not. The trailing
// ';' keeps inner classes (ConnectScreen$1, ServerData$Type) out.
inline const char* const* ConnectFragments() {
    static const char* const names[] = {
        "ConnectScreen;",
        "GuiConnecting;",
        "Lnet/minecraft/class_412;",
        "Lawz;",
        nullptr
    };
    return names;
}

inline const char* const* AddressNames() {
    static const char* const names[] = {
        "Lnet/minecraft/client/multiplayer/resolver/ServerAddress;",
        "Lnet/minecraft/client/multiplayer/ServerAddress;",
        "Lnet/minecraft/class_3899;",
        "Lnet/minecraft/class_639;",
        "Lbdd;",
        nullptr
    };
    return names;
}

inline const char* const* DataFragments() {
    static const char* const names[] = {
        "ServerData;",
        "ServerInfo;",
        "Lnet/minecraft/class_642;",
        "Lbde;",
        "Lbno;",
        nullptr
    };
    return names;
}

} // namespace detail

// Scan the loaded classes and hand the helper the names this client uses. Cheap
// enough for a discovery pass, far too expensive for a frame: call it from the
// mapping discovery path only. Repeats are no-ops until a resolved name changes.
inline bool Install(JNIEnv* env, jvmtiEnv* jvmti) {
    if (!env || !jvmti || !SessionHelperBridge::IsLoaded()) return false;

    jint count = 0;
    jclass* classes = nullptr;
    if (jvmti->GetLoadedClasses(&count, &classes) != JVMTI_ERROR_NONE || !classes) return false;

    // One local ref per class is deleted below; keep the table from overflowing on a
    // heavily modded client that loads tens of thousands of classes.
    if (env->EnsureLocalCapacity(count > 512 ? 512 : count) != JNI_OK) {
        if (env->ExceptionCheck()) env->ExceptionClear();
    }

    detail::Resolved found;
    for (jint i = 0; i < count; ++i) {
        char* signature = nullptr;
        if (jvmti->GetClassSignature(classes[i], &signature, nullptr) != JVMTI_ERROR_NONE
                || !signature) {
            env->DeleteLocalRef(classes[i]);
            continue;
        }
        if (detail::Matches(signature, detail::MinecraftNames())) {
            detail::PreferName(&found.mc, detail::SignatureToDotName(signature));
        }
        if (detail::Matches(signature, detail::SessionNames())) {
            detail::PreferName(&found.session, detail::SignatureToDotName(signature));
        }
        if (detail::Contains(signature, detail::ConnectFragments())) {
            detail::PreferName(&found.connect, detail::SignatureToDotName(signature));
        }
        if (detail::Matches(signature, detail::AddressNames())) {
            detail::PreferName(&found.address, detail::SignatureToDotName(signature));
        }
        if (detail::Contains(signature, detail::DataFragments())) {
            detail::PreferName(&found.data, detail::SignatureToDotName(signature));
        }
        jvmti->Deallocate(reinterpret_cast<unsigned char*>(signature));
        env->DeleteLocalRef(classes[i]);
    }
    jvmti->Deallocate(reinterpret_cast<unsigned char*>(classes));

    if (found.mc.empty() && found.session.empty() && found.connect.empty()
            && found.address.empty() && found.data.empty()) {
        return false;
    }

    // hint() and hintConnect() are static synchronized in the helper; a session
    // command can hold that monitor across its 4 s game-thread await, so only call
    // into Java when the resolved set actually changed.
    detail::Resolved& last = detail::LastApplied();
    bool& applied = detail::Applied();
    if (applied && last == found) return false;

    if (!found.mc.empty() || !found.session.empty()) {
        SessionHelperBridge::SetHints(env,
            found.mc.empty() ? nullptr : found.mc.c_str(),
            found.session.empty() ? nullptr : found.session.c_str());
    }
    if (!found.connect.empty() || !found.address.empty() || !found.data.empty()) {
        SessionHelperBridge::SetConnectHints(env,
            found.connect.empty() ? nullptr : found.connect.c_str(),
            found.address.empty() ? nullptr : found.address.c_str(),
            found.data.empty() ? nullptr : found.data.c_str());
    }

    last = found;
    applied = true;
    return true;
}

// Forget the last applied set so the next Install() re-hints even when the resolved
// names are unchanged. Call from a teardown that dropped the helper's caches.
inline void Reset() {
    detail::LastApplied() = detail::Resolved();
    detail::Applied() = false;
}

// The class loader that defined Minecraft, as a new global reference the caller owns.
// That loader is the only one guaranteed to see the game's classes; the context class
// loader of a modded or launcher-wrapped client sometimes cannot, and a helper defined
// into it then fails to resolve Minecraft at all. The reference ranks the game class's
// own loader first for the same reason (lunar-cookies DiscoverClassLoaderCandidates,
// tier 0). Returns nullptr when the game class is not loaded yet.
inline jobject FindGameClassLoader(JNIEnv* env, jvmtiEnv* jvmti) {
    if (!env || !jvmti) return nullptr;

    jint count = 0;
    jclass* classes = nullptr;
    if (jvmti->GetLoadedClasses(&count, &classes) != JVMTI_ERROR_NONE || !classes) return nullptr;

    jobject result = nullptr;
    for (jint i = 0; i < count && !result; ++i) {
        char* signature = nullptr;
        if (jvmti->GetClassSignature(classes[i], &signature, nullptr) == JVMTI_ERROR_NONE
                && signature && detail::Matches(signature, detail::MinecraftNames())) {
            jobject loader = nullptr;
            if (jvmti->GetClassLoader(classes[i], &loader) == JVMTI_ERROR_NONE && loader) {
                result = env->NewGlobalRef(loader);
                env->DeleteLocalRef(loader);
            }
        }
        if (signature) jvmti->Deallocate(reinterpret_cast<unsigned char*>(signature));
        env->DeleteLocalRef(classes[i]);
    }
    jvmti->Deallocate(reinterpret_cast<unsigned char*>(classes));
    return result;
}

} // namespace ClassHints
