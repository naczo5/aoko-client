#include <cmath>
#include <iostream>
#include <string>

#include "../src/main/cpp/modules/anti_debuff.h"
#include "../src/main/cpp/modules/auto_rod.h"
#include "../src/main/cpp/modules/auto_tool.h"
#include "../src/main/cpp/modules/backtrack.h"
#include "../src/main/cpp/modules/reach.h"
#include "../src/main/cpp/modules/throw_pot.h"
#include "../src/main/cpp/modules/velocity.h"

namespace lg = lc::game;

static int g_failures = 0;

static void ExpectTrue(bool value, const char* message) {
    if (!value) {
        std::cerr << "FAIL: " << message << std::endl;
        ++g_failures;
    }
}

static void ExpectFalse(bool value, const char* message) {
    if (value) {
        std::cerr << "FAIL: " << message << std::endl;
        ++g_failures;
    }
}

static void ExpectNear(double actual, double expected, const char* message) {
    if (std::fabs(actual - expected) > 1e-9) {
        std::cerr << "FAIL: " << message << " (got " << actual
                  << ", expected " << expected << ")" << std::endl;
        ++g_failures;
    }
}

static int EffectIndex(lg::PotionEffect effect) {
    return static_cast<int>(effect);
}

class FakeView : public lg::GameView {
public:
    lg::RuntimeFlags flags;
    lg::PlayerState player;
    bool playerReadOk = true;

    bool onGround = true;
    bool onGroundKnown = true;

    bool hurtKnown = true;
    int hurtTime = 0;

    bool tickKnown = true;
    int tick = 0;

    bool sprinting = false;
    bool sneaking = false;

    float health = 20.0f;
    bool healthKnown = true;
    float maxHealth = 20;
    bool readMaxHealth(float& out) override {
        out = maxHealth;
        return maxHealth > 0;
    }

    lg::MotionState motion;
    bool motionKnown = false;
    int motionWrites = 0;
    lg::MotionState lastWrittenMotion;
    bool writeMotionResult = true;

    int hurtWrites = 0;

    bool inWater = false;
    bool inLava = false;
    bool fluidKnown = true;

    bool worldIdentityKnown = true;
    int worldIdentity = 1;

    lg::CrosshairInfo crosshair;
    bool crosshairKnown = true;

    bool bestToolKnown = false;
    int bestToolSlot = -1;
    bool bestWeaponKnown = false;
    int bestWeaponSlot = -1;

    double blockReach = 4.5;
    float partialTicks = 1.0f;
    bool solidAtProbe = false;

    bool bound[4] = {false, false, false, false};
    bool raw[5] = {false, false, false, false, false};
    bool canSet[4] = {true, true, true, true};
    bool setResult = true;
    bool setPressedValue[4] = {false, false, false, false};
    int setCalls = 0;
    int rightClickCalls = 0;
    bool rightClickResult = true;
    int flightTicks = 0;
    int flightReads = 0;
    lg::AutoRodModule* cancelDuringFlightRead = nullptr;
    int rodFlightTicks(int fallback) override {
        ++flightReads;
        if (cancelDuringFlightRead) cancelDuringFlightRead->cancelRequests();
        return flightTicks ? flightTicks : fallback;
    }
    bool bobberKnown = false;
    lg::GameView::RodBobberState bobber;
    int bobberReads = 0;
    bool readRodBobber(lg::GameView::RodBobberState& out) override {
        ++bobberReads;
        if (!bobberKnown) return false;
        out = bobber;
        return true;
    }

    int selectedSlot_ = 0;
    int selectCalls = 0;
    bool selectResult = true;
    int selectFieldCalls = 0;
    int lastSelectField = -1;
    bool selectFieldResult = true;

    lg::ItemStackInfo hotbar[9];
    bool hotbarKnown = true;
    bool hotbarSlotFail[9] = {false, false, false, false, false,
                              false, false, false, false};

    int removeCalls[3] = {0, 0, 0};
    bool removeResult[3] = {true, true, true};
    bool removed[3] = {false, false, false};
    bool queryReturn[3] = {false, false, false};
    lg::PotionEffectStatus queryStatus[3];
    bool armFogResult = false;
    int armFogCalls = 0;

    FakeView() {
        player.available = true;
        player.positionValid = true;
        player.rotationValid = true;
        player.x = 0.0;
        player.y = 64.0;
        player.z = 0.0;
        player.yaw = 0.0f;
        player.pitch = 80.0f;
        flags.mapped = true;
        flags.inWorld = true;
        flags.focused = true;
    }

    lg::RuntimeFlags runtimeFlags() const override { return flags; }

    bool readPlayer(lg::PlayerState& out) override {
        if (!playerReadOk) return false;
        out = player;
        return true;
    }

    bool readOnGround(bool& out) override {
        if (!onGroundKnown) return false;
        out = onGround;
        return true;
    }

    bool readHurtTime(int& out) override {
        if (!hurtKnown) return false;
        out = hurtTime;
        return true;
    }

    bool readPlayerTick(int& out) override {
        if (!tickKnown) return false;
        out = tick;
        return true;
    }

    bool readSprinting(bool& out) override {
        out = sprinting;
        return true;
    }

    bool isSolidBlockAt(double, double, double) override { return solidAtProbe; }
    bool hasUseCooldown() override { return true; }
    bool clearUseCooldown() override { return true; }
    bool clearMissDelay() override { return true; }

    bool readCrosshair(lg::CrosshairInfo& out) override {
        if (!crosshairKnown) return false;
        out = crosshair;
        return true;
    }

    bool readSneaking(bool& out) override {
        out = sneaking;
        return true;
    }

    bool readHealth(float& out) override {
        if (!healthKnown) return false;
        out = health;
        return true;
    }

    bool readMotion(lg::MotionState& out) override {
        if (!motionKnown) return false;
        out = motion;
        return true;
    }

    bool writeMotion(const lg::MotionState& value) override {
        if (!writeMotionResult) return false;
        ++motionWrites;
        lastWrittenMotion = value;
        return true;
    }

    bool writeHurtTime(int) override {
        ++hurtWrites;
        return true;
    }

    bool readFluidState(bool& water, bool& lava) override {
        if (!fluidKnown) return false;
        water = inWater;
        lava = inLava;
        return true;
    }

    bool readWorldIdentity(int& out) override {
        if (!worldIdentityKnown) return false;
        out = worldIdentity;
        return true;
    }

    bool findBestToolSlotForLookedBlock(int& out) override {
        if (!bestToolKnown) return false;
        out = bestToolSlot;
        return true;
    }

    bool findBestWeaponSlot(int& out) override {
        if (!bestWeaponKnown) return false;
        out = bestWeaponSlot;
        return true;
    }

    bool readBlockReachDistance(double& out) override {
        out = blockReach;
        return true;
    }

    bool readPartialTicks(float& out) override {
        out = partialTicks;
        return true;
    }

    bool removePotionEffect(lg::PotionEffect effect) override {
        const int index = EffectIndex(effect);
        ++removeCalls[index];
        if (!removeResult[index]) return false;
        removed[index] = true;
        return true;
    }

    bool queryPotionEffect(lg::PotionEffect effect, lg::PotionEffectStatus& out) override {
        const int index = EffectIndex(effect);
        if (!queryReturn[index]) {
            out = lg::PotionEffectStatus();
            return false;
        }
        out = queryStatus[index];
        return true;
    }

    bool armAntiDebuffFogHook() override {
        ++armFogCalls;
        return armFogResult;
    }
    bool readLook(double& yaw, double& pitch) override {
        yaw = player.yaw;
        pitch = player.pitch;
        return player.rotationValid;
    }
    bool readBodyYaw(double& bodyYaw) override { bodyYaw = player.yaw; return false; }
    bool writeLook(double yaw, double pitch, double) override {
        player.yaw = static_cast<float>(yaw);
        player.pitch = static_cast<float>(pitch);
        return true;
    }
    bool readSelectedSlot(int& out) override {
        out = selectedSlot_;
        return true;
    }
    bool readBlockCell(int, int, int, int& kind) override { kind = 0; return true; }
    bool readCellEntitiesEmpty(int, int, int, bool& empty) override { empty = true; return true; }
    bool prepareBlockInMappings() override { return true; }
    void resetBlockInMappings() override {}

    int selectedSlot() override { return selectedSlot_; }

    bool selectSlot(int slot) override {
        ++selectCalls;
        if (!selectResult) return false;
        if (slot >= 0 && slot < 9) selectedSlot_ = slot;
        return true;
    }

    bool selectSlotField(int slot) override {
        ++selectFieldCalls;
        lastSelectField = slot;
        if (!selectFieldResult) return false;
        if (slot >= 0 && slot < 9) selectedSlot_ = slot;
        return true;
    }

    bool readHotbarSlot(int slot, lg::ItemStackInfo& out) override {
        if (slot < 0 || slot >= 9) return false;
        if (!hotbarKnown || hotbarSlotFail[slot]) return false;
        out = hotbar[slot];
        return true;
    }

    bool boundKeyDown(lg::BoundKey key) override {
        return bound[static_cast<int>(key)];
    }

    bool rawKeyDown(lg::RawKey key) override {
        return raw[static_cast<int>(key)];
    }

    bool setBoundKeyPressed(lg::BoundKey key, bool pressed) override {
        ++setCalls;
        if (!setResult) return false;
        setPressedValue[static_cast<int>(key)] = pressed;
        return true;
    }

    bool canSetBoundKey(lg::BoundKey key) override {
        return canSet[static_cast<int>(key)];
    }

    bool rightClickInput() override {
        ++rightClickCalls;
        return rightClickResult;
    }
};

static lg::ItemStackInfo Stack() {
    lg::ItemStackInfo info;
    info.empty = false;
    info.count = 1;
    return info;
}

static lg::ItemStackInfo RodStack() {
    lg::ItemStackInfo info = Stack();
    info.fishingRod = true;
    return info;
}

static lg::ItemStackInfo HealingPotStack() {
    lg::ItemStackInfo info = Stack();
    info.potion = true;
    info.splashPotion = true;
    info.healingSplashPotion = true;
    return info;
}

static lg::ItemStackInfo SplashPotStack() {
    lg::ItemStackInfo info = Stack();
    info.potion = true;
    info.splashPotion = true;
    return info;
}

