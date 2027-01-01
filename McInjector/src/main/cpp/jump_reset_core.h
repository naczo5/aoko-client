#pragma once
// Pure decision logic shared by bridge.cpp (1.8.9) and bridge_261.cpp
// (1.21 / 26.x) for Jump Reset. No JNI here; the bridges feed plain values in.
// Covered by tests/jump_reset_core_tests.cpp.

namespace jumpreset {

static const int kMinDelayTicks = 0;
static const int kMaxDelayTicks = 10;
static const int kMaxDelayJitterTicks = 2;
static const int kMaxEffectiveDelayTicks = kMaxDelayTicks + kMaxDelayJitterTicks;
static const int kMinHoldMs = 20;
static const int kMaxHoldMs = 500;
static const int kMaxHoldShortenMs = 20;
static const int kRareHoldChancePercent = 6;
static const int kRareHoldMinMs = 10;
static const int kRareHoldMaxMs = 30;
static const int kMaxCooldownTicks = 40;
static const unsigned int kPendingTimeoutMs = 1500;
static const int kPendingMaxWaitTicks = 20;
static const unsigned int kRestoreGiveUpMs = 1000;
static const unsigned int kStallReleaseSlackMs = 500;
static const unsigned int kKnockbackWaitMs = 150;

inline int ClampDelayTicks(int delayTicks)
{
    if (delayTicks < kMinDelayTicks) return kMinDelayTicks;
    if (delayTicks > kMaxDelayTicks) return kMaxDelayTicks;
    return delayTicks;
}

inline int ClampEffectiveDelayTicks(int delayTicks)
{
    if (delayTicks < 0) return 0;
    if (delayTicks > kMaxEffectiveDelayTicks) return kMaxEffectiveDelayTicks;
    return delayTicks;
}

// Randomize adds 0..2 extra ticks when the configured reaction delay is above
// zero; zero delay stays an immediate hit-tick jump.
inline int SampleDelayTicks(int baseDelayTicks, bool randomize,
                            unsigned int roll)
{
    const int base = ClampDelayTicks(baseDelayTicks);
    if (!randomize || base <= 0) return base;
    return ClampEffectiveDelayTicks(base + static_cast<int>(roll % 3u));
}

inline int ClampHoldMs(int holdMs)
{
    if (holdMs < kMinHoldMs) return kMinHoldMs;
    if (holdMs > kMaxHoldMs) return kMaxHoldMs;
    return holdMs;
}

// Randomize shortens the hold by 0..20 ms (clamped to the minimum hold) and
// has a rare chance to extend it by 10..30 ms.
inline int SampleHoldMs(int baseHoldMs, bool randomize, unsigned int roll)
{
    const int base = ClampHoldMs(baseHoldMs);
    if (!randomize) return base;
    int hold = base -
        static_cast<int>(roll % static_cast<unsigned int>(kMaxHoldShortenMs + 1));
    if (hold < kMinHoldMs) hold = kMinHoldMs;
    if ((roll >> 8) % 100u < static_cast<unsigned int>(kRareHoldChancePercent)) {
        const int extra = kRareHoldMinMs +
            static_cast<int>((roll >> 16) %
                static_cast<unsigned int>(kRareHoldMaxMs - kRareHoldMinMs + 1));
        hold += extra;
        if (hold > kMaxHoldMs) hold = kMaxHoldMs;
    }
    return hold;
}

inline int ClampCooldownTicks(int cooldownTicks)
{
    if (cooldownTicks < 0) return 0;
    if (cooldownTicks > kMaxCooldownTicks) return kMaxCooldownTicks;
    return cooldownTicks;
}

inline unsigned int PendingTimeoutMs(int delayTicks)
{
    return kPendingTimeoutMs +
        static_cast<unsigned int>(ClampEffectiveDelayTicks(delayTicks)) * 100u;
}

inline int PendingMaxWaitTicks(int delayTicks)
{
    return kPendingMaxWaitTicks + ClampEffectiveDelayTicks(delayTicks);
}

inline unsigned int HoldStallReleaseMs(int holdMs)
{
    const unsigned int ms =
        static_cast<unsigned int>(ClampHoldMs(holdMs)) + kStallReleaseSlackMs;
    return ms < 1000u ? 1000u : ms;
}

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

inline bool ChancePasses(int chance, int roll)
{
    if (chance <= 0) return false;
    if (chance >= 100) return true;
    return roll >= 0 && roll < chance;
}

struct JumpResetGuardInput {
    bool enabled;
    bool guiOpen;
    bool inWorld;
    bool focused;
    bool worldTransitionActive;
    bool alive;
    bool movementUnsafe;
    bool onGround;
    bool movingForward;
    bool requireForward;
    bool sprinting;
    bool sprintingKnown;
    bool requireSprinting;
    bool mouseDown;
    bool requireMouse;

