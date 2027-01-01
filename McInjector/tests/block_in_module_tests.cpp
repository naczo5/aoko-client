#include <algorithm>
#include <cmath>
#include <iostream>
#include <string>
#include <vector>
#include "../src/main/cpp/modules/block_in.h"

#include "placement_view.h"

static int g_failures = 0;

static void ExpectTrue(bool value, const char* message) {
    if (!value) { std::cerr << "FAIL: " << message << std::endl; ++g_failures; }
}
static void ExpectFalse(bool value, const char* message) { ExpectTrue(!value, message); }
static void ExpectNear(double actual, double expected, const char* message, double tol = 1e-3) {
    if (std::fabs(actual - expected) > tol) {
        std::cerr << "FAIL: " << message << " (got " << actual << ", expected " << expected << ")" << std::endl;
        ++g_failures;
    }
}
static void SetupSimpleWorld(FakeView& view) {
    view.solids.clear(); view.entities.clear(); view.placedCells.clear(); view.selectedSlot_ = 0;
    view.player.x = 0.5; view.player.y = 64.0; view.player.z = 0.5; view.player.eyeY = 65.62;
    view.player.yaw = 0.0f; view.player.pitch = 0.0f;
    for (int i = 0; i < 9; ++i) view.hotbar[i] = lg::ItemStackInfo();
    view.hotbar[4] = CoverStack();
    view.markSolid(0, 63, 1); view.markSolid(1, 63, 0); view.markSolid(-1, 63, 0); view.markSolid(0, 63, -1);
}
struct Fixture {
    lg::BridgeContext ctx; lc::SharedConfig cfg; FakeView view; lg::BlockInModule module;
    bool simulateJump = false;
    int airTick = 0;
    int maxClicksPerTick; int lastClicks;
    Fixture() : maxClicksPerTick(0), lastClicks(0) { SetupSimpleWorld(view); cfg.blockInEnabled = true; }
    void Tick(int t, const lg::BlockInBusy& busy = lg::BlockInBusy()) {
        view.FlushPendingPlacements(t);
        if (simulateJump && (view.jumpPressed || airTick)) {
            const double eyeHeight = view.player.eyeY - view.player.y;
            const double rise[] = {0.42, 0.75, 1.00, 1.17, 1.25, 1.25, 1.18, 1.02, 0.8, 0.5, 0.12, 0};
            view.player.y = 64 + rise[airTick];
            view.player.eyeY = view.player.y + eyeHeight;
            airTick = (airTick + 1) % 12;
        }
        view.tick = t; module.tick(ctx, view, cfg, busy);
        const int delta = view.rightClickCalls - lastClicks;
        if (delta > maxClicksPerTick) maxClicksPerTick = delta;
        lastClicks = view.rightClickCalls;
    }
    void RunUntilInactive(int maxTicks) {
        for (int i = 0; i < maxTicks && module.active(); ++i) Tick(view.tick + 1);
    }
};
static bool HasStatus(lg::BridgeContext& ctx, const char* reason) {
    return ctx.moduleStatusJson().find(std::string("\"blockin\":\"") + reason + "\"") != std::string::npos;
}
static void ExpectNoBlockInOwnership(lg::BridgeContext& ctx, const char* message) {
    ExpectTrue(!ctx.ownership().holds(lg::Resource::Hotbar, lg::Owner::BlockIn) &&
               !ctx.ownership().holds(lg::Resource::UseItem, lg::Owner::BlockIn) &&
               !ctx.ownership().holds(lg::Resource::Look, lg::Owner::BlockIn) &&
               !ctx.ownership().holds(lg::Resource::Jump, lg::Owner::BlockIn), message);
}

static void TestArmAndNoAutoStart() {
    {
        Fixture f; f.cfg.blockInEnabled = false; f.Tick(10);
        ExpectTrue(f.view.selectFieldCalls == 0 && f.view.prepareMappingsCalls == 0 && !f.module.active() && f.ctx.moduleStatusJson() == "{}",
                   "disabled BlockIn has no demand, status or ownership");
        ExpectNoBlockInOwnership(f.ctx, "disabled BlockIn acquires no ownership");
    }
    {
        Fixture f; for (int t = 20; t <= 24; ++t) f.Tick(t);
        ExpectTrue(f.view.selectFieldCalls == 0 && f.view.writeLookCalls == 0 && f.view.rightClickCalls == 0 && !f.module.active() &&
                   f.ctx.moduleStatusJson() == "{}", "armed BlockIn does not auto-start without trigger request");
    }
    {
        Fixture f; f.cfg.blockInEnabled = false; f.module.requestRun(); f.Tick(30);
        f.cfg.blockInEnabled = true; f.Tick(31);
        ExpectTrue(!f.module.active() && f.view.selectFieldCalls == 0, "request while disabled is dropped without replay");
    }
    {
        Fixture f; const int walls[8][3] = { {0,64,1},{0,65,1},{1,64,0},{1,65,0},{-1,64,0},{-1,65,0},{0,64,-1},{0,65,-1} };
        for (int i = 0; i < 8; ++i) f.view.markSolid(walls[i][0], walls[i][1], walls[i][2]);
        f.view.markSolid(0, 66, 0); f.module.requestRun(); f.Tick(40);
        ExpectTrue(f.view.selectFieldCalls == 0 && f.view.writeLookCalls == 0 && f.view.rightClickCalls == 0 && !f.module.active() &&
                   f.ctx.moduleStatusJson() == "{}", "no-demand request performs no writes");
        ExpectNoBlockInOwnership(f.ctx, "no-demand request acquires no ownership");
    }
}

