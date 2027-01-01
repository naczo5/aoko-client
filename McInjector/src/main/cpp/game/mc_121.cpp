// game/mc_121.cpp
// Minecraft 1.21 / 26.x GameView implementation. Yarn/Mojmap/intermediary JNI
// discovery, GLFW key queries, SDL3 bound-key fallbacks and Win32 physical
// fallbacks stay in this file.

#include "mc_121.h"
#include "rod_flight.h"

#include "../win_sync.h"
#include "../jni_core/lookup.h"
#include "../anti_debuff_jvmti.h"
#include "../block_esp_common.h"
#include "../kill_aura_core.h"

#include <windows.h>
#ifdef _WIN32
#include <tlhelp32.h>
#endif

#include <cctype>
#include <cmath>
#include <cstdlib>
#include <string>
#include <vector>

namespace lc {
namespace game {

namespace {

typedef void* (*PFN_glfwGetCurrentContext)();
typedef int (*PFN_glfwGetKey)(void* window, int key);
static const int kGlfwPress = 1;

struct GlfwInputApi {
    bool resolved = false;
    bool sdlInput = false;
    PFN_glfwGetCurrentContext getCurrentContext = nullptr;
    PFN_glfwGetKey getKey = nullptr;
};

struct Mc121Cache {
    RodPlayerList rodPlayers;
    jfieldID playerField = nullptr;
    jfieldID worldField = nullptr;
    jfieldID optionsField = nullptr;
    jfieldID screenField = nullptr;

    jmethodID getX = nullptr;
    jmethodID getY = nullptr;
    jmethodID getZ = nullptr;
    jmethodID getEyeY = nullptr;
    jmethodID getYaw = nullptr;
    jmethodID getPitch = nullptr;
    jmethodID setYaw = nullptr;
    jmethodID setPitch = nullptr;
    jmethodID setBodyYaw = nullptr;
    jmethodID isOnGround = nullptr;
    jfieldID hurtTime = nullptr;
    jfieldID tick = nullptr;
    jfieldID attackCounterField = nullptr;
    jmethodID isSprinting = nullptr;

    jmethodID getInventory = nullptr;
    jfieldID inventoryField = nullptr;
    jfieldID selectedSlotField = nullptr;
    jmethodID getSelectedSlot = nullptr;
    jmethodID setSelectedSlot = nullptr;
    jmethodID inventoryGetItem = nullptr;

    jmethodID stackIsEmpty = nullptr;
    jmethodID stackGetCount = nullptr;
    jmethodID stackGetItem = nullptr;
    jmethodID itemTranslationKey = nullptr;
    jmethodID itemDescriptionIdStack = nullptr;

    jclass blockPosClass = nullptr;
    jmethodID blockPosCtor = nullptr;
    jmethodID posGetX = nullptr;
    jmethodID posGetY = nullptr;
    jmethodID posGetZ = nullptr;
    jmethodID worldGetBlockState = nullptr;
    jmethodID blockStateIsAir = nullptr;
    jmethodID blockStateIsReplaceable = nullptr;

    jfieldID forwardKeyField = nullptr;
    jfieldID backKeyField = nullptr;
    jfieldID jumpKeyField = nullptr;
    jfieldID sneakKeyField = nullptr;
    jfieldID sprintKeyField = nullptr;
    jmethodID worldGetMinY = nullptr;
    bool worldGetMinYAttempted = false;
    jfieldID boundKeyField = nullptr;
    jmethodID keySetPressed = nullptr;
    jmethodID keyIsDown = nullptr;
    jmethodID keyGetBoundKey = nullptr;
    jmethodID inputKeyGetCode = nullptr;
    DWORD keyMappingLastResolveMs = 0;

    jmethodID toggleSprintGetter = nullptr;
    jfieldID toggleSprintField = nullptr;
    jmethodID toggleCrouchGetter = nullptr;
    jfieldID toggleCrouchField = nullptr;
    jmethodID optionGet = nullptr;
    jmethodID booleanValue = nullptr;

    jfieldID useCooldownField = nullptr;
    jfieldID missDelayField = nullptr;
    jfieldID jumpCooldownField = nullptr;
    jmethodID gammaGetter = nullptr;
    jfieldID gammaOptionField = nullptr;
    jfieldID optionValueField = nullptr;
    jclass doubleClass = nullptr;
    jmethodID doubleValueMethod = nullptr;
    jmethodID doubleValueOfMethod = nullptr;
    DWORD nextUseCooldownResolveMs = 0;
    DWORD nextMissDelayResolveMs = 0;
    DWORD nextJumpCooldownResolveMs = 0;
    DWORD nextGammaResolveMs = 0;
    DWORD nextOptionValueResolveMs = 0;

    // Crosshair / hit result.
    jfieldID crosshairTargetField = nullptr;
    jclass hitResultClass = nullptr;
    jclass blockHitResultClass = nullptr;
    jclass entityHitResultClass = nullptr;
    jmethodID hitResultGetType = nullptr;
    jmethodID enumOrdinal = nullptr;
    jmethodID enumName = nullptr;
    jmethodID blockHitGetPos = nullptr;
    jmethodID blockHitGetDirection = nullptr;
    jfieldID blockHitPosField = nullptr;
    jmethodID entityHitGetEntity = nullptr;
    jmethodID entityGetId = nullptr;
    jmethodID blockStateGetBlock = nullptr;
    jmethodID blockGetTranslationKey = nullptr;
    jclass chestBlockClass = nullptr;
    jclass enderChestBlockClass = nullptr;
    jclass trappedChestBlockClass = nullptr;
    bool hitResultClassesResolved = false;
    // Crosshair target classification for WTap hit confirmation.
    jclass crosshairLivingClass = nullptr;
    jclass crosshairPlayerClass = nullptr;
    DWORD crosshairEntityClassAttemptMs = 0;

    // Player state helpers.
    jmethodID isSneakingMethod = nullptr;
    jmethodID getHealthMethod = nullptr;
    jmethodID getMaxHealthMethod = nullptr;
    jmethodID getVelocityMethod = nullptr;
    jmethodID setVelocityXYZMethod = nullptr;
    jmethodID setVelocityVecMethod = nullptr;
    jclass vec3Class = nullptr;
    jmethodID vec3Ctor = nullptr;
    jfieldID vec3X = nullptr;
    jfieldID vec3Y = nullptr;
    jfieldID vec3Z = nullptr;
    jmethodID isTouchingWaterMethod = nullptr;
    jmethodID isInLavaMethod = nullptr;
    jmethodID onClimbableMethod = nullptr;
    jmethodID isPassengerMethod = nullptr;
    jmethodID isFallFlyingMethod = nullptr;
    jmethodID getAbilitiesMethod = nullptr;
    jfieldID abilitiesFlyingField = nullptr;
    bool fallGuardsAttempted = false;
    jclass systemClass = nullptr;
    jmethodID systemIdentityHashCode = nullptr;

    // Reach / partial ticks.
    jmethodID blockReachDoubleMethod = nullptr;
    jmethodID blockReachFloatMethod = nullptr;
    jfieldID tickCounterField = nullptr;
    jmethodID tickCounterGetter = nullptr;
    jmethodID tickProgressBoolMethod = nullptr;
    jmethodID tickProgressMethod = nullptr;
    jfieldID tickProgressField = nullptr;

    // Item classification.
    jclass fishingRodClass = nullptr;
    jclass swordClass = nullptr;
    jclass axeClass = nullptr;
    jclass maceClass = nullptr;
    jclass potionClass = nullptr;
    jclass splashPotionClass = nullptr;
    jclass potionContentsClass = nullptr;
    jobject potionContentsKey = nullptr;
    jobject healingPotion = nullptr;
    jobject strongHealingPotion = nullptr;
    jmethodID getPotionComponent = nullptr;
    jmethodID matchesPotion = nullptr;
    DWORD lastPotionLookup = 0;
    jclass itemTagsClass = nullptr;
    jobject swordTag = nullptr;
    jobject axeTag = nullptr;
    jmethodID stackIsTagMethod = nullptr;
    jclass itemsClass = nullptr;
    jfieldID splashPotionItemField = nullptr;
    jmethodID stackGetDamage = nullptr;
    jmethodID stackGetMiningSpeed = nullptr;
    jmethodID stackGetComponents = nullptr;
    jmethodID stackGetHoverName = nullptr;
    jmethodID textGetString = nullptr;
    jmethodID objectToString = nullptr;
    bool itemClassificationResolved = false;
    DWORD itemClassificationLastResolveMs = 0;

    // AntiDebuff effect helpers.
    jclass mobEffectsClass = nullptr;
    jobject effectNauseaHolder = nullptr;
    jobject effectBlindnessHolder = nullptr;
    jobject effectDarknessHolder = nullptr;
    jmethodID removeEffectMethod = nullptr;
    jmethodID hasEffectMethod = nullptr;
    bool blindnessHookBound = false;
    DWORD nextAntiDebuffResolveMs = 0;

    // BlockIn placement helpers.
    jclass aabbClass = nullptr;
    jmethodID aabbCtor = nullptr;
    jmethodID worldGetEntities = nullptr;
    jmethodID worldGetEntities3 = nullptr;
    jobject noSpectators = nullptr;
    jmethodID listIsEmpty = nullptr;
    jclass blockItemClass = nullptr;
    DWORD blockItemClassLastResolveMs = 0;
    bool blockInReady = false;

