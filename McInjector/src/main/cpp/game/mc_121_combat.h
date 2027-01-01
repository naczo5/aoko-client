#pragma once
// game/mc_121_combat.h
// Shared 1.21 / 26.x combat-domain adapters: hand-swing/attack packet helpers,
// the cross-module combat call gate and timers, explosion-protection (EPF)
// mappings, shared combat rotation, and the client-thread action queue used by
// AutoCrystal and AnchorAura.

#include "../auto_crystal_core.h"

#include <jni.h>
#include <windows.h>

#include <string>

namespace lc {
namespace game {

// ── Main-hand swing / attack packet ──────────────────────────────────────────
struct MainHandSwing121 {
    jmethodID classic = nullptr;
    jmethodID animated = nullptr;
    jmethodID stack = nullptr;
    jmethodID attackAnimation = nullptr;
    jmethodID interactAnimation = nullptr;

    bool Ready(bool attack = true) const {
        return classic || (animated && stack && (attack ? attackAnimation : interactAnimation));
    }
};

void ResetCombatSwingCaches121(JNIEnv* env);
bool EnsureAttackSwingPacket121(JNIEnv* env);
void ResolveMainHandSwing121(JNIEnv* env, jclass playerClass, MainHandSwing121& swing);
bool CanSwingAttack121(const MainHandSwing121& swing);
bool SwingMainHand121(JNIEnv* env, jobject player, jobject hand,
                      const MainHandSwing121& swing, bool attack = true);

// ── Cross-module combat call gate / action windows ───────────────────────────
struct CombatCall121 {
    bool acquired;
    CombatCall121();
    ~CombatCall121();
};

void NoteCombatExplosiveAction121();
bool CombatExplosiveWindowActive121();
void NoteCombatMeleeAction121();
bool CombatMeleeWindowActive121();
bool CombatExplosiveLookActive121();
bool ClaimExplosiveAction121(JNIEnv* env);

// ── Shared mapping loaders ───────────────────────────────────────────────────
jclass LoadAutoCrystalClass121(JNIEnv* env, const char* const* names);
void AutoCrystalClass121(JNIEnv* env, jclass* dst, const char* yarn, const char* mojmap);
void AutoCrystalConstant121(JNIEnv* env, jobject* dst, jclass cls,
                            const char* yarn, const char* named,
                            const char* yarnSig, const char* mojSig);

// ── Explosion-protection (EPF) mappings ──────────────────────────────────────
// Enchantment protection (EPF) mappings shared by AutoCrystal and AnchorAura.
// Read from the four armour slots through the 1.21/26.3 ItemEnchantments API:
// Protection adds 1 EPF per level against all damage, Blast Protection adds 2
// EPF per level against explosions. Missing mappings leave EPF at 0, which
// keeps the estimate a conservative upper bound.
struct CombatProtectionMappings121 {
    jclass enchantmentsClass = nullptr;
    jobject equipmentHead = nullptr, equipmentChest = nullptr, equipmentLegs = nullptr, equipmentFeet = nullptr;
    jmethodID getItemBySlot = nullptr, getEnchantments = nullptr;
    jmethodID keySet = nullptr, getLevel = nullptr, registeredName = nullptr;
    jmethodID iterator = nullptr, hasNext = nullptr, next = nullptr;
    bool loggedCallError = false;
};

struct CombatDefenseMappings121 {
    jclass effect = nullptr;
    jobject armorToughnessAttr = nullptr, resistanceEffect = nullptr;
    CombatProtectionMappings121 protection;
    jmethodID getArmor = nullptr, getAttribute = nullptr;
    jmethodID getStatusEffect = nullptr, getAmplifier = nullptr;
    bool loggedDefense = false, loggedResistance = false, loggedProtection = false;
};

bool EnsureCombatProtection121(JNIEnv* env, jclass livingClass,
                               CombatProtectionMappings121* m);
int CombatEnchantmentProtection121(JNIEnv* env, jobject entity,
                                   const CombatProtectionMappings121& m,
                                   bool* loggedError = nullptr);
bool EnsureCombatExposure121(JNIEnv* env, jclass* explosionDst, jmethodID* seenPercentDst);
bool EnsureCombatArmor121(JNIEnv* env, jclass livingClass, CombatDefenseMappings121& m);
bool EnsureCombatResistance121(JNIEnv* env, jclass livingClass, CombatDefenseMappings121& m);
void CombatFillDefense121(JNIEnv* env, jobject entity, jclass livingClass,
                          CombatDefenseMappings121& m,
                          autocrystal::Defense* out, const char* moduleName);
void ResetCombatDefenseMappings121(JNIEnv* env, CombatDefenseMappings121& m);

// ── Shared combat rotation / conflict reporting ──────────────────────────────
bool CombatSameTick121(JNIEnv* env, jobject self, long long expected);

// Both modules run under g_jniRemapMtx. Only the session that acquired the
// broker may release it. Keep the original player alive through world changes
// so restoration never writes to the replacement player.
struct CombatLook121 {
    autocrystal::RotationState rotation;
    jobject player = nullptr;
    jmethodID setYaw = nullptr, setPitch = nullptr, setBody = nullptr;
    jmethodID usingItem = nullptr;
    jfieldID bodyYaw = nullptr;
    jfieldID lastSentYaw = nullptr, lastSentPitch = nullptr;
    bool queueOnly = false;
    long long observedTick = -1;
    float originalYaw = 0, originalPitch = 0, originalBody = 0;
    bool delivered = false;
    bool loggedRotation = false;
    bool visible = false;
    long long lastTick = -1;
    int attempts = 0;
    int waitRetries = 0;

