#pragma once
// game/game_view.h
// The version-neutral view of the running game shared by both bridges.
// Shared gameplay modules talk to this interface and the plain data structs
// below; mc_189.cpp and mc_121.cpp are the only files that resolve and call JNI
// for these reads and writes.

#include <string>
#include <vector>

namespace lc {
namespace game {

struct RuntimeFlags {
    // Legacy `GameState.mapped`: false while the player/world mappings are not
    // usable yet. The modern bridge has its own readiness guards and passes true.
    bool mapped = true;
    bool inWorld = false;
    bool screenOpen = false;
    bool holdingBlock = false;
    bool breakingBlock = false;
    bool lookingAtEntity = false;
    bool lookingAtEntityLatched = false;
    bool focused = true;
    bool worldTransitionActive = false;
};

struct PlayerState {
    // A local player object exists and was read from the Minecraft instance.
    bool available = false;
    // Position fields/methods resolved and returned finite values.
    bool positionValid = false;
    double x = 0.0;
    double y = 0.0;
    double z = 0.0;
    // Rotation fields/methods resolved and returned finite values.
    bool rotationValid = false;
    float yaw = 0.0f;
    float pitch = 0.0f;
    // World-space eye Y for reach/placement geometry (legacy eyeHeight / modern getEyeY).
    double eyeY = 0.0;
    bool eyeYValid = false;
};

struct ItemStackInfo {
    bool empty = true;
    int count = 0;
    // Translation/unlocalized item key (for example "item.minecraft.splash_potion").
    std::string itemKey;
    // Runtime Java class name of the item, used for class-identity fallbacks.
    std::string itemClass;
    // Classification flags resolved inside the version view. Defaults are fail-closed.
    int damage = 0;
    bool damageValid = false;
    bool fishingRod = false;
    bool sword = false;
    bool axe = false;
    bool mace = false;
    bool potion = false;
    bool splashPotion = false;
    bool healingSplashPotion = false;
    // Full-strength Instant Health points. Zero for regeneration or unknown effects.
    int instantHealHp = 0;
    // Placement item classification used by BlockIn.
    bool blockItem = false;
    bool blockItemClassKnown = false;
    std::string coverKey;
};

struct CrosshairInfo {
    bool valid = false;
    bool blockHit = false;
    bool entityHit = false;
    bool containerBlock = false;
    int entityId = 0;
    bool entityIdValid = false;
    // Live target classification used by WTap target filters.
    bool entityIsLiving = false;
    bool entityIsLivingKnown = false;
    bool entityIsPlayer = false;
    bool entityIsPlayerKnown = false;
    int blockX = 0;
    int blockY = 0;
    int blockZ = 0;
    bool blockPosValid = false;
    int blockFace = -1;
    bool blockFaceValid = false;
};

struct MotionState {
    double x = 0.0;
    double y = 0.0;
    double z = 0.0;
    bool valid = false;
};

// Game-thread local attack observation. Modern clients expose a cooldown
// ticker that resets to 0 when an attack is processed; 1.8.9 exposes swing
// animation state that restarts on a click/attack. WTap uses this instead of
// raw mouse edges so the tap never releases movement before the game processed
// the attack.
struct LocalAttackSignal {
    bool available = false;
    bool counterValid = false;
    int counter = 0;
    bool clickCounterValid = false;
    int clickCounter = 0;
    bool swingValid = false;
    bool swinging = false;
    int swingProgress = 0;
};

enum class PotionEffect {
    Nausea = 0,
    Blindness,
    Darkness
};

struct PotionEffectStatus {
    bool queryAvailable = false;
    bool holderAvailable = false;
    bool active = false;
};

enum class BoundKey {
    Forward = 0,
    Back,
    Jump,
    Sneak,
    Sprint
};

// Raw physical inputs that the existing modules deliberately read straight
// from Win32 (not through the game's key bindings).
enum class RawKey {
    W = 0,
    Shift,
    Space,
    LeftMouse,
    RightMouse
};

class InventoryView {
public:
    virtual ~InventoryView() {}