static void TestMappingAndBusy() {
    {
        Fixture f;
        auto lease = f.ctx.ownership().acquireLease(lg::Resource::Look, lg::Owner::KillAura);
        f.module.requestRun(); f.Tick(1);
        ExpectTrue(f.module.pending() && !f.module.active() && !f.view.selectFieldCalls,
                   "look conflict waits without changing slots");
        ExpectNoBlockInOwnership(f.ctx, "look conflict releases other resources");
    }
    {
        Fixture f;
        f.module.requestRun(); f.Tick(1); f.Tick(2); f.Tick(3);
        f.view.player.yaw = 77;
        f.RunUntilInactive(10);
        ExpectTrue(!f.module.active() && f.view.player.yaw == 77 && !f.view.rightClickCalls,
                   "manual camera turn stops aiming and survives cleanup");
    }
    {
        Fixture f; f.view.prepareMappings = false; f.module.requestRun(); f.Tick(50);
        ExpectTrue(HasStatus(f.ctx, "Missing Block In placement mappings") && !f.module.active() &&
                   f.view.selectFieldCalls == 0 && f.view.writeLookCalls == 0 && f.view.rightClickCalls == 0,
                   "mapping failure reports status and performs no writes");
        ExpectNoBlockInOwnership(f.ctx, "mapping failure acquires no ownership");
        f.Tick(51); ExpectTrue(HasStatus(f.ctx, "Missing Block In placement mappings"), "mapping failure status persists");
    }
    bool lg::BlockInBusy::*fields[] = {
        &lg::BlockInBusy::killAuraBlocking, &lg::BlockInBusy::autoRod, &lg::BlockInBusy::throwPot,
        &lg::BlockInBusy::autoHeal, &lg::BlockInBusy::autoTool, &lg::BlockInBusy::autoCrystal,
        &lg::BlockInBusy::autoCrystalPlacePending, &lg::BlockInBusy::anchorAura,
        &lg::BlockInBusy::autoTotem, &lg::BlockInBusy::autoMace };
    for (int i = 0; i < 10; ++i) {
        Fixture f; lg::BlockInBusy busy; busy.*fields[i] = true;
        ExpectTrue(busy.any(), "BlockInBusy flag reports any()");
        f.module.requestRun(); f.Tick(60, busy);
        ExpectTrue(f.view.selectFieldCalls == 0 && !f.module.active() && f.module.pending() &&
                   HasStatus(f.ctx, "Waiting for another action to finish"), "busy gate keeps trigger pending without writes");
        ExpectNoBlockInOwnership(f.ctx, "busy gate acquires no ownership");
    }
    {
        Fixture f; lg::BlockInBusy busy; busy.autoTool = true;
        f.module.requestRun(); f.Tick(70, busy);
        busy.autoTool = false; f.Tick(71, busy);
        ExpectTrue(f.module.active(), "pending trigger starts once busy owner clears");
    }
    for (int mode = 0; mode < 4; ++mode) {
        Fixture f; lg::BlockInBusy busy; busy.autoRod = true;
        f.module.requestRun(); f.Tick(80, busy);
        if (mode == 0) f.view.flags.screenOpen = true;
        else if (mode == 1) f.view.flags.focused = false;
        else if (mode == 2) f.view.flags.inWorld = false;
        else f.view.flags.worldTransitionActive = true;
        f.Tick(81, busy);
        ExpectTrue(!f.module.pending() && f.ctx.moduleStatusJson() == "{}",
                   "pending trigger dropped on condition change");
        f.view.flags = lg::RuntimeFlags(); f.view.flags.inWorld = true; f.view.flags.focused = true;
        busy.autoRod = false; f.Tick(82, busy);
        ExpectTrue(!f.module.active() && f.view.selectFieldCalls == 0, "dropped pending never replays");
    }
    {
        Fixture f; lg::BlockInBusy busy; busy.throwPot = true;
        f.module.requestRun(); f.Tick(90, busy);
        f.cfg.blockInEnabled = false; f.Tick(91, busy);
        ExpectTrue(!f.module.pending() && f.ctx.moduleStatusJson() == "{}",
                   "disable clears pending trigger and status");
        f.cfg.blockInEnabled = true; busy.throwPot = false; f.Tick(92, busy);
        ExpectFalse(f.module.active(), "disable-cleared pending never replays");
    }
}

