#pragma once
// modules/velocity.h
// Shared Velocity module: scales incoming player knockback on a new hurt edge
// with per-hit chance and retained horizontal/vertical percentages.
//
// LegacyImmediate mirrors bridge.cpp's UpdateVelocity (immediate whole-motion
// scale on the new hurt edge). ModernPending mirrors bridge_261.cpp's
// UpdateVelocity (pre-hit baseline, 120 ms pending capture of the velocity
// delta).

#include "../bridge_config.h"
#include "../game/bridge_context.h"
#include "../game/game_view.h"
#include "../win_sync.h"

namespace lc {
namespace game {

enum class VelocityMode {
    LegacyImmediate = 0,
    ModernPending
};

class VelocityModule {
public:
    explicit VelocityModule(VelocityMode mode = VelocityMode::LegacyImmediate);

    VelocityMode mode() const { return mode_; }

    void tick(BridgeContext& ctx, GameView& view, const lc::SharedConfig& cfg);
    void reset(BridgeContext& ctx, GameView& view);
    void clearState(BridgeContext& ctx);

    // Last successfully sampled hurtTime. Preserved when the hurtTime mapping
    // cannot be read so No Hurt Cam and the next edge keep a safe baseline.
    int lastHurtTime() const;
    // True while either a pending knockback capture or hurt-edge decay tracking
    // still needs ticks.
    bool hasPending() const;
    // True only while a ModernPending knockback capture window is open.
    bool pendingWindowActive() const;

private:
    void tickLegacyLocked(GameView& view, const lc::SharedConfig& cfg);
    void tickModernLocked(BridgeContext& ctx, GameView& view,
                          const lc::SharedConfig& cfg);
    void resetAllLocked();

    VelocityMode mode_;
    mutable Mutex mutex_;
    int lastHurtTime_;
    unsigned long long pendingUntilMs_;
    double pendingHScale_;
    double pendingVScale_;
    double baselineX_;
    double baselineY_;
    double baselineZ_;
    double prevX_;
    double prevY_;
    double prevZ_;
    bool prevValid_;
};

} // namespace game
} // namespace lc
