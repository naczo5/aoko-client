#pragma once
// modules/fullbright.h
// Shared Fullbright module: saves client gamma, ramps it up to fullbright, and
// restores the saved value on disable/reset unless the user changed it manually.

#include "../bridge_config.h"
#include "../game/bridge_context.h"
#include "../game/game_view.h"
#include "../win_sync.h"

namespace lc {
namespace game {

class FullbrightModule {
public:
    void tick(BridgeContext& ctx, GameView& view, const lc::SharedConfig& cfg,
              unsigned int nowMs);
    // Immediate restore on world leave or detach.
    void reset(BridgeContext& ctx, GameView& view);
    bool active() const;

private:
    static constexpr float kTargetGamma = 15.0f;
    static constexpr float kRampPerSecond = 10.0f;
    static constexpr float kManualEditEpsilon = 0.05f;

    bool restoreImmediateLocked(GameView& view);

    mutable Mutex mutex_;
    bool hasSaved_ = false;
    float originalGamma_ = 0.0f;
    float lastWrittenGamma_ = 0.0f;
    bool hasLastTickMs_ = false;
    unsigned int lastTickMs_ = 0;
};

} // namespace game
} // namespace lc
