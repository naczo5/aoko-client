#pragma once
// modules/module_host.h
// Owns cross-version modules that only need BridgeContext + GameView +
// SharedConfig + monotonic wall-clock time. Adding one of these modules means
// adding it here instead of wiring globals, timers, status-clearing edges and
// teardown separately in both bridge.cpp and bridge_261.cpp.

#include "../bridge_config.h"
#include "../game/bridge_context.h"
#include "../game/game_view.h"
#include "fullbright.h"
#include "no_jump_delay.h"

namespace lc {
namespace game {

class SharedModuleHost {
public:
    // True when any hosted module should run this worker pass.
    bool needsTick(const lc::SharedConfig& cfg, unsigned int nowMs) const;

    // Runs every due hosted module and updates edge-tracking state.
    void tick(BridgeContext& ctx, GameView& view, const lc::SharedConfig& cfg,
              unsigned int nowMs);

    // Tightens the worker sleep deadline for active hosted modules.
    void considerSleep(unsigned int* sleepMs, unsigned int nowMs,
                       const lc::SharedConfig& cfg) const;

    // Immediate best-effort cleanup for detach, remap, and world transitions.
    void resetAll(BridgeContext& ctx, GameView& view);

    // Clears hosted module enable flags on TCP client disconnect so the worker
    // thread unwinds any owned state safely without cross-thread JNI calls.
    void disableOnDisconnect(lc::SharedConfig& cfg) const;

    bool hasActiveWork() const;

private:
    NoJumpDelayModule noJumpDelay_;
    bool noJumpDelayWasEnabled_ = false;
    unsigned int lastNoJumpDelayMs_ = 0;

    FullbrightModule fullbright_;
    unsigned int lastFullbrightMs_ = 0;
};

} // namespace game
} // namespace lc