    JumpResetGuardInput()
        : enabled(false), guiOpen(false), inWorld(false), focused(false),
          worldTransitionActive(false), alive(true), movementUnsafe(false),
          onGround(false), movingForward(false), requireForward(true),
          sprinting(false), sprintingKnown(false), requireSprinting(false),
          mouseDown(false), requireMouse(false) {}
};

struct JumpResetTriggerInput {
    bool enabled;
    bool guiOpen;
    bool inWorld;
    bool focused;
    bool worldTransitionActive;
    bool alive;
    bool movementUnsafe;
    bool onGround;
    int hurtTime;
    int prevHurtTime;
    bool movingForward;
    bool requireForward;
    bool sprinting;
    bool sprintingKnown;
    bool requireSprinting;
    bool targetIsPlayer;
    bool targetIsPlayerKnown;
    bool requireTarget;
    bool holdingWeapon;
    bool requireWeapon;
    bool mouseDown;
    bool requireMouse;
    bool jumpAlreadyDown;
    int chance;
    int roll;

    JumpResetTriggerInput()
        : enabled(false), guiOpen(false), inWorld(false), focused(false),
          worldTransitionActive(false), alive(true), movementUnsafe(false),
          onGround(false), hurtTime(0), prevHurtTime(0),
          movingForward(false), requireForward(true), sprinting(false),
          sprintingKnown(false), requireSprinting(false),
          targetIsPlayer(false), targetIsPlayerKnown(false), requireTarget(false),
          holdingWeapon(false), requireWeapon(false),
          mouseDown(false), requireMouse(false),
          jumpAlreadyDown(false), chance(100), roll(0) {}
};

struct JumpResetPendingInput {
    bool enabled;
    bool guiOpen;
    bool inWorld;
    bool focused;
    bool worldTransitionActive;
    bool alive;
    bool movementUnsafe;
    bool movingForward;
    bool requireForward;
    bool sprinting;
    bool sprintingKnown;
    bool requireSprinting;
    bool mouseDown;
    bool requireMouse;
    bool tickKnown;
    int currentTick;
    int triggerTick;
    unsigned int nowMs;
    unsigned int triggerMs;
    int delayTicks;
    bool requireKnockback;
    bool knockbackSatisfied;

    JumpResetPendingInput()
        : enabled(false), guiOpen(false), inWorld(false), focused(false),
          worldTransitionActive(false), alive(true), movementUnsafe(false),
          movingForward(false), requireForward(true),
          sprinting(false), sprintingKnown(false), requireSprinting(false),
          mouseDown(false), requireMouse(false), tickKnown(false),
          currentTick(0), triggerTick(0), nowMs(0), triggerMs(0),
          delayTicks(0), requireKnockback(false), knockbackSatisfied(true) {}
};

struct JumpResetReleaseInput {
    bool holding;
    bool enabled;
    bool guiOpen;
    bool inWorld;
    bool focused;
    bool worldTransitionActive;
    bool alive;
    bool movementUnsafe;
    int holdMs;
    bool tickKnown;
    bool pressTickKnown;
    int currentTick;
    int pressTick;
    unsigned int nowMs;
    unsigned int pressMs;

