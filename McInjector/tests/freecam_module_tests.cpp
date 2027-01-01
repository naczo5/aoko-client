// Native behavioral tests for FreecamModule (Ownership leases, competing owners,
// failed hook arming, auto-disable notifications, teardown) and config parsing.

#include "../src/main/cpp/modules/freecam.h"
#include "../src/main/cpp/transport/config_parse.h"

#include <cassert>
#include <cmath>
#include <cstdio>
#include <string>

namespace {

namespace lg = lc::game;

class FakeView : public lg::GameView {
public:
    lg::RuntimeFlags flags;
    lg::PlayerState player;
    int worldId = 7;
    float health = 20.0f;
    int hurtTime = 0;
    bool sneaking = false;

    lg::RuntimeFlags runtimeFlags() const override { return flags; }
    bool readPlayer(lg::PlayerState& out) override { out = player; return player.available; }
    bool readOnGround(bool&) override { return false; }
    bool readHurtTime(int& out) override { out = hurtTime; return true; }
    bool readPlayerTick(int&) override { return false; }
    bool readSprinting(bool&) override { return false; }
    bool isSolidBlockAt(double, double, double) override { return false; }
    bool hasUseCooldown() override { return false; }
    bool clearUseCooldown() override { return false; }
    bool clearMissDelay() override { return false; }
    int selectedSlot() override { return 0; }
    bool selectSlot(int) override { return false; }
    bool selectSlotField(int) override { return false; }
    bool readHotbarSlot(int, lg::ItemStackInfo&) override { return false; }
    bool readCrosshair(lg::CrosshairInfo&) override { return false; }
    bool readSneaking(bool& out) override { out = sneaking; return true; }
    bool readHealth(float& out) override { out = health; return true; }
    bool readMotion(lg::MotionState&) override { return false; }
    bool writeMotion(const lg::MotionState&) override { return false; }
    bool writeHurtTime(int) override { return false; }
    bool readFluidState(bool&, bool&) override { return false; }
    bool readWorldIdentity(int& out) override { out = worldId; return true; }
    bool findBestToolSlotForLookedBlock(int&) override { return false; }
    bool findBestWeaponSlot(int&) override { return false; }
    bool readBlockReachDistance(double&) override { return false; }
    bool readPartialTicks(float&) override { return false; }
    bool removePotionEffect(lg::PotionEffect) override { return false; }
    bool queryPotionEffect(lg::PotionEffect, lg::PotionEffectStatus&) override { return false; }
    bool armAntiDebuffFogHook() override { return false; }
    bool readLook(double&, double&) override { return false; }
    bool readBodyYaw(double&) override { return false; }
    bool writeLook(double, double, double) override { return false; }
    bool readSelectedSlot(int&) override { return false; }
    bool readBlockCell(int, int, int, int&) override { return false; }
    bool readCellEntitiesEmpty(int, int, int, bool&) override { return false; }
    bool prepareBlockInMappings() override { return false; }
    void resetBlockInMappings() override {}
    bool boundKeyDown(lg::BoundKey) override { return false; }
    bool rawKeyDown(lg::RawKey) override { return false; }
    bool setBoundKeyPressed(lg::BoundKey, bool) override { return false; }
    bool canSetBoundKey(lg::BoundKey) override { return false; }
    bool rightClickInput() override { return false; }
};

class FakeBackend : public lg::FreecamBackend {
public:
    bool armResult = true;
    std::string armReason;
    int thirdPersonView = 0;
    int enterCalls = 0;
    int activeCalls = 0;
    int exitCalls = 0;
    int resetCalls = 0;

