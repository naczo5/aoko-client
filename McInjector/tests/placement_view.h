#pragma once
#include "../src/main/cpp/block_in_core.h"
#include "../src/main/cpp/game/game_view.h"

#include <algorithm>
#include <cmath>
#include <utility>
#include <vector>

namespace lg = lc::game;

struct Cell { int x; int y; int z; };

class FakeView : public lg::GameView {
public:
    lg::RuntimeFlags flags; lg::PlayerState player;
    int tick = 0;
    bool prepareMappings = true; int prepareMappingsCalls = 0; int resetMappingsCalls = 0;
    bool bodyYawReadOk = false; double bodyYawValue = 0.0;
    double largestYawStep = 0;
    int writeLookCalls = 0; double lastWriteYaw = 0.0, lastWritePitch = 0.0, lastWriteBodyYaw = 0.0;
    int selectedSlot_ = 0; int selectFieldCalls = 0; int lastSelectField = -1;
    lg::ItemStackInfo hotbar[9];
    std::vector<Cell> solids, entities, placedCells;
    bool jumpPressed = false; int jumpInputCalls = 0;
    int rightClickCalls = 0; int clearUseCooldownCalls = 0; int failPlacementsRemaining = 0;
    bool failSelectSlotField = false;
    bool failClearUseCooldown = false;
    int placementLagTicks = 0;
    std::vector<std::pair<int, Cell> > pendingPlacements;
    bool forceStaleCrosshair = false; lg::CrosshairInfo staleCrosshair;

