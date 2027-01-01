#pragma once

#include <cmath>

// Pure fall tracking; the caller supplies the player's game tick, not worker polls.
namespace automace {

enum class Phase { Grounded, Airborne, Eligible, Latched };

struct State {
    Phase phase = Phase::Grounded;
    float peak = 0.0f;
    int groundedTicks = 0;
    int lastGroundTick = -1;
    int lastAttackTick = 0;
    bool attackTickValid = false;
};

struct Input {
    bool onGround = true;
    int gameTick = 0;
    float fallDistance = 0.0f;
    float cooldown = 0.0f;
    bool holdingMace = false;
    bool target = false;
    bool blocked = false;
};

struct Settings {
    int fallDistanceTenths = 15;
    int cooldownPercent = 90;
    bool onlyMace = true;
    bool cooldownAware = true;
    bool oncePerFall = true;
};

inline bool MovementPermitsSmash(bool gliding, double verticalSpeed) {
    return !gliding && std::isfinite(verticalSpeed) && verticalSpeed < 0.0;
}

inline int Clamp(int value, int lo, int hi) {
    return value < lo ? lo : (value > hi ? hi : value);
}

inline bool Update(State& state, const Input& input, const Settings& settings) {
    if (input.onGround) {
        if (input.gameTick != state.lastGroundTick) {
            // A gap is unobserved, so it cannot count as consecutive ground.
            if (state.groundedTicks > 0 &&
                static_cast<unsigned int>(input.gameTick) -
                    static_cast<unsigned int>(state.lastGroundTick) != 1u) {
                state.groundedTicks = 0;
            }
            state.lastGroundTick = input.gameTick;
            if (++state.groundedTicks >= 3) {
                state.phase = Phase::Grounded;
                state.peak = 0.0f;
                state.groundedTicks = 0;
            }
        }
        return false;
    }
    state.groundedTicks = 0;
    state.lastGroundTick = -1;
    if (!std::isfinite(input.fallDistance) || input.fallDistance < 0.0f) return false;
    if (input.fallDistance > state.peak) state.peak = input.fallDistance;
    const float minimum = Clamp(settings.fallDistanceTenths, 0, 500) / 10.0f;
    if (state.phase == Phase::Grounded) state.phase = Phase::Airborne;
    if (state.phase == Phase::Airborne && state.peak >= minimum) state.phase = Phase::Eligible;
    if (state.phase != Phase::Eligible || input.fallDistance <= minimum || input.blocked) return false;
    if (settings.onlyMace && !input.holdingMace) return false;
    if (!input.target) return false;
    if (settings.cooldownAware && (!std::isfinite(input.cooldown) ||
        input.cooldown < Clamp(settings.cooldownPercent, 0, 100) / 100.0f)) return false;
    return true;
}

// Claim at most one attempt per player tick even when once-per-fall is off.
inline bool ClaimAttackTick(State& state, int tick) {
    if (state.attackTickValid && state.lastAttackTick == tick) return false;
    state.attackTickValid = true;
    state.lastAttackTick = tick;
    return true;
}

inline void Latch(State& state, const Settings& settings) {
    if (settings.oncePerFall && state.phase == Phase::Eligible) state.phase = Phase::Latched;
}

inline void Unlatch(State& state) {
    if (state.phase == Phase::Latched) state.phase = Phase::Eligible;
}

// A JNI exception after calling attack does not prove that no packet was sent.
inline void FinishAttempt(State& state, bool completed, bool attackAttempted) {
    if (!completed && !attackAttempted) Unlatch(state);
}

} // namespace automace
