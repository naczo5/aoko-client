// modules/anchor_aura.cpp
// Modern-only AnchorAura implementation (1.21 / 26.x JNI).

#include "anchor_aura.h"

#include "../anchor_aura_core.h"
#include "../game/mc_121_combat.h"
#include "../game/mc_121_runtime.h"
#include "../jni_core/local_frame.h"
#include "../jni_core/lookup.h"
#include "../jni_core/session_helper_bridge.h"
#include "../jni_core/text.h"
#include "auto_crystal.h"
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
static CombatLook121 g_aaLook121;
static CombatStatus121 g_aaStatus121;
static int g_aaPollTick121 = -1;
static autocrystal::ScanCursor g_aaScan121;

// ===================== AnchorAura (modern) =====================
// Respawn-anchor placement, charging and detonation. The pure decisions live in
// anchor_aura_core.h; this block owns the JNI state, the hotbar transaction and
// the vanilla useItemOn packets. Every mutation is tick-gated, waits at least
// two ticks after a slot change, restores the original slot, and yields to the
// other exclusive hotbar/use/item owners. It mirrors AutoCrystal's lifecycle:
// caches are reset on remap, detach, world change, left-world and JNI loss.
enum {
    AA_DIR_DOWN = anchoraura::FACE_DOWN,
    AA_DIR_UP = anchoraura::FACE_UP,
    AA_DIR_NORTH = anchoraura::FACE_NORTH,
    AA_DIR_SOUTH = anchoraura::FACE_SOUTH,
    AA_DIR_WEST = anchoraura::FACE_WEST,
    AA_DIR_EAST = anchoraura::FACE_EAST,
    AA_DIR_COUNT = anchoraura::FACE_COUNT,
};

struct AnchorAuraMappings121 {
    jclass player = nullptr;
    jclass pos = nullptr, box = nullptr, vec = nullptr, hit = nullptr;
    jclass explosion = nullptr, stateClass = nullptr;
    jobject respawnAnchorItem = nullptr, glowstoneItem = nullptr, respawnAnchorBlock = nullptr;
    jobject hand = nullptr;
    jobject directions[AA_DIR_COUNT] = {};
    jobject chargesProperty = nullptr;
    CombatDefenseMappings121 defense;
    jobject respawnAnchorWorksAttr = nullptr;
    jmethodID environmentAttributes = nullptr, envDimensionValue = nullptr, booleanValue = nullptr;
    jfieldID tick = nullptr, selected = nullptr, mode = nullptr;
    jmethodID x = nullptr, y = nullptr, z = nullptr, eyeY = nullptr;
    jmethodID alive = nullptr, usingItem = nullptr, isSpectator = nullptr;
    jmethodID health = nullptr, absorption = nullptr;
    jmethodID entities = nullptr, iterator = nullptr, hasNext = nullptr, next = nullptr;
    jmethodID inventory = nullptr, stack = nullptr, item = nullptr, stackEmpty = nullptr;
    jmethodID blockState = nullptr, stateBlock = nullptr, stateIsAir = nullptr;
    jmethodID stateIsReplaceable = nullptr, stateGetProperty = nullptr, intValue = nullptr;
    jmethodID otherEntities = nullptr, listEmpty = nullptr;
    jmethodID worldKey = nullptr, keyValue = nullptr, idText = nullptr;
    jmethodID posCtor = nullptr, boxCtor = nullptr, vecCtor = nullptr, hitCtor = nullptr;
    jmethodID hitGetBlockPos = nullptr, hitGetDirection = nullptr, posEquals = nullptr;
    jmethodID useBlock = nullptr, getSelectedSlot = nullptr, setSelectedSlot = nullptr;
    MainHandSwing121 swing;
    jmethodID seenPercent = nullptr;
    bool ready = false;
    bool loggedMappings = false, loggedExposure = false;
    bool loggedReplaceable = false, loggedDimension = false, loggedNonExplosive = false;
    bool loggedAttributeFallback = false;
};
static AnchorAuraMappings121 g_aa121;
#include "../anchor_exposure_121.h"
static anchoraura::Transaction g_aaTx;
static anchoraura::Pending g_aaPending;
static anchoraura::DropList g_aaDrop;
static long long g_aaLastActionTick = -1;
// Cross-thread pending flag for the other modules' exclusive-resource checks.
static volatile LONG g_aaTxActive121 = 0;

struct AnchorAuraPlan {
    bool active = false;
    anchoraura::Action action = anchoraura::NONE;
    anchoraura::BlockPosition pos = { 0, 0, 0 };
    int previousCharges = 0;
    int slot = -1;
    int deferAttempts = 0;
    // Latched placement click point so rotation/slot delay never re-ranks the
    // support face or cell.
    bool latchedPlace = false;
    int supportX = 0, supportY = 0, supportZ = 0;
    int faceIndex = AA_DIR_UP;
    double hitX = 0, hitY = 0, hitZ = 0;
    void Reset()
    {
        active = false;
        action = anchoraura::NONE;
        pos = anchoraura::BlockPosition { 0, 0, 0 };
        previousCharges = 0;
        slot = -1;
        deferAttempts = 0;
        latchedPlace = false;
        supportX = supportY = supportZ = 0;
        faceIndex = AA_DIR_UP;
        hitX = hitY = hitZ = 0;
    }
};
static AnchorAuraPlan g_aaPlan;

// Latched sequence: PLACE_ANCHOR -> CHARGE_ANCHOR -> DETONATE on one cell.
// Target damage is gated only when the placement/anchor is selected; stage
// progression follows the live block state without re-ranking.
struct AnchorAuraSequence {
    bool active = false;
    anchoraura::Action stage = anchoraura::NONE;
    anchoraura::BlockPosition pos = { 0, 0, 0 };
    anchoraura::BlockPosition supportPos = { 0, 0, 0 };
    int faceIndex = AA_DIR_UP;
    double hitX = 0, hitY = 0, hitZ = 0;
    long long startedTick = -1;
    void Reset()
    {
        active = false;
        stage = anchoraura::NONE;
        pos = anchoraura::BlockPosition { 0, 0, 0 };
        supportPos = anchoraura::BlockPosition { 0, 0, 0 };
        faceIndex = AA_DIR_UP;
        hitX = hitY = hitZ = 0;
        startedTick = -1;
    }
};
static AnchorAuraSequence g_aaSeq;

struct AnchorAuraSupportFace {
    int dx, dy, dz;
    int face;
};
// Order puts the common flat-ground support (block below, click UP) first.
static const AnchorAuraSupportFace kAASupportFaces[AA_DIR_COUNT] = {
    { 0, -1, 0, AA_DIR_UP },
    { 0, 1, 0, AA_DIR_DOWN },
    { 0, 0, -1, AA_DIR_SOUTH },
    { 0, 0, 1, AA_DIR_NORTH },
    { -1, 0, 0, AA_DIR_EAST },
    { 1, 0, 0, AA_DIR_WEST },
};

struct AnchorAuraCellProbe {
    bool ok = false;
    bool anchor = false;
    int charges = 0;
    bool air = false;
    bool replaceable = false;
};

struct AnchorAuraPlaceTarget {
    int supportX = 0, supportY = 0, supportZ = 0;
    int faceIndex = AA_DIR_UP;
    double hitX = 0, hitY = 0, hitZ = 0;
};

struct AnchorAuraHotbar {
    int selected = -1;
    int anchorSlot = -1;
    int glowstoneSlot = -1;
    int detonatorSlot = -1;
    bool haveAnchor = false;
    bool haveGlowstone = false;
    bool haveDetonator = false;
};

enum AnchorAuraRestoreResult {
    AA_RESTORE_RETRY = 0,
    AA_RESTORE_RESTORED,
    AA_RESTORE_NOT_OWNED,
    AA_RESTORE_PENDING_SELECT
};
static AnchorAuraRestoreResult AnchorAuraTryRestoreSlot121(
    JNIEnv* env, long long tick = -1, long long* executedTickOut = nullptr);
static bool AnchorAuraRestoreSlotDirect121(JNIEnv* env);

static const int kAABreakPairs = 16;
static const int kAAPlacePairs = 16;
static const int kAAPassBudgetMs = 8;
static ULONGLONG g_aaLastPassLogMs121 = 0;

bool AnchorAuraActedOnTick121(int tick) {
    return g_aaLastActionTick == tick;
}

bool AnchorAuraBusy121() {
    return InterlockedCompareExchange(&g_aaTxActive121, 0, 0) != 0;
}

static void SetAnchorAuraBusy121(bool busy) {
    InterlockedExchange(&g_aaTxActive121, busy ? 1 : 0);
}

static bool AnchorAuraPersistentOwnerActive121() {
    return IsAutoRodTransactionActive121() || IsThrowPotTransactionActive121() ||
        IsAutoHealTransactionActive121() || g_blockInModule.active() || g_clutchModule.active() ||
        AutoCrystalPlacePending121() || AutoCrystalLookActive121() ||
        AutoCrystalTransactionPending121() ||
        AutoMaceSmashActive121() ||
        IsAutoTotemTransactionActive121() ||
        g_autoToolModule.busy();
}

static bool AnchorAuraActedConflict121(long long tick) {
    return AutoTotemActedOnTick121(static_cast<int>(tick)) || AutoCrystalActedOnTick121(static_cast<int>(tick));
}

static bool AnchorAuraOtherOwnerActive121(long long tick) {
    return AnchorAuraPersistentOwnerActive121() || AnchorAuraActedConflict121(tick);
}

void ResetAnchorAuraCaches(JNIEnv* env) {
    g_aaPollTick121 = -1;
    g_aaScan121.Reset();
    g_aaLook121.Reset(env);
    if (!env) {
        g_aaTx.Reset();
        g_aaPending.Reset();
        g_aaDrop.Clear();
        g_aaPlan.Reset();
        g_aaSeq.Reset();
        g_aaLastActionTick = -1;
        SetAnchorAuraBusy121(false);
        g_exclusiveArbiter.Release(lc::ExclusiveResource::Hotbar, lc::ExclusiveOwner::AnchorAura);
        g_exclusiveArbiter.Release(lc::ExclusiveResource::UseItem, lc::ExclusiveOwner::AnchorAura);
        return;
    }
    if (g_aaTx.Pending() && g_aaTx.swapped) {
        if (AnchorAuraTryRestoreSlot121(env) == AA_RESTORE_RETRY) {
            // Last-chance direct write before the mappings disappear.
            AnchorAuraRestoreSlotDirect121(env);
        }
    }
    g_anchorRays121.Clear(env);
    DeleteGlobalRefSafe(env, g_aa121.player);
    DeleteGlobalRefSafe(env, g_aa121.pos);
    DeleteGlobalRefSafe(env, g_aa121.box);
    DeleteGlobalRefSafe(env, g_aa121.vec);
    DeleteGlobalRefSafe(env, g_aa121.hit);
    DeleteGlobalRefSafe(env, g_aa121.explosion);
    DeleteGlobalRefSafe(env, g_aa121.stateClass);
    DeleteGlobalRefSafe(env, g_aa121.respawnAnchorItem);
    DeleteGlobalRefSafe(env, g_aa121.glowstoneItem);
    DeleteGlobalRefSafe(env, g_aa121.respawnAnchorBlock);
    DeleteGlobalRefSafe(env, g_aa121.hand);
    for (int i = 0; i < AA_DIR_COUNT; ++i)
        DeleteGlobalRefSafe(env, g_aa121.directions[i]);
    DeleteGlobalRefSafe(env, g_aa121.chargesProperty);
    ResetCombatDefenseMappings121(env, g_aa121.defense);
    DeleteGlobalRefSafe(env, g_aa121.respawnAnchorWorksAttr);
    g_aa121 = AnchorAuraMappings121();
    g_aaTx.Reset();
    g_aaPending.Reset();
    g_aaDrop.Clear();
    g_aaPlan.Reset();
    g_aaSeq.Reset();
    g_aaLastActionTick = -1;
    g_aaLastPassLogMs121 = 0;
    SetAnchorAuraBusy121(false);
    g_exclusiveArbiter.Release(lc::ExclusiveResource::Hotbar, lc::ExclusiveOwner::AnchorAura);
    g_exclusiveArbiter.Release(lc::ExclusiveResource::UseItem, lc::ExclusiveOwner::AnchorAura);
}

static bool EnsureAnchorAuraExposure121(JNIEnv* env) {
    return EnsureCombatExposure121(env, &g_aa121.explosion, &g_aa121.seenPercent);
}

