#pragma once
// freecam_core.h
// Pure, testable C++11 state machine and flight kinematics for Freecam.
// No JNI, no Win32, no rendering dependencies.

#include <algorithm>
#include <cmath>

namespace lc {
namespace freecam {

struct FreecamConfig {
    bool enabled = false;
    float speed = 1.0f;           // Multiplier: 1.0 = 10 blocks/sec, sprint = 2x
    bool staySneaking = true;
    bool disableOnDamage = true;
    bool allowInteract = false;
    bool showBody = true;
};

struct FreecamObservation {
    bool mapped = false;
    bool inWorld = false;
    bool worldIdentityValid = false;
    int worldIdentity = 0;
    bool screenOpen = false;
    bool positionValid = false;
    double playerX = 0.0;
    double playerY = 0.0;
    double playerZ = 0.0;
    bool eyeYValid = false;
    double playerEyeY = 0.0;
    bool rotationValid = false;
    float playerYaw = 0.0f;
    float playerPitch = 0.0f;
    int thirdPersonView = 0;      // 0 = first, 1 = third back, 2 = third front
    bool healthValid = false;
    float health = 20.0f;
    bool hurtTimeValid = false;
    int hurtTime = 0;
    bool sneakingValid = false;
    bool sneaking = false;
};

struct FreecamInput {
    bool forward = false;
    bool backward = false;
    bool left = false;
    bool right = false;
    bool up = false;
    bool down = false;
    bool sprint = false;
    bool screenOpen = false;
};

struct FreecamPose {
    bool active = false;
    double x = 0.0;
    double y = 0.0;
    double z = 0.0;
    float yaw = 0.0f;
    float pitch = 0.0f;
    double bodyX = 0.0;
    double bodyY = 0.0;
    double bodyZ = 0.0;
    bool staySneaking = false;
    bool allowInteract = false;
    bool showBody = true;
    bool screenOpen = false;
    double distanceFromBody = 0.0;
};

enum class FreecamEvent {
    None = 0,
    Entered,
    ExitedManual,
    ExitedDamage,
    ExitedDeath,
    ExitedWorldChange,
    ExitedUnmapped
};

inline float ClampSpeed(float speed) {
    if (!std::isfinite(speed)) return 1.0f;
    return (std::max)(0.2f, (std::min)(5.0f, speed));
}

inline float ClampPitch(float pitch) {
    if (!std::isfinite(pitch)) return 0.0f;
    return (std::max)(-90.0f, (std::min)(90.0f, pitch));
}

inline float WrapYawDegrees(float yaw) {
    if (!std::isfinite(yaw)) return 0.0f;
    double wrapped = std::fmod(static_cast<double>(yaw), 360.0);
    if (wrapped > 180.0) wrapped -= 360.0;
    if (wrapped < -180.0) wrapped += 360.0;
    return static_cast<float>(wrapped);
}

inline double ComputeDistance(double x1, double y1, double z1,
                              double x2, double y2, double z2) {
    const double dx = x1 - x2;
    const double dy = y1 - y2;
    const double dz = z1 - z2;
    return std::sqrt(dx * dx + dy * dy + dz * dz);
}

class FreecamCore {
public:
    static constexpr double kBaseBlocksPerSecond = 10.0;
    static constexpr double kSprintMultiplier = 2.0;
    static constexpr double kMaxStepSeconds = 0.1;
    static constexpr double kDefaultEyeHeight = 1.62;
    static constexpr double kShowBodyMinDistance = 1.25;