    bool ensureArmed(std::string& outReason) override {
        if (!armResult) outReason = armReason;
        return armResult;
    }
    bool readThirdPersonView(int& outView) override {
        outView = thirdPersonView;
        return true;
    }
    void onEntered(const lc::freecam::FreecamPose&, const lc::freecam::FreecamConfig&) override {
        ++enterCalls;
    }
    void onActiveTick(const lc::freecam::FreecamPose&, const lc::freecam::FreecamConfig&) override {
        ++activeCalls;
    }
    void onExited() override { ++exitCalls; }
    void onReset(bool) override { ++resetCalls; }
};

FakeView MakeWorldView() {
    FakeView view;
    view.flags.mapped = true;
    view.flags.inWorld = true;
    view.player.available = true;
    view.player.positionValid = true;
    view.player.x = 5.0;
    view.player.y = 70.0;
    view.player.z = -3.0;
    view.player.eyeYValid = true;
    view.player.eyeY = 71.62;
    view.player.rotationValid = true;
    view.player.yaw = 90.0f;
    view.player.pitch = 15.0f;
    return view;
}

void TestOwnershipAndInteractToggle() {
    lg::BridgeContext ctx;
    lg::FreecamModule mod;
    FakeView view = MakeWorldView();
    FakeBackend backend;
    lc::SharedConfig cfg;

    cfg.freecam = true;
    cfg.freecamAllowInteract = false;
    mod.tick(ctx, view, backend, cfg);
    assert(mod.active());
    assert(backend.enterCalls == 1);
    assert(ctx.ownership().ownerOf(lg::Resource::Look) == lg::Owner::Freecam);
    assert(ctx.ownership().ownerOf(lg::Resource::Forward) == lg::Owner::Freecam);
    assert(ctx.ownership().ownerOf(lg::Resource::Jump) == lg::Owner::Freecam);
    assert(ctx.ownership().ownerOf(lg::Resource::Sneak) == lg::Owner::Freecam);
    assert(ctx.ownership().ownerOf(lg::Resource::Sprint) == lg::Owner::Freecam);
    assert(ctx.ownership().ownerOf(lg::Resource::Attack) == lg::Owner::Freecam);
    assert(ctx.ownership().ownerOf(lg::Resource::UseItem) == lg::Owner::Freecam);

    // Turning allowInteract on releases Attack & UseItem while keeping movement/look.
    cfg.freecamAllowInteract = true;
    mod.tick(ctx, view, backend, cfg);
    assert(backend.activeCalls == 1);
    assert(ctx.ownership().ownerOf(lg::Resource::Look) == lg::Owner::Freecam);
    assert(ctx.ownership().ownerOf(lg::Resource::Attack) == lg::Owner::None);
    assert(ctx.ownership().ownerOf(lg::Resource::UseItem) == lg::Owner::None);

    // Disabling releases every lease and notifies backend.
    cfg.freecam = false;
    mod.tick(ctx, view, backend, cfg);
    assert(!mod.active());
    assert(backend.exitCalls == 1);
    assert(ctx.ownership().ownerOf(lg::Resource::Look) == lg::Owner::None);
    assert(ctx.ownership().ownerOf(lg::Resource::Forward) == lg::Owner::None);
}

void TestCompetingOwnerAndFailedArm() {
    lg::BridgeContext ctx;
    lg::FreecamModule mod;
    FakeView view = MakeWorldView();
    FakeBackend backend;
    lc::SharedConfig cfg;

    // Competing owner holds Look before Freecam activates; Freecam does not steal it.
    assert(ctx.ownership().acquire(lg::Resource::Look, lg::Owner::BlockIn));
    cfg.freecam = true;
    mod.tick(ctx, view, backend, cfg);
    assert(mod.active());
    assert(ctx.ownership().ownerOf(lg::Resource::Look) == lg::Owner::BlockIn);
    assert(ctx.ownership().ownerOf(lg::Resource::Forward) == lg::Owner::Freecam);
    ctx.ownership().release(lg::Resource::Look, lg::Owner::BlockIn);

    // Once BlockIn releases Look, Freecam claims it on the next tick.
    mod.tick(ctx, view, backend, cfg);
    assert(ctx.ownership().ownerOf(lg::Resource::Look) == lg::Owner::Freecam);

    // Hook failure mid-session exits cleanly, releases leases, and reports status.
    backend.armResult = false;
    backend.armReason = "Camera hook lost";
    mod.tick(ctx, view, backend, cfg);
    assert(!mod.active());
    assert(backend.exitCalls == 1);
    assert(ctx.ownership().ownerOf(lg::Resource::Look) == lg::Owner::None);
    assert(ctx.moduleStatusJson().find("Camera hook lost") != std::string::npos);
}

void TestAutoDisableAndReset() {
    lg::BridgeContext ctx;
    lg::FreecamModule mod;
    FakeView view = MakeWorldView();
    FakeBackend backend;
    lc::SharedConfig cfg;
    cfg.freecam = true;
    cfg.freecamDisableOnDamage = true;

    mod.tick(ctx, view, backend, cfg);
    assert(mod.active());

    // Damage auto-exits, releases leases, sets status, and stays disarmed until toggled.
    view.hurtTime = 10;
    mod.tick(ctx, view, backend, cfg);
    assert(!mod.active());
    assert(backend.exitCalls == 1);
    assert(ctx.ownership().ownerOf(lg::Resource::Forward) == lg::Owner::None);
    assert(ctx.moduleStatusJson().find("damage") != std::string::npos);

    view.hurtTime = 0;
    mod.tick(ctx, view, backend, cfg);
    assert(!mod.active());

    // World-transition reset with preserveDisarm=true keeps the disarm latch.
    mod.reset(ctx, backend, true, false);
    assert(!mod.active());
    mod.tick(ctx, view, backend, cfg);
    assert(!mod.active());

    // Cycling off and back on re-arms.
    cfg.freecam = false;
    mod.tick(ctx, view, backend, cfg);
    cfg.freecam = true;
    mod.tick(ctx, view, backend, cfg);
    assert(mod.active());
    mod.reset(ctx, backend, false, false);
    assert(!mod.active());
    assert(backend.resetCalls == 2);
    assert(ctx.ownership().ownerOf(lg::Resource::Look) == lg::Owner::None);
    assert(ctx.moduleStatusJson().find("freecam") == std::string::npos);
}

void TestConfigParsingAndClamping() {
    lc::SharedConfig cfg;
    const std::string line =
        "{\"type\":\"config\",\"freecam\":true,\"freecamSpeed\":9.5,"
        "\"freecamStaySneaking\":false,\"freecamDisableOnDamage\":false,"
        "\"freecamAllowInteract\":true,\"freecamShowBody\":false,\"keybindFreecam\":70}";
    lc::SimpleJsonConfigReader reader(line);
    lc::transport::ApplySharedConfig(cfg, reader);
    assert(cfg.freecam);
    assert(std::fabs(cfg.freecamSpeed - 5.0f) < 1e-4f);
    assert(!cfg.freecamStaySneaking);
    assert(!cfg.freecamDisableOnDamage);
    assert(cfg.freecamAllowInteract);
    assert(!cfg.freecamShowBody);
    assert(cfg.keybindFreecam == 70);

    lc::SharedConfig lowCfg;
    const std::string lowLine = "{\"type\":\"config\",\"freecamSpeed\":-2.0}";
    lc::SimpleJsonConfigReader lowReader(lowLine);
    lc::transport::ApplySharedConfig(lowCfg, lowReader);
    assert(std::fabs(lowCfg.freecamSpeed - 0.2f) < 1e-4f);
    assert(lowCfg.freecamStaySneaking);
    assert(lowCfg.freecamDisableOnDamage);
    assert(!lowCfg.freecamAllowInteract);
    assert(lowCfg.freecamShowBody);
}

} // namespace

int main() {
    TestOwnershipAndInteractToggle();
    TestCompetingOwnerAndFailedArm();
    TestAutoDisableAndReset();
    TestConfigParsingAndClamping();
    std::printf("[freecam_module_tests] All tests passed.\n");
    return 0;
}
