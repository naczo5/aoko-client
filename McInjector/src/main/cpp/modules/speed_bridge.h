#pragma once
// modules/speed_bridge.h
// Shared SpeedBridge module: edge direction tracking, block-support probe,
// sneak hysteresis and synthetic sneak ownership over GameView.

#include "../bridge_config.h"
#include "../game/bridge_context.h"
#include "../game/game_view.h"

#include <windows.h>

namespace lc {
namespace game {

class SpeedBridgeModule {
public:
    SpeedBridgeModule()
        : haveLastPos_(false), lastX_(0.0), lastZ_(0.0), dirX_(0), dirZ_(0),
          wasEdge_(false), lastEdgeMs_(0), managingSneak_(false),
          releasePending_(false), haveLogged_(false), loggedSneak_(false) {}

    void tick(BridgeContext& ctx, GameView& view, const lc::SharedConfig& cfg);
    // World leave / detach: retry the sneak release and reset direction tracking.
    void shutdown(BridgeContext& ctx, GameView& view);
    // Remap / JVM teardown: drop ownership and state without touching JNI.
    void clearState(BridgeContext& ctx);
    void resetTracking();

    bool busy() const { return managingSneak_ || releasePending_; }

private:
    void updateDirection(double x, double z);
    bool edgeUnsupported(GameView& view, const lc::SharedConfig& cfg,
                         const PlayerState& player);
    void setSneak(BridgeContext& ctx, GameView& view, bool shouldSneak);
    void releaseSneak(BridgeContext& ctx, GameView& view);

    bool haveLastPos_;
    double lastX_;
    double lastZ_;
    int dirX_;
    int dirZ_;
    bool wasEdge_;
    DWORD lastEdgeMs_;
    bool managingSneak_;
    bool releasePending_;
    bool haveLogged_;
    bool loggedSneak_;
};

} // namespace game
} // namespace lc
