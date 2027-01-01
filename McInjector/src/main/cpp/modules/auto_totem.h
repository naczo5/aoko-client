#pragma once
// modules/auto_totem.h
// Modern-only AutoTotem: offhand totem/swap transaction over the 1.21 / 26.x
// container JNI, with smart/prediction/refill decisions delegated to
// auto_totem_core.h. Owns its mapping cache, transaction state and reset path.

#include "../game/mc_121_config.h"

#include <jni.h>

namespace lc {
namespace game {

// Full mapping/state reset for a mapping reload or teardown. Keeps nothing.
void ResetAutoTotemModuleCaches(JNIEnv* env);
// Runtime-only reset for world transitions: drops the live transaction and v2
// samples while keeping resolved JNI ids, the screen class and any owned screen
// reference that still needs a close retry. `fullTeardown` drops that reference.
void ResetAutoTotemWorldState(JNIEnv* env, bool fullTeardown = false);
void UpdateAutoTotem(JNIEnv* env, const ModernConfig& cfg);

// True while a slot transaction is in flight. A module-opened screen that is
// merely waiting to close is reported by AutoTotemNeedsTick121 instead.
bool IsAutoTotemTransactionActive121();
bool AutoTotemNeedsTick121();
// SWAP clicks never hold a cursor stack, but other modules use this as the
// "AutoTotem is busy with an inventory transaction/screen" gate.
bool AutoTotemHasPendingPickup121();
bool AutoTotemActedOnTick121(int tick);
int AutoTotemActionTick121();
// Submits one validated container click on the client thread (for ChestStealer / Refill).
// Returns 0 = rejected, 1 = in-flight/queued, 2 = completed/accepted,
// 3 = transient busy/wait (not committed; caller should retry).
int SubmitSlotClick121(JNIEnv* env, int windowId, int slotId, int button, int mode, bool screenOpen);

} // namespace game
} // namespace lc
