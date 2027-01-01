#pragma once
// modules/freecam.h
// Shared Freecam module coordinator: observes GameView state, drives
// FreecamCore lifecycle (enable/disable, damage/death/world-change auto-exit),
// acquires/releases Ownership leases, and synchronizes the versioned backend
// (JVMTI render/input hooks in production, fakes in unit tests).

#include "../bridge_config.h"
#include "../freecam_core.h"
#include "../game/bridge_context.h"
#include "../game/game_view.h"
#include "../game/ownership.h"
#include "../win_sync.h"

#include <string>

namespace lc {
namespace game {

class FreecamBackend {
public:
    virtual ~FreecamBackend() {}

    // Ensures camera/turn/input hooks are armed. Returns false when hooks are
    // unavailable on the running client; `outReason` carries the user-visible reason.
    virtual bool ensureArmed(std::string& outReason) = 0;

    // Reads the current camera perspective (0 = first, 1 = third back, 2 = third front).
    // Returns false when unavailable (caller defaults to 0).
    virtual bool readThirdPersonView(int& outView) = 0;

    // Publishes the updated Freecam pose to the render-thread hook.
    virtual void onEntered(const freecam::FreecamPose& pose,
                           const freecam::FreecamConfig& cfg) = 0;
    virtual void onActiveTick(const freecam::FreecamPose& pose,
                              const freecam::FreecamConfig& cfg) = 0;
    virtual void onExited() = 0;

    // Immediate best-effort cleanup for detach, remap, or world transition.
    virtual void onReset(bool inWorld) = 0;
};

class FreecamModule {
public:
    void tick(BridgeContext& ctx, GameView& view, FreecamBackend& backend,
              const lc::SharedConfig& cfg);
    void reset(BridgeContext& ctx, FreecamBackend& backend,
               bool preserveDisarm = false, bool inWorld = false);

    bool active() const;
    bool disarmed() const;
    freecam::FreecamPose pose() const;

    // Called from render-thread hooks to advance camera kinematics safely under lock.
    void stepCamera(const freecam::FreecamInput& input, double dtSeconds);
    void applyLookDelta(double deltaYawDeg, double deltaPitchDeg);

private:
    static freecam::FreecamConfig ExtractConfig(const lc::SharedConfig& cfg);
    void acquireLeasesLocked(BridgeContext& ctx, bool allowInteract);
    void releaseLeasesLocked(BridgeContext& ctx);
    void updateInteractLeasesLocked(BridgeContext& ctx, bool allowInteract);

    mutable Mutex mutex_;
    freecam::FreecamCore core_;
    Ownership::Lease lookLease_;
    Ownership::Lease forwardLease_;
    Ownership::Lease jumpLease_;
    Ownership::Lease sneakLease_;
    Ownership::Lease sprintLease_;
    Ownership::Lease attackLease_;
    Ownership::Lease useItemLease_;
};

} // namespace game
} // namespace lc
