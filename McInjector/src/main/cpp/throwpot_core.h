#pragma once

#include "auto_rod_core.h"

#include <cmath>

namespace throwpot {

enum Mode { Single = 0, Efficient = 1, TopOff = 2 };
static const int kConfirmationTicks = 8;
static const int kMinimumIntervalTicks = 4;

// Healing I and II give 4 and 8 HP. Taking the largest dose that fits
// maximizes useful healing and breaks ties in favor of fewer splashes.
// Top off allows the smallest available finishing dose if needed.
inline int SelectDose(const int hp[autorod::kHotbarSlots], float missing, int mode) {
    if (!hp || !std::isfinite(missing) || missing <= 0 ||
        (mode != Efficient && mode != TopOff)) return autorod::kInvalidSlot;
    int normal = -1;
    int strong = -1;
    for (int i = 0; i < autorod::kHotbarSlots; ++i) {
        if (hp[i] == 4 && normal < 0) normal = i;
        if (hp[i] == 8 && strong < 0) strong = i;
    }
    if (mode == TopOff) {
        if (missing <= 4 && normal >= 0) return normal;
        return strong >= 0 ? strong : normal;
    }
    if (missing >= 8 && strong >= 0) return strong;
    return missing >= 4 ? normal : autorod::kInvalidSlot;
}

// Fixed restore delay for the final throw.
static const int kUseToRestoreTicks = autorod::kUseToRestoreTicks;

inline bool HasElapsedTicks(int currentTick, int phaseStartTick, int requiredTicks)
{
    return autorod::HasElapsedTicks(currentTick, phaseStartTick, requiredTicks);
}

// Picks the lowest hotbar slot holding a healing splash potion.
inline int SelectPotSlot(const bool potSlots[autorod::kHotbarSlots])
{
    if (!potSlots) return autorod::kInvalidSlot;
    for (int slot = 0; slot < autorod::kHotbarSlots; ++slot) {
        if (potSlots[slot]) return slot;
    }
    return autorod::kInvalidSlot;
}

// AutoHeal and multi-potion modes require a steep downward pitch so the
// splash lands at their own feet instead of flying toward an opponent.
// Minecraft pitch is positive when looking down.
static const float kMinDownwardPitch = 75.0f;

inline bool IsLookingSteeplyDown(float pitch)
{
    return pitch >= kMinDownwardPitch;
}

} // namespace throwpot
