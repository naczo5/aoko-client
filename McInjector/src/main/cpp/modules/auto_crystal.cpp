// modules/auto_crystal.cpp
// Modern-only AutoCrystal implementation (1.21 / 26.x JNI).

#include "auto_crystal.h"

#include "../auto_crystal_core.h"
#include "../game/mc_121_combat.h"
#include "../game/mc_121_runtime.h"
#include "../jni_core/local_frame.h"
#include "../jni_core/lookup.h"
#include "../jni_core/session_helper_bridge.h"
#include "anchor_aura.h"
#include "auto_mace.h"
#include "auto_totem.h"

#include <algorithm>
#include <cmath>
#include <string>
#include <vector>

namespace lc {
namespace game {

using Config = ModernConfig;

#include "../combat_rays_121.h"
static CombatRays121 g_crystalRays121;
static void ClearCrystalRays121(JNIEnv* env) { g_crystalRays121.Clear(env); }
static CombatLook121 g_acLook121;
static CombatStatus121 g_acStatus121;

// AutoCrystal owns these JNI IDs. Reset is serialized with the fast-poll
// thread by g_jniRemapMtx; no cached JNIEnv or entity references cross ticks.
struct AutoCrystalMappings121 {
    jclass crystal = nullptr, living = nullptr, player = nullptr, entity = nullptr;
    jclass pos = nullptr, box = nullptr, vec = nullptr, hit = nullptr;
    jclass explosion = nullptr, stateClass = nullptr;
    jobject crystalItem = nullptr, obsidian = nullptr, bedrock = nullptr;
    jobject obsidianItem = nullptr;
    jobject hand = nullptr, up = nullptr;
    CombatDefenseMappings121 defense;
    jfieldID tick = nullptr, selected = nullptr, mode = nullptr;
    jmethodID x = nullptr, y = nullptr, z = nullptr, eyeY = nullptr, alive = nullptr, usingItem = nullptr;
    jmethodID health = nullptr, absorption = nullptr;
    jmethodID entities = nullptr, iterator = nullptr, hasNext = nullptr, next = nullptr;
    jmethodID inventory = nullptr, stack = nullptr, item = nullptr;
    jmethodID blockState = nullptr, block = nullptr, isAir = nullptr, otherEntities = nullptr, listEmpty = nullptr;
    jmethodID posCtor = nullptr, boxCtor = nullptr, vecCtor = nullptr, hitCtor = nullptr;
    jmethodID hitGetBlockPos = nullptr, hitGetDirection = nullptr, posEquals = nullptr;
    jmethodID attack = nullptr, useBlock = nullptr;
    MainHandSwing121 swing;
    // Exposure and slot ownership resolved here rather than borrowed from
    // AutoRod, AutoTotem or the TNT timer.
    jmethodID seenPercent = nullptr, setSelectedSlot = nullptr;
    jmethodID isReplaceable = nullptr, getSelectedSlot = nullptr, isSpectator = nullptr;
    bool loggedBreak = false, loggedPlace = false, loggedExposure = false;
    bool loggedExposureCall = false;
    bool loggedReplaceable = false, loggedObsidianItem = false;
    bool placeReady = false;
};
static AutoCrystalMappings121 g_ac121;
static Mutex g_acPreviewMutex121;
static autocrystal::PlacementPreview g_acPreview121 = {};

// Publish once per pass so the renderer never sees a half-finished scan.
// Early exits clear the previous choice except during the action delay.
struct CrystalPreviewPass121 {
    autocrystal::PlacementPreview next = {};
    bool preserve = false;