static void TestAutoTool() {
    // Weapon swap and swap-back ownership lifecycle.
    {
        lg::BridgeContext ctx;
        lc::SharedConfig cfg;
        FakeView view;
        lg::AutoToolModule module;
        lg::AutoToolBusy busy;

        cfg.autoToolEnabled = true;
        cfg.autoToolSwapWeapon = true;
        cfg.autoToolInstantSwap = true;
        cfg.autoToolSwapBack = true;
        cfg.autoToolSwapBackDelay = 0;
        view.flags.lookingAtEntity = true;
        view.bestWeaponKnown = true;
        view.bestWeaponSlot = 4;

        module.tick(ctx, view, cfg, busy);
        ExpectTrue(view.selectedSlot() == 4, "AutoTool swaps to best weapon slot on entity hit");
        ExpectTrue(view.selectFieldCalls == 1 && view.lastSelectField == 4,
                   "AutoTool writes selected slot through slot field");
        ExpectTrue(ctx.ownership().holds(lg::Resource::Hotbar, lg::Owner::AutoTool),
                   "AutoTool acquires Hotbar ownership on swap");
        ExpectTrue(module.busy(), "AutoTool is busy after swap");

        view.flags.lookingAtEntity = false;
        view.raw[static_cast<int>(lg::RawKey::LeftMouse)] = false;
        module.tick(ctx, view, cfg, busy);
        ExpectTrue(view.selectedSlot() == 0,
                   "AutoTool swaps back to original slot when target clears");
        ExpectTrue(view.selectFieldCalls == 2 && view.lastSelectField == 0,
                   "AutoTool swap-back writes original slot field");
        ExpectFalse(module.busy(), "AutoTool is idle after swap-back completes");
        ExpectFalse(ctx.ownership().holds(lg::Resource::Hotbar, lg::Owner::AutoTool),
                    "AutoTool releases Hotbar ownership after swap-back");
    }

    // Block tool selection and non-swap-back ownership release.
    {
        lg::BridgeContext ctx;
        lc::SharedConfig cfg;
        FakeView view;
        lg::AutoToolModule module;
        lg::AutoToolBusy busy;

        cfg.autoToolEnabled = true;
        cfg.autoToolSwapWeapon = true;
        cfg.autoToolInstantSwap = true;
        cfg.autoToolRequireMouseDown = true;
        cfg.autoToolSwapToDelay = 0;
        cfg.autoToolSwapBack = false;
        view.raw[static_cast<int>(lg::RawKey::LeftMouse)] = true;
        view.crosshair.blockHit = true;
        view.bestToolKnown = true;
        view.bestToolSlot = 2;

        module.tick(ctx, view, cfg, busy);
        ExpectTrue(view.selectedSlot() == 2, "AutoTool selects best tool slot for looked block");
        ExpectTrue(view.lastSelectField == 2, "AutoTool selects tool through slot field");
        ExpectTrue(ctx.ownership().holds(lg::Resource::Hotbar, lg::Owner::AutoTool),
                   "AutoTool holds Hotbar ownership while latched on tool");
        ExpectTrue(module.busy(), "AutoTool is busy while latched on tool");

        module.tick(ctx, view, cfg, busy);
        ExpectFalse(module.busy(), "AutoTool clears busy once swapBack-off swap lands");
        ExpectFalse(ctx.ownership().holds(lg::Resource::Hotbar, lg::Owner::AutoTool),
                    "AutoTool releases ownership after swapBack-off swap lands");
        ExpectTrue(view.selectedSlot() == 2, "AutoTool stays on selected tool slot");
    }

    // Busy gate and foreign Hotbar ownership gate.
    {
        lg::BridgeContext ctx;
        lc::SharedConfig cfg;
        FakeView view;
        lg::AutoToolModule module;
        lg::AutoToolBusy busy;

        cfg.autoToolEnabled = true;
        cfg.autoToolSwapWeapon = true;
        cfg.autoToolInstantSwap = true;
        cfg.autoToolRequireMouseDown = false;
        view.flags.lookingAtEntity = true;
        view.bestWeaponKnown = true;
        view.bestWeaponSlot = 4;

        busy.blockIn = true;
        module.tick(ctx, view, cfg, busy);
        ExpectTrue(view.selectedSlot() == 0, "AutoTool busy gate blocks swap");
        ExpectTrue(view.selectFieldCalls == 0, "AutoTool busy gate performs no slot write");
        ExpectFalse(module.busy(), "AutoTool does not track state while busy");
        ExpectFalse(ctx.ownership().holds(lg::Resource::Hotbar, lg::Owner::AutoTool),
                    "AutoTool busy gate acquires no ownership");

        busy.blockIn = false;
        ExpectTrue(ctx.ownership().acquire(lg::Resource::Hotbar, lg::Owner::AutoRod),
                   "test pre-acquires Hotbar for another owner");
        module.tick(ctx, view, cfg, busy);
        ExpectTrue(view.selectedSlot() == 0, "AutoTool yields to another Hotbar owner");
        ExpectTrue(ctx.ownership().holds(lg::Resource::Hotbar, lg::Owner::AutoRod),
                   "AutoTool leaves foreign Hotbar ownership intact");
        ExpectFalse(module.busy(), "AutoTool does not track state under foreign ownership");

        ctx.ownership().release(lg::Resource::Hotbar, lg::Owner::AutoRod);
        module.tick(ctx, view, cfg, busy);
        ExpectTrue(view.selectedSlot() == 4, "AutoTool swaps after foreign ownership clears");
        ExpectTrue(ctx.ownership().holds(lg::Resource::Hotbar, lg::Owner::AutoTool),
                   "AutoTool acquires ownership after gate clears");
    }

    // Disabled cleanup restores original slot and clears state/ownership.
    {
        lg::BridgeContext ctx;
        lc::SharedConfig cfg;
        FakeView view;
        lg::AutoToolModule module;
        lg::AutoToolBusy busy;

        cfg.autoToolEnabled = true;
        cfg.autoToolSwapWeapon = true;
        cfg.autoToolInstantSwap = true;
        cfg.autoToolSwapBack = true;
        view.flags.lookingAtEntity = true;
        view.bestWeaponKnown = true;
        view.bestWeaponSlot = 4;

        module.tick(ctx, view, cfg, busy);
        ExpectTrue(view.selectedSlot() == 4 && module.busy(), "AutoTool setup swaps before disable");
        int selectFieldsBefore = view.selectFieldCalls;

        cfg.autoToolEnabled = false;
        module.tick(ctx, view, cfg, busy);
        ExpectTrue(view.selectedSlot() == 0, "AutoTool disabled cleanup restores original slot");
        ExpectTrue(view.selectFieldCalls == selectFieldsBefore + 1 && view.lastSelectField == 0,
                   "AutoTool disabled cleanup writes original slot");
        ExpectFalse(module.busy(), "AutoTool disabled cleanup clears state");
        ExpectFalse(ctx.ownership().holds(lg::Resource::Hotbar, lg::Owner::AutoTool),
                    "AutoTool disabled cleanup releases ownership");
    }

    // Best-effort cleanup still clears state when restore cannot be written.
    {
        lg::BridgeContext ctx;
        lc::SharedConfig cfg;
        FakeView view;
        lg::AutoToolModule module;
        lg::AutoToolBusy busy;

        cfg.autoToolEnabled = true;
        cfg.autoToolSwapWeapon = true;
        cfg.autoToolInstantSwap = true;
        cfg.autoToolSwapBack = true;
        view.flags.lookingAtEntity = true;
        view.bestWeaponKnown = true;
        view.bestWeaponSlot = 4;
        module.tick(ctx, view, cfg, busy);
        ExpectTrue(view.selectedSlot() == 4, "AutoTool best-effort setup swaps");

        view.selectFieldResult = false;
        cfg.autoToolEnabled = false;
        module.tick(ctx, view, cfg, busy);
        ExpectTrue(view.selectedSlot() == 4, "AutoTool failed restore leaves slot unchanged");
        ExpectFalse(module.busy(), "AutoTool best-effort cleanup clears swapped state");
        ExpectFalse(ctx.ownership().holds(lg::Resource::Hotbar, lg::Owner::AutoTool),
                    "AutoTool best-effort cleanup releases ownership");
    }
}

static void TestVelocity() {
    // LegacyImmediate scaling, threshold, chance, read failure and disable.
    {
        lg::BridgeContext ctx;
        FakeView view;
        lc::SharedConfig cfg;
        lg::VelocityModule module(lg::VelocityMode::LegacyImmediate);

        cfg.velocityEnabled = true;
        cfg.velocityHorizontal = 50;
        cfg.velocityVertical = 25;
        cfg.velocityChance = 100;
        view.hurtTime = 0;
        view.motionKnown = true;
        view.motion.x = 1.0;
        view.motion.y = 0.5;
        view.motion.z = -0.2;

        module.tick(ctx, view, cfg);
        ExpectTrue(module.lastHurtTime() == 0, "Velocity legacy samples zero hurtTime");
        ExpectTrue(view.motionWrites == 0, "Velocity legacy does not scale without hurt edge");

        view.hurtTime = 10;
        module.tick(ctx, view, cfg);
        ExpectTrue(view.motionWrites == 1, "Velocity legacy scales motion on new hurt edge");
        ExpectNear(view.lastWrittenMotion.x, 0.5, "Velocity legacy horizontal X percent");
        ExpectNear(view.lastWrittenMotion.y, 0.125, "Velocity legacy vertical percent");
        ExpectNear(view.lastWrittenMotion.z, -0.1, "Velocity legacy horizontal Z percent");
        ExpectTrue(view.lastWrittenMotion.valid, "Velocity legacy writes valid motion");
        ExpectTrue(module.lastHurtTime() == 10, "Velocity legacy records hurtTime");
        ExpectTrue(module.hasPending(), "Velocity legacy tracks active hurt edge");

        view.hurtTime = 12;
        view.motion.x = 0.01;
        view.motion.y = 0.01;
        view.motion.z = 0.01;
        module.tick(ctx, view, cfg);
        ExpectTrue(view.motionWrites == 1, "Velocity legacy ignores sub-threshold knockback");
        ExpectTrue(module.lastHurtTime() == 12, "Velocity legacy updates hurtTime after threshold miss");

        view.hurtTime = 0;
        module.tick(ctx, view, cfg);
        view.hurtTime = 10;
        view.motion.x = 1.0;
        view.motion.y = 0.5;
        view.motion.z = 0.0;
        cfg.velocityChance = 0;
        module.tick(ctx, view, cfg);
        ExpectTrue(view.motionWrites == 1, "Velocity legacy chance 0 does not scale");
        ExpectTrue(module.lastHurtTime() == 10, "Velocity legacy chance miss still tracks hurtTime");

        cfg.velocityChance = 100;
        view.hurtKnown = false;
        view.hurtTime = 0;
        module.tick(ctx, view, cfg);
        ExpectTrue(module.lastHurtTime() == 10,
                   "Velocity legacy preserves lastHurtTime on read failure");

        view.hurtKnown = true;
        view.hurtTime = 0;
        module.tick(ctx, view, cfg);
        ExpectTrue(module.lastHurtTime() == 0, "Velocity legacy resumes tracking after read recovers");
        view.hurtTime = 10;
        module.tick(ctx, view, cfg);
        ExpectTrue(module.lastHurtTime() == 10, "Velocity legacy re-arms before disable");

        cfg.velocityEnabled = false;
        module.tick(ctx, view, cfg);
        ExpectTrue(module.lastHurtTime() == 0, "Velocity legacy disabled resets lastHurtTime");
        ExpectFalse(module.hasPending(), "Velocity legacy disabled clears pending state");
    }

    // ModernPending captures prev baseline and scales delta in the same tick.
    {
        lg::BridgeContext ctx;
        FakeView view;
        lc::SharedConfig cfg;
        lg::VelocityModule module(lg::VelocityMode::ModernPending);

        ExpectTrue(module.mode() == lg::VelocityMode::ModernPending,
                   "Velocity constructor selects ModernPending mode");
        cfg.velocityEnabled = true;
        cfg.velocityHorizontal = 50;
        cfg.velocityVertical = 25;
        cfg.velocityChance = 100;
        view.hurtTime = 0;
        view.motionKnown = true;
        view.motion.x = 0.1;
        view.motion.y = 0.0;
        view.motion.z = 0.0;

        module.tick(ctx, view, cfg);
        ExpectTrue(view.motionWrites == 0, "Velocity modern baseline sample writes no motion");
        ExpectFalse(module.pendingWindowActive(), "Velocity modern baseline opens no pending window");

        view.hurtTime = 10;
        view.motion.x = 1.1;
        view.motion.y = 0.5;
        view.motion.z = 0.2;
        module.tick(ctx, view, cfg);
        ExpectTrue(view.motionWrites == 1, "Velocity modern scales new hit delta");
        ExpectNear(view.lastWrittenMotion.x, 0.6, "Velocity modern scales delta X from prev baseline");
        ExpectNear(view.lastWrittenMotion.y, 0.125, "Velocity modern scales delta Y from prev baseline");
        ExpectNear(view.lastWrittenMotion.z, 0.1, "Velocity modern scales delta Z from prev baseline");
        ExpectFalse(module.pendingWindowActive(),
                    "Velocity modern closes pending window after applying delta");
        ExpectTrue(module.lastHurtTime() == 10, "Velocity modern records hurtTime on hit");

        view.hurtKnown = false;
        view.hurtTime = 0;
        module.tick(ctx, view, cfg);
        ExpectTrue(module.lastHurtTime() == 10,
                   "Velocity modern preserves lastHurtTime on read failure");

        module.reset(ctx, view);
        ExpectTrue(module.lastHurtTime() == 0, "Velocity modern reset clears lastHurtTime");
        ExpectFalse(module.hasPending(), "Velocity modern reset clears pending state");
        ExpectFalse(module.pendingWindowActive(), "Velocity modern reset clears pending window");
    }

    // ModernPending pending window lifecycle, threshold and chance.
    {
        lg::BridgeContext ctx;
        FakeView view;
        lc::SharedConfig cfg;
        lg::VelocityModule module(lg::VelocityMode::ModernPending);

        cfg.velocityEnabled = true;
        cfg.velocityHorizontal = 80;
        cfg.velocityVertical = 60;
        cfg.velocityChance = 100;
        view.motionKnown = true;
        view.motion.x = 0.1;
        view.motion.y = 0.0;
        view.motion.z = 0.0;
        view.hurtTime = 0;
        module.tick(ctx, view, cfg);

        view.hurtTime = 10;
        module.tick(ctx, view, cfg);
        ExpectTrue(view.motionWrites == 0, "Velocity modern ignores zero knockback delta");
        ExpectTrue(module.pendingWindowActive(),
                   "Velocity modern opens pending window before delta appears");

        cfg.velocityEnabled = false;
        module.tick(ctx, view, cfg);
        ExpectFalse(module.pendingWindowActive(), "Velocity modern disabled clears pending window");

        module.reset(ctx, view);
        cfg.velocityEnabled = true;
        view.flags.worldTransitionActive = false;
        view.hurtTime = 0;
        view.motion.x = 0.1;
        view.motion.y = 0.0;
        view.motion.z = 0.0;
        module.tick(ctx, view, cfg);
        view.hurtTime = 10;
        module.tick(ctx, view, cfg);
        ExpectTrue(module.pendingWindowActive(),
                   "Velocity modern reopens pending window on new hit");
        view.flags.worldTransitionActive = true;
        module.tick(ctx, view, cfg);
        ExpectFalse(module.pendingWindowActive(),
                    "Velocity modern world transition clears pending window");

        view.flags.worldTransitionActive = false;
        module.reset(ctx, view);
        cfg.velocityChance = 0;
        view.hurtTime = 0;
        view.motion.x = 0.1;
        view.motion.y = 0.0;
        view.motion.z = 0.0;
        module.tick(ctx, view, cfg);
        view.hurtTime = 10;
        view.motion.x = 1.1;
        view.motion.y = 0.5;
        view.motion.z = 0.2;
        module.tick(ctx, view, cfg);
        ExpectTrue(view.motionWrites == 0, "Velocity modern chance 0 does not scale");
        ExpectFalse(module.pendingWindowActive(),
                    "Velocity modern chance 0 does not open pending window");
    }
}

