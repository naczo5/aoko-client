// modules/reach.cpp
// Shared Reach implementation used by both native bridges.

#include "reach.h"

namespace lc {
namespace game {

reach::ReachSettings ReachModule::settings(const lc::SharedConfig& cfg,
                                           float reachMax) const {
    reach::ReachSettings out;
    out.enabled = cfg.reachEnabled;
    out.minRange = cfg.reachMin;
    out.maxRange = reachMax;
    out.chance = cfg.reachChance;
    out.chanceMode = cfg.reachChanceMode;
    out.onlyWhileSprinting = cfg.reachOnlyWhileSprinting;
    out.disableInWater = cfg.reachDisableInWater;
    out.verticalCheck = cfg.reachVerticalCheck;
    return out;
}

void ReachModule::tick(BridgeContext& ctx, GameView& view,
                       const lc::SharedConfig& cfg, float reachMax) {
    (void)ctx;
    if (!cfg.reachEnabled) {
        engine_.Reset();
        return;
    }

    const RuntimeFlags flags = view.runtimeFlags();
    if (!flags.mapped || !flags.inWorld || flags.screenOpen ||
        flags.worldTransitionActive) {
        return;
    }

    int targetId = 0;
    CrosshairInfo crosshair;
    if (view.readCrosshair(crosshair) && crosshair.entityIdValid) {
        targetId = crosshair.entityId;
    }

    bool isSprinting = false;
    view.readSprinting(isSprinting);

    bool inWater = false;
    bool inLava = false;
    view.readFluidState(inWater, inLava);

    const reach::ReachSettings reachSettings = settings(cfg, reachMax);
    const bool isAllowed = reach::IsReachAllowed(
        reachSettings, isSprinting, inWater || inLava);
    engine_.OnTick(isAllowed, reachSettings.chance, targetId);
}

void ReachModule::onAttack() {
    engine_.OnAttack();
}

void ReachModule::reset() {
    engine_.Reset();
}

void ReachModule::clearState(BridgeContext& ctx) {
    engine_.Reset();
    ctx.setModuleStatus("reach", "");
}

} // namespace game
} // namespace lc
