#pragma once
// modules/anti_debuff.h
// Shared AntiDebuff module: removes Nausea and Darkness locally while leaving
// Blindness in the effect map. Blindness fog is suppressed render-only by the
// version's fog hook, or by the legacy glFogf fallback flag until it arms.

#include "../bridge_config.h"
#include "../game/bridge_context.h"
#include "../game/game_view.h"
#include "../win_sync.h"

#include <windows.h>

namespace lc {
namespace game {

class AntiDebuffModule {
public:
    AntiDebuffModule()
        : lastTickMs_(0), fogHookArmed_(false), loggedHookArmed_(false),
          fogSuppress_(false) {}

    void tick(BridgeContext& ctx, GameView& view, const lc::SharedConfig& cfg);

    // Render-thread reader for the legacy glFogf hook. The background module
    // thread owns writes, so the flag is guarded by a Mutex.
    bool fogSuppress() const;

    // World leave / module reset: clear the throttle, hook cache and fog flag.
    void reset();
    // Remap / JVM teardown: drop transient state without touching JNI.
    void clearState(BridgeContext& ctx);

private:
    void setFogSuppress(bool suppress);

    DWORD lastTickMs_;
    bool fogHookArmed_;
    bool loggedHookArmed_;
    mutable Mutex fogMutex_;
    bool fogSuppress_;
};

} // namespace game
} // namespace lc
