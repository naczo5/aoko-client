#pragma once
// jni_core/scoped_env.h
// Thread-lifetime JNI env: ask the VM for this thread's env on every call, attach
// only when the thread really is detached.
// Usage:
//   JNIEnv* env = JniEnv::Get(g_jvm);   // authoritative env for this thread
//   JniEnv::DetachThisThread(g_jvm);     // call at thread exit (worker threads only)
//
// The env is never handed out from the thread cache without asking the VM first.
// A JNIEnv* belongs to one *attachment* of one thread: DetachCurrentThread frees it
// with the JVM-side Thread object, and any later use of the stale pointer reads a
// freed JNI function table. That is a hard access violation inside the JNI call
// itself - bridge_261.dll faulted at the `mov 0x538(%rax)` in
// JNIEnv_::NewStringUTF (offset 0x1af7a7 of the 2026-11-25 build) because the
// worker thread cached its env during discovery, detached afterwards, and then used
// the cached value for the first account/server command.
//
// The reference implementation (lunar-cookies Bridge/bridge.cpp, AttachEnv())
// re-asks the VM before every command for exactly this reason. GetEnv() is a
// per-thread lookup: one virtual call, no locking, no attach.

#include <jni.h>
#include <windows.h>

namespace JniEnv {

namespace detail {
    // Env recorded when this thread attaches, for diagnostics only: Get() never reads it
    // back, it asks the VM again on every call.
    inline DWORD& TlsSlot() {
        static DWORD s_slot = []{ DWORD d = TlsAlloc(); return d; }();
        return s_slot;
    }

    // 1 when this thread was attached by Get()/AttachThisThread(). Only such an
    // attachment may be detached again: detaching a JVM-owned thread (the render
    // thread, a JVMTI callback thread) is a fatal JVM error.
    inline DWORD& OwnSlot() {
        static DWORD s_slot = []{ DWORD d = TlsAlloc(); return d; }();
        return s_slot;
    }

    inline void Remember(JNIEnv* env) {
        const DWORD slot = TlsSlot();
        if (slot != TLS_OUT_OF_INDEXES) TlsSetValue(slot, env);
    }

    inline void MarkOwned() {
        const DWORD slot = OwnSlot();
        if (slot != TLS_OUT_OF_INDEXES) TlsSetValue(slot, reinterpret_cast<void*>(1));
    }

    inline bool Owned() {
        const DWORD slot = OwnSlot();
        if (slot == TLS_OUT_OF_INDEXES) return false;
        return TlsGetValue(slot) != nullptr;
    }

    inline void Forget() {
        const DWORD slot = TlsSlot();
        if (slot != TLS_OUT_OF_INDEXES) TlsSetValue(slot, nullptr);
        const DWORD own = OwnSlot();
        if (own != TLS_OUT_OF_INDEXES) TlsSetValue(own, nullptr);
    }
} // namespace detail

inline jint AttachWorker(JavaVM* jvm, void** env, void* args) {
#ifdef __linux__
    // A launch-time agent must not keep the JVM alive after the game exits.
    return jvm->AttachCurrentThreadAsDaemon(env, args);
#else
    return jvm->AttachCurrentThread(env, args);
#endif
}

// Returns the calling thread’s environment, attaching only when needed.
inline JNIEnv* Get(JavaVM* jvm) {
    if (!jvm) return nullptr;

    JNIEnv* env = nullptr;
    const jint rc = jvm->GetEnv(reinterpret_cast<void**>(&env), JNI_VERSION_1_8);
    // Already attached: hand the env straight back. Nothing is recorded here - Get() is
    // on the per-command path and the VM is asked again next time, so a TLS write would
    // only cost a cache line per call and never be read.
    if (rc == JNI_OK && env) return env;
    if (rc != JNI_EDETACHED) {
        // JNI_EVERSION and friends: the VM cannot serve this thread.
        detail::Forget();
        return nullptr;
    }

    if (AttachWorker(jvm, reinterpret_cast<void**>(&env), nullptr) == JNI_OK && env) {
        detail::Remember(env);
        detail::MarkOwned();
        return env;
    }
    detail::Forget();
    return nullptr;
}

// Attach this thread under an explicit JVM name and record the env in the TLS slot,
// so DetachThisThread() owns the teardown of a named attachment too and there is only
// one detach path per thread. Returns the env when the thread is already attached.
inline JNIEnv* AttachThisThread(JavaVM* jvm, const char* name) {
    if (!jvm) return nullptr;

    JNIEnv* env = nullptr;
    const jint rc = jvm->GetEnv(reinterpret_cast<void**>(&env), JNI_VERSION_1_8);
    if (rc == JNI_OK && env) {
        detail::Remember(env);
        return env;
    }
    if (rc != JNI_EDETACHED) return nullptr;

    JavaVMAttachArgs args = {};
    args.version = JNI_VERSION_1_8;
    args.name = const_cast<char*>(name);
    args.group = nullptr;
    if (AttachWorker(jvm, reinterpret_cast<void**>(&env), &args) != JNI_OK || !env)
        return nullptr;
    detail::Remember(env);
    detail::MarkOwned();
    return env;
}

// Call at the end of a worker thread's lifetime (NOT the render thread — the JVM
// owns that attachment). Clears the cache first so a detach can never leave a
// pointer behind that Get() might trust, then detaches only when this thread
// attached itself through Get()/AttachThisThread().
inline void DetachThisThread(JavaVM* jvm) {
    if (!jvm) return;
    const bool owned = detail::Owned();
    detail::Forget();
    if (owned) jvm->DetachCurrentThread();
}

} // namespace JniEnv
