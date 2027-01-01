// modules/auto_mace.cpp
// Modern-only AutoMace implementation (1.21 / 26.x player / crosshair JNI).

#include "auto_mace.h"

#include "../auto_mace_core.h"
#include "../game/mc_121_combat.h"
#include "../game/mc_121_runtime.h"
#include "../jni_core/local_frame.h"
#include "../jni_core/lookup.h"
#include "../silent_aura_aim.h"
#include "anchor_aura.h"
#include "auto_crystal.h"
#include "auto_totem.h"

#include <cmath>
#include <string>

namespace lc {
namespace game {

using Config = ModernConfig;

// Set by AutoMace around its shared attack path so KillAura's premotion gate
// and worker never fire a second attack in the same tick.
static std::atomic<bool> g_autoMaceSmashActive121(false);
static std::atomic<ULONGLONG> g_autoMaceUntil121(0);

// Mappings owned by AutoMace. These are resolved only against vanilla classes.
struct AutoMaceMappings121 {
    jfieldID fallDistance = nullptr;
    jfieldID gameTick = nullptr;
    bool fallIsDouble = false;
    jmethodID onGround = nullptr;
    jmethodID isAlive = nullptr;
    jmethodID isGliding = nullptr;
    jmethodID velocity = nullptr;
    jfieldID velocityY = nullptr;
    jmethodID health = nullptr;
    jmethodID x = nullptr;
    jmethodID y = nullptr;
    jmethodID z = nullptr;
    jmethodID cooldown = nullptr;
    jmethodID mainStack = nullptr;
    jmethodID stackItem = nullptr;
    jfieldID crosshair = nullptr;
    jmethodID hitEntity = nullptr;
    jclass entityHitClass = nullptr;
    jclass playerClass = nullptr;
    jclass maceClass = nullptr;
    DWORD nextAttempt = 0;
};
static AutoMaceMappings121 g_autoMaceMappings121;
static automace::State g_autoMaceState121;
static DWORD g_autoMaceNextScan121 = 0;

// Every caller runs on the module worker thread (ChestScanThreadProc) or after
// that thread has been joined, which is what keeps a cached ID from being cleared
// between the worker's null check and its JNI call. UpdateAutoMace121 takes no
// lock of its own: do not call it, or this reset, from another thread.
void ResetAutoMaceModernCaches(JNIEnv* env) {
    if (env && g_autoMaceMappings121.maceClass)
        env->DeleteGlobalRef(g_autoMaceMappings121.maceClass);
    if (env && g_autoMaceMappings121.entityHitClass)
        env->DeleteGlobalRef(g_autoMaceMappings121.entityHitClass);
    if (env && g_autoMaceMappings121.playerClass)
        env->DeleteGlobalRef(g_autoMaceMappings121.playerClass);
    g_autoMaceMappings121 = AutoMaceMappings121();
    g_autoMaceState121 = automace::State();
    g_autoMaceSmashActive121.store(false);
    g_autoMaceUntil121.store(0);
    g_autoMaceNextScan121 = 0;
}

static jmethodID AutoMaceMethod121(JNIEnv* env, jclass cls,
                                   const char* const* names, const char* const* sigs) {
    if (!cls) return nullptr;
    for (int n = 0; names[n]; ++n) {
        for (int s = 0; sigs[s]; ++s) {
            jmethodID id = env->GetMethodID(cls, names[n], sigs[s]);
            if (env->ExceptionCheck()) { env->ExceptionClear(); id = nullptr; }
            if (id) {
                Log(std::string("AutoMace mapping: ") + names[n] + " " + sigs[s]);
                return id;
            }
        }
    }
    return nullptr;
}

static jclass AutoMaceClass121(JNIEnv* env, const char* const* names) {
    if (!g_gameClassLoader) return nullptr;
    for (int i = 0; names[i]; ++i) {
        jclass local = LoadClassWithLoader(env, g_gameClassLoader, names[i]);
        if (env->ExceptionCheck()) { env->ExceptionClear(); local = nullptr; }
        if (!local) continue;
        jclass global = static_cast<jclass>(env->NewGlobalRef(local));
        if (env->ExceptionCheck()) { env->ExceptionClear(); global = nullptr; }
        env->DeleteLocalRef(local);
        if (global) {
            Log(std::string("AutoMace mapping: ") + names[i]);
            return global;
        }
    }
    return nullptr;
}

static bool EnsureAutoMaceMappings121(JNIEnv* env, jobject player) {
    if (!env || !player) return false;
    // The attack used here belongs to KillAura and resolves through a separate
    // resolver, even when KillAura is off. That resolver only runs from the
    // KillAura worker, so call it every tick here or the standalone attack path
    // never gets mappings. It keeps a fast path once resolved and backs off 1 s
    // per failure; a world transition zeroes the backoff so it retries at once.
    // A miss also logs one line per distinct reason and republishes the KillAura
    // unavailable reason in state JSON, which no UI surface reads.
    EnsureSilentAuraJni(env);
    AutoMaceMappings121& m = g_autoMaceMappings121;
    if (m.fallDistance && m.gameTick && m.onGround && m.isAlive && m.isGliding && m.velocity && m.velocityY && m.health && m.x && m.y && m.z && m.cooldown && m.mainStack && m.stackItem && m.maceClass && m.crosshair && m.hitEntity && m.entityHitClass && m.playerClass)
        return true;
    const DWORD now = GetTickCount();
    if (m.nextAttempt && static_cast<LONG>(now - m.nextAttempt) < 0) return false;
    m.nextAttempt = now + 1000;
    jclass playerClass = env->GetObjectClass(player);
    if (env->ExceptionCheck() || !playerClass) { env->ExceptionClear(); return false; }
    const char* fallNames[] = {"field_6017", "f_19789_", "fallDistance", nullptr};
    const char* fallSigs[] = {"D", "F", nullptr};
    for (int n = 0; fallNames[n] && !m.fallDistance; ++n) {
        for (int d = 0; fallSigs[d] && !m.fallDistance; ++d) {
            jfieldID id = env->GetFieldID(playerClass, fallNames[n], fallSigs[d]);
            if (env->ExceptionCheck()) { env->ExceptionClear(); id = nullptr; }
            if (id) {
                m.fallDistance = id;
                m.fallIsDouble = d == 0;
                Log(std::string("AutoMace mapping: ") + fallNames[n] + " " + fallSigs[d]);
            }
        }
    }
    if (!m.gameTick) {
        const char* tickNames[] = {"field_6012", "f_19797_", "tickCount", "age", nullptr};
        for (int n = 0; tickNames[n] && !m.gameTick; ++n) {
            m.gameTick = env->GetFieldID(playerClass, tickNames[n], "I");
            if (env->ExceptionCheck()) { env->ExceptionClear(); m.gameTick = nullptr; }
            if (m.gameTick) Log(std::string("AutoMace mapping: ") + tickNames[n] + " I");
        }
    }
    const char* groundNames[] = {"method_24828", "m_20096_", "onGround", "isOnGround", nullptr};
    const char* groundSigs[] = {"()Z", nullptr};
    const char* aliveNames[] = {"method_5805", "m_6084_", "isAlive", nullptr};
    const char* glideNames[] = {"method_6128", "m_21255_", "isFallFlying", "isGliding", nullptr};
    const char* velocityNames[] = {"method_18798", "m_20184_", "getDeltaMovement", "getVelocity", nullptr};
    const char* velocitySigs[] = {"()Lnet/minecraft/class_243;", "()Lnet/minecraft/world/phys/Vec3;", "()Lnet/minecraft/util/math/Vec3d;", nullptr};
    const char* healthNames[] = {"method_6032", "m_21223_", "getHealth", nullptr};
    const char* healthSigs[] = {"()F", nullptr};
    const char* xNames[] = {"method_23317", "m_20185_", "getX", nullptr};
    const char* yNames[] = {"method_23318", "m_20186_", "getY", nullptr};
    const char* zNames[] = {"method_23321", "m_20189_", "getZ", nullptr};
    const char* coordinateSigs[] = {"()D", nullptr};
    const char* cooldownNames[] = {"method_7261", "m_36403_", "getAttackStrengthScale", "getAttackCooldownProgress", nullptr};
    const char* cooldownSigs[] = {"(F)F", nullptr};
    const char* stackNames[] = {"method_6047", "m_21205_", "getMainHandItem", "getMainHandStack", nullptr};
    const char* stackSigs[] = {"()Lnet/minecraft/class_1799;", "()Lnet/minecraft/world/item/ItemStack;", "()Lnet/minecraft/item/ItemStack;", nullptr};
    if (!m.onGround) m.onGround = AutoMaceMethod121(env, playerClass, groundNames, groundSigs);
    if (!m.isAlive) m.isAlive = AutoMaceMethod121(env, playerClass, aliveNames, groundSigs);
    if (!m.isGliding) m.isGliding = AutoMaceMethod121(env, playerClass, glideNames, groundSigs);
    if (!m.velocity) m.velocity = AutoMaceMethod121(env, playerClass, velocityNames, velocitySigs);
    if (!m.health) m.health = AutoMaceMethod121(env, playerClass, healthNames, healthSigs);
    if (!m.x) m.x = AutoMaceMethod121(env, playerClass, xNames, coordinateSigs);
    if (!m.y) m.y = AutoMaceMethod121(env, playerClass, yNames, coordinateSigs);
    if (!m.z) m.z = AutoMaceMethod121(env, playerClass, zNames, coordinateSigs);
    if (!m.cooldown) m.cooldown = AutoMaceMethod121(env, playerClass, cooldownNames, cooldownSigs);
    if (!m.mainStack) m.mainStack = AutoMaceMethod121(env, playerClass, stackNames, stackSigs);
    env->DeleteLocalRef(playerClass);
    const char* stackClasses[] = {"net.minecraft.class_1799", "net.minecraft.world.item.ItemStack", "net.minecraft.item.ItemStack", nullptr};
    jclass stackClass = m.stackItem ? nullptr : AutoMaceClass121(env, stackClasses);
    if (stackClass && !m.stackItem) {
        const char* itemNames[] = {"method_7909", "m_41720_", "getItem", nullptr};
        const char* itemSigs[] = {"()Lnet/minecraft/class_1792;", "()Lnet/minecraft/world/item/Item;", "()Lnet/minecraft/item/Item;", nullptr};
        m.stackItem = AutoMaceMethod121(env, stackClass, itemNames, itemSigs);
    }
    if (stackClass) env->DeleteGlobalRef(stackClass);
    if (!m.velocityY) {
        const char* classes[] = {"net.minecraft.class_243", "net.minecraft.world.phys.Vec3", "net.minecraft.util.math.Vec3d", nullptr};
        jclass vecClass = AutoMaceClass121(env, classes);
        if (vecClass) {
            const char* names[] = {"field_1351", "f_82480_", "y", nullptr};
            for (int n = 0; names[n] && !m.velocityY; ++n) {
                m.velocityY = env->GetFieldID(vecClass, names[n], "D");
                if (env->ExceptionCheck()) { env->ExceptionClear(); m.velocityY = nullptr; }
                if (m.velocityY) Log(std::string("AutoMace mapping: ") + names[n] + " D");
            }
            env->DeleteGlobalRef(vecClass);
        }
    }
    if (!m.crosshair && g_mcInstance) {
        jclass mcClass = env->GetObjectClass(g_mcInstance);
        if (env->ExceptionCheck()) { env->ExceptionClear(); mcClass = nullptr; }
        if (mcClass) {
            const char* names[] = {"field_1765", "f_91077_", "hitResult", "crosshairTarget", nullptr};
            const char* sigs[] = {"Lnet/minecraft/class_239;", "Lnet/minecraft/world/phys/HitResult;", "Lnet/minecraft/util/hit/HitResult;", nullptr};
            for (int n = 0; names[n] && !m.crosshair; ++n) {
                for (int i = 0; sigs[i] && !m.crosshair; ++i) {
                    m.crosshair = env->GetFieldID(mcClass, names[n], sigs[i]);
                    if (env->ExceptionCheck()) { env->ExceptionClear(); m.crosshair = nullptr; }
                    if (m.crosshair) Log(std::string("AutoMace mapping: ") + names[n] + " " + sigs[i]);
                }
            }
            env->DeleteLocalRef(mcClass);
        }
    }
    if (!m.entityHitClass) {
        const char* names[] = {"net.minecraft.class_3966", "net.minecraft.world.phys.EntityHitResult", "net.minecraft.util.hit.EntityHitResult", nullptr};
        m.entityHitClass = AutoMaceClass121(env, names);
    }
    if (m.entityHitClass && !m.hitEntity) {
        const char* names[] = {"method_17782", "m_82443_", "getEntity", nullptr};
        const char* sigs[] = {"()Lnet/minecraft/class_1297;", "()Lnet/minecraft/world/entity/Entity;", "()Lnet/minecraft/entity/Entity;", nullptr};
        m.hitEntity = AutoMaceMethod121(env, m.entityHitClass, names, sigs);
    }
    if (!m.playerClass) {
        const char* names[] = {"net.minecraft.class_1657", "net.minecraft.world.entity.player.Player", "net.minecraft.entity.player.PlayerEntity", nullptr};
        m.playerClass = AutoMaceClass121(env, names);
    }
    if (!m.maceClass) {
        const char* maceClasses[] = {"net.minecraft.class_9362", "net.minecraft.world.item.MaceItem", "net.minecraft.item.MaceItem", nullptr};
        m.maceClass = AutoMaceClass121(env, maceClasses);
    }
    const bool ready = m.fallDistance && m.gameTick && m.onGround && m.isAlive && m.isGliding && m.velocity && m.velocityY && m.health && m.x && m.y && m.z && m.cooldown && m.mainStack && m.stackItem && m.maceClass && m.crosshair && m.hitEntity && m.entityHitClass && m.playerClass;
    if (!ready) Log("AutoMace mappings unavailable; retrying");
    return ready;
}

// All input reads fail closed. The cooldown sample uses 0.0 partial tick, which
// is conservative relative to the server's 0.5 sample for normal progression.
static bool ReadAutoMaceInputs121(JNIEnv* env, jobject player, automace::Input* out) {
    if (!out || !EnsureAutoMaceMappings121(env, player)) return false;
    AutoMaceMappings121& m = g_autoMaceMappings121;
    const double fall = m.fallIsDouble ? env->GetDoubleField(player, m.fallDistance)
                                       : env->GetFloatField(player, m.fallDistance);
    if (env->ExceptionCheck()) { env->ExceptionClear(); return false; }
    const jint tick = env->GetIntField(player, m.gameTick);
    if (env->ExceptionCheck()) { env->ExceptionClear(); return false; }
    const jboolean ground = env->CallBooleanMethod(player, m.onGround);
    if (env->ExceptionCheck()) { env->ExceptionClear(); return false; }
    const jboolean gliding = env->CallBooleanMethod(player, m.isGliding);
    if (env->ExceptionCheck()) { env->ExceptionClear(); return false; }
    jobject velocity = env->CallObjectMethod(player, m.velocity);
    if (env->ExceptionCheck()) {
        env->ExceptionClear();
        if (velocity) env->DeleteLocalRef(velocity);
        return false;
    }
    if (!velocity) return false;
    const jdouble verticalSpeed = env->GetDoubleField(velocity, m.velocityY);
    if (env->ExceptionCheck()) {
        env->ExceptionClear(); env->DeleteLocalRef(velocity); return false;
    }
    env->DeleteLocalRef(velocity);
    if (!std::isfinite(verticalSpeed)) return false;
    const jfloat cooldown = env->CallFloatMethod(player, m.cooldown, 0.0f);
    if (env->ExceptionCheck()) { env->ExceptionClear(); return false; }
    jobject stack = env->CallObjectMethod(player, m.mainStack);
    if (env->ExceptionCheck()) {
        env->ExceptionClear();
        if (stack) env->DeleteLocalRef(stack);
        return false;
    }
    if (!stack) return false;
    jobject item = env->CallObjectMethod(stack, m.stackItem);
    if (env->ExceptionCheck()) {
        env->ExceptionClear();
        if (item) env->DeleteLocalRef(item);
        env->DeleteLocalRef(stack);
        return false;
    }
    env->DeleteLocalRef(stack);
    if (!item) return false;
    const jboolean isMace = env->IsInstanceOf(item, m.maceClass);
    if (env->ExceptionCheck()) { env->ExceptionClear(); env->DeleteLocalRef(item); return false; }
    env->DeleteLocalRef(item);
    if (!std::isfinite(fall) || !std::isfinite(cooldown)) return false;
    out->blocked = !automace::MovementPermitsSmash(gliding == JNI_TRUE, verticalSpeed);
    out->gameTick = tick;
    out->onGround = ground == JNI_TRUE;
    out->fallDistance = static_cast<float>(fall);
    out->cooldown = cooldown;
    out->holdingMace = isMace == JNI_TRUE;
    return true;
}

// These reads are not allowed to turn JNI failures into plausible coordinates.
static bool AutoMacePosition121(JNIEnv* env, jobject obj, double* x, double* y, double* z) {
    *x = env->CallDoubleMethod(obj, g_autoMaceMappings121.x);
    if (env->ExceptionCheck()) { env->ExceptionClear(); return false; }
    *y = env->CallDoubleMethod(obj, g_autoMaceMappings121.y);
    if (env->ExceptionCheck()) { env->ExceptionClear(); return false; }
    *z = env->CallDoubleMethod(obj, g_autoMaceMappings121.z);
    if (env->ExceptionCheck()) { env->ExceptionClear(); return false; }
    return std::isfinite(*x) && std::isfinite(*y) && std::isfinite(*z);
}

// Use the entity under the crosshair, so an attack never targets a player
// outside the direction supplied by the user. JNI failures back off for 2 s.
static jobject AutoMaceTarget121(JNIEnv* env, jobject self, double sx, double sy, double sz) {
    const DWORD now = GetTickCount();
    if (g_autoMaceNextScan121 && static_cast<LONG>(now - g_autoMaceNextScan121) < 0) return nullptr;
    AutoMaceMappings121& m = g_autoMaceMappings121;
    jobject hit = env->GetObjectField(g_mcInstance, m.crosshair);
    if (env->ExceptionCheck()) {
        env->ExceptionClear();
        if (hit) env->DeleteLocalRef(hit);
        g_autoMaceNextScan121 = now + 2000;
        return nullptr;
    }
    if (!hit) return nullptr;
    const bool entityHit = env->IsInstanceOf(hit, m.entityHitClass) == JNI_TRUE;
    if (env->ExceptionCheck()) {
        env->ExceptionClear(); env->DeleteLocalRef(hit);
        g_autoMaceNextScan121 = now + 2000; return nullptr;
    }
    if (!entityHit) { env->DeleteLocalRef(hit); return nullptr; }
    jobject candidate = env->CallObjectMethod(hit, m.hitEntity);
    if (env->ExceptionCheck()) {
        env->ExceptionClear();
        if (candidate) env->DeleteLocalRef(candidate);
        env->DeleteLocalRef(hit); g_autoMaceNextScan121 = now + 2000; return nullptr;
    }
    env->DeleteLocalRef(hit);
    if (!candidate) return nullptr;
    const bool same = env->IsSameObject(candidate, self) == JNI_TRUE;
    if (env->ExceptionCheck()) {
        env->ExceptionClear(); env->DeleteLocalRef(candidate);
        g_autoMaceNextScan121 = now + 2000; return nullptr;
    }
    const bool player = env->IsInstanceOf(candidate, m.playerClass) == JNI_TRUE;
    if (env->ExceptionCheck()) {
        env->ExceptionClear(); env->DeleteLocalRef(candidate);
        g_autoMaceNextScan121 = now + 2000; return nullptr;
    }
    if (same || !player) { env->DeleteLocalRef(candidate); return nullptr; }
    const jboolean alive = env->CallBooleanMethod(candidate, m.isAlive);
    if (env->ExceptionCheck()) {
        env->ExceptionClear(); env->DeleteLocalRef(candidate);
        g_autoMaceNextScan121 = now + 2000; return nullptr;
    }
    if (alive != JNI_TRUE) { env->DeleteLocalRef(candidate); return nullptr; }
    const float health = env->CallFloatMethod(candidate, m.health);
    if (env->ExceptionCheck()) {
        env->ExceptionClear(); env->DeleteLocalRef(candidate);
        g_autoMaceNextScan121 = now + 2000; return nullptr;
    }
    double x, y, z;
    if (!std::isfinite(health) || health <= 0.0f) { env->DeleteLocalRef(candidate); return nullptr; }
    if (!AutoMacePosition121(env, candidate, &x, &y, &z)) {
        env->DeleteLocalRef(candidate); g_autoMaceNextScan121 = now + 2000; return nullptr;
    }
    const double dx = x - sx, dy = y - sy, dz = z - sz;
    const double distanceSq = dx*dx + dy*dy + dz*dz;
    if (!std::isfinite(distanceSq) || distanceSq > 9.0) { env->DeleteLocalRef(candidate); return nullptr; }
    g_autoMaceNextScan121 = 0;
    return candidate;
}

void UpdateAutoMace121(JNIEnv* env, const Config& cfg) {
    g_autoMaceSmashActive121.store(false);
    if (!cfg.autoMaceEnabled) {
        // Keep the per-tick attempt gate across a quick disable/re-enable.
        const bool valid = g_autoMaceState121.attackTickValid;
        const int tick = g_autoMaceState121.lastAttackTick;
        g_autoMaceState121 = automace::State();
        g_autoMaceState121.attackTickValid = valid;
        g_autoMaceState121.lastAttackTick = tick;
        return;
    }
    if (!env || !g_mcInstance || !g_playerField_121 || !g_worldField_121 || IsWorldTransitionActive()) return;
    bool guiOpen, inWorld;
    { LockGuard lk(g_jniStateMtx); guiOpen = g_jniGuiOpen; inWorld = g_jniInWorld; }
    if (!inWorld || !g_hwnd || GetForegroundWindow() != g_hwnd) return;
    jobject self = env->GetObjectField(g_mcInstance, g_playerField_121);
    if (env->ExceptionCheck()) { env->ExceptionClear(); return; }
    if (!self) return;
    jobject world = env->GetObjectField(g_mcInstance, g_worldField_121);
    if (env->ExceptionCheck()) { env->ExceptionClear(); env->DeleteLocalRef(self); return; }
    if (!world) { env->DeleteLocalRef(self); return; }
    automace::Input input;
    if (!ReadAutoMaceInputs121(env, self, &input)) { env->DeleteLocalRef(world); env->DeleteLocalRef(self); return; }
    double x, y, z;
    if (!g_autoMaceMappings121.x || !g_autoMaceMappings121.y || !g_autoMaceMappings121.z || !AutoMacePosition121(env, self, &x, &y, &z)) {
        env->DeleteLocalRef(world); env->DeleteLocalRef(self); return;
    }
    bool yieldAura = false;
    if (cfg.killAura) {
        KillAuraRenderSnapshot121 snap;
        { LockGuard lk(g_killAuraRenderMutex_121); snap = g_killAuraRenderSnapshot_121; }
        if (snap.hasTarget) {
            // Approximate KA's eye-to-box test using its ~50 ms snapshot. The
            // 0.55 margin covers expected-motion lead (~0.44), not extreme
            // teleport/lag: KA's lead is unclamped. This is best-effort.
            if (!std::isfinite(snap.x) || !std::isfinite(snap.y) || !std::isfinite(snap.z)) yieldAura = true;
            else {
                killaura::Vec3 eyes = {x, y + 1.62, z};
                killaura::Box box;
                saaim::PlayerAabb(snap.x, snap.y, snap.z, &box.minX, &box.minY, &box.minZ, &box.maxX, &box.maxY, &box.maxZ);
                yieldAura = killaura::DistanceToBox(eyes, box) <= cfg.killAuraAttackRange + 0.55;
            }
        }
    }
    bool kaBlocking = false;
    { LockGuard lk(g_killAuraRenderMutex_121); kaBlocking = g_killAuraRenderSnapshot_121.blocking; }
    input.blocked = input.blocked || guiOpen || yieldAura || kaBlocking ||
        CombatMeleeWindowActive121() ||
        IsAutoRodTransactionActive121() ||
        IsThrowPotTransactionActive121() || IsAutoHealTransactionActive121() || AutoTotemHasPendingPickup121() ||
        AutoCrystalPlacePending121() || AutoCrystalActedOnTick121(input.gameTick) ||
        AnchorAuraBusy121() || g_blockInModule.active() || g_clutchModule.active();
    automace::Settings settings;
    settings.fallDistanceTenths = cfg.autoMaceMinFallDistance;
    settings.cooldownPercent = cfg.autoMaceMinCooldownScale;
    settings.onlyMace = cfg.autoMaceOnlyWithMace;
    settings.cooldownAware = cfg.autoMaceCooldownAware;
    settings.oncePerFall = cfg.autoMaceOncePerFall;
    // Skip crosshair lookup while grounded or below the current-distance gate.
    const bool mayNeedTarget = !input.blocked && !input.onGround &&
        g_autoMaceState121.phase != automace::Phase::Latched &&
        input.fallDistance >= settings.fallDistanceTenths / 10.0f;
    jobject target = mayNeedTarget ? AutoMaceTarget121(env, self, x, y, z) : nullptr;
    input.target = target != nullptr;
    const bool eligible = automace::Update(g_autoMaceState121, input, settings);
    if (eligible && target && automace::ClaimAttackTick(g_autoMaceState121, input.gameTick)) {
        // The worker polls faster than a game tick; never attack twice in one tick.
        // Observe/Release only records shadow ownership; predicates above arbitrate.
        ObserveExclusiveResource(lc::ExclusiveResource::Attack, lc::ExclusiveOwner::AutoMace);
        automace::Latch(g_autoMaceState121, settings);
        bool attackAttempted = false;
        g_autoMaceUntil121.store(GetTickCount64() + 50);
        const bool completed = KillAuraPerformAttack(env, self, target, &attackAttempted, true);
        g_autoMaceSmashActive121.store(attackAttempted);
        automace::FinishAttempt(g_autoMaceState121, completed, attackAttempted);
        g_exclusiveArbiter.Release(lc::ExclusiveResource::Attack, lc::ExclusiveOwner::AutoMace);
    }
    if (target) env->DeleteLocalRef(target);
    env->DeleteLocalRef(world);
    env->DeleteLocalRef(self);
}

void AutoMaceSuspendForWorldChange121() {
    g_autoMaceSmashActive121.store(false);
    g_autoMaceUntil121.store(0);
}

bool AutoMaceSmashActive121() {
    return g_autoMaceSmashActive121.load();
}

bool AutoMaceAttackWindowActive121() {
    return GetTickCount64() < g_autoMaceUntil121.load();
}

} // namespace game
} // namespace lc
