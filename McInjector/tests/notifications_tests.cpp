// Native harness tests for notifications.h and modules/trigger_conflict.h.
#include <iostream>
#include <string>
#include <vector>

#include "../src/main/cpp/notifications.h"
#include "../src/main/cpp/modules/trigger_conflict.h"

static int g_failures = 0;

static void Check(bool cond, const char* msg) {
    if (!cond) {
        std::cerr << "FAIL: " << msg << std::endl;
        ++g_failures;
    }
}

namespace {

class FakeGameView : public lc::game::GameView {
public:
    lc::game::RuntimeFlags flags;
    lc::game::ItemStackInfo slots[9];

    lc::game::RuntimeFlags runtimeFlags() const override { return flags; }
    bool readPlayer(lc::game::PlayerState&) override { return false; }
    bool readOnGround(bool& out) override { out = true; return true; }
    bool readHurtTime(int& out) override { out = 0; return true; }
    bool readPlayerTick(int& out) override { out = 10; return true; }
    bool readSprinting(bool& out) override { out = false; return true; }
    bool isSolidBlockAt(double, double, double) override { return false; }
    bool hasUseCooldown() override { return false; }
    bool clearUseCooldown() override { return false; }
    bool clearMissDelay() override { return false; }
    bool readCrosshair(lc::game::CrosshairInfo&) override { return false; }
    bool readSneaking(bool& out) override { out = false; return true; }
    bool readHealth(float& out) override { out = 20.0f; return true; }
    bool readMotion(lc::game::MotionState&) override { return false; }
    bool writeMotion(const lc::game::MotionState&) override { return false; }
    bool writeHurtTime(int) override { return false; }
    bool readFluidState(bool& inWater, bool& inLava) override { inWater = false; inLava = false; return true; }
    bool readWorldIdentity(int& out) override { out = 1; return true; }
    bool findBestToolSlotForLookedBlock(int&) override { return false; }
    bool findBestWeaponSlot(int&) override { return false; }
    bool readBlockReachDistance(double&) override { return false; }
    bool readPartialTicks(float& out) override { out = 0.5f; return true; }
    bool removePotionEffect(lc::game::PotionEffect) override { return false; }
    bool queryPotionEffect(lc::game::PotionEffect, lc::game::PotionEffectStatus&) override { return false; }
    bool armAntiDebuffFogHook() override { return false; }
    bool readLook(double&, double&) override { return false; }
    bool readBodyYaw(double&) override { return false; }
    bool writeLook(double, double, double) override { return false; }
    bool readSelectedSlot(int& outSlot) override { outSlot = 0; return true; }
    bool readBlockCell(int, int, int, int&) override { return false; }
    bool readCellEntitiesEmpty(int, int, int, bool&) override { return false; }
    bool prepareBlockInMappings() override { return false; }
    void resetBlockInMappings() override {}

    int selectedSlot() override { return 0; }
    bool selectSlot(int) override { return true; }
    bool selectSlotField(int) override { return true; }
    bool readHotbarSlot(int slot, lc::game::ItemStackInfo& out) override {
        if (slot < 0 || slot >= 9) return false;
        out = slots[slot];
        return true;
    }

