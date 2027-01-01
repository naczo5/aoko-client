#include "../src/main/cpp/auto_mace_core.h"
#include <cassert>
#include <limits>

int main() {
    using namespace automace;
    assert(MovementPermitsSmash(false, -0.01));
    assert(!MovementPermitsSmash(false, 0.0));
    assert(!MovementPermitsSmash(false, 0.5));
    assert(!MovementPermitsSmash(true, -1.0));
    assert(!MovementPermitsSmash(false, std::numeric_limits<double>::quiet_NaN()));
    Settings settings;
    State state;
    Input input;
    input.onGround = false;
    input.holdingMace = input.target = true;
    input.cooldown = 1.0f;
    input.fallDistance = 2.0f;
    assert(Update(state, input, settings));
    // Water, ladder, or teleport can reset current distance after a high peak.
    input.fallDistance = 0.0f;
    assert(!Update(state, input, settings));
    input.fallDistance = 2.0f;
    assert(Update(state, input, settings));
    Latch(state, settings);
    input.target = false;
    assert(!Update(state, input, settings));
    input.target = true;
    assert(!Update(state, input, settings)); // target loss never clears a successful latch
    input.onGround = true;
    input.gameTick = 10;
    for (int i = 0; i < 10; ++i) assert(!Update(state, input, settings));
    input.onGround = false;
    assert(!Update(state, input, settings)); // one-tick flicker preserves latch
    input.onGround = true;
    input.gameTick = 10;
    assert(!Update(state, input, settings));
    input.gameTick = 11;
    assert(!Update(state, input, settings));
    input.onGround = false;
    assert(!Update(state, input, settings)); // two-tick flicker preserves latch
    input.onGround = true;
    input.gameTick = 20;
    assert(!Update(state, input, settings));
    input.gameTick = 22; // missing a tick is not proof of continuous grounding
    assert(!Update(state, input, settings));
    input.gameTick = 23;
    assert(!Update(state, input, settings));
    input.onGround = false;
    assert(!Update(state, input, settings));
    input.onGround = true;
    for (int tick = 24; tick <= 26; ++tick) {
        input.gameTick = tick;
        assert(!Update(state, input, settings));
    }
    input.onGround = false;
    input.fallDistance = 0.1f; // short hop after landing
    assert(!Update(state, input, settings));
    input.fallDistance = 2.0f; // later fall / slime bounce recovers
    assert(Update(state, input, settings));
    Latch(state, settings);
    FinishAttempt(state, false, false); // a pre-attack failure may retry
    assert(Update(state, input, settings));
    Latch(state, settings);
    FinishAttempt(state, false, true); // attempted attack may already have sent
    assert(!Update(state, input, settings));
    Unlatch(state);
    assert(Update(state, input, settings));
    input.cooldown = std::numeric_limits<float>::quiet_NaN();
    assert(!Update(state, input, settings));
    input.cooldown = 0.89f;
    assert(!Update(state, input, settings));
    settings.cooldownPercent = -10;
    assert(Update(state, input, settings));
    settings.cooldownPercent = 101;
    assert(!Update(state, input, settings));
    settings.cooldownPercent = 90;
    input.cooldown = 1.0f;
    input.target = false;
    assert(!Update(state, input, settings));
    input.target = true;
    input.holdingMace = false;
    assert(!Update(state, input, settings));
    input.holdingMace = true;
    input.blocked = true;
    input.cooldown = 1.0f;
    assert(!Update(state, input, settings));

    State boundary;
    input.blocked = false;
    input.fallDistance = 1.49f;
    assert(!Update(boundary, input, settings));
    input.fallDistance = 1.5f;
    assert(!Update(boundary, input, settings));
    input.fallDistance = 1.51f;
    assert(Update(boundary, input, settings));
    settings.oncePerFall = false;
    Latch(boundary, settings);
    assert(Update(boundary, input, settings));
    assert(ClaimAttackTick(boundary, 42));
    assert(!ClaimAttackTick(boundary, 42));
    assert(ClaimAttackTick(boundary, 43));
}
