#pragma once

#include "jni_core/lookup.h"
#include "win_sync.h"
#include "visual_events.h"

namespace aoko {
namespace ui {

// Only the telemetry worker holds JNI references. The renderer copies a bounded
// history of world coordinates and timestamps under the frame lock.
class VisualObserver {
    struct Mappings {
        jmethodID last = nullptr, tick = nullptr, hitEntity = nullptr;
        jfieldID swing = nullptr, ground = nullptr, jumping = nullptr;
        jfieldID position[3] = {};
        jmethodID coordinate[3] = {};
        bool attackResolved = false, jumpResolved = false;
    } ids_;
    Mutex mutex_;
    EffectFrame frame_;
    JumpTracker jump_;
    AttackTracker attack_;
    uint64_t epoch_ = 0;
    bool hits_ = false, jumps_ = false, attacks_ = false;

    static bool failed(JNIEnv* env) {
        if (!env->ExceptionCheck()) return false;
        env->ExceptionClear();
        return true;
    }

    void resolveAttack(JNIEnv* env, jclass cls, bool modern) {
        if (modern) {
            lc::EnsureMethodIDAnySig(env, cls, &ids_.last,
                {"method_6052", "getAttacking", "getLastHurtMob", "m_21214_"},
                {"()Lnet/minecraft/class_1309;", "()Lnet/minecraft/entity/LivingEntity;",
                 "()Lnet/minecraft/world/entity/LivingEntity;"});
            lc::EnsureMethodID(env, cls, &ids_.tick,
                {"method_6083", "getLastAttackTime", "getLastHurtMobTimestamp", "m_21215_"}, "()I");
            lc::EnsureFieldID(env, cls, &ids_.swing,
                {"field_6279", "handSwingTicks", "swingTime", "f_20913_"}, "I");
        } else {
            lc::EnsureMethodIDAnySig(env, cls, &ids_.last,
                {"getLastAttacker", "func_110144_aD", "bf"},
                {"()Lnet/minecraft/entity/EntityLivingBase;", "()Lpr;"});
            lc::EnsureMethodID(env, cls, &ids_.tick,
                {"getLastAttackerTime", "func_142013_aG", "bg"}, "()I");
            lc::EnsureFieldID(env, cls, &ids_.swing, {"swingProgressInt", "field_110158_av", "as"}, "I");
        }
        ids_.attackResolved = true;
    }

    void resolveJump(JNIEnv* env, jclass cls, bool modern) {
        if (modern) {
            lc::EnsureFieldID(env, cls, &ids_.ground, {"field_5952", "onGround", "f_19861_"}, "Z");
            lc::EnsureFieldID(env, cls, &ids_.jumping, {"field_6282", "jumping", "f_20899_"}, "Z");
            lc::EnsureMethodID(env, cls, &ids_.coordinate[0], {"method_23317", "getX", "m_20185_"}, "()D");
            lc::EnsureMethodID(env, cls, &ids_.coordinate[1], {"method_23318", "getY", "m_20186_"}, "()D");
            lc::EnsureMethodID(env, cls, &ids_.coordinate[2], {"method_23321", "getZ", "m_20189_"}, "()D");
        } else {
            lc::EnsureFieldID(env, cls, &ids_.ground, {"onGround", "field_70122_E", "C"}, "Z");
            lc::EnsureFieldID(env, cls, &ids_.jumping, {"isJumping", "field_70703_bu", "aY"}, "Z");
            lc::EnsureFieldID(env, cls, &ids_.position[0], {"posX", "field_70165_t", "s"}, "D");
            lc::EnsureFieldID(env, cls, &ids_.position[1], {"posY", "field_70163_u", "t"}, "D");
            lc::EnsureFieldID(env, cls, &ids_.position[2], {"posZ", "field_70161_v", "u"}, "D");
        }
        ids_.jumpResolved = true;
    }

public:
    void sync(uint64_t epoch, bool attacks, bool hits, bool jumps) {
        const bool reset = epoch_ != epoch;
        if (!reset && hits == hits_ && jumps == jumps_ && attacks == attacks_) return;
        if (reset) ids_ = Mappings();
        LockGuard lock(mutex_);
        if (reset || attacks != attacks_) attack_ = AttackTracker();
        if (reset || hits != hits_) {
            for (auto& e : frame_.hits) e = EffectEvent();
        }
        if (reset || jumps != jumps_) {
            jump_ = JumpTracker();
            for (auto& e : frame_.jumps) e = EffectEvent();
        }
        epoch_ = epoch;
        attacks_ = attacks;
        hits_ = hits;
        jumps_ = jumps;
    }

    EffectFrame snapshot() {
        LockGuard lock(mutex_);
        return frame_;
    }

