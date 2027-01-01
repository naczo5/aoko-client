#include <cmath>
#include <functional>
#include <iostream>
#include <string>
#include <utility>
#include <vector>

#include "../src/main/cpp/modules/jump_reset.h"
#include "../src/main/cpp/modules/speed_bridge.h"
#include "../src/main/cpp/modules/sprint_wtap.h"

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

class FakeView : public lc::game::GameView {
public:
    lc::game::RuntimeFlags flags;
    lc::game::PlayerState player;
    bool onGround = true;
    bool onGroundKnown = true;
    bool hurtKnown = true;
    int hurtTime = 0;
    bool tickKnown = true;
    int tick = 0;
    bool sprinting = false;
    bool bound[5] = {true, false, false, false, false};
    bool boundState[5] = {true, false, false, false, false};
    bool boundStateKnown = true;
    bool raw[5] = {true, false, false, false, false};
    bool canSet[5] = {true, true, true, true, true};
    bool setResult = true;
    bool setPressedValue[5] = {false, false, false, false, false};
    int setCalls = 0;
    int solid = 1;
    bool solidAtProbe = true;
    std::function<bool(double, double, double)> solidFn;
    std::vector<std::pair<double, double> > solidQueries;
    bool rightClicked = false;
    bool failPlayer = false;
    lc::game::CrosshairInfo crosshair;
    bool crosshairKnown = false;
    lc::game::GameView::FallGuards fallGuards;
    bool fallGuardsKnown = false;
    bool inWater = false;
    bool inLava = false;
    float health = 20.0f;
    bool healthKnown = true;
    lc::game::ItemStackInfo hotbarStack;
    bool hotbarReadable = true;
    lc::game::LocalAttackSignal attackSignal;
    lc::game::MotionState motion;
    bool motionKnown = false;

    FakeView() {
        player.available = true;
        player.positionValid = true;
        player.rotationValid = true;
        player.x = 0.0;
        player.y = 64.0;
        player.z = 0.0;
        player.pitch = 70.0f;
        flags.mapped = true;
        flags.inWorld = true;
        flags.holdingBlock = true;
        flags.lookingAtEntity = true;
    }

