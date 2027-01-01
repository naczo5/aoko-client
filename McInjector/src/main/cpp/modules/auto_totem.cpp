// modules/auto_totem.cpp
// Modern-only AutoTotem implementation (1.21 / 26.x container JNI).

#include "auto_totem.h"

#include "../auto_totem_core.h"
#include "../game/mc_121_combat.h"
#include "../game/mc_121_container.h"
#include "../game/mc_121_runtime.h"
#include "../jni_core/local_frame.h"
#include "../jni_core/lookup.h"
#include "../jni_core/session_helper_bridge.h"
#include "anchor_aura.h"
#include "auto_crystal.h"

#include <algorithm>
#include <cmath>
#include <string>

namespace lc {
namespace game {

using Config = ModernConfig;

namespace {

bool g_autoTotemMethodsResolved = false;
bool g_loggedAutoTotemResolved = false;
jmethodID g_handleContainerInput_121 = nullptr; // MultiPlayerGameMode.handleContainerInput
jmethodID g_getInventory_121 = nullptr;         // Player.getInventory()
jmethodID g_inventoryGetItem_121 = nullptr;     // Inventory.getItem(int)
jmethodID g_inventoryGetContainerSize_121 = nullptr; // Inventory.getContainerSize()
// Note: g_getHealth_121 and g_getAbsorptionAmount_121 stay in bridge_261.cpp.
jmethodID g_getOffhandItem_121 = nullptr;       // Player.getOffhandItem()
jmethodID g_isFallFlying_121 = nullptr;         // Player.isFallFlying()
jfieldID  g_autoTotemSourceField_121 = nullptr; // item singleton latched at BeginTotemTx
jfieldID  g_totemOfUndyingField_121 = nullptr;  // Items.TOTEM_OF_UNDYING
jfieldID  g_autoTotemSyncIdField_121 = nullptr; // AbstractContainerMenu.syncId
jfieldID  g_autoTotemMenuField_121 = nullptr;   // Player.containerMenu
jmethodID g_isEmptyMethod_121 = nullptr;        // ItemStack.isEmpty()
jobject   g_autoTotemSwapClick_121 = nullptr;   // ContainerInput.SWAP
int       g_autoTotemTicks = 0;
bool      g_loggedAutoTotemResolveFail_121 = false;
int       g_totemPollTick121 = -1;
int       g_totemActionTick121 = -1;
float     g_autoTotemPrevHealth = 20.0f; // For totem-pop / damage detection
int       g_autoTotemBehaviorModePrev = -1; // last mode the tick acted in
DWORD     g_autoTotemNextResolveMs_121 = 0;   // EnsureAutoTotemJni retry gate
autototem::TotemTx g_autoTotemTx;               // the mode transaction
// The exact InventoryScreen object this module opened. A player-opened or
// replaced screen is never closed, even when its class name matches.
jobject   g_autoTotemOwnedScreen = nullptr;
unsigned  g_autoTotemRngState_121 = 0;        // seeded once per session
// AutoTotem v2 state. None of it is touched while every v2 setting is at its
// default: `v2Engaged` in `UpdateAutoTotem` is the only entry point.
jfieldID  g_goldenAppleItemField_121 = nullptr;   // Items.GOLDEN_APPLE
jfieldID  g_enchantedAppleItemField_121 = nullptr;// Items.ENCHANTED_GOLDEN_APPLE
jfieldID  g_shieldItemField_121 = nullptr;        // Items.SHIELD
autototem::DamageWindow g_autoTotemDamageWindow;
autototem::TotemRefillTracker g_autoTotemRefill;
float     g_autoTotemPrevEffective = 0.0f;   // effective health of the last v2 sample
bool      g_autoTotemPrevEffectiveValid = false;
bool      g_autoTotemResyncNextSample = false; // a tick was skipped: no delta across it
bool      g_autoTotemSampledThisTick = false;  // set by the v2 pre-pass
bool      g_loggedAutoTotemV2Resolve = false;
bool      g_loggedAutoTotemScreenResolve = false;
bool      g_loggedAutoTotemScreenOpenFail = false;
bool      g_loggedAutoTotemInputMissing = false;
jmethodID g_autoTotemInventoryCtor_121 = nullptr;   // InventoryScreen(Player)
jclass    g_autoTotemInventoryClass_121 = nullptr;  // net.minecraft...InventoryScreen
DWORD     g_lastAutoTotemRefillLogMs = 0;

struct AutoTotemFallMappings121 {
    jfieldID distance = nullptr;
    jfieldID mayFly = nullptr;
    jmethodID calculateDamage = nullptr;
    jmethodID abilities = nullptr;
    bool distanceIsDouble = false;
    bool damageUsesDouble = false;
    bool tried = false;
};
AutoTotemFallMappings121 g_autoTotemFall121;

} // namespace

// ===================== AUTOTOTEM JNI RESOLUTION =====================
static jclass LoadAutoTotemClass(JNIEnv* env, const char* const* names) {
    if (!env || !g_gameClassLoader) return nullptr;
    for (int i = 0; names[i]; ++i) {
        jclass cls = LoadClassWithLoader(env, g_gameClassLoader, names[i]);
        if (env->ExceptionCheck()) { env->ExceptionClear(); cls = nullptr; }
        if (cls) return cls;
    }
    return nullptr;
}

static jclass AutoTotemPlayerClassLocal(JNIEnv* env, bool* ownedOut) {
    if (ownedOut) *ownedOut = false;
    if (!env) return nullptr;
    if (g_playerEntityClass_121) return g_playerEntityClass_121;
    if (g_mcInstance && g_playerField_121) {
        jobject player = env->GetObjectField(g_mcInstance, g_playerField_121);
        if (env->ExceptionCheck()) { env->ExceptionClear(); player = nullptr; }
        if (player) {
            jclass cls = env->GetObjectClass(player);
            if (env->ExceptionCheck()) { env->ExceptionClear(); cls = nullptr; }
            env->DeleteLocalRef(player);
            if (cls) {
                if (ownedOut) *ownedOut = true;
                return cls;
            }
        }
    }
    const char* names[] = {
        "net.minecraft.world.entity.player.Player",
        "net.minecraft.client.player.LocalPlayer",
        "net.minecraft.entity.player.PlayerEntity",
        "net.minecraft.class_1657",
        nullptr
    };
    jclass cls = LoadAutoTotemClass(env, names);
    if (cls && ownedOut) *ownedOut = true;
    return cls;
}

static void ResolveContainerClickMethod121(JNIEnv* env, jclass modeCls) {
    lc::EnsureMethodIDAnySig(env, modeCls, &g_handleContainerInput_121,
        {"method_2906", "clickSlot", "handleInventoryMouseClick", "handleContainerInput",
         "handleContainerClick", "handleInventoryInteraction", "handleClick", "handleSlotClick"},
        {"(IIILnet/minecraft/class_1713;Lnet/minecraft/class_1657;)V",
         "(IIILnet/minecraft/world/inventory/ClickType;Lnet/minecraft/world/entity/player/Player;)V",
         "(IIILnet/minecraft/world/inventory/ContainerInput;Lnet/minecraft/world/entity/player/Player;)V",
         "(IIILnet/minecraft/world/inventory/ClickAction;Lnet/minecraft/world/entity/player/Player;)V",
         "(IIILnet/minecraft/class_1713;Lnet/minecraft/class_1309;)V"});
}

static void ResolveAutoTotemContainerInput(JNIEnv* env) {
    if (g_handleContainerInput_121 || !env || !g_mcInstance) return;
    jclass mcCls = env->GetObjectClass(g_mcInstance);
    if (mcCls && !env->ExceptionCheck()) {
        jfieldID gmFid = nullptr;
        lc::EnsureFieldIDAnySig(env, mcCls, &gmFid, {"field_1761", "gameMode", "f_91078_"},
            {"Lnet/minecraft/class_636;", "Lnet/minecraft/client/multiplayer/MultiPlayerGameMode;"});
        if (gmFid) {
            jobject gameModeObj = env->GetObjectField(g_mcInstance, gmFid);
            if (env->ExceptionCheck()) { env->ExceptionClear(); gameModeObj = nullptr; }
            if (gameModeObj) {
                jclass modeCls = env->GetObjectClass(gameModeObj);
                if (env->ExceptionCheck()) { env->ExceptionClear(); modeCls = nullptr; }
                if (modeCls) {
                    ResolveContainerClickMethod121(env, modeCls);
                    env->DeleteLocalRef(modeCls);
                }
                env->DeleteLocalRef(gameModeObj);
            }
        }
        env->DeleteLocalRef(mcCls);
    } else if (env->ExceptionCheck()) {
        env->ExceptionClear();
    }

    if (!g_handleContainerInput_121) {
        const char* modeNames[] = {
            "net.minecraft.client.multiplayer.MultiPlayerGameMode",
            "net.minecraft.client.SingleplayerGameMode",
            "net.minecraft.class_636",
            nullptr
        };
        jclass modeCls = LoadAutoTotemClass(env, modeNames);
        if (modeCls) {
            ResolveContainerClickMethod121(env, modeCls);
            env->DeleteLocalRef(modeCls);
        }
    }
}

static jobject ResolveAutoTotemClickConstant(JNIEnv* env, jclass cls, const char* name) {
    if (!env || !cls || !name) return nullptr;
    const char* yarn = std::string(name) == "SWAP" ? "field_7791" :
        std::string(name) == "QUICK_MOVE" ? "field_7794" : "field_7790";
    jfieldID fid = nullptr;
    lc::EnsureStaticFieldIDAnySig(env, cls, &fid, {yarn, name},
        {"Lnet/minecraft/class_1713;", "Lnet/minecraft/world/inventory/ContainerInput;",
         "Lnet/minecraft/world/inventory/ClickType;", "Lnet/minecraft/world/inventory/ClickAction;"});
    if (!fid) return nullptr;
    jobject value = env->GetStaticObjectField(cls, fid);
    if (env->ExceptionCheck() || !value) { env->ExceptionClear(); return nullptr; }
    jobject global = env->NewGlobalRef(value);
    env->DeleteLocalRef(value);
    if (env->ExceptionCheck()) { env->ExceptionClear(); return nullptr; }
    return global;
}

static void EnsureAutoTotemJni(JNIEnv* env) {
    if (!env || g_autoTotemMethodsResolved) return;

    // Retry gate: one attempt per second while any required mapping is missing.
    const DWORD nowMs = GetTickCount();
    if (nowMs < g_autoTotemNextResolveMs_121) return;
    g_autoTotemNextResolveMs_121 = nowMs + 1000;
    if (!g_mcInstance) return;

    ResolveAutoTotemContainerInput(env);

    bool playerOwned = false;
    jclass playerCls = AutoTotemPlayerClassLocal(env, &playerOwned);

    if (!g_getInventory_121 && playerCls) {
        lc::EnsureMethodIDAnySig(env, playerCls, &g_getInventory_121,
            {"getInventory", "method_31548"},
            {"()Lnet/minecraft/world/entity/player/Inventory;",
             "()Lnet/minecraft/class_1661;"});
    }

    if (!g_inventoryGetItem_121 || !g_inventoryGetContainerSize_121) {
        const char* invNames[] = {
            "net.minecraft.class_1661",
            "net.minecraft.world.entity.player.Inventory",
            "net.minecraft.world.entity.inventory.Inventory",
            nullptr
        };
        jclass invCls = LoadAutoTotemClass(env, invNames);
        if (invCls) {
            lc::EnsureMethodIDAnySig(env, invCls, &g_inventoryGetItem_121,
                {"getItem", "method_5438"},
                {"(I)Lnet/minecraft/world/item/ItemStack;", "(I)Lnet/minecraft/class_1799;"});
            lc::EnsureMethodID(env, invCls, &g_inventoryGetContainerSize_121,
                {"getContainerSize", "method_5439"}, "()I");
            env->DeleteLocalRef(invCls);
        }
    }

    // Resolve ItemStack.getItem() through the shared container adapter.
    EnsureItemStackGetItem121(env, g_gameClassLoader);

    // Resolve Items.TOTEM_OF_UNDYING (Items class shared with Refill).
    if (!g_totemOfUndyingField_121) {
        EnsureItemsClass121(env, g_gameClassLoader);
        if (g_itemsClass_121) {
            lc::EnsureStaticFieldIDAnySig(env, g_itemsClass_121, &g_totemOfUndyingField_121,
                {"field_8288", "TOTEM_OF_UNDYING", "f_42747_"},
                {"Lnet/minecraft/world/item/Item;", "Lnet/minecraft/class_1792;"});
        }
    }

    // AutoTotem v2 smart-offhand items.
    if (g_itemsClass_121 && (!g_goldenAppleItemField_121 || !g_enchantedAppleItemField_121 ||
                             !g_shieldItemField_121)) {
        lc::EnsureStaticFieldIDAnySig(env, g_itemsClass_121, &g_goldenAppleItemField_121,
            {"GOLDEN_APPLE", "f_42436_", "field_8463"},
            {"Lnet/minecraft/world/item/Item;", "Lnet/minecraft/class_1792;"});
        lc::EnsureStaticFieldIDAnySig(env, g_itemsClass_121, &g_enchantedAppleItemField_121,
            {"ENCHANTED_GOLDEN_APPLE", "f_42437_", "field_8367"},
            {"Lnet/minecraft/world/item/Item;", "Lnet/minecraft/class_1792;"});
        lc::EnsureStaticFieldIDAnySig(env, g_itemsClass_121, &g_shieldItemField_121,
            {"SHIELD", "f_42740_", "field_8255"},
            {"Lnet/minecraft/world/item/Item;", "Lnet/minecraft/class_1792;"});
        if (!g_loggedAutoTotemV2Resolve) {
            g_loggedAutoTotemV2Resolve = true;
            Log(std::string("AutoTotem v2: GOLDEN_APPLE=") + (g_goldenAppleItemField_121 ? "1" : "0") +
                " ENCHANTED_GOLDEN_APPLE=" + (g_enchantedAppleItemField_121 ? "1" : "0") +
                " SHIELD=" + (g_shieldItemField_121 ? "1" : "0"));
        }
    }

    // Resolve LivingEntity health methods (shared globals in bridge_261.cpp).
    if (!g_getHealth_121 || !g_getAbsorptionAmount_121) {
        const char* leNames[] = {
            "net.minecraft.class_1309",
            "net.minecraft.world.entity.LivingEntity",
            nullptr
        };
        jclass leCls = LoadAutoTotemClass(env, leNames);
        if (leCls) {
            lc::EnsureMethodIDAnySig(env, leCls, &g_getHealth_121,
                {"getHealth", "method_6032"}, {"()F"});
            lc::EnsureMethodIDAnySig(env, leCls, &g_getAbsorptionAmount_121,
                {"getAbsorptionAmount", "method_6067"}, {"()F"});
            env->DeleteLocalRef(leCls);
        }
    }

    // Resolve Player offhand and gliding methods.
    if ((!g_getOffhandItem_121 || !g_isFallFlying_121) && playerCls) {
        lc::EnsureMethodIDAnySig(env, playerCls, &g_getOffhandItem_121,
            {"getOffhandItem", "method_6079"},
            {"()Lnet/minecraft/world/item/ItemStack;", "()Lnet/minecraft/class_1799;"});
        lc::EnsureMethodIDAnySig(env, playerCls, &g_isFallFlying_121,
            {"isFallFlying", "isGliding", "method_6128"}, {"()Z"});
    }

    // Resolve Player.containerMenu so the hot path never does GetFieldID.
    if (!g_autoTotemMenuField_121 && playerCls) {
        lc::EnsureFieldIDAnySig(env, playerCls, &g_autoTotemMenuField_121,
            {"containerMenu", "field_7512", "f_36095_"},
            {"Lnet/minecraft/world/inventory/AbstractContainerMenu;",
             "Lnet/minecraft/class_1703;"});
    }

    if (playerCls && playerOwned) env->DeleteLocalRef(playerCls);

    // Cached game-mode field used by every action. getConnection is only an
    // optional liveness check elsewhere and is not required to resolve here.
    if (!g_gameModeFieldCached_121) {
        jclass mcCls = env->GetObjectClass(g_mcInstance);
        if (mcCls && !env->ExceptionCheck()) {
            lc::EnsureFieldIDAnySig(env, mcCls, &g_gameModeFieldCached_121,
                {"gameMode", "field_1761", "f_91078_"},
                {"Lnet/minecraft/client/multiplayer/MultiPlayerGameMode;",
                 "Lnet/minecraft/class_636;"});
            env->DeleteLocalRef(mcCls);
        } else if (env->ExceptionCheck()) {
            env->ExceptionClear();
        }
    }

    // AbstractContainerMenu.syncId (Mojmap containerId, Yarn field_7763).
    if (!g_autoTotemSyncIdField_121) {
        const char* menuNames[] = {
            "net.minecraft.world.inventory.AbstractContainerMenu",
            "net.minecraft.class_1703",
            nullptr
        };
        jclass menuCls = LoadAutoTotemClass(env, menuNames);
        if (menuCls) {
            lc::EnsureFieldIDAnySig(env, menuCls, &g_autoTotemSyncIdField_121,
                {"syncId", "containerId", "field_7763", "f_38840_"}, {"I"});
            env->DeleteLocalRef(menuCls);
        }
    }

    // ContainerInput.SWAP cached once; PICKUP is no longer used by the SWAP path.
    if (!g_autoTotemSwapClick_121) {
        const char* clickNames[] = {
            "net.minecraft.class_1713",
            "net.minecraft.world.inventory.ContainerInput",
            "net.minecraft.world.inventory.ClickType",
            "net.minecraft.world.inventory.ClickAction",
            nullptr
        };
        jclass clickCls = LoadAutoTotemClass(env, clickNames);
        if (clickCls) {
            g_autoTotemSwapClick_121 = ResolveAutoTotemClickConstant(env, clickCls, "SWAP");
            env->DeleteLocalRef(clickCls);
        }
    }

    // Optional offhand classification guard.
    if (!g_isEmptyMethod_121) {
        const char* stackNames[] = {
            "net.minecraft.world.item.ItemStack",
            "net.minecraft.class_1799",
            nullptr
        };
        jclass stkCls = LoadAutoTotemClass(env, stackNames);
        if (stkCls) {
            lc::EnsureMethodIDAnySig(env, stkCls, &g_isEmptyMethod_121,
                {"isEmpty", "method_7960", "m_41619_"}, {"()Z"});
            env->DeleteLocalRef(stkCls);
        }
    }

    // Only Legit needs screen setters. Both paths validate the live screen
    // on the client thread before committing the swap.
    g_autoTotemMethodsResolved = (
        g_handleContainerInput_121 != nullptr &&
        g_getInventory_121 != nullptr &&
        g_inventoryGetItem_121 != nullptr &&
        g_inventoryGetContainerSize_121 != nullptr &&
        g_itemStackGetItem_121 != nullptr &&
        g_totemOfUndyingField_121 != nullptr &&
        g_getHealth_121 != nullptr &&
        g_getAbsorptionAmount_121 != nullptr &&
        g_getOffhandItem_121 != nullptr &&
        g_autoTotemMenuField_121 != nullptr &&
        g_autoTotemSyncIdField_121 != nullptr &&
        g_autoTotemSwapClick_121 != nullptr &&
        g_gameModeFieldCached_121 != nullptr
    );

    if (g_autoTotemMethodsResolved) {
        if (!g_loggedAutoTotemResolved) {
            g_loggedAutoTotemResolved = true;
            Log("AutoTotem: mappings ready");
        }
    } else if (!g_loggedAutoTotemResolveFail_121) {
        g_loggedAutoTotemResolveFail_121 = true;
        Log(std::string("AutoTotem: mappings unresolved [container=") +
            (g_handleContainerInput_121 ? "1" : "0") +
            " inventory=" + (g_inventoryGetItem_121 ? "1" : "0") +
            " totem=" + (g_totemOfUndyingField_121 ? "1" : "0") +
            " health=" + (g_getHealth_121 && g_getAbsorptionAmount_121 ? "1" : "0") +
            " offhand=" + (g_getOffhandItem_121 ? "1" : "0") +
            " menu=" + (g_autoTotemMenuField_121 ? "1" : "0") +
            " syncId=" + (g_autoTotemSyncIdField_121 ? "1" : "0") +
            " swap=" + (g_autoTotemSwapClick_121 ? "1" : "0") + "]");
    }
}

// Convert inventory index to PlayerInventory container slot ID.
static int InventoryIndexToContainerSlotId(int index) {
    // Survival inventory slot IDs:
    // Hotbar 0-8 -> 36-44
    // Main 9-35 -> 9-35
    // Armor 36-39 -> 5-8
    // Offhand 40 -> 45
    if (index >= 0 && index <= 8) return 36 + index;
    if (index >= 9 && index <= 35) return index;
    if (index == 40) return 45;
    return -1;
}

// Records the client-thread tick the inventory action actually ran on, not the
// worker poll tick, so AutoCrystal/AnchorAura cannot act on the same actual tick
// as a SWAP/CLICK whose drain landed one tick later.
static void NoteTotemAction121(long long executedTick) {
    if (executedTick >= 0) g_totemActionTick121 = static_cast<int>(executedTick);
    NoteCombatExplosiveAction121();
}

// The inventory screen class and its constructor, resolved once. Both mappings
// spell the class `InventoryScreen`; only the package and the player type differ.
static bool EnsureAutoTotemScreenResolved(JNIEnv* env) {
    if (g_autoTotemInventoryClass_121 && g_autoTotemInventoryCtor_121) return true;
    if (!env) return false;
    if (!g_autoTotemInventoryClass_121) {
        const char* names[] = {
            "net.minecraft.class_490",
            "net.minecraft.client.gui.screens.inventory.InventoryScreen",
            "net.minecraft.client.gui.screen.ingame.InventoryScreen",
            nullptr
        };
        jclass local = LoadAutoTotemClass(env, names);
        if (local) {
            g_autoTotemInventoryClass_121 = static_cast<jclass>(env->NewGlobalRef(local));
            if (env->ExceptionCheck()) {
                env->ExceptionClear();
                g_autoTotemInventoryClass_121 = nullptr;
            }
            env->DeleteLocalRef(local);
        }
    }
    if (g_autoTotemInventoryClass_121 && !g_autoTotemInventoryCtor_121) {
        const char* sigs[] = {
            "(Lnet/minecraft/class_1657;)V",
            "(Lnet/minecraft/world/entity/player/Player;)V",
            "(Lnet/minecraft/entity/player/PlayerEntity;)V",
            "(Lnet/minecraft/world/entity/player/PlayerEntity;)V",
            nullptr
        };
        for (int i = 0; sigs[i] && !g_autoTotemInventoryCtor_121; ++i) {
            g_autoTotemInventoryCtor_121 =
                env->GetMethodID(g_autoTotemInventoryClass_121, "<init>", sigs[i]);
            if (env->ExceptionCheck()) {
                env->ExceptionClear();
                g_autoTotemInventoryCtor_121 = nullptr;
            }
        }
    }
    const bool ok = g_autoTotemInventoryClass_121 && g_autoTotemInventoryCtor_121;
    if (!g_loggedAutoTotemScreenResolve) {
        g_loggedAutoTotemScreenResolve = true;
        Log(ok ? "AutoTotem: InventoryScreen ready"
               : "AutoTotem: InventoryScreen unresolved; Legit swaps fail closed.");
    }
    return ok;
}

// ===================== CLIENT-THREAD SCREEN / CLICK HELPERS =====================

static void ClearAutoTotemOwnedScreen(JNIEnv* env) {
    if (env && g_autoTotemOwnedScreen) env->DeleteGlobalRef(g_autoTotemOwnedScreen);
    g_autoTotemOwnedScreen = nullptr;
}

static bool AutoTotemOwnedScreenStillLive121(JNIEnv* env, jobject expected) {
    if (!env || !g_mcInstance || !expected) return false;
    bool read = false;
    jobject current = GetCurrentScreenObject(env, g_mcInstance, &read);
    if (env->ExceptionCheck()) {
        env->ExceptionClear();
        if (current) env->DeleteLocalRef(current);
        return false;
    }
    bool same = false;
    if (current) {
        same = env->IsSameObject(current, expected) == JNI_TRUE;
        if (env->ExceptionCheck()) { env->ExceptionClear(); same = false; }
        env->DeleteLocalRef(current);
    }
    return same;
}

// Opens the player's own inventory on the client thread (or reuses one already
// open). Ownership is recorded only when this module created the screen.
static bool OpenAutoTotemInventory(JNIEnv* env, jobject selfObj, jobject gameModeObj,
                                   jfieldID modeField, long long* executedTickOut = nullptr) {
    if (executedTickOut) *executedTickOut = -1;
    if (!env || !selfObj || !gameModeObj || !modeField) return false;
    if (!EnsureAutoTotemScreenResolved(env)) return false;
    if (!g_autoTotemInventoryClass_121 || !g_autoTotemInventoryCtor_121) return false;

    ClientInventoryAction121 request;
    request.kind = CLIENT_ACTION_OPEN_INVENTORY;
    request.player = selfObj;
    request.mode = gameModeObj;
    request.modeField = modeField;
    request.inventoryClass = g_autoTotemInventoryClass_121;
    request.inventoryCtor = g_autoTotemInventoryCtor_121;
    request.ownedScreen = g_autoTotemOwnedScreen;
    request.expectedTick = g_totemPollTick121;

    ClientInventoryOutcome121 outcome;
    const ClientActionResult121 result = SubmitClientAction121(env, request, &outcome);
    if (result != CLIENT_ACTION_ACCEPTED) {
        if (outcome.screen) env->DeleteGlobalRef(outcome.screen);
        if (result == CLIENT_ACTION_IN_FLIGHT) {
            // The client handler committed the OPEN but detached before it
            // could hand us ownership. CompleteClientAction121 closes any
            // screen that handler created (or the handler closes it on its
            // NewGlobalRef failure), so aborting cannot orphan an inventory.
            if (!g_loggedAutoTotemScreenOpenFail) {
                g_loggedAutoTotemScreenOpenFail = true;
                Log("AutoTotem: inventory open committed in flight; aborting the swap and releasing the screen.");
            }
            return false;
        }
        if (result != CLIENT_ACTION_WAIT && !g_loggedAutoTotemScreenOpenFail) {
            g_loggedAutoTotemScreenOpenFail = true;
            Log("AutoTotem: opening the inventory failed; aborting the swap.");
        }
        return false;
    }
    if (executedTickOut) *executedTickOut = outcome.executedTick;
    if (outcome.screenReused) {
        // A player-opened InventoryScreen is reused, never owned or closed.
        if (outcome.screen) env->DeleteGlobalRef(outcome.screen);
        return true;
    }
    if (outcome.screen) {
        if (g_autoTotemOwnedScreen) env->DeleteGlobalRef(g_autoTotemOwnedScreen);
        g_autoTotemOwnedScreen = outcome.screen;
        outcome.screen = nullptr;
    }
    return g_autoTotemOwnedScreen != nullptr;
}

// Closes the module-owned screen on the client thread, and only when the live
// screen is still that exact object.
static bool CloseAutoTotemScreenIfOwned(JNIEnv* env, jobject selfObj,
                                        bool allowStaleTick = false) {
    if (!env || !g_autoTotemOwnedScreen) return false;
    jobject player = selfObj;
    bool playerLocal = false;
    if (!player) {
        if (!g_mcInstance || !g_playerField_121) return false;
        player = env->GetObjectField(g_mcInstance, g_playerField_121);
        if (env->ExceptionCheck() || !player) { env->ExceptionClear(); return false; }
        playerLocal = true;
    }
    if (!g_gameModeFieldCached_121) {
        if (playerLocal) env->DeleteLocalRef(player);
        return false;
    }
    jobject mode = env->GetObjectField(g_mcInstance, g_gameModeFieldCached_121);
    if (env->ExceptionCheck() || !mode) {
        env->ExceptionClear();
        if (mode) env->DeleteLocalRef(mode);
        if (playerLocal) env->DeleteLocalRef(player);
        return false;
    }

    ClientInventoryAction121 request;
    request.kind = CLIENT_ACTION_CLOSE_INVENTORY;
    request.player = player;
    request.mode = mode;
    request.modeField = g_gameModeFieldCached_121;
    request.ownedScreen = g_autoTotemOwnedScreen;
    request.expectedTick = allowStaleTick ? -1 : g_totemPollTick121;
    request.allowDuringTransition = true;
    ClientInventoryOutcome121 outcome;
    const ClientActionResult121 result = SubmitClientAction121(env, request, &outcome);
    env->DeleteLocalRef(mode);
    if (playerLocal) env->DeleteLocalRef(player);

    if (result == CLIENT_ACTION_ACCEPTED || result == CLIENT_ACTION_IN_FLIGHT) {
        if (outcome.executedTick >= 0) NoteTotemAction121(outcome.executedTick);
        ClearAutoTotemOwnedScreen(env);
        return true;
    }
    if (result != CLIENT_ACTION_WAIT) {
        // Rejected (screen replaced/closed) or exception: only stop owning it
        // when the exact screen is gone. An exception after a committed close
        // may have left our screen live; keep ownership for the next retry.
        if (!AutoTotemOwnedScreenStillLive121(env, g_autoTotemOwnedScreen)) {
            ClearAutoTotemOwnedScreen(env);
        }
    }
    return false;
}

// Sends one container click on the client thread. The action validates the live
// player, mode, menu/container id and screen state before calling
// MultiPlayerGameMode.handleContainerInput.
static bool SendContainerClick(JNIEnv* env, jobject selfObj, jobject gameModeObj,
                               jobject menuObj, int containerId, int slotId,
                               jobject clickType, int button,
                               bool requireInventoryScreen) {
    if (!env || !selfObj || !gameModeObj || !menuObj || slotId < 0 || containerId < 0 ||
        !clickType || !g_handleContainerInput_121 || !g_gameModeFieldCached_121 ||
        !g_autoTotemMenuField_121 || !g_autoTotemSyncIdField_121) {
        return false;
    }
    // Resolve the inventory-screen class lazily so Packet mode can still
    // recognize a player-opened inventory without requiring it when screen is null.
    if (!g_autoTotemInventoryClass_121) (void)EnsureAutoTotemScreenResolved(env);
    ClientInventoryAction121 request;
    request.kind = CLIENT_ACTION_CONTAINER_CLICK;
    request.player = selfObj;
    request.mode = gameModeObj;
    request.modeField = g_gameModeFieldCached_121;
    request.menu = menuObj;
    request.menuField = g_autoTotemMenuField_121;
    request.syncIdField = g_autoTotemSyncIdField_121;
    request.containerId = containerId;
    request.slot = slotId;
    request.button = button;
    if (!g_autoTotemSourceField_121 || !SessionHelperBridge::EnsureCombat(env, g_mcInstance))
        return false;
    request.offhandSource = env->GetStaticObjectField(g_itemsClass_121, g_autoTotemSourceField_121);
    if (env->ExceptionCheck() || !request.offhandSource) { env->ExceptionClear(); return false; }
    request.replaceOffhand = g_autoTotemTx.desiredClass == autototem::OFFHAND_TOTEM;
    request.handleContainerInput = g_handleContainerInput_121;
    request.clickType = clickType;
    request.requireInventoryScreen = requireInventoryScreen;
    request.ownedScreen = g_autoTotemOwnedScreen;
    request.inventoryClass = g_autoTotemInventoryClass_121;
    request.expectedTick = g_totemPollTick121;
    ClientInventoryOutcome121 outcome;
    const ClientActionResult121 result = SubmitClientAction121(env, request, &outcome);
    env->DeleteLocalRef(request.offhandSource);
    if (result == CLIENT_ACTION_ACCEPTED || result == CLIENT_ACTION_IN_FLIGHT) {
        if (outcome.executedTick >= 0) NoteTotemAction121(outcome.executedTick);
        return true;
    }
    return false;
}

int SubmitSlotClick121(JNIEnv* env, int windowId, int slotId, int button, int mode, bool screenOpen) {
    if (!env || !g_mcInstance || !screenOpen || windowId < 0 || slotId < 0 ||
        mode < 0 || mode > 2 || button < 0 || button > 8) {
        return 0;
    }
    if (IsAutoTotemTransactionActive121() || AutoTotemHasPendingPickup121()) return 3;
    EnsureAutoTotemJni(env);
    if (!g_handleContainerInput_121 || !g_gameModeFieldCached_121 ||
        !g_autoTotemMenuField_121 || !g_autoTotemSyncIdField_121 || !g_playerField_121) {
        return 0;
    }
    if (env->PushLocalFrame(32) < 0) {
        if (env->ExceptionCheck()) env->ExceptionClear();
        return 0;
    }
    int status = 0;
    jobject player = env->GetObjectField(g_mcInstance, g_playerField_121);
    if (env->ExceptionCheck()) { env->ExceptionClear(); player = nullptr; }
    jobject modeObj = env->GetObjectField(g_mcInstance, g_gameModeFieldCached_121);
    if (env->ExceptionCheck()) { env->ExceptionClear(); modeObj = nullptr; }
    jobject menuObj = player ? env->GetObjectField(player, g_autoTotemMenuField_121) : nullptr;
    if (env->ExceptionCheck()) { env->ExceptionClear(); menuObj = nullptr; }
    if (player && modeObj && menuObj) {
        int liveSyncId = env->GetIntField(menuObj, g_autoTotemSyncIdField_121);
        if (!env->ExceptionCheck() && liveSyncId == windowId) {
            const char* clickNames[] = {
                "net.minecraft.class_1713",
                "net.minecraft.world.inventory.ContainerInput",
                "net.minecraft.world.inventory.ClickType",
                "net.minecraft.world.inventory.ClickAction",
                nullptr
            };
            jclass clickCls = LoadAutoTotemClass(env, clickNames);
            if (clickCls) {
                const char* enumName = (mode == 1) ? "QUICK_MOVE" : (mode == 2 ? "SWAP" : "PICKUP");
                jobject clickType = ResolveAutoTotemClickConstant(env, clickCls, enumName);
                if (clickType) {
                    ClientInventoryAction121 action;
                    action.kind = CLIENT_ACTION_CONTAINER_CLICK;
                    action.player = player;
                    action.mode = modeObj;
                    action.modeField = g_gameModeFieldCached_121;
                    action.menu = menuObj;
                    action.menuField = g_autoTotemMenuField_121;
                    action.syncIdField = g_autoTotemSyncIdField_121;
                    action.containerId = liveSyncId;
                    action.slot = slotId;
                    action.button = button;
                    action.handleContainerInput = g_handleContainerInput_121;
                    action.clickType = clickType;
                    action.requireInventoryScreen = false;
                    action.requireAnyScreenOpen = true;
                    ClientInventoryOutcome121 outcome;
                    const ClientActionResult121 result = SubmitClientAction121(env, action, &outcome);
                    if (outcome.screen) env->DeleteGlobalRef(outcome.screen);
                    if (result == CLIENT_ACTION_ACCEPTED) status = 2;
                    else if (result == CLIENT_ACTION_IN_FLIGHT) status = 1;
                    else if (result == CLIENT_ACTION_WAIT) status = 3;
                    env->DeleteGlobalRef(clickType);
                }
                env->DeleteLocalRef(clickCls);
            }
        } else if (env->ExceptionCheck()) {
            env->ExceptionClear();
        }
    }
    env->PopLocalFrame(nullptr);
    return status;
}

// The rolls the transaction timings need. `rand()` is never seeded in this bridge,
// so a fresh process would replay the same "random" walk; this is a small generator
// with a per-session seed instead, and it is the only source the timings use.
static unsigned NextAutoTotemRoll() {
    if (g_autoTotemRngState_121 == 0) {
        g_autoTotemRngState_121 = static_cast<unsigned>(GetTickCount()) ^ 0x9E3779B9u;
    }
    g_autoTotemRngState_121 = g_autoTotemRngState_121 * 1664525u + 1013904223u;
    return (g_autoTotemRngState_121 >> 16) % 1000u;
}

// ---------------------------------------------------------------------------
// AutoTotem v2 plumbing
//
// Everything below is JNI adapters around `auto_totem_core.h`, which owns every
// decision. The adapters fail closed when an id is unresolved.
// ---------------------------------------------------------------------------

// Health + absorption. False when either read is unavailable; no caller may turn
// that into a zero sample.
static bool ReadAutoTotemHealth(JNIEnv* env, jobject selfObj, float* healthOut, float* absorptionOut) {
    if (!env || !selfObj || !g_getHealth_121 || !g_getAbsorptionAmount_121) return false;
    jfloat health = env->CallFloatMethod(selfObj, g_getHealth_121);
    if (env->ExceptionCheck() || !std::isfinite(static_cast<double>(health))) {
        env->ExceptionClear();
        return false;
    }
    jfloat absorption = env->CallFloatMethod(selfObj, g_getAbsorptionAmount_121);
    if (env->ExceptionCheck() || !std::isfinite(static_cast<double>(absorption))) {
        env->ExceptionClear();
        absorption = 0.0f;
    }
    if (healthOut) *healthOut = health;
    if (absorptionOut) *absorptionOut = absorption;
    return true;
}

// The item objects the offhand classification compares against. Each is a local
// ref; `ReleaseAutoTotemItems` drops whatever was fetched.
struct AutoTotemItems {
    jobject totem = nullptr;
    jobject gapple = nullptr;
    jobject enchantedGapple = nullptr;
    jobject shield = nullptr;
};

static AutoTotemItems FetchAutoTotemItems(JNIEnv* env, jobject totemItem) {
    AutoTotemItems items;
    items.totem = totemItem;
    if (!env || !g_itemsClass_121) return items;
    if (g_goldenAppleItemField_121) {
        items.gapple = env->GetStaticObjectField(g_itemsClass_121, g_goldenAppleItemField_121);
        if (env->ExceptionCheck()) { env->ExceptionClear(); items.gapple = nullptr; }
    }
    if (g_enchantedAppleItemField_121) {
        items.enchantedGapple = env->GetStaticObjectField(g_itemsClass_121, g_enchantedAppleItemField_121);
        if (env->ExceptionCheck()) { env->ExceptionClear(); items.enchantedGapple = nullptr; }
    }
    if (g_shieldItemField_121) {
        items.shield = env->GetStaticObjectField(g_itemsClass_121, g_shieldItemField_121);
        if (env->ExceptionCheck()) { env->ExceptionClear(); items.shield = nullptr; }
    }
    return items;
}

// Releases the refs `FetchAutoTotemItems` created. `totem` is the caller's own
// local, so it is left alone.
static void ReleaseAutoTotemItems(JNIEnv* env, AutoTotemItems* items) {
    if (!env || !items) return;
    if (items->gapple) { env->DeleteLocalRef(items->gapple); items->gapple = nullptr; }
    if (items->enchantedGapple) { env->DeleteLocalRef(items->enchantedGapple); items->enchantedGapple = nullptr; }
    if (items->shield) { env->DeleteLocalRef(items->shield); items->shield = nullptr; }
}

struct AutoTotemOffhand {
    // The offhand stack was obtained and its state could be read.
    bool readable = false;
    // The item class comparison completed (empty or a known item).
    bool classKnown = false;
    bool hasTotem = false;
    // The offhand stack was obtained AND `isEmpty` answered.
    bool emptyKnown = false;
    // Readable and empty.
    bool empty = false;
    int  offhandClass = autototem::OFFHAND_OTHER;
};

static AutoTotemOffhand ReadAutoTotemOffhand(JNIEnv* env, jobject selfObj, const AutoTotemItems& items) {
    AutoTotemOffhand out;
    if (!env || !selfObj || !g_getOffhandItem_121 || !g_itemStackGetItem_121) return out;
    jobject offhandStack = env->CallObjectMethod(selfObj, g_getOffhandItem_121);
    if (env->ExceptionCheck()) { env->ExceptionClear(); offhandStack = nullptr; }
    if (!offhandStack) return out;

    bool emptyAnswered = false;
    if (g_isEmptyMethod_121) {
        const jboolean isEmpty = env->CallBooleanMethod(offhandStack, g_isEmptyMethod_121);
        if (env->ExceptionCheck()) {
            env->ExceptionClear();
        } else {
            emptyAnswered = true;
            out.emptyKnown = true;
            if (isEmpty == JNI_TRUE) {
                out.readable = true;
                out.classKnown = true;
                out.empty = true;
                out.offhandClass = autototem::OFFHAND_EMPTY;
                env->DeleteLocalRef(offhandStack);
                return out;
            }
        }
    }
    jobject offhandItem = env->CallObjectMethod(offhandStack, g_itemStackGetItem_121);
    if (env->ExceptionCheck()) { env->ExceptionClear(); offhandItem = nullptr; }
    if (offhandItem) {
        out.readable = true;
        out.classKnown = true;
        if (items.totem && env->IsSameObject(offhandItem, items.totem)) {
            out.hasTotem = true;
            out.offhandClass = autototem::OFFHAND_TOTEM;
        } else if (items.gapple && env->IsSameObject(offhandItem, items.gapple)) {
            out.offhandClass = autototem::OFFHAND_GAPPLE;
        } else if (items.enchantedGapple && env->IsSameObject(offhandItem, items.enchantedGapple)) {
            out.offhandClass = autototem::OFFHAND_GAPPLE;
        } else if (items.shield && env->IsSameObject(offhandItem, items.shield)) {
            out.offhandClass = autototem::OFFHAND_SHIELD;
        } else {
            out.offhandClass = autototem::OFFHAND_OTHER;
        }
        if (env->ExceptionCheck()) { env->ExceptionClear(); out.classKnown = false; }
        env->DeleteLocalRef(offhandItem);
    } else if (emptyAnswered) {
        // The stack is non-empty, but its item class could not be read: the
        // offhand is not trustworthy enough to declare a totem pop.
        out.readable = false;
        out.classKnown = false;
        out.empty = false;
        out.offhandClass = autototem::OFFHAND_OTHER;
    }
    env->DeleteLocalRef(offhandStack);
    return out;
}

// `player.containerMenu`, or null. The caller deletes the ref.
static jobject AutoTotemMenu(JNIEnv* env, jobject selfObj) {
    if (!env || !selfObj || !g_autoTotemMenuField_121) return nullptr;
    jobject menuObj = env->GetObjectField(selfObj, g_autoTotemMenuField_121);
    if (env->ExceptionCheck()) { env->ExceptionClear(); menuObj = nullptr; }
    return menuObj;
}

// The menu's container id, or -1 when it cannot be read. Only 0 means "the
// player's own inventory is the open window"; a negative id never falls back
// to 0. When `menuOut` is non-null the caller owns the returned menu ref.
static int ReadAutoTotemContainerId(JNIEnv* env, jobject selfObj, jobject* menuOut) {
    if (menuOut) *menuOut = nullptr;
    if (!env || !selfObj || !g_autoTotemSyncIdField_121) return -1;
    jobject menuObj = AutoTotemMenu(env, selfObj);
    if (!menuObj) return -1;
    int containerId = -1;
    containerId = env->GetIntField(menuObj, g_autoTotemSyncIdField_121);
    if (env->ExceptionCheck()) { env->ExceptionClear(); containerId = -1; }
    if (containerId < 0) containerId = -1;
    if (menuOut) {
        *menuOut = menuObj;
    } else {
        env->DeleteLocalRef(menuObj);
    }
    return containerId;
}

bool IsAutoTotemTransactionActive121() {
    // PACKET settle is only a local cooldown for the next AutoTotem swap, not
    // an exclusive game action; other combat modules may act on later ticks.
    return g_autoTotemTx.stage != autototem::TOTEM_STAGE_IDLE &&
        g_autoTotemTx.stage != autototem::TOTEM_STAGE_PACKET_SETTLE;
}

// Input is an immutable record. Wait for two consecutive idle ticks (no sprint,
// no sneak, no movement input) instead of mutating movement bindings or
// clicking while Grim MultiActionsC would reject the packet.
struct TotemInput121 {
    jfieldID input = nullptr, keys = nullptr;
    jmethodID sprint = nullptr, sneak = nullptr, usingItem = nullptr;
    jmethodID keyMethods[7] = {}; // forward, backward, left, right, jump, shift, sprint
    jfieldID keyFields[7] = {};
    bool keyResolved = false;
    bool keyMethodsOk = false;
    bool keyFieldsOk = false;
    autototem::IdleTicks idleTicks;

