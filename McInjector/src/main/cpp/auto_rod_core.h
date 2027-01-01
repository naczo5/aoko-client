#pragma once

#include <cmath>

namespace autorod {

static const int kHotbarSlots = 9;
static const int kAutoSlotMode = 0;
static const int kInvalidSlot = -1;
static const int kSelectToUseTicks = 2;
static const int kUseToRestoreTicks = 4;
static const int kMinExtensionTicks = 1;
static const int kMaxExtensionTicks = 40;
static const int kRestoreSettleTicks = 1;

inline bool HasElapsedTicks(int currentTick, int phaseStartTick, int requiredTicks)
{
    if (requiredTicks < 0) return false;
    const long long delta = static_cast<long long>(currentTick) - phaseStartTick;
    return delta >= requiredTicks && delta < 1000000;
}

inline bool ShouldRestoreAfterUse(int currentTick, int phaseStartTick,
                                  int extensionTicks, bool holdToExtend,
                                  bool releaseRequested)
{
    const int requiredTicks = holdToExtend ? kMinExtensionTicks : extensionTicks;
    return (!holdToExtend || releaseRequested) &&
        HasElapsedTicks(currentTick, phaseStartTick, requiredTicks);
}

// slotMode: 0 = lowest hotbar slot containing a rod, 1..9 = forced hotbar slot.
// Forced slots may bypass rod verification when verifyForcedSlot is false.
inline int SelectTargetSlot(int originalSlot, int slotMode, bool verifyForcedSlot,
                            const bool rodSlots[kHotbarSlots])
{
    if (originalSlot < 0 || originalSlot >= kHotbarSlots) return kInvalidSlot;
    if (slotMode < 0 || slotMode > kHotbarSlots) return kInvalidSlot;

    if (slotMode == kAutoSlotMode) {
        if (!rodSlots) return kInvalidSlot;
        for (int slot = 0; slot < kHotbarSlots; ++slot) {
            if (rodSlots[slot]) return slot;
        }
        return kInvalidSlot;
    }

    const int forcedSlot = slotMode - 1;
    if (!verifyForcedSlot) return forcedSlot;
    return rodSlots && rodSlots[forcedSlot] ? forcedSlot : kInvalidSlot;
}

// Estimate horizontal travel to the nearest player along the look ray.
// No player in the cone means fixed timing, never a camera move.
struct FlightEstimate {
    double distance = 0.0;
    double horizontal = 1.0;

    void consider(double dx, double dy, double dz, double yaw, double pitch) {
        if (!std::isfinite(dx) || !std::isfinite(dy) || !std::isfinite(dz) ||
            !std::isfinite(yaw) || !std::isfinite(pitch)) return;
        const double rad = 0.017453292519943295;
        const double forward = dz * std::cos(yaw * rad) - dx * std::sin(yaw * rad);
        if (forward < 1.0 || forward > 12.0 || (distance > 0 && forward >= distance)) return;
        const double side = dx * std::cos(yaw * rad) + dz * std::sin(yaw * rad);
        // Allow some lateral lead and a higher pitch for long casts.
        const double height = -forward * std::tan(pitch * rad) - dy;
        if (std::abs(pitch) >= 85 || std::abs(side) > 0.6 + 0.08 * forward ||
            height < -0.3 || height > 2.1 + 0.12 * forward) return;
        distance = forward;
        horizontal = std::cos(pitch * rad);
    }

    int ticks(bool modern, int fallback) const {
        if (distance <= 0) return fallback;
        // Modern FishingHook clamps its vertical slope to +/-5 before
        // normalizing the 0.6 component. The other 0.5 is horizontal.
        const double minHorizontal = 1.0 / std::sqrt(26.0);
        const double normalized = horizontal < minHorizontal ? minHorizontal : horizontal;
        double speed = modern ? 0.5 + 0.6 * normalized : 1.5 * horizontal;
        double remaining = distance - 0.3;
        for (int tick = 1; tick < kMaxExtensionTicks; ++tick) {
            remaining -= speed;
            if (remaining <= 0) return tick + 1; // allow one input-processing tick
            speed *= 0.92;
        }
        return fallback;
    }
};

} // namespace autorod