static void TestAntiDebuff() {
    // Removes Nausea/Darkness, never Blindness, query-fallback fog + throttle.
    {
        lg::BridgeContext ctx;
        lc::SharedConfig cfg;
        FakeView view;
        lg::AntiDebuffModule module;

        cfg.antiDebuffEnabled = true;
        view.armFogResult = false;
        view.queryReturn[EffectIndex(lg::PotionEffect::Blindness)] = true;
        view.queryStatus[EffectIndex(lg::PotionEffect::Blindness)].queryAvailable = true;
        view.queryStatus[EffectIndex(lg::PotionEffect::Blindness)].holderAvailable = true;
        view.queryStatus[EffectIndex(lg::PotionEffect::Blindness)].active = true;

        DWORD before = GetTickCount();
        module.tick(ctx, view, cfg);
        DWORD after = GetTickCount();

        ExpectTrue(view.removed[EffectIndex(lg::PotionEffect::Nausea)],
                   "AntiDebuff removes Nausea");
        ExpectTrue(view.removed[EffectIndex(lg::PotionEffect::Darkness)],
                   "AntiDebuff removes Darkness");
        ExpectTrue(view.removeCalls[EffectIndex(lg::PotionEffect::Blindness)] == 0 &&
                       !view.removed[EffectIndex(lg::PotionEffect::Blindness)],
                   "AntiDebuff never removes Blindness");
        ExpectTrue(module.fogSuppress(),
                   "AntiDebuff query fallback enables blindness fog suppression");

        int callsAfterFirst = view.removeCalls[EffectIndex(lg::PotionEffect::Nausea)] +
                              view.removeCalls[EffectIndex(lg::PotionEffect::Darkness)];
        if (after - before < 50) {
            module.tick(ctx, view, cfg);
            int callsAfterSecond = view.removeCalls[EffectIndex(lg::PotionEffect::Nausea)] +
                                   view.removeCalls[EffectIndex(lg::PotionEffect::Darkness)];
            ExpectTrue(callsAfterSecond == callsAfterFirst,
                       "AntiDebuff throttles repeated ticks within 50ms");
        }

        module.reset();
        ExpectFalse(module.fogSuppress(), "AntiDebuff reset clears fog suppression");
        view.armFogResult = true;
        module.tick(ctx, view, cfg);
        ExpectTrue(view.armFogCalls >= 1, "AntiDebuff attempts to arm fog hook");
        ExpectFalse(module.fogSuppress(),
                    "AntiDebuff disables fallback once render hook arms");
        ExpectTrue(view.removeCalls[EffectIndex(lg::PotionEffect::Blindness)] == 0,
                   "AntiDebuff still never removes Blindness after hook arms");

        module.reset();
        view.armFogResult = false;
        module.tick(ctx, view, cfg);
        ExpectTrue(module.fogSuppress(),
                   "AntiDebuff query fallback active again after reset");
        cfg.antiDebuffEnabled = false;
        module.tick(ctx, view, cfg);
        ExpectFalse(module.fogSuppress(),
                    "AntiDebuff disabled clears fog suppression");
        ExpectTrue(ctx.moduleStatusJson().find("antidebuff") == std::string::npos,
                   "AntiDebuff disabled clears module status");
    }

    // World leave, world transition and reset clear fog suppression.
    {
        lg::BridgeContext ctx;
        lc::SharedConfig cfg;
        FakeView view;
        lg::AntiDebuffModule module;

        cfg.antiDebuffEnabled = true;
        view.armFogResult = false;
        view.queryReturn[EffectIndex(lg::PotionEffect::Blindness)] = true;
        view.queryStatus[EffectIndex(lg::PotionEffect::Blindness)].queryAvailable = true;
        view.queryStatus[EffectIndex(lg::PotionEffect::Blindness)].holderAvailable = true;
        view.queryStatus[EffectIndex(lg::PotionEffect::Blindness)].active = true;

        module.tick(ctx, view, cfg);
        ExpectTrue(module.fogSuppress(), "AntiDebuff fog fallback active in world");

        view.flags.inWorld = false;
        module.tick(ctx, view, cfg);
        ExpectFalse(module.fogSuppress(), "AntiDebuff world leave clears fog suppression");

        view.flags.inWorld = true;
        module.reset();
        module.tick(ctx, view, cfg);
        ExpectTrue(module.fogSuppress(), "AntiDebuff fog fallback active after world re-entry");

        view.flags.worldTransitionActive = true;
        module.tick(ctx, view, cfg);
        ExpectFalse(module.fogSuppress(), "AntiDebuff world transition clears fog suppression");

        view.flags.worldTransitionActive = false;
        module.reset();
        module.tick(ctx, view, cfg);
        ExpectTrue(module.fogSuppress(), "AntiDebuff fog fallback re-enabled after transition");
        module.reset();
        ExpectFalse(module.fogSuppress(), "AntiDebuff reset clears active fog suppression");
        ExpectTrue(view.removeCalls[EffectIndex(lg::PotionEffect::Blindness)] == 0,
                   "AntiDebuff never calls Blindness removal across resets");
    }

    // Removal unavailable reports module status.
    {
        lg::BridgeContext ctx;
        lc::SharedConfig cfg;
        FakeView view;
        lg::AntiDebuffModule module;

        cfg.antiDebuffEnabled = true;
        view.removeResult[EffectIndex(lg::PotionEffect::Nausea)] = false;
        view.removeResult[EffectIndex(lg::PotionEffect::Darkness)] = false;
        view.armFogResult = true;
        module.tick(ctx, view, cfg);
        ExpectTrue(ctx.moduleStatusJson().find("Missing potion effect removal mapping") !=
                       std::string::npos,
                   "AntiDebuff reports missing potion removal mapping");
    }
}

static void TestBacktrack() {
    struct View : FakeView {
        jobject crosshairTarget = nullptr;
        bool readCrosshairTarget(lg::CrosshairInfo& out, jobject* target) {
            *target = crosshairTarget ? crosshairTarget : reinterpret_cast<jobject>(this);
            return readCrosshair(out);
        }
    } view;
    static int polls, stops, globals;
    static jobject lastPolledTarget;
    static bool exception, failPoll;
    static _jclass helper;
    static _jobject player, respawnTarget;
    static _jdoubleArray marker;
    JNINativeInterface_ table = {};
    table.PushLocalFrame = [](JNIEnv*, jint) -> jint { return JNI_OK; };
    table.PopLocalFrame = [](JNIEnv*, jobject result) { return result; };
    table.ExceptionCheck = [](JNIEnv*) -> jboolean { return exception; };
    table.ExceptionClear = [](JNIEnv*) { exception = false; };
    table.IsSameObject = [](JNIEnv*, jobject a, jobject b) -> jboolean {
        return a == b ? JNI_TRUE : JNI_FALSE;
    };
    table.GetObjectField = [](JNIEnv*, jobject, jfieldID) { return &player; };
    static _jobject gameLoader;
    table.GetObjectClass = [](JNIEnv*, jobject) { return &helper; };
    table.GetMethodID = [](JNIEnv*, jclass, const char* name, const char* signature) {
        ExpectTrue(std::string(name) == "getClassLoader" &&
                   std::string(signature) == "()Ljava/lang/ClassLoader;", "Backtrack queries the defining loader");
        return reinterpret_cast<jmethodID>(&gameLoader);
    };
    table.CallObjectMethodV = [](JNIEnv*, jobject, jmethodID, va_list) { return &gameLoader; };
    table.DeleteLocalRef = [](JNIEnv*, jobject) {};
    table.DefineClass = [](JNIEnv*, const char*, jobject loader, const jbyte*, jsize) {
        ExpectTrue(loader == &gameLoader, "Backtrack prefers the game loader over the thread context loader");
        return &helper;
    };
    table.GetStaticMethodID = [](JNIEnv*, jclass, const char* name, const char* signature) {
        ExpectTrue(std::string(name) == "poll" &&
                   std::string(signature) == "(Ljava/lang/Object;Ljava/lang/Object;IDDDIIDDZZ)[D",
                   "Backtrack binds the typed poll entry point");
        return reinterpret_cast<jmethodID>(&helper);
    };
    table.NewGlobalRef = [](JNIEnv*, jobject obj) { ++globals; return obj; };
    table.DeleteGlobalRef = [](JNIEnv*, jobject) { --globals; };
    table.CallStaticObjectMethodV = [](JNIEnv*, jclass, jmethodID, va_list args) -> jobject {
        jobject p = va_arg(args, jobject);
        jobject t = va_arg(args, jobject);
        if (!p) { ++stops; return nullptr; }
        lastPolledTarget = t;
        ++polls;
        exception = failPoll;
        return &marker;
    };
    table.GetDoubleArrayRegion = [](JNIEnv*, jdoubleArray, jsize, jsize, jdouble* xyz) {
        xyz[0] = 3.25; xyz[1] = 64; xyz[2] = 1;
    };
    JNIEnv env = { &table };
    lg::BridgeContext ctx;
    lg::BacktrackModule module;
    lc::SharedConfig cfg;
    ExpectTrue(lg::BacktrackModule::kEngagementWindowMs == 1000,
               "Backtrack keeps the one-second combat retention window");
    cfg.backtrackEnabled = cfg.backtrackWeaponOnly = true;
    cfg.backtrackReleaseOnHit = true;
    view.crosshair.entityHit = view.crosshair.entityIdValid = true;
    view.crosshair.entityId = 7;
    bool blocked = false;
    auto tick = [&]() {
        module.tick(&env, ctx, view, cfg, &helper, &player, reinterpret_cast<jfieldID>(&player), blocked);
    };
    tick();
    view.raw[static_cast<int>(lg::RawKey::LeftMouse)] = true;
    tick();
    ExpectTrue(polls == 0, "Backtrack requires left click and a weapon when enabled");
    view.hotbar[0].empty = false;
    view.hotbar[0].sword = true;
    view.hurtKnown = false;
    view.hurtTime = 3;
    tick();
    lg::BacktrackMarker box;
    ExpectTrue(polls == 1 && stops == 0 && module.marker(box) && box.x == 3.25,
               "Backtrack publishes the marker regardless of local hurt time");
    // Releasing LMB between clicks or losing crosshair briefly keeps tracking the acquired target.
    view.raw[static_cast<int>(lg::RawKey::LeftMouse)] = false;
    view.crosshair.entityHit = false;
    tick();
    ExpectTrue(polls == 2 && stops == 0 && module.marker(box),
               "Backtrack retains combat target across click release and crosshair slip");
    // A new Java Entity reusing the same entityId replaces the tracked GlobalRef.
    view.raw[static_cast<int>(lg::RawKey::LeftMouse)] = true;
    view.crosshair.entityHit = true;
    view.crosshairTarget = &respawnTarget;
    tick();
    ExpectTrue(polls == 3 && lastPolledTarget == &respawnTarget,
               "Backtrack replaces tracked target when a distinct object reuses the same entityId");
    view.crosshairTarget = nullptr;
    view.flags.screenOpen = true;
    tick();
    tick();
    ExpectTrue(stops == 1 && !module.marker(box), "Menu cancels once and clears marker");
    view.flags.screenOpen = false;
    tick();
    ExpectTrue(polls == 4 && stops == 1, "Backtrack resumes after menu closes");
    view.selectedSlot_ = 1;
    tick();
    ExpectTrue(stops == 2 && polls == 4, "Weapon-only slot change releases");
    view.selectedSlot_ = 0;
    tick();
    ExpectTrue(polls == 5 && stops == 2, "Backtrack re-arms when the weapon returns");
    blocked = true;
    tick();
    ExpectTrue(stops == 3 && !module.marker(box), "Freecam blocks Backtrack");
    blocked = false;
    tick();
    cfg.backtrackEnabled = false;
    tick();
    ExpectTrue(!module.active() && stops == 4, "Disabling flushes the active target");
    cfg.backtrackEnabled = true;
    failPoll = true;
    tick();
    tick();
    ExpectTrue(!exception && polls == 7 && stops == 5 && !module.marker(box),
               "Failed JNI call clears the exception, cancels and backs off");
    module.shutdown(&env, ctx);
    ExpectTrue(!globals && !module.active(), "Shutdown releases the cached helper");
    ExpectTrue(!view.selectCalls && !view.selectFieldCalls && !view.setCalls &&
               !view.rightClickCalls && !view.motionWrites && !view.hurtWrites,
               "Backtrack never mutates inventory, input or player state");
}

