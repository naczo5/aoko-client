#pragma once

// Frame-synchronized render capture runtime (JVMTI + native callbacks).
//
// Public API is deliberately small: the bridges arm it with their game class
// loader / Minecraft instance, set the current world capture context from the
// worker thread, and read the latest frame snapshot lock-free from overlay or
// state code. Hook callbacks perform zero locks, allocations, or logging on
// the hot path; JNI field reads happen only on the render thread with cached
// IDs and every lazy lookup clears pending exceptions.

#include "render_frame_snapshot.h"

#include <jni.h>
#include <cstdint>
#include <string>

namespace lc {
namespace render_frame {

enum class Generation {
    Auto = 0,
    Legacy189 = 1,
    Modern121 = 2,
    Modern26 = 3
};

struct Config {
    Generation generation; // Auto (zero) when value-initialized
    void (*logger)(const std::string&);
};

// Optional early install (mirrors anti_debuff_jvmti::Install / freecam_jvmti::Install).
void Install(JavaVM* vm, Generation generation, void (*logger)(const std::string&));

// Arms the modern bridge (26.1/26.3 CameraRenderState anchor hook or pre-26
// 1.21.x renderLevel return hook). Idempotent; rate-limits failed retries.
// Returns true once the target class is hooked.
bool ArmModern(JNIEnv* env, JavaVM* vm, jobject gameClassLoader, jobject mcInstance,
               const Config& config = Config());

// Arms the legacy 1.8.9 bridge (EntityRenderer.setupCameraTransform return hook
// + OpenGL matrix capture guarded by RenderBackend/wglGetCurrentContext).
bool ArmLegacy(JNIEnv* env, JavaVM* vm, jobject gameClassLoader, jobject mcInstance,
               const Config& config = Config());

// Worker-facing world transition handshake. Disable before leaving a world
// (captureAllowed=false, worldId ignored), enable after the new world is ready.
void SetCaptureContext(uint64_t worldId, bool captureAllowed);

// Worker fallback publisher; writes through the same seqlock as the hook.
void PublishFallback(const RenderFrameSnapshot& snapshot);

// Lock-free, zero-JNI, zero-allocation latest frame read.
bool ReadLatest(RenderFrameSnapshot& out);

// True once the bytecode hook was armed and the helper is live.
bool IsHookActive();

// GetTickCount64() timestamp of the last hook-published frame, or 0.
unsigned long long LastFrameMs();

// Restores the hooked class to vanilla bytecode, drains callbacks/frames, and
// releases JNI natives/global refs. Returns false when it could not prove that
// no callback can still enter this DLL (callers must keep the DLL loaded).
bool Shutdown(JNIEnv* env);

} // namespace render_frame
} // namespace lc