static void TestRunRerunAndOwnership() {
    Fixture f; f.simulateJump = true; f.module.requestRun(); f.Tick(100);
    ExpectTrue(f.module.active() && f.view.selectedSlot_ == 4 && f.view.selectFieldCalls == 1 &&
               f.view.lastSelectField == 4 && !f.module.pending(),
               "requested run becomes active and selects cover slot");
    ExpectTrue(f.ctx.ownership().holds(lg::Resource::Hotbar, lg::Owner::BlockIn) &&
               f.ctx.ownership().holds(lg::Resource::UseItem, lg::Owner::BlockIn) &&
               !f.ctx.ownership().holds(lg::Resource::Jump, lg::Owner::BlockIn),
               "initial selection does not press jump");
    ExpectTrue(f.view.rightClickCalls == 0, "start tick writes no use before select settle");
    f.Tick(101); ExpectTrue(f.view.writeLookCalls >= 1 && f.view.rightClickCalls == 0,
                            "select settle overlaps aiming without right-clicking yet");
    f.Tick(102);
    ExpectTrue(f.view.writeLookCalls >= 1 && f.view.rightClickCalls == 0,
               "active run writes aim look without right-clicking yet");
    ExpectNear(f.view.lastWriteBodyYaw, f.view.lastWriteYaw, "aim look write mirrors body yaw");
    f.RunUntilInactive(250);
    ExpectFalse(f.module.active(), "run finishes after walls and restore settle");
    ExpectTrue(f.maxClicksPerTick <= 1, "at most one right-click per client tick");
    ExpectTrue(f.view.rightClickCalls == 10 && f.view.HasSolid(0, 66, 0),
               "walls, raised support and roof placed on flat ground");
    ExpectTrue(f.view.selectedSlot_ == 0 && f.view.selectFieldCalls == 2 && f.view.lastSelectField == 0,
               "run restores original slot");
    ExpectNear(blockin::WrapYaw(f.view.player.yaw), 0.0, "run restores original yaw");
    ExpectNear(f.view.player.pitch, 0.0, "run restores original pitch");
    ExpectNoBlockInOwnership(f.ctx, "run releases ownership on finish");
    ExpectTrue(f.ctx.moduleStatusJson() == "{}", "run clears status on finish");
    ExpectTrue(f.view.jumpInputCalls == 2 && !f.view.jumpPressed, "single jump released");
    SetupSimpleWorld(f.view); f.module.requestRun(); f.Tick(300);
    ExpectTrue(f.module.active() && f.view.selectedSlot_ == 4, "second request reruns without a done latch");
    f.module.reset(f.ctx, f.view);
    ExpectTrue(!f.module.active() && f.view.resetMappingsCalls >= 1,
               "reset clears rerun and drops cached mappings");
    ExpectNoBlockInOwnership(f.ctx, "reset releases ownership after rerun");
}