    bool Sent(JNIEnv* env, const autocrystal::Angles& expected) const;
    bool Write(JNIEnv* env, float yaw, float pitch, float body);
    // A Pos or StatusOnly packet has no rotation bytes. Mark the vanilla
    // movement cache dirty so sendPosition chooses Rot/PosRot on its next
    // tick, even at rest. Never enqueue a packet or move the camera here.
    void RequestLook(JNIEnv* env);
    void Release(JNIEnv* env);
    void Reset(JNIEnv* env);
};

struct CombatStatus121 {
    ULONGLONG last = 0;
    std::string previous;
    void Report(const char* module, const char* reason);
};

const char* CombatConflict121(long long tick = -1);

struct CombatLookScope121 {
    JNIEnv* env;
    CombatLook121& look;
    bool keep;
    CombatStatus121* reporter;
    const char* module;
    const char* status = nullptr;
    bool acted = false;
    bool abandoned = false;
    bool reanchored = false;
    bool stepped = false;
    double errorDeg = 0.0;
    long long deliveredSeq = 0;

    CombatLookScope121(JNIEnv* e, CombatLook121& session,
                       CombatStatus121* statusReporter, const char* moduleName)
        : env(e), look(session), keep(false), reporter(statusReporter), module(moduleName) {}
    ~CombatLookScope121();
};

// A visible command settles only after a later player tick with a matching
// camera. Silent commands use the broker's delivery sequence instead.
// When `deliveredHits` is supplied, a previously delivered angle that still
// intersects the live target face or hitbox authorizes the action even if the
// desired center drifted while moving. `consumeOnReady = false` preserves a
// ready delivery during swap-delay pre-aiming.
bool CombatRotateTowards121(JNIEnv* env, jobject self, CombatLookScope121& scope,
                            bool rotate, bool visible, float cap,
                            const autocrystal::Position& eyes,
                            const autocrystal::Position& point, long long tick,
                            bool (*deliveredHits)(const autocrystal::Angles&, void*) = nullptr,
                            void* deliveredHitsCtx = nullptr,
                            bool consumeOnReady = true);

// InteractionResult describes local prediction. The server may still reject
// a predicted success, so Anchor Aura must also wait for block confirmation.
bool CombatUseRejected121(JNIEnv* env, jobject result, bool* mappingOrErrorOut = nullptr);

void ResetCombatLookArming121();

// ── Client-thread combat actions ─────────────────────────────────────────────
// AutoCrystal, AnchorAura and AutoTotem scan on the worker thread, but the
// vanilla MultiPlayerGameMode useItemOn/attack, Minecraft.setScreen and
// handleContainerInput writes touch client prediction and lifecycle state, so
// they run on Minecraft's client thread through the session helper drain. One
// request is in flight at a time; the worker waits briefly and cancels without
// executing if the client thread cannot take it in time. The drain handler runs
// on the client thread and never takes g_jniRemapMtx.
enum ClientActionKind121 {
    CLIENT_ACTION_USE_BLOCK = 0,
    CLIENT_ACTION_ATTACK,
    CLIENT_ACTION_OPEN_INVENTORY,
    CLIENT_ACTION_CLOSE_INVENTORY,
    CLIENT_ACTION_CONTAINER_CLICK,
    CLIENT_ACTION_APPLY_LOOK,
    CLIENT_ACTION_SELECT_SLOT,
};

enum ClientActionResult121 {
    CLIENT_ACTION_WAIT = 0,
    CLIENT_ACTION_ACCEPTED,
    CLIENT_ACTION_REJECTED,
    CLIENT_ACTION_EXCEPTION,
    // The mutation was committed on the client thread, but the worker's
    // bounded wait expired before completion. Treat as potentially applied:
    // never retry/duplicate or roll back on this result; executedTick is the
    // committed client tick when known.
    CLIENT_ACTION_IN_FLIGHT,
};

// Why the client-thread revalidation rejected an action (0 = none/other).
enum ClientActionRejectReason121 {
    CLIENT_ACTION_REJECT_NONE = 0,
    CLIENT_ACTION_REJECT_STALE_TARGET,
    CLIENT_ACTION_REJECT_TARGET_MOVED,
    CLIENT_ACTION_REJECT_OUT_OF_REACH,
    CLIENT_ACTION_REJECT_STALE_LOOK,
    CLIENT_ACTION_REJECT_LOOK_UNAVAILABLE,
    CLIENT_ACTION_REJECT_CHARGE_STATE,
    CLIENT_ACTION_REJECT_INTERACTION_RESULT,
};

// Client-thread outcome for combat actions. `executedTick` is the live player
// tick observed on the client thread when the mutating game call ran, so the
// caller can record delay ticks against the tick the action actually used
// (the client may advance from expectedTick to expectedTick + 1 before the
// drain runs). It is -1 when validation rejected the action before mutating.
struct ClientCombatOutcome121 {
    ClientActionResult121 result = CLIENT_ACTION_WAIT;
    long long executedTick = -1;
    int rejectReason = CLIENT_ACTION_REJECT_NONE;
};

// Rich combat request used by AutoCrystal and AnchorAura. The 17-argument
// SubmitClientAction121 overload below is kept as a compatibility wrapper.
// Revalidation fields are optional: when set, the client thread rechecks the
// live slot/item, world block/face/cell and reach/look before mutating.
struct ClientCombatActionRequest121 {
    ClientActionKind121 kind = CLIENT_ACTION_USE_BLOCK;
    jobject player = nullptr;
    jobject mode = nullptr;
    jobject hand = nullptr;
    jobject target = nullptr;   // BlockHitResult or target Entity
    jmethodID method = nullptr; // useItemOn or attack
    jfieldID modeField = nullptr;
    jobject inventory = nullptr;
    jmethodID getSelectedSlot = nullptr;
    jfieldID selectedSlotField = nullptr;
    int expectedSlot = -1;
    jmethodID usingItem = nullptr;
    jmethodID targetAlive = nullptr;
    long long expectedTick = -1;
    MainHandSwing121 swing;
    bool swingRequested = false;