static void TestReach() {
    reach::ReachSettings advanced;
    advanced.enabled = true;
    advanced.chance = 100;
    advanced.chanceMode = 1;

    // Activation, attack disarm, reset, and disabled reset.
    {
        lg::BridgeContext ctx;
        lc::SharedConfig cfg;
        FakeView view;
        lg::ReachModule module;

        cfg.reachEnabled = true;
        cfg.reachChance = 100;
        cfg.reachChanceMode = 1;
        cfg.reachMin = 3.0f;
        view.crosshair.entityIdValid = true;
        view.crosshair.entityId = 42;

        module.tick(ctx, view, cfg, 4.0f);
        ExpectTrue(module.engine().ShouldExtendReach(advanced),
                   "Reach activates on valid crosshair entity target");

        module.onAttack();
        ExpectFalse(module.engine().ShouldExtendReach(advanced),
                    "Reach onAttack disarms advanced targeting");

        module.reset();
        module.tick(ctx, view, cfg, 4.0f);
        ExpectTrue(module.engine().ShouldExtendReach(advanced),
                   "Reach reset clears cooldown and target lock");

        cfg.reachEnabled = false;
        module.tick(ctx, view, cfg, 4.0f);
        ExpectFalse(module.engine().ShouldExtendReach(advanced),
                    "Reach disabled resets engine");
    }

    // Context flags block OnTick entirely.
    auto expectBlocked = [&advanced](int kind, const char* message) {
        lg::BridgeContext ctx;
        lc::SharedConfig cfg;
        FakeView view;
        lg::ReachModule module;

        cfg.reachEnabled = true;
        cfg.reachChance = 100;
        cfg.reachChanceMode = 1;
        view.crosshair.entityIdValid = true;
        view.crosshair.entityId = 42;
        if (kind == 0) view.flags.mapped = false;
        if (kind == 1) view.flags.inWorld = false;
        if (kind == 2) view.flags.screenOpen = true;
        if (kind == 3) view.flags.worldTransitionActive = true;

        module.tick(ctx, view, cfg, 4.0f);
        ExpectFalse(module.engine().ShouldExtendReach(advanced), message);
    };
    expectBlocked(0, "Reach respects unmapped game state");
    expectBlocked(1, "Reach respects absence from world");
    expectBlocked(2, "Reach respects open screen");
    expectBlocked(3, "Reach respects world transition");

    // Crosshair target validation and advanced chance 0.
    {
        lg::BridgeContext ctx;
        lc::SharedConfig cfg;
        FakeView view;
        lg::ReachModule module;

        cfg.reachEnabled = true;
        cfg.reachChance = 100;
        cfg.reachChanceMode = 1;
        view.crosshair.entityIdValid = false;
        view.crosshair.entityId = 42;
        module.tick(ctx, view, cfg, 4.0f);
        ExpectFalse(module.engine().ShouldExtendReach(advanced),
                    "Reach ignores invalid crosshair target");
    }
    {
        lg::BridgeContext ctx;
        lc::SharedConfig cfg;
        FakeView view;
        lg::ReachModule module;

        cfg.reachEnabled = true;
        cfg.reachChance = 100;
        cfg.reachChanceMode = 1;
        view.crosshair.entityIdValid = true;
        view.crosshair.entityId = 0;
        module.tick(ctx, view, cfg, 4.0f);
        ExpectFalse(module.engine().ShouldExtendReach(advanced),
                    "Reach ignores zero entity target id");
    }
    {
        lg::BridgeContext ctx;
        lc::SharedConfig cfg;
        FakeView view;
        lg::ReachModule module;

        cfg.reachEnabled = true;
        cfg.reachChance = 0;
        cfg.reachChanceMode = 1;
        view.crosshair.entityIdValid = true;
        view.crosshair.entityId = 42;
        module.tick(ctx, view, cfg, 4.0f);
        ExpectFalse(module.engine().ShouldExtendReach(advanced),
                    "Reach advanced chance 0 never activates");
    }

    // Sprint and water gating.
    {
        lg::BridgeContext ctx;
        lc::SharedConfig cfg;
        FakeView view;
        lg::ReachModule module;

        cfg.reachEnabled = true;
        cfg.reachChance = 100;
        cfg.reachChanceMode = 1;
        cfg.reachOnlyWhileSprinting = true;
        view.crosshair.entityIdValid = true;
        view.crosshair.entityId = 42;
        view.sprinting = false;
        module.tick(ctx, view, cfg, 4.0f);
        ExpectFalse(module.engine().ShouldExtendReach(advanced),
                    "Reach onlyWhileSprinting blocks while not sprinting");
    }
    {
        lg::BridgeContext ctx;
        lc::SharedConfig cfg;
        FakeView view;
        lg::ReachModule module;

        cfg.reachEnabled = true;
        cfg.reachChance = 100;
        cfg.reachChanceMode = 1;
        cfg.reachOnlyWhileSprinting = true;
        view.crosshair.entityIdValid = true;
        view.crosshair.entityId = 42;
        view.sprinting = true;
        module.tick(ctx, view, cfg, 4.0f);
        ExpectTrue(module.engine().ShouldExtendReach(advanced),
                   "Reach onlyWhileSprinting allows while sprinting");
    }
    {
        lg::BridgeContext ctx;
        lc::SharedConfig cfg;
        FakeView view;
        lg::ReachModule module;

        cfg.reachEnabled = true;
        cfg.reachChance = 100;
        cfg.reachChanceMode = 1;
        cfg.reachDisableInWater = true;
        view.crosshair.entityIdValid = true;
        view.crosshair.entityId = 42;
        view.inWater = true;
        module.tick(ctx, view, cfg, 4.0f);
        ExpectFalse(module.engine().ShouldExtendReach(advanced),
                    "Reach disableInWater blocks in water");
    }
    {
        lg::BridgeContext ctx;
        lc::SharedConfig cfg;
        FakeView view;
        lg::ReachModule module;

        cfg.reachEnabled = true;
        cfg.reachChance = 100;
        cfg.reachChanceMode = 1;
        cfg.reachDisableInWater = true;
        view.crosshair.entityIdValid = true;
        view.crosshair.entityId = 42;
        view.inWater = false;
        module.tick(ctx, view, cfg, 4.0f);
        ExpectTrue(module.engine().ShouldExtendReach(advanced),
                   "Reach disableInWater allows out of water");
    }

    // Settings mapping and ReachEngine normal-mode distance behavior.
    {
        lg::BridgeContext ctx;
        lc::SharedConfig cfg;
        FakeView view;
        lg::ReachModule module;

        cfg.reachEnabled = true;
        cfg.reachMin = 3.5f;
        cfg.reachChance = 0;
        cfg.reachChanceMode = 0;
        cfg.reachOnlyWhileSprinting = true;
        cfg.reachDisableInWater = true;
        cfg.reachVerticalCheck = true;

        reach::ReachSettings settings = module.settings(cfg, 4.0f);
        ExpectTrue(settings.enabled, "Reach settings copy enabled");
        ExpectNear(settings.minRange, 3.5, "Reach settings copy min range");
        ExpectNear(settings.maxRange, 4.0, "Reach settings copy max range");
        ExpectTrue(settings.chance == 0, "Reach settings copy chance");
        ExpectTrue(settings.chanceMode == 0, "Reach settings copy chance mode");
        ExpectTrue(settings.onlyWhileSprinting, "Reach settings copy sprint gate");
        ExpectTrue(settings.disableInWater, "Reach settings copy water gate");
        ExpectTrue(settings.verticalCheck, "Reach settings copy vertical check");
        ExpectNear(module.engine().GetReachDistance(settings, true), 3.0,
                   "Reach normal chance 0 returns vanilla distance");

        cfg.reachChance = 100;
        reach::ReachSettings fixed = module.settings(cfg, 3.5f);
        ExpectNear(module.engine().GetReachDistance(fixed, true), 3.5,
                   "Reach normal chance 100 returns configured distance");
        ExpectNear(module.engine().GetReachDistance(fixed, false), 3.0,
                   "Reach disallowed returns vanilla distance");

        reach::ReachSettings ranged = module.settings(cfg, 4.5f);
        double distance = module.engine().GetReachDistance(ranged, true);
        ExpectTrue(distance >= 3.5 && distance <= 4.5,
                   "Reach normal distance stays within configured range");
        ExpectTrue(module.engine().ShouldExtendReach(ranged),
                   "Reach normal chance 100 extends reach");
    }

    // ReachEngine target lock / attack / cooldown public behavior.
    {
        reach::ReachEngine engine;
        engine.OnTick(true, 100, 5);
        ExpectTrue(engine.ShouldExtendReach(advanced),
                   "Reach engine locks an accepted target");
        engine.OnAttack();
        ExpectFalse(engine.ShouldExtendReach(advanced),
                    "Reach engine attack edge disarms advanced reach");
        engine.OnTick(true, 100, 5);
        ExpectFalse(engine.ShouldExtendReach(advanced),
                    "Reach engine cooldown keeps disarmed after attack");
        engine.Reset();
        engine.OnTick(true, 100, 5);
        ExpectTrue(engine.ShouldExtendReach(advanced),
                   "Reach engine reset clears cooldown for same target");
    }
}

struct RodTest {
    lg::BridgeContext ctx;
    lc::SharedConfig cfg;
    FakeView view;
    lg::AutoRodModule module;

    RodTest() {
        cfg.autoRodEnabled = true;
        view.hotbar[4] = RodStack();
        view.crosshair.valid = true;
    }
    void tick(int time) {
        view.tick = time;
        module.observeWorld(ctx, view);
        module.tick(ctx, view, cfg);
    }
    void press(bool hold = false) {
        module.enqueue(lg::AutoRodRequest(true, 0, true, 4, hold));
        tick(10);
    }
};

