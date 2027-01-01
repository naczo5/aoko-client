#pragma once
// Pure decision logic shared by bridge.cpp (1.8.9) and bridge_261.cpp
// (1.21 / 26.x) for Sprint and WTap. No JNI here; the bridges feed plain
// values in. Covered by tests/sprint_wtap_core_tests.cpp.

namespace sprintwtap {

enum WTapMode {
    kWTapModeWTap = 0,   // release forward
    kWTapModeSTap = 1,   // release forward + press back
    kWTapModeSneak = 2   // press sneak
};

static const int kWTapMinDelayTicks = 0;
static const int kWTapMaxDelayTicks = 10;
static const int kWTapMinHoldTicks = 1;
static const int kWTapMaxHoldTicks = 10;
static const int kWTapMaxCooldownTicks = 40;
static const int kWTapMinReleaseTicks = 6;
static const int kWTapReleaseSlackTicks = 4;
static const unsigned int kWTapPendingTimeoutMs = 500;
static const int kWTapPendingMaxWaitTicks = 10;
static const unsigned int kWTapMinMaxReleaseMs = 2000;
static const unsigned int kWTapRestoreGiveUpMs = 1000;

inline int ClampWTapDelayTicks(int delayTicks)
{
    if (delayTicks < kWTapMinDelayTicks) return kWTapMinDelayTicks;
    if (delayTicks > kWTapMaxDelayTicks) return kWTapMaxDelayTicks;
    return delayTicks;
}

inline int ClampWTapHoldTicks(int holdTicks)
{
    if (holdTicks < kWTapMinHoldTicks) return kWTapMinHoldTicks;
    if (holdTicks > kWTapMaxHoldTicks) return kWTapMaxHoldTicks;
    return holdTicks;
}

inline int ClampWTapCooldownTicks(int cooldownTicks)
{
    if (cooldownTicks < 0) return 0;
    if (cooldownTicks > kWTapMaxCooldownTicks) return kWTapMaxCooldownTicks;
    return cooldownTicks;
}

inline unsigned int WTapPendingTimeoutMs()
{
    return kWTapPendingTimeoutMs;
}

inline int WTapPendingMaxWaitTicks()
{
    return kWTapPendingMaxWaitTicks;
}

inline int WTapMaxReleaseTicks(int holdTicks)
{
    const int maxTicks = ClampWTapHoldTicks(holdTicks) + kWTapReleaseSlackTicks;
    return maxTicks < kWTapMinReleaseTicks ? kWTapMinReleaseTicks : maxTicks;
}

inline unsigned int WTapMaxReleaseMs(int holdTicks)
{
    const unsigned int ms =
        static_cast<unsigned int>(ClampWTapHoldTicks(holdTicks)) * 50u + 1000u;
    return ms < kWTapMinMaxReleaseMs ? kWTapMinMaxReleaseMs : ms;
}

inline bool WTapChancePasses(int chance, int roll)
{
    if (chance <= 0) return false;
    if (chance >= 100) return true;
    return roll >= 0 && roll < chance;
}

struct WTapTriggerInput {
    bool enabled;
    bool guiOpen;
    bool inWorld;
    bool focused;
    bool worldTransitionActive;
    bool alive;
    bool movingForward;
    bool attackEdge;
    bool lookingAtEntity;
    bool wasSprinting;
    bool sprintingKnown;
    bool grounded;
    bool onlyOnGround;
    bool targetIsPlayer;
    bool targetIsPlayerKnown;
    bool playersOnly;
    bool holdingWeapon;
    bool requireWeapon;
    bool movementUnsafe;
    int chance;
    int roll;

    WTapTriggerInput()
        : enabled(false), guiOpen(false), inWorld(false), focused(false),
          worldTransitionActive(false), alive(true), movingForward(false),
          attackEdge(false), lookingAtEntity(false), wasSprinting(false),
          sprintingKnown(false), grounded(true), onlyOnGround(false),
          targetIsPlayer(false), targetIsPlayerKnown(false), playersOnly(false),
          holdingWeapon(false), requireWeapon(false), movementUnsafe(false),
          chance(100), roll(0) {}
};

struct WTapPendingInput {
    bool enabled;
    bool guiOpen;
    bool inWorld;
    bool focused;
    bool worldTransitionActive;
    bool alive;
    bool forwardPhysicallyDown;
    bool stillSprinting;
    bool sprintingKnown;
    bool tickKnown;
    int currentTick;
    int triggerTick;
    unsigned int nowMs;
    unsigned int triggerMs;
    int delayTicks;
    bool movementUnsafe;
    bool onlyOnGround;
    bool grounded;
    bool attackConfirmed;
    bool confirmTickKnown;
    int confirmTick;
    unsigned int confirmMs;

    WTapPendingInput()
        : enabled(false), guiOpen(false), inWorld(false), focused(false),
          worldTransitionActive(false), alive(true), forwardPhysicallyDown(false),
          stillSprinting(false), sprintingKnown(false), tickKnown(false),
          currentTick(0), triggerTick(0), nowMs(0), triggerMs(0),
          delayTicks(0), movementUnsafe(false), onlyOnGround(false),
          grounded(true), attackConfirmed(false), confirmTickKnown(false),
          confirmTick(0), confirmMs(0) {}
};

struct WTapReleaseInput {
    bool resetActive;
    bool enabled;
    bool guiOpen;
    bool inWorld;
    bool focused;
    bool worldTransitionActive;
    bool alive;
    bool forwardPhysicallyDown;
    bool stillSprinting;
    bool sprintingKnown;
    bool tickKnown;
    int currentTick;
    int releaseTick;
    unsigned int nowMs;
    unsigned int releaseMs;
    int holdTicks;
    bool movementUnsafe;

