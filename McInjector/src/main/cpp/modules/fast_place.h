#pragma once
// modules/fast_place.h
// Shared FastPlace module: clears the local right-click/item-use cooldown only
// while no other module owns the hand.

#include "../bridge_config.h"
#include "../game/bridge_context.h"
#include "../game/game_view.h"

namespace lc {
namespace game {

struct FastPlaceBusy {
    bool autoRod = false;
    bool throwPot = false;
    bool autoHeal = false;
    bool blockIn = false;
    bool autoCrystal = false;
    bool autoTotem = false;
    bool killAura = false;
    bool anchorAura = false;

    bool any() const {
        return autoRod || throwPot || autoHeal || blockIn || autoCrystal ||
               autoTotem || killAura || anchorAura;
    }
};

class FastPlaceModule {
public:
    void tick(BridgeContext& ctx, GameView& view, const lc::SharedConfig& cfg,
              const FastPlaceBusy& busy);
};

} // namespace game
} // namespace lc