    void EnsureKeyAccessors(JNIEnv* env, jclass cls) {
        if (keyResolved || !env || !cls) return;
        keyResolved = true;
        static const char* const kYarn[7] = {
            "comp_3159", "comp_3160", "comp_3161", "comp_3162",
            "comp_3163", "comp_3164", "comp_3165"
        };
        static const char* const kNamed[7] = {
            "forward", "backward", "left", "right",
            "jump", "sneak", "sprint"
        };
        bool allMethods = true;
        for (int i = 0; i < 7; ++i) {
            lc::EnsureMethodID(env, cls, &keyMethods[i], {kYarn[i], kNamed[i]}, "()Z");
            if (i == 5 && !keyMethods[i])
                lc::EnsureMethodID(env, cls, &keyMethods[i], {"shift"}, "()Z");
            if (!keyMethods[i]) allMethods = false;
        }
        keyMethodsOk = allMethods;
        if (!keyMethodsOk) {
            bool allFields = true;
            for (int i = 0; i < 7; ++i) {
                lc::EnsureFieldID(env, cls, &keyFields[i], {kYarn[i], kNamed[i]}, "Z");
                if (i == 5 && !keyFields[i])
                    lc::EnsureFieldID(env, cls, &keyFields[i], {"shift"}, "Z");
                if (!keyFields[i]) allFields = false;
            }
            keyFieldsOk = allFields;
        }
    }

