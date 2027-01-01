#pragma once
// game/mc_121_runtime.h
// Shared modern bridge state that stays owned by bridge_261.cpp but is read by
// the modern-only module translation units: JNI mappings, the state locks,
// resource ownership, and the cross-module arbitration/lifecycle entrypoints.
// Keeping these declarations in one header lets the modules be real TUs
// without a service table or a second copy of the bridge globals.

#include <jni.h>
#include <windows.h>

#include <string>

#include "../exclusive_resource_arbiter.h"
#include "../modules/auto_tool.h"
#include "../modules/block_in.h"
#include "../modules/clutch.h"
#include "../modules/sprint_wtap.h"
#include "../win_sync.h"

struct KillAuraRenderSnapshot121 {
    bool hasTarget;
    double x, y, z;
    bool hasAimPoint;
    bool blocking;
    double aimX, aimY, aimZ;
    float health;
    int phase;
    KillAuraRenderSnapshot121() : hasTarget(false), x(0), y(0), z(0),
        hasAimPoint(false), blocking(false), aimX(0), aimY(0), aimZ(0), health(0),
        phase(0) {}
};

// Shared bridge JNI state and lifecycle mappings.
extern jobject g_mcInstance;
extern jobject g_gameClassLoader;
extern jfieldID g_worldField_121;
extern jfieldID g_playerField_121;
extern jclass g_playerEntityClass_121;
extern jmethodID g_getYaw_121;
extern jmethodID g_getPitch_121;
extern jmethodID g_getHealth_121;
extern jmethodID g_getAbsorptionAmount_121;
extern jmethodID g_getConnectionMethod_121;
extern jfieldID g_gameModeFieldCached_121;
extern jmethodID g_setScreenMethod;
extern jfieldID g_guiField;
extern jmethodID g_guiSetScreenMethod;
extern bool g_stateJniReady;
extern std::string g_jniScreenName;
extern bool g_jniGuiOpen;
extern bool g_jniInWorld;
extern bool g_jniBreakingBlock;
extern Mutex g_jniStateMtx;
extern Mutex g_jniRemapMtx;
extern HWND g_hwnd;
extern lc::ExclusiveResourceArbiter g_exclusiveArbiter;
extern lc::game::BlockInModule g_blockInModule;
extern lc::game::ClutchModule g_clutchModule;
extern lc::game::AutoToolModule g_autoToolModule;
extern lc::game::SprintWTapModule g_sprintWTapModule;
extern KillAuraRenderSnapshot121 g_killAuraRenderSnapshot_121;
extern Mutex g_killAuraRenderMutex_121;

// Bridge lifecycle / JNI helpers still shared with unmigrated KillAura and the
// overlay/state surfaces.
void Log(const std::string& msg);
jclass LoadClassWithLoader(JNIEnv* env, jobject cl, const char* name);
std::string GetClassNameFromClass(JNIEnv* env, jclass cls);
void DeleteGlobalRefSafe(JNIEnv* env, jobject& obj);
void DeleteGlobalRefSafe(JNIEnv* env, jclass& cls);
bool IsWorldTransitionActive();
jobject GetCurrentScreenObject(JNIEnv* env, jobject mcInst, bool* read = nullptr);
bool HasScreenAccess();
bool ReadAutoRodPlayerTick121(JNIEnv* env, jobject player, int* tickOut);
void ObserveExclusiveResource(lc::ExclusiveResource resource, lc::ExclusiveOwner owner);

// Compatibility predicates and KillAura entrypoints used by the modern modules.
bool IsAutoRodTransactionActive121();
bool IsThrowPotTransactionActive121();
bool IsAutoHealTransactionActive121();
void EnsureSilentAuraJni(JNIEnv* env);
void EnsureKillAuraPremotion121(JNIEnv* env);
void EnsureEntityMethods(JNIEnv* env, jobject entObj);
bool KillAuraPerformAttack(JNIEnv* env, jobject selfObj, jobject targetObj,
                           bool* attackAttempted = nullptr,
                           bool allowDuringMelee = false);
bool TotemCombatBusy121();