static void TestRoofEntityAndSolidSkips() {
    {
        Fixture f;
        // A stepped bed defense two cells away has a reachable side at roof height.
        for (int y = 64; y <= 66; ++y) f.view.markSolid(2, y, 0);
        f.view.markSolid(1, 64, 0);
        f.module.requestRun(); f.Tick(1); f.RunUntilInactive(250);
        ExpectTrue(f.view.HasSolid(1, 66, 0) && f.view.HasSolid(0, 66, 0) &&
                   f.view.jumpInputCalls == 0, "extend bed defense inward without jumping");
    }
    {
        Fixture f;
        f.view.markSolid(2, 67, 0);
        f.module.requestRun(); f.Tick(1); f.RunUntilInactive(250);
        ExpectTrue(f.view.placedCells.size() == 11 && f.view.HasSolid(2, 66, 0) &&
                   f.view.HasSolid(1, 66, 0) && f.view.HasSolid(0, 66, 0) &&
                   f.view.jumpInputCalls == 0, "build down and inward from high support");
    }
    {
        Fixture f;
        f.view.markSolid(2, 66, 0);
        f.view.markEntity(1, 66, 0);
        f.view.markSolid(0, 68, 0);
        f.module.requestRun(); f.Tick(1); f.RunUntilInactive(250);
        ExpectTrue(f.view.HasSolid(0, 67, 0) && f.view.HasSolid(0, 66, 0) &&
                   !f.view.HasSolid(1, 66, 0) && f.view.jumpInputCalls == 0,
                   "skip obstructed chain and use overhead support before jumping");
    }
    for (int quadrant = 0; quadrant < 4; ++quadrant) {
        {
            Fixture f;
            f.simulateJump = true;
            f.cfg.blockInDelayMs = 0;
            f.view.player.yaw = 36180.0f + 90.0f * quadrant;
            f.module.requestRun(); f.Tick(1); f.RunUntilInactive(250);
            ExpectTrue(f.view.HasSolid(0, 66, 0) && !f.module.active(),
                       "0ms roof closes from every starting quadrant");
            ExpectTrue(f.view.largestYawStep <= 180.001,
                       "0ms uses shortest-path yaw across seam");
        }
        {
            Fixture f;
            f.simulateJump = true;
            f.cfg.blockInDelayMs = 200;
            f.view.player.yaw = 36180.0f + 90.0f * quadrant;
            f.module.requestRun(); f.Tick(1); f.RunUntilInactive(250);
            ExpectTrue(f.view.HasSolid(0, 66, 0) && !f.module.active(),
                       "200ms roof closes from every starting quadrant");
            ExpectTrue(f.view.largestYawStep <= 45.001,
                       "no yaw snap across seam or during normal restoration");
        }
    }
    {
        Fixture f;
        auto lease = f.ctx.ownership().acquireLease(lg::Resource::Jump, lg::Owner::JumpReset);
        f.module.requestRun(); f.Tick(1); f.RunUntilInactive(250);
        ExpectTrue(f.view.jumpInputCalls == 0 && f.view.placedCells.size() == 8,
                   "competing jump owner keeps walls only");
    }
    {
        // A transient Jump Reset lease clears before BlockIn gives up the roof,
        // and BlockIn waits for the jump to land before attempting it.
        Fixture f; f.simulateJump = true;
        auto lease = f.ctx.ownership().acquireLease(lg::Resource::Jump, lg::Owner::JumpReset);
        f.module.requestRun(); f.Tick(1);
        int guard = 0;
        while (f.view.placedCells.size() < 8 && f.module.active() && guard++ < 250) {
            f.Tick(f.view.tick + 1);
        }
        ExpectTrue(f.view.placedCells.size() == 8, "walls finish while Jump Reset owns Jump");
        f.view.player.y = 65.0;
        f.view.player.eyeY = 66.62;
        lease.release();
        for (int i = 0; i < 5 && f.module.active(); ++i) f.Tick(f.view.tick + 1);
        ExpectTrue(f.module.active() && !f.view.jumpPressed,
                   "BlockIn waits while landing after foreign jump");
        f.view.player.y = 64.0;
        f.view.player.eyeY = 65.62;
        f.RunUntilInactive(250);
        ExpectTrue(f.view.HasSolid(0, 66, 0) && !f.module.active(),
                   "roof completes after transient Jump Reset lease releases and lands");
        ExpectNoBlockInOwnership(f.ctx, "transient lease run releases ownership");
    }
    {
        Fixture f; f.module.requestRun(); f.Tick(1);
        while (!f.view.jumpPressed && f.view.tick < 250) f.Tick(f.view.tick + 1);
        ExpectTrue(f.view.jumpPressed, "roof pulse starts");
        f.module.requestRun(); f.Tick(f.view.tick + 1); f.RunUntilInactive(5);
        ExpectFalse(f.view.jumpPressed, "cancel releases jump");
        ExpectNoBlockInOwnership(f.ctx, "cancel releases roof ownership");
    }
    {
        Fixture f; f.view.markSolid(1, 66, 0); f.module.requestRun(); f.Tick(400); f.RunUntilInactive(300);
        ExpectTrue(f.view.placedCells.size() == 9, "roof plus eight wall blocks placed");
        if (!f.view.placedCells.empty())
            ExpectTrue(f.view.placedCells[0].x == 0 && f.view.placedCells[0].y == 66 &&
                       f.view.placedCells[0].z == 0, "roof places the above-head seed first");
        ExpectTrue(f.view.jumpInputCalls == 0 && !f.view.jumpPressed, "roof placement never uses Jump input");
        ExpectNoBlockInOwnership(f.ctx, "roof run releases ownership");
    }
    {
        Fixture f; f.view.markEntity(0, 64, 1); f.module.requestRun(); f.Tick(500); f.RunUntilInactive(300);
        ExpectTrue(f.view.placedCells.size() == 6, "entity blocked feet and dependent head skipped");
        for (size_t i = 0; i < f.view.placedCells.size(); ++i)
            ExpectFalse(f.view.placedCells[i].x == 0 && f.view.placedCells[i].z == 1,
                        "no placement into entity-blocked column");
    }
}