    // Selected hotbar slot 0..8, or -1 when the inventory mapping is unavailable.
    virtual int selectedSlot() = 0;
    // Selects a hotbar slot. Uses the game's setter method when present
    // (PlayerInventory.setSelectedSlot on modern versions), otherwise the raw
    // selected field. Legacy writes the raw field the same way the modules did.
    virtual bool selectSlot(int slot) = 0;
    // Writes the raw inventory selected-slot field, matching the transaction
    // paths whose vanilla tick observes the field directly and emits C09 only
    // when the new slot differs from the last one it sent.
    virtual bool selectSlotField(int slot) = 0;
    // Reads one hotbar slot 0..8. A failed JNI read returns false.
    virtual bool readHotbarSlot(int slot, ItemStackInfo& out) = 0;

    bool readHotbar(std::vector<ItemStackInfo>& out) {
        out.clear();
        out.resize(9);
        for (int slot = 0; slot < 9; ++slot) {
            if (!readHotbarSlot(slot, out[static_cast<std::size_t>(slot)])) return false;
        }
        return true;
    }
};

class KeyView {
public:
    virtual ~KeyView() {}

    // Physical state of a bound game key, including the version's Win32 /
    // LWJGL / GLFW / SDL fallback when the binding cannot be resolved.
    virtual bool boundKeyDown(BoundKey key) = 0;

    // Physical state of a raw input the modules intentionally read outside the
    // game's key bindings (W, Shift, Space, mouse buttons).
    virtual bool rawKeyDown(RawKey key) = 0;

    // Writes the game's KeyBinding pressed state. Returns false when the mapping
    // is missing or the write threw.
    virtual bool setBoundKeyPressed(BoundKey key, bool pressed) = 0;

    // Current game-side pressed state of a bound key (not physical input).
    // Returns false when the binding or its state mapping is unavailable.
    virtual bool readBoundKeyState(BoundKey, bool& out) {
        (void)out;
        return false;
    }

    // Game-thread local attack observation (counter or swing state).
    virtual bool readLocalAttackSignal(LocalAttackSignal& out) {
        (void)out;
        return false;
    }

    // Whether the binding needed to write this key resolved.
    virtual bool canSetBoundKey(BoundKey key) = 0;

    // One synthetic right-click press/release pair through SendInput.
    virtual bool rightClickInput() = 0;
};

class GameView : public InventoryView, public KeyView {
public:
    virtual ~GameView() {}

    virtual RuntimeFlags runtimeFlags() const = 0;
    bool inWorld() const { return runtimeFlags().inWorld; }
    bool screenOpen() const { return runtimeFlags().screenOpen; }
    bool focused() const { return runtimeFlags().focused; }
    bool worldTransitionActive() const { return runtimeFlags().worldTransitionActive; }

    // Local player position/rotation and availability.
    virtual bool readPlayer(PlayerState& out) = 0;
    // Optional on-demand estimate for one rod cast. No candidate keeps fixed timing.
    virtual int rodFlightTicks(int fallback) { return fallback; }
    // Reads the local player's active fishing bobber state when available.
    struct RodBobberState {
        bool present;
        bool hooked;
        bool landed;
        RodBobberState(bool p = false, bool h = false, bool l = false)
            : present(p), hooked(h), landed(l) {}
    };
    virtual bool readRodBobber(RodBobberState&) { return false; }

    // On-ground state. Returns false when the mapping is unavailable; callers
    // that need the existing graceful degradation keep their fail-open default.
    virtual bool readOnGround(bool& out) = 0;

    // Player hurtTime. Returns false when the mapping is unavailable.
    virtual bool readHurtTime(int& out) = 0;

    // Player tick counter (Entity.ticksExisted / Entity.age / tickCount).
    virtual bool readPlayerTick(int& out) = 0;

