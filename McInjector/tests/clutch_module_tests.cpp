#include "../src/main/cpp/modules/clutch.h"
#include "placement_view.h"

#include <cassert>
#include <iostream>

struct Fall : FakeView {
    lg::BridgeContext ctx;
    lg::ClutchModule clutch;
    lc::SharedConfig cfg;
    lg::MotionState velocity;
    int world = 7;
    bool ground = false, water = false, mouse = false, forwardDown = false, backDown = false, worldReadable = true;
    bool hasMinY = true;
    int worldMinY = 0;
    float health = 20.0f;
    bool healthReadable = true;
    lg::GameView::FallGuards guards;
    bool hasGuards = false;
    int hurt = 0;
    Fall() {
        cfg.clutchEnabled = true;
        velocity.valid = true;
        velocity.y = -0.15;
        player.y = 64.85;
        player.eyeY = player.y + 1.62;
        hotbar[4] = CoverStack();
        markSolid(-1, 63, 0);
    }
    bool readWorldIdentity(int& out) override {
        if (!worldReadable) return false;
        out = world;
        return true;
    }
    bool readWorldMinY(int& out) override {
        if (!hasMinY) return false;
        out = worldMinY;
        return true;
    }
    bool readHealth(float& out) override {
        if (!healthReadable) return false;
        out = health;
        return true;
    }
    bool readOnGround(bool& out) override { out = ground; return true; }
    bool readMotion(lg::MotionState& out) override { out = velocity; return true; }
    bool readFluidState(bool& w, bool& l) override { w = water; l = false; return true; }
    bool boundKeyDown(lg::BoundKey key) override {
        if (key == lg::BoundKey::Forward) return forwardDown;
        if (key == lg::BoundKey::Back) return backDown;
        return false;
    }
    bool readFallGuards(lg::GameView::FallGuards& out) override {
        if (!hasGuards) return false;
        out = guards;
        return true;
    }
    bool rawKeyDown(lg::RawKey) override { return mouse; }
    bool readHurtTime(int& out) override { out = hurt; return true; }
    void poll(int t, bool busy = false, DWORD extra = 0) {
        tick = t;
        clutch.tick(ctx, *this, cfg, 50 * t + extra, busy);
    }
    void released() {
        assert(!clutch.active());
        for (auto r : {lg::Resource::Hotbar, lg::Resource::UseItem, lg::Resource::Look})
            assert(!ctx.ownership().holds(r, lg::Owner::Clutch));
    }
};