static bool EnsureAnchorAuraReady121(JNIEnv* env, jobject world, jobject mode) {
    if (g_aa121.ready) return true;
    AutoCrystalClass121(env, &g_aa121.player,
        "net.minecraft.class_1657", "net.minecraft.world.entity.player.Player");
    AutoCrystalClass121(env, &g_aa121.pos,
        "net.minecraft.class_2338", "net.minecraft.core.BlockPos");
    AutoCrystalClass121(env, &g_aa121.box,
        "net.minecraft.class_238", "net.minecraft.world.phys.AABB");
    AutoCrystalClass121(env, &g_aa121.vec,
        "net.minecraft.class_243", "net.minecraft.world.phys.Vec3");
    AutoCrystalClass121(env, &g_aa121.hit,
        "net.minecraft.class_3965", "net.minecraft.world.phys.BlockHitResult");
    const char* stateNames[] = {
        "net.minecraft.class_2680", "net.minecraft.world.level.block.state.BlockState", nullptr };
    const char* itemNames[] = {
        "net.minecraft.class_1802", "net.minecraft.world.item.Items", nullptr };
    const char* blockNames[] = {
        "net.minecraft.class_2246", "net.minecraft.world.level.block.Blocks", nullptr };
    const char* dirNames[] = {
        "net.minecraft.class_2350", "net.minecraft.core.Direction", nullptr };
    const char* stackNames[] = {
        "net.minecraft.class_1799", "net.minecraft.world.item.ItemStack", nullptr };
    const char* handNames[] = {
        "net.minecraft.class_1268", "net.minecraft.world.InteractionHand", nullptr };
    const char* invNames[] = {
        "net.minecraft.class_1661", "net.minecraft.world.entity.player.Inventory", nullptr };
    const char* anchorBlockNames[] = {
        "net.minecraft.class_4969", "net.minecraft.world.level.block.RespawnAnchorBlock", nullptr };
    const char* keyNames[] = {
        "net.minecraft.class_5321", "net.minecraft.resources.ResourceKey", nullptr };
    const char* idNames[] = {
        "net.minecraft.class_2960", "net.minecraft.resources.Identifier",
        "net.minecraft.resources.ResourceLocation", nullptr };
    jclass state = LoadAutoCrystalClass121(env, stateNames);
    jclass items = LoadAutoCrystalClass121(env, itemNames);
    jclass blocks = LoadAutoCrystalClass121(env, blockNames);
    jclass dir = LoadAutoCrystalClass121(env, dirNames);
    jclass stack = LoadAutoCrystalClass121(env, stackNames);
    jclass handCls = LoadAutoCrystalClass121(env, handNames);
    jclass invCls = LoadAutoCrystalClass121(env, invNames);
    jclass anchorBlockCls = LoadAutoCrystalClass121(env, anchorBlockNames);
    jclass keyCls = LoadAutoCrystalClass121(env, keyNames);
    jclass idCls = LoadAutoCrystalClass121(env, idNames);
    if (state && !g_aa121.stateClass) {
        g_aa121.stateClass = static_cast<jclass>(env->NewGlobalRef(state));
        if (env->ExceptionCheck()) { env->ExceptionClear(); g_aa121.stateClass = nullptr; }
    }
    AutoCrystalConstant121(env, &g_aa121.respawnAnchorItem, items,
        "field_23141", "RESPAWN_ANCHOR", "Lnet/minecraft/class_1792;", "Lnet/minecraft/world/item/Item;");
    AutoCrystalConstant121(env, &g_aa121.glowstoneItem, items,
        "field_8801", "GLOWSTONE", "Lnet/minecraft/class_1792;", "Lnet/minecraft/world/item/Item;");
    AutoCrystalConstant121(env, &g_aa121.respawnAnchorBlock, blocks,
        "field_23152", "RESPAWN_ANCHOR", "Lnet/minecraft/class_2248;", "Lnet/minecraft/world/level/block/Block;");
    AutoCrystalConstant121(env, &g_aa121.hand, handCls,
        "field_5808", "MAIN_HAND", "Lnet/minecraft/class_1268;", "Lnet/minecraft/world/InteractionHand;");
    static const char* kDirYarn[AA_DIR_COUNT] = {
        "field_11033", "field_11036", "field_11043", "field_11035", "field_11039", "field_11034" };
    static const char* kDirNamed[AA_DIR_COUNT] = {
        "DOWN", "UP", "NORTH", "SOUTH", "WEST", "EAST" };
    for (int i = 0; i < AA_DIR_COUNT; ++i) {
        AutoCrystalConstant121(env, &g_aa121.directions[i], dir, kDirYarn[i], kDirNamed[i],
            "Lnet/minecraft/class_2350;", "Lnet/minecraft/core/Direction;");
    }
    if (anchorBlockCls && !g_aa121.chargesProperty) {
        jfieldID propertyField = nullptr;
        lc::EnsureStaticFieldIDAnySig(env, anchorBlockCls, &propertyField,
            {"field_23153", "CHARGES", "CHARGE"},
            {"Lnet/minecraft/class_2758;",
             "Lnet/minecraft/world/level/block/state/properties/IntegerProperty;"});
        if (propertyField) {
            jobject value = env->GetStaticObjectField(anchorBlockCls, propertyField);
            if (env->ExceptionCheck()) { env->ExceptionClear(); value = nullptr; }
            if (value) {
                g_aa121.chargesProperty = env->NewGlobalRef(value);
                if (env->ExceptionCheck()) { env->ExceptionClear(); g_aa121.chargesProperty = nullptr; }
                env->DeleteLocalRef(value);
            }
        }
    }
    if (g_aa121.pos) {
        lc::EnsureMethodID(env, g_aa121.pos, &g_aa121.posCtor, {"<init>"}, "(III)V");
        lc::EnsureMethodID(env, g_aa121.pos, &g_aa121.posEquals, {"equals"}, "(Ljava/lang/Object;)Z");
    }
    if (g_aa121.box) {
        lc::EnsureMethodID(env, g_aa121.box, &g_aa121.boxCtor, {"<init>"}, "(DDDDDD)V");
    }
    if (g_aa121.vec) {
        lc::EnsureMethodID(env, g_aa121.vec, &g_aa121.vecCtor, {"<init>"}, "(DDD)V");
    }
    if (g_aa121.hit) {
        lc::EnsureMethodIDAnySig(env, g_aa121.hit, &g_aa121.hitCtor, {"<init>"},
            {"(Lnet/minecraft/class_243;Lnet/minecraft/class_2350;Lnet/minecraft/class_2338;Z)V",
             "(Lnet/minecraft/world/phys/Vec3;Lnet/minecraft/core/Direction;Lnet/minecraft/core/BlockPos;Z)V"});
        lc::EnsureMethodIDAnySig(env, g_aa121.hit, &g_aa121.hitGetBlockPos,
            {"method_17777", "getBlockPos"},
            {"()Lnet/minecraft/class_2338;", "()Lnet/minecraft/core/BlockPos;"});
        lc::EnsureMethodIDAnySig(env, g_aa121.hit, &g_aa121.hitGetDirection,
            {"method_17780", "getDirection"},
            {"()Lnet/minecraft/class_2350;", "()Lnet/minecraft/core/Direction;"});
    }
    if (g_aa121.player) {
        lc::EnsureFieldID(env, g_aa121.player, &g_aa121.tick, {"field_6012", "tickCount"}, "I");
        lc::EnsureMethodID(env, g_aa121.player, &g_aa121.x, {"method_23317", "getX"}, "()D");
        lc::EnsureMethodID(env, g_aa121.player, &g_aa121.y, {"method_23318", "getY"}, "()D");
        lc::EnsureMethodID(env, g_aa121.player, &g_aa121.z, {"method_23321", "getZ"}, "()D");
        lc::EnsureMethodID(env, g_aa121.player, &g_aa121.eyeY, {"method_23320", "getEyeY"}, "()D");
        lc::EnsureMethodID(env, g_aa121.player, &g_aa121.alive, {"method_5805", "isAlive"}, "()Z");
        lc::EnsureMethodID(env, g_aa121.player, &g_aa121.usingItem, {"method_6115", "isUsingItem"}, "()Z");
        // Spectator filtering is optional; an unresolved mapping leaves the
        // alive/player filter in force.
        lc::EnsureMethodID(env, g_aa121.player, &g_aa121.isSpectator,
            {"method_7325", "isSpectator"}, "()Z");
        lc::EnsureMethodID(env, g_aa121.player, &g_aa121.health, {"method_6032", "getHealth"}, "()F");
        lc::EnsureMethodID(env, g_aa121.player, &g_aa121.absorption,
            {"method_6067", "getAbsorptionAmount"}, "()F");
        ResolveMainHandSwing121(env, g_aa121.player, g_aa121.swing);
        lc::EnsureMethodIDAnySig(env, g_aa121.player, &g_aa121.inventory,
            {"method_31548", "getInventory"},
            {"()Lnet/minecraft/class_1661;", "()Lnet/minecraft/world/entity/player/Inventory;"});
    }
    if (state) {
        lc::EnsureMethodIDAnySig(env, state, &g_aa121.stateBlock, {"method_26204", "getBlock"},
            {"()Lnet/minecraft/class_2248;", "()Lnet/minecraft/world/level/block/Block;"});
        lc::EnsureMethodID(env, state, &g_aa121.stateIsAir, {"method_26215", "isAir"}, "()Z");
        lc::EnsureMethodID(env, state, &g_aa121.stateIsReplaceable,
            {"method_45474", "canBeReplaced"}, "()Z");
        lc::EnsureMethodIDAnySig(env, state, &g_aa121.stateGetProperty,
            {"method_11654", "get", "getValue"},
            {"(Lnet/minecraft/class_2769;)Ljava/lang/Comparable;",
             "(Lnet/minecraft/world/level/block/state/properties/Property;)Ljava/lang/Comparable;"});
    }
    if (invCls) {
        lc::EnsureMethodID(env, invCls, &g_aa121.getSelectedSlot,
            {"method_67532", "getSelectedSlot"}, "()I");
        lc::EnsureFieldID(env, invCls, &g_aa121.selected, {"field_7545", "selectedSlot", "selected"}, "I");
        lc::EnsureMethodIDAnySig(env, invCls, &g_aa121.stack, {"method_5438", "getItem"},
            {"(I)Lnet/minecraft/class_1799;", "(I)Lnet/minecraft/world/item/ItemStack;"});
        lc::EnsureMethodID(env, invCls, &g_aa121.setSelectedSlot,
            {"method_61496", "setSelectedSlot"}, "(I)V");
    }
    if (stack) {
        lc::EnsureMethodIDAnySig(env, stack, &g_aa121.item, {"method_7909", "getItem"},
            {"()Lnet/minecraft/class_1792;", "()Lnet/minecraft/world/item/Item;"});
        lc::EnsureMethodID(env, stack, &g_aa121.stackEmpty, {"method_7960", "isEmpty"}, "()Z");
    }
    jclass onlyWorldCls = env->GetObjectClass(world);
    if (env->ExceptionCheck()) { env->ExceptionClear(); onlyWorldCls = nullptr; }
    if (onlyWorldCls) {
        lc::EnsureMethodID(env, onlyWorldCls, &g_aa121.entities,
            {"method_18112", "entitiesForRendering", "getEntities"}, "()Ljava/lang/Iterable;");
        lc::EnsureMethodIDAnySig(env, onlyWorldCls, &g_aa121.blockState,
            {"method_8320", "getBlockState"},
            {"(Lnet/minecraft/class_2338;)Lnet/minecraft/class_2680;",
             "(Lnet/minecraft/core/BlockPos;)Lnet/minecraft/world/level/block/state/BlockState;"});
        lc::EnsureMethodIDAnySig(env, onlyWorldCls, &g_aa121.otherEntities,
            {"method_8335", "getEntities"},
            {"(Lnet/minecraft/class_1297;Lnet/minecraft/class_238;)Ljava/util/List;",
             "(Lnet/minecraft/world/entity/Entity;Lnet/minecraft/world/phys/AABB;)Ljava/util/List;"});
        lc::EnsureMethodIDAnySig(env, onlyWorldCls, &g_aa121.worldKey,
            {"method_27983", "getRegistryKey", "dimension"},
            {"()Lnet/minecraft/class_5321;", "()Lnet/minecraft/resources/ResourceKey;"});
        env->DeleteLocalRef(onlyWorldCls);
    }
    jclass onlyModeCls = env->GetObjectClass(mode);
    if (env->ExceptionCheck()) { env->ExceptionClear(); onlyModeCls = nullptr; }
    if (onlyModeCls) {
        lc::EnsureMethodIDAnySig(env, onlyModeCls, &g_aa121.useBlock,
            {"method_2896", "useItemOn"},
            {"(Lnet/minecraft/class_746;Lnet/minecraft/class_1268;Lnet/minecraft/class_3965;)Lnet/minecraft/class_1269;",
             "(Lnet/minecraft/client/player/LocalPlayer;Lnet/minecraft/world/InteractionHand;Lnet/minecraft/world/phys/BlockHitResult;)Lnet/minecraft/world/InteractionResult;"});
        env->DeleteLocalRef(onlyModeCls);
    }
    if (keyCls) {
        lc::EnsureMethodIDAnySig(env, keyCls, &g_aa121.keyValue,
            {"method_29177", "getValue", "identifier", "location"},
            {"()Lnet/minecraft/class_2960;", "()Lnet/minecraft/resources/Identifier;",
             "()Lnet/minecraft/resources/ResourceLocation;"});
    }
    if (idCls) {
        lc::EnsureMethodID(env, idCls, &g_aa121.idText, {"toString"}, "()Ljava/lang/String;");
    }
    jclass integerCls = env->FindClass("java/lang/Integer");
    if (env->ExceptionCheck()) { env->ExceptionClear(); integerCls = nullptr; }
    if (integerCls) {
        lc::EnsureMethodID(env, integerCls, &g_aa121.intValue, {"intValue"}, "()I");
        env->DeleteLocalRef(integerCls);
    }
    jclass iterable = env->FindClass("java/lang/Iterable");
    if (env->ExceptionCheck()) { env->ExceptionClear(); iterable = nullptr; }
    jclass iterator = env->FindClass("java/util/Iterator");
    if (env->ExceptionCheck()) { env->ExceptionClear(); iterator = nullptr; }
    jclass list = env->FindClass("java/util/List");
    if (env->ExceptionCheck()) { env->ExceptionClear(); list = nullptr; }
    if (iterable) {
        lc::EnsureMethodID(env, iterable, &g_aa121.iterator, {"iterator"}, "()Ljava/util/Iterator;");
        env->DeleteLocalRef(iterable);
    }
    if (iterator) {
        lc::EnsureMethodID(env, iterator, &g_aa121.hasNext, {"hasNext"}, "()Z");
        lc::EnsureMethodID(env, iterator, &g_aa121.next, {"next"}, "()Ljava/lang/Object;");
        env->DeleteLocalRef(iterator);
    }
    if (list) {
        lc::EnsureMethodID(env, list, &g_aa121.listEmpty, {"isEmpty"}, "()Z");
        env->DeleteLocalRef(list);
    }
    if (state) env->DeleteLocalRef(state);
    if (items) env->DeleteLocalRef(items);
    if (blocks) env->DeleteLocalRef(blocks);
    if (dir) env->DeleteLocalRef(dir);
    if (stack) env->DeleteLocalRef(stack);
    if (handCls) env->DeleteLocalRef(handCls);
    if (invCls) env->DeleteLocalRef(invCls);
    if (anchorBlockCls) env->DeleteLocalRef(anchorBlockCls);
    if (keyCls) env->DeleteLocalRef(keyCls);
    if (idCls) env->DeleteLocalRef(idCls);
    const bool ok = g_aa121.player && g_aa121.pos && g_aa121.box && g_aa121.vec &&
        g_aa121.hit && g_aa121.stateClass && g_aa121.respawnAnchorItem &&
        g_aa121.glowstoneItem && g_aa121.respawnAnchorBlock && g_aa121.hand &&
        g_aa121.directions[AA_DIR_DOWN] && g_aa121.directions[AA_DIR_UP] &&
        g_aa121.directions[AA_DIR_NORTH] && g_aa121.directions[AA_DIR_SOUTH] &&
        g_aa121.directions[AA_DIR_WEST] && g_aa121.directions[AA_DIR_EAST] &&
        g_aa121.chargesProperty && g_aa121.tick && g_aa121.x && g_aa121.y &&
        g_aa121.z && g_aa121.eyeY && g_aa121.alive && g_aa121.usingItem &&
        g_aa121.health && g_aa121.absorption && g_aa121.swing.Ready(false) && g_aa121.inventory &&
        (g_aa121.getSelectedSlot || g_aa121.selected) && g_aa121.stack && g_aa121.item && g_aa121.stackEmpty &&
        (g_aa121.setSelectedSlot || g_aa121.selected) && g_aa121.stateBlock && g_aa121.stateIsAir &&
        g_aa121.stateGetProperty && g_aa121.intValue &&
        g_aa121.entities && g_aa121.blockState && g_aa121.otherEntities &&
        g_aa121.listEmpty && g_aa121.iterator && g_aa121.hasNext && g_aa121.next &&
        g_aa121.posCtor &&
        g_aa121.boxCtor && g_aa121.vecCtor && g_aa121.hitCtor && g_aa121.useBlock &&
        g_aa121.hitGetBlockPos && g_aa121.hitGetDirection && g_aa121.posEquals;
    if (ok && !g_aa121.stateIsReplaceable && !g_aa121.loggedReplaceable) {
        Log("AnchorAura: block-state replaceable query unavailable; only air cells can place anchors.");
        g_aa121.loggedReplaceable = true;
    }
    if (!ok && !g_aa121.loggedMappings) {
        Log("AnchorAura: required entity, block or item mappings unavailable; skipping actions.");
        g_aa121.loggedMappings = true;
    }
    g_aa121.ready = ok;
    return ok;
}