    // Expected hotbar item in expectedSlot; forbiddenItem/requireNonEmpty are
    // used by AnchorAura's detonator (any non-empty non-glowstone item).
    jmethodID inventoryStack = nullptr;
    jmethodID stackItem = nullptr;
    jmethodID stackEmpty = nullptr;
    jobject expectedItem = nullptr;
    jobject forbiddenItem = nullptr;
    bool requireNonEmpty = false;

    // useItemOn target revalidation.
    jobject world = nullptr;
    jmethodID worldBlockState = nullptr;
    jmethodID stateIsAir = nullptr;
    jmethodID stateGetBlock = nullptr;
    jmethodID stateIsReplaceable = nullptr;
    jmethodID hitGetBlockPos = nullptr;
    jmethodID hitGetDirection = nullptr;
    jmethodID posEquals = nullptr;
    jclass posClass = nullptr;
    jmethodID posCtor = nullptr;
    int blockX = 0, blockY = 0, blockZ = 0;
    int cellX = 0, cellY = 0, cellZ = 0;
    jobject expectedFace = nullptr;
    bool hasFaceNormal = false;
    int faceNormalX = 0, faceNormalY = 0, faceNormalZ = 0;
    jobject expectedBlock = nullptr; // null => clicked block must be solid, not replaceable
    jobject placementVolume = nullptr;
    jmethodID otherEntities = nullptr;
    bool validateCellAir = false;
    bool allowReplaceableCell = false;
    double reach = 0.0;
    double aimX = 0.0, aimY = 0.0, aimZ = 0.0;
    bool checkVisibleLook = false;
    // ATTACK look validation: true keeps the planned look aligned with the
    // planned aim point within lookTolerance. False validates the live player
    // look ray against the live box instead (manual aim can hit the crystal
    // AABB away from center, and the camera may turn between scan and drain).
    bool requireAimAligned = true;
    double lookYaw = 0.0, lookPitch = 0.0;
    double lookTolerance = 1.5;
    jmethodID entityX = nullptr, entityY = nullptr, entityZ = nullptr, eyeY = nullptr;

    // ATTACK target AABB revalidation: read the live target's bounding box
    // before committing, so a crystal/target that moved or stepped behind cover
    // is rejected. Optional for the legacy 17-arg wrapper (reach stays 0).
    jmethodID targetBoundingBox = nullptr;
    jfieldID boxMinX = nullptr, boxMinY = nullptr, boxMinZ = nullptr;
    jfieldID boxMaxX = nullptr, boxMaxY = nullptr, boxMaxZ = nullptr;

