// Native unit tests for NoJumpDelayModule and FullbrightModule.

#include "../src/main/cpp/modules/no_jump_delay.h"
#include "../src/main/cpp/modules/fullbright.h"
#include "../src/main/cpp/modules/module_host.h"
#include "../src/main/cpp/transport/config_parse.h"

#include <cassert>
#include <cmath>
#include <cstdio>

namespace {

namespace lg = lc::game;

class FakeView : public lg::GameView {
public:
    lg::RuntimeFlags flags;
    bool jumpMapped = true;
    int clearJumpCalls = 0;
    bool clearJumpResult = true;

    bool gammaMapped = true;
    float gamma = 1.0f;
    bool writeGammaResult = true;
    int writeGammaCalls = 0;

    lg::RuntimeFlags runtimeFlags() const override { return flags; }
    bool readPlayer(lg::PlayerState&) override { return false; }
    bool readOnGround(bool&) override { return false; }
    bool readHurtTime(int&) override { return false; }
    bool readPlayerTick(int&) override { return false; }
    bool readSprinting(bool&) override { return false; }
    bool isSolidBlockAt(double, double, double) override { return false; }
    bool hasUseCooldown() override { return false; }
    bool clearUseCooldown() override { return false; }
    bool clearMissDelay() override { return false; }

    bool hasJumpCooldown() override { return jumpMapped; }
    bool clearJumpCooldown() override {
        ++clearJumpCalls;
        return clearJumpResult;
    }

    bool readGamma(float& out) override {
        if (!gammaMapped) return false;
        out = gamma;
        return true;
    }
    bool writeGamma(float value) override {
        if (!gammaMapped || !writeGammaResult) return false;
        ++writeGammaCalls;
        gamma = value;
        return true;
    }