    // Player sprinting flag. Returns false when the mapping is unavailable.
    virtual bool readSprinting(bool& out) = 0;

    // Block query used by edge probes. Returns true only for a solid block.
    virtual bool isSolidBlockAt(double x, double y, double z) = 0;

    // Whether the version's right-click / item-use cooldown field resolved.
    virtual bool hasUseCooldown() = 0;
    // Clears the local use cooldown when > 0. Returns false when the mapping
    // is unavailable or the JNI read/write failed.
    virtual bool clearUseCooldown() = 0;
    // Clears the local miss-delay counter when != 0. Returns false when the
    // mapping is unavailable or the JNI read/write failed.
    virtual bool clearMissDelay() = 0;

    // NoJumpDelay helpers (local jump cooldown field).
    virtual bool hasJumpCooldown() { return false; }
    virtual bool clearJumpCooldown() { return false; }

    // Fullbright helpers (client-side gamma option).
    virtual bool readGamma(float& out) {
        (void)out;
        return false;
    }
    virtual bool writeGamma(float value) {
        (void)value;
        return false;
    }

    // Crosshair hit result (block/entity/container) and pointed entity id.
    virtual bool readCrosshair(CrosshairInfo& out) = 0;
    // Player state helpers used by AutoTool, Velocity and Reach.
    virtual bool readSneaking(bool& out) = 0;
    virtual bool readHealth(float& out) = 0;
    virtual bool readMaxHealth(float&) { return false; }
    virtual bool readMotion(MotionState& out) = 0;
    virtual bool writeMotion(const MotionState& motion) = 0;
    virtual bool writeHurtTime(int value) = 0;
    virtual bool readFluidState(bool& inWater, bool& inLava) = 0;
    // Optional movement guards for fall-rescue logic. Returns false when no
    // guard mapping resolved; callers fail open per field.
    struct FallGuards {
        bool flying;
        bool climbing;
        bool riding;
        FallGuards() : flying(false), climbing(false), riding(false) {}
    };
    virtual bool readFallGuards(FallGuards&) { return false; }
    // Stable identity of the current world object (System.identityHashCode).
    virtual bool readWorldIdentity(int& out) = 0;
    // World minimum build Y (0 on 1.8.9, getMinY/getBottomY on modern).
    virtual bool readWorldMinY(int& out) {
        (void)out;
        return false;
    }
    // AutoTool scoring helpers against the current crosshair block/entity.
    virtual bool findBestToolSlotForLookedBlock(int& outSlot) = 0;
    virtual bool findBestWeaponSlot(int& outSlot) = 0;
    // Reach adapter helpers.
    virtual bool readBlockReachDistance(double& out) = 0;
    virtual bool readPartialTicks(float& out) = 0;
    // AntiDebuff effect helpers.
    virtual bool removePotionEffect(PotionEffect effect) = 0;
    virtual bool queryPotionEffect(PotionEffect effect, PotionEffectStatus& out) = 0;
    // Resolves and arms the version's blindness fog hook when available.
    virtual bool armAntiDebuffFogHook() = 0;

    // BlockIn look and placement helpers.
    virtual bool readLook(double& yaw, double& pitch) = 0;
    virtual bool readBodyYaw(double& bodyYaw) = 0;
    virtual bool writeLook(double yaw, double pitch, double bodyYaw) = 0;
    virtual bool readSelectedSlot(int& outSlot) = 0;
    // 0 = air/replaceable, 1 = solid; false on mapping/query failure.
    virtual bool readBlockCell(int x, int y, int z, int& kind) = 0;
    // True when the AABB cell contains no living/non-spectator entity.
    virtual bool readCellEntitiesEmpty(int x, int y, int z, bool& empty) = 0;
    virtual bool prepareBlockInMappings() = 0;
    virtual void resetBlockInMappings() = 0;
};

} // namespace game
} // namespace lc