    // Fishing bobber state (AutoRod hit/miss release).
    jfieldID playerFishingField = nullptr;
    bool playerFishingTried = false;
    jmethodID bobberGetHookedIn = nullptr;
    jfieldID bobberHookedInField = nullptr;
    jfieldID bobberStateField = nullptr;
    jmethodID bobberOnGround = nullptr;
    jmethodID bobberIsInWater = nullptr;
    bool bobberMembersResolved = false;
};

Mc121Cache g_cache;
Mutex g_cacheMutex;
GlfwInputApi g_glfwApi;

#ifdef _WIN32
bool ProcessHasModuleContaining(const char* needleLower) {
    HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPMODULE | TH32CS_SNAPMODULE32,
        GetCurrentProcessId());
    if (snap == INVALID_HANDLE_VALUE) return false;
    MODULEENTRY32 me;
    me.dwSize = sizeof(me);
    bool found = false;
    if (Module32First(snap, &me)) {
        do {
            std::string name = me.szModule;
            for (char& ch : name) ch = (char)std::tolower((unsigned char)ch);
            if (name.find(needleLower) != std::string::npos) {
                found = true;
                break;
            }
        } while (Module32Next(snap, &me));
    }
    CloseHandle(snap);
    return found;
}
#endif

GlfwInputApi& InputApi() {
    if (g_glfwApi.resolved) return g_glfwApi;
    g_glfwApi.resolved = true;
#ifdef _WIN32
    if (!GetModuleHandleA("glfw.dll") && !GetModuleHandleA("glfw64.dll") &&
        ProcessHasModuleContaining("sdl3")) {
        g_glfwApi.sdlInput = true;
        return g_glfwApi;
    }
    const char* names[] = {"glfw.dll", "glfw64.dll", nullptr};
    for (int i = 0; names[i]; ++i) {
        HMODULE module = GetModuleHandleA(names[i]);
        if (!module) continue;
        g_glfwApi.getCurrentContext =
            (PFN_glfwGetCurrentContext)GetProcAddress(module, "glfwGetCurrentContext");
        g_glfwApi.getKey = (PFN_glfwGetKey)GetProcAddress(module, "glfwGetKey");
        if (g_glfwApi.getCurrentContext && g_glfwApi.getKey) break;
    }
#else
    g_glfwApi.sdlInput = true; // Use the game-frame key snapshot.
#endif
    return g_glfwApi;
}

// GLFW / InputConstants key value -> Windows virtual-key code. Copied from the
// bridge's proven mapping so SDL3 26.3 bound-key reads keep the same fallback.
int GlfwKeyToVirtualKey(int key) {
    if ((key >= 'A' && key <= 'Z') || (key >= '0' && key <= '9')) return key;
    if (key >= 290 && key <= 313) return VK_F1 + (key - 290);
    if (key >= 320 && key <= 329) return VK_NUMPAD0 + (key - 320);
    switch (key) {
    case 32:  return VK_SPACE;
    case 39:  return VK_OEM_7;
    case 44:  return VK_OEM_COMMA;
    case 45:  return VK_OEM_MINUS;
    case 46:  return VK_OEM_PERIOD;
    case 47:  return VK_OEM_2;
    case 59:  return VK_OEM_1;
    case 61:  return VK_OEM_PLUS;
    case 91:  return VK_OEM_4;
    case 92:  return VK_OEM_5;
    case 93:  return VK_OEM_6;
    case 96:  return VK_OEM_3;
    case 256: return VK_ESCAPE;
    case 257: return VK_RETURN;
    case 258: return VK_TAB;
    case 259: return VK_BACK;
    case 260: return VK_INSERT;
    case 261: return VK_DELETE;
    case 262: return VK_RIGHT;
    case 263: return VK_LEFT;
    case 264: return VK_DOWN;
    case 265: return VK_UP;
    case 266: return VK_PRIOR;
    case 267: return VK_NEXT;
    case 268: return VK_HOME;
    case 269: return VK_END;
    case 280: return VK_CAPITAL;
    case 281: return VK_SCROLL;
    case 282: return VK_NUMLOCK;
    case 283: return VK_SNAPSHOT;
    case 284: return VK_PAUSE;
    case 330: return VK_DECIMAL;
    case 331: return VK_DIVIDE;
    case 332: return VK_MULTIPLY;
    case 333: return VK_SUBTRACT;
    case 334: return VK_ADD;
    case 335: return VK_RETURN;
    case 336: return VK_OEM_PLUS;
    case 161: return VK_OEM_102;
    case 162: return VK_OEM_102;
    case 340: return VK_LSHIFT;
    case 341: return VK_LCONTROL;
    case 342: return VK_LMENU;
    case 343: return VK_LWIN;
    case 344: return VK_RSHIFT;
    case 345: return VK_RCONTROL;
    case 346: return VK_RMENU;
    case 347: return VK_RWIN;
    case 348: return VK_APPS;
    default:  return 0;
    }
}

int QuerySdlBoundKeyDown(int glfwKey) {
    const int vk = GlfwKeyToVirtualKey(glfwKey);
    if (!vk) return -1;
    return (GetAsyncKeyState(vk) & 0x8000) != 0 ? 1 : 0;
}

void DeleteGlobal(JNIEnv* env, jclass& cls) {
    if (env && cls) env->DeleteGlobalRef(cls);
    cls = nullptr;
}

jclass LoadClass(JNIEnv* env, jobject classLoader, const char* dotName, const char* slashName) {
    if (!env || !dotName) return nullptr;
    if (classLoader) {
        jclass loaderCls = env->FindClass("java/lang/ClassLoader");
        if (loaderCls) {
            jmethodID load = env->GetMethodID(loaderCls, "loadClass",
                "(Ljava/lang/String;)Ljava/lang/Class;");
            if (load) {
                jstring name = env->NewStringUTF(dotName);
                if (name) {
                    jclass cls = (jclass)env->CallObjectMethod(classLoader, load, name);
                    env->DeleteLocalRef(name);
                    if (env->ExceptionCheck()) {
                        env->ExceptionClear();
                        cls = nullptr;
                    }
                    env->DeleteLocalRef(loaderCls);
                    if (cls) return cls;
                } else {
                    if (env->ExceptionCheck()) env->ExceptionClear();
                    env->DeleteLocalRef(loaderCls);
                }
            } else {
                if (env->ExceptionCheck()) env->ExceptionClear();
                env->DeleteLocalRef(loaderCls);
            }
        } else if (env->ExceptionCheck()) {
            env->ExceptionClear();
        }
    }
    jclass cls = env->FindClass(slashName);
    if (env->ExceptionCheck()) {
        env->ExceptionClear();
        cls = nullptr;
    }
    return cls;
}

std::string ClassName(JNIEnv* env, jclass cls) {
    if (!env || !cls) return std::string();
    jclass classCls = env->FindClass("java/lang/Class");
    if (!classCls) {
        if (env->ExceptionCheck()) env->ExceptionClear();
        return std::string();
    }
    jmethodID getName = env->GetMethodID(classCls, "getName", "()Ljava/lang/String;");
    if (!getName) {
        if (env->ExceptionCheck()) env->ExceptionClear();
        env->DeleteLocalRef(classCls);
        return std::string();
    }
    jstring text = (jstring)env->CallObjectMethod(cls, getName);
    if (env->ExceptionCheck() || !text) {
        if (env->ExceptionCheck()) env->ExceptionClear();
        env->DeleteLocalRef(classCls);
        return std::string();
    }
    const char* utf = env->GetStringUTFChars(text, nullptr);
    std::string out = utf ? utf : "";
    if (utf) env->ReleaseStringUTFChars(text, utf);
    env->DeleteLocalRef(text);
    env->DeleteLocalRef(classCls);
    return out;
}

std::string ObjectClassName(JNIEnv* env, jobject obj) {
    if (!env || !obj) return std::string();
    jclass cls = env->GetObjectClass(obj);
    if (!cls) {
        if (env->ExceptionCheck()) env->ExceptionClear();
        return std::string();
    }
    std::string name = ClassName(env, cls);
    env->DeleteLocalRef(cls);
    return name;
}

std::string ReadJavaString(JNIEnv* env, jstring value) {
    if (!env || !value) return std::string();
    const char* utf = env->GetStringUTFChars(value, nullptr);
    std::string out = utf ? utf : "";
    if (utf) env->ReleaseStringUTFChars(value, utf);
    return out;
}

jobject GetPlayer(JNIEnv* env, jobject mcInstance, Mc121Cache& c) {
    if (!env || !mcInstance) return nullptr;
    jclass mcCls = env->GetObjectClass(mcInstance);
    if (!mcCls) {
        if (env->ExceptionCheck()) env->ExceptionClear();
        return nullptr;
    }
    lc::EnsureFieldIDAnySig(env, mcCls, &c.playerField,
        {"player", "field_1724", "f_91074_"},
        {"Lnet/minecraft/client/player/LocalPlayer;",
         "Lnet/minecraft/class_746;",
         "Lnet/minecraft/world/entity/player/Player;"});
    env->DeleteLocalRef(mcCls);
    if (!c.playerField) return nullptr;
    jobject player = env->GetObjectField(mcInstance, c.playerField);
    if (env->ExceptionCheck() || !player) {
        if (env->ExceptionCheck()) env->ExceptionClear();
        return nullptr;
    }
    return player;
}

void EnsureEntityMethods(JNIEnv* env, jobject player, Mc121Cache& c) {
    if (!env || !player) return;
    jclass cls = env->GetObjectClass(player);
    if (!cls) {
        if (env->ExceptionCheck()) env->ExceptionClear();
        return;
    }
    lc::EnsureMethodID(env, cls, &c.getX, {"getX", "method_23317"}, "()D");
    lc::EnsureMethodID(env, cls, &c.getY, {"getY", "method_23318"}, "()D");
    lc::EnsureMethodID(env, cls, &c.getZ, {"getZ", "method_23321"}, "()D");
    lc::EnsureMethodID(env, cls, &c.getEyeY,
        {"getEyeY", "method_23320", "m_23320_"}, "()D");
    lc::EnsureMethodID(env, cls, &c.getYaw,
        {"getYRot", "getYaw", "method_36454", "method_5669"}, "()F");
    lc::EnsureMethodID(env, cls, &c.getPitch,
        {"getXRot", "getPitch", "method_36455", "method_5667"}, "()F");
    lc::EnsureMethodID(env, cls, &c.isOnGround,
        {"onGround", "isOnGround", "method_24828"}, "()Z");
    lc::EnsureFieldID(env, cls, &c.hurtTime,
        {"field_6235", "hurtTime", "f_20916_"}, "I");
    lc::EnsureFieldID(env, cls, &c.tick,
        {"field_6012", "tickCount", "age"}, "I");
    lc::EnsureMethodID(env, cls, &c.isSprinting,
        {"method_5624", "isSprinting"}, "()Z");
    env->DeleteLocalRef(cls);
}

jobject GetInventory(JNIEnv* env, jobject player, Mc121Cache& c) {
    if (!env || !player) return nullptr;
    EnsureEntityMethods(env, player, c);
    if (!c.getInventory && !c.inventoryField) {
        jclass cls = env->GetObjectClass(player);
        if (cls) {
            lc::EnsureMethodIDAnySig(env, cls, &c.getInventory,
                {"method_31548", "getInventory", "m_150109_"},
                {"()Lnet/minecraft/class_1661;",
                 "()Lnet/minecraft/world/entity/player/Inventory;",
                 "()Lnet/minecraft/entity/player/PlayerInventory;"});
            lc::EnsureFieldIDAnySig(env, cls, &c.inventoryField,
                {"field_7514", "inventory", "f_36095_"},
                {"Lnet/minecraft/class_1661;",
                 "Lnet/minecraft/world/entity/player/Inventory;",
                 "Lnet/minecraft/entity/player/PlayerInventory;"});
            env->DeleteLocalRef(cls);
        } else if (env->ExceptionCheck()) {
            env->ExceptionClear();
        }
    }
    jobject inventory = nullptr;
    if (c.getInventory) {
        inventory = env->CallObjectMethod(player, c.getInventory);
        if (env->ExceptionCheck()) {
            env->ExceptionClear();
            if (inventory) env->DeleteLocalRef(inventory);
            inventory = nullptr;
        }
    }
    if (!inventory && c.inventoryField) {
        // Yarn/Mojmap runtimes without the getter still expose the player's
        // inventory field (the old AutoTool mapping fell back to it).
        inventory = env->GetObjectField(player, c.inventoryField);
        if (env->ExceptionCheck()) {
            env->ExceptionClear();
            if (inventory) env->DeleteLocalRef(inventory);
            inventory = nullptr;
        }
    }
    return inventory;
}

void EnsureInventoryMethods(JNIEnv* env, jobject inventory, Mc121Cache& c) {
    if (!env || !inventory) return;
    jclass cls = env->GetObjectClass(inventory);
    if (!cls) {
        if (env->ExceptionCheck()) env->ExceptionClear();
        return;
    }
    lc::EnsureMethodIDAnySig(env, cls, &c.inventoryGetItem,
        {"method_5438", "getItem", "getStack", "m_8020_", "getStackInSlot"},
        {"(I)Lnet/minecraft/class_1799;",
         "(I)Lnet/minecraft/world/item/ItemStack;",
         "(I)Lnet/minecraft/item/ItemStack;"});
    lc::EnsureFieldID(env, cls, &c.selectedSlotField,
        {"field_7545", "selected", "selectedSlot", "f_35977_"}, "I");
    lc::EnsureMethodID(env, cls, &c.getSelectedSlot,
        {"getSelectedSlot", "method_67532"}, "()I");
    lc::EnsureMethodID(env, cls, &c.setSelectedSlot,
        {"setSelectedSlot", "method_61496"}, "(I)V");
    env->DeleteLocalRef(cls);
}

bool ReadSelectedSlotLocked(JNIEnv* env, Mc121Cache& c, jobject inventory, int& out) {
    EnsureInventoryMethods(env, inventory, c);
    if (c.getSelectedSlot) {
        jint slot = env->CallIntMethod(inventory, c.getSelectedSlot);
        if (!env->ExceptionCheck()) {
            out = static_cast<int>(slot);
            return true;
        }
        env->ExceptionClear();
    }
    if (c.selectedSlotField) {
        jint slot = env->GetIntField(inventory, c.selectedSlotField);
        if (!env->ExceptionCheck()) {
            out = static_cast<int>(slot);
            return true;
        }
        env->ExceptionClear();
    }
    return false;
}

jobject GetOptions(JNIEnv* env, jobject mcInstance, Mc121Cache& c) {
    if (!env || !mcInstance) return nullptr;
    if (!c.optionsField) {
        jclass mcCls = env->GetObjectClass(mcInstance);
        if (mcCls) {
            lc::EnsureFieldIDAnySig(env, mcCls, &c.optionsField,
                {"options", "field_1690"},
                {"Lnet/minecraft/client/Options;", "Lnet/minecraft/class_315;"});
            env->DeleteLocalRef(mcCls);
        } else if (env->ExceptionCheck()) {
            env->ExceptionClear();
        }
    }
    if (!c.optionsField) return nullptr;
    jobject options = env->GetObjectField(mcInstance, c.optionsField);
    if (env->ExceptionCheck() || !options) {
        if (env->ExceptionCheck()) env->ExceptionClear();
        return nullptr;
    }
    return options;
}

jobject GetBoundKey(JNIEnv* env, jobject mcInstance, Mc121Cache& c, BoundKey key) {
    if (!env || !mcInstance) return nullptr;
    jobject options = GetOptions(env, mcInstance, c);
    if (!options) return nullptr;
    jclass optionsCls = env->GetObjectClass(options);
    if (!optionsCls) {
        if (env->ExceptionCheck()) env->ExceptionClear();
        env->DeleteLocalRef(options);
        return nullptr;
    }
    jfieldID* field = nullptr;
    switch (key) {
    case BoundKey::Forward:
        field = &c.forwardKeyField;
        lc::EnsureFieldIDAnySig(env, optionsCls, field,
            {"forwardKey", "keyUp", "keyForward", "field_1894"},
            {"Lnet/minecraft/client/KeyMapping;",
             "Lnet/minecraft/client/option/KeyBinding;",
             "Lnet/minecraft/class_304;"});
        break;
    case BoundKey::Back:
        field = &c.backKeyField;
        lc::EnsureFieldIDAnySig(env, optionsCls, field,
            {"backKey", "keyDown", "field_1881", "f_92087_"},
            {"Lnet/minecraft/client/KeyMapping;",
             "Lnet/minecraft/client/option/KeyBinding;",
             "Lnet/minecraft/class_304;"});
        break;
    case BoundKey::Jump:
        field = &c.jumpKeyField;
        lc::EnsureFieldIDAnySig(env, optionsCls, field,
            {"jumpKey", "keyJump", "field_1903"},
            {"Lnet/minecraft/client/KeyMapping;",
             "Lnet/minecraft/client/option/KeyBinding;",
             "Lnet/minecraft/class_304;"});
        break;
    case BoundKey::Sneak:
        field = &c.sneakKeyField;
        lc::EnsureFieldIDAnySig(env, optionsCls, field,
            {"sneakKey", "keyShift", "field_1832"},
            {"Lnet/minecraft/client/KeyMapping;",
             "Lnet/minecraft/client/option/KeyBinding;",
             "Lnet/minecraft/class_304;"});
        break;
    case BoundKey::Sprint:
        field = &c.sprintKeyField;
        lc::EnsureFieldIDAnySig(env, optionsCls, field,
            {"sprintKey", "keySprint", "field_1867", "f_92083_"},
            {"Lnet/minecraft/client/KeyMapping;",
             "Lnet/minecraft/client/option/KeyBinding;",
             "Lnet/minecraft/class_304;"});
        break;
    default:
        break;
    }
    env->DeleteLocalRef(optionsCls);
    if (!field || !*field) {
        env->DeleteLocalRef(options);
        return nullptr;
    }
    jobject binding = env->GetObjectField(options, *field);
    if (env->ExceptionCheck() || !binding) {
        if (env->ExceptionCheck()) env->ExceptionClear();
        env->DeleteLocalRef(options);
        return nullptr;
    }
    env->DeleteLocalRef(options);
    return binding;
}

jobject ReadBoundKeyObject(JNIEnv* env, jobject key, Mc121Cache& c) {
    if (!env || !key) return nullptr;
    jobject inputKey = nullptr;
    if (c.keyGetBoundKey) {
        inputKey = env->CallObjectMethod(key, c.keyGetBoundKey);
        if (env->ExceptionCheck()) {
            env->ExceptionClear();
            if (inputKey) env->DeleteLocalRef(inputKey);
            inputKey = nullptr;
        }
    }
    if (!inputKey && c.boundKeyField) {
        // Mojmap 26.3 exposes KeyMapping.key directly; Yarn names the value
        // boundKey. Prefer the method when available, fall through to the field.
        inputKey = env->GetObjectField(key, c.boundKeyField);
        if (env->ExceptionCheck()) {
            env->ExceptionClear();
            if (inputKey) env->DeleteLocalRef(inputKey);
            return nullptr;
        }
    }
    return inputKey;
}

void EnsureKeyMapping(JNIEnv* env, jobject key, Mc121Cache& c) {
    if (!env || !key) return;
    const bool needed = !c.keySetPressed || !c.keyIsDown || !c.keyGetBoundKey ||
        !c.boundKeyField || !c.inputKeyGetCode;
    if (!needed) return;
    const DWORD nowMs = GetTickCount();
    if (c.keyMappingLastResolveMs != 0 &&
        nowMs - c.keyMappingLastResolveMs < 2000) {
        return;
    }
    if (!c.keySetPressed || !c.keyIsDown || !c.keyGetBoundKey || !c.boundKeyField ||
        !c.inputKeyGetCode) {
        jclass keyCls = env->GetObjectClass(key);
        if (!keyCls) {
            if (env->ExceptionCheck()) env->ExceptionClear();
            return;
        }
        lc::EnsureMethodID(env, keyCls, &c.keySetPressed,
            {"setDown", "setPressed", "method_23481"}, "(Z)V");
        lc::EnsureMethodID(env, keyCls, &c.keyIsDown,
            {"isDown", "isPressed", "method_1434"}, "()Z");
        lc::EnsureMethodIDAnySig(env, keyCls, &c.keyGetBoundKey,
            {"getKey", "getBoundKey", "method_1429"},
            {"()Lcom/mojang/blaze3d/platform/InputConstants$Key;",
             "()Lnet/minecraft/client/util/InputUtil$Key;",
             "()Lnet/minecraft/class_3675$class_306;"});
        if (!c.boundKeyField) {
            lc::EnsureFieldIDAnySig(env, keyCls, &c.boundKeyField,
                {"boundKey", "key"},
                {"Lcom/mojang/blaze3d/platform/InputConstants$Key;",
                 "Lnet/minecraft/client/util/InputUtil$Key;",
                 "Lnet/minecraft/class_3675$class_306;"});
        }
        env->DeleteLocalRef(keyCls);
    }
    if (!c.inputKeyGetCode && (c.keyGetBoundKey || c.boundKeyField)) {
        jobject inputKey = ReadBoundKeyObject(env, key, c);
        if (inputKey) {
            jclass inputCls = env->GetObjectClass(inputKey);
            if (inputCls) {
                lc::EnsureMethodID(env, inputCls, &c.inputKeyGetCode,
                    {"getValue", "getCode", "method_1444"}, "()I");
                env->DeleteLocalRef(inputCls);
            } else if (env->ExceptionCheck()) {
                env->ExceptionClear();
            }
            env->DeleteLocalRef(inputKey);
        }
    }
    const bool resolved = c.keySetPressed && c.keyIsDown && c.keyGetBoundKey &&
        c.boundKeyField && c.inputKeyGetCode;
    c.keyMappingLastResolveMs = resolved ? 0 : (nowMs != 0 ? nowMs : 1);
}

bool ReadBoundKeyCode(JNIEnv* env, jobject key, Mc121Cache& c, int& out) {
    if (!env || !key) return false;
    EnsureKeyMapping(env, key, c);
    if (!c.inputKeyGetCode) return false;
    jobject inputKey = ReadBoundKeyObject(env, key, c);
    if (!inputKey) return false;
    jint code = env->CallIntMethod(inputKey, c.inputKeyGetCode);
    const bool ok = !env->ExceptionCheck();
    if (!ok) env->ExceptionClear();
    env->DeleteLocalRef(inputKey);
    if (!ok) return false;
    out = static_cast<int>(code);
    return true;
}

bool ToggleOptionEnabled(JNIEnv* env, jobject options, Mc121Cache& c, bool sprint) {
    if (!env || !options) return false;
    jmethodID* getter = sprint ? &c.toggleSprintGetter : &c.toggleCrouchGetter;
    jfieldID* field = sprint ? &c.toggleSprintField : &c.toggleCrouchField;
    const char* name = sprint ? "toggleSprint" : "toggleCrouch";
    if (!*getter && !*field) {
        jclass optionsCls = env->GetObjectClass(options);
        if (!optionsCls) {
            if (env->ExceptionCheck()) env->ExceptionClear();
            return false;
        }
        lc::EnsureMethodIDAnySig(env, optionsCls, getter, {name},
            {"()Lnet/minecraft/client/OptionInstance;"});
        if (!*getter) {
            lc::EnsureFieldIDAnySig(env, optionsCls, field, {name},
                {"Lnet/minecraft/client/OptionInstance;"});
        }
        env->DeleteLocalRef(optionsCls);
    }
    jobject option = nullptr;
    if (*getter) {
        option = env->CallObjectMethod(options, *getter);
    } else if (*field) {
        option = env->GetObjectField(options, *field);
    }
    if (env->ExceptionCheck()) {
        env->ExceptionClear();
        option = nullptr;
    }
    if (!option) return false;
    if (!c.optionGet) {
        jclass optionCls = env->GetObjectClass(option);
        if (optionCls) {
            lc::EnsureMethodID(env, optionCls, &c.optionGet,
                {"get", "method_41753"}, "()Ljava/lang/Object;");
            env->DeleteLocalRef(optionCls);
        } else if (env->ExceptionCheck()) {
            env->ExceptionClear();
        }
    }
    if (!c.booleanValue) {
        jclass boolCls = env->FindClass("java/lang/Boolean");
        if (boolCls) {
            lc::EnsureMethodID(env, boolCls, &c.booleanValue,
                {"booleanValue"}, "()Z");
            env->DeleteLocalRef(boolCls);
        } else if (env->ExceptionCheck()) {
            env->ExceptionClear();
        }
    }
    bool result = false;
    if (c.optionGet && c.booleanValue) {
        jobject value = env->CallObjectMethod(option, c.optionGet);
        if (env->ExceptionCheck()) {
            env->ExceptionClear();
            value = nullptr;
        }
        if (value) {
            jboolean enabled = env->CallBooleanMethod(value, c.booleanValue);
            if (env->ExceptionCheck()) {
                env->ExceptionClear();
            } else {
                result = enabled == JNI_TRUE;
            }
            env->DeleteLocalRef(value);
        }
    }
    env->DeleteLocalRef(option);
    return result;
}

bool JumpPhysicallyDown121(JNIEnv* env, jobject key, Mc121Cache& c) {
    if (env && key) {
        int code = -1;
        const bool haveCode = ReadBoundKeyCode(env, key, c, code);
        GlfwInputApi& api = InputApi();
        if (haveCode && code >= 0 && api.sdlInput) {
            const int down = QuerySdlBoundKeyDown(code);
            if (down >= 0) return down == 1;
        }
        if (haveCode && code >= 0 && api.getCurrentContext && api.getKey) {
            void* win = api.getCurrentContext();
            if (win) return api.getKey(win, code) == kGlfwPress;
        }
    }
    // VK_SPACE is only the failed-lookup fallback; a resolved released jump
    // binding must remain released even when the physical space bar is held.
    return (GetAsyncKeyState(VK_SPACE) & 0x8000) != 0;
}

bool ForwardPhysicallyDown121(JNIEnv* env, jobject mcInstance, Mc121Cache& c) {
    jobject key = GetBoundKey(env, mcInstance, c, BoundKey::Forward);
    bool resolved = false;
    bool down = false;
    if (key) {
        int code = -1;
        const bool haveCode = ReadBoundKeyCode(env, key, c, code);
        GlfwInputApi& api = InputApi();
        if (haveCode && code >= 0 && api.sdlInput) {
            const int sdlDown = QuerySdlBoundKeyDown(code);
            if (sdlDown >= 0) {
                down = sdlDown == 1;
                resolved = true;
            }
        }
        if (!resolved && haveCode && code >= 0 && api.getCurrentContext && api.getKey) {
            void* win = api.getCurrentContext();
            if (win) {
                down = api.getKey(win, code) == kGlfwPress;
                resolved = true;
            }
        }
        env->DeleteLocalRef(key);
    }
    if (!resolved) down = (GetAsyncKeyState('W') & 0x8000) != 0;
    return down;
}

bool BackPhysicallyDown121(JNIEnv* env, jobject mcInstance, Mc121Cache& c) {
    jobject key = GetBoundKey(env, mcInstance, c, BoundKey::Back);
    bool resolved = false;
    bool down = false;
    if (key) {
        int code = -1;
        const bool haveCode = ReadBoundKeyCode(env, key, c, code);
        GlfwInputApi& api = InputApi();
        if (haveCode && code >= 0 && api.sdlInput) {
            const int sdlDown = QuerySdlBoundKeyDown(code);
            if (sdlDown >= 0) {
                down = sdlDown == 1;
                resolved = true;
            }
        }
        if (!resolved && haveCode && code >= 0 && api.getCurrentContext && api.getKey) {
            void* win = api.getCurrentContext();
            if (win) {
                down = api.getKey(win, code) == kGlfwPress;
                resolved = true;
            }
        }
        env->DeleteLocalRef(key);
    }
    if (!resolved) down = (GetAsyncKeyState('S') & 0x8000) != 0;
    return down;
}

bool SneakPhysicallyDown121(JNIEnv* env, jobject mcInstance, Mc121Cache& c) {
    jobject key = GetBoundKey(env, mcInstance, c, BoundKey::Sneak);
    bool resolved = false;
    bool down = false;
    if (key) {
        int code = -1;
        const bool haveCode = ReadBoundKeyCode(env, key, c, code);
        GlfwInputApi& api = InputApi();
        if (haveCode && code >= 0 && api.sdlInput) {
            const int sdlDown = QuerySdlBoundKeyDown(code);
            if (sdlDown >= 0) {
                down = sdlDown == 1;
                resolved = true;
            }
        }
        if (!resolved && haveCode && code >= 0 && api.getCurrentContext && api.getKey) {
            void* win = api.getCurrentContext();
            if (win) {
                down = api.getKey(win, code) == kGlfwPress;
                resolved = true;
            }
        }
        env->DeleteLocalRef(key);
    }
    if (!resolved) down = (GetAsyncKeyState(VK_SHIFT) & 0x8000) != 0;
    return down;
}

bool SprintPhysicallyDown121(JNIEnv* env, jobject mcInstance, Mc121Cache& c) {
    jobject key = GetBoundKey(env, mcInstance, c, BoundKey::Sprint);
    bool resolved = false;
    bool down = false;
    if (key) {
        int code = -1;
        const bool haveCode = ReadBoundKeyCode(env, key, c, code);
        GlfwInputApi& api = InputApi();
        if (haveCode && code >= 0 && api.sdlInput) {
            const int sdlDown = QuerySdlBoundKeyDown(code);
            if (sdlDown >= 0) {
                down = sdlDown == 1;
                resolved = true;
            }
        }
        if (!resolved && haveCode && code >= 0 && api.getCurrentContext && api.getKey) {
            void* win = api.getCurrentContext();
            if (win) {
                down = api.getKey(win, code) == kGlfwPress;
                resolved = true;
            }
        }
        env->DeleteLocalRef(key);
    }
    if (!resolved) down = (GetAsyncKeyState('W') & 0x8000) != 0;
    return down;
}

bool SelectedSlotLocked(JNIEnv* env, jobject mcInstance, Mc121Cache& c, int& out) {
    jobject player = GetPlayer(env, mcInstance, c);
    if (!player) return false;
    jobject inventory = GetInventory(env, player, c);
    env->DeleteLocalRef(player);
    if (!inventory) return false;
    const bool ok = ReadSelectedSlotLocked(env, c, inventory, out);
    env->DeleteLocalRef(inventory);
    return ok;
}

bool SelectSlotFieldLocked(JNIEnv* env, jobject mcInstance, Mc121Cache& c, int slot) {
    if (slot < 0 || slot > 8) return false;
    jobject player = GetPlayer(env, mcInstance, c);
    if (!player) return false;
    jobject inventory = GetInventory(env, player, c);
    env->DeleteLocalRef(player);
    if (!inventory) return false;
    EnsureInventoryMethods(env, inventory, c);
    bool ok = false;
    if (c.selectedSlotField) {
        env->SetIntField(inventory, c.selectedSlotField, static_cast<jint>(slot));
        ok = !env->ExceptionCheck();
        if (!ok) env->ExceptionClear();
    }
    env->DeleteLocalRef(inventory);
    return ok;
}

bool EnsureBlockQuery(JNIEnv* env, jobject classLoader, Mc121Cache& c) {
    if (!c.blockPosClass) {
        const char* names[] = {
            "net.minecraft.class_2338",
            "net.minecraft.core.BlockPos",
            "net.minecraft.util.math.BlockPos",
            nullptr
        };
        const char* slashNames[] = {
            "net/minecraft/class_2338",
            "net/minecraft/core/BlockPos",
            "net/minecraft/util/math/BlockPos",
            nullptr
        };
        for (int i = 0; names[i] && !c.blockPosClass; ++i) {
            jclass cls = LoadClass(env, classLoader, names[i], slashNames[i]);
            if (cls) {
                c.blockPosClass = (jclass)env->NewGlobalRef(cls);
                env->DeleteLocalRef(cls);
            }
        }
    }
    if (c.blockPosClass && !c.blockPosCtor) {
        c.blockPosCtor = env->GetMethodID(c.blockPosClass, "<init>", "(III)V");
        if (env->ExceptionCheck()) {
            env->ExceptionClear();
            c.blockPosCtor = nullptr;
        }
    }
    return c.blockPosClass && c.blockPosCtor;
}

void ResolveWorldFieldByReflection(JNIEnv* env, jobject mcInstance, Mc121Cache& c) {
    if (!env || !mcInstance || c.worldField) return;
    jclass mcCls = env->GetObjectClass(mcInstance);
    if (!mcCls) {
        if (env->ExceptionCheck()) env->ExceptionClear();
        return;
    }
    jclass cCls = env->FindClass("java/lang/Class");
    jclass cFld = env->FindClass("java/lang/reflect/Field");
    jmethodID getFields = cCls ? env->GetMethodID(cCls, "getDeclaredFields",
        "()[Ljava/lang/reflect/Field;") : nullptr;
    jmethodID getType = cFld ? env->GetMethodID(cFld, "getType", "()Ljava/lang/Class;") : nullptr;
    jmethodID getName = cFld ? env->GetMethodID(cFld, "getName", "()Ljava/lang/String;") : nullptr;
    if (env->ExceptionCheck()) {
        env->ExceptionClear();
        getFields = nullptr;
    }
    if (getFields && getType && getName) {
        jobjectArray fields = (jobjectArray)env->CallObjectMethod(mcCls, getFields);
        if (env->ExceptionCheck()) {
            env->ExceptionClear();
            fields = nullptr;
        }
        if (fields) {
            const jsize count = env->GetArrayLength(fields);
            for (jsize i = 0; i < count && !c.worldField; ++i) {
                jobject field = env->GetObjectArrayElement(fields, i);
                if (!field) continue;
                jclass type = (jclass)env->CallObjectMethod(field, getType);
                if (env->ExceptionCheck()) {
                    env->ExceptionClear();
                    type = nullptr;
                }
                const std::string typeName = type ? ClassName(env, type) : "";
                if (type) env->DeleteLocalRef(type);
                if (typeName.find("ClientLevel") == std::string::npos &&
                    typeName.find("ClientWorld") == std::string::npos &&
                    typeName.find("class_638") == std::string::npos &&
                    typeName.find("class_1937") == std::string::npos) {
                    env->DeleteLocalRef(field);
                    continue;
                }
                jstring name = (jstring)env->CallObjectMethod(field, getName);
                if (env->ExceptionCheck()) {
                    env->ExceptionClear();
                    name = nullptr;
                }
                if (name) {
                    std::string fieldName = ReadJavaString(env, name);
                    env->DeleteLocalRef(name);
                    if (!fieldName.empty()) {
                        std::string sig = "L" + typeName + ";";
                        for (size_t si = 0; si < sig.size(); ++si) {
                            if (sig[si] == '.') sig[si] = '/';
                        }
                        c.worldField = env->GetFieldID(mcCls, fieldName.c_str(), sig.c_str());
                        if (env->ExceptionCheck()) {
                            env->ExceptionClear();
                            c.worldField = nullptr;
                        }
                    }
                }
                env->DeleteLocalRef(field);
            }
            env->DeleteLocalRef(fields);
        }
    }
    if (cCls) env->DeleteLocalRef(cCls);
    if (cFld) env->DeleteLocalRef(cFld);
    env->DeleteLocalRef(mcCls);
}

bool SolidQueryLocked(JNIEnv* env, jobject mcInstance, Mc121Cache& c,
                      double x, double y, double z) {
    if (!env || !mcInstance) return false;
    if (!c.worldField) {
        jclass mcCls = env->GetObjectClass(mcInstance);
        if (mcCls) {
            lc::EnsureFieldIDAnySig(env, mcCls, &c.worldField,
                {"field_1687", "world", "level", "f_91073_"},
                {"Lnet/minecraft/class_638;",
                 "Lnet/minecraft/client/multiplayer/ClientLevel;",
                 "Lnet/minecraft/client/world/ClientWorld;",
                 "Lnet/minecraft/world/level/Level;"});
            env->DeleteLocalRef(mcCls);
        } else if (env->ExceptionCheck()) {
            env->ExceptionClear();
        }
        if (!c.worldField) ResolveWorldFieldByReflection(env, mcInstance, c);
    }
    if (!c.worldField) return false;
    jobject world = env->GetObjectField(mcInstance, c.worldField);
    if (env->ExceptionCheck() || !world) {
        if (env->ExceptionCheck()) env->ExceptionClear();
        return false;
    }
    if (!EnsureBlockQuery(env, nullptr, c)) {
        env->DeleteLocalRef(world);
        return false;
    }
    if (!c.worldGetBlockState) {
        jclass worldCls = env->GetObjectClass(world);
        if (worldCls) {
            lc::EnsureMethodIDAnySig(env, worldCls, &c.worldGetBlockState,
                {"getBlockState", "method_8320"},
                {"(Lnet/minecraft/core/BlockPos;)Lnet/minecraft/world/level/block/state/BlockState;",
                 "(Lnet/minecraft/class_2338;)Lnet/minecraft/class_2680;",
                 "(Lnet/minecraft/util/math/BlockPos;)Lnet/minecraft/block/BlockState;"});
            env->DeleteLocalRef(worldCls);
        } else if (env->ExceptionCheck()) {
            env->ExceptionClear();
        }
    }
    if (!c.worldGetBlockState) {
        env->DeleteLocalRef(world);
        return false;
    }
    jobject pos = env->NewObject(c.blockPosClass, c.blockPosCtor,
        static_cast<jint>(std::floor(x)),
        static_cast<jint>(std::floor(y)),
        static_cast<jint>(std::floor(z)));
    if (env->ExceptionCheck() || !pos) {
        if (env->ExceptionCheck()) env->ExceptionClear();
        env->DeleteLocalRef(world);
        return false;
    }
    jobject state = env->CallObjectMethod(world, c.worldGetBlockState, pos);
    env->DeleteLocalRef(pos);
    env->DeleteLocalRef(world);
    if (env->ExceptionCheck() || !state) {
        if (env->ExceptionCheck()) env->ExceptionClear();
        return false;
    }
    if (!c.blockStateIsAir) {
        jclass stateCls = env->GetObjectClass(state);
        if (stateCls) {
            lc::EnsureMethodID(env, stateCls, &c.blockStateIsAir,
                {"isAir", "method_26215"}, "()Z");
            env->DeleteLocalRef(stateCls);
        } else if (env->ExceptionCheck()) {
            env->ExceptionClear();
        }
    }
    bool solid = false;
    if (c.blockStateIsAir) {
        jboolean isAir = env->CallBooleanMethod(state, c.blockStateIsAir);
        if (env->ExceptionCheck()) {
            env->ExceptionClear();
            solid = false;
        } else {
            solid = isAir != JNI_TRUE;
        }
    }
    env->DeleteLocalRef(state);
    return solid;
}

} // namespace

namespace {

void DeleteGlobalObject(JNIEnv* env, jobject& obj) {
    if (env && obj) env->DeleteGlobalRef(obj);
    obj = nullptr;
}

jclass LoadClassCandidates(JNIEnv* env, jobject classLoader,
                           std::initializer_list<const char*> dotNames) {
    if (!env) return nullptr;
    for (const char* dot : dotNames) {
        if (!dot) continue;
        std::string slash = dot;
        for (size_t i = 0; i < slash.size(); ++i) {
            if (slash[i] == '.') slash[i] = '/';
        }
        jclass cls = LoadClass(env, classLoader, dot, slash.c_str());
        if (env->ExceptionCheck()) env->ExceptionClear();
        if (cls) return cls;
    }
    return nullptr;
}

jclass LoadGlobalClassCandidates(JNIEnv* env, jobject classLoader,
                                 std::initializer_list<const char*> dotNames) {
    jclass local = LoadClassCandidates(env, classLoader, dotNames);
    if (!local) return nullptr;
    jclass global = (jclass)env->NewGlobalRef(local);
    env->DeleteLocalRef(local);
    if (env->ExceptionCheck()) env->ExceptionClear();
    return global;
}

std::string LowerString(const std::string& raw) {
    std::string out = raw;
    for (char& ch : out) ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
    return out;
}

bool ContainsHealingToken(const std::string& raw) {
    if (raw.empty()) return false;
    const std::string key = LowerString(raw);
    return key.find("healing") != std::string::npos ||
           key.find("regen") != std::string::npos ||
           key.find("health") != std::string::npos ||
           key.find("instant_health") != std::string::npos ||
           key.find("leczenie") != std::string::npos ||
           key.find("regeneracja") != std::string::npos ||
           key.find("uzdrowienie") != std::string::npos ||
           key.find("zdrowie") != std::string::npos;
}

// Reflection fallback for Minecraft object fields whose type name shifts across
// mappings (hit result, delta tracker). Matches a token against the runtime type
// name, then rebuilds the JNI field signature from that name.
void ResolveFieldByTypeTokens(JNIEnv* env, jobject instance, jfieldID* cache,
                              const char* const* tokens, int tokenCount) {
    if (!env || !instance || !cache || *cache) return;
    jclass ownerCls = env->GetObjectClass(instance);
    if (!ownerCls) {
        if (env->ExceptionCheck()) env->ExceptionClear();
        return;
    }
    jclass classCls = env->FindClass("java/lang/Class");
    jclass fieldCls = env->FindClass("java/lang/reflect/Field");
    if (!classCls || !fieldCls) {
        if (env->ExceptionCheck()) env->ExceptionClear();
        if (classCls) env->DeleteLocalRef(classCls);
        if (fieldCls) env->DeleteLocalRef(fieldCls);
        env->DeleteLocalRef(ownerCls);
        return;
    }
    jmethodID getFields = env->GetMethodID(classCls, "getDeclaredFields", "()[Ljava/lang/reflect/Field;");
    jmethodID getType = env->GetMethodID(fieldCls, "getType", "()Ljava/lang/Class;");
    jmethodID getName = env->GetMethodID(fieldCls, "getName", "()Ljava/lang/String;");
    if (env->ExceptionCheck()) {
        env->ExceptionClear();
        getFields = nullptr;
        getType = nullptr;
        getName = nullptr;
    }
    if (getFields && getType && getName) {
        jobjectArray fields = (jobjectArray)env->CallObjectMethod(ownerCls, getFields);
        if (env->ExceptionCheck()) {
            env->ExceptionClear();
            fields = nullptr;
        }
        if (fields) {
            const jsize count = env->GetArrayLength(fields);
            for (jsize i = 0; i < count && !*cache; ++i) {
                jobject field = env->GetObjectArrayElement(fields, i);
                if (!field) continue;
                jclass type = (jclass)env->CallObjectMethod(field, getType);
                if (env->ExceptionCheck()) {
                    env->ExceptionClear();
                    type = nullptr;
                }
                const std::string typeName = type ? ClassName(env, type) : std::string();
                if (type) env->DeleteLocalRef(type);
                bool match = false;
                for (int t = 0; t < tokenCount; ++t) {
                    const char* token = tokens[t];
                    if (token && typeName.find(token) != std::string::npos) {
                        match = true;
                        break;
                    }
                }
                if (match) {
                    jstring jName = (jstring)env->CallObjectMethod(field, getName);
                    if (env->ExceptionCheck()) {
                        env->ExceptionClear();
                        jName = nullptr;
                    }
                    if (jName) {
                        const std::string fieldName = ReadJavaString(env, jName);
                        env->DeleteLocalRef(jName);
                        if (!fieldName.empty()) {
                            std::string sig = "L" + typeName + ";";
                            for (size_t si = 0; si < sig.size(); ++si) {
                                if (sig[si] == '.') sig[si] = '/';
                            }
                            *cache = env->GetFieldID(ownerCls, fieldName.c_str(), sig.c_str());
                            if (env->ExceptionCheck()) {
                                env->ExceptionClear();
                                *cache = nullptr;
                            }
                        }
                    }
                }
                env->DeleteLocalRef(field);
            }
            env->DeleteLocalRef(fields);
        }
    }
    if (classCls) env->DeleteLocalRef(classCls);
    if (fieldCls) env->DeleteLocalRef(fieldCls);
    env->DeleteLocalRef(ownerCls);
}

void EnsureWorldField(JNIEnv* env, jobject mcInstance, Mc121Cache& c) {
    if (!env || !mcInstance || c.worldField) return;
    jclass mcCls = env->GetObjectClass(mcInstance);
    if (mcCls) {
        lc::EnsureFieldIDAnySig(env, mcCls, &c.worldField,
            {"field_1687", "world", "level", "f_91073_"},
            {"Lnet/minecraft/class_638;",
             "Lnet/minecraft/client/multiplayer/ClientLevel;",
             "Lnet/minecraft/client/world/ClientWorld;",
             "Lnet/minecraft/world/level/Level;"});
        env->DeleteLocalRef(mcCls);
    } else if (env->ExceptionCheck()) {
        env->ExceptionClear();
    }
    if (!c.worldField) ResolveWorldFieldByReflection(env, mcInstance, c);
}

jobject GetWorldObject(JNIEnv* env, jobject mcInstance, Mc121Cache& c) {
    EnsureWorldField(env, mcInstance, c);
    if (!c.worldField) return nullptr;
    jobject world = env->GetObjectField(mcInstance, c.worldField);
    if (env->ExceptionCheck() || !world) {
        if (env->ExceptionCheck()) env->ExceptionClear();
        return nullptr;
    }
    return world;
}

void EnsureWorldGetBlockState(JNIEnv* env, jobject world, Mc121Cache& c) {
    if (!env || !world || c.worldGetBlockState) return;
    jclass worldCls = env->GetObjectClass(world);
    if (worldCls) {
        lc::EnsureMethodIDAnySig(env, worldCls, &c.worldGetBlockState,
            {"getBlockState", "method_8320", "m_8055_"},
            {"(Lnet/minecraft/core/BlockPos;)Lnet/minecraft/world/level/block/state/BlockState;",
             "(Lnet/minecraft/class_2338;)Lnet/minecraft/class_2680;",
             "(Lnet/minecraft/util/math/BlockPos;)Lnet/minecraft/block/BlockState;"});
        env->DeleteLocalRef(worldCls);
    } else if (env->ExceptionCheck()) {
        env->ExceptionClear();
    }
}

void EnsureCrosshairField(JNIEnv* env, jobject mcInstance, Mc121Cache& c) {
    if (!env || !mcInstance || c.crosshairTargetField) return;
    jclass mcCls = env->GetObjectClass(mcInstance);
    if (mcCls) {
        lc::EnsureFieldIDAnySig(env, mcCls, &c.crosshairTargetField,
            {"field_1765", "hitResult", "crosshairTarget", "f_91077_"},
            {"Lnet/minecraft/class_239;",
             "Lnet/minecraft/world/phys/HitResult;",
             "Lnet/minecraft/util/hit/HitResult;"});
        env->DeleteLocalRef(mcCls);
    } else if (env->ExceptionCheck()) {
        env->ExceptionClear();
    }
    if (!c.crosshairTargetField) {
        static const char* const kTokens[] = {"HitResult", "class_239"};
        ResolveFieldByTypeTokens(env, mcInstance, &c.crosshairTargetField, kTokens, 2);
    }
}

void EnsureHitResultClasses(JNIEnv* env, jobject classLoader, Mc121Cache& c) {
    if (!env || c.hitResultClassesResolved) return;
    c.hitResultClassesResolved = true;
    if (!c.hitResultClass) {
        c.hitResultClass = LoadGlobalClassCandidates(env, classLoader, {
            "net.minecraft.class_239",
            "net.minecraft.world.phys.HitResult",
            "net.minecraft.util.hit.HitResult"});
    }
    if (!c.blockHitResultClass) {
        c.blockHitResultClass = LoadGlobalClassCandidates(env, classLoader, {
            "net.minecraft.class_3965",
            "net.minecraft.world.phys.BlockHitResult",
            "net.minecraft.util.hit.BlockHitResult"});
    }
    if (!c.entityHitResultClass) {
        c.entityHitResultClass = LoadGlobalClassCandidates(env, classLoader, {
            "net.minecraft.class_3966",
            "net.minecraft.world.phys.EntityHitResult",
            "net.minecraft.util.hit.EntityHitResult"});
    }
}

int HitResultOrdinalLocked(JNIEnv* env, jobject classLoader, Mc121Cache& c, jobject hitObj) {
    if (!env || !hitObj) return -1;
    EnsureHitResultClasses(env, classLoader, c);
    if (!c.hitResultGetType) {
        jclass hitCls = c.hitResultClass ? c.hitResultClass : env->GetObjectClass(hitObj);
        const bool localCls = c.hitResultClass == nullptr;
        if (hitCls) {
            lc::EnsureMethodIDAnySig(env, hitCls, &c.hitResultGetType,
                {"getType", "method_17783", "m_6662_"},
                {"()Lnet/minecraft/class_239$class_240;",
                 "()Lnet/minecraft/class_239$Type;",
                 "()Lnet/minecraft/world/phys/HitResult$Type;",
                 "()Lnet/minecraft/util/hit/HitResult$Type;",
                 "()Lnet/minecraft/client/renderer/HitResult$Type;"});
            if (localCls) env->DeleteLocalRef(hitCls);
        } else if (env->ExceptionCheck()) {
            env->ExceptionClear();
        }
    }
    if (c.hitResultGetType) {
        jobject typeObj = env->CallObjectMethod(hitObj, c.hitResultGetType);
        if (env->ExceptionCheck()) {
            env->ExceptionClear();
            typeObj = nullptr;
        }
        if (typeObj) {
            int ordinal = -1;
            if (!c.enumOrdinal || !c.enumName) {
                jclass enumCls = env->FindClass("java/lang/Enum");
                if (enumCls) {
                    lc::EnsureMethodID(env, enumCls, &c.enumOrdinal, {"ordinal"}, "()I");
                    lc::EnsureMethodID(env, enumCls, &c.enumName, {"name"}, "()Ljava/lang/String;");
                    env->DeleteLocalRef(enumCls);
                } else if (env->ExceptionCheck()) {
                    env->ExceptionClear();
                }
            }
            if (c.enumOrdinal) {
                jint ord = env->CallIntMethod(typeObj, c.enumOrdinal);
                if (env->ExceptionCheck()) env->ExceptionClear();
                else ordinal = static_cast<int>(ord);
            }
            if (ordinal < 0 && c.enumName) {
                jstring nameStr = (jstring)env->CallObjectMethod(typeObj, c.enumName);
                if (env->ExceptionCheck()) {
                    env->ExceptionClear();
                    nameStr = nullptr;
                }
                if (nameStr) {
                    const std::string typeName = ReadJavaString(env, nameStr);
                    env->DeleteLocalRef(nameStr);
                    if (typeName == "MISS") ordinal = 0;
                    else if (typeName == "BLOCK") ordinal = 1;
                    else if (typeName == "ENTITY") ordinal = 2;
                }
            }
            env->DeleteLocalRef(typeObj);
            if (ordinal >= 0) return ordinal;
        }
    }
    if (env->ExceptionCheck()) env->ExceptionClear();
    if (c.blockHitResultClass) {
        const jboolean block = env->IsInstanceOf(hitObj, c.blockHitResultClass);
        if (env->ExceptionCheck()) env->ExceptionClear();
        else if (block == JNI_TRUE) return 1;
    }
    if (c.entityHitResultClass) {
        const jboolean entity = env->IsInstanceOf(hitObj, c.entityHitResultClass);
        if (env->ExceptionCheck()) env->ExceptionClear();
        else if (entity == JNI_TRUE) return 2;
    }
    return -1;
}

void EnsureContainerBlockClasses(JNIEnv* env, jobject classLoader, Mc121Cache& c) {
    if (!env) return;
    if (!c.chestBlockClass) {
        c.chestBlockClass = LoadGlobalClassCandidates(env, classLoader, {
            "net.minecraft.class_2281",
            "net.minecraft.world.level.block.ChestBlock",
            "net.minecraft.block.ChestBlock"});
    }
    if (!c.enderChestBlockClass) {
        c.enderChestBlockClass = LoadGlobalClassCandidates(env, classLoader, {
            "net.minecraft.class_2336",
            "net.minecraft.world.level.block.EnderChestBlock",
            "net.minecraft.block.EnderChestBlock"});
    }
    if (!c.trappedChestBlockClass) {
        c.trappedChestBlockClass = LoadGlobalClassCandidates(env, classLoader, {
            "net.minecraft.class_2527",
            "net.minecraft.world.level.block.TrappedChestBlock",
            "net.minecraft.block.TrappedChestBlock"});
    }
}

bool IsContainerBlockLocked(JNIEnv* env, jobject classLoader, Mc121Cache& c, jobject block) {
    if (!env || !block) return false;
    EnsureContainerBlockClasses(env, classLoader, c);
    if (c.chestBlockClass) {
        const jboolean hit = env->IsInstanceOf(block, c.chestBlockClass);
        if (env->ExceptionCheck()) env->ExceptionClear();
        else if (hit == JNI_TRUE) return true;
    }
    if (c.enderChestBlockClass) {
        const jboolean hit = env->IsInstanceOf(block, c.enderChestBlockClass);
        if (env->ExceptionCheck()) env->ExceptionClear();
        else if (hit == JNI_TRUE) return true;
    }
    if (c.trappedChestBlockClass) {
        const jboolean hit = env->IsInstanceOf(block, c.trappedChestBlockClass);
        if (env->ExceptionCheck()) env->ExceptionClear();
        else if (hit == JNI_TRUE) return true;
    }
    if (!c.blockGetTranslationKey) {
        jclass blockCls = env->GetObjectClass(block);
        if (blockCls) {
            lc::EnsureMethodID(env, blockCls, &c.blockGetTranslationKey,
                {"getTranslationKey", "getDescriptionId", "method_9518", "method_63499",
                 "method_63506", "m_7705_"}, "()Ljava/lang/String;");
            env->DeleteLocalRef(blockCls);
        } else if (env->ExceptionCheck()) {
            env->ExceptionClear();
        }
    }
    if (c.blockGetTranslationKey) {
        jstring keyObj = (jstring)env->CallObjectMethod(block, c.blockGetTranslationKey);
        if (env->ExceptionCheck()) {
            env->ExceptionClear();
            keyObj = nullptr;
        }
        if (keyObj) {
            const std::string key = ReadJavaString(env, keyObj);
            env->DeleteLocalRef(keyObj);
            const std::string norm = lc::BlockEspNormalizeId(key);
            static const char* kContainerTokens[] = {
                "chest", "barrel", "shulker", "hopper", "dispenser", "dropper",
                "furnace", "brewing_stand", "crafter", "decorated_pot", "bookshelf",
                "jukebox", "lectern", "beehive", "bee_nest", nullptr
            };
            for (int t = 0; kContainerTokens[t]; ++t) {
                if (norm.find(kContainerTokens[t]) != std::string::npos) return true;
            }
        }
    }
    const std::string clsName = LowerString(ObjectClassName(env, block));
    if (clsName.find("chest") != std::string::npos ||
        clsName.find("barrel") != std::string::npos ||
        clsName.find("shulker") != std::string::npos) {
        return true;
    }
    return false;
}

void EnsureStackCoreMethods(JNIEnv* env, jobject stack, Mc121Cache& c) {
    if (!env || !stack) return;
    if (c.stackIsEmpty && c.stackGetCount && c.stackGetItem && c.stackGetMiningSpeed) return;
    jclass stackCls = env->GetObjectClass(stack);
    if (!stackCls) {
        if (env->ExceptionCheck()) env->ExceptionClear();
        return;
    }
    lc::EnsureMethodID(env, stackCls, &c.stackIsEmpty,
        {"isEmpty", "method_7960", "m_41619_"}, "()Z");
    lc::EnsureMethodID(env, stackCls, &c.stackGetCount,
        {"getCount", "method_7947", "getStackSize"}, "()I");
    lc::EnsureMethodIDAnySig(env, stackCls, &c.stackGetItem,
        {"getItem", "method_7909", "m_41720_"},
        {"()Lnet/minecraft/world/item/Item;",
         "()Lnet/minecraft/class_1792;",
         "()Lnet/minecraft/item/Item;"});
    lc::EnsureMethodIDAnySig(env, stackCls, &c.stackGetMiningSpeed,
        {"getMiningSpeedMultiplier", "method_7924", "getDestroySpeed", "m_41671_"},
        {"(Lnet/minecraft/class_2680;)F",
         "(Lnet/minecraft/world/level/block/state/BlockState;)F",
         "(Lnet/minecraft/block/BlockState;)F",
         "(Lnet/minecraft/block/state/IBlockState;)F"});
    env->DeleteLocalRef(stackCls);
}

std::string ObjectToStringValue(JNIEnv* env, Mc121Cache& c, jobject obj) {
    if (!env || !obj) return std::string();
    if (!c.objectToString) {
        jclass objCls = env->FindClass("java/lang/Object");
        if (objCls) {
            lc::EnsureMethodID(env, objCls, &c.objectToString,
                {"toString"}, "()Ljava/lang/String;");
            env->DeleteLocalRef(objCls);
        } else if (env->ExceptionCheck()) {
            env->ExceptionClear();
        }
    }
    if (!c.objectToString) return std::string();
    jstring js = (jstring)env->CallObjectMethod(obj, c.objectToString);
    if (env->ExceptionCheck()) {
        env->ExceptionClear();
        return std::string();
    }
    if (!js) return std::string();
    const std::string out = ReadJavaString(env, js);
    env->DeleteLocalRef(js);
    return out;
}

std::string CallTextString(JNIEnv* env, Mc121Cache& c, jobject textObj) {
    if (!env || !textObj) return std::string();
    if (!c.textGetString) {
        jclass textCls = env->GetObjectClass(textObj);
        if (textCls) {
            lc::EnsureMethodID(env, textCls, &c.textGetString,
                {"getString", "method_10851", "f_130669_", "asString"},
                "()Ljava/lang/String;");
            env->DeleteLocalRef(textCls);
        } else if (env->ExceptionCheck()) {
            env->ExceptionClear();
        }
    }
    if (!c.textGetString) return std::string();
    jstring js = (jstring)env->CallObjectMethod(textObj, c.textGetString);
    if (env->ExceptionCheck()) {
        env->ExceptionClear();
        return std::string();
    }
    if (!js) return std::string();
    const std::string out = ReadJavaString(env, js);
    env->DeleteLocalRef(js);
    return out;
}

void ResolveItemClassification(JNIEnv* env, jobject classLoader, Mc121Cache& c) {
    if (!env || c.itemClassificationResolved) return;
    const DWORD nowMs = GetTickCount();
    if (c.itemClassificationLastResolveMs != 0 &&
        nowMs - c.itemClassificationLastResolveMs < 2000) {
        return;
    }
    c.itemClassificationLastResolveMs = nowMs != 0 ? nowMs : 1;
    if (!c.fishingRodClass) {
        c.fishingRodClass = LoadGlobalClassCandidates(env, classLoader, {
            "net.minecraft.class_1787",
            "net.minecraft.item.FishingRodItem",
            "net.minecraft.world.item.FishingRodItem"});
    }
    if (!c.swordClass) {
        c.swordClass = LoadGlobalClassCandidates(env, classLoader, {
            "net.minecraft.class_1829",
            "net.minecraft.item.SwordItem",
            "net.minecraft.world.item.SwordItem"});
    }
    if (!c.axeClass) {
        c.axeClass = LoadGlobalClassCandidates(env, classLoader, {
            "net.minecraft.class_1743",
            "net.minecraft.item.AxeItem",
            "net.minecraft.world.item.AxeItem"});
    }
    if (!c.maceClass) {
        c.maceClass = LoadGlobalClassCandidates(env, classLoader, {
            "net.minecraft.class_9362",
            "net.minecraft.item.MaceItem",
            "net.minecraft.world.item.MaceItem"});
    }
    if (!c.potionClass) {
        c.potionClass = LoadGlobalClassCandidates(env, classLoader, {
            "net.minecraft.class_1812",
            "net.minecraft.item.PotionItem",
            "net.minecraft.world.item.PotionItem"});
    }
    if (!c.splashPotionClass) {
        c.splashPotionClass = LoadGlobalClassCandidates(env, classLoader, {
            "net.minecraft.class_1828",
            "net.minecraft.item.SplashPotionItem",
            "net.minecraft.world.item.SplashPotionItem"});
    }
    if (!c.itemTagsClass) {
        c.itemTagsClass = LoadGlobalClassCandidates(env, classLoader, {
            "net.minecraft.class_3489",
            "net.minecraft.registry.tag.ItemTags",
            "net.minecraft.tags.ItemTags"});
    }
    if (c.itemTagsClass) {
        if (!c.swordTag) {
            jfieldID fid = nullptr;
            lc::EnsureStaticFieldIDAnySig(env, c.itemTagsClass, &fid,
                {"field_42611", "SWORDS", "f_271388_"},
                {"Lnet/minecraft/class_6862;",
                 "Lnet/minecraft/registry/tag/TagKey;",
                 "Lnet/minecraft/tags/TagKey;"});
            if (fid) {
                jobject local = env->GetStaticObjectField(c.itemTagsClass, fid);
                if (env->ExceptionCheck() || !local) {
                    if (env->ExceptionCheck()) env->ExceptionClear();
                } else {
                    c.swordTag = env->NewGlobalRef(local);
                    env->DeleteLocalRef(local);
                }
            }
        }
        if (!c.axeTag) {
            jfieldID fid = nullptr;
            lc::EnsureStaticFieldIDAnySig(env, c.itemTagsClass, &fid,
                {"field_42612", "AXES", "f_271207_"},
                {"Lnet/minecraft/class_6862;",
                 "Lnet/minecraft/registry/tag/TagKey;",
                 "Lnet/minecraft/tags/TagKey;"});
            if (fid) {
                jobject local = env->GetStaticObjectField(c.itemTagsClass, fid);
                if (env->ExceptionCheck() || !local) {
                    if (env->ExceptionCheck()) env->ExceptionClear();
                } else {
                    c.axeTag = env->NewGlobalRef(local);
                    env->DeleteLocalRef(local);
                }
            }
        }
    }
    if (!c.itemsClass) {
        c.itemsClass = LoadGlobalClassCandidates(env, classLoader, {
            "net.minecraft.class_1802",
            "net.minecraft.item.Items",
            "net.minecraft.world.item.Items"});
    }
    if (c.itemsClass && !c.splashPotionItemField) {
        lc::EnsureStaticFieldIDAnySig(env, c.itemsClass, &c.splashPotionItemField,
            {"field_8436", "SPLASH_POTION", "f_42736_"},
            {"Lnet/minecraft/class_1792;",
             "Lnet/minecraft/world/item/Item;",
             "Lnet/minecraft/item/Item;"});
    }
    // Do not permanently cache a partial first pass: AutoRod and ThrowPot need
    // rod/splash classification, and sword/axe may resolve through tags rather
    // than item classes. Keep retrying unresolved pieces with a small backoff.
    c.itemClassificationResolved =
        c.fishingRodClass && c.itemsClass && c.splashPotionItemField &&
        (c.swordClass || c.swordTag) && (c.axeClass || c.axeTag);
}

void EnsureStackIsTagMethod(JNIEnv* env, jobject stack, Mc121Cache& c) {
    if (!env || !stack || c.stackIsTagMethod) return;
    jclass stackCls = env->GetObjectClass(stack);
    if (!stackCls) {
        if (env->ExceptionCheck()) env->ExceptionClear();
        return;
    }
    lc::EnsureMethodIDAnySig(env, stackCls, &c.stackIsTagMethod,
        {"isIn", "is", "method_31573", "m_204117_"},
        {"(Lnet/minecraft/class_6862;)Z",
         "(Lnet/minecraft/registry/tag/TagKey;)Z",
         "(Lnet/minecraft/tags/TagKey;)Z"});
    env->DeleteLocalRef(stackCls);
}

bool IsStackInTag(JNIEnv* env, Mc121Cache& c, jobject stack, jobject tag) {
    if (!env || !stack || !tag) return false;
    EnsureStackIsTagMethod(env, stack, c);
    if (!c.stackIsTagMethod) return false;
    const jboolean match = env->CallBooleanMethod(stack, c.stackIsTagMethod, tag);
    if (env->ExceptionCheck()) {
        env->ExceptionClear();
        return false;
    }
    return match == JNI_TRUE;
}

bool IsItemSword(JNIEnv* env, Mc121Cache& c, jobject stack, jobject item) {
    if (!env || !item) return false;
    if (c.swordClass) {
        const jboolean hit = env->IsInstanceOf(item, c.swordClass);
        if (env->ExceptionCheck()) env->ExceptionClear();
        else if (hit == JNI_TRUE) return true;
    }
    if (c.swordTag) return IsStackInTag(env, c, stack, c.swordTag);
    return false;
}

bool IsItemAxe(JNIEnv* env, Mc121Cache& c, jobject stack, jobject item) {
    if (!env || !item) return false;
    if (c.axeClass) {
        const jboolean hit = env->IsInstanceOf(item, c.axeClass);
        if (env->ExceptionCheck()) env->ExceptionClear();
        else if (hit == JNI_TRUE) return true;
    }
    if (c.axeTag) return IsStackInTag(env, c, stack, c.axeTag);
    return false;
}

bool IsItemMace(JNIEnv* env, Mc121Cache& c, jobject item) {
    if (!env || !item || !c.maceClass) return false;
    const jboolean hit = env->IsInstanceOf(item, c.maceClass);
    if (env->ExceptionCheck()) {
        env->ExceptionClear();
        return false;
    }
    return hit == JNI_TRUE;
}

bool IsPotionItem(JNIEnv* env, Mc121Cache& c, jobject item,
                  const std::string& itemKey, const std::string& itemClass) {
    if (!env || !item) return false;
    if (c.potionClass) {
        const jboolean hit = env->IsInstanceOf(item, c.potionClass);
        if (env->ExceptionCheck()) env->ExceptionClear();
        else if (hit == JNI_TRUE) return true;
    }
    if (c.splashPotionClass) {
        const jboolean hit = env->IsInstanceOf(item, c.splashPotionClass);
        if (env->ExceptionCheck()) env->ExceptionClear();
        else if (hit == JNI_TRUE) return true;
    }
    const std::string key = LowerString(itemKey);
    if (key.find("potion") != std::string::npos) return true;
    const std::string cls = LowerString(itemClass);
    return cls.find("potionitem") != std::string::npos;
}

bool IsSplashPotionItem(JNIEnv* env, Mc121Cache& c, jobject stack, jobject item,
                        const std::string& itemKey, const std::string& itemClass) {
    if (!env || !item) return false;
    bool potionLike = false;
    if (c.potionClass) {
        const jboolean hit = env->IsInstanceOf(item, c.potionClass);
        if (env->ExceptionCheck()) env->ExceptionClear();
        else if (hit == JNI_TRUE) potionLike = true;
    }
    if (c.splashPotionClass) {
        const jboolean hit = env->IsInstanceOf(item, c.splashPotionClass);
        if (env->ExceptionCheck()) env->ExceptionClear();
        else if (hit == JNI_TRUE) return true;
    }
    if (c.itemsClass && c.splashPotionItemField) {
        jobject target = env->GetStaticObjectField(c.itemsClass, c.splashPotionItemField);
        if (env->ExceptionCheck()) {
            env->ExceptionClear();
            target = nullptr;
        }
        if (target) {
            const jboolean same = env->IsSameObject(item, target);
            env->DeleteLocalRef(target);
            if (same == JNI_TRUE) return true;
        }
    }
    const std::string key = LowerString(itemKey);
    if (key.find("potion") != std::string::npos) potionLike = true;
    if (key.find("splash_potion") != std::string::npos ||
        key.find("splashpotion") != std::string::npos) {
        return true;
    }
    const std::string cls = LowerString(itemClass);
    if (cls.find("potion") != std::string::npos) potionLike = true;
    if (cls.find("splashpotion") != std::string::npos) return true;
    if (potionLike && stack) {
        const std::string stackText = LowerString(ObjectToStringValue(env, c, stack));
        if (stackText.find("splash") != std::string::npos ||
            stackText.find("miotana") != std::string::npos) {
            return true;
        }
    }
    return false;
}

// Cache the IDs on Item itself. An override on the first hotbar item
// isn't necessarily callable on a different subclass later in the scan.
void ResolveItemKeys(JNIEnv* env, jobject loader, Mc121Cache& c) {
    if (c.itemTranslationKey || c.itemDescriptionIdStack) return;
    jclass cls = LoadClassCandidates(env, loader, {
        "net.minecraft.class_1792", "net.minecraft.item.Item", "net.minecraft.world.item.Item"});
    if (!cls) return;
    lc::EnsureMethodIDAnySig(env, cls, &c.itemTranslationKey,
        {"method_7876", "getTranslationKey", "getDescriptionId", "m_5524_"},
        {"()Ljava/lang/String;"});
    lc::EnsureMethodIDAnySig(env, cls, &c.itemDescriptionIdStack,
        {"method_7866", "getTranslationKey", "getDescriptionId", "m_5671_"},
        {"(Lnet/minecraft/class_1799;)Ljava/lang/String;",
         "(Lnet/minecraft/item/ItemStack;)Ljava/lang/String;",
         "(Lnet/minecraft/world/item/ItemStack;)Ljava/lang/String;"});
    env->DeleteLocalRef(cls);
}

std::string StackDescriptionId(JNIEnv* env, Mc121Cache& c, jobject stack, jobject item) {
    if (!item || !c.itemDescriptionIdStack) return {};
    jstring js = (jstring)env->CallObjectMethod(item, c.itemDescriptionIdStack, stack);
    if (env->ExceptionCheck()) {
        env->ExceptionClear();
        return {};
    }
    if (!js) return {};
    const std::string desc = ReadJavaString(env, js);
    env->DeleteLocalRef(js);
    return desc;
}

bool IsHealingPotionStack(JNIEnv* env, Mc121Cache& c, jobject stack, jobject item,
                          const std::string& itemKey) {
    if (!env || !stack) return false;
    if (ContainsHealingToken(itemKey)) return true;

    if (!c.stackGetComponents) {
        jclass stackCls = env->GetObjectClass(stack);
        if (stackCls) {
            lc::EnsureMethodIDAnySig(env, stackCls, &c.stackGetComponents,
                {"getComponents", "method_57353", "m_318732_", "m_323215_"},
                {"()Lnet/minecraft/class_9323;",
                 "()Lnet/minecraft/core/component/DataComponentMap;",
                 "()Lnet/minecraft/component/ComponentMap;",
                 "()Lnet/minecraft/core/component/PatchedDataComponentMap;"});
            env->DeleteLocalRef(stackCls);
        } else if (env->ExceptionCheck()) {
            env->ExceptionClear();
        }
    }
    if (c.stackGetComponents) {
        jobject components = env->CallObjectMethod(stack, c.stackGetComponents);
        if (env->ExceptionCheck()) {
            env->ExceptionClear();
            components = nullptr;
        }
        if (components) {
            const std::string text = ObjectToStringValue(env, c, components);
            env->DeleteLocalRef(components);
            if (ContainsHealingToken(text)) return true;
        }
    }

    if (!c.stackGetHoverName) {
        jclass stackCls = env->GetObjectClass(stack);
        if (stackCls) {
            lc::EnsureMethodIDAnySig(env, stackCls, &c.stackGetHoverName,
                {"getHoverName", "getName", "method_7964", "method_7864",
                 "m_41786_", "m_7626_"},
                {"()Lnet/minecraft/class_2561;",
                 "()Lnet/minecraft/network/chat/Component;",
                 "()Lnet/minecraft/text/Text;"});
            env->DeleteLocalRef(stackCls);
        } else if (env->ExceptionCheck()) {
            env->ExceptionClear();
        }
    }
    if (c.stackGetHoverName) {
        jobject textObj = env->CallObjectMethod(stack, c.stackGetHoverName);
        if (env->ExceptionCheck()) {
            env->ExceptionClear();
            textObj = nullptr;
        }
        if (textObj) {
            const std::string name = CallTextString(env, c, textObj);
            env->DeleteLocalRef(textObj);
            if (ContainsHealingToken(name)) return true;
        }
    }

    return ContainsHealingToken(StackDescriptionId(env, c, stack, item));
}

void EnsureStackClassificationMethods(JNIEnv* env, jobject stack, Mc121Cache& c) {
    if (!env || !stack || c.stackGetDamage) return;
    jclass stackCls = env->GetObjectClass(stack);
    if (!stackCls) {
        if (env->ExceptionCheck()) env->ExceptionClear();
        return;
    }
    lc::EnsureMethodID(env, stackCls, &c.stackGetDamage,
        {"getDamageValue", "getDamage", "method_7919", "m_41773_"}, "()I");
    env->DeleteLocalRef(stackCls);
}

void EnsurePlayerStateMethods(JNIEnv* env, jobject player, jobject classLoader, Mc121Cache& c) {
    if (!env || !player) return;
    if (c.isSneakingMethod && c.getHealthMethod && c.getVelocityMethod &&
        c.setVelocityXYZMethod && c.setVelocityVecMethod &&
        c.isTouchingWaterMethod && c.isInLavaMethod) {
        return;
    }
    jclass playerCls = env->GetObjectClass(player);
    if (!playerCls) {
        if (env->ExceptionCheck()) env->ExceptionClear();
        return;
    }
    lc::EnsureMethodID(env, playerCls, &c.isSneakingMethod,
        {"isShiftKeyDown", "isSneaking", "isCrouching", "method_5715", "method_18276",
         "m_6144_", "m_6047_"}, "()Z");
    lc::EnsureMethodIDAnySig(env, playerCls, &c.getHealthMethod,
        {"method_6032", "getHealth", "m_21223_"}, {"()F"});
    lc::EnsureMethodIDAnySig(env, playerCls, &c.getVelocityMethod,
        {"method_18798", "getDeltaMovement", "getVelocity", "m_20184_"},
        {"()Lnet/minecraft/world/phys/Vec3;",
         "()Lnet/minecraft/class_243;",
         "()Lnet/minecraft/util/math/Vec3d;"});
    lc::EnsureMethodID(env, playerCls, &c.setVelocityXYZMethod,
        {"method_18800", "setDeltaMovement", "setVelocity", "m_20334_"}, "(DDD)V");
    lc::EnsureMethodIDAnySig(env, playerCls, &c.setVelocityVecMethod,
        {"method_18799", "setDeltaMovement", "setVelocity", "m_20256_"},
        {"(Lnet/minecraft/world/phys/Vec3;)V",
         "(Lnet/minecraft/class_243;)V"});
    lc::EnsureMethodID(env, playerCls, &c.isTouchingWaterMethod,
        {"method_5799", "isTouchingWater", "isInWater", "m_20069_"}, "()Z");
    lc::EnsureMethodID(env, playerCls, &c.isInLavaMethod,
        {"method_5771", "isInLava", "m_20077_"}, "()Z");
    if (!c.blockReachDoubleMethod && !c.blockReachFloatMethod) {
        lc::EnsureMethodID(env, playerCls, &c.blockReachDoubleMethod,
            {"method_55754", "getBlockInteractionRange", "getBlockReachDistance",
             "getReachDistance", "m_319993_"}, "()D");
        if (!c.blockReachDoubleMethod) {
            lc::EnsureMethodID(env, playerCls, &c.blockReachFloatMethod,
                {"getBlockReachDistance", "getReachDistance"}, "()F");
        }
    }
    env->DeleteLocalRef(playerCls);

    if (!c.getHealthMethod) {
        jclass leCls = LoadClassCandidates(env, classLoader, {
            "net.minecraft.class_1309",
            "net.minecraft.world.entity.LivingEntity",
            "net.minecraft.entity.LivingEntity"});
        if (leCls) {
            lc::EnsureMethodIDAnySig(env, leCls, &c.getHealthMethod,
                {"method_6032", "getHealth", "m_21223_"}, {"()F"});
            env->DeleteLocalRef(leCls);
        }
    }
}

void EnsureVec3Fields(JNIEnv* env, jobject classLoader, jobject velObj, Mc121Cache& c) {
    jclass vecCls = env->GetObjectClass(velObj);
    if (vecCls) {
        lc::EnsureFieldID(env, vecCls, &c.vec3X,
            {"field_1352", "x", "f_82479_", "xCoord"}, "D");
        lc::EnsureFieldID(env, vecCls, &c.vec3Y,
            {"field_1351", "y", "f_82480_", "yCoord"}, "D");
        lc::EnsureFieldID(env, vecCls, &c.vec3Z,
            {"field_1350", "field_1353", "z", "f_82481_", "zCoord"}, "D");
        env->DeleteLocalRef(vecCls);
    } else if (env->ExceptionCheck()) {
        env->ExceptionClear();
    }
    if ((!c.vec3X || !c.vec3Y || !c.vec3Z) && !c.vec3Class) {
        c.vec3Class = LoadGlobalClassCandidates(env, classLoader, {
            "net.minecraft.class_243",
            "net.minecraft.world.phys.Vec3",
            "net.minecraft.util.math.Vec3d"});
    }
    if (c.vec3Class) {
        lc::EnsureFieldID(env, c.vec3Class, &c.vec3X,
            {"field_1352", "x", "f_82479_", "xCoord"}, "D");
        lc::EnsureFieldID(env, c.vec3Class, &c.vec3Y,
            {"field_1351", "y", "f_82480_", "yCoord"}, "D");
        lc::EnsureFieldID(env, c.vec3Class, &c.vec3Z,
            {"field_1350", "field_1353", "z", "f_82481_", "zCoord"}, "D");
        lc::EnsureMethodID(env, c.vec3Class, &c.vec3Ctor, {"<init>"}, "(DDD)V");
    }
}

void EnsureTickCounterResolver(JNIEnv* env, jobject mcInstance, Mc121Cache& c) {
    if (!env || !mcInstance) return;
    if (!c.tickCounterField && !c.tickCounterGetter) {
        jclass mcCls = env->GetObjectClass(mcInstance);
        if (mcCls) {
            lc::EnsureFieldIDAnySig(env, mcCls, &c.tickCounterField,
                {"field_52750", "renderTickCounter", "deltaTracker", "f_348086_"},
                {"Lnet/minecraft/class_9779;",
                 "Lnet/minecraft/class_9779$class_9781;",
                 "Lnet/minecraft/client/render/RenderTickCounter;",
                 "Lnet/minecraft/client/render/RenderTickCounter$Dynamic;",
                 "Lnet/minecraft/client/DeltaTracker;",
                 "Lnet/minecraft/client/DeltaTracker$Timer;"});
            if (!c.tickCounterField) {
                lc::EnsureMethodIDAnySig(env, mcCls, &c.tickCounterGetter,
                    {"method_61966", "getRenderTickCounter", "getDeltaTracker", "m_353064_"},
                    {"()Lnet/minecraft/class_9779;",
                     "()Lnet/minecraft/client/render/RenderTickCounter;",
                     "()Lnet/minecraft/client/DeltaTracker;"});
            }
            env->DeleteLocalRef(mcCls);
        } else if (env->ExceptionCheck()) {
            env->ExceptionClear();
        }
        if (!c.tickCounterField && !c.tickCounterGetter) {
            static const char* const kTokens[] = {
                "RenderTickCounter", "DeltaTracker", "class_9779", "Timer", "class_442"};
            ResolveFieldByTypeTokens(env, mcInstance, &c.tickCounterField, kTokens, 5);
        }
    }
}

void EnsureTickProgressResolver(JNIEnv* env, jobject counter, Mc121Cache& c) {
    if (!env || !counter) return;
    if (c.tickProgressBoolMethod || c.tickProgressMethod || c.tickProgressField) return;
    jclass counterCls = env->GetObjectClass(counter);
    if (counterCls) {
        lc::EnsureMethodID(env, counterCls, &c.tickProgressBoolMethod,
            {"method_60637", "getTickProgress", "getGameTimeDeltaPartialTick",
             "getRealtimeDeltaPartialTick", "m_338527_"}, "(Z)F");
        if (!c.tickProgressBoolMethod) {
            lc::EnsureMethodID(env, counterCls, &c.tickProgressMethod,
                {"method_60636", "method_60637", "getTickProgress", "getTickDelta",
                 "getGameTimeDeltaPartialTick", "getRealtimeDeltaTicks", "m_339005_"},
                "()F");
        }
        if (!c.tickProgressBoolMethod && !c.tickProgressMethod) {
            lc::EnsureFieldID(env, counterCls, &c.tickProgressField,
                {"tickProgress", "field_51959", "f_337227_", "partialTicks",
                 "renderPartialTicks", "field_74281_c", "elapsedPartialTicks"}, "F");
        }
        env->DeleteLocalRef(counterCls);
    } else if (env->ExceptionCheck()) {
        env->ExceptionClear();
    }
}

void ResolveEffectHolder(JNIEnv* env, jclass owner, jobject& out,
                         const char* yarnName, const char* mojmapName, const char* altName,
                         const char* const* sigs) {
    if (!env || !owner || out) return;
    const char* names[4] = {yarnName, mojmapName, altName, nullptr};
    jfieldID fid = nullptr;
    for (int ni = 0; names[ni] && !fid; ++ni) {
        for (int si = 0; sigs[si] && !fid; ++si) {
            fid = env->GetStaticFieldID(owner, names[ni], sigs[si]);
            if (env->ExceptionCheck()) {
                env->ExceptionClear();
                fid = nullptr;
            }
        }
    }
    if (!fid) return;
    jobject local = env->GetStaticObjectField(owner, fid);
    if (env->ExceptionCheck() || !local) {
        if (env->ExceptionCheck()) env->ExceptionClear();
        return;
    }
    out = env->NewGlobalRef(local);
    if (env->ExceptionCheck()) { env->ExceptionClear(); out = nullptr; }
    env->DeleteLocalRef(local);
}

// PotionContents.is also rejects custom effects. Names, lore and the generic
// "potion of healing" translation key cannot distinguish Healing I from II.
int InstantSplashHp(JNIEnv* env, jobject loader, Mc121Cache& c, jobject stack, jobject item) {
    if (!c.splashPotionClass) return 0;
    const jboolean splash = env->IsInstanceOf(item, c.splashPotionClass);
    if (env->ExceptionCheck()) { env->ExceptionClear(); return 0; }
    if (!splash) return 0;
    if (!c.potionContentsKey || !c.getPotionComponent || !c.matchesPotion ||
        !c.healingPotion || !c.strongHealingPotion) {
        const DWORD now = GetTickCount();
        if (c.lastPotionLookup && now - c.lastPotionLookup < 2000) return 0;
        c.lastPotionLookup = now;
        if (!c.potionContentsKey) {
            jclass dc = LoadClassCandidates(env, loader, {"net.minecraft.class_9334",
                "net.minecraft.component.DataComponentTypes", "net.minecraft.core.component.DataComponents"});
            if (dc) {
                const char* sigs[] = {"Lnet/minecraft/class_9331;", "Lnet/minecraft/component/ComponentType;",
                    "Lnet/minecraft/core/component/DataComponentType;", nullptr};
                ResolveEffectHolder(env, dc, c.potionContentsKey, "field_49651", "POTION_CONTENTS", nullptr, sigs);
                env->DeleteLocalRef(dc);
            }
        }
        if (!c.healingPotion || !c.strongHealingPotion) {
            jclass potions = LoadClassCandidates(env, loader, {"net.minecraft.class_1847",
                "net.minecraft.potion.Potions", "net.minecraft.world.item.alchemy.Potions"});
            if (potions) {
                const char* sigs[] = {"Lnet/minecraft/class_6880;", "Lnet/minecraft/registry/entry/RegistryEntry;",
                    "Lnet/minecraft/core/Holder;", "Lnet/minecraft/core/Holder$Reference;", nullptr};
                ResolveEffectHolder(env, potions, c.healingPotion, "field_8963", "HEALING", nullptr, sigs);
                ResolveEffectHolder(env, potions, c.strongHealingPotion, "field_8980", "STRONG_HEALING", nullptr, sigs);
                env->DeleteLocalRef(potions);
            }
        }
        if (!c.potionContentsClass) {
            c.potionContentsClass = LoadGlobalClassCandidates(env, loader, {"net.minecraft.class_1844",
                "net.minecraft.component.type.PotionContentsComponent", "net.minecraft.world.item.alchemy.PotionContents"});
        }
        if (c.potionContentsClass) {
            lc::EnsureMethodIDAnySig(env, c.potionContentsClass, &c.matchesPotion, {"method_57401", "matches", "is"},
                {"(Lnet/minecraft/class_6880;)Z", "(Lnet/minecraft/registry/entry/RegistryEntry;)Z",
                 "(Lnet/minecraft/core/Holder;)Z"});
        }
        jclass cls = env->GetObjectClass(stack);
        if (env->ExceptionCheck()) env->ExceptionClear();
        else if (cls) {
            lc::EnsureMethodIDAnySig(env, cls, &c.getPotionComponent, {"method_58694", "get"},
                {"(Lnet/minecraft/class_9331;)Ljava/lang/Object;",
                 "(Lnet/minecraft/component/ComponentType;)Ljava/lang/Object;",
                 "(Lnet/minecraft/core/component/DataComponentType;)Ljava/lang/Object;"});
            env->DeleteLocalRef(cls);
        }
        if (!c.potionContentsKey || !c.getPotionComponent || !c.matchesPotion ||
            !c.healingPotion || !c.strongHealingPotion) return 0;
    }
    jobject contents = env->CallObjectMethod(stack, c.getPotionComponent, c.potionContentsKey);
    if (env->ExceptionCheck()) { env->ExceptionClear(); return 0; }
    if (!contents) return 0;
    int hp = 0;
    const jboolean valid = env->IsInstanceOf(contents, c.potionContentsClass);
    if (env->ExceptionCheck()) env->ExceptionClear();
    else if (valid) {
        const jboolean strong = env->CallBooleanMethod(contents, c.matchesPotion, c.strongHealingPotion);
        if (env->ExceptionCheck()) env->ExceptionClear();
        else if (strong) hp = 8;
        else {
            const jboolean normal = env->CallBooleanMethod(contents, c.matchesPotion, c.healingPotion);
            if (env->ExceptionCheck()) env->ExceptionClear();
            else if (normal) hp = 4;
        }
    }
    env->DeleteLocalRef(contents);
    return hp;
}

void EnsureAntiDebuffMappings(JNIEnv* env, jobject classLoader, Mc121Cache& c) {
    if (!env) return;
    const bool needMethods = !c.removeEffectMethod || !c.hasEffectMethod;
    const bool needHolders = !c.effectBlindnessHolder || !c.effectNauseaHolder ||
                             !c.effectDarknessHolder;
    if (!needMethods && !needHolders) return;
    const DWORD now = GetTickCount();
    if (c.nextAntiDebuffResolveMs != 0 &&
        static_cast<LONG>(now - c.nextAntiDebuffResolveMs) < 0) {
        return;
    }
    c.nextAntiDebuffResolveMs = now + 5000;
    if (needMethods) {
        jclass leCls = LoadClassCandidates(env, classLoader, {
            "net.minecraft.class_1309",
            "net.minecraft.world.entity.LivingEntity",
            "net.minecraft.entity.LivingEntity"});
        if (leCls) {
            lc::EnsureMethodIDAnySig(env, leCls, &c.removeEffectMethod,
                {"method_6016", "removeEffect", "removeStatusEffect", "m_21195_"},
                {"(Lnet/minecraft/class_6880;)Z", "(Lnet/minecraft/core/Holder;)Z"});
            lc::EnsureMethodIDAnySig(env, leCls, &c.hasEffectMethod,
                {"method_6059", "hasEffect", "hasStatusEffect", "m_21023_"},
                {"(Lnet/minecraft/class_6880;)Z", "(Lnet/minecraft/core/Holder;)Z"});
            env->DeleteLocalRef(leCls);
        }
    }
    if (!c.mobEffectsClass) {
        c.mobEffectsClass = LoadGlobalClassCandidates(env, classLoader, {
            "net.minecraft.class_1294",
            "net.minecraft.entity.effect.StatusEffects",
            "net.minecraft.world.effect.MobEffects",
            "net.minecraft.world.effect.StatusEffects"});
    }
    if (c.mobEffectsClass) {
        const char* sigs[] = {
            "Lnet/minecraft/class_6880;",
            "Lnet/minecraft/core/Holder;",
            nullptr
        };
        ResolveEffectHolder(env, c.mobEffectsClass, c.effectBlindnessHolder,
            "field_5919", "BLINDNESS", nullptr, sigs);
        ResolveEffectHolder(env, c.mobEffectsClass, c.effectNauseaHolder,
            "field_5916", "NAUSEA", "CONFUSION", sigs);
        ResolveEffectHolder(env, c.mobEffectsClass, c.effectDarknessHolder,
            "field_38092", "DARKNESS", nullptr, sigs);
    }
}

jobject EffectHolderFor(PotionEffect effect, Mc121Cache& c) {
    switch (effect) {
    case PotionEffect::Nausea: return c.effectNauseaHolder;
    case PotionEffect::Blindness: return c.effectBlindnessHolder;
    case PotionEffect::Darkness: return c.effectDarknessHolder;
    default: return nullptr;
    }
}

void EnsureEnumOrdinalLocked(JNIEnv* env, Mc121Cache& c) {
    if (!env || c.enumOrdinal) return;
    jclass enumCls = env->FindClass("java/lang/Enum");
    if (enumCls) {
        lc::EnsureMethodID(env, enumCls, &c.enumOrdinal, {"ordinal"}, "()I");
        env->DeleteLocalRef(enumCls);
    } else if (env->ExceptionCheck()) {
        env->ExceptionClear();
    }
}

void EnsurePlayerLookSettersLocked(JNIEnv* env, jobject player, Mc121Cache& c) {
    if (!env || !player) return;
    if (c.setYaw && c.setPitch && c.setBodyYaw) return;
    jclass playerCls = env->GetObjectClass(player);
    if (!playerCls) {
        if (env->ExceptionCheck()) env->ExceptionClear();
        return;
    }
    lc::EnsureMethodID(env, playerCls, &c.setYaw,
        {"setYRot", "method_36456", "setYaw", "m_146922_"}, "(F)V");
    lc::EnsureMethodID(env, playerCls, &c.setPitch,
        {"setXRot", "method_36457", "setPitch", "m_146926_"}, "(F)V");
    lc::EnsureMethodID(env, playerCls, &c.setBodyYaw,
        {"setYBodyRot", "method_21701", "setBodyYaw", "method_5636", "m_20342_"}, "(F)V");
    env->DeleteLocalRef(playerCls);
}

void EnsureBlockPosGettersLocked(JNIEnv* env, Mc121Cache& c, jobject blockPos) {
    if (!env) return;
    if (c.posGetX && c.posGetY && c.posGetZ) return;
    if (c.blockPosClass) {
        lc::EnsureMethodID(env, c.blockPosClass, &c.posGetX,
            {"getX", "method_4900", "m_123341_", "method_10263"}, "()I");
        lc::EnsureMethodID(env, c.blockPosClass, &c.posGetY,
            {"getY", "method_4898", "m_123342_", "method_10264"}, "()I");
        lc::EnsureMethodID(env, c.blockPosClass, &c.posGetZ,
            {"getZ", "method_4896", "m_123343_", "method_10260"}, "()I");
    }
    if ((!c.posGetX || !c.posGetY || !c.posGetZ) && blockPos) {
        jclass posCls = env->GetObjectClass(blockPos);
        if (posCls) {
            lc::EnsureMethodID(env, posCls, &c.posGetX,
                {"getX", "method_4900", "m_123341_", "method_10263"}, "()I");
            lc::EnsureMethodID(env, posCls, &c.posGetY,
                {"getY", "method_4898", "m_123342_", "method_10264"}, "()I");
            lc::EnsureMethodID(env, posCls, &c.posGetZ,
                {"getZ", "method_4896", "m_123343_", "method_10260"}, "()I");
            env->DeleteLocalRef(posCls);
        } else if (env->ExceptionCheck()) {
            env->ExceptionClear();
        }
    }
}

bool ReadBlockPosCoordsLocked(JNIEnv* env, jobject classLoader, Mc121Cache& c,
                              jobject blockPos, int& x, int& y, int& z) {
    if (!env || !blockPos) return false;
    EnsureBlockQuery(env, classLoader, c);
    EnsureBlockPosGettersLocked(env, c, blockPos);
    if (!c.posGetX || !c.posGetY || !c.posGetZ) return false;
    const jint px = env->CallIntMethod(blockPos, c.posGetX);
    if (env->ExceptionCheck()) {
        env->ExceptionClear();
        return false;
    }
    const jint py = env->CallIntMethod(blockPos, c.posGetY);
    if (env->ExceptionCheck()) {
        env->ExceptionClear();
        return false;
    }
    const jint pz = env->CallIntMethod(blockPos, c.posGetZ);
    if (env->ExceptionCheck()) {
        env->ExceptionClear();
        return false;
    }
    x = static_cast<int>(px);
    y = static_cast<int>(py);
    z = static_cast<int>(pz);
    return true;
}

void EnsureBlockStateMethodsLocked(JNIEnv* env, jobject classLoader,
                                   jobject state, Mc121Cache& c) {
    if (!env || (c.blockStateIsAir && c.blockStateIsReplaceable)) return;
    jclass stateCls = nullptr;
    if (state) {
        stateCls = env->GetObjectClass(state);
        if (env->ExceptionCheck()) {
            env->ExceptionClear();
            stateCls = nullptr;
        }
    }
    if (!stateCls) {
        stateCls = LoadClassCandidates(env, classLoader, {
            "net.minecraft.class_2680",
            "net.minecraft.world.level.block.state.BlockState",
            "net.minecraft.block.BlockState"});
    }
    if (!stateCls) return;
    lc::EnsureMethodID(env, stateCls, &c.blockStateIsAir,
        {"isAir", "method_26215", "m_60791_"}, "()Z");
    lc::EnsureMethodID(env, stateCls, &c.blockStateIsReplaceable,
        {"isReplaceable", "method_45474", "m_204336_", "canBeReplaced"}, "()Z");
    env->DeleteLocalRef(stateCls);
}

void EnsureAabbClassLocked(JNIEnv* env, jobject classLoader, Mc121Cache& c) {
    if (!env) return;
    if (!c.aabbClass) {
        c.aabbClass = LoadGlobalClassCandidates(env, classLoader, {
            "net.minecraft.class_238",
            "net.minecraft.world.phys.AABB",
            "net.minecraft.util.math.AABB"});
    }
    if (c.aabbClass && !c.aabbCtor) {
        lc::EnsureMethodID(env, c.aabbClass, &c.aabbCtor, {"<init>"}, "(DDDDDD)V");
    }
}

void EnsureBlockItemClassLocked(JNIEnv* env, jobject classLoader, Mc121Cache& c) {
    if (!env || c.blockItemClass) return;
    const DWORD nowMs = GetTickCount();
    if (c.blockItemClassLastResolveMs != 0 &&
        nowMs - c.blockItemClassLastResolveMs < 2000) {
        return;
    }
    c.blockItemClassLastResolveMs = nowMs != 0 ? nowMs : 1;
    c.blockItemClass = LoadGlobalClassCandidates(env, classLoader, {
        "net.minecraft.class_1747",
        "net.minecraft.world.item.BlockItem",
        "net.minecraft.item.BlockItem"});
    if (c.blockItemClass) c.blockItemClassLastResolveMs = 0;
}

void EnsureListIsEmptyLocked(JNIEnv* env, Mc121Cache& c) {
    if (!env || c.listIsEmpty) return;
    jclass listCls = env->FindClass("java/util/List");
    if (env->ExceptionCheck()) {
        env->ExceptionClear();
        listCls = nullptr;
    }
    if (listCls) {
        lc::EnsureMethodID(env, listCls, &c.listIsEmpty, {"isEmpty"}, "()Z");
        env->DeleteLocalRef(listCls);
    }
}

void EnsureWorldEntityMethodsLocked(JNIEnv* env, jobject world, jobject classLoader,
                                    Mc121Cache& c) {
    if (!env || !world) return;
    if (!c.worldGetEntities || !c.worldGetEntities3) {
        jclass worldCls = env->GetObjectClass(world);
        if (worldCls) {
            lc::EnsureMethodIDAnySig(env, worldCls, &c.worldGetEntities,
                {"method_8335", "getEntities", "getOtherEntities"},
                {"(Lnet/minecraft/class_1297;Lnet/minecraft/class_238;)Ljava/util/List;",
                 "(Lnet/minecraft/world/entity/Entity;Lnet/minecraft/world/phys/AABB;)Ljava/util/List;"});
            lc::EnsureMethodIDAnySig(env, worldCls, &c.worldGetEntities3,
                {"getEntities", "getOtherEntities", "method_8333"},
                {"(Lnet/minecraft/world/entity/Entity;Lnet/minecraft/world/phys/AABB;Ljava/util/function/Predicate;)Ljava/util/List;",
                 "(Lnet/minecraft/class_1297;Lnet/minecraft/class_238;Ljava/util/function/Predicate;)Ljava/util/List;"});
            env->DeleteLocalRef(worldCls);
        } else if (env->ExceptionCheck()) {
            env->ExceptionClear();
        }
    }
    if (c.worldGetEntities3 && !c.noSpectators) {
        jclass selCls = LoadClassCandidates(env, classLoader, {
            "net.minecraft.world.entity.EntitySelector",
            "net.minecraft.entity.EntitySelector",
            "net.minecraft.predicate.entity.EntityPredicates"});
        if (selCls) {
            jfieldID field = nullptr;
            lc::EnsureStaticFieldIDAnySig(env, selCls, &field,
                {"NO_SPECTATORS", "EXCEPT_SPECTATOR", "field_6155"},
                {"Ljava/util/function/Predicate;"});
            if (field) {
                jobject value = env->GetStaticObjectField(selCls, field);
                if (env->ExceptionCheck()) {
                    env->ExceptionClear();
                    value = nullptr;
                }
                if (value) {
                    c.noSpectators = env->NewGlobalRef(value);
                    if (env->ExceptionCheck()) {
                        env->ExceptionClear();
                        c.noSpectators = nullptr;
                    }
                    env->DeleteLocalRef(value);
                }
            }
            env->DeleteLocalRef(selCls);
        }
    }
}

void EnsureBlockInStackMethodsLocked(JNIEnv* env, jobject classLoader, Mc121Cache& c) {
    if (!env) return;
    if (c.stackIsEmpty && c.stackGetItem) return;
    jclass stackCls = LoadClassCandidates(env, classLoader, {
        "net.minecraft.class_1799",
        "net.minecraft.world.item.ItemStack",
        "net.minecraft.item.ItemStack"});
    if (!stackCls) return;
    lc::EnsureMethodID(env, stackCls, &c.stackIsEmpty,
        {"isEmpty", "method_7960", "m_41619_"}, "()Z");
    lc::EnsureMethodIDAnySig(env, stackCls, &c.stackGetItem,
        {"getItem", "method_7909", "m_41720_"},
        {"()Lnet/minecraft/world/item/Item;",
         "()Lnet/minecraft/class_1792;",
         "()Lnet/minecraft/item/Item;"});
    env->DeleteLocalRef(stackCls);
}

void EnsureBlockHitMethodsLocked(JNIEnv* env, jobject classLoader, jobject hit,
                                 Mc121Cache& c) {
    if (!env) return;
    if (c.blockHitGetPos && c.blockHitGetDirection) return;
    if (!c.blockHitResultClass) {
        EnsureHitResultClasses(env, classLoader, c);
    }
    jclass hitCls = c.blockHitResultClass;
    bool localCls = false;
    if (!hitCls && hit) {
        hitCls = env->GetObjectClass(hit);
        if (env->ExceptionCheck()) {
            env->ExceptionClear();
            hitCls = nullptr;
        } else {
            localCls = hitCls != nullptr;
        }
    }
    if (!hitCls) return;
    lc::EnsureMethodIDAnySig(env, hitCls, &c.blockHitGetPos,
        {"getBlockPos", "method_17777", "m_82425_"},
        {"()Lnet/minecraft/core/BlockPos;",
         "()Lnet/minecraft/class_2338;",
         "()Lnet/minecraft/util/math/BlockPos;"});
    lc::EnsureMethodIDAnySig(env, hitCls, &c.blockHitGetDirection,
        {"getDirection", "getSide", "method_17780", "m_82434_"},
        {"()Lnet/minecraft/core/Direction;",
         "()Lnet/minecraft/class_2350;",
         "()Lnet/minecraft/util/math/Direction;"});
    if (localCls) env->DeleteLocalRef(hitCls);
}

bool EnsureBlockInMappingsLocked(JNIEnv* env, jobject mcInstance, jobject classLoader,
                                 Mc121Cache& c) {
    if (!env || !mcInstance) return false;
    if (c.blockInReady) return true;
    jobject player = GetPlayer(env, mcInstance, c);
    if (!player) return false;
    jobject world = GetWorldObject(env, mcInstance, c);
    if (!world) {
        env->DeleteLocalRef(player);
        return false;
    }
    EnsureEntityMethods(env, player, c);
    EnsurePlayerLookSettersLocked(env, player, c);
    EnsureBlockQuery(env, classLoader, c);
    EnsureBlockPosGettersLocked(env, c, nullptr);
    EnsureWorldGetBlockState(env, world, c);
    EnsureBlockStateMethodsLocked(env, classLoader, nullptr, c);
    EnsureAabbClassLocked(env, classLoader, c);
    EnsureWorldEntityMethodsLocked(env, world, classLoader, c);
    EnsureListIsEmptyLocked(env, c);
    EnsureBlockInStackMethodsLocked(env, classLoader, c);
    EnsureBlockItemClassLocked(env, classLoader, c);

    jobject inventory = GetInventory(env, player, c);
    if (inventory) {
        EnsureInventoryMethods(env, inventory, c);
        env->DeleteLocalRef(inventory);
    }

    EnsureCrosshairField(env, mcInstance, c);
    EnsureHitResultClasses(env, classLoader, c);
    jobject hit = nullptr;
    if (c.crosshairTargetField) {
        hit = env->GetObjectField(mcInstance, c.crosshairTargetField);
        if (env->ExceptionCheck()) {
            env->ExceptionClear();
            hit = nullptr;
        }
    }
    EnsureBlockHitMethodsLocked(env, classLoader, hit, c);
    if (hit) env->DeleteLocalRef(hit);
    EnsureEnumOrdinalLocked(env, c);

    env->DeleteLocalRef(world);
    env->DeleteLocalRef(player);

    const bool inventoryReady =
        (c.getInventory || c.inventoryField) && c.inventoryGetItem &&
        (c.getSelectedSlot || c.selectedSlotField);
    const bool entitiesReady =
        c.worldGetEntities || (c.worldGetEntities3 && c.noSpectators);
    const bool ready =
        c.getX && c.getY && c.getZ && c.getEyeY && c.getYaw && c.getPitch &&
        c.setYaw && c.setPitch &&
        c.blockPosClass && c.blockPosCtor &&
        c.worldGetBlockState &&
        c.blockStateIsAir && c.blockStateIsReplaceable &&
        c.aabbClass && c.aabbCtor &&
        entitiesReady &&
        c.listIsEmpty &&
        c.stackIsEmpty && c.stackGetItem &&
        inventoryReady &&
        c.blockHitGetPos && c.blockHitGetDirection &&
        c.posGetX && c.posGetY && c.posGetZ &&
        c.enumOrdinal;
    if (ready) c.blockInReady = true;
    return ready;
}

// Shared crosshair block lookup used by both readCrosshair and AutoTool.
// When outState is non-null the caller owns the returned local BlockState ref.
bool LookedAtBlockLocked(JNIEnv* env, jobject classLoader, jobject mcInstance,
                         Mc121Cache& c, bool& containerBlock, jobject* outState = nullptr,
                         int* outX = nullptr, int* outY = nullptr, int* outZ = nullptr,
                         bool* outPosValid = nullptr,
                         int* outFace = nullptr, bool* outFaceValid = nullptr) {
    containerBlock = false;
    if (outState) *outState = nullptr;
    if (outX) *outX = 0;
    if (outY) *outY = 0;
    if (outZ) *outZ = 0;
    if (outPosValid) *outPosValid = false;
    if (outFace) *outFace = -1;
    if (outFaceValid) *outFaceValid = false;
    EnsureCrosshairField(env, mcInstance, c);
    if (!c.crosshairTargetField) return false;
    jobject hit = env->GetObjectField(mcInstance, c.crosshairTargetField);
    if (env->ExceptionCheck() || !hit) {
        if (env->ExceptionCheck()) env->ExceptionClear();
        return false;
    }
    const int ordinal = HitResultOrdinalLocked(env, classLoader, c, hit);
    if (ordinal != 1) {
        env->DeleteLocalRef(hit);
        return false;
    }
    EnsureBlockHitMethodsLocked(env, classLoader, hit, c);
    if (c.blockHitGetDirection) {
        jobject dir = env->CallObjectMethod(hit, c.blockHitGetDirection);
        if (env->ExceptionCheck()) {
            env->ExceptionClear();
            dir = nullptr;
        }
        if (dir) {
            EnsureEnumOrdinalLocked(env, c);
            if (c.enumOrdinal) {
                const jint ord = env->CallIntMethod(dir, c.enumOrdinal);
                if (env->ExceptionCheck()) {
                    env->ExceptionClear();
                } else if (ord >= 0 && ord <= 5) {
                    if (outFace) *outFace = static_cast<int>(ord);
                    if (outFaceValid) *outFaceValid = true;
                }
            }
            env->DeleteLocalRef(dir);
        }
    }
    if (!c.blockHitGetPos && !c.blockHitPosField) {
        jclass hitCls = env->GetObjectClass(hit);
        if (hitCls) {
            lc::EnsureMethodIDAnySig(env, hitCls, &c.blockHitGetPos,
                {"getBlockPos", "method_17777", "m_82425_"},
                {"()Lnet/minecraft/core/BlockPos;",
                 "()Lnet/minecraft/class_2338;",
                 "()Lnet/minecraft/util/math/BlockPos;"});
            if (!c.blockHitGetPos) {
                lc::EnsureFieldIDAnySig(env, hitCls, &c.blockHitPosField,
                    {"blockPos", "field_17588", "f_82414_"},
                    {"Lnet/minecraft/core/BlockPos;",
                     "Lnet/minecraft/class_2338;",
                     "Lnet/minecraft/util/math/BlockPos;"});
            }
            env->DeleteLocalRef(hitCls);
        } else if (env->ExceptionCheck()) {
            env->ExceptionClear();
        }
    }
    jobject blockPos = nullptr;
    if (c.blockHitGetPos) {
        blockPos = env->CallObjectMethod(hit, c.blockHitGetPos);
        if (env->ExceptionCheck()) {
            env->ExceptionClear();
            blockPos = nullptr;
        }
    } else if (c.blockHitPosField) {
        blockPos = env->GetObjectField(hit, c.blockHitPosField);
        if (env->ExceptionCheck()) {
            env->ExceptionClear();
            blockPos = nullptr;
        }
    }
    env->DeleteLocalRef(hit);
    if (!blockPos) return false;
    if (outX || outY || outZ || outPosValid) {
        int bx = 0;
        int by = 0;
        int bz = 0;
        if (ReadBlockPosCoordsLocked(env, classLoader, c, blockPos, bx, by, bz)) {
            if (outX) *outX = bx;
            if (outY) *outY = by;
            if (outZ) *outZ = bz;
            if (outPosValid) *outPosValid = true;
        }
    }

    bool resolved = false;
    jobject world = GetWorldObject(env, mcInstance, c);
    if (world) {
        EnsureWorldGetBlockState(env, world, c);
        if (c.worldGetBlockState) {
            jobject state = env->CallObjectMethod(world, c.worldGetBlockState, blockPos);
            if (env->ExceptionCheck() || !state) {
                if (env->ExceptionCheck()) env->ExceptionClear();
                state = nullptr;
            }
            if (state) {
                if (!c.blockStateGetBlock) {
                    jclass stateCls = env->GetObjectClass(state);
                    if (stateCls) {
                        lc::EnsureMethodIDAnySig(env, stateCls, &c.blockStateGetBlock,
                            {"getBlock", "method_26204", "m_95211_"},
                            {"()Lnet/minecraft/class_2248;",
                             "()Lnet/minecraft/world/level/block/Block;",
                             "()Lnet/minecraft/block/Block;"});
                        env->DeleteLocalRef(stateCls);
                    } else if (env->ExceptionCheck()) {
                        env->ExceptionClear();
                    }
                }
                if (c.blockStateGetBlock) {
                    jobject block = env->CallObjectMethod(state, c.blockStateGetBlock);
                    if (env->ExceptionCheck() || !block) {
                        if (env->ExceptionCheck()) env->ExceptionClear();
                        block = nullptr;
                    }
                    if (block) {
                        containerBlock = IsContainerBlockLocked(env, classLoader, c, block);
                        env->DeleteLocalRef(block);
                    }
                }
                resolved = true;
                if (outState) *outState = state;
                else env->DeleteLocalRef(state);
            }
        }
        env->DeleteLocalRef(world);
    }
    env->DeleteLocalRef(blockPos);
    return resolved;
}

} // namespace

int Mc121GameView::rodFlightTicks(int fallback) {
    PlayerState eye;
    if (!readPlayer(eye) || !eye.positionValid || !eye.rotationValid ||
        !eye.eyeYValid) return fallback;
    LockGuard lock(g_cacheMutex);
    if (!g_cache.getX || !g_cache.getY || !g_cache.getZ) return fallback;
    if (env_->PushLocalFrame(12) < 0) { env_->ExceptionClear(); return fallback; }
    jobject world = GetWorldObject(env_, mcInstance_, g_cache);
    jobject self = GetPlayer(env_, mcInstance_, g_cache);
    jclass playerClass = LoadClassCandidates(env_, classLoader_, {
        "net.minecraft.class_1657", "net.minecraft.world.entity.player.Player",
        "net.minecraft.entity.player.PlayerEntity"});
    const int ticks = g_cache.rodPlayers.estimate(env_, world, self, eye, fallback, true,
        [&](jobject other, double& x, double& y, double& z) {
            if (!playerClass || !env_->IsInstanceOf(other, playerClass)) return false;
            x = env_->CallDoubleMethod(other, g_cache.getX);
            if (env_->ExceptionCheck()) { env_->ExceptionClear(); return false; }
            y = env_->CallDoubleMethod(other, g_cache.getY);
            if (env_->ExceptionCheck()) { env_->ExceptionClear(); return false; }
            z = env_->CallDoubleMethod(other, g_cache.getZ);
            if (env_->ExceptionCheck()) { env_->ExceptionClear(); return false; }
            return true;
        });
    env_->PopLocalFrame(nullptr);
    return ticks;
}

bool Mc121GameView::readRodBobber(RodBobberState& out) {
    out = RodBobberState();
    if (!env_ || !mcInstance_) return false;
    LockGuard lock(g_cacheMutex);
    jobject player = GetPlayer(env_, mcInstance_, g_cache);
    if (!player) return false;
    if (env_->PushLocalFrame(16) < 0) {
        env_->ExceptionClear();
        env_->DeleteLocalRef(player);
        return false;
    }
    if (!g_cache.playerFishingTried) {
        g_cache.playerFishingTried = true;
        jclass playerCls = env_->GetObjectClass(player);
        if (playerCls) {
            lc::EnsureFieldIDAnySig(env_, playerCls, &g_cache.playerFishingField,
                {"field_7513", "fishHook", "fishing"},
                {"Lnet/minecraft/class_1536;",
                 "Lnet/minecraft/entity/projectile/FishingBobberEntity;",
                 "Lnet/minecraft/world/entity/projectile/FishingHook;"});
            env_->DeleteLocalRef(playerCls);
        } else if (env_->ExceptionCheck()) {
            env_->ExceptionClear();
        }
    }
    if (!g_cache.playerFishingField) {
        env_->PopLocalFrame(nullptr);
        env_->DeleteLocalRef(player);
        return false;
    }
    jobject bobber = env_->GetObjectField(player, g_cache.playerFishingField);
    if (env_->ExceptionCheck()) {
        env_->ExceptionClear();
        env_->PopLocalFrame(nullptr);
        env_->DeleteLocalRef(player);
        return false;
    }
    if (!bobber) {
        env_->PopLocalFrame(nullptr);
        env_->DeleteLocalRef(player);
        return true;
    }
    if (!g_cache.bobberMembersResolved) {
        g_cache.bobberMembersResolved = true;
        jclass bobberCls = env_->GetObjectClass(bobber);
        if (bobberCls) {
            lc::EnsureMethodIDAnySig(env_, bobberCls, &g_cache.bobberGetHookedIn,
                {"getHookedIn", "getHookedEntity"},
                {"()Lnet/minecraft/world/entity/Entity;",
                 "()Lnet/minecraft/entity/Entity;",
                 "()Lnet/minecraft/class_1297;"});
            if (!g_cache.bobberGetHookedIn) {
                lc::EnsureFieldIDAnySig(env_, bobberCls, &g_cache.bobberHookedInField,
                    {"hookedIn", "hookedEntity"},
                    {"Lnet/minecraft/world/entity/Entity;",
                     "Lnet/minecraft/entity/Entity;",
                     "Lnet/minecraft/class_1297;"});
            }
            lc::EnsureFieldIDAnySig(env_, bobberCls, &g_cache.bobberStateField,
                {"currentState", "state"},
                {"Lnet/minecraft/world/entity/projectile/FishingHook$FishHookState;",
                 "Lnet/minecraft/entity/projectile/FishingBobberEntity$State;"});
            lc::EnsureMethodID(env_, bobberCls, &g_cache.bobberOnGround,
                {"onGround", "isOnGround", "method_24828"}, "()Z");
            lc::EnsureMethodID(env_, bobberCls, &g_cache.bobberIsInWater,
                {"method_5799", "isTouchingWater", "isInWater", "m_20069_"}, "()Z");
            env_->DeleteLocalRef(bobberCls);
        } else if (env_->ExceptionCheck()) {
            env_->ExceptionClear();
        }
        if (!g_cache.enumName) {
            jclass enumCls = env_->FindClass("java/lang/Enum");
            if (enumCls) {
                lc::EnsureMethodID(env_, enumCls, &g_cache.enumName, {"name"}, "()Ljava/lang/String;");
                env_->DeleteLocalRef(enumCls);
            } else if (env_->ExceptionCheck()) {
                env_->ExceptionClear();
            }
        }
    }
    const bool haveProbe = g_cache.bobberGetHookedIn || g_cache.bobberHookedInField ||
        g_cache.bobberStateField || g_cache.bobberOnGround || g_cache.bobberIsInWater;
    if (!haveProbe) {
        env_->PopLocalFrame(nullptr);
        env_->DeleteLocalRef(player);
        return false;
    }
    out.present = true;
    if (g_cache.bobberGetHookedIn) {
        jobject hooked = env_->CallObjectMethod(bobber, g_cache.bobberGetHookedIn);
        if (env_->ExceptionCheck()) env_->ExceptionClear();
        else if (hooked) out.hooked = true;
    } else if (g_cache.bobberHookedInField) {
        jobject hooked = env_->GetObjectField(bobber, g_cache.bobberHookedInField);
        if (env_->ExceptionCheck()) env_->ExceptionClear();
        else if (hooked) out.hooked = true;
    }
    if (g_cache.bobberStateField && g_cache.enumName) {
        jobject state = env_->GetObjectField(bobber, g_cache.bobberStateField);
        if (env_->ExceptionCheck()) env_->ExceptionClear();
        else if (state) {
            jstring nameJs = static_cast<jstring>(env_->CallObjectMethod(state, g_cache.enumName));
            if (env_->ExceptionCheck()) env_->ExceptionClear();
            else if (nameJs) {
                const char* utf = env_->GetStringUTFChars(nameJs, nullptr);
                if (utf) {
                    if (std::strcmp(utf, "HOOKED_IN_ENTITY") == 0) out.hooked = true;
                    else if (std::strcmp(utf, "BOBBING") == 0) out.landed = true;
                    env_->ReleaseStringUTFChars(nameJs, utf);
                }
            }
        }
    }
    if (!out.hooked && !out.landed && g_cache.bobberOnGround) {
        jboolean ground = env_->CallBooleanMethod(bobber, g_cache.bobberOnGround);
        if (env_->ExceptionCheck()) env_->ExceptionClear();
        else if (ground == JNI_TRUE) out.landed = true;
    }
    if (!out.hooked && !out.landed && g_cache.bobberIsInWater) {
        jboolean water = env_->CallBooleanMethod(bobber, g_cache.bobberIsInWater);
        if (env_->ExceptionCheck()) env_->ExceptionClear();
        else if (water == JNI_TRUE) out.landed = true;
    }
    env_->PopLocalFrame(nullptr);
    env_->DeleteLocalRef(player);
    return true;
}

bool Mc121GameView::readPlayer(PlayerState& out) {
    out = PlayerState();
    if (!env_ || !mcInstance_) return false;
    LockGuard lock(g_cacheMutex);
    jobject player = GetPlayer(env_, mcInstance_, g_cache);
    if (!player) return false;
    out.available = true;
    EnsureEntityMethods(env_, player, g_cache);
    if (g_cache.getX && g_cache.getY && g_cache.getZ) {
        const jdouble x = env_->CallDoubleMethod(player, g_cache.getX);
        if (env_->ExceptionCheck()) env_->ExceptionClear();
        else {
            const jdouble y = env_->CallDoubleMethod(player, g_cache.getY);
            if (env_->ExceptionCheck()) env_->ExceptionClear();
            else {
                const jdouble z = env_->CallDoubleMethod(player, g_cache.getZ);
                if (env_->ExceptionCheck()) env_->ExceptionClear();
                else if (std::isfinite(x) && std::isfinite(y) && std::isfinite(z)) {
                    out.x = x;
                    out.y = y;
                    out.z = z;
                    out.positionValid = true;
                }
            }
        }
    }
    if (g_cache.getYaw && g_cache.getPitch) {
        const jfloat yaw = env_->CallFloatMethod(player, g_cache.getYaw);
        if (env_->ExceptionCheck()) env_->ExceptionClear();
        else {
            const jfloat pitch = env_->CallFloatMethod(player, g_cache.getPitch);
            if (env_->ExceptionCheck()) env_->ExceptionClear();
            else if (std::isfinite(yaw) && std::isfinite(pitch)) {
                out.yaw = yaw;
                out.pitch = pitch;
                out.rotationValid = true;
            }
        }
    }
    if (g_cache.getEyeY) {
        const jdouble eyeY = env_->CallDoubleMethod(player, g_cache.getEyeY);
        if (env_->ExceptionCheck()) env_->ExceptionClear();
        else if (std::isfinite(eyeY)) {
            out.eyeY = eyeY;
            out.eyeYValid = true;
        }
    }
    env_->DeleteLocalRef(player);
    return true;
}

bool Mc121GameView::readOnGround(bool& out) {
    out = true;
    if (!env_ || !mcInstance_) return false;
    LockGuard lock(g_cacheMutex);
    jobject player = GetPlayer(env_, mcInstance_, g_cache);
    if (!player) return false;
    EnsureEntityMethods(env_, player, g_cache);
    if (!g_cache.isOnGround) {
        env_->DeleteLocalRef(player);
        return false;
    }
    jboolean value = env_->CallBooleanMethod(player, g_cache.isOnGround);
    const bool ok = !env_->ExceptionCheck();
    if (!ok) env_->ExceptionClear();
    env_->DeleteLocalRef(player);
    if (!ok) return false;
    out = value == JNI_TRUE;
    return true;
}

bool Mc121GameView::readHurtTime(int& out) {
    out = 0;
    if (!env_ || !mcInstance_) return false;
    LockGuard lock(g_cacheMutex);
    jobject player = GetPlayer(env_, mcInstance_, g_cache);
    if (!player) return false;
    EnsureEntityMethods(env_, player, g_cache);
    if (!g_cache.hurtTime) {
        env_->DeleteLocalRef(player);
        return false;
    }
    jint value = env_->GetIntField(player, g_cache.hurtTime);
    const bool ok = !env_->ExceptionCheck();
    if (!ok) env_->ExceptionClear();
    env_->DeleteLocalRef(player);
    if (!ok) return false;
    out = static_cast<int>(value);
    return true;
}

bool Mc121GameView::readPlayerTick(int& out) {
    out = 0;
    if (!env_ || !mcInstance_) return false;
    LockGuard lock(g_cacheMutex);
    jobject player = GetPlayer(env_, mcInstance_, g_cache);
    if (!player) return false;
    EnsureEntityMethods(env_, player, g_cache);
    if (!g_cache.tick) {
        env_->DeleteLocalRef(player);
        return false;
    }
    jint value = env_->GetIntField(player, g_cache.tick);
    const bool ok = !env_->ExceptionCheck();
    if (!ok) env_->ExceptionClear();
    env_->DeleteLocalRef(player);
    if (!ok) return false;
    out = static_cast<int>(value);
    return true;
}

bool Mc121GameView::readSprinting(bool& out) {
    out = false;
    if (!env_ || !mcInstance_) return false;
    LockGuard lock(g_cacheMutex);
    jobject player = GetPlayer(env_, mcInstance_, g_cache);
    if (!player) return false;
    EnsureEntityMethods(env_, player, g_cache);
    bool ok = false;
    if (g_cache.isSprinting) {
        jboolean value = env_->CallBooleanMethod(player, g_cache.isSprinting);
        if (env_->ExceptionCheck()) env_->ExceptionClear();
        else {
            out = value == JNI_TRUE;
            ok = true;
        }
    }
    env_->DeleteLocalRef(player);
    return ok;
}

bool Mc121GameView::isSolidBlockAt(double x, double y, double z) {
    if (!env_ || !mcInstance_) return false;
    LockGuard lock(g_cacheMutex);
    if (!EnsureBlockQuery(env_, classLoader_, g_cache)) return false;
    return SolidQueryLocked(env_, mcInstance_, g_cache, x, y, z);
}

namespace {

bool ResolveUseCooldownField(JNIEnv* env, jobject mcInstance, Mc121Cache& c) {
    if (!env || !mcInstance) return false;
    if (c.useCooldownField) return true;
    const DWORD now = GetTickCount();
    if (c.nextUseCooldownResolveMs != 0 &&
        static_cast<LONG>(now - c.nextUseCooldownResolveMs) < 0) {
        return false;
    }
    c.nextUseCooldownResolveMs = now + 2000;
    jclass mcCls = env->GetObjectClass(mcInstance);
    if (!mcCls) {
        if (env->ExceptionCheck()) env->ExceptionClear();
        return false;
    }
    lc::EnsureFieldID(env, mcCls, &c.useCooldownField,
        {"itemUseCooldown", "field_1752", "rightClickDelay", "f_91071_"}, "I");
    env->DeleteLocalRef(mcCls);
    return c.useCooldownField != nullptr;
}

bool ResolveMissDelayField(JNIEnv* env, jobject mcInstance, Mc121Cache& c) {
    if (!env || !mcInstance) return false;
    if (c.missDelayField) return true;
    const DWORD now = GetTickCount();
    if (c.nextMissDelayResolveMs != 0 &&
        static_cast<LONG>(now - c.nextMissDelayResolveMs) < 0) {
        return false;
    }
    c.nextMissDelayResolveMs = now + 2000;
    jclass mcCls = env->GetObjectClass(mcInstance);
    if (!mcCls) {
        if (env->ExceptionCheck()) env->ExceptionClear();
        return false;
    }
    lc::EnsureFieldID(env, mcCls, &c.missDelayField,
        {"field_1771", "missTime"}, "I");
    env->DeleteLocalRef(mcCls);
    return c.missDelayField != nullptr;
}

bool ResolveJumpCooldownField(JNIEnv* env, jobject player, Mc121Cache& c) {
    if (!env || !player) return false;
    if (c.jumpCooldownField) return true;
    const DWORD now = GetTickCount();
    if (c.nextJumpCooldownResolveMs != 0 &&
        static_cast<LONG>(now - c.nextJumpCooldownResolveMs) < 0) {
        return false;
    }
    c.nextJumpCooldownResolveMs = now + 2000;
    jclass playerCls = env->GetObjectClass(player);
    if (!playerCls) {
        if (env->ExceptionCheck()) env->ExceptionClear();
        return false;
    }
    lc::EnsureFieldID(env, playerCls, &c.jumpCooldownField,
        {"jumpingCooldown", "field_6228", "noJumpDelay", "f_20954_"}, "I");
    env->DeleteLocalRef(playerCls);
    return c.jumpCooldownField != nullptr;
}

bool EnsureDoubleHelpers(JNIEnv* env, Mc121Cache& c) {
    if (!env) return false;
    if (!c.doubleClass) {
        jclass local = env->FindClass("java/lang/Double");
        if (env->ExceptionCheck() || !local) {
            if (env->ExceptionCheck()) env->ExceptionClear();
            return false;
        }
        c.doubleClass = static_cast<jclass>(env->NewGlobalRef(local));
        env->DeleteLocalRef(local);
        if (!c.doubleClass) return false;
    }
    if (!c.doubleValueMethod) {
        c.doubleValueMethod = env->GetMethodID(c.doubleClass, "doubleValue", "()D");
        if (env->ExceptionCheck() || !c.doubleValueMethod) {
            if (env->ExceptionCheck()) env->ExceptionClear();
            c.doubleValueMethod = nullptr;
            return false;
        }
    }
    if (!c.doubleValueOfMethod) {
        c.doubleValueOfMethod = env->GetStaticMethodID(c.doubleClass, "valueOf", "(D)Ljava/lang/Double;");
        if (env->ExceptionCheck() || !c.doubleValueOfMethod) {
            if (env->ExceptionCheck()) env->ExceptionClear();
            c.doubleValueOfMethod = nullptr;
            return false;
        }
    }
    return true;
}

jobject GetGammaOption(JNIEnv* env, jobject mcInstance, Mc121Cache& c) {
    if (!env || !mcInstance) return nullptr;
    jobject options = GetOptions(env, mcInstance, c);
    if (!options) return nullptr;
    if (!c.gammaGetter && !c.gammaOptionField) {
        const DWORD now = GetTickCount();
        if (c.nextGammaResolveMs != 0 &&
            static_cast<LONG>(now - c.nextGammaResolveMs) < 0) {
            env->DeleteLocalRef(options);
            return nullptr;
        }
        c.nextGammaResolveMs = now + 2000;
        jclass optionsCls = env->GetObjectClass(options);
        if (!optionsCls) {
            if (env->ExceptionCheck()) env->ExceptionClear();
            env->DeleteLocalRef(options);
            return nullptr;
        }
        lc::EnsureMethodIDAnySig(env, optionsCls, &c.gammaGetter,
            {"getGamma", "method_42473", "gamma"},
            {"()Lnet/minecraft/class_7172;", "()Lnet/minecraft/client/OptionInstance;"});
        if (!c.gammaGetter) {
            lc::EnsureFieldIDAnySig(env, optionsCls, &c.gammaOptionField,
                {"gamma", "field_1840", "f_92089_"},
                {"Lnet/minecraft/class_7172;", "Lnet/minecraft/client/OptionInstance;"});
        }
        env->DeleteLocalRef(optionsCls);
    }
    jobject option = nullptr;
    if (c.gammaGetter) {
        option = env->CallObjectMethod(options, c.gammaGetter);
    } else if (c.gammaOptionField) {
        option = env->GetObjectField(options, c.gammaOptionField);
    }
    if (env->ExceptionCheck()) {
        env->ExceptionClear();
        option = nullptr;
    }
    env->DeleteLocalRef(options);
    if (!option) return nullptr;
    if (!c.optionValueField) {
        const DWORD now = GetTickCount();
        if (c.nextOptionValueResolveMs != 0 &&
            static_cast<LONG>(now - c.nextOptionValueResolveMs) < 0) {
            env->DeleteLocalRef(option);
            return nullptr;
        }
        c.nextOptionValueResolveMs = now + 2000;
        jclass optionCls = env->GetObjectClass(option);
        if (optionCls) {
            lc::EnsureFieldID(env, optionCls, &c.optionValueField,
                {"value", "field_37868", "f_231481_"}, "Ljava/lang/Object;");
            env->DeleteLocalRef(optionCls);
        } else if (env->ExceptionCheck()) {
            env->ExceptionClear();
        }
    }
    if (!c.optionValueField) {
        env->DeleteLocalRef(option);
        return nullptr;
    }
    return option;
}

} // namespace

bool Mc121GameView::hasUseCooldown() {
    if (!env_ || !mcInstance_) return false;
    LockGuard lock(g_cacheMutex);
    return ResolveUseCooldownField(env_, mcInstance_, g_cache);
}

bool Mc121GameView::clearUseCooldown() {
    if (!env_ || !mcInstance_) return false;
    LockGuard lock(g_cacheMutex);
    if (!ResolveUseCooldownField(env_, mcInstance_, g_cache)) return false;
    jint delay = env_->GetIntField(mcInstance_, g_cache.useCooldownField);
    if (env_->ExceptionCheck()) {
        env_->ExceptionClear();
        return false;
    }
    if (delay > 0) {
        env_->SetIntField(mcInstance_, g_cache.useCooldownField, 0);
        if (env_->ExceptionCheck()) {
            env_->ExceptionClear();
            return false;
        }
    }
    return true;
}

bool Mc121GameView::clearMissDelay() {
    if (!env_ || !mcInstance_) return false;
    LockGuard lock(g_cacheMutex);
    if (!ResolveMissDelayField(env_, mcInstance_, g_cache)) return false;
    jint delay = env_->GetIntField(mcInstance_, g_cache.missDelayField);
    if (env_->ExceptionCheck()) {
        env_->ExceptionClear();
        return false;
    }
    if (delay != 0) {
        env_->SetIntField(mcInstance_, g_cache.missDelayField, 0);
        if (env_->ExceptionCheck()) {
            env_->ExceptionClear();
            return false;
        }
    }
    return true;
}

bool Mc121GameView::hasJumpCooldown() {
    if (!env_ || !mcInstance_) return false;
    LockGuard lock(g_cacheMutex);
    jobject player = GetPlayer(env_, mcInstance_, g_cache);
    if (!player) return false;
    const bool ok = ResolveJumpCooldownField(env_, player, g_cache);
    env_->DeleteLocalRef(player);
    return ok;
}

bool Mc121GameView::clearJumpCooldown() {
    if (!env_ || !mcInstance_) return false;
    LockGuard lock(g_cacheMutex);
    jobject player = GetPlayer(env_, mcInstance_, g_cache);
    if (!player) return false;
    if (!ResolveJumpCooldownField(env_, player, g_cache)) {
        env_->DeleteLocalRef(player);
        return false;
    }
    jint ticks = env_->GetIntField(player, g_cache.jumpCooldownField);
    if (env_->ExceptionCheck()) {
        env_->ExceptionClear();
        env_->DeleteLocalRef(player);
        return false;
    }
    bool ok = true;
    if (ticks > 0) {
        env_->SetIntField(player, g_cache.jumpCooldownField, 0);
        if (env_->ExceptionCheck()) {
            env_->ExceptionClear();
            ok = false;
        }
    }
    env_->DeleteLocalRef(player);
    return ok;
}

bool Mc121GameView::readGamma(float& out) {
    out = 0.0f;
    if (!env_ || !mcInstance_) return false;
    LockGuard lock(g_cacheMutex);
    if (!EnsureDoubleHelpers(env_, g_cache)) return false;
    jobject option = GetGammaOption(env_, mcInstance_, g_cache);
    if (!option) return false;
    jobject boxed = env_->GetObjectField(option, g_cache.optionValueField);
    if (env_->ExceptionCheck() || !boxed) {
        if (env_->ExceptionCheck()) env_->ExceptionClear();
        env_->DeleteLocalRef(option);
        return false;
    }
    if (!env_->IsInstanceOf(boxed, g_cache.doubleClass)) {
        env_->DeleteLocalRef(boxed);
        env_->DeleteLocalRef(option);
        return false;
    }
    jdouble value = env_->CallDoubleMethod(boxed, g_cache.doubleValueMethod);
    const bool ok = !env_->ExceptionCheck();
    if (!ok) env_->ExceptionClear();
    env_->DeleteLocalRef(boxed);
    env_->DeleteLocalRef(option);
    if (!ok || !std::isfinite(value)) return false;
    out = static_cast<float>(value);
    return true;
}

bool Mc121GameView::writeGamma(float value) {
    if (!env_ || !mcInstance_ || !std::isfinite(value)) return false;
    LockGuard lock(g_cacheMutex);
    if (!EnsureDoubleHelpers(env_, g_cache)) return false;
    jobject option = GetGammaOption(env_, mcInstance_, g_cache);
    if (!option) return false;
    jobject boxed = env_->CallStaticObjectMethod(
        g_cache.doubleClass, g_cache.doubleValueOfMethod, static_cast<jdouble>(value));
    if (env_->ExceptionCheck() || !boxed) {
        if (env_->ExceptionCheck()) env_->ExceptionClear();
        env_->DeleteLocalRef(option);
        return false;
    }
    env_->SetObjectField(option, g_cache.optionValueField, boxed);
    const bool ok = !env_->ExceptionCheck();
    if (!ok) env_->ExceptionClear();
    env_->DeleteLocalRef(boxed);
    env_->DeleteLocalRef(option);
    return ok;
}

int Mc121GameView::selectedSlot() {
    if (!env_ || !mcInstance_) return -1;
    LockGuard lock(g_cacheMutex);
    int slot = -1;
    return SelectedSlotLocked(env_, mcInstance_, g_cache, slot) ? slot : -1;
}

bool Mc121GameView::selectSlot(int slot) {
    if (!env_ || !mcInstance_ || slot < 0 || slot > 8) return false;
    LockGuard lock(g_cacheMutex);
    jobject player = GetPlayer(env_, mcInstance_, g_cache);
    if (!player) return false;
    jobject inventory = GetInventory(env_, player, g_cache);
    env_->DeleteLocalRef(player);
    if (!inventory) return false;
    EnsureInventoryMethods(env_, inventory, g_cache);
    bool ok = false;
    if (g_cache.setSelectedSlot) {
        env_->CallVoidMethod(inventory, g_cache.setSelectedSlot, static_cast<jint>(slot));
        ok = !env_->ExceptionCheck();
        if (!ok) env_->ExceptionClear();
    }
    if (!ok && g_cache.selectedSlotField) {
        env_->SetIntField(inventory, g_cache.selectedSlotField, static_cast<jint>(slot));
        ok = !env_->ExceptionCheck();
        if (!ok) env_->ExceptionClear();
    }
    env_->DeleteLocalRef(inventory);
    return ok;
}

bool Mc121GameView::selectSlotField(int slot) {
    if (!env_ || !mcInstance_) return false;
    LockGuard lock(g_cacheMutex);
    return SelectSlotFieldLocked(env_, mcInstance_, g_cache, slot);
}

bool Mc121GameView::readHotbarSlot(int slot, ItemStackInfo& out) {
    out = ItemStackInfo();
    if (!env_ || !mcInstance_ || slot < 0 || slot > 8) return false;
    LockGuard lock(g_cacheMutex);
    jobject player = GetPlayer(env_, mcInstance_, g_cache);
    if (!player) return false;
    jobject inventory = GetInventory(env_, player, g_cache);
    env_->DeleteLocalRef(player);
    if (!inventory) return false;
    EnsureInventoryMethods(env_, inventory, g_cache);
    if (!g_cache.inventoryGetItem) {
        env_->DeleteLocalRef(inventory);
        return false;
    }
    jobject stack = env_->CallObjectMethod(inventory, g_cache.inventoryGetItem,
        static_cast<jint>(slot));
    env_->DeleteLocalRef(inventory);
    if (env_->ExceptionCheck()) {
        env_->ExceptionClear();
        return false;
    }
    if (!stack) {
        out.empty = true;
        return true;
    }
    EnsureStackCoreMethods(env_, stack, g_cache);
    bool empty = false;
    if (g_cache.stackIsEmpty) {
        jboolean value = env_->CallBooleanMethod(stack, g_cache.stackIsEmpty);
        if (env_->ExceptionCheck()) env_->ExceptionClear();
        else empty = value == JNI_TRUE;
    }
    int count = 0;
    if (g_cache.stackGetCount) {
        jint value = env_->CallIntMethod(stack, g_cache.stackGetCount);
        if (env_->ExceptionCheck()) env_->ExceptionClear();
        else count = static_cast<int>(value);
    }
    if (g_cache.stackGetItem) {
        jobject item = env_->CallObjectMethod(stack, g_cache.stackGetItem);
        if (env_->ExceptionCheck()) {
            env_->ExceptionClear();
            item = nullptr;
        }
        if (item) {
            ResolveItemKeys(env_, classLoader_, g_cache);
            if (g_cache.itemTranslationKey) {
                jstring key = (jstring)env_->CallObjectMethod(
                    item, g_cache.itemTranslationKey);
                if (env_->ExceptionCheck()) env_->ExceptionClear();
                else if (key) {
                    out.itemKey = ReadJavaString(env_, key);
                    env_->DeleteLocalRef(key);
                }
            }
            out.itemClass = ObjectClassName(env_, item);
            out.coverKey = out.itemKey;
            if (out.coverKey.empty()) out.coverKey = StackDescriptionId(env_, g_cache, stack, item);
            EnsureBlockItemClassLocked(env_, classLoader_, g_cache);
            out.blockItemClassKnown = g_cache.blockItemClass != nullptr;
            if (g_cache.blockItemClass) {
                const jboolean match = env_->IsInstanceOf(item, g_cache.blockItemClass);
                if (env_->ExceptionCheck()) env_->ExceptionClear();
                else out.blockItem = match == JNI_TRUE;
            }
            out.empty = false;

            ResolveItemClassification(env_, classLoader_, g_cache);
            EnsureStackClassificationMethods(env_, stack, g_cache);
            if (g_cache.stackGetDamage) {
                jint damage = env_->CallIntMethod(stack, g_cache.stackGetDamage);
                if (env_->ExceptionCheck()) {
                    env_->ExceptionClear();
                } else {
                    out.damage = static_cast<int>(damage);
                    out.damageValid = true;
                }
            }
            if (g_cache.fishingRodClass) {
                const jboolean match = env_->IsInstanceOf(item, g_cache.fishingRodClass);
                if (env_->ExceptionCheck()) env_->ExceptionClear();
                else out.fishingRod = match == JNI_TRUE;
            }
            out.sword = IsItemSword(env_, g_cache, stack, item);
            out.axe = IsItemAxe(env_, g_cache, stack, item);
            out.mace = IsItemMace(env_, g_cache, item);
            out.potion = IsPotionItem(env_, g_cache, item, out.itemKey, out.itemClass);
            out.splashPotion = IsSplashPotionItem(
                env_, g_cache, stack, item, out.itemKey, out.itemClass);
            if (out.splashPotion) out.potion = true;
            if (out.splashPotion) {
                out.instantHealHp = InstantSplashHp(env_, classLoader_, g_cache, stack, item);
                out.healingSplashPotion = out.instantHealHp > 0 ||
                    IsHealingPotionStack(env_, g_cache, stack, item, out.itemKey);
            }
            env_->DeleteLocalRef(item);
        } else {
            empty = true;
        }
    } else {
        empty = true;
    }
    out.count = count;
    if (empty) {
        out = ItemStackInfo();
    }
    env_->DeleteLocalRef(stack);
    return true;
}

bool Mc121GameView::readCrosshair(CrosshairInfo& out) {
    return readCrosshairTarget(out, nullptr);
}

bool Mc121GameView::readCrosshairTarget(CrosshairInfo& out, jobject* target) {
    if (target) *target = nullptr;
    out = CrosshairInfo();
    if (!env_ || !mcInstance_) return false;
    LockGuard lock(g_cacheMutex);
    EnsureCrosshairField(env_, mcInstance_, g_cache);
    if (!g_cache.crosshairTargetField) return false;
    jobject hit = env_->GetObjectField(mcInstance_, g_cache.crosshairTargetField);
    if (env_->ExceptionCheck()) {
        env_->ExceptionClear();
        return false;
    }
    if (!hit) {
        out.valid = true;
        return true;
    }
    const int ordinal = HitResultOrdinalLocked(env_, classLoader_, g_cache, hit);
    if (ordinal < 0) {
        env_->DeleteLocalRef(hit);
        return false;
    }
    out.valid = true;
    if (ordinal == 1) {
        out.blockHit = true;
        bool container = false;
        int blockX = 0;
        int blockY = 0;
        int blockZ = 0;
        int blockFace = -1;
        bool blockPosValid = false;
        bool blockFaceValid = false;
        LookedAtBlockLocked(env_, classLoader_, mcInstance_, g_cache, container,
                            nullptr, &blockX, &blockY, &blockZ, &blockPosValid,
                            &blockFace, &blockFaceValid);
        out.containerBlock = container;
        out.blockX = blockX;
        out.blockY = blockY;
        out.blockZ = blockZ;
        out.blockPosValid = blockPosValid;
        out.blockFace = blockFace;
        out.blockFaceValid = blockFaceValid;
    } else if (ordinal == 2) {
        out.entityHit = true;
        if (!g_cache.entityHitGetEntity) {
            jclass hitCls = env_->GetObjectClass(hit);
            if (hitCls) {
                lc::EnsureMethodIDAnySig(env_, hitCls, &g_cache.entityHitGetEntity,
                    {"getEntity", "method_17782", "m_82443_"},
                    {"()Lnet/minecraft/world/entity/Entity;",
                     "()Lnet/minecraft/class_1297;",
                     "()Lnet/minecraft/entity/Entity;"});
                env_->DeleteLocalRef(hitCls);
            } else if (env_->ExceptionCheck()) {
                env_->ExceptionClear();
            }
        }
        if (g_cache.entityHitGetEntity) {
            jobject entity = env_->CallObjectMethod(hit, g_cache.entityHitGetEntity);
            if (env_->ExceptionCheck()) {
                env_->ExceptionClear();
                entity = nullptr;
            }
            if (entity) {
                if (!g_cache.entityGetId) {
                    jclass entCls = env_->GetObjectClass(entity);
                    if (entCls) {
                        lc::EnsureMethodID(env_, entCls, &g_cache.entityGetId,
                            {"getId", "getEntityId", "method_5628", "m_19879_",
                             "func_145782_y"}, "()I");
                        env_->DeleteLocalRef(entCls);
                    } else if (env_->ExceptionCheck()) {
                        env_->ExceptionClear();
                    }
                }
                if (g_cache.entityGetId) {
                    const jint id = env_->CallIntMethod(entity, g_cache.entityGetId);
                    if (env_->ExceptionCheck()) {
                        env_->ExceptionClear();
                    } else {
                        out.entityId = static_cast<int>(id);
                        out.entityIdValid = true;
                    }
                }
                const DWORD classNowMs = GetTickCount();
                const bool classRetryDue = g_cache.crosshairEntityClassAttemptMs == 0 ||
                    static_cast<DWORD>(classNowMs - g_cache.crosshairEntityClassAttemptMs) >= 2000u;
                if ((!g_cache.crosshairLivingClass || !g_cache.crosshairPlayerClass) &&
                    classRetryDue) {
                    g_cache.crosshairEntityClassAttemptMs = classNowMs != 0 ? classNowMs : 1;
                    if (!g_cache.crosshairLivingClass) {
                        g_cache.crosshairLivingClass =
                            LoadGlobalClassCandidates(env_, classLoader_, {
                                "net.minecraft.class_1309",
                                "net.minecraft.world.entity.LivingEntity",
                                "net.minecraft.entity.LivingEntity"});
                    }
                    if (!g_cache.crosshairPlayerClass) {
                        g_cache.crosshairPlayerClass =
                            LoadGlobalClassCandidates(env_, classLoader_, {
                                "net.minecraft.class_1657",
                                "net.minecraft.world.entity.player.Player",
                                "net.minecraft.entity.player.PlayerEntity"});
                    }
                }
                if (g_cache.crosshairLivingClass) {
                    const jboolean isLiving =
                        env_->IsInstanceOf(entity, g_cache.crosshairLivingClass);
                    if (env_->ExceptionCheck()) {
                        env_->ExceptionClear();
                    } else {
                        out.entityIsLiving = isLiving == JNI_TRUE;
                        out.entityIsLivingKnown = true;
                    }
                }
                if (g_cache.crosshairPlayerClass) {
                    const jboolean isPlayer = env_->IsInstanceOf(entity, g_cache.crosshairPlayerClass);
                    if (env_->ExceptionCheck()) {
                        env_->ExceptionClear();
                    } else {
                        out.entityIsPlayer = isPlayer == JNI_TRUE;
                        out.entityIsPlayerKnown = true;
                    }
                }
                if (target) *target = entity;
                else env_->DeleteLocalRef(entity);
            }
        }
    }
    env_->DeleteLocalRef(hit);
    return true;
}

bool Mc121GameView::readSneaking(bool& out) {
    out = false;
    if (!env_ || !mcInstance_) return false;
    LockGuard lock(g_cacheMutex);
    jobject player = GetPlayer(env_, mcInstance_, g_cache);
    if (!player) return false;
    EnsurePlayerStateMethods(env_, player, classLoader_, g_cache);
    bool ok = false;
    if (g_cache.isSneakingMethod) {
        const jboolean value = env_->CallBooleanMethod(player, g_cache.isSneakingMethod);
        if (env_->ExceptionCheck()) env_->ExceptionClear();
        else {
            out = value == JNI_TRUE;
            ok = true;
        }
    }
    env_->DeleteLocalRef(player);
    return ok;
}

bool Mc121GameView::readMaxHealth(float& out) {
    if (!env_ || !mcInstance_) return false;
    LockGuard lock(g_cacheMutex);
    jobject player = GetPlayer(env_, mcInstance_, g_cache);
    if (!player) return false;
    if (!g_cache.getMaxHealthMethod) {
        jclass cls = env_->GetObjectClass(player);
        if (env_->ExceptionCheck()) env_->ExceptionClear();
        else if (cls) {
            lc::EnsureMethodID(env_, cls, &g_cache.getMaxHealthMethod, {"method_6063", "getMaxHealth", "m_21233_"}, "()F");
            env_->DeleteLocalRef(cls);
        }
    }
    const float hp = g_cache.getMaxHealthMethod ? env_->CallFloatMethod(player, g_cache.getMaxHealthMethod) : 0.0f;
    const bool failed = env_->ExceptionCheck();
    if (failed) env_->ExceptionClear();
    env_->DeleteLocalRef(player);
    if (failed || !std::isfinite(hp) || hp <= 0.0f) return false;
    out = hp;
    return true;
}

bool Mc121GameView::readHealth(float& out) {
    out = 0.0f;
    if (!env_ || !mcInstance_) return false;
    LockGuard lock(g_cacheMutex);
    jobject player = GetPlayer(env_, mcInstance_, g_cache);
    if (!player) return false;
    EnsurePlayerStateMethods(env_, player, classLoader_, g_cache);
    bool ok = false;
    if (g_cache.getHealthMethod) {
        const jfloat health = env_->CallFloatMethod(player, g_cache.getHealthMethod);
        if (env_->ExceptionCheck()) env_->ExceptionClear();
        else if (std::isfinite(static_cast<double>(health))) {
            out = static_cast<float>(health);
            ok = true;
        }
    }
    env_->DeleteLocalRef(player);
    return ok;
}

bool Mc121GameView::readMotion(MotionState& out) {
    out = MotionState();
    if (!env_ || !mcInstance_) return false;
    LockGuard lock(g_cacheMutex);
    jobject player = GetPlayer(env_, mcInstance_, g_cache);
    if (!player) return false;
    EnsurePlayerStateMethods(env_, player, classLoader_, g_cache);
    bool ok = false;
    if (g_cache.getVelocityMethod) {
        jobject vel = env_->CallObjectMethod(player, g_cache.getVelocityMethod);
        if (env_->ExceptionCheck()) {
            env_->ExceptionClear();
            vel = nullptr;
        }
        if (vel) {
            bool fieldsOk = g_cache.vec3X && g_cache.vec3Y && g_cache.vec3Z;
            if (!fieldsOk) {
                EnsureVec3Fields(env_, classLoader_, vel, g_cache);
                fieldsOk = g_cache.vec3X && g_cache.vec3Y && g_cache.vec3Z;
            }
            if (fieldsOk) {
                const jdouble x = env_->GetDoubleField(vel, g_cache.vec3X);
                if (env_->ExceptionCheck()) {
                    env_->ExceptionClear();
                } else {
                    const jdouble y = env_->GetDoubleField(vel, g_cache.vec3Y);
                    if (env_->ExceptionCheck()) {
                        env_->ExceptionClear();
                    } else {
                        const jdouble z = env_->GetDoubleField(vel, g_cache.vec3Z);
                        if (env_->ExceptionCheck()) {
                            env_->ExceptionClear();
                        } else if (std::isfinite(x) && std::isfinite(y) && std::isfinite(z)) {
                            out.x = x;
                            out.y = y;
                            out.z = z;
                            out.valid = true;
                            ok = true;
                        }
                    }
                }
            }
            env_->DeleteLocalRef(vel);
        }
    }
    env_->DeleteLocalRef(player);
    return ok;
}

bool Mc121GameView::writeMotion(const MotionState& motion) {
    if (!env_ || !mcInstance_) return false;
    if (!std::isfinite(motion.x) || !std::isfinite(motion.y) || !std::isfinite(motion.z)) {
        return false;
    }
    LockGuard lock(g_cacheMutex);
    jobject player = GetPlayer(env_, mcInstance_, g_cache);
    if (!player) return false;
    EnsurePlayerStateMethods(env_, player, classLoader_, g_cache);
    bool ok = false;
    if (g_cache.setVelocityXYZMethod) {
        env_->CallVoidMethod(player, g_cache.setVelocityXYZMethod,
            static_cast<jdouble>(motion.x),
            static_cast<jdouble>(motion.y),
            static_cast<jdouble>(motion.z));
        ok = !env_->ExceptionCheck();
        if (!ok) env_->ExceptionClear();
    }
    if (!ok && g_cache.setVelocityVecMethod) {
        if (!g_cache.vec3Class) {
            g_cache.vec3Class = LoadGlobalClassCandidates(env_, classLoader_, {
                "net.minecraft.class_243",
                "net.minecraft.world.phys.Vec3",
                "net.minecraft.util.math.Vec3d"});
        }
        if (g_cache.vec3Class && !g_cache.vec3Ctor) {
            lc::EnsureMethodID(env_, g_cache.vec3Class, &g_cache.vec3Ctor,
                {"<init>"}, "(DDD)V");
        }
        if (g_cache.vec3Class && g_cache.vec3Ctor) {
            jobject vec = env_->NewObject(g_cache.vec3Class, g_cache.vec3Ctor,
                static_cast<jdouble>(motion.x),
                static_cast<jdouble>(motion.y),
                static_cast<jdouble>(motion.z));
            if (env_->ExceptionCheck() || !vec) {
                if (env_->ExceptionCheck()) env_->ExceptionClear();
            } else {
                env_->CallVoidMethod(player, g_cache.setVelocityVecMethod, vec);
                ok = !env_->ExceptionCheck();
                if (!ok) env_->ExceptionClear();
                env_->DeleteLocalRef(vec);
            }
        }
    }
    env_->DeleteLocalRef(player);
    return ok;
}

bool Mc121GameView::writeHurtTime(int value) {
    if (!env_ || !mcInstance_) return false;
    LockGuard lock(g_cacheMutex);
    jobject player = GetPlayer(env_, mcInstance_, g_cache);
    if (!player) return false;
    EnsureEntityMethods(env_, player, g_cache);
    bool ok = false;
    if (g_cache.hurtTime) {
        env_->SetIntField(player, g_cache.hurtTime, static_cast<jint>(value));
        ok = !env_->ExceptionCheck();
        if (!ok) env_->ExceptionClear();
    }
    env_->DeleteLocalRef(player);
    return ok;
}

bool Mc121GameView::readFluidState(bool& inWater, bool& inLava) {
    inWater = false;
    inLava = false;
    if (!env_ || !mcInstance_) return false;
    LockGuard lock(g_cacheMutex);
    jobject player = GetPlayer(env_, mcInstance_, g_cache);
    if (!player) return false;
    EnsurePlayerStateMethods(env_, player, classLoader_, g_cache);
    bool ok = false;
    if (g_cache.isTouchingWaterMethod && g_cache.isInLavaMethod) {
        const jboolean water = env_->CallBooleanMethod(player, g_cache.isTouchingWaterMethod);
        if (env_->ExceptionCheck()) {
            env_->ExceptionClear();
        } else {
            const jboolean lava = env_->CallBooleanMethod(player, g_cache.isInLavaMethod);
            if (env_->ExceptionCheck()) {
                env_->ExceptionClear();
            } else {
                inWater = water == JNI_TRUE;
                inLava = lava == JNI_TRUE;
                ok = true;
            }
        }
    }
    env_->DeleteLocalRef(player);
    return ok;
}

bool Mc121GameView::readFallGuards(FallGuards& out) {
    out = FallGuards();
    if (!env_ || !mcInstance_) return false;
    LockGuard lock(g_cacheMutex);
    jobject player = GetPlayer(env_, mcInstance_, g_cache);
    if (!player) return false;
    if (!g_cache.fallGuardsAttempted) {
        jclass playerCls = env_->GetObjectClass(player);
        if (env_->ExceptionCheck() || !playerCls) {
            if (env_->ExceptionCheck()) env_->ExceptionClear();
            if (playerCls) env_->DeleteLocalRef(playerCls);
        } else {
            g_cache.fallGuardsAttempted = true;
            lc::EnsureMethodID(env_, playerCls, &g_cache.onClimbableMethod,
                {"isClimbing", "method_6101", "onClimbable"}, "()Z");
            lc::EnsureMethodID(env_, playerCls, &g_cache.isPassengerMethod,
                {"hasVehicle", "method_5765", "isPassenger"}, "()Z");
            lc::EnsureMethodIDAnySig(env_, playerCls, &g_cache.isFallFlyingMethod,
                {"method_6128", "isFallFlying", "isGliding"}, {"()Z"});
            lc::EnsureMethodIDAnySig(env_, playerCls, &g_cache.getAbilitiesMethod,
                {"method_31549", "getAbilities"},
                {"()Lnet/minecraft/class_1656;",
                 "()Lnet/minecraft/entity/player/PlayerAbilities;",
                 "()Lnet/minecraft/world/entity/player/Abilities;"});
            env_->DeleteLocalRef(playerCls);
        }
    }
    bool anyOk = false;
    if (g_cache.onClimbableMethod) {
        const jboolean value = env_->CallBooleanMethod(player, g_cache.onClimbableMethod);
        if (env_->ExceptionCheck()) env_->ExceptionClear();
        else { out.climbing = (value == JNI_TRUE); anyOk = true; }
    }
    if (g_cache.isPassengerMethod) {
        const jboolean value = env_->CallBooleanMethod(player, g_cache.isPassengerMethod);
        if (env_->ExceptionCheck()) env_->ExceptionClear();
        else { out.riding = (value == JNI_TRUE); anyOk = true; }
    }
    if (g_cache.isFallFlyingMethod) {
        const jboolean value = env_->CallBooleanMethod(player, g_cache.isFallFlyingMethod);
        if (env_->ExceptionCheck()) env_->ExceptionClear();
        else { if (value == JNI_TRUE) out.flying = true; anyOk = true; }
    }
    if (g_cache.getAbilitiesMethod) {
        jobject abilities = env_->CallObjectMethod(player, g_cache.getAbilitiesMethod);
        if (env_->ExceptionCheck()) {
            env_->ExceptionClear();
            abilities = nullptr;
        }
        if (abilities) {
            if (!g_cache.abilitiesFlyingField) {
                jclass abilitiesCls = env_->GetObjectClass(abilities);
                if (env_->ExceptionCheck() || !abilitiesCls) {
                    if (env_->ExceptionCheck()) env_->ExceptionClear();
                    if (abilitiesCls) env_->DeleteLocalRef(abilitiesCls);
                } else {
                    lc::EnsureFieldID(env_, abilitiesCls, &g_cache.abilitiesFlyingField,
                        {"field_7479", "flying"}, "Z");
                    env_->DeleteLocalRef(abilitiesCls);
                }
            }
            if (g_cache.abilitiesFlyingField) {
                const jboolean value = env_->GetBooleanField(abilities, g_cache.abilitiesFlyingField);
                if (env_->ExceptionCheck()) env_->ExceptionClear();
                else { if (value == JNI_TRUE) out.flying = true; anyOk = true; }
            }
            env_->DeleteLocalRef(abilities);
        }
    }
    env_->DeleteLocalRef(player);
    return anyOk;
}

bool Mc121GameView::readWorldIdentity(int& out) {
    out = 0;
    if (!env_ || !mcInstance_) return false;
    LockGuard lock(g_cacheMutex);
    jobject world = GetWorldObject(env_, mcInstance_, g_cache);
    if (!world) return false;
    if (!g_cache.systemClass) {
        g_cache.systemClass = LoadGlobalClassCandidates(env_, classLoader_, {"java.lang.System"});
    }
    if (g_cache.systemClass && !g_cache.systemIdentityHashCode) {
        lc::EnsureStaticMethodID(env_, g_cache.systemClass,
            &g_cache.systemIdentityHashCode, {"identityHashCode"},
            "(Ljava/lang/Object;)I");
    }
    bool ok = false;
    if (g_cache.systemClass && g_cache.systemIdentityHashCode) {
        const jint identity = env_->CallStaticIntMethod(
            g_cache.systemClass, g_cache.systemIdentityHashCode, world);
        if (env_->ExceptionCheck()) env_->ExceptionClear();
        else {
            out = static_cast<int>(identity);
            ok = true;
        }
    }
    env_->DeleteLocalRef(world);
    return ok;
}

bool Mc121GameView::readWorldMinY(int& out) {
    out = 0;
    if (!env_ || !mcInstance_) return false;
    LockGuard lock(g_cacheMutex);
    jobject world = GetWorldObject(env_, mcInstance_, g_cache);
    if (!world) return false;
    if (!g_cache.worldGetMinY && !g_cache.worldGetMinYAttempted) {
        g_cache.worldGetMinYAttempted = true;
        jclass wcls = env_->GetObjectClass(world);
        if (wcls) {
            lc::EnsureMethodID(env_, wcls, &g_cache.worldGetMinY,
                {"getBottomY", "getMinY", "getMinBuildHeight", "method_31607"},
                "()I");
            env_->DeleteLocalRef(wcls);
        } else if (env_->ExceptionCheck()) {
            env_->ExceptionClear();
        }
    }
    bool ok = false;
    if (g_cache.worldGetMinY) {
        const jint minY = env_->CallIntMethod(world, g_cache.worldGetMinY);
        if (env_->ExceptionCheck()) env_->ExceptionClear();
        else {
            out = static_cast<int>(minY);
            ok = true;
        }
    }
    env_->DeleteLocalRef(world);
    return ok;
}

bool Mc121GameView::findBestToolSlotForLookedBlock(int& outSlot) {
    outSlot = -1;
    if (!env_ || !mcInstance_) return false;
    LockGuard lock(g_cacheMutex);
    bool containerIgnored = false;
    jobject blockState = nullptr;
    if (!LookedAtBlockLocked(env_, classLoader_, mcInstance_, g_cache,
                             containerIgnored, &blockState) || !blockState) {
        if (blockState) env_->DeleteLocalRef(blockState);
        return false;
    }
    jobject player = GetPlayer(env_, mcInstance_, g_cache);
    if (!player) {
        env_->DeleteLocalRef(blockState);
        return false;
    }
    jobject inventory = GetInventory(env_, player, g_cache);
    env_->DeleteLocalRef(player);
    if (!inventory) {
        env_->DeleteLocalRef(blockState);
        return false;
    }
    EnsureInventoryMethods(env_, inventory, g_cache);
    if (!g_cache.inventoryGetItem) {
        env_->DeleteLocalRef(inventory);
        env_->DeleteLocalRef(blockState);
        return false;
    }
    ResolveItemClassification(env_, classLoader_, g_cache);
    float bestSpeed = 1.0f;
    int bestSlot = -1;
    for (int i = 0; i < 9; ++i) {
        jobject stack = env_->CallObjectMethod(inventory, g_cache.inventoryGetItem,
            static_cast<jint>(i));
        if (env_->ExceptionCheck()) {
            env_->ExceptionClear();
            stack = nullptr;
        }
        if (!stack) continue;
        EnsureStackCoreMethods(env_, stack, g_cache);
        if (g_cache.stackIsEmpty) {
            const jboolean isEmpty = env_->CallBooleanMethod(stack, g_cache.stackIsEmpty);
            if (env_->ExceptionCheck()) env_->ExceptionClear();
            else if (isEmpty == JNI_TRUE) {
                env_->DeleteLocalRef(stack);
                continue;
            }
        }
        float speed = 1.0f;
        if (g_cache.stackGetMiningSpeed) {
            speed = env_->CallFloatMethod(stack, g_cache.stackGetMiningSpeed, blockState);
            if (env_->ExceptionCheck()) {
                env_->ExceptionClear();
                speed = 1.0f;
            }
        }
        if (g_cache.stackGetItem) {
            jobject item = env_->CallObjectMethod(stack, g_cache.stackGetItem);
            if (env_->ExceptionCheck()) {
                env_->ExceptionClear();
                item = nullptr;
            }
            if (item) {
                if (IsItemSword(env_, g_cache, stack, item) && speed <= 1.5f) {
                    speed /= 2.0f;
                }
                env_->DeleteLocalRef(item);
            }
        }
        if (speed > bestSpeed) {
            bestSpeed = speed;
            bestSlot = i;
        }
        env_->DeleteLocalRef(stack);
    }
    outSlot = bestSlot;
    env_->DeleteLocalRef(inventory);
    env_->DeleteLocalRef(blockState);
    return true;
}

bool Mc121GameView::findBestWeaponSlot(int& outSlot) {
    outSlot = -1;
    if (!env_ || !mcInstance_) return false;
    LockGuard lock(g_cacheMutex);
    jobject player = GetPlayer(env_, mcInstance_, g_cache);
    if (!player) return false;
    jobject inventory = GetInventory(env_, player, g_cache);
    env_->DeleteLocalRef(player);
    if (!inventory) return false;
    EnsureInventoryMethods(env_, inventory, g_cache);
    if (!g_cache.inventoryGetItem) {
        env_->DeleteLocalRef(inventory);
        return false;
    }
    ResolveItemClassification(env_, classLoader_, g_cache);
    float bestScore = 0.0f;
    int bestWeapon = -1;
    for (int i = 0; i < 9; ++i) {
        jobject stack = env_->CallObjectMethod(inventory, g_cache.inventoryGetItem,
            static_cast<jint>(i));
        if (env_->ExceptionCheck()) {
            env_->ExceptionClear();
            stack = nullptr;
        }
        if (!stack) continue;
        EnsureStackCoreMethods(env_, stack, g_cache);
        if (g_cache.stackIsEmpty) {
            const jboolean isEmpty = env_->CallBooleanMethod(stack, g_cache.stackIsEmpty);
            if (env_->ExceptionCheck()) env_->ExceptionClear();
            else if (isEmpty == JNI_TRUE) {
                env_->DeleteLocalRef(stack);
                continue;
            }
        }
        if (g_cache.stackGetItem) {
            jobject item = env_->CallObjectMethod(stack, g_cache.stackGetItem);
            if (env_->ExceptionCheck()) {
                env_->ExceptionClear();
                item = nullptr;
            }
            if (item) {
                float score = 0.0f;
                if (IsItemSword(env_, g_cache, stack, item)) {
                    score = 10.0f;
                } else if (IsItemMace(env_, g_cache, item)) {
                    score = 9.5f;
                } else if (IsItemAxe(env_, g_cache, stack, item)) {
                    score = 8.0f;
                }
                if (score > bestScore) {
                    bestScore = score;
                    bestWeapon = i;
                }
                env_->DeleteLocalRef(item);
            }
        }
        env_->DeleteLocalRef(stack);
    }
    outSlot = bestWeapon;
    env_->DeleteLocalRef(inventory);
    return true;
}

bool Mc121GameView::readBlockReachDistance(double& out) {
    out = 4.5;
    if (!env_ || !mcInstance_) return false;
    LockGuard lock(g_cacheMutex);
    jobject player = GetPlayer(env_, mcInstance_, g_cache);
    if (!player) return false;
    EnsurePlayerStateMethods(env_, player, classLoader_, g_cache);
    bool ok = false;
    if (g_cache.blockReachDoubleMethod) {
        const jdouble value = env_->CallDoubleMethod(player, g_cache.blockReachDoubleMethod);
        if (env_->ExceptionCheck()) env_->ExceptionClear();
        else if (std::isfinite(value) && value > 0.0) {
            out = static_cast<double>(value);
            ok = true;
        }
    } else if (g_cache.blockReachFloatMethod) {
        const jfloat value = env_->CallFloatMethod(player, g_cache.blockReachFloatMethod);
        if (env_->ExceptionCheck()) env_->ExceptionClear();
        else if (std::isfinite(static_cast<double>(value)) && value > 0.0f) {
            out = static_cast<double>(value);
            ok = true;
        }
    }
    env_->DeleteLocalRef(player);
    return ok;
}

bool Mc121GameView::readPartialTicks(float& out) {
    out = 1.0f;
    if (!env_ || !mcInstance_) return false;
    LockGuard lock(g_cacheMutex);
    EnsureTickCounterResolver(env_, mcInstance_, g_cache);
    jobject counter = nullptr;
    if (g_cache.tickCounterField) {
        counter = env_->GetObjectField(mcInstance_, g_cache.tickCounterField);
        if (env_->ExceptionCheck()) {
            env_->ExceptionClear();
            counter = nullptr;
        }
    } else if (g_cache.tickCounterGetter) {
        counter = env_->CallObjectMethod(mcInstance_, g_cache.tickCounterGetter);
        if (env_->ExceptionCheck()) {
            env_->ExceptionClear();
            counter = nullptr;
        }
    }
    if (!counter) return false;
    EnsureTickProgressResolver(env_, counter, g_cache);
    bool ok = false;
    if (g_cache.tickProgressBoolMethod) {
        const jfloat value = env_->CallFloatMethod(
            counter, g_cache.tickProgressBoolMethod, JNI_FALSE);
        if (env_->ExceptionCheck()) env_->ExceptionClear();
        else if (std::isfinite(static_cast<double>(value))) {
            out = static_cast<float>(value);
            ok = true;
        }
    } else if (g_cache.tickProgressMethod) {
        const jfloat value = env_->CallFloatMethod(counter, g_cache.tickProgressMethod);
        if (env_->ExceptionCheck()) env_->ExceptionClear();
        else if (std::isfinite(static_cast<double>(value))) {
            out = static_cast<float>(value);
            ok = true;
        }
    } else if (g_cache.tickProgressField) {
        const jfloat value = env_->GetFloatField(counter, g_cache.tickProgressField);
        if (env_->ExceptionCheck()) env_->ExceptionClear();
        else if (std::isfinite(static_cast<double>(value))) {
            out = static_cast<float>(value);
            ok = true;
        }
    }
    env_->DeleteLocalRef(counter);
    return ok;
}

bool Mc121GameView::removePotionEffect(PotionEffect effect) {
    if (!env_ || !mcInstance_) return false;
    if (effect == PotionEffect::Blindness) {
        // Blindness stays in the effect map; the render hook suppresses only fog.
        return false;
    }
    LockGuard lock(g_cacheMutex);
    EnsureAntiDebuffMappings(env_, classLoader_, g_cache);
    jobject holder = EffectHolderFor(effect, g_cache);
    if (!holder || !g_cache.removeEffectMethod) return false;
    jobject player = GetPlayer(env_, mcInstance_, g_cache);
    if (!player) return false;
    env_->CallBooleanMethod(player, g_cache.removeEffectMethod, holder);
    const bool ok = !env_->ExceptionCheck();
    if (!ok) env_->ExceptionClear();
    env_->DeleteLocalRef(player);
    return ok;
}

bool Mc121GameView::queryPotionEffect(PotionEffect effect, PotionEffectStatus& out) {
    out = PotionEffectStatus();
    if (!env_ || !mcInstance_) return false;
    LockGuard lock(g_cacheMutex);
    EnsureAntiDebuffMappings(env_, classLoader_, g_cache);
    out.queryAvailable = g_cache.hasEffectMethod != nullptr;
    jobject holder = EffectHolderFor(effect, g_cache);
    out.holderAvailable = holder != nullptr;
    if (!out.queryAvailable || !holder) return false;
    jobject player = GetPlayer(env_, mcInstance_, g_cache);
    if (!player) return false;
    const jboolean active = env_->CallBooleanMethod(player, g_cache.hasEffectMethod, holder);
    const bool ok = !env_->ExceptionCheck();
    if (!ok) env_->ExceptionClear();
    else out.active = active == JNI_TRUE;
    env_->DeleteLocalRef(player);
    return ok;
}

bool Mc121GameView::armAntiDebuffFogHook() {
    if (!env_ || !mcInstance_) return false;
    LockGuard lock(g_cacheMutex);
    EnsureAntiDebuffMappings(env_, classLoader_, g_cache);
    if (!g_cache.effectBlindnessHolder || !g_cache.hasEffectMethod) return false;
    if (!g_cache.blindnessHookBound) {
        anti_debuff_jvmti::BindBlindness(env_, g_cache.effectBlindnessHolder,
                                         g_cache.hasEffectMethod);
        g_cache.blindnessHookBound = true;
    }
    return anti_debuff_jvmti::Arm(env_, classLoader_);
}

bool Mc121GameView::readLook(double& yaw, double& pitch) {
    yaw = 0.0;
    pitch = 0.0;
    if (!env_ || !mcInstance_) return false;
    LockGuard lock(g_cacheMutex);
    jobject player = GetPlayer(env_, mcInstance_, g_cache);
    if (!player) return false;
    EnsureEntityMethods(env_, player, g_cache);
    bool ok = false;
    if (g_cache.getYaw && g_cache.getPitch) {
        const jfloat y = env_->CallFloatMethod(player, g_cache.getYaw);
        if (env_->ExceptionCheck()) {
            env_->ExceptionClear();
        } else {
            const jfloat p = env_->CallFloatMethod(player, g_cache.getPitch);
            if (env_->ExceptionCheck()) {
                env_->ExceptionClear();
            } else if (std::isfinite(y) && std::isfinite(p)) {
                yaw = static_cast<double>(y);
                pitch = static_cast<double>(p);
                ok = true;
            }
        }
    }
    env_->DeleteLocalRef(player);
    return ok;
}

bool Mc121GameView::readBodyYaw(double& bodyYaw) {
    // Modern has no separate body yaw to preserve; callers restore originalYaw.
    double yaw = 0.0;
    double pitch = 0.0;
    bodyYaw = readLook(yaw, pitch) ? yaw : 0.0;
    return false;
}

bool Mc121GameView::writeLook(double yaw, double pitch, double bodyYaw) {
    if (!env_ || !mcInstance_) return false;
    LockGuard lock(g_cacheMutex);
    jobject player = GetPlayer(env_, mcInstance_, g_cache);
    if (!player) return false;
    EnsurePlayerLookSettersLocked(env_, player, g_cache);
    bool ok = false;
    if (g_cache.setYaw && g_cache.setPitch) {
        float writeYaw = 0.0f, writePitch = 0.0f, writeBody = 0.0f;
        if (!killaura::SanitizeLookForWrite(
                static_cast<float>(yaw), static_cast<float>(pitch),
                static_cast<float>(bodyYaw),
                &writeYaw, &writePitch, &writeBody)) {
            env_->DeleteLocalRef(player);
            return false;
        }
        env_->CallVoidMethod(player, g_cache.setYaw, static_cast<jfloat>(writeYaw));
        if (env_->ExceptionCheck()) {
            env_->ExceptionClear();
        } else {
            env_->CallVoidMethod(player, g_cache.setPitch, static_cast<jfloat>(writePitch));
            if (env_->ExceptionCheck()) {
                env_->ExceptionClear();
            } else {
                ok = true;
                if (g_cache.setBodyYaw) {
                    env_->CallVoidMethod(player, g_cache.setBodyYaw, static_cast<jfloat>(writeBody));
                    if (env_->ExceptionCheck()) env_->ExceptionClear();
                }
            }
        }
    }
    env_->DeleteLocalRef(player);
    return ok;
}

bool Mc121GameView::readSelectedSlot(int& outSlot) {
    outSlot = -1;
    if (!env_ || !mcInstance_) return false;
    LockGuard lock(g_cacheMutex);
    jobject player = GetPlayer(env_, mcInstance_, g_cache);
    if (!player) return false;
    jobject inventory = GetInventory(env_, player, g_cache);
    env_->DeleteLocalRef(player);
    if (!inventory) return false;
    int slot = -1;
    const bool ok = ReadSelectedSlotLocked(env_, g_cache, inventory, slot);
    env_->DeleteLocalRef(inventory);
    if (!ok) return false;
    outSlot = slot;
    return true;
}

bool Mc121GameView::readBlockCell(int x, int y, int z, int& kind) {
    kind = -1;
    if (!env_ || !mcInstance_) return false;
    LockGuard lock(g_cacheMutex);
    jobject world = GetWorldObject(env_, mcInstance_, g_cache);
    if (!world) return false;
    bool ok = false;
    if (EnsureBlockQuery(env_, classLoader_, g_cache)) {
        EnsureWorldGetBlockState(env_, world, g_cache);
        if (g_cache.worldGetBlockState) {
            jobject pos = env_->NewObject(g_cache.blockPosClass, g_cache.blockPosCtor,
                static_cast<jint>(x), static_cast<jint>(y), static_cast<jint>(z));
            if (env_->ExceptionCheck() || !pos) {
                if (env_->ExceptionCheck()) env_->ExceptionClear();
                if (pos) env_->DeleteLocalRef(pos);
            } else {
                jobject state = env_->CallObjectMethod(world, g_cache.worldGetBlockState, pos);
                env_->DeleteLocalRef(pos);
                if (env_->ExceptionCheck() || !state) {
                    if (env_->ExceptionCheck()) env_->ExceptionClear();
                    if (state) env_->DeleteLocalRef(state);
                } else {
                    EnsureBlockStateMethodsLocked(env_, classLoader_, state, g_cache);
                    if (g_cache.blockStateIsAir && g_cache.blockStateIsReplaceable) {
                        const jboolean air =
                            env_->CallBooleanMethod(state, g_cache.blockStateIsAir);
                        if (env_->ExceptionCheck()) {
                            env_->ExceptionClear();
                        } else {
                            const jboolean replaceable =
                                env_->CallBooleanMethod(state, g_cache.blockStateIsReplaceable);
                            if (env_->ExceptionCheck()) {
                                env_->ExceptionClear();
                            } else {
                                kind = (air == JNI_TRUE || replaceable == JNI_TRUE) ? 0 : 1;
                                ok = true;
                            }
                        }
                    }
                    env_->DeleteLocalRef(state);
                }
            }
        }
    }
    env_->DeleteLocalRef(world);
    return ok;
}

bool Mc121GameView::readCellEntitiesEmpty(int x, int y, int z, bool& empty) {
    empty = false;
    if (!env_ || !mcInstance_) return false;
    LockGuard lock(g_cacheMutex);
    jobject world = GetWorldObject(env_, mcInstance_, g_cache);
    if (!world) return false;
    EnsureAabbClassLocked(env_, classLoader_, g_cache);
    EnsureWorldEntityMethodsLocked(env_, world, classLoader_, g_cache);
    EnsureListIsEmptyLocked(env_, g_cache);
    const bool canQuery = g_cache.aabbClass && g_cache.aabbCtor &&
        g_cache.listIsEmpty &&
        (g_cache.worldGetEntities ||
         (g_cache.worldGetEntities3 && g_cache.noSpectators));
    bool ok = false;
    if (canQuery) {
        const jdouble x0 = static_cast<jdouble>(x);
        const jdouble y0 = static_cast<jdouble>(y);
        const jdouble z0 = static_cast<jdouble>(z);
        jobject box = env_->NewObject(g_cache.aabbClass, g_cache.aabbCtor,
            x0, y0, z0, x0 + 1.0, y0 + 1.0, z0 + 1.0);
        if (env_->ExceptionCheck() || !box) {
            if (env_->ExceptionCheck()) env_->ExceptionClear();
            if (box) env_->DeleteLocalRef(box);
        } else {
            jobject entities = nullptr;
            if (g_cache.worldGetEntities3 && g_cache.noSpectators) {
                entities = env_->CallObjectMethod(world, g_cache.worldGetEntities3,
                    static_cast<jobject>(nullptr), box, g_cache.noSpectators);
                if (env_->ExceptionCheck()) {
                    env_->ExceptionClear();
                    entities = nullptr;
                }
            }
            if (!entities && g_cache.worldGetEntities) {
                entities = env_->CallObjectMethod(world, g_cache.worldGetEntities,
                    static_cast<jobject>(nullptr), box);
                if (env_->ExceptionCheck()) {
                    env_->ExceptionClear();
                    entities = nullptr;
                }
            }
            env_->DeleteLocalRef(box);
            if (entities) {
                const jboolean listEmpty =
                    env_->CallBooleanMethod(entities, g_cache.listIsEmpty);
                if (env_->ExceptionCheck()) {
                    env_->ExceptionClear();
                } else {
                    empty = listEmpty == JNI_TRUE;
                    ok = true;
                }
                env_->DeleteLocalRef(entities);
            }
        }
    }
    env_->DeleteLocalRef(world);
    return ok;
}

bool Mc121GameView::prepareBlockInMappings() {
    if (!env_ || !mcInstance_) return false;
    LockGuard lock(g_cacheMutex);
    return EnsureBlockInMappingsLocked(env_, mcInstance_, classLoader_, g_cache);
}

void Mc121GameView::resetBlockInMappings() {
    LockGuard lock(g_cacheMutex);
    DeleteGlobal(env_, g_cache.aabbClass);
    DeleteGlobal(env_, g_cache.blockItemClass);
    DeleteGlobalObject(env_, g_cache.noSpectators);
    g_cache.aabbCtor = nullptr;
    g_cache.worldGetEntities = nullptr;
    g_cache.worldGetEntities3 = nullptr;
    g_cache.listIsEmpty = nullptr;
    g_cache.blockStateIsReplaceable = nullptr;
    g_cache.blockHitGetDirection = nullptr;
    g_cache.posGetX = nullptr;
    g_cache.posGetY = nullptr;
    g_cache.posGetZ = nullptr;
    g_cache.getEyeY = nullptr;
    g_cache.setYaw = nullptr;
    g_cache.setPitch = nullptr;
    g_cache.setBodyYaw = nullptr;
    g_cache.blockItemClassLastResolveMs = 0;
    g_cache.blockInReady = false;
}

bool Mc121GameView::boundKeyDown(BoundKey key) {
    if (!env_ || !mcInstance_) {
        if (key == BoundKey::Back) return (GetAsyncKeyState('S') & 0x8000) != 0;
        return rawKeyDown(key == BoundKey::Sneak ? RawKey::Shift
                          : key == BoundKey::Jump ? RawKey::Space : RawKey::W);
    }
    LockGuard lock(g_cacheMutex);
    switch (key) {
    case BoundKey::Forward:
        return ForwardPhysicallyDown121(env_, mcInstance_, g_cache);
    case BoundKey::Back:
        return BackPhysicallyDown121(env_, mcInstance_, g_cache);
    case BoundKey::Jump: {
        jobject binding = GetBoundKey(env_, mcInstance_, g_cache, BoundKey::Jump);
        const bool down = JumpPhysicallyDown121(env_, binding, g_cache);
        if (binding) env_->DeleteLocalRef(binding);
        return down;
    }
    case BoundKey::Sneak:
        return SneakPhysicallyDown121(env_, mcInstance_, g_cache);
    case BoundKey::Sprint:
        return SprintPhysicallyDown121(env_, mcInstance_, g_cache);
    default:
        return false;
    }
}

bool Mc121GameView::rawKeyDown(RawKey key) {
    switch (key) {
    case RawKey::W: return (GetAsyncKeyState('W') & 0x8000) != 0;
    case RawKey::Shift: return (GetAsyncKeyState(VK_SHIFT) & 0x8000) != 0;
    case RawKey::Space: return (GetAsyncKeyState(VK_SPACE) & 0x8000) != 0;
    case RawKey::LeftMouse: return (GetAsyncKeyState(VK_LBUTTON) & 0x8000) != 0;
    case RawKey::RightMouse: return (GetAsyncKeyState(VK_RBUTTON) & 0x8000) != 0;
    default: return false;
    }
}

bool Mc121GameView::readBoundKeyState(BoundKey key, bool& out) {
    out = false;
    if (!env_ || !mcInstance_) return false;
    LockGuard lock(g_cacheMutex);
    jobject binding = GetBoundKey(env_, mcInstance_, g_cache, key);
    if (!binding) return false;
    EnsureKeyMapping(env_, binding, g_cache);
    bool ok = false;
    if (g_cache.keyIsDown) {
        const jboolean down = env_->CallBooleanMethod(binding, g_cache.keyIsDown);
        if (env_->ExceptionCheck()) {
            env_->ExceptionClear();
        } else {
            out = down == JNI_TRUE;
            ok = true;
        }
    }
    env_->DeleteLocalRef(binding);
    return ok;
}

bool Mc121GameView::readLocalAttackSignal(LocalAttackSignal& out) {
    out = LocalAttackSignal();
    if (!env_ || !mcInstance_) return false;
    LockGuard lock(g_cacheMutex);
    jobject player = GetPlayer(env_, mcInstance_, g_cache);
    if (!player) return false;
    EnsureEntityMethods(env_, player, g_cache);
    if (!g_cache.attackCounterField) {
        jclass playerCls = env_->GetObjectClass(player);
        if (playerCls) {
            lc::EnsureFieldID(env_, playerCls, &g_cache.attackCounterField,
                {"field_6273", "ticksSinceLastAttack", "attackStrengthTicker",
                 "f_20922_"},
                "I");
            env_->DeleteLocalRef(playerCls);
        } else if (env_->ExceptionCheck()) {
            env_->ExceptionClear();
        }
    }
    bool ok = false;
    if (g_cache.attackCounterField) {
        const jint value = env_->GetIntField(player, g_cache.attackCounterField);
        if (!env_->ExceptionCheck()) {
            out.counterValid = true;
            out.counter = static_cast<int>(value);
            out.available = true;
            ok = true;
        } else {
            env_->ExceptionClear();
        }
    }
    env_->DeleteLocalRef(player);
    return ok;
}

bool Mc121GameView::setBoundKeyPressed(BoundKey key, bool pressed) {
    if (!env_ || !mcInstance_) return false;
    LockGuard lock(g_cacheMutex);
    jobject binding = GetBoundKey(env_, mcInstance_, g_cache, key);
    if (!binding) return false;
    EnsureKeyMapping(env_, binding, g_cache);
    bool ok = false;
    if (g_cache.keySetPressed) {
        if (key == BoundKey::Jump && !pressed &&
            JumpPhysicallyDown121(env_, binding, g_cache)) {
            // User holds jump: keep it pressed and treat the release as done.
            ok = true;
        } else {
            bool writeDirect = true;
            if ((key == BoundKey::Sprint || key == BoundKey::Sneak) &&
                g_cache.keyIsDown) {
                jobject options = GetOptions(env_, mcInstance_, g_cache);
                if (options) {
                    const bool toggleMode =
                        ToggleOptionEnabled(env_, options, g_cache, key == BoundKey::Sprint);
                    env_->DeleteLocalRef(options);
                    if (toggleMode) {
                        // 26.x KeyMapping for Sprint/Sneak is a ToggleKeyMapping when
                        // the matching toggle option is enabled: setDown(true)
                        // toggles the current state and setDown(false) is ignored.
                        // Only toggle when the live state differs from the desired one.
                        const jboolean down = env_->CallBooleanMethod(binding, g_cache.keyIsDown);
                        if (!env_->ExceptionCheck()) {
                            if ((down == JNI_TRUE) == pressed) {
                                ok = true;
                                writeDirect = false;
                            } else {
                                env_->CallVoidMethod(binding, g_cache.keySetPressed, JNI_TRUE);
                                ok = !env_->ExceptionCheck();
                                if (!ok) env_->ExceptionClear();
                                writeDirect = false;
                            }
                        } else {
                            env_->ExceptionClear();
                        }
                    }
                }
            }
            if (writeDirect) {
                env_->CallVoidMethod(binding, g_cache.keySetPressed,
                    pressed ? JNI_TRUE : JNI_FALSE);
                ok = !env_->ExceptionCheck();
                if (!ok) env_->ExceptionClear();
            }
        }
    }
    env_->DeleteLocalRef(binding);
    return ok;
}

bool Mc121GameView::canSetBoundKey(BoundKey key) {
    if (!env_ || !mcInstance_) return false;
    LockGuard lock(g_cacheMutex);
    jobject binding = GetBoundKey(env_, mcInstance_, g_cache, key);
    if (!binding) return false;
    EnsureKeyMapping(env_, binding, g_cache);
    const bool ok = g_cache.keySetPressed != nullptr;
    env_->DeleteLocalRef(binding);
    return ok;
}

bool Mc121GameView::rightClickInput() {
    INPUT inputs[2] = {};
    inputs[0].type = INPUT_MOUSE;
    inputs[0].mi.dwFlags = MOUSEEVENTF_RIGHTDOWN;
    inputs[1].type = INPUT_MOUSE;
    inputs[1].mi.dwFlags = MOUSEEVENTF_RIGHTUP;
    return SendInput(2, inputs, sizeof(INPUT)) == 2;
}

void ResetMc121ViewCaches(JNIEnv* env) {
    LockGuard lock(g_cacheMutex);
    DeleteGlobal(env, g_cache.blockPosClass);
    DeleteGlobal(env, g_cache.hitResultClass);
    DeleteGlobal(env, g_cache.blockHitResultClass);
    DeleteGlobal(env, g_cache.entityHitResultClass);
    DeleteGlobal(env, g_cache.crosshairLivingClass);
    DeleteGlobal(env, g_cache.crosshairPlayerClass);
    DeleteGlobal(env, g_cache.chestBlockClass);
    DeleteGlobal(env, g_cache.enderChestBlockClass);
    DeleteGlobal(env, g_cache.trappedChestBlockClass);
    DeleteGlobal(env, g_cache.vec3Class);
    DeleteGlobal(env, g_cache.systemClass);
    DeleteGlobal(env, g_cache.fishingRodClass);
    DeleteGlobal(env, g_cache.swordClass);
    DeleteGlobal(env, g_cache.axeClass);
    DeleteGlobal(env, g_cache.maceClass);
    DeleteGlobal(env, g_cache.potionClass);
    DeleteGlobal(env, g_cache.splashPotionClass);
    DeleteGlobal(env, g_cache.potionContentsClass);
    DeleteGlobalObject(env, g_cache.potionContentsKey);
    DeleteGlobalObject(env, g_cache.healingPotion);
    DeleteGlobalObject(env, g_cache.strongHealingPotion);
    DeleteGlobal(env, g_cache.itemTagsClass);
    DeleteGlobal(env, g_cache.itemsClass);
    DeleteGlobal(env, g_cache.mobEffectsClass);
    DeleteGlobal(env, g_cache.aabbClass);
    DeleteGlobal(env, g_cache.blockItemClass);
    DeleteGlobal(env, g_cache.doubleClass);
    DeleteGlobalObject(env, g_cache.noSpectators);
    DeleteGlobalObject(env, g_cache.swordTag);
    DeleteGlobalObject(env, g_cache.axeTag);
    DeleteGlobalObject(env, g_cache.effectNauseaHolder);
    DeleteGlobalObject(env, g_cache.effectBlindnessHolder);
    DeleteGlobalObject(env, g_cache.effectDarknessHolder);
    g_cache = Mc121Cache();
}

} // namespace game
} // namespace lc
