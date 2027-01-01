#pragma once
// modules/auto_crystal.h
// Modern-only AutoCrystal: 1.21 / 26.x crystal break/place orchestration over
// auto_crystal_core.h, with EPF-aware defense estimates and client-thread
// use/attack dispatch.

#include "../game/mc_121_config.h"

#include <jni.h>

namespace autocrystal {
struct PlacementPreview;
}

namespace lc {
namespace game {

void ResetAutoCrystalCaches(JNIEnv* env);
void UpdateAutoCrystal121(JNIEnv* env, const ModernConfig& cfg);

bool AutoCrystalPlacePending121();
bool AutoCrystalActedOnTick121(int tick);
bool AutoCrystalLookActive121();
bool AutoCrystalTransactionPending121();
// True while an in-flight transaction, slot restore or latched plan still needs
// the disabled cleanup path to tick.
bool AutoCrystalNeedsTick121();
// Copies the last published placement preview under its lock for the overlay.
bool AutoCrystalReadPreview121(autocrystal::PlacementPreview* out);

} // namespace game
} // namespace lc