    FreecamEvent tick(const FreecamConfig& cfg, const FreecamObservation& obs) {
        if (!cfg.enabled) {
            disarmedUntilToggle_ = false;
            if (active_) {
                clearActive();
                return FreecamEvent::ExitedManual;
            }
            return FreecamEvent::None;
        }

        if (!obs.mapped || !obs.inWorld) {
            if (active_) {
                clearActive();
                disarmedUntilToggle_ = true;
                return FreecamEvent::ExitedUnmapped;
            }
            return FreecamEvent::None;
        }

        if (active_) {
            if (obs.worldIdentityValid && hasWorldIdentity_ &&
                obs.worldIdentity != worldIdentity_) {
                clearActive();
                disarmedUntilToggle_ = true;
                return FreecamEvent::ExitedWorldChange;
            }

            if (obs.healthValid && std::isfinite(obs.health) && obs.health <= 0.0f) {
                clearActive();
                disarmedUntilToggle_ = true;
                return FreecamEvent::ExitedDeath;
            }

            if (cfg.disableOnDamage) {
                const bool hurtRise = obs.hurtTimeValid && obs.hurtTime > 0 &&
                    hasLastHurtTime_ && obs.hurtTime > lastHurtTime_;
                const bool healthDrop = obs.healthValid && std::isfinite(obs.health) &&
                    hasLastHealth_ && (obs.health + 1e-3f) < lastHealth_;
                if (hurtRise || healthDrop) {
                    clearActive();
                    disarmedUntilToggle_ = true;
                    return FreecamEvent::ExitedDamage;
                }
            }

            if (obs.worldIdentityValid && !hasWorldIdentity_) {
                worldIdentity_ = obs.worldIdentity;
                hasWorldIdentity_ = true;
            }
            if (obs.healthValid && std::isfinite(obs.health)) {
                lastHealth_ = obs.health;
                hasLastHealth_ = true;
            }
            if (obs.hurtTimeValid) {
                lastHurtTime_ = obs.hurtTime;
                hasLastHurtTime_ = true;
            }
            if (obs.positionValid &&
                std::isfinite(obs.playerX) &&
                std::isfinite(obs.playerY) &&
                std::isfinite(obs.playerZ)) {
                bodyX_ = obs.playerX;
                bodyY_ = obs.playerY;
                bodyZ_ = obs.playerZ;
            }
            if (!cfg.staySneaking) {
                staySneakingActive_ = false;
            }
            allowInteract_ = cfg.allowInteract;
            showBody_ = cfg.showBody;
            screenOpen_ = obs.screenOpen;
            speed_ = ClampSpeed(cfg.speed);
            return FreecamEvent::None;
        }

        // Not active yet: wait for a clean toggle if previously auto-disabled.
        if (disarmedUntilToggle_) return FreecamEvent::None;

        if (!obs.positionValid || !obs.rotationValid) return FreecamEvent::None;
        if (!std::isfinite(obs.playerX) || !std::isfinite(obs.playerY) ||
            !std::isfinite(obs.playerZ) || !std::isfinite(obs.playerYaw) ||
            !std::isfinite(obs.playerPitch)) {
            return FreecamEvent::None;
        }
        if (obs.healthValid && std::isfinite(obs.health) && obs.health <= 0.0f) {
            return FreecamEvent::None;
        }

        const double startEyeY = (obs.eyeYValid && std::isfinite(obs.playerEyeY))
            ? obs.playerEyeY
            : (obs.playerY + kDefaultEyeHeight);

        float startYaw = obs.playerYaw;
        float startPitch = obs.playerPitch;
        if (obs.thirdPersonView == 2) {
            startYaw += 180.0f;
            startPitch = -startPitch;
        }

        active_ = true;
        bodyX_ = obs.playerX;
        bodyY_ = obs.playerY;
        bodyZ_ = obs.playerZ;
        x_ = obs.playerX;
        y_ = startEyeY;
        z_ = obs.playerZ;
        yaw_ = WrapYawDegrees(startYaw);
        pitch_ = ClampPitch(startPitch);
        hasWorldIdentity_ = obs.worldIdentityValid;
        worldIdentity_ = obs.worldIdentity;
        hasLastHealth_ = obs.healthValid && std::isfinite(obs.health);
        lastHealth_ = obs.health;
        hasLastHurtTime_ = obs.hurtTimeValid;
        lastHurtTime_ = obs.hurtTime;
        staySneakingActive_ = cfg.staySneaking && obs.sneakingValid && obs.sneaking;
        allowInteract_ = cfg.allowInteract;
        showBody_ = cfg.showBody;
        screenOpen_ = obs.screenOpen;
        speed_ = ClampSpeed(cfg.speed);
        return FreecamEvent::Entered;
    }