    FakeView() {
        player.available = true; player.positionValid = true; player.rotationValid = true;
        player.x = 0.5; player.y = 64.0; player.z = 0.5; player.yaw = 0.0f; player.pitch = 0.0f;
        player.eyeY = 65.62; player.eyeYValid = true;
        flags.mapped = true; flags.inWorld = true; flags.focused = true;
    }
    bool HasSolid(int x, int y, int z) const {
        for (size_t i = 0; i < solids.size(); ++i)
            if (solids[i].x == x && solids[i].y == y && solids[i].z == z) return true;
        return false;
    }
    bool HasEntity(int x, int y, int z) const {
        for (size_t i = 0; i < entities.size(); ++i)
            if (entities[i].x == x && entities[i].y == y && entities[i].z == z) return true;
        return false;
    }
    void markSolid(int x, int y, int z) { if (!HasSolid(x, y, z)) { Cell c = { x, y, z }; solids.push_back(c); } }
    void markEntity(int x, int y, int z) { Cell c = { x, y, z }; entities.push_back(c); }
    void ComputeCrosshair(lg::CrosshairInfo& out) const {
        out = lg::CrosshairInfo();
        if (!player.available || !player.positionValid || !player.rotationValid) return;
        const double pi = 3.14159265358979323846;
        const double eyeX = player.x, eyeY = player.eyeYValid ? player.eyeY : player.y + 1.62, eyeZ = player.z;
        const double yawRad = player.yaw * pi / 180.0, pitchRad = player.pitch * pi / 180.0;
        const double dx = -std::sin(yawRad) * std::cos(pitchRad);
        const double dy = -std::sin(pitchRad);
        const double dz = std::cos(yawRad) * std::cos(pitchRad);
        int x = static_cast<int>(std::floor(eyeX)), y = static_cast<int>(std::floor(eyeY));
        int z = static_cast<int>(std::floor(eyeZ));
        const int stepX = dx > 0.0 ? 1 : (dx < 0.0 ? -1 : 0);
        const int stepY = dy > 0.0 ? 1 : (dy < 0.0 ? -1 : 0);
        const int stepZ = dz > 0.0 ? 1 : (dz < 0.0 ? -1 : 0);
        const double inf = 1e30;
        double tMaxX = inf, tMaxY = inf, tMaxZ = inf, tDeltaX = inf, tDeltaY = inf, tDeltaZ = inf;
        if (stepX != 0) { tMaxX = (stepX > 0 ? (x + 1 - eyeX) : (x - eyeX)) / dx; tDeltaX = 1.0 / std::fabs(dx); }
        if (stepY != 0) { tMaxY = (stepY > 0 ? (y + 1 - eyeY) : (y - eyeY)) / dy; tDeltaY = 1.0 / std::fabs(dy); }
        if (stepZ != 0) { tMaxZ = (stepZ > 0 ? (z + 1 - eyeZ) : (z - eyeZ)) / dz; tDeltaZ = 1.0 / std::fabs(dz); }
        int face = -1;
        for (int guard = 0; guard < 64; ++guard) {
            if (HasSolid(x, y, z)) {
                out.blockHit = true; out.blockPosValid = true; out.blockFaceValid = face >= 0;
                out.blockX = x; out.blockY = y; out.blockZ = z; out.blockFace = face;
                return;
            }
            const double next = std::min(tMaxX, std::min(tMaxY, tMaxZ));
            if (!(next <= 4.5)) break;
            if (tMaxX <= tMaxY && tMaxX <= tMaxZ) {
                x += stepX; tMaxX += tDeltaX;
                face = stepX > 0 ? static_cast<int>(blockin::Face::West) : static_cast<int>(blockin::Face::East);
            } else if (tMaxY <= tMaxZ) {
                y += stepY; tMaxY += tDeltaY;
                face = stepY > 0 ? static_cast<int>(blockin::Face::Down) : static_cast<int>(blockin::Face::Up);
            } else {
                z += stepZ; tMaxZ += tDeltaZ;
                face = stepZ > 0 ? static_cast<int>(blockin::Face::North) : static_cast<int>(blockin::Face::South);
            }
        }
    }
    lg::RuntimeFlags runtimeFlags() const override { return flags; }
    bool readPlayer(lg::PlayerState& out) override { out = player; return true; }
    bool readOnGround(bool& out) override { out = player.y == 64; return true; }
    bool readPlayerTick(int& out) override { out = tick; return true; }
    bool readCrosshair(lg::CrosshairInfo& out) override {
        if (forceStaleCrosshair) { out = staleCrosshair; return true; }
        ComputeCrosshair(out); return true;
    }
    bool clearUseCooldown() override { ++clearUseCooldownCalls; return !failClearUseCooldown; }
    bool selectSlot(int slot) override { if (slot >= 0 && slot < 9) selectedSlot_ = slot; return true; }
    bool selectSlotField(int slot) override {
        ++selectFieldCalls; lastSelectField = slot;
        if (failSelectSlotField) return false;
        if (slot >= 0 && slot < 9) selectedSlot_ = slot;
        return true;
    }
    bool readHotbarSlot(int slot, lg::ItemStackInfo& out) override { if (slot < 0 || slot >= 9) return false; out = hotbar[slot]; return true; }
    bool setBoundKeyPressed(lg::BoundKey key, bool pressed) override {
        if (key == lg::BoundKey::Jump) { jumpPressed = pressed; ++jumpInputCalls; }
        return true;
    }
    bool canSetBoundKey(lg::BoundKey) override { return true; }
    bool rightClickInput() override {
        ++rightClickCalls;
        if (failPlacementsRemaining > 0) { --failPlacementsRemaining; return true; }
        lg::CrosshairInfo hit; ComputeCrosshair(hit);
        if (!hit.blockHit || !hit.blockPosValid || !hit.blockFaceValid) return true;
        const blockin::BlockPos place = blockin::PlaceCellForTarget(
            blockin::BlockPos(hit.blockX, hit.blockY, hit.blockZ),
            static_cast<blockin::Face>(hit.blockFace));
        if (!HasSolid(place.x, place.y, place.z)) {
            Cell c = { place.x, place.y, place.z };
            if (placementLagTicks > 0) {
                pendingPlacements.push_back(std::make_pair(tick + placementLagTicks, c));
            } else {
                markSolid(place.x, place.y, place.z);
                placedCells.push_back(c);
            }
        }
        return true;
    }
    void FlushPendingPlacements(int currentTick) {
        for (size_t i = 0; i < pendingPlacements.size(); ) {
            if (currentTick >= pendingPlacements[i].first) {
                const Cell c = pendingPlacements[i].second;
                if (!HasSolid(c.x, c.y, c.z)) { markSolid(c.x, c.y, c.z); placedCells.push_back(c); }
                pendingPlacements.erase(pendingPlacements.begin() + static_cast<long>(i));
            } else {
                ++i;
            }
        }
    }
    bool readLook(double& yaw, double& pitch) override { if (!player.rotationValid) return false; yaw = player.yaw; pitch = player.pitch; return true; }
    bool readBodyYaw(double& bodyYaw) override { if (!bodyYawReadOk) return false; bodyYaw = bodyYawValue; return true; }
    bool writeLook(double yaw, double pitch, double bodyYaw) override {
        largestYawStep = std::max(largestYawStep, std::fabs(yaw - player.yaw));
        ++writeLookCalls; lastWriteYaw = yaw; lastWritePitch = pitch; lastWriteBodyYaw = bodyYaw;
        player.yaw = static_cast<float>(yaw); player.pitch = static_cast<float>(pitch);
        if (bodyYawReadOk) bodyYawValue = bodyYaw;
        return true;
    }
    bool readSelectedSlot(int& out) override { out = selectedSlot_; return true; }
    bool readBlockCell(int x, int y, int z, int& kind) override { kind = HasSolid(x, y, z) ? 1 : 0; return true; }
    bool readCellEntitiesEmpty(int x, int y, int z, bool& empty) override { empty = !HasEntity(x, y, z); return true; }
    bool prepareBlockInMappings() override { ++prepareMappingsCalls; return prepareMappings; }
    void resetBlockInMappings() override { ++resetMappingsCalls; }
    int selectedSlot() override { return selectedSlot_; }
    bool readHurtTime(int& out) override { out = 0; return false; }
    bool readSprinting(bool& out) override { out = false; return false; }
    bool isSolidBlockAt(double, double, double) override { return false; }
    bool hasUseCooldown() override { return false; } bool clearMissDelay() override { return false; }
    bool writeMotion(const lg::MotionState&) override { return false; }
    bool readSneaking(bool& out) override { out = false; return false; }
    bool readHealth(float& out) override { out = 20.0f; return false; }
    bool readMotion(lg::MotionState& out) override { out = lg::MotionState(); return false; }
    bool writeHurtTime(int) override { return false; } bool readFluidState(bool& w, bool& l) override { w = false; l = false; return false; }
    bool readWorldIdentity(int& out) override { out = 1; return false; } bool findBestToolSlotForLookedBlock(int& out) override { out = -1; return false; }
    bool findBestWeaponSlot(int& out) override { out = -1; return false; } bool readBlockReachDistance(double& out) override { out = 4.5; return false; }
    bool readPartialTicks(float& out) override { out = 1.0f; return false; } bool removePotionEffect(lg::PotionEffect) override { return false; }
    bool queryPotionEffect(lg::PotionEffect, lg::PotionEffectStatus& out) override { out = lg::PotionEffectStatus(); return false; }
    bool armAntiDebuffFogHook() override { return false; } bool boundKeyDown(lg::BoundKey) override { return false; }
    bool rawKeyDown(lg::RawKey) override { return false; }
};

static lg::ItemStackInfo CoverStack() {
    lg::ItemStackInfo info; info.empty = false; info.count = 64; info.blockItem = true;
    info.blockItemClassKnown = true; info.coverKey = "block.minecraft.stone"; return info;
}