    ~CrystalPreviewPass121() {
        if (preserve) return;
        LockGuard lk(g_acPreviewMutex121);
        g_acPreview121 = next;
    }
};

static autocrystal::Transaction g_acTransaction121;
static long long g_acLastActionTick121 = -1;
static int g_acPollTick121 = -1;

// Latched action plan: once a target/cell or crystal is chosen, keep that
// choice stable across rotation, slot-swap and pending ticks. The live target
// and self safety are revalidated each tick instead of re-ranking candidates.
struct AutoCrystalPlan121 {
    enum Kind { NONE = 0, PLACE, BREAK, BREAK_CELL };
    Kind kind = NONE;
    jobject target = nullptr;    // global ref, latched target (PLACE/BREAK)
    jobject crystal = nullptr;   // global ref, latched crystal (BREAK/BREAK_CELL)
    autocrystal::BlockPosition base = { 0, 0, 0 };
    double crystalAimX = 0, crystalAimY = 0, crystalAimZ = 0;
    double blockAimX = 0, blockAimY = 0, blockAimZ = 0;
    double breakAimX = 0, breakAimY = 0, breakAimZ = 0;
    long long createdTick = -1;
    long long placedTick = -1;
    bool active() const { return kind != NONE; }
    void ResetFields()
    {
        kind = NONE;
        base = autocrystal::BlockPosition { 0, 0, 0 };
        crystalAimX = crystalAimY = crystalAimZ = 0;
        blockAimX = blockAimY = blockAimZ = 0;
        breakAimX = breakAimY = breakAimZ = 0;
        createdTick = -1;
        placedTick = -1;
    }
};
static AutoCrystalPlan121 g_acPlan121;

static void AutoCrystalClearPlan121(JNIEnv* env)
{
    if (env) {
        DeleteGlobalRefSafe(env, g_acPlan121.target);
        DeleteGlobalRefSafe(env, g_acPlan121.crystal);
    } else {
        g_acPlan121.target = nullptr;
        g_acPlan121.crystal = nullptr;
    }
    g_acPlan121.ResetFields();
}

bool AutoCrystalActedOnTick121(int tick) {
    return g_acLastActionTick121 == tick;
}

static autocrystal::BaseSequence g_acBaseSequence121;
// Only a live slot transaction holds the hotbar. The timing lives in
// Transaction::selectedTick, independent of preview expiry or worker time.
// The deadline also bounds the reservation if the worker yields mid-transaction.
static volatile LONG64 g_acPlacePendingUntilMs121 = 0;
// Reserve half the pass for placement when both scans are possible. Each
// scan can make at least one step even if a single query overruns its slice.
// Break evaluates up to 16 crystals; placement checks up to 96 non-dropped
// support cells and up to 48 visibility/exposure candidates per pass, sharing
// a soft 8 ms wall-clock budget checked between candidates and aim rays.
// Occluded and self-unsafe cells skip the target exposure query. One exposure
// call costs floor(2*size+1)+1 samples per axis (3x5x3 = 45 for a player box);
// with Players Only on, exposure pairs alone cap at 64 * 2 * 45 = 5760 samples
// before the 8 ms soft deadline. With Players Only off, large boxes can
// overshoot 8 ms within a single in-flight query.
static const int kAcBreakPairs = 16;
static const int kAcPlacePairs = 48;
static const int kAcPassBudgetMs = 8;
static ULONGLONG g_acLastPassLogMs121 = 0;
static LONGLONG AutoCrystalBudgetNowUs();
static autocrystal::ScanCursor g_acPlaces121, g_acBreaks121;
static autocrystal::BlockPosition g_acCursorTargetCell121 = { 0, 0, 0 };
static bool g_acCursorTargetValid121 = false;

struct AutoCrystalSessionStats121 {
    int rotSteps = 0, rotReanchors = 0, rotActed = 0, rotAbandons = 0;
    double rotMaxErrDeg = 0.0;
    long long lastSeq = 0;
    int planClears = 0;
    const char* lastClear = "none";
    int clientRejects = 0;
    const char* lastReject = "none";
    int claimFails = 0;
    int placesIssued = 0;
    int breaksIssued = 0;
    long long scanUs = 0;
    long long decideUs = 0;
};
static AutoCrystalSessionStats121 g_acStats121;

static void NoteAutoCrystalPlanClear121(const char* reason) {
    ++g_acStats121.planClears;
    g_acStats121.lastClear = reason ? reason : "unknown";
}

static void NoteAutoCrystalRotDiag121(const CombatLookScope121& scope) {
    if (scope.stepped) ++g_acStats121.rotSteps;
    if (scope.reanchored) ++g_acStats121.rotReanchors;
    if (scope.acted) ++g_acStats121.rotActed;
    if (scope.abandoned) ++g_acStats121.rotAbandons;
    if (scope.errorDeg > g_acStats121.rotMaxErrDeg) g_acStats121.rotMaxErrDeg = scope.errorDeg;
    if (scope.deliveredSeq > g_acStats121.lastSeq) g_acStats121.lastSeq = scope.deliveredSeq;
}

static const char* AutoCrystalRejectReasonName121(int reason) {
    switch (reason) {
    case CLIENT_ACTION_REJECT_STALE_TARGET: return "stale_target";
    case CLIENT_ACTION_REJECT_TARGET_MOVED: return "target_moved";
    case CLIENT_ACTION_REJECT_OUT_OF_REACH: return "out_of_reach";
    case CLIENT_ACTION_REJECT_STALE_LOOK: return "stale_look";
    case CLIENT_ACTION_REJECT_LOOK_UNAVAILABLE: return "look_unavailable";
    case CLIENT_ACTION_REJECT_CHARGE_STATE: return "charge_state";
    case CLIENT_ACTION_REJECT_INTERACTION_RESULT: return "interaction_result";
    default: return "other";
    }
}

static std::string AutoCrystalDefenseText121(const autocrystal::Defense& d) {
    return "(" + std::to_string(d.armor) + "," + std::to_string(static_cast<int>(d.toughness)) +
        "," + std::to_string(d.resistanceAmplifier) + "," + std::to_string(d.enchantmentProtection) + ")";
}

struct DeliveredPlaceCtx121 {
    JNIEnv* env;
    jobject world;
    jobject self;
    autocrystal::Position eyes;
    double reach;
    jobject blockPos;
    jobject face;
};

static bool DeliveredPlaceHits121(const autocrystal::Angles& look, void* raw) {
    DeliveredPlaceCtx121* ctx = static_cast<DeliveredPlaceCtx121*>(raw);
    if (!ctx || !ctx->env || !ctx->world || !ctx->self || !ctx->blockPos) return false;
    jobject hit = g_crystalRays121.Click(ctx->env, ctx->world, ctx->self, g_ac121,
        ctx->eyes, look, ctx->reach, ctx->blockPos, ctx->face);
    if (!hit) return false;
    ctx->env->DeleteLocalRef(hit);
    return true;
}

struct DeliveredBreakCtx121 {
    autocrystal::Position eyes;
    double reach;
    const double* bounds;
};

static bool DeliveredBreakHits121(const autocrystal::Angles& look, void* raw) {
    DeliveredBreakCtx121* ctx = static_cast<DeliveredBreakCtx121*>(raw);
    if (!ctx || !ctx->bounds) return false;
    return autocrystal::HitsBox(ctx->eyes, look, ctx->reach, ctx->bounds);
}

static bool FindVisiblePlaceAim121(JNIEnv* env, jobject world, jobject self,
                                   const autocrystal::Position& eyes,
                                   const autocrystal::BlockPosition& base,
                                   bool blockStep, double reach,
                                   autocrystal::Position* aimOut,
                                   LONGLONG passStartUs = 0,
                                   LONGLONG budgetUs = 0) {
    if (!g_crystalRays121.Ensure(env, world, g_ac121, g_ac121.entity)) return false;
    if (blockStep && eyes.y <= static_cast<double>(base.y)) return false;
    autocrystal::Position points[12];
    const std::size_t count = autocrystal::CollectPlaceAimPoints(eyes, base, blockStep, points, 12);
    if (count == 0) return false;
    jobject pos = env->NewObject(g_ac121.pos, g_ac121.posCtor,
        base.x, base.y - (blockStep ? 1 : 0), base.z);
    if (env->ExceptionCheck() || !pos) { env->ExceptionClear(); return false; }
    bool found = false;
    for (std::size_t i = 0; i < count; ++i) {
        if (i && passStartUs && budgetUs > 0 &&
            AutoCrystalBudgetNowUs() - passStartUs > budgetUs) {
            break;
        }
        if (g_crystalRays121.CanHitBlockFace(env, world, self, g_ac121,
                eyes, points[i], reach, pos, blockStep ? g_ac121.up : nullptr)) {
            if (aimOut) *aimOut = points[i];
            found = true;
            break;
        }
    }
    env->DeleteLocalRef(pos);
    return found;
}
static void SetAutoCrystalPlacePending121(bool pending) {
    InterlockedExchange64(&g_acPlacePendingUntilMs121,
        pending ? static_cast<LONG64>(GetTickCount64()) + 200LL : 0LL);
}

bool AutoCrystalPlacePending121() {
    const ULONGLONG until =
        static_cast<ULONGLONG>(InterlockedCompareExchange64(&g_acPlacePendingUntilMs121, 0, 0));
    if (!until) return false;
    if (GetTickCount64() >= until) {
        InterlockedCompareExchange64(&g_acPlacePendingUntilMs121, 0, static_cast<LONG64>(until));
        return false;
    }
    return true;
}

static int g_acOriginalSlot121 = -1;
static int g_acOwnedSlot121 = -1;

static bool AutoCrystalReadSelectedSlot121(JNIEnv* env, jobject inventory, int* out)
{
    if (!env || !inventory || !out) return false;
    if (!g_ac121.getSelectedSlot && !g_ac121.selected) return false;
    *out = g_ac121.getSelectedSlot
        ? env->CallIntMethod(inventory, g_ac121.getSelectedSlot)
        : env->GetIntField(inventory, g_ac121.selected);
    if (env->ExceptionCheck()) { env->ExceptionClear(); return false; }
    return *out >= 0 && *out < 9;
}

static int AutoCrystalReadTickSafe121(JNIEnv* env, jobject self, int fallback)
{
    if (!env || !self || !g_ac121.tick) return fallback;
    const int tick = env->GetIntField(self, g_ac121.tick);
    if (env->ExceptionCheck()) { env->ExceptionClear(); return fallback; }
    return tick;
}

// Observe the live hotbar slot for restore ownership. A committed select that
// returned IN_FLIGHT owns the transaction until its write is observed; the old
// live slot is not a user change. A third slot is the player's choice and drops
// restore ownership.
static bool AutoCrystalObserveOwnedSlot121(JNIEnv* env, jobject inventory, int tick,
                                           int* liveOut = nullptr)
{
    int live = -1;
    if (!AutoCrystalReadSelectedSlot121(env, inventory, &live)) return false;
    if (liveOut) *liveOut = live;
    if (g_acTransaction121.selectPending) {
        const autocrystal::PendingSelectState state =
            autocrystal::ObservePendingSelect(g_acTransaction121, live, tick,
                autocrystal::SELECT_IN_FLIGHT_MAX_TICKS,
                static_cast<unsigned long long>(GetTickCount64()));
        if (state == autocrystal::PENDING_SELECT_USER_CHANGED ||
            state == autocrystal::PENDING_SELECT_TIMED_OUT) {
            g_acOriginalSlot121 = -1;
            g_acOwnedSlot121 = -1;
            g_acTransaction121.restoreAttempts = 0;
            SetAutoCrystalPlacePending121(false);
            AutoCrystalClearPlan121(env);
        }
        return true;
    }
    if (autocrystal::OwnershipMismatchClearsRestore(
            g_acOriginalSlot121, g_acOwnedSlot121, live)) {
        g_acOriginalSlot121 = -1;
        g_acOwnedSlot121 = -1;
        g_acTransaction121.restoreAttempts = 0;
    }
    return true;
}

static bool AutoCrystalRestoreSlot121(JNIEnv* env, jobject self, jobject inventory, int tick)
{
    if (!env || !self || !inventory || g_acOriginalSlot121 < 0 || g_acOriginalSlot121 >= 9 ||
        g_acOwnedSlot121 < 0 || g_acOwnedSlot121 >= 9) return false;
    if (!g_ac121.setSelectedSlot && !g_ac121.selected) return false;
    int current = -1;
    if (!AutoCrystalReadSelectedSlot121(env, inventory, &current)) return false;
    if (g_acTransaction121.selectPending) {
        const autocrystal::PendingSelectState state =
            autocrystal::ObservePendingSelect(g_acTransaction121, current,
                tick > 0 ? tick : 0, autocrystal::SELECT_IN_FLIGHT_MAX_TICKS,
                static_cast<unsigned long long>(GetTickCount64()));
        if (state == autocrystal::PENDING_SELECT_WAIT) return false;
        if (state == autocrystal::PENDING_SELECT_USER_CHANGED ||
            state == autocrystal::PENDING_SELECT_TIMED_OUT) {
            g_acOriginalSlot121 = -1;
            g_acOwnedSlot121 = -1;
            g_acTransaction121.restoreAttempts = 0;
            return false;
        }
    }
    if (current != g_acOwnedSlot121) {
        g_acOriginalSlot121 = -1;
        g_acOwnedSlot121 = -1;
        g_acTransaction121.restoreAttempts = 0;
        return false;
    }
    if (g_acOriginalSlot121 == current) {
        g_acOriginalSlot121 = -1;
        g_acOwnedSlot121 = -1;
        g_acTransaction121.restoreAttempts = 0;
        return false;
    }
    ClientSlotAction121 request;
    request.player = self;
    request.mode = nullptr;
    request.modeField = nullptr;
    request.inventory = inventory;
    request.setSelectedSlot = g_ac121.setSelectedSlot;
    request.getSelectedSlot = g_ac121.getSelectedSlot;
    request.selectedSlotField = g_ac121.selected;
    request.usingItem = g_ac121.usingItem;
    request.expectedCurrentSlot = g_acOwnedSlot121;
    request.wantedSlot = g_acOriginalSlot121;
    request.expectedTick = tick > 0 ? tick : -1;
    request.allowWhenPaused = true;
    ClientCombatOutcome121 outcome;
    const ClientActionResult121 restoreResult =
        SubmitClientSlotAction121(env, request, &outcome);
    if (restoreResult != CLIENT_ACTION_ACCEPTED &&
        restoreResult != CLIENT_ACTION_IN_FLIGHT)
        return false;
    g_acOriginalSlot121 = -1;
    g_acOwnedSlot121 = -1;
    g_acTransaction121.restoreAttempts = 0;
    if (outcome.executedTick >= 0) {
        g_acLastActionTick121 = outcome.executedTick;
    }
    SetAutoCrystalPlacePending121(false);
    return true;
}

static bool AutoCrystalRestoreOwnedSlotFromPlayer121(JNIEnv* env, jobject self, int tick)
{
    if (!env || !self || !g_ac121.inventory || (!g_ac121.setSelectedSlot && !g_ac121.selected)) return false;
    jobject inventory = env->CallObjectMethod(self, g_ac121.inventory);
    if (env->ExceptionCheck()) { env->ExceptionClear(); inventory = nullptr; }
    if (!inventory) return false;
    const bool restored = AutoCrystalRestoreSlot121(env, self, inventory, tick);
    env->DeleteLocalRef(inventory);
    return restored;
}

static void ClearCrystalRays121(JNIEnv* env);
void ResetAutoCrystalCaches(JNIEnv* env) {
    if (env && g_mcInstance && g_playerField_121 &&
        (g_acTransaction121.selectPending ||
         (g_acOriginalSlot121 >= 0 && g_acOwnedSlot121 >= 0))) {
        jobject self = env->GetObjectField(g_mcInstance, g_playerField_121);
        if (env->ExceptionCheck()) { env->ExceptionClear(); self = nullptr; }
        if (self) {
            if (g_ac121.inventory && (g_ac121.getSelectedSlot || g_ac121.selected)) {
                jobject inventory = env->CallObjectMethod(self, g_ac121.inventory);
                if (env->ExceptionCheck()) { env->ExceptionClear(); inventory = nullptr; }
                if (inventory) {
                    AutoCrystalObserveOwnedSlot121(env, inventory,
                        AutoCrystalReadTickSafe121(env, self, 0));
                    env->DeleteLocalRef(inventory);
                }
            }
            AutoCrystalRestoreOwnedSlotFromPlayer121(env, self, 0);
            env->DeleteLocalRef(self);
        }
    }
    g_acOriginalSlot121 = -1;
    g_acOwnedSlot121 = -1;
    AutoCrystalClearPlan121(env);
    { LockGuard lk(g_acPreviewMutex121); g_acPreview121 = {}; }
    if (!env) return;
    ClearCrystalRays121(env);
    DeleteGlobalRefSafe(env, g_ac121.crystal);
    DeleteGlobalRefSafe(env, g_ac121.entity);
    DeleteGlobalRefSafe(env, g_ac121.living);
    DeleteGlobalRefSafe(env, g_ac121.player);
    DeleteGlobalRefSafe(env, g_ac121.pos);
    DeleteGlobalRefSafe(env, g_ac121.box);
    DeleteGlobalRefSafe(env, g_ac121.vec);
    DeleteGlobalRefSafe(env, g_ac121.hit);
    DeleteGlobalRefSafe(env, g_ac121.crystalItem);
    DeleteGlobalRefSafe(env, g_ac121.obsidianItem);
    DeleteGlobalRefSafe(env, g_ac121.obsidian);
    DeleteGlobalRefSafe(env, g_ac121.bedrock);
    DeleteGlobalRefSafe(env, g_ac121.hand);
    DeleteGlobalRefSafe(env, g_ac121.up);
    DeleteGlobalRefSafe(env, g_ac121.explosion);
    DeleteGlobalRefSafe(env, g_ac121.stateClass);
    ResetCombatDefenseMappings121(env, g_ac121.defense);
    g_acPollTick121 = -1;
    g_ac121 = AutoCrystalMappings121();
    g_acTransaction121.Reset();
    g_acLastActionTick121 = -1;
    SetAutoCrystalPlacePending121(false);
    g_acLook121.Reset(env);
    g_acBaseSequence121.Clear();
    g_acPlaces121.Reset();
    g_acBreaks121.Reset();
    g_acCursorTargetValid121 = false;
    g_acCursorTargetCell121 = autocrystal::BlockPosition{ 0, 0, 0 };
    g_acStats121 = AutoCrystalSessionStats121();
    ResetCombatLookArming121();   // a new world may resolve the look fields again
}

static bool EnsureAutoCrystalCommon121(JNIEnv* env, jobject self, jobject world, jobject mode) {
    AutoCrystalClass121(env, &g_ac121.crystal, "net.minecraft.class_1511", "net.minecraft.world.entity.boss.enderdragon.EndCrystal");
    AutoCrystalClass121(env, &g_ac121.living, "net.minecraft.class_1309", "net.minecraft.world.entity.LivingEntity");
    AutoCrystalClass121(env, &g_ac121.player, "net.minecraft.class_1657", "net.minecraft.world.entity.player.Player");
    jclass playerClass = env->GetObjectClass(self);
    if (env->ExceptionCheck()) { env->ExceptionClear(); return false; }
    jclass worldClass = env->GetObjectClass(world);
    if (env->ExceptionCheck()) { env->ExceptionClear(); return false; }
    jclass modeClass = env->GetObjectClass(mode);
    if (env->ExceptionCheck()) { env->ExceptionClear(); return false; }
    if (!playerClass || !worldClass || !modeClass || !g_ac121.living) return false;
    // Remote players and crystals are not LocalPlayer instances. Resolve
    // shared virtual methods on their declaring base classes.
    AutoCrystalClass121(env, &g_ac121.entity, "net.minecraft.class_1297", "net.minecraft.world.entity.Entity");
    if (!g_ac121.entity) return false;
    lc::EnsureFieldID(env, playerClass, &g_ac121.tick, {"field_6012", "tickCount"}, "I");
    lc::EnsureMethodID(env, g_ac121.entity, &g_ac121.x, {"method_23317", "getX"}, "()D");
    lc::EnsureMethodID(env, g_ac121.entity, &g_ac121.y, {"method_23318", "getY"}, "()D");
    lc::EnsureMethodID(env, g_ac121.entity, &g_ac121.z, {"method_23321", "getZ"}, "()D");
    lc::EnsureMethodID(env, playerClass, &g_ac121.eyeY, {"method_23320", "getEyeY"}, "()D");
    lc::EnsureMethodID(env, g_ac121.entity, &g_ac121.alive, {"method_5805", "isAlive"}, "()Z");
    lc::EnsureMethodID(env, playerClass, &g_ac121.usingItem, {"method_6115", "isUsingItem"}, "()Z");
    lc::EnsureMethodID(env, g_ac121.living, &g_ac121.health, {"method_6032", "getHealth"}, "()F");
    lc::EnsureMethodID(env, g_ac121.living, &g_ac121.absorption, {"method_6067", "getAbsorptionAmount"}, "()F");
    lc::EnsureMethodIDAnySig(env, g_ac121.player, &g_ac121.isSpectator,
        {"method_7325", "isSpectator"}, {"()Z"});
    ResolveMainHandSwing121(env, playerClass, g_ac121.swing);
    if (!g_ac121.hand) {
        const char* handNames[] = {"net.minecraft.class_1268", "net.minecraft.world.InteractionHand", nullptr};
        jclass hand = LoadAutoCrystalClass121(env, handNames);
        AutoCrystalConstant121(env, &g_ac121.hand, hand, "field_5808", "MAIN_HAND", "Lnet/minecraft/class_1268;", "Lnet/minecraft/world/InteractionHand;");
    }
    lc::EnsureMethodID(env, worldClass, &g_ac121.entities,
        {"method_18112", "entitiesForRendering", "getEntities"}, "()Ljava/lang/Iterable;");
    lc::EnsureMethodIDAnySig(env, modeClass, &g_ac121.attack,
        {"method_2918", "attack"}, {"(Lnet/minecraft/class_1657;Lnet/minecraft/class_1297;)V", "(Lnet/minecraft/world/entity/player/Player;Lnet/minecraft/world/entity/Entity;)V"});
    jclass iterable = env->FindClass("java/lang/Iterable");
    if (env->ExceptionCheck()) { env->ExceptionClear(); iterable = nullptr; }
    jclass iterator = env->FindClass("java/util/Iterator");
    if (env->ExceptionCheck()) { env->ExceptionClear(); iterator = nullptr; }
    if (iterable) lc::EnsureMethodID(env, iterable, &g_ac121.iterator, {"iterator"}, "()Ljava/util/Iterator;");
    if (iterator) {
        lc::EnsureMethodID(env, iterator, &g_ac121.hasNext, {"hasNext"}, "()Z");
        lc::EnsureMethodID(env, iterator, &g_ac121.next, {"next"}, "()Ljava/lang/Object;");
    }
    AutoCrystalClass121(env, &g_ac121.vec, "net.minecraft.class_243", "net.minecraft.world.phys.Vec3");
    if (g_ac121.vec && !g_ac121.vecCtor) {
        lc::EnsureMethodID(env, g_ac121.vec, &g_ac121.vecCtor, {"<init>"}, "(DDD)V");
    }
    // Reach-box crystal/entity query used by the break scan independently of
    // the placement mappings. Optional here; CollectCrystals has an entities
    // iterator fallback when the bounding-box query is unavailable.
    AutoCrystalClass121(env, &g_ac121.box, "net.minecraft.class_238", "net.minecraft.world.phys.AABB");
    if (g_ac121.box && !g_ac121.boxCtor) {
        lc::EnsureMethodID(env, g_ac121.box, &g_ac121.boxCtor, {"<init>"}, "(DDDDDD)V");
    }
    lc::EnsureMethodIDAnySig(env, worldClass, &g_ac121.otherEntities, {"method_8335", "getEntities"},
        {"(Lnet/minecraft/class_1297;Lnet/minecraft/class_238;)Ljava/util/List;", "(Lnet/minecraft/world/entity/Entity;Lnet/minecraft/world/phys/AABB;)Ljava/util/List;"});
    return g_ac121.crystal && g_ac121.living && g_ac121.player && g_ac121.tick &&
        g_ac121.x && g_ac121.y && g_ac121.z && g_ac121.eyeY && g_ac121.alive && g_ac121.usingItem &&
        g_ac121.health && g_ac121.absorption && g_ac121.entities && g_ac121.iterator &&
        g_ac121.hasNext && g_ac121.next && g_ac121.vec && g_ac121.vecCtor;
}

// The game's own seen-percent for one entity at one point: it steps the entity's
// box with spacing 1/(2*size+1) per axis (3x5x3 = 45 samples for a player box,
// more for a larger entity), raycasts each sample and returns hits/samples.
// It returns exposure in 0..1, NOT damage; the impact formula is
// ExplosionBehavior.calculateDamage and lives in auto_crystal_core.h. Names: 1.21
// intermediary class_9892 method_61731, 26.x mojmap ServerExplosion.getSeenPercent.
// The bridge never reimplements the raycast; when the call is missing the module
// skips instead of guessing.
static bool EnsureAutoCrystalExposure121(JNIEnv* env)
{
    return EnsureCombatExposure121(env, &g_ac121.explosion, &g_ac121.seenPercent);
}

static bool EnsureAutoCrystalPlace121(JNIEnv* env, jobject self, jobject world, jobject mode) {
    if (g_ac121.placeReady) return true;
    AutoCrystalClass121(env, &g_ac121.pos, "net.minecraft.class_2338", "net.minecraft.core.BlockPos");
    AutoCrystalClass121(env, &g_ac121.box, "net.minecraft.class_238", "net.minecraft.world.phys.AABB");
    AutoCrystalClass121(env, &g_ac121.vec, "net.minecraft.class_243", "net.minecraft.world.phys.Vec3");
    AutoCrystalClass121(env, &g_ac121.hit, "net.minecraft.class_3965", "net.minecraft.world.phys.BlockHitResult");
    const char* itemNames[] = {"net.minecraft.class_1802", "net.minecraft.world.item.Items", nullptr};
    const char* blockNames[] = {"net.minecraft.class_2246", "net.minecraft.world.level.block.Blocks", nullptr};
    const char* dirNames[] = {"net.minecraft.class_2350", "net.minecraft.core.Direction", nullptr};
    const char* stackNames[] = {"net.minecraft.class_1799", "net.minecraft.world.item.ItemStack", nullptr};
    const char* stateNames[] = {"net.minecraft.class_2680", "net.minecraft.world.level.block.state.BlockState", nullptr};
    jclass items = LoadAutoCrystalClass121(env, itemNames);
    jclass blocks = LoadAutoCrystalClass121(env, blockNames);
    jclass dir = LoadAutoCrystalClass121(env, dirNames);
    jclass stack = LoadAutoCrystalClass121(env, stackNames);
    jclass state = LoadAutoCrystalClass121(env, stateNames);
    AutoCrystalConstant121(env, &g_ac121.crystalItem, items, "field_8301", "END_CRYSTAL", "Lnet/minecraft/class_1792;", "Lnet/minecraft/world/item/Item;");
    // Items.OBSIDIAN: intermediary field_8281, 26.x mojmap OBSIDIAN. Owned here,
    // not borrowed from a block-placing module's cache.
    AutoCrystalConstant121(env, &g_ac121.obsidianItem, items, "field_8281", "OBSIDIAN", "Lnet/minecraft/class_1792;", "Lnet/minecraft/world/item/Item;");
    AutoCrystalConstant121(env, &g_ac121.obsidian, blocks, "field_10540", "OBSIDIAN", "Lnet/minecraft/class_2248;", "Lnet/minecraft/world/level/block/Block;");
    AutoCrystalConstant121(env, &g_ac121.bedrock, blocks, "field_9987", "BEDROCK", "Lnet/minecraft/class_2248;", "Lnet/minecraft/world/level/block/Block;");
    AutoCrystalConstant121(env, &g_ac121.up, dir, "field_11036", "UP", "Lnet/minecraft/class_2350;", "Lnet/minecraft/core/Direction;");
    if (g_ac121.pos) {
        lc::EnsureMethodID(env, g_ac121.pos, &g_ac121.posCtor, {"<init>"}, "(III)V");
        lc::EnsureMethodID(env, g_ac121.pos, &g_ac121.posEquals, {"equals"}, "(Ljava/lang/Object;)Z");
    }
    if (g_ac121.box) lc::EnsureMethodID(env, g_ac121.box, &g_ac121.boxCtor, {"<init>"}, "(DDDDDD)V");
    if (g_ac121.vec) lc::EnsureMethodID(env, g_ac121.vec, &g_ac121.vecCtor, {"<init>"}, "(DDD)V");
    if (g_ac121.hit) {
        lc::EnsureMethodIDAnySig(env, g_ac121.hit, &g_ac121.hitCtor, {"<init>"},
            {"(Lnet/minecraft/class_243;Lnet/minecraft/class_2350;Lnet/minecraft/class_2338;Z)V", "(Lnet/minecraft/world/phys/Vec3;Lnet/minecraft/core/Direction;Lnet/minecraft/core/BlockPos;Z)V"});
        lc::EnsureMethodIDAnySig(env, g_ac121.hit, &g_ac121.hitGetBlockPos,
            {"method_17777", "getBlockPos"},
            {"()Lnet/minecraft/class_2338;", "()Lnet/minecraft/core/BlockPos;"});
        lc::EnsureMethodIDAnySig(env, g_ac121.hit, &g_ac121.hitGetDirection,
            {"method_17780", "getDirection"},
            {"()Lnet/minecraft/class_2350;", "()Lnet/minecraft/core/Direction;"});
    }
    jclass selfCls = env->GetObjectClass(self);
    if (env->ExceptionCheck()) { env->ExceptionClear(); return false; }
    jclass worldCls = env->GetObjectClass(world);
    if (env->ExceptionCheck()) { env->ExceptionClear(); return false; }
    jclass modeCls = env->GetObjectClass(mode);
    if (env->ExceptionCheck()) { env->ExceptionClear(); return false; }
    if (!selfCls || !worldCls || !modeCls) return false;
    lc::EnsureMethodIDAnySig(env, selfCls, &g_ac121.inventory, {"method_31548", "getInventory"},
        {"()Lnet/minecraft/class_1661;", "()Lnet/minecraft/world/entity/player/Inventory;"});
    jobject inv = g_ac121.inventory ? env->CallObjectMethod(self, g_ac121.inventory) : nullptr;
    if (env->ExceptionCheck()) { env->ExceptionClear(); inv = nullptr; }
    if (inv) {
        jclass invCls = env->GetObjectClass(inv);
        if (env->ExceptionCheck()) { env->ExceptionClear(); invCls = nullptr; }
        if (invCls) {
            lc::EnsureMethodID(env, invCls, &g_ac121.getSelectedSlot,
                {"method_67532", "getSelectedSlot"}, "()I");
            lc::EnsureFieldID(env, invCls, &g_ac121.selected, {"field_7545", "selectedSlot", "selected"}, "I");
            lc::EnsureMethodIDAnySig(env, invCls, &g_ac121.stack, {"method_5438", "getItem"},
                {"(I)Lnet/minecraft/class_1799;", "(I)Lnet/minecraft/world/item/ItemStack;"});
            // Prefer the setter when available. Early 1.21 exposes only the field.
            lc::EnsureMethodID(env, invCls, &g_ac121.setSelectedSlot,
                {"method_61496", "setSelectedSlot"}, "(I)V");
        }
    }
    if (stack) lc::EnsureMethodIDAnySig(env, stack, &g_ac121.item, {"method_7909", "getItem"},
        {"()Lnet/minecraft/class_1792;", "()Lnet/minecraft/world/item/Item;"});
    lc::EnsureMethodIDAnySig(env, worldCls, &g_ac121.blockState, {"method_8320", "getBlockState"},
        {"(Lnet/minecraft/class_2338;)Lnet/minecraft/class_2680;", "(Lnet/minecraft/core/BlockPos;)Lnet/minecraft/world/level/block/state/BlockState;"});
    if (state && !g_ac121.stateClass) {
        g_ac121.stateClass = static_cast<jclass>(env->NewGlobalRef(state));
        if (env->ExceptionCheck()) { env->ExceptionClear(); g_ac121.stateClass = nullptr; }
    }
    if (state) {
        lc::EnsureMethodIDAnySig(env, state, &g_ac121.block, {"method_26204", "getBlock"},
            {"()Lnet/minecraft/class_2248;", "()Lnet/minecraft/world/level/block/Block;"});
        lc::EnsureMethodID(env, state, &g_ac121.isAir, {"method_26215", "isAir"}, "()Z");
    }
    lc::EnsureMethodIDAnySig(env, worldCls, &g_ac121.otherEntities, {"method_8335", "getEntities"},
        {"(Lnet/minecraft/class_1297;Lnet/minecraft/class_238;)Ljava/util/List;", "(Lnet/minecraft/world/entity/Entity;Lnet/minecraft/world/phys/AABB;)Ljava/util/List;"});
    jclass list = env->FindClass("java/util/List");
    if (env->ExceptionCheck()) { env->ExceptionClear(); list = nullptr; }
    if (list) lc::EnsureMethodID(env, list, &g_ac121.listEmpty, {"isEmpty"}, "()Z");
    lc::EnsureMethodIDAnySig(env, modeCls, &g_ac121.useBlock, {"method_2896", "useItemOn"},
        {"(Lnet/minecraft/class_746;Lnet/minecraft/class_1268;Lnet/minecraft/class_3965;)Lnet/minecraft/class_1269;", "(Lnet/minecraft/client/player/LocalPlayer;Lnet/minecraft/world/InteractionHand;Lnet/minecraft/world/phys/BlockHitResult;)Lnet/minecraft/world/InteractionResult;"});
    g_ac121.placeReady = g_ac121.swing.Ready(false) && g_ac121.pos && g_ac121.box && g_ac121.vec && g_ac121.hit && g_ac121.crystalItem &&
        g_ac121.obsidian && g_ac121.bedrock && g_ac121.hand && g_ac121.up && g_ac121.inventory &&
        (g_ac121.getSelectedSlot || g_ac121.selected) && (g_ac121.setSelectedSlot || g_ac121.selected) &&
        g_ac121.stack && g_ac121.item && g_ac121.blockState && g_ac121.block &&
        g_ac121.isAir && g_ac121.otherEntities && g_ac121.listEmpty && g_ac121.posCtor &&
        g_ac121.boxCtor && g_ac121.vecCtor && g_ac121.hitCtor && g_ac121.useBlock &&
        g_ac121.hitGetBlockPos && g_ac121.hitGetDirection && g_ac121.posEquals;
    return g_ac121.placeReady;
}

static bool AutoCrystalPosition121(JNIEnv* env, jobject entity, autocrystal::Position* out) {
    out->x = env->CallDoubleMethod(entity, g_ac121.x);
    if (env->ExceptionCheck()) { env->ExceptionClear(); return false; }
    out->y = env->CallDoubleMethod(entity, g_ac121.y);
    if (env->ExceptionCheck()) { env->ExceptionClear(); return false; }
    out->z = env->CallDoubleMethod(entity, g_ac121.z);
    if (env->ExceptionCheck()) { env->ExceptionClear(); return false; }
    return std::isfinite(out->x) && std::isfinite(out->y) && std::isfinite(out->z);
}

static bool AutoCrystalHealth121(JNIEnv* env, jobject entity, double* out) {
    const float hp = env->CallFloatMethod(entity, g_ac121.health);
    if (env->ExceptionCheck()) { env->ExceptionClear(); return false; }
    const float extra = env->CallFloatMethod(entity, g_ac121.absorption);
    if (env->ExceptionCheck()) { env->ExceptionClear(); return false; }
    *out = static_cast<double>(hp) + extra;
    return std::isfinite(*out) && *out > 0.0;
}

static jobject AutoCrystalVolume121(JNIEnv* env, int x, int crystalY, int z)
{
    // EndCrystalItem.useOnBlock: new Box(x, y+1, z, x+1, y+3, z+1) from the base,
    // which is this cell's own box, and getOtherEntities must find nothing.
    return env->NewObject(g_ac121.box, g_ac121.boxCtor,
        static_cast<double>(x), static_cast<double>(crystalY), static_cast<double>(z),
        static_cast<double>(x + 1), static_cast<double>(crystalY + 2), static_cast<double>(z + 1));
}

// Vanilla's crystal-cell query, split out so both support kinds ask the same
// question: is the crystal cell air and is its box free of entities?
// 1 = free, 0 = not, -1 = a JNI call failed.
static int AutoCrystalCrystalCellFree121(JNIEnv* env, jobject world, int x, int crystalY, int z)
{
    LocalFrame frame(env, 16);
    if (!frame.ok()) return -1;
    jobject cell = env->NewObject(g_ac121.pos, g_ac121.posCtor, x, crystalY, z);
    if (env->ExceptionCheck() || !cell) { env->ExceptionClear(); return -1; }
    jobject state = env->CallObjectMethod(world, g_ac121.blockState, cell);
    if (env->ExceptionCheck() || !state) { env->ExceptionClear(); return -1; }
    const jboolean air = env->CallBooleanMethod(state, g_ac121.isAir);
    if (env->ExceptionCheck()) { env->ExceptionClear(); return -1; }
    if (air != JNI_TRUE) return 0;
    jobject box = AutoCrystalVolume121(env, x, crystalY, z);
    if (env->ExceptionCheck() || !box) { env->ExceptionClear(); return -1; }
    jobject occupants = env->CallObjectMethod(world, g_ac121.otherEntities, nullptr, box);
    if (env->ExceptionCheck() || !occupants) { env->ExceptionClear(); return -1; }
    const jboolean empty = env->CallBooleanMethod(occupants, g_ac121.listEmpty);
    if (env->ExceptionCheck()) { env->ExceptionClear(); return -1; }
    return empty == JNI_TRUE ? 1 : 0;
}

// BlockState.isReplaceable (intermediary method_45474). Grass, snow layers and tall
// grass are replaceable: clicking their top face replaces them instead of placing
// the obsidian in the cell above, so such a cell can never take a support block.
static bool EnsureAutoCrystalReplaceable121(JNIEnv* env)
{
    if (g_ac121.isReplaceable) return true;
    if (!g_ac121.stateClass) return false;
    lc::EnsureMethodID(env, g_ac121.stateClass, &g_ac121.isReplaceable,
        {"method_45474", "isReplaceable"}, "()Z");
    if (!g_ac121.isReplaceable) {
        // 26.x renamed the query to BlockState.canBeReplaced().
        lc::EnsureMethodID(env, g_ac121.stateClass, &g_ac121.isReplaceable,
            {"canBeReplaced"}, "()Z");
    }
    if (!g_ac121.isReplaceable && !g_ac121.loggedReplaceable) {
        Log("AutoCrystal: the block-state replaceable query is unavailable; obsidian cells over plants or snow are not filtered. The per-cell drop still bounds retries.");
        g_ac121.loggedReplaceable = true;
    }
    return g_ac121.isReplaceable != nullptr;
}

// What a placement cell sits on. SUPPORT_NONE means the cell is not a crystal
// cell at all (wrong block under it, blocked crystal space, failed call).
static autocrystal::BaseSupport AutoCrystalSupport121(JNIEnv* env, jobject world,
                                                      int x, int baseY, int z)
{
    LocalFrame frame(env, 24);
    if (!frame.ok()) return autocrystal::SUPPORT_NONE;
    jobject pos = env->NewObject(g_ac121.pos, g_ac121.posCtor, x, baseY, z);
    if (env->ExceptionCheck() || !pos) { env->ExceptionClear(); return autocrystal::SUPPORT_NONE; }
    jobject state = env->CallObjectMethod(world, g_ac121.blockState, pos);
    if (env->ExceptionCheck() || !state) { env->ExceptionClear(); return autocrystal::SUPPORT_NONE; }
    jobject block = env->CallObjectMethod(state, g_ac121.block);
    if (env->ExceptionCheck() || !block) { env->ExceptionClear(); return autocrystal::SUPPORT_NONE; }
    const bool obsidian = env->IsSameObject(block, g_ac121.obsidian) == JNI_TRUE;
    if (env->ExceptionCheck()) { env->ExceptionClear(); return autocrystal::SUPPORT_NONE; }
    const bool bedrock = env->IsSameObject(block, g_ac121.bedrock) == JNI_TRUE;
    if (env->ExceptionCheck()) { env->ExceptionClear(); return autocrystal::SUPPORT_NONE; }
    if ((obsidian || bedrock) && AutoCrystalCrystalCellFree121(env, world, x, baseY + 1, z) == 1)
        return obsidian ? autocrystal::SUPPORT_OBSIDIAN : autocrystal::SUPPORT_BEDROCK;
    if (obsidian || bedrock) return autocrystal::SUPPORT_NONE;
    // Air cell: usable only with an obsidian and only when the block under it can
    // be clicked, so the support block itself always has a face to place against.
    const jboolean air = env->CallBooleanMethod(state, g_ac121.isAir);
    if (env->ExceptionCheck()) { env->ExceptionClear(); return autocrystal::SUPPORT_NONE; }
    if (air != JNI_TRUE) return autocrystal::SUPPORT_NONE;
    jobject belowPos = env->NewObject(g_ac121.pos, g_ac121.posCtor, x, baseY - 1, z);
    if (env->ExceptionCheck() || !belowPos) { env->ExceptionClear(); return autocrystal::SUPPORT_NONE; }
    jobject belowState = env->CallObjectMethod(world, g_ac121.blockState, belowPos);
    if (env->ExceptionCheck() || !belowState) { env->ExceptionClear(); return autocrystal::SUPPORT_NONE; }
    const jboolean belowAir = env->CallBooleanMethod(belowState, g_ac121.isAir);
    if (env->ExceptionCheck()) { env->ExceptionClear(); return autocrystal::SUPPORT_NONE; }
    if (belowAir != JNI_FALSE) return autocrystal::SUPPORT_NONE;
    // The clicked face is the top of that block, so it must be a real surface: a
    // replaceable one would be replaced instead of supporting the obsidian.
    if (EnsureAutoCrystalReplaceable121(env)) {
        const jboolean replaceable = env->CallBooleanMethod(belowState, g_ac121.isReplaceable);
        if (env->ExceptionCheck()) { env->ExceptionClear(); return autocrystal::SUPPORT_NONE; }
        if (replaceable == JNI_TRUE) return autocrystal::SUPPORT_NONE;
    }
    if (AutoCrystalCrystalCellFree121(env, world, x, baseY + 1, z) != 1) return autocrystal::SUPPORT_NONE;
    return autocrystal::SUPPORT_AIR;
}

// Exposure for one entity at one point, in 0..1, or a negative value when the
// call could not be made. Clamping keeps a mapping surprise inside the range the
// core documents.
static double AutoCrystalExposure121(JNIEnv* env, jobject entity, const autocrystal::Position& explosion)
{
    if (!entity || !g_ac121.seenPercent || !g_ac121.vec || !g_ac121.vecCtor) return -1.0;
    LocalFrame frame(env, 4);
    if (!frame.ok()) return -1.0;
    jobject point = env->NewObject(g_ac121.vec, g_ac121.vecCtor, explosion.x, explosion.y, explosion.z);
    if (env->ExceptionCheck() || !point) { env->ExceptionClear(); return -1.0; }
    const jfloat value = env->CallStaticFloatMethod(g_ac121.explosion, g_ac121.seenPercent, point, entity);
    if (env->ExceptionCheck()) { env->ExceptionClear(); return -1.0; }
    const double exposure = static_cast<double>(value);
    if (!std::isfinite(exposure)) return -1.0;
    return exposure < 0.0 ? 0.0 : (exposure > 1.0 ? 1.0 : exposure);
}

// Armour, toughness, Resistance and enchantment protection for one actor. Each
// group fails open independently: an unresolved mapping leaves that term at
// zero (no reduction), which only overstates damage.
static void AutoCrystalDefense121(JNIEnv* env, jobject entity, autocrystal::Defense* out)
{
    CombatFillDefense121(env, entity, g_ac121.living, g_ac121.defense, out, "AutoCrystal");
}

// Fills both exposures of a candidate from the game. A failed call drops this
// candidate only: the pass keeps going with the remaining cells.
static bool AutoCrystalExposurePair121(JNIEnv* env, jobject self, jobject target,
                                       autocrystal::Candidate* candidate)
{
    const double selfExposure = AutoCrystalExposure121(env, self, candidate->explosion);
    const double targetExposure = AutoCrystalExposure121(env, target, candidate->explosion);
    if (selfExposure < 0.0 || targetExposure < 0.0) {
        if (!g_ac121.loggedExposureCall) {
            Log("AutoCrystal: the game's exposure call failed; skipping the affected candidates.");
            g_ac121.loggedExposureCall = true;
        }
        return false;
    }
    candidate->exposureSelf = selfExposure;
    candidate->exposureTarget = targetExposure;
    return true;
}

static LONGLONG AutoCrystalBudgetNowUs()
{
    static LARGE_INTEGER freq = {};
    if (freq.QuadPart == 0) QueryPerformanceFrequency(&freq);
    if (freq.QuadPart <= 0) return 0;
    LARGE_INTEGER counter = {};
    QueryPerformanceCounter(&counter);
    return static_cast<LONGLONG>(
        (static_cast<double>(counter.QuadPart) * 1000000.0) / static_cast<double>(freq.QuadPart));
}

static bool AutoCrystalReadHotbar121(JNIEnv* env, jobject inventory,
                                     int* selectedOut, int* crystalSlotOut,
                                     int* obsidianSlotOut)
{
    if (selectedOut) *selectedOut = -1;
    if (crystalSlotOut) *crystalSlotOut = -1;
    if (obsidianSlotOut) *obsidianSlotOut = -1;
    if (!env || !inventory || !g_ac121.stack || !g_ac121.item) return false;
    int selected = -1;
    if (g_ac121.getSelectedSlot) {
        selected = env->CallIntMethod(inventory, g_ac121.getSelectedSlot);
    } else if (g_ac121.selected) {
        selected = env->GetIntField(inventory, g_ac121.selected);
    }
    if (env->ExceptionCheck()) { env->ExceptionClear(); return false; }
    if (selectedOut) *selectedOut = selected;
    int crystalSlot = -1, obsidianSlot = -1;
    for (int slot = 0; slot < 9; ++slot) {
        jobject stack = env->CallObjectMethod(inventory, g_ac121.stack, slot);
        if (env->ExceptionCheck()) { env->ExceptionClear(); return false; }
        if (!stack) continue;
        jobject item = env->CallObjectMethod(stack, g_ac121.item);
        if (env->ExceptionCheck()) {
            env->ExceptionClear();
            env->DeleteLocalRef(stack);
            return false;
        }
        const bool crystal = item && g_ac121.crystalItem &&
            env->IsSameObject(item, g_ac121.crystalItem) == JNI_TRUE;
        if (env->ExceptionCheck()) { env->ExceptionClear(); env->DeleteLocalRef(item); env->DeleteLocalRef(stack); return false; }
        const bool obsidian = item && g_ac121.obsidianItem &&
            env->IsSameObject(item, g_ac121.obsidianItem) == JNI_TRUE;
        if (env->ExceptionCheck()) { env->ExceptionClear(); env->DeleteLocalRef(item); env->DeleteLocalRef(stack); return false; }
        if (item) env->DeleteLocalRef(item);
        env->DeleteLocalRef(stack);
        if (crystal && (crystalSlot < 0 || slot == selected)) crystalSlot = slot;
        if (obsidian && (obsidianSlot < 0 || slot == selected)) obsidianSlot = slot;
    }
    if (crystalSlotOut) *crystalSlotOut = crystalSlot;
    if (obsidianSlotOut) *obsidianSlotOut = obsidianSlot;
    return true;
}

// Fetches world.getOtherEntities(null, box) into the caller's local frame.
static jobject AutoCrystalBoxEntityList121(JNIEnv* env, jobject world,
                                           const autocrystal::Position& center,
                                           double radius)
{
    if (!env || !world || !g_ac121.box || !g_ac121.boxCtor ||
        !g_ac121.otherEntities) return nullptr;
    const double r = radius > 0.0 ? radius : 1.0;
    jobject box = env->NewObject(g_ac121.box, g_ac121.boxCtor,
        center.x - r, center.y - r, center.z - r,
        center.x + r, center.y + r, center.z + r);
    if (env->ExceptionCheck() || !box) { env->ExceptionClear(); return nullptr; }
    jobject list = env->CallObjectMethod(world, g_ac121.otherEntities, nullptr, box);
    env->DeleteLocalRef(box);
    if (env->ExceptionCheck()) { env->ExceptionClear(); return nullptr; }
    return list;
}

// Reach-box crystal query: unlike the old 400-entity scan this asks the world
// for entities in a box around the player, so crowded worlds cannot hide a
// crystal beyond the first 400 entities or 128-crystal cap.
static bool AutoCrystalCollectCrystals121(JNIEnv* env, jobject world,
                                          const autocrystal::Position& center,
                                          double radius,
                                          std::vector<jobject>* objects,
                                          std::vector<autocrystal::Position>* positions)
{
    if (objects) objects->clear();
    if (positions) positions->clear();
    if (!env || !world || !objects || !positions) return false;
    jobject list = AutoCrystalBoxEntityList121(env, world, center, radius);
    if (!list && g_ac121.entities && !env->ExceptionCheck()) {
        // Mapping fallback: scan the world iterator when the AABB query is
        // unavailable, keeping crystals inside the requested reach box.
        jobject iterable = env->CallObjectMethod(world, g_ac121.entities);
        if (env->ExceptionCheck() || !iterable) { env->ExceptionClear(); return false; }
        jobject iterator = env->CallObjectMethod(iterable, g_ac121.iterator);
        env->DeleteLocalRef(iterable);
        if (env->ExceptionCheck() || !iterator) { env->ExceptionClear(); return false; }
        bool ok = true;
        const double radiusSq = radius * radius;
        for (int guard = 0; guard < 4096; ++guard) {
            const jboolean more = env->CallBooleanMethod(iterator, g_ac121.hasNext);
            if (env->ExceptionCheck()) { env->ExceptionClear(); ok = false; break; }
            if (more != JNI_TRUE) break;
            jobject entity = env->CallObjectMethod(iterator, g_ac121.next);
            if (env->ExceptionCheck()) { env->ExceptionClear(); ok = false; break; }
            if (!entity) continue;
            const bool crystal = env->IsInstanceOf(entity, g_ac121.crystal) == JNI_TRUE;
            if (env->ExceptionCheck()) { env->ExceptionClear(); env->DeleteLocalRef(entity); ok = false; break; }
            autocrystal::Position pos;
            if (crystal && AutoCrystalPosition121(env, entity, &pos) &&
                autocrystal::DistanceSquared(center, pos) <= radiusSq) {
                objects->push_back(entity);
                positions->push_back(pos);
            } else {
                env->DeleteLocalRef(entity);
            }
        }
        env->DeleteLocalRef(iterator);
        return ok;
    }
    if (!list) return false;
    jobject iterator = env->CallObjectMethod(list, g_ac121.iterator);
    if (env->ExceptionCheck() || !iterator) {
        if (env->ExceptionCheck()) env->ExceptionClear();
        env->DeleteLocalRef(list);
        return false;
    }
    bool ok = true;
    for (int guard = 0; guard < 768; ++guard) {
        const jboolean more = env->CallBooleanMethod(iterator, g_ac121.hasNext);
        if (env->ExceptionCheck()) { env->ExceptionClear(); ok = false; break; }
        if (more != JNI_TRUE) break;
        jobject entity = env->CallObjectMethod(iterator, g_ac121.next);
        if (env->ExceptionCheck()) { env->ExceptionClear(); ok = false; break; }
        if (!entity) continue;
        const bool crystal = env->IsInstanceOf(entity, g_ac121.crystal) == JNI_TRUE;
        if (env->ExceptionCheck()) {
            env->ExceptionClear();
            env->DeleteLocalRef(entity);
            ok = false;
            break;
        }
        autocrystal::Position pos;
        if (crystal && AutoCrystalPosition121(env, entity, &pos)) {
            objects->push_back(entity); // local ref owned by caller's frame
            positions->push_back(pos);
        } else {
            env->DeleteLocalRef(entity);
        }
    }
    env->DeleteLocalRef(iterator);
    env->DeleteLocalRef(list);
    return ok;
}

static jobject AutoCrystalFindCrystalAtCell121(JNIEnv* env, jobject world,
                                               const autocrystal::BlockPosition& base,
                                               autocrystal::Position* posOut)
{
    const autocrystal::Position cell = { base.x + 0.5, base.y + 1.0, base.z + 0.5 };
    std::vector<jobject> objects;
    std::vector<autocrystal::Position> positions;
    if (!AutoCrystalCollectCrystals121(env, world, cell, 1.75, &objects, &positions))
        return nullptr;
    jobject found = nullptr;
    autocrystal::Position foundPos = cell;
    double best = 2.25;
    for (size_t i = 0; i < objects.size(); ++i) {
        const double dx = positions[i].x - cell.x;
        const double dz = positions[i].z - cell.z;
        const double dy = positions[i].y - cell.y;
        const double d = dx * dx + dy * dy + dz * dz;
        if (autocrystal::MatchesPlacedCrystal(base, positions[i]) && d < best) {
            if (found) env->DeleteLocalRef(found);
            found = objects[i];
            foundPos = positions[i];
            best = d;
        } else {
            env->DeleteLocalRef(objects[i]);
        }
    }
    if (posOut) *posOut = foundPos;
    return found;
}

static bool AutoCrystalEntityAlive121(JNIEnv* env, jobject entity)
{
    if (!env || !entity || !g_ac121.alive) return false;
    const jboolean alive = env->CallBooleanMethod(entity, g_ac121.alive);
    if (env->ExceptionCheck()) { env->ExceptionClear(); return false; }
    return alive == JNI_TRUE;
}

// Per-pass diagnostics counters for the rate-limited pass log.
struct AutoCrystalPassCounters121 {
    int placeReach = 0, placeUpper = 0, placeOccluded = 0, placeSelf = 0, placeTarget = 0, placeAnti = 0;
    int breakReach = 0, breakSelf = 0, breakAnti = 0;
    int placeAttempts = 0, breakAttempts = 0;
    bool hasPlacePair = false, hasBreakPair = false;
    double placePairSelf = 0, placePairTarget = 0;
    double breakPairSelf = 0, breakPairTarget = 0;
    double placeLowestSelf = -1, placeHighestTarget = -1;
    double breakLowestSelf = -1, breakHighestTarget = -1;
};

void UpdateAutoCrystal121(JNIEnv* env, const Config& cfg) {
    CrystalPreviewPass121 preview;
    if (!cfg.autoCrystalEnabled) {
        // Disabled cleanup can take several passes: a committed select returns
        // IN_FLIGHT before its write lands, and a restore write can be deferred
        // by the client-thread queue. Keep the transaction/ownership alive and
        // retry until cleanup finishes, bounded so a rejected restore cannot
        // wedge the hotbar forever.
        bool cleanupPending = false;
        const bool selectPending = g_acTransaction121.selectPending;
        const bool hasOwnership =
            g_acOriginalSlot121 >= 0 && g_acOwnedSlot121 >= 0;
        if (env && g_mcInstance && g_playerField_121 &&
            (selectPending || hasOwnership)) {
            jobject self = env->GetObjectField(g_mcInstance, g_playerField_121);
            if (env->ExceptionCheck()) { env->ExceptionClear(); self = nullptr; }
            if (self) {
                const int tick = AutoCrystalReadTickSafe121(env, self, 0);
                if (g_acTransaction121.selectPending) {
                    bool observed = false;
                    if (g_ac121.inventory &&
                        (g_ac121.getSelectedSlot || g_ac121.selected)) {
                        jobject inventory = env->CallObjectMethod(self, g_ac121.inventory);
                        if (env->ExceptionCheck()) { env->ExceptionClear(); inventory = nullptr; }
                        if (inventory) {
                            observed = AutoCrystalObserveOwnedSlot121(
                                env, inventory, tick);
                            env->DeleteLocalRef(inventory);
                        }
                    }
                    if (!observed && g_acTransaction121.selectPending) {
                        if (autocrystal::NoteRestoreFailure(g_acTransaction121)) {
                            g_acOriginalSlot121 = -1;
                            g_acOwnedSlot121 = -1;
                            g_acTransaction121.Reset();
                        } else {
                            cleanupPending = true;
                        }
                    }
                }
                if (g_acTransaction121.selectPending) {
                    cleanupPending = true;
                } else {
                    AutoCrystalClearPlan121(env);
                    SetAutoCrystalPlacePending121(false);
                    if (g_acOriginalSlot121 >= 0 && g_acOwnedSlot121 >= 0) {
                        const bool restored =
                            AutoCrystalRestoreOwnedSlotFromPlayer121(env, self, tick);
                        if (!restored &&
                            g_acOriginalSlot121 >= 0 && g_acOwnedSlot121 >= 0) {
                            if (autocrystal::NoteRestoreFailure(g_acTransaction121)) {
                                g_acOriginalSlot121 = -1;
                                g_acOwnedSlot121 = -1;
                            } else {
                                cleanupPending = true;
                            }
                        }
                    }
                    if (!cleanupPending) g_acTransaction121.Reset();
                }
                env->DeleteLocalRef(self);
            } else if (g_acTransaction121.selectPending || hasOwnership) {
                if (autocrystal::NoteRestoreFailure(g_acTransaction121)) {
                    g_acOriginalSlot121 = -1;
                    g_acOwnedSlot121 = -1;
                } else {
                    cleanupPending = true;
                }
            }
        }
        g_acLook121.Reset(env);
        if (cleanupPending) return;
        g_acOriginalSlot121 = -1;
        g_acOwnedSlot121 = -1;
        g_acTransaction121.Reset();
        AutoCrystalClearPlan121(env);
        g_acLastActionTick121 = -1;
        SetAutoCrystalPlacePending121(false);
        g_acBaseSequence121.Clear();
        g_acPlaces121.Reset();
        g_acBreaks121.Reset();
        g_acCursorTargetValid121 = false;
        g_acCursorTargetCell121 = autocrystal::BlockPosition{ 0, 0, 0 };
        g_acStats121 = AutoCrystalSessionStats121();
        return;
    }
    // Every return below this line releases the look claim unless the rotation is
    // still stepping, so no paused or yielding path can leave it armed.
    CombatLookScope121 lookScope(env, g_acLook121, &g_acStatus121, "AutoCrystal");
    lookScope.status = "world transition or missing player/world mapping";
    if (!env || !g_mcInstance || !g_playerField_121 || !g_worldField_121 || IsWorldTransitionActive()) return;
    bool guiOpen = false, inWorld = false;
    { LockGuard lk(g_jniStateMtx); guiOpen = g_jniGuiOpen; inWorld = g_jniInWorld; }
    if (!inWorld || guiOpen || !g_hwnd || GetForegroundWindow() != g_hwnd) {
        lookScope.status = !inWorld ? "outside world" : guiOpen ? "screen open" : "window unfocused";
        if (!g_acTransaction121.selectPending || !inWorld) {
            g_acTransaction121.Reset();
            SetAutoCrystalPlacePending121(false);
            AutoCrystalClearPlan121(env);
        } else {
            // Keep the committed select transaction and restore ownership alive
            // through a temporary screen/focus pause until its slot is observed.
            preview.preserve = true;
        }
        return;
    }
    if (g_acTransaction121.Pending() && !g_acTransaction121.selectPending) {
        jobject player = env->GetObjectField(g_mcInstance, g_playerField_121);
        if (env->ExceptionCheck()) { env->ExceptionClear(); player = nullptr; }
        int now = -1;
        const bool valid = player && ReadAutoRodPlayerTick121(env, player, &now);
        if (player) env->DeleteLocalRef(player);
        const bool lookActive = g_acLook121.player != nullptr;
        if (autocrystal::AgeGuardResetsPending(
                g_acTransaction121, valid, now, cfg.autoCrystalDelayTicks)) {
            g_acTransaction121.Reset();
            if (!lookActive) SetAutoCrystalPlacePending121(false);
        }
    }
    if (IsAutoRodTransactionActive121() || IsThrowPotTransactionActive121() ||
        IsAutoHealTransactionActive121() ||
        IsAutoTotemTransactionActive121() || g_autoToolModule.busy() ||
        AutoMaceSmashActive121() || AnchorAuraBusy121() ||
        AnchorAuraLookActive121() || g_blockInModule.active() || g_clutchModule.active()) {
        lookScope.status = CombatConflict121();
        return;
    }
    if (!SessionHelperBridge::EnsureCombat(env, g_mcInstance)) {
        lookScope.status = "combat helper unavailable, retrying";
        return;
    }
    lookScope.status = "player, level or interaction mapping unavailable";
    LocalFrame frame(env, 1024);
    if (!frame.ok()) return;
    jobject self = env->GetObjectField(g_mcInstance, g_playerField_121);
    if (env->ExceptionCheck() || !self) { env->ExceptionClear(); return; }
    const int current = AutoCrystalReadTickSafe121(env, self, -1);
    // Observe a manual hotbar choice before any tick/delay early return. A
    // stale original slot must never be restored over that choice later, and a
    // committed select must not be cancelled while its live slot is unchanged.
    if (current >= 0 && (g_acTransaction121.selectPending ||
                         (g_acOriginalSlot121 >= 0 && g_acOwnedSlot121 >= 0)) &&
        g_ac121.inventory && (g_ac121.getSelectedSlot || g_ac121.selected)) {
        jobject earlyInv = env->CallObjectMethod(self, g_ac121.inventory);
        if (env->ExceptionCheck()) { env->ExceptionClear(); earlyInv = nullptr; }
        if (earlyInv) {
            AutoCrystalObserveOwnedSlot121(env, earlyInv, current);
            env->DeleteLocalRef(earlyInv);
        }
    }
    if (current >= 0 && current == g_acPollTick121) {
        lookScope.keep = true;
        preview.preserve = true;
        lookScope.status = nullptr;
        return;
    }
    jobject world = env->GetObjectField(g_mcInstance, g_worldField_121);
    if (env->ExceptionCheck() || !world) { env->ExceptionClear(); return; }
    jclass mcCls = env->GetObjectClass(g_mcInstance);
    if (env->ExceptionCheck() || !mcCls) { env->ExceptionClear(); return; }
    lc::EnsureFieldIDAnySig(env, mcCls, &g_ac121.mode, {"field_1761", "gameMode"},
        {"Lnet/minecraft/class_636;", "Lnet/minecraft/client/multiplayer/MultiPlayerGameMode;"});
    if (!g_ac121.mode || !HasScreenAccess()) {
        if (!g_ac121.loggedBreak) { Log("AutoCrystal: interaction manager or screen mapping unavailable; skipping break."); g_ac121.loggedBreak = true; }
        if (!g_ac121.loggedPlace) { Log("AutoCrystal: interaction manager or screen mapping unavailable; skipping place."); g_ac121.loggedPlace = true; }
        return;
    }
    jobject mode = env->GetObjectField(g_mcInstance, g_ac121.mode);
    if (env->ExceptionCheck() || !mode) { env->ExceptionClear(); return; }
    if (!EnsureAutoCrystalCommon121(env, self, world, mode)) {
        if (!g_ac121.loggedBreak) { Log("AutoCrystal: entity mappings unavailable; skipping break and place."); g_ac121.loggedBreak = true; }
        return;
    }
    const jboolean usingItem = env->CallBooleanMethod(self, g_ac121.usingItem);
    if (env->ExceptionCheck()) { env->ExceptionClear(); return; }
    if (usingItem == JNI_TRUE) { lookScope.status = "using item or blocking"; return; }
    lookScope.status = "tick, health or entity scan failed";
    if ((!g_ac121.attack || !g_ac121.swing.Ready() || !CanSwingAttack121(g_ac121.swing) ||
         !g_ac121.hand) && !g_ac121.loggedBreak) {
        Log("AutoCrystal: attack mapping unavailable; skipping break.");
        g_ac121.loggedBreak = true;
    }
    const bool canPlace = EnsureAutoCrystalPlace121(env, self, world, mode);
    if (!canPlace && !g_ac121.loggedPlace) {
        Log("AutoCrystal: placement mappings unavailable; skipping place.");
        g_ac121.loggedPlace = true;
    }
    const int tick = env->GetIntField(self, g_ac121.tick);
    if (env->ExceptionCheck()) { env->ExceptionClear(); return; }
    if (tick < 0 || tick == g_acPollTick121) {
        lookScope.keep = true;
        preview.preserve = true;
        lookScope.status = nullptr;
        return;
    }
    g_acPollTick121 = tick;
    if (AutoTotemActedOnTick121(tick) || AnchorAuraActedOnTick121(tick)) {
        lookScope.status = "inventory or anchor action this tick";
        return;
    }
    if (g_acLastActionTick121 >= 0 && tick < g_acLastActionTick121) {
        g_acTransaction121.Reset();
        AutoCrystalClearPlan121(env);
        g_acLastActionTick121 = -1;
        SetAutoCrystalPlacePending121(false);
    }
    if (tick < g_acLook121.rotation.cooldownUntilTick) {
        // Stay idle during rotation cooldown so KillAura can fight without
        // repeated claims or hotbar selections. Keep an unobserved IN_FLIGHT
        // select alive until its slot lands.
        lookScope.status = "rotation cooldown";
        lookScope.keep = false;
        if (!g_acTransaction121.selectPending) {
            g_acTransaction121.Reset();
            SetAutoCrystalPlacePending121(false);
            AutoCrystalClearPlan121(env);
        }
        return;
    }
    const int swapWait = std::max(2, cfg.autoCrystalDelayTicks);
    const bool prepareLook = cfg.autoCrystalRotate && g_acTransaction121.Pending() &&
        !g_acTransaction121.selectPending && g_acTransaction121.deferCount == 0 &&
        autocrystal::ShouldPrepareSwapLook(g_acTransaction121.selectedTick, tick, cfg.autoCrystalDelayTicks);
    if (!prepareLook && g_acLastActionTick121 >= 0 &&
        tick - g_acLastActionTick121 < std::max(1, cfg.autoCrystalDelayTicks)) {
        lookScope.status = nullptr;
        preview.preserve = true;
        return;
    }
    if (g_acTransaction121.selectPending) {
        lookScope.status = "waiting for committed hotbar selection";
        preview.preserve = true;
        return;
    }
    autocrystal::Position selfFeet;
    if (!AutoCrystalPosition121(env, self, &selfFeet)) return;
    autocrystal::Position eyes = selfFeet;
    eyes.y = env->CallDoubleMethod(self, g_ac121.eyeY);
    if (env->ExceptionCheck() || !std::isfinite(eyes.y)) { env->ExceptionClear(); return; }
    double selfHealth = 0;
    if (!AutoCrystalHealth121(env, self, &selfHealth)) return;
    autocrystal::Settings settings;
    settings.minDamage = cfg.autoCrystalMinDamage;
    settings.maxSelfDamage = cfg.autoCrystalMaxSelfDamage;
    settings.placeRange = cfg.autoCrystalPlaceRange;
    settings.breakRange = cfg.autoCrystalBreakRange;
    settings.antiSuicide = cfg.autoCrystalAntiSuicide;
    settings.facePlace = cfg.autoCrystalFacePlace;
    settings.sequential = cfg.autoCrystalSequential;
    settings.rotate = cfg.autoCrystalRotate;
    settings.maxRotationDegrees = cfg.autoCrystalMaxRotationDegrees;
    const bool haveObsidianItem = g_ac121.obsidianItem != nullptr;
    if (!haveObsidianItem && cfg.autoCrystalObsidianBase && !g_ac121.loggedObsidianItem) {
        Log("AutoCrystal: the obsidian item mapping is unavailable; obsidian bases are off for this session.");
        g_ac121.loggedObsidianItem = true;
    }
    settings.obsidianBase = cfg.autoCrystalObsidianBase && haveObsidianItem;
    autocrystal::Actor selfActor, targetActor;
    selfActor.feet = selfFeet;
    selfActor.eyes = eyes;
    selfActor.health = selfHealth;
    AutoCrystalDefense121(env, self, &selfActor.defense);
    if (!EnsureAutoCrystalExposure121(env)) {
        if (!g_ac121.loggedExposure) {
            Log("AutoCrystal: exposure mapping unavailable; skipping break and place.");
            g_ac121.loggedExposure = true;
        }
        return;
    }
    jobject inventory = nullptr;
    int selected = -1, crystalSlot = -1, obsidianSlot = -1;
    if (g_ac121.inventory) {
        inventory = env->CallObjectMethod(self, g_ac121.inventory);
        if (env->ExceptionCheck()) { env->ExceptionClear(); inventory = nullptr; }
        if (inventory) {
            if (!AutoCrystalReadHotbar121(env, inventory, &selected, &crystalSlot, &obsidianSlot)) {
                selected = crystalSlot = obsidianSlot = -1;
            }
        }
    }
    const bool canBreak = g_ac121.attack && g_ac121.swing.Ready() &&
        CanSwingAttack121(g_ac121.swing) && g_ac121.hand;
    const bool hotbarOk = inventory && selected >= 0 && selected < 9;
    const double breakRadius = std::max(2.0, static_cast<double>(settings.breakRange) + 1.5);
    AutoCrystalPassCounters121 counters;
    jobject targetObj = nullptr; // global when from a plan, local during scan
    bool freshlyLatchedPlace = false;
    bool freshlyLatchedBlockStep = false;
    autocrystal::Position targetFeet = { 0.0, 0.0, 0.0 };
    double targetHealth = 0.0;

    if (!g_acPlan121.active()) {
        // Target selection from a reach-sized world query (not a 400-entity
        // iterator cap, so a crowded world cannot hide the nearest player).
        jobject list = AutoCrystalBoxEntityList121(env, world, selfFeet, 18.0);
        if (env->ExceptionCheck()) { env->ExceptionClear(); return; }
        if (!list && g_ac121.entities) {
            list = env->CallObjectMethod(world, g_ac121.entities);
            if (env->ExceptionCheck()) { env->ExceptionClear(); return; }
        }
        if (!list) return;
        jobject iterator = env->CallObjectMethod(list, g_ac121.iterator);
        if (env->ExceptionCheck() || !iterator) {
            if (env->ExceptionCheck()) env->ExceptionClear();
            return;
        }
        jobject target = nullptr;
        autocrystal::Position bestTargetFeet = { 0.0, 0.0, 0.0 };
        double bestTargetDistance = 324.0;
        bool scanFailed = false;
        for (int guard = 0; guard < 1024; ++guard) {
            const jboolean more = env->CallBooleanMethod(iterator, g_ac121.hasNext);
            if (env->ExceptionCheck()) { env->ExceptionClear(); scanFailed = true; break; }
            if (more != JNI_TRUE) break;
            jobject entity = env->CallObjectMethod(iterator, g_ac121.next);
            if (env->ExceptionCheck()) { env->ExceptionClear(); scanFailed = true; break; }
            if (!entity) continue;
            const bool living = env->IsInstanceOf(entity, g_ac121.living) == JNI_TRUE;
            if (env->ExceptionCheck()) { env->ExceptionClear(); env->DeleteLocalRef(entity); scanFailed = true; break; }
            const bool same = env->IsSameObject(entity, self) == JNI_TRUE;
            if (env->ExceptionCheck()) { env->ExceptionClear(); env->DeleteLocalRef(entity); scanFailed = true; break; }
            bool allowed = living && !same;
            if (allowed && cfg.autoCrystalPlayersOnly) {
                allowed = env->IsInstanceOf(entity, g_ac121.player) == JNI_TRUE;
                if (env->ExceptionCheck()) { env->ExceptionClear(); env->DeleteLocalRef(entity); scanFailed = true; break; }
            }
            if (allowed && g_ac121.isSpectator &&
                env->IsInstanceOf(entity, g_ac121.player) == JNI_TRUE) {
                const jboolean spectator = env->CallBooleanMethod(entity, g_ac121.isSpectator);
                if (env->ExceptionCheck()) { env->ExceptionClear(); env->DeleteLocalRef(entity); scanFailed = true; break; }
                if (spectator == JNI_TRUE) allowed = false;
            }
            if (allowed) {
                const jboolean alive = env->CallBooleanMethod(entity, g_ac121.alive);
                if (env->ExceptionCheck()) { env->ExceptionClear(); env->DeleteLocalRef(entity); scanFailed = true; break; }
                autocrystal::Position pos;
                if (alive == JNI_TRUE && AutoCrystalPosition121(env, entity, &pos)) {
                    const double distance = autocrystal::DistanceSquared(selfFeet, pos);
                    if (distance < bestTargetDistance) {
                        if (target) env->DeleteLocalRef(target);
                        target = entity;
                        bestTargetFeet = pos;
                        bestTargetDistance = distance;
                        continue; // keep entity local ref as target
                    }
                }
            }
            env->DeleteLocalRef(entity);
        }
        env->DeleteLocalRef(iterator);
        env->DeleteLocalRef(list);
        if (scanFailed) return;
        if (!target) {
            lookScope.status = "no eligible target within 18 blocks";
            g_acTransaction121.Reset();
            SetAutoCrystalPlacePending121(false);
            if (autocrystal::ShouldRestoreOwnedSlot(g_acOriginalSlot121, g_acOwnedSlot121,
                    false, g_acLook121.player != nullptr, false, tick, g_acLastActionTick121,
                    cfg.autoCrystalDelayTicks))
                AutoCrystalRestoreOwnedSlotFromPlayer121(env, self, tick);
            return;
        }
        targetObj = target;
        targetFeet = bestTargetFeet;
        lookScope.status = "target health or exposure unavailable";
        if (!AutoCrystalHealth121(env, target, &targetHealth)) return;
        targetActor.feet = targetFeet;
        targetActor.eyes = targetFeet;
        targetActor.health = targetHealth;
        AutoCrystalDefense121(env, target, &targetActor.defense);
        const autocrystal::BlockPosition targetCell = {
            static_cast<int>(std::floor(targetFeet.x)),
            static_cast<int>(std::floor(targetFeet.y)),
            static_cast<int>(std::floor(targetFeet.z))
        };
        if (!g_acCursorTargetValid121 ||
            std::abs(targetCell.x - g_acCursorTargetCell121.x) > 1 ||
            std::abs(targetCell.y - g_acCursorTargetCell121.y) > 1 ||
            std::abs(targetCell.z - g_acCursorTargetCell121.z) > 1) {
            g_acPlaces121.Reset();
            g_acCursorTargetCell121 = targetCell;
            g_acCursorTargetValid121 = true;
        }

        std::vector<jobject> crystalObjects;
        std::vector<autocrystal::Position> crystalPositions;
        if (canBreak) {
            AutoCrystalCollectCrystals121(env, world, eyes, breakRadius,
                &crystalObjects, &crystalPositions);
        }
        const ULONGLONG passStart = GetTickCount64();
        const LONGLONG passStartUs = AutoCrystalBudgetNowUs();
        int breakBudget = kAcBreakPairs;
        int placeBudget = kAcPlacePairs;
        int exactUsed = 0;
        const bool scanPlaces = canPlace && hotbarOk && crystalSlot >= 0;
        const LONGLONG breakUs = kAcPassBudgetMs * (scanPlaces ? 500LL : 1000LL);
        std::vector<autocrystal::Candidate> crystals, places;
        // Break scan runs regardless of a pending placement transaction and has
        // no target-damage gate: safe in-range crystals are always breakable.
        if (canBreak) {
            const double breakReachSq = settings.breakRange * settings.breakRange;
            bool breakCompleted = true;
            for (size_t n = 0; n < crystalObjects.size() && breakBudget > 0; ++n) {
                if (n && passStartUs && AutoCrystalBudgetNowUs() - passStartUs >= breakUs) {
                    breakCompleted = false;
                    break;
                }
                const size_t i = g_acBreaks121.Take(crystalObjects.size());
                autocrystal::Candidate c = autocrystal::MakeCandidate(
                    crystalPositions[i], crystalPositions[i],
                    autocrystal::BlockPosition(), static_cast<long long>(i));
                if (autocrystal::DistanceSquared(eyes, c.reachPoint) > breakReachSq) {
                    ++counters.breakReach;
                    continue;
                }
                --breakBudget;
                ++exactUsed;
                ++counters.breakAttempts;
                const double selfExposure = AutoCrystalExposure121(env, self, c.explosion);
                if (selfExposure < 0) continue;
                c.exposureSelf = selfExposure;
                const double selfHit = autocrystal::SelfDamage(c, selfActor);
                if (counters.breakLowestSelf < 0 || selfHit < counters.breakLowestSelf)
                    counters.breakLowestSelf = selfHit;
                if (selfHit > settings.maxSelfDamage) { ++counters.breakSelf; continue; }
                if (settings.antiSuicide && selfHit >= selfActor.health) { ++counters.breakAnti; continue; }
                double targetExposure = -1.0;
                if (target && targetHealth > 0.0)
                    targetExposure = AutoCrystalExposure121(env, target, c.explosion);
                // Fail closed for ranking: a failed target-exposure query must
                // not leave MakeCandidate's optimistic 1.0 default in place.
                c.exposureTarget = targetExposure >= 0.0 ? targetExposure : 0.0;
                const double targetHit = autocrystal::TargetDamage(c, targetActor);
                if (targetExposure >= 0.0) {
                    if (!counters.hasBreakPair || targetHit > counters.breakPairTarget) {
                        counters.hasBreakPair = true;
                        counters.breakPairSelf = selfHit;
                        counters.breakPairTarget = targetHit;
                    }
                    if (targetHit > counters.breakHighestTarget)
                        counters.breakHighestTarget = targetHit;
                }
                crystals.push_back(c);
            }
            if (crystalObjects.size() > static_cast<size_t>(kAcBreakPairs) || !breakCompleted) {
                // Keep the cursor when the time slice or cap left unvisited crystals.
            } else {
                g_acBreaks121.Reset();
            }
        }
        if (scanPlaces) {
            // Placement scan (gated by target damage, self damage and reach).
            if (placeBudget > 0) {
                const int radius = static_cast<int>(std::ceil(settings.placeRange));
                const int sx = static_cast<int>(std::floor(selfFeet.x));
                const int sy = static_cast<int>(std::floor(selfFeet.y));
                const int sz = static_cast<int>(std::floor(selfFeet.z));
                const double reachSq = settings.placeRange * settings.placeRange;
                const int width = radius * 2 + 1, count = width * width * width;
                struct CrystalCellRank { int x, y, z; double score; };
                std::vector<CrystalCellRank> ranked;
                ranked.reserve(64);
                for (int i = 0; i < count; ++i) {
                    const int y = sy - radius + i / (width * width);
                    const int x = sx - radius + (i / width) % width;
                    const int z = sz - radius + i % width;
                    const autocrystal::Position cell = { x + .5, y + 1.0, z + .5 };
                    autocrystal::Candidate p = autocrystal::MakeCandidate(cell, cell,
                        autocrystal::BlockPosition { x, y, z }, 0);
                    const autocrystal::Position nearestCrystal = {
                        autocrystal::Clamp(eyes.x, static_cast<double>(x), static_cast<double>(x + 1)),
                        autocrystal::Clamp(eyes.y, static_cast<double>(y), static_cast<double>(y + 1)),
                        autocrystal::Clamp(eyes.z, static_cast<double>(z), static_cast<double>(z + 1)),
                    };
                    const autocrystal::Position nearestObsUp = {
                        nearestCrystal.x, static_cast<double>(y), nearestCrystal.z
                    };
                    const bool crystalReach =
                        autocrystal::DistanceSquared(eyes, nearestCrystal) <= reachSq;
                    const bool obsReach = settings.obsidianBase && obsidianSlot >= 0 &&
                        eyes.y > y &&
                        autocrystal::DistanceSquared(eyes, nearestObsUp) <= reachSq;
                    if (!crystalReach && !obsReach) { ++counters.placeReach; continue; }
                    if (!autocrystal::PlausibleByUpperBound(settings, p, targetActor)) {
                        ++counters.placeUpper;
                        continue;
                    }
                    ranked.push_back(CrystalCellRank{
                        x, y, z, autocrystal::CandidateHeuristicScore(cell, selfFeet, targetFeet)
                    });
                }
                std::sort(ranked.begin(), ranked.end(),
                    [](const CrystalCellRank& a, const CrystalCellRank& b) {
                        return a.score < b.score;
                    });
                int placeChecks = kAcPlacePairs * 2;
                for (size_t n = 0; n < ranked.size() && placeBudget > 0 && placeChecks > 0; ++n) {
                    if (n && passStartUs != 0 &&
                        AutoCrystalBudgetNowUs() - passStartUs > static_cast<LONGLONG>(kAcPassBudgetMs) * 1000) {
                        break;
                    }
                    const size_t i = g_acPlaces121.Take(ranked.size());
                    const int x = ranked[i].x, y = ranked[i].y, z = ranked[i].z;
                    const autocrystal::BlockPosition basePos = { x, y, z };
                    if (autocrystal::BaseDropped(g_acBaseSequence121, basePos, tick)) continue;
                    --placeChecks;
                    const autocrystal::BaseSupport support =
                        AutoCrystalSupport121(env, world, x, y, z);
                    if (support == autocrystal::SUPPORT_NONE) continue;
                    const bool needsObs = (support == autocrystal::SUPPORT_AIR);
                    if (needsObs && (!settings.obsidianBase || obsidianSlot < 0)) continue;
                    autocrystal::Position aimPoint;
                    if (!FindVisiblePlaceAim121(env, world, self, eyes, basePos, needsObs,
                            settings.placeRange, &aimPoint, passStartUs,
                            static_cast<LONGLONG>(kAcPassBudgetMs) * 1000)) {
                        --placeBudget;
                        ++counters.placeOccluded;
                        continue;
                    }
                    const autocrystal::Position cell = { x + .5, y + 1.0, z + .5 };
                    autocrystal::Candidate p = autocrystal::MakeCandidate(cell, aimPoint, basePos, 0);
                    autocrystal::SetSupport(p, support);
                    --placeBudget;
                    ++exactUsed;
                    ++counters.placeAttempts;
                    const double selfExposure = AutoCrystalExposure121(env, self, p.explosion);
                    if (selfExposure < 0.0) {
                        if (!g_ac121.loggedExposureCall) {
                            Log("AutoCrystal: the game's exposure call failed; skipping the affected candidates.");
                            g_ac121.loggedExposureCall = true;
                        }
                        continue;
                    }
                    p.exposureSelf = selfExposure;
                    const double selfHit = autocrystal::SelfDamage(p, selfActor);
                    if (counters.placeLowestSelf < 0 || selfHit < counters.placeLowestSelf)
                        counters.placeLowestSelf = selfHit;
                    if (selfHit > settings.maxSelfDamage) { ++counters.placeSelf; continue; }
                    if (settings.antiSuicide && selfHit >= selfActor.health) { ++counters.placeAnti; continue; }
                    const double targetExposure = AutoCrystalExposure121(env, target, p.explosion);
                    if (targetExposure < 0.0) {
                        if (!g_ac121.loggedExposureCall) {
                            Log("AutoCrystal: the game's exposure call failed; skipping the affected candidates.");
                            g_ac121.loggedExposureCall = true;
                        }
                        continue;
                    }
                    p.exposureTarget = targetExposure;
                    const double targetHit = autocrystal::TargetDamage(p, targetActor);
                    if (!counters.hasPlacePair || targetHit > counters.placePairTarget) {
                        counters.hasPlacePair = true;
                        counters.placePairSelf = selfHit;
                        counters.placePairTarget = targetHit;
                    }
                    if (targetHit > counters.placeHighestTarget)
                        counters.placeHighestTarget = targetHit;
                    if (!autocrystal::TargetPassesGate(settings, p, targetActor)) {
                        ++counters.placeTarget;
                        continue;
                    }
                    places.push_back(p);
                }
                if (!places.empty()) g_acPlaces121.Reset();
            }
        }
        const LONGLONG scanEndUs = AutoCrystalBudgetNowUs();
        if (passStartUs && scanEndUs >= passStartUs) g_acStats121.scanUs += (scanEndUs - passStartUs);
        const autocrystal::Decision decision = autocrystal::DecideVisible(settings, selfActor, targetActor,
            crystals.data(), crystals.size(), places.data(), places.size(), crystalSlot >= 0,
            [](const autocrystal::Candidate&) { return true; });
        const LONGLONG decideEndUs = AutoCrystalBudgetNowUs();
        if (scanEndUs && decideEndUs >= scanEndUs) g_acStats121.decideUs += (decideEndUs - scanEndUs);
        if (passStart - g_acLastPassLogMs121 >= 10000) {
            g_acLastPassLogMs121 = passStart;
            Log("AutoCrystal: pass " + std::to_string(GetTickCount64() - passStart) + " ms, " +
                std::to_string(exactUsed) + " exposure pairs, " + std::to_string(places.size()) +
                " placements, " + std::to_string(crystals.size()) + " breakable, crystalSlot=" +
                std::to_string(crystalSlot) + " obsidianSlot=" + std::to_string(obsidianSlot) +
                " targetDist=" + std::to_string(std::sqrt(autocrystal::DistanceSquared(selfFeet, targetFeet))) +
                " placeRange=" + std::to_string(settings.placeRange) +
                " breakRange=" + std::to_string(settings.breakRange) +
                " minDamage=" + std::to_string(settings.minDamage) +
                " maxSelf=" + std::to_string(settings.maxSelfDamage) +
                " antiSuicide=" + std::to_string(settings.antiSuicide) +
                " selfDef=" + AutoCrystalDefenseText121(selfActor.defense) +
                " targetDef=" + AutoCrystalDefenseText121(targetActor.defense) +
                " place(attempts=" + std::to_string(counters.placeAttempts) +
                ",reach=" + std::to_string(counters.placeReach) +
                ",upper=" + std::to_string(counters.placeUpper) +
                ",occluded=" + std::to_string(counters.placeOccluded) +
                ",self=" + std::to_string(counters.placeSelf) +
                ",target=" + std::to_string(counters.placeTarget) +
                ",anti=" + std::to_string(counters.placeAnti) +
                ",bestSelf=" + std::to_string(counters.hasPlacePair ? counters.placePairSelf : counters.placeLowestSelf) +
                ",bestTarget=" + std::to_string(counters.hasPlacePair ? counters.placePairTarget : counters.placeHighestTarget) + ")" +
                " break(attempts=" + std::to_string(counters.breakAttempts) +
                ",reach=" + std::to_string(counters.breakReach) +
                ",self=" + std::to_string(counters.breakSelf) +
                ",anti=" + std::to_string(counters.breakAnti) +
                ",bestSelf=" + std::to_string(counters.hasBreakPair ? counters.breakPairSelf : counters.breakLowestSelf) +
                ",bestTarget=" + std::to_string(counters.hasBreakPair ? counters.breakPairTarget : counters.breakHighestTarget) + ")" +
                " rot(steps=" + std::to_string(g_acStats121.rotSteps) +
                ",reanchors=" + std::to_string(g_acStats121.rotReanchors) +
                ",acted=" + std::to_string(g_acStats121.rotActed) +
                ",abandons=" + std::to_string(g_acStats121.rotAbandons) +
                ",maxErr=" + std::to_string(g_acStats121.rotMaxErrDeg) +
                ",seq=" + std::to_string(g_acStats121.lastSeq) + ")" +
                " issued(place=" + std::to_string(g_acStats121.placesIssued) +
                ",break=" + std::to_string(g_acStats121.breaksIssued) + ")" +
                " clears=" + std::to_string(g_acStats121.planClears) + "(" + g_acStats121.lastClear + ")" +
                " rejects=" + std::to_string(g_acStats121.clientRejects) + "(" + g_acStats121.lastReject + ")" +
                " claimFails=" + std::to_string(g_acStats121.claimFails) +
                " stageUs(scan=" + std::to_string(g_acStats121.scanUs) +
                ",decide=" + std::to_string(g_acStats121.decideUs) + ")");
            g_acStats121 = AutoCrystalSessionStats121();
        }
        lookScope.status = "config, screen, focus or item use changed during scan";
        {
            LockGuard configGuard(g_configMutex);
            if (!g_config.autoCrystalEnabled ||
                g_config.autoCrystalMinDamage != cfg.autoCrystalMinDamage ||
                g_config.autoCrystalMaxSelfDamage != cfg.autoCrystalMaxSelfDamage ||
                g_config.autoCrystalPlaceRange != cfg.autoCrystalPlaceRange ||
                g_config.autoCrystalBreakRange != cfg.autoCrystalBreakRange ||
                g_config.autoCrystalDelayTicks != cfg.autoCrystalDelayTicks ||
                g_config.autoCrystalSequential != cfg.autoCrystalSequential ||
                g_config.autoCrystalFacePlace != cfg.autoCrystalFacePlace ||
                g_config.autoCrystalAntiSuicide != cfg.autoCrystalAntiSuicide ||
                g_config.autoCrystalPlayersOnly != cfg.autoCrystalPlayersOnly ||
                g_config.autoCrystalRotate != cfg.autoCrystalRotate ||
                g_config.autoCrystalRotationMode != cfg.autoCrystalRotationMode ||
                g_config.autoCrystalMaxRotationDegrees != cfg.autoCrystalMaxRotationDegrees ||
                g_config.autoCrystalObsidianBase != cfg.autoCrystalObsidianBase) return;
        }
        bool screenRead = false;
        if (GetCurrentScreenObject(env, g_mcInstance, &screenRead) || !screenRead) return;
        if (!g_hwnd || GetForegroundWindow() != g_hwnd) return;
        const jboolean stillUsingItem = env->CallBooleanMethod(self, g_ac121.usingItem);
        if (env->ExceptionCheck()) { env->ExceptionClear(); return; }
        if (stillUsingItem == JNI_TRUE) return;
        if (!CombatSameTick121(env, self, tick)) return;
        if (decision.action == autocrystal::NONE) {
            lookScope.status = !canPlace ? "placement mapping unavailable" :
                crystalSlot < 0 ? "no hotbar crystal and no viable break" :
                selected < 0 ? "selected slot unavailable" :
                exactUsed ? "no candidate passed damage and safety gates" : "no reachable support or break candidate";
            if (g_acTransaction121.Pending()) {
                g_acTransaction121.Reset();
                SetAutoCrystalPlacePending121(false);
            }
            if (autocrystal::ShouldRestoreOwnedSlot(
                    g_acOriginalSlot121, g_acOwnedSlot121,
                    g_acTransaction121.Pending(), g_acLook121.player != nullptr,
                    AutoCrystalPlacePending121(), tick, g_acLastActionTick121,
                    cfg.autoCrystalDelayTicks)) {
                AutoCrystalRestoreOwnedSlotFromPlayer121(env, self, tick);
            }
            return;
        }
        AutoCrystalClearPlan121(env);
        if (decision.action == autocrystal::BREAK && canBreak &&
            decision.entityId >= 0 &&
            static_cast<size_t>(decision.entityId) < crystalObjects.size()) {
            g_acBreaks121.Reset();
            g_acTransaction121.Reset();
            SetAutoCrystalPlacePending121(false);
            jobject crystal = crystalObjects[static_cast<size_t>(decision.entityId)];
            const autocrystal::Position crystalPos = crystalPositions[static_cast<size_t>(decision.entityId)];
            autocrystal::Position aim = crystalPos;
            double bounds[6];
            if (g_crystalRays121.Ensure(env, world, g_ac121, g_ac121.entity) &&
                g_crystalRays121.ReadBox(env, crystal, bounds)) {
                aim = { (bounds[0] + bounds[3]) * .5,
                        (bounds[1] + bounds[4]) * .5,
                        (bounds[2] + bounds[5]) * .5 };
            }
            g_acPlan121.kind = AutoCrystalPlan121::BREAK;
            g_acPlan121.target = env->NewGlobalRef(target);
            g_acPlan121.crystal = env->NewGlobalRef(crystal);
            if (env->ExceptionCheck()) { env->ExceptionClear(); }
            g_acPlan121.createdTick = tick;
            g_acPlan121.breakAimX = aim.x;
            g_acPlan121.breakAimY = aim.y;
            g_acPlan121.breakAimZ = aim.z;
            g_acPlan121.base = { static_cast<int>(std::floor(crystalPos.x)),
                static_cast<int>(std::floor(crystalPos.y)) - 1,
                static_cast<int>(std::floor(crystalPos.z)) };
            if (!g_acPlan121.target || !g_acPlan121.crystal) {
                AutoCrystalClearPlan121(env);
                return;
            }
            targetObj = g_acPlan121.target;
        } else if (decision.action == autocrystal::PLACE && hotbarOk) {
            g_acPlaces121.Reset();
            const autocrystal::Candidate* chosen = nullptr;
            for (size_t i = 0; i < places.size(); ++i) {
                if (autocrystal::SameBase(places[i].base, decision.base)) { chosen = &places[i]; break; }
            }
            if (!chosen) return;
            const autocrystal::Position cAim = chosen->support == autocrystal::SUPPORT_AIR
                ? autocrystal::PreferredPlaceAim(eyes, decision.base, false)
                : chosen->reachPoint;
            const autocrystal::Position bAim = chosen->support == autocrystal::SUPPORT_AIR
                ? chosen->reachPoint
                : autocrystal::PreferredPlaceAim(eyes, decision.base, true);
            g_acPlan121.kind = AutoCrystalPlan121::PLACE;
            g_acPlan121.target = env->NewGlobalRef(target);
            if (env->ExceptionCheck()) { env->ExceptionClear(); }
            g_acPlan121.base = decision.base;
            g_acPlan121.crystalAimX = cAim.x;
            g_acPlan121.crystalAimY = cAim.y;
            g_acPlan121.crystalAimZ = cAim.z;
            g_acPlan121.blockAimX = bAim.x;
            g_acPlan121.blockAimY = bAim.y;
            g_acPlan121.blockAimZ = bAim.z;
            g_acPlan121.createdTick = tick;
            if (!g_acPlan121.target) { AutoCrystalClearPlan121(env); return; }
            freshlyLatchedPlace = true;
            freshlyLatchedBlockStep = (chosen->support == autocrystal::SUPPORT_AIR);
            targetObj = g_acPlan121.target;
        } else {
            return;
        }
    } else {
        // Active plan: keep the chosen cell/crystal and aim fixed. Do not scan
        // or re-rank; only revalidate the live target and self safety.
        if (tick < g_acPlan121.createdTick || tick - g_acPlan121.createdTick > 200) {
            lookScope.status = "latched plan expired";
            NoteAutoCrystalPlanClear121("expired");
            AutoCrystalClearPlan121(env);
            g_acTransaction121.Reset();
            SetAutoCrystalPlacePending121(false);
            return;
        }
        if (g_acPlan121.kind == AutoCrystalPlan121::PLACE) {
            targetObj = g_acPlan121.target;
            if (!targetObj || !AutoCrystalEntityAlive121(env, targetObj)) {
                lookScope.status = "latched target gone";
                NoteAutoCrystalPlanClear121("target_gone");
                AutoCrystalClearPlan121(env);
                g_acTransaction121.Reset();
                SetAutoCrystalPlacePending121(false);
                return;
            }
            if (!AutoCrystalPosition121(env, targetObj, &targetFeet) ||
                !AutoCrystalHealth121(env, targetObj, &targetHealth)) {
                lookScope.status = "latched target position or health unavailable";
                return;
            }
            if (autocrystal::DistanceSquared(selfFeet, targetFeet) > 324.0) {
                lookScope.status = "latched target out of range";
                NoteAutoCrystalPlanClear121("target_range");
                AutoCrystalClearPlan121(env);
                g_acTransaction121.Reset();
                SetAutoCrystalPlacePending121(false);
                return;
            }
            targetActor.feet = targetFeet;
            targetActor.eyes = targetFeet;
            targetActor.health = targetHealth;
            AutoCrystalDefense121(env, targetObj, &targetActor.defense);
            const autocrystal::BlockPosition base = g_acPlan121.base;
            const autocrystal::Position cell = { base.x + 0.5, base.y + 1.0, base.z + 0.5 };
            autocrystal::Candidate check = autocrystal::MakeCandidate(cell, cell, base, 0);
            if (!AutoCrystalExposurePair121(env, self, targetObj, &check)) {
                lookScope.status = "latched placement exposure unavailable";
                NoteAutoCrystalPlanClear121("exposure_unavailable");
                AutoCrystalClearPlan121(env);
                if (!g_acTransaction121.Pending() || g_acTransaction121.selectPending) {
                    g_acTransaction121.Reset();
                    SetAutoCrystalPlacePending121(false);
                }
                return;
            }
            const double selfHit = autocrystal::SelfDamage(check, selfActor);
            if (selfHit > settings.maxSelfDamage ||
                (settings.antiSuicide && selfHit >= selfActor.health)) {
                lookScope.status = "latched placement self-damage unsafe";
                NoteAutoCrystalPlanClear121("self_unsafe");
                AutoCrystalClearPlan121(env);
                // Keep a settled slot transaction alive so re-targeting another
                // crystal cell avoids paying another two-tick swap delay.
                if (!g_acTransaction121.Pending() || g_acTransaction121.selectPending) {
                    g_acTransaction121.Reset();
                    SetAutoCrystalPlacePending121(false);
                }
                return;
            }
            // Re-evaluate the live target-damage gate before committing: the
            // target may have stepped behind cover or changed health/defence
            // since the plan was latched. Never place a now-insufficient cell
            // or arm BREAK_CELL for it.
            if (!autocrystal::TargetPassesGate(settings, check, targetActor)) {
                lookScope.status = "latched placement target-damage gate failed";
                NoteAutoCrystalPlanClear121("target_gate");
                AutoCrystalClearPlan121(env);
                if (!g_acTransaction121.Pending() || g_acTransaction121.selectPending) {
                    g_acTransaction121.Reset();
                    SetAutoCrystalPlacePending121(false);
                }
                return;
            }
        } else {
            targetObj = g_acPlan121.target;
        }
    }
    if (!g_acPlan121.active()) return;

    // Recheck the live configuration/screen/tick before any client-thread
    // mutation. The config lock is held only for this comparison, never across
    // a client-action wait.
    lookScope.status = "config, screen, focus or item use changed";
    {
        LockGuard configGuard(g_configMutex);
        if (!g_config.autoCrystalEnabled ||
            g_config.autoCrystalMinDamage != cfg.autoCrystalMinDamage ||
            g_config.autoCrystalMaxSelfDamage != cfg.autoCrystalMaxSelfDamage ||
            g_config.autoCrystalPlaceRange != cfg.autoCrystalPlaceRange ||
            g_config.autoCrystalBreakRange != cfg.autoCrystalBreakRange ||
            g_config.autoCrystalDelayTicks != cfg.autoCrystalDelayTicks ||
            g_config.autoCrystalSequential != cfg.autoCrystalSequential ||
            g_config.autoCrystalFacePlace != cfg.autoCrystalFacePlace ||
            g_config.autoCrystalAntiSuicide != cfg.autoCrystalAntiSuicide ||
            g_config.autoCrystalPlayersOnly != cfg.autoCrystalPlayersOnly ||
            g_config.autoCrystalRotate != cfg.autoCrystalRotate ||
            g_config.autoCrystalRotationMode != cfg.autoCrystalRotationMode ||
            g_config.autoCrystalMaxRotationDegrees != cfg.autoCrystalMaxRotationDegrees ||
            g_config.autoCrystalObsidianBase != cfg.autoCrystalObsidianBase) return;
    }
    bool screenRead = false;
    if (GetCurrentScreenObject(env, g_mcInstance, &screenRead) || !screenRead) return;
    if (!g_hwnd || GetForegroundWindow() != g_hwnd) return;
    const jboolean stillUsingItem = env->CallBooleanMethod(self, g_ac121.usingItem);
    if (env->ExceptionCheck()) { env->ExceptionClear(); return; }
    if (stillUsingItem == JNI_TRUE) return;
    if (!CombatSameTick121(env, self, tick)) return;

    if (g_acPlan121.kind == AutoCrystalPlan121::BREAK ||
        g_acPlan121.kind == AutoCrystalPlan121::BREAK_CELL) {
        jobject crystal = g_acPlan121.crystal;
        if (g_acPlan121.kind == AutoCrystalPlan121::BREAK_CELL && !crystal) {
            autocrystal::Position foundPos;
            jobject found = AutoCrystalFindCrystalAtCell121(env, world, g_acPlan121.base, &foundPos);
            if (!found && autocrystal::SpawnWaitExpired(g_acPlan121.placedTick, tick)) {
                lookScope.status = "placement unconfirmed, scanning other cells";
                autocrystal::DropBase(g_acBaseSequence121, g_acPlan121.base, tick, 4);
                AutoCrystalClearPlan121(env);
                return;
            }
            if (!found) {
                lookScope.status = "waiting for placed crystal";
                preview.preserve = true;
                return;
            }
            g_acPlan121.crystal = env->NewGlobalRef(found);
            env->DeleteLocalRef(found);
            if (!g_acPlan121.crystal || env->ExceptionCheck()) {
                if (env->ExceptionCheck()) env->ExceptionClear();
                AutoCrystalClearPlan121(env);
                return;
            }
            g_acPlan121.breakAimX = foundPos.x;
            g_acPlan121.breakAimY = foundPos.y;
            g_acPlan121.breakAimZ = foundPos.z;
            crystal = g_acPlan121.crystal;
        }
        autocrystal::Position crystalPos;
        if (!g_acPlan121.crystal || !AutoCrystalEntityAlive121(env, crystal) ||
            !AutoCrystalPosition121(env, crystal, &crystalPos)) {
            lookScope.status = "latched crystal gone";
            AutoCrystalClearPlan121(env);
            return;
        }
        if (autocrystal::DistanceSquared(eyes, crystalPos) >
            settings.breakRange * settings.breakRange) {
            lookScope.status = "latched crystal out of reach";
            AutoCrystalClearPlan121(env);
            return;
        }
        autocrystal::Candidate safety = autocrystal::MakeCandidate(crystalPos, crystalPos,
            autocrystal::BlockPosition(), 0);
        const double selfExposure = AutoCrystalExposure121(env, self, crystalPos);
        if (selfExposure < 0.0) {
            lookScope.status = "break self exposure unavailable";
            return;
        }
        safety.exposureSelf = selfExposure;
        const double selfHit = autocrystal::SelfDamage(safety, selfActor);
        if (selfHit > settings.maxSelfDamage ||
            (settings.antiSuicide && selfHit >= selfActor.health)) {
            lookScope.status = "break self damage exceeded";
            AutoCrystalClearPlan121(env);
            return;
        }
        double bounds[6];
        if (!g_crystalRays121.Ensure(env, world, g_ac121, g_ac121.entity) ||
            !g_crystalRays121.ReadBox(env, crystal, bounds)) {
            lookScope.status = "ray backend unavailable";
            return;
        }
        const autocrystal::Position aim = { g_acPlan121.breakAimX,
            g_acPlan121.breakAimY, g_acPlan121.breakAimZ };
        lookScope.status = "waiting for melee attack or block use to finish";
        if (!ClaimExplosiveAction121(env)) {
            ++g_acStats121.claimFails;
            lookScope.keep = g_acLook121.player != nullptr;
            preview.preserve = g_acPlan121.active();
            return;
        }
        DeliveredBreakCtx121 breakCtx = { eyes, cfg.autoCrystalBreakRange, bounds };
        const bool rotReady = CombatRotateTowards121(env, self, lookScope, cfg.autoCrystalRotate,
                cfg.autoCrystalRotationMode, cfg.autoCrystalMaxRotationDegrees, eyes, aim, tick,
                DeliveredBreakHits121, &breakCtx, true);
        NoteAutoCrystalRotDiag121(lookScope);
        if (!rotReady) {
            if (lookScope.abandoned) {
                NoteAutoCrystalPlanClear121("break_rot_abandon");
                AutoCrystalClearPlan121(env);
            }
            return;
        }
        if (!AutoCrystalEntityAlive121(env, crystal)) {
            lookScope.status = "latched crystal gone";
            NoteAutoCrystalPlanClear121("crystal_gone");
            AutoCrystalClearPlan121(env);
            return;
        }
        if (!g_crystalRays121.ReadBox(env, crystal, bounds) ||
            !autocrystal::HitsBox(eyes, lookScope.look.rotation.current,
                cfg.autoCrystalBreakRange, bounds) ||
            !CombatSameTick121(env, self, tick)) return;
        ClientCombatActionRequest121 request;
        request.kind = CLIENT_ACTION_ATTACK;
        request.player = self;
        request.mode = mode;
        request.hand = g_ac121.hand;
        request.target = crystal;
        request.method = g_ac121.attack;
        request.modeField = g_ac121.mode;
        request.inventory = inventory;
        request.getSelectedSlot = g_ac121.getSelectedSlot;
        request.selectedSlotField = g_ac121.selected;
        request.usingItem = g_ac121.usingItem;
        request.targetAlive = g_ac121.alive;
        request.expectedTick = tick;
        request.swing = g_ac121.swing;
        request.swingRequested = true;
        request.world = world;
        request.reach = cfg.autoCrystalBreakRange;
        request.aimX = aim.x;
        request.aimY = aim.y;
        request.aimZ = aim.z;
        request.lookYaw = lookScope.look.rotation.current.yaw;
        request.lookPitch = lookScope.look.rotation.current.pitch;
        request.lookTolerance = 3.0;
        // Manual aim (rotate off) can legitimately hit the crystal AABB edge
        // far from its center; validate that ray against the box instead.
        request.requireAimAligned = cfg.autoCrystalRotate;
        request.checkVisibleLook = cfg.autoCrystalRotate && cfg.autoCrystalRotationMode;
        request.entityX = g_ac121.x;
        request.entityY = g_ac121.y;
        request.entityZ = g_ac121.z;
        request.eyeY = g_ac121.eyeY;
        request.targetBoundingBox = g_crystalRays121.bounds;
        request.boxMinX = g_crystalRays121.edges[0];
        request.boxMinY = g_crystalRays121.edges[1];
        request.boxMinZ = g_crystalRays121.edges[2];
        request.boxMaxX = g_crystalRays121.edges[3];
        request.boxMaxY = g_crystalRays121.edges[4];
        request.boxMaxZ = g_crystalRays121.edges[5];
        ClientCombatOutcome121 outcome;
        const ClientActionResult121 attackResult = SubmitClientAction121(env, request, &outcome);
        const long long actionTick = outcome.executedTick >= 0 ? outcome.executedTick : tick;
        if (attackResult == CLIENT_ACTION_EXCEPTION) {
            lookScope.status = "attack threw";
            g_acLastActionTick121 = actionTick;
            AutoCrystalClearPlan121(env);
        } else if (attackResult == CLIENT_ACTION_ACCEPTED ||
                   attackResult == CLIENT_ACTION_IN_FLIGHT) {
            ++g_acStats121.breaksIssued;
            g_acLastActionTick121 = actionTick;
            lookScope.status = attackResult == CLIENT_ACTION_IN_FLIGHT
                ? "crystal attack committed on client thread"
                : "crystal attack issued";
            AutoCrystalClearPlan121(env);
        } else if (attackResult == CLIENT_ACTION_REJECTED) {
            ++g_acStats121.clientRejects;
            g_acStats121.lastReject = AutoCrystalRejectReasonName121(outcome.rejectReason);
            lookScope.status = outcome.rejectReason == CLIENT_ACTION_REJECT_TARGET_MOVED
                ? "crystal attack target moved or occluded"
                : outcome.rejectReason == CLIENT_ACTION_REJECT_OUT_OF_REACH
                    ? "crystal attack target out of reach"
                    : outcome.rejectReason == CLIENT_ACTION_REJECT_STALE_LOOK
                        ? "crystal attack look stale"
                        : outcome.rejectReason == CLIENT_ACTION_REJECT_LOOK_UNAVAILABLE
                            ? "crystal attack live look unavailable"
                            : outcome.rejectReason == CLIENT_ACTION_REJECT_STALE_TARGET
                                ? "crystal attack target stale"
                                : "crystal attack rejected";
            g_acLastActionTick121 = actionTick;
            AutoCrystalClearPlan121(env);
        } else {
            lookScope.status = "crystal attack not delivered";
        }
        return;
    }
    if (g_acPlan121.kind != AutoCrystalPlan121::PLACE) return;
    // A pending placement slot transaction must not starve breaks: evaluate
    // reach-box crystals independently and switch to a safe break when one is
    // present, without re-ranking placement cells.
    if (!prepareLook && g_acTransaction121.Pending() && canBreak) {
        std::vector<jobject> breakObjects;
        std::vector<autocrystal::Position> breakPositions;
        if (AutoCrystalCollectCrystals121(env, world, eyes, breakRadius,
                &breakObjects, &breakPositions)) {
            size_t chosenIndex = breakObjects.size();
            autocrystal::Position chosenPos = { 0.0, 0.0, 0.0 };
            double bestDistance = 0.0;
            const double breakReachSq = settings.breakRange * settings.breakRange;
            for (size_t i = 0; i < breakObjects.size(); ++i) {
                const double distance = autocrystal::DistanceSquared(eyes, breakPositions[i]);
                if (distance > breakReachSq) continue;
                autocrystal::Candidate c = autocrystal::MakeCandidate(
                    breakPositions[i], breakPositions[i],
                    autocrystal::BlockPosition(), static_cast<long long>(i));
                const double selfExposure = AutoCrystalExposure121(env, self, c.explosion);
                if (selfExposure < 0.0) continue;
                c.exposureSelf = selfExposure;
                if (!autocrystal::BreakSafe(settings, c, selfActor)) continue;
                if (chosenIndex == breakObjects.size() || distance < bestDistance) {
                    chosenIndex = i;
                    chosenPos = breakPositions[i];
                    bestDistance = distance;
                }
            }
            if (chosenIndex < breakObjects.size()) {
                jobject crystal = breakObjects[chosenIndex];
                autocrystal::Position aim = chosenPos;
                double bounds[6];
                if (g_crystalRays121.Ensure(env, world, g_ac121, g_ac121.entity) &&
                    g_crystalRays121.ReadBox(env, crystal, bounds)) {
                    aim = { (bounds[0] + bounds[3]) * .5,
                            (bounds[1] + bounds[4]) * .5,
                            (bounds[2] + bounds[5]) * .5 };
                }
                AutoCrystalClearPlan121(env);
                g_acPlan121.kind = AutoCrystalPlan121::BREAK;
                g_acPlan121.crystal = env->NewGlobalRef(crystal);
                if (env->ExceptionCheck()) { env->ExceptionClear(); }
                g_acPlan121.createdTick = tick;
                g_acPlan121.breakAimX = aim.x;
                g_acPlan121.breakAimY = aim.y;
                g_acPlan121.breakAimZ = aim.z;
                g_acPlan121.base = { static_cast<int>(std::floor(chosenPos.x)),
                    static_cast<int>(std::floor(chosenPos.y)) - 1,
                    static_cast<int>(std::floor(chosenPos.z)) };
                g_acTransaction121.Reset();
                SetAutoCrystalPlacePending121(false);
                lookScope.status = "break prioritized over pending placement";
                return;
            }
        }
    }
    if (!canPlace || !inventory || !hotbarOk) {
        lookScope.status = "placement mappings or hotbar unavailable";
        return;
    }
    const autocrystal::BlockPosition base = g_acPlan121.base;
    const autocrystal::BaseSupport support =
        AutoCrystalSupport121(env, world, base.x, base.y, base.z);
    if (support == autocrystal::SUPPORT_NONE) {
        lookScope.status = "planned support cell changed";
        AutoCrystalClearPlan121(env);
        g_acTransaction121.Reset();
        SetAutoCrystalPlacePending121(false);
        return;
    }
    const bool supported = support != autocrystal::SUPPORT_AIR;
    const bool needsObs = support == autocrystal::SUPPORT_AIR;
    if (needsObs && (!settings.obsidianBase || obsidianSlot < 0)) {
        lookScope.status = "no obsidian for planned support";
        AutoCrystalClearPlan121(env);
        g_acTransaction121.Reset();
        SetAutoCrystalPlacePending121(false);
        return;
    }
    if (needsObs && autocrystal::BaseDropped(g_acBaseSequence121, base, tick)) {
        lookScope.status = "planned support cell dropped";
        AutoCrystalClearPlan121(env);
        g_acTransaction121.Reset();
        SetAutoCrystalPlacePending121(false);
        return;
    }
    const autocrystal::BaseStep baseStep = autocrystal::PlanBaseStep(g_acBaseSequence121,
        settings, supported, obsidianSlot >= 0, true, true, base, tick, cfg.autoCrystalDelayTicks);
    const bool blockStep = baseStep == autocrystal::BASE_STEP_PLACE_BLOCK;
    if (!supported && !blockStep) {
        if (autocrystal::BaseDropped(g_acBaseSequence121, base, tick) ||
            !g_acBaseSequence121.pending) {
            lookScope.status = "planned support cell refused";
            AutoCrystalClearPlan121(env);
            g_acTransaction121.Reset();
            SetAutoCrystalPlacePending121(false);
        } else {
            lookScope.status = "waiting for obsidian support";
            preview.preserve = true;
        }
        return;
    }
    const int wantedSlot = blockStep ? obsidianSlot : crystalSlot;
    if (wantedSlot < 0) {
        lookScope.status = blockStep ? "no obsidian in hotbar" : "no crystal in hotbar";
        AutoCrystalClearPlan121(env);
        g_acTransaction121.Reset();
        SetAutoCrystalPlacePending121(false);
        return;
    }
    const int faceY = blockStep ? base.y - 1 : base.y;
    const autocrystal::PlacementPreview plan = {
        base, blockStep, GetTickCount64() + 150ULL };
    if (!g_crystalRays121.Ensure(env, world, g_ac121, g_ac121.entity)) {
        lookScope.status = "ray backend unavailable";
        if (g_acTransaction121.Pending()) {
            g_acTransaction121.Reset();
            SetAutoCrystalPlacePending121(false);
        }
        return;
    }
    autocrystal::Position aim;
    if (freshlyLatchedPlace && freshlyLatchedBlockStep == blockStep) {
        aim = blockStep
            ? autocrystal::Position{ g_acPlan121.blockAimX, g_acPlan121.blockAimY, g_acPlan121.blockAimZ }
            : autocrystal::Position{ g_acPlan121.crystalAimX, g_acPlan121.crystalAimY, g_acPlan121.crystalAimZ };
    } else if (!FindVisiblePlaceAim121(env, world, self, eyes, base, blockStep,
            cfg.autoCrystalPlaceRange, &aim)) {
        lookScope.status = "planned support face is occluded or out of reach";
        NoteAutoCrystalPlanClear121("face_occluded");
        if (!g_acTransaction121.Pending() || g_acTransaction121.selectPending) {
            g_acTransaction121.Reset();
            SetAutoCrystalPlacePending121(false);
        }
        AutoCrystalClearPlan121(env);
        return;
    }
    if (blockStep) {
        g_acPlan121.blockAimX = aim.x;
        g_acPlan121.blockAimY = aim.y;
        g_acPlan121.blockAimZ = aim.z;
    } else {
        g_acPlan121.crystalAimX = aim.x;
        g_acPlan121.crystalAimY = aim.y;
        g_acPlan121.crystalAimZ = aim.z;
    }
    const int liveSlot = g_ac121.getSelectedSlot
        ? env->CallIntMethod(inventory, g_ac121.getSelectedSlot)
        : env->GetIntField(inventory, g_ac121.selected);
    if (env->ExceptionCheck()) {
        env->ExceptionClear();
        if (!g_acTransaction121.selectPending) {
            g_acTransaction121.Reset();
            SetAutoCrystalPlacePending121(false);
            AutoCrystalClearPlan121(env);
        }
        return;
    }
    if (liveSlot != selected) {
        if (g_acTransaction121.selectPending) {
            // The committed selection landed between reads; let the next pass
            // observe and settle it instead of cancelling ownership here.
            lookScope.status = "waiting for committed hotbar selection";
            preview.preserve = true;
            return;
        }
        g_acTransaction121.Reset();
        SetAutoCrystalPlacePending121(false);
        AutoCrystalClearPlan121(env);
        return;
    }
    const bool mightSelect = !g_acTransaction121.Pending() && selected != wantedSlot;
    const bool mightUse =
        ((g_acTransaction121.Pending() && !g_acTransaction121.selectPending &&
          selected == wantedSlot && g_acTransaction121.slot == wantedSlot &&
          tick - g_acTransaction121.selectedTick >= swapWait) ||
         (!g_acTransaction121.Pending() && selected == wantedSlot)) &&
        tick != g_acTransaction121.lastActionTick;
    if (prepareLook || mightSelect || mightUse) {
        lookScope.status = "waiting for melee attack or block use to finish";
        if (!ClaimExplosiveAction121(env)) {
            ++g_acStats121.claimFails;
            lookScope.keep = g_acLook121.player != nullptr;
            preview.preserve = true;
            return;
        }
    }
    lookScope.status = "waiting for hotbar selection";
    const autocrystal::TransactionAction action = autocrystal::AdvanceTransaction(
        g_acTransaction121, true, true, false, tick, selected, wantedSlot,
        cfg.autoCrystalDelayTicks, static_cast<unsigned long long>(GetTickCount64()));
    if (action == autocrystal::SELECT_SLOT) {
        if (!CombatSameTick121(env, self, tick)) { g_acTransaction121.Reset(); return; }
        const int previousOriginal = g_acOriginalSlot121;
        const int previousOwned = g_acOwnedSlot121;
        if (g_acOriginalSlot121 < 0 && selected >= 0 && selected != wantedSlot)
            g_acOriginalSlot121 = selected;
        if (g_acOriginalSlot121 >= 0) g_acOwnedSlot121 = wantedSlot;
        g_acTransaction121.restoreAttempts = 0;
        lookScope.status = "selecting hotbar slot";
        ClientSlotAction121 slotRequest;
        slotRequest.player = self;
        slotRequest.mode = mode;
        slotRequest.modeField = g_ac121.mode;
        slotRequest.inventory = inventory;
        slotRequest.setSelectedSlot = g_ac121.setSelectedSlot;
        slotRequest.getSelectedSlot = g_ac121.getSelectedSlot;
        slotRequest.selectedSlotField = g_ac121.selected;
        slotRequest.usingItem = g_ac121.usingItem;
        slotRequest.expectedCurrentSlot = selected;
        slotRequest.wantedSlot = wantedSlot;
        slotRequest.expectedTick = tick;
        ClientCombatOutcome121 slotOutcome;
        const ClientActionResult121 slotResult =
            SubmitClientSlotAction121(env, slotRequest, &slotOutcome);
        if (slotResult != CLIENT_ACTION_ACCEPTED &&
            slotResult != CLIENT_ACTION_IN_FLIGHT) {
            g_acOriginalSlot121 = previousOriginal;
            g_acOwnedSlot121 = previousOwned;
            g_acTransaction121.Reset();
            lookScope.status = slotResult == CLIENT_ACTION_REJECTED
                ? "hotbar selection rejected" : "hotbar selection not delivered";
            return;
        }
        const long long slotTick = slotOutcome.executedTick >= 0 ? slotOutcome.executedTick : tick;
        if (slotResult == CLIENT_ACTION_IN_FLIGHT) {
            // Committed on the client thread but not necessarily written yet.
            // Wait for the live slot observation before using or cancelling.
            autocrystal::NoteSelectInFlight(g_acTransaction121, tick,
                static_cast<unsigned long long>(GetTickCount64()));
            lookScope.status = "waiting for committed hotbar selection";
        } else {
            g_acTransaction121.selectedTick = slotTick;
        }
        g_acTransaction121.lastActionTick = slotTick;
        g_acLastActionTick121 = slotTick;
        preview.next = plan;
        preview.next.expiresMs += std::max(2, cfg.autoCrystalDelayTicks) * 50ULL;
        SetAutoCrystalPlacePending121(true);
        return;
    }
    if (action != autocrystal::USE_ITEM) {
        if (g_acTransaction121.Pending()) {
            preview.next = plan;
            if (prepareLook && selected == wantedSlot && g_acTransaction121.slot == wantedSlot) {
                jobject prePos = env->NewObject(g_ac121.pos, g_ac121.posCtor,
                    base.x, faceY, base.z);
                if (env->ExceptionCheck()) { env->ExceptionClear(); prePos = nullptr; }
                DeliveredPlaceCtx121 placeCtx = {
                    env, world, self, eyes, cfg.autoCrystalPlaceRange,
                    prePos, blockStep ? g_ac121.up : nullptr
                };
                CombatRotateTowards121(env, self, lookScope, true, cfg.autoCrystalRotationMode,
                    cfg.autoCrystalMaxRotationDegrees, eyes, aim, tick,
                    prePos ? DeliveredPlaceHits121 : nullptr, &placeCtx, false);
                NoteAutoCrystalRotDiag121(lookScope);
                if (prePos) env->DeleteLocalRef(prePos);
            }
        } else {
            SetAutoCrystalPlacePending121(false);
            AutoCrystalClearPlan121(env);
        }
        return;
    }
    SetAutoCrystalPlacePending121(true);
    {
        jobject rotPos = env->NewObject(g_ac121.pos, g_ac121.posCtor,
            base.x, faceY, base.z);
        if (env->ExceptionCheck()) { env->ExceptionClear(); rotPos = nullptr; }
        DeliveredPlaceCtx121 placeCtx = {
            env, world, self, eyes, cfg.autoCrystalPlaceRange,
            rotPos, blockStep ? g_ac121.up : nullptr
        };
        const bool rotReady = CombatRotateTowards121(env, self, lookScope, cfg.autoCrystalRotate,
                cfg.autoCrystalRotationMode, cfg.autoCrystalMaxRotationDegrees, eyes, aim, tick,
                rotPos ? DeliveredPlaceHits121 : nullptr, &placeCtx, true);
        NoteAutoCrystalRotDiag121(lookScope);
        if (rotPos) env->DeleteLocalRef(rotPos);
        if (!rotReady) {
            if (lookScope.keep) {
                if (autocrystal::DeferUse(g_acTransaction121, wantedSlot, tick)) {
                    preview.next = plan;
                } else {
                    lookScope.keep = false;
                    NoteAutoCrystalPlanClear121("defer_exhausted");
                    g_acTransaction121.Reset();
                    SetAutoCrystalPlacePending121(false);
                    g_acLastActionTick121 = tick;
                    AutoCrystalClearPlan121(env);
                }
            } else {
                NoteAutoCrystalPlanClear121(lookScope.abandoned ? "rot_abandon" : "rot_release");
                g_acTransaction121.Reset();
                SetAutoCrystalPlacePending121(false);
                g_acLastActionTick121 = tick;
                AutoCrystalClearPlan121(env);
            }
            return;
        }
    }
    {
        jobject heldStack = env->CallObjectMethod(inventory, g_ac121.stack, wantedSlot);
        if (env->ExceptionCheck()) { env->ExceptionClear(); SetAutoCrystalPlacePending121(false); return; }
        if (!heldStack) {
            lookScope.status = "held item empty after rotation";
            SetAutoCrystalPlacePending121(false);
            g_acLastActionTick121 = tick;
            g_acTransaction121.Reset();
            AutoCrystalClearPlan121(env);
            return;
        }
        jobject heldItem = env->CallObjectMethod(heldStack, g_ac121.item);
        if (env->ExceptionCheck()) env->ExceptionClear();
        const bool matches = heldItem &&
            ((blockStep && g_ac121.obsidianItem &&
              env->IsSameObject(heldItem, g_ac121.obsidianItem) == JNI_TRUE) ||
             (!blockStep && g_ac121.crystalItem &&
              env->IsSameObject(heldItem, g_ac121.crystalItem) == JNI_TRUE));
        if (env->ExceptionCheck()) env->ExceptionClear();
        if (heldItem) env->DeleteLocalRef(heldItem);
        env->DeleteLocalRef(heldStack);
        if (!matches) {
            lookScope.status = "held item mismatch after rotation";
            SetAutoCrystalPlacePending121(false);
            g_acLastActionTick121 = tick;
            g_acTransaction121.Reset();
            AutoCrystalClearPlan121(env);
            return;
        }
    }
    {
        const int heldSlotNow = g_ac121.getSelectedSlot
            ? env->CallIntMethod(inventory, g_ac121.getSelectedSlot)
            : env->GetIntField(inventory, g_ac121.selected);
        if (env->ExceptionCheck() || heldSlotNow != wantedSlot) {
            env->ExceptionClear();
            lookScope.status = "selected slot changed after rotation";
            SetAutoCrystalPlacePending121(false);
            g_acLastActionTick121 = tick;
            g_acTransaction121.Reset();
            AutoCrystalClearPlan121(env);
            return;
        }
    }
    {
        LockGuard configGuard(g_configMutex);
        if (!g_config.autoCrystalEnabled ||
            g_config.autoCrystalMinDamage != cfg.autoCrystalMinDamage ||
            g_config.autoCrystalMaxSelfDamage != cfg.autoCrystalMaxSelfDamage ||
            g_config.autoCrystalPlaceRange != cfg.autoCrystalPlaceRange ||
            g_config.autoCrystalBreakRange != cfg.autoCrystalBreakRange ||
            g_config.autoCrystalDelayTicks != cfg.autoCrystalDelayTicks ||
            g_config.autoCrystalSequential != cfg.autoCrystalSequential ||
            g_config.autoCrystalFacePlace != cfg.autoCrystalFacePlace ||
            g_config.autoCrystalAntiSuicide != cfg.autoCrystalAntiSuicide ||
            g_config.autoCrystalPlayersOnly != cfg.autoCrystalPlayersOnly ||
            g_config.autoCrystalRotate != cfg.autoCrystalRotate ||
            g_config.autoCrystalRotationMode != cfg.autoCrystalRotationMode ||
            g_config.autoCrystalMaxRotationDegrees != cfg.autoCrystalMaxRotationDegrees ||
            g_config.autoCrystalObsidianBase != cfg.autoCrystalObsidianBase) {
            SetAutoCrystalPlacePending121(false);
            return;
        }
    }
    bool screenReadNow = false;
    if (GetCurrentScreenObject(env, g_mcInstance, &screenReadNow) || !screenReadNow) {
        SetAutoCrystalPlacePending121(false);
        return;
    }
    if (!g_hwnd || GetForegroundWindow() != g_hwnd) {
        SetAutoCrystalPlacePending121(false);
        return;
    }
    const jboolean usingNow = env->CallBooleanMethod(self, g_ac121.usingItem);
    if (env->ExceptionCheck()) { env->ExceptionClear(); SetAutoCrystalPlacePending121(false); return; }
    if (usingNow == JNI_TRUE) { SetAutoCrystalPlacePending121(false); return; }
    jobject pos = env->NewObject(g_ac121.pos, g_ac121.posCtor,
        base.x, faceY, base.z);
    if (env->ExceptionCheck() || !pos) {
        env->ExceptionClear();
        lookScope.status = "block pos construction failed";
        SetAutoCrystalPlacePending121(false);
        return;
    }
    if (!g_crystalRays121.Ensure(env, world, g_ac121, g_ac121.entity)) {
        lookScope.status = "ray backend unavailable";
        env->DeleteLocalRef(pos);
        SetAutoCrystalPlacePending121(false);
        return;
    }
    jobject hit = g_crystalRays121.Click(env, world, self, g_ac121, eyes,
        lookScope.look.rotation.current, cfg.autoCrystalPlaceRange, pos,
        blockStep ? g_ac121.up : nullptr);
    if (!hit) {
        lookScope.status = "raycast missed planned block or face";
        NoteAutoCrystalPlanClear121("raycast_miss");
        env->DeleteLocalRef(pos);
        SetAutoCrystalPlacePending121(false);
        g_acLastActionTick121 = tick;
        g_acTransaction121.Reset();
        AutoCrystalClearPlan121(env);
        return;
    }
    if (!CombatSameTick121(env, self, tick)) {
        lookScope.status = "tick changed before useItemOn";
        env->DeleteLocalRef(hit);
        env->DeleteLocalRef(pos);
        SetAutoCrystalPlacePending121(false);
        return;
    }
    EnsureAutoCrystalReplaceable121(env);
    ClientCombatActionRequest121 request;
    request.kind = CLIENT_ACTION_USE_BLOCK;
    request.player = self;
    request.mode = mode;
    request.hand = g_ac121.hand;
    request.target = hit;
    request.method = g_ac121.useBlock;
    request.modeField = g_ac121.mode;
    request.inventory = inventory;
    request.getSelectedSlot = g_ac121.getSelectedSlot;
    request.selectedSlotField = g_ac121.selected;
    request.expectedSlot = wantedSlot;
    request.usingItem = g_ac121.usingItem;
    request.expectedTick = tick;
    request.swing = g_ac121.swing;
    request.swingRequested = true;
    request.inventoryStack = g_ac121.stack;
    request.stackItem = g_ac121.item;
    request.expectedItem = blockStep ? g_ac121.obsidianItem : g_ac121.crystalItem;
    request.world = world;
    request.worldBlockState = g_ac121.blockState;
    request.stateIsAir = g_ac121.isAir;
    request.stateGetBlock = g_ac121.block;
    request.stateIsReplaceable = g_ac121.isReplaceable;
    request.hitGetBlockPos = g_ac121.hitGetBlockPos;
    request.hitGetDirection = g_ac121.hitGetDirection;
    request.posEquals = g_ac121.posEquals;
    request.posClass = g_ac121.pos;
    request.posCtor = g_ac121.posCtor;
    request.blockX = base.x;
    request.blockY = faceY;
    request.blockZ = base.z;
    request.cellX = base.x;
    request.cellY = blockStep ? base.y : base.y + 1;
    request.cellZ = base.z;
    request.expectedFace = blockStep ? g_ac121.up : nullptr;
    request.hasFaceNormal = blockStep;
    request.faceNormalX = 0;
    request.faceNormalY = blockStep ? 1 : 0;
    request.faceNormalZ = 0;
    request.expectedBlock = (!blockStep && support == autocrystal::SUPPORT_OBSIDIAN)
        ? g_ac121.obsidian
        : ((!blockStep && support == autocrystal::SUPPORT_BEDROCK) ? g_ac121.bedrock : nullptr);
    // Match the scan. Vanilla block placement handles collisions at the
    // support itself, where dropped items need not prevent placing obsidian.
    request.placementVolume = AutoCrystalVolume121(env, base.x, base.y + 1, base.z);
    if (env->ExceptionCheck() || !request.placementVolume) {
        env->ExceptionClear();
        lookScope.status = "placement volume unavailable";
        SetAutoCrystalPlacePending121(false);
        return;
    }
    request.otherEntities = g_ac121.otherEntities;
    request.validateCellAir = true;
    request.allowReplaceableCell = false;
    request.reach = cfg.autoCrystalPlaceRange;
    autocrystal::Position contact;
    if (!g_crystalRays121.ReadHitPoint(env, g_ac121, hit, contact)) {
        lookScope.status = "block hit position unavailable";
        SetAutoCrystalPlacePending121(false);
        return;
    }
    request.aimX = contact.x;
    request.aimY = contact.y;
    request.aimZ = contact.z;
    request.lookYaw = lookScope.look.rotation.current.yaw;
    request.lookPitch = lookScope.look.rotation.current.pitch;
    request.lookTolerance = 3.0;
    request.checkVisibleLook = !cfg.autoCrystalRotate || cfg.autoCrystalRotationMode;
    request.entityX = g_ac121.x;
    request.entityY = g_ac121.y;
    request.entityZ = g_ac121.z;
    request.eyeY = g_ac121.eyeY;
    ClientCombatOutcome121 useOutcome;
    const ClientActionResult121 useResult = SubmitClientAction121(env, request, &useOutcome);
    const long long actionTick = useOutcome.executedTick >= 0 ? useOutcome.executedTick : tick;
    env->DeleteLocalRef(hit);
    env->DeleteLocalRef(pos);
    if (useResult == CLIENT_ACTION_EXCEPTION) {
        lookScope.status = "useItemOn threw exception";
        SetAutoCrystalPlacePending121(false);
        g_acLastActionTick121 = actionTick;
        g_acTransaction121.Reset();
        AutoCrystalClearPlan121(env);
        return;
    }
    if (useResult == CLIENT_ACTION_WAIT) {
        lookScope.status = "useItemOn not delivered";
        // WAIT means the drain never committed. Retry on the next player
        // tick without spending a placement cooldown, repeating selection, or
        // dropping a delivered look claim.
        if (autocrystal::DeferUse(g_acTransaction121, wantedSlot, tick)) {
            lookScope.keep = g_acLook121.player != nullptr;
            preview.next = plan;
        } else {
            NoteAutoCrystalPlanClear121("use_wait_exhausted");
            SetAutoCrystalPlacePending121(false);
            g_acTransaction121.Reset();
            AutoCrystalClearPlan121(env);
        }
        return;
    }
    g_acLastActionTick121 = actionTick;
    g_acTransaction121.lastActionTick = actionTick;
    preview.next = plan;
    SetAutoCrystalPlacePending121(false);
    if (useResult == CLIENT_ACTION_REJECTED) {
        ++g_acStats121.clientRejects;
        g_acStats121.lastReject = AutoCrystalRejectReasonName121(useOutcome.rejectReason);
        lookScope.status = useOutcome.rejectReason == CLIENT_ACTION_REJECT_STALE_LOOK
            ? "placement rejected: stale look"
            : useOutcome.rejectReason == CLIENT_ACTION_REJECT_OUT_OF_REACH
                ? "placement rejected: out of reach"
                : useOutcome.rejectReason == CLIENT_ACTION_REJECT_LOOK_UNAVAILABLE
                    ? "placement rejected: live look unavailable"
                    : useOutcome.rejectReason == CLIENT_ACTION_REJECT_STALE_TARGET
                        ? "placement rejected: target block or cell changed"
                        : useOutcome.rejectReason == CLIENT_ACTION_REJECT_INTERACTION_RESULT
                            ? "placement rejected: interaction result"
                            : "placement revalidation or block interaction rejected";
        const bool confirmedRefusal =
            useOutcome.rejectReason == CLIENT_ACTION_REJECT_STALE_TARGET ||
            useOutcome.rejectReason == CLIENT_ACTION_REJECT_CHARGE_STATE ||
            useOutcome.rejectReason == CLIENT_ACTION_REJECT_INTERACTION_RESULT;
        if (confirmedRefusal) {
            autocrystal::DropBase(g_acBaseSequence121, base, actionTick,
                blockStep ? autocrystal::BASE_DROP_EXPIRY_PASSES : 4);
        }
        NoteAutoCrystalPlanClear121("use_rejected");
        g_acTransaction121.Reset();
        AutoCrystalClearPlan121(env);
        return;
    }
    ++g_acStats121.placesIssued;
    lookScope.status = useResult == CLIENT_ACTION_IN_FLIGHT
        ? "useItemOn committed on client thread"
        : (blockStep ? "obsidian use issued" : "crystal use issued");
    autocrystal::CompleteTransactionUse(g_acTransaction121);
    if (blockStep) {
        autocrystal::RecordBasePlaced(g_acBaseSequence121, base, actionTick);
        g_acPlan121.createdTick = tick;
    } else {
        // Use was submitted. Wait for this exact cell to confirm. Break safety
        // is only ray hit + live self damage; target damage was gated at place.
        g_acPlan121.kind = AutoCrystalPlan121::BREAK_CELL;
        DeleteGlobalRefSafe(env, g_acPlan121.crystal);
        DeleteGlobalRefSafe(env, g_acPlan121.target);
        g_acPlan121.placedTick = actionTick;
        g_acPlan121.createdTick = tick;
        g_acPlan121.breakAimX = base.x + 0.5;
        g_acPlan121.breakAimY = base.y + 1.0;
        g_acPlan121.breakAimZ = base.z + 0.5;
        g_acBaseSequence121.Reset();
    }
}

bool AutoCrystalLookActive121() {
    return g_acLook121.player != nullptr;
}

bool AutoCrystalTransactionPending121() {
    return g_acTransaction121.Pending() || g_acPlan121.active();
}

bool AutoCrystalNeedsTick121() {
    return g_acTransaction121.Pending() ||
        g_acTransaction121.selectPending ||
        (g_acOriginalSlot121 >= 0 && g_acOwnedSlot121 >= 0) ||
        g_acPlan121.active();
}

bool AutoCrystalReadPreview121(autocrystal::PlacementPreview* out) {
    if (!out) return false;
    LockGuard lk(g_acPreviewMutex121);
    *out = g_acPreview121;
    return true;
}

} // namespace game
} // namespace lc