    void stepCamera(const FreecamInput& input, double dtSeconds) {
        if (!active_ || screenOpen_ || input.screenOpen) return;
        if (!std::isfinite(dtSeconds) || dtSeconds <= 0.0) return;

        const double dt = dtSeconds > kMaxStepSeconds ? kMaxStepSeconds : dtSeconds;
        const double moveFwd = (input.forward ? 1.0 : 0.0) - (input.backward ? 1.0 : 0.0);
        const double moveRight = (input.right ? 1.0 : 0.0) - (input.left ? 1.0 : 0.0);
        const double moveUp = (input.up ? 1.0 : 0.0) - (input.down ? 1.0 : 0.0);
        if (moveFwd == 0.0 && moveRight == 0.0 && moveUp == 0.0) return;

        const double speedBps = kBaseBlocksPerSecond * static_cast<double>(speed_) *
            (input.sprint ? kSprintMultiplier : 1.0);
        const double step = speedBps * dt;

        static constexpr double kDegToRad = 3.14159265358979323846 / 180.0;
        const double yawRad = static_cast<double>(yaw_) * kDegToRad;
        // Minecraft coordinates: yaw=0 faces +Z (South), right is -X (West).
        double dx = -std::sin(yawRad) * moveFwd - std::cos(yawRad) * moveRight;
        double dz = std::cos(yawRad) * moveFwd - std::sin(yawRad) * moveRight;

        const double hDist = std::sqrt(dx * dx + dz * dz);
        if (hDist > 1e-6) {
            dx /= hDist;
            dz /= hDist;
        }

        const double nextX = x_ + dx * step;
        const double nextY = y_ + moveUp * step;
        const double nextZ = z_ + dz * step;
        if (std::isfinite(nextX) && std::isfinite(nextY) && std::isfinite(nextZ)) {
            x_ = nextX;
            y_ = nextY;
            z_ = nextZ;
        }
    }

    void applyLookDelta(double deltaYawDeg, double deltaPitchDeg) {
        if (!active_ || screenOpen_) return;
        if (!std::isfinite(deltaYawDeg) || !std::isfinite(deltaPitchDeg)) return;
        yaw_ = WrapYawDegrees(static_cast<float>(static_cast<double>(yaw_) + deltaYawDeg));
        pitch_ = ClampPitch(static_cast<float>(static_cast<double>(pitch_) + deltaPitchDeg));
    }

    void reset(bool preserveDisarm = false) {
        clearActive();
        if (!preserveDisarm) {
            disarmedUntilToggle_ = false;
        }
    }

    bool active() const { return active_; }
    bool disarmedUntilToggle() const { return disarmedUntilToggle_; }

    FreecamPose pose() const {
        FreecamPose out;
        out.active = active_;
        out.x = x_;
        out.y = y_;
        out.z = z_;
        out.yaw = yaw_;
        out.pitch = pitch_;
        out.bodyX = bodyX_;
        out.bodyY = bodyY_;
        out.bodyZ = bodyZ_;
        out.staySneaking = staySneakingActive_;
        out.allowInteract = allowInteract_;
        out.showBody = showBody_;
        out.screenOpen = screenOpen_;
        out.distanceFromBody = active_ ? ComputeDistance(x_, y_, z_, bodyX_, bodyY_, bodyZ_) : 0.0;
        return out;
    }

private:
    void clearActive() {
        active_ = false;
        staySneakingActive_ = false;
        allowInteract_ = false;
        screenOpen_ = false;
        hasWorldIdentity_ = false;
        worldIdentity_ = 0;
        hasLastHealth_ = false;
        lastHealth_ = 0.0f;
        hasLastHurtTime_ = false;
        lastHurtTime_ = 0;
    }

    bool active_ = false;
    bool disarmedUntilToggle_ = false;
    double x_ = 0.0;
    double y_ = 0.0;
    double z_ = 0.0;
    float yaw_ = 0.0f;
    float pitch_ = 0.0f;
    double bodyX_ = 0.0;
    double bodyY_ = 0.0;
    double bodyZ_ = 0.0;
    bool staySneakingActive_ = false;
    bool allowInteract_ = false;
    bool showBody_ = true;
    bool screenOpen_ = false;
    float speed_ = 1.0f;
    bool hasWorldIdentity_ = false;
    int worldIdentity_ = 0;
    bool hasLastHealth_ = false;
    float lastHealth_ = 0.0f;
    bool hasLastHurtTime_ = false;
    int lastHurtTime_ = 0;
};

} // namespace freecam
} // namespace lc