static void TestAutoRod() {
    for (int changed = 0; changed < 2; ++changed) {
        RodTest r;
        r.press();
        r.tick(12);
        r.view.flags = lg::RuntimeFlags();
        if (changed) ++r.view.worldIdentity;
        r.module.reset(r.ctx, r.view);
        ExpectTrue(!r.module.busy() && r.view.selectedSlot() == (changed ? 4 : 0),
                   "disconnect without telemetry restores only in the original world");
    }
    {
        RodTest r;
        r.press(true);
        r.view.worldIdentityKnown = false;
        r.tick(12);
        ExpectTrue(r.module.busy() && !r.view.rightClickCalls, "unknown world pauses a cast");
        r.view.worldIdentityKnown = true;
        r.tick(13);
        r.view.tickKnown = false;
        r.tick(14);
        r.view.tickKnown = true;
        r.tick(15);
        ExpectTrue(r.module.holdActive() && r.view.selectedSlot() == 4 && r.view.rightClickCalls == 1,
                   "transient world and tick failures preserve a hold");
        r.module.requestRelease();
        r.tick(16);
        r.tick(17);
        ExpectTrue(!r.module.busy() && r.view.selectedSlot() == 0, "delayed hold releases normally");
    }
    {
        RodTest r;
        r.cfg.autoRodAdaptiveExtension = true;
        r.view.cancelDuringFlightRead = &r.module;
        r.press();
        r.tick(12);
        r.tick(13);
        r.tick(14);
        ExpectTrue(!r.module.busy() && !r.view.rightClickCalls && r.view.selectedSlot() == 0,
                   "cancellation during the flight scan suppresses use");
    }
    {
        RodTest r;
        r.cfg.autoRodSkipOnEntity = true;
        r.view.crosshairKnown = false;
        r.press();
        ExpectTrue(!r.module.busy() && !r.view.selectFieldCalls &&
                   r.ctx.moduleStatusJson().find("Missing crosshair mapping") != std::string::npos,
                   "unavailable entity guard reports why the press was dropped");
        r.view.crosshairKnown = true;
        r.press();
        r.view.crosshairKnown = false;
        r.tick(12);
        r.tick(13);
        ExpectTrue(!r.view.rightClickCalls && r.view.selectedSlot() == 0 &&
                   r.ctx.moduleStatusJson().find("Missing crosshair mapping") != std::string::npos,
                   "lost crosshair mapping before use aborts and reports");
    }
    for (int forced = 0; forced < 2; ++forced) {
        RodTest r;
        r.view.selectedSlot_ = 4;
        r.view.hotbar[5] = RodStack();
        r.view.hotbarSlotFail[6] = true;
        r.module.enqueue(lg::AutoRodRequest(true, forced ? 5 : 0, !forced));
        r.tick(10);
        r.tick(12);
        r.tick(16);
        ExpectTrue(r.view.selectedSlot() == 7, "retract skips rods and unreadable slots even without verification");
        r.tick(17);
        r.tick(18);
        ExpectTrue(!r.module.busy() && r.view.rightClickCalls == 1 && r.view.selectedSlot() == 4,
                   "one use and return after retraction");
    }
    {
        RodTest r;
        for (auto& stack : r.view.hotbar) stack = RodStack();
        r.press();
        r.tick(12);
        r.tick(16);
        r.tick(17);
        ExpectTrue(!r.module.busy() && !r.view.selectFieldCalls &&
                   r.ctx.moduleStatusJson().find("No non-rod slot") != std::string::npos,
                   "all rods release ownership without a pointless switch");
    }
    {
        RodTest r;
        r.cfg.autoRodCastDelayTicks = 5;
        r.cfg.autoRodAdaptiveExtension = r.cfg.autoRodSwitchToWeapon = true;
        r.view.flightTicks = 7;
        r.view.bestWeaponKnown = true;
        r.view.bestWeaponSlot = 6;
        r.press();
        r.tick(14);
        ExpectTrue(!r.view.rightClickCalls && !r.view.flightReads, "cast delay waits without scanning");
        r.tick(15);
        r.tick(15);
        r.tick(21);
        ExpectTrue(r.view.flightReads == 1 && r.view.rightClickCalls == 1 &&
                   r.view.selectedSlot() == 4, "one adaptive sample and click per cast");
        r.tick(22);
        ExpectTrue(r.view.selectedSlot() == 6 && r.module.busy(), "return to weapon and settle");
        r.tick(23);
        ExpectFalse(r.module.busy(), "weapon return settles");
    }
    for (int phase = 0; phase < 3; ++phase) {
        RodTest r;
        r.press();
        if (phase != 0) r.tick(12);
        r.view.selectedSlot_ = 7;
        if (phase == 2) r.module.reset(r.ctx, r.view);
        r.tick(13);
        r.tick(100);
        ExpectTrue(r.view.selectFieldCalls == 1 && r.view.selectedSlot() == 7 &&
                   r.view.rightClickCalls == (phase != 0) && !r.module.busy(),
                   "manual slot survives before use, after use and teardown");
    }
    {
        RodTest r;
        r.cfg.autoRodSkipOnEntity = true;
        r.view.crosshair.entityHit = true;
        r.press();
        ExpectTrue(!r.view.selectFieldCalls && !r.module.busy(), "entity guard before selection");
        r.view.crosshair.entityHit = false;
        r.press();
        r.view.crosshair.entityHit = true;
        r.tick(12);
        r.tick(13);
        ExpectTrue(!r.view.rightClickCalls && r.view.selectedSlot() == 0,
                   "entity entered crosshair before click");
    }
    {
        RodTest r;
        r.cfg.autoRodProjectileMode = 2;
        r.view.hotbar[1] = Stack();
        r.view.hotbar[1].itemKey = "item.minecraft.egg";
        r.view.hotbar[2] = Stack();
        r.view.hotbar[2].itemKey = "item.snowball";
        r.press(true);
        r.tick(12);
        ExpectTrue(r.view.selectedSlot() == 1 && r.view.rightClickCalls == 1 &&
                   !r.module.holdActive(), "prefer first throwable and ignore hold");
        r.tick(13);
        ExpectTrue(r.view.selectedSlot() == 0, "return one tick after throwing");
        lg::RodSelection selection;
        r.view.hotbar[1].itemKey = "item.minecraft.chicken_spawn_egg";
        selection.scan(r.view);
        ExpectTrue(selection.choose(0, lg::AutoRodRequest(true), 1) == 4 &&
                   selection.choose(0, lg::AutoRodRequest(true), 2) == 2 &&
                   selection.choose(0, lg::AutoRodRequest(true, 3), 2) == -1,
                   "priority, exact egg identification and forced verification");
        selection.rods[4] = false;
        ExpectTrue(selection.choose(0, lg::AutoRodRequest(true), 1) == 2 &&
                   selection.choose(0, lg::AutoRodRequest(true), 0) == -1,
                   "throwable fallback is opt-in");
    }
    {
        RodTest r;
        r.view.selectedSlot_ = 4;
        r.press();
        r.tick(12);
        r.tick(16);
        r.tick(16);
        ExpectTrue(r.view.selectedSlot() == 5 && r.view.selectFieldCalls == 1,
                   "already-held rod retracts with one temporary slot change");
        r.tick(17);
        r.tick(18);
        ExpectTrue(r.view.selectedSlot() == 4 && r.view.rightClickCalls == 1 &&
                   !r.module.busy(), "return to held rod without a second use");
    }
    for (int failure = 0; failure < 4; ++failure) {
        RodTest r;
        r.cfg.autoRodSwitchToWeapon = true;
        r.view.bestWeaponKnown = true;
        r.view.bestWeaponSlot = 5;
        r.press(true);
        if (failure == 0) r.view.hotbar[4] = Stack();
        if (failure == 1) r.view.rightClickResult = false;
        if (failure == 2) r.view.flags.screenOpen = true;
        if (failure == 3) r.view.hotbarSlotFail[4] = true;
        r.tick(12);
        r.tick(13);
        r.tick(14);
        ExpectTrue(r.view.selectedSlot() == 0 && !r.module.busy() &&
                   r.view.rightClickCalls == (failure == 1),
                   "changed or unreadable item, input failure or GUI restore without weapon or retry");
    }
    {
        RodTest r;
        r.press(true);
        r.tick(12);
        r.cfg.autoRodEnabled = false;
        r.tick(13);
        r.tick(14);
        ExpectTrue(!r.module.busy() && r.view.selectedSlot() == 0,
                   "disable cancels a held cast without waiting for release");
    }
    {
        RodTest r;
        r.press(true);
        r.module.requestRelease();
        r.module.enqueue(lg::AutoRodRequest(true));
        r.tick(12);
        r.tick(13);
        r.tick(14);
        ExpectTrue(!r.module.busy() && r.view.rightClickCalls == 1 && r.view.selectedSlot() == 0,
                   "duplicate press cannot erase an early release");
    }
    {
        // Release on hit/miss retracts early while staying bounded by the
        // configured extension delay (never stretching a short cast to 40 ticks).
        RodTest r;
        r.cfg.autoRodReleaseOnHitMiss = true;
        r.view.bobberKnown = true;
        r.view.bobber = {false, false, false};
        r.press();
        r.tick(12); // use
        r.tick(13); // not spawned yet, extension=4 -> stays out
        r.tick(15); // tick 3 of 4, still not spawned -> must NOT treat as miss
        ExpectTrue(r.module.busy() && r.view.selectedSlot() == 4,
                   "unspawned bobber does not trigger early miss release");
        r.view.bobber = {true, false, false};
        r.tick(15);
        r.view.bobber = {true, true, false};
        r.tick(15); // hooked at tick 3 (before fixed 4-tick delay) -> retract early
        ExpectTrue(r.view.selectedSlot() == 0 && r.module.busy(),
                   "hooked bobber retracts early before extension delay");
        r.tick(16);
        ExpectFalse(r.module.busy(), "hooked retract settles");
    }
    {
        // Release on hit/miss with extension=1 retracts at tick 1 even if the
        // server never populates hookedIn/onGround (high-frequency spam safety).
        RodTest spam;
        spam.cfg.autoRodReleaseOnHitMiss = true;
        spam.view.bobberKnown = true;
        spam.view.bobber = {true, false, false};
        spam.module.enqueue(lg::AutoRodRequest(true, 0, true, 1, false));
        spam.tick(10);
        spam.tick(12); // use
        spam.tick(13); // 1 tick elapsed, bobber still flying -> must retract on delay
        ExpectTrue(spam.view.selectedSlot() == 0 && spam.module.busy(),
                   "extension=1 caps release-on-hit-miss instead of waiting 40 ticks");
        spam.tick(14);
        ExpectFalse(spam.module.busy(), "capped spam cast settles");
    }
    {
        // Re-press while a non-hold cast is out retracts immediately (Slinky stage-3 cancel).
        RodTest rp;
        rp.view.bobberKnown = true;
        rp.view.bobber = {true, false, false};
        rp.module.enqueue(lg::AutoRodRequest(true, 0, true, 10, false));
        rp.tick(10);
        rp.tick(12); // use
        rp.tick(13);
        ExpectTrue(rp.view.selectedSlot() == 4 && rp.module.busy(),
                   "rod stays out before re-press");
        rp.module.enqueue(lg::AutoRodRequest(true, 0, true, 10, false));
        rp.tick(14); // re-press triggers immediate retract
        ExpectTrue(rp.view.selectedSlot() == 0 && rp.module.busy(),
                   "re-press during active cast retracts immediately");
        rp.tick(15);
        ExpectFalse(rp.module.busy(), "re-press retract settles");
    }
    {
        // Ordinary key-up release() on a non-hold tap must NOT retract early
        // during Selected or Used (the host sends release on every key-up).
        RodTest tapSel;
        tapSel.press(false);
        tapSel.tick(10); // select
        tapSel.module.requestRelease(); // key-up during Phase::Selected
        tapSel.tick(12); // use
        tapSel.tick(15); // 3 ticks elapsed, extension=4 -> must stay out
        ExpectTrue(tapSel.module.busy() && tapSel.view.selectedSlot() == 4,
                   "key-up during Selected does not retract non-hold cast early");
        tapSel.tick(16); // tick 4 -> timed restore
        ExpectTrue(tapSel.view.selectedSlot() == 0,
                   "non-hold cast after Selected key-up restores on extension delay");
        tapSel.tick(17);
        ExpectFalse(tapSel.module.busy(), "Selected key-up cast settles");

        RodTest tapUsed;
        tapUsed.press(false);
        tapUsed.tick(10); // select
        tapUsed.tick(12); // use
        tapUsed.module.requestRelease(); // key-up during Phase::Used
        tapUsed.tick(13); // 1 tick elapsed, extension=4 -> must stay out
        tapUsed.tick(15); // 3 ticks elapsed, extension=4 -> must stay out
        ExpectTrue(tapUsed.module.busy() && tapUsed.view.selectedSlot() == 4,
                   "key-up during Used does not retract non-hold cast early");
        tapUsed.tick(16); // tick 4 -> timed restore
        ExpectTrue(tapUsed.view.selectedSlot() == 0,
                   "non-hold cast after Used key-up restores on extension delay");
        tapUsed.tick(17);
        ExpectFalse(tapUsed.module.busy(), "Used key-up cast settles");
    }
    {
        // Release on miss: landing or despawning after spawning retracts early.
        for (int kind = 0; kind < 2; ++kind) {
            RodTest r;
            r.cfg.autoRodReleaseOnHitMiss = true;
            r.view.bobberKnown = true;
            r.view.bobber = {true, false, false};
            r.press();
            r.tick(12); // use
            r.tick(13); // seen flying
            ExpectTrue(r.module.busy() && r.view.selectedSlot() == 4,
                       "flying bobber stays out before miss");
            r.view.bobber = (kind == 0)
                ? lg::GameView::RodBobberState{true, false, true}
                : lg::GameView::RodBobberState{false, false, false};
            r.tick(14);
            ExpectTrue(r.view.selectedSlot() == 0,
                       "landed or disappeared bobber triggers release on miss");
            r.tick(15);
            ExpectFalse(r.module.busy(), "miss release settles");
        }
    }
    {
        // Ceiling at 40 ticks when configured to 40, plus fail-open fallback.
        RodTest r;
        r.cfg.autoRodReleaseOnHitMiss = true;
        r.view.bobberKnown = true;
        r.view.bobber = {true, false, false};
        r.module.enqueue(lg::AutoRodRequest(true, 0, true, autorod::kMaxExtensionTicks, false));
        r.tick(10);
        r.tick(12);
        r.tick(51);
        ExpectTrue(r.module.busy() && r.view.selectedSlot() == 4, "still flying at tick 39");
        r.tick(52);
        ExpectTrue(r.view.selectedSlot() == 0, "ceiling retracts at 40 ticks");

        RodTest fb;
        fb.cfg.autoRodReleaseOnHitMiss = true;
        fb.view.bobberKnown = false;
        fb.press();
        fb.tick(12);
        fb.tick(15);
        ExpectTrue(fb.module.busy() && fb.view.selectedSlot() == 4, "fallback waits for extension");
        fb.tick(16);
        ExpectTrue(fb.view.selectedSlot() == 0, "unavailable bobber fails open to timed delay");
    }
    {
        // Hold mode and throwables ignore release on hit/miss.
        RodTest h;
        h.cfg.autoRodReleaseOnHitMiss = true;
        h.view.bobberKnown = true;
        h.view.bobber = {true, true, false};
        h.press(true);
        h.tick(12);
        h.tick(14);
        ExpectTrue(h.module.holdActive() && h.view.selectedSlot() == 4 && h.view.bobberReads == 0,
                   "hold mode ignores release on hit/miss");

        RodTest t;
        t.cfg.autoRodReleaseOnHitMiss = true;
        t.cfg.autoRodProjectileMode = 2;
        t.view.hotbar[1] = Stack();
        t.view.hotbar[1].itemKey = "item.minecraft.snowball";
        t.view.bobberKnown = true;
        t.press();
        t.tick(12);
        t.tick(13);
        ExpectTrue(t.view.selectedSlot() == 0 && t.view.bobberReads == 0,
                   "throwables ignore release on hit/miss");

        // Forced slot with slot verification disabled still honors release on hit/miss.
        RodTest u;
        u.cfg.autoRodReleaseOnHitMiss = true;
        u.cfg.autoRodSlotMode = 5; // slot 5 (1-based -> index 4)
        u.cfg.autoRodVerifyForcedSlot = false;
        u.view.bobberKnown = true;
        u.view.bobber = {true, false, false};
        u.press();
        u.tick(12); // use
        u.tick(13); // bobber seen flying
        u.view.bobber = {true, true, false};
        u.tick(14); // hooked -> retract immediately
        ExpectTrue(u.view.selectedSlot() == 0,
                   "unchecked forced slot honors release on hit/miss");
    }
    {
        RodTest r;
        r.ctx.ownership().acquire(lg::Resource::UseItem, lg::Owner::BlockIn);
        r.press();
        ExpectTrue(!r.view.selectFieldCalls && !r.module.hasPending(), "competing use owner vetoes swap");
        r.ctx.ownership().reset();
        r.view.selectFieldResult = false;
        r.press();
        ExpectTrue(!r.module.busy() && r.ctx.ownership().ownerOf(lg::Resource::UseItem) == lg::Owner::None,
                   "failed selection releases both leases");
        r.view.selectFieldResult = true;
        r.press();
        r.ctx.ownership().reset();
        r.ctx.ownership().acquire(lg::Resource::Hotbar, lg::Owner::AutoTool);
        r.tick(12);
        ExpectTrue(!r.view.rightClickCalls && r.view.selectedSlot() == 4 &&
                   r.ctx.ownership().holds(lg::Resource::Hotbar, lg::Owner::AutoTool),
                   "stale transaction cannot write or release another owner");
    }
    {
        RodTest r;
        r.press();
        ++r.view.worldIdentity;
        r.tick(12);
        ExpectTrue(!r.module.busy() && r.view.selectFieldCalls == 1 && !r.view.rightClickCalls,
                   "world change discards an in-flight cast without a stale restore");
    }

    // Full transaction pacing, rod target selection, ownership and settle tick.
    {
        lg::BridgeContext ctx;
        lc::SharedConfig cfg;
        FakeView view;
        lg::AutoRodModule module;

        cfg.autoRodEnabled = true;
        view.selectedSlot_ = 0;
        view.hotbar[1] = Stack();
        view.hotbar[4] = RodStack();
        view.hotbar[6] = RodStack();
        module.enqueue(lg::AutoRodRequest(true, 0, true, autorod::kUseToRestoreTicks, false));

        view.tick = 100;
        module.tick(ctx, view, cfg);
        ExpectTrue(view.selectedSlot() == 4, "AutoRod selects lowest hotbar slot with fishingRod");
        ExpectTrue(view.lastSelectField == 4, "AutoRod selects target through slot field");
        ExpectTrue(module.busy(), "AutoRod is busy after selecting rod");
        ExpectTrue(module.ownsHotbarSlot(), "AutoRod owns hotbar slot while selected");
        ExpectTrue(ctx.ownership().holds(lg::Resource::Hotbar, lg::Owner::AutoRod),
                   "AutoRod acquires Hotbar ownership");
        ExpectTrue(view.rightClickCalls == 0, "AutoRod has not used rod on select tick");

        view.tick = 101;
        module.tick(ctx, view, cfg);
        ExpectTrue(view.rightClickCalls == 0, "AutoRod waits two player ticks before use");
        ExpectTrue(module.ownsHotbarSlot(), "AutoRod keeps slot owned while waiting to use");

        view.tick = 102;
        module.tick(ctx, view, cfg);
        ExpectTrue(view.rightClickCalls == 1, "AutoRod uses rod after select-to-use ticks");
        ExpectTrue(module.ownsHotbarSlot(), "AutoRod owns hotbar slot during use");
        ExpectTrue(module.busy(), "AutoRod stays busy during use phase");

        view.tick = 103;
        module.tick(ctx, view, cfg);
        view.tick = 105;
        module.tick(ctx, view, cfg);
        ExpectTrue(view.selectedSlot() == 4,
                   "AutoRod keeps rod selected until use-to-restore ticks");
        ExpectTrue(view.rightClickCalls == 1, "AutoRod does not right-click twice");

        view.tick = 106;
        module.tick(ctx, view, cfg);
        ExpectTrue(view.selectedSlot() == 0,
                   "AutoRod restores original slot after use-to-restore ticks");
        ExpectTrue(view.lastSelectField == 0, "AutoRod restore writes original slot field");
        ExpectFalse(module.ownsHotbarSlot(), "AutoRod stops owning slot while restoring");
        ExpectTrue(module.busy(), "AutoRod stays busy through restore settle tick");
        ExpectTrue(ctx.ownership().holds(lg::Resource::Hotbar, lg::Owner::AutoRod),
                   "AutoRod holds ownership through restore settle");

        view.tick = 107;
        module.tick(ctx, view, cfg);
        ExpectFalse(module.busy(), "AutoRod completes after restore settle tick");
        ExpectFalse(module.ownsHotbarSlot(), "AutoRod owns no slot after completion");
        ExpectFalse(ctx.ownership().holds(lg::Resource::Hotbar, lg::Owner::AutoRod),
                    "AutoRod releases Hotbar ownership on completion");
    }

    // Cancel suppresses use, restores slot and clears queued requests.
    {
        lg::BridgeContext ctx;
        lc::SharedConfig cfg;
        FakeView view;
        lg::AutoRodModule module;

        cfg.autoRodEnabled = true;
        view.selectedSlot_ = 0;
        view.hotbar[4] = RodStack();
        module.enqueue(lg::AutoRodRequest(true, 0, true, autorod::kUseToRestoreTicks, false));

        view.tick = 10;
        module.tick(ctx, view, cfg);
        ExpectTrue(view.selectedSlot() == 4 && module.ownsHotbarSlot(),
                   "AutoRod cancel setup selects rod");

        module.enqueue(lg::AutoRodRequest(true, 0, true, autorod::kUseToRestoreTicks, false));
        module.cancelRequests();
        view.tick = 12;
        module.tick(ctx, view, cfg);
        ExpectTrue(view.rightClickCalls == 0, "AutoRod cancel suppresses in-flight use");
        ExpectTrue(module.ownsHotbarSlot(), "AutoRod keeps slot ownership while aborting");
        ExpectTrue(view.selectedSlot() == 4, "AutoRod leaves rod selected until abort restore");

        view.tick = 13;
        module.tick(ctx, view, cfg);
        ExpectTrue(view.selectedSlot() == 0, "AutoRod cancel restores original slot");
        ExpectFalse(module.ownsHotbarSlot(), "AutoRod abort transitions to restoring");
        ExpectTrue(module.busy(), "AutoRod stays busy while abort settle runs");

        view.tick = 14;
        module.tick(ctx, view, cfg);
        ExpectFalse(module.busy(), "AutoRod cancel transaction finishes after settle");
        ExpectFalse(ctx.ownership().holds(lg::Resource::Hotbar, lg::Owner::AutoRod),
                    "AutoRod cancel releases Hotbar ownership");

        view.tick = 20;
        module.tick(ctx, view, cfg);
        ExpectFalse(module.busy(), "AutoRod cancel clears queued presses");
        ExpectTrue(view.selectedSlot() == 0, "AutoRod queued press does not replay after cancel");
    }

    // Hold-to-extend stays in use until release, then restores.
    {
        lg::BridgeContext ctx;
        lc::SharedConfig cfg;
        FakeView view;
        lg::AutoRodModule module;

        cfg.autoRodEnabled = true;
        view.selectedSlot_ = 0;
        view.hotbar[4] = RodStack();
        module.enqueue(lg::AutoRodRequest(true, 0, true, 4, true));

        view.tick = 20;
        module.tick(ctx, view, cfg);
        view.tick = 22;
        module.tick(ctx, view, cfg);
        ExpectTrue(view.rightClickCalls == 1, "AutoRod hold setup uses rod");
        ExpectTrue(module.holdActive(), "AutoRod hold-to-extend stays active before release");

        view.tick = 30;
        module.tick(ctx, view, cfg);
        ExpectTrue(view.selectedSlot() == 4,
                   "AutoRod hold-to-extend keeps rod selected until release");
        ExpectTrue(module.ownsHotbarSlot(), "AutoRod hold keeps hotbar owned");
        ExpectTrue(module.holdActive(), "AutoRod hold remains active without release");

        module.requestRelease();
        ExpectFalse(module.holdActive(), "AutoRod release request clears holdActive");
        view.tick = 31;
        module.tick(ctx, view, cfg);
        ExpectTrue(view.selectedSlot() == 0, "AutoRod hold release restores original slot");
        ExpectTrue(module.busy(), "AutoRod hold release enters restoring phase");

        view.tick = 32;
        module.tick(ctx, view, cfg);
        ExpectFalse(module.busy(), "AutoRod hold release settles to idle");
        ExpectFalse(ctx.ownership().holds(lg::Resource::Hotbar, lg::Owner::AutoRod),
                    "AutoRod hold release frees Hotbar ownership");
    }

    // Reset restores original slot, clears queue and frees ownership.
    {
        lg::BridgeContext ctx;
        lc::SharedConfig cfg;
        FakeView view;
        lg::AutoRodModule module;

        cfg.autoRodEnabled = true;
        view.selectedSlot_ = 0;
        view.hotbar[4] = RodStack();
        module.enqueue(lg::AutoRodRequest(true, 0, true, autorod::kUseToRestoreTicks, false));

        view.tick = 40;
        module.tick(ctx, view, cfg);
        ExpectTrue(view.selectedSlot() == 4 && module.busy(), "AutoRod reset setup selects rod");

        module.reset(ctx, view);
        ExpectTrue(view.selectedSlot() == 0, "AutoRod reset restores original slot");
        ExpectFalse(module.busy(), "AutoRod reset clears transaction");
        ExpectFalse(module.ownsHotbarSlot(), "AutoRod reset clears slot ownership");
        ExpectFalse(ctx.ownership().holds(lg::Resource::Hotbar, lg::Owner::AutoRod),
                    "AutoRod reset releases Hotbar ownership");

        view.tick = 50;
        module.tick(ctx, view, cfg);
        ExpectFalse(module.busy(), "AutoRod reset clears queued requests");
    }

    // Busy gate drops request instead of replaying it.
    {
        lg::BridgeContext ctx;
        lc::SharedConfig cfg;
        FakeView view;
        lg::AutoRodModule module;

        cfg.autoRodEnabled = true;
        view.selectedSlot_ = 0;
        view.hotbar[4] = RodStack();
        module.enqueue(lg::AutoRodRequest(true, 0, true, autorod::kUseToRestoreTicks, false));

        lg::AutoRodBusy busy;
        busy.blockIn = true;
        view.tick = 60;
        module.tick(ctx, view, cfg, busy);
        ExpectFalse(module.busy(), "AutoRod busy gate drops request");
        ExpectTrue(view.selectedSlot() == 0, "AutoRod busy gate performs no slot write");
        ExpectFalse(ctx.ownership().holds(lg::Resource::Hotbar, lg::Owner::AutoRod),
                    "AutoRod busy gate acquires no ownership");

        busy.blockIn = false;
        view.tick = 61;
        module.tick(ctx, view, cfg, busy);
        ExpectFalse(module.busy(), "AutoRod dropped request is not replayed later");
    }
}

