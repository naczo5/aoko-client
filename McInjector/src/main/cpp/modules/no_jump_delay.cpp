// modules/no_jump_delay.cpp
// Shared NoJumpDelay implementation used by both native bridges.

#include "no_jump_delay.h"

namespace lc {
namespace game {

void NoJumpDelayModule::tick(BridgeContext& ctx, GameView& view,
                             const lc::SharedConfig& cfg) {
    if (!cfg.noJumpDelay) {
        ctx.setModuleStatus("nojumpdelay", "");
        return;
    }
    const RuntimeFlags flags = view.runtimeFlags();
    if (!flags.mapped || !flags.inWorld || view.screenOpen()) return;

    const bool mapped = view.hasJumpCooldown();
    ctx.setModuleStatus("nojumpdelay",
        mapped ? "" : "Missing LivingEntity.jumpTicks mapping");
    if (!mapped) return;

    if (!view.clearJumpCooldown()) {
        ctx.logRateLimited("nojumpdelay-write",
            "NoJumpDelay: could not clear jump cooldown.", 5000);
    }
}

} // namespace game
} // namespace lc