static bool AnchorAuraReadPosition121(JNIEnv* env, jobject entity, anchoraura::Position* out) {
    out->x = env->CallDoubleMethod(entity, g_aa121.x);
    if (env->ExceptionCheck()) { env->ExceptionClear(); return false; }
    out->y = env->CallDoubleMethod(entity, g_aa121.y);
    if (env->ExceptionCheck()) { env->ExceptionClear(); return false; }
    out->z = env->CallDoubleMethod(entity, g_aa121.z);
    if (env->ExceptionCheck()) { env->ExceptionClear(); return false; }
    return std::isfinite(out->x) && std::isfinite(out->y) && std::isfinite(out->z);
}

static bool AnchorAuraReadHealth121(JNIEnv* env, jobject entity, double* out) {
    const float hp = env->CallFloatMethod(entity, g_aa121.health);
    if (env->ExceptionCheck()) { env->ExceptionClear(); return false; }
    const float extra = env->CallFloatMethod(entity, g_aa121.absorption);
    if (env->ExceptionCheck()) { env->ExceptionClear(); return false; }
    *out = static_cast<double>(hp) + static_cast<double>(extra);
    return std::isfinite(*out) && *out > 0.0;
}

static double AnchorAuraExposure121(JNIEnv* env, jobject entity,
                                    const anchoraura::Position& explosion) {
    if (!entity || !g_aa121.seenPercent || !g_aa121.vec || !g_aa121.vecCtor) return -1.0;
    LocalFrame frame(env, 4);
    if (!frame.ok()) return -1.0;
    jobject point = env->NewObject(g_aa121.vec, g_aa121.vecCtor,
        explosion.x, explosion.y, explosion.z);
    if (env->ExceptionCheck() || !point) { env->ExceptionClear(); return -1.0; }
    const jfloat value = env->CallStaticFloatMethod(
        g_aa121.explosion, g_aa121.seenPercent, point, entity);
    if (env->ExceptionCheck()) { env->ExceptionClear(); return -1.0; }
    const double exposure = static_cast<double>(value);
    if (!std::isfinite(exposure)) return -1.0;
    return exposure < 0.0 ? 0.0 : (exposure > 1.0 ? 1.0 : exposure);
}

static void AnchorAuraDefense121(JNIEnv* env, jobject entity,
                                 autocrystal::Defense* out) {
    CombatFillDefense121(env, entity, g_aa121.player, g_aa121.defense, out, "AnchorAura");
}

static bool AnchorAuraExposurePair121(JNIEnv* env, jobject world, jobject self, jobject target,
                                      anchoraura::Candidate* candidate) {
    const double selfExposure = candidate->existing
        ? g_anchorRays121.Exposure(env, world, self, candidate->pos)
        : AnchorAuraExposure121(env, self, candidate->explosion);
    const double targetExposure = candidate->existing
        ? g_anchorRays121.Exposure(env, world, target, candidate->pos)
        : AnchorAuraExposure121(env, target, candidate->explosion);
    if (selfExposure < 0.0 || targetExposure < 0.0) {
        if (!g_aa121.loggedExposure) {
            Log("AnchorAura: the game's exposure call failed; skipping affected candidates.");
            g_aa121.loggedExposure = true;
        }
        return false;
    }
    candidate->exposureSelf = selfExposure;
    candidate->exposureTarget = targetExposure;
    return true;
}

static bool EnsureAnchorAuraEnvironmentAttribute121(JNIEnv* env, jobject world) {
    if (!env || !world) return false;
    if (!g_aa121.respawnAnchorWorksAttr) {
        const char* names[] = { "net.minecraft.world.attribute.EnvironmentAttributes", nullptr };
        jclass cls = LoadAutoCrystalClass121(env, names);
        if (cls) {
            jfieldID field = nullptr;
            lc::EnsureStaticFieldIDAnySig(env, cls, &field, {"RESPAWN_ANCHOR_WORKS"},
                {"Lnet/minecraft/world/attribute/EnvironmentAttribute;"});
            if (field) {
                jobject value = env->GetStaticObjectField(cls, field);
                if (env->ExceptionCheck()) { env->ExceptionClear(); value = nullptr; }
                if (value) {
                    g_aa121.respawnAnchorWorksAttr = env->NewGlobalRef(value);
                    if (env->ExceptionCheck()) { env->ExceptionClear(); g_aa121.respawnAnchorWorksAttr = nullptr; }
                    env->DeleteLocalRef(value);
                }
            }
            env->DeleteLocalRef(cls);
        }
    }
    if (!g_aa121.environmentAttributes) {
        jclass worldCls = env->GetObjectClass(world);
        if (env->ExceptionCheck()) { env->ExceptionClear(); worldCls = nullptr; }
        if (worldCls) {
            lc::EnsureMethodID(env, worldCls, &g_aa121.environmentAttributes,
                {"environmentAttributes"}, "()Lnet/minecraft/world/attribute/EnvironmentAttributeSystem;");
            env->DeleteLocalRef(worldCls);
        }
    }
    if (!g_aa121.envDimensionValue) {
        const char* names[] = {
            "net.minecraft.world.attribute.EnvironmentAttributeSystem",
            "net.minecraft.world.attribute.EnvironmentAttributeReader", nullptr };
        jclass cls = LoadAutoCrystalClass121(env, names);
        if (cls) {
            lc::EnsureMethodID(env, cls, &g_aa121.envDimensionValue,
                {"getDimensionValue"}, "(Lnet/minecraft/world/attribute/EnvironmentAttribute;)Ljava/lang/Object;");
            env->DeleteLocalRef(cls);
        }
    }
    if (!g_aa121.booleanValue) {
        jclass boolCls = env->FindClass("java/lang/Boolean");
        if (env->ExceptionCheck()) { env->ExceptionClear(); boolCls = nullptr; }
        if (boolCls) {
            lc::EnsureMethodID(env, boolCls, &g_aa121.booleanValue, {"booleanValue"}, "()Z");
            env->DeleteLocalRef(boolCls);
        }
    }
    return g_aa121.respawnAnchorWorksAttr && g_aa121.environmentAttributes &&
        g_aa121.envDimensionValue && g_aa121.booleanValue;
}

static int AnchorAuraExplosiveDimension121(JNIEnv* env, jobject world, std::string* dimensionOut) {
    if (dimensionOut) dimensionOut->clear();
    if (!env || !world) return -1;
    LocalFrame frame(env, 32);
    if (!frame.ok()) return -1;
    // 26.x exposes vanilla's exact rule through EnvironmentAttributes:
    // RESPAWN_ANCHOR_WORKS=true sets spawn instead of exploding. Query it
    // independently of the dimension-id mappings so a missing id lookup does
    // not disable the exact rule.
    if (EnsureAnchorAuraEnvironmentAttribute121(env, world)) {
        jobject attributes = env->CallObjectMethod(world, g_aa121.environmentAttributes);
        if (env->ExceptionCheck()) { env->ExceptionClear(); attributes = nullptr; }
        if (attributes) {
            jobject value = env->CallObjectMethod(attributes, g_aa121.envDimensionValue,
                g_aa121.respawnAnchorWorksAttr);
            if (env->ExceptionCheck()) { env->ExceptionClear(); value = nullptr; }
            if (value) {
                const jboolean works = env->CallBooleanMethod(value, g_aa121.booleanValue);
                const bool ok = !env->ExceptionCheck();
                if (!ok) env->ExceptionClear();
                env->DeleteLocalRef(value);
                if (ok) return works == JNI_TRUE ? 0 : 1;
            }
            env->DeleteLocalRef(attributes);
        }
    } else if (!g_aa121.loggedAttributeFallback) {
        Log("AnchorAura: respawn-anchor environment attribute unavailable; using dimension id fallback.");
        g_aa121.loggedAttributeFallback = true;
    }
    // Fallback: dimension id, best-effort for the log string too. Only the
    // vanilla Overworld and End explode anchors when the attribute is missing;
    // unknown/custom dimensions stay idle rather than wasting anchors.
    if (!g_aa121.worldKey || !g_aa121.keyValue || !g_aa121.idText) return -1;
    jobject key = env->CallObjectMethod(world, g_aa121.worldKey);
    if (env->ExceptionCheck() || !key) { env->ExceptionClear(); return -1; }
    jobject id = env->CallObjectMethod(key, g_aa121.keyValue);
    if (env->ExceptionCheck() || !id) { env->ExceptionClear(); return -1; }
    jstring idStr = static_cast<jstring>(env->CallObjectMethod(id, g_aa121.idText));
    if (env->ExceptionCheck() || !idStr) { env->ExceptionClear(); return -1; }
    const std::string dimension = lc::Utf8FromJString(env, idStr);
    if (env->ExceptionCheck()) { env->ExceptionClear(); return -1; }
    if (dimension.empty()) return -1;
    if (dimensionOut) *dimensionOut = dimension;
    return anchoraura::IsExplosiveDimension(dimension.c_str()) ? 1 : 0;
}

static bool AnchorAuraProbeCell121(JNIEnv* env, jobject world, int x, int y, int z,
                                   AnchorAuraCellProbe* out) {
    *out = AnchorAuraCellProbe();
    if (!env || !world || !g_aa121.pos || !g_aa121.blockState || !g_aa121.stateBlock ||
        !g_aa121.stateIsAir || !g_aa121.respawnAnchorBlock) {
        return false;
    }
    LocalFrame frame(env, 16);
    if (!frame.ok()) return false;
    jobject pos = env->NewObject(g_aa121.pos, g_aa121.posCtor, x, y, z);
    if (env->ExceptionCheck() || !pos) { env->ExceptionClear(); return false; }
    jobject state = env->CallObjectMethod(world, g_aa121.blockState, pos);
    if (env->ExceptionCheck() || !state) { env->ExceptionClear(); return false; }
    jobject block = env->CallObjectMethod(state, g_aa121.stateBlock);
    if (env->ExceptionCheck() || !block) { env->ExceptionClear(); return false; }
    const bool anchor = env->IsSameObject(block, g_aa121.respawnAnchorBlock) == JNI_TRUE;
    if (env->ExceptionCheck()) { env->ExceptionClear(); return false; }
    out->ok = true;
    if (anchor) {
        out->anchor = true;
        jobject property = env->CallObjectMethod(state, g_aa121.stateGetProperty,
            g_aa121.chargesProperty);
        if (env->ExceptionCheck() || !property) {
            env->ExceptionClear(); out->ok = false; return false;
        }
        const jint charges = env->CallIntMethod(property, g_aa121.intValue);
        if (env->ExceptionCheck()) {
            env->ExceptionClear(); out->ok = false; return false;
        }
        if (charges < 0 || charges > anchoraura::MAX_CHARGES) {
            out->ok = false; return false;
        }
        out->charges = static_cast<int>(charges);
        return true;
    }
    const jboolean air = env->CallBooleanMethod(state, g_aa121.stateIsAir);
    if (env->ExceptionCheck()) { env->ExceptionClear(); out->ok = false; return false; }
    out->air = air == JNI_TRUE;
    bool replaceable = out->air;
    if (!out->air && g_aa121.stateIsReplaceable) {
        const jboolean value = env->CallBooleanMethod(state, g_aa121.stateIsReplaceable);
        if (env->ExceptionCheck()) { env->ExceptionClear(); out->ok = false; return false; }
        replaceable = value == JNI_TRUE;
    }
    out->replaceable = replaceable;
    return true;
}

static jobject AnchorAuraCellBox121(JNIEnv* env, int x, int y, int z) {
    jobject box = env->NewObject(g_aa121.box, g_aa121.boxCtor,
        double(x), double(y), double(z), x + 1.0, y + 1.0, z + 1.0);
    if (env->ExceptionCheck()) { env->ExceptionClear(); return nullptr; }
    return box;
}

// 1 = no entity in the cell box, 0 = occupied, -1 = JNI failure.
static int AnchorAuraCellFree121(JNIEnv* env, jobject world, int x, int y, int z) {
    if (!env || !world || !g_aa121.box || !g_aa121.otherEntities || !g_aa121.listEmpty) return -1;
    LocalFrame frame(env, 16);
    if (!frame.ok()) return -1;
    jobject box = AnchorAuraCellBox121(env, x, y, z);
    if (!box) return -1;
    jobject occupants = env->CallObjectMethod(world, g_aa121.otherEntities, nullptr, box);
    if (env->ExceptionCheck() || !occupants) { env->ExceptionClear(); return -1; }
    const jboolean empty = env->CallBooleanMethod(occupants, g_aa121.listEmpty);
    if (env->ExceptionCheck()) { env->ExceptionClear(); return -1; }
    return empty == JNI_TRUE ? 1 : 0;
}

static bool AnchorAuraFindPlaceTarget121(JNIEnv* env, jobject world, jobject self,
                                         const anchoraura::Position& eyes,
                                         int x, int y, int z, double placeRange,
                                         AnchorAuraPlaceTarget* out) {
    *out = AnchorAuraPlaceTarget();
    const int freeBox = AnchorAuraCellFree121(env, world, x, y, z);
    if (freeBox != 1) return false;
    const double reachSq = placeRange * placeRange;
    const bool haveRays = g_anchorRays121.Ensure(env, world, g_aa121, g_aa121.player);
    struct FaceOrder { int index; double distSq; double hitX, hitY, hitZ; };
    FaceOrder candidates[AA_DIR_COUNT];
    int count = 0;
    for (int i = 0; i < AA_DIR_COUNT; ++i) {
        const AnchorAuraSupportFace& face = kAASupportFaces[i];
        // The clicked face points opposite the offset to its support.
        if ((eyes.x - x - .5) * face.dx + (eyes.y - y - .5) * face.dy +
            (eyes.z - z - .5) * face.dz >= .5) continue;
        const double hitX = x + 0.5 + face.dx * 0.5;
        const double hitY = y + 0.5 + face.dy * 0.5;
        const double hitZ = z + 0.5 + face.dz * 0.5;
        const anchoraura::Position hitPoint = { hitX, hitY, hitZ };
        const double distSq = autocrystal::DistanceSquared(eyes, hitPoint);
        if (distSq > reachSq) continue;
        candidates[count++] = FaceOrder{ i, distSq, hitX, hitY, hitZ };
    }
    // Try UP first when flat-ground distance is competitive, otherwise nearest face.
    std::sort(candidates, candidates + count,
        [](const FaceOrder& a, const FaceOrder& b) {
            if (a.index == 0 && b.index != 0) return a.distSq <= b.distSq + 0.25;
            if (b.index == 0 && a.index != 0) return !(b.distSq <= a.distSq + 0.25);
            return a.distSq < b.distSq;
        });
    for (int k = 0; k < count; ++k) {
        const AnchorAuraSupportFace& face = kAASupportFaces[candidates[k].index];
        const int sx = x + face.dx, sy = y + face.dy, sz = z + face.dz;
        AnchorAuraCellProbe support;
        if (!AnchorAuraProbeCell121(env, world, sx, sy, sz, &support)) {
            return false;
        }
        if (!support.ok || support.anchor || support.air || support.replaceable) continue;
        if (haveRays) {
            jobject direction = g_aa121.directions[face.face];
            if (!direction) continue;
            LocalFrame frame(env, 8);
            if (!frame.ok()) return false;
            jobject supportPos = env->NewObject(g_aa121.pos, g_aa121.posCtor, sx, sy, sz);
            if (env->ExceptionCheck() || !supportPos) { env->ExceptionClear(); continue; }
            const anchoraura::Position hitPoint = {
                candidates[k].hitX, candidates[k].hitY, candidates[k].hitZ };
            if (!g_anchorRays121.CanHitBlockFace(env, world, self, g_aa121, eyes,
                    hitPoint, placeRange, supportPos, direction)) {
                continue;
            }
        }
        out->supportX = sx;
        out->supportY = sy;
        out->supportZ = sz;
        out->faceIndex = face.face;
        out->hitX = candidates[k].hitX;
        out->hitY = candidates[k].hitY;
        out->hitZ = candidates[k].hitZ;
        return true;
    }
    return false;
}