static void TestDelayCooldownAndUnconfirmedPlacement() {
    const int delays[3] = { 0, 50, 200 };
    for (int i = 0; i < 3; ++i) {
        Fixture f; f.cfg.blockInDelayMs = delays[i];
        f.module.requestRun(); f.Tick(600 + i * 100); f.RunUntilInactive(300);
        ExpectTrue(f.view.rightClickCalls == 8 && f.view.placedCells.size() == 8,
                   "configured delay completes the wall plan");
        if (delays[i] < 200)
            ExpectTrue(f.view.clearUseCooldownCalls >= f.view.rightClickCalls,
                       "delay below 200ms clears use cooldown before use");
        else
            ExpectTrue(f.view.clearUseCooldownCalls == 0, "delay 200ms leaves use cooldown alone");
    }
    {
        Fixture f; f.cfg.blockInDelayMs = 0; f.view.failPlacementsRemaining = 1;
        f.module.requestRun(); f.Tick(900); f.RunUntilInactive(300);
        ExpectTrue(f.view.rightClickCalls == 7 && f.view.placedCells.size() == 6,
                   "unconfirmed click does not abort remaining columns");
        ExpectNoBlockInOwnership(f.ctx, "unconfirmed run still restores ownership");
    }
}

static void TestCancelDisableResetAndBodyYaw() {
    {
        Fixture f; f.module.requestRun(); f.Tick(1000); f.Tick(1001); f.Tick(1002);
        ExpectTrue(f.module.active() && f.view.selectedSlot_ == 4 && f.view.writeLookCalls >= 1, "active run ready for second-press cancel");
        f.module.requestRun(); f.Tick(1003);
        ExpectTrue(f.view.selectedSlot_ == 0 && f.view.lastSelectField == 0 && std::fabs(f.view.player.yaw) < 1e-3 &&
                   std::fabs(f.view.player.pitch) < 1e-3, "second press restores slot and look");
        ExpectTrue(f.module.active(), "cancel holds active through restore settle");
        f.Tick(1004);
        ExpectTrue(!f.module.active() && f.ctx.moduleStatusJson() == "{}", "cancel finishes after restore settle and clears status");
        ExpectNoBlockInOwnership(f.ctx, "cancel releases ownership");
    }
    {
        Fixture f; f.module.requestRun(); f.Tick(1100); f.Tick(1101); f.Tick(1102);
        f.cfg.blockInEnabled = false; f.Tick(1103);
        ExpectTrue(f.view.selectedSlot_ == 0 && f.module.active(), "disable during active run restores slot and enters restore");
        f.Tick(1104);
        ExpectTrue(!f.module.active() && f.ctx.moduleStatusJson() == "{}", "disable finishes run after restore settle");
        ExpectNoBlockInOwnership(f.ctx, "disable releases ownership on finish");
    }
    {
        Fixture f; f.module.requestRun(); f.Tick(1200); f.Tick(1201); f.Tick(1202);
        ExpectTrue(f.module.active() && f.view.writeLookCalls >= 1, "run before mismatch reset");
        f.view.player.yaw = 33.0f; f.view.player.pitch = 11.0f; f.view.selectedSlot_ = 7;
        f.module.reset(f.ctx, f.view);
        ExpectTrue(f.view.selectFieldCalls == 1 && !f.module.active(), "mismatch reset clears active");
        ExpectNear(f.view.player.yaw, 33.0, "reset does not clobber a turned yaw");
        ExpectNear(f.view.player.pitch, 11.0, "reset does not clobber a turned pitch");
        ExpectNoBlockInOwnership(f.ctx, "mismatch reset releases ownership");
    }
    {
        Fixture f; lg::BlockInBusy busy; busy.autoTool = true;
        f.module.requestRun(); f.Tick(1300, busy);
        ExpectTrue(f.module.pending(), "pending before clearState");
        f.module.clearState(f.ctx);
        ExpectTrue(!f.module.active() && !f.module.pending() && f.ctx.moduleStatusJson() == "{}", "clearState clears pending state and status");
        busy.autoTool = false; f.Tick(1301, busy);
        ExpectFalse(f.module.active(), "clearState pending trigger never replays");
        f.module.requestRun(); f.module.reset(f.ctx, f.view); f.Tick(1302, busy);
        ExpectFalse(f.module.active(), "reset clears an unconsumed request");
    }
    for (int mode = 0; mode < 2; ++mode) {
        const bool bodyYawSupported = mode == 1;
        Fixture f; f.view.selectedSlot_ = 4;
        f.view.player.yaw = 12.5f; f.view.player.pitch = -3.25f;
        f.view.bodyYawReadOk = bodyYawSupported; f.view.bodyYawValue = 140.0;
        f.module.requestRun(); f.Tick(1400); f.Tick(1401);
        ExpectTrue(f.view.writeLookCalls >= 1, "body yaw run writes aim look");
        f.module.reset(f.ctx, f.view);
        ExpectNear(f.view.lastWriteYaw, 12.5, "reset restores original yaw");
        ExpectNear(f.view.lastWritePitch, -3.25, "reset restores original pitch");
        ExpectNear(f.view.lastWriteBodyYaw, bodyYawSupported ? 140.0 : 12.5, "reset restores saved or fallback body yaw");
    }
}

