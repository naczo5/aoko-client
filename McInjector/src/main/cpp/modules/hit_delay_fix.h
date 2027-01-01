#pragma once
// modules/hit_delay_fix.h
// Shared HitDelayFix module: clears the client's post-miss attack delay
// counter without touching packets or attack-strength state.

#include "../bridge_config.h"
#include "../game/bridge_context.h"
#include "../game/game_view.h"

namespace lc {
namespace game {

class HitDelayFixModule {
public:
    void tick(BridgeContext& ctx, GameView& view, const lc::SharedConfig& cfg);
};

} // namespace game
} // namespace lc