    // Optional AnchorAura anchor-charge revalidation on the client thread. The
    // clicked anchor block's CHARGES property must remain in [min, max]
    // inclusive; a negative min disables the check (legacy callers/tests).
    jmethodID stateGetProperty = nullptr;
    jobject chargeProperty = nullptr;
    jmethodID propertyIntValue = nullptr;
    int expectedChargeMin = -1;
    int expectedChargeMax = -1;
};

// Client-thread hotbar selection; no worker-thread setSelectedSlot writes.
struct ClientSlotAction121 {
    jobject player = nullptr;
    jobject mode = nullptr;
    jfieldID modeField = nullptr;
    jobject inventory = nullptr;
    jmethodID setSelectedSlot = nullptr;
    jmethodID getSelectedSlot = nullptr;
    jfieldID selectedSlotField = nullptr;
    jmethodID usingItem = nullptr;
    int expectedCurrentSlot = -1;
    int wantedSlot = -1;
    long long expectedTick = -1;
    // Restores run while a screen/use-item state is being torn down; they
    // still validate the player, world and current slot, but not the paused UI.
    bool allowWhenPaused = false;
};

// Inventory actions carry the expected player/mode/menu/screen objects so the
// client-thread handler can validate the live state before mutating it. OPEN
// returns a new global ref to the inventory screen object through `outcome`.
struct ClientInventoryAction121 {
    ClientActionKind121 kind = CLIENT_ACTION_OPEN_INVENTORY;
    jobject player = nullptr;
    jobject mode = nullptr;
    jfieldID modeField = nullptr;
    jclass inventoryClass = nullptr;   // InventoryScreen class (OPEN, CLICK)
    jmethodID inventoryCtor = nullptr; // InventoryScreen(Player) (OPEN)
    jobject menu = nullptr;            // expected live containerMenu (CLICK)
    jfieldID menuField = nullptr;      // Player.containerMenu
    jfieldID syncIdField = nullptr;    // AbstractContainerMenu.syncId
    jmethodID handleContainerInput = nullptr; // MultiPlayerGameMode.handleContainerInput
    jobject clickType = nullptr;       // ContainerInput.SWAP
    jobject offhandSource = nullptr;   // exact item expected in the source slot
    bool replaceOffhand = false;       // only a totem can replace another item
    jobject ownedScreen = nullptr;     // screen this module opened, when any
    int containerId = -1;
    int slot = -1;
    int button = 0;
    bool requireInventoryScreen = false; // Legit: screen must be our inventory
    bool requireAnyScreenOpen = false;   // Wayland slot clicks: any GUI screen must stay open
    // Client tick observed by the worker when the action was planned. When
    // set, the client thread requires the live tick to stay within the
    // expected/expected+1 window and reports the executed tick back.
    long long expectedTick = -1;
    // CLOSE only: allow tearing down our exact owned screen during a world
    // transition so a same-world transition cannot orphan an open screen.
    bool allowDuringTransition = false;
};

struct ClientInventoryOutcome121 {
    jobject screen = nullptr; // global ref owned by caller; delete when done
    bool screenReused = false;
    long long executedTick = -1; // client-thread tick when the action ran
};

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
    bool swingRequested);

ClientActionResult121 SubmitClientAction121(
    JNIEnv* env,
    const ClientInventoryAction121& request,
    ClientInventoryOutcome121* outcome = nullptr);

ClientActionResult121 SubmitClientAction121(
    JNIEnv* env,
    const ClientCombatActionRequest121& request,
    ClientCombatOutcome121* outcome = nullptr);

ClientActionResult121 SubmitClientSlotAction121(
    JNIEnv* env,
    const ClientSlotAction121& request,
    ClientCombatOutcome121* outcome = nullptr);

void OnClientDrainMainThread(JNIEnv* env, jclass helperClass);
void SetClientDrainExtraHook121(void (*hook)(JNIEnv* env));

// True while any client-thread action is queued, executing, committed
// (IN_FLIGHT), or waiting for client-thread destruction after the worker left.
bool HasInFlightClientAction121();

// Bounded wait for every client-thread action currently owned by the worker or
// client thread to finish and be destroyed. Call before remapping/clearing
// bridge globals or tearing down the session. Returns true when idle, false on
// timeout (or when timeoutMs is INFINITE, which is rejected). Never called from
// the client drain handler; safe to call from any other thread.
bool WaitForClientActionIdle121(DWORD timeoutMs);

} // namespace game
} // namespace lc
