#pragma once

#include <cmath>
#include <cstdint>

namespace aoko {
namespace ui {

struct EffectEvent {
    double x = 0, y = 0, z = 0;
    uint64_t born = 0;
};

struct EffectFrame {
    EffectEvent hits[8];
    EffectEvent jumps[3];
    unsigned hitIndex = 0, jumpIndex = 0;
};

struct TargetSample {
    uint64_t id = 0;
    double x = 0, y = 0, z = 0;
    int hurt = -1;
};

// One observation per player scan. A vanilla attack timestamp selects a player.
// A fresh damage edge on that player confirms the particle burst.
struct AttackSample {
    TargetSample attacked, crosshair;
    int attackTick = -1;
    int swingTick = -1;
};

class AttackTracker {
    int tick_ = -1, swing_ = -1;
    uint64_t target_ = 0, selectedAt_ = 0, pending_ = 0, pendingAt_ = 0;
    TargetSample previousAttack_, previousCrosshair_;
    uint64_t lastSample_ = 0;

    bool freshDamage(const TargetSample& p) const {
        if (!p.id || p.hurt <= 0) return false;
        int previous = previousCrosshair_.id == p.id ? previousCrosshair_.hurt :
                       previousAttack_.id == p.id ? previousAttack_.hurt : -1;
        return previous >= 0 ? p.hurt > previous : p.hurt >= 9;
    }
public:
    uint64_t selected(uint64_t now) const {
        return now - selectedAt_ < 3000 ? target_ : 0;
    }

    void update(const AttackSample& sample, uint64_t now, bool particles, EffectFrame& frame) {
        const bool continuous = lastSample_ && now - lastSample_ < 300;
        if (!continuous) *this = AttackTracker();
        const bool attack = continuous && tick_ >= 0 && sample.attackTick > tick_;
        const bool swing = continuous && swing_ >= 0 && sample.swingTick > 0 &&
                           (swing_ == 0 || sample.swingTick < swing_);
        if (attack) {
            target_ = sample.attacked.id;
            selectedAt_ = now;
            pending_ = target_;
            pendingAt_ = now;
        } else if (swing && sample.crosshair.id) {
            // Some clients update only the hand animation. Require damage before
            // accepting this weaker observation as a hit.
            pending_ = sample.crosshair.id;
            pendingAt_ = now;
        }
        if (pending_ && now - pendingAt_ <= 300) {
            const TargetSample& p = pending_ == sample.attacked.id ? sample.attacked : sample.crosshair;
            if (p.id == pending_ && freshDamage(p)) {
                target_ = pending_;
                selectedAt_ = now;
                pending_ = 0;
                if (particles) {
                    EffectEvent& e = frame.hits[frame.hitIndex++ % 8];
                    e.x = p.x; e.y = p.y + 1.15; e.z = p.z; e.born = now;
                }
            }
        }
        tick_ = sample.attackTick;
        swing_ = sample.swingTick;
        previousAttack_ = sample.attacked;
        previousCrosshair_ = sample.crosshair;
        lastSample_ = now;
    }
};

class JumpTracker {
    EffectEvent ground_;
public:
    void sample(double x, double y, double z, bool grounded, bool jumping,
                uint64_t now, EffectFrame& frame) {
        if (!std::isfinite(x) || !std::isfinite(y) || !std::isfinite(z)) {
            ground_ = EffectEvent();
        } else if (grounded) {
            ground_.x = x; ground_.y = y; ground_.z = z; ground_.born = now;
        } else if (ground_.born) {
            const double rise = y - ground_.y;
            if (jumping && now - ground_.born <= 150 && rise > 0.08 && rise < 1.6 &&
                std::hypot(x - ground_.x, z - ground_.z) < 1.5) {
                ground_.born = now;
                frame.jumps[frame.jumpIndex++ % 3] = ground_;
            }
            if (rise != 0.0 || now - ground_.born > 150) ground_ = EffectEvent();
        }
    }
};

} // namespace ui
} // namespace aoko