static int AnchorAuraReadSelectedSlot121(JNIEnv* env, jobject inventory) {
    if (!g_aa121.getSelectedSlot && !g_aa121.selected) return -1;
    const jint slot = g_aa121.getSelectedSlot
        ? env->CallIntMethod(inventory, g_aa121.getSelectedSlot)
        : env->GetIntField(inventory, g_aa121.selected);
    if (env->ExceptionCheck()) { env->ExceptionClear(); return -1; }
    return slot;
}

static bool AnchorAuraReadInventory121(JNIEnv* env, jobject inventory,
                                       AnchorAuraHotbar* out) {
    *out = AnchorAuraHotbar();
    if (!env || !inventory || !g_aa121.stack || !g_aa121.item ||
        !g_aa121.respawnAnchorItem || !g_aa121.glowstoneItem) {
        return false;
    }
    const int selected = AnchorAuraReadSelectedSlot121(env, inventory);
    if (selected < 0 || selected >= 9) return false;
    out->selected = static_cast<int>(selected);
    for (int slot = 0; slot < 9; ++slot) {
        jobject stack = env->CallObjectMethod(inventory, g_aa121.stack, slot);
        if (env->ExceptionCheck() || !stack) {
            env->ExceptionClear();
            if (stack) env->DeleteLocalRef(stack);
            return false;
        }
        bool empty = false;
        if (g_aa121.stackEmpty) {
            const jboolean value = env->CallBooleanMethod(stack, g_aa121.stackEmpty);
            if (env->ExceptionCheck()) {
                env->ExceptionClear(); env->DeleteLocalRef(stack); return false;
            }
            empty = value == JNI_TRUE;
        }
        jobject item = env->CallObjectMethod(stack, g_aa121.item);
        if (env->ExceptionCheck() || !item) {
            env->ExceptionClear();
            if (item) env->DeleteLocalRef(item);
            env->DeleteLocalRef(stack);
            return false;
        }
        const bool anchor = env->IsSameObject(item, g_aa121.respawnAnchorItem) == JNI_TRUE;
        if (env->ExceptionCheck()) {
            env->ExceptionClear(); env->DeleteLocalRef(item); env->DeleteLocalRef(stack); return false;
        }
        const bool glowstone = env->IsSameObject(item, g_aa121.glowstoneItem) == JNI_TRUE;
        if (env->ExceptionCheck()) {
            env->ExceptionClear(); env->DeleteLocalRef(item); env->DeleteLocalRef(stack); return false;
        }
        env->DeleteLocalRef(item);
        env->DeleteLocalRef(stack);
        if (anchor) {
            out->haveAnchor = true;
            if (out->anchorSlot < 0 || slot == out->selected) out->anchorSlot = slot;
        }
        if (glowstone) {
            out->haveGlowstone = true;
            if (out->glowstoneSlot < 0 || slot == out->selected) out->glowstoneSlot = slot;
        } else if (!empty) {
            out->haveDetonator = true;
            if (out->detonatorSlot < 0 || slot == out->selected) out->detonatorSlot = slot;
        }
    }
    return true;
}

static bool AnchorAuraSlotMatches121(JNIEnv* env, jobject inventory, int slot,
                                     anchoraura::Action action) {
    if (!env || !inventory || slot < 0 || slot >= 9 || !g_aa121.stack || !g_aa121.item) return false;
    LocalFrame frame(env, 8);
    if (!frame.ok()) return false;
    jobject stack = env->CallObjectMethod(inventory, g_aa121.stack, slot);
    if (env->ExceptionCheck() || !stack) { env->ExceptionClear(); return false; }
    if (g_aa121.stackEmpty) {
        const jboolean empty = env->CallBooleanMethod(stack, g_aa121.stackEmpty);
        if (env->ExceptionCheck()) { env->ExceptionClear(); return false; }
        if (empty == JNI_TRUE) return false;
    }
    jobject item = env->CallObjectMethod(stack, g_aa121.item);
    if (env->ExceptionCheck() || !item) { env->ExceptionClear(); return false; }
    const bool isAnchor = env->IsSameObject(item, g_aa121.respawnAnchorItem) == JNI_TRUE;
    if (env->ExceptionCheck()) { env->ExceptionClear(); return false; }
    const bool isGlowstone = env->IsSameObject(item, g_aa121.glowstoneItem) == JNI_TRUE;
    if (env->ExceptionCheck()) { env->ExceptionClear(); return false; }
    if (action == anchoraura::PLACE) return isAnchor;
    if (action == anchoraura::CHARGE) return isGlowstone;
    if (action == anchoraura::DETONATE) return !isGlowstone;
    return false;
}

static bool AnchorAuraSetSelectedSlot121(JNIEnv* env, jobject self, jobject inventory,
                                         int expectedCurrent, int slot, long long tick,
                                         long long* executedTickOut = nullptr,
                                         bool allowWhenPaused = false,
                                         bool* inFlightOut = nullptr) {
    if (executedTickOut) *executedTickOut = -1;
    if (inFlightOut) *inFlightOut = false;
    if (!env || !self || !inventory || slot < 0 || slot >= 9 ||
        (!g_aa121.setSelectedSlot && !g_aa121.selected)) return false;
    ClientSlotAction121 request;
    request.player = self;
    request.mode = nullptr;
    request.modeField = nullptr;
    request.inventory = inventory;
    request.setSelectedSlot = g_aa121.setSelectedSlot;
    request.getSelectedSlot = g_aa121.getSelectedSlot;
    request.selectedSlotField = g_aa121.selected;
    request.usingItem = g_aa121.usingItem;
    request.expectedCurrentSlot = expectedCurrent;
    request.wantedSlot = slot;
    request.expectedTick = tick >= 0 ? tick : -1;
    request.allowWhenPaused = allowWhenPaused;
    ClientCombatOutcome121 outcome;
    const ClientActionResult121 result = SubmitClientSlotAction121(env, request, &outcome);
    if (result != CLIENT_ACTION_ACCEPTED && result != CLIENT_ACTION_IN_FLIGHT)
        return false;
    if (inFlightOut) *inFlightOut = result == CLIENT_ACTION_IN_FLIGHT;
    ObserveExclusiveResource(lc::ExclusiveResource::Hotbar, lc::ExclusiveOwner::AnchorAura);
    if (executedTickOut) *executedTickOut = outcome.executedTick;
    return true;
}

static anchoraura::PendingSelectResult AnchorAuraObservePendingSelectUnavailable121(
    long long tick) {
    if (!g_aaTx.selectPending) return anchoraura::PENDING_SELECT_NONE;
    return anchoraura::ObservePendingSelect(g_aaTx, -1, tick >= 0 ? tick : 0,
        anchoraura::SELECT_IN_FLIGHT_MAX_TICKS,
        static_cast<unsigned long long>(GetTickCount64()));
}

static AnchorAuraRestoreResult AnchorAuraRestoreSlotFromInventory121(
    JNIEnv* env, jobject self, jobject inventory, long long tick,
    long long* executedTickOut = nullptr) {
    if (executedTickOut) *executedTickOut = -1;
    if (!g_aaTx.Pending() || !g_aaTx.swapped) return AA_RESTORE_NOT_OWNED;
    if (g_aaTx.originalSlot < 0 || g_aaTx.originalSlot >= 9 ||
        g_aaTx.managedSlot < 0 || g_aaTx.managedSlot >= 9) {
        return AA_RESTORE_NOT_OWNED;
    }
    if (g_aaTx.selectPending) {
        const anchoraura::PendingSelectResult expired =
            AnchorAuraObservePendingSelectUnavailable121(tick);
        if (expired == anchoraura::PENDING_SELECT_USER_CHANGED ||
            expired == anchoraura::PENDING_SELECT_TIMED_OUT) {
            return AA_RESTORE_NOT_OWNED;
        }
    }
    if (!env || !self || !inventory || !g_aa121.ready || (!g_aa121.setSelectedSlot && !g_aa121.selected)) {
        return g_aaTx.selectPending ? AA_RESTORE_PENDING_SELECT : AA_RESTORE_RETRY;
    }
    // Re-read the live selection immediately before the restore write; a slot
    // the player changed is theirs to keep.
    const int current = AnchorAuraReadSelectedSlot121(env, inventory);
    if (current < 0) {
        if (g_aaTx.selectPending) {
            const anchoraura::PendingSelectResult observed =
                AnchorAuraObservePendingSelectUnavailable121(tick);
            if (observed == anchoraura::PENDING_SELECT_USER_CHANGED ||
                observed == anchoraura::PENDING_SELECT_TIMED_OUT) {
                return AA_RESTORE_NOT_OWNED;
            }
            return AA_RESTORE_PENDING_SELECT;
        }
        return AA_RESTORE_RETRY;
    }
    if (g_aaTx.selectPending) {
        const anchoraura::PendingSelectResult observed =
            anchoraura::ObservePendingSelect(g_aaTx, current, tick >= 0 ? tick : 0,
                anchoraura::SELECT_IN_FLIGHT_MAX_TICKS,
                static_cast<unsigned long long>(GetTickCount64()));
        if (observed == anchoraura::PENDING_SELECT_WAIT)
            return AA_RESTORE_PENDING_SELECT;
        if (observed == anchoraura::PENDING_SELECT_USER_CHANGED ||
            observed == anchoraura::PENDING_SELECT_TIMED_OUT)
            return AA_RESTORE_NOT_OWNED;
    }
    if (current != g_aaTx.managedSlot) return AA_RESTORE_NOT_OWNED;
    if (!AnchorAuraSetSelectedSlot121(env, self, inventory, current,
            g_aaTx.originalSlot, tick, executedTickOut, true)) {
        return AA_RESTORE_RETRY;
    }
    return AA_RESTORE_RESTORED;
}

static AnchorAuraRestoreResult AnchorAuraTryRestoreSlot121(
    JNIEnv* env, long long tick, long long* executedTickOut) {
    if (executedTickOut) *executedTickOut = -1;
    if (!g_aaTx.Pending() || !g_aaTx.swapped) return AA_RESTORE_NOT_OWNED;
    if (g_aaTx.phase == anchoraura::TX_RESTORE_SETTLE) return AA_RESTORE_RESTORED;
    if (g_aaTx.selectPending) {
        const anchoraura::PendingSelectResult expired =
            AnchorAuraObservePendingSelectUnavailable121(tick);
        if (expired == anchoraura::PENDING_SELECT_USER_CHANGED ||
            expired == anchoraura::PENDING_SELECT_TIMED_OUT) {
            return AA_RESTORE_NOT_OWNED;
        }
    }
    if (!env) return g_aaTx.selectPending ? AA_RESTORE_PENDING_SELECT : AA_RESTORE_RETRY;
    if (!g_aa121.ready || !g_aa121.inventory || (!g_aa121.setSelectedSlot && !g_aa121.selected)) {
        return g_aaTx.selectPending ? AA_RESTORE_PENDING_SELECT : AA_RESTORE_RETRY;
    }
    if (!g_mcInstance || !g_playerField_121) {
        return g_aaTx.selectPending ? AA_RESTORE_PENDING_SELECT : AA_RESTORE_RETRY;
    }
    LocalFrame frame(env, 8);
    if (!frame.ok()) return g_aaTx.selectPending ? AA_RESTORE_PENDING_SELECT : AA_RESTORE_RETRY;
    jobject self = env->GetObjectField(g_mcInstance, g_playerField_121);
    if (env->ExceptionCheck() || !self) {
        env->ExceptionClear();
        return g_aaTx.selectPending ? AA_RESTORE_PENDING_SELECT : AA_RESTORE_RETRY;
    }
    jobject inventory = env->CallObjectMethod(self, g_aa121.inventory);
    if (env->ExceptionCheck() || !inventory) {
        env->ExceptionClear();
        return g_aaTx.selectPending ? AA_RESTORE_PENDING_SELECT : AA_RESTORE_RETRY;
    }
    long long effectiveTick = tick;
    if (effectiveTick < 0 && g_aa121.tick) {
        const jint liveTick = env->GetIntField(self, g_aa121.tick);
        if (env->ExceptionCheck()) env->ExceptionClear();
        else if (liveTick >= 0) effectiveTick = static_cast<long long>(liveTick);
    }
    return AnchorAuraRestoreSlotFromInventory121(env, self, inventory, effectiveTick,
        executedTickOut);
}

// Best-effort client-thread restore for cache teardown / exhausted retries. It
// still refuses to overwrite a slot the player changed, and never writes the
// hotbar from the scanning worker.
static bool AnchorAuraRestoreSlotDirect121(JNIEnv* env) {
    if (!env || !g_mcInstance || !g_playerField_121 || !g_aa121.inventory ||
        (!g_aa121.setSelectedSlot && !g_aa121.selected)) return false;
    if (!g_aaTx.Pending() || !g_aaTx.swapped) return false;
    if (g_aaTx.originalSlot < 0 || g_aaTx.originalSlot >= 9 ||
        g_aaTx.managedSlot < 0 || g_aaTx.managedSlot >= 9) return false;
    LocalFrame frame(env, 8);
    if (!frame.ok()) return false;
    jobject self = env->GetObjectField(g_mcInstance, g_playerField_121);
    if (env->ExceptionCheck() || !self) { env->ExceptionClear(); return false; }
    jobject inventory = env->CallObjectMethod(self, g_aa121.inventory);
    if (env->ExceptionCheck() || !inventory) { env->ExceptionClear(); return false; }
    const int current = AnchorAuraReadSelectedSlot121(env, inventory);
    if (g_aaTx.selectPending) {
        const anchoraura::PendingSelectResult observed =
            anchoraura::ObservePendingSelect(g_aaTx, current, 0,
                anchoraura::SELECT_IN_FLIGHT_MAX_TICKS,
                static_cast<unsigned long long>(GetTickCount64()));
        if (observed != anchoraura::PENDING_SELECT_OBSERVED) return false;
    }
    if (current != g_aaTx.managedSlot) return false;
    return AnchorAuraSetSelectedSlot121(env, self, inventory, current,
        g_aaTx.originalSlot, -1, nullptr, true);
}

