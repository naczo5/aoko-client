// game/mc_121_container.cpp
// Shared modern container/item mapping helpers used by AutoTotem and Refill.

#include "mc_121_container.h"

#include "../jni_core/lookup.h"
#include "mc_121_runtime.h"

jclass g_itemsClass_121 = nullptr;
jmethodID g_itemStackGetItem_121 = nullptr;

namespace lc {
namespace game {

bool EnsureItemsClass121(JNIEnv* env, jobject gameClassLoader) {
    if (g_itemsClass_121) return true;
    if (!env) return false;
    const char* itemsNames[] = {
        "net.minecraft.class_1802",
        "net.minecraft.world.item.Items",
        "net.minecraft.item.Items",
        nullptr
    };
    for (int i = 0; itemsNames[i] && !g_itemsClass_121; i++) {
        jclass cls = LoadClassWithLoader(env, gameClassLoader, itemsNames[i]);
        if (env->ExceptionCheck()) { env->ExceptionClear(); cls = nullptr; }
        if (!cls) continue;
        g_itemsClass_121 = static_cast<jclass>(env->NewGlobalRef(cls));
        if (env->ExceptionCheck()) { env->ExceptionClear(); g_itemsClass_121 = nullptr; }
        env->DeleteLocalRef(cls);
    }
    return g_itemsClass_121 != nullptr;
}

bool EnsureItemStackGetItem121(JNIEnv* env, jobject gameClassLoader) {
    if (g_itemStackGetItem_121) return true;
    if (!env) return false;
    const char* stackNames[] = {
        "net.minecraft.class_1799",
        "net.minecraft.world.item.ItemStack",
        "net.minecraft.item.ItemStack",
        nullptr
    };
    jclass stackCls = nullptr;
    for (int i = 0; stackNames[i] && !stackCls; i++) {
        stackCls = LoadClassWithLoader(env, gameClassLoader, stackNames[i]);
        if (env->ExceptionCheck()) { env->ExceptionClear(); stackCls = nullptr; }
    }
    if (!stackCls) return false;
    lc::EnsureMethodIDAnySig(env, stackCls, &g_itemStackGetItem_121,
        {"getItem", "method_7909", "m_41720_"},
        {"()Lnet/minecraft/class_1792;",
         "()Lnet/minecraft/world/item/Item;",
         "()Lnet/minecraft/item/Item;"});
    env->DeleteLocalRef(stackCls);
    return g_itemStackGetItem_121 != nullptr;
}

void ResetContainerItemCaches121(JNIEnv* env) {
    DeleteGlobalRefSafe(env, g_itemsClass_121);
    g_itemStackGetItem_121 = nullptr;
}

} // namespace game
} // namespace lc