struct PotTest {
    lg::BridgeContext ctx;
    lc::SharedConfig cfg;
    FakeView view;
    lg::ThrowPotModule module;

    PotTest() {
        cfg.throwpotEnabled = true;
        view.health = 3;
        view.selectedSlot_ = 7;
        give(1, 4);
        give(3, 8);
        give(5, 8);
    }
    void give(int slot, int hp, int count = 1) {
        view.hotbar[slot] = HealingPotStack();
        view.hotbar[slot].instantHealHp = hp;
        view.hotbar[slot].count = count;
    }
    void tick(int time, bool busy = false) {
        view.tick = time;
        module.tick(ctx, view, cfg, busy);
    }
    void press() {
        ExpectTrue(module.request(), "accept one Throwpot press");
        tick(10);
    }
    void splash(int slot, int gain) {
        if (--view.hotbar[slot].count == 0) view.hotbar[slot] = lg::ItemStackInfo();
        view.health += gain;
    }
};

static void TestDynamicThrowPot() {
    for (int changed = 0; changed < 2; ++changed) {
        PotTest p;
        p.press();
        p.view.flags = lg::RuntimeFlags();
        if (changed) ++p.view.worldIdentity;
        p.module.reset(p.ctx, p.view);
        ExpectTrue(!p.module.busy() && p.view.selectedSlot() == (changed ? 3 : 7),
                   "Throwpot teardown checks the live world without telemetry flags");
    }
    {
        PotTest p;
        p.press();
        ExpectTrue(p.view.selectedSlot() == 3 && !p.module.request(), "strongest fitting dose wins, no queued press");
        p.tick(12);
        p.tick(12);
        p.splash(3, 8);
        p.tick(13);
        ExpectTrue(p.view.selectedSlot() == 3 && p.view.rightClickCalls == 1, "no same-tick repeat");
        p.tick(14);
        ExpectTrue(p.view.selectedSlot() == 5 && p.view.selectFieldCalls == 2, "direct switch without restoring between splashes");
        p.tick(15);
        ExpectTrue(p.view.rightClickCalls == 1, "second potion waits two ticks");
        p.tick(16);
        p.splash(5, 8);
        p.tick(18);
        p.tick(20);
        ExpectTrue(p.view.rightClickCalls == 2 && p.view.health == 19 && p.view.selectedSlot() == 7 &&
                   p.view.selectFieldCalls == 3, "stop one HP short and restore the original slot once");
        ExpectTrue(p.ctx.ownership().holds(lg::Resource::UseItem, lg::Owner::ThrowPot),
                   "use lease survives through settle");
        p.tick(21);
        ExpectTrue(!p.module.busy() && p.ctx.ownership().ownerOf(lg::Resource::UseItem) == lg::Owner::None,
                   "both resources released after settle");
    }
    {
        PotTest p;
        p.cfg.throwpotMode = throwpot::TopOff;
        p.view.health = 11;
        p.press();
        p.tick(12);
        p.splash(3, 8);
        p.tick(14);
        ExpectTrue(p.view.selectedSlot() == 1, "Top off picks the smaller final dose for one HP");
        p.tick(16);
        p.splash(1, 1);
        p.tick(18);
        p.tick(20);
        p.tick(21);
        ExpectTrue(p.view.rightClickCalls == 2 && !p.module.busy() && p.view.selectedSlot() == 7,
                   "Top off stops at full health");
    }
    {
        PotTest p;
        p.press();
        p.tick(12);
        p.give(3, 4);
        p.tick(14);
        p.splash(3, 4);
        p.tick(16);
        p.tick(18);
        ExpectTrue(p.view.rightClickCalls == 1 && !p.module.busy(),
                   "replacement stack invalidates a later apparent confirmation");
    }
    {
        PotTest p;
        p.view.maxHealth = 32;
        p.view.health = 19;
        p.press();
        p.tick(12);
        p.splash(3, 7);
        p.tick(14);
        ExpectTrue(p.view.selectedSlot() == 1, "live partial heal leaves room for Healing I");
        p.tick(16);
        p.splash(1, 4);
        p.tick(20);
        ExpectTrue(p.view.rightClickCalls == 2 && p.view.selectedSlot() == 7, "use real max HP");
    }
    {
        PotTest p;
        p.give(3, 8, 3);
        p.cfg.throwpotIntervalTicks = 7;
        p.cfg.throwpotMaxThrows = 2;
        p.cfg.throwpotMode = throwpot::TopOff;
        p.press();
        p.tick(12);
        p.splash(3, 8);
        p.tick(17);
        p.tick(18);
        ExpectTrue(p.view.rightClickCalls == 1 && p.view.selectFieldCalls == 1,
                   "stacked potions need no repeated write and respect interval");
        p.tick(19);
        p.splash(3, 8);
        p.tick(23);
        p.tick(24);
        ExpectTrue(!p.module.busy() && p.view.selectedSlot() == 7 && p.view.rightClickCalls == 2,
                   "per-press cap prevents third top off");
    }
    for (int mode = throwpot::Single; mode <= throwpot::TopOff; ++mode) {
        {
            PotTest p;
            p.cfg.throwpotMode = mode;
            p.cfg.throwpotRequireLookDown = false;
            p.view.player.pitch = 0.0f;
            p.view.player.rotationValid = false;
            p.press();
            ExpectTrue(p.module.busy() && p.view.selectedSlot() == (mode == throwpot::Single ? 1 : 3),
                       "toggle off allows forward aim and missing look in every mode");
            p.tick(12);
            ExpectTrue(p.view.rightClickCalls == 1, "toggle off throws without downward pitch");
        }
        {
            PotTest p;
            p.cfg.throwpotMode = mode;
            p.cfg.throwpotRequireLookDown = true;
            p.view.player.pitch = 60.0f;
            p.press();
            ExpectTrue(!p.module.busy() && !p.view.selectFieldCalls,
                       "toggle on rejects shallow pitch in every mode");
            p.view.player.pitch = 91.0f;
            p.press();
            ExpectTrue(!p.module.busy() && !p.view.selectFieldCalls,
                       "toggle on rejects pitch above 90 in every mode");
            p.view.player.pitch = 80.0f;
            p.press();
            ExpectTrue(p.module.busy(), "toggle on allows steep downward pitch in every mode");
            p.view.player.pitch = 0.0f;
            p.tick(12);
            p.tick(16);
            p.tick(17);
            ExpectTrue(!p.module.busy() && p.view.rightClickCalls == 0 && p.view.selectedSlot() == 7,
                       "toggle on aborts before throwing if player looks up in every mode");
        }
    }
    for (int reason = 0; reason < 7; ++reason) {
        PotTest p;
        if (reason == 0) p.view.health = 16.25f;
        if (reason == 1) { p.cfg.throwpotRequireLookDown = true; p.view.player.pitch = 60; }
        if (reason == 2) p.view.healthKnown = false;
        if (reason == 3) p.view.maxHealth = 0;
        if (reason == 4) p.view.worldIdentityKnown = false;
        if (reason == 5) p.view.health = 0;
        if (reason == 6) {
            p.give(1, 0);
            p.give(3, 0);
            p.give(5, 0);
        }
        p.press();
        ExpectTrue(!p.module.busy() && !p.view.selectFieldCalls, "no deficit, aim, mapping or known dose skips swap");
    }
    for (int reason = 0; reason < 10; ++reason) {
        PotTest p;
        if (reason == 2) p.cfg.throwpotRequireLookDown = true;
        p.press();
        p.tick(12);
        if (reason != 0) p.splash(3, reason == 1 ? 0 : 8);
        else p.view.health += 8;
        if (reason == 2) p.view.player.pitch = 0;
        if (reason == 3) p.view.flags.focused = false;
        if (reason == 4) p.view.flags.screenOpen = true;
        if (reason == 5) p.module.cancel();
        if (reason == 6) p.cfg.throwpotEnabled = false;
        if (reason == 7) p.view.healthKnown = false;
        if (reason == 8) p.view.hotbarSlotFail[3] = true;
        p.tick(14, reason == 9);
        p.tick(16);
        p.tick(20);
        p.tick(21);
        p.tick(40);
        ExpectTrue(!p.module.busy() && p.view.rightClickCalls == 1 && p.view.selectedSlot() == 7,
                   "no blind second throw after unconfirmed consumption, missing heal or cancellation");
    }
    {
        PotTest p;
        p.press();
        p.tick(12);
        p.splash(3, 0);
        p.tick(14);
        p.tick(16);
        p.view.health += 8;
        p.tick(17);
        p.tick(19);
        ExpectTrue(p.view.rightClickCalls == 2, "delayed heal confirms within the wait window");
    }
    for (int reason = 0; reason < 5; ++reason) {
        PotTest p;
        if (reason == 4) p.cfg.throwpotRequireLookDown = true;
        p.press();
        if (reason == 0) p.view.hotbar[3] = Stack();
        if (reason == 1) p.view.health = 15;
        if (reason == 2) p.view.rightClickResult = false;
        if (reason == 3) p.view.hotbarSlotFail[3] = true;
        if (reason == 4) p.view.player.rotationValid = false;
        p.tick(12);
        p.tick(30);
        ExpectTrue(!p.module.busy() && p.view.rightClickCalls == (reason == 2) && p.view.selectedSlot() == 7,
                   "recheck stack, dose and aim at use, never retry failed input");
    }
    for (int phase = 0; phase < 4; ++phase) {
        PotTest p;
        p.press();
        if (phase > 0) p.tick(12);
        if (phase == 2) ++p.view.worldIdentity;
        p.view.selectedSlot_ = phase == 2 ? 3 : 6;
        if (phase == 3) p.module.reset(p.ctx, p.view);
        p.tick(14);
        p.tick(25);
        p.tick(26);
        ExpectTrue(p.view.selectFieldCalls == 1 && p.view.rightClickCalls == (phase != 0) &&
                   !p.module.busy(), "manual slot, reset and replacement world never get stale writes");
    }
    {
        PotTest p;
        p.ctx.ownership().acquire(lg::Resource::UseItem, lg::Owner::BlockIn);
        p.press();
        ExpectTrue(!p.module.busy() && !p.view.selectFieldCalls, "use owner prevents initial swap");
        p.ctx.ownership().reset();
        p.view.selectFieldResult = false;
        p.press();
        ExpectTrue(!p.module.busy() && p.ctx.ownership().ownerOf(lg::Resource::Hotbar) == lg::Owner::None,
                   "failed selection releases leases");
        p.view.selectFieldResult = true;
        p.press();
        p.ctx.ownership().reset();
        p.ctx.ownership().acquire(lg::Resource::Hotbar, lg::Owner::AutoTool);
        p.tick(12);
        ExpectTrue(!p.view.rightClickCalls && p.ctx.ownership().holds(lg::Resource::Hotbar, lg::Owner::AutoTool),
                   "stale leases cannot write or release a new owner");
    }
}

