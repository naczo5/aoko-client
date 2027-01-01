#pragma once
// game/mc_189.h
// Minecraft 1.8.9 (Calamus / MCP / SRG) implementation of the shared GameView.

#include "game_view.h"

#include <jni.h>

namespace lc {
namespace game {

class Mc189GameView : public GameView {
public:
    Mc189GameView(JNIEnv* env, jobject mcInstance, jobject gameClassLoader,
                  const RuntimeFlags& flags)
        : env_(env), mcInstance_(mcInstance), classLoader_(gameClassLoader), flags_(flags) {}

    RuntimeFlags runtimeFlags() const override { return flags_; }
    bool readPlayer(PlayerState& out) override;
    int rodFlightTicks(int fallback) override;
    bool readRodBobber(RodBobberState& out) override;
    bool readOnGround(bool& out) override;
    bool readHurtTime(int& out) override;
    bool readPlayerTick(int& out) override;
    bool readSprinting(bool& out) override;
    bool isSolidBlockAt(double x, double y, double z) override;
    bool hasUseCooldown() override;
    bool clearUseCooldown() override;
    bool clearMissDelay() override;
    bool hasJumpCooldown() override;
    bool clearJumpCooldown() override;
    bool readGamma(float& out) override;
    bool writeGamma(float value) override;

    int selectedSlot() override;
    bool selectSlot(int slot) override;
    bool selectSlotField(int slot) override;
    bool readHotbarSlot(int slot, ItemStackInfo& out) override;

    // Optionally transfer the crosshair entity local ref to the caller.
    bool readCrosshairTarget(CrosshairInfo& out, jobject* target);
    bool readCrosshair(CrosshairInfo& out) override;
    bool readSneaking(bool& out) override;
    bool readHealth(float& out) override;
    bool readMaxHealth(float& out) override;
    bool readMotion(MotionState& out) override;
    bool writeMotion(const MotionState& motion) override;
    bool writeHurtTime(int value) override;
    bool readFluidState(bool& inWater, bool& inLava) override;
    bool readFallGuards(FallGuards& out) override;
    bool readWorldIdentity(int& out) override;
    bool readWorldMinY(int& out) override;
    bool findBestToolSlotForLookedBlock(int& outSlot) override;
    bool findBestWeaponSlot(int& outSlot) override;
    bool readBlockReachDistance(double& out) override;
    bool readPartialTicks(float& out) override;
    bool removePotionEffect(PotionEffect effect) override;
    bool queryPotionEffect(PotionEffect effect, PotionEffectStatus& out) override;
    bool armAntiDebuffFogHook() override;

    bool readLook(double& yaw, double& pitch) override;
    bool readBodyYaw(double& bodyYaw) override;
    bool writeLook(double yaw, double pitch, double bodyYaw) override;
    bool readSelectedSlot(int& outSlot) override;
    bool readBlockCell(int x, int y, int z, int& kind) override;
    bool readCellEntitiesEmpty(int x, int y, int z, bool& empty) override;
    bool prepareBlockInMappings() override;
    void resetBlockInMappings() override;

    bool boundKeyDown(BoundKey key) override;
    bool rawKeyDown(RawKey key) override;
    bool readBoundKeyState(BoundKey key, bool& out) override;
    bool readLocalAttackSignal(LocalAttackSignal& out) override;
    bool setBoundKeyPressed(BoundKey key, bool pressed) override;
    bool canSetBoundKey(BoundKey key) override;
    bool rightClickInput() override;

private:
    JNIEnv* env_;
    jobject mcInstance_;
    jobject classLoader_;
    RuntimeFlags flags_;
};

// Drops cached JNI ids/global classes after a remap or detach.
void ResetMc189ViewCaches(JNIEnv* env);

} // namespace game
} // namespace lc
