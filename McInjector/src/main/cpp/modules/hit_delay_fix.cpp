// modules/hit_delay_fix.cpp
// Shared HitDelayFix implementation used by both native bridges.

#include "hit_delay_fix.h"

namespace lc {
namespace game {

void HitDelayFixModule::tick(BridgeContext& ctx, GameView& view,
                             const lc::SharedConfig& cfg) {
    if (!cfg.hitDelayFixEnabled) return;
    const RuntimeFlags flags = view.runtimeFlags();
    if (!flags.mapped || !flags.inWorld || view.screenOpen()) return;
    if (!view.clearMissDelay()) {
        ctx.logRateLimited("hitdelayfix-mapping",
            "HitDelayFix: miss-delay mapping unavailable; module will remain idle.",
            5000);
    }
}

} // namespace game
} // namespace lc
