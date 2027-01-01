#pragma once
// freecam_jvmti.h
// Cross-version JVMTI hook backend for Freecam.
// Lazily transforms Camera / Entity / KeyboardInput (1.21+ / 26.x) or
// EntityRenderer / Entity / MovementInputFromOptions (1.8.9) on first enable.

#include "bridge_config.h"
#include "freecam_core.h"
#include "game/bridge_context.h"
#include "game/game_view.h"
#include "modules/freecam.h"

#include <jni.h>
#include <string>

namespace freecam_jvmti {

enum class Generation {
    Legacy189 = 0,
    Modern121 = 1
};

void Install(JavaVM* vm, Generation gen, void (*logger)(const std::string&));

// Must be called from the worker thread without holding g_jniRemapMtx.
void Tick(JNIEnv* env, jobject mcInstance, jobject gameClassLoader,
          lc::game::BridgeContext& ctx, lc::game::GameView& view,
          const lc::SharedConfig& cfg);

// World transition / remap / detach cleanup (safe to call with null env).
// When `preserveDisarm` is true (world transition / disconnect), an active
// disarm-until-toggle latch stays set so Freecam does not silently re-enter.
void Reset(JNIEnv* env, lc::game::BridgeContext& ctx,
           bool preserveDisarm = false, bool inWorld = false);

// Clears cached JNI class/field/method refs tied to a remapped loader.
void InvalidateMappings(JNIEnv* env);

// Returns false when an in-flight native callback could not drain in time;
// callers must keep the DLL loaded in that case.
bool Shutdown(JNIEnv* env);

bool IsActive();
bool IsDisarmed();
bool BlocksInteraction();
bool GetPose(lc::freecam::FreecamPose& out);

} // namespace freecam_jvmti