    lc::game::RuntimeFlags runtimeFlags() const override { return flags; }
    bool readPlayer(lc::game::PlayerState& out) override {
        if (failPlayer) return false;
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
    bool isSolidBlockAt(double x, double y, double z) override {
        solidQueries.push_back(std::make_pair(x, z));
        if (solidFn) return solidFn(x, y, z);
        return solidAtProbe;
    }
    bool hasUseCooldown() override { return true; }
    bool clearUseCooldown() override { return true; }
    bool clearMissDelay() override { return true; }
    bool readCrosshair(lc::game::CrosshairInfo& out) override {
        out = crosshair;
        return crosshairKnown;
    }
    bool readSneaking(bool& out) override { out = false; return true; }
    bool readHealth(float& out) override {
        if (!healthKnown) return false;
        out = health;
        return true;
    }
    bool readMotion(lc::game::MotionState& out) override {
        if (!motionKnown) return false;
        out = motion;
        return true;
    }
    bool writeMotion(const lc::game::MotionState&) override { return false; }
    bool writeHurtTime(int) override { return false; }
    bool readFluidState(bool& water, bool& lava) override {
        water = inWater;
        lava = inLava;
        return true;
    }
    bool readFallGuards(lc::game::GameView::FallGuards& out) override {
        if (!fallGuardsKnown) return false;
        out = fallGuards;
        return true;
    }
    bool readWorldIdentity(int& out) override { out = 1; return true; }
    bool findBestToolSlotForLookedBlock(int& out) override { out = -1; return false; }
    bool findBestWeaponSlot(int& out) override { out = -1; return false; }
    bool readBlockReachDistance(double& out) override { out = 4.5; return true; }
    bool readPartialTicks(float& out) override { out = 1.0f; return true; }
    bool removePotionEffect(lc::game::PotionEffect) override { return false; }
    bool queryPotionEffect(lc::game::PotionEffect, lc::game::PotionEffectStatus& out) override {
        out = lc::game::PotionEffectStatus();
        return false;
    }
    bool armAntiDebuffFogHook() override { return false; }
    bool readLook(double& yaw, double& pitch) override { yaw = 0.0; pitch = 0.0; return false; }
    bool readBodyYaw(double& bodyYaw) override { bodyYaw = 0.0; return false; }
    bool writeLook(double, double, double) override { return false; }
    bool readSelectedSlot(int& out) override { out = 0; return true; }
    bool readBlockCell(int, int, int, int& kind) override { kind = 0; return true; }
    bool readCellEntitiesEmpty(int, int, int, bool& empty) override { empty = true; return true; }
    bool prepareBlockInMappings() override { return true; }
    void resetBlockInMappings() override {}

    int selectedSlot() override { return 0; }
    bool selectSlot(int) override { return true; }
    bool selectSlotField(int) override { return true; }
    bool readHotbarSlot(int, lc::game::ItemStackInfo& out) override {
        if (!hotbarReadable) return false;
        out = hotbarStack;
        return true;
    }
    bool boundKeyDown(lc::game::BoundKey key) override {
        return bound[static_cast<int>(key)];
    }
    bool rawKeyDown(lc::game::RawKey key) override {
        return raw[static_cast<int>(key)];
    }
    bool readBoundKeyState(lc::game::BoundKey key, bool& out) override {
        if (!boundStateKnown) return false;
        out = boundState[static_cast<int>(key)];
        return true;
    }
    bool readLocalAttackSignal(lc::game::LocalAttackSignal& out) override {
        out = attackSignal;
        return attackSignal.available;
    }
    bool setBoundKeyPressed(lc::game::BoundKey key, bool pressed) override {
        ++setCalls;
        const int index = static_cast<int>(key);
        if (!setResult) return false;
        setPressedValue[index] = pressed;
        boundState[index] = pressed;
        return true;
    }
    bool canSetBoundKey(lc::game::BoundKey key) override {
        return canSet[static_cast<int>(key)];
    }
    bool rightClickInput() override {
        rightClicked = true;
        return true;
    }
};

static int SneakIndex() {
    return static_cast<int>(lc::game::BoundKey::Sneak);
}

static void TestSpeedBridge() {
    lc::game::BridgeContext ctx;
    lc::game::SpeedBridgeModule module;
    lc::SharedConfig cfg;
    cfg.speedBridge = true;
    cfg.speedBridgeHoldingShiftOnly = false;
    FakeView view;
    view.bound[SneakIndex()] = false;
    // First sample records position only.
    module.tick(ctx, view, cfg);
    view.player.z = 0.2;
    view.solidAtProbe = false;
    module.tick(ctx, view, cfg);
    ExpectTrue(view.setPressedValue[SneakIndex()],
               "SpeedBridge presses sneak at an unsupported edge");
    ExpectTrue(ctx.ownership().holds(lc::game::Resource::Sneak,
                                     lc::game::Owner::SpeedBridge),
               "SpeedBridge owns sneak while pressed");
    ExpectTrue(module.busy(), "SpeedBridge is busy while managing sneak");

    // Hysteresis: stay sneaking through the hold window, release after it.
    Sleep(20);
    view.solidAtProbe = true;
    module.tick(ctx, view, cfg);
    ExpectTrue(view.setPressedValue[SneakIndex()],
               "SpeedBridge holds sneak during the hysteresis window");
    ExpectTrue(ctx.ownership().holds(lc::game::Resource::Sneak,
                                     lc::game::Owner::SpeedBridge),
               "SpeedBridge keeps ownership through hysteresis");
    Sleep(80);
    module.tick(ctx, view, cfg);
    ExpectFalse(view.setPressedValue[SneakIndex()],
                "SpeedBridge releases sneak after hysteresis");
    ExpectFalse(ctx.ownership().holds(lc::game::Resource::Sneak,
                                      lc::game::Owner::SpeedBridge),
                "SpeedBridge releases ownership on support");

    // Fail-open on an unavailable onGround mapping.
    view.onGroundKnown = false;
    view.player.z = 0.4;
    view.solidAtProbe = false;
    module.tick(ctx, view, cfg);
    ExpectTrue(view.setPressedValue[SneakIndex()],
               "SpeedBridge stays active when onGround is unmapped");

    cfg.speedBridge = false;
    module.tick(ctx, view, cfg);
    ExpectFalse(ctx.ownership().holds(lc::game::Resource::Sneak,
                                      lc::game::Owner::SpeedBridge),
                "SpeedBridge releases ownership when disabled");
}

static void TestSpeedBridgeHoldingSneakOnly() {
    lc::game::BridgeContext ctx;
    lc::game::SpeedBridgeModule module;
    lc::SharedConfig cfg;
    cfg.speedBridge = true;
    cfg.speedBridgeHoldingShiftOnly = true;
    FakeView view;
    // The option requires the physical sneak key, but the module still owns the
    // effective key state: press on the edge, release once supported.
    view.bound[SneakIndex()] = true;
    module.tick(ctx, view, cfg);
    view.player.z = 0.2;
    view.solidAtProbe = false;
    module.tick(ctx, view, cfg);
    ExpectTrue(view.setPressedValue[SneakIndex()],
               "Holding sneak only still presses at the edge");
    ExpectTrue(ctx.ownership().holds(lc::game::Resource::Sneak,
                                     lc::game::Owner::SpeedBridge),
               "Holding sneak only owns the edge sneak");

    Sleep(80);
    view.solidAtProbe = true;
    module.tick(ctx, view, cfg);
    ExpectFalse(view.setPressedValue[SneakIndex()],
                "Holding sneak only releases once the forward support is solid");
    ExpectFalse(ctx.ownership().holds(lc::game::Resource::Sneak,
                                      lc::game::Owner::SpeedBridge),
                "Holding sneak only releases ownership after support returns");

    // Without the physical key the option is idle and does not press.
    view.bound[SneakIndex()] = false;
    view.solidAtProbe = true;
    module.tick(ctx, view, cfg);
    ExpectFalse(view.setPressedValue[SneakIndex()],
                "Holding sneak only is idle without physical sneak");
}

static void ConfigureWTapView(FakeView& view) {
    view.raw[static_cast<int>(lc::game::RawKey::LeftMouse)] = false;
    view.raw[static_cast<int>(lc::game::RawKey::W)] = false;
    view.bound[static_cast<int>(lc::game::BoundKey::Forward)] = true;
    view.bound[static_cast<int>(lc::game::BoundKey::Back)] = false;
    view.bound[static_cast<int>(lc::game::BoundKey::Sneak)] = false;
    view.bound[static_cast<int>(lc::game::BoundKey::Sprint)] = false;
    view.boundState[static_cast<int>(lc::game::BoundKey::Forward)] = true;
    view.boundState[static_cast<int>(lc::game::BoundKey::Back)] = false;
    view.boundState[static_cast<int>(lc::game::BoundKey::Sneak)] = false;
    view.boundState[static_cast<int>(lc::game::BoundKey::Sprint)] = false;
    view.boundStateKnown = true;
    view.sprinting = true;
    view.tick = 10;
    view.crosshairKnown = true;
    view.crosshair = lc::game::CrosshairInfo();
    view.crosshair.valid = true;
    view.crosshair.entityHit = true;
    view.crosshair.entityId = 42;
    view.crosshair.entityIdValid = true;
    view.crosshair.entityIsLiving = true;
    view.crosshair.entityIsLivingKnown = true;
    view.crosshair.entityIsPlayer = true;
    view.crosshair.entityIsPlayerKnown = true;
    view.flags.focused = true;
    view.flags.worldTransitionActive = false;
    view.flags.screenOpen = false;
    view.flags.inWorld = true;
    view.flags.mapped = true;
    view.health = 20.0f;
    view.healthKnown = true;
    view.fallGuardsKnown = true;
    view.fallGuards = lc::game::GameView::FallGuards();
    view.inWater = false;
    view.inLava = false;
    view.hotbarStack = lc::game::ItemStackInfo();
    view.hotbarReadable = true;
    view.attackSignal = lc::game::LocalAttackSignal();
    view.attackSignal.available = true;
    view.attackSignal.swingValid = true;
    view.attackSignal.swinging = false;
    view.attackSignal.swingProgress = 0;
    view.setResult = true;
    view.setCalls = 0;
}

static void TickWTapWithEdge(lc::game::SprintWTapModule& module,
                             lc::game::BridgeContext& ctx, FakeView& view,
                             lc::SharedConfig& cfg) {
    // Initial sample, then a fresh rising click edge on the next tick.
    view.raw[static_cast<int>(lc::game::RawKey::LeftMouse)] = false;
    if (view.attackSignal.swingValid) {
        view.attackSignal.swinging = false;
        view.attackSignal.swingProgress = 0;
    }
    module.tickWTap(ctx, view, cfg);
    view.raw[static_cast<int>(lc::game::RawKey::LeftMouse)] = true;
    view.tick += 1;
    module.tickWTap(ctx, view, cfg);
}

static void SimulateWTapAttack(FakeView& view) {
    if (view.attackSignal.counterValid) {
        view.attackSignal.counter = 0;
    } else if (view.attackSignal.swingValid) {
        view.attackSignal.swinging = true;
        view.attackSignal.swingProgress = 0;
    }
}

static void ConfirmWTapHit(lc::game::SprintWTapModule& module,
                           lc::game::BridgeContext& ctx, FakeView& view,
                           lc::SharedConfig& cfg) {
    SimulateWTapAttack(view);
    view.tick += 1;
    module.tickWTap(ctx, view, cfg);
}

static void FinishWTapHold(lc::game::SprintWTapModule& module,
                           lc::game::BridgeContext& ctx, FakeView& view,
                           lc::SharedConfig& cfg) {
    view.sprinting = false;
    view.tick += cfg.wTapHoldTicks;
    module.tickWTap(ctx, view, cfg);
}

static void TestSprintWTap() {
    lc::game::BridgeContext ctx;
    lc::game::SprintWTapModule module;
    lc::SharedConfig cfg;
    cfg.wTap = true;
    cfg.sprint = true;
    FakeView view;
    ConfigureWTapView(view);
    module.tickSprint(ctx, view, cfg);
    ExpectTrue(module.sprintManaging(), "Sprint is managing before WTap triggers");

    // Rising click edge only arms a pending tap; the attack tick must complete
    // before the forward key is released.
    TickWTapWithEdge(module, ctx, view, cfg);
    ExpectTrue(module.wtapPending(), "WTap arms a pending tap on an attack edge");
    ExpectFalse(module.wtapInReset(), "WTap does not release before hit confirmation");
    ExpectFalse(ctx.ownership().holds(lc::game::Resource::Forward,
                                      lc::game::Owner::WTap),
                "no forward ownership while pending");

    ConfirmWTapHit(module, ctx, view, cfg);
    ExpectTrue(module.wtapInReset(), "completed attack tick enters the reset window");
    ExpectTrue(module.wtapBusy(), "WTap is busy while resetting");
    ExpectFalse(view.setPressedValue[static_cast<int>(lc::game::BoundKey::Forward)],
                "WTap releases forward after hit confirmation");
    ExpectTrue(ctx.ownership().holds(lc::game::Resource::Forward,
                                     lc::game::Owner::WTap),
               "WTap owns forward during reset");

    // Sprint yields to the reset window.
    module.tickSprint(ctx, view, cfg);
    ExpectFalse(view.setPressedValue[static_cast<int>(lc::game::BoundKey::Sprint)],
                "Sprint releases its synthetic key while WTap resets");

    // Wait for sprint stop and the hold window, then restore.
    view.tick += 1;
    view.sprinting = false;
    module.tickWTap(ctx, view, cfg);
    ExpectTrue(module.wtapInReset(), "hold length keeps forward released");
    view.tick += 1;
    module.tickWTap(ctx, view, cfg);
    ExpectFalse(module.wtapInReset(), "WTap restores after hold and sprint stop");
    ExpectTrue(view.setPressedValue[static_cast<int>(lc::game::BoundKey::Forward)],
               "WTap re-presses forwards while physically held");
    ExpectFalse(ctx.ownership().holds(lc::game::Resource::Forward,
                                      lc::game::Owner::WTap),
                "WTap releases forward ownership after restore");

    // Sprint presses while enabled, moving forward, in world, focused and no screen.
    module.tickSprint(ctx, view, cfg);
    ExpectTrue(view.setPressedValue[static_cast<int>(lc::game::BoundKey::Sprint)],
               "Sprint presses synthetic sprint when active");
    ExpectTrue(module.sprintManaging(), "Sprint is managing its key");

    // Disabling WTap during a reset restores immediately and releases ownership.
    view.sprinting = true;
    TickWTapWithEdge(module, ctx, view, cfg);
    ConfirmWTapHit(module, ctx, view, cfg);
    ExpectTrue(module.wtapInReset(), "second hit enters reset");
    cfg.wTap = false;
    module.tickWTap(ctx, view, cfg);
    ExpectFalse(module.wtapInReset(), "disabling WTap cancels reset");
    ExpectTrue(view.setPressedValue[static_cast<int>(lc::game::BoundKey::Forward)],
               "disabling WTap restores forward");
    cfg.wTap = true;

    cfg.sprint = false;
    module.tickSprint(ctx, view, cfg);
    ExpectFalse(module.sprintManaging(), "Sprint releases when disabled");
}

static void TestWTapModesAndSettings() {
    // S-Tap releases forward and taps back, restoring both.
    {
        lc::game::BridgeContext ctx;
        lc::game::SprintWTapModule module;
        lc::SharedConfig cfg;
        cfg.wTap = true;
        cfg.wTapMode = 1;
        FakeView view;
        ConfigureWTapView(view);
        TickWTapWithEdge(module, ctx, view, cfg);
        ConfirmWTapHit(module, ctx, view, cfg);
        ExpectTrue(module.wtapInReset(), "S-Tap enters reset");
        ExpectFalse(view.setPressedValue[static_cast<int>(lc::game::BoundKey::Forward)],
                    "S-Tap releases forward");
        ExpectTrue(view.setPressedValue[static_cast<int>(lc::game::BoundKey::Back)],
                   "S-Tap presses back");
        ExpectTrue(ctx.ownership().holds(lc::game::Resource::Back,
                                         lc::game::Owner::WTap),
                   "S-Tap owns back");
        FinishWTapHold(module, ctx, view, cfg);
        ExpectFalse(module.wtapInReset(), "S-Tap restores");
        ExpectTrue(view.setPressedValue[static_cast<int>(lc::game::BoundKey::Forward)],
                   "S-Tap restores forward");
        ExpectFalse(view.setPressedValue[static_cast<int>(lc::game::BoundKey::Back)],
                    "S-Tap restores back");
        ExpectFalse(ctx.ownership().holds(lc::game::Resource::Back,
                                          lc::game::Owner::WTap),
                    "S-Tap releases back ownership");
    }

    // Sneak Tap presses sneak without releasing forward.
    {
        lc::game::BridgeContext ctx;
        lc::game::SprintWTapModule module;
        lc::SharedConfig cfg;
        cfg.wTap = true;
        cfg.wTapMode = 2;
        FakeView view;
        ConfigureWTapView(view);
        view.setPressedValue[static_cast<int>(lc::game::BoundKey::Forward)] = true;
        TickWTapWithEdge(module, ctx, view, cfg);
        ConfirmWTapHit(module, ctx, view, cfg);
        ExpectTrue(view.setPressedValue[static_cast<int>(lc::game::BoundKey::Forward)],
                   "Sneak Tap leaves forward held");
        ExpectTrue(view.setPressedValue[static_cast<int>(lc::game::BoundKey::Sneak)],
                   "Sneak Tap presses sneak");
        ExpectTrue(ctx.ownership().holds(lc::game::Resource::Sneak,
                                         lc::game::Owner::WTap),
                   "Sneak Tap owns sneak");
        FinishWTapHold(module, ctx, view, cfg);
        ExpectFalse(view.setPressedValue[static_cast<int>(lc::game::BoundKey::Sneak)],
                    "Sneak Tap restores sneak");
    }

    // Chance 0 never arms; delay defers release; cooldown blocks immediate retrigger.
    {
        lc::game::BridgeContext ctx;
        lc::game::SprintWTapModule module;
        lc::SharedConfig cfg;
        cfg.wTap = true;
        cfg.wTapChance = 0;
        FakeView view;
        ConfigureWTapView(view);
        TickWTapWithEdge(module, ctx, view, cfg);
        ExpectFalse(module.wtapPending(), "chance 0 does not arm");

        cfg.wTapChance = 100;
        cfg.wTapDelayTicks = 2;
        TickWTapWithEdge(module, ctx, view, cfg);
        ExpectTrue(module.wtapPending(), "next hit arms pending tap");
        SimulateWTapAttack(view);
        view.tick += 1;
        module.tickWTap(ctx, view, cfg);
        ExpectFalse(module.wtapInReset(), "reaction delay keeps reset pending");
        ExpectTrue(module.wtapPending(), "pending survives during reaction delay");
        view.tick += 2;
        module.tickWTap(ctx, view, cfg);
        ExpectTrue(module.wtapInReset(), "reaction delay releases after delay ticks");

        FinishWTapHold(module, ctx, view, cfg);
        ExpectFalse(module.wtapInReset(), "delay reset restores");
        cfg.wTapDelayTicks = 0;
        cfg.wTapCooldownTicks = 10;
        view.sprinting = true;
        TickWTapWithEdge(module, ctx, view, cfg);
        ExpectFalse(module.wtapPending(), "cooldown blocks retrigger");
        Sleep(520);
        TickWTapWithEdge(module, ctx, view, cfg);
        ExpectTrue(module.wtapPending(), "cooldown expires after wall time");
    }

    // Only-on-ground and players-only gates.
    {
        lc::game::BridgeContext ctx;
        lc::game::SprintWTapModule module;
        lc::SharedConfig cfg;
        cfg.wTap = true;
        cfg.wTapOnlyOnGround = true;
        FakeView view;
        ConfigureWTapView(view);
        view.onGround = false;
        TickWTapWithEdge(module, ctx, view, cfg);
        ExpectFalse(module.wtapPending(), "only-on-ground skips airborne click");
        view.onGround = true;
        cfg.wTapOnlyOnGround = false;
        cfg.wTapPlayersOnly = false;
        view.crosshair.entityIsLiving = false;
        TickWTapWithEdge(module, ctx, view, cfg);
        ExpectFalse(module.wtapPending(), "non-living target is skipped");
        view.crosshair.entityIsLiving = true;
        cfg.wTapPlayersOnly = true;
        view.crosshair.entityIsPlayer = false;
        TickWTapWithEdge(module, ctx, view, cfg);
        ExpectFalse(module.wtapPending(), "players-only skips mob target");
        view.crosshair.entityIsPlayer = true;
        cfg.wTapRequireWeapon = true;
        view.hotbarStack.empty = true;
        TickWTapWithEdge(module, ctx, view, cfg);
        ExpectFalse(module.wtapPending(), "require-weapon skips empty hand");
        view.hotbarStack.empty = false;
        view.hotbarStack.sword = true;
        TickWTapWithEdge(module, ctx, view, cfg);
        ExpectTrue(module.wtapPending(), "require-weapon allows sword");
    }

    // Manual/safety cancellation restores keys and focus loss cancels pending.
    {
        lc::game::BridgeContext ctx;
        lc::game::SprintWTapModule module;
        lc::SharedConfig cfg;
        cfg.wTap = true;
        FakeView view;
        ConfigureWTapView(view);
        TickWTapWithEdge(module, ctx, view, cfg);
        ConfirmWTapHit(module, ctx, view, cfg);
        ExpectTrue(module.wtapInReset(), "reset active before focus loss");
        view.flags.focused = false;
        module.tickWTap(ctx, view, cfg);
        ExpectFalse(module.wtapInReset(), "focus loss restores keys");
        ExpectTrue(view.setPressedValue[static_cast<int>(lc::game::BoundKey::Forward)],
                   "focus loss restores forward");
        view.flags.focused = true;
        TickWTapWithEdge(module, ctx, view, cfg);
        ExpectTrue(module.wtapPending(), "re-arms after focus returns");
        view.flags.focused = false;
        module.tickWTap(ctx, view, cfg);
        ExpectFalse(module.wtapPending(), "focus loss cancels pending tap");

        view.flags.focused = true;
        view.raw[static_cast<int>(lc::game::RawKey::LeftMouse)] = false;
        module.tickWTap(ctx, view, cfg);
        TickWTapWithEdge(module, ctx, view, cfg);
        ConfirmWTapHit(module, ctx, view, cfg);
        view.inWater = true;
        module.tickWTap(ctx, view, cfg);
        ExpectFalse(module.wtapInReset(), "entering water restores keys");
        ExpectTrue(view.setPressedValue[static_cast<int>(lc::game::BoundKey::Forward)],
                   "water cancel restores forward");
        view.inWater = false;

        // Death, world transition, and flight/climb/ride cancel active or pending taps.
        TickWTapWithEdge(module, ctx, view, cfg);
        ConfirmWTapHit(module, ctx, view, cfg);
        view.health = 0.0f;
        module.tickWTap(ctx, view, cfg);
        ExpectFalse(module.wtapInReset(), "death restores keys");
        TickWTapWithEdge(module, ctx, view, cfg);
        ExpectFalse(module.wtapPending(), "dead player cannot arm");

        view.health = 20.0f;
        TickWTapWithEdge(module, ctx, view, cfg);
        ConfirmWTapHit(module, ctx, view, cfg);
        view.flags.worldTransitionActive = true;
        module.tickWTap(ctx, view, cfg);
        ExpectFalse(module.wtapInReset(), "world transition restores keys");
        view.flags.worldTransitionActive = false;

        const bool flightStates[3] = {true, false, false};
        const bool climbStates[3] = {false, true, false};
        const bool rideStates[3] = {false, false, true};
        for (int i = 0; i < 3; ++i) {
            TickWTapWithEdge(module, ctx, view, cfg);
            ConfirmWTapHit(module, ctx, view, cfg);
            view.fallGuards.flying = flightStates[i];
            view.fallGuards.climbing = climbStates[i];
            view.fallGuards.riding = rideStates[i];
            module.tickWTap(ctx, view, cfg);
            ExpectFalse(module.wtapInReset(), "flight/climb/ride restores keys");
            view.fallGuards = lc::game::GameView::FallGuards();
        }
    }

    // Failed restore keeps ownership and retries; pending tap expires without a hit.
    {
        lc::game::BridgeContext ctx;
        lc::game::SprintWTapModule module;
        lc::SharedConfig cfg;
        cfg.wTap = true;
        FakeView view;
        ConfigureWTapView(view);
        TickWTapWithEdge(module, ctx, view, cfg);
        view.tick += 11;
        module.tickWTap(ctx, view, cfg);
        ExpectFalse(module.wtapPending(), "pending tap expires without a completed attack");
        ExpectFalse(module.wtapInReset(), "expired pending tap never touches forward");

        TickWTapWithEdge(module, ctx, view, cfg);
        ConfirmWTapHit(module, ctx, view, cfg);
        ExpectTrue(module.wtapInReset(), "reset active before failed restore");
        view.setResult = false;
        view.sprinting = false;
        view.tick += cfg.wTapHoldTicks;
        module.tickWTap(ctx, view, cfg);
        ExpectTrue(module.wtapInReset(), "failed restore keeps reset active");
        ExpectTrue(ctx.ownership().holds(lc::game::Resource::Forward,
                                         lc::game::Owner::WTap),
                   "failed restore keeps ownership");
        view.setResult = true;
        view.tick += 1;
        module.tickWTap(ctx, view, cfg);
        ExpectFalse(module.wtapInReset(), "restore retries and succeeds");
        ExpectFalse(ctx.ownership().holds(lc::game::Resource::Forward,
                                          lc::game::Owner::WTap),
                    "retry releases ownership");
    }

    // Toggle Crouch already active: Sneak Tap must not write or later toggle it off.
    {
        lc::game::BridgeContext ctx;
        lc::game::SprintWTapModule module;
        lc::SharedConfig cfg;
        cfg.wTap = true;
        cfg.wTapMode = 2;
        FakeView view;
        ConfigureWTapView(view);
        view.boundState[static_cast<int>(lc::game::BoundKey::Sneak)] = true;
        TickWTapWithEdge(module, ctx, view, cfg);
        ConfirmWTapHit(module, ctx, view, cfg);
        ExpectFalse(module.wtapInReset(), "Sneak Tap skips write when sneak is already on");
        ExpectTrue(view.boundState[static_cast<int>(lc::game::BoundKey::Sneak)],
                   "toggle crouch state stays on");
        ExpectFalse(ctx.ownership().holds(lc::game::Resource::Sneak,
                                          lc::game::Owner::WTap),
                    "Sneak Tap does not claim an already-on sneak key");
    }

    // Persistent restore failure gives up after the bounded timeout.
    {
        lc::game::BridgeContext ctx;
        lc::game::SprintWTapModule module;
        lc::SharedConfig cfg;
        cfg.wTap = true;
        FakeView view;
        ConfigureWTapView(view);
        TickWTapWithEdge(module, ctx, view, cfg);
        ConfirmWTapHit(module, ctx, view, cfg);
        view.setResult = false;
        view.sprinting = false;
        view.tick += cfg.wTapHoldTicks;
        module.tickWTap(ctx, view, cfg);
        ExpectTrue(module.wtapInReset(), "failed restore keeps reset active before give-up");
        Sleep(1050);
        view.tick += 1;
        module.tickWTap(ctx, view, cfg);
        ExpectFalse(module.wtapInReset(), "persistent restore failure gives up");
        ExpectFalse(ctx.ownership().holds(lc::game::Resource::Forward,
                                          lc::game::Owner::WTap),
                    "give-up releases forward ownership");
        view.tick += 1;
        module.tickWTap(ctx, view, cfg);
        ExpectTrue(ctx.moduleStatusJson().find("Failed to restore movement key") !=
                   std::string::npos,
                   "restore failure status stays visible");
    }

    // Manual key override during the hold is preserved and releases ownership.
    {
        lc::game::BridgeContext ctx;
        lc::game::SprintWTapModule module;
        lc::SharedConfig cfg;
        cfg.wTap = true;
        FakeView view;
        ConfigureWTapView(view);
        TickWTapWithEdge(module, ctx, view, cfg);
        ConfirmWTapHit(module, ctx, view, cfg);
        ExpectTrue(module.wtapInReset(), "reset active before manual override");
        view.boundState[static_cast<int>(lc::game::BoundKey::Forward)] = true;
        view.sprinting = false;
        view.tick += cfg.wTapHoldTicks;
        const int callsBefore = view.setCalls;
        module.tickWTap(ctx, view, cfg);
        ExpectFalse(module.wtapInReset(), "manual override clears reset");
        ExpectFalse(ctx.ownership().holds(lc::game::Resource::Forward,
                                          lc::game::Owner::WTap),
                    "manual override releases forward ownership");
        ExpectTrue(view.boundState[static_cast<int>(lc::game::BoundKey::Forward)],
                   "manual forward state is preserved");
        ExpectTrue(view.setCalls == callsBefore,
                   "manual override is not overwritten with a key write");
    }

    // Missing player-tick mapping still arms; confirmation comes from the attack signal.
    {
        lc::game::BridgeContext ctx;
        lc::game::SprintWTapModule module;
        lc::SharedConfig cfg;
        cfg.wTap = true;
        FakeView view;
        ConfigureWTapView(view);
        view.tickKnown = false;
        TickWTapWithEdge(module, ctx, view, cfg);
        ExpectTrue(module.wtapPending(), "missing tick mapping still arms pending tap");
        ConfirmWTapHit(module, ctx, view, cfg);
        ExpectTrue(module.wtapInReset(), "attack signal releases without tick mapping");
    }

    // Modern cooldown-ticker reset is also accepted as a fresh local attack.
    {
        lc::game::BridgeContext ctx;
        lc::game::SprintWTapModule module;
        lc::SharedConfig cfg;
        cfg.wTap = true;
        FakeView view;
        ConfigureWTapView(view);
        view.attackSignal.swingValid = false;
        view.attackSignal.swinging = false;
        view.attackSignal.counterValid = true;
        view.attackSignal.counter = 10;
        TickWTapWithEdge(module, ctx, view, cfg);
        ExpectTrue(module.wtapPending(), "counter signal arms pending tap");
        ConfirmWTapHit(module, ctx, view, cfg);
        ExpectTrue(module.wtapInReset(), "attack counter reset triggers the tap");
    }

    // Vanilla 1.8.9 click counter: a blocked click is not armed, an accepted click pulses.
    {
        lc::game::BridgeContext ctx;
        lc::game::SprintWTapModule module;
        lc::SharedConfig cfg;
        cfg.wTap = true;
        FakeView view;
        ConfigureWTapView(view);
        view.attackSignal.swingValid = false;
        view.attackSignal.swinging = false;
        view.attackSignal.counterValid = false;
        view.attackSignal.clickCounterValid = true;
        view.attackSignal.clickCounter = 5;
        TickWTapWithEdge(module, ctx, view, cfg);
        ExpectFalse(module.wtapPending(), "click suppressed by miss delay does not arm");
        view.attackSignal.clickCounter = 0;
        TickWTapWithEdge(module, ctx, view, cfg);
        ExpectTrue(module.wtapPending(), "ready click counter arms pending tap");
        view.attackSignal.clickCounter = 10;
        view.tick += 1;
        module.tickWTap(ctx, view, cfg);
        ExpectTrue(module.wtapInReset(), "accepted click pulse triggers the tap");
    }
}

static void ConfigureJumpResetView(FakeView& view) {
    view.flags.focused = true;
    view.flags.worldTransitionActive = false;
    view.flags.screenOpen = false;
    view.flags.inWorld = true;
    view.flags.mapped = true;
    view.onGround = true;
    view.onGroundKnown = true;
    view.hurtTime = 0;
    view.hurtKnown = true;
    view.tick = 10;
    view.tickKnown = true;
    view.sprinting = false;
    view.bound[static_cast<int>(lc::game::BoundKey::Forward)] = true;
    view.bound[static_cast<int>(lc::game::BoundKey::Jump)] = false;
    view.boundState[static_cast<int>(lc::game::BoundKey::Forward)] = true;
    view.boundState[static_cast<int>(lc::game::BoundKey::Jump)] = false;
    view.boundStateKnown = true;
    view.raw[static_cast<int>(lc::game::RawKey::W)] = false;
    view.raw[static_cast<int>(lc::game::RawKey::LeftMouse)] = false;
    view.health = 20.0f;
    view.healthKnown = true;
    view.fallGuardsKnown = true;
    view.fallGuards = lc::game::GameView::FallGuards();
    view.inWater = false;
    view.inLava = false;
    view.hotbarStack = lc::game::ItemStackInfo();
    view.hotbarReadable = true;
    view.crosshairKnown = true;
    view.crosshair = lc::game::CrosshairInfo();
    view.crosshair.valid = true;
    view.crosshair.entityHit = true;
    view.crosshair.entityIsLiving = true;
    view.crosshair.entityIsLivingKnown = true;
    view.crosshair.entityIsPlayer = true;
    view.crosshair.entityIsPlayerKnown = true;
    view.motion = lc::game::MotionState();
    view.motion.valid = true;
    view.motion.x = 0.0;
    view.motion.y = 0.35;
    view.motion.z = 0.0;
    view.motionKnown = true;
    view.setResult = true;
    view.setCalls = 0;
}

static void TriggerJumpReset(lc::game::JumpResetModule& module,
                             lc::game::BridgeContext& ctx, FakeView& view,
                             lc::SharedConfig& cfg) {
    view.hurtTime = 0;
    module.tick(ctx, view, cfg);
    view.hurtTime = 10;
    view.tick += 1;
    module.tick(ctx, view, cfg);
}

static void TestJumpReset() {
    // Bound forward key (not raw W) and upward knockback trigger a synthetic jump.
    {
        lc::game::BridgeContext ctx;
        lc::game::JumpResetModule module;
        lc::SharedConfig cfg;
        cfg.jumpReset = true;
        cfg.jumpResetRandomize = false;
        cfg.jumpResetChance = 100;
        cfg.jumpResetHoldMs = 20;
        FakeView view;
        ConfigureJumpResetView(view);
        TriggerJumpReset(module, ctx, view, cfg);
        ExpectTrue(view.setPressedValue[static_cast<int>(lc::game::BoundKey::Jump)],
                   "JumpReset presses jump on a new hurt edge");
        ExpectTrue(module.holding(), "JumpReset tracks the held synthetic jump");
        ExpectTrue(!module.pending(), "zero delay does not leave pending state");
        ExpectTrue(ctx.ownership().holds(lc::game::Resource::Jump,
                                         lc::game::Owner::JumpReset),
                   "JumpReset owns jump while holding");
        ExpectTrue(module.seenHurt() == 10, "JumpReset exposes seen hurt for No Hurt Cam");

        // Hold release waits one observed tick and the configured hold time.
        view.tick += 1;
        Sleep(60);
        module.tick(ctx, view, cfg);
        ExpectFalse(module.holding(), "JumpReset releases after hold and observed tick");
        ExpectFalse(view.setPressedValue[static_cast<int>(lc::game::BoundKey::Jump)],
                    "JumpReset restores jump key");
        ExpectFalse(ctx.ownership().holds(lc::game::Resource::Jump,
                                          lc::game::Owner::JumpReset),
                    "JumpReset releases jump ownership");

        // Reset releases immediately even before the hold window.
        TriggerJumpReset(module, ctx, view, cfg);
        ExpectTrue(module.holding(), "JumpReset holding before reset");
        module.reset(ctx, view);
        ExpectFalse(module.holding(), "JumpReset reset clears holding");
        ExpectFalse(view.setPressedValue[static_cast<int>(lc::game::BoundKey::Jump)],
                    "JumpReset reset releases jump");
        ExpectFalse(ctx.ownership().holds(lc::game::Resource::Jump,
                                          lc::game::Owner::JumpReset),
                    "JumpReset reset releases ownership");
    }

    // Forward filter uses the bound key; airborne and non-knockback hits are skipped.
    {
        lc::game::BridgeContext ctx;
        lc::game::JumpResetModule module;
        lc::SharedConfig cfg;
        cfg.jumpReset = true;
        cfg.jumpResetRandomize = false;
        cfg.jumpResetChance = 100;
        cfg.jumpResetRequireForward = true;
        FakeView view;
        ConfigureJumpResetView(view);
        view.bound[static_cast<int>(lc::game::BoundKey::Forward)] = false;
        view.raw[static_cast<int>(lc::game::RawKey::W)] = true;
        TriggerJumpReset(module, ctx, view, cfg);
        ExpectFalse(module.holding(), "raw W does not substitute for bound forward key");

        ConfigureJumpResetView(view);
        view.onGround = false;
        TriggerJumpReset(module, ctx, view, cfg);
        ExpectFalse(module.holding(), "airborne hit does not jump");

        ConfigureJumpResetView(view);
        view.motion.y = -0.2;
        TriggerJumpReset(module, ctx, view, cfg);
        ExpectTrue(module.pending(), "downward motion waits briefly for knockback");
        ExpectFalse(module.holding(), "downward motion does not press immediately");
        view.motion.y = 0.3;
        view.tick += 1;
        module.tick(ctx, view, cfg);
        ExpectTrue(module.holding(), "upward knockback update applies pending jump");
        module.reset(ctx, view);

        ConfigureJumpResetView(view);
        view.motionKnown = false;
        TriggerJumpReset(module, ctx, view, cfg);
        ExpectTrue(module.holding(), "knockback filter fails open without motion mapping");
        module.reset(ctx, view);
    }

    // Delay, cooldown, chance, filters, and jump-held precheck.
    {
        lc::game::BridgeContext ctx;
        lc::game::JumpResetModule module;
        lc::SharedConfig cfg;
        cfg.jumpReset = true;
        cfg.jumpResetRandomize = false;
        cfg.jumpResetChance = 100;
        cfg.jumpResetDelayTicks = 2;
        FakeView view;
        ConfigureJumpResetView(view);
        TriggerJumpReset(module, ctx, view, cfg);
        ExpectTrue(module.pending(), "reaction delay arms pending jump");
        ExpectFalse(module.holding(), "delay does not press immediately");
        view.tick += 1;
        module.tick(ctx, view, cfg);
        ExpectTrue(module.pending(), "delay waits two ticks");
        view.onGround = false;
        view.tick += 1;
        module.tick(ctx, view, cfg);
        ExpectTrue(module.holding(),
                   "delay presses after two ticks even if knockback lifts player");
        module.reset(ctx, view);

        ConfigureJumpResetView(view);
        cfg.jumpResetDelayTicks = 0;
        cfg.jumpResetChance = 0;
        TriggerJumpReset(module, ctx, view, cfg);
        ExpectFalse(module.holding(), "chance 0 does not trigger");

        ConfigureJumpResetView(view);
        cfg.jumpResetChance = 100;
        cfg.jumpResetRequireSprinting = true;
        TriggerJumpReset(module, ctx, view, cfg);
        ExpectFalse(module.holding(), "require sprinting skips walking hit");
        view.sprinting = true;
        TriggerJumpReset(module, ctx, view, cfg);
        ExpectTrue(module.holding(), "require sprinting allows sprinting hit");
        module.reset(ctx, view);

        ConfigureJumpResetView(view);
        cfg.jumpResetRequireSprinting = false;
        cfg.jumpResetRequireTarget = true;
        view.crosshair.entityIsPlayer = false;
        TriggerJumpReset(module, ctx, view, cfg);
        ExpectFalse(module.holding(), "players-only skips non-player target");
        view.crosshair.entityIsPlayer = true;
        TriggerJumpReset(module, ctx, view, cfg);
        ExpectTrue(module.holding(), "players-only allows player target");
        module.reset(ctx, view);

        ConfigureJumpResetView(view);
        cfg.jumpResetRequireTarget = false;
        cfg.jumpResetRequireWeapon = true;
        TriggerJumpReset(module, ctx, view, cfg);
        ExpectFalse(module.holding(), "require weapon skips empty hand");
        view.hotbarStack.empty = false;
        view.hotbarStack.sword = true;
        TriggerJumpReset(module, ctx, view, cfg);
        ExpectTrue(module.holding(), "require weapon allows sword");
        module.reset(ctx, view);

        ConfigureJumpResetView(view);
        cfg.jumpResetRequireWeapon = false;
        cfg.jumpResetRequireMouse = true;
        TriggerJumpReset(module, ctx, view, cfg);
        ExpectFalse(module.holding(), "require mouse skips released mouse");
        view.raw[static_cast<int>(lc::game::RawKey::LeftMouse)] = true;
        TriggerJumpReset(module, ctx, view, cfg);
        ExpectTrue(module.holding(), "require mouse allows held mouse");
        module.reset(ctx, view);

        ConfigureJumpResetView(view);
        cfg.jumpResetRequireMouse = false;
        view.bound[static_cast<int>(lc::game::BoundKey::Jump)] = true;
        TriggerJumpReset(module, ctx, view, cfg);
        ExpectFalse(module.holding(), "physically held jump is not duplicated");
    }

    // Focus/death/fluid/flight/GUI/world cancellation and ownership conflict status.
    {
        lc::game::BridgeContext ctx;
        lc::game::JumpResetModule module;
        lc::SharedConfig cfg;
        cfg.jumpReset = true;
        cfg.jumpResetRandomize = false;
        cfg.jumpResetChance = 100;
        FakeView view;
        ConfigureJumpResetView(view);
        TriggerJumpReset(module, ctx, view, cfg);
        view.flags.focused = false;
        module.tick(ctx, view, cfg);
        ExpectFalse(module.holding(), "focus loss releases jump");
        ExpectFalse(ctx.ownership().holds(lc::game::Resource::Jump,
                                          lc::game::Owner::JumpReset),
                    "focus loss releases jump ownership");

        ConfigureJumpResetView(view);
        TriggerJumpReset(module, ctx, view, cfg);
        view.health = 0.0f;
        module.tick(ctx, view, cfg);
        ExpectFalse(module.holding(), "death releases jump");
        view.health = 20.0f;

        ConfigureJumpResetView(view);
        view.inWater = true;
        TriggerJumpReset(module, ctx, view, cfg);
        ExpectFalse(module.holding(), "water blocks jump reset");

        ConfigureJumpResetView(view);
        view.fallGuards.flying = true;
        TriggerJumpReset(module, ctx, view, cfg);
        ExpectFalse(module.holding(), "flight blocks jump reset");

        ConfigureJumpResetView(view);
        ctx.ownership().acquire(lc::game::Resource::Jump, lc::game::Owner::Freecam);
        TriggerJumpReset(module, ctx, view, cfg);
        ExpectFalse(module.holding(), "ownership conflict skips jump reset");
        ExpectTrue(ctx.moduleStatusJson().find("held by another module") !=
                   std::string::npos,
                   "ownership conflict reports a status");
        ctx.ownership().release(lc::game::Resource::Jump, lc::game::Owner::Freecam);
    }

    // Manual override, failed release retry, missing mappings, and cooldown.
    {
        lc::game::BridgeContext ctx;
        lc::game::JumpResetModule module;
        lc::SharedConfig cfg;
        cfg.jumpReset = true;
        cfg.jumpResetRandomize = false;
        cfg.jumpResetChance = 100;
        cfg.jumpResetHoldMs = 20;
        FakeView view;
        ConfigureJumpResetView(view);
        TriggerJumpReset(module, ctx, view, cfg);
        view.boundState[static_cast<int>(lc::game::BoundKey::Jump)] = false;
        view.tick += 1;
        Sleep(60);
        const int callsBefore = view.setCalls;
        module.tick(ctx, view, cfg);
        ExpectFalse(module.holding(), "manual jump release clears hold");
        ExpectTrue(view.setCalls == callsBefore,
                   "manual jump release is not overwritten");
        ExpectFalse(ctx.ownership().holds(lc::game::Resource::Jump,
                                          lc::game::Owner::JumpReset),
                    "manual override releases ownership");

        ConfigureJumpResetView(view);
        TriggerJumpReset(module, ctx, view, cfg);
        view.setResult = false;
        view.tick += 1;
        Sleep(60);
        module.tick(ctx, view, cfg);
        ExpectTrue(module.holding(), "failed release keeps holding for retry");
        view.setResult = true;
        view.tick += 1;
        module.tick(ctx, view, cfg);
        ExpectFalse(module.holding(), "failed release retries and succeeds");

        ConfigureJumpResetView(view);
        cfg.jumpResetCooldownTicks = 40;
        TriggerJumpReset(module, ctx, view, cfg);
        ExpectFalse(module.holding(), "cooldown blocks immediate retrigger");
        cfg.jumpResetCooldownTicks = 0;

        ConfigureJumpResetView(view);
        view.hurtKnown = false;
        module.tick(ctx, view, cfg);
        ExpectTrue(ctx.moduleStatusJson().find("Missing hurtTime") != std::string::npos,
                   "JumpReset reports missing hurt mapping");
        ExpectTrue(module.seenHurt() == 1000,
                   "missing hurt mapping lets No Hurt Cam clear");
        view.hurtKnown = true;
        view.hurtTime = 0;
        module.tick(ctx, view, cfg);
        ExpectTrue(module.seenHurt() == 0, "JumpReset clears seen hurt when idle");
    }

    // Unknown trigger tick falls back to wall delay instead of applying early.
    {
        lc::game::BridgeContext ctx;
        lc::game::JumpResetModule module;
        lc::SharedConfig cfg;
        cfg.jumpReset = true;
        cfg.jumpResetRandomize = false;
        cfg.jumpResetChance = 100;
        cfg.jumpResetDelayTicks = 2;
        FakeView view;
        ConfigureJumpResetView(view);
        view.tickKnown = false;
        TriggerJumpReset(module, ctx, view, cfg);
        ExpectTrue(module.pending(), "missing trigger tick arms pending tap");
        view.tickKnown = true;
        view.tick = 12345;
        module.tick(ctx, view, cfg);
        ExpectFalse(module.holding(),
                    "later tick mapping does not prematurely apply pending jump");
        Sleep(110);
        module.tick(ctx, view, cfg);
        ExpectTrue(module.holding(), "wall fallback applies delayed jump");
    }

    // Pending timeout and knockback timeout drop without pressing.
    {
        lc::game::BridgeContext ctx;
        lc::game::JumpResetModule module;
        lc::SharedConfig cfg;
        cfg.jumpReset = true;
        cfg.jumpResetRandomize = false;
        cfg.jumpResetChance = 100;
        cfg.jumpResetDelayTicks = 10;
        FakeView view;
        ConfigureJumpResetView(view);
        TriggerJumpReset(module, ctx, view, cfg);
        ExpectTrue(module.pending(), "long delay arms pending");
        view.tick += 31;
        module.tick(ctx, view, cfg);
        ExpectFalse(module.pending(), "pending tick timeout cancels");
        ExpectFalse(module.holding(), "timed out pending never presses jump");

        cfg.jumpResetDelayTicks = 0;
        ConfigureJumpResetView(view);
        view.motion.y = -0.2;
        TriggerJumpReset(module, ctx, view, cfg);
        ExpectTrue(module.pending(), "non-knockback hit awaits upward motion");
        Sleep(170);
        module.tick(ctx, view, cfg);
        ExpectFalse(module.pending(), "knockback wait timeout cancels");
        ExpectFalse(module.holding(), "non-knockback hit never presses jump");
    }

    // Physical jump held during release stays pressed; manual input wins.
    {
        lc::game::BridgeContext ctx;
        lc::game::JumpResetModule module;
        lc::SharedConfig cfg;
        cfg.jumpReset = true;
        cfg.jumpResetRandomize = false;
        cfg.jumpResetChance = 100;
        cfg.jumpResetHoldMs = 20;
        FakeView view;
        ConfigureJumpResetView(view);
        TriggerJumpReset(module, ctx, view, cfg);
        view.bound[static_cast<int>(lc::game::BoundKey::Jump)] = true;
        view.boundState[static_cast<int>(lc::game::BoundKey::Jump)] = true;
        view.tick += 1;
        Sleep(60);
        module.tick(ctx, view, cfg);
        ExpectFalse(module.holding(), "physical jump hold clears synthetic hold");
        ExpectTrue(view.setPressedValue[static_cast<int>(lc::game::BoundKey::Jump)],
                   "physical jump hold remains pressed");
        ExpectFalse(ctx.ownership().holds(lc::game::Resource::Jump,
                                          lc::game::Owner::JumpReset),
                    "physical jump hold releases ownership");
    }

    // Persistent restore failure gives up and keeps failure status visible.
    {
        lc::game::BridgeContext ctx;
        lc::game::JumpResetModule module;
        lc::SharedConfig cfg;
        cfg.jumpReset = true;
        cfg.jumpResetRandomize = false;
        cfg.jumpResetChance = 100;
        cfg.jumpResetHoldMs = 20;
        FakeView view;
        ConfigureJumpResetView(view);
        TriggerJumpReset(module, ctx, view, cfg);
        view.setResult = false;
        view.tick += 1;
        Sleep(60);
        module.tick(ctx, view, cfg);
        ExpectTrue(module.holding(), "failed restore keeps holding before give-up");
        Sleep(1050);
        view.tick += 1;
        module.tick(ctx, view, cfg);
        ExpectFalse(module.holding(), "persistent restore failure gives up");
        ExpectFalse(ctx.ownership().holds(lc::game::Resource::Jump,
                                          lc::game::Owner::JumpReset),
                    "give-up releases jump ownership");
        ExpectTrue(ctx.moduleStatusJson().find("Failed to restore jump key") !=
                   std::string::npos,
                   "restore failure status stays visible");
    }

    // Randomize keeps zero delay immediate and jitters a nonzero delay within bounds.
    {
        lc::game::BridgeContext ctx;
        lc::game::JumpResetModule module;
        lc::SharedConfig cfg;
        cfg.jumpReset = true;
        cfg.jumpResetChance = 100;
        cfg.jumpResetRandomize = true;
        cfg.jumpResetDelayTicks = 0;
        FakeView view;
        ConfigureJumpResetView(view);
        TriggerJumpReset(module, ctx, view, cfg);
        ExpectTrue(module.holding(), "zero delay still jumps immediately when randomized");
        module.reset(ctx, view);

        cfg.jumpResetDelayTicks = 2;
        ConfigureJumpResetView(view);
        TriggerJumpReset(module, ctx, view, cfg);
        ExpectTrue(module.pending(), "randomized nonzero delay arms pending");
        view.tick += 1;
        module.tick(ctx, view, cfg);
        ExpectTrue(module.pending(), "randomized delay never fires before base delay");
        view.tick += 3;
        module.tick(ctx, view, cfg);
        ExpectTrue(module.holding(), "randomized delay fires within base plus jitter");
        module.reset(ctx, view);
    }
}

int main() {
    TestSpeedBridge();
    TestSpeedBridgeHoldingSneakOnly();
    TestSprintWTap();
    TestWTapModesAndSettings();
    TestJumpReset();
    if (g_failures != 0) {
        std::cerr << "movement_modules_tests: " << g_failures << " failure(s)"
                  << std::endl;
        return 1;
    }
    std::cout << "movement_modules_tests: all passed" << std::endl;
    return 0;
}
