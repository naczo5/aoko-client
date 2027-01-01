#pragma once
// modules/no_jump_delay.h
// Shared NoJumpDelay module: clears the local player jump cooldown counter
// while in-world with no screen open. Does not touch packets or key bindings.

#include "../bridge_config.h"
#include "../game/bridge_context.h"
#include "../game/game_view.h"

namespace lc {
namespace game {

class NoJumpDelayModule {
public:
    void tick(BridgeContext& ctx, GameView& view, const lc::SharedConfig& cfg);
};

} // namespace game
} // namespace lc