    void jump(JNIEnv* env, jobject mc, jfieldID player, bool modern) {
        if (!epoch_ || !jumps_ || !mc || !player) return;
        jobject self = env->GetObjectField(mc, player);
        if (failed(env) || !self) return;
        if (!ids_.jumpResolved) {
            jclass cls = env->GetObjectClass(self);
            if (!failed(env) && cls) {
                resolveJump(env, cls, modern);
                env->DeleteLocalRef(cls);
            }
        }
        double pos[3] = {};
        bool ok = ids_.ground && ids_.jumping;
        for (int i = 0; ok && i < 3; ++i) {
            if (modern && ids_.coordinate[i]) pos[i] = env->CallDoubleMethod(self, ids_.coordinate[i]);
            else if (!modern && ids_.position[i]) pos[i] = env->GetDoubleField(self, ids_.position[i]);
            else ok = false;
            if (failed(env)) ok = false;
        }
        const bool ground = ok && env->GetBooleanField(self, ids_.ground);
        if (failed(env)) ok = false;
        const bool jumping = ok && env->GetBooleanField(self, ids_.jumping);
        if (failed(env)) ok = false;
        env->DeleteLocalRef(self);
        if (ok) {
            LockGuard lock(mutex_);
            jump_.sample(pos[0], pos[1], pos[2], ground, jumping, GetTickCount64(), frame_);
        }
    }

    struct Scan {
        jobject attacked = nullptr, crosshair = nullptr;
        AttackSample sample;
        uint64_t previous = 0;

        bool needsDetails(JNIEnv* env, jobject entity, uint64_t id, int mode) const {
            if (crosshair && env->IsSameObject(entity, crosshair)) return true;
            return mode == 1 && (previous == id || (attacked && env->IsSameObject(entity, attacked)));
        }

        void observe(JNIEnv* env, jobject entity, uint64_t id, double x, double y, double z, jfieldID hurt) {
            const bool last = attacked && env->IsSameObject(entity, attacked);
            const bool aimed = crosshair && env->IsSameObject(entity, crosshair);
            if (!last && !aimed) return;
            TargetSample p;
            p.id = id; p.x = x; p.y = y; p.z = z;
            if (hurt) {
                p.hurt = env->GetIntField(entity, hurt);
                if (failed(env)) p.hurt = -1;
            }
            if (last) sample.attacked = p;
            if (aimed) sample.crosshair = p;
        }
    };

    Scan begin(JNIEnv* env, jobject mc, jobject self, bool modern, jfieldID hitField,
               jfieldID legacyEntity, jclass modernHit, bool aim) {
        Scan scan;
        if (!epoch_ || !self || (!attacks_ && !aim)) return scan;
        if (attacks_) {
            scan.previous = attack_.selected(GetTickCount64());
            if (!ids_.attackResolved) {
                jclass cls = env->GetObjectClass(self);
                if (!failed(env) && cls) {
                    resolveAttack(env, cls, modern);
                    env->DeleteLocalRef(cls);
                }
            }
            if (ids_.tick && ids_.last) {
                scan.sample.attackTick = env->CallIntMethod(self, ids_.tick);
                if (failed(env)) scan.sample.attackTick = -1;
                scan.attacked = env->CallObjectMethod(self, ids_.last);
                if (failed(env)) scan.attacked = nullptr;
            }
            if (ids_.swing) {
                scan.sample.swingTick = env->GetIntField(self, ids_.swing);
                if (failed(env)) scan.sample.swingTick = -1;
            }
        }
        if (!hitField || !mc) return scan;
        jobject hit = env->GetObjectField(mc, hitField);
        if (failed(env) || !hit) return scan;
        if (modernHit && env->IsInstanceOf(hit, modernHit)) {
            lc::EnsureMethodIDAnySig(env, modernHit, &ids_.hitEntity, {"method_17782", "getEntity"},
                {"()Lnet/minecraft/class_1297;", "()Lnet/minecraft/entity/Entity;",
                 "()Lnet/minecraft/world/entity/Entity;"});
            if (ids_.hitEntity) scan.crosshair = env->CallObjectMethod(hit, ids_.hitEntity);
        } else if (legacyEntity) scan.crosshair = env->GetObjectField(hit, legacyEntity);
        if (failed(env)) scan.crosshair = nullptr;
        env->DeleteLocalRef(hit);
        return scan;
    }

    uint64_t finish(JNIEnv* env, Scan& scan, int mode) {
        if (scan.attacked) env->DeleteLocalRef(scan.attacked);
        if (scan.crosshair) env->DeleteLocalRef(scan.crosshair);
        const uint64_t now = GetTickCount64();
        if (attacks_) {
            LockGuard lock(mutex_);
            attack_.update(scan.sample, now, hits_, frame_);
        }
        return mode == 1 ? attack_.selected(now) : scan.sample.crosshair.id;
    }
};

} // namespace ui
} // namespace aoko