static bool AnchorAuraAbandonAfterRestoreFailure121(JNIEnv* env) {
    // A committed select wait is not a failed restore attempt.
    if (g_aaTx.selectPending) return false;
    if (!anchoraura::NoteRestoreFailure(g_aaTx)) return false;
    AnchorAuraRestoreSlotDirect121(env);
    Log("AnchorAura: slot restore failed repeatedly; releasing hotbar ownership.");
    g_aaTx.Reset();
    g_aaPending.Reset();
    g_aaPlan.Reset();
    g_aaSeq.Reset();
    SetAnchorAuraBusy121(false);
    g_exclusiveArbiter.Release(lc::ExclusiveResource::Hotbar, lc::ExclusiveOwner::AnchorAura);
    g_exclusiveArbiter.Release(lc::ExclusiveResource::UseItem, lc::ExclusiveOwner::AnchorAura);
    return true;
}

static void AnchorAuraCancelPaused121(JNIEnv* env) {
    g_aaLook121.Release(env);
    if (g_aaTx.Pending() && g_aaTx.swapped) {
        const bool pendingSelect = g_aaTx.selectPending;
        const AnchorAuraRestoreResult result = AnchorAuraTryRestoreSlot121(env);
        if (result == AA_RESTORE_PENDING_SELECT ||
            (pendingSelect && result == AA_RESTORE_RETRY)) {
            // The committed select has not written yet; keep the transaction
            // and hotbar ownership until the slot change can be observed.
            g_aaPending.Reset();
            g_aaPlan.Reset();
            g_aaSeq.Reset();
            SetAnchorAuraBusy121(true);
            return;
        }
        if (result == AA_RESTORE_RETRY) {
            anchoraura::RequireRestore(g_aaTx);
            if (AnchorAuraAbandonAfterRestoreFailure121(env)) return;
            g_aaPending.Reset();
            g_aaPlan.Reset();
            g_aaSeq.Reset();
            SetAnchorAuraBusy121(true);
            return;
        }
    }
    g_aaTx.Reset();
    g_aaPending.Reset();
    g_aaPlan.Reset();
    g_aaSeq.Reset();
    SetAnchorAuraBusy121(false);
    g_exclusiveArbiter.Release(lc::ExclusiveResource::Hotbar, lc::ExclusiveOwner::AnchorAura);
    g_exclusiveArbiter.Release(lc::ExclusiveResource::UseItem, lc::ExclusiveOwner::AnchorAura);
}

enum AnchorAuraUseResult {
    AA_USE_OK = 0,
    AA_USE_WAIT,       // transient: rotation pending, tick advanced, JNI/screen race
    AA_USE_REJECTED    // server/local use rejected, or the live cell is no longer the planned one
};

static AnchorAuraUseResult AnchorAuraExecuteUse121(JNIEnv* env, jobject self, jobject world, jobject mode,
                                                   jobject inventory, const Config& cfg, long long tick,
                                                   CombatLookScope121& lookScope,
                                                   long long* actionTickOut) {
    if (actionTickOut) *actionTickOut = -1;
    lookScope.status = "planned slot or cell changed";
    if (!g_aaPlan.active) return AA_USE_REJECTED;
    if (!CombatSameTick121(env, self, tick)) return AA_USE_WAIT;
    const anchoraura::Action action = g_aaPlan.action;
    const anchoraura::BlockPosition pos = g_aaPlan.pos;
    const int liveSelected = AnchorAuraReadSelectedSlot121(env, inventory);
    if (liveSelected != g_aaPlan.slot) return AA_USE_WAIT;
    if (!AnchorAuraSlotMatches121(env, inventory, g_aaPlan.slot, action)) return AA_USE_REJECTED;
    AnchorAuraCellProbe cell;
    if (!AnchorAuraProbeCell121(env, world, pos.x, pos.y, pos.z, &cell)) return AA_USE_WAIT;
    if (!cell.ok) return AA_USE_WAIT;
    // The local player may have moved or taken damage while the hotbar swap settled.
    lookScope.status = "live player position unavailable";
    anchoraura::Actor currentSelf;
    if (!AnchorAuraReadPosition121(env, self, &currentSelf.feet)) return AA_USE_WAIT;
    currentSelf.eyes = currentSelf.feet;
    currentSelf.eyes.y = env->CallDoubleMethod(self, g_aa121.eyeY);
    if (env->ExceptionCheck() || !std::isfinite(currentSelf.eyes.y)) {
        env->ExceptionClear();
        return AA_USE_WAIT;
    }
    const double reach = action == anchoraura::PLACE ? cfg.anchorAuraPlaceRange : cfg.anchorAuraBreakRange;
    int clickX = pos.x, clickY = pos.y, clickZ = pos.z;
    // Existing anchors use the same top-face point Viable() measures distance to.
    double hitX = pos.x + 0.5, hitY = pos.y + 1.0, hitZ = pos.z + 0.5;
    int faceIndex = AA_DIR_UP;
    if (action == anchoraura::PLACE) {
        if (cell.anchor || !(cell.air || cell.replaceable)) return AA_USE_REJECTED;
        if (g_aaPlan.latchedPlace) {
            clickX = g_aaPlan.supportX;
            clickY = g_aaPlan.supportY;
            clickZ = g_aaPlan.supportZ;
            faceIndex = g_aaPlan.faceIndex;
            hitX = g_aaPlan.hitX;
            hitY = g_aaPlan.hitY;
            hitZ = g_aaPlan.hitZ;
            AnchorAuraCellProbe support;
            if (!AnchorAuraProbeCell121(env, world, clickX, clickY, clickZ, &support))
                return AA_USE_WAIT;
            if (!support.ok || support.anchor || support.air || support.replaceable) {
                lookScope.status = "latched support block changed";
                return AA_USE_REJECTED;
            }
        } else {
            AnchorAuraPlaceTarget place;
            if (!AnchorAuraFindPlaceTarget121(env, world, self, currentSelf.eyes,
                    pos.x, pos.y, pos.z, reach, &place)) {
                lookScope.status = "no visible reachable support face";
                return AA_USE_REJECTED;
            }
            clickX = place.supportX;
            clickY = place.supportY;
            clickZ = place.supportZ;
            faceIndex = place.faceIndex;
            hitX = place.hitX;
            hitY = place.hitY;
            hitZ = place.hitZ;
        }
    } else if (action == anchoraura::CHARGE) {
        if (!cell.anchor || cell.charges != 0) return AA_USE_REJECTED;
        g_aaPlan.previousCharges = cell.charges;
    } else if (action == anchoraura::DETONATE) {
        if (!cell.anchor || cell.charges <= 0) return AA_USE_REJECTED;
        g_aaPlan.previousCharges = cell.charges;
    } else {
        return AA_USE_REJECTED;
    }
    const anchoraura::Position hitPoint = {hitX, hitY, hitZ};
    if (autocrystal::DistanceSquared(currentSelf.eyes, hitPoint) > reach * reach) {
        lookScope.status = "live reach exceeded";
        return AA_USE_REJECTED;
    }
    if (action == anchoraura::DETONATE) {
        if (!AnchorAuraReadHealth121(env, self, &currentSelf.health)) {
            lookScope.status = "live health unavailable";
            return AA_USE_WAIT;
        }
        anchoraura::Candidate live;
        live.explosion = {pos.x + 0.5, pos.y + 0.5, pos.z + 0.5};
        live.exposureSelf = g_anchorRays121.Exposure(env, world, self, pos);
        if (live.exposureSelf < 0.0) {
            lookScope.status = "live exposure unavailable";
            return AA_USE_WAIT;
        }
        AnchorAuraDefense121(env, self, &currentSelf.defense);
        const double damage = anchoraura::SelfDamage(live, currentSelf);
        // Meteor's AnchorAura applies max-self only when anti-suicide is on.
        if (cfg.anchorAuraAntiSuicide &&
            (damage > cfg.anchorAuraMaxSelfDamage || damage >= currentSelf.health)) {
            lookScope.status = "live self damage exceeded";
            return AA_USE_REJECTED;
        }
    }
    jobject direction = g_aa121.directions[faceIndex];
    if (!direction) return AA_USE_WAIT;
    LocalFrame frame(env, 24);
    if (!frame.ok()) return AA_USE_WAIT;
    jobject blockPos = env->NewObject(g_aa121.pos, g_aa121.posCtor, clickX, clickY, clickZ);
    if (env->ExceptionCheck() || !blockPos) { env->ExceptionClear(); return AA_USE_WAIT; }
    {
        LockGuard configGuard(g_configMutex);
        if (!g_config.anchorAuraEnabled ||
            g_config.anchorAuraRotate != cfg.anchorAuraRotate ||
            g_config.anchorAuraRotationMode != cfg.anchorAuraRotationMode ||
            g_config.anchorAuraMaxRotationDegrees != cfg.anchorAuraMaxRotationDegrees ||
            g_config.anchorAuraAntiSuicide != cfg.anchorAuraAntiSuicide ||
            g_config.anchorAuraMaxSelfDamage != cfg.anchorAuraMaxSelfDamage) {
            return AA_USE_WAIT;
        }
    }
    if (!g_hwnd || GetForegroundWindow() != g_hwnd || IsWorldTransitionActive()) return AA_USE_WAIT;
    bool screenRead = false;
    if (GetCurrentScreenObject(env, g_mcInstance, &screenRead) || !screenRead) return AA_USE_WAIT;
    const jboolean usingItem = env->CallBooleanMethod(self, g_aa121.usingItem);
    if (env->ExceptionCheck() || usingItem) { env->ExceptionClear(); return AA_USE_WAIT; }
    if (!CombatRotateTowards121(env, self, lookScope, cfg.anchorAuraRotate,
            cfg.anchorAuraRotationMode, cfg.anchorAuraMaxRotationDegrees,
            currentSelf.eyes, hitPoint, tick)) return AA_USE_WAIT;
    if (!g_anchorRays121.Ensure(env, world, g_aa121, g_aa121.player)) return AA_USE_WAIT;
    jobject hit = g_anchorRays121.Click(env, world, self, g_aa121, currentSelf.eyes,
        lookScope.look.rotation.current, reach, blockPos, action == anchoraura::PLACE ? direction : nullptr);
    if (!hit) {
        lookScope.status = "raycast missed planned anchor or face";
        return AA_USE_REJECTED;
    }
    if (!CombatSameTick121(env, self, tick)) return AA_USE_WAIT;
    {
        LockGuard configGuard(g_configMutex);
        if (!g_config.anchorAuraEnabled ||
            g_config.anchorAuraRotate != cfg.anchorAuraRotate ||
            g_config.anchorAuraRotationMode != cfg.anchorAuraRotationMode ||
            g_config.anchorAuraMaxRotationDegrees != cfg.anchorAuraMaxRotationDegrees ||
            g_config.anchorAuraAntiSuicide != cfg.anchorAuraAntiSuicide ||
            g_config.anchorAuraMaxSelfDamage != cfg.anchorAuraMaxSelfDamage) {
            return AA_USE_WAIT;
        }
    }
    ClientCombatActionRequest121 request;
    request.kind = CLIENT_ACTION_USE_BLOCK;
    request.player = self;
    request.mode = mode;
    request.hand = g_aa121.hand;
    request.target = hit;
    request.method = g_aa121.useBlock;
    request.modeField = g_aa121.mode;
    request.inventory = inventory;
    request.getSelectedSlot = g_aa121.getSelectedSlot;
    request.selectedSlotField = g_aa121.selected;
    request.expectedSlot = g_aaPlan.slot;
    request.usingItem = g_aa121.usingItem;
    request.expectedTick = tick;
    request.swing = g_aa121.swing;
    request.swingRequested = true;
    request.inventoryStack = g_aa121.stack;
    request.stackItem = g_aa121.item;
    request.stackEmpty = g_aa121.stackEmpty;
    if (action == anchoraura::PLACE) {
        // Repeat the scan's one-block occupancy check on the client thread.
        if (!SessionHelperBridge::EnsureCombat(env, g_mcInstance)) return AA_USE_WAIT;
        request.placementVolume = AnchorAuraCellBox121(env, pos.x, pos.y, pos.z);
        if (!request.placementVolume) return AA_USE_WAIT;
        request.otherEntities = g_aa121.otherEntities;
        request.expectedItem = g_aa121.respawnAnchorItem;
    } else if (action == anchoraura::CHARGE) {
        request.expectedItem = g_aa121.glowstoneItem;
    } else {
        request.forbiddenItem = g_aa121.glowstoneItem;
        request.requireNonEmpty = true;
    }
    request.world = world;
    request.worldBlockState = g_aa121.blockState;
    request.stateIsAir = g_aa121.stateIsAir;
    request.stateGetBlock = g_aa121.stateBlock;
    request.stateIsReplaceable = g_aa121.stateIsReplaceable;
    request.hitGetBlockPos = g_aa121.hitGetBlockPos;
    request.hitGetDirection = g_aa121.hitGetDirection;
    request.posEquals = g_aa121.posEquals;
    request.posClass = g_aa121.pos;
    request.posCtor = g_aa121.posCtor;
    request.blockX = clickX;
    request.blockY = clickY;
    request.blockZ = clickZ;
    request.cellX = pos.x;
    request.cellY = pos.y;
    request.cellZ = pos.z;
    request.expectedFace = action == anchoraura::PLACE ? direction : nullptr;
    if (action == anchoraura::PLACE) {
        request.hasFaceNormal = anchoraura::FaceNormalForDir(
            faceIndex, &request.faceNormalX, &request.faceNormalY, &request.faceNormalZ);
    }
    request.expectedBlock = action == anchoraura::PLACE ? nullptr : g_aa121.respawnAnchorBlock;
    request.validateCellAir = action == anchoraura::PLACE;
    request.allowReplaceableCell = action == anchoraura::PLACE;
    request.reach = reach;
    anchoraura::Position contact;
    if (!g_anchorRays121.ReadHitPoint(env, g_aa121, hit, contact)) return AA_USE_WAIT;
    request.aimX = contact.x;
    request.aimY = contact.y;
    request.aimZ = contact.z;
    request.lookYaw = lookScope.look.rotation.current.yaw;
    request.lookPitch = lookScope.look.rotation.current.pitch;
    request.lookTolerance = 3.0;
    request.checkVisibleLook = !cfg.anchorAuraRotate || cfg.anchorAuraRotationMode;
    request.entityX = g_aa121.x;
    request.entityY = g_aa121.y;
    request.entityZ = g_aa121.z;
    request.eyeY = g_aa121.eyeY;
    if (action == anchoraura::CHARGE || action == anchoraura::DETONATE) {
        // Revalidate the live CHARGES property on the client thread right
        // before the use, rejecting a stale CHARGE on a full anchor or a stale
        // DETONATE on an anchor that is no longer charged.
        request.stateGetProperty = g_aa121.stateGetProperty;
        request.chargeProperty = g_aa121.chargesProperty;
        request.propertyIntValue = g_aa121.intValue;
        request.expectedChargeMin = g_aaPlan.previousCharges;
        request.expectedChargeMax = g_aaPlan.previousCharges;
    }
    lookScope.status = "useItemOn failed";
    ClientCombatOutcome121 outcome;
    const ClientActionResult121 useResult = SubmitClientAction121(env, request, &outcome);
    if (actionTickOut) *actionTickOut = outcome.executedTick;
    if (useResult == CLIENT_ACTION_EXCEPTION) {
        lookScope.status = "useItemOn threw exception";
        return AA_USE_WAIT;
    }
    if (useResult == CLIENT_ACTION_WAIT) {
        lookScope.status = "useItemOn not delivered";
        return AA_USE_WAIT;
    }
    if (useResult == CLIENT_ACTION_REJECTED) {
        lookScope.status = outcome.rejectReason == CLIENT_ACTION_REJECT_CHARGE_STATE
            ? "anchor charge state changed, dropping cell"
            : outcome.executedTick >= 0
                ? "useItemOn returned pass or failure, dropping cell"
                : "useItemOn revalidation rejected, dropping cell";
        return AA_USE_REJECTED;
    }
    ObserveExclusiveResource(lc::ExclusiveResource::UseItem, lc::ExclusiveOwner::AnchorAura);
    lookScope.status = useResult == CLIENT_ACTION_IN_FLIGHT
        ? "use committed on client thread"
        : action == anchoraura::PLACE ? "anchor use issued" :
            action == anchoraura::CHARGE ? "charge issued" : "detonation issued";
    return AA_USE_OK;
}

