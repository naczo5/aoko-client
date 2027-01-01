#pragma once
// modules/auto_mace.h
// Modern-only AutoMace: fall-aware mace smash over the 1.21 / 26.x player and
// crosshair JNI. Owns its mappings, state and cross-module combat window.

#include "../game/mc_121_config.h"

#include <jni.h>

namespace lc {
namespace game {

void ResetAutoMaceModernCaches(JNIEnv* env);
void AutoMaceSuspendForWorldChange121();
void UpdateAutoMace121(JNIEnv* env, const ModernConfig& cfg);

bool AutoMaceSmashActive121();
bool AutoMaceAttackWindowActive121();

} // namespace game
} // namespace lc
