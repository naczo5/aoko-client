// modules/freecam.cpp
// Shared Freecam lifecycle and Ownership coordinator used by both native bridges.

#include "freecam.h"

namespace lc {
namespace game {

freecam::FreecamConfig FreecamModule::ExtractConfig(const lc::SharedConfig& cfg) {
    freecam::FreecamConfig out;
    out.enabled = cfg.freecam;
    out.speed = freecam::ClampSpeed(cfg.freecamSpeed);
    out.staySneaking = cfg.freecamStaySneaking;
    out.disableOnDamage = cfg.freecamDisableOnDamage;
    out.allowInteract = cfg.freecamAllowInteract;
    out.showBody = cfg.freecamShowBody;
    return out;
}

bool FreecamModule::active() const {
    LockGuard lock(mutex_);
    return core_.active();
}

bool FreecamModule::disarmed() const {
    LockGuard lock(mutex_);
    return core_.disarmedUntilToggle();
}

freecam::FreecamPose FreecamModule::pose() const {
    LockGuard lock(mutex_);
    return core_.pose();
}

void FreecamModule::stepCamera(const freecam::FreecamInput& input, double dtSeconds) {
    LockGuard lock(mutex_);
    core_.stepCamera(input, dtSeconds);
}

void FreecamModule::applyLookDelta(double deltaYawDeg, double deltaPitchDeg) {
    LockGuard lock(mutex_);
    core_.applyLookDelta(deltaYawDeg, deltaPitchDeg);
}

void FreecamModule::acquireLeasesLocked(BridgeContext& ctx, bool allowInteract) {
    Ownership& ownership = ctx.ownership();
    if (!lookLease_.held()) lookLease_ = ownership.acquireLease(Resource::Look, Owner::Freecam);
    if (!forwardLease_.held()) forwardLease_ = ownership.acquireLease(Resource::Forward, Owner::Freecam);
    if (!jumpLease_.held()) jumpLease_ = ownership.acquireLease(Resource::Jump, Owner::Freecam);
    if (!sneakLease_.held()) sneakLease_ = ownership.acquireLease(Resource::Sneak, Owner::Freecam);
    if (!sprintLease_.held()) sprintLease_ = ownership.acquireLease(Resource::Sprint, Owner::Freecam);
    updateInteractLeasesLocked(ctx, allowInteract);
}

void FreecamModule::updateInteractLeasesLocked(BridgeContext& ctx, bool allowInteract) {
    Ownership& ownership = ctx.ownership();
    if (!allowInteract) {
        if (!attackLease_.held()) attackLease_ = ownership.acquireLease(Resource::Attack, Owner::Freecam);
        if (!useItemLease_.held()) useItemLease_ = ownership.acquireLease(Resource::UseItem, Owner::Freecam);
    } else {
        attackLease_.release();
        useItemLease_.release();
    }
}

void FreecamModule::releaseLeasesLocked(BridgeContext&) {
    lookLease_.release();
    forwardLease_.release();
    jumpLease_.release();
    sneakLease_.release();
    sprintLease_.release();
    attackLease_.release();
    useItemLease_.release();
}

void FreecamModule::reset(BridgeContext& ctx, FreecamBackend& backend,
                          bool preserveDisarm, bool inWorld) {
    {
        LockGuard lock(mutex_);
        core_.reset(preserveDisarm);
        releaseLeasesLocked(ctx);
    }
    backend.onReset(inWorld);
    ctx.setModuleStatus("freecam", "");
}

void FreecamModule::tick(BridgeContext& ctx, GameView& view, FreecamBackend& backend,
                         const lc::SharedConfig& cfg) {
    const freecam::FreecamConfig fcCfg = ExtractConfig(cfg);
    if (!fcCfg.enabled) {
        bool wasActive = false;
        {
            LockGuard lock(mutex_);
            freecam::FreecamObservation emptyObs;
            wasActive = (core_.tick(fcCfg, emptyObs) == freecam::FreecamEvent::ExitedManual);
            releaseLeasesLocked(ctx);
        }
        if (wasActive) {
            backend.onExited();
        }
        ctx.setModuleStatus("freecam", "");
        return;
    }

    const RuntimeFlags flags = view.runtimeFlags();
    if (flags.mapped && flags.inWorld && !flags.worldTransitionActive) {
        std::string reason;
        if (!backend.ensureArmed(reason)) {
            bool wasActive = false;
            {
                LockGuard lock(mutex_);
                wasActive = core_.active();
                if (wasActive) {
                    core_.reset();
                }
                releaseLeasesLocked(ctx);
            }
            if (wasActive) backend.onExited();
            ctx.setModuleStatus("freecam",
                reason.empty() ? "Camera hooks unavailable on this client" : reason);
            return;
        }
    }

    freecam::FreecamObservation obs;
    obs.mapped = flags.mapped;
    obs.inWorld = flags.inWorld && !flags.worldTransitionActive;
    obs.screenOpen = flags.screenOpen;

    if (obs.mapped && obs.inWorld) {
        PlayerState player;
        if (view.readPlayer(player) && player.available) {
            obs.positionValid = player.positionValid;
            obs.playerX = player.x;
            obs.playerY = player.y;
            obs.playerZ = player.z;
            obs.eyeYValid = player.eyeYValid;
            obs.playerEyeY = player.eyeY;
            obs.rotationValid = player.rotationValid;
            obs.playerYaw = player.yaw;
            obs.playerPitch = player.pitch;
        }
        obs.worldIdentityValid = view.readWorldIdentity(obs.worldIdentity);
        obs.healthValid = view.readHealth(obs.health);
        obs.hurtTimeValid = view.readHurtTime(obs.hurtTime);
        obs.sneakingValid = view.readSneaking(obs.sneaking);
        int viewMode = 0;
        if (backend.readThirdPersonView(viewMode)) {
            obs.thirdPersonView = viewMode;
        }
    }

    freecam::FreecamEvent event = freecam::FreecamEvent::None;
    freecam::FreecamPose currentPose;
    {
        LockGuard lock(mutex_);
        event = core_.tick(fcCfg, obs);
        currentPose = core_.pose();
        if (event == freecam::FreecamEvent::Entered) {
            acquireLeasesLocked(ctx, fcCfg.allowInteract);
        } else if (currentPose.active) {
            acquireLeasesLocked(ctx, fcCfg.allowInteract);
        } else {
            releaseLeasesLocked(ctx);
        }
    }

    switch (event) {
    case freecam::FreecamEvent::Entered:
        ctx.setModuleStatus("freecam", "");
        backend.onEntered(currentPose, fcCfg);
        break;
    case freecam::FreecamEvent::ExitedManual:
        ctx.setModuleStatus("freecam", "");
        backend.onExited();
        break;
    case freecam::FreecamEvent::ExitedDamage:
        backend.onExited();
        ctx.setModuleStatus("freecam", "Paused on damage (toggle off/on)");
        ctx.notify(NotifyLevel::Warning, "freecam", "Freecam",
                   "Disabled on damage. Toggle Freecam to re-enter.");
        break;
    case freecam::FreecamEvent::ExitedDeath:
        backend.onExited();
        ctx.setModuleStatus("freecam", "Paused on death (toggle off/on)");
        ctx.notify(NotifyLevel::Warning, "freecam", "Freecam",
                   "Disabled on death. Toggle Freecam to re-enter.");
        break;
    case freecam::FreecamEvent::ExitedWorldChange:
        backend.onExited();
        ctx.setModuleStatus("freecam", "Paused on world change (toggle off/on)");
        ctx.notify(NotifyLevel::Info, "freecam", "Freecam",
                   "Disabled on world change. Toggle Freecam to re-enter.");
        break;
    case freecam::FreecamEvent::ExitedUnmapped:
        backend.onExited();
        ctx.setModuleStatus("freecam", "");
        break;
    case freecam::FreecamEvent::None:
        if (currentPose.active) {
            ctx.setModuleStatus("freecam", "");
            backend.onActiveTick(currentPose, fcCfg);
        }
        break;
    }
}

} // namespace game
} // namespace lc