    WTapReleaseInput()
        : resetActive(false), enabled(false), guiOpen(false), inWorld(false),
          focused(false), worldTransitionActive(false), alive(true),
          forwardPhysicallyDown(false), stillSprinting(false),
          sprintingKnown(false), tickKnown(false), currentTick(0),
          releaseTick(0), nowMs(0), releaseMs(0), holdTicks(2),
          movementUnsafe(false) {}
};

// Unsigned subtraction keeps the comparison correct across a GetTickCount
// wrap, matching the existing bridge timing code.
inline bool HasElapsed(unsigned int nowMs, unsigned int startMs, unsigned int requiredMs)
{
    return static_cast<unsigned int>(nowMs - startMs) >= requiredMs;
}

inline bool HasElapsedTicks(int currentTick, int startTick, int requiredTicks)
{
    if (requiredTicks < 0) return false;
    const long long delta = static_cast<long long>(currentTick) - startTick;
    return delta >= requiredTicks && delta < 1000000;
}

// WTap only starts a pending tap on a rising attack edge while an eligible
// sprinting player is moving forward with a living target under the crosshair.
// The actual key write waits for the module's local game-thread attack signal
// (attack ticker reset / swing start) so the attack is already sent while the
// player is still sprinting.
inline bool ShouldTriggerWTap(const WTapTriggerInput& in)
{
    if (!in.enabled || in.guiOpen || !in.inWorld || !in.focused ||
        in.worldTransitionActive || !in.alive || in.movementUnsafe) {
        return false;
    }
    if (!in.movingForward || !in.attackEdge || !in.lookingAtEntity) return false;
    if (!in.sprintingKnown || !in.wasSprinting) return false;
    if (in.onlyOnGround && !in.grounded) return false;
    if (in.playersOnly && (!in.targetIsPlayerKnown || !in.targetIsPlayer)) return false;
    if (in.requireWeapon && !in.holdingWeapon) return false;
    return WTapChancePasses(in.chance, in.roll);
}

inline bool ShouldCancelWTapPending(const WTapPendingInput& in)
{
    if (!in.enabled || in.guiOpen || !in.inWorld || !in.focused ||
        in.worldTransitionActive || !in.alive || !in.forwardPhysicallyDown ||
        in.movementUnsafe) {
        return true;
    }
    if (in.onlyOnGround && !in.grounded) return true;
    if (in.sprintingKnown && !in.stillSprinting) return true;
    if (!in.attackConfirmed) {
        if (HasElapsed(in.nowMs, in.triggerMs, WTapPendingTimeoutMs())) {
            return true;
        }
        if (in.tickKnown && HasElapsedTicks(
                in.currentTick, in.triggerTick, WTapPendingMaxWaitTicks())) {
            return true;
        }
    }
    return false;
}

inline bool ShouldReleaseWTapPending(const WTapPendingInput& in)
{
    if (ShouldCancelWTapPending(in)) return false;
    if (!in.attackConfirmed) return false;
    const int delay = ClampWTapDelayTicks(in.delayTicks);
    if (delay <= 0) return true;
    const bool useTicks = in.tickKnown && in.confirmTickKnown;
    if (useTicks && HasElapsedTicks(in.currentTick, in.confirmTick, delay)) {
        return true;
    }
    const unsigned int wallMs = static_cast<unsigned int>(delay) * 50u +
        (useTicks ? 250u : 0u);
    return HasElapsed(in.nowMs, in.confirmMs, wallMs);
}

// While the reset is active, time/gui/world/disable/focus loss can cancel it.
inline bool ShouldCancelWTapReset(const WTapReleaseInput& in)
{
    if (!in.resetActive) return false;
    return !in.enabled || in.guiOpen || !in.inWorld || !in.focused ||
        in.worldTransitionActive || !in.alive || !in.forwardPhysicallyDown ||
        in.movementUnsafe;
}

// Release is held until the minimum hold ticks have elapsed and vanilla has
// stopped sprinting, or until the bounded maximum window expires. If the
// sprinting mapping is unavailable, wait for the bounded maximum instead of
// assuming the stop succeeded.
inline bool ShouldRepressWTap(const WTapReleaseInput& in)
{
    if (!in.resetActive || ShouldCancelWTapReset(in)) return false;
    const int hold = ClampWTapHoldTicks(in.holdTicks);
    const bool minElapsed = in.tickKnown
        ? HasElapsedTicks(in.currentTick, in.releaseTick, hold)
        : HasElapsed(in.nowMs, in.releaseMs,
                     static_cast<unsigned int>(hold) * 50u);
    if (!minElapsed) return false;
    if (in.sprintingKnown && !in.stillSprinting) return true;
    if (in.tickKnown && HasElapsedTicks(
            in.currentTick, in.releaseTick, WTapMaxReleaseTicks(hold))) {
        return true;
    }
    return HasElapsed(in.nowMs, in.releaseMs, WTapMaxReleaseMs(hold));
}

// Wall-clock cooldown avoids tick-counter rollover and respawn resets.
inline bool WTapCooldownReady(unsigned int nowMs, bool haveLastRestore,
                              unsigned int lastRestoreMs, int cooldownTicks)
{
    const int cooldown = ClampWTapCooldownTicks(cooldownTicks);
    if (!haveLastRestore || cooldown <= 0) return true;
    return HasElapsed(nowMs, lastRestoreMs,
                      static_cast<unsigned int>(cooldown) * 50u);
}

// While WTap owns the reset window, Sprint must not write the sprint key.
// Releasing the synthetic press is handled by the bridge, which owns the
// KeyBinding; this predicate is the single arbitration point both bridges use.
inline bool ShouldSprintYieldToWTap(bool wtapResetActive)
{
    return wtapResetActive;
}

} // namespace sprintwtap