static void TestCancelPendingDisable() {
    {
        Fixture f; f.cfg.blockInEnabled = false;
        f.module.requestRun();
        f.module.cancelPending(f.ctx);
        ExpectFalse(f.module.pending(), "cancelPending clears a queued socket request");
        f.cfg.blockInEnabled = true; f.Tick(1600);
        ExpectFalse(f.module.active(), "disabled cancelPending request never replays after enable");
        ExpectTrue(f.view.selectFieldCalls == 0 && f.view.writeLookCalls == 0 && f.view.rightClickCalls == 0,
                   "cancelled pending request performs no writes");
        ExpectTrue(f.ctx.moduleStatusJson() == "{}", "cancelled pending leaves no status");
    }
    {
        Fixture f; lg::BlockInBusy busy; busy.autoTool = true;
        f.module.requestRun(); f.Tick(1610, busy);
        ExpectTrue(f.module.pending() && HasStatus(f.ctx, "Waiting for another action to finish"),
                   "pending wait before cancel");
        f.module.cancelPending(f.ctx);
        ExpectFalse(f.module.pending(), "cancelPending clears a busy-waiting trigger");
        ExpectTrue(f.ctx.moduleStatusJson() == "{}", "cancelPending clears idle waiting status");
        busy.autoTool = false; f.Tick(1611, busy);
        ExpectFalse(f.module.active(), "cancelled busy-wait trigger never starts");
        ExpectTrue(f.view.selectFieldCalls == 0 && f.view.writeLookCalls == 0 && f.view.rightClickCalls == 0,
                   "cancelled busy-wait trigger performs no writes");
    }
    {
        // Socket-thread disable equivalent: cancelPending while idle, without a
        // tick running during the disabled window, then re-enable and tick.
        Fixture f; f.module.requestRun();
        f.cfg.blockInEnabled = false;
        f.module.cancelPending(f.ctx);
        f.module.requestRun(); // a second press that must also be rejected/cleared
        f.module.cancelPending(f.ctx);
        f.cfg.blockInEnabled = true; f.Tick(1620); f.Tick(1621);
        ExpectFalse(f.module.active(), "no stale trigger survives a tick-less disable window");
        ExpectTrue(f.view.selectFieldCalls == 0 && f.view.rightClickCalls == 0,
                   "tick-less disable window performs no BlockIn writes");
    }
    {
        // cancelPending must not disturb an active run's ownership or restore.
        Fixture f; f.module.requestRun(); f.Tick(1630); f.Tick(1631); f.Tick(1632);
        ExpectTrue(f.module.active() &&
                   f.ctx.ownership().holds(lg::Resource::Hotbar, lg::Owner::BlockIn) &&
                   f.ctx.ownership().holds(lg::Resource::UseItem, lg::Owner::BlockIn),
                   "active run owns resources before cancelPending");
        f.module.cancelPending(f.ctx);
        ExpectTrue(f.module.active(), "cancelPending leaves an active run active");
        ExpectTrue(f.ctx.ownership().holds(lg::Resource::Hotbar, lg::Owner::BlockIn) &&
                   f.ctx.ownership().holds(lg::Resource::UseItem, lg::Owner::BlockIn),
                   "cancelPending leaves active ownership intact");
        f.RunUntilInactive(250);
        ExpectFalse(f.module.active(), "active run still finishes after cancelPending");
        ExpectNoBlockInOwnership(f.ctx, "cancelPending active run releases ownership");
    }
    {
        // Disable during an active run still restores slot/look through the
        // worker tick even if a cancelPending landed from the socket thread.
        Fixture f; f.module.requestRun(); f.Tick(1640); f.Tick(1641); f.Tick(1642);
        ExpectTrue(f.module.active() && f.view.selectedSlot_ == 4, "active run before socket disable");
        f.module.cancelPending(f.ctx);
        f.cfg.blockInEnabled = false;
        f.Tick(1643);
        ExpectTrue(f.view.selectedSlot_ == 0 && f.module.active(),
                   "socket disable + tick restores slot and enters restore");
        f.Tick(1644);
        ExpectFalse(f.module.active(), "socket disable finishes restoration");
        ExpectNoBlockInOwnership(f.ctx, "socket disable releases ownership");
    }
}

static void TestStaleCrosshairLobbyDoesNotLoop() {
    Fixture f; f.cfg.blockInDelayMs = 0; f.view.forceStaleCrosshair = true;
    f.module.requestRun(); f.Tick(1500);
    int ticks = 1;
    while (f.module.active() && ticks < 200) { f.Tick(f.view.tick + 1); ++ticks; }
    ExpectTrue(!f.module.active() && ticks < 200 && f.view.rightClickCalls == 0, "stale crosshair never clicks a mismatched face or loops");
    ExpectNoBlockInOwnership(f.ctx, "stale crosshair run releases ownership");
}