    JumpResetReleaseInput()
        : holding(false), enabled(false), guiOpen(false), inWorld(false),
          focused(false), worldTransitionActive(false), alive(true),
          movementUnsafe(false), holdMs(70), tickKnown(false),
          pressTickKnown(false), currentTick(0), pressTick(0),
          nowMs(0), pressMs(0) {}
};

// True on the first sample of a new hurt edge when a jump would actually leave
// the ground and every configured filter passes.
inline bool ShouldTriggerJumpReset(const JumpResetTriggerInput& in)
{
    if (!in.enabled || in.guiOpen || !in.inWorld || !in.focused ||
        in.worldTransitionActive || !in.alive || in.movementUnsafe) {
        return false;
    }
    if (!in.onGround) return false;
    if (in.hurtTime <= 0 || in.hurtTime <= in.prevHurtTime) return false;
    if (in.jumpAlreadyDown) return false;
    if (in.requireForward && !in.movingForward) return false;
    if (in.requireSprinting && (!in.sprintingKnown || !in.sprinting)) return false;
    if (in.requireTarget && (!in.targetIsPlayerKnown || !in.targetIsPlayer)) {
        return false;
    }
    if (in.requireWeapon && !in.holdingWeapon) return false;
    if (in.requireMouse && !in.mouseDown) return false;
    return ChancePasses(in.chance, in.roll);
}

inline bool ShouldCancelJumpResetPending(const JumpResetPendingInput& in)
{
    if (!in.enabled || in.guiOpen || !in.inWorld || !in.focused ||
        in.worldTransitionActive || !in.alive || in.movementUnsafe) {
        return true;
    }
    if (in.requireForward && !in.movingForward) return true;
    if (in.requireSprinting && (!in.sprintingKnown || !in.sprinting)) return true;
    if (in.requireMouse && !in.mouseDown) return true;
    if (in.requireKnockback && !in.knockbackSatisfied &&
        HasElapsed(in.nowMs, in.triggerMs, kKnockbackWaitMs)) {
        return true;
    }
    if (HasElapsed(in.nowMs, in.triggerMs, PendingTimeoutMs(in.delayTicks))) {
        return true;
    }
    if (in.tickKnown && HasElapsedTicks(
            in.currentTick, in.triggerTick, PendingMaxWaitTicks(in.delayTicks))) {
        return true;
    }
    return false;
}

inline bool ShouldApplyJumpResetPending(const JumpResetPendingInput& in)
{
    if (ShouldCancelJumpResetPending(in)) return false;
    if (in.requireKnockback && !in.knockbackSatisfied) return false;
    const int delay = ClampEffectiveDelayTicks(in.delayTicks);
    if (delay <= 0) return true;
    if (in.tickKnown && HasElapsedTicks(
            in.currentTick, in.triggerTick, delay)) {
        return true;
    }
    if (!in.tickKnown && HasElapsed(in.nowMs, in.triggerMs,
                                    static_cast<unsigned int>(delay) * 50u)) {
        return true;
    }
    // Stalled tick backstop: still apply within the pending timeout.
    return HasElapsed(in.nowMs, in.triggerMs,
                      static_cast<unsigned int>(delay) * 50u + 500u);
}

inline bool ShouldCancelJumpResetHold(const JumpResetReleaseInput& in)
{
    if (!in.holding) return false;
    return !in.enabled || in.guiOpen || !in.inWorld || !in.focused ||
        in.worldTransitionActive || !in.alive || in.movementUnsafe;
}

inline bool ShouldReleaseJumpReset(const JumpResetReleaseInput& in)
{
    if (!in.holding) return false;
    if (ShouldCancelJumpResetHold(in)) return true;
    const int holdMs = ClampHoldMs(in.holdMs);
    const bool holdElapsed = HasElapsed(in.nowMs, in.pressMs,
                                        static_cast<unsigned int>(holdMs));
    const bool tickObserved =
        (!in.tickKnown || !in.pressTickKnown)
            ? HasElapsed(in.nowMs, in.pressMs, 50u)
            : HasElapsedTicks(in.currentTick, in.pressTick, 1);
    if (holdElapsed && tickObserved) return true;
    // Bounded liveness: release even if ticks stop advancing.
    return HasElapsed(in.nowMs, in.pressMs, HoldStallReleaseMs(holdMs));
}

inline bool NoHurtCamClearAllowed(int hurtTime, bool velocityEnabled,
                                  int velocityLastHurtTime,
                                  bool jumpResetEnabled, int jumpResetSeenHurt)
{
    if (hurtTime <= 0) return false;
    if (velocityEnabled && hurtTime > velocityLastHurtTime) return false;
    if (jumpResetEnabled && hurtTime > jumpResetSeenHurt) return false;
    return true;
}

// Wall-clock cooldown avoids tick-counter rollover and respawn resets.
inline bool CooldownReady(unsigned int nowMs, bool haveLastRestore,
                          unsigned int lastRestoreMs, int cooldownTicks)
{
    const int cooldown = ClampCooldownTicks(cooldownTicks);
    if (!haveLastRestore || cooldown <= 0) return true;
    return HasElapsed(nowMs, lastRestoreMs,
                      static_cast<unsigned int>(cooldown) * 50u);
}

} // namespace jumpreset