static void TestThrowPot() {
    // Request enqueue, target selection, use, restore and Hotbar ownership.
    {
        lg::BridgeContext ctx;
        lc::SharedConfig cfg;
        FakeView view;
        lg::ThrowPotModule module;

        cfg.throwpotEnabled = true;
        cfg.throwpotMode = throwpot::Single;
        view.selectedSlot_ = 0;
        view.hotbar[2] = SplashPotStack();
        view.hotbar[5] = HealingPotStack();

        ExpectTrue(module.request(), "ThrowPot accepts first request");
        ExpectFalse(module.request(), "ThrowPot rejects duplicate pending request");
        ExpectTrue(module.requestPending(), "ThrowPot request is pending");
        ExpectTrue(module.busy(), "ThrowPot reports busy while request pending");

        view.tick = 10;
        module.tick(ctx, view, cfg);
        ExpectTrue(view.selectedSlot() == 5, "ThrowPot selects healing splash potion slot");
        ExpectTrue(ctx.ownership().holds(lg::Resource::Hotbar, lg::Owner::ThrowPot),
                   "ThrowPot acquires Hotbar ownership");
        ExpectTrue(module.ownsHotbarSlot(), "ThrowPot owns slot while selected");
        ExpectTrue(module.busy(), "ThrowPot is busy while selected");
        ExpectFalse(module.requestPending(), "ThrowPot consumes pending request");
        ExpectFalse(module.request(), "ThrowPot rejects request while transaction in flight");

        view.tick = 11;
        module.tick(ctx, view, cfg);
        ExpectTrue(view.rightClickCalls == 0, "ThrowPot waits select-to-use ticks");
        ExpectTrue(module.ownsHotbarSlot(), "ThrowPot owns slot while waiting to use");

        view.tick = 12;
        module.tick(ctx, view, cfg);
        ExpectTrue(view.rightClickCalls == 1, "ThrowPot uses potion after select-to-use ticks");
        ExpectTrue(module.ownsHotbarSlot(), "ThrowPot owns slot during use");

        view.tick = 15;
        module.tick(ctx, view, cfg);
        ExpectTrue(view.selectedSlot() == 5,
                   "ThrowPot keeps potion selected until use-to-restore ticks");

        view.tick = 16;
        module.tick(ctx, view, cfg);
        ExpectTrue(view.selectedSlot() == 0, "ThrowPot restores original slot");
        ExpectFalse(module.ownsHotbarSlot(), "ThrowPot stops owning slot while restoring");
        ExpectTrue(module.busy(), "ThrowPot stays busy through restore settle");
        ExpectTrue(ctx.ownership().holds(lg::Resource::Hotbar, lg::Owner::ThrowPot),
                   "ThrowPot holds ownership through restore settle");

        view.tick = 17;
        module.tick(ctx, view, cfg);
        ExpectFalse(module.busy(), "ThrowPot finishes after restore settle tick");
        ExpectFalse(module.ownsHotbarSlot(), "ThrowPot owns no slot after completion");
        ExpectFalse(ctx.ownership().holds(lg::Resource::Hotbar, lg::Owner::ThrowPot),
                    "ThrowPot releases Hotbar ownership on completion");
    }

    // Disabled cleanup restores original slot and releases ownership.
    {
        lg::BridgeContext ctx;
        lc::SharedConfig cfg;
        FakeView view;
        lg::ThrowPotModule module;

        cfg.throwpotEnabled = true;
        cfg.throwpotMode = throwpot::Single;
        view.selectedSlot_ = 0;
        view.hotbar[5] = HealingPotStack();
        module.request();
        view.tick = 10;
        module.tick(ctx, view, cfg);
        ExpectTrue(view.selectedSlot() == 5 && module.ownsHotbarSlot(),
                   "ThrowPot disabled cleanup setup selects potion");

        cfg.throwpotEnabled = false;
        view.tick = 11;
        module.tick(ctx, view, cfg);
        ExpectTrue(view.selectedSlot() == 0, "ThrowPot disabled cleanup restores original slot");
        ExpectFalse(module.busy(), "ThrowPot disabled cleanup clears transaction");
        ExpectFalse(module.ownsHotbarSlot(), "ThrowPot disabled cleanup clears slot ownership");
        ExpectFalse(ctx.ownership().holds(lg::Resource::Hotbar, lg::Owner::ThrowPot),
                    "ThrowPot disabled cleanup releases Hotbar ownership");
    }

    // Busy gate consumes pending request without replay.
    {
        lg::BridgeContext ctx;
        lc::SharedConfig cfg;
        FakeView view;
        lg::ThrowPotModule module;

        cfg.throwpotEnabled = true;
        cfg.throwpotMode = throwpot::Single;
        view.selectedSlot_ = 0;
        view.hotbar[5] = HealingPotStack();
        module.request();
        view.tick = 20;
        module.tick(ctx, view, cfg, true);
        ExpectFalse(module.busy(), "ThrowPot busy gate drops pending request");
        ExpectFalse(module.requestPending(), "ThrowPot busy gate clears request pending");
        ExpectTrue(view.selectedSlot() == 0, "ThrowPot busy gate performs no slot write");

        module.tick(ctx, view, cfg, false);
        ExpectFalse(module.busy(), "ThrowPot dropped request is not replayed");
    }
}

