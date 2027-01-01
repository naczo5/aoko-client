#pragma once
// modules/anchor_aura.h
// Modern-only AnchorAura: 1.21 / 26.x respawn-anchor place/charge/detonate
// orchestration over anchor_aura_core.h with a tick-gated hotbar transaction.

#include "../game/mc_121_config.h"

#include <jni.h>

namespace lc {
namespace game {

void ResetAnchorAuraCaches(JNIEnv* env);
void UpdateAnchorAura121(JNIEnv* env, const ModernConfig& cfg);

bool AnchorAuraBusy121();
bool AnchorAuraActedOnTick121(int tick);
bool AnchorAuraLookActive121();

} // namespace game
} // namespace lc
