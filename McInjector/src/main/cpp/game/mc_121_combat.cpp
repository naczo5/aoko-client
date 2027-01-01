// game/mc_121_combat.cpp
// Shared modern combat-domain adapters used by AutoCrystal, AnchorAura,
// AutoMace, AutoTotem and the unmigrated KillAura in bridge_261.cpp.

#include "mc_121_combat.h"

#include "../anchor_aura_core.h"
#include "../auto_totem_core.h"
#include "../jni_core/local_frame.h"
#include "../jni_core/lookup.h"
#include "../jni_core/session_helper_bridge.h"
#include "../kill_aura_premotion.h"
#include "../modules/auto_crystal.h"
#include "../modules/auto_mace.h"
#include "../modules/auto_totem.h"
#include "mc_121_runtime.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <new>

namespace lc {
namespace game {

// Defined with the client-thread action queue below. A rotation write, silent
// auxiliary publication or movement-cache dirty mark runs on Minecraft's
// client thread instead of the scanning worker.
static void LogCombatJniException121(JNIEnv* env, const char* context);

static bool SubmitClientLook121(
    JNIEnv* env, jobject player, jmethodID usingItem, long long expectedTick,
    bool writeVisible, bool requestLook, bool publishSilent, bool queueOnly,
    bool nearCamera, bool clearSilent, bool allowWhenPaused,
    float yaw, float pitch, float body,
    jmethodID setYaw, jmethodID setPitch, jmethodID setBody,
    jmethodID getYaw, jfieldID lastSentYaw, long long* baselineOut,
    ClientActionResult121* resultOut = nullptr);

namespace {

jobject g_attackSwingPacket_121 = nullptr;
jmethodID g_connectionSendPacket_121 = nullptr;
std::atomic_flag g_combatCall121 = ATOMIC_FLAG_INIT;
std::atomic<ULONGLONG> g_explosiveUntil121(0), g_meleeUntil121(0);
std::atomic<bool> g_explosiveLook121(false);
ULONGLONG g_armLookMs121 = 0;
// Serializes look publication (visible camera writes and silent auxiliary
// angles) against a worker-thread release. Release bumps the epoch so an
// already-queued committed look that runs later no longer mutates the game.
Mutex g_lookPublishMtx121;
unsigned long long g_lookPublishEpoch121 = 0;

} // namespace


bool EnsureAttackSwingPacket121(JNIEnv* env) {
    if (g_attackSwingPacket_121 && g_connectionSendPacket_121 && g_getConnectionMethod_121)
        return true;
    if (!env || !g_mcInstance) return false;
    if (!g_attackSwingPacket_121) {
        jclass punchCls = nullptr;
        if (g_gameClassLoader)
            punchCls = LoadClassWithLoader(env, g_gameClassLoader,
                "net.minecraft.network.protocol.game.ServerboundPunchPacket");
        if (env->ExceptionCheck()) { env->ExceptionClear(); punchCls = nullptr; }
        if (!punchCls) {
            punchCls = env->FindClass("net/minecraft/network/protocol/game/ServerboundPunchPacket");
            if (env->ExceptionCheck()) { env->ExceptionClear(); punchCls = nullptr; }
        }
        if (punchCls) {
            jfieldID instField = env->GetStaticFieldID(punchCls, "INSTANCE",
                "Lnet/minecraft/network/protocol/game/ServerboundPunchPacket;");
            jobject inst = nullptr;
            if (!env->ExceptionCheck() && instField)
                inst = env->GetStaticObjectField(punchCls, instField);
            if (env->ExceptionCheck()) { env->ExceptionClear(); inst = nullptr; }
            if (inst) {
                g_attackSwingPacket_121 = env->NewGlobalRef(inst);
                if (env->ExceptionCheck()) { env->ExceptionClear(); g_attackSwingPacket_121 = nullptr; }
                env->DeleteLocalRef(inst);
            }
            env->DeleteLocalRef(punchCls);
        }
        if (!g_attackSwingPacket_121) return false;
    }
    if (!g_getConnectionMethod_121) {
        jclass mcCls = env->GetObjectClass(g_mcInstance);
        if (mcCls) {
            lc::EnsureMethodIDAnySig(env, mcCls, &g_getConnectionMethod_121,
                {"getConnection", "method_1558"},
                {"()Lnet/minecraft/client/multiplayer/ClientPacketListener;", "()Lnet/minecraft/class_634;"});
            env->DeleteLocalRef(mcCls);
        }
    }
    if (!g_connectionSendPacket_121 && g_getConnectionMethod_121) {
        jobject connection = env->CallObjectMethod(g_mcInstance, g_getConnectionMethod_121);
        if (env->ExceptionCheck()) { env->ExceptionClear(); connection = nullptr; }
        if (connection) {
            jclass cls = env->GetObjectClass(connection);
            if (env->ExceptionCheck()) { env->ExceptionClear(); cls = nullptr; }
            while (cls && !g_connectionSendPacket_121) {
                lc::EnsureMethodIDAnySig(env, cls, &g_connectionSendPacket_121,
                    {"send", "sendPacket", "method_2883"},
                    {"(Lnet/minecraft/network/protocol/Packet;)V", "(Lnet/minecraft/class_2596;)V"});
                jclass parent = (jclass)env->GetSuperclass(cls);
                if (env->ExceptionCheck()) { env->ExceptionClear(); parent = nullptr; }
                env->DeleteLocalRef(cls);
                cls = parent;
            }
            if (cls) env->DeleteLocalRef(cls);
            env->DeleteLocalRef(connection);
        }
    }
    return g_attackSwingPacket_121 && g_connectionSendPacket_121 && g_getConnectionMethod_121;
}

// 26.3 replaced the one-argument swing with an item-specific animation.
void ResolveMainHandSwing121(JNIEnv* env, jclass playerClass, MainHandSwing121& swing) {
    if (swing.classic) return;
    if (!swing.animated || !swing.stack || !swing.attackAnimation || !swing.interactAnimation) {
        lc::EnsureMethodIDAnySig(env, playerClass, &swing.classic, {"method_6104", "swing"},
            {"(Lnet/minecraft/class_1268;)V", "(Lnet/minecraft/world/InteractionHand;)V"});
        if (swing.classic) return;
        lc::EnsureMethodID(env, playerClass, &swing.animated, {"swing"},
            "(Lnet/minecraft/world/InteractionHand;Lnet/minecraft/world/item/component/SwingAnimation;Z)Z");
        if (!swing.animated) return;
        lc::EnsureMethodID(env, playerClass, &swing.stack, {"getMainHandItem"},
            "()Lnet/minecraft/world/item/ItemStack;");
        jclass stack = LoadClassWithLoader(env, g_gameClassLoader, "net.minecraft.world.item.ItemStack");
        if (env->ExceptionCheck() || !stack) { env->ExceptionClear(); return; }
        lc::EnsureMethodID(env, stack, &swing.attackAnimation, {"getAttackAnimation"},
            "()Lnet/minecraft/world/item/component/SwingAnimation;");
        lc::EnsureMethodID(env, stack, &swing.interactAnimation, {"getInteractAnimation"},
            "()Lnet/minecraft/world/item/component/SwingAnimation;");
        env->DeleteLocalRef(stack);
    }
    if (swing.animated)
        EnsureAttackSwingPacket121(env);
}

bool CanSwingAttack121(const MainHandSwing121& swing) {
    if (swing.classic) return true;
    return swing.animated != nullptr && g_attackSwingPacket_121 != nullptr &&
        g_connectionSendPacket_121 != nullptr && g_getConnectionMethod_121 != nullptr;
}

bool SwingMainHand121(JNIEnv* env, jobject player, jobject hand,
                             const MainHandSwing121& swing, bool attack) {
    if (!hand || !swing.Ready(attack)) return false;
    if (swing.classic) {
        env->CallVoidMethod(player, swing.classic, hand);
        if (env->ExceptionCheck()) { env->ExceptionClear(); return false; }
        return true;
    }
    if (attack && !EnsureAttackSwingPacket121(env)) return false;
    jobject stack = env->CallObjectMethod(player, swing.stack);
    if (env->ExceptionCheck() || !stack) { env->ExceptionClear(); return false; }
    jobject animation = env->CallObjectMethod(stack, attack ? swing.attackAnimation : swing.interactAnimation);
    env->DeleteLocalRef(stack);
    if (env->ExceptionCheck() || !animation) { env->ExceptionClear(); return false; }
    env->CallBooleanMethod(player, swing.animated, hand, animation, JNI_FALSE);
    env->DeleteLocalRef(animation);
    if (env->ExceptionCheck()) { env->ExceptionClear(); return false; }
    if (attack) {
        jobject connection = env->CallObjectMethod(g_mcInstance, g_getConnectionMethod_121);
        if (env->ExceptionCheck() || !connection) {
            env->ExceptionClear();
            if (connection) env->DeleteLocalRef(connection);
            return false;
        }
        env->CallVoidMethod(connection, g_connectionSendPacket_121, g_attackSwingPacket_121);
        const bool sent = !env->ExceptionCheck();
        if (!sent) env->ExceptionClear();
        env->DeleteLocalRef(connection);
        if (!sent) return false;
    }
    return true;
}


void ResetCombatSwingCaches121(JNIEnv* env) {
    DeleteGlobalRefSafe(env, g_attackSwingPacket_121);
    g_connectionSendPacket_121 = nullptr;
}



CombatCall121::CombatCall121() : acquired(!g_combatCall121.test_and_set()) {}
CombatCall121::~CombatCall121() { if (acquired) g_combatCall121.clear(); }

void NoteCombatExplosiveAction121() {
    g_explosiveUntil121.store(GetTickCount64() + 50);
}

bool CombatExplosiveWindowActive121() {
    return GetTickCount64() < g_explosiveUntil121.load();
}

void NoteCombatMeleeAction121() {
    g_meleeUntil121.store(GetTickCount64() + 50);
}

bool CombatMeleeWindowActive121() {
    return GetTickCount64() < g_meleeUntil121.load();
}

bool CombatExplosiveLookActive121() {
    return g_explosiveLook121.load();
}

void ResetCombatLookArming121() {
    g_armLookMs121 = 0;
}


bool ClaimExplosiveAction121(JNIEnv* env) {
    CombatCall121 call;
    if (!call.acquired || CombatMeleeWindowActive121()) return false;
    NoteCombatExplosiveAction121();
    // Drop any queued hit aimed at a different entity before handing off
    // the look. The worker will acquire a fresh target after the action.
    ka_premotion::ClearPendingAttack(env);
    ka_premotion::SetSilentCombatAngles(false, 0.0f, 0.0f, 0.0f, false);
    return true;
}

bool CombatSameTick121(JNIEnv* env, jobject self, long long expected) {
    int tick = -1;
    return ReadAutoRodPlayerTick121(env, self, &tick) && tick == expected;
}

bool CombatLook121::Sent(JNIEnv* env, const autocrystal::Angles& expected) const {
        const float y = env->GetFloatField(player, lastSentYaw);
        if (env->ExceptionCheck()) { env->ExceptionClear(); return false; }
        const float p = env->GetFloatField(player, lastSentPitch);
        if (env->ExceptionCheck()) { env->ExceptionClear(); return false; }
        return std::isfinite(y) && std::isfinite(p) &&
            std::fabs(autocrystal::AngleDifference(y, expected.yaw)) < 0.001 &&
            std::fabs(p - expected.pitch) < 0.001;
    }
bool CombatLook121::Write(JNIEnv* env, float yaw, float pitch, float body) {
        if (!env || !player || !setYaw || !setPitch || !setBody) return false;
        return SubmitClientLook121(env, player, usingItem,
            lastTick >= 0 ? lastTick : -1, true, false, false, false, false,
            false, false, yaw, pitch, body, setYaw, setPitch, setBody,
            nullptr, nullptr, nullptr);
    }
    // A Pos or StatusOnly packet has no rotation bytes. Mark the vanilla
    // movement cache dirty so sendPosition chooses Rot/PosRot on its next
    // tick, even at rest. Never enqueue a packet or move the camera here.
void CombatLook121::RequestLook(JNIEnv* env) {
        if (!env || !player || !lastSentYaw) return;
        SubmitClientLook121(env, player, usingItem,
            lastTick >= 0 ? lastTick : -1, false, true, false, false, false,
            false, false, 0.0f, 0.0f, 0.0f, nullptr, nullptr, nullptr,
            g_getYaw_121, lastSentYaw, nullptr);
    }
void CombatLook121::Release(JNIEnv* env) {
        if (!player) return;
        {
            // Cancel any committed look that has not reached the game state yet
            // so it cannot apply after this session releases the camera/broker.
            LockGuard lk(g_lookPublishMtx121);
            ++g_lookPublishEpoch121;
        }
        if (!visible) {
            bool clearQueued = false;
            if (env) {
                clearQueued = SubmitClientLook121(env, player, usingItem, -1,
                    false, false, false, false, false, true, true,
                    0.0f, 0.0f, 0.0f, nullptr, nullptr, nullptr,
                    nullptr, nullptr, nullptr);
            }
            if (!clearQueued) {
                // No committed client-thread clear owns the teardown. Clear
                // under the publish lock so a late handler cannot re-arm the
                // broker after Release.
                LockGuard lk(g_lookPublishMtx121);
                ka_premotion::SetAuxiliaryAngles(false, 0.0f, 0.0f);
            }
        }
        if (!env) return;
        if (visible && g_getYaw_121 && g_getPitch_121) {
            // Do not undo a manual camera turn made during the wait.
            const float yaw = env->CallFloatMethod(player, g_getYaw_121);
            if (env->ExceptionCheck()) env->ExceptionClear();
            else {
                const float pitch = env->CallFloatMethod(player, g_getPitch_121);
                if (env->ExceptionCheck()) env->ExceptionClear();
                else if (std::fabs(autocrystal::AngleDifference(yaw, rotation.current.yaw)) <= .5 &&
                         std::fabs(pitch - rotation.current.pitch) <= .5)
                    SubmitClientLook121(env, player, usingItem, -1,
                        true, false, false, false, false, false, true,
                        originalYaw, originalPitch, originalBody,
                        setYaw, setPitch, setBody, nullptr, nullptr, nullptr);
            }
        } else if (queueOnly && delivered) {
            SubmitClientLook121(env, player, usingItem, -1,
                false, true, false, false, false, false, true,
                0.0f, 0.0f, 0.0f, nullptr, nullptr, nullptr,
                g_getYaw_121, lastSentYaw, nullptr); // Let vanilla send the real camera again.
        }
        lastSentYaw = lastSentPitch = nullptr;
        observedTick = -1;
        DeleteGlobalRefSafe(env, player);
        g_explosiveLook121.store(false);
        const autocrystal::Angles last = rotation.current;
        rotation.Reset();
        if (delivered) {
            rotation.current = last;
            rotation.valid = true;
            delivered = false;
        }
        lastTick = -1;
        attempts = 0;
        waitRetries = 0;
    }
void CombatLook121::Reset(JNIEnv* env) {
        Release(env);
        if (player) return; // Defer restoration until a JNIEnv is available.
        loggedRotation = false;
        rotation.ResetAll();
        setYaw = setPitch = setBody = nullptr;
        usingItem = nullptr;
        bodyYaw = nullptr;
    }

void CombatStatus121::Report(const char* module, const char* reason) {
        const ULONGLONG now = GetTickCount64();
        if (last && now - last < (previous == reason ? 10000ULL : 1500ULL)) return;
        last = now;
        previous = reason;
        Log(std::string(module) + ": " + reason);
    }

const char* CombatConflict121(long long tick) {
    if (IsAutoTotemTransactionActive121()) return "AutoTotem transaction";
    if (tick >= 0 && AutoTotemActedOnTick121(static_cast<int>(tick))) return "AutoTotem acted this tick";
    if (tick >= 0 && AutoCrystalActedOnTick121(static_cast<int>(tick))) return "AutoCrystal acted this tick";
    if (IsAutoRodTransactionActive121()) return "AutoRod transaction";
    if (IsThrowPotTransactionActive121()) return "ThrowPot transaction";
    if (IsAutoHealTransactionActive121()) return "AutoHeal transaction";
    if (g_blockInModule.active() || g_clutchModule.active()) return "Block placement";
    if (AutoMaceSmashActive121()) return "AutoMace transaction";
    if (g_autoToolModule.busy()) return "AutoTool owns hotbar";
    return "other explosive module owns slot, look or tick";
}


CombatLookScope121::~CombatLookScope121() {
    if (!keep) look.Release(env);
    if (!status) return;
    if (reporter) reporter->Report(module ? module : "Combat", status);
}


jclass LoadAutoCrystalClass121(JNIEnv* env, const char* const* names) {
    for (int i = 0; names[i]; ++i) {
        jclass found = g_gameClassLoader ? LoadClassWithLoader(env, g_gameClassLoader, names[i]) : nullptr;
        if (env->ExceptionCheck()) { env->ExceptionClear(); found = nullptr; }
        if (!found) {
            std::string path(names[i]);
            std::replace(path.begin(), path.end(), '.', '/');
            found = env->FindClass(path.c_str());
            if (env->ExceptionCheck()) { env->ExceptionClear(); found = nullptr; }
        }
        if (found) return found;
    }
    return nullptr;
}

void AutoCrystalClass121(JNIEnv* env, jclass* dst, const char* yarn, const char* mojmap) {
    if (*dst) return;
    const char* names[] = { yarn, mojmap, nullptr };
    jclass local = LoadAutoCrystalClass121(env, names);
    if (!local) return;
    *dst = static_cast<jclass>(env->NewGlobalRef(local));
    if (env->ExceptionCheck()) { env->ExceptionClear(); *dst = nullptr; }
    env->DeleteLocalRef(local);
}

void AutoCrystalConstant121(JNIEnv* env, jobject* dst, jclass cls,
                                   const char* yarn, const char* named,
                                   const char* yarnSig, const char* mojSig) {
    if (*dst || !cls) return;
    jfieldID id = nullptr;
    lc::EnsureStaticFieldIDAnySig(env, cls, &id, {yarn, named}, {yarnSig, mojSig});
    if (!id) return;
    jobject value = env->GetStaticObjectField(cls, id);
    if (env->ExceptionCheck()) { env->ExceptionClear(); return; }
    if (!value) return;
    *dst = env->NewGlobalRef(value);
    if (env->ExceptionCheck()) { env->ExceptionClear(); *dst = nullptr; }
    env->DeleteLocalRef(value);
}

static void CombatEquipmentSlot121(JNIEnv* env, jobject* dst, jclass slotClass,
                                   const char* intermediary, const char* named)
{
    if (*dst || !slotClass) return;
    jfieldID id = nullptr;
    lc::EnsureStaticFieldIDAnySig(env, slotClass, &id, {intermediary, named},
        {"Lnet/minecraft/class_1304;", "Lnet/minecraft/world/entity/EquipmentSlot;",
         "Lnet/minecraft/entity/EquipmentSlot;"});
    if (!id) return;
    jobject value = env->GetStaticObjectField(slotClass, id);
    if (env->ExceptionCheck()) { env->ExceptionClear(); return; }
    if (!value) return;
    *dst = env->NewGlobalRef(value);
    if (env->ExceptionCheck()) { env->ExceptionClear(); *dst = nullptr; }
    env->DeleteLocalRef(value);
}

// Resolve the shared enchantment-protection mappings: LivingEntity.getItemBySlot,
// EquipmentSlot HEAD/CHEST/LEGS/FEET, ItemStack.getEnchantments returning
// ItemEnchantments, ItemEnchantments.keySet/getLevel and Holder's id string.
// Armour/toughness and Resistance resolve separately, so a miss here only leaves
// EPF at zero and never drops the other defence terms.
bool EnsureCombatProtection121(JNIEnv* env, jclass livingClass,
                                      CombatProtectionMappings121* m)
{
    if (!env || !livingClass || !m) return false;
    if (!m->getItemBySlot) {
        lc::EnsureMethodIDAnySig(env, livingClass, &m->getItemBySlot,
            {"method_6118", "getItemBySlot", "getEquippedStack"},
            {"(Lnet/minecraft/class_1304;)Lnet/minecraft/class_1799;",
             "(Lnet/minecraft/world/entity/EquipmentSlot;)Lnet/minecraft/world/item/ItemStack;",
             "(Lnet/minecraft/entity/EquipmentSlot;)Lnet/minecraft/item/ItemStack;"});
    }
    if (!m->equipmentHead || !m->equipmentChest || !m->equipmentLegs || !m->equipmentFeet) {
        const char* slotNames[] = {
            "net.minecraft.class_1304", "net.minecraft.world.entity.EquipmentSlot",
            "net.minecraft.entity.EquipmentSlot", nullptr };
        jclass slotClass = LoadAutoCrystalClass121(env, slotNames);
        if (slotClass) {
            CombatEquipmentSlot121(env, &m->equipmentHead, slotClass, "field_6169", "HEAD");
            CombatEquipmentSlot121(env, &m->equipmentChest, slotClass, "field_6174", "CHEST");
            CombatEquipmentSlot121(env, &m->equipmentLegs, slotClass, "field_6172", "LEGS");
            CombatEquipmentSlot121(env, &m->equipmentFeet, slotClass, "field_6166", "FEET");
            env->DeleteLocalRef(slotClass);
        }
    }
    if (!m->enchantmentsClass) {
        const char* names[] = {
            "net.minecraft.class_9304", "net.minecraft.world.item.enchantment.ItemEnchantments",
            "net.minecraft.component.type.ItemEnchantmentsComponent", nullptr };
        jclass local = LoadAutoCrystalClass121(env, names);
        if (local) {
            m->enchantmentsClass = static_cast<jclass>(env->NewGlobalRef(local));
            if (env->ExceptionCheck()) { env->ExceptionClear(); m->enchantmentsClass = nullptr; }
            env->DeleteLocalRef(local);
        }
    }
    if (!m->getEnchantments) {
        const char* names[] = {
            "net.minecraft.class_1799", "net.minecraft.world.item.ItemStack",
            "net.minecraft.item.ItemStack", nullptr };
        jclass stackClass = LoadAutoCrystalClass121(env, names);
        if (stackClass) {
            lc::EnsureMethodIDAnySig(env, stackClass, &m->getEnchantments,
                {"method_58657", "getEnchantments"},
                {"()Lnet/minecraft/class_9304;",
                 "()Lnet/minecraft/world/item/enchantment/ItemEnchantments;",
                 "()Lnet/minecraft/component/type/ItemEnchantmentsComponent;"});
            env->DeleteLocalRef(stackClass);
        }
    }
    if (m->enchantmentsClass) {
        lc::EnsureMethodID(env, m->enchantmentsClass, &m->keySet,
            {"method_57534", "keySet", "getEnchantments"}, "()Ljava/util/Set;");
        lc::EnsureMethodIDAnySig(env, m->enchantmentsClass, &m->getLevel,
            {"method_57536", "getLevel"},
            {"(Lnet/minecraft/class_6880;)I",
             "(Lnet/minecraft/core/Holder;)I",
             "(Lnet/minecraft/registry/entry/RegistryEntry;)I"});
    }
    if (!m->registeredName) {
        const char* names[] = {
            "net.minecraft.class_6880", "net.minecraft.core.Holder",
            "net.minecraft.registry.entry.RegistryEntry", nullptr };
        jclass holderClass = LoadAutoCrystalClass121(env, names);
        if (holderClass) {
            lc::EnsureMethodID(env, holderClass, &m->registeredName,
                {"method_55840", "getRegisteredName", "getIdAsString"},
                "()Ljava/lang/String;");
            env->DeleteLocalRef(holderClass);
        }
    }
    if (!m->iterator || !m->hasNext || !m->next) {
        jclass iterable = env->FindClass("java/lang/Iterable");
        if (env->ExceptionCheck()) { env->ExceptionClear(); iterable = nullptr; }
        jclass iterator = env->FindClass("java/util/Iterator");
        if (env->ExceptionCheck()) { env->ExceptionClear(); iterator = nullptr; }
        if (iterable) {
            lc::EnsureMethodID(env, iterable, &m->iterator, {"iterator"}, "()Ljava/util/Iterator;");
            env->DeleteLocalRef(iterable);
        }
        if (iterator) {
            lc::EnsureMethodID(env, iterator, &m->hasNext, {"hasNext"}, "()Z");
            lc::EnsureMethodID(env, iterator, &m->next, {"next"}, "()Ljava/lang/Object;");
            env->DeleteLocalRef(iterator);
        }
    }
    return m->getItemBySlot && m->equipmentHead && m->equipmentChest &&
        m->equipmentLegs && m->equipmentFeet && m->enchantmentsClass &&
        m->getEnchantments && m->keySet && m->getLevel && m->registeredName &&
        m->iterator && m->hasNext && m->next;
}

// Sum Protection (1 EPF/level) and Blast Protection (2 EPF/level) across the
// four armour slots. An explosion damage source is in is_explosion and not
// bypasses_invulnerability, so both enchantments apply. Any failed call returns
// 0, the conservative upper bound. The core clamps the sum to 0..20.
int CombatEnchantmentProtection121(JNIEnv* env, jobject entity,
                                   const CombatProtectionMappings121& m,
                                   bool* loggedError)
{
    if (!env || !entity || !m.getItemBySlot || !m.getEnchantments ||
        !m.keySet || !m.getLevel || !m.registeredName || !m.iterator ||
        !m.hasNext || !m.next || !m.equipmentHead || !m.equipmentChest ||
        !m.equipmentLegs || !m.equipmentFeet) return 0;
    auto handleException = [&](const char* site) {
        if (loggedError && !*loggedError) {
            LogCombatJniException121(env, site);
            *loggedError = true;
        } else {
            env->ExceptionClear();
        }
    };
    LocalFrame frame(env, 32);
    if (!frame.ok()) return 0;
    const jobject slots[4] = { m.equipmentHead, m.equipmentChest,
                               m.equipmentLegs, m.equipmentFeet };
    int total = 0;
    for (int i = 0; i < 4; ++i) {
        jobject stack = env->CallObjectMethod(entity, m.getItemBySlot, slots[i]);
        if (env->ExceptionCheck()) { handleException("CombatProtection.getItemBySlot"); return 0; }
        if (!stack) continue;
        jobject enchantments = env->CallObjectMethod(stack, m.getEnchantments);
        env->DeleteLocalRef(stack);
        if (env->ExceptionCheck()) { handleException("CombatProtection.getEnchantments"); return 0; }
        if (!enchantments) continue;
        jobject set = env->CallObjectMethod(enchantments, m.keySet);
        if (env->ExceptionCheck()) {
            handleException("CombatProtection.keySet");
            env->DeleteLocalRef(enchantments);
            return 0;
        }
        if (!set) { env->DeleteLocalRef(enchantments); continue; }
        jobject iterator = env->CallObjectMethod(set, m.iterator);
        env->DeleteLocalRef(set);
        if (env->ExceptionCheck()) {
            handleException("CombatProtection.iterator");
            env->DeleteLocalRef(enchantments);
            return 0;
        }
        if (!iterator) { env->DeleteLocalRef(enchantments); continue; }
        while (true) {
            const jboolean hasNext = env->CallBooleanMethod(iterator, m.hasNext);
            if (env->ExceptionCheck()) {
                handleException("CombatProtection.hasNext");
                env->DeleteLocalRef(iterator);
                env->DeleteLocalRef(enchantments);
                return 0;
            }
            if (!hasNext) break;
            jobject holder = env->CallObjectMethod(iterator, m.next);
            if (env->ExceptionCheck()) {
                handleException("CombatProtection.next");
                env->DeleteLocalRef(iterator);
                env->DeleteLocalRef(enchantments);
                return 0;
            }
            if (!holder) continue;
            jobject name = env->CallObjectMethod(holder, m.registeredName);
            if (env->ExceptionCheck() || !name) {
                if (env->ExceptionCheck()) handleException("CombatProtection.registeredName");
                env->DeleteLocalRef(holder);
                continue;
            }
            const char* utf = env->GetStringUTFChars(static_cast<jstring>(name), nullptr);
            if (env->ExceptionCheck()) { handleException("CombatProtection.getStringUTFChars"); utf = nullptr; }
            int weight = 0;
            if (utf) {
                if (std::strcmp(utf, "minecraft:protection") == 0) weight = 1;
                else if (std::strcmp(utf, "minecraft:blast_protection") == 0) weight = 2;
                env->ReleaseStringUTFChars(static_cast<jstring>(name), utf);
            }
            env->DeleteLocalRef(name);
            if (weight > 0) {
                const jint level = env->CallIntMethod(enchantments, m.getLevel, holder);
                if (env->ExceptionCheck()) {
                    handleException("CombatProtection.getLevel");
                    env->DeleteLocalRef(holder);
                    env->DeleteLocalRef(iterator);
                    env->DeleteLocalRef(enchantments);
                    return 0;
                }
                if (level > 0) total += weight * static_cast<int>(level);
            }
            env->DeleteLocalRef(holder);
        }
        env->DeleteLocalRef(iterator);
        env->DeleteLocalRef(enchantments);
    }
    return total;
}

bool EnsureCombatExposure121(JNIEnv* env, jclass* explosionDst, jmethodID* seenPercentDst)
{
    if (!env || !explosionDst || !seenPercentDst) return false;
    if (*seenPercentDst) return true;
    AutoCrystalClass121(env, explosionDst, "net.minecraft.class_9892", "net.minecraft.world.level.ServerExplosion");
    // 1.21.1 predates ServerExplosion. Exposure was a static on Explosion.
    if (!*explosionDst)
        AutoCrystalClass121(env, explosionDst, "net.minecraft.class_1927", "net.minecraft.world.level.Explosion");
    if (*explosionDst) {
        lc::EnsureStaticMethodID(env, *explosionDst, seenPercentDst,
            {"method_61731", "method_17752"}, "(Lnet/minecraft/class_243;Lnet/minecraft/class_1297;)F");
        if (!*seenPercentDst) {
            lc::EnsureStaticMethodID(env, *explosionDst, seenPercentDst,
                {"getSeenPercent"}, "(Lnet/minecraft/world/phys/Vec3;Lnet/minecraft/world/entity/Entity;)F");
        }
    }
    return *seenPercentDst != nullptr;
}

bool EnsureCombatArmor121(JNIEnv* env, jclass livingClass, CombatDefenseMappings121& m)
{
    if (m.getArmor && m.getAttribute && m.armorToughnessAttr) return true;
    if (livingClass) {
        lc::EnsureMethodID(env, livingClass, &m.getArmor,
            {"method_6096", "getArmorValue", "getArmor"}, "()I");
        lc::EnsureMethodIDAnySig(env, livingClass, &m.getAttribute,
            {"method_45325", "getAttributeValue"},
            {"(Lnet/minecraft/class_6880;)D", "(Lnet/minecraft/core/Holder;)D"});
    }
    if (!m.armorToughnessAttr) {
        const char* names[] = {
            "net.minecraft.class_5134", "net.minecraft.world.entity.ai.attributes.Attributes",
            "net.minecraft.entity.attribute.EntityAttributes", nullptr };
        jclass attributes = LoadAutoCrystalClass121(env, names);
        AutoCrystalConstant121(env, &m.armorToughnessAttr, attributes,
            "field_23725", "ARMOR_TOUGHNESS",
            "Lnet/minecraft/class_6880;", "Lnet/minecraft/core/Holder;");
        if (attributes) env->DeleteLocalRef(attributes);
    }
    return m.getArmor && m.getAttribute && m.armorToughnessAttr;
}

bool EnsureCombatResistance121(JNIEnv* env, jclass livingClass, CombatDefenseMappings121& m)
{
    if (m.resistanceEffect && m.getStatusEffect && m.effect && m.getAmplifier) return true;
    if (livingClass) {
        lc::EnsureMethodIDAnySig(env, livingClass, &m.getStatusEffect,
            {"method_6112", "getEffect"},
            {"(Lnet/minecraft/class_6880;)Lnet/minecraft/class_1293;",
             "(Lnet/minecraft/core/Holder;)Lnet/minecraft/world/effect/MobEffectInstance;"});
    }
    if (!m.effect) {
        const char* effectNames[] = {
            "net.minecraft.class_1293",
            "net.minecraft.world.effect.MobEffectInstance",
            "net.minecraft.entity.effect.StatusEffectInstance",
            nullptr };
        jclass effectCls = LoadAutoCrystalClass121(env, effectNames);
        if (effectCls) {
            m.effect = static_cast<jclass>(env->NewGlobalRef(effectCls));
            if (env->ExceptionCheck()) { env->ExceptionClear(); m.effect = nullptr; }
            env->DeleteLocalRef(effectCls);
        }
    }
    if (m.effect) {
        lc::EnsureMethodID(env, m.effect, &m.getAmplifier,
            {"method_5578", "getAmplifier"}, "()I");
    }
    if (!m.resistanceEffect) {
        const char* names[] = {
            "net.minecraft.class_1294", "net.minecraft.world.effect.MobEffects",
            "net.minecraft.entity.effect.StatusEffects", nullptr };
        jclass effects = LoadAutoCrystalClass121(env, names);
        AutoCrystalConstant121(env, &m.resistanceEffect, effects,
            "field_5907", "RESISTANCE",
            "Lnet/minecraft/class_6880;", "Lnet/minecraft/core/Holder;");
        if (effects) env->DeleteLocalRef(effects);
    }
    return m.resistanceEffect && m.getStatusEffect && m.effect && m.getAmplifier;
}

void CombatFillDefense121(JNIEnv* env, jobject entity, jclass livingClass,
                          CombatDefenseMappings121& m,
                          autocrystal::Defense* out, const char* moduleName)
{
    if (!out) return;
    *out = autocrystal::Defense();
    if (!entity) return;
    const std::string prefix(moduleName ? moduleName : "Combat");
    if (EnsureCombatArmor121(env, livingClass, m)) {
        const jint armor = env->CallIntMethod(entity, m.getArmor);
        if (env->ExceptionCheck()) {
            env->ExceptionClear();
        } else if (armor > 0) {
            out->armor = static_cast<int>(armor);
        }
        const jdouble toughness = env->CallDoubleMethod(entity, m.getAttribute, m.armorToughnessAttr);
        if (env->ExceptionCheck()) {
            env->ExceptionClear();
        } else if (std::isfinite(toughness) && toughness > 0.0) {
            out->toughness = static_cast<double>(toughness);
        }
    } else if (!m.loggedDefense) {
        Log(prefix + ": armour or toughness mappings unavailable; estimates are an upper bound.");
        m.loggedDefense = true;
    }
    if (EnsureCombatResistance121(env, livingClass, m)) {
        LocalFrame frame(env, 4);
        if (frame.ok()) {
            jobject effect = env->CallObjectMethod(entity, m.getStatusEffect, m.resistanceEffect);
            if (env->ExceptionCheck()) { env->ExceptionClear(); effect = nullptr; }
            if (effect) {
                const jint amplifier = env->CallIntMethod(effect, m.getAmplifier);
                if (env->ExceptionCheck()) {
                    env->ExceptionClear();
                } else if (amplifier >= 0) {
                    out->resistanceAmplifier = static_cast<int>(amplifier);
                }
            }
        }
    } else if (!m.loggedResistance) {
        Log(prefix + ": Resistance mappings unavailable; estimates ignore Resistance.");
        m.loggedResistance = true;
    }
    if (livingClass && EnsureCombatProtection121(env, livingClass, &m.protection)) {
        out->enchantmentProtection = CombatEnchantmentProtection121(
            env, entity, m.protection, &m.protection.loggedCallError);
    } else if (!m.loggedProtection) {
        Log(prefix + ": enchantment protection mappings unavailable; estimates ignore Protection and Blast Protection.");
        m.loggedProtection = true;
    }
}

void ResetCombatDefenseMappings121(JNIEnv* env, CombatDefenseMappings121& m)
{
    DeleteGlobalRefSafe(env, m.effect);
    DeleteGlobalRefSafe(env, m.armorToughnessAttr);
    DeleteGlobalRefSafe(env, m.resistanceEffect);
    DeleteGlobalRefSafe(env, m.protection.enchantmentsClass);
    DeleteGlobalRefSafe(env, m.protection.equipmentHead);
    DeleteGlobalRefSafe(env, m.protection.equipmentChest);
    DeleteGlobalRefSafe(env, m.protection.equipmentLegs);
    DeleteGlobalRefSafe(env, m.protection.equipmentFeet);
    m = CombatDefenseMappings121();
}

bool CombatRotateTowards121(JNIEnv* env, jobject self, CombatLookScope121& scope,
                                   bool rotate, bool visible, float cap,
                                   const autocrystal::Position& eyes,
                                   const autocrystal::Position& point, long long tick,
                                   bool (*deliveredHits)(const autocrystal::Angles&, void*),
                                   void* deliveredHitsCtx,
                                   bool consumeOnReady)
{
    CombatLook121& look = scope.look;
    scope.status = visible ? "waiting for visible rotation" : "waiting for silent rotation delivery";
    if (!CombatSameTick121(env, self, tick)) return false;
    if (!rotate) {
        look.Release(env);
        look.rotation.ResetAll();
        // Manual aim still needs a direction that has reached vanilla's movement cache.
        jclass cls = env->GetObjectClass(self);
        if (env->ExceptionCheck() || !cls) { env->ExceptionClear(); return false; }
        jfieldID y = nullptr, p = nullptr;
        lc::EnsureFieldID(env, cls, &y, {"field_3941", "lastYawClient", "yRotLast"}, "F");
        lc::EnsureFieldID(env, cls, &p, {"field_3925", "lastPitchClient", "xRotLast"}, "F");
        env->DeleteLocalRef(cls);
        if (!y || !p) return false;
        const float yaw = env->GetFloatField(self, y);
        if (env->ExceptionCheck()) { env->ExceptionClear(); return false; }
        const float pitch = env->GetFloatField(self, p);
        if (env->ExceptionCheck()) { env->ExceptionClear(); return false; }
        look.rotation.current = autocrystal::Angles(yaw, pitch);
        return std::isfinite(yaw) && std::isfinite(pitch);
    }
    if (look.player && (look.visible != visible || !env->IsSameObject(look.player, self) ||
                        tick < look.lastTick)) return false;
    if (tick < look.rotation.cooldownUntilTick) {
        // Release the explosive look claim during cooldown so KillAura can
        // continue fighting; `cooldownUntilTick` survives Release().
        scope.keep = false;
        scope.abandoned = true;
        return false;
    }
    if (!visible && !ka_premotion::IsAuxiliaryAngleReady()) {
        const ULONGLONG nowMs = GetTickCount64();
        if (g_armLookMs121 == 0 || nowMs - g_armLookMs121 >= 1000) {
            g_armLookMs121 = nowMs;
            EnsureSilentAuraJni(env);
            EnsureKillAuraPremotion121(env);
            ka_premotion::RefreshTargets(env);
        }
        if (!ka_premotion::IsAuxiliaryAngleReady()) {
            if (!look.loggedRotation) {
                Log("Combat rotation: silent look unavailable. Skipping actions until a backend is ready.");
                look.loggedRotation = true;
            }
            return false;
        }
    }
    if (!g_getYaw_121 || !g_getPitch_121) EnsureEntityMethods(env, self);
    if (!g_getYaw_121 || !g_getPitch_121) return false;
    const float yaw = env->CallFloatMethod(self, g_getYaw_121);
    if (env->ExceptionCheck() || !std::isfinite(yaw)) { env->ExceptionClear(); return false; }
    const float pitch = env->CallFloatMethod(self, g_getPitch_121);
    if (env->ExceptionCheck() || !std::isfinite(pitch)) { env->ExceptionClear(); return false; }
    if (!look.player) {
        if (visible) {
            jclass cls = env->GetObjectClass(self);
            if (env->ExceptionCheck() || !cls) { env->ExceptionClear(); return false; }
            lc::EnsureMethodID(env, cls, &look.setYaw, {"method_36456", "setYaw", "setYRot"}, "(F)V");
            lc::EnsureMethodID(env, cls, &look.setPitch, {"method_36457", "setPitch", "setXRot"}, "(F)V");
            lc::EnsureMethodID(env, cls, &look.setBody, {"method_5636", "setBodyYaw", "setYBodyRot"}, "(F)V");
            lc::EnsureMethodID(env, cls, &look.usingItem, {"method_6115", "isUsingItem"}, "()Z");
            lc::EnsureFieldID(env, cls, &look.bodyYaw, {"field_6283", "bodyYaw", "yBodyRot"}, "F");
            env->DeleteLocalRef(cls);
            if (!look.setYaw || !look.setPitch || !look.setBody || !look.bodyYaw) return false;
            look.originalBody = env->GetFloatField(self, look.bodyYaw);
            if (env->ExceptionCheck() || !std::isfinite(look.originalBody)) { env->ExceptionClear(); return false; }
            look.originalYaw = yaw;
            look.originalPitch = pitch;
        }
        look.queueOnly = !visible && ka_premotion::GetBackend() == ka_premotion::HOOK_PACKET_RETRANSFORM;
        {
            jclass cls = env->GetObjectClass(self);
            if (env->ExceptionCheck() || !cls) { env->ExceptionClear(); return false; }
            lc::EnsureFieldID(env, cls, &look.lastSentYaw, {"field_3941", "lastYawClient", "yRotLast"}, "F");
            lc::EnsureFieldID(env, cls, &look.lastSentPitch, {"field_3925", "lastPitchClient", "xRotLast"}, "F");
            env->DeleteLocalRef(cls);
        }
        if (!look.lastSentYaw || !look.lastSentPitch) return false;
        look.player = env->NewGlobalRef(self);
        if (env->ExceptionCheck() || !look.player) { env->ExceptionClear(); return false; }
        g_explosiveLook121.store(true);
        look.visible = visible;
        if (visible || !look.rotation.valid) look.rotation.current = autocrystal::Angles(yaw, pitch);
        look.rotation.valid = true;
    } else if (visible &&
               (std::fabs(autocrystal::AngleDifference(yaw, look.rotation.current.yaw)) > 0.5 ||
                std::fabs(pitch - look.rotation.current.pitch) > 0.5)) {
        return false;
    }
    if (tick == look.lastTick) {
        scope.keep = true;
        return false;
    }
    look.lastTick = tick;
    const autocrystal::Angles desired = autocrystal::AnglesTo(eyes, point);
    const autocrystal::Angles previous = look.rotation.current;
    const double yawErr = std::fabs(autocrystal::AngleDifference(previous.yaw, desired.yaw));
    const double pitchErr = std::fabs(previous.pitch - desired.pitch);
    scope.errorDeg = yawErr > pitchErr ? yawErr : pitchErr;
    if (!visible && look.queueOnly !=
        (ka_premotion::GetBackend() == ka_premotion::HOOK_PACKET_RETRANSFORM)) return false;
    const long long sequence = visible ? tick : ka_premotion::AuxiliaryAppliedSequence();
    scope.deliveredSeq = sequence;
    const bool withinTolerance =
        yawErr <= autocrystal::ROTATION_TOLERANCE_DEGREES &&
        pitchErr <= autocrystal::ROTATION_TOLERANCE_DEGREES;
    // A previous command can remain valid on a moving player even after the
    // face center drifts past 1 degree, as long as the delivered angle itself
    // still hits the live block face or crystal box.
    const bool hitMatches = !withinTolerance && look.rotation.settledTick >= 0 &&
        deliveredHits && deliveredHits(previous, deliveredHitsCtx);
    if (!withinTolerance && !hitMatches) {
        look.rotation.settledTick = -1;
        scope.reanchored = true;
    } else if (look.rotation.settledTick >= 0) {
        // A walking return alone can be a no-op. Vanilla updates these
        // fields after sending Rot/PosRot. The queue fallback patches the
        // packet only, so wait beyond the tick that observed its entry.
        const bool sentOk = look.queueOnly
            ? (look.observedTick >= 0)
            : look.Sent(env, previous);
        const bool seqOk = visible || sequence > look.rotation.settledSequence;
        if (!sentOk || !seqOk || tick <= look.rotation.settledTick) {
            if (tick - look.rotation.settledTick > autocrystal::ROTATION_MAX_STEPPING_PASSES) {
                look.rotation.Reset();
                look.rotation.cooldownUntilTick = tick + autocrystal::ROTATION_COOLDOWN_PASSES;
                look.attempts = 0;
                look.waitRetries = 0;
                scope.abandoned = true;
                scope.keep = false;
                return false;
            }
            if (look.queueOnly && sequence > look.rotation.settledSequence)
                look.observedTick = tick;
            scope.keep = true;
            return false;
        }
        if (!consumeOnReady) {
            scope.keep = true;
            return false;
        }
        if (hitMatches) {
            // Consume the delivery so one stamped packet authorizes one action,
            // while stepping future commands from the delivered angle.
            look.rotation.settledSequence = sequence;
            look.rotation.settledTick = -1;
            look.rotation.passes = 0;
            look.rotation.unactedPasses = 0;
            look.rotation.current = previous;
            look.attempts = 0;
            look.waitRetries = 0;
            if (!visible) look.delivered = true;
            scope.acted = true;
            return true;
        }
    }
    // Snapshot before StepRotation so a failed/WAIT publish rolls back state
    // instead of leaving an unpublished angle marked settled for 40 ticks.
    const autocrystal::RotationState prevRotation = look.rotation;
    const autocrystal::RotationStep step = autocrystal::StepRotation(look.rotation, desired,
        cap, autocrystal::ROTATION_TOLERANCE_DEGREES, tick, sequence);
    if (step.abandoned || !step.apply) {
        if (step.abandoned) {
            look.attempts = 0;
            look.waitRetries = 0;
            scope.abandoned = true;
        }
        scope.keep = false;
        return false;
    }
    // Count stepping/re-anchoring commands; only reset when settled cleanly or
    // after an action consumes delivery.
    if (step.settled && !scope.reanchored) {
        look.attempts = 0;
    } else if (++look.attempts > autocrystal::ROTATION_MAX_STEPPING_PASSES + 2) {
        look.rotation.cooldownUntilTick = tick + autocrystal::ROTATION_COOLDOWN_PASSES;
        look.attempts = 0;
        look.waitRetries = 0;
        scope.abandoned = true;
        scope.keep = false;
        return false;
    }
    if (step.act) {
        if (!consumeOnReady) {
            scope.keep = true;
            return false;
        }
        look.attempts = 0;
        look.waitRetries = 0;
        look.rotation.current = previous;
        // Preserve the last delivered silent angle across actions, but never
        // reuse the delivery itself. Visible turns start from the camera.
        if (!visible) {
            look.delivered = true;
        }
        scope.acted = true;
        return true;
    }
    ClientActionResult121 lookResult = CLIENT_ACTION_WAIT;
    if (visible) {
        const float writeYaw = static_cast<float>(yaw + autocrystal::AngleDifference(step.angles.yaw, yaw));
        const bool ok = SubmitClientLook121(env, look.player, look.usingItem, tick,
                true, false, false, false, false, false, false,
                writeYaw, static_cast<float>(step.angles.pitch), writeYaw,
                look.setYaw, look.setPitch, look.setBody,
                nullptr, nullptr, nullptr, &lookResult);
        if (!ok) {
            look.rotation = prevRotation;
            if (lookResult == CLIENT_ACTION_WAIT && look.waitRetries < 3) {
                ++look.waitRetries;
                scope.keep = true;
            } else {
                look.waitRetries = 0;
            }
            return false;
        }
    } else {
        look.observedTick = -1;
        const float stepYaw = static_cast<float>(step.angles.yaw);
        const float stepPitch = static_cast<float>(step.angles.pitch);
        const bool nearCamera =
            std::fabs(autocrystal::AngleDifference(step.angles.yaw, yaw)) <= 0.05 &&
            std::fabs(step.angles.pitch - pitch) <= 0.05;
        long long baseline = -1;
        const bool ok = SubmitClientLook121(env, look.player, look.usingItem, tick,
                false, false, true, look.queueOnly, nearCamera, false, false,
                stepYaw, stepPitch, stepYaw,
                nullptr, nullptr, nullptr, g_getYaw_121, look.lastSentYaw, &baseline,
                &lookResult);
        if (!ok) {
            look.rotation = prevRotation;
            if (lookResult == CLIENT_ACTION_WAIT && look.waitRetries < 3) {
                ++look.waitRetries;
                scope.keep = true;
            } else {
                look.waitRetries = 0;
            }
            return false;
        }
        if (step.settled) {
            // A detached committed publish may not have reported its exact
            // baseline yet; waiting for any later applied auxiliary packet is
            // conservative and still settles only after delivery.
            look.rotation.settledSequence = baseline >= 0
                ? baseline
                : ka_premotion::AuxiliaryAppliedSequence();
        }
    }
    look.waitRetries = 0;
    scope.stepped = true;
    scope.keep = true;
    return false;
}

bool CombatUseRejected121(JNIEnv* env, jobject result, bool* mappingOrErrorOut) {
    if (mappingOrErrorOut) *mappingOrErrorOut = false;
    if (!result) {
        if (mappingOrErrorOut) *mappingOrErrorOut = true;
        return true;
    }
    jclass cls = env->GetObjectClass(result);
    if (env->ExceptionCheck() || !cls) {
        if (env->ExceptionCheck()) env->ExceptionClear();
        if (mappingOrErrorOut) *mappingOrErrorOut = true;
        return true;
    }
    jmethodID consumes = nullptr;
    lc::EnsureMethodID(env, cls, &consumes, {"method_23665", "consumesAction"}, "()Z");
    env->DeleteLocalRef(cls);
    if (!consumes) {
        if (mappingOrErrorOut) *mappingOrErrorOut = true;
        return true;
    }
    const jboolean accepted = env->CallBooleanMethod(result, consumes);
    if (env->ExceptionCheck()) {
        env->ExceptionClear();
        if (mappingOrErrorOut) *mappingOrErrorOut = true;
        return true;
    }
    return accepted != JNI_TRUE;
}

enum ClientActionPhase121 {
    CLIENT_ACTION_PHASE_QUEUED = 0,
    CLIENT_ACTION_PHASE_CLAIMED,
    // The handler atomically committed to executing its mutation. From here a
    // timed-out worker may no longer cancel it; it waits briefly for the
    // result or reports CLIENT_ACTION_IN_FLIGHT.
    CLIENT_ACTION_PHASE_COMMITTED,
    CLIENT_ACTION_PHASE_FINISHED,
    CLIENT_ACTION_PHASE_CANCELLED,
};

struct ClientAction121 {
    ClientActionKind121 kind = CLIENT_ACTION_USE_BLOCK;
    jobject player = nullptr;   // global ref: expected local player
    jobject mode = nullptr;     // global ref: expected MultiPlayerGameMode
    jobject hand = nullptr;     // global ref: InteractionHand
    jobject target = nullptr;   // global ref: BlockHitResult or target Entity
    jobject inventory = nullptr; // global ref: expected PlayerInventory (slot checks)
    jmethodID method = nullptr; // useItemOn, attack or handleContainerInput
    jfieldID modeField = nullptr;
    jmethodID getSelectedSlot = nullptr;
    jfieldID selectedSlotField = nullptr;
    jmethodID usingItem = nullptr;
    jmethodID targetAlive = nullptr;
    int expectedSlot = -1;
    long long expectedTick = -1;
    MainHandSwing121 swing;
    bool swingRequested = false;
    bool swingAttack = false;
    // Inventory-action fields.
    jclass inventoryClass = nullptr;    // global ref: InventoryScreen
    jmethodID inventoryCtor = nullptr;
    jobject containerMenu = nullptr;    // global ref: expected containerMenu
    jfieldID menuField = nullptr;       // Player.containerMenu
    jfieldID syncIdField = nullptr;     // AbstractContainerMenu.syncId
    jobject clickType = nullptr;        // global ref: ContainerInput.SWAP
    jobject ownedScreen = nullptr;      // global ref: screen we opened
    int containerId = -1;
    int slot = -1;
    int button = 0;
    bool requireInventoryScreen = false;
    bool requireAnyScreenOpen = false;
    bool replaceOffhand = false;
    bool allowDuringTransition = false;
    // Rich combat revalidation fields.
    jmethodID inventoryStack = nullptr, stackItem = nullptr, stackEmpty = nullptr;
    jobject expectedItem = nullptr, forbiddenItem = nullptr; // global refs
    bool requireNonEmpty = false;
    jobject world = nullptr; // global ref
    jmethodID worldBlockState = nullptr, stateIsAir = nullptr;
    jmethodID stateGetBlock = nullptr, stateIsReplaceable = nullptr;
    jmethodID hitGetBlockPos = nullptr, hitGetDirection = nullptr, posEquals = nullptr;
    jclass posClass = nullptr; // global ref
    jmethodID posCtor = nullptr;
    int blockX = 0, blockY = 0, blockZ = 0;
    int cellX = 0, cellY = 0, cellZ = 0;
    jobject expectedFace = nullptr, expectedBlock = nullptr; // global refs
    bool hasFaceNormal = false;
    int faceNormalX = 0, faceNormalY = 0, faceNormalZ = 0;
    jobject placementVolume = nullptr;
    jmethodID otherEntities = nullptr;
    bool validateCellAir = false, allowReplaceableCell = false;
    double reach = 0.0, aimX = 0.0, aimY = 0.0, aimZ = 0.0;
    bool checkVisibleLook = false;
    bool requireAimAligned = true;
    double lookYaw = 0.0, lookPitch = 0.0, lookTolerance = 1.5;
    jmethodID entityX = nullptr, entityY = nullptr, entityZ = nullptr, eyeY = nullptr;
    jmethodID targetBoundingBox = nullptr;
    jfieldID boxMinX = nullptr, boxMinY = nullptr, boxMinZ = nullptr;
    jfieldID boxMaxX = nullptr, boxMaxY = nullptr, boxMaxZ = nullptr;
    jmethodID stateGetProperty = nullptr;
    jobject chargeProperty = nullptr; // global ref
    jmethodID propertyIntValue = nullptr;
    int expectedChargeMin = -1, expectedChargeMax = -1;
    int rejectReason = CLIENT_ACTION_REJECT_NONE;
    // Look-action fields.
    bool allowWhenPaused = false;
    bool lookWriteVisible = false, lookRequest = false;
    bool lookPublishSilent = false, lookQueueOnly = false, lookNearCamera = false;
    bool lookClearSilent = false;
    jmethodID setYaw = nullptr, setPitch = nullptr, setBody = nullptr, lookGetYaw = nullptr;
    jfieldID lastSentYaw = nullptr;
    float lookYawF = 0.0f, lookPitchF = 0.0f, lookBodyF = 0.0f;
    unsigned long long lookPublishEpoch = 0;
    long long lookBaseline = -1;
    // Select-slot fields.
    jmethodID setSelectedSlot = nullptr;
    int wantedSlot = -1;
    bool selectAllowWhenPaused = false;
    // Client-thread outputs, written before CompleteClientAction121.
    jobject resultScreen = nullptr;     // global ref
    bool openReusedScreen = false;
    long long executedTick = -1;
    HANDLE doneEvent = nullptr;
    ClientActionPhase121 phase = CLIENT_ACTION_PHASE_QUEUED;
    ClientActionResult121 result = CLIENT_ACTION_WAIT;
    bool abandoned = false;
    bool workerDetached = false;
    bool tracked = false;
};

static ClientAction121* g_pendingClientAction121 = nullptr;
static Mutex g_clientActionMtx121;
static const DWORD kClientActionTimeoutMs121 = 150;
// Extra bounded wait once a handler committed: usually finishes in microseconds,
// and a detached/late completion stays owned by the client thread.
static const DWORD kClientActionCommitGraceMs121 = 250;
// Every allocated action is counted from allocation until destroyed on the
// worker or client thread. WaitForClientActionIdle121 waits on this count so a
// committed/detached/abandoned handler cannot outlive a remap or teardown.
static int g_clientActionsActive121 = 0;
static HANDLE g_clientActionIdleEvent121 = nullptr;

static HANDLE EnsureClientActionIdleEventLocked()
{
    if (!g_clientActionIdleEvent121) {
        g_clientActionIdleEvent121 = CreateEventW(nullptr, TRUE, TRUE, nullptr);
    }
    return g_clientActionIdleEvent121;
}

// Must run under g_clientActionMtx121.
static void NoteClientActionAllocatedLocked()
{
    ++g_clientActionsActive121;
    HANDLE event = EnsureClientActionIdleEventLocked();
    if (event) ResetEvent(event);
}

static ClientAction121* AllocateClientAction121()
{
    ClientAction121* action = new (std::nothrow) ClientAction121();
    if (!action) return nullptr;
    LockGuard lk(g_clientActionMtx121);
    action->tracked = true;
    NoteClientActionAllocatedLocked();
    return action;
}

static std::string SanitizeCombatThrowableText121(const std::string& text, size_t limit)
{
    std::string out;
    if (limit == 0) limit = 1;
    out.reserve(limit + 3);
    bool truncated = false;
    for (size_t i = 0; i < text.size(); ++i) {
        const unsigned char c = static_cast<unsigned char>(text[i]);
        if (c == '\r' || c == '\n' || c == '\t') {
            if (out.size() >= limit) { truncated = true; break; }
            out += ' ';
            continue;
        }
        if (c < 0x20 || c == 0x7f) continue;
        if (out.size() >= limit) { truncated = true; break; }
        out += static_cast<char>(c);
    }
    if (truncated) out += "...";
    return out;
}

// Capture a pending JNI exception as sanitized class/message diagnostics, then
// clear it. Player and world details are deliberately not included in the log.
static void LogCombatJniException121(JNIEnv* env, const char* context)
{
    if (!env || !env->ExceptionCheck()) return;
    jthrowable throwable = env->ExceptionOccurred();
    env->ExceptionClear();
    std::string detail;
    if (throwable) {
        jclass throwableClass = env->FindClass("java/lang/Throwable");
        if (env->ExceptionCheck()) { env->ExceptionClear(); throwableClass = nullptr; }
        if (throwableClass) {
            jmethodID toString = env->GetMethodID(throwableClass, "toString", "()Ljava/lang/String;");
            if (env->ExceptionCheck()) { env->ExceptionClear(); toString = nullptr; }
            if (toString) {
                jstring text = static_cast<jstring>(env->CallObjectMethod(throwable, toString));
                if (env->ExceptionCheck()) { env->ExceptionClear(); text = nullptr; }
                if (text) {
                    const char* chars = env->GetStringUTFChars(text, nullptr);
                    if (env->ExceptionCheck()) { env->ExceptionClear(); chars = nullptr; }
                    if (chars) {
                        detail = chars;
                        env->ReleaseStringUTFChars(text, chars);
                    }
                    env->DeleteLocalRef(text);
                }
            }
            env->DeleteLocalRef(throwableClass);
        }
        if (detail.empty()) {
            jclass cls = env->GetObjectClass(throwable);
            if (env->ExceptionCheck()) { env->ExceptionClear(); cls = nullptr; }
            if (cls) {
                detail = GetClassNameFromClass(env, cls);
                env->DeleteLocalRef(cls);
            }
        }
        env->DeleteLocalRef(throwable);
    }
    if (detail.empty()) detail = "unknown throwable";
    detail = SanitizeCombatThrowableText121(detail, 240);
    Log(std::string(context ? context : "combat client action") + " threw " + detail);
}

static void DestroyClientAction121(JNIEnv* env, ClientAction121* action)
{
    if (!action) return;
    const bool tracked = action->tracked;
    if (env) {
        DeleteGlobalRefSafe(env, action->player);
        DeleteGlobalRefSafe(env, action->mode);
        DeleteGlobalRefSafe(env, action->hand);
        DeleteGlobalRefSafe(env, action->target);
        DeleteGlobalRefSafe(env, action->inventory);
        DeleteGlobalRefSafe(env, action->inventoryClass);
        DeleteGlobalRefSafe(env, action->containerMenu);
        DeleteGlobalRefSafe(env, action->clickType);
        DeleteGlobalRefSafe(env, action->ownedScreen);
        DeleteGlobalRefSafe(env, action->expectedItem);
        DeleteGlobalRefSafe(env, action->forbiddenItem);
        DeleteGlobalRefSafe(env, action->world);
        DeleteGlobalRefSafe(env, action->placementVolume);
        DeleteGlobalRefSafe(env, action->expectedFace);
        DeleteGlobalRefSafe(env, action->expectedBlock);
        DeleteGlobalRefSafe(env, action->posClass);
        DeleteGlobalRefSafe(env, action->chargeProperty);
        DeleteGlobalRefSafe(env, action->resultScreen);
    }
    if (action->doneEvent) {
        CloseHandle(action->doneEvent);
        action->doneEvent = nullptr;
    }
    delete action;
    if (tracked) {
        LockGuard lk(g_clientActionMtx121);
        if (g_clientActionsActive121 > 0) --g_clientActionsActive121;
        if (g_clientActionsActive121 == 0) {
            HANDLE event = EnsureClientActionIdleEventLocked();
            if (event) SetEvent(event);
        }
    }
}

bool HasInFlightClientAction121()
{
    LockGuard lk(g_clientActionMtx121);
    return g_clientActionsActive121 > 0;
}

bool WaitForClientActionIdle121(DWORD timeoutMs)
{
    // No unbounded waits; an INFINITE request is rejected rather than wedging
    // teardown on a stalled client thread.
    if (timeoutMs == INFINITE) return false;
    const ULONGLONG startMs = GetTickCount64();
    for (;;) {
        HANDLE event = nullptr;
        {
            LockGuard lk(g_clientActionMtx121);
            if (g_clientActionsActive121 == 0) return true;
            event = EnsureClientActionIdleEventLocked();
        }
        const ULONGLONG nowMs = GetTickCount64();
        if (nowMs - startMs >= timeoutMs) return false;
        const DWORD remaining = static_cast<DWORD>(timeoutMs - (nowMs - startMs));
        if (!event) {
            Sleep(remaining > 1 ? 1 : remaining);
            continue;
        }
        const DWORD wait = WaitForSingleObject(event, remaining);
        if (wait == WAIT_OBJECT_0) continue;
        if (wait == WAIT_TIMEOUT) {
            LockGuard lk(g_clientActionMtx121);
            return g_clientActionsActive121 == 0;
        }
        return false;
    }
}

static bool ClientActionAbandoned121(ClientAction121* action)
{
    if (!action) return true;
    LockGuard lk(g_clientActionMtx121);
    return action->abandoned;
}

// Atomically commits a handler to mutating the game state. Must run under the
// same mutex the worker uses to abandon; if the worker cancelled first this
// returns false and the handler must not touch the game. On commit the live
// client tick is stored once so a detached worker can still report it.
static bool CommitClientAction121(ClientAction121* action, long long executedTick)
{
    if (!action) return false;
    LockGuard lk(g_clientActionMtx121);
    if (action->abandoned || action->phase != CLIENT_ACTION_PHASE_CLAIMED)
        return false;
    action->phase = CLIENT_ACTION_PHASE_COMMITTED;
    action->executedTick = executedTick;
    return true;
}

static bool ClientInventorySetScreen121(JNIEnv* env, jobject screen);
static void ClientInventoryCloseIfCurrent121(JNIEnv* env, jobject expected);

// Runs on the client thread once the action finishes. A worker that timed out
// while CLAIMED set `abandoned`; a worker that detached after COMMITTED set
// `workerDetached`. In either case the client thread destroys the allocation
// with its own JNIEnv. A detached OPEN that created a screen the module will
// never receive is closed here so it cannot become an orphan. A detached CLOSE
// whose screen is still live is also retried so the screen cannot be orphaned.
static void CompleteClientAction121(JNIEnv* env, ClientAction121* action,
                                    ClientActionResult121 result)
{
    if (!action) return;
    bool destroy = false;
    bool closeOrphan = false;
    jobject orphanScreen = nullptr;
    {
        LockGuard lk(g_clientActionMtx121);
        action->result = result;
        action->phase = CLIENT_ACTION_PHASE_FINISHED;
        destroy = action->abandoned || action->workerDetached;
        if (action->workerDetached) {
            if (action->kind == CLIENT_ACTION_OPEN_INVENTORY &&
                action->resultScreen && !action->openReusedScreen) {
                closeOrphan = true;
                orphanScreen = action->resultScreen;
            } else if (action->kind == CLIENT_ACTION_CLOSE_INVENTORY &&
                       action->ownedScreen) {
                closeOrphan = true;
                orphanScreen = action->ownedScreen;
            }
        }
        if (!destroy && action->doneEvent) SetEvent(action->doneEvent);
    }
    if (!destroy) return;
    if (closeOrphan && env && g_mcInstance) {
        ClientInventoryCloseIfCurrent121(env, orphanScreen);
    }
    DestroyClientAction121(env, action);
}

static bool ClientActionTargetStillValid121(JNIEnv* env, ClientAction121* action,
                                            jobject* livePlayerOut,
                                            long long* liveTickOut = nullptr,
                                            bool allowPaused = false,
                                            bool allowUsingItem = false)
{
    if (livePlayerOut) *livePlayerOut = nullptr;
    if (liveTickOut) *liveTickOut = -1;
    if (!env || !action || !livePlayerOut) return false;
    if (!g_stateJniReady || !g_mcInstance || !g_playerField_121) return false;
    if (IsWorldTransitionActive()) return false;
    bool inWorld = false, guiOpen = false;
    { LockGuard lk(g_jniStateMtx); inWorld = g_jniInWorld; guiOpen = g_jniGuiOpen; }
    if (!inWorld) return false;
    if (!allowPaused) {
        if (guiOpen) return false;
        if (!g_hwnd || GetForegroundWindow() != g_hwnd) return false;
        bool screenRead = false;
        jobject screen = GetCurrentScreenObject(env, g_mcInstance, &screenRead);
        if (screen) env->DeleteLocalRef(screen);
        if (screen || !screenRead) return false;
    }

    jobject livePlayer = env->GetObjectField(g_mcInstance, g_playerField_121);
    if (env->ExceptionCheck()) { env->ExceptionClear(); livePlayer = nullptr; }
    if (!livePlayer) return false;
    const jboolean samePlayer = env->IsSameObject(livePlayer, action->player);
    if (env->ExceptionCheck() || samePlayer != JNI_TRUE) {
        env->ExceptionClear();
        env->DeleteLocalRef(livePlayer);
        return false;
    }
    if (action->world && g_worldField_121) {
        jobject liveWorld = env->GetObjectField(g_mcInstance, g_worldField_121);
        if (env->ExceptionCheck()) { env->ExceptionClear(); liveWorld = nullptr; }
        bool sameWorld = liveWorld && env->IsSameObject(liveWorld, action->world) == JNI_TRUE;
        if (env->ExceptionCheck()) { env->ExceptionClear(); sameWorld = false; }
        if (liveWorld) env->DeleteLocalRef(liveWorld);
        if (!sameWorld) {
            env->DeleteLocalRef(livePlayer);
            return false;
        }
    }
    long long readTick = -1;
    if (action->expectedTick >= 0 || liveTickOut) {
        int tickValue = -1;
        if (ReadAutoRodPlayerTick121(env, livePlayer, &tickValue)) readTick = tickValue;
        if (action->expectedTick >= 0 &&
            !autototem::TickInActionWindow(readTick, action->expectedTick)) {
            env->DeleteLocalRef(livePlayer);
            return false;
        }
    }
    if (liveTickOut) *liveTickOut = readTick;
    if (action->usingItem && !allowUsingItem) {
        const jboolean usingNow = env->CallBooleanMethod(livePlayer, action->usingItem);
        if (env->ExceptionCheck()) {
            env->ExceptionClear();
            env->DeleteLocalRef(livePlayer);
            return false;
        }
        if (usingNow == JNI_TRUE) {
            env->DeleteLocalRef(livePlayer);
            return false;
        }
    }
    if (action->expectedSlot >= 0) {
        if (!action->inventory || (!action->getSelectedSlot && !action->selectedSlotField)) {
            env->DeleteLocalRef(livePlayer);
            return false;
        }
        jint liveSlot = -1;
        if (action->getSelectedSlot) {
            liveSlot = env->CallIntMethod(action->inventory, action->getSelectedSlot);
        } else {
            liveSlot = env->GetIntField(action->inventory, action->selectedSlotField);
        }
        if (env->ExceptionCheck()) {
            env->ExceptionClear();
            env->DeleteLocalRef(livePlayer);
            return false;
        }
        if (liveSlot != action->expectedSlot) {
            env->DeleteLocalRef(livePlayer);
            return false;
        }
        const bool needItem = action->expectedItem || action->forbiddenItem ||
            action->requireNonEmpty;
        if (needItem) {
            if (!action->inventoryStack || !action->stackItem) {
                env->DeleteLocalRef(livePlayer);
                return false;
            }
            jobject stack = env->CallObjectMethod(action->inventory, action->inventoryStack,
                static_cast<jint>(liveSlot));
            if (env->ExceptionCheck() || !stack) {
                env->ExceptionClear();
                if (stack) env->DeleteLocalRef(stack);
                env->DeleteLocalRef(livePlayer);
                return false;
            }
            bool itemOk = true;
            if (action->requireNonEmpty && action->stackEmpty) {
                const jboolean empty = env->CallBooleanMethod(stack, action->stackEmpty);
                if (env->ExceptionCheck()) { env->ExceptionClear(); itemOk = false; }
                else if (empty == JNI_TRUE) itemOk = false;
            }
            jobject item = nullptr;
            if (itemOk) {
                item = env->CallObjectMethod(stack, action->stackItem);
                if (env->ExceptionCheck()) { env->ExceptionClear(); item = nullptr; }
                itemOk = item != nullptr;
            }
            if (itemOk && action->expectedItem) {
                const jboolean same = env->IsSameObject(item, action->expectedItem);
                if (env->ExceptionCheck() || same != JNI_TRUE) {
                    env->ExceptionClear();
                    itemOk = false;
                }
            }
            if (itemOk && action->forbiddenItem) {
                const jboolean same = env->IsSameObject(item, action->forbiddenItem);
                if (env->ExceptionCheck()) { env->ExceptionClear(); itemOk = false; }
                else if (same == JNI_TRUE) itemOk = false;
            }
            if (item) env->DeleteLocalRef(item);
            env->DeleteLocalRef(stack);
            if (!itemOk) {
                env->DeleteLocalRef(livePlayer);
                return false;
            }
        }
    }
    if (action->targetAlive) {
        const jboolean alive = env->CallBooleanMethod(action->target, action->targetAlive);
        if (env->ExceptionCheck()) {
            env->ExceptionClear();
            env->DeleteLocalRef(livePlayer);
            return false;
        }
        if (alive != JNI_TRUE) {
            env->DeleteLocalRef(livePlayer);
            return false;
        }
    }
    if (action->modeField) {
        jobject liveMode = env->GetObjectField(g_mcInstance, action->modeField);
        if (env->ExceptionCheck()) { env->ExceptionClear(); liveMode = nullptr; }
        if (!liveMode) {
            env->DeleteLocalRef(livePlayer);
            return false;
        }
        const jboolean sameMode = env->IsSameObject(liveMode, action->mode);
        if (env->ExceptionCheck()) env->ExceptionClear();
        env->DeleteLocalRef(liveMode);
        if (sameMode != JNI_TRUE) {
            env->DeleteLocalRef(livePlayer);
            return false;
        }
    }
    *livePlayerOut = livePlayer;
    return true;
}

// Shared validation for client-thread inventory actions. Unlike
// ClientActionTargetStillValid121 this does not reject an open screen: the
// individual action decides which screen state is legal. It runs on the client
// thread and never takes g_jniRemapMtx.
static bool ClientInventoryLiveContext121(JNIEnv* env, ClientAction121* action,
                                          bool requireForeground,
                                          jobject* livePlayerOut, jobject* liveModeOut,
                                          long long* liveTickOut = nullptr)
{
    if (livePlayerOut) *livePlayerOut = nullptr;
    if (liveModeOut) *liveModeOut = nullptr;
    if (liveTickOut) *liveTickOut = -1;
    if (!env || !action || !livePlayerOut || !liveModeOut) return false;
    if (!g_stateJniReady || !g_mcInstance || !g_playerField_121) return false;
    if (!action->allowDuringTransition && IsWorldTransitionActive()) return false;
    bool inWorld = false;
    { LockGuard lk(g_jniStateMtx); inWorld = g_jniInWorld; }
    if (!inWorld) return false;
    if (requireForeground && (!g_hwnd || GetForegroundWindow() != g_hwnd)) return false;

    jobject livePlayer = env->GetObjectField(g_mcInstance, g_playerField_121);
    if (env->ExceptionCheck()) { env->ExceptionClear(); livePlayer = nullptr; }
    if (!livePlayer) return false;
    const jboolean samePlayer = env->IsSameObject(livePlayer, action->player);
    if (env->ExceptionCheck() || samePlayer != JNI_TRUE) {
        env->ExceptionClear();
        env->DeleteLocalRef(livePlayer);
        return false;
    }
    if (!action->mode || !action->modeField) {
        env->DeleteLocalRef(livePlayer);
        return false;
    }
    jobject liveMode = env->GetObjectField(g_mcInstance, action->modeField);
    if (env->ExceptionCheck()) { env->ExceptionClear(); liveMode = nullptr; }
    if (!liveMode) {
        env->DeleteLocalRef(livePlayer);
        return false;
    }
    const jboolean sameMode = env->IsSameObject(liveMode, action->mode);
    if (env->ExceptionCheck() || sameMode != JNI_TRUE) {
        env->ExceptionClear();
        env->DeleteLocalRef(liveMode);
        env->DeleteLocalRef(livePlayer);
        return false;
    }
    long long liveTick = -1;
    if (action->expectedTick >= 0 || liveTickOut) {
        int tickValue = -1;
        if (ReadAutoRodPlayerTick121(env, livePlayer, &tickValue)) liveTick = tickValue;
        if (action->expectedTick >= 0 &&
            !autototem::TickInActionWindow(liveTick, action->expectedTick)) {
            env->DeleteLocalRef(liveMode);
            env->DeleteLocalRef(livePlayer);
            return false;
        }
    }
    if (liveTickOut) *liveTickOut = liveTick;
    *livePlayerOut = livePlayer;
    *liveModeOut = liveMode;
    return true;
}

static bool ClientInventoryReadScreen121(JNIEnv* env, jobject* screenOut)
{
    if (screenOut) *screenOut = nullptr;
    if (!env || !g_mcInstance || !screenOut) return false;
    bool read = false;
    jobject screen = GetCurrentScreenObject(env, g_mcInstance, &read);
    if (env->ExceptionCheck()) {
        env->ExceptionClear();
        if (screen) env->DeleteLocalRef(screen);
        return false;
    }
    if (!read) {
        if (screen) env->DeleteLocalRef(screen);
        return false;
    }
    *screenOut = screen; // may be null when no screen is open
    return true;
}

// True when `screen` is the exact screen we opened, or (for a reused
// player-opened inventory) an instance of the resolved InventoryScreen class.
static bool ClientInventoryScreenMatches121(JNIEnv* env, ClientAction121* action,
                                            jobject screen)
{
    if (!env || !action || !screen) return false;
    if (action->ownedScreen) {
        const jboolean same = env->IsSameObject(screen, action->ownedScreen);
        if (env->ExceptionCheck()) { env->ExceptionClear(); return false; }
        return same == JNI_TRUE;
    }
    if (!action->inventoryClass) return false;
    const jboolean instance = env->IsInstanceOf(screen, action->inventoryClass);
    if (env->ExceptionCheck()) { env->ExceptionClear(); return false; }
    return instance == JNI_TRUE;
}

static bool ClientInventorySetScreen121(JNIEnv* env, jobject screen)
{
    if (!env || !g_mcInstance) return false;
    if (g_setScreenMethod) {
        env->CallVoidMethod(g_mcInstance, g_setScreenMethod, screen);
        if (env->ExceptionCheck()) {
            LogCombatJniException121(env, "setScreen");
            return false;
        }
        return true;
    }
    if (g_guiField && g_guiSetScreenMethod) {
        jobject gui = env->GetObjectField(g_mcInstance, g_guiField);
        if (env->ExceptionCheck()) {
            LogCombatJniException121(env, "Gui screen access");
            return false;
        }
        if (!gui) return false;
        env->CallVoidMethod(gui, g_guiSetScreenMethod, screen);
        const bool ok = !env->ExceptionCheck();
        if (!ok) LogCombatJniException121(env, "Gui.setScreen");
        env->DeleteLocalRef(gui);
        return ok;
    }
    return false;
}

// Close `expected` only when it is still the live screen. Used when a failed or
// detached inventory action may have installed or left the exact screen open.
static void ClientInventoryCloseIfCurrent121(JNIEnv* env, jobject expected)
{
    if (!env || !g_mcInstance || !expected) return;
    bool read = false;
    jobject current = GetCurrentScreenObject(env, g_mcInstance, &read);
    if (env->ExceptionCheck()) {
        env->ExceptionClear();
        if (current) env->DeleteLocalRef(current);
        return;
    }
    bool same = false;
    if (current) {
        same = env->IsSameObject(current, expected) == JNI_TRUE;
        if (env->ExceptionCheck()) { env->ExceptionClear(); same = false; }
        env->DeleteLocalRef(current);
    }
    if (same) ClientInventorySetScreen121(env, nullptr);
}

static void HandleInventoryOpen121(JNIEnv* env, ClientAction121* action)
{
    jobject player = nullptr;
    jobject mode = nullptr;
    long long liveTick = -1;
    if (!ClientInventoryLiveContext121(env, action, true, &player, &mode, &liveTick)) {
        CompleteClientAction121(env, action, CLIENT_ACTION_REJECTED);
        return;
    }
    jobject screen = nullptr;
    if (!ClientInventoryReadScreen121(env, &screen)) {
        env->DeleteLocalRef(mode);
        env->DeleteLocalRef(player);
        CompleteClientAction121(env, action, CLIENT_ACTION_REJECTED);
        return;
    }
    if (screen) {
        if (!ClientInventoryScreenMatches121(env, action, screen)) {
            env->DeleteLocalRef(screen);
            env->DeleteLocalRef(mode);
            env->DeleteLocalRef(player);
            CompleteClientAction121(env, action, CLIENT_ACTION_REJECTED);
            return;
        }
        jobject global = env->NewGlobalRef(screen);
        bool ok = global != nullptr;
        if (env->ExceptionCheck()) { env->ExceptionClear(); ok = false; }
        env->DeleteLocalRef(screen);
        env->DeleteLocalRef(mode);
        env->DeleteLocalRef(player);
        if (!ok) {
            if (global) env->DeleteGlobalRef(global);
            CompleteClientAction121(env, action, CLIENT_ACTION_EXCEPTION);
            return;
        }
        action->resultScreen = global;
        action->openReusedScreen = true;
        action->executedTick = liveTick;
        CompleteClientAction121(env, action, CLIENT_ACTION_ACCEPTED);
        return;
    }
    if (!action->inventoryClass || !action->inventoryCtor ||
        (!g_setScreenMethod && !(g_guiField && g_guiSetScreenMethod))) {
        env->DeleteLocalRef(mode);
        env->DeleteLocalRef(player);
        CompleteClientAction121(env, action, CLIENT_ACTION_REJECTED);
        return;
    }
    if (ClientActionAbandoned121(action)) {
        env->DeleteLocalRef(mode);
        env->DeleteLocalRef(player);
        CompleteClientAction121(env, action, CLIENT_ACTION_WAIT);
        return;
    }
    jobject localScreen = env->NewObject(action->inventoryClass, action->inventoryCtor, player);
    if (env->ExceptionCheck() || !localScreen) {
        if (env->ExceptionCheck()) LogCombatJniException121(env, "InventoryScreen");
        if (localScreen) env->DeleteLocalRef(localScreen);
        env->DeleteLocalRef(mode);
        env->DeleteLocalRef(player);
        CompleteClientAction121(env, action, CLIENT_ACTION_EXCEPTION);
        return;
    }
    if (!CommitClientAction121(action, liveTick)) {
        env->DeleteLocalRef(localScreen);
        env->DeleteLocalRef(mode);
        env->DeleteLocalRef(player);
        CompleteClientAction121(env, action, CLIENT_ACTION_WAIT);
        return;
    }
    if (!ClientInventorySetScreen121(env, localScreen)) {
        ClientInventoryCloseIfCurrent121(env, localScreen);
        env->DeleteLocalRef(localScreen);
        env->DeleteLocalRef(mode);
        env->DeleteLocalRef(player);
        CompleteClientAction121(env, action, CLIENT_ACTION_EXCEPTION);
        return;
    }
    jobject global = env->NewGlobalRef(localScreen);
    bool ok = global != nullptr;
    if (env->ExceptionCheck()) { env->ExceptionClear(); ok = false; }
    if (!ok) {
        if (global) env->DeleteGlobalRef(global);
        // The new screen is installed but completion cannot report it. Close
        // it on this client thread before dropping the local ref so an IN_FLIGHT
        // or failed OPEN never leaves an unowned inventory screen.
        ClientInventoryCloseIfCurrent121(env, localScreen);
        env->DeleteLocalRef(localScreen);
        env->DeleteLocalRef(mode);
        env->DeleteLocalRef(player);
        CompleteClientAction121(env, action, CLIENT_ACTION_EXCEPTION);
        return;
    }
    env->DeleteLocalRef(localScreen);
    env->DeleteLocalRef(mode);
    env->DeleteLocalRef(player);
    action->resultScreen = global;
    action->openReusedScreen = false;
    CompleteClientAction121(env, action, CLIENT_ACTION_ACCEPTED);
}

static void HandleInventoryClose121(JNIEnv* env, ClientAction121* action)
{
    if (!action->ownedScreen) {
        CompleteClientAction121(env, action, CLIENT_ACTION_REJECTED);
        return;
    }
    jobject player = nullptr;
    jobject mode = nullptr;
    long long liveTick = -1;
    if (!ClientInventoryLiveContext121(env, action, false, &player, &mode, &liveTick)) {
        CompleteClientAction121(env, action, CLIENT_ACTION_REJECTED);
        return;
    }
    jobject screen = nullptr;
    if (!ClientInventoryReadScreen121(env, &screen)) {
        env->DeleteLocalRef(mode);
        env->DeleteLocalRef(player);
        CompleteClientAction121(env, action, CLIENT_ACTION_REJECTED);
        return;
    }
    bool same = false;
    if (screen) {
        const jboolean isSame = env->IsSameObject(screen, action->ownedScreen);
        if (env->ExceptionCheck()) { env->ExceptionClear(); same = false; }
        else same = (isSame == JNI_TRUE);
        env->DeleteLocalRef(screen);
    }
    if (!same || (!g_setScreenMethod && !(g_guiField && g_guiSetScreenMethod))) {
        env->DeleteLocalRef(mode);
        env->DeleteLocalRef(player);
        CompleteClientAction121(env, action, CLIENT_ACTION_REJECTED);
        return;
    }
    if (!CommitClientAction121(action, liveTick)) {
        env->DeleteLocalRef(mode);
        env->DeleteLocalRef(player);
        CompleteClientAction121(env, action, CLIENT_ACTION_WAIT);
        return;
    }
    const bool ok = ClientInventorySetScreen121(env, nullptr);
    env->DeleteLocalRef(mode);
    env->DeleteLocalRef(player);
    CompleteClientAction121(env, action,
        ok ? CLIENT_ACTION_ACCEPTED : CLIENT_ACTION_EXCEPTION);
}

static void HandleInventoryContainerClick121(JNIEnv* env, ClientAction121* action)
{
    if (!action->containerMenu || !action->menuField || !action->syncIdField ||
        !action->method || !action->clickType || action->containerId < 0 ||
        action->slot < 0 || action->button < 0) {
        CompleteClientAction121(env, action, CLIENT_ACTION_REJECTED);
        return;
    }
    jobject player = nullptr;
    jobject mode = nullptr;
    long long liveTick = -1;
    if (!ClientInventoryLiveContext121(env, action, true, &player, &mode, &liveTick)) {
        CompleteClientAction121(env, action, CLIENT_ACTION_REJECTED);
        return;
    }
    jobject liveMenu = env->GetObjectField(player, action->menuField);
    if (env->ExceptionCheck()) { env->ExceptionClear(); liveMenu = nullptr; }
    bool menuOk = liveMenu != nullptr;
    if (menuOk) {
        const jboolean sameMenu = env->IsSameObject(liveMenu, action->containerMenu);
        if (env->ExceptionCheck() || sameMenu != JNI_TRUE) {
            env->ExceptionClear();
            menuOk = false;
        }
    }
    int liveContainerId = -1;
    if (menuOk) {
        liveContainerId = env->GetIntField(liveMenu, action->syncIdField);
        if (env->ExceptionCheck()) { env->ExceptionClear(); liveContainerId = -1; }
    }
    if (liveMenu) env->DeleteLocalRef(liveMenu);
    if (!menuOk || liveContainerId < 0 || liveContainerId != action->containerId) {
        env->DeleteLocalRef(mode);
        env->DeleteLocalRef(player);
        CompleteClientAction121(env, action, CLIENT_ACTION_REJECTED);
        return;
    }

    jobject screen = nullptr;
    if (!ClientInventoryReadScreen121(env, &screen)) {
        env->DeleteLocalRef(mode);
        env->DeleteLocalRef(player);
        CompleteClientAction121(env, action, CLIENT_ACTION_REJECTED);
        return;
    }
    bool screenAllowed = false;
    if (screen) {
        screenAllowed = action->requireAnyScreenOpen
            ? true
            : ClientInventoryScreenMatches121(env, action, screen);
        env->DeleteLocalRef(screen);
    } else {
        screenAllowed = !action->requireInventoryScreen && !action->requireAnyScreenOpen;
    }
    if (action->expectedItem) {
        LockGuard guard(g_configMutex);
        screenAllowed = screenAllowed && g_config.autoTotemEnabled &&
            (g_config.autoTotemBehaviorMode == 0) == action->requireInventoryScreen &&
            (action->replaceOffhand || g_config.autoTotemMode == 0);
    }
    if (!screenAllowed || (action->expectedItem &&
            !SessionHelperBridge::CanSwapOffhand(env, player, action->containerMenu,
                action->slot, action->expectedItem, action->replaceOffhand))) {
        env->DeleteLocalRef(mode);
        env->DeleteLocalRef(player);
        CompleteClientAction121(env, action, CLIENT_ACTION_REJECTED);
        return;
    }

    if (!CommitClientAction121(action, liveTick)) {
        env->DeleteLocalRef(mode);
        env->DeleteLocalRef(player);
        CompleteClientAction121(env, action, CLIENT_ACTION_WAIT);
        return;
    }
    env->CallVoidMethod(mode, action->method, action->containerId, action->slot,
                        action->button, action->clickType, player);
    if (env->ExceptionCheck()) {
        LogCombatJniException121(env, "handleContainerInput");
        env->DeleteLocalRef(mode);
        env->DeleteLocalRef(player);
        CompleteClientAction121(env, action, CLIENT_ACTION_EXCEPTION);
        return;
    }
    env->DeleteLocalRef(mode);
    env->DeleteLocalRef(player);
    CompleteClientAction121(env, action, CLIENT_ACTION_ACCEPTED);
}

// Revalidate the planned useItemOn target on the client thread: the hit's
// block/face must still match, the clicked block/cell must still be the same
// block/air state, and the live eye position and look must still reach the aim.
static bool ClientActionUseBlockStillValid121(JNIEnv* env, ClientAction121* action,
                                              jobject livePlayer,
                                              int* rejectReasonOut = nullptr)
{
    auto fail = [&](int reason) -> bool {
        if (rejectReasonOut) *rejectReasonOut = reason;
        return false;
    };
    if (rejectReasonOut) *rejectReasonOut = CLIENT_ACTION_REJECT_NONE;
    if (!action->world || !action->worldBlockState) return true;
    if (action->expectedChargeMin >= 0 &&
        !(action->hitGetBlockPos && action->posEquals && action->posClass && action->posCtor)) {
        return fail(CLIENT_ACTION_REJECT_CHARGE_STATE);
    }
    LocalFrame frame(env, 48);
    if (!frame.ok()) return fail(CLIENT_ACTION_REJECT_NONE);
    if (action->hitGetBlockPos && action->posEquals && action->posClass && action->posCtor) {
        jobject expectedPos = env->NewObject(action->posClass, action->posCtor,
            static_cast<jint>(action->blockX), static_cast<jint>(action->blockY),
            static_cast<jint>(action->blockZ));
        if (env->ExceptionCheck() || !expectedPos) { env->ExceptionClear(); return fail(CLIENT_ACTION_REJECT_NONE); }
        jobject hitPos = env->CallObjectMethod(action->target, action->hitGetBlockPos);
        if (env->ExceptionCheck() || !hitPos) { env->ExceptionClear(); return fail(CLIENT_ACTION_REJECT_NONE); }
        const jboolean samePos = env->CallBooleanMethod(hitPos, action->posEquals, expectedPos);
        if (env->ExceptionCheck()) { env->ExceptionClear(); return fail(CLIENT_ACTION_REJECT_NONE); }
        if (samePos != JNI_TRUE) return fail(CLIENT_ACTION_REJECT_STALE_TARGET);
        if (action->expectedFace && action->hitGetDirection) {
            jobject dir = env->CallObjectMethod(action->target, action->hitGetDirection);
            if (env->ExceptionCheck() || !dir) { env->ExceptionClear(); return fail(CLIENT_ACTION_REJECT_NONE); }
            const jboolean sameFace = env->IsSameObject(dir, action->expectedFace);
            if (env->ExceptionCheck()) { env->ExceptionClear(); return fail(CLIENT_ACTION_REJECT_NONE); }
            if (sameFace != JNI_TRUE) return fail(CLIENT_ACTION_REJECT_STALE_TARGET);
        }
        jobject state = env->CallObjectMethod(action->world, action->worldBlockState, expectedPos);
        if (env->ExceptionCheck() || !state) { env->ExceptionClear(); return fail(CLIENT_ACTION_REJECT_NONE); }
        if (action->expectedBlock && action->stateGetBlock) {
            jobject block = env->CallObjectMethod(state, action->stateGetBlock);
            if (env->ExceptionCheck() || !block) { env->ExceptionClear(); return fail(CLIENT_ACTION_REJECT_NONE); }
            const jboolean sameBlock = env->IsSameObject(block, action->expectedBlock);
            if (env->ExceptionCheck()) { env->ExceptionClear(); return fail(CLIENT_ACTION_REJECT_NONE); }
            if (sameBlock != JNI_TRUE) return fail(CLIENT_ACTION_REJECT_STALE_TARGET);
        } else {
            if (action->stateIsAir) {
                const jboolean air = env->CallBooleanMethod(state, action->stateIsAir);
                if (env->ExceptionCheck()) { env->ExceptionClear(); return fail(CLIENT_ACTION_REJECT_NONE); }
                if (air == JNI_TRUE) return fail(CLIENT_ACTION_REJECT_STALE_TARGET);
            }
            if (action->stateIsReplaceable) {
                const jboolean replaceable = env->CallBooleanMethod(state, action->stateIsReplaceable);
                if (env->ExceptionCheck()) { env->ExceptionClear(); return fail(CLIENT_ACTION_REJECT_NONE); }
                if (replaceable == JNI_TRUE) return fail(CLIENT_ACTION_REJECT_STALE_TARGET);
            }
        }
        if (action->expectedChargeMin >= 0) {
            if (!action->stateGetProperty || !action->chargeProperty ||
                !action->propertyIntValue ||
                action->expectedChargeMax > anchoraura::MAX_CHARGES ||
                action->expectedChargeMin > action->expectedChargeMax) {
                return fail(CLIENT_ACTION_REJECT_NONE);
            }
            jobject property = env->CallObjectMethod(state, action->stateGetProperty,
                action->chargeProperty);
            if (env->ExceptionCheck() || !property) {
                env->ExceptionClear();
                return fail(CLIENT_ACTION_REJECT_NONE);
            }
            const jint charges = env->CallIntMethod(property, action->propertyIntValue);
            env->DeleteLocalRef(property);
            if (env->ExceptionCheck()) {
                env->ExceptionClear();
                return fail(CLIENT_ACTION_REJECT_NONE);
            }
            if (!anchoraura::ChargeCountInRange(static_cast<int>(charges),
                    action->expectedChargeMin, action->expectedChargeMax)) {
                return fail(CLIENT_ACTION_REJECT_CHARGE_STATE);
            }
        }
    }
    if (action->validateCellAir) {
        if (!action->posClass || !action->posCtor || !action->stateIsAir)
            return fail(CLIENT_ACTION_REJECT_NONE);
        jobject cellPos = env->NewObject(action->posClass, action->posCtor,
            static_cast<jint>(action->cellX), static_cast<jint>(action->cellY),
            static_cast<jint>(action->cellZ));
        if (env->ExceptionCheck() || !cellPos) { env->ExceptionClear(); return fail(CLIENT_ACTION_REJECT_NONE); }
        jobject cellState = env->CallObjectMethod(action->world, action->worldBlockState, cellPos);
        if (env->ExceptionCheck() || !cellState) { env->ExceptionClear(); return fail(CLIENT_ACTION_REJECT_NONE); }
        const jboolean air = env->CallBooleanMethod(cellState, action->stateIsAir);
        if (env->ExceptionCheck()) { env->ExceptionClear(); return fail(CLIENT_ACTION_REJECT_NONE); }
        bool cellOk = air == JNI_TRUE;
        if (!cellOk && action->allowReplaceableCell && action->stateIsReplaceable) {
            const jboolean replaceable = env->CallBooleanMethod(cellState, action->stateIsReplaceable);
            if (env->ExceptionCheck()) { env->ExceptionClear(); return fail(CLIENT_ACTION_REJECT_NONE); }
            cellOk = replaceable == JNI_TRUE;
        }
        if (!cellOk) return fail(CLIENT_ACTION_REJECT_STALE_TARGET);
    }
    if (action->reach > 0.0 && action->entityX && action->entityY && action->entityZ &&
        action->eyeY) {
        jobject player = livePlayer;
        const double px = env->CallDoubleMethod(player, action->entityX);
        if (env->ExceptionCheck()) { env->ExceptionClear(); return fail(CLIENT_ACTION_REJECT_NONE); }
        const double py = env->CallDoubleMethod(player, action->entityY);
        if (env->ExceptionCheck()) { env->ExceptionClear(); return fail(CLIENT_ACTION_REJECT_NONE); }
        const double pz = env->CallDoubleMethod(player, action->entityZ);
        if (env->ExceptionCheck()) { env->ExceptionClear(); return fail(CLIENT_ACTION_REJECT_NONE); }
        const double ey = env->CallDoubleMethod(player, action->eyeY);
        if (env->ExceptionCheck()) { env->ExceptionClear(); return fail(CLIENT_ACTION_REJECT_NONE); }
        if (!std::isfinite(px) || !std::isfinite(py) || !std::isfinite(pz) ||
            !std::isfinite(ey)) return fail(CLIENT_ACTION_REJECT_NONE);
        const autocrystal::Position eyes = { px, ey, pz };
        const autocrystal::Position aim = { action->aimX, action->aimY, action->aimZ };
        const autocrystal::Angles lookAngles(action->lookYaw, action->lookPitch);
        const bool aligned = autocrystal::PlacementHitAligned(
            eyes, aim, lookAngles, action->reach, action->lookTolerance);
        const bool allowBoxFallback = !action->expectedFace || action->hasFaceNormal;
        const autocrystal::BlockPosition expectedBlockPos = {
            action->blockX, action->blockY, action->blockZ
        };
        const bool hitsFace = allowBoxFallback && autocrystal::HitsBlockFace(
            eyes, lookAngles, action->reach, expectedBlockPos,
            action->hasFaceNormal, action->faceNormalX,
            action->faceNormalY, action->faceNormalZ);
        if (!aligned && !hitsFace) {
            return fail(autocrystal::DistanceSquared(eyes, aim) >
                    action->reach * action->reach + 1e-6
                ? CLIENT_ACTION_REJECT_OUT_OF_REACH
                : CLIENT_ACTION_REJECT_STALE_LOOK);
        }
        if (action->checkVisibleLook) {
            if (!g_getYaw_121 || !g_getPitch_121) EnsureEntityMethods(env, player);
            if (!g_getYaw_121 || !g_getPitch_121) return fail(CLIENT_ACTION_REJECT_LOOK_UNAVAILABLE);
            const float yaw = env->CallFloatMethod(player, g_getYaw_121);
            if (env->ExceptionCheck() || !std::isfinite(yaw)) { env->ExceptionClear(); return fail(CLIENT_ACTION_REJECT_LOOK_UNAVAILABLE); }
            const float pitch = env->CallFloatMethod(player, g_getPitch_121);
            if (env->ExceptionCheck() || !std::isfinite(pitch)) { env->ExceptionClear(); return fail(CLIENT_ACTION_REJECT_LOOK_UNAVAILABLE); }
            if (std::fabs(autocrystal::AngleDifference(yaw, action->lookYaw)) >
                    action->lookTolerance ||
                std::fabs(pitch - action->lookPitch) > action->lookTolerance)
                return fail(CLIENT_ACTION_REJECT_STALE_LOOK);
        }
    }
    return true;
}

// Rich ATTACK revalidation on the client thread: the live target AABB must
// still be within reach, at the planned aim point, and hit by the current look
// ray. A moved or stale target/look is rejected distinctly instead of firing.
static bool ClientActionAttackStillValid121(JNIEnv* env, ClientAction121* action,
                                            jobject livePlayer,
                                            int* rejectReasonOut = nullptr)
{
    if (rejectReasonOut) *rejectReasonOut = CLIENT_ACTION_REJECT_NONE;
    if (action->reach <= 0.0) return true; // 17-arg compatibility path
    if (!action->world || !action->targetAlive || !action->targetBoundingBox ||
        !action->boxMinX || !action->boxMinY || !action->boxMinZ ||
        !action->boxMaxX || !action->boxMaxY || !action->boxMaxZ ||
        !action->entityX || !action->entityY || !action->entityZ || !action->eyeY) {
        if (rejectReasonOut) *rejectReasonOut = CLIENT_ACTION_REJECT_STALE_TARGET;
        return false;
    }
    double b[6] = { 0, 0, 0, 0, 0, 0 };
    jobject box = env->CallObjectMethod(action->target, action->targetBoundingBox);
    if (env->ExceptionCheck() || !box) {
        env->ExceptionClear();
        if (rejectReasonOut) *rejectReasonOut = CLIENT_ACTION_REJECT_STALE_TARGET;
        return false;
    }
    const jfieldID fields[6] = {
        action->boxMinX, action->boxMinY, action->boxMinZ,
        action->boxMaxX, action->boxMaxY, action->boxMaxZ
    };
    bool boxOk = true;
    for (int i = 0; i < 6; ++i) {
        b[i] = env->GetDoubleField(box, fields[i]);
        if (env->ExceptionCheck() || !std::isfinite(b[i])) { boxOk = false; break; }
    }
    if (env->ExceptionCheck()) env->ExceptionClear();
    env->DeleteLocalRef(box);
    if (!boxOk || !(b[0] < b[3]) || !(b[1] < b[4]) || !(b[2] < b[5])) {
        if (rejectReasonOut) *rejectReasonOut = CLIENT_ACTION_REJECT_STALE_TARGET;
        return false;
    }
    const double px = env->CallDoubleMethod(livePlayer, action->entityX);
    if (env->ExceptionCheck()) { env->ExceptionClear(); if (rejectReasonOut) *rejectReasonOut = CLIENT_ACTION_REJECT_STALE_TARGET; return false; }
    const double py = env->CallDoubleMethod(livePlayer, action->entityY);
    if (env->ExceptionCheck()) { env->ExceptionClear(); if (rejectReasonOut) *rejectReasonOut = CLIENT_ACTION_REJECT_STALE_TARGET; return false; }
    const double pz = env->CallDoubleMethod(livePlayer, action->entityZ);
    if (env->ExceptionCheck()) { env->ExceptionClear(); if (rejectReasonOut) *rejectReasonOut = CLIENT_ACTION_REJECT_STALE_TARGET; return false; }
    const double ey = env->CallDoubleMethod(livePlayer, action->eyeY);
    if (env->ExceptionCheck()) { env->ExceptionClear(); if (rejectReasonOut) *rejectReasonOut = CLIENT_ACTION_REJECT_STALE_TARGET; return false; }
    if (!std::isfinite(px) || !std::isfinite(py) || !std::isfinite(pz) ||
        !std::isfinite(ey) || !std::isfinite(action->aimX) ||
        !std::isfinite(action->aimY) || !std::isfinite(action->aimZ)) {
        if (rejectReasonOut) *rejectReasonOut = CLIENT_ACTION_REJECT_STALE_TARGET;
        return false;
    }
    const autocrystal::Position eyes = { px, ey, pz };
    const autocrystal::Position aim = { action->aimX, action->aimY, action->aimZ };
    const autocrystal::Position nearest = {
        autocrystal::Clamp(aim.x, b[0], b[3]),
        autocrystal::Clamp(aim.y, b[1], b[4]),
        autocrystal::Clamp(aim.z, b[2], b[5])
    };
    if (autocrystal::DistanceSquared(aim, nearest) > 1.0) {
        if (rejectReasonOut) *rejectReasonOut = CLIENT_ACTION_REJECT_TARGET_MOVED;
        return false;
    }
    const autocrystal::Position nearestEye = {
        autocrystal::Clamp(eyes.x, b[0], b[3]),
        autocrystal::Clamp(eyes.y, b[1], b[4]),
        autocrystal::Clamp(eyes.z, b[2], b[5])
    };
    if (autocrystal::DistanceSquared(eyes, nearestEye) >
        action->reach * action->reach + 1e-6) {
        if (rejectReasonOut) *rejectReasonOut = CLIENT_ACTION_REJECT_OUT_OF_REACH;
        return false;
    }
    if (action->requireAimAligned) {
        if (!std::isfinite(action->lookYaw) || !std::isfinite(action->lookPitch)) {
            if (rejectReasonOut) *rejectReasonOut = CLIENT_ACTION_REJECT_STALE_LOOK;
            return false;
        }
        // Accept any delivered look ray that still intersects the live crystal
        // AABB within reach; a strafing player can drift 4-8 degrees off center
        // while staying squarely on the crystal hitbox.
        const autocrystal::Angles look(action->lookYaw, action->lookPitch);
        if (!autocrystal::HitsBox(eyes, look, action->reach, b)) {
            if (rejectReasonOut) *rejectReasonOut = CLIENT_ACTION_REJECT_TARGET_MOVED;
            return false;
        }
    } else {
        // Rotation is not steering the crosshair: the attack executes with the
        // player's LIVE view, not the worker's captured look. Validate the live
        // box and reach against the current player yaw/pitch (manual aim can
        // hit any crystal AABB edge, far from the center angle). Fail closed if
        // the live look cannot be read.
        if (!g_getYaw_121 || !g_getPitch_121) EnsureEntityMethods(env, livePlayer);
        if (!g_getYaw_121 || !g_getPitch_121) {
            if (rejectReasonOut) *rejectReasonOut = CLIENT_ACTION_REJECT_LOOK_UNAVAILABLE;
            return false;
        }
        const float liveYaw = env->CallFloatMethod(livePlayer, g_getYaw_121);
        if (env->ExceptionCheck() || !std::isfinite(liveYaw)) {
            env->ExceptionClear();
            if (rejectReasonOut) *rejectReasonOut = CLIENT_ACTION_REJECT_LOOK_UNAVAILABLE;
            return false;
        }
        const float livePitch = env->CallFloatMethod(livePlayer, g_getPitch_121);
        if (env->ExceptionCheck() || !std::isfinite(livePitch)) {
            env->ExceptionClear();
            if (rejectReasonOut) *rejectReasonOut = CLIENT_ACTION_REJECT_LOOK_UNAVAILABLE;
            return false;
        }
        const autocrystal::Angles liveLook(liveYaw, livePitch);
        if (!autocrystal::HitsBox(eyes, liveLook, action->reach, b)) {
            if (rejectReasonOut) *rejectReasonOut = CLIENT_ACTION_REJECT_STALE_LOOK;
            return false;
        }
    }
    if (action->checkVisibleLook && action->requireAimAligned) {
        if (!g_getYaw_121 || !g_getPitch_121) EnsureEntityMethods(env, livePlayer);
        if (!g_getYaw_121 || !g_getPitch_121) {
            if (rejectReasonOut) *rejectReasonOut = CLIENT_ACTION_REJECT_LOOK_UNAVAILABLE;
            return false;
        }
        const float yaw = env->CallFloatMethod(livePlayer, g_getYaw_121);
        if (env->ExceptionCheck() || !std::isfinite(yaw)) {
            env->ExceptionClear();
            if (rejectReasonOut) *rejectReasonOut = CLIENT_ACTION_REJECT_LOOK_UNAVAILABLE;
            return false;
        }
        const float pitch = env->CallFloatMethod(livePlayer, g_getPitch_121);
        if (env->ExceptionCheck() || !std::isfinite(pitch)) {
            env->ExceptionClear();
            if (rejectReasonOut) *rejectReasonOut = CLIENT_ACTION_REJECT_LOOK_UNAVAILABLE;
            return false;
        }
        if (std::fabs(autocrystal::AngleDifference(yaw, action->lookYaw)) >
                action->lookTolerance ||
            std::fabs(pitch - action->lookPitch) > action->lookTolerance) {
            if (rejectReasonOut) *rejectReasonOut = CLIENT_ACTION_REJECT_STALE_LOOK;
            return false;
        }
    }
    return true;
}

static void HandleLookAction121(JNIEnv* env, ClientAction121* action)
{
    if (ClientActionAbandoned121(action)) {
        CompleteClientAction121(env, action, CLIENT_ACTION_WAIT);
        return;
    }
    jobject livePlayer = nullptr;
    long long liveTick = -1;
    if (!ClientActionTargetStillValid121(env, action, &livePlayer, &liveTick,
            action->allowWhenPaused, action->allowWhenPaused)) {
        CompleteClientAction121(env, action, CLIENT_ACTION_WAIT);
        return;
    }
    if (!CommitClientAction121(action, liveTick)) {
        env->DeleteLocalRef(livePlayer);
        CompleteClientAction121(env, action, CLIENT_ACTION_WAIT);
        return;
    }
    bool exception = false;
    if (action->lookClearSilent) {
        LockGuard lk(g_lookPublishMtx121);
        if (action->lookPublishEpoch == g_lookPublishEpoch121) {
            ka_premotion::SetAuxiliaryAngles(false, 0.0f, 0.0f);
        }
    }
    if (action->lookWriteVisible) {
        if (!action->setYaw || !action->setPitch || !action->setBody) {
            exception = true;
        } else {
            LockGuard lk(g_lookPublishMtx121);
            if (action->lookPublishEpoch == g_lookPublishEpoch121) {
                env->CallVoidMethod(livePlayer, action->setYaw, action->lookYawF);
                if (env->ExceptionCheck()) { env->ExceptionClear(); exception = true; }
                env->CallVoidMethod(livePlayer, action->setPitch, action->lookPitchF);
                if (env->ExceptionCheck()) { env->ExceptionClear(); exception = true; }
                env->CallVoidMethod(livePlayer, action->setBody, action->lookBodyF);
                if (env->ExceptionCheck()) { env->ExceptionClear(); exception = true; }
            }
        }
    }
    auto requestLook = [&]() {
        if (!action->lastSentYaw || exception) return;
        jmethodID getYaw = action->lookGetYaw ? action->lookGetYaw : g_getYaw_121;
        if (!getYaw) return;
        // Recheck the epoch under the publish lock so a Release that already
        // bumped it cannot be followed by a stale lastSentYaw dirty mark.
        LockGuard lk(g_lookPublishMtx121);
        if (action->lookPublishEpoch != g_lookPublishEpoch121) return;
        const float yaw = env->CallFloatMethod(livePlayer, getYaw);
        if (env->ExceptionCheck() || !std::isfinite(yaw)) { env->ExceptionClear(); return; }
        env->SetFloatField(livePlayer, action->lastSentYaw, yaw + 1.0f);
        if (env->ExceptionCheck()) env->ExceptionClear();
    };
    if (action->lookPublishSilent && !exception) {
        bool published = false;
        {
            // A direct Release clear bumps the epoch under this same lock, so a
            // committed publish that runs afterwards cannot re-arm the broker.
            LockGuard lk(g_lookPublishMtx121);
            if (action->lookPublishEpoch == g_lookPublishEpoch121) {
                const long long baseline = ka_premotion::SetAuxiliaryAngles(
                    true, action->lookYawF, action->lookPitchF);
                {
                    LockGuard actionLk(g_clientActionMtx121);
                    action->lookBaseline = baseline;
                }
                published = true;
            }
        }
        if (published && action->lookQueueOnly) {
            bool stale = false;
            bool completed = false;
            {
                LockGuard lk(g_lookPublishMtx121);
                if (action->lookPublishEpoch != g_lookPublishEpoch121) {
                    stale = true;
                } else if (action->lookNearCamera) {
                    completed = ka_premotion::TryCompleteAuxiliaryAngle(
                        action->lookYawF, action->lookPitchF);
                }
            }
            if (!stale && !completed) requestLook();
        }
    } else if (action->lookRequest && !exception) {
        requestLook();
    }
    env->DeleteLocalRef(livePlayer);
    CompleteClientAction121(env, action,
        exception ? CLIENT_ACTION_EXCEPTION : CLIENT_ACTION_ACCEPTED);
}

static void HandleSelectSlot121(JNIEnv* env, ClientAction121* action)
{
    if (ClientActionAbandoned121(action)) {
        CompleteClientAction121(env, action, CLIENT_ACTION_WAIT);
        return;
    }
    jobject livePlayer = nullptr;
    long long liveTick = -1;
    if (!ClientActionTargetStillValid121(env, action, &livePlayer, &liveTick,
            action->selectAllowWhenPaused, action->selectAllowWhenPaused)) {
        CompleteClientAction121(env, action, CLIENT_ACTION_WAIT);
        return;
    }
    if (!action->inventory || (!action->setSelectedSlot && !action->selectedSlotField) ||
        action->wantedSlot < 0 || action->wantedSlot >= 9) {
        env->DeleteLocalRef(livePlayer);
        CompleteClientAction121(env, action, CLIENT_ACTION_REJECTED);
        return;
    }
    if (!CommitClientAction121(action, liveTick)) {
        env->DeleteLocalRef(livePlayer);
        CompleteClientAction121(env, action, CLIENT_ACTION_WAIT);
        return;
    }
    if (action->setSelectedSlot) {
        env->CallVoidMethod(action->inventory, action->setSelectedSlot,
            static_cast<jint>(action->wantedSlot));
    } else {
        // Older Inventory versions expose only the selected hotbar field.
        // Leave the controller cache intact for vanilla's next sync.
        env->SetIntField(action->inventory, action->selectedSlotField,
            static_cast<jint>(action->wantedSlot));
    }
    const bool threw = env->ExceptionCheck();
    if (threw) {
        env->ExceptionClear();
        LogCombatJniException121(env, "setSelectedSlot");
    }
    env->DeleteLocalRef(livePlayer);
    CompleteClientAction121(env, action,
        threw ? CLIENT_ACTION_EXCEPTION : CLIENT_ACTION_ACCEPTED);
}

static void (*g_clientDrainExtraHook121)(JNIEnv* env) = nullptr;

void SetClientDrainExtraHook121(void (*hook)(JNIEnv* env))
{
    LockGuard lk(g_clientActionMtx121);
    g_clientDrainExtraHook121 = hook;
}

void OnClientDrainMainThread(JNIEnv* env, jclass helperClass)
{
    (void)helperClass;
    if (!env) return;
    void (*extraHook)(JNIEnv*) = nullptr;
    {
        LockGuard lk(g_clientActionMtx121);
        extraHook = g_clientDrainExtraHook121;
    }
    if (extraHook) {
        extraHook(env);
        if (env->ExceptionCheck()) env->ExceptionClear();
    }
    ClientAction121* action = nullptr;
    {
        LockGuard lk(g_clientActionMtx121);
        if (!g_pendingClientAction121 ||
            g_pendingClientAction121->phase != CLIENT_ACTION_PHASE_QUEUED) {
            return;
        }
        action = g_pendingClientAction121;
        g_pendingClientAction121 = nullptr;
        action->phase = CLIENT_ACTION_PHASE_CLAIMED;
    }
    if (ClientActionAbandoned121(action)) {
        CompleteClientAction121(env, action, CLIENT_ACTION_WAIT);
        return;
    }

    LocalFrame frame(env, 32);
    if (!frame.ok()) {
        CompleteClientAction121(env, action, CLIENT_ACTION_WAIT);
        return;
    }
    if (env->ExceptionCheck()) {
        LogCombatJniException121(env, "client drain entry");
        CompleteClientAction121(env, action, CLIENT_ACTION_WAIT);
        return;
    }
    if (action->kind == CLIENT_ACTION_OPEN_INVENTORY) {
        HandleInventoryOpen121(env, action);
        return;
    }
    if (action->kind == CLIENT_ACTION_CLOSE_INVENTORY) {
        HandleInventoryClose121(env, action);
        return;
    }
    if (action->kind == CLIENT_ACTION_CONTAINER_CLICK) {
        HandleInventoryContainerClick121(env, action);
        return;
    }
    if (action->kind == CLIENT_ACTION_APPLY_LOOK) {
        HandleLookAction121(env, action);
        return;
    }
    if (action->kind == CLIENT_ACTION_SELECT_SLOT) {
        HandleSelectSlot121(env, action);
        return;
    }
    jobject livePlayer = nullptr;
    long long liveTick = -1;
    if (!ClientActionTargetStillValid121(env, action, &livePlayer, &liveTick)) {
        CompleteClientAction121(env, action, CLIENT_ACTION_WAIT);
        return;
    }
    if (ClientActionAbandoned121(action)) {
        env->DeleteLocalRef(livePlayer);
        CompleteClientAction121(env, action, CLIENT_ACTION_WAIT);
        return;
    }
    if (!action->mode || !action->method || !action->target ||
        (action->kind == CLIENT_ACTION_USE_BLOCK && !action->hand)) {
        env->DeleteLocalRef(livePlayer);
        CompleteClientAction121(env, action, CLIENT_ACTION_REJECTED);
        return;
    }
    if (action->kind == CLIENT_ACTION_USE_BLOCK) {
        int rejectReason = CLIENT_ACTION_REJECT_NONE;
        if (!ClientActionUseBlockStillValid121(env, action, livePlayer, &rejectReason)) {
            action->rejectReason = rejectReason;
            env->DeleteLocalRef(livePlayer);
            CompleteClientAction121(env, action, CLIENT_ACTION_REJECTED);
            return;
        }
        if (!CommitClientAction121(action, liveTick)) {
            env->DeleteLocalRef(livePlayer);
            CompleteClientAction121(env, action, CLIENT_ACTION_WAIT);
            return;
        }
        jobject result = action->placementVolume
            ? SessionHelperBridge::Place(env, action->world, action->placementVolume,
                action->otherEntities, action->mode, action->method, livePlayer, action->hand, action->target)
            : env->CallObjectMethod(action->mode, action->method,
                livePlayer, action->hand, action->target);
        if (env->ExceptionCheck()) {
            LogCombatJniException121(env, "useItemOn");
            env->DeleteLocalRef(livePlayer);
            CompleteClientAction121(env, action, CLIENT_ACTION_EXCEPTION);
            return;
        }
        bool useMappingOrError = false;
        const bool rejected = CombatUseRejected121(env, result, &useMappingOrError);
        if (result) env->DeleteLocalRef(result);
        if (rejected) {
            action->rejectReason = useMappingOrError
                ? CLIENT_ACTION_REJECT_NONE
                : CLIENT_ACTION_REJECT_INTERACTION_RESULT;
            env->DeleteLocalRef(livePlayer);
            CompleteClientAction121(env, action, CLIENT_ACTION_REJECTED);
            return;
        }
        if (action->swingRequested) {
            SwingMainHand121(env, livePlayer, action->hand, action->swing, false);
        }
        env->DeleteLocalRef(livePlayer);
        CompleteClientAction121(env, action, CLIENT_ACTION_ACCEPTED);
        return;
    }
    if (action->kind == CLIENT_ACTION_ATTACK) {
        int rejectReason = CLIENT_ACTION_REJECT_NONE;
        if (!ClientActionAttackStillValid121(env, action, livePlayer, &rejectReason)) {
            action->rejectReason = rejectReason;
            env->DeleteLocalRef(livePlayer);
            CompleteClientAction121(env, action, CLIENT_ACTION_REJECTED);
            return;
        }
        if (!CommitClientAction121(action, liveTick)) {
            env->DeleteLocalRef(livePlayer);
            CompleteClientAction121(env, action, CLIENT_ACTION_WAIT);
            return;
        }
        env->CallVoidMethod(action->mode, action->method, livePlayer, action->target);
        if (env->ExceptionCheck()) {
            LogCombatJniException121(env, "attack");
            env->DeleteLocalRef(livePlayer);
            CompleteClientAction121(env, action, CLIENT_ACTION_EXCEPTION);
            return;
        }
        if (action->swingRequested) {
            SwingMainHand121(env, livePlayer, action->hand, action->swing, true);
        }
        env->DeleteLocalRef(livePlayer);
        CompleteClientAction121(env, action, CLIENT_ACTION_ACCEPTED);
        return;
    }
    env->DeleteLocalRef(livePlayer);
    CompleteClientAction121(env, action, CLIENT_ACTION_REJECTED);
}

// Queue one prepared action and wait for the client-thread drain with a
// bounded wait in every state. The drain handler never takes g_jniRemapMtx.
// A queued action not claimed within the timeout is cancelled and freed by the
// worker. A claimed action that has not committed (COMMIT happens atomically
// under g_clientActionMtx121 right before the mutation) becomes `abandoned`
// and the client thread frees it without mutating. A committed action cannot
// be abandoned: the worker waits a bounded grace for its result, then detaches
// and returns CLIENT_ACTION_IN_FLIGHT while the client thread owns cleanup.
// Thus a stalled/shut-down client thread can neither block worker teardown nor
// cause a use-after-free, a late mutation after WAIT, or a leaked screen.
static ClientActionResult121 DispatchClientAction121(
        JNIEnv* env, ClientAction121* action,
        jobject* screenOut, bool* reusedOut,
        long long* executedTickOut = nullptr, long long* lookBaselineOut = nullptr,
        int* rejectReasonOut = nullptr)
{
    if (screenOut) *screenOut = nullptr;
    if (reusedOut) *reusedOut = false;
    if (executedTickOut) *executedTickOut = -1;
    if (lookBaselineOut) *lookBaselineOut = -1;
    if (rejectReasonOut) *rejectReasonOut = CLIENT_ACTION_REJECT_NONE;
    if (!env || !action) return CLIENT_ACTION_WAIT;

    bool slotBusy = false;
    {
        LockGuard lk(g_clientActionMtx121);
        if (!g_pendingClientAction121) {
            action->phase = CLIENT_ACTION_PHASE_QUEUED;
            action->result = CLIENT_ACTION_WAIT;
            g_pendingClientAction121 = action;
        } else {
            slotBusy = true;
        }
    }
    if (slotBusy) {
        DestroyClientAction121(env, action);
        return CLIENT_ACTION_WAIT;
    }

    auto captureOutputsLocked = [&]() {
        if (screenOut) {
            *screenOut = action->resultScreen;
            action->resultScreen = nullptr;
        }
        if (reusedOut) *reusedOut = action->openReusedScreen;
        if (executedTickOut) *executedTickOut = action->executedTick;
        if (lookBaselineOut) *lookBaselineOut = action->lookBaseline;
        if (rejectReasonOut) *rejectReasonOut = action->rejectReason;
    };

    const bool scheduled = SessionHelperBridge::ScheduleClientDrain(env);
    bool signaled = false;
    if (scheduled) {
        signaled = WaitForSingleObject(action->doneEvent, kClientActionTimeoutMs121) == WAIT_OBJECT_0;
    } else {
        bool claimed = false;
        {
            LockGuard lk(g_clientActionMtx121);
            claimed = action->phase == CLIENT_ACTION_PHASE_CLAIMED;
        }
        if (claimed) {
            signaled = WaitForSingleObject(action->doneEvent, kClientActionTimeoutMs121) == WAIT_OBJECT_0;
        }
    }
    ClientActionResult121 result = CLIENT_ACTION_WAIT;
    bool cleanupNow = false;
    bool waitCommitted = false;
    {
        LockGuard lk(g_clientActionMtx121);
        if (action->phase == CLIENT_ACTION_PHASE_FINISHED) {
            result = action->result;
            captureOutputsLocked();
            cleanupNow = true;
        } else if (action->phase == CLIENT_ACTION_PHASE_QUEUED) {
            if (g_pendingClientAction121 == action) g_pendingClientAction121 = nullptr;
            action->phase = CLIENT_ACTION_PHASE_CANCELLED;
            cleanupNow = true;
        } else if (action->phase == CLIENT_ACTION_PHASE_CLAIMED) {
            action->abandoned = true;
        } else if (action->phase == CLIENT_ACTION_PHASE_COMMITTED) {
            waitCommitted = true;
        } else {
            cleanupNow = true;
        }
    }
    (void)signaled;
    if (waitCommitted) {
        // The handler already committed its mutation. Wait one more bounded
        // grace for the normal completion (usually immediate); if the client
        // thread is still stuck, detach and report the distinct in-flight
        // result so callers neither retry/duplicate nor roll back.
        WaitForSingleObject(action->doneEvent, kClientActionCommitGraceMs121);
        {
            LockGuard lk(g_clientActionMtx121);
            if (action->phase == CLIENT_ACTION_PHASE_FINISHED) {
                result = action->result;
                captureOutputsLocked();
                cleanupNow = true;
            } else {
                action->workerDetached = true;
                if (executedTickOut) *executedTickOut = action->executedTick;
                if (lookBaselineOut) *lookBaselineOut = action->lookBaseline;
                if (rejectReasonOut) *rejectReasonOut = action->rejectReason;
                result = CLIENT_ACTION_IN_FLIGHT;
            }
        }
    }
    if (cleanupNow) DestroyClientAction121(env, action);
    return result;
}

ClientActionResult121 SubmitClientAction121(
        JNIEnv* env,
        const ClientCombatActionRequest121& request,
        ClientCombatOutcome121* outcome)
{
    if (outcome) {
        outcome->result = CLIENT_ACTION_WAIT;
        outcome->executedTick = -1;
        outcome->rejectReason = CLIENT_ACTION_REJECT_NONE;
    }
    if (!env) return CLIENT_ACTION_WAIT;
    if (request.kind != CLIENT_ACTION_USE_BLOCK && request.kind != CLIENT_ACTION_ATTACK)
        return CLIENT_ACTION_REJECTED;
    if (!request.player || !request.mode || !request.target || !request.method)
        return CLIENT_ACTION_REJECTED;
    if (request.kind == CLIENT_ACTION_USE_BLOCK && !request.hand)
        return CLIENT_ACTION_REJECTED;
    if (request.expectedSlot >= 0 &&
        (!request.inventory || (!request.getSelectedSlot && !request.selectedSlotField)))
        return CLIENT_ACTION_REJECTED;
    const bool needItem = request.expectedItem || request.forbiddenItem ||
        request.requireNonEmpty;
    if (needItem && (!request.inventoryStack || !request.stackItem))
        return CLIENT_ACTION_REJECTED;
    if (request.requireNonEmpty && !request.stackEmpty)
        return CLIENT_ACTION_REJECTED;
    if (request.expectedChargeMin >= 0 &&
        (!request.stateGetProperty || !request.chargeProperty || !request.propertyIntValue))
        return CLIENT_ACTION_REJECTED;

    ClientAction121* action = AllocateClientAction121();
    if (!action) return CLIENT_ACTION_WAIT;
    action->kind = request.kind;
    action->method = request.method;
    action->modeField = request.modeField;
    action->getSelectedSlot = request.getSelectedSlot;
    action->selectedSlotField = request.selectedSlotField;
    action->usingItem = request.usingItem;
    action->targetAlive = request.targetAlive;
    action->expectedSlot = request.expectedSlot;
    action->expectedTick = request.expectedTick;
    action->swing = request.swing;
    action->swingRequested = request.swingRequested;
    action->swingAttack = (request.kind == CLIENT_ACTION_ATTACK);
    action->inventoryStack = request.inventoryStack;
    action->stackItem = request.stackItem;
    action->stackEmpty = request.stackEmpty;
    action->requireNonEmpty = request.requireNonEmpty;
    action->worldBlockState = request.worldBlockState;
    action->stateIsAir = request.stateIsAir;
    action->stateGetBlock = request.stateGetBlock;
    action->stateIsReplaceable = request.stateIsReplaceable;
    action->hitGetBlockPos = request.hitGetBlockPos;
    action->hitGetDirection = request.hitGetDirection;
    action->posEquals = request.posEquals;
    action->posCtor = request.posCtor;
    action->blockX = request.blockX;
    action->blockY = request.blockY;
    action->blockZ = request.blockZ;
    action->cellX = request.cellX;
    action->cellY = request.cellY;
    action->cellZ = request.cellZ;
    action->validateCellAir = request.validateCellAir;
    action->allowReplaceableCell = request.allowReplaceableCell;
    action->reach = request.reach;
    action->aimX = request.aimX;
    action->aimY = request.aimY;
    action->aimZ = request.aimZ;
    action->checkVisibleLook = request.checkVisibleLook;
    action->requireAimAligned = request.requireAimAligned;
    action->lookYaw = request.lookYaw;
    action->lookPitch = request.lookPitch;
    action->lookTolerance = request.lookTolerance;
    action->entityX = request.entityX;
    action->entityY = request.entityY;
    action->entityZ = request.entityZ;
    action->eyeY = request.eyeY;
    action->targetBoundingBox = request.targetBoundingBox;
    action->boxMinX = request.boxMinX;
    action->boxMinY = request.boxMinY;
    action->boxMinZ = request.boxMinZ;
    action->boxMaxX = request.boxMaxX;
    action->boxMaxY = request.boxMaxY;
    action->boxMaxZ = request.boxMaxZ;
    action->stateGetProperty = request.stateGetProperty;
    action->propertyIntValue = request.propertyIntValue;
    action->expectedChargeMin = request.expectedChargeMin;
    action->expectedChargeMax = request.expectedChargeMax;
    action->doneEvent = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    if (!action->doneEvent) {
        DestroyClientAction121(env, action);
        return CLIENT_ACTION_WAIT;
    }
    action->player = env->NewGlobalRef(request.player);
    action->mode = env->NewGlobalRef(request.mode);
    action->hand = request.hand ? env->NewGlobalRef(request.hand) : nullptr;
    action->target = env->NewGlobalRef(request.target);
    action->inventory = request.inventory ? env->NewGlobalRef(request.inventory) : nullptr;
    action->expectedItem = request.expectedItem
        ? env->NewGlobalRef(request.expectedItem) : nullptr;
    action->forbiddenItem = request.forbiddenItem
        ? env->NewGlobalRef(request.forbiddenItem) : nullptr;
    action->world = request.world ? env->NewGlobalRef(request.world) : nullptr;
    action->otherEntities = request.otherEntities;
    action->placementVolume = request.placementVolume
        ? env->NewGlobalRef(request.placementVolume) : nullptr;
    action->expectedFace = request.expectedFace
        ? env->NewGlobalRef(request.expectedFace) : nullptr;
    action->hasFaceNormal = request.hasFaceNormal;
    action->faceNormalX = request.faceNormalX;
    action->faceNormalY = request.faceNormalY;
    action->faceNormalZ = request.faceNormalZ;
    action->expectedBlock = request.expectedBlock
        ? env->NewGlobalRef(request.expectedBlock) : nullptr;
    action->posClass = request.posClass
        ? static_cast<jclass>(env->NewGlobalRef(request.posClass)) : nullptr;
    action->chargeProperty = request.chargeProperty
        ? env->NewGlobalRef(request.chargeProperty) : nullptr;
    bool refsOk = action->player && action->mode && action->target &&
        (request.kind == CLIENT_ACTION_ATTACK || action->hand != nullptr) &&
        (!request.inventory || action->inventory != nullptr) &&
        (!request.expectedItem || action->expectedItem != nullptr) &&
        (!request.forbiddenItem || action->forbiddenItem != nullptr) &&
        (!request.world || action->world != nullptr) &&
        (!request.placementVolume || (action->placementVolume && action->otherEntities)) &&
        (!request.expectedFace || action->expectedFace != nullptr) &&
        (!request.expectedBlock || action->expectedBlock != nullptr) &&
        (!request.posClass || action->posClass != nullptr) &&
        (!request.chargeProperty || action->chargeProperty != nullptr);
    if (env->ExceptionCheck()) {
        env->ExceptionClear();
        refsOk = false;
    }
    if (!refsOk) {
        DestroyClientAction121(env, action);
        return CLIENT_ACTION_WAIT;
    }
    long long executedTick = -1;
    int rejectReason = CLIENT_ACTION_REJECT_NONE;
    const ClientActionResult121 result =
        DispatchClientAction121(env, action, nullptr, nullptr, &executedTick, nullptr,
            &rejectReason);
    if (outcome) {
        outcome->result = result;
        outcome->executedTick = executedTick;
        outcome->rejectReason = rejectReason;
    }
    return result;
}

// Compatibility wrapper preserving the original 17-argument contract.
ClientActionResult121 SubmitClientAction121(
        JNIEnv* env,
        ClientActionKind121 kind,
        jobject player,
        jobject mode,
        jobject hand,
        jobject target,
        jmethodID method,
        jfieldID modeField,
        jobject inventory,
        jmethodID getSelectedSlot,
        jfieldID selectedSlotField,
        int expectedSlot,
        jmethodID usingItem,
        jmethodID targetAlive,
        long long expectedTick,
        const MainHandSwing121& swing,
        bool swingRequested)
{
    ClientCombatActionRequest121 request;
    request.kind = kind;
    request.player = player;
    request.mode = mode;
    request.hand = hand;
    request.target = target;
    request.method = method;
    request.modeField = modeField;
    request.inventory = inventory;
    request.getSelectedSlot = getSelectedSlot;
    request.selectedSlotField = selectedSlotField;
    request.expectedSlot = expectedSlot;
    request.usingItem = usingItem;
    request.targetAlive = targetAlive;
    request.expectedTick = expectedTick;
    request.swing = swing;
    request.swingRequested = swingRequested;
    return SubmitClientAction121(env, request, nullptr);
}

ClientActionResult121 SubmitClientSlotAction121(
        JNIEnv* env,
        const ClientSlotAction121& request,
        ClientCombatOutcome121* outcome)
{
    if (outcome) {
        outcome->result = CLIENT_ACTION_WAIT;
        outcome->executedTick = -1;
        outcome->rejectReason = CLIENT_ACTION_REJECT_NONE;
    }
    if (!env) return CLIENT_ACTION_WAIT;
    if (!request.player || !request.inventory || (!request.setSelectedSlot && !request.selectedSlotField) ||
        request.wantedSlot < 0 || request.wantedSlot >= 9)
        return CLIENT_ACTION_REJECTED;
    if (request.expectedCurrentSlot >= 0 &&
        (!request.getSelectedSlot && !request.selectedSlotField))
        return CLIENT_ACTION_REJECTED;
    if (request.modeField && !request.mode) return CLIENT_ACTION_REJECTED;

    ClientAction121* action = AllocateClientAction121();
    if (!action) return CLIENT_ACTION_WAIT;
    action->kind = CLIENT_ACTION_SELECT_SLOT;
    action->modeField = request.modeField;
    action->setSelectedSlot = request.setSelectedSlot;
    action->getSelectedSlot = request.getSelectedSlot;
    action->selectedSlotField = request.selectedSlotField;
    action->usingItem = request.usingItem;
    action->expectedSlot = request.expectedCurrentSlot;
    action->wantedSlot = request.wantedSlot;
    action->expectedTick = request.expectedTick;
    action->selectAllowWhenPaused = request.allowWhenPaused;
    action->doneEvent = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    if (!action->doneEvent) {
        DestroyClientAction121(env, action);
        return CLIENT_ACTION_WAIT;
    }
    action->player = env->NewGlobalRef(request.player);
    action->mode = request.mode ? env->NewGlobalRef(request.mode) : nullptr;
    action->inventory = env->NewGlobalRef(request.inventory);
    bool refsOk = action->player && action->inventory &&
        (!request.mode || action->mode != nullptr);
    if (env->ExceptionCheck()) {
        env->ExceptionClear();
        refsOk = false;
    }
    if (!refsOk) {
        DestroyClientAction121(env, action);
        return CLIENT_ACTION_WAIT;
    }
    long long executedTick = -1;
    const ClientActionResult121 result =
        DispatchClientAction121(env, action, nullptr, nullptr, &executedTick);
    if (outcome) {
        outcome->result = result;
        outcome->executedTick = executedTick;
    }
    return result;
}

static bool SubmitClientLook121(
        JNIEnv* env, jobject player, jmethodID usingItem, long long expectedTick,
        bool writeVisible, bool requestLook, bool publishSilent, bool queueOnly,
        bool nearCamera, bool clearSilent, bool allowWhenPaused,
        float yaw, float pitch, float body,
        jmethodID setYaw, jmethodID setPitch, jmethodID setBody,
        jmethodID getYaw, jfieldID lastSentYaw, long long* baselineOut,
        ClientActionResult121* resultOut)
{
    if (baselineOut) *baselineOut = -1;
    if (resultOut) *resultOut = CLIENT_ACTION_WAIT;
    if (!env || !player) {
        if (resultOut) *resultOut = CLIENT_ACTION_REJECTED;
        return false;
    }
    if (!writeVisible && !requestLook && !publishSilent && !clearSilent) {
        if (resultOut) *resultOut = CLIENT_ACTION_REJECTED;
        return false;
    }
    if (writeVisible && (!setYaw || !setPitch || !setBody)) {
        if (resultOut) *resultOut = CLIENT_ACTION_REJECTED;
        return false;
    }
    if (requestLook && !lastSentYaw) {
        if (resultOut) *resultOut = CLIENT_ACTION_REJECTED;
        return false;
    }

    ClientAction121* action = AllocateClientAction121();
    if (!action) {
        if (resultOut) *resultOut = CLIENT_ACTION_REJECTED;
        return false;
    }
    action->kind = CLIENT_ACTION_APPLY_LOOK;
    action->usingItem = usingItem;
    action->expectedTick = expectedTick;
    action->allowWhenPaused = allowWhenPaused;
    action->lookWriteVisible = writeVisible;
    action->lookRequest = requestLook;
    action->lookPublishSilent = publishSilent;
    action->lookQueueOnly = queueOnly;
    action->lookNearCamera = nearCamera;
    action->lookClearSilent = clearSilent;
    {
        LockGuard lk(g_lookPublishMtx121);
        action->lookPublishEpoch = g_lookPublishEpoch121;
    }
    action->setYaw = setYaw;
    action->setPitch = setPitch;
    action->setBody = setBody;
    action->lookGetYaw = getYaw;
    action->lastSentYaw = lastSentYaw;
    action->lookYawF = yaw;
    action->lookPitchF = pitch;
    action->lookBodyF = body;
    action->doneEvent = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    if (!action->doneEvent) {
        DestroyClientAction121(env, action);
        if (resultOut) *resultOut = CLIENT_ACTION_REJECTED;
        return false;
    }
    action->player = env->NewGlobalRef(player);
    if (!action->player || env->ExceptionCheck()) {
        if (env->ExceptionCheck()) env->ExceptionClear();
        DestroyClientAction121(env, action);
        if (resultOut) *resultOut = CLIENT_ACTION_REJECTED;
        return false;
    }
    long long baseline = -1;
    const ClientActionResult121 result =
        DispatchClientAction121(env, action, nullptr, nullptr, nullptr, &baseline);
    if (baselineOut) *baselineOut = baseline;
    if (resultOut) *resultOut = result;
    // IN_FLIGHT means the client handler committed to the look mutation already;
    // treat it as success so callers do not roll back or re-release a live write.
    return result == CLIENT_ACTION_ACCEPTED || result == CLIENT_ACTION_IN_FLIGHT;
}

ClientActionResult121 SubmitClientAction121(
        JNIEnv* env,
        const ClientInventoryAction121& request,
        ClientInventoryOutcome121* outcome)
{
    if (outcome) {
        outcome->screen = nullptr;
        outcome->screenReused = false;
        outcome->executedTick = -1;
    }
    if (!env) return CLIENT_ACTION_WAIT;
    if (!request.player || !request.mode || !request.modeField) {
        return CLIENT_ACTION_REJECTED;
    }
    switch (request.kind) {
    case CLIENT_ACTION_OPEN_INVENTORY:
        if (!request.inventoryClass || !request.inventoryCtor) {
            return CLIENT_ACTION_REJECTED;
        }
        break;
    case CLIENT_ACTION_CLOSE_INVENTORY:
        if (!request.ownedScreen) return CLIENT_ACTION_REJECTED;
        break;
    case CLIENT_ACTION_CONTAINER_CLICK:
        if (!request.menu || !request.menuField || !request.syncIdField ||
            !request.handleContainerInput || !request.clickType ||
            request.containerId < 0 || request.slot < 0 || request.button < 0) {
            return CLIENT_ACTION_REJECTED;
        }
        if (request.requireInventoryScreen && !request.ownedScreen &&
            !request.inventoryClass) {
            return CLIENT_ACTION_REJECTED;
        }
        break;
    default:
        return CLIENT_ACTION_REJECTED;
    }

    ClientAction121* action = AllocateClientAction121();
    if (!action) return CLIENT_ACTION_WAIT;
    action->kind = request.kind;
    action->method = request.handleContainerInput;
    action->modeField = request.modeField;
    action->inventoryCtor = request.inventoryCtor;
    action->menuField = request.menuField;
    action->syncIdField = request.syncIdField;
    action->containerId = request.containerId;
    action->slot = request.slot;
    action->button = request.button;
    action->requireInventoryScreen = request.requireInventoryScreen;
    action->requireAnyScreenOpen = request.requireAnyScreenOpen;
    action->replaceOffhand = request.replaceOffhand;
    action->expectedTick = request.expectedTick;
    action->allowDuringTransition = request.allowDuringTransition;
    action->doneEvent = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    if (!action->doneEvent) {
        DestroyClientAction121(env, action);
        return CLIENT_ACTION_WAIT;
    }
    action->player = env->NewGlobalRef(request.player);
    action->mode = env->NewGlobalRef(request.mode);
    action->inventoryClass = request.inventoryClass
        ? static_cast<jclass>(env->NewGlobalRef(request.inventoryClass)) : nullptr;
    action->containerMenu = request.menu ? env->NewGlobalRef(request.menu) : nullptr;
    action->clickType = request.clickType ? env->NewGlobalRef(request.clickType) : nullptr;
    action->ownedScreen = request.ownedScreen ? env->NewGlobalRef(request.ownedScreen) : nullptr;
    action->expectedItem = request.offhandSource ? env->NewGlobalRef(request.offhandSource) : nullptr;
    bool refsOk = action->player && action->mode && (!request.offhandSource || action->expectedItem);
    if (request.kind == CLIENT_ACTION_OPEN_INVENTORY || request.inventoryClass) {
        refsOk = refsOk && action->inventoryClass != nullptr;
    }
    if (request.ownedScreen) refsOk = refsOk && action->ownedScreen != nullptr;
    if (request.kind == CLIENT_ACTION_CLOSE_INVENTORY) {
        refsOk = refsOk && action->ownedScreen != nullptr;
    }
    if (request.kind == CLIENT_ACTION_CONTAINER_CLICK) {
        refsOk = refsOk && action->containerMenu != nullptr && action->clickType != nullptr;
    }
    if (env->ExceptionCheck()) {
        env->ExceptionClear();
        refsOk = false;
    }
    if (!refsOk) {
        DestroyClientAction121(env, action);
        return CLIENT_ACTION_WAIT;
    }

    jobject screen = nullptr;
    bool reused = false;
    long long executedTick = -1;
    const ClientActionResult121 result =
        DispatchClientAction121(env, action, &screen, &reused, &executedTick);
    if (outcome) {
        outcome->screen = screen;
        outcome->screenReused = reused;
        outcome->executedTick = executedTick;
    } else if (screen) {
        env->DeleteGlobalRef(screen);
    }
    return result;
}


} // namespace game
} // namespace lc
