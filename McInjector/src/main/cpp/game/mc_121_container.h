#pragma once
// game/mc_121_container.h
// Shared modern Items / ItemStack JNI mapping cache. AutoTotem and Refill
// resolve the same Items class and ItemStack.getItem() method, so the cache
// lives in one translation unit instead of being resolved twice.

#include <jni.h>

extern jclass g_itemsClass_121;
extern jmethodID g_itemStackGetItem_121;

namespace lc {
namespace game {

bool EnsureItemsClass121(JNIEnv* env, jobject gameClassLoader);
bool EnsureItemStackGetItem121(JNIEnv* env, jobject gameClassLoader);
void ResetContainerItemCaches121(JNIEnv* env);

} // namespace game
} // namespace lc