    int selectedSlot() override { return 0; }
    bool selectSlot(int) override { return false; }
    bool selectSlotField(int) override { return false; }
    bool readHotbarSlot(int, lg::ItemStackInfo&) override { return false; }
    bool readCrosshair(lg::CrosshairInfo&) override { return false; }
    bool readSneaking(bool&) override { return false; }
    bool readHealth(float&) override { return false; }
    bool readMotion(lg::MotionState&) override { return false; }
    bool writeMotion(const lg::MotionState&) override { return false; }
    bool writeHurtTime(int) override { return false; }
    bool readFluidState(bool&, bool&) override { return false; }
    bool readWorldIdentity(int&) override { return false; }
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

static bool Near(float a, float b, float eps = 0.01f) {
    return std::fabs(a - b) <= eps;
}

void TestNoJumpDelayNormalAndGuards() {
    lg::BridgeContext ctx;
    lg::NoJumpDelayModule mod;
    FakeView view;
    lc::SharedConfig cfg;

    view.flags.mapped = true;
    view.flags.inWorld = true;
    view.flags.screenOpen = false;

    // Disabled: no writes, status cleared.
    mod.tick(ctx, view, cfg);
    assert(view.clearJumpCalls == 0);

    // Enabled in world: clears jump cooldown.
    cfg.noJumpDelay = true;
    mod.tick(ctx, view, cfg);
    assert(view.clearJumpCalls == 1);

    // Screen open: never writes.
    view.flags.screenOpen = true;
    mod.tick(ctx, view, cfg);
    assert(view.clearJumpCalls == 1);

    // Not in world: never writes.
    view.flags.screenOpen = false;
    view.flags.inWorld = false;
    mod.tick(ctx, view, cfg);
    assert(view.clearJumpCalls == 1);

    // Unmapped: fail-open with status message and zero writes.
    view.flags.inWorld = true;
    view.jumpMapped = false;
    mod.tick(ctx, view, cfg);
    assert(view.clearJumpCalls == 1);
    assert(ctx.moduleStatusJson().find("nojumpdelay") != std::string::npos);

    // Disable clears status.
    cfg.noJumpDelay = false;
    mod.tick(ctx, view, cfg);
    assert(ctx.moduleStatusJson().find("nojumpdelay") == std::string::npos);
}

void TestFullbrightRampAndRestore() {
    lg::BridgeContext ctx;
    lg::FullbrightModule mod;
    FakeView view;
    lc::SharedConfig cfg;

    view.flags.mapped = true;
    view.flags.inWorld = true;
    view.gamma = 0.5f;

    cfg.fullbright = true;
    unsigned int t = 1000;
    mod.tick(ctx, view, cfg, t);
    assert(mod.active());
    assert(Near(view.gamma, 0.5f));

    // Step forward 200ms -> +2.0 gamma (2.5).
    t += 200;
    mod.tick(ctx, view, cfg, t);
    assert(Near(view.gamma, 2.5f));

    // Ramp all the way up to 15.0.
    for (int i = 0; i < 10; ++i) {
        t += 200;
        mod.tick(ctx, view, cfg, t);
    }
    assert(Near(view.gamma, 15.0f));

    // External reset while enabled re-applies target.
    view.gamma = 1.0f;
    t += 25;
    mod.tick(ctx, view, cfg, t);
    assert(Near(view.gamma, 15.0f));

    // Disable ramps down and restores saved 0.5.
    cfg.fullbright = false;
    for (int i = 0; i < 15; ++i) {
        t += 200;
        mod.tick(ctx, view, cfg, t);
    }
    assert(!mod.active());
    assert(Near(view.gamma, 0.5f));
}

void TestFullbrightManualEditWinsAndReset() {
    lg::BridgeContext ctx;
    lg::FullbrightModule mod;
    FakeView view;
    lc::SharedConfig cfg;

    view.flags.mapped = true;
    view.flags.inWorld = true;
    view.gamma = 0.2f;

    cfg.fullbright = true;
    unsigned int t = 2000;
    mod.tick(ctx, view, cfg, t);
    t += 200;
    mod.tick(ctx, view, cfg, t);
    assert(Near(view.gamma, 2.2f));

    // User manually sets gamma to 0.8 before disabling.
    view.gamma = 0.8f;
    cfg.fullbright = false;
    t += 25;
    mod.tick(ctx, view, cfg, t);
    assert(!mod.active());
    assert(Near(view.gamma, 0.8f));

    // Reset restores immediately when gamma still matches owned value.
    cfg.fullbright = true;
    mod.tick(ctx, view, cfg, t);
    t += 200;
    mod.tick(ctx, view, cfg, t);
    assert(mod.active());
    assert(Near(view.gamma, 2.8f));
    mod.reset(ctx, view);
    assert(!mod.active());
    assert(Near(view.gamma, 0.8f));
}

void TestFullbrightMissingMapping() {
    lg::BridgeContext ctx;
    lg::FullbrightModule mod;
    FakeView view;
    lc::SharedConfig cfg;

    view.flags.mapped = true;
    view.gammaMapped = false;
    cfg.fullbright = true;
    mod.tick(ctx, view, cfg, 100);
    assert(!mod.active());
    assert(ctx.moduleStatusJson().find("fullbright") != std::string::npos);
}

void TestSharedModuleHostLifecycle() {
    lg::BridgeContext ctx;
    lg::SharedModuleHost host;
    FakeView view;
    lc::SharedConfig cfg;

    view.flags.mapped = true;
    view.flags.inWorld = true;
    view.jumpMapped = false;
    view.gamma = 0.4f;

    cfg.noJumpDelay = true;
    cfg.fullbright = true;
    unsigned int t = 5000;
    assert(host.needsTick(cfg, t));
    host.tick(ctx, view, cfg, t);
    assert(host.hasActiveWork());
    assert(ctx.moduleStatusJson().find("nojumpdelay") != std::string::npos);

    // Ramp up gamma via host.
    t += 200;
    host.tick(ctx, view, cfg, t);
    assert(Near(view.gamma, 2.4f));

    // Disable on disconnect forces one cleanup pass that clears NoJumpDelay status
    // and starts unwinding Fullbright.
    cfg.clutchEnabled = true;
    host.disableOnDisconnect(cfg);
    assert(!cfg.clutchEnabled);
    assert(!cfg.fullbright);
    assert(!cfg.noJumpDelay);
    assert(host.needsTick(cfg, t + 1));
    host.tick(ctx, view, cfg, t + 25);
    assert(ctx.moduleStatusJson().find("nojumpdelay") == std::string::npos);

    // Sleep deadline tightens while Fullbright is still unwinding.
    unsigned int sleepMs = 50;
    host.considerSleep(&sleepMs, t + 25, cfg);
    assert(sleepMs <= 25);

    // resetAll restores gamma immediately and clears active work.
    host.resetAll(ctx, view);
    assert(!host.hasActiveWork());
    assert(Near(view.gamma, 0.4f));
}

void TestThrowpotConfig() {
    lc::SharedConfig cfg;
    const std::string line = R"({"throwpotMode":2,"throwpotMaxThrows":0,"throwpotIntervalTicks":12,"throwpotRequireLookDown":true})";
    lc::transport::ApplySharedConfig(cfg, lc::SimpleJsonConfigReader(line));
    assert(cfg.throwpotMode == 2 && cfg.throwpotMaxThrows == 1 && cfg.throwpotIntervalTicks == 10 &&
           cfg.throwpotRequireLookDown);
    const std::string defaults = "{}";
    lc::transport::ApplySharedConfig(cfg, lc::SimpleJsonConfigReader(defaults));
    assert(cfg.throwpotMode == 1 && cfg.throwpotMaxThrows == 9 && cfg.throwpotIntervalTicks == 4 &&
           !cfg.throwpotRequireLookDown);
}

void TestAutoRodConfig() {
    const std::string line =
        "{\"autoRodSkipOnEntity\":true,\"autoRodSwitchToWeapon\":true,"
        "\"autoRodAdaptiveExtension\":true,\"autoRodReleaseOnHitMiss\":true,\"autoRodProjectileMode\":2,"
        "\"autoRodDelayVariation\":10,\"autoRodCastDelayTicks\":-1}";
    lc::SharedConfig cfg;
    lc::transport::ApplySharedConfig(cfg, lc::SimpleJsonConfigReader(line));
    assert(cfg.autoRodSkipOnEntity && cfg.autoRodSwitchToWeapon && cfg.autoRodAdaptiveExtension);
    assert(cfg.autoRodReleaseOnHitMiss);
    assert(cfg.autoRodProjectileMode == 2 && cfg.autoRodDelayVariation == 3);
    assert(cfg.autoRodCastDelayTicks == 2);

    const std::string oldProfile = "{}";
    lc::transport::ApplySharedConfig(cfg, lc::SimpleJsonConfigReader(oldProfile));
    assert(!cfg.autoRodSkipOnEntity && !cfg.autoRodSwitchToWeapon && !cfg.autoRodAdaptiveExtension);
    assert(!cfg.autoRodReleaseOnHitMiss);
    assert(cfg.autoRodProjectileMode == 0 && cfg.autoRodDelayVariation == 0);
    assert(cfg.autoRodCastDelayTicks == 2);
}

void TestApplySharedConfig() {
    const std::string line =
        "{\"chestEsp3d\":true,\"blockEsp3d\":true,\"playerEsp3d\":true,\"fireballWarning3d\":true,"
        "\"radar\":true,\"playerEsp\":true,\"pointers\":false,"
        "\"fullbright\":true,\"noJumpDelay\":true,"
        "\"keybindRadar\":999,\"keybindFullbright\":-5,\"keybindNoJumpDelay\":74,"
        "\"bedPlatesRange\":99,\"jumpResetChance\":150,"
        "\"jumpResetRandomize\":false,\"jumpResetDelayTicks\":99,\"jumpResetHoldMs\":1,\"jumpResetCooldownTicks\":99,"
        "\"jumpResetRequireForward\":false,\"jumpResetRequireSprinting\":true,"
        "\"jumpResetRequireTarget\":true,\"jumpResetRequireWeapon\":true,"
        "\"jumpResetRequireMouse\":true,\"jumpResetRequireKnockback\":false}";
    lc::SimpleJsonConfigReader reader(line);
    lc::SharedConfig cfg;
    cfg.keybindFullbright = 42;
    lc::transport::ApplySharedConfig(cfg, reader);

    assert(cfg.chestEsp3d);
    assert(cfg.blockEsp3d);
    assert(cfg.playerEsp3d);
    assert(cfg.fireballWarning3d);
    assert(cfg.radar);
    assert(cfg.playerEsp);
    assert(!cfg.pointers);
    assert(cfg.fullbright);
    assert(cfg.noJumpDelay);
    assert(lc::NeedsPlayerOverlays(cfg));
    assert(cfg.keybindRadar == 255);
    assert(cfg.keybindFullbright == 0);
    assert(cfg.keybindNoJumpDelay == 74);
    assert(cfg.bedPlatesRange == 8);
    assert(cfg.jumpResetChance == 100);
    assert(!cfg.jumpResetRandomize);
    assert(cfg.jumpResetDelayTicks == 10);
    assert(cfg.jumpResetHoldMs == 20);
    assert(cfg.jumpResetCooldownTicks == 40);
    assert(!cfg.jumpResetRequireForward);
    assert(cfg.jumpResetRequireSprinting);
    assert(cfg.jumpResetRequireTarget);
    assert(cfg.jumpResetRequireWeapon);
    assert(cfg.jumpResetRequireMouse);
    assert(!cfg.jumpResetRequireKnockback);

    lc::SharedConfig defaults;
    lc::transport::ApplySharedConfig(defaults, lc::SimpleJsonConfigReader("{}"));
    assert(defaults.jumpResetChance == 80);
    assert(defaults.jumpResetRandomize);
    assert(defaults.jumpResetDelayTicks == 0);
    assert(defaults.jumpResetHoldMs == 70);
    assert(defaults.jumpResetCooldownTicks == 0);
    assert(defaults.jumpResetRequireForward);
    assert(!defaults.jumpResetRequireSprinting);
    assert(!defaults.jumpResetRequireTarget);
    assert(!defaults.jumpResetRequireWeapon);
    assert(!defaults.jumpResetRequireMouse);
    assert(defaults.jumpResetRequireKnockback);
}


} // namespace

int main() {
    TestNoJumpDelayNormalAndGuards();
    TestFullbrightRampAndRestore();
    TestFullbrightManualEditWinsAndReset();
    TestFullbrightMissingMapping();
    TestSharedModuleHostLifecycle();
    TestThrowpotConfig();
    TestAutoRodConfig();
    TestApplySharedConfig();
    std::printf("[visual_utility_modules_tests] PASS\n");
    return 0;
}