void UpdateAnchorAura121(JNIEnv* env, const Config& cfg) {
    CombatLookScope121 lookScope(env, g_aaLook121, &g_aaStatus121, "AnchorAura");
    if (!cfg.anchorAuraEnabled) {
        g_aaLook121.Reset(env);
        g_aaScan121.Reset();
        g_aaPending.Reset();
        g_aaDrop.Clear();
        g_aaPlan.Reset();
        g_aaSeq.Reset();
        g_aaLastActionTick = -1;
        if (g_aaTx.Pending() && g_aaTx.swapped) {
            const bool pendingSelect = g_aaTx.selectPending;
            const AnchorAuraRestoreResult result = AnchorAuraTryRestoreSlot121(env);
            if (result == AA_RESTORE_PENDING_SELECT ||
                (pendingSelect && result == AA_RESTORE_RETRY)) {
                // Keep the committed select transaction and hotbar ownership
                // until the live slot changes (or the player takes a new one).
                SetAnchorAuraBusy121(true);
                return;
            }
            if (result == AA_RESTORE_RETRY) {
                anchoraura::RequireRestore(g_aaTx);
                if (AnchorAuraAbandonAfterRestoreFailure121(env)) return;
                SetAnchorAuraBusy121(true);
                return;
            }
        }
        g_aaTx.Reset();
        SetAnchorAuraBusy121(false);
        g_exclusiveArbiter.Release(lc::ExclusiveResource::Hotbar, lc::ExclusiveOwner::AnchorAura);
        g_exclusiveArbiter.Release(lc::ExclusiveResource::UseItem, lc::ExclusiveOwner::AnchorAura);
        return;
    }
    lookScope.status = "world transition or unavailable player/world";
    if (!env || !g_mcInstance || !g_playerField_121 || !g_worldField_121) {
        if (g_aaTx.Pending()) AnchorAuraCancelPaused121(env);
        return;
    }
    if (IsWorldTransitionActive()) {
        AnchorAuraCancelPaused121(env);
        return;
    }
    bool guiOpen = false, inWorld = false, breakingBlock = false;
    {
        LockGuard lk(g_jniStateMtx);
        guiOpen = g_jniGuiOpen;
        inWorld = g_jniInWorld;
        breakingBlock = g_jniBreakingBlock;
    }
    if (!inWorld || guiOpen || breakingBlock || !g_hwnd || GetForegroundWindow() != g_hwnd) {
        lookScope.status = !inWorld ? "outside world" : guiOpen ? "screen open" :
            breakingBlock ? "mining" : "window unfocused";
        AnchorAuraCancelPaused121(env);
        return;
    }
    lookScope.status = "screen or interaction mapping unavailable";
    LocalFrame frame(env, 512);
    if (!frame.ok()) return;
    jobject self = env->GetObjectField(g_mcInstance, g_playerField_121);
    if (env->ExceptionCheck() || !self) { env->ExceptionClear(); return; }
    if (g_aa121.tick) {
        const jint current = env->GetIntField(self, g_aa121.tick);
        if (env->ExceptionCheck()) { env->ExceptionClear(); return; }
        if (current >= 0 && current == g_aaPollTick121) {
            lookScope.keep = true;
            lookScope.status = nullptr;
            return;
        }
    }
    jobject world = env->GetObjectField(g_mcInstance, g_worldField_121);
    if (env->ExceptionCheck() || !world) { env->ExceptionClear(); return; }
    jclass mcCls = env->GetObjectClass(g_mcInstance);
    if (env->ExceptionCheck() || !mcCls) { env->ExceptionClear(); return; }
    lc::EnsureFieldIDAnySig(env, mcCls, &g_aa121.mode, {"field_1761", "gameMode"},
        {"Lnet/minecraft/class_636;", "Lnet/minecraft/client/multiplayer/MultiPlayerGameMode;"});
    env->DeleteLocalRef(mcCls);
    if (!g_aa121.mode || !HasScreenAccess()) {
        if (!g_aa121.loggedMappings) {
            Log("AnchorAura: interaction manager or screen mapping unavailable; skipping actions.");
            g_aa121.loggedMappings = true;
        }
        return;
    }
    bool screenRead = false;
    if (GetCurrentScreenObject(env, g_mcInstance, &screenRead) || !screenRead) {
        AnchorAuraCancelPaused121(env);
        return;
    }
    jobject mode = env->GetObjectField(g_mcInstance, g_aa121.mode);
    if (env->ExceptionCheck() || !mode) { env->ExceptionClear(); return; }
    if (!EnsureAnchorAuraReady121(env, world, mode)) return;
    lookScope.status = "using item or blocking";
    const jboolean usingItem = env->CallBooleanMethod(self, g_aa121.usingItem);
    if (env->ExceptionCheck()) {
        env->ExceptionClear();
        AnchorAuraCancelPaused121(env);
        return;
    }
    if (usingItem == JNI_TRUE) {
        AnchorAuraCancelPaused121(env);
        return;
    }
    std::string dimensionName;
    lookScope.status = "non-explosive or unknown dimension";
    const int explosiveDimension = AnchorAuraExplosiveDimension121(env, world, &dimensionName);
    if (explosiveDimension != 1) {
        if (explosiveDimension == 0 && !g_aa121.loggedNonExplosive) {
            Log("AnchorAura: dimension \"" + dimensionName +
                "\" does not explode respawn anchors; skipping actions.");
            g_aa121.loggedNonExplosive = true;
        } else if (explosiveDimension < 0 && !g_aa121.loggedDimension) {
            Log("AnchorAura: dimension mapping unavailable; skipping actions.");
            g_aa121.loggedDimension = true;
        }
        AnchorAuraCancelPaused121(env);
        return;
    }
    const jint tickValue = env->GetIntField(self, g_aa121.tick);
    if (env->ExceptionCheck()) { env->ExceptionClear(); return; }
    const long long tick = static_cast<long long>(tickValue);
    if (tickValue == g_aaPollTick121) {
        lookScope.keep = true;
        lookScope.status = nullptr;
        return;
    }
    g_aaPollTick121 = tickValue;
    if (g_aaLastActionTick >= 0 && tick < g_aaLastActionTick) {
        g_aaDrop.Clear();
        g_aaSeq.Reset();
        g_aaLastActionTick = -1;
        AnchorAuraCancelPaused121(env);
        return;
    }
    if (AnchorAuraOtherOwnerActive121(tick)) {
        lookScope.status = CombatConflict121(tick);
        if (AnchorAuraPersistentOwnerActive121()) AnchorAuraCancelPaused121(env);
        return;
    }
    lookScope.status = "hotbar read failed";
    jobject inventory = env->CallObjectMethod(self, g_aa121.inventory);
    if (env->ExceptionCheck() || !inventory) { env->ExceptionClear(); return; }
    AnchorAuraHotbar hotbar;
    if (!AnchorAuraReadInventory121(env, inventory, &hotbar)) return;

    if (g_aaTx.selectPending) {
        const int live = AnchorAuraReadSelectedSlot121(env, inventory);
        if (live < 0) {
            const anchoraura::PendingSelectResult expired =
                AnchorAuraObservePendingSelectUnavailable121(tick);
            if (expired == anchoraura::PENDING_SELECT_USER_CHANGED ||
                expired == anchoraura::PENDING_SELECT_TIMED_OUT) {
                lookScope.status = expired == anchoraura::PENDING_SELECT_USER_CHANGED
                    ? "player changed hotbar slot"
                    : "committed hotbar selection timed out";
                g_aaPending.Reset();
                g_aaPlan.Reset();
                g_aaSeq.Reset();
                SetAnchorAuraBusy121(false);
                g_exclusiveArbiter.Release(lc::ExclusiveResource::Hotbar, lc::ExclusiveOwner::AnchorAura);
                g_exclusiveArbiter.Release(lc::ExclusiveResource::UseItem, lc::ExclusiveOwner::AnchorAura);
                return;
            }
            lookScope.status = "waiting for hotbar selection read";
            SetAnchorAuraBusy121(true);
            return;
        }
        const anchoraura::PendingSelectResult observed =
            anchoraura::ObservePendingSelect(g_aaTx, live, tick,
                anchoraura::SELECT_IN_FLIGHT_MAX_TICKS,
                static_cast<unsigned long long>(GetTickCount64()));
        if (observed == anchoraura::PENDING_SELECT_WAIT) {
            lookScope.status = "waiting for committed hotbar selection";
            SetAnchorAuraBusy121(true);
            return;
        }
        if (observed == anchoraura::PENDING_SELECT_USER_CHANGED ||
            observed == anchoraura::PENDING_SELECT_TIMED_OUT) {
            lookScope.status = observed == anchoraura::PENDING_SELECT_USER_CHANGED
                ? "player changed hotbar slot"
                : "committed hotbar selection timed out";
            g_aaPending.Reset();
            g_aaPlan.Reset();
            g_aaSeq.Reset();
            SetAnchorAuraBusy121(false);
            g_exclusiveArbiter.Release(lc::ExclusiveResource::Hotbar, lc::ExclusiveOwner::AnchorAura);
            g_exclusiveArbiter.Release(lc::ExclusiveResource::UseItem, lc::ExclusiveOwner::AnchorAura);
            return;
        }
        // PENDING_SELECT_OBSERVED: selectedTick is the observation tick; fall
        // through to the normal pending path, which enforces the swap wait.
    }

    if (tick < g_aaLook121.rotation.cooldownUntilTick) {
        // Release hotbar/busy claims while rotation is cooling down so KillAura
        // can continue fighting instead of yielding through AnchorAuraBusy121.
        lookScope.status = "rotation cooldown";
        lookScope.keep = false;
        AnchorAuraCancelPaused121(env);
        return;
    }

    lookScope.status = nullptr;
    if (g_aaTx.Pending()) {
        // A live WAIT_USE transaction must expire even when rotation keeps the
        // look claim active (or the claim fails before StepTransaction).
        if (g_aaTx.phase == anchoraura::TX_WAIT_USE &&
            anchoraura::TransactionTimedOut(g_aaTx, tick)) {
            const anchoraura::BlockPosition planPos = g_aaPlan.pos;
            lookScope.status = "hotbar transaction timed out, dropping cell";
            lookScope.keep = false;
            if (g_aaPlan.active) {
                anchoraura::DropCell(g_aaDrop, planPos, tick);
                if (g_aaSeq.active && anchoraura::SameBlock(g_aaSeq.pos, planPos))
                    g_aaSeq.Reset();
            }
            g_aaLastActionTick = tick;
            g_aaPlan.Reset();
            AnchorAuraCancelPaused121(env);
            return;
        }
        if (!ClaimExplosiveAction121(env)) {
            lookScope.status = "waiting for melee attack or block use to finish";
            lookScope.keep = g_aaLook121.player != nullptr;
            return;
        }
        const int selectedNow = AnchorAuraReadSelectedSlot121(env, inventory);
        if (selectedNow < 0) return;
        anchoraura::TransactionInput in;
        in.enabled = true;
        in.inWorld = true;
        in.cancel = false;
        in.request = false;
        in.currentSlot = selectedNow;
        in.tick = tick;
        in.nowMs = static_cast<unsigned long long>(GetTickCount64());
        in.delayTicks = cfg.anchorAuraDelayTicks;
        const anchoraura::TransactionStep step = anchoraura::StepTransaction(g_aaTx, in);
        bool restoreAbandoned = false;
        bool restoreWaitingSelect = false;
        if (step.restoreSlot) {
            long long restoreTick = -1;
            const AnchorAuraRestoreResult restore =
                AnchorAuraRestoreSlotFromInventory121(env, self, inventory, tick, &restoreTick);
            if (restore == AA_RESTORE_RESTORED) {
                anchoraura::CompleteRestore(g_aaTx, restoreTick >= 0 ? restoreTick : tick);
            } else if (restore == AA_RESTORE_NOT_OWNED) {
                g_aaTx.Reset();
            } else if (restore == AA_RESTORE_PENDING_SELECT) {
                restoreWaitingSelect = true;
            } else {
                // Keep the original/managed slot pair so the restore retries on
                // the next pass instead of being forgotten.
                anchoraura::RequireRestore(g_aaTx);
                restoreAbandoned = AnchorAuraAbandonAfterRestoreFailure121(env);
            }
        }
        if (restoreWaitingSelect) {
            SetAnchorAuraBusy121(true);
            return;
        }
        if (step.cancelled) {
            g_aaPlan.Reset();
            g_aaSeq.Reset();
            g_aaPending.Reset();
        }
        if (step.prepareLook && cfg.anchorAuraRotate && g_aaPlan.active) {
            anchoraura::Position eyes;
            if (!AnchorAuraReadPosition121(env, self, &eyes)) return;
            eyes.y = env->CallDoubleMethod(self, g_aa121.eyeY);
            if (env->ExceptionCheck() || !std::isfinite(eyes.y)) { env->ExceptionClear(); return; }
            const anchoraura::BlockPosition& p = g_aaPlan.pos;
            const anchoraura::Position aim = g_aaPlan.latchedPlace
                ? anchoraura::Position{g_aaPlan.hitX, g_aaPlan.hitY, g_aaPlan.hitZ}
                : anchoraura::Position{p.x + .5, p.y + 1.0, p.z + .5};
            CombatRotateTowards121(env, self, lookScope, true, cfg.anchorAuraRotationMode,
                cfg.anchorAuraMaxRotationDegrees, eyes, aim, tick);
            return;
        }
        if (restoreAbandoned) return;
        if (step.useItem) {
            const anchoraura::BlockPosition planPos = g_aaPlan.pos;
            long long actionTick = -1;
            const AnchorAuraUseResult useResult = AnchorAuraExecuteUse121(
                env, self, world, mode, inventory, cfg, tick, lookScope, &actionTick);
            const long long usedTick = actionTick >= 0 ? actionTick : tick;
            g_aaTx.usedTick = usedTick;
            if (useResult == AA_USE_OK) {
                g_aaLastActionTick = usedTick;
                anchoraura::BeginPending(g_aaPending, g_aaPlan.action, g_aaPlan.pos,
                    g_aaPlan.previousCharges, usedTick);
            } else if ((useResult == AA_USE_WAIT || lookScope.keep) &&
                       anchoraura::DeferUse(g_aaTx, tick)) {
                return;
            } else {
                if (useResult == AA_USE_WAIT || lookScope.keep)
                    lookScope.status = "use delayed too long, dropping cell";
                lookScope.keep = false;
                g_aaLastActionTick = usedTick;
                anchoraura::DropCell(g_aaDrop, planPos, usedTick);
                if (g_aaSeq.active && anchoraura::SameBlock(g_aaSeq.pos, planPos))
                    g_aaSeq.Reset();
            }
            g_aaPlan.Reset();
        }
        SetAnchorAuraBusy121(g_aaTx.Pending());
        if (!g_aaTx.Pending()) {
            g_exclusiveArbiter.Release(lc::ExclusiveResource::Hotbar, lc::ExclusiveOwner::AnchorAura);
            g_exclusiveArbiter.Release(lc::ExclusiveResource::UseItem, lc::ExclusiveOwner::AnchorAura);
        }
        if (g_aaTx.Pending() || step.useItem || step.cancelled) return;
    }

    if (g_aaPending.Active()) {
        const anchoraura::BlockPosition pendingPos = g_aaPending.pos;
        const anchoraura::PendingKind pendingKind = g_aaPending.kind;
        AnchorAuraCellProbe probe;
        if (!AnchorAuraProbeCell121(env, world, pendingPos.x, pendingPos.y, pendingPos.z, &probe) ||
            !probe.ok) {
            return;
        }
        const anchoraura::ConfirmResult result = anchoraura::ConfirmPending(
            g_aaPending, probe.anchor, probe.charges, tick);
        if (result == anchoraura::CONFIRM_PENDING) {
            lookScope.status = "waiting for block confirmation";
            return;
        }
        if (result == anchoraura::CONFIRM_FAILED) {
            lookScope.status = "block confirmation timed out, dropping cell";
            anchoraura::DropCell(g_aaDrop, pendingPos, tick);
            if (g_aaSeq.active && anchoraura::SameBlock(g_aaSeq.pos, pendingPos))
                g_aaSeq.Reset();
            return;
        }
        if (result == anchoraura::CONFIRM_DONE && g_aaSeq.active &&
            anchoraura::SameBlock(g_aaSeq.pos, pendingPos)) {
            if (pendingKind == anchoraura::PENDING_PLACE) {
                g_aaSeq.stage = anchoraura::CHARGE;
                g_aaSeq.startedTick = tick;
            } else if (pendingKind == anchoraura::PENDING_CHARGE) {
                g_aaSeq.stage = anchoraura::DETONATE;
                g_aaSeq.startedTick = tick;
            } else if (pendingKind == anchoraura::PENDING_DETONATE) {
                g_aaSeq.Reset();
            }
        }
    }

    if (g_aaLastActionTick >= 0 &&
        (tick == g_aaLastActionTick ||
         tick - g_aaLastActionTick < anchoraura::ActionDelayTicks(cfg.anchorAuraDelayTicks))) {
        return;
    }
    if (AnchorAuraOtherOwnerActive121(tick)) {
        lookScope.status = CombatConflict121(tick);
        if (AnchorAuraPersistentOwnerActive121()) AnchorAuraCancelPaused121(env);
        return;
    }

    anchoraura::Settings settings;
    settings.targetRange = cfg.anchorAuraTargetRange;
    settings.minDamage = cfg.anchorAuraMinDamage;
    settings.maxSelfDamage = cfg.anchorAuraMaxSelfDamage;
    settings.placeRange = cfg.anchorAuraPlaceRange;
    settings.breakRange = cfg.anchorAuraBreakRange;
    settings.antiSuicide = cfg.anchorAuraAntiSuicide;
    settings.delayTicks = cfg.anchorAuraDelayTicks;

    lookScope.status = "position, health or entity scan failed";
    anchoraura::Position selfFeet;
    if (!AnchorAuraReadPosition121(env, self, &selfFeet)) return;
    anchoraura::Position eyes = selfFeet;
    eyes.y = env->CallDoubleMethod(self, g_aa121.eyeY);
    if (env->ExceptionCheck() || !std::isfinite(eyes.y)) { env->ExceptionClear(); return; }
    double selfHealth = 0.0;
    if (!AnchorAuraReadHealth121(env, self, &selfHealth)) return;
    anchoraura::Actor selfActor;
    selfActor.feet = selfFeet;
    selfActor.eyes = eyes;
    selfActor.health = selfHealth;
    AnchorAuraDefense121(env, self, &selfActor.defense);
    if (!EnsureAnchorAuraExposure121(env)) {
        if (!g_aa121.loggedExposure) {
            Log("AnchorAura: exposure mapping unavailable; skipping actions.");
            g_aa121.loggedExposure = true;
        }
        return;
    }

    struct AnchorPassCounters {
        int placeAttempts = 0, placeReach = 0, placeUpper = 0, placeSelf = 0, placeTarget = 0, placeAnti = 0;
        int breakAttempts = 0, breakReach = 0, breakUpper = 0, breakSelf = 0, breakTarget = 0, breakAnti = 0;
        bool hasPlacePair = false, hasBreakPair = false;
        double placePairSelf = 0, placePairTarget = 0;
        double breakPairSelf = 0, breakPairTarget = 0;
        double lowestSelf = -1, highestTarget = -1;
    };
    AnchorPassCounters counters;
    anchoraura::Decision decision = anchoraura::NoDecision();
    bool haveDecision = false;
    double targetDistance = 0.0;

    if (g_aaSeq.active) {
        if (tick < g_aaSeq.startedTick || tick - g_aaSeq.startedTick > 200) {
            lookScope.status = "latched anchor sequence expired";
            g_aaSeq.Reset();
            return;
        }
        AnchorAuraCellProbe cell;
        if (!AnchorAuraProbeCell121(env, world, g_aaSeq.pos.x, g_aaSeq.pos.y,
                g_aaSeq.pos.z, &cell) || !cell.ok) return;
        if (g_aaSeq.stage == anchoraura::PLACE && !cell.anchor &&
            !(cell.air || cell.replaceable)) {
            lookScope.status = "latched anchor cell blocked";
            g_aaSeq.Reset();
            return;
        }
        anchoraura::Action next = anchoraura::LatchedAction(
            g_aaSeq.stage, cell.anchor, cell.charges);
        if (g_aaSeq.stage == anchoraura::PLACE && cell.anchor && cell.charges > 0)
            next = anchoraura::DETONATE;
        if (next == anchoraura::NONE) {
            lookScope.status = "latched anchor sequence done";
            g_aaSeq.Reset();
            return;
        }
        g_aaSeq.stage = next;
        decision.action = next;
        decision.pos = g_aaSeq.pos;
        decision.previousCharges = cell.anchor ? cell.charges : 0;
        haveDecision = true;
    } else {
        jobject iterable = env->CallObjectMethod(world, g_aa121.entities);
        if (env->ExceptionCheck() || !iterable) { env->ExceptionClear(); return; }
        jobject iterator = env->CallObjectMethod(iterable, g_aa121.iterator);
        if (env->ExceptionCheck() || !iterator) { env->ExceptionClear(); return; }
        jobject target = nullptr;
        anchoraura::Position targetFeet = { 0.0, 0.0, 0.0 };
        double bestTargetDistance = 0.0;
        for (int inspected = 0; inspected < 400; ++inspected) {
            const jboolean more = env->CallBooleanMethod(iterator, g_aa121.hasNext);
            if (env->ExceptionCheck()) { env->ExceptionClear(); return; }
            if (!more) break;
            jobject entity = env->CallObjectMethod(iterator, g_aa121.next);
            if (env->ExceptionCheck()) { env->ExceptionClear(); return; }
            if (!entity) continue;
            const bool isPlayer = env->IsInstanceOf(entity, g_aa121.player) == JNI_TRUE;
            if (env->ExceptionCheck()) { env->ExceptionClear(); return; }
            const bool same = env->IsSameObject(entity, self) == JNI_TRUE;
            if (env->ExceptionCheck()) { env->ExceptionClear(); return; }
            bool allowed = isPlayer && !same;
            if (allowed && g_aa121.isSpectator) {
                const jboolean spectator = env->CallBooleanMethod(entity, g_aa121.isSpectator);
                if (env->ExceptionCheck()) { env->ExceptionClear(); return; }
                if (spectator == JNI_TRUE) allowed = false;
            }
            if (allowed) {
                const jboolean alive = env->CallBooleanMethod(entity, g_aa121.alive);
                if (env->ExceptionCheck()) { env->ExceptionClear(); return; }
                anchoraura::Position pos;
                if (alive == JNI_TRUE && AnchorAuraReadPosition121(env, entity, &pos)) {
                    const double distance = autocrystal::DistanceSquared(selfFeet, pos);
                    if (distance <= settings.targetRange * settings.targetRange &&
                        (target == nullptr || distance < bestTargetDistance)) {
                        if (target) env->DeleteLocalRef(target);
                        target = entity;
                        targetFeet = pos;
                        bestTargetDistance = distance;
                        continue;
                    }
                }
            }
            env->DeleteLocalRef(entity);
        }
        lookScope.status = "no eligible player in target range";
        if (!target) return;
        lookScope.status = "target health or exposure unavailable";
        double targetHealth = 0.0;
        if (!AnchorAuraReadHealth121(env, target, &targetHealth)) return;
        targetDistance = std::sqrt(autocrystal::DistanceSquared(selfFeet, targetFeet));
        anchoraura::Actor targetActor;
        targetActor.feet = targetFeet;
        targetActor.eyes = targetFeet;
        targetActor.health = targetHealth;
        AnchorAuraDefense121(env, target, &targetActor.defense);

        const ULONGLONG passStart = GetTickCount64();
        int breakBudget = kAABreakPairs;
        int placeBudget = kAAPlacePairs;
        int exactUsed = 0;
        std::vector<anchoraura::Candidate> existing, places;
        const int radius = static_cast<int>(
            std::ceil(std::max(settings.placeRange, settings.breakRange) + 0.5));
        const int sx = static_cast<int>(std::floor(selfFeet.x));
        const int sy = static_cast<int>(std::floor(selfFeet.y));
        const int sz = static_cast<int>(std::floor(selfFeet.z));
        const double breakReachSq = settings.breakRange * settings.breakRange;
        const double placeReachSq = settings.placeRange * settings.placeRange;
        const int width = radius * 2 + 1, count = width * width * width;
        struct AnchorCellRank { int x, y, z; bool inBreak, inPlace; double score; };
        std::vector<AnchorCellRank> ranked;
        ranked.reserve(128);
        for (int i = 0; i < count; ++i) {
            const int y = sy - radius + i / (width * width);
            const int x = sx - radius + (i / width) % width;
            const int z = sz - radius + i % width;
            const anchoraura::BlockPosition pos = { x, y, z };
            if (anchoraura::IsDropped(g_aaDrop, pos, tick)) continue;
            const anchoraura::Position center = { x + 0.5, y + 0.5, z + 0.5 };
            const anchoraura::Position topFace = { x + 0.5, y + 1.0, z + 0.5 };
            const bool inBreak = autocrystal::DistanceSquared(eyes, topFace) <= breakReachSq;
            bool inPlace = false;
            for (int k = 0; k < AA_DIR_COUNT; ++k) {
                const AnchorAuraSupportFace& face = kAASupportFaces[k];
                if ((eyes.x - x - 0.5) * face.dx + (eyes.y - y - 0.5) * face.dy +
                    (eyes.z - z - 0.5) * face.dz >= 0.5) continue;
                const anchoraura::Position hitPoint = {
                    center.x + face.dx * 0.5,
                    center.y + face.dy * 0.5,
                    center.z + face.dz * 0.5
                };
                if (autocrystal::DistanceSquared(eyes, hitPoint) <= placeReachSq) {
                    inPlace = true;
                    break;
                }
            }
            if (!inBreak && !inPlace) continue;
            const anchoraura::Candidate upper = anchoraura::MakePlace(pos);
            if (!anchoraura::PlausibleByUpperBound(settings, upper, targetActor)) {
                if (inPlace) ++counters.placeUpper;
                else ++counters.breakUpper;
                continue;
            }
            ranked.push_back(AnchorCellRank{
                x, y, z, inBreak, inPlace,
                anchoraura::CandidateHeuristicScore(center, selfFeet, targetFeet)
            });
        }
        std::sort(ranked.begin(), ranked.end(),
            [](const AnchorCellRank& a, const AnchorCellRank& b) {
                return a.score < b.score;
            });
        // Resume at the next rank after either budget runs out. Restarting
        // at zero could permanently hide a viable cell behind unsafe ones.
        for (size_t n = 0; n < ranked.size() && breakBudget > 0 && placeBudget > 0; ++n) {
            if (n && GetTickCount64() - passStart >= static_cast<ULONGLONG>(kAAPassBudgetMs)) break;
            const size_t i = g_aaScan121.Take(ranked.size());
            const int x = ranked[i].x, y = ranked[i].y, z = ranked[i].z;
            const bool inBreak = ranked[i].inBreak;
            const bool inPlace = ranked[i].inPlace;
            const anchoraura::BlockPosition pos = { x, y, z };
            AnchorAuraCellProbe probe;
            if (!AnchorAuraProbeCell121(env, world, x, y, z, &probe) || !probe.ok) continue;
            if (inBreak && probe.anchor) {
                anchoraura::Candidate anchor = anchoraura::MakeAnchor(pos, probe.charges);
                --breakBudget;
                ++exactUsed;
                ++counters.breakAttempts;
                if (!AnchorAuraExposurePair121(env, world, self, target, &anchor)) continue;
                const double selfHit = anchoraura::SelfDamage(anchor, selfActor);
                const double targetHit = anchoraura::TargetDamage(anchor, targetActor);
                if (counters.lowestSelf < 0 || selfHit < counters.lowestSelf) counters.lowestSelf = selfHit;
                if (targetHit > counters.highestTarget) counters.highestTarget = targetHit;
                if (!counters.hasBreakPair || targetHit > counters.breakPairTarget) {
                    counters.hasBreakPair = true;
                    counters.breakPairSelf = selfHit;
                    counters.breakPairTarget = targetHit;
                }
                if (autocrystal::DistanceSquared(eyes, anchor.reachPoint) > breakReachSq) {
                    ++counters.breakReach;
                    continue;
                }
                if (settings.antiSuicide) {
                    if (selfHit > settings.maxSelfDamage) { ++counters.breakSelf; continue; }
                    if (selfHit >= selfActor.health) { ++counters.breakAnti; continue; }
                }
                const bool targetPass = targetHit >= settings.minDamage ||
                    (targetActor.health > 0.0 && targetHit >= targetActor.health);
                if (!targetPass) { ++counters.breakTarget; continue; }
                existing.push_back(anchor);
            } else if (inPlace && !probe.anchor &&
                       (probe.air || probe.replaceable)) {
                AnchorAuraPlaceTarget placeTarget;
                if (!AnchorAuraFindPlaceTarget121(env, world, self, eyes, x, y, z,
                        settings.placeRange, &placeTarget)) {
                    ++counters.placeReach;
                    continue;
                }
                anchoraura::Candidate place = anchoraura::MakePlace(pos);
                anchoraura::SetSupported(place, true);
                const anchoraura::Position reachPoint = {
                    placeTarget.hitX, placeTarget.hitY, placeTarget.hitZ };
                anchoraura::SetReachPoint(place, reachPoint);
                --placeBudget;
                ++exactUsed;
                ++counters.placeAttempts;
                if (!AnchorAuraExposurePair121(env, world, self, target, &place)) continue;
                const double selfHit = anchoraura::SelfDamage(place, selfActor);
                const double targetHit = anchoraura::TargetDamage(place, targetActor);
                if (counters.lowestSelf < 0 || selfHit < counters.lowestSelf) counters.lowestSelf = selfHit;
                if (targetHit > counters.highestTarget) counters.highestTarget = targetHit;
                if (!counters.hasPlacePair || targetHit > counters.placePairTarget) {
                    counters.hasPlacePair = true;
                    counters.placePairSelf = selfHit;
                    counters.placePairTarget = targetHit;
                }
                if (autocrystal::DistanceSquared(eyes, reachPoint) > placeReachSq) {
                    ++counters.placeReach;
                    continue;
                }
                if (settings.antiSuicide) {
                    if (selfHit > settings.maxSelfDamage) { ++counters.placeSelf; continue; }
                    if (selfHit >= selfActor.health) { ++counters.placeAnti; continue; }
                }
                const bool targetPass = targetHit >= settings.minDamage ||
                    (targetActor.health > 0.0 && targetHit >= targetActor.health);
                if (!targetPass) { ++counters.placeTarget; continue; }
                places.push_back(place);
            }
        }
        if (passStart - g_aaLastPassLogMs121 >= 10000) {
            g_aaLastPassLogMs121 = passStart;
            Log("AnchorAura: pass " + std::to_string(GetTickCount64() - passStart) + " ms, " +
                std::to_string(exactUsed) + " exposure pairs, " + std::to_string(places.size()) +
                " placements, " + std::to_string(existing.size()) + " anchors, anchorSlot=" +
                std::to_string(hotbar.anchorSlot) + " glowstoneSlot=" + std::to_string(hotbar.glowstoneSlot) +
                " detonatorSlot=" + std::to_string(hotbar.detonatorSlot) +
                " targetDist=" + std::to_string(targetDistance) +
                " targetRange=" + std::to_string(settings.targetRange) +
                " placeRange=" + std::to_string(settings.placeRange) +
                " breakRange=" + std::to_string(settings.breakRange) +
                " minDamage=" + std::to_string(settings.minDamage) +
                " maxSelf=" + std::to_string(settings.maxSelfDamage) +
                " antiSuicide=" + std::to_string(settings.antiSuicide) +
                " place(attempts=" + std::to_string(counters.placeAttempts) +
                ",reach=" + std::to_string(counters.placeReach) +
                ",upper=" + std::to_string(counters.placeUpper) +
                ",self=" + std::to_string(counters.placeSelf) +
                ",target=" + std::to_string(counters.placeTarget) +
                ",anti=" + std::to_string(counters.placeAnti) +
                ",bestSelf=" + std::to_string(counters.hasPlacePair ? counters.placePairSelf : counters.lowestSelf) +
                ",bestTarget=" + std::to_string(counters.hasPlacePair ? counters.placePairTarget : counters.highestTarget) + ")" +
                " break(attempts=" + std::to_string(counters.breakAttempts) +
                ",reach=" + std::to_string(counters.breakReach) +
                ",upper=" + std::to_string(counters.breakUpper) +
                ",self=" + std::to_string(counters.breakSelf) +
                ",target=" + std::to_string(counters.breakTarget) +
                ",anti=" + std::to_string(counters.breakAnti) +
                ",bestSelf=" + std::to_string(counters.hasBreakPair ? counters.breakPairSelf : counters.lowestSelf) +
                ",bestTarget=" + std::to_string(counters.hasBreakPair ? counters.breakPairTarget : counters.highestTarget) + ")");
        }
        const anchoraura::Inventory invFlags(
            hotbar.haveAnchor, hotbar.haveGlowstone, hotbar.haveDetonator);
        decision = anchoraura::Decide(settings, selfActor, targetActor,
            existing.data(), existing.size(), places.data(), places.size(), invFlags);
        if (decision.action == anchoraura::NONE) {
            lookScope.status = !existing.empty() || !places.empty() ? "missing hotbar items for viable cells" :
                exactUsed ? "no cell passed reach, damage and safety gates" : "no reachable anchor or supported placement";
            return;
        }
        g_aaSeq.Reset();
        g_aaScan121.Reset();
        g_aaSeq.startedTick = tick;
        g_aaSeq.pos = decision.pos;
        g_aaSeq.stage = decision.action;
        if (decision.action == anchoraura::PLACE) {
            AnchorAuraPlaceTarget placeTarget;
            if (!AnchorAuraFindPlaceTarget121(env, world, self, eyes, decision.pos.x,
                    decision.pos.y, decision.pos.z, settings.placeRange, &placeTarget)) {
                lookScope.status = "planned support face unavailable";
                g_aaSeq.Reset();
                return;
            }
            g_aaSeq.supportPos = { placeTarget.supportX, placeTarget.supportY, placeTarget.supportZ };
            g_aaSeq.faceIndex = placeTarget.faceIndex;
            g_aaSeq.hitX = placeTarget.hitX;
            g_aaSeq.hitY = placeTarget.hitY;
            g_aaSeq.hitZ = placeTarget.hitZ;
        }
        g_aaSeq.active = true;
        haveDecision = true;
    }
    if (!haveDecision) return;
    lookScope.status = "config, screen, focus or item use changed during scan";
    {
        LockGuard configGuard(g_configMutex);
        if (!g_config.anchorAuraEnabled ||
            g_config.anchorAuraTargetRange != cfg.anchorAuraTargetRange ||
            g_config.anchorAuraMinDamage != cfg.anchorAuraMinDamage ||
            g_config.anchorAuraMaxSelfDamage != cfg.anchorAuraMaxSelfDamage ||
            g_config.anchorAuraPlaceRange != cfg.anchorAuraPlaceRange ||
            g_config.anchorAuraBreakRange != cfg.anchorAuraBreakRange ||
            g_config.anchorAuraDelayTicks != cfg.anchorAuraDelayTicks ||
            g_config.anchorAuraRotate != cfg.anchorAuraRotate ||
            g_config.anchorAuraRotationMode != cfg.anchorAuraRotationMode ||
            g_config.anchorAuraMaxRotationDegrees != cfg.anchorAuraMaxRotationDegrees ||
            g_config.anchorAuraAntiSuicide != cfg.anchorAuraAntiSuicide) {
            return;
        }
    }
    if (!CombatSameTick121(env, self, tick) || AnchorAuraOtherOwnerActive121(tick)) return;
    if (GetCurrentScreenObject(env, g_mcInstance, &screenRead) || !screenRead) return;
    if (!g_hwnd || GetForegroundWindow() != g_hwnd) return;
    const jboolean stillUsing = env->CallBooleanMethod(self, g_aa121.usingItem);
    if (env->ExceptionCheck()) { env->ExceptionClear(); return; }
    if (stillUsing == JNI_TRUE) return;

    const anchoraura::BlockPosition pos = decision.pos;
    lookScope.status = "planned slot or cell changed";
    int wantedSlot = -1;
    int previousCharges = decision.previousCharges;
    if (decision.action == anchoraura::PLACE) {
        if (!hotbar.haveAnchor || hotbar.anchorSlot < 0) {
            lookScope.status = "no anchor in hotbar";
            return;
        }
        AnchorAuraCellProbe cell;
        if (!AnchorAuraProbeCell121(env, world, pos.x, pos.y, pos.z, &cell) || !cell.ok) return;
        if (cell.anchor || !(cell.air || cell.replaceable)) {
            if (g_aaSeq.active) g_aaSeq.Reset();
            return;
        }
        wantedSlot = hotbar.anchorSlot;
    } else if (decision.action == anchoraura::CHARGE) {
        if (!hotbar.haveGlowstone || hotbar.glowstoneSlot < 0) {
            lookScope.status = "no glowstone in hotbar";
            return;
        }
        AnchorAuraCellProbe cell;
        if (!AnchorAuraProbeCell121(env, world, pos.x, pos.y, pos.z, &cell) || !cell.ok) return;
        if (!cell.anchor || cell.charges != 0) return;
        wantedSlot = hotbar.glowstoneSlot;
        previousCharges = cell.charges;
    } else if (decision.action == anchoraura::DETONATE) {
        if (!hotbar.haveDetonator || hotbar.detonatorSlot < 0) {
            lookScope.status = "no detonator in hotbar";
            return;
        }
        AnchorAuraCellProbe cell;
        if (!AnchorAuraProbeCell121(env, world, pos.x, pos.y, pos.z, &cell) || !cell.ok) return;
        if (!cell.anchor || cell.charges <= 0) return;
        wantedSlot = hotbar.detonatorSlot;
        previousCharges = cell.charges;
    } else {
        return;
    }
    // Re-read the selected slot after the scan/probe work: if the player
    // scrolled meanwhile, do not record or overwrite their new selection.
    const int selectedNow = AnchorAuraReadSelectedSlot121(env, inventory);
    if (selectedNow < 0 || selectedNow != hotbar.selected || !CombatSameTick121(env, self, tick)) return;
    if (!ClaimExplosiveAction121(env)) {
        lookScope.status = "waiting for melee attack or block use to finish";
        return;
    }
    g_aaPlan.Reset();
    g_aaPlan.active = true;
    g_aaPlan.action = decision.action;
    g_aaPlan.pos = pos;
    g_aaPlan.previousCharges = previousCharges;
    g_aaPlan.slot = wantedSlot;
    if (decision.action == anchoraura::PLACE && g_aaSeq.active) {
        g_aaPlan.latchedPlace = true;
        g_aaPlan.supportX = g_aaSeq.supportPos.x;
        g_aaPlan.supportY = g_aaSeq.supportPos.y;
        g_aaPlan.supportZ = g_aaSeq.supportPos.z;
        g_aaPlan.faceIndex = g_aaSeq.faceIndex;
        g_aaPlan.hitX = g_aaSeq.hitX;
        g_aaPlan.hitY = g_aaSeq.hitY;
        g_aaPlan.hitZ = g_aaSeq.hitZ;
    }
    anchoraura::TransactionInput in;
    in.enabled = true;
    in.inWorld = true;
    in.cancel = false;
    in.request = true;
    in.wantedSlot = wantedSlot;
    in.currentSlot = selectedNow;
    in.tick = tick;
    in.nowMs = static_cast<unsigned long long>(GetTickCount64());
    in.lastActionTick = g_aaLastActionTick;
    in.delayTicks = cfg.anchorAuraDelayTicks;
    const anchoraura::TransactionStep step = anchoraura::StepTransaction(g_aaTx, in);
    if (step.selectSlot) {
        lookScope.status = "selecting hotbar slot";
        long long slotTick = -1;
        bool slotInFlight = false;
        if (!AnchorAuraSetSelectedSlot121(env, self, inventory, selectedNow,
                step.slot, tick, &slotTick, false, &slotInFlight)) {
            g_aaTx.Reset();
            g_aaPlan.Reset();
            if (g_aaSeq.active) g_aaSeq.Reset();
            SetAnchorAuraBusy121(false);
            g_exclusiveArbiter.Release(lc::ExclusiveResource::Hotbar, lc::ExclusiveOwner::AnchorAura);
            g_exclusiveArbiter.Release(lc::ExclusiveResource::UseItem, lc::ExclusiveOwner::AnchorAura);
            return;
        }
        if (slotInFlight) {
            // Committed on the client thread but not necessarily written yet.
            anchoraura::NoteSelectInFlight(g_aaTx, tick,
                static_cast<unsigned long long>(GetTickCount64()));
            lookScope.status = "waiting for committed hotbar selection";
        } else {
            g_aaTx.selectedTick = slotTick >= 0 ? slotTick : tick;
        }
        SetAnchorAuraBusy121(true);
        return;
    }
    if (step.useItem) {
        const anchoraura::BlockPosition planPos = g_aaPlan.pos;
        SetAnchorAuraBusy121(g_aaTx.Pending());
        long long actionTick = -1;
        const AnchorAuraUseResult useResult = AnchorAuraExecuteUse121(
            env, self, world, mode, inventory, cfg, tick, lookScope, &actionTick);
        const long long usedTick = actionTick >= 0 ? actionTick : tick;
        g_aaTx.usedTick = usedTick;
        if (useResult == AA_USE_OK) {
            g_aaLastActionTick = usedTick;
            anchoraura::BeginPending(g_aaPending, g_aaPlan.action, g_aaPlan.pos,
                g_aaPlan.previousCharges, usedTick);
        } else if ((useResult == AA_USE_WAIT || lookScope.keep) &&
                   anchoraura::DeferUse(g_aaTx, tick)) {
            return;
        } else {
            if (useResult == AA_USE_WAIT || lookScope.keep)
                lookScope.status = "use delayed too long, dropping cell";
            lookScope.keep = false;
            g_aaLastActionTick = usedTick;
            anchoraura::DropCell(g_aaDrop, planPos, usedTick);
            if (g_aaSeq.active && anchoraura::SameBlock(g_aaSeq.pos, planPos))
                g_aaSeq.Reset();
        }
        g_aaPlan.Reset();
        if (!g_aaTx.Pending()) {
            SetAnchorAuraBusy121(false);
            g_exclusiveArbiter.Release(lc::ExclusiveResource::Hotbar, lc::ExclusiveOwner::AnchorAura);
            g_exclusiveArbiter.Release(lc::ExclusiveResource::UseItem, lc::ExclusiveOwner::AnchorAura);
        }
        return;
    }
    g_aaPlan.Reset();
    SetAnchorAuraBusy121(false);
}

bool AnchorAuraLookActive121() {
    return g_aaLook121.player != nullptr;
}

} // namespace game
} // namespace lc