static void TestZeroDelaySpeedAndCrosshairCatchup() {
    {
        Fixture f; f.cfg.blockInDelayMs = 0; f.view.markSolid(1, 66, 0);
        f.module.requestRun(); f.Tick(10);
        int ticks = 0;
        while (f.module.active() && ticks < 100) { f.Tick(f.view.tick + 1); ++ticks; }
        ExpectTrue(!f.module.active() && f.view.placedCells.size() == 9 && ticks <= 13,
                   "0ms roof plus walls finishes at one block per tick after slot select");
    }
    {
        Fixture f; f.cfg.blockInDelayMs = 0; f.view.selectedSlot_ = 4; f.view.markSolid(1, 66, 0);
        f.module.requestRun(); f.Tick(10);
        int ticks = 0;
        while (f.module.active() && ticks < 100) { f.Tick(f.view.tick + 1); ++ticks; }
        ExpectTrue(!f.module.active() && f.view.placedCells.size() == 9 && ticks <= 10,
                   "0ms roof plus walls without slot swap places on the start tick");
        ExpectTrue(f.maxClicksPerTick <= 1, "fast same-tick start still clicks at most once per tick");
    }
    {
        Fixture f; f.cfg.blockInDelayMs = 0; f.simulateJump = true;
        f.module.requestRun(); f.Tick(10);
        int ticks = 0;
        while (f.module.active() && ticks < 100) { f.Tick(f.view.tick + 1); ++ticks; }
        ExpectTrue(!f.module.active() && f.view.HasSolid(0, 66, 0) && f.view.placedCells.size() == 10 && ticks <= 25,
                   "0ms flat ground with jump closes roof without wasted ticks");
    }
    {
        // First poll after writeLook sees a stale crosshair; second poll in the
        // same player tick catches up and places without retrying or advancing.
        Fixture f; f.cfg.blockInDelayMs = 0; f.view.selectedSlot_ = 4;
        f.view.forceStaleCrosshair = true;
        f.module.requestRun(); f.Tick(50);
        ExpectTrue(f.module.active() && f.view.rightClickCalls == 0,
                   "stale crosshair defers click instead of clicking wrong face");
        f.view.forceStaleCrosshair = false;
        f.Tick(50);
        ExpectTrue(f.view.rightClickCalls == 1 && f.view.placedCells.size() == 1,
                   "same-tick poll clicks once live crosshair catches up");
        f.Tick(50);
        ExpectTrue(f.view.rightClickCalls == 1,
                   "same-tick poll never clicks twice in one tick");
        f.RunUntilInactive(40);
        ExpectTrue(!f.module.active() && f.view.placedCells.size() == 8,
                   "run finishes cleanly after same-tick crosshair catchup");
    }
    {
        // Exact kCrosshairWaitTicks retry cadence: waits ticks t and t+1,
        // retries on t+2 without clicking mismatched faces.
        Fixture f; f.cfg.blockInDelayMs = 0; f.view.selectedSlot_ = 4;
        f.view.forceStaleCrosshair = true;
        f.module.requestRun(); f.Tick(60);
        const int initialWrites = f.view.writeLookCalls;
        f.Tick(61);
        ExpectTrue(f.view.writeLookCalls == initialWrites && f.view.rightClickCalls == 0,
                   "crosshair wait holds the same aim point for tick+1");
        f.Tick(62);
        ExpectTrue(f.view.rightClickCalls == 0,
                   "crosshair wait retries at tick+2 without clicking");
        f.RunUntilInactive(80);
        ExpectTrue(!f.module.active() && f.view.rightClickCalls == 0,
                   "bounded stale crosshair retries exit cleanly");
    }
}

