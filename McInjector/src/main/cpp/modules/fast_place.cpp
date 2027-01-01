// modules/fast_place.cpp
// Shared FastPlace implementation used by both native bridges.

#include "fast_place.h"

namespace lc {
namespace game {

void FastPlaceModule::tick(BridgeContext& ctx, GameView& view,
                           const lc::SharedConfig& cfg, const FastPlaceBusy& busy) {
    if (!cfg.fastPlace) {
        ctx.setModuleStatus("fastplace", "");
        return;
    }
    const bool mapped = view.hasUseCooldown();
    ctx.setModuleStatus("fastplace",
        mapped ? "" : "Missing Minecraft.rightClickDelay mapping");
    if (!mapped) return;

    const RuntimeFlags flags = view.runtimeFlags();
    if (!flags.mapped || !flags.inWorld || view.screenOpen()) return;
    if (busy.any()) return;

    const Owner current = ctx.ownership().ownerOf(Resource::UseItem);
    if (current != Owner::None && current != Owner::FastPlace) return;
    if (!ctx.ownership().acquire(Resource::UseItem, Owner::FastPlace)) return;
    const bool ok = view.clearUseCooldown();
    ctx.ownership().release(Resource::UseItem, Owner::FastPlace);
    if (!ok) {
        ctx.logRateLimited("fastplace-write",
            "FastPlace: could not clear the item-use cooldown.", 5000);
    }
}

} // namespace game
} // namespace lc