int main() {
    {
        Fall f;
        f.poll(0);
        assert(f.selectedSlot_ == 4 && f.writeLookCalls == 1 && f.clutch.active());
        f.poll(1);
        assert(f.rightClickCalls == 0);
        f.poll(2);
        f.poll(2);
        assert(f.rightClickCalls == 1 && f.HasSolid(0, 63, 0) && f.selectedSlot_ == 4);
        f.poll(3);
        assert(f.selectedSlot_ == 0 && f.player.yaw == 0 && f.player.pitch == 0);
        assert(f.clutch.active());
        f.poll(4);
        f.released();
        f.solids.clear();
        f.markSolid(-1, 63, 0);
        f.poll(5);
        assert(f.selectFieldCalls == 2);
        f.ground = true;
        f.poll(6);
        f.ground = false;
        f.poll(7);
        assert(f.clutch.active());
        f.clutch.reset(f);
        f.released();
        assert(f.selectedSlot_ == 0);
    }
    {
        Fall f;
        f.selectedSlot_ = 4;
        f.cfg.clutchAutoSelect = false;
        f.cfg.clutchRestoreLook = false;
        f.velocity.x = 0.29;
        f.solids.clear();
        f.markSolid(1, 63, 1);
        f.poll(0);
        assert(f.HasSolid(1, 63, 0) && f.selectFieldCalls == 0);
        f.poll(1);
        assert(f.player.pitch != 0);
    }
    {
        // Advance the player while selecting, with a stale crosshair from a
        // previous frame. The camera must track the face as the player falls.
        Fall f;
        f.velocity.x = 0.1;
        f.hotbar[2] = CoverStack();
        f.hotbar[2].count = 8;
        f.poll(0);
        assert(f.selectedSlot_ == 4);
        f.ComputeCrosshair(f.staleCrosshair);
        f.forceStaleCrosshair = true;
        for (int t = 1; t <= 2; ++t) {
            f.player.x += f.velocity.x;
            f.player.y += f.velocity.y;
            f.player.eyeY = f.player.y + 1.62;
            f.velocity.x *= 0.91;
            f.velocity.y = (f.velocity.y - 0.08) * 0.98;
            f.poll(t);
        }
        assert(f.HasSolid(0, 63, 0) && f.rightClickCalls == 1 && f.writeLookCalls >= 2);
    }
    {
        // A rendered hit alone cannot authorize a click after moving past
        // the intended landing height in the same game tick.
        Fall f;
        f.forceStaleCrosshair = true;
        f.poll(0);
        f.poll(2);
        f.ComputeCrosshair(f.staleCrosshair);
        f.player.y = 63.95;
        f.player.eyeY = f.player.y + 1.62;
        f.poll(2);
        f.released();
        assert(f.rightClickCalls == 0 && f.selectedSlot_ == 0);
    }
    {
        Fall f;
        f.poll(0);
        f.clutch.clearState();
        f.released();
        assert(f.selectFieldCalls == 1 && f.writeLookCalls == 1);
    }

    for (int reason = 0; reason < 13; ++reason) {
        Fall f;
        switch (reason) {
        case 0: f.water = true; break;
        case 1: f.ground = true; break;
        case 2: f.velocity.y = 0.1; break;
        case 3: f.markSolid(0, 61, 0); break;
        case 4: f.markEntity(0, 63, 0); break;
        case 5: f.cfg.clutchDamageOnly = true; break;
        case 6: f.cfg.clutchAutoSelect = false; break;
        case 7: f.hotbar[4].coverKey = "tile.sand"; break;
        case 8: f.ctx.ownership().acquire(lg::Resource::Look, lg::Owner::BlockIn); break;
        case 9: f.prepareMappings = false; break;
        case 10: f.velocity.valid = false; break;
        case 11: f.flags.screenOpen = true; break;
        case 12: f.mouse = true; break;
        }
        f.poll(1);
        f.released();
        assert(!f.selectFieldCalls && !f.writeLookCalls && !f.rightClickCalls);
    }
    for (int reason = 0; reason < 10; ++reason) {
        Fall f;
        f.poll(0);
        assert(f.clutch.active());
        switch (reason) {
        case 0: f.cfg.clutchEnabled = false; break;
        case 1: f.flags.focused = false; break;
        case 2: f.player.yaw = 30; break;
        case 3: f.selectedSlot_ = 3; break;
        case 4: ++f.world; break;
        case 5: f.mouse = true; break;
        case 6: f.hotbar[4].empty = true; break;
        case 7: f.solids.clear(); break;
        case 8: break; // conflicting action
        case 9: f.poll(0, false, 700); break;
        }
        f.poll(2, reason == 8);
        f.poll(20);
        f.released();
        assert(!f.rightClickCalls);
        assert(f.selectedSlot_ == (reason == 3 ? 3 : reason == 4 ? 4 : 0));
        if (reason == 2) assert(f.player.yaw == 30);
        if (reason == 4) assert(f.writeLookCalls == 1);
    }
    {
        Fall f;
        f.failSelectSlotField = true;
        f.poll(1);
        f.released();
        assert(f.selectFieldCalls == 1 && !f.writeLookCalls && !f.rightClickCalls);
    }
    {
        Fall f;
        f.forceStaleCrosshair = true;
        f.cfg.clutchDamageOnly = true;
        f.hurt = 4;
        f.poll(0);
        f.poll(2);
        assert(!f.rightClickCalls && f.clutch.active());
        f.forceStaleCrosshair = false;
        f.failPlacementsRemaining = 1;
        f.poll(2);
        f.poll(3);
        assert(f.selectedSlot_ == 4 && f.rightClickCalls == 1);
        f.poll(4);
        f.poll(5);
        f.released();
        assert(f.selectedSlot_ == 0 && f.rightClickCalls == 1);
    }
    for (bool knockback : {false, true}) {
        Fall f;
        f.forceStaleCrosshair = true;
        f.poll(0);
        f.poll(2);
        assert(f.clutch.active() && !f.rightClickCalls);
        // The rendered crosshair catches up before the game tick advances.
        if (knockback) f.velocity.x = 1.0;
        else f.markSolid(0, 62, 0);
        f.forceStaleCrosshair = false;
        f.poll(2);
        f.released();
        assert(f.rightClickCalls == 0 && f.selectedSlot_ == 0);
    }
    {
        struct ResetDuringSelection : Fall {
            bool readBodyYaw(double&) override {
                ctx.ownership().reset();
                return false;
            }
        } f;
        f.poll(0);
        f.released();
        assert(!f.selectFieldCalls && !f.writeLookCalls && !f.rightClickCalls);
    }
    {
        Fall f;
        f.poll(0);
        f.ctx.ownership().reset();
        auto replacement = f.ctx.ownership().acquireLease(lg::Resource::Hotbar, lg::Owner::AutoTool);
        f.poll(2);
        f.released();
        assert(replacement.current() && f.rightClickCalls == 0);
        assert(f.selectFieldCalls == 1 && f.writeLookCalls == 1);
    }
    {
        Fall f;
        f.hotbar[4].count = 0;
        f.poll(0);
        f.released();
        assert(!f.selectFieldCalls && !f.writeLookCalls && !f.rightClickCalls);
    }
    {
        // The floor is exactly three layers below the initial feet. Crossing
        // y=64 during the hotbar wait must not move that boundary down.
        Fall f;
        f.player.y = 64.05;
        f.player.eyeY = 65.67;
        f.solids.clear();
        f.markSolid(-1, 62, 0);
        f.markSolid(0, 60, 0);
        f.poll(0);
        assert(f.clutch.active() && f.selectedSlot_ == 4);
        for (int t = 1; t <= 2; ++t) {
            f.player.y += f.velocity.y;
            f.player.eyeY = f.player.y + 1.62;
            f.velocity.y = (f.velocity.y - 0.08) * 0.98;
            f.poll(t);
            assert(f.clutch.active());
        }
        assert(f.HasSolid(0, 62, 0) && f.rightClickCalls == 1);
    }
    for (bool inReach : {false, true}) {
        Fall f;
        f.player.y = inReach ? 64.65 : 64.95;
        f.player.eyeY = f.player.y + 1.62;
        f.selectedSlot_ = 4;
        f.solids.clear();
        f.markSolid(-1, 61, 0);
        f.poll(0);
        assert(f.HasSolid(0, 61, 0) == inReach);
        assert(f.rightClickCalls == (inReach ? 1 : 0));
    }
    for (bool held : {false, true}) {
        Fall f;
        f.velocity.y = -1;
        f.failClearUseCooldown = true;
        if (held) {
            f.cfg.clutchAutoSelect = false;
            f.selectedSlot_ = 4;
        }
        f.poll(0);
        assert(f.HasSolid(0, 63, 0) == held);
        assert(f.rightClickCalls == (held ? 1 : 0));
        assert(!f.selectFieldCalls && !f.clearUseCooldownCalls);
    }
    for (bool persistent : {false, true}) {
        Fall f;
        f.failSelectSlotField = true;
        f.poll(0);
        f.failSelectSlotField = persistent;
        for (int t = 1; t <= 3; ++t) f.poll(t);
        assert(f.selectFieldCalls == 2);
        assert(f.rightClickCalls == (persistent ? 0 : 1));
    }
    {
        Fall f;
        f.poll(0);
        f.solids.clear();
        f.poll(1);
        f.released();
        assert(f.selectedSlot_ == 0 && !f.rightClickCalls);
        f.markSolid(-1, 62, 0);
        f.poll(2);
        f.poll(4);
        assert(f.HasSolid(0, 62, 0) && f.rightClickCalls == 1);
    }
    for (int reason = 0; reason < 6; ++reason) {
        Fall f;
        f.failSelectSlotField = true;
        f.poll(0);
        f.failSelectSlotField = false;
        switch (reason) {
        case 0: f.selectedSlot_ = 3; break;
        case 1: f.player.yaw = 30; break;
        case 2: ++f.world; break;
        case 3: f.flags.screenOpen = true; break;
        case 4: break; // skipped tick
        case 5: break; // busy
        }
        f.poll(reason == 4 ? 2 : 1, reason == 5);
        f.flags.screenOpen = false;
        f.poll(3);
        f.poll(5);
        f.released();
        assert(f.selectFieldCalls == 1 && !f.writeLookCalls && !f.rightClickCalls);
    }
    for (bool changeSlot : {false, true}) {
        Fall f;
        f.poll(4);
        f.poll(6);
        assert(f.rightClickCalls == 1);
        if (changeSlot) f.selectedSlot_ = 3;
        else f.player.yaw = 30;
        f.poll(6);
        f.released();
        assert(f.selectedSlot_ == (changeSlot ? 3 : 0));
        assert(f.player.yaw == (changeSlot ? 0 : 30));
    }
    {
        Fall f;
        f.poll(10);
        f.poll(0, false, 550); // New player in the same world.
        f.released();
        assert(f.selectFieldCalls == 1 && f.writeLookCalls == 1 && !f.rightClickCalls);
    }
    {
        Fall f;
        f.poll(0);
        f.flags.worldTransitionActive = true;
        f.poll(0);
        f.released();
        assert(f.selectedSlot_ == 0 && f.player.yaw == 0 && !f.rightClickCalls);
    }
    for (const char* key : {"", "block.minecraft.suspicious_sand", "block.minecraft.dragon_egg",
                            "block.minecraft.pointed_dripstone", "tile.dragonEgg", "tile.thinGlass"}) {
        Fall f;
        f.hotbar[4].coverKey = key;
        f.hotbar[2] = CoverStack();
        f.hotbar[2].coverKey = "block.minecraft.sandstone";
        f.hotbar[2].count = 1;
        f.poll(0);
        assert(f.selectedSlot_ == 2);
    }
    // Flat-ground jump must never trigger or flick the camera.
    {
        Fall f;
        f.ground = true;
        f.player.x = 0.5;
        f.player.z = 0.5;
        f.player.y = 64.0;
        f.player.eyeY = 65.62;
        f.solids.clear();
        f.markSolid(0, 63, 0);
        f.markSolid(-1, 64, 0);
        f.poll(0);
        f.ground = false;
        f.player.y = 65.25;
        f.player.eyeY = 66.87;
        f.velocity.y = -0.08;
        f.poll(1);
        f.released();
        assert(!f.selectFieldCalls && !f.writeLookCalls && !f.rightClickCalls);
    }
    // Jumping off a 2-block ledge with minDrop=3 must not count the jump arc
    // as part of the drop distance or flick the camera at the ledge behind.
    {
        Fall f;
        f.cfg.clutchMinDrop = 3;
        f.ground = true;
        f.player.x = 0.5;
        f.player.z = 0.5;
        f.player.y = 65.0;
        f.player.eyeY = 66.62;
        f.solids.clear();
        f.markSolid(-1, 64, 0);
        f.markSolid(0, 62, 0);
        f.poll(0);
        f.ground = false;
        f.player.y = 66.25;
        f.player.eyeY = 67.87;
        f.velocity.y = -0.08;
        f.poll(1);
        f.released();
        assert(!f.selectFieldCalls && !f.writeLookCalls && !f.rightClickCalls);
    }
    // Jumping off a 1-block ledge with minDrop=2 must not trigger either.
    {
        Fall f;
        f.cfg.clutchMinDrop = 2;
        f.ground = true;
        f.player.x = 0.5;
        f.player.z = 0.5;
        f.player.y = 64.0;
        f.player.eyeY = 65.62;
        f.solids.clear();
        f.markSolid(-1, 63, 0);
        f.markSolid(0, 62, 0);
        f.poll(0);
        f.ground = false;
        f.player.y = 65.25;
        f.player.eyeY = 66.87;
        f.velocity.y = -0.08;
        f.poll(1);
        f.released();
        assert(!f.selectFieldCalls && !f.writeLookCalls && !f.rightClickCalls);
    }
    // Sprint-jumping across a 2-block gap on a flat bridge must not flick:
    // drag-only misses (2,63,0) from x=0.65, constant momentum lands on it.
    {
        Fall f;
        f.cfg.clutchMinDrop = 3;
        f.forwardDown = true;
        f.ground = true;
        f.player.x = 0.0;
        f.player.z = 0.5;
        f.player.y = 64.0;
        f.player.eyeY = 65.62;
        f.solids.clear();
        f.markSolid(-1, 63, 0);
        f.markSolid(2, 63, 0);
        f.markSolid(3, 63, 0);
        f.poll(0);
        f.ground = false;
        f.player.x = 0.65;
        f.player.y = 65.15;
        f.player.eyeY = 66.77;
        f.velocity.x = 0.28;
        f.velocity.y = -0.08;
        f.poll(1);
        f.released();
        assert(!f.selectFieldCalls && !f.writeLookCalls && !f.rightClickCalls);
    }
    // Without forward held, the optimistic momentum guard must not skip a rescue.
    {
        Fall f;
        f.cfg.clutchMinDrop = 3;
        f.forwardDown = false;
        f.ground = true;
        f.player.x = 0.0;
        f.player.z = 0.5;
        f.player.y = 64.0;
        f.player.eyeY = 65.62;
        f.solids.clear();
        f.markSolid(-1, 63, 0);
        f.markSolid(2, 63, 0);
        f.markSolid(3, 63, 0);
        f.poll(0);
        f.ground = false;
        f.player.x = 0.65;
        f.player.y = 65.15;
        f.player.eyeY = 66.77;
        f.velocity.x = 0.28;
        f.velocity.y = -0.08;
        f.poll(1);
        assert(f.clutch.active());
    }
    // Stale lastGroundY_ is invalidated after climbing/height gain so a real
    // 16-block drop back to the old ground Y still triggers Clutch.
    {
        Fall f;
        f.cfg.clutchMinDrop = 3;
        f.selectedSlot_ = 4;
        f.cfg.clutchAutoSelect = false;
        f.ground = true;
        f.player.x = 0.5;
        f.player.z = 0.5;
        f.player.y = 64.0;
        f.player.eyeY = 65.62;
        f.solids.clear();
        f.markSolid(0, 63, 0);
        f.markSolid(-1, 79, 0);
        f.poll(0);
        f.ground = false;
        f.player.y = 80.0;
        f.player.eyeY = 81.62;
        f.velocity.y = -0.15;
        f.poll(1);
        assert(f.HasSolid(0, 79, 0) && f.rightClickCalls == 1);
    }
    // Unreadable world identity clears stale lastGroundY_ instead of trusting it.
    {
        Fall f;
        f.cfg.clutchMinDrop = 3;
        f.ground = true;
        f.player.x = 0.5;
        f.player.z = 0.5;
        f.player.y = 80.0;
        f.player.eyeY = 81.62;
        f.solids.clear();
        f.markSolid(-1, 63, 0);
        f.markSolid(0, 61, 0);
        f.poll(0);
        f.worldReadable = false;
        f.ground = false;
        f.player.y = 64.85;
        f.player.eyeY = 66.47;
        f.velocity.y = -0.15;
        f.poll(1);
        f.released();
        assert(!f.selectFieldCalls && !f.writeLookCalls && !f.rightClickCalls);
    }
    // Single-tick downward teleport invalidates stale high lastGroundY_.
    {
        Fall f;
        f.cfg.clutchMinDrop = 3;
        f.ground = true;
        f.player.x = 0.5;
        f.player.z = 0.5;
        f.player.y = 80.0;
        f.player.eyeY = 81.62;
        f.solids.clear();
        f.markSolid(-1, 63, 0);
        f.markSolid(0, 61, 0);
        f.poll(0);
        f.ground = false;
        f.player.y = 64.85;
        f.player.eyeY = 66.47;
        f.velocity.y = -0.15;
        f.poll(1);
        f.released();
        assert(!f.selectFieldCalls && !f.writeLookCalls && !f.rightClickCalls);
    }
    // Walk-off at minDrop=8 confirms a landing 8 blocks below and catches
    // on a reachable wall (layer 8 crossed past tick 12 at vy=-0.08).
    {
        Fall f;
        f.cfg.clutchMinDrop = 8;
        f.selectedSlot_ = 4;
        f.cfg.clutchAutoSelect = false;
        f.player.x = 0.5;
        f.player.z = 0.5;
        f.player.y = 63.92;
        f.player.eyeY = 65.54;
        f.velocity.y = -0.08;
        f.solids.clear();
        f.markSolid(0, 54, 0);
        f.markSolid(-1, 61, 0);
        f.poll(0);
        assert(f.HasSolid(0, 61, 0) && f.rightClickCalls == 1);
    }
    // FallGuards returning true with all flags false allows activation.
    {
        Fall f;
        f.hasGuards = true;
        f.poll(0);
        assert(f.clutch.active() && f.selectedSlot_ == 4);
    }
    // Void jump off a platform triggers once falling clear of the landing.
    {
        Fall f;
        f.ground = true;
        f.player.z = 0.5;
        f.player.y = 64.0;
        f.player.eyeY = 65.62;
        f.solids.clear();
        f.markSolid(-1, 63, 0);
        f.poll(0);
        f.ground = false;
        f.player.x = 0.35;
        f.player.y = 64.85;
        f.player.eyeY = 66.47;
        f.velocity.y = -0.15;
        f.poll(1);
        assert(f.clutch.active() && f.selectedSlot_ == 4);
        f.poll(3);
        assert(f.HasSolid(0, 63, 0) && f.rightClickCalls == 1);
    }
    // Deep drop with minDrop=5 can catch on a wall below layer 2 (layer 3).
    {
        Fall f;
        f.cfg.clutchMinDrop = 5;
        f.selectedSlot_ = 4;
        f.cfg.clutchAutoSelect = false;
        f.player.x = 0.5;
        f.player.z = 0.5;
        f.player.y = 64.0;
        f.player.eyeY = 65.62;
        f.velocity.y = -0.25;
        f.solids.clear();
        f.markSolid(-1, 61, 0);
        f.poll(0);
        assert(f.HasSolid(0, 61, 0) && f.rightClickCalls == 1);
    }
    // Top-face (Face::Up) catch works on a solid block below a qualifying drop.
    {
        Fall f;
        f.selectedSlot_ = 4;
        f.cfg.clutchAutoSelect = false;
        f.ground = true;
        f.player.x = 0.5;
        f.player.z = 0.5;
        f.player.y = 64.0;
        f.player.eyeY = 65.62;
        f.solids.clear();
        f.markSolid(0, 59, 0);
        f.poll(0);
        f.ground = false;
        f.player.y = 62.5;
        f.player.eyeY = 64.12;
        f.velocity.y = -0.35;
        f.poll(1);
        assert(f.HasSolid(0, 60, 0) && f.rightClickCalls == 1);
    }
    // FallGuards (flying, climbing, riding) suppress activation.
    for (int g = 0; g < 3; ++g) {
        Fall f;
        f.hasGuards = true;
        if (g == 0) f.guards.flying = true;
        else if (g == 1) f.guards.climbing = true;
        else f.guards.riding = true;
        f.poll(0);
        f.released();
        assert(!f.selectFieldCalls && !f.writeLookCalls && !f.rightClickCalls);
    }
    // Sub-degree yaw and pitch jitter do not cancel Clutch or skip restore.
    {
        Fall f;
        f.poll(0);
        assert(f.clutch.active());
        f.player.yaw += 0.2f;
        f.player.pitch += 0.2f;
        f.poll(1);
        assert(f.clutch.active());
        f.poll(2);
        assert(f.HasSolid(0, 63, 0) && f.rightClickCalls == 1);
        f.poll(3);
        assert(f.selectedSlot_ == 0 && f.player.yaw == 0 && f.player.pitch == 0);
        f.poll(4);
        f.released();
    }
    // Void-only skips tall drops over solid ground and fires over true void.
    {
        Fall f;
        f.cfg.clutchVoidOnly = true;
        f.markSolid(0, 10, 0);
        f.poll(0);
        f.released();
        assert(!f.writeLookCalls);
        f.solids.clear();
        f.markSolid(-1, 63, 0);
        f.poll(1);
        assert(f.clutch.active() && f.writeLookCalls == 1);
    }
    // Void-only fails closed when world minY is unreadable.
    {
        Fall f;
        f.cfg.clutchVoidOnly = true;
        f.hasMinY = false;
        f.poll(0);
        f.released();
        assert(!f.writeLookCalls);
    }
    // Lethal-fall skips non-lethal drops and fires when predicted damage >= HP.
    {
        Fall f;
        f.cfg.clutchLethalFall = true;
        f.ground = true;
        f.player.y = 64.0;
        f.player.eyeY = 65.62;
        f.markSolid(0, 56, 0);
        f.poll(0);
        f.ground = false;
        f.player.y = 63.5;
        f.player.eyeY = 65.12;
        f.markSolid(-1, 62, 0);
        f.health = 20.0f;
        f.poll(1);
        f.released();
        assert(!f.writeLookCalls);
        f.health = 4.0f;
        f.poll(2);
        assert(f.clutch.active() && f.writeLookCalls == 1);
    }
    // Require-backwards blocks auto triggers until Back is held.
    {
        Fall f;
        f.cfg.clutchRequireBackwards = true;
        f.poll(0);
        f.released();
        assert(!f.writeLookCalls);
        f.backDown = true;
        f.poll(1);
        assert(f.clutch.active() && f.writeLookCalls == 1);
    }
    // Manual hold bypasses auto trigger filters and clears on reset.
    {
        Fall f;
        f.cfg.clutchDamageOnly = true;
        f.cfg.clutchVoidOnly = true;
        f.cfg.clutchLethalFall = true;
        f.cfg.clutchRequireBackwards = true;
        f.markSolid(0, 10, 0);
        f.health = 20.0f;
        f.poll(0);
        f.released();
        assert(!f.writeLookCalls);
        f.clutch.setManualHold(true);
        f.poll(1);
        assert(f.clutch.active() && f.writeLookCalls == 1);
        f.clutch.reset(f);
        f.released();
        const int callsAfterReset = f.writeLookCalls;
        f.poll(2);
        f.released();
        assert(f.writeLookCalls == callsAfterReset);
    }
    // Sideways-only skips Face::Up support.
    {
        Fall f;
        f.cfg.clutchSidewaysOnly = true;
        f.selectedSlot_ = 4;
        f.cfg.clutchAutoSelect = false;
        f.ground = true;
        f.player.x = 0.5;
        f.player.z = 0.5;
        f.player.y = 64.0;
        f.player.eyeY = 65.62;
        f.solids.clear();
        f.markSolid(0, 59, 0);
        f.poll(0);
        f.ground = false;
        f.player.y = 62.5;
        f.player.eyeY = 64.12;
        f.velocity.y = -0.35;
        f.poll(1);
        f.released();
        assert(!f.rightClickCalls);
    }
    // Aim speed caps rotation step per tick instead of snapping.
    {
        Fall f;
        f.cfg.clutchAimSpeed = 20;
        f.poll(0);
        assert(f.clutch.active() && f.writeLookCalls == 1);
        assert(std::abs(f.player.pitch) <= 20.5f && std::abs(f.player.yaw) <= 20.5f);
        assert(f.rightClickCalls == 0);
    }
    // Snap-back delay and speed hold then pan camera smoothly; manual move stops restore.
    {
        Fall f;
        f.cfg.clutchSnapbackDelayTicks = 2;
        f.cfg.clutchSnapbackSpeed = 20;
        f.poll(0);
        f.poll(1);
        f.poll(2);
        assert(f.HasSolid(0, 63, 0) && f.rightClickCalls == 1);
        const float placedYaw = f.player.yaw;
        const float placedPitch = f.player.pitch;
        f.poll(3);
        assert(f.selectedSlot_ == 0);
        assert(f.player.yaw == placedYaw && f.player.pitch == placedPitch);
        f.poll(4);
        assert(f.player.yaw == placedYaw && f.player.pitch == placedPitch);
        f.poll(5);
        assert(std::abs(f.player.yaw) < std::abs(placedYaw) || std::abs(f.player.pitch) < std::abs(placedPitch));
        assert(f.clutch.active());
        const float movedYaw = f.player.yaw + 5.0f;
        f.player.yaw = movedYaw;
        f.poll(6);
        assert(f.player.yaw == movedYaw);
        f.poll(7);
        f.released();
    }
    // Restore slot toggle off leaves the block slot selected; return delay waits then restores.
    {
        Fall f;
        f.cfg.clutchRestoreSlot = false;
        f.poll(0);
        f.poll(1);
        f.poll(2);
        assert(f.HasSolid(0, 63, 0));
        f.poll(3);
        assert(f.selectedSlot_ == 4);
        f.poll(4);
        f.released();
        assert(f.selectedSlot_ == 4);
    }
    {
        Fall f;
        f.cfg.clutchSlotReturnDelayTicks = 2;
        f.poll(0);
        f.poll(1);
        f.poll(2);
        assert(f.HasSolid(0, 63, 0));
        f.poll(3);
        assert(f.selectedSlot_ == 4);
        f.poll(4);
        assert(f.selectedSlot_ == 4);
        f.poll(5);
        assert(f.selectedSlot_ == 0);
        f.poll(6);
        f.released();
    }
    // Block selection modes and blacklist.
    {
        Fall f;
        f.hotbar[1] = CoverStack();
        f.hotbar[1].coverKey = "block.minecraft.obsidian";
        f.hotbar[1].count = 64;
        f.hotbar[2] = CoverStack();
        f.hotbar[2].coverKey = "block.minecraft.white_wool";
        f.hotbar[2].count = 4;
        f.hotbar[4] = lg::ItemStackInfo();
        f.cfg.clutchBlockSelect = 1; // First slot
        f.poll(0);
        assert(f.selectedSlot_ == 1);
        f.clutch.reset(f);

        f.selectedSlot_ = 0;
        f.cfg.clutchBlockSelect = 2; // Prefer common
        f.poll(1);
        assert(f.selectedSlot_ == 2);
        f.clutch.reset(f);

        f.selectedSlot_ = 0;
        f.cfg.clutchBlockSelect = 0; // Largest stack, but blacklist obsidian
        f.cfg.clutchBlockBlacklist = "Obsidian";
        f.poll(2);
        assert(f.selectedSlot_ == 2);
    }
    // Multi-block clutch chains a second placement when maxBlocks > 1.
    {
        Fall f;
        f.cfg.clutchMaxBlocks = 2;
        f.cfg.clutchAutoSelect = false;
        f.selectedSlot_ = 4;
        f.solids.clear();
        f.markSolid(-1, 63, 0);
        f.poll(0);
        assert(f.HasSolid(0, 63, 0) && f.rightClickCalls == 1);
        // Move to a new qualifying spot supported by the placed block.
        f.player.x = 1.4;
        f.player.y = 64.5;
        f.player.eyeY = f.player.y + 1.62;
        f.velocity.y = -0.25;
        f.poll(1);
        assert(f.clutch.active() && f.rightClickCalls == 1);
        f.poll(2);
        assert(f.HasSolid(1, 63, 0) && f.rightClickCalls == 2);
        f.poll(3);
        f.poll(4);
        f.released();
    }
    std::cout << "Clutch tests passed\n";
    return 0;
}
