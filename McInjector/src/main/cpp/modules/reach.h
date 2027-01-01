#pragma once
// modules/reach.h
// Shared Reach module: owns the reach_core gating/chance state machine and
// feeds it from GameView. Version adapters own the JVMTI hooking and the
// reach-distance application.

#include "../bridge_config.h"
#include "../game/bridge_context.h"
#include "../game/game_view.h"
#include "../reach_core.h"

namespace lc {
namespace game {

class ReachModule {
public:
    ReachModule() : engine_() {}

    // Builds the engine settings from SharedConfig. reachMax stays a per-bridge
    // parameter because the two bridges use different defaults/ranges.
    reach::ReachSettings settings(const lc::SharedConfig& cfg, float reachMax) const;

    void tick(BridgeContext& ctx, GameView& view, const lc::SharedConfig& cfg,
              float reachMax);

    // Call on an attack input edge to disarm advanced-mode reach.
    void onAttack();
    // Module disabled / world leave: clear the target lock and cooldown.
    void reset();
    // Remap / JVM teardown: drop module state without touching JNI.
    void clearState(BridgeContext& ctx);

    reach::ReachEngine& engine() { return engine_; }
    const reach::ReachEngine& engine() const { return engine_; }

private:
    reach::ReachEngine engine_;
};

} // namespace game
} // namespace lc