static void TestAutoHeal() {
    // Health threshold, pitch gating, transaction pacing and ownership.
    {
        lg::BridgeContext ctx;
        lc::SharedConfig cfg;
        FakeView view;
        lg::AutoHealModule module;

        cfg.autoHealEnabled = true;
        cfg.autoHealHealth = 17;
        cfg.autoHealDelayMs = 0;
        view.player.pitch = 0.0f;
        view.health = 17.0f;
        cfg.throwpotRequireLookDown = false;
        module.tick(ctx, view, cfg);
        ExpectFalse(module.busy(), "AutoHeal still requires looking down when Throwpot toggle is off");

        view.player.pitch = 80.0f;
        view.health = 18.0f;
        view.selectedSlot_ = 0;
        view.hotbar[2] = SplashPotStack();
        view.hotbar[6] = HealingPotStack();

        view.tick = 20;
        module.tick(ctx, view, cfg);
        ExpectFalse(module.busy(), "AutoHeal does not trigger above health threshold");
        ExpectTrue(view.selectedSlot() == 0, "AutoHeal above threshold leaves slot unchanged");

        view.health = 17.0f;
        module.tick(ctx, view, cfg);
        ExpectTrue(view.selectedSlot() == 6,
                   "AutoHeal triggers at health <= threshold and selects potion");
        ExpectTrue(ctx.ownership().holds(lg::Resource::Hotbar, lg::Owner::AutoHeal),
                   "AutoHeal acquires Hotbar ownership");
        ExpectTrue(module.busy(), "AutoHeal is busy after beginning transaction");
        ExpectTrue(module.ownsHotbarSlot(), "AutoHeal owns slot while selected");

        view.tick = 21;
        module.tick(ctx, view, cfg);
        ExpectTrue(view.rightClickCalls == 0, "AutoHeal waits select-to-use ticks");

        view.tick = 22;
        module.tick(ctx, view, cfg);
        ExpectTrue(view.rightClickCalls == 1, "AutoHeal uses potion after select-to-use ticks");
        ExpectTrue(module.ownsHotbarSlot(), "AutoHeal owns slot during use");

        view.tick = 25;
        module.tick(ctx, view, cfg);
        ExpectTrue(view.selectedSlot() == 6,
                   "AutoHeal keeps potion selected until use-to-restore ticks");

        view.tick = 26;
        module.tick(ctx, view, cfg);
        ExpectTrue(view.selectedSlot() == 0, "AutoHeal restores original slot");
        ExpectFalse(module.ownsHotbarSlot(), "AutoHeal stops owning slot while restoring");
        ExpectTrue(module.busy(), "AutoHeal stays busy through restore settle");

        view.tick = 27;
        module.tick(ctx, view, cfg);
        ExpectFalse(module.busy(), "AutoHeal finishes after restore settle tick");
        ExpectFalse(ctx.ownership().holds(lg::Resource::Hotbar, lg::Owner::AutoHeal),
                    "AutoHeal releases Hotbar ownership after heal");
    }

    // Foreign Hotbar ownership / busy gate block start; reset restores slot.
    {
        lg::BridgeContext ctx;
        lc::SharedConfig cfg;
        FakeView view;
        lg::AutoHealModule module;

        cfg.autoHealEnabled = true;
        cfg.autoHealHealth = 17;
        cfg.autoHealDelayMs = 0;
        view.player.pitch = 80.0f;
        view.health = 10.0f;
        view.selectedSlot_ = 0;
        view.hotbar[6] = HealingPotStack();
        view.tick = 30;

        ExpectTrue(ctx.ownership().acquire(lg::Resource::Hotbar, lg::Owner::AutoRod),
                   "test pre-acquires Hotbar for AutoHeal conflict");
        module.tick(ctx, view, cfg);
        ExpectFalse(module.busy(), "AutoHeal yields to another Hotbar owner");
        ExpectTrue(view.selectedSlot() == 0, "AutoHeal conflict leaves slot unchanged");
        ExpectTrue(ctx.ownership().holds(lg::Resource::Hotbar, lg::Owner::AutoRod),
                   "AutoHeal preserves foreign Hotbar ownership");
        ctx.ownership().release(lg::Resource::Hotbar, lg::Owner::AutoRod);

        module.tick(ctx, view, cfg, true);
        ExpectFalse(module.busy(), "AutoHeal busy gate blocks transaction start");

        module.tick(ctx, view, cfg, false);
        ExpectTrue(module.busy(), "AutoHeal starts once Hotbar is free and gate clears");
        ExpectTrue(ctx.ownership().holds(lg::Resource::Hotbar, lg::Owner::AutoHeal),
                   "AutoHeal acquires Hotbar ownership when starting");
        ExpectTrue(view.selectedSlot() == 6, "AutoHeal selects potion slot when starting");

        module.reset(ctx, view);
        ExpectTrue(view.selectedSlot() == 0, "AutoHeal reset restores original slot");
        ExpectFalse(module.busy(), "AutoHeal reset clears transaction");
        ExpectFalse(ctx.ownership().holds(lg::Resource::Hotbar, lg::Owner::AutoHeal),
                    "AutoHeal reset releases Hotbar ownership");
    }
}

int main() {
    TestAutoTool();
    TestVelocity();
    TestAntiDebuff();
    TestBacktrack();
    TestReach();
    TestAutoRod();
    TestThrowPot();
    TestDynamicThrowPot();
    TestAutoHeal();
    if (g_failures != 0) {
        std::cerr << "slice3_modules_tests: " << g_failures << " failure(s)"
                  << std::endl;
        return 1;
    }
    std::cout << "slice3_modules_tests: all passed" << std::endl;
    return 0;
}