    bool ReadMovingInput(JNIEnv* env, jobject current, bool* outMoving) {
        if (!env || !current || !outMoving) return false;
        *outMoving = true;
        if (keyMethodsOk) {
            for (int i = 0; i < 6; ++i) {
                const jboolean pressed = env->CallBooleanMethod(current, keyMethods[i]);
                if (env->ExceptionCheck()) { env->ExceptionClear(); return false; }
                if (pressed == JNI_TRUE) { *outMoving = true; return true; }
            }
            *outMoving = false;
            return true;
        }
        if (keyFieldsOk) {
            for (int i = 0; i < 6; ++i) {
                const jboolean pressed = env->GetBooleanField(current, keyFields[i]);
                if (env->ExceptionCheck()) { env->ExceptionClear(); return false; }
                if (pressed == JNI_TRUE) { *outMoving = true; return true; }
            }
            *outMoving = false;
            return true;
        }
        return false;
    }

    bool Idle(JNIEnv* env, jobject player) {
        LocalFrame frame(env, 8);
        if (!frame.ok()) return false;
        if (!input || !sprint || !sneak || !usingItem) {
            jclass cls = env->GetObjectClass(player);
            if (env->ExceptionCheck() || !cls) { env->ExceptionClear(); return false; }
            lc::EnsureFieldIDAnySig(env, cls, &input, {"field_3913", "input"},
                {"Lnet/minecraft/class_744;", "Lnet/minecraft/client/input/Input;", "Lnet/minecraft/client/player/ClientInput;"});
            lc::EnsureMethodID(env, cls, &usingItem, {"method_6115", "isUsingItem"}, "()Z");
            lc::EnsureMethodID(env, cls, &sprint, {"isSprinting", "method_5624"}, "()Z");
            lc::EnsureMethodID(env, cls, &sneak, {"isShiftKeyDown", "isSneaking", "method_5715"}, "()Z");
            if (!input || !sprint || !sneak || !usingItem) {
                if (!g_loggedAutoTotemInputMissing) {
                    g_loggedAutoTotemInputMissing = true;
                    Log("[AutoTotem] player input/sprint/sneak accessors unavailable; holding container clicks.");
                }
                return false;
            }
        }
        jobject controls = env->GetObjectField(player, input);
        if (env->ExceptionCheck() || !controls) { env->ExceptionClear(); return false; }
        if (!keys) {
            jclass cls = env->GetObjectClass(controls);
            if (env->ExceptionCheck() || !cls) { env->ExceptionClear(); return false; }
            lc::EnsureFieldIDAnySig(env, cls, &keys, {"field_54155", "keyPresses", "playerInput"},
                {"Lnet/minecraft/class_10185;", "Lnet/minecraft/util/PlayerInput;", "Lnet/minecraft/world/entity/player/Input;"});
            if (!keys) return false;
        }
        jobject current = env->GetObjectField(controls, keys);
        if (env->ExceptionCheck() || !current) { env->ExceptionClear(); return false; }
        if (!keyResolved) {
            jclass cls = env->GetObjectClass(current);
            if (env->ExceptionCheck() || !cls) { env->ExceptionClear(); return false; }
            EnsureKeyAccessors(env, cls);
        }
        if (env->CallBooleanMethod(player, usingItem) == JNI_TRUE || env->ExceptionCheck()) {
            env->ExceptionClear();
            return false;
        }
        const bool running = env->CallBooleanMethod(player, sprint) == JNI_TRUE;
        if (env->ExceptionCheck()) { env->ExceptionClear(); return false; }
        const bool sneaking = env->CallBooleanMethod(player, sneak) == JNI_TRUE;
        if (env->ExceptionCheck()) { env->ExceptionClear(); return false; }
        bool moving = true;
        if (!ReadMovingInput(env, current, &moving)) {
            if (!g_loggedAutoTotemInputMissing) {
                g_loggedAutoTotemInputMissing = true;
                Log("[AutoTotem] PlayerInput movement bits unavailable; holding container clicks to avoid MultiActionsC.");
            }
            return false;
        }
        return !autototem::InputBlocksContainerClick(running, sneaking, moving);
    }
};
static TotemInput121 g_totemInput121;

// The last offhand read of the tick, so the smart-offhand decision does not pay
// for a second classification pass.
static AutoTotemOffhand g_autoTotemLastOffhand;

// One sample per evaluated tick: the offhand (for the refill tracker) and the
// effective-health drop (for the prediction window).
static void SampleAutoTotemV2(JNIEnv* env, const Config& cfg, jobject selfObj, DWORD nowMs) {
    g_autoTotemSampledThisTick = true;
    jobject totemItem = nullptr;
    if (g_itemsClass_121 && g_totemOfUndyingField_121) {
        totemItem = env->GetStaticObjectField(g_itemsClass_121, g_totemOfUndyingField_121);
        if (env->ExceptionCheck()) { env->ExceptionClear(); totemItem = nullptr; }
    }
    AutoTotemItems items = FetchAutoTotemItems(env, totemItem);
    g_autoTotemLastOffhand = ReadAutoTotemOffhand(env, selfObj, items);
    ReleaseAutoTotemItems(env, &items);
    if (totemItem) env->DeleteLocalRef(totemItem);

    if (cfg.autoTotemRefill) {
        const bool popped = g_autoTotemRefill.ObserveOffhand(
            g_autoTotemLastOffhand.readable,
            g_autoTotemLastOffhand.hasTotem,
            g_autoTotemLastOffhand.classKnown,
            g_autoTotemLastOffhand.offhandClass);
        if (popped) {
            if (g_lastAutoTotemRefillLogMs == 0 || nowMs - g_lastAutoTotemRefillLogMs >= 5000) {
                g_lastAutoTotemRefillLogMs = nowMs;
                Log("[AutoTotem] refill: the offhand lost its totem, re-placing while the flag holds");
            }
            // The pop's own collapse is the totem saving the player: it is not damage
            // to predict. Re-baseline the next sample instead of recording it.
            g_autoTotemResyncNextSample = true;
        }
        if (g_autoTotemRefill.TakeDisarmNotice()) {
            Log("[AutoTotem] refill: disarmed without placing (the offhand holds a stack a "
                "placement cannot displace, or the placement kept failing)");
        }
    } else {
        g_autoTotemRefill.Clear();
    }

    if (!cfg.autoTotemPrediction) return;
    float health = 0.0f;
    float absorption = 0.0f;
    if (!ReadAutoTotemHealth(env, selfObj, &health, &absorption)) {
        g_autoTotemPrevEffectiveValid = false;
        return;
    }
    const float effective = health + absorption;
    if (g_autoTotemResyncNextSample || !g_autoTotemPrevEffectiveValid) {
        g_autoTotemResyncNextSample = false;
        g_autoTotemPrevEffective = effective;
        g_autoTotemPrevEffectiveValid = true;
        return;
    }
    const float drop = g_autoTotemPrevEffective - effective;
    g_autoTotemPrevEffective = effective;
    g_autoTotemDamageWindow.Tick(static_cast<unsigned long long>(nowMs), drop);
}

// Abort restores the transaction state and closes an owned screen on the client
// thread. Used for disable, mode switch, world/menu changes and action failures.
static void AbortAutoTotemTx(JNIEnv* env, jobject selfObj,
                             autototem::PendingClearSite site) {
    (void)site;
    const bool hadScreen = g_autoTotemOwnedScreen != nullptr;
    const bool live = g_autoTotemTx.stage != autototem::TOTEM_STAGE_IDLE;
    if (!live && !hadScreen) return;
    if (hadScreen) CloseAutoTotemScreenIfOwned(env, selfObj);
    autototem::ResetTotemTx(&g_autoTotemTx);
}

static AutoTotemOffhand ReadAutoTotemOffhandNow(JNIEnv* env, jobject selfObj) {
    jobject totemItem = nullptr;
    if (g_itemsClass_121 && g_totemOfUndyingField_121) {
        totemItem = env->GetStaticObjectField(g_itemsClass_121, g_totemOfUndyingField_121);
        if (env->ExceptionCheck()) { env->ExceptionClear(); totemItem = nullptr; }
    }
    AutoTotemItems items = FetchAutoTotemItems(env, totemItem);
    const AutoTotemOffhand off = ReadAutoTotemOffhand(env, selfObj, items);
    ReleaseAutoTotemItems(env, &items);
    if (totemItem) env->DeleteLocalRef(totemItem);
    return off;
}

static int ReadAutoTotemFallDamage121(JNIEnv* env, jobject player) {
    auto& m = g_autoTotemFall121;
    if (!m.tried) {
        m.tried = true;
        LocalFrame frame(env, 8);
        if (!frame.ok()) return 0;
        jclass cls = env->GetObjectClass(player);
        if (env->ExceptionCheck() || !cls) { env->ExceptionClear(); return 0; }
        lc::EnsureFieldID(env, cls, &m.distance, {"field_6017", "fallDistance"}, "D");
        m.distanceIsDouble = m.distance != nullptr;
        lc::EnsureFieldID(env, cls, &m.distance, {"field_6017", "fallDistance"}, "F");
        lc::EnsureMethodID(env, cls, &m.calculateDamage,
            {"method_23329", "calculateFallDamage"}, "(DF)I");
        m.damageUsesDouble = m.calculateDamage != nullptr;
        lc::EnsureMethodID(env, cls, &m.calculateDamage,
            {"method_23329", "calculateFallDamage"}, "(FF)I");
        lc::EnsureMethodIDAnySig(env, cls, &m.abilities, {"method_31549", "getAbilities"},
            {"()Lnet/minecraft/world/entity/player/Abilities;", "()Lnet/minecraft/class_1656;"});
        if (m.abilities) {
            jobject abilities = env->CallObjectMethod(player, m.abilities);
            if (env->ExceptionCheck()) { env->ExceptionClear(); abilities = nullptr; }
            if (abilities) {
                jclass abilitiesClass = env->GetObjectClass(abilities);
                if (env->ExceptionCheck()) { env->ExceptionClear(); abilitiesClass = nullptr; }
                if (abilitiesClass) {
                    lc::EnsureFieldID(env, abilitiesClass, &m.mayFly, {"field_7478", "mayfly"}, "Z");
                    env->DeleteLocalRef(abilitiesClass);
                }
                env->DeleteLocalRef(abilities);
            }
        }
        if (!m.distance || !m.calculateDamage || !m.abilities || !m.mayFly) {
            Log("AutoTotem: fall damage mappings unavailable; health and refill remain active.");
        }
    }
    if (!m.distance || !m.calculateDamage || !m.abilities || !m.mayFly) return 0;
    const double distance = m.distanceIsDouble ? env->GetDoubleField(player, m.distance)
                                               : env->GetFloatField(player, m.distance);
    if (env->ExceptionCheck()) { env->ExceptionClear(); return 0; }
    if (!std::isfinite(distance) || distance <= 0.0) return 0;

    jobject abilities = env->CallObjectMethod(player, m.abilities);
    if (env->ExceptionCheck() || !abilities) { env->ExceptionClear(); return 0; }
    const jboolean mayFly = env->GetBooleanField(abilities, m.mayFly);
    env->DeleteLocalRef(abilities);
    if (env->ExceptionCheck()) { env->ExceptionClear(); return 0; }
    if (mayFly == JNI_TRUE) return 0;
    const int damage = m.damageUsesDouble
        ? env->CallIntMethod(player, m.calculateDamage, distance, 1.0f)
        : env->CallIntMethod(player, m.calculateDamage, static_cast<jfloat>(distance), 1.0f);
    if (env->ExceptionCheck()) { env->ExceptionClear(); return 0; }
    return damage;
}

static bool AutoTotemSmartWantsTotem121(JNIEnv* env, const Config& cfg, jobject player,
                                        float effectiveHealth, DWORD nowMs) {
    const float threshold = static_cast<float>(cfg.autoTotemHealth);
    if (autototem::ShouldPopTotem(cfg.autoTotemPrediction, effectiveHealth, threshold,
            g_autoTotemDamageWindow.MaxSpike(static_cast<unsigned long long>(nowMs)),
            cfg.autoTotemPredictionMargin)) return true;

    if (g_isFallFlying_121) {
        const jboolean gliding = env->CallBooleanMethod(player, g_isFallFlying_121);
        if (env->ExceptionCheck()) { env->ExceptionClear(); return false; }
        if (gliding == JNI_TRUE) return cfg.autoTotemElytra;
    }
    return autototem::FallCrossesThreshold(effectiveHealth, threshold,
        ReadAutoTotemFallDamage121(env, player));
}

// Executes the one action the planner returned. Any failed action aborts the
// transaction instead of retrying blindly.
static void ExecuteAutoTotemPlan(JNIEnv* env, const Config& cfg,
                                 const autototem::TotemPlan& plan,
                                 jobject selfObj, jobject gameModeObj, jobject menuObj,
                                 int containerId) {
    bool failed = false;
    bool closeAttempted = false;
    switch (plan.action) {
    case autototem::TOTEM_ACTION_OPEN_SCREEN: {
        long long openTick = -1;
        if (!OpenAutoTotemInventory(env, selfObj, gameModeObj, g_gameModeFieldCached_121,
                &openTick))
            failed = true;
        else
            NoteTotemAction121(openTick);
        break;
    }
    case autototem::TOTEM_ACTION_CLICK: {
        if (plan.slot < 0 || !g_autoTotemSwapClick_121) {
            failed = true;
            break;
        }
        const bool requireInventoryScreen =
            g_autoTotemTx.mode == autototem::TOTEM_MODE_LEGIT;
        const bool clicked = SendContainerClick(env, selfObj, gameModeObj, menuObj,
            containerId, plan.slot, g_autoTotemSwapClick_121,
            autototem::kOffhandSwapButton, requireInventoryScreen);
        if (!clicked) {
            failed = true;
            break;
        }
        if (cfg.autoTotemRefill) g_autoTotemRefill.NoteAttempt(true);
        break;
    }
    case autototem::TOTEM_ACTION_CLOSE_SCREEN:
        closeAttempted = true;
        CloseAutoTotemScreenIfOwned(env, selfObj);
        break;
    case autototem::TOTEM_ACTION_ABORT:
        // The planner already moved the transaction to CLOSE (Legit) or IDLE
        // (Packet); let the normal end-of-plan cleanup handle it.
        break;
    case autototem::TOTEM_ACTION_NONE:
    default:
        break;
    }

    if (failed) {
        if (!closeAttempted) CloseAutoTotemScreenIfOwned(env, selfObj);
        autototem::ResetTotemTx(&g_autoTotemTx);
        return;
    }
    const bool live = g_autoTotemTx.stage != autototem::TOTEM_STAGE_IDLE;
    if (!live) {
        if (!closeAttempted) CloseAutoTotemScreenIfOwned(env, selfObj);
        autototem::ResetTotemTx(&g_autoTotemTx);
    }
}

static void UpdateAutoTotemTick(JNIEnv* env, const Config& cfg, jobject selfObj,
                                jobject gameModeObj, jobject menuObj, int containerId,
                                bool idle, bool stable, bool v2Engaged, DWORD nowMs) {
    const bool txLive = g_autoTotemTx.stage != autototem::TOTEM_STAGE_IDLE;

    if (txLive) {
        const AutoTotemOffhand offhandNow =
            v2Engaged ? g_autoTotemLastOffhand : ReadAutoTotemOffhandNow(env, selfObj);
        if (autototem::CancelBeforeSwap(g_autoTotemTx, cfg.autoTotemMode == 1,
                offhandNow.hasTotem, idle)) {
            AbortAutoTotemTx(env, selfObj, autototem::PENDING_CLEAR_TX_ABORTED);
            return;
        }
        if (!stable && g_autoTotemTx.stage != autototem::TOTEM_STAGE_CLOSE &&
            g_autoTotemTx.stage != autototem::TOTEM_STAGE_PACKET_SETTLE) return;
        autototem::TotemTickInput txIn;
        txIn.nowMs = nowMs;
        txIn.offhandEmpty = !(offhandNow.emptyKnown && !offhandNow.empty);
        if (g_autoTotemTx.stage == autototem::TOTEM_STAGE_PACKET_SETTLE &&
            offhandNow.readable && offhandNow.classKnown) {
            const int wanted = g_autoTotemTx.desiredClass;
            if (wanted == autototem::OFFHAND_TOTEM)
                txIn.swapReflected = offhandNow.hasTotem;
            else if (wanted == autototem::OFFHAND_GAPPLE)
                txIn.swapReflected = offhandNow.offhandClass == autototem::OFFHAND_GAPPLE;
            else if (wanted == autototem::OFFHAND_SHIELD)
                txIn.swapReflected = offhandNow.offhandClass == autototem::OFFHAND_SHIELD;
        }
        const autototem::TotemPlan plan = autototem::PlanTotemStep(&g_autoTotemTx, txIn);
        ExecuteAutoTotemPlan(env, cfg, plan, selfObj, gameModeObj, menuObj, containerId);
        return;
    }

    // Tick delay (Meteor pattern). It gates the START of a transaction only, and
    // the counter advances on evaluated idle ticks.
    // Strict Packet can start its dwell on the first idle sample. The live
    // transaction above still requires two adjacent idle ticks for the click.
    if (!stable && !(idle && cfg.autoTotemMode == 1 && cfg.autoTotemBehaviorMode == 1 &&
                     cfg.autoTotemDelay == 0)) return;
    if (g_autoTotemTicks < cfg.autoTotemDelay) {
        bool spike = false;
        if (cfg.autoTotemMode == 0) {
            float health = 20.0f;
            float absorption = 0.0f;
            if (ReadAutoTotemHealth(env, selfObj, &health, &absorption)) {
                const float total = health + absorption;
                if (g_autoTotemPrevHealth - total > 8.0f || total <= 5.0f) {
                    spike = true;
                } else {
                    g_autoTotemPrevHealth = total;
                }
            }
        }
        if (!spike) {
            g_autoTotemTicks++;
            return;
        }
    }
    g_autoTotemTicks = 0;

    // Refill attempts are counted only outside live transactions. A tick that
    // does not accept a placement click below counts as a failed attempt; the
    // accepted click resets the count through NoteAttempt(true).
    if (cfg.autoTotemRefill && g_autoTotemRefill.Armed()) {
        g_autoTotemRefill.NoteAttempt(false);
        if (g_autoTotemRefill.TakeDisarmNotice()) {
            Log("[AutoTotem] refill: disarmed after repeated failed placements");
        }
    }

    // A held totem satisfies both modes. Avoid scanning all 36 inventory
    // slots every idle tick, especially when the last totem is in the offhand.
    const AutoTotemOffhand offhand =
        v2Engaged ? g_autoTotemLastOffhand : ReadAutoTotemOffhandNow(env, selfObj);
    if (!offhand.readable || offhand.hasTotem) return;
    const bool offhandOccupied = offhand.emptyKnown && !offhand.empty;

    // --- decision: what should be in the offhand, and from which index ---
    jobject invObj = env->CallObjectMethod(selfObj, g_getInventory_121);
    if (env->ExceptionCheck()) { env->ExceptionClear(); invObj = nullptr; }
    if (!invObj) return;

    int containerSize = env->CallIntMethod(invObj, g_inventoryGetContainerSize_121);
    if (env->ExceptionCheck()) { env->ExceptionClear(); containerSize = 0; }

    jobject totemItem = env->GetStaticObjectField(g_itemsClass_121, g_totemOfUndyingField_121);
    if (env->ExceptionCheck()) { env->ExceptionClear(); totemItem = nullptr; }

    // SmartOffhand candidate scan rides the totem scan.
    const bool v2Smart = cfg.autoTotemMode == 0 && cfg.autoTotemOffhandMode == 1 && !cfg.autoTotemPrediction;
    AutoTotemItems smartItems;
    if (v2Smart && totemItem) smartItems = FetchAutoTotemItems(env, totemItem);
    jfieldID gappleField = nullptr;
    int gappleSlot = -1;
    int shieldSlot = -1;

    int totemSlot = -1;
    if (totemItem) {
        for (int i = 0; i < containerSize && i < 36; ++i) {
            jobject stack = env->CallObjectMethod(invObj, g_inventoryGetItem_121, i);
            if (env->ExceptionCheck()) { env->ExceptionClear(); stack = nullptr; }
            if (stack) {
                jobject item = env->CallObjectMethod(stack, g_itemStackGetItem_121);
                if (env->ExceptionCheck()) { env->ExceptionClear(); item = nullptr; }
                if (item) {
                    if (totemSlot < 0 && env->IsSameObject(item, totemItem)) {
                        totemSlot = i;
                    }
                    if (v2Smart && gappleSlot < 0 &&
                        ((smartItems.gapple && env->IsSameObject(item, smartItems.gapple)) ||
                         (smartItems.enchantedGapple && env->IsSameObject(item, smartItems.enchantedGapple)))) {
                        gappleSlot = i;
                        gappleField = env->IsSameObject(item, smartItems.gapple)
                            ? g_goldenAppleItemField_121 : g_enchantedAppleItemField_121;
                    }
                    if (v2Smart && shieldSlot < 0 && smartItems.shield &&
                        env->IsSameObject(item, smartItems.shield)) {
                        shieldSlot = i;
                    }
                    env->DeleteLocalRef(item);
                }
                env->DeleteLocalRef(stack);
            }
            if (totemSlot >= 0 && (!v2Smart || gappleSlot >= 0)) break;
        }
    }
    ReleaseAutoTotemItems(env, &smartItems);
    env->DeleteLocalRef(invObj);

    if (totemSlot == -1) {
        if (totemItem) env->DeleteLocalRef(totemItem);
        return;
    }

    // Smart / Strict checks
    float rawHealthNow = 20.0f;
    bool shouldLock = true;
    if (cfg.autoTotemMode == 0) { // Smart
        float health = 20.0f;
        float absorption = 0.0f;
        if (!ReadAutoTotemHealth(env, selfObj, &health, &absorption)) {
            health = 20.0f;
            absorption = 0.0f;
        }
        float currTotal = health + absorption;
        if (g_autoTotemPrevHealth - currTotal > 8.0f || currTotal <= 5.0f) {
            g_autoTotemTicks = 0;
        }
        g_autoTotemPrevHealth = currTotal;
        rawHealthNow = health;
        shouldLock = AutoTotemSmartWantsTotem121(env, cfg, selfObj, currTotal, nowMs);
    } else {
        float health = 20.0f;
        float absorption = 0.0f;
        if (!ReadAutoTotemHealth(env, selfObj, &health, &absorption)) {
            health = 20.0f;
            absorption = 0.0f;
        }
        g_autoTotemPrevHealth = health + absorption;
        rawHealthNow = health;
    }

    // Post-pop refill: a pop is already known, so keep placing until the offhand
    // holds one again even though the totem's absorption hearts restore health.
    const bool refillWanted = cfg.autoTotemRefill && g_autoTotemRefill.Armed();
    if (refillWanted) {
        shouldLock = true;
    }

    int desiredClass = autototem::OFFHAND_OTHER;
    int desiredSlot = -1;
    if (shouldLock && totemSlot >= 0) {
        desiredClass = autototem::OFFHAND_TOTEM;
        desiredSlot = totemSlot;
    } else if (!shouldLock) {
        autototem::SmartOffhandInput smart;
        smart.offhandMode = cfg.autoTotemOffhandMode;
        smart.predictionEnabled = cfg.autoTotemPrediction;
        smart.rawHealth = rawHealthNow;
        smart.fullHealth = 20.0f;
        smart.currentOffhandClass = offhand.offhandClass;
        smart.gappleInInventory = gappleSlot >= 0;
        smart.shieldInInventory = shieldSlot >= 0;
        const int placeClass = autototem::SmartOffhandPlacement(smart);
        if (placeClass == autototem::OFFHAND_GAPPLE && gappleSlot >= 0) {
            desiredClass = autototem::OFFHAND_GAPPLE;
            desiredSlot = gappleSlot;
        } else if (placeClass == autototem::OFFHAND_SHIELD && shieldSlot >= 0) {
            desiredClass = autototem::OFFHAND_SHIELD;
            desiredSlot = shieldSlot;
        }
    }
    if (totemItem) env->DeleteLocalRef(totemItem);

    if (desiredSlot < 0) {
        g_autoTotemTicks = 0;
        return;
    }

    const int fromSlotId = InventoryIndexToContainerSlotId(desiredSlot);
    if (fromSlotId < 0 || fromSlotId == 45) {
        return;
    }

    const autototem::TotemMode mode =
        (cfg.autoTotemBehaviorMode == 1) ? autototem::TOTEM_MODE_PACKET : autototem::TOTEM_MODE_LEGIT;
    const autototem::TotemStepTiming timing = autototem::RollTotemTiming(
        mode, static_cast<int>(NextAutoTotemRoll()), static_cast<int>(NextAutoTotemRoll()),
        static_cast<int>(NextAutoTotemRoll()), static_cast<int>(NextAutoTotemRoll()),
        static_cast<int>(NextAutoTotemRoll()));
    g_autoTotemSourceField_121 = desiredClass == autototem::OFFHAND_TOTEM
        ? g_totemOfUndyingField_121 : desiredClass == autototem::OFFHAND_GAPPLE
            ? gappleField : g_shieldItemField_121;
    autototem::BeginTotemTx(&g_autoTotemTx, mode, timing, fromSlotId, desiredClass, nowMs);

    autototem::TotemTickInput txIn;
    txIn.nowMs = nowMs;
    txIn.offhandEmpty = !offhandOccupied;
    const autototem::TotemPlan plan = autototem::PlanTotemStep(&g_autoTotemTx, txIn);
    ExecuteAutoTotemPlan(env, cfg, plan, selfObj, gameModeObj, menuObj, containerId);
}

void UpdateAutoTotem(JNIEnv* env, const Config& cfg) {
    if (!env || !g_mcInstance || !g_playerField_121 || !g_worldField_121) return;
    const bool v2Engaged = cfg.autoTotemPrediction || cfg.autoTotemRefill ||
                           cfg.autoTotemOffhandMode == 1;

    bool inWorld = false;
    { LockGuard lk(g_jniStateMtx); inWorld = g_jniInWorld; }
    if (!inWorld || IsWorldTransitionActive()) {
        // Close an exact owned screen while the player/world are still readable
        // (same-world transitions can otherwise leave an orphan inventory), and
        // only drop ownership once the close was accepted/rejected/no longer ours.
        if (g_autoTotemOwnedScreen) {
            CloseAutoTotemScreenIfOwned(env, nullptr, true);
        }
        if (g_autoTotemTx.stage != autototem::TOTEM_STAGE_IDLE) {
            autototem::ResetTotemTx(&g_autoTotemTx);
            g_autoTotemTicks = 0;
            g_autoTotemRefill.Clear();
        }
        if (v2Engaged) g_autoTotemResyncNextSample = true;
        return;
    }
    jobject world = env->GetObjectField(g_mcInstance, g_worldField_121);
    if (env->ExceptionCheck()) { env->ExceptionClear(); world = nullptr; }
    if (!world) return;
    env->DeleteLocalRef(world);

    jobject selfObj = env->GetObjectField(g_mcInstance, g_playerField_121);
    if (env->ExceptionCheck()) { env->ExceptionClear(); selfObj = nullptr; }
    if (!selfObj) return;

    int tick = -1;
    if (!ReadAutoRodPlayerTick121(env, selfObj, &tick) || tick < 0) {
        env->DeleteLocalRef(selfObj);
        if (v2Engaged) g_autoTotemResyncNextSample = true;
        return;
    }
    // Same-tick polls are not evaluations: leave state and timers untouched.
    if (cfg.autoTotemEnabled && tick == g_totemPollTick121) {
        env->DeleteLocalRef(selfObj);
        return;
    }
    g_totemPollTick121 = tick;
    const DWORD nowMs = GetTickCount();

    // Module disabled: unwind immediately, independent of movement/combat gates.
    if (!cfg.autoTotemEnabled) {
        if (g_autoTotemTx.stage != autototem::TOTEM_STAGE_IDLE || g_autoTotemOwnedScreen) {
            CloseAutoTotemScreenIfOwned(env, selfObj);
            autototem::ResetTotemTx(&g_autoTotemTx);
        }
        g_autoTotemTicks = 0;
        g_autoTotemRefill.Clear();
        // Re-baseline the v2 damage window on re-enable so time spent disabled
        // is not read as a single health drop.
        g_autoTotemResyncNextSample = true;
        g_autoTotemPrevEffectiveValid = false;
        g_autoTotemDamageWindow.Reset();
        g_autoTotemBehaviorModePrev = -1;
        g_totemInput121.idleTicks = autototem::IdleTicks();
        env->DeleteLocalRef(selfObj);
        return;
    }

    // A behaviour-mode switch ends any transaction the previous mode started.
    if (g_autoTotemBehaviorModePrev >= 0 &&
        g_autoTotemBehaviorModePrev != cfg.autoTotemBehaviorMode) {
        AbortAutoTotemTx(env, selfObj, autototem::PENDING_CLEAR_MODE_SWITCH);
        g_autoTotemBehaviorModePrev = cfg.autoTotemBehaviorMode;
        env->DeleteLocalRef(selfObj);
        return;
    }
    g_autoTotemBehaviorModePrev = cfg.autoTotemBehaviorMode;

    EnsureAutoTotemJni(env);
    if (!g_autoTotemMethodsResolved) {
        if (v2Engaged) g_autoTotemResyncNextSample = true;
        env->DeleteLocalRef(selfObj);
        return;
    }

    // Count input samples even while another module holds the inventory.
    const bool idle = g_totemInput121.Idle(env, selfObj) && !g_sprintWTapModule.wtapInReset();
    const bool stable = g_totemInput121.idleTicks.Observe(tick, idle);

    // Exclusive-resource arbitration (packet-and-call-hygiene): yield without
    // cancelling the live transaction; its wall-clock dwells keep advancing.
    if (IsAutoRodTransactionActive121() || IsThrowPotTransactionActive121() ||
        IsAutoHealTransactionActive121() || AnchorAuraBusy121() ||
        g_blockInModule.active() || g_clutchModule.active()) {
        if (v2Engaged) g_autoTotemResyncNextSample = true;
        env->DeleteLocalRef(selfObj);
        return;
    }

    // v2 sample runs on every evaluated tick while active.
    if (v2Engaged) {
        g_autoTotemSampledThisTick = false;
        SampleAutoTotemV2(env, cfg, selfObj, nowMs);
        if (!g_autoTotemSampledThisTick) g_autoTotemResyncNextSample = true;
    } else {
        g_autoTotemRefill.Clear();
    }

    CombatCall121 call;
    if (!call.acquired || TotemCombatBusy121() ||
        AutoCrystalActedOnTick121(tick) || AnchorAuraActedOnTick121(tick)) {
        env->DeleteLocalRef(selfObj);
        return;
    }

    if (g_autoTotemOwnedScreen && g_autoTotemTx.stage == autototem::TOTEM_STAGE_IDLE) {
        CloseAutoTotemScreenIfOwned(env, selfObj);
        env->DeleteLocalRef(selfObj);
        return;
    }

    if (!g_gameModeFieldCached_121 || !g_handleContainerInput_121 ||
        !g_autoTotemSwapClick_121 || !g_autoTotemMenuField_121 ||
        !g_autoTotemSyncIdField_121 ||
        (cfg.autoTotemBehaviorMode == 0 && !g_setScreenMethod && !(g_guiField && g_guiSetScreenMethod))) {
        if (g_autoTotemTx.stage != autototem::TOTEM_STAGE_IDLE) {
            AbortAutoTotemTx(env, selfObj, autototem::PENDING_CLEAR_NO_CLICK_MAPPING);
        }
        env->DeleteLocalRef(selfObj);
        return;
    }

    if (g_getConnectionMethod_121) {
        jobject conn = env->CallObjectMethod(g_mcInstance, g_getConnectionMethod_121);
        if (env->ExceptionCheck() || !conn) {
            env->ExceptionClear();
            if (conn) env->DeleteLocalRef(conn);
            if (g_autoTotemTx.stage != autototem::TOTEM_STAGE_IDLE) {
                AbortAutoTotemTx(env, selfObj, autototem::PENDING_CLEAR_TX_ABORTED);
            }
            env->DeleteLocalRef(selfObj);
            return;
        }
        env->DeleteLocalRef(conn);
    }

    jobject gameModeObj = env->GetObjectField(g_mcInstance, g_gameModeFieldCached_121);
    if (env->ExceptionCheck()) { env->ExceptionClear(); gameModeObj = nullptr; }
    if (!gameModeObj) {
        if (g_autoTotemTx.stage != autototem::TOTEM_STAGE_IDLE) {
            AbortAutoTotemTx(env, selfObj, autototem::PENDING_CLEAR_TX_ABORTED);
        }
        env->DeleteLocalRef(selfObj);
        return;
    }

    jobject menuObj = nullptr;
    const int containerId = ReadAutoTotemContainerId(env, selfObj, &menuObj);
    if (containerId < 0) {
        // Negative/unresolved container id: fail closed, never fall back to 0.
        if (menuObj) env->DeleteLocalRef(menuObj);
        if (g_autoTotemTx.stage != autototem::TOTEM_STAGE_IDLE) {
            AbortAutoTotemTx(env, selfObj, autototem::PENDING_CLEAR_MENU_CHANGED);
        }
        env->DeleteLocalRef(gameModeObj);
        env->DeleteLocalRef(selfObj);
        return;
    }
    if (containerId != 0) {
        if (menuObj) env->DeleteLocalRef(menuObj);
        if (g_autoTotemTx.stage != autototem::TOTEM_STAGE_IDLE) {
            AbortAutoTotemTx(env, selfObj, autototem::PENDING_CLEAR_MENU_CHANGED);
        }
        env->DeleteLocalRef(gameModeObj);
        env->DeleteLocalRef(selfObj);
        return;
    }

    UpdateAutoTotemTick(env, cfg, selfObj, gameModeObj, menuObj, containerId,
                        idle, stable, v2Engaged, nowMs);

    if (menuObj) env->DeleteLocalRef(menuObj);
    env->DeleteLocalRef(gameModeObj);
    env->DeleteLocalRef(selfObj);
}

bool AutoTotemNeedsTick121() {
    return g_autoTotemOwnedScreen != nullptr ||
        g_autoTotemTx.stage != autototem::TOTEM_STAGE_IDLE;
}

bool AutoTotemHasPendingPickup121() {
    return AutoTotemNeedsTick121();
}

bool AutoTotemActedOnTick121(int tick) {
    return g_totemActionTick121 == tick;
}

int AutoTotemActionTick121() {
    return g_totemActionTick121;
}

// Reset runtime state at a world transition. Resolved JNI ids, one-time log
// flags and the InventoryScreen class survive across worlds; only a full remap
// or teardown calls ResetAutoTotemModuleCaches below.
void ResetAutoTotemWorldState(JNIEnv* env, bool fullTeardown) {
    autototem::ResetTotemTx(&g_autoTotemTx);
    if (!autototem::PreserveOwnedScreenAcrossWorldReset(
            g_autoTotemOwnedScreen != nullptr, fullTeardown)) {
        ClearAutoTotemOwnedScreen(env);
    }
    g_autoTotemTicks = 0;
    g_totemPollTick121 = -1;
    g_totemActionTick121 = -1;
    g_autoTotemPrevHealth = 20.0f;
    g_autoTotemBehaviorModePrev = -1;
    g_totemInput121.idleTicks = autototem::IdleTicks();
    g_autoTotemSourceField_121 = nullptr;
    g_autoTotemRefill.Clear();
    g_autoTotemDamageWindow.Reset();
    g_autoTotemPrevEffective = 0.0f;
    g_autoTotemPrevEffectiveValid = false;
    g_autoTotemResyncNextSample = true;
    g_autoTotemSampledThisTick = false;
    g_autoTotemLastOffhand = AutoTotemOffhand();
}

// Reset ALL AutoTotem cached JNI lookups and runtime state (mapping reload or
// teardown). World transitions use ResetAutoTotemWorldState instead.
void ResetAutoTotemModuleCaches(JNIEnv* env) {
    g_handleContainerInput_121 = nullptr;
    g_getInventory_121 = nullptr;
    g_inventoryGetItem_121 = nullptr;
    g_inventoryGetContainerSize_121 = nullptr;
    g_getOffhandItem_121 = nullptr;
    g_isFallFlying_121 = nullptr;
    g_autoTotemFall121 = AutoTotemFallMappings121();
    g_totemOfUndyingField_121 = nullptr;
    g_autoTotemSyncIdField_121 = nullptr;
    g_autoTotemMenuField_121 = nullptr;
    g_isEmptyMethod_121 = nullptr;
    DeleteGlobalRefSafe(env, g_autoTotemSwapClick_121);

    ResetContainerItemCaches121(env);

    g_autoTotemMethodsResolved = false;
    g_loggedAutoTotemResolved = false;
    g_loggedAutoTotemResolveFail_121 = false;
    g_autoTotemNextResolveMs_121 = 0;
    g_loggedAutoTotemInputMissing = false;
    g_loggedAutoTotemScreenResolve = false;
    g_loggedAutoTotemScreenOpenFail = false;
    g_loggedAutoTotemV2Resolve = false;
    g_lastAutoTotemRefillLogMs = 0;
    g_autoTotemRngState_121 = 0;
    DeleteGlobalRefSafe(env, g_autoTotemInventoryClass_121);
    g_autoTotemInventoryCtor_121 = nullptr;

    ResetAutoTotemWorldState(env, true);
    // Full reset also drops the player-input mapping ids/log flags.
    g_totemInput121 = TotemInput121();

    g_goldenAppleItemField_121 = nullptr;
    g_enchantedAppleItemField_121 = nullptr;
    g_shieldItemField_121 = nullptr;
}

} // namespace game
} // namespace lc