static void TestReviewRegressions() {
    // Finding #1 & #2: async SendInput lagging past lastUseTick + 1 must not
    // skip dependent head blocks, overwrite look on lastUseTick + 1, or snap
    // slot/look back on the final block before the queued click lands.
    const int lagDelays[2] = { 0, 200 };
    for (int i = 0; i < 2; ++i) {
        Fixture f; f.cfg.blockInDelayMs = lagDelays[i];
        f.view.placementLagTicks = 2; // not solid on t+1, lands on t+2
        auto jumpLease = f.ctx.ownership().acquireLease(lg::Resource::Jump, lg::Owner::JumpReset);
        f.module.requestRun(); f.Tick(100);
        int writesAfterClick = -1;
        bool heldLookAndSlotOnLagTick = true;
        int clickTick = -1;
        int lastClickCount = 0;
        for (int s = 0; s < 120 && f.module.active(); ++s) {
            f.Tick(f.view.tick + 1);
            if (f.view.rightClickCalls > lastClickCount) {
                lastClickCount = f.view.rightClickCalls;
                clickTick = f.view.tick;
                writesAfterClick = f.view.writeLookCalls;
            } else if (clickTick >= 0 && f.view.tick == clickTick + 1) {
                if (f.view.writeLookCalls != writesAfterClick || f.view.selectedSlot_ != 4) {
                    heldLookAndSlotOnLagTick = false;
                }
            }
        }
        ExpectTrue(!f.module.active() && f.view.placedCells.size() == 8,
                   "lagged placement completes all 8 walls without skipping head blocks");
        ExpectTrue(heldLookAndSlotOnLagTick,
                   "look and slot stay held on lastUseTick+1 until placement confirms");
        ExpectNoBlockInOwnership(f.ctx, "lagged placement releases ownership");
    }
    // 100-199 ms tier caps turns at 90 degrees/tick and completes all walls.
    {
        Fixture f; f.cfg.blockInDelayMs = 100;
        auto jumpLease = f.ctx.ownership().acquireLease(lg::Resource::Jump, lg::Owner::JumpReset);
        f.module.requestRun(); f.Tick(200); f.RunUntilInactive(120);
        ExpectTrue(!f.module.active() && f.view.placedCells.size() == 8,
                   "100ms tier finishes all 8 wall blocks");
        ExpectTrue(f.view.largestYawStep <= 90.001,
                   "100ms tier caps yaw step at 90 degrees/tick");
        ExpectTrue(f.view.clearUseCooldownCalls >= f.view.rightClickCalls,
                   "100ms tier clears vanilla use cooldown");
    }
    // Finding #4: skipping roof edge without clicking must not pre-aim at empty
    // air for the roof cap during descent.
    {
        Fixture f; f.cfg.blockInDelayMs = 0; f.simulateJump = true;
        f.module.requestRun(); f.Tick(300);
        while (f.module.active() && f.view.placedCells.size() < 8 && f.view.tick < 400) {
            f.Tick(f.view.tick + 1);
        }
        f.view.forceStaleCrosshair = true;
        bool restoredWhileAirborne = false;
        for (int i = 0; i < 40 && f.module.active(); ++i) {
            f.Tick(f.view.tick + 1);
            if (!f.module.active() && f.view.player.y > 64.0) {
                restoredWhileAirborne = true;
            }
        }
        ExpectTrue(!f.module.active() && !f.view.HasSolid(0, 66, 0) && restoredWhileAirborne,
                   "skipped roof edge restores immediately while airborne without pre-aiming cap");
        ExpectNoBlockInOwnership(f.ctx, "skipped roof edge releases ownership");
    }
    // Finding #5: off-center sneaking eye height still closes the roof.
    {
        Fixture f; f.cfg.blockInDelayMs = 0; f.simulateJump = true;
        f.view.player.z = 0.62;
        f.view.player.eyeY = f.view.player.y + 1.27;
        f.module.requestRun(); f.Tick(500); f.RunUntilInactive(80);
        ExpectTrue(!f.module.active() && f.view.HasSolid(0, 66, 0),
                   "off-center roof jump closes cleanly");
    }
    // Finding #6: selectSlotField failure cleans up cleanly via finishRun.
    {
        Fixture f; f.view.failSelectSlotField = true;
        f.module.requestRun(); f.Tick(600);
        ExpectTrue(!f.module.active() && HasStatus(f.ctx, "Cover block selection failed"),
                   "selectSlotField failure reports status and clears active");
        ExpectNoBlockInOwnership(f.ctx, "selectSlotField failure releases ownership");
        f.view.failSelectSlotField = false;
        f.module.requestRun(); f.Tick(601);
        ExpectTrue(f.module.active() && f.view.selectedSlot_ == 4,
                   "subsequent run succeeds after selectSlotField failure");
    }
    // Finding #7: restoreBodyYaw stays unwrapped near restoreYaw across 360° drift.
    {
        Fixture f; f.cfg.blockInDelayMs = 0; f.view.selectedSlot_ = 4;
        f.view.bodyYawReadOk = true; f.view.bodyYawValue = 140.0;
        f.view.player.yaw = 36180.0f;
        f.module.requestRun(); f.Tick(700);
        f.module.reset(f.ctx, f.view);
        ExpectTrue(std::fabs(f.view.lastWriteYaw - f.view.lastWriteBodyYaw) <= 180.001,
                   "restored bodyYaw stays continuous with restored yaw");
    }
}

int main() {
    TestArmAndNoAutoStart(); TestMappingAndBusy(); TestRunRerunAndOwnership();
    TestRoofEntityAndSolidSkips(); TestDelayCooldownAndUnconfirmedPlacement();
    TestCancelDisableResetAndBodyYaw(); TestCancelPendingDisable();
    TestStaleCrosshairLobbyDoesNotLoop(); TestZeroDelaySpeedAndCrosshairCatchup();
    TestReviewRegressions();
    if (g_failures != 0) {
        std::cerr << "block_in_module_tests: " << g_failures << " failure(s)" << std::endl;
        return 1;
    }
    std::cout << "block_in_module_tests: all passed" << std::endl;
    return 0;
}
