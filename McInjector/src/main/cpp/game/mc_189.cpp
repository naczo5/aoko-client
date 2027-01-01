// game/mc_189.cpp
// Minecraft 1.8.9 GameView implementation. All 1.8.9-specific JNI discovery,
// Calamus/MCP/SRG naming, LWJGL input and Win32 fallbacks stay in this file.

#include "mc_189.h"
#include "rod_flight.h"

#include "../anti_debuff_jvmti.h"
#include "../block_in_core.h"
#include "../win_sync.h"
#include "../jni_core/lookup.h"

#include <windows.h>

#include <algorithm>
#include <cmath>
#include <string>
#include <utility>

namespace lc {
namespace game {

namespace {

struct Mc189Cache {
    RodPlayerList rodPlayers;
    jfieldID playerField = nullptr;
    jfieldID worldField = nullptr;
    jfieldID screenField = nullptr;
    jfieldID playerControllerField = nullptr;

    jfieldID posX = nullptr;
    jfieldID posY = nullptr;
    jfieldID posZ = nullptr;
    jfieldID yaw = nullptr;
    jfieldID pitch = nullptr;
    jfieldID onGround = nullptr;
    jfieldID hurtTime = nullptr;
    jfieldID ticksExisted = nullptr;
    jmethodID isSprinting = nullptr;
    jfieldID swingInProgressField = nullptr;
    jfieldID swingProgressIntField = nullptr;
    jfieldID ticksSinceLastSwingField = nullptr;
    jmethodID isSneaking = nullptr;
    jmethodID getHealth = nullptr;
    jmethodID getMaxHealth = nullptr;
    jfieldID motionX = nullptr;
    jfieldID motionY = nullptr;
    jfieldID motionZ = nullptr;
    jmethodID isInWater = nullptr;
    jmethodID handleLavaMovement = nullptr;
    jmethodID isOnLadder = nullptr;
    jmethodID isRiding = nullptr;
    jfieldID capabilitiesField = nullptr;
    jfieldID isFlyingField = nullptr;
    jmethodID isPotionActive = nullptr;
    jmethodID removePotionEffect = nullptr;
    jmethodID getEyeHeight = nullptr;
    jfieldID yawHead = nullptr;
    jfieldID renderYawOffset = nullptr;

    jfieldID gameSettingsField = nullptr;
    jfieldID keyBindForward = nullptr;
    jfieldID keyBindBack = nullptr;
    jfieldID keyBindJump = nullptr;
    jfieldID keyBindSneak = nullptr;
    jfieldID keyBindSprint = nullptr;
    jfieldID keyCodeField = nullptr;
    jfieldID pressedField = nullptr;
    jmethodID keyCodeMethod = nullptr;
    jmethodID setKeyBindStateMethod = nullptr;
    jclass keyBindingClass = nullptr;

    jclass lwjglKeyboard = nullptr;
    jmethodID keyboardIsKeyDown = nullptr;
    jclass lwjglMouse = nullptr;
    jmethodID mouseIsButtonDown = nullptr;

    jfieldID inventoryField = nullptr;
    jfieldID currentItemField = nullptr;
    jmethodID getStackInSlot = nullptr;
    jmethodID stackGetItem = nullptr;
    jmethodID stackIsEmpty = nullptr;
    jmethodID stackGetItemDamage = nullptr;
    jfieldID stackSizeField = nullptr;
    jmethodID itemGetUnlocalizedName = nullptr;

    jclass itemFishingRodClass = nullptr;
    jclass itemSwordClass = nullptr;
    jclass itemAxeClass = nullptr;
    jclass itemPotionClass = nullptr;
    jclass itemSplashPotionClass = nullptr;
    jclass itemClass = nullptr;
    jmethodID itemGetIdFromItem = nullptr;
    jmethodID potionGetEffects = nullptr;
    jmethodID potionEffectGetId = nullptr;
    jmethodID potionAmplifier = nullptr;
    jmethodID listSize = nullptr;
    jmethodID listGet = nullptr;
    jmethodID stackGetStrVsBlock = nullptr;
    jclass enchantHelperClass = nullptr;
    jmethodID enchantGetEnchantmentLevel = nullptr;

    jclass blockPosClass = nullptr;
    jmethodID blockPosCtor = nullptr;
    jmethodID blockPosGetX = nullptr;
    jmethodID blockPosGetY = nullptr;
    jmethodID blockPosGetZ = nullptr;
    jmethodID worldGetBlockState = nullptr;
    jmethodID stateGetBlock = nullptr;
    jmethodID blockGetMaterial = nullptr;
    jmethodID blockGetUnlocalizedName = nullptr;
    jmethodID materialIsSolid = nullptr;
    jmethodID materialIsReplaceable = nullptr;
    jmethodID worldGetEntities = nullptr;
    jclass axisAlignedBBClass = nullptr;
    jmethodID aabbCtor = nullptr;
    jmethodID listIsEmpty = nullptr;
    jmethodID blockItemGetBlock = nullptr;
    jclass itemBlockClass = nullptr;

    jfieldID objectMouseOver = nullptr;
    jfieldID pointedEntity = nullptr;
    jfieldID mopTypeOfHit = nullptr;
    jfieldID mopEntityHit = nullptr;
    jfieldID mopBlockPos = nullptr;
    jfieldID mopSideHit = nullptr;
    jmethodID mopGetBlockPos = nullptr;
    jmethodID enumName = nullptr;
    jmethodID getEntityId = nullptr;
    jclass blockClass = nullptr;
    jclass blockChestClass = nullptr;
    jclass blockEnderChestClass = nullptr;
    jmethodID blockGetIdFromBlock = nullptr;

    jfieldID leftClickCounter = nullptr;
    jfieldID rightClickDelayTimer = nullptr;
    jfieldID jumpTicksField = nullptr;
    jfieldID gammaSettingField = nullptr;
    DWORD nextJumpTicksResolveMs = 0;
    DWORD nextGammaResolveMs = 0;

    jmethodID getBlockReachDistance = nullptr;
    jfieldID timerField = nullptr;
    jfieldID renderPartialTicksField = nullptr;

    jclass potionClass = nullptr;
    jfieldID potionBlindnessField = nullptr;
    jfieldID potionConfusionField = nullptr;
    jobject blindnessPotion = nullptr;
    jobject confusionPotion = nullptr;
    bool antiDebuffFogBound = false;
    bool antiDebuffFogArmed = false;

    // Fishing bobber state (AutoRod hit/miss release).
    jfieldID fishEntityField = nullptr;
    bool fishEntityTried = false;
    jfieldID fishHookCaughtEntity = nullptr;
    jfieldID fishHookInGround = nullptr;
    jfieldID entityIsDead = nullptr;
    jclass entityLivingBaseClass = nullptr;
    bool fishHookMembersResolved = false;