    bool boundKeyDown(lc::game::BoundKey) override { return false; }
    bool rawKeyDown(lc::game::RawKey) override { return false; }
    bool setBoundKeyPressed(lc::game::BoundKey, bool) override { return false; }
    bool canSetBoundKey(lc::game::BoundKey) override { return false; }
    bool rightClickInput() override { return false; }
};

lc::game::RuntimeFlags EligibleFlags() {
    lc::game::RuntimeFlags f;
    f.mapped = true;
    f.inWorld = true;
    f.screenOpen = false;
    f.focused = true;
    f.worldTransitionActive = false;
    return f;
}

void TestNotificationsQueue() {
    lc::NotificationQueue q;
    q.setConfig(true, static_cast<int>(lc::NotifyLevel::Warning));

    Check(lc::ParseNotifyLevel("critical") == lc::NotifyLevel::Critical, "parse critical");
    Check(lc::ParseNotifyLevel("important") == lc::NotifyLevel::Warning, "parse important");
    Check(lc::ParseNotifyLevel("info") == lc::NotifyLevel::Info, "parse info");
    Check(lc::ParseNotifyLevel("debug") == lc::NotifyLevel::Debug, "parse debug");
    Check(lc::ParseNotifyLevel("-1") == lc::NotifyLevel::Critical, "parse negative clamps to critical");
    Check(lc::ParseNotifyLevel(" 2 ") == lc::NotifyLevel::Info, "parse padded int");
    Check(lc::ParseNotifyLevel("9") == lc::NotifyLevel::Debug, "parse high int clamps to debug");

    Check(q.push(lc::NotifyLevel::Critical, "s", "t1", "m1", 1.0f, 1000), "critical accepted");
    Check(q.push(lc::NotifyLevel::Warning, "s", "t2", "m2", 1.1f, 1100), "warning accepted");
    Check(!q.push(lc::NotifyLevel::Info, "s", "t3", "m3", 1.2f, 1200), "info filtered at warning");
    Check(!q.push(lc::NotifyLevel::Debug, "s", "t4", "m4", 1.3f, 1300), "debug filtered at warning");
    Check(!q.push(lc::NotifyLevel::Warning, "s", "t2", "m2", 1.4f, 1400), "duplicate rate-limited");
    Check(q.push(lc::NotifyLevel::Warning, "s", "t2", "m2", 3.0f, 3000), "duplicate allowed after window");

    std::vector<lc::NotificationItem> out;
    q.snapshot(3.1f, out);
    Check(out.size() == 3, "three visible items before expiry");
    Check(out[0].title == "t2", "newest item is first");

    q.snapshot(20.0f, out);
    Check(out.empty(), "expired items are pruned");

    q.setConfig(false, static_cast<int>(lc::NotifyLevel::Debug));
    Check(!q.push(lc::NotifyLevel::Critical, "s", "t5", "m5", 21.0f, 21000), "disabled queue drops all");
}

void TestTriggerConflicts() {
    lc::SharedConfig cfg;
    cfg.autoRodEnabled = true;
    cfg.throwpotEnabled = true;

    // 1. Both rod and pot in hotbar -> AutoRod wins and emits Warning.
    {
        lc::game::BridgeContext ctx;
        ctx.setNotificationConfig(true, static_cast<int>(lc::NotifyLevel::Warning));
        FakeGameView view;
        view.flags = EligibleFlags();
        view.slots[1].empty = false;
        view.slots[1].fishingRod = true;
        view.slots[2].empty = false;
        view.slots[2].healingSplashPotion = true;
        lc::game::AutoRodModule rod;
        lc::game::ThrowPotModule pot;
        rod.enqueue(lc::game::AutoRodRequest(true, 0, true, 2, false));
        pot.request();

        lc::game::ResolveSharedRodPotTrigger(ctx, view, cfg, rod, pot);
        Check(rod.hasPending(), "rod kept on both-items conflict");
        Check(!pot.requestPending(), "pot cleared on both-items conflict");
        std::vector<lc::NotificationItem> items;
        ctx.snapshotNotifications(items);
        Check(items.size() == 1 && items[0].level == lc::NotifyLevel::Warning, "warning notification emitted");
    }

    // 2. Only pot in hotbar -> ThrowPot runs, AutoRod cleared, Debug notice only.
    {
        lc::game::BridgeContext ctx;
        ctx.setNotificationConfig(true, static_cast<int>(lc::NotifyLevel::Debug));
        FakeGameView view;
        view.flags = EligibleFlags();
        view.slots[2].empty = false;
        view.slots[2].healingSplashPotion = true;
        lc::game::AutoRodModule rod;
        lc::game::ThrowPotModule pot;
        rod.enqueue(lc::game::AutoRodRequest(true, 0, true, 2, false));
        pot.request();

        lc::game::ResolveSharedRodPotTrigger(ctx, view, cfg, rod, pot);
        Check(!rod.hasPending(), "rod cleared when only pot present");
        Check(pot.requestPending(), "pot kept when only pot present");
        std::vector<lc::NotificationItem> items;
        ctx.snapshotNotifications(items);
        Check(items.size() == 1 && items[0].level == lc::NotifyLevel::Debug, "debug notification emitted");
    }

    // 3. Only rod in hotbar -> AutoRod runs, ThrowPot cleared, Debug notice only.
    {
        lc::game::BridgeContext ctx;
        ctx.setNotificationConfig(true, static_cast<int>(lc::NotifyLevel::Debug));
        FakeGameView view;
        view.flags = EligibleFlags();
        view.slots[1].empty = false;
        view.slots[1].fishingRod = true;
        lc::game::AutoRodModule rod;
        lc::game::ThrowPotModule pot;
        rod.enqueue(lc::game::AutoRodRequest(true, 0, true, 2, false));
        pot.request();

        lc::game::ResolveSharedRodPotTrigger(ctx, view, cfg, rod, pot);
        Check(rod.hasPending(), "rod kept when only rod present");
        Check(!pot.requestPending(), "pot cleared when only rod present");
        std::vector<lc::NotificationItem> items;
        ctx.snapshotNotifications(items);
        Check(items.size() == 1 && items[0].level == lc::NotifyLevel::Debug, "debug notification emitted for rod");
    }

    // 4. Neither present -> both cleared, single Warning notice.
    {
        lc::game::BridgeContext ctx;
        ctx.setNotificationConfig(true, static_cast<int>(lc::NotifyLevel::Warning));
        FakeGameView view;
        view.flags = EligibleFlags();
        lc::game::AutoRodModule rod;
        lc::game::ThrowPotModule pot;
        rod.enqueue(lc::game::AutoRodRequest(true, 0, true, 2, false));
        pot.request();

        lc::game::ResolveSharedRodPotTrigger(ctx, view, cfg, rod, pot);
        Check(!rod.hasPending() && !pot.requestPending(), "both cleared when neither item present");
        std::vector<lc::NotificationItem> items;
        ctx.snapshotNotifications(items);
        Check(items.size() == 1 && items[0].level == lc::NotifyLevel::Warning, "single warning when neither item present");
    }

    // 5. Forced slot mismatch with verifyForcedSlot=true: rod is in slot 5, forced slot is 2 -> pot runs.
    {
        lc::game::BridgeContext ctx;
        ctx.setNotificationConfig(true, static_cast<int>(lc::NotifyLevel::Debug));
        FakeGameView view;
        view.flags = EligibleFlags();
        view.slots[5].empty = false;
        view.slots[5].fishingRod = true;
        view.slots[3].empty = false;
        view.slots[3].healingSplashPotion = true;
        lc::game::AutoRodModule rod;
        lc::game::ThrowPotModule pot;
        rod.enqueue(lc::game::AutoRodRequest(true, 2, true, 2, false));
        pot.request();

        lc::game::ResolveSharedRodPotTrigger(ctx, view, cfg, rod, pot);
        Check(!rod.hasPending(), "rod cleared when forced slot lacks rod");
        Check(pot.requestPending(), "pot kept when forced slot lacks rod");
        std::vector<lc::NotificationItem> items;
        ctx.snapshotNotifications(items);
        Check(items.size() == 1 && items[0].level == lc::NotifyLevel::Debug, "debug notice on forced slot fallback");
    }
}

} // namespace

int main() {
    TestNotificationsQueue();
    TestTriggerConflicts();
    if (g_failures != 0) {
        std::cerr << g_failures << " notification/trigger-conflict test(s) failed" << std::endl;
        return 1;
    }
    std::cout << "All notifications_tests passed" << std::endl;
    return 0;
}