    // Crosshair target classification for WTap hit confirmation.
    jclass crosshairLivingClass = nullptr;
    jclass crosshairPlayerClass = nullptr;
    DWORD crosshairEntityClassAttemptMs = 0;
};

Mc189Cache g_cache;
Mutex g_cacheMutex;

void DeleteGlobal(JNIEnv* env, jclass& cls) {
    if (env && cls) env->DeleteGlobalRef(cls);
    cls = nullptr;
}

void DeleteGlobalObject(JNIEnv* env, jobject& obj) {
    if (env && obj) env->DeleteGlobalRef(obj);
    obj = nullptr;
}

jclass LoadClass(JNIEnv* env, jobject classLoader, const char* dotName, const char* slashName) {
    if (!env || !dotName) return nullptr;
    if (classLoader) {
        jclass loaderCls = env->FindClass("java/lang/ClassLoader");
        if (loaderCls) {
            jmethodID load = env->GetMethodID(loaderCls, "loadClass",
                "(Ljava/lang/String;)Ljava/lang/Class;");
            if (load) {
                std::string translated = calamus189::TranslateClass(dotName);
                std::replace(translated.begin(), translated.end(), '/', '.');
                jstring name = env->NewStringUTF(translated.c_str());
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
    return lc::FindClass(env, slashName);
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

jobject GetPlayer(JNIEnv* env, jobject mcInstance, Mc189Cache& c) {
    if (!env || !mcInstance) return nullptr;
    jclass mcCls = env->GetObjectClass(mcInstance);
    if (!mcCls) {
        if (env->ExceptionCheck()) env->ExceptionClear();
        return nullptr;
    }
    lc::EnsureFieldIDAnySig(env, mcCls, &c.playerField,
        {"thePlayer", "field_71439_g"},
        {"Lnet/minecraft/client/entity/EntityPlayerSP;",
         "Lnet/minecraft/client/entity/EntityPlayer;",
         "Lnet/minecraft/client/entity/EntityLivingBase;"});
    env->DeleteLocalRef(mcCls);
    if (!c.playerField) return nullptr;
    jobject player = env->GetObjectField(mcInstance, c.playerField);
    if (env->ExceptionCheck() || !player) {
        if (env->ExceptionCheck()) env->ExceptionClear();
        return nullptr;
    }
    return player;
}

bool EnsurePlayerFields(JNIEnv* env, jobject player, Mc189Cache& c) {
    if (!env || !player) return false;
    jclass cls = env->GetObjectClass(player);
    if (!cls) {
        if (env->ExceptionCheck()) env->ExceptionClear();
        return false;
    }
    lc::EnsureFieldID(env, cls, &c.posX, {"posX", "field_70165_t"}, "D");
    lc::EnsureFieldID(env, cls, &c.posY, {"posY", "field_70163_u"}, "D");
    lc::EnsureFieldID(env, cls, &c.posZ, {"posZ", "field_70161_v"}, "D");
    lc::EnsureFieldID(env, cls, &c.yaw, {"rotationYaw", "field_70177_z"}, "F");
    lc::EnsureFieldID(env, cls, &c.pitch, {"rotationPitch", "field_70125_A"}, "F");
    lc::EnsureFieldID(env, cls, &c.onGround, {"onGround", "field_70122_E"}, "Z");
    lc::EnsureFieldID(env, cls, &c.hurtTime, {"hurtTime", "field_70737_aN"}, "I");
    lc::EnsureFieldID(env, cls, &c.ticksExisted, {"ticksExisted", "field_70173_aa"}, "I");
    lc::EnsureFieldID(env, cls, &c.inventoryField, {"inventory", "field_71071_by"},
        "Lnet/minecraft/entity/player/InventoryPlayer;");
    lc::EnsureMethodID(env, cls, &c.isSprinting, {"isSprinting", "func_70051_ag"}, "()Z");
    lc::EnsureFieldID(env, cls, &c.motionX, {"motionX", "field_70159_w"}, "D");
    lc::EnsureFieldID(env, cls, &c.motionY, {"motionY", "field_70181_x"}, "D");
    lc::EnsureFieldID(env, cls, &c.motionZ, {"motionZ", "field_70179_y"}, "D");
    lc::EnsureMethodID(env, cls, &c.isSneaking, {"isSneaking", "func_70093_af"}, "()Z");
    lc::EnsureMethodID(env, cls, &c.getHealth, {"getHealth", "func_110143_aJ", "bn"}, "()F");
    lc::EnsureMethodID(env, cls, &c.isInWater, {"isInWater", "func_70090_H"}, "()Z");
    lc::EnsureMethodID(env, cls, &c.handleLavaMovement,
        {"handleLavaMovement", "func_71061_d_", "func_180799_ab", "isInLava"}, "()Z");
    lc::EnsureMethodID(env, cls, &c.isOnLadder,
        {"isOnLadder", "func_70617_f_"}, "()Z");
    lc::EnsureMethodID(env, cls, &c.isRiding,
        {"isRiding", "func_70115_ae"}, "()Z");
    lc::EnsureFieldID(env, cls, &c.capabilitiesField,
        {"capabilities", "field_71075_bZ"},
        "Lnet/minecraft/entity/player/PlayerCapabilities;");
    lc::EnsureMethodID(env, cls, &c.isPotionActive,
        {"isPotionActive", "func_70644_a"}, "(Lnet/minecraft/potion/Potion;)Z");
    lc::EnsureMethodID(env, cls, &c.removePotionEffect,
        {"removePotionEffect", "func_82170_o"}, "(I)V");
    lc::EnsureMethodID(env, cls, &c.getEyeHeight,
        {"getEyeHeight", "func_70047_e"}, "()F");
    lc::EnsureFieldID(env, cls, &c.yawHead,
        {"rotationYawHead", "field_70759_as"}, "F");
    lc::EnsureFieldID(env, cls, &c.renderYawOffset,
        {"renderYawOffset", "field_70761_aq"}, "F");
    env->DeleteLocalRef(cls);
    return true;
}

bool EnsureGameSettingsField(JNIEnv* env, jobject mcInstance, Mc189Cache& c) {
    if (!env || !mcInstance) return false;
    if (c.gameSettingsField) return true;
    jclass mcCls = env->GetObjectClass(mcInstance);
    if (!mcCls) {
        if (env->ExceptionCheck()) env->ExceptionClear();
        return false;
    }
    lc::EnsureFieldID(env, mcCls, &c.gameSettingsField,
        {"gameSettings", "field_71474_y"},
        "Lnet/minecraft/client/settings/GameSettings;");
    env->DeleteLocalRef(mcCls);
    return c.gameSettingsField != nullptr;
}

jobject GetGameSettings(JNIEnv* env, jobject mcInstance, Mc189Cache& c) {
    if (!EnsureGameSettingsField(env, mcInstance, c)) return nullptr;
    jobject settings = env->GetObjectField(mcInstance, c.gameSettingsField);
    if (env->ExceptionCheck() || !settings) {
        if (env->ExceptionCheck()) env->ExceptionClear();
        return nullptr;
    }
    return settings;
}

jfieldID BoundKeyField(Mc189Cache& c, BoundKey key) {
    switch (key) {
    case BoundKey::Forward: return c.keyBindForward;
    case BoundKey::Back: return c.keyBindBack;
    case BoundKey::Jump: return c.keyBindJump;
    case BoundKey::Sneak: return c.keyBindSneak;
    case BoundKey::Sprint: return c.keyBindSprint;
    default: return nullptr;
    }
}

jobject GetBoundKey(JNIEnv* env, jobject mcInstance, Mc189Cache& c, BoundKey key) {
    if (!env || !mcInstance) return nullptr;
    jobject settings = GetGameSettings(env, mcInstance, c);
    if (!settings) return nullptr;
    jclass settingsCls = env->GetObjectClass(settings);
    if (settingsCls) {
        switch (key) {
        case BoundKey::Forward:
            lc::EnsureFieldID(env, settingsCls, &c.keyBindForward,
                {"keyBindForward", "field_74351_w"},
                "Lnet/minecraft/client/settings/KeyBinding;");
            break;
        case BoundKey::Back:
            lc::EnsureFieldID(env, settingsCls, &c.keyBindBack,
                {"keyBindBack", "field_74368_y"},
                "Lnet/minecraft/client/settings/KeyBinding;");
            break;
        case BoundKey::Jump:
            lc::EnsureFieldID(env, settingsCls, &c.keyBindJump,
                {"keyBindJump", "field_74314_A"},
                "Lnet/minecraft/client/settings/KeyBinding;");
            break;
        case BoundKey::Sneak:
            lc::EnsureFieldID(env, settingsCls, &c.keyBindSneak,
                {"keyBindSneak", "field_74311_E"},
                "Lnet/minecraft/client/settings/KeyBinding;");
            break;
        case BoundKey::Sprint:
            lc::EnsureFieldID(env, settingsCls, &c.keyBindSprint,
                {"keyBindSprint", "field_151444_V"},
                "Lnet/minecraft/client/settings/KeyBinding;");
            break;
        default:
            break;
        }
        env->DeleteLocalRef(settingsCls);
    } else if (env->ExceptionCheck()) {
        env->ExceptionClear();
    }
    jfieldID field = BoundKeyField(c, key);
    if (!field) {
        env->DeleteLocalRef(settings);
        return nullptr;
    }
    jobject binding = env->GetObjectField(settings, field);
    if (env->ExceptionCheck() || !binding) {
        if (env->ExceptionCheck()) env->ExceptionClear();
        env->DeleteLocalRef(settings);
        return nullptr;
    }
    env->DeleteLocalRef(settings);
    return binding;
}

void EnsureKeyBindingIds(JNIEnv* env, jobject key, Mc189Cache& c) {
    if (!env || !key) return;
    jclass keyCls = env->GetObjectClass(key);
    if (!keyCls) {
        if (env->ExceptionCheck()) env->ExceptionClear();
        return;
    }
    if (!c.keyBindingClass) c.keyBindingClass = (jclass)env->NewGlobalRef(keyCls);
    lc::EnsureMethodID(env, keyCls, &c.keyCodeMethod,
        {"getKeyCode", "func_151463_i"}, "()I");
    lc::EnsureFieldID(env, keyCls, &c.keyCodeField,
        {"keyCode", "field_74512_d"}, "I");
    lc::EnsureFieldID(env, keyCls, &c.pressedField,
        {"pressed", "field_74513_e"}, "Z");
    if (c.keyBindingClass) {
        lc::EnsureStaticMethodID(env, c.keyBindingClass, &c.setKeyBindStateMethod,
            {"setKeyBindState", "func_74510_a"}, "(IZ)V");
    }
    env->DeleteLocalRef(keyCls);
}

bool ReadKeyCode(JNIEnv* env, jobject key, Mc189Cache& c, int& out) {
    if (!env || !key) return false;
    EnsureKeyBindingIds(env, key, c);
    if (c.keyCodeMethod) {
        jint code = env->CallIntMethod(key, c.keyCodeMethod);
        if (env->ExceptionCheck()) {
            env->ExceptionClear();
            return false;
        }
        out = code;
        return true;
    }
    if (c.keyCodeField) {
        jint code = env->GetIntField(key, c.keyCodeField);
        if (env->ExceptionCheck()) {
            env->ExceptionClear();
            return false;
        }
        out = code;
        return true;
    }
    return false;
}

void EnsureLwjglInput(JNIEnv* env, jobject classLoader, Mc189Cache& c) {
    if (!c.lwjglKeyboard) {
        jclass cls = LoadClass(env, classLoader, "org.lwjgl.input.Keyboard",
            "org/lwjgl/input/Keyboard");
        if (cls) {
            c.lwjglKeyboard = (jclass)env->NewGlobalRef(cls);
            env->DeleteLocalRef(cls);
        }
    }
    if (!c.lwjglMouse) {
        jclass cls = LoadClass(env, classLoader, "org.lwjgl.input.Mouse",
            "org/lwjgl/input/Mouse");
        if (cls) {
            c.lwjglMouse = (jclass)env->NewGlobalRef(cls);
            env->DeleteLocalRef(cls);
        }
    }
    if (c.lwjglKeyboard && !c.keyboardIsKeyDown) {
        c.keyboardIsKeyDown = env->GetStaticMethodID(c.lwjglKeyboard, "isKeyDown", "(I)Z");
        if (env->ExceptionCheck()) {
            env->ExceptionClear();
            c.keyboardIsKeyDown = nullptr;
        }
    }
    if (c.lwjglMouse && !c.mouseIsButtonDown) {
        c.mouseIsButtonDown = env->GetStaticMethodID(c.lwjglMouse, "isButtonDown", "(I)Z");
        if (env->ExceptionCheck()) {
            env->ExceptionClear();
            c.mouseIsButtonDown = nullptr;
        }
    }
}

bool KeyboardDown(JNIEnv* env, Mc189Cache& c, int code, bool& resolved, bool& down) {
    resolved = false;
    down = false;
    if (!env || !c.lwjglKeyboard || !c.keyboardIsKeyDown || code < 0) return false;
    jboolean result = env->CallStaticBooleanMethod(c.lwjglKeyboard, c.keyboardIsKeyDown,
        static_cast<jint>(code));
    if (env->ExceptionCheck()) {
        env->ExceptionClear();
        return false;
    }
    resolved = true;
    down = result == JNI_TRUE;
    return true;
}

bool IsJumpPhysicallyDownLegacy(JNIEnv* env, jobject key, Mc189Cache& c) {
    if (env && key) {
        int code = 0;
        if (ReadKeyCode(env, key, c, code) && code > 0) {
            bool resolved = false, down = false;
            if (KeyboardDown(env, c, code, resolved, down) && resolved) return down;
        }
    }
    return (GetAsyncKeyState(VK_SPACE) & 0x8000) != 0;
}

bool IsForwardPhysicallyDownLegacy(JNIEnv* env, jobject mcInstance, Mc189Cache& c) {
    jobject key = GetBoundKey(env, mcInstance, c, BoundKey::Forward);
    if (key) {
        int code = 0;
        const bool haveCode = ReadKeyCode(env, key, c, code);
        env->DeleteLocalRef(key);
        if (haveCode && code >= 0) {
            bool resolved = false, down = false;
            if (KeyboardDown(env, c, code, resolved, down) && resolved) return down;
        }
    }
    return (GetAsyncKeyState('W') & 0x8000) != 0;
}

bool IsBackPhysicallyDownLegacy(JNIEnv* env, jobject mcInstance, Mc189Cache& c) {
    jobject key = GetBoundKey(env, mcInstance, c, BoundKey::Back);
    if (key) {
        int code = 0;
        const bool haveCode = ReadKeyCode(env, key, c, code);
        env->DeleteLocalRef(key);
        if (haveCode && code >= 0) {
            bool resolved = false, down = false;
            if (KeyboardDown(env, c, code, resolved, down) && resolved) return down;
        }
    }
    return (GetAsyncKeyState('S') & 0x8000) != 0;
}

bool IsSneakPhysicallyDownLegacy(JNIEnv* env, jobject mcInstance, Mc189Cache& c) {
    jobject key = GetBoundKey(env, mcInstance, c, BoundKey::Sneak);
    int code = 0;
    const bool haveCode = key && ReadKeyCode(env, key, c, code);
    if (key) env->DeleteLocalRef(key);
    if (haveCode && code >= 0) {
        bool resolved = false, down = false;
        if (KeyboardDown(env, c, code, resolved, down) && resolved) return down;
        // LWJGL was unavailable or errored: keep the Win32 fallback alive.
        return (GetAsyncKeyState(VK_SHIFT) & 0x8000) != 0;
    }
    if (haveCode && code < 0 && c.lwjglMouse && c.mouseIsButtonDown) {
        const int button = code + 100;
        if (button >= 0) {
            jboolean down = env->CallStaticBooleanMethod(c.lwjglMouse, c.mouseIsButtonDown,
                static_cast<jint>(button));
            if (env->ExceptionCheck()) {
                env->ExceptionClear();
            } else {
                return down == JNI_TRUE;
            }
        }
    }
    return (GetAsyncKeyState(VK_SHIFT) & 0x8000) != 0;
}

bool SetBoundKeyState(JNIEnv* env, jobject key, Mc189Cache& c, BoundKey binding, bool pressed) {
    if (!env || !key) return false;
    EnsureKeyBindingIds(env, key, c);
    if (binding == BoundKey::Jump && !pressed &&
        IsJumpPhysicallyDownLegacy(env, key, c)) {
        // 1.8.9 Jump Reset preserves a physical hold when releasing.
        return true;
    }
    if (c.pressedField) {
        // Write the resolved binding directly so reading the same binding's
        // state cannot disagree when two bindings share a key code.
        env->SetBooleanField(key, c.pressedField, pressed ? JNI_TRUE : JNI_FALSE);
        const bool ok = !env->ExceptionCheck();
        if (!ok) env->ExceptionClear();
        if (ok) return true;
    }
    int code = 0;
    const bool haveCode = ReadKeyCode(env, key, c, code);
    if (haveCode && c.keyBindingClass && c.setKeyBindStateMethod) {
        env->CallStaticVoidMethod(c.keyBindingClass, c.setKeyBindStateMethod,
            static_cast<jint>(code), pressed ? JNI_TRUE : JNI_FALSE);
        const bool ok = !env->ExceptionCheck();
        if (!ok) env->ExceptionClear();
        return ok;
    }
    return false;
}

bool CanSetBoundKey(JNIEnv* env, jobject key, Mc189Cache& c, BoundKey) {
    if (!env || !key) return false;
    EnsureKeyBindingIds(env, key, c);
    if (c.pressedField) return true;
    int code = 0;
    return c.keyBindingClass && c.setKeyBindStateMethod && ReadKeyCode(env, key, c, code);
}

jobject GetInventory(JNIEnv* env, jobject player, Mc189Cache& c) {
    if (!env || !player) return nullptr;
    if (!c.inventoryField) {
        jclass cls = env->GetObjectClass(player);
        if (cls) {
            lc::EnsureFieldID(env, cls, &c.inventoryField,
                {"inventory", "field_71071_by"},
                "Lnet/minecraft/entity/player/InventoryPlayer;");
            env->DeleteLocalRef(cls);
        } else if (env->ExceptionCheck()) {
            env->ExceptionClear();
        }
    }
    if (!c.inventoryField) return nullptr;
    jobject inventory = env->GetObjectField(player, c.inventoryField);
    if (env->ExceptionCheck() || !inventory) {
        if (env->ExceptionCheck()) env->ExceptionClear();
        return nullptr;
    }
    return inventory;
}

void EnsureInventoryMethods(JNIEnv* env, jobject inventory, Mc189Cache& c) {
    if (!env || !inventory) return;
    jclass cls = env->GetObjectClass(inventory);
    if (!cls) {
        if (env->ExceptionCheck()) env->ExceptionClear();
        return;
    }
    lc::EnsureFieldID(env, cls, &c.currentItemField,
        {"currentItem", "field_70461_c"}, "I");
    lc::EnsureMethodID(env, cls, &c.getStackInSlot,
        {"getStackInSlot", "func_70301_a"},
        "(I)Lnet/minecraft/item/ItemStack;");
    env->DeleteLocalRef(cls);
}

bool SelectedSlotLocked(JNIEnv* env, jobject mcInstance, Mc189Cache& c, int& out) {
    jobject player = GetPlayer(env, mcInstance, c);
    if (!player) return false;
    jobject inventory = GetInventory(env, player, c);
    env->DeleteLocalRef(player);
    if (!inventory) return false;
    EnsureInventoryMethods(env, inventory, c);
    if (!c.currentItemField) {
        env->DeleteLocalRef(inventory);
        return false;
    }
    jint slot = env->GetIntField(inventory, c.currentItemField);
    const bool ok = !env->ExceptionCheck();
    if (!ok) env->ExceptionClear();
    env->DeleteLocalRef(inventory);
    if (!ok || slot < 0 || slot > 8) return false;
    out = static_cast<int>(slot);
    return true;
}

bool SelectSlotFieldLocked(JNIEnv* env, jobject mcInstance, Mc189Cache& c, int slot) {
    if (slot < 0 || slot > 8) return false;
    jobject player = GetPlayer(env, mcInstance, c);
    if (!player) return false;
    jobject inventory = GetInventory(env, player, c);
    env->DeleteLocalRef(player);
    if (!inventory) return false;
    EnsureInventoryMethods(env, inventory, c);
    bool ok = false;
    if (c.currentItemField) {
        env->SetIntField(inventory, c.currentItemField, static_cast<jint>(slot));
        ok = !env->ExceptionCheck();
        if (!ok) env->ExceptionClear();
    }
    env->DeleteLocalRef(inventory);
    return ok;
}

bool EnsureBlockQuery(JNIEnv* env, jobject classLoader, Mc189Cache& c) {
    if (!c.blockPosClass) {
        jclass cls = LoadClass(env, classLoader, "net.minecraft.util.BlockPos",
            "net/minecraft/util/BlockPos");
        if (cls) {
            c.blockPosClass = (jclass)env->NewGlobalRef(cls);
            env->DeleteLocalRef(cls);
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

bool SolidQueryLocked(JNIEnv* env, jobject mcInstance, Mc189Cache& c,
                      double x, double y, double z) {
    if (!env || !mcInstance) return false;
    jclass mcCls = env->GetObjectClass(mcInstance);
    if (!mcCls) {
        if (env->ExceptionCheck()) env->ExceptionClear();
        return false;
    }
    lc::EnsureFieldIDAnySig(env, mcCls, &c.worldField,
        {"theWorld", "field_71441_e"},
        {"Lnet/minecraft/client/multiplayer/WorldClient;",
         "Lnet/minecraft/world/World;"});
    env->DeleteLocalRef(mcCls);
    if (!c.worldField) return false;
    jobject world = env->GetObjectField(mcInstance, c.worldField);
    if (env->ExceptionCheck() || !world) {
        if (env->ExceptionCheck()) env->ExceptionClear();
        return false;
    }
    if (!EnsureBlockQuery(env, nullptr, c)) {
        // BlockPos may need the loader path; the caller passes it through the
        // class field below when available.
        env->DeleteLocalRef(world);
        return false;
    }
    jclass worldCls = env->GetObjectClass(world);
    if (worldCls) {
        lc::EnsureMethodIDAnySig(env, worldCls, &c.worldGetBlockState,
            {"getBlockState", "func_180495_p"},
            {"(Lnet/minecraft/util/BlockPos;)Lnet/minecraft/block/state/IBlockState;",
             "(Lnet/minecraft/util/BlockPos;)Lnet/minecraft/block/state/BlockState;"});
        env->DeleteLocalRef(worldCls);
    } else if (env->ExceptionCheck()) {
        env->ExceptionClear();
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
    jclass stateCls = env->GetObjectClass(state);
    if (stateCls) {
        lc::EnsureMethodIDAnySig(env, stateCls, &c.stateGetBlock,
            {"getBlock", "func_177230_c"},
            {"()Lnet/minecraft/block/Block;"});
        env->DeleteLocalRef(stateCls);
    } else if (env->ExceptionCheck()) {
        env->ExceptionClear();
    }
    if (!c.stateGetBlock) {
        env->DeleteLocalRef(state);
        return false;
    }
    jobject block = env->CallObjectMethod(state, c.stateGetBlock);
    env->DeleteLocalRef(state);
    if (env->ExceptionCheck() || !block) {
        if (env->ExceptionCheck()) env->ExceptionClear();
        return false;
    }
    jclass blockCls = env->GetObjectClass(block);
    if (blockCls) {
        lc::EnsureMethodIDAnySig(env, blockCls, &c.blockGetMaterial,
            {"getMaterial", "func_149688_o"},
            {"()Lnet/minecraft/block/material/Material;"});
        env->DeleteLocalRef(blockCls);
    } else if (env->ExceptionCheck()) {
        env->ExceptionClear();
    }
    if (!c.blockGetMaterial) {
        env->DeleteLocalRef(block);
        return false;
    }
    jobject material = env->CallObjectMethod(block, c.blockGetMaterial);
    env->DeleteLocalRef(block);
    if (env->ExceptionCheck() || !material) {
        if (env->ExceptionCheck()) env->ExceptionClear();
        return false;
    }
    jclass materialCls = env->GetObjectClass(material);
    if (materialCls) {
        lc::EnsureMethodID(env, materialCls, &c.materialIsSolid,
            {"isSolid", "func_76220_a"}, "()Z");
        env->DeleteLocalRef(materialCls);
    } else if (env->ExceptionCheck()) {
        env->ExceptionClear();
    }
    bool solid = false;
    if (c.materialIsSolid) {
        jboolean result = env->CallBooleanMethod(material, c.materialIsSolid);
        if (env->ExceptionCheck()) {
            env->ExceptionClear();
            solid = false;
        } else {
            solid = result == JNI_TRUE;
        }
    }
    env->DeleteLocalRef(material);
    return solid;
}

bool EnsureGlobalClass(JNIEnv* env, jobject classLoader, const char* dotName,
                       const char* slashName, jclass& cache) {
    if (cache) return true;
    if (!env || !dotName || !slashName) return false;
    jclass cls = LoadClass(env, classLoader, dotName, slashName);
    if (!cls) return false;
    jclass global = (jclass)env->NewGlobalRef(cls);
    env->DeleteLocalRef(cls);
    if (env->ExceptionCheck()) {
        env->ExceptionClear();
        if (global) env->DeleteGlobalRef(global);
        return false;
    }
    if (!global) return false;
    cache = global;
    return true;
}

bool EnsurePlayerControllerField(JNIEnv* env, jobject mcInstance, Mc189Cache& c) {
    if (c.playerControllerField) return true;
    if (!env || !mcInstance) return false;
    jclass mcCls = env->GetObjectClass(mcInstance);
    if (!mcCls) {
        if (env->ExceptionCheck()) env->ExceptionClear();
        return false;
    }
    lc::EnsureFieldIDAnySig(env, mcCls, &c.playerControllerField,
        {"playerController", "field_71442_b", "c"},
        {"Lnet/minecraft/client/multiplayer/PlayerControllerMP;", "Lbda;"});
    env->DeleteLocalRef(mcCls);
    return c.playerControllerField != nullptr;
}

bool EnsureObjectMouseOverField(JNIEnv* env, jobject mcInstance, Mc189Cache& c) {
    if (c.objectMouseOver) return true;
    if (!env || !mcInstance) return false;
    jclass mcCls = env->GetObjectClass(mcInstance);
    if (!mcCls) {
        if (env->ExceptionCheck()) env->ExceptionClear();
        return false;
    }
    lc::EnsureFieldID(env, mcCls, &c.objectMouseOver,
        {"objectMouseOver", "field_71476_x"}, "Lnet/minecraft/util/MovingObjectPosition;");
    env->DeleteLocalRef(mcCls);
    return c.objectMouseOver != nullptr;
}

bool EnsurePointedEntityField(JNIEnv* env, jobject mcInstance, Mc189Cache& c) {
    if (c.pointedEntity) return true;
    if (!env || !mcInstance) return false;
    jclass mcCls = env->GetObjectClass(mcInstance);
    if (!mcCls) {
        if (env->ExceptionCheck()) env->ExceptionClear();
        return false;
    }
    lc::EnsureFieldID(env, mcCls, &c.pointedEntity,
        {"pointedEntity", "field_147125_j"}, "Lnet/minecraft/entity/Entity;");
    env->DeleteLocalRef(mcCls);
    return c.pointedEntity != nullptr;
}

void EnsureMopClassMappings(JNIEnv* env, jclass cls, Mc189Cache& c) {
    if (!env || !cls) return;
    lc::EnsureFieldID(env, cls, &c.mopTypeOfHit,
        {"typeOfHit", "field_72313_a"},
        "Lnet/minecraft/util/MovingObjectPosition$MovingObjectType;");
    lc::EnsureFieldID(env, cls, &c.mopEntityHit,
        {"entityHit", "field_72308_g"}, "Lnet/minecraft/entity/Entity;");
    lc::EnsureFieldID(env, cls, &c.mopBlockPos,
        {"blockPos", "field_178783_e"}, "Lnet/minecraft/util/BlockPos;");
    lc::EnsureFieldID(env, cls, &c.mopSideHit,
        {"sideHit", "field_178784_b"}, "Lnet/minecraft/util/EnumFacing;");
    lc::EnsureMethodID(env, cls, &c.mopGetBlockPos,
        {"getBlockPos", "func_178782_a"}, "()Lnet/minecraft/util/BlockPos;");
}

void EnsureMopFields(JNIEnv* env, jobject mop, Mc189Cache& c) {
    if (!env || !mop) return;
    jclass cls = env->GetObjectClass(mop);
    if (!cls) {
        if (env->ExceptionCheck()) env->ExceptionClear();
        return;
    }
    EnsureMopClassMappings(env, cls, c);
    env->DeleteLocalRef(cls);
}

bool EnsureEnumNameMethod(JNIEnv* env, Mc189Cache& c) {
    if (c.enumName) return true;
    if (!env) return false;
    jclass enumCls = env->FindClass("java/lang/Enum");
    if (!enumCls) {
        if (env->ExceptionCheck()) env->ExceptionClear();
        return false;
    }
    lc::EnsureMethodID(env, enumCls, &c.enumName, {"name"}, "()Ljava/lang/String;");
    env->DeleteLocalRef(enumCls);
    return c.enumName != nullptr;
}

bool ReadMopTypeName(JNIEnv* env, jobject mop, Mc189Cache& c, std::string& out) {
    out.clear();
    if (!env || !mop) return false;
    EnsureMopFields(env, mop, c);
    if (!c.mopTypeOfHit) return false;
    jobject type = env->GetObjectField(mop, c.mopTypeOfHit);
    if (env->ExceptionCheck() || !type) {
        if (env->ExceptionCheck()) env->ExceptionClear();
        if (type) env->DeleteLocalRef(type);
        return false;
    }
    bool ok = false;
    if (EnsureEnumNameMethod(env, c)) {
        jstring text = (jstring)env->CallObjectMethod(type, c.enumName);
        if (env->ExceptionCheck()) {
            env->ExceptionClear();
        } else if (text) {
            out = ReadJavaString(env, text);
            env->DeleteLocalRef(text);
            ok = !out.empty();
        }
    }
    env->DeleteLocalRef(type);
    return ok;
}

jobject ReadMopBlockPos(JNIEnv* env, jobject mop, Mc189Cache& c) {
    if (!env || !mop) return nullptr;
    EnsureMopFields(env, mop, c);
    jobject pos = nullptr;
    if (c.mopGetBlockPos) {
        pos = env->CallObjectMethod(mop, c.mopGetBlockPos);
        if (env->ExceptionCheck() || !pos) {
            if (env->ExceptionCheck()) env->ExceptionClear();
            if (pos) env->DeleteLocalRef(pos);
            pos = nullptr;
        }
    }
    if (!pos && c.mopBlockPos) {
        pos = env->GetObjectField(mop, c.mopBlockPos);
        if (env->ExceptionCheck() || !pos) {
            if (env->ExceptionCheck()) env->ExceptionClear();
            if (pos) env->DeleteLocalRef(pos);
            pos = nullptr;
        }
    }
    return pos;
}

jobject GetWorld(JNIEnv* env, jobject mcInstance, Mc189Cache& c) {
    if (!env || !mcInstance) return nullptr;
    if (!c.worldField) {
        jclass mcCls = env->GetObjectClass(mcInstance);
        if (mcCls) {
            lc::EnsureFieldIDAnySig(env, mcCls, &c.worldField,
                {"theWorld", "field_71441_e"},
                {"Lnet/minecraft/client/multiplayer/WorldClient;",
                 "Lnet/minecraft/world/World;"});
            env->DeleteLocalRef(mcCls);
        } else if (env->ExceptionCheck()) {
            env->ExceptionClear();
        }
    }
    if (!c.worldField) return nullptr;
    jobject world = env->GetObjectField(mcInstance, c.worldField);
    if (env->ExceptionCheck() || !world) {
        if (env->ExceptionCheck()) env->ExceptionClear();
        if (world) env->DeleteLocalRef(world);
        return nullptr;
    }
    return world;
}

bool EnsureWorldGetBlockState(JNIEnv* env, jobject world, Mc189Cache& c) {
    if (c.worldGetBlockState) return true;
    if (!env || !world) return false;
    jclass worldCls = env->GetObjectClass(world);
    if (worldCls) {
        lc::EnsureMethodIDAnySig(env, worldCls, &c.worldGetBlockState,
            {"getBlockState", "func_180495_p"},
            {"(Lnet/minecraft/util/BlockPos;)Lnet/minecraft/block/state/IBlockState;",
             "(Lnet/minecraft/util/BlockPos;)Lnet/minecraft/block/state/BlockState;"});
        env->DeleteLocalRef(worldCls);
    } else if (env->ExceptionCheck()) {
        env->ExceptionClear();
    }
    return c.worldGetBlockState != nullptr;
}

jobject GetBlockFromState(JNIEnv* env, jobject state, Mc189Cache& c) {
    if (!env || !state) return nullptr;
    if (!c.stateGetBlock) {
        jclass stateCls = env->GetObjectClass(state);
        if (stateCls) {
            lc::EnsureMethodIDAnySig(env, stateCls, &c.stateGetBlock,
                {"getBlock", "func_177230_c"}, {"()Lnet/minecraft/block/Block;"});
            env->DeleteLocalRef(stateCls);
        } else if (env->ExceptionCheck()) {
            env->ExceptionClear();
        }
    }
    if (!c.stateGetBlock) return nullptr;
    jobject block = env->CallObjectMethod(state, c.stateGetBlock);
    if (env->ExceptionCheck()) {
        env->ExceptionClear();
        if (block) env->DeleteLocalRef(block);
        return nullptr;
    }
    return block;
}

jobject ReadBlockAtPos(JNIEnv* env, jobject mcInstance, Mc189Cache& c, jobject blockPos) {
    if (!env || !mcInstance || !blockPos) return nullptr;
    jobject world = GetWorld(env, mcInstance, c);
    if (!world) return nullptr;
    if (!EnsureWorldGetBlockState(env, world, c)) {
        env->DeleteLocalRef(world);
        return nullptr;
    }
    jobject state = env->CallObjectMethod(world, c.worldGetBlockState, blockPos);
    env->DeleteLocalRef(world);
    if (env->ExceptionCheck()) {
        env->ExceptionClear();
        if (state) env->DeleteLocalRef(state);
        return nullptr;
    }
    if (!state) return nullptr;
    jobject block = GetBlockFromState(env, state, c);
    env->DeleteLocalRef(state);
    return block;
}

void EnsureContainerMappings(JNIEnv* env, jobject classLoader, Mc189Cache& c) {
    if (!env) return;
    if (!c.blockClass || !c.blockGetIdFromBlock) {
        if (EnsureGlobalClass(env, classLoader, "net.minecraft.block.Block",
                              "net/minecraft/block/Block", c.blockClass) &&
            !c.blockGetIdFromBlock) {
            lc::EnsureStaticMethodID(env, c.blockClass, &c.blockGetIdFromBlock,
                {"getIdFromBlock", "func_149682_b"}, "(Lnet/minecraft/block/Block;)I");
        }
    }
    EnsureGlobalClass(env, classLoader, "net.minecraft.block.BlockChest",
                      "net/minecraft/block/BlockChest", c.blockChestClass);
    EnsureGlobalClass(env, classLoader, "net.minecraft.block.BlockEnderChest",
                      "net/minecraft/block/BlockEnderChest", c.blockEnderChestClass);
}

bool IsContainerBlockLocked(JNIEnv* env, jobject block, jobject classLoader, Mc189Cache& c) {
    if (!env || !block) return false;
    EnsureContainerMappings(env, classLoader, c);
    if (c.blockChestClass && env->IsInstanceOf(block, c.blockChestClass) == JNI_TRUE) return true;
    if (c.blockEnderChestClass && env->IsInstanceOf(block, c.blockEnderChestClass) == JNI_TRUE) return true;
    if (c.blockClass && c.blockGetIdFromBlock) {
        jint id = env->CallStaticIntMethod(c.blockClass, c.blockGetIdFromBlock, block);
        if (env->ExceptionCheck()) {
            env->ExceptionClear();
            return false;
        }
        switch (static_cast<int>(id)) {
        case 23: case 54: case 61: case 62: case 117:
        case 130: case 146: case 154: case 158:
            return true;
        default:
            break;
        }
    }
    return false;
}

jobject GetLookedBlockLocked(JNIEnv* env, jobject mcInstance, Mc189Cache& c) {
    if (!env || !mcInstance) return nullptr;
    if (!EnsureObjectMouseOverField(env, mcInstance, c)) return nullptr;
    jobject mop = env->GetObjectField(mcInstance, c.objectMouseOver);
    if (env->ExceptionCheck() || !mop) {
        if (env->ExceptionCheck()) env->ExceptionClear();
        if (mop) env->DeleteLocalRef(mop);
        return nullptr;
    }
    std::string typeName;
    if (!ReadMopTypeName(env, mop, c, typeName) || typeName != "BLOCK") {
        env->DeleteLocalRef(mop);
        return nullptr;
    }
    jobject blockPos = ReadMopBlockPos(env, mop, c);
    env->DeleteLocalRef(mop);
    if (!blockPos) return nullptr;
    jobject block = ReadBlockAtPos(env, mcInstance, c, blockPos);
    env->DeleteLocalRef(blockPos);
    return block;
}

void EnsureListMethods(JNIEnv* env, Mc189Cache& c) {
    if (!env || (c.listSize && c.listGet)) return;
    jclass listCls = env->FindClass("java/util/List");
    if (!listCls) {
        if (env->ExceptionCheck()) env->ExceptionClear();
        return;
    }
    lc::EnsureMethodID(env, listCls, &c.listSize, {"size"}, "()I");
    lc::EnsureMethodID(env, listCls, &c.listGet, {"get"}, "(I)Ljava/lang/Object;");
    env->DeleteLocalRef(listCls);
}

void EnsureItemClassificationLocked(JNIEnv* env, jobject classLoader, Mc189Cache& c) {
    if (!env) return;
    EnsureGlobalClass(env, classLoader, "net.minecraft.item.ItemFishingRod",
                      "net/minecraft/item/ItemFishingRod", c.itemFishingRodClass);
    EnsureGlobalClass(env, classLoader, "net.minecraft.item.ItemSword",
                      "net/minecraft/item/ItemSword", c.itemSwordClass);
    EnsureGlobalClass(env, classLoader, "net.minecraft.item.ItemAxe",
                      "net/minecraft/item/ItemAxe", c.itemAxeClass);
    EnsureGlobalClass(env, classLoader, "net.minecraft.item.ItemPotion",
                      "net/minecraft/item/ItemPotion", c.itemPotionClass);
    EnsureGlobalClass(env, classLoader, "net.minecraft.item.ItemSplashPotion",
                      "net/minecraft/item/ItemSplashPotion", c.itemSplashPotionClass);
    if (c.itemPotionClass) {
        lc::EnsureMethodID(env, c.itemPotionClass, &c.potionGetEffects,
            {"getEffects", "func_77832_l", "func_77834_f", "h", "e"},
            "(Lnet/minecraft/item/ItemStack;)Ljava/util/List;");
    }
    if (!c.potionEffectGetId) {
        jclass effectCls = LoadClass(env, classLoader, "net.minecraft.potion.PotionEffect",
                                     "net/minecraft/potion/PotionEffect");
        if (effectCls) {
            lc::EnsureMethodID(env, effectCls, &c.potionEffectGetId,
                {"getPotionID", "func_76456_a", "a"}, "()I");
            lc::EnsureMethodID(env, effectCls, &c.potionAmplifier,
                {"getAmplifier", "func_76458_c", "c"}, "()I");
            env->DeleteLocalRef(effectCls);
        }
    }
    EnsureListMethods(env, c);
}

bool IsHealingPotionLocked(JNIEnv* env, jobject item, jobject stack,
                           int damage, bool damageValid, Mc189Cache& c, int& instantHp) {
    if (!env || !item || !stack) return false;
    if (!c.potionGetEffects || !c.potionEffectGetId || !c.listSize || !c.listGet) {
        if (!damageValid) return false;
        const int baseIndex = damage & 15;
        return baseIndex == 1 || baseIndex == 5;
    }
    jobject effects = env->CallObjectMethod(item, c.potionGetEffects, stack);
    if (env->ExceptionCheck()) {
        env->ExceptionClear();
        return false;
    }
    if (!effects) return false;
    bool healing = false;
    jint size = env->CallIntMethod(effects, c.listSize);
    if (env->ExceptionCheck()) {
        env->ExceptionClear();
    } else {
        for (int i = 0; i < static_cast<int>(size) && !healing; ++i) {
            jobject effect = env->CallObjectMethod(effects, c.listGet, static_cast<jint>(i));
            if (env->ExceptionCheck()) {
                env->ExceptionClear();
                if (effect) env->DeleteLocalRef(effect);
                continue;
            }
            if (effect) {
                jint id = env->CallIntMethod(effect, c.potionEffectGetId);
                if (env->ExceptionCheck()) {
                    env->ExceptionClear();
                } else {
                    healing = (id == 6 || id == 10);
                    if (id == 6 && size == 1 && c.potionAmplifier) {
                        const jint level = env->CallIntMethod(effect, c.potionAmplifier);
                        if (env->ExceptionCheck()) env->ExceptionClear();
                        else if (level == 0 || level == 1) instantHp = 4 << level;
                    }
                }
                env->DeleteLocalRef(effect);
            }
        }
    }
    env->DeleteLocalRef(effects);
    return healing;
}

void EnsureAutoToolScoringLocked(JNIEnv* env, jobject classLoader, Mc189Cache& c) {
    if (!env) return;
    EnsureItemClassificationLocked(env, classLoader, c);
    if (!c.stackGetStrVsBlock || !c.stackGetItem) {
        jclass stackCls = LoadClass(env, classLoader, "net.minecraft.item.ItemStack",
                                    "net/minecraft/item/ItemStack");
        if (stackCls) {
            lc::EnsureMethodID(env, stackCls, &c.stackGetStrVsBlock,
                {"getStrVsBlock", "func_150997_a"}, "(Lnet/minecraft/block/Block;)F");
            lc::EnsureMethodID(env, stackCls, &c.stackGetItem,
                {"getItem", "func_77973_b"}, "()Lnet/minecraft/item/Item;");
            env->DeleteLocalRef(stackCls);
        }
    }
    EnsureGlobalClass(env, classLoader, "net.minecraft.item.Item",
                      "net/minecraft/item/Item", c.itemClass);
    if (c.itemClass && !c.itemGetIdFromItem) {
        lc::EnsureStaticMethodID(env, c.itemClass, &c.itemGetIdFromItem,
            {"getIdFromItem", "func_150891_b"}, "(Lnet/minecraft/item/Item;)I");
    }
    EnsureGlobalClass(env, classLoader, "net.minecraft.enchantment.EnchantmentHelper",
                      "net/minecraft/enchantment/EnchantmentHelper", c.enchantHelperClass);
    if (c.enchantHelperClass && !c.enchantGetEnchantmentLevel) {
        lc::EnsureStaticMethodID(env, c.enchantHelperClass, &c.enchantGetEnchantmentLevel,
            {"getEnchantmentLevel", "func_77506_a"}, "(ILnet/minecraft/item/ItemStack;)I");
    }
}

bool EnsureEntityIdMethod(JNIEnv* env, jobject entity, Mc189Cache& c) {
    if (c.getEntityId) return true;
    if (!env || !entity) return false;
    jclass cls = env->GetObjectClass(entity);
    if (!cls) {
        if (env->ExceptionCheck()) env->ExceptionClear();
        return false;
    }
    lc::EnsureMethodID(env, cls, &c.getEntityId,
        {"getEntityId", "func_145782_y"}, "()I");
    env->DeleteLocalRef(cls);
    return c.getEntityId != nullptr;
}

bool ReadEntityId(JNIEnv* env, jobject entity, Mc189Cache& c, int& out) {
    if (!env || !entity) return false;
    if (!EnsureEntityIdMethod(env, entity, c)) return false;
    jint id = env->CallIntMethod(entity, c.getEntityId);
    if (env->ExceptionCheck()) {
        env->ExceptionClear();
        return false;
    }
    out = static_cast<int>(id);
    return true;
}

bool EnsurePotionClassLocked(JNIEnv* env, jobject classLoader, Mc189Cache& c) {
    return EnsureGlobalClass(env, classLoader, "net.minecraft.potion.Potion",
                             "net/minecraft/potion/Potion", c.potionClass);
}

jobject ResolvePotionHolderLocked(JNIEnv* env, jobject classLoader, Mc189Cache& c,
                                  PotionEffect effect) {
    if (!env) return nullptr;
    jobject* holder = nullptr;
    jfieldID* field = nullptr;
    switch (effect) {
    case PotionEffect::Nausea:
        holder = &c.confusionPotion;
        field = &c.potionConfusionField;
        break;
    case PotionEffect::Blindness:
        holder = &c.blindnessPotion;
        field = &c.potionBlindnessField;
        break;
    case PotionEffect::Darkness:
    default:
        return nullptr;
    }
    if (!*holder) {
        if (!EnsurePotionClassLocked(env, classLoader, c)) return nullptr;
        if (!*field) {
            if (effect == PotionEffect::Nausea) {
                lc::EnsureStaticFieldID(env, c.potionClass, field,
                    {"confusion", "field_76431_k"}, "Lnet/minecraft/potion/Potion;");
            } else {
                lc::EnsureStaticFieldID(env, c.potionClass, field,
                    {"blindness", "field_76440_q"}, "Lnet/minecraft/potion/Potion;");
            }
        }
        if (*field) {
            jobject local = env->GetStaticObjectField(c.potionClass, *field);
            if (env->ExceptionCheck() || !local) {
                if (env->ExceptionCheck()) env->ExceptionClear();
                if (local) env->DeleteLocalRef(local);
                local = nullptr;
            }
            if (local) {
                jobject global = env->NewGlobalRef(local);
                env->DeleteLocalRef(local);
                if (env->ExceptionCheck()) {
                    env->ExceptionClear();
                    if (global) env->DeleteGlobalRef(global);
                    global = nullptr;
                }
                *holder = global;
            }
        }
    }
    return *holder;
}

bool EnsureBlockPosGettersLocked(JNIEnv* env, jobject blockPos, Mc189Cache& c) {
    if (!env) return false;
    if (c.blockPosClass) {
        lc::EnsureMethodID(env, c.blockPosClass, &c.blockPosGetX,
            {"getX", "func_177958_n"}, "()I");
        lc::EnsureMethodID(env, c.blockPosClass, &c.blockPosGetY,
            {"getY", "func_177956_o"}, "()I");
        lc::EnsureMethodID(env, c.blockPosClass, &c.blockPosGetZ,
            {"getZ", "func_177952_p"}, "()I");
    }
    if ((!c.blockPosGetX || !c.blockPosGetY || !c.blockPosGetZ) && blockPos) {
        jclass cls = env->GetObjectClass(blockPos);
        if (cls) {
            lc::EnsureMethodID(env, cls, &c.blockPosGetX,
                {"getX", "func_177958_n"}, "()I");
            lc::EnsureMethodID(env, cls, &c.blockPosGetY,
                {"getY", "func_177956_o"}, "()I");
            lc::EnsureMethodID(env, cls, &c.blockPosGetZ,
                {"getZ", "func_177952_p"}, "()I");
            env->DeleteLocalRef(cls);
        } else if (env->ExceptionCheck()) {
            env->ExceptionClear();
        }
    }
    return c.blockPosGetX && c.blockPosGetY && c.blockPosGetZ;
}

void EnsureBlockInBlockMappingsLocked(JNIEnv* env, jobject classLoader, Mc189Cache& c) {
    if (!env) return;
    if (EnsureGlobalClass(env, classLoader, "net.minecraft.block.Block",
                          "net/minecraft/block/Block", c.blockClass)) {
        lc::EnsureMethodIDAnySig(env, c.blockClass, &c.blockGetMaterial,
            {"getMaterial", "func_149688_o"},
            {"()Lnet/minecraft/block/material/Material;"});
        lc::EnsureMethodID(env, c.blockClass, &c.blockGetUnlocalizedName,
            {"getUnlocalizedName", "func_149739_a"}, "()Ljava/lang/String;");
    }
}

void EnsureBlockInMaterialMappingsLocked(JNIEnv* env, jobject classLoader, Mc189Cache& c) {
    if (!env) return;
    if (!c.stateGetBlock) {
        jclass stateCls = LoadClass(env, classLoader,
            "net.minecraft.block.state.IBlockState", "net/minecraft/block/state/IBlockState");
        if (stateCls) {
            lc::EnsureMethodIDAnySig(env, stateCls, &c.stateGetBlock,
                {"getBlock", "func_177230_c"},
                {"()Lnet/minecraft/block/Block;"});
            env->DeleteLocalRef(stateCls);
        }
    }
    if (!c.materialIsSolid || !c.materialIsReplaceable) {
        jclass materialCls = LoadClass(env, classLoader,
            "net.minecraft.block.material.Material", "net/minecraft/block/material/Material");
        if (materialCls) {
            lc::EnsureMethodID(env, materialCls, &c.materialIsSolid,
                {"isSolid", "func_76220_a"}, "()Z");
            lc::EnsureMethodID(env, materialCls, &c.materialIsReplaceable,
                {"isReplaceable", "func_76222_j"}, "()Z");
            env->DeleteLocalRef(materialCls);
        }
    }
}

void EnsureBlockInItemMappingsLocked(JNIEnv* env, jobject classLoader, Mc189Cache& c) {
    if (!env) return;
    EnsureGlobalClass(env, classLoader, "net.minecraft.item.ItemBlock",
                      "net/minecraft/item/ItemBlock", c.itemBlockClass);
    if (c.itemBlockClass && !c.blockItemGetBlock) {
        lc::EnsureMethodID(env, c.itemBlockClass, &c.blockItemGetBlock,
            {"getBlock", "func_179223_d"}, "()Lnet/minecraft/block/Block;");
    }
    EnsureBlockInBlockMappingsLocked(env, classLoader, c);
}

void EnsureBlockInEntityMappingsLocked(JNIEnv* env, jobject classLoader, Mc189Cache& c) {
    if (!env) return;
    if (!c.axisAlignedBBClass || !c.aabbCtor) {
        if (EnsureGlobalClass(env, classLoader, "net.minecraft.util.AxisAlignedBB",
                              "net/minecraft/util/AxisAlignedBB", c.axisAlignedBBClass) &&
            !c.aabbCtor) {
            c.aabbCtor = env->GetMethodID(c.axisAlignedBBClass, "<init>", "(DDDDDD)V");
            if (env->ExceptionCheck()) {
                env->ExceptionClear();
                c.aabbCtor = nullptr;
            }
        }
    }
    if (!c.listIsEmpty) {
        jclass listCls = LoadClass(env, classLoader, "java.util.List", "java/util/List");
        if (listCls) {
            lc::EnsureMethodID(env, listCls, &c.listIsEmpty, {"isEmpty"}, "()Z");
            env->DeleteLocalRef(listCls);
        }
    }
}

void EnsureWorldEntityQueryLocked(JNIEnv* env, jobject world, Mc189Cache& c) {
    if (!env || !world || c.worldGetEntities) return;
    jclass worldCls = env->GetObjectClass(world);
    if (worldCls) {
        lc::EnsureMethodID(env, worldCls, &c.worldGetEntities,
            {"getEntitiesWithinAABBExcludingEntity", "func_72839_b"},
            "(Lnet/minecraft/entity/Entity;Lnet/minecraft/util/AxisAlignedBB;)Ljava/util/List;");
        env->DeleteLocalRef(worldCls);
    } else if (env->ExceptionCheck()) {
        env->ExceptionClear();
    }
}

std::string ReadBlockUnlocalizedNameLocked(JNIEnv* env, jobject block, Mc189Cache& c) {
    if (!env || !block || !c.blockGetUnlocalizedName) return std::string();
    jstring value = (jstring)env->CallObjectMethod(block, c.blockGetUnlocalizedName);
    if (env->ExceptionCheck()) {
        env->ExceptionClear();
        return std::string();
    }
    if (!value) return std::string();
    std::string out = ReadJavaString(env, value);
    env->DeleteLocalRef(value);
    if (env->ExceptionCheck()) env->ExceptionClear();
    return out;
}

bool EnsureBlockInMappingsLocked(JNIEnv* env, jobject mcInstance, jobject classLoader,
                                 Mc189Cache& c) {
    if (!env || !mcInstance) return false;
    jobject player = GetPlayer(env, mcInstance, c);
    if (!player) return false;
    jobject world = GetWorld(env, mcInstance, c);
    if (!world) {
        env->DeleteLocalRef(player);
        return false;
    }
    EnsurePlayerFields(env, player, c);
    jobject inventory = GetInventory(env, player, c);
    if (inventory) {
        EnsureInventoryMethods(env, inventory, c);
        env->DeleteLocalRef(inventory);
    }
    EnsureBlockQuery(env, classLoader, c);
    EnsureBlockPosGettersLocked(env, nullptr, c);
    if (!c.stackGetItem) {
        jclass stackCls = LoadClass(env, classLoader,
            "net.minecraft.item.ItemStack", "net/minecraft/item/ItemStack");
        if (stackCls) {
            lc::EnsureMethodID(env, stackCls, &c.stackGetItem,
                {"getItem", "func_77973_b"}, "()Lnet/minecraft/item/Item;");
            env->DeleteLocalRef(stackCls);
        }
    }
    EnsureBlockInBlockMappingsLocked(env, classLoader, c);
    EnsureBlockInMaterialMappingsLocked(env, classLoader, c);
    EnsureBlockInItemMappingsLocked(env, classLoader, c);
    EnsureBlockInEntityMappingsLocked(env, classLoader, c);
    EnsureWorldGetBlockState(env, world, c);
    EnsureWorldEntityQueryLocked(env, world, c);
    env->DeleteLocalRef(world);
    env->DeleteLocalRef(player);

    EnsureObjectMouseOverField(env, mcInstance, c);
    if (!c.mopGetBlockPos || !c.mopBlockPos || !c.mopSideHit ||
        !c.mopTypeOfHit || !c.mopEntityHit) {
        jclass mopCls = LoadClass(env, classLoader,
            "net.minecraft.util.MovingObjectPosition",
            "net/minecraft/util/MovingObjectPosition");
        if (mopCls) {
            EnsureMopClassMappings(env, mopCls, c);
            env->DeleteLocalRef(mopCls);
        }
    }
    EnsureEnumNameMethod(env, c);

    const bool ready =
        c.inventoryField && c.currentItemField && c.ticksExisted &&
        c.getStackInSlot && c.stackGetItem &&
        c.posX && c.posY && c.posZ && c.yaw && c.pitch &&
        c.blockPosClass && c.blockPosCtor &&
        c.worldGetBlockState && c.stateGetBlock &&
        c.blockGetMaterial && c.materialIsSolid && c.materialIsReplaceable &&
        c.itemBlockClass && c.blockItemGetBlock && c.blockGetUnlocalizedName &&
        c.axisAlignedBBClass && c.aabbCtor &&
        c.worldGetEntities && c.listIsEmpty &&
        (c.mopGetBlockPos || c.mopBlockPos) && c.mopSideHit &&
        c.blockPosGetX && c.blockPosGetY && c.blockPosGetZ &&
        c.enumName && c.objectMouseOver && c.mopTypeOfHit;
    return ready;
}

} // namespace

int Mc189GameView::rodFlightTicks(int fallback) {
    PlayerState eye;
    if (!readPlayer(eye) || !eye.positionValid || !eye.rotationValid ||
        !eye.eyeYValid) return fallback;
    LockGuard lock(g_cacheMutex);
    if (!g_cache.posX || !g_cache.posY || !g_cache.posZ) return fallback;
    if (env_->PushLocalFrame(12) < 0) { env_->ExceptionClear(); return fallback; }
    jobject world = GetWorld(env_, mcInstance_, g_cache);
    jobject self = GetPlayer(env_, mcInstance_, g_cache);
    const int ticks = g_cache.rodPlayers.estimate(env_, world, self, eye, fallback, false,
        [&](jobject other, double& x, double& y, double& z) {
            x = env_->GetDoubleField(other, g_cache.posX);
            if (env_->ExceptionCheck()) { env_->ExceptionClear(); return false; }
            y = env_->GetDoubleField(other, g_cache.posY);
            if (env_->ExceptionCheck()) { env_->ExceptionClear(); return false; }
            z = env_->GetDoubleField(other, g_cache.posZ);
            if (env_->ExceptionCheck()) { env_->ExceptionClear(); return false; }
            return true;
        });
    env_->PopLocalFrame(nullptr);
    return ticks;
}

bool Mc189GameView::readRodBobber(RodBobberState& out) {
    out = RodBobberState();
    if (!env_ || !mcInstance_) return false;
    LockGuard lock(g_cacheMutex);
    jobject player = GetPlayer(env_, mcInstance_, g_cache);
    if (!player) return false;
    if (env_->PushLocalFrame(24) < 0) {
        env_->ExceptionClear();
        env_->DeleteLocalRef(player);
        return false;
    }
    if (!g_cache.fishEntityTried) {
        g_cache.fishEntityTried = true;
        jclass playerCls = env_->GetObjectClass(player);
        if (playerCls) {
            lc::EnsureFieldID(env_, playerCls, &g_cache.fishEntityField,
                {"fishEntity", "field_71104_cf"},
                "Lnet/minecraft/entity/projectile/EntityFishHook;");
            env_->DeleteLocalRef(playerCls);
        } else if (env_->ExceptionCheck()) {
            env_->ExceptionClear();
        }
    }
    if (!g_cache.fishEntityField) {
        env_->PopLocalFrame(nullptr);
        env_->DeleteLocalRef(player);
        return false;
    }
    jobject bobber = env_->GetObjectField(player, g_cache.fishEntityField);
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
    EnsurePlayerFields(env_, player, g_cache);
    if (!g_cache.fishHookMembersResolved) {
        g_cache.fishHookMembersResolved = true;
        jclass hookCls = env_->GetObjectClass(bobber);
        if (hookCls) {
            lc::EnsureFieldID(env_, hookCls, &g_cache.fishHookCaughtEntity,
                {"caughtEntity", "field_146043_c"}, "Lnet/minecraft/entity/Entity;");
            lc::EnsureFieldID(env_, hookCls, &g_cache.fishHookInGround,
                {"inGround", "field_146051_au"}, "Z");
            lc::EnsureFieldID(env_, hookCls, &g_cache.entityIsDead,
                {"isDead", "field_70128_L"}, "Z");
            env_->DeleteLocalRef(hookCls);
        } else if (env_->ExceptionCheck()) {
            env_->ExceptionClear();
        }
        jclass livingCls = LoadClass(env_, classLoader_,
            "net.minecraft.entity.EntityLivingBase", "net/minecraft/entity/EntityLivingBase");
        if (livingCls) {
            g_cache.entityLivingBaseClass = static_cast<jclass>(env_->NewGlobalRef(livingCls));
            if (env_->ExceptionCheck()) {
                env_->ExceptionClear();
                g_cache.entityLivingBaseClass = nullptr;
            }
            env_->DeleteLocalRef(livingCls);
        }
    }
    if (g_cache.entityIsDead) {
        jboolean dead = env_->GetBooleanField(bobber, g_cache.entityIsDead);
        if (env_->ExceptionCheck()) env_->ExceptionClear();
        else if (dead == JNI_TRUE) {
            env_->PopLocalFrame(nullptr);
            env_->DeleteLocalRef(player);
            return true;
        }
    }
    out.present = true;
    if (g_cache.fishHookCaughtEntity) {
        jobject caught = env_->GetObjectField(bobber, g_cache.fishHookCaughtEntity);
        if (env_->ExceptionCheck()) env_->ExceptionClear();
        else if (caught) out.hooked = true;
    }
    // 1.8.9 only populates caughtEntity server-side; fall back to an expanded
    // AABB overlap check against living entities other than the local player.
    if (!out.hooked && g_cache.posX && g_cache.posY && g_cache.posZ) {
        const double hx = env_->GetDoubleField(bobber, g_cache.posX);
        const double hy = env_->GetDoubleField(bobber, g_cache.posY);
        const double hz = env_->GetDoubleField(bobber, g_cache.posZ);
        if (env_->ExceptionCheck()) {
            env_->ExceptionClear();
        } else if (std::isfinite(hx) && std::isfinite(hy) && std::isfinite(hz)) {
            jobject world = GetWorld(env_, mcInstance_, g_cache);
            if (world) {
                EnsureWorldEntityQueryLocked(env_, world, g_cache);
                if (!g_cache.axisAlignedBBClass || !g_cache.aabbCtor) {
                    jclass bbCls = LoadClass(env_, classLoader_,
                        "net.minecraft.util.AxisAlignedBB", "net/minecraft/util/AxisAlignedBB");
                    if (bbCls) {
                        g_cache.axisAlignedBBClass = static_cast<jclass>(env_->NewGlobalRef(bbCls));
                        if (env_->ExceptionCheck()) {
                            env_->ExceptionClear();
                            g_cache.axisAlignedBBClass = nullptr;
                        }
                        if (g_cache.axisAlignedBBClass) {
                            g_cache.aabbCtor = env_->GetMethodID(
                                g_cache.axisAlignedBBClass, "<init>", "(DDDDDD)V");
                            if (env_->ExceptionCheck()) {
                                env_->ExceptionClear();
                                g_cache.aabbCtor = nullptr;
                            }
                        }
                        env_->DeleteLocalRef(bbCls);
                    }
                }
                if (!g_cache.listSize || !g_cache.listGet) {
                    jclass listCls = LoadClass(env_, classLoader_, "java.util.List", "java/util/List");
                    if (listCls) {
                        lc::EnsureMethodID(env_, listCls, &g_cache.listSize, {"size"}, "()I");
                        lc::EnsureMethodID(env_, listCls, &g_cache.listGet,
                            {"get"}, "(I)Ljava/lang/Object;");
                        env_->DeleteLocalRef(listCls);
                    }
                }
                if (g_cache.worldGetEntities && g_cache.axisAlignedBBClass && g_cache.aabbCtor &&
                    g_cache.listSize && g_cache.listGet) {
                    jobject box = env_->NewObject(g_cache.axisAlignedBBClass, g_cache.aabbCtor,
                        hx - 0.3, hy - 0.3, hz - 0.3, hx + 0.3, hy + 0.3, hz + 0.3);
                    if (env_->ExceptionCheck()) { env_->ExceptionClear(); box = nullptr; }
                    if (box) {
                        jobject list = env_->CallObjectMethod(world, g_cache.worldGetEntities, bobber, box);
                        if (env_->ExceptionCheck()) { env_->ExceptionClear(); list = nullptr; }
                        if (list) {
                            const jint n = env_->CallIntMethod(list, g_cache.listSize);
                            if (!env_->ExceptionCheck()) {
                                for (jint i = 0; i < n && i < 16 && !out.hooked; ++i) {
                                    jobject hit = env_->CallObjectMethod(list, g_cache.listGet, i);
                                    if (env_->ExceptionCheck()) { env_->ExceptionClear(); break; }
                                    if (!hit) continue;
                                    const bool isSelf = env_->IsSameObject(hit, player) == JNI_TRUE;
                                    if (env_->ExceptionCheck()) { env_->ExceptionClear(); continue; }
                                    if (!isSelf && (!g_cache.entityLivingBaseClass ||
                                        env_->IsInstanceOf(hit, g_cache.entityLivingBaseClass) == JNI_TRUE)) {
                                        if (env_->ExceptionCheck()) env_->ExceptionClear();
                                        else out.hooked = true;
                                    }
                                    env_->DeleteLocalRef(hit);
                                }
                            } else {
                                env_->ExceptionClear();
                            }
                        }
                    }
                }
            }
        }
    }
    if (!out.hooked && g_cache.fishHookInGround) {
        jboolean inGround = env_->GetBooleanField(bobber, g_cache.fishHookInGround);
        if (env_->ExceptionCheck()) env_->ExceptionClear();
        else if (inGround == JNI_TRUE) out.landed = true;
    }
    if (!out.hooked && !out.landed && g_cache.onGround) {
        jboolean ground = env_->GetBooleanField(bobber, g_cache.onGround);
        if (env_->ExceptionCheck()) env_->ExceptionClear();
        else if (ground == JNI_TRUE) out.landed = true;
    }
    if (!out.hooked && !out.landed && g_cache.isInWater) {
        jboolean water = env_->CallBooleanMethod(bobber, g_cache.isInWater);
        if (env_->ExceptionCheck()) env_->ExceptionClear();
        else if (water == JNI_TRUE) out.landed = true;
    }
    env_->PopLocalFrame(nullptr);
    env_->DeleteLocalRef(player);
    return true;
}

bool Mc189GameView::readPlayer(PlayerState& out) {
    out = PlayerState();
    if (!env_ || !mcInstance_) return false;
    LockGuard lock(g_cacheMutex);
    jobject player = GetPlayer(env_, mcInstance_, g_cache);
    if (!player) return false;
    out.available = true;
    EnsurePlayerFields(env_, player, g_cache);
    if (g_cache.posX && g_cache.posY && g_cache.posZ) {
        const double x = env_->GetDoubleField(player, g_cache.posX);
        if (env_->ExceptionCheck()) env_->ExceptionClear();
        else {
            const double y = env_->GetDoubleField(player, g_cache.posY);
            if (env_->ExceptionCheck()) env_->ExceptionClear();
            else {
                const double z = env_->GetDoubleField(player, g_cache.posZ);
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
    if (g_cache.yaw && g_cache.pitch) {
        const float yaw = env_->GetFloatField(player, g_cache.yaw);
        if (env_->ExceptionCheck()) env_->ExceptionClear();
        else {
            const float pitch = env_->GetFloatField(player, g_cache.pitch);
            if (env_->ExceptionCheck()) env_->ExceptionClear();
            else if (std::isfinite(yaw) && std::isfinite(pitch)) {
                out.yaw = yaw;
                out.pitch = pitch;
                out.rotationValid = true;
            }
        }
    }
    if (out.positionValid) {
        double eyeHeight = 1.62;
        if (g_cache.getEyeHeight) {
            const jfloat height = env_->CallFloatMethod(player, g_cache.getEyeHeight);
            if (env_->ExceptionCheck()) {
                env_->ExceptionClear();
            } else if (std::isfinite(height) && height > 0.0f) {
                eyeHeight = static_cast<double>(height);
            }
        }
        const double eyeY = out.y + eyeHeight;
        if (std::isfinite(eyeY)) {
            out.eyeY = eyeY;
            out.eyeYValid = true;
        }
    }
    env_->DeleteLocalRef(player);
    return true;
}

bool Mc189GameView::readOnGround(bool& out) {
    out = true;
    if (!env_ || !mcInstance_) return false;
    LockGuard lock(g_cacheMutex);
    jobject player = GetPlayer(env_, mcInstance_, g_cache);
    if (!player) return false;
    EnsurePlayerFields(env_, player, g_cache);
    if (!g_cache.onGround) {
        env_->DeleteLocalRef(player);
        return false;
    }
    jboolean value = env_->GetBooleanField(player, g_cache.onGround);
    const bool ok = !env_->ExceptionCheck();
    if (!ok) env_->ExceptionClear();
    env_->DeleteLocalRef(player);
    if (!ok) return false;
    out = value == JNI_TRUE;
    return true;
}

bool Mc189GameView::readHurtTime(int& out) {
    out = 0;
    if (!env_ || !mcInstance_) return false;
    LockGuard lock(g_cacheMutex);
    jobject player = GetPlayer(env_, mcInstance_, g_cache);
    if (!player) return false;
    EnsurePlayerFields(env_, player, g_cache);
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

bool Mc189GameView::readPlayerTick(int& out) {
    out = 0;
    if (!env_ || !mcInstance_) return false;
    LockGuard lock(g_cacheMutex);
    jobject player = GetPlayer(env_, mcInstance_, g_cache);
    if (!player) return false;
    EnsurePlayerFields(env_, player, g_cache);
    if (!g_cache.ticksExisted) {
        env_->DeleteLocalRef(player);
        return false;
    }
    jint value = env_->GetIntField(player, g_cache.ticksExisted);
    const bool ok = !env_->ExceptionCheck();
    if (!ok) env_->ExceptionClear();
    env_->DeleteLocalRef(player);
    if (!ok) return false;
    out = static_cast<int>(value);
    return true;
}

bool Mc189GameView::readSprinting(bool& out) {
    out = false;
    if (!env_ || !mcInstance_) return false;
    LockGuard lock(g_cacheMutex);
    jobject player = GetPlayer(env_, mcInstance_, g_cache);
    if (!player) return false;
    EnsurePlayerFields(env_, player, g_cache);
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

bool Mc189GameView::isSolidBlockAt(double x, double y, double z) {
    if (!env_ || !mcInstance_) return false;
    LockGuard lock(g_cacheMutex);
    if (!EnsureBlockQuery(env_, classLoader_, g_cache)) return false;
    return SolidQueryLocked(env_, mcInstance_, g_cache, x, y, z);
}

bool Mc189GameView::hasUseCooldown() {
    if (!env_ || !mcInstance_) return false;
    LockGuard lock(g_cacheMutex);
    if (!g_cache.rightClickDelayTimer) {
        jclass mcCls = env_->GetObjectClass(mcInstance_);
        if (mcCls) {
            lc::EnsureFieldID(env_, mcCls, &g_cache.rightClickDelayTimer,
                {"rightClickDelayTimer", "field_71467_ac", "ap"}, "I");
            env_->DeleteLocalRef(mcCls);
        } else if (env_->ExceptionCheck()) {
            env_->ExceptionClear();
        }
    }
    return g_cache.rightClickDelayTimer != nullptr;
}

bool Mc189GameView::clearUseCooldown() {
    if (!env_ || !mcInstance_) return false;
    LockGuard lock(g_cacheMutex);
    if (!g_cache.rightClickDelayTimer) {
        jclass mcCls = env_->GetObjectClass(mcInstance_);
        if (mcCls) {
            lc::EnsureFieldID(env_, mcCls, &g_cache.rightClickDelayTimer,
                {"rightClickDelayTimer", "field_71467_ac", "ap"}, "I");
            env_->DeleteLocalRef(mcCls);
        } else if (env_->ExceptionCheck()) {
            env_->ExceptionClear();
        }
    }
    if (!g_cache.rightClickDelayTimer) return false;
    jint delay = env_->GetIntField(mcInstance_, g_cache.rightClickDelayTimer);
    if (env_->ExceptionCheck()) {
        env_->ExceptionClear();
        return false;
    }
    if (delay > 0) {
        env_->SetIntField(mcInstance_, g_cache.rightClickDelayTimer, 0);
        if (env_->ExceptionCheck()) {
            env_->ExceptionClear();
            return false;
        }
    }
    return true;
}

bool Mc189GameView::clearMissDelay() {
    if (!env_ || !mcInstance_) return false;
    LockGuard lock(g_cacheMutex);
    if (!g_cache.leftClickCounter) {
        jclass mcCls = env_->GetObjectClass(mcInstance_);
        if (mcCls) {
            lc::EnsureFieldID(env_, mcCls, &g_cache.leftClickCounter,
                {"leftClickCounter", "field_71429_W"}, "I");
            env_->DeleteLocalRef(mcCls);
        } else if (env_->ExceptionCheck()) {
            env_->ExceptionClear();
        }
    }
    if (!g_cache.leftClickCounter) return false;
    jint delay = env_->GetIntField(mcInstance_, g_cache.leftClickCounter);
    if (env_->ExceptionCheck()) {
        env_->ExceptionClear();
        return false;
    }
    if (delay != 0) {
        env_->SetIntField(mcInstance_, g_cache.leftClickCounter, 0);
        if (env_->ExceptionCheck()) {
            env_->ExceptionClear();
            return false;
        }
    }
    return true;
}

bool ResolveJumpTicksField(JNIEnv* env, jobject player, Mc189Cache& c) {
    if (!env || !player) return false;
    if (c.jumpTicksField) return true;
    const DWORD now = GetTickCount();
    if (c.nextJumpTicksResolveMs != 0 &&
        static_cast<LONG>(now - c.nextJumpTicksResolveMs) < 0) {
        return false;
    }
    c.nextJumpTicksResolveMs = now + 2000;
    jclass playerCls = env->GetObjectClass(player);
    if (playerCls) {
        lc::EnsureFieldID(env, playerCls, &c.jumpTicksField,
            {"jumpTicks", "field_70773_bE"}, "I");
        env->DeleteLocalRef(playerCls);
    } else if (env->ExceptionCheck()) {
        env->ExceptionClear();
    }
    return c.jumpTicksField != nullptr;
}

bool ResolveGammaSettingField(JNIEnv* env, jobject settings, Mc189Cache& c) {
    if (!env || !settings) return false;
    if (c.gammaSettingField) return true;
    const DWORD now = GetTickCount();
    if (c.nextGammaResolveMs != 0 &&
        static_cast<LONG>(now - c.nextGammaResolveMs) < 0) {
        return false;
    }
    c.nextGammaResolveMs = now + 2000;
    jclass settingsCls = env->GetObjectClass(settings);
    if (settingsCls) {
        lc::EnsureFieldID(env, settingsCls, &c.gammaSettingField,
            {"gammaSetting", "field_74333_Y"}, "F");
        env->DeleteLocalRef(settingsCls);
    } else if (env->ExceptionCheck()) {
        env->ExceptionClear();
    }
    return c.gammaSettingField != nullptr;
}

bool Mc189GameView::hasJumpCooldown() {
    if (!env_ || !mcInstance_) return false;
    LockGuard lock(g_cacheMutex);
    jobject player = GetPlayer(env_, mcInstance_, g_cache);
    if (!player) return false;
    const bool ok = ResolveJumpTicksField(env_, player, g_cache);
    env_->DeleteLocalRef(player);
    return ok;
}

bool Mc189GameView::clearJumpCooldown() {
    if (!env_ || !mcInstance_) return false;
    LockGuard lock(g_cacheMutex);
    jobject player = GetPlayer(env_, mcInstance_, g_cache);
    if (!player) return false;
    if (!ResolveJumpTicksField(env_, player, g_cache)) {
        env_->DeleteLocalRef(player);
        return false;
    }
    jint ticks = env_->GetIntField(player, g_cache.jumpTicksField);
    if (env_->ExceptionCheck()) {
        env_->ExceptionClear();
        env_->DeleteLocalRef(player);
        return false;
    }
    bool ok = true;
    if (ticks > 0) {
        env_->SetIntField(player, g_cache.jumpTicksField, 0);
        if (env_->ExceptionCheck()) {
            env_->ExceptionClear();
            ok = false;
        }
    }
    env_->DeleteLocalRef(player);
    return ok;
}

bool Mc189GameView::readGamma(float& out) {
    out = 0.0f;
    if (!env_ || !mcInstance_) return false;
    LockGuard lock(g_cacheMutex);
    jobject settings = GetGameSettings(env_, mcInstance_, g_cache);
    if (!settings) return false;
    if (!ResolveGammaSettingField(env_, settings, g_cache)) {
        env_->DeleteLocalRef(settings);
        return false;
    }
    jfloat value = env_->GetFloatField(settings, g_cache.gammaSettingField);
    const bool ok = !env_->ExceptionCheck();
    if (!ok) env_->ExceptionClear();
    env_->DeleteLocalRef(settings);
    if (!ok || !std::isfinite(value)) return false;
    out = static_cast<float>(value);
    return true;
}

bool Mc189GameView::writeGamma(float value) {
    if (!env_ || !mcInstance_ || !std::isfinite(value)) return false;
    LockGuard lock(g_cacheMutex);
    jobject settings = GetGameSettings(env_, mcInstance_, g_cache);
    if (!settings) return false;
    if (!ResolveGammaSettingField(env_, settings, g_cache)) {
        env_->DeleteLocalRef(settings);
        return false;
    }
    env_->SetFloatField(settings, g_cache.gammaSettingField, static_cast<jfloat>(value));
    const bool ok = !env_->ExceptionCheck();
    if (!ok) env_->ExceptionClear();
    env_->DeleteLocalRef(settings);
    return ok;
}

int Mc189GameView::selectedSlot() {
    if (!env_ || !mcInstance_) return -1;
    LockGuard lock(g_cacheMutex);
    int slot = -1;
    return SelectedSlotLocked(env_, mcInstance_, g_cache, slot) ? slot : -1;
}

bool Mc189GameView::selectSlot(int slot) {
    return selectSlotField(slot);
}

bool Mc189GameView::selectSlotField(int slot) {
    if (!env_ || !mcInstance_) return false;
    LockGuard lock(g_cacheMutex);
    return SelectSlotFieldLocked(env_, mcInstance_, g_cache, slot);
}

bool Mc189GameView::readHotbarSlot(int slot, ItemStackInfo& out) {
    out = ItemStackInfo();
    if (!env_ || !mcInstance_ || slot < 0 || slot > 8) return false;
    LockGuard lock(g_cacheMutex);
    jobject player = GetPlayer(env_, mcInstance_, g_cache);
    if (!player) return false;
    jobject inventory = GetInventory(env_, player, g_cache);
    env_->DeleteLocalRef(player);
    if (!inventory) return false;
    EnsureInventoryMethods(env_, inventory, g_cache);
    if (!g_cache.getStackInSlot) {
        env_->DeleteLocalRef(inventory);
        return false;
    }
    jobject stack = env_->CallObjectMethod(inventory, g_cache.getStackInSlot,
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
    jclass stackCls = env_->GetObjectClass(stack);
    if (stackCls) {
        lc::EnsureMethodID(env_, stackCls, &g_cache.stackGetItem,
            {"getItem", "func_77973_b"}, "()Lnet/minecraft/item/Item;");
        lc::EnsureMethodID(env_, stackCls, &g_cache.stackIsEmpty,
            {"isEmpty"}, "()Z");
        lc::EnsureMethodID(env_, stackCls, &g_cache.stackGetItemDamage,
            {"getItemDamage", "func_77960_j"}, "()I");
        lc::EnsureFieldID(env_, stackCls, &g_cache.stackSizeField,
            {"stackSize", "field_77994_a"}, "I");
        env_->DeleteLocalRef(stackCls);
    } else if (env_->ExceptionCheck()) {
        env_->ExceptionClear();
    }
    bool empty = false;
    if (g_cache.stackIsEmpty) {
        jboolean value = env_->CallBooleanMethod(stack, g_cache.stackIsEmpty);
        if (env_->ExceptionCheck()) env_->ExceptionClear();
        else empty = value == JNI_TRUE;
    }
    int count = 0;
    if (g_cache.stackSizeField) {
        jint value = env_->GetIntField(stack, g_cache.stackSizeField);
        if (env_->ExceptionCheck()) env_->ExceptionClear();
        else count = static_cast<int>(value);
    }
    int damage = 0;
    bool damageValid = false;
    if (g_cache.stackGetItemDamage) {
        jint value = env_->CallIntMethod(stack, g_cache.stackGetItemDamage);
        if (env_->ExceptionCheck()) env_->ExceptionClear();
        else {
            damage = static_cast<int>(value);
            damageValid = true;
        }
    }
    if (g_cache.stackGetItem) {
        jobject item = env_->CallObjectMethod(stack, g_cache.stackGetItem);
        if (env_->ExceptionCheck()) {
            env_->ExceptionClear();
            item = nullptr;
        }
        if (item) {
            if (count <= 0 && g_cache.stackSizeField == nullptr) {
                out.count = 1;
            }
            if (!g_cache.itemGetUnlocalizedName) {
                jclass itemCls = env_->GetObjectClass(item);
                if (itemCls) {
                    lc::EnsureMethodID(env_, itemCls, &g_cache.itemGetUnlocalizedName,
                        {"getUnlocalizedName", "func_77658_a"},
                        "()Ljava/lang/String;");
                    env_->DeleteLocalRef(itemCls);
                } else if (env_->ExceptionCheck()) {
                    env_->ExceptionClear();
                }
            }
            if (g_cache.itemGetUnlocalizedName) {
                jstring key = (jstring)env_->CallObjectMethod(
                    item, g_cache.itemGetUnlocalizedName);
                if (env_->ExceptionCheck()) env_->ExceptionClear();
                else if (key) {
                    out.itemKey = ReadJavaString(env_, key);
                    env_->DeleteLocalRef(key);
                }
            }
            out.itemClass = ObjectClassName(env_, item);
            EnsureBlockInItemMappingsLocked(env_, classLoader_, g_cache);
            if (g_cache.itemBlockClass) {
                out.blockItemClassKnown = true;
                if (env_->IsInstanceOf(item, g_cache.itemBlockClass) == JNI_TRUE) {
                    out.blockItem = true;
                    if (g_cache.blockItemGetBlock) {
                        jobject block = env_->CallObjectMethod(
                            item, g_cache.blockItemGetBlock);
                        if (env_->ExceptionCheck()) {
                            env_->ExceptionClear();
                            block = nullptr;
                        }
                        if (block) {
                            out.coverKey = ReadBlockUnlocalizedNameLocked(
                                env_, block, g_cache);
                            env_->DeleteLocalRef(block);
                        }
                    }
                }
                if (env_->ExceptionCheck()) env_->ExceptionClear();
            }
            EnsureItemClassificationLocked(env_, classLoader_, g_cache);
            out.damage = damage;
            out.damageValid = damageValid;
            if (g_cache.itemFishingRodClass &&
                env_->IsInstanceOf(item, g_cache.itemFishingRodClass) == JNI_TRUE) {
                out.fishingRod = true;
            }
            if (g_cache.itemSwordClass &&
                env_->IsInstanceOf(item, g_cache.itemSwordClass) == JNI_TRUE) {
                out.sword = true;
            }
            if (g_cache.itemAxeClass &&
                env_->IsInstanceOf(item, g_cache.itemAxeClass) == JNI_TRUE) {
                out.axe = true;
            }
            // Minecraft 1.8.9 has no mace item; mace stays false.
            if (g_cache.itemPotionClass &&
                env_->IsInstanceOf(item, g_cache.itemPotionClass) == JNI_TRUE) {
                out.potion = true;
                bool splash = false;
                if (g_cache.itemSplashPotionClass &&
                    env_->IsInstanceOf(item, g_cache.itemSplashPotionClass) == JNI_TRUE) {
                    splash = true;
                }
                if (!splash && damageValid && (damage & 0x4000) != 0) {
                    splash = true; // 1.8.9 potion metadata splash bit
                }
                out.splashPotion = splash;
                if (splash) {
                    out.healingSplashPotion = IsHealingPotionLocked(
                        env_, item, stack, damage, damageValid, g_cache, out.instantHealHp);
                }
            }
            if (env_->ExceptionCheck()) env_->ExceptionClear();
            out.empty = false;
            env_->DeleteLocalRef(item);
        } else {
            empty = true;
        }
    } else {
        empty = true;
    }
    if (g_cache.stackSizeField) out.count = count;
    if (empty) {
        out = ItemStackInfo();
    }
    env_->DeleteLocalRef(stack);
    return true;
}

bool Mc189GameView::readCrosshair(CrosshairInfo& out) {
    return readCrosshairTarget(out, nullptr);
}

bool Mc189GameView::readCrosshairTarget(CrosshairInfo& out, jobject* target) {
    if (target) *target = nullptr;
    out = CrosshairInfo();
    if (!env_ || !mcInstance_) return false;
    LockGuard lock(g_cacheMutex);
    bool valid = false;
    jobject entity = nullptr;
    if (EnsureObjectMouseOverField(env_, mcInstance_, g_cache)) {
        jobject mop = env_->GetObjectField(mcInstance_, g_cache.objectMouseOver);
        if (env_->ExceptionCheck() || !mop) {
            if (env_->ExceptionCheck()) env_->ExceptionClear();
            if (mop) env_->DeleteLocalRef(mop);
            mop = nullptr;
        }
        if (mop) {
            EnsureMopFields(env_, mop, g_cache);
            std::string typeName;
            if (ReadMopTypeName(env_, mop, g_cache, typeName)) {
                valid = true;
                if (typeName == "BLOCK") out.blockHit = true;
                else if (typeName == "ENTITY") out.entityHit = true;
            }
            if (g_cache.mopEntityHit) {
                jobject localEntity = env_->GetObjectField(mop, g_cache.mopEntityHit);
                if (env_->ExceptionCheck() || !localEntity) {
                    if (env_->ExceptionCheck()) env_->ExceptionClear();
                    if (localEntity) env_->DeleteLocalRef(localEntity);
                    localEntity = nullptr;
                }
                if (localEntity) {
                    if (!entity) {
                        entity = localEntity;
                    } else {
                        env_->DeleteLocalRef(localEntity);
                    }
                    out.entityHit = true;
                    valid = true;
                }
            }
            jobject blockPos = out.blockHit ? ReadMopBlockPos(env_, mop, g_cache) : nullptr;
            jobject sideHit = nullptr;
            if (out.blockHit && g_cache.mopSideHit) {
                sideHit = env_->GetObjectField(mop, g_cache.mopSideHit);
                if (env_->ExceptionCheck() || !sideHit) {
                    if (env_->ExceptionCheck()) env_->ExceptionClear();
                    if (sideHit) env_->DeleteLocalRef(sideHit);
                    sideHit = nullptr;
                }
            }
            env_->DeleteLocalRef(mop);
            if (blockPos) {
                EnsureBlockQuery(env_, classLoader_, g_cache);
                EnsureBlockPosGettersLocked(env_, blockPos, g_cache);
                if (g_cache.blockPosGetX && g_cache.blockPosGetY && g_cache.blockPosGetZ) {
                    const jint bx = env_->CallIntMethod(blockPos, g_cache.blockPosGetX);
                    if (env_->ExceptionCheck()) {
                        env_->ExceptionClear();
                    } else {
                        const jint by = env_->CallIntMethod(blockPos, g_cache.blockPosGetY);
                        if (env_->ExceptionCheck()) {
                            env_->ExceptionClear();
                        } else {
                            const jint bz = env_->CallIntMethod(blockPos, g_cache.blockPosGetZ);
                            if (env_->ExceptionCheck()) {
                                env_->ExceptionClear();
                            } else {
                                out.blockX = static_cast<int>(bx);
                                out.blockY = static_cast<int>(by);
                                out.blockZ = static_cast<int>(bz);
                                out.blockPosValid = true;
                            }
                        }
                    }
                }
                jobject block = ReadBlockAtPos(env_, mcInstance_, g_cache, blockPos);
                env_->DeleteLocalRef(blockPos);
                if (block) {
                    out.containerBlock = IsContainerBlockLocked(
                        env_, block, classLoader_, g_cache);
                    env_->DeleteLocalRef(block);
                }
            }
            if (sideHit) {
                if (EnsureEnumNameMethod(env_, g_cache)) {
                    jstring sideName = (jstring)env_->CallObjectMethod(
                        sideHit, g_cache.enumName);
                    if (env_->ExceptionCheck()) {
                        env_->ExceptionClear();
                        sideName = nullptr;
                    }
                    if (sideName) {
                        const std::string name = ReadJavaString(env_, sideName);
                        env_->DeleteLocalRef(sideName);
                        if (env_->ExceptionCheck()) env_->ExceptionClear();
                        static const char* kFaceNames[] = {
                            "DOWN", "UP", "NORTH", "SOUTH", "WEST", "EAST"
                        };
                        for (int i = 0; i < 6; ++i) {
                            if (name == kFaceNames[i]) {
                                out.blockFace = i;
                                out.blockFaceValid = true;
                                break;
                            }
                        }
                    }
                }
                env_->DeleteLocalRef(sideHit);
            }
        }
    }
    if (!out.entityHit || !entity) {
        if (EnsurePointedEntityField(env_, mcInstance_, g_cache)) {
            jobject pointed = env_->GetObjectField(mcInstance_, g_cache.pointedEntity);
            if (env_->ExceptionCheck() || !pointed) {
                if (env_->ExceptionCheck()) env_->ExceptionClear();
                if (pointed) env_->DeleteLocalRef(pointed);
                pointed = nullptr;
            }
            if (pointed) {
                out.entityHit = true;
                valid = true;
                if (!entity) {
                    entity = pointed;
                } else {
                    env_->DeleteLocalRef(pointed);
                }
            }
        }
    }
    if (entity) {
        int id = 0;
        if (ReadEntityId(env_, entity, g_cache, id)) {
            out.entityId = id;
            out.entityIdValid = true;
        }
        const DWORD classNowMs = GetTickCount();
        const bool classRetryDue = g_cache.crosshairEntityClassAttemptMs == 0 ||
            static_cast<DWORD>(classNowMs - g_cache.crosshairEntityClassAttemptMs) >= 2000u;
        if ((!g_cache.crosshairLivingClass || !g_cache.crosshairPlayerClass) &&
            classRetryDue) {
            g_cache.crosshairEntityClassAttemptMs = classNowMs != 0 ? classNowMs : 1;
            if (!g_cache.crosshairLivingClass) {
                jclass livingCls = LoadClass(env_, classLoader_,
                    "net.minecraft.entity.EntityLivingBase",
                    "net/minecraft/entity/EntityLivingBase");
                if (livingCls) {
                    g_cache.crosshairLivingClass =
                        static_cast<jclass>(env_->NewGlobalRef(livingCls));
                    if (env_->ExceptionCheck()) {
                        env_->ExceptionClear();
                        g_cache.crosshairLivingClass = nullptr;
                    }
                    env_->DeleteLocalRef(livingCls);
                } else if (env_->ExceptionCheck()) {
                    env_->ExceptionClear();
                }
            }
            if (!g_cache.crosshairPlayerClass) {
                jclass playerCls = LoadClass(env_, classLoader_,
                    "net.minecraft.entity.player.EntityPlayer",
                    "net/minecraft/entity/player/EntityPlayer");
                if (playerCls) {
                    g_cache.crosshairPlayerClass =
                        static_cast<jclass>(env_->NewGlobalRef(playerCls));
                    if (env_->ExceptionCheck()) {
                        env_->ExceptionClear();
                        g_cache.crosshairPlayerClass = nullptr;
                    }
                    env_->DeleteLocalRef(playerCls);
                } else if (env_->ExceptionCheck()) {
                    env_->ExceptionClear();
                }
            }
        }
        if (g_cache.crosshairLivingClass) {
            const jboolean isLiving = env_->IsInstanceOf(entity, g_cache.crosshairLivingClass);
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
    out.valid = valid;
    return valid;
}

bool Mc189GameView::readSneaking(bool& out) {
    out = false;
    if (!env_ || !mcInstance_) return false;
    LockGuard lock(g_cacheMutex);
    jobject player = GetPlayer(env_, mcInstance_, g_cache);
    if (!player) return false;
    EnsurePlayerFields(env_, player, g_cache);
    bool ok = false;
    if (g_cache.isSneaking) {
        jboolean value = env_->CallBooleanMethod(player, g_cache.isSneaking);
        if (env_->ExceptionCheck()) env_->ExceptionClear();
        else {
            out = value == JNI_TRUE;
            ok = true;
        }
    }
    env_->DeleteLocalRef(player);
    return ok;
}

bool Mc189GameView::readMaxHealth(float& out) {
    if (!env_ || !mcInstance_) return false;
    LockGuard lock(g_cacheMutex);
    jobject player = GetPlayer(env_, mcInstance_, g_cache);
    if (!player) return false;
    if (!g_cache.getMaxHealth) {
        jclass cls = env_->GetObjectClass(player);
        if (env_->ExceptionCheck()) env_->ExceptionClear();
        else if (cls) {
            lc::EnsureMethodID(env_, cls, &g_cache.getMaxHealth, {"getMaxHealth", "func_110138_aP", "bu"}, "()F");
            env_->DeleteLocalRef(cls);
        }
    }
    const float hp = g_cache.getMaxHealth ? env_->CallFloatMethod(player, g_cache.getMaxHealth) : 0.0f;
    const bool failed = env_->ExceptionCheck();
    if (failed) env_->ExceptionClear();
    env_->DeleteLocalRef(player);
    if (failed || !std::isfinite(hp) || hp <= 0.0f) return false;
    out = hp;
    return true;
}

bool Mc189GameView::readHealth(float& out) {
    out = 0.0f;
    if (!env_ || !mcInstance_) return false;
    LockGuard lock(g_cacheMutex);
    jobject player = GetPlayer(env_, mcInstance_, g_cache);
    if (!player) return false;
    EnsurePlayerFields(env_, player, g_cache);
    bool ok = false;
    float health = 0.0f;
    if (g_cache.getHealth) {
        jfloat value = env_->CallFloatMethod(player, g_cache.getHealth);
        if (env_->ExceptionCheck()) env_->ExceptionClear();
        else if (std::isfinite(value)) {
            health = value;
            ok = true;
        }
    }
    env_->DeleteLocalRef(player);
    if (ok) out = health;
    return ok;
}

bool Mc189GameView::readMotion(MotionState& out) {
    out = MotionState();
    if (!env_ || !mcInstance_) return false;
    LockGuard lock(g_cacheMutex);
    jobject player = GetPlayer(env_, mcInstance_, g_cache);
    if (!player) return false;
    EnsurePlayerFields(env_, player, g_cache);
    if (!g_cache.motionX || !g_cache.motionY || !g_cache.motionZ) {
        env_->DeleteLocalRef(player);
        return false;
    }
    const double x = env_->GetDoubleField(player, g_cache.motionX);
    if (env_->ExceptionCheck()) {
        env_->ExceptionClear();
        env_->DeleteLocalRef(player);
        return false;
    }
    const double y = env_->GetDoubleField(player, g_cache.motionY);
    if (env_->ExceptionCheck()) {
        env_->ExceptionClear();
        env_->DeleteLocalRef(player);
        return false;
    }
    const double z = env_->GetDoubleField(player, g_cache.motionZ);
    if (env_->ExceptionCheck()) {
        env_->ExceptionClear();
        env_->DeleteLocalRef(player);
        return false;
    }
    env_->DeleteLocalRef(player);
    if (!std::isfinite(x) || !std::isfinite(y) || !std::isfinite(z)) return false;
    out.x = x;
    out.y = y;
    out.z = z;
    out.valid = true;
    return true;
}

bool Mc189GameView::writeMotion(const MotionState& motion) {
    if (!env_ || !mcInstance_) return false;
    LockGuard lock(g_cacheMutex);
    jobject player = GetPlayer(env_, mcInstance_, g_cache);
    if (!player) return false;
    EnsurePlayerFields(env_, player, g_cache);
    if (!g_cache.motionX || !g_cache.motionY || !g_cache.motionZ) {
        env_->DeleteLocalRef(player);
        return false;
    }
    bool ok = true;
    env_->SetDoubleField(player, g_cache.motionX, motion.x);
    if (env_->ExceptionCheck()) {
        env_->ExceptionClear();
        ok = false;
    }
    if (ok) {
        env_->SetDoubleField(player, g_cache.motionY, motion.y);
        if (env_->ExceptionCheck()) {
            env_->ExceptionClear();
            ok = false;
        }
    }
    if (ok) {
        env_->SetDoubleField(player, g_cache.motionZ, motion.z);
        if (env_->ExceptionCheck()) {
            env_->ExceptionClear();
            ok = false;
        }
    }
    env_->DeleteLocalRef(player);
    return ok;
}

bool Mc189GameView::writeHurtTime(int value) {
    if (!env_ || !mcInstance_) return false;
    LockGuard lock(g_cacheMutex);
    jobject player = GetPlayer(env_, mcInstance_, g_cache);
    if (!player) return false;
    EnsurePlayerFields(env_, player, g_cache);
    bool ok = false;
    if (g_cache.hurtTime) {
        env_->SetIntField(player, g_cache.hurtTime, static_cast<jint>(value));
        ok = !env_->ExceptionCheck();
        if (!ok) env_->ExceptionClear();
    }
    env_->DeleteLocalRef(player);
    return ok;
}

bool Mc189GameView::readFluidState(bool& inWater, bool& inLava) {
    inWater = false;
    inLava = false;
    if (!env_ || !mcInstance_) return false;
    LockGuard lock(g_cacheMutex);
    jobject player = GetPlayer(env_, mcInstance_, g_cache);
    if (!player) return false;
    EnsurePlayerFields(env_, player, g_cache);
    bool waterOk = false;
    bool lavaOk = false;
    if (g_cache.isInWater) {
        jboolean value = env_->CallBooleanMethod(player, g_cache.isInWater);
        if (env_->ExceptionCheck()) env_->ExceptionClear();
        else {
            inWater = value == JNI_TRUE;
            waterOk = true;
        }
    }
    if (g_cache.handleLavaMovement) {
        jboolean value = env_->CallBooleanMethod(player, g_cache.handleLavaMovement);
        if (env_->ExceptionCheck()) env_->ExceptionClear();
        else {
            inLava = value == JNI_TRUE;
            lavaOk = true;
        }
    }
    env_->DeleteLocalRef(player);
    return waterOk && lavaOk;
}

bool Mc189GameView::readFallGuards(FallGuards& out) {
    out = FallGuards();
    if (!env_ || !mcInstance_) return false;
    LockGuard lock(g_cacheMutex);
    jobject player = GetPlayer(env_, mcInstance_, g_cache);
    if (!player) return false;
    EnsurePlayerFields(env_, player, g_cache);
    bool anyOk = false;
    if (g_cache.isOnLadder) {
        const jboolean value = env_->CallBooleanMethod(player, g_cache.isOnLadder);
        if (env_->ExceptionCheck()) env_->ExceptionClear();
        else { out.climbing = (value == JNI_TRUE); anyOk = true; }
    }
    if (g_cache.isRiding) {
        const jboolean value = env_->CallBooleanMethod(player, g_cache.isRiding);
        if (env_->ExceptionCheck()) env_->ExceptionClear();
        else { out.riding = (value == JNI_TRUE); anyOk = true; }
    }
    if (g_cache.capabilitiesField) {
        jobject caps = env_->GetObjectField(player, g_cache.capabilitiesField);
        if (env_->ExceptionCheck()) {
            env_->ExceptionClear();
            caps = nullptr;
        }
        if (caps) {
            if (!g_cache.isFlyingField) {
                jclass capsCls = env_->GetObjectClass(caps);
                if (capsCls) {
                    lc::EnsureFieldID(env_, capsCls, &g_cache.isFlyingField,
                        {"isFlying", "field_75100_b"}, "Z");
                    env_->DeleteLocalRef(capsCls);
                } else if (env_->ExceptionCheck()) {
                    env_->ExceptionClear();
                }
            }
            if (g_cache.isFlyingField) {
                const jboolean value = env_->GetBooleanField(caps, g_cache.isFlyingField);
                if (env_->ExceptionCheck()) env_->ExceptionClear();
                else { out.flying = (value == JNI_TRUE); anyOk = true; }
            }
            env_->DeleteLocalRef(caps);
        }
    }
    env_->DeleteLocalRef(player);
    return anyOk;
}

bool Mc189GameView::readWorldIdentity(int& out) {
    out = 0;
    if (!env_ || !mcInstance_) return false;
    LockGuard lock(g_cacheMutex);
    jobject world = GetWorld(env_, mcInstance_, g_cache);
    if (!world) return false;
    bool ok = false;
    jclass systemCls = env_->FindClass("java/lang/System");
    if (systemCls) {
        jmethodID identityHashCode = env_->GetStaticMethodID(
            systemCls, "identityHashCode", "(Ljava/lang/Object;)I");
        if (identityHashCode) {
            jint identity = env_->CallStaticIntMethod(systemCls, identityHashCode, world);
            if (!env_->ExceptionCheck()) {
                out = static_cast<int>(identity);
                ok = true;
            } else {
                env_->ExceptionClear();
            }
        } else if (env_->ExceptionCheck()) {
            env_->ExceptionClear();
        }
        env_->DeleteLocalRef(systemCls);
    } else if (env_->ExceptionCheck()) {
        env_->ExceptionClear();
    }
    env_->DeleteLocalRef(world);
    return ok;
}

bool Mc189GameView::readWorldMinY(int& out) {
    out = 0;
    return true;
}

bool Mc189GameView::findBestToolSlotForLookedBlock(int& outSlot) {
    outSlot = -1;
    if (!env_ || !mcInstance_) return false;
    LockGuard lock(g_cacheMutex);
    jobject block = GetLookedBlockLocked(env_, mcInstance_, g_cache);
    if (!block) return false;
    jobject player = GetPlayer(env_, mcInstance_, g_cache);
    if (!player) {
        env_->DeleteLocalRef(block);
        return false;
    }
    jobject inventory = GetInventory(env_, player, g_cache);
    env_->DeleteLocalRef(player);
    if (!inventory) {
        env_->DeleteLocalRef(block);
        return false;
    }
    EnsureInventoryMethods(env_, inventory, g_cache);
    if (!g_cache.getStackInSlot) {
        env_->DeleteLocalRef(inventory);
        env_->DeleteLocalRef(block);
        return false;
    }
    EnsureAutoToolScoringLocked(env_, classLoader_, g_cache);
    if (!g_cache.stackGetStrVsBlock) {
        env_->DeleteLocalRef(inventory);
        env_->DeleteLocalRef(block);
        return false;
    }
    float bestSpeed = 1.0f;
    int bestSlot = -1;
    for (int i = 0; i < 9; ++i) {
        jobject stack = env_->CallObjectMethod(inventory, g_cache.getStackInSlot,
            static_cast<jint>(i));
        if (env_->ExceptionCheck() || !stack) {
            if (env_->ExceptionCheck()) env_->ExceptionClear();
            if (stack) env_->DeleteLocalRef(stack);
            continue;
        }
        float speed = env_->CallFloatMethod(stack, g_cache.stackGetStrVsBlock, block);
        if (env_->ExceptionCheck()) {
            env_->ExceptionClear();
            speed = 1.0f;
        }
        if (speed > 1.0f && g_cache.enchantHelperClass &&
            g_cache.enchantGetEnchantmentLevel) {
            jint eff = env_->CallStaticIntMethod(g_cache.enchantHelperClass,
                g_cache.enchantGetEnchantmentLevel, 32, stack);
            if (env_->ExceptionCheck()) {
                env_->ExceptionClear();
                eff = 0;
            }
            if (eff > 0) speed += static_cast<float>(eff * eff + 1);
        }
        if (g_cache.stackGetItem && g_cache.itemSwordClass) {
            jobject item = env_->CallObjectMethod(stack, g_cache.stackGetItem);
            if (env_->ExceptionCheck()) {
                env_->ExceptionClear();
                item = nullptr;
            }
            if (item) {
                if (env_->IsInstanceOf(item, g_cache.itemSwordClass) == JNI_TRUE &&
                    speed <= 1.5f) {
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
    env_->DeleteLocalRef(inventory);
    env_->DeleteLocalRef(block);
    outSlot = bestSlot;
    return bestSlot >= 0;
}

bool Mc189GameView::findBestWeaponSlot(int& outSlot) {
    outSlot = -1;
    if (!env_ || !mcInstance_) return false;
    LockGuard lock(g_cacheMutex);
    jobject player = GetPlayer(env_, mcInstance_, g_cache);
    if (!player) return false;
    jobject inventory = GetInventory(env_, player, g_cache);
    env_->DeleteLocalRef(player);
    if (!inventory) return false;
    EnsureInventoryMethods(env_, inventory, g_cache);
    if (!g_cache.getStackInSlot) {
        env_->DeleteLocalRef(inventory);
        return false;
    }
    EnsureAutoToolScoringLocked(env_, classLoader_, g_cache);
    float bestDmg = 0.0f;
    int bestWeapon = -1;
    for (int i = 0; i < 9; ++i) {
        jobject stack = env_->CallObjectMethod(inventory, g_cache.getStackInSlot,
            static_cast<jint>(i));
        if (env_->ExceptionCheck() || !stack) {
            if (env_->ExceptionCheck()) env_->ExceptionClear();
            if (stack) env_->DeleteLocalRef(stack);
            continue;
        }
        jobject item = nullptr;
        if (g_cache.stackGetItem) {
            item = env_->CallObjectMethod(stack, g_cache.stackGetItem);
            if (env_->ExceptionCheck()) {
                env_->ExceptionClear();
                item = nullptr;
            }
        }
        if (item) {
            float score = 0.0f;
            const bool isSword = g_cache.itemSwordClass &&
                env_->IsInstanceOf(item, g_cache.itemSwordClass) == JNI_TRUE;
            const bool isAxe = g_cache.itemAxeClass &&
                env_->IsInstanceOf(item, g_cache.itemAxeClass) == JNI_TRUE;
            if (isSword) {
                score = 10.0f;
            } else if (isAxe) {
                score = 8.0f;
            } else if (g_cache.itemClass && g_cache.itemGetIdFromItem) {
                jint itemId = env_->CallStaticIntMethod(
                    g_cache.itemClass, g_cache.itemGetIdFromItem, item);
                if (env_->ExceptionCheck()) {
                    env_->ExceptionClear();
                    itemId = 0;
                }
                switch (static_cast<int>(itemId)) {
                case 276: score = 7.0f; break;
                case 267: score = 6.0f; break;
                case 272: score = 5.0f; break;
                case 268: score = 4.0f; break;
                case 283: score = 4.0f; break;
                case 279: score = 6.0f; break;
                case 258: score = 5.0f; break;
                case 275: score = 4.0f; break;
                case 271: score = 3.0f; break;
                case 286: score = 3.0f; break;
                default: score = 0.0f; break;
                }
            }
            if (score > 0.0f && g_cache.enchantHelperClass &&
                g_cache.enchantGetEnchantmentLevel) {
                jint sharp = env_->CallStaticIntMethod(g_cache.enchantHelperClass,
                    g_cache.enchantGetEnchantmentLevel, 16, stack);
                if (env_->ExceptionCheck()) {
                    env_->ExceptionClear();
                    sharp = 0;
                }
                if (sharp > 0) score += static_cast<float>(sharp) * 1.25f;
            }
            if (isSword) score += 0.01f;
            if (score > bestDmg) {
                bestDmg = score;
                bestWeapon = i;
            }
            env_->DeleteLocalRef(item);
        }
        env_->DeleteLocalRef(stack);
    }
    env_->DeleteLocalRef(inventory);
    outSlot = bestWeapon;
    return bestWeapon >= 0;
}

bool Mc189GameView::readBlockReachDistance(double& out) {
    out = 4.5;
    if (!env_ || !mcInstance_) return false;
    LockGuard lock(g_cacheMutex);
    if (!EnsurePlayerControllerField(env_, mcInstance_, g_cache)) return false;
    jobject controller = env_->GetObjectField(mcInstance_, g_cache.playerControllerField);
    if (env_->ExceptionCheck() || !controller) {
        if (env_->ExceptionCheck()) env_->ExceptionClear();
        if (controller) env_->DeleteLocalRef(controller);
        return false;
    }
    if (!g_cache.getBlockReachDistance) {
        jclass controllerCls = env_->GetObjectClass(controller);
        if (controllerCls) {
            lc::EnsureMethodID(env_, controllerCls, &g_cache.getBlockReachDistance,
                {"getBlockReachDistance", "func_78757_d", "d"}, "()F");
            env_->DeleteLocalRef(controllerCls);
        } else if (env_->ExceptionCheck()) {
            env_->ExceptionClear();
        }
    }
    bool ok = false;
    if (g_cache.getBlockReachDistance) {
        jfloat reach = env_->CallFloatMethod(controller, g_cache.getBlockReachDistance);
        if (env_->ExceptionCheck()) env_->ExceptionClear();
        else if (std::isfinite(reach)) {
            out = static_cast<double>(reach);
            ok = true;
        }
    }
    env_->DeleteLocalRef(controller);
    return ok;
}

bool Mc189GameView::readPartialTicks(float& out) {
    out = 1.0f;
    if (!env_ || !mcInstance_) return false;
    LockGuard lock(g_cacheMutex);
    if (!g_cache.timerField) {
        jclass mcCls = env_->GetObjectClass(mcInstance_);
        if (mcCls) {
            lc::EnsureFieldID(env_, mcCls, &g_cache.timerField,
                {"timer", "field_71428_T"}, "Lnet/minecraft/util/Timer;");
            env_->DeleteLocalRef(mcCls);
        } else if (env_->ExceptionCheck()) {
            env_->ExceptionClear();
        }
    }
    if (!g_cache.timerField) return false;
    jobject timer = env_->GetObjectField(mcInstance_, g_cache.timerField);
    if (env_->ExceptionCheck() || !timer) {
        if (env_->ExceptionCheck()) env_->ExceptionClear();
        if (timer) env_->DeleteLocalRef(timer);
        return false;
    }
    if (!g_cache.renderPartialTicksField) {
        jclass timerCls = env_->GetObjectClass(timer);
        if (timerCls) {
            lc::EnsureFieldID(env_, timerCls, &g_cache.renderPartialTicksField,
                {"renderPartialTicks", "field_74281_c", "elapsedPartialTicks"}, "F");
            env_->DeleteLocalRef(timerCls);
        } else if (env_->ExceptionCheck()) {
            env_->ExceptionClear();
        }
    }
    bool ok = false;
    if (g_cache.renderPartialTicksField) {
        jfloat partial = env_->GetFloatField(timer, g_cache.renderPartialTicksField);
        if (env_->ExceptionCheck()) env_->ExceptionClear();
        else if (std::isfinite(partial)) {
            out = static_cast<float>(partial);
            ok = true;
        }
    }
    env_->DeleteLocalRef(timer);
    return ok;
}

bool Mc189GameView::removePotionEffect(PotionEffect effect) {
    int effectId = -1;
    switch (effect) {
    case PotionEffect::Nausea:
        effectId = 9; // 1.8.9 nausea / confusion
        break;
    case PotionEffect::Blindness:
        effectId = 15; // 1.8.9 blindness
        break;
    case PotionEffect::Darkness:
    default:
        return false; // No darkness effect in 1.8.9.
    }
    if (!env_ || !mcInstance_) return false;
    LockGuard lock(g_cacheMutex);
    jobject player = GetPlayer(env_, mcInstance_, g_cache);
    if (!player) return false;
    EnsurePlayerFields(env_, player, g_cache);
    bool ok = false;
    if (g_cache.removePotionEffect) {
        env_->CallVoidMethod(player, g_cache.removePotionEffect,
            static_cast<jint>(effectId));
        ok = !env_->ExceptionCheck();
        if (!ok) env_->ExceptionClear();
    }
    env_->DeleteLocalRef(player);
    return ok;
}

bool Mc189GameView::queryPotionEffect(PotionEffect effect, PotionEffectStatus& out) {
    out = PotionEffectStatus();
    if (!env_ || !mcInstance_) return false;
    LockGuard lock(g_cacheMutex);
    jobject player = GetPlayer(env_, mcInstance_, g_cache);
    if (!player) return false;
    EnsurePlayerFields(env_, player, g_cache);
    out.queryAvailable = g_cache.isPotionActive != nullptr;
    jobject holder = ResolvePotionHolderLocked(env_, classLoader_, g_cache, effect);
    out.holderAvailable = holder != nullptr;
    bool ok = false;
    if (out.queryAvailable && holder) {
        jboolean active = env_->CallBooleanMethod(player, g_cache.isPotionActive, holder);
        if (env_->ExceptionCheck()) {
            env_->ExceptionClear();
        } else {
            out.active = active == JNI_TRUE;
            ok = true;
        }
    }
    env_->DeleteLocalRef(player);
    return ok;
}

bool Mc189GameView::armAntiDebuffFogHook() {
    if (!env_ || !mcInstance_) return false;
    LockGuard lock(g_cacheMutex);
    jobject player = GetPlayer(env_, mcInstance_, g_cache);
    if (!player) return false;
    EnsurePlayerFields(env_, player, g_cache);
    env_->DeleteLocalRef(player);
    jobject holder = ResolvePotionHolderLocked(
        env_, classLoader_, g_cache, PotionEffect::Blindness);
    if (!g_cache.isPotionActive || !holder) return false;
    if (!g_cache.antiDebuffFogBound) {
        anti_debuff_jvmti::BindBlindness(env_, holder, g_cache.isPotionActive);
        g_cache.antiDebuffFogBound = true;
    }
    if (!g_cache.antiDebuffFogArmed) {
        if (anti_debuff_jvmti::Arm(env_, classLoader_)) {
            g_cache.antiDebuffFogArmed = true;
        }
    }
    return g_cache.antiDebuffFogArmed;
}

bool Mc189GameView::readLook(double& yaw, double& pitch) {
    yaw = 0.0;
    pitch = 0.0;
    if (!env_ || !mcInstance_) return false;
    LockGuard lock(g_cacheMutex);
    jobject player = GetPlayer(env_, mcInstance_, g_cache);
    if (!player) return false;
    EnsurePlayerFields(env_, player, g_cache);
    bool ok = false;
    if (g_cache.yaw && g_cache.pitch) {
        const jfloat y = env_->GetFloatField(player, g_cache.yaw);
        if (env_->ExceptionCheck()) {
            env_->ExceptionClear();
        } else {
            const jfloat p = env_->GetFloatField(player, g_cache.pitch);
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

bool Mc189GameView::readBodyYaw(double& bodyYaw) {
    bodyYaw = 0.0;
    if (!env_ || !mcInstance_) return false;
    LockGuard lock(g_cacheMutex);
    jobject player = GetPlayer(env_, mcInstance_, g_cache);
    if (!player) return false;
    EnsurePlayerFields(env_, player, g_cache);
    bool ok = false;
    if (g_cache.renderYawOffset) {
        const jfloat value = env_->GetFloatField(player, g_cache.renderYawOffset);
        if (env_->ExceptionCheck()) {
            env_->ExceptionClear();
        } else if (std::isfinite(value)) {
            bodyYaw = static_cast<double>(value);
            ok = true;
        }
    }
    if (!ok && g_cache.yaw) {
        const jfloat value = env_->GetFloatField(player, g_cache.yaw);
        if (env_->ExceptionCheck()) {
            env_->ExceptionClear();
        } else if (std::isfinite(value)) {
            bodyYaw = static_cast<double>(value);
            ok = true;
        }
    }
    env_->DeleteLocalRef(player);
    return ok;
}

bool Mc189GameView::writeLook(double yaw, double pitch, double bodyYaw) {
    if (!env_ || !mcInstance_) return false;
    LockGuard lock(g_cacheMutex);
    jobject player = GetPlayer(env_, mcInstance_, g_cache);
    if (!player) return false;
    EnsurePlayerFields(env_, player, g_cache);
    if (!g_cache.yaw || !g_cache.pitch) {
        env_->DeleteLocalRef(player);
        return false;
    }
    const float writeYaw = static_cast<float>(yaw);
    float writePitch = static_cast<float>(pitch);
    if (writePitch < -90.0f) writePitch = -90.0f;
    if (writePitch > 90.0f) writePitch = 90.0f;
    const float writeBody = static_cast<float>(bodyYaw);
    env_->SetFloatField(player, g_cache.yaw, writeYaw);
    if (env_->ExceptionCheck()) {
        env_->ExceptionClear();
        env_->DeleteLocalRef(player);
        return false;
    }
    env_->SetFloatField(player, g_cache.pitch, writePitch);
    if (env_->ExceptionCheck()) {
        env_->ExceptionClear();
        env_->DeleteLocalRef(player);
        return false;
    }
    if (g_cache.yawHead) {
        env_->SetFloatField(player, g_cache.yawHead, writeYaw);
        if (env_->ExceptionCheck()) env_->ExceptionClear();
    }
    if (g_cache.renderYawOffset) {
        env_->SetFloatField(player, g_cache.renderYawOffset, writeBody);
        if (env_->ExceptionCheck()) env_->ExceptionClear();
    }
    env_->DeleteLocalRef(player);
    return true;
}

bool Mc189GameView::readSelectedSlot(int& outSlot) {
    outSlot = -1;
    if (!env_ || !mcInstance_) return false;
    LockGuard lock(g_cacheMutex);
    jobject player = GetPlayer(env_, mcInstance_, g_cache);
    if (!player) return false;
    jobject inventory = GetInventory(env_, player, g_cache);
    env_->DeleteLocalRef(player);
    if (!inventory) return false;
    EnsureInventoryMethods(env_, inventory, g_cache);
    if (!g_cache.currentItemField) {
        env_->DeleteLocalRef(inventory);
        return false;
    }
    const jint slot = env_->GetIntField(inventory, g_cache.currentItemField);
    const bool ok = !env_->ExceptionCheck();
    if (!ok) env_->ExceptionClear();
    env_->DeleteLocalRef(inventory);
    if (!ok) return false;
    outSlot = static_cast<int>(slot);
    return true;
}

bool Mc189GameView::readBlockCell(int x, int y, int z, int& kind) {
    kind = -1;
    if (!env_ || !mcInstance_) return false;
    LockGuard lock(g_cacheMutex);
    if (!EnsureBlockQuery(env_, classLoader_, g_cache)) return false;
    jobject world = GetWorld(env_, mcInstance_, g_cache);
    if (!world) return false;
    if (!EnsureWorldGetBlockState(env_, world, g_cache)) {
        env_->DeleteLocalRef(world);
        return false;
    }
    jobject pos = env_->NewObject(g_cache.blockPosClass, g_cache.blockPosCtor,
        static_cast<jint>(x), static_cast<jint>(y), static_cast<jint>(z));
    if (env_->ExceptionCheck() || !pos) {
        if (env_->ExceptionCheck()) env_->ExceptionClear();
        if (pos) env_->DeleteLocalRef(pos);
        env_->DeleteLocalRef(world);
        return false;
    }
    jobject state = env_->CallObjectMethod(world, g_cache.worldGetBlockState, pos);
    env_->DeleteLocalRef(pos);
    env_->DeleteLocalRef(world);
    if (env_->ExceptionCheck() || !state) {
        if (env_->ExceptionCheck()) env_->ExceptionClear();
        if (state) env_->DeleteLocalRef(state);
        return false;
    }
    jobject block = GetBlockFromState(env_, state, g_cache);
    env_->DeleteLocalRef(state);
    if (!block) return false;
    if (!g_cache.blockGetMaterial) {
        jclass blockCls = env_->GetObjectClass(block);
        if (blockCls) {
            lc::EnsureMethodIDAnySig(env_, blockCls, &g_cache.blockGetMaterial,
                {"getMaterial", "func_149688_o"},
                {"()Lnet/minecraft/block/material/Material;"});
            env_->DeleteLocalRef(blockCls);
        } else if (env_->ExceptionCheck()) {
            env_->ExceptionClear();
        }
    }
    if (!g_cache.blockGetMaterial) {
        env_->DeleteLocalRef(block);
        return false;
    }
    jobject material = env_->CallObjectMethod(block, g_cache.blockGetMaterial);
    env_->DeleteLocalRef(block);
    if (env_->ExceptionCheck() || !material) {
        if (env_->ExceptionCheck()) env_->ExceptionClear();
        if (material) env_->DeleteLocalRef(material);
        return false;
    }
    jclass materialCls = env_->GetObjectClass(material);
    if (materialCls) {
        lc::EnsureMethodID(env_, materialCls, &g_cache.materialIsSolid,
            {"isSolid", "func_76220_a"}, "()Z");
        lc::EnsureMethodID(env_, materialCls, &g_cache.materialIsReplaceable,
            {"isReplaceable", "func_76222_j"}, "()Z");
        env_->DeleteLocalRef(materialCls);
    } else if (env_->ExceptionCheck()) {
        env_->ExceptionClear();
    }
    if (!g_cache.materialIsSolid || !g_cache.materialIsReplaceable) {
        env_->DeleteLocalRef(material);
        return false;
    }
    const jboolean solid = env_->CallBooleanMethod(material, g_cache.materialIsSolid);
    if (env_->ExceptionCheck()) {
        env_->ExceptionClear();
        env_->DeleteLocalRef(material);
        return false;
    }
    const jboolean replaceable = env_->CallBooleanMethod(
        material, g_cache.materialIsReplaceable);
    env_->DeleteLocalRef(material);
    if (env_->ExceptionCheck()) {
        env_->ExceptionClear();
        return false;
    }
    kind = (replaceable == JNI_TRUE || solid != JNI_TRUE) ? 0 : 1;
    return true;
}

bool Mc189GameView::readCellEntitiesEmpty(int x, int y, int z, bool& empty) {
    empty = false;
    if (!env_ || !mcInstance_) return false;
    LockGuard lock(g_cacheMutex);
    EnsureBlockInEntityMappingsLocked(env_, classLoader_, g_cache);
    if (!g_cache.axisAlignedBBClass || !g_cache.aabbCtor || !g_cache.listIsEmpty) {
        return false;
    }
    jobject world = GetWorld(env_, mcInstance_, g_cache);
    if (!world) return false;
    jobject player = GetPlayer(env_, mcInstance_, g_cache);
    if (!player) {
        env_->DeleteLocalRef(world);
        return false;
    }
    EnsureWorldEntityQueryLocked(env_, world, g_cache);
    if (!g_cache.worldGetEntities) {
        env_->DeleteLocalRef(player);
        env_->DeleteLocalRef(world);
        return false;
    }
    const jdouble x0 = static_cast<jdouble>(x);
    const jdouble y0 = static_cast<jdouble>(y);
    const jdouble z0 = static_cast<jdouble>(z);
    jobject box = env_->NewObject(g_cache.axisAlignedBBClass, g_cache.aabbCtor,
        x0, y0, z0, x0 + 1.0, y0 + 1.0, z0 + 1.0);
    if (env_->ExceptionCheck() || !box) {
        if (env_->ExceptionCheck()) env_->ExceptionClear();
        if (box) env_->DeleteLocalRef(box);
        env_->DeleteLocalRef(player);
        env_->DeleteLocalRef(world);
        return false;
    }
    jobject entities = env_->CallObjectMethod(
        world, g_cache.worldGetEntities, player, box);
    env_->DeleteLocalRef(box);
    env_->DeleteLocalRef(player);
    env_->DeleteLocalRef(world);
    if (env_->ExceptionCheck() || !entities) {
        if (env_->ExceptionCheck()) env_->ExceptionClear();
        if (entities) env_->DeleteLocalRef(entities);
        return false;
    }
    const jboolean isEmpty = env_->CallBooleanMethod(entities, g_cache.listIsEmpty);
    env_->DeleteLocalRef(entities);
    if (env_->ExceptionCheck()) {
        env_->ExceptionClear();
        return false;
    }
    empty = isEmpty == JNI_TRUE;
    return true;
}

bool Mc189GameView::prepareBlockInMappings() {
    if (!env_ || !mcInstance_) return false;
    LockGuard lock(g_cacheMutex);
    return EnsureBlockInMappingsLocked(env_, mcInstance_, classLoader_, g_cache);
}

void Mc189GameView::resetBlockInMappings() {
    LockGuard lock(g_cacheMutex);
    g_cache.getEyeHeight = nullptr;
    g_cache.yawHead = nullptr;
    g_cache.renderYawOffset = nullptr;
    g_cache.blockPosGetX = nullptr;
    g_cache.blockPosGetY = nullptr;
    g_cache.blockPosGetZ = nullptr;
    g_cache.materialIsReplaceable = nullptr;
    g_cache.worldGetEntities = nullptr;
    g_cache.aabbCtor = nullptr;
    DeleteGlobal(env_, g_cache.axisAlignedBBClass);
    g_cache.listIsEmpty = nullptr;
    g_cache.blockItemGetBlock = nullptr;
    DeleteGlobal(env_, g_cache.itemBlockClass);
    g_cache.blockGetUnlocalizedName = nullptr;
    g_cache.mopSideHit = nullptr;
}

bool Mc189GameView::boundKeyDown(BoundKey key) {
    if (!env_ || !mcInstance_) {
        if (key == BoundKey::Back) return (GetAsyncKeyState('S') & 0x8000) != 0;
        return rawKeyDown(key == BoundKey::Sneak ? RawKey::Shift
                          : key == BoundKey::Jump ? RawKey::Space : RawKey::W);
    }
    LockGuard lock(g_cacheMutex);
    EnsureLwjglInput(env_, classLoader_, g_cache);
    switch (key) {
    case BoundKey::Forward:
        return IsForwardPhysicallyDownLegacy(env_, mcInstance_, g_cache);
    case BoundKey::Back:
        return IsBackPhysicallyDownLegacy(env_, mcInstance_, g_cache);
    case BoundKey::Jump: {
        jobject binding = GetBoundKey(env_, mcInstance_, g_cache, BoundKey::Jump);
        const bool down = IsJumpPhysicallyDownLegacy(env_, binding, g_cache);
        if (binding) env_->DeleteLocalRef(binding);
        return down;
    }
    case BoundKey::Sneak:
        return IsSneakPhysicallyDownLegacy(env_, mcInstance_, g_cache);
    case BoundKey::Sprint: {
        jobject binding = GetBoundKey(env_, mcInstance_, g_cache, BoundKey::Sprint);
        if (binding) {
            int code = 0;
            const bool haveCode = ReadKeyCode(env_, binding, g_cache, code);
            env_->DeleteLocalRef(binding);
            if (haveCode && code >= 0) {
                bool resolved = false, down = false;
                if (KeyboardDown(env_, g_cache, code, resolved, down) && resolved) return down;
            }
        }
        return (GetAsyncKeyState('W') & 0x8000) != 0;
    }
    default:
        return false;
    }
}

bool Mc189GameView::rawKeyDown(RawKey key) {
    switch (key) {
    case RawKey::W: return (GetAsyncKeyState('W') & 0x8000) != 0;
    case RawKey::Shift: return (GetAsyncKeyState(VK_SHIFT) & 0x8000) != 0;
    case RawKey::Space: return (GetAsyncKeyState(VK_SPACE) & 0x8000) != 0;
    case RawKey::LeftMouse: return (GetAsyncKeyState(VK_LBUTTON) & 0x8000) != 0;
    case RawKey::RightMouse: return (GetAsyncKeyState(VK_RBUTTON) & 0x8000) != 0;
    default: return false;
    }
}

bool Mc189GameView::readBoundKeyState(BoundKey key, bool& out) {
    out = false;
    if (!env_ || !mcInstance_) return false;
    LockGuard lock(g_cacheMutex);
    jobject binding = GetBoundKey(env_, mcInstance_, g_cache, key);
    if (!binding) return false;
    EnsureKeyBindingIds(env_, binding, g_cache);
    if (!g_cache.pressedField) {
        env_->DeleteLocalRef(binding);
        return false;
    }
    const jboolean value = env_->GetBooleanField(binding, g_cache.pressedField);
    const bool ok = !env_->ExceptionCheck();
    if (!ok) env_->ExceptionClear();
    env_->DeleteLocalRef(binding);
    if (!ok) return false;
    out = value == JNI_TRUE;
    return true;
}

bool Mc189GameView::readLocalAttackSignal(LocalAttackSignal& out) {
    out = LocalAttackSignal();
    if (!env_ || !mcInstance_) return false;
    LockGuard lock(g_cacheMutex);
    jobject player = GetPlayer(env_, mcInstance_, g_cache);
    if (!player) return false;
    jclass playerCls = env_->GetObjectClass(player);
    if (playerCls) {
        lc::EnsureFieldID(env_, playerCls, &g_cache.swingInProgressField,
            {"isSwingInProgress", "field_82175_bq"}, "Z");
        lc::EnsureFieldID(env_, playerCls, &g_cache.swingProgressIntField,
            {"swingProgressInt", "field_110158_av"}, "I");
        lc::EnsureFieldID(env_, playerCls, &g_cache.ticksSinceLastSwingField,
            {"ticksSinceLastSwing"}, "I");
        env_->DeleteLocalRef(playerCls);
    } else if (env_->ExceptionCheck()) {
        env_->ExceptionClear();
    }
    bool ok = false;
    // Forge 1.8.9 exposes ticksSinceLastSwing, which resets on every swing or
    // attack click even when the swing animation is already past its midpoint.
    if (g_cache.ticksSinceLastSwingField) {
        const jint ticks = env_->GetIntField(player, g_cache.ticksSinceLastSwingField);
        if (!env_->ExceptionCheck()) {
            out.counterValid = true;
            out.counter = static_cast<int>(ticks);
            out.available = true;
            ok = true;
        } else {
            env_->ExceptionClear();
        }
    }
    // Vanilla 1.8.9 fallback: leftClickCounter changes from 0 to non-zero when
    // clickMouse accepts a click (attack, block, or miss).
    if (!ok) {
        if (!g_cache.leftClickCounter) {
            jclass mcCls = env_->GetObjectClass(mcInstance_);
            if (mcCls) {
                lc::EnsureFieldID(env_, mcCls, &g_cache.leftClickCounter,
                    {"leftClickCounter", "field_71429_W"}, "I");
                env_->DeleteLocalRef(mcCls);
            } else if (env_->ExceptionCheck()) {
                env_->ExceptionClear();
            }
        }
        if (g_cache.leftClickCounter) {
            const jint clicks = env_->GetIntField(mcInstance_, g_cache.leftClickCounter);
            if (!env_->ExceptionCheck()) {
                out.clickCounterValid = true;
                out.clickCounter = static_cast<int>(clicks);
                out.available = true;
                ok = true;
            } else {
                env_->ExceptionClear();
            }
        }
    }
    if (!ok && g_cache.swingInProgressField && g_cache.swingProgressIntField) {
        const jboolean swinging = env_->GetBooleanField(player, g_cache.swingInProgressField);
        if (!env_->ExceptionCheck()) {
            const jint progress = env_->GetIntField(player, g_cache.swingProgressIntField);
            if (!env_->ExceptionCheck()) {
                out.swingValid = true;
                out.swinging = swinging == JNI_TRUE;
                out.swingProgress = static_cast<int>(progress);
                out.available = true;
                ok = true;
            } else {
                env_->ExceptionClear();
            }
        } else {
            env_->ExceptionClear();
        }
    }
    env_->DeleteLocalRef(player);
    return ok;
}

bool Mc189GameView::setBoundKeyPressed(BoundKey key, bool pressed) {
    if (!env_ || !mcInstance_) return false;
    LockGuard lock(g_cacheMutex);
    jobject binding = GetBoundKey(env_, mcInstance_, g_cache, key);
    if (!binding) return false;
    const bool ok = SetBoundKeyState(env_, binding, g_cache, key, pressed);
    env_->DeleteLocalRef(binding);
    return ok;
}

bool Mc189GameView::canSetBoundKey(BoundKey key) {
    if (!env_ || !mcInstance_) return false;
    LockGuard lock(g_cacheMutex);
    jobject binding = GetBoundKey(env_, mcInstance_, g_cache, key);
    if (!binding) return false;
    const bool ok = CanSetBoundKey(env_, binding, g_cache, key);
    env_->DeleteLocalRef(binding);
    return ok;
}

bool Mc189GameView::rightClickInput() {
    INPUT inputs[2] = {};
    inputs[0].type = INPUT_MOUSE;
    inputs[0].mi.dwFlags = MOUSEEVENTF_RIGHTDOWN;
    inputs[1].type = INPUT_MOUSE;
    inputs[1].mi.dwFlags = MOUSEEVENTF_RIGHTUP;
    return SendInput(2, inputs, sizeof(INPUT)) == 2;
}

void ResetMc189ViewCaches(JNIEnv* env) {
    LockGuard lock(g_cacheMutex);
    DeleteGlobal(env, g_cache.keyBindingClass);
    DeleteGlobal(env, g_cache.lwjglKeyboard);
    DeleteGlobal(env, g_cache.lwjglMouse);
    DeleteGlobal(env, g_cache.blockPosClass);
    DeleteGlobal(env, g_cache.itemFishingRodClass);
    DeleteGlobal(env, g_cache.itemSwordClass);
    DeleteGlobal(env, g_cache.itemAxeClass);
    DeleteGlobal(env, g_cache.itemPotionClass);
    DeleteGlobal(env, g_cache.itemSplashPotionClass);
    DeleteGlobal(env, g_cache.itemClass);
    DeleteGlobal(env, g_cache.blockClass);
    DeleteGlobal(env, g_cache.blockChestClass);
    DeleteGlobal(env, g_cache.blockEnderChestClass);
    DeleteGlobal(env, g_cache.enchantHelperClass);
    DeleteGlobal(env, g_cache.potionClass);
    DeleteGlobal(env, g_cache.itemBlockClass);
    DeleteGlobal(env, g_cache.axisAlignedBBClass);
    DeleteGlobal(env, g_cache.entityLivingBaseClass);
    DeleteGlobal(env, g_cache.crosshairLivingClass);
    DeleteGlobal(env, g_cache.crosshairPlayerClass);
    DeleteGlobalObject(env, g_cache.blindnessPotion);
    DeleteGlobalObject(env, g_cache.confusionPotion);
    g_cache = Mc189Cache();
}

} // namespace game
} // namespace lc
