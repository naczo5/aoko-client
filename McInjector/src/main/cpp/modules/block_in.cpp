// modules/block_in.cpp
// Shared BlockIn implementation used by both native bridges.

#include "block_in.h"
#include "placement.h"

#include <cmath>
#include <string>

namespace lc {
namespace game {

namespace {

const DWORD kBlockInSafetyTimeoutMs = 20000;
const DWORD kBlockInActivationWaitMs = 3000;
const DWORD kBlockInLogIntervalMs = 2000;

void SetBlockInStatus(BridgeContext& ctx, const char* reason) {
    ctx.setModuleStatus("blockin", reason ? std::string(reason) : std::string());
}

void LogBlockInRateLimited(BridgeContext& ctx, const std::string& message) {
    ctx.logRateLimited("blockin", "BlockIn: " + message, kBlockInLogIntervalMs);
}

bool ApplyBlockInLook(GameView& view, double yaw, double pitch, double bodyYaw) {
    return view.writeLook(yaw, std::max(-90.0, std::min(90.0, pitch)), bodyYaw);
}

bool StepBlockInLook(GameView& view, blockin::Sequence& state, int tick,
                     double yaw, double pitch) {
    double nextYaw = yaw, nextPitch = pitch;
    blockin::StepRotationToward(yaw, pitch, state.aimYaw, state.aimPitch,
                                state.aimYawStep, state.aimPitchStep, &nextYaw, &nextPitch);
    // JNI stores floats. Rewriting the same rounded angle every tick would
    // restart the settle window indefinitely after many accumulated turns.
    const float writeYaw = static_cast<float>(nextYaw);
    const float writePitch = static_cast<float>(nextPitch);
    if (writeYaw == yaw && writePitch == pitch) return true;
    if (!ApplyBlockInLook(view, writeYaw, writePitch, writeYaw)) return false;
    blockin::RecordLookWrite(state, tick, writeYaw, writePitch);
    return true;
}

bool BlockInLookMatches(GameView& view, double yaw, double pitch) {
    double currentYaw = 0.0;
    double currentPitch = 0.0;
    if (!view.readLook(currentYaw, currentPitch)) return false;
    return std::isfinite(currentYaw) && std::isfinite(currentPitch) &&
           std::fabs(blockin::YawDifference(currentYaw, yaw)) <= 1.0 &&
           std::fabs(currentPitch - pitch) <= 1.0;
}

bool ReadBlockInPlayer(GameView& view, blockin::Vec3& feet,
                       blockin::Vec3& eye, double& yawOut, double& pitchOut) {
    PlayerState player;
    if (!view.readPlayer(player) || !player.available || !player.positionValid) {
        return false;
    }
    if (!std::isfinite(player.x) || !std::isfinite(player.y) ||
        !std::isfinite(player.z)) {
        return false;
    }
    // Legacy fell back to 1.62 when getEyeHeight was unresolved; the modern
    // view only marks BlockIn mappings ready when getEyeY resolved.
    const double eyeY = player.eyeYValid ? player.eyeY : player.y + 1.62;
    if (!std::isfinite(eyeY)) return false;
    double yaw = 0.0;
    double pitch = 0.0;
    if (!view.readLook(yaw, pitch) || !std::isfinite(yaw) ||
        !std::isfinite(pitch)) {
        return false;
    }
    feet = blockin::Vec3(player.x, player.y, player.z);
    eye = blockin::Vec3(player.x, eyeY, player.z);
    yawOut = yaw;
    pitchOut = pitch;
    return true;
}

bool ReadBlockInHotbar(GameView& view, bool usable[blockin::kHotbarSlots],
                       int* currentOut) {
    if (!usable || !currentOut) return false;
    for (int i = 0; i < blockin::kHotbarSlots; ++i) usable[i] = false;
    int current = blockin::kInvalidSlot;
    if (!view.readSelectedSlot(current)) return false;
    *currentOut = current;
    for (int slot = 0; slot < blockin::kHotbarSlots; ++slot) {
        ItemStackInfo info;
        if (!view.readHotbarSlot(slot, info)) return false;
        usable[slot] = IsUsableCoverStack(info);
    }
    return true;
}

// Restores the temporary slot and look only when the player has not moved
// them during the run. The slot write is the raw selected-slot field write the
// transaction paths use; the held-item sync cache is deliberately left alone
// so vanilla emits C09 only when the slot actually differs.
void RestoreBlockInSlotAndLook(GameView& view, blockin::Sequence& state,
                               bool hasBodyYaw, double originalBodyYaw) {
    if (state.slotChanged) {
        int currentSlot = blockin::kInvalidSlot;
        if (!view.readSelectedSlot(currentSlot)) {
            // Leave slotChanged set, matching the legacy failed-read path.
        } else if (currentSlot == state.targetSlot) {
            if (view.selectSlotField(state.originalSlot)) {
                state.slotChanged = false;
            }
        } else {
            // A different selected slot belongs to the player; do not clobber it.
            state.slotChanged = false;
        }
    }
    if (state.lookChanged) {
        // Do not overwrite a camera turn the player made during the run.
        if (BlockInLookMatches(view, state.writtenYaw, state.writtenPitch)) {
            const double restoreYaw =
                state.writtenYaw + rotation::YawDelta(state.writtenYaw, state.originalYaw);
            const double rawBodyYaw =
                hasBodyYaw ? originalBodyYaw : state.originalYaw;
            const double restoreBodyYaw =
                restoreYaw + rotation::YawDelta(restoreYaw, rawBodyYaw);
            ApplyBlockInLook(view, restoreYaw,
                             state.originalPitch,
                             restoreBodyYaw);
        }
        state.lookChanged = false;
    }
}

// 1 = placeable, 0 = skip this target, -1 = query failed.
int BlockInCheckTargetCell(GameView& view, BlockInCellCache& cache,
                           const blockin::PlacementTarget& target,
                           const blockin::BlockPos& origin,
                           const blockin::Vec3& feet) {
    const blockin::BlockPos head(origin.x, origin.y + 1, origin.z);
    if (blockin::SamePos(target.placeCell, origin) ||
        blockin::SamePos(target.placeCell, head)) {
        return 0;
    }
    if (blockin::SamePos(target.support, origin) ||
        blockin::SamePos(target.support, head)) {
        return 0;
    }
    if (blockin::CellCollidesWithPlayer(target.placeCell, feet)) return 0;
    int kind = -1;
    if (!cache.Lookup(view, target.placeCell, &kind)) return -1;
    if (kind != 0) return 0;
    const int entityState = BlockInEntityQuery(view, target.placeCell);
    if (entityState < 0) return -1;
    if (entityState == 0) return 0;
    if (!cache.Lookup(view, target.support, &kind)) return -1;
    if (kind != 1) return 0;
    return 1;
}

bool BlockInCrosshairMatches(GameView& view,
                             const blockin::BlockPos& support,
                             blockin::Face face) {
    CrosshairInfo hit;
    if (!view.readCrosshair(hit)) return false;
    if (!hit.blockHit || !hit.blockPosValid || !hit.blockFaceValid) {
        return false;
    }
    return hit.blockX == support.x && hit.blockY == support.y &&
           hit.blockZ == support.z &&
           hit.blockFace == static_cast<int>(face);
}

} // namespace

BlockInModule::BlockInModule()
    : mutex_(), state_(), active_(false), triggerRequested_(false),
      pendingTrigger_(false), startedAtMs_(0), waitStartMs_(0), lastTick_(-1),
      hasBodyYaw_(false), originalBodyYaw_(0.0) {}

void BlockInModule::requestRun() {
    triggerRequested_.store(true, std::memory_order_release);
}

void BlockInModule::cancelPending(BridgeContext& ctx) {
    // Serialize with tick so a trigger consumed just before this call cannot
    // re-arm pendingTrigger_ after cancellation. Never touches an active run's
    // ownership or restore state.
    LockGuard lock(mutex_);
    triggerRequested_.store(false, std::memory_order_release);
    pendingTrigger_.store(false, std::memory_order_release);
    waitStartMs_ = 0;
    // Only clear the waiting status for an idle run; an active run owns its
    // restore status and ownership until finishRun.
    if (state_.phase == blockin::Phase::Idle)
        SetBlockInStatus(ctx, "");
}

bool BlockInModule::active() const {
    return active_.load(std::memory_order_acquire);
}

bool BlockInModule::pending() const {
    LockGuard lock(mutex_);
    return pendingTrigger_.load(std::memory_order_acquire) ||
           triggerRequested_.load(std::memory_order_acquire);
}

// Re-read the completed walls. A click alone does not establish support.
bool BlockInModule::startRoof(GameView& view, BridgeContext& ctx, int tick) {
    if (roofAttempted_) return false;
    const blockin::BlockPos origin = state_.originFeet;
    const blockin::BlockPos roof(origin.x, origin.y + 2, origin.z);
    BlockInCellCache cache;
    int kind = -1;
    bool grounded = false;
    ItemStackInfo stack;
    if (!view.readHotbarSlot(state_.targetSlot, stack) || !IsUsableCoverStack(stack) ||
        !cache.Lookup(view, roof, &kind) || kind != 0 ||
        BlockInEntityQuery(view, roof) != 1 ||
        !view.readOnGround(grounded) || !grounded ||
        !view.canSetBoundKey(BoundKey::Jump) || view.boundKeyDown(BoundKey::Jump)) return false;

    const int quadrant = blockin::YawQuadrant(state_.originalYaw);
    for (int i = 3; i >= 0; --i) {
        const blockin::BlockPos offset = blockin::WallColumnOffset(i, quadrant);
        const blockin::BlockPos edge = blockin::AddPos(roof, offset);
        const blockin::BlockPos wall(edge.x, edge.y - 1, edge.z);
        if (!cache.Lookup(view, wall, &kind) || kind != 1 ||
            !cache.Lookup(view, edge, &kind) || kind != 0 ||
            BlockInEntityQuery(view, edge) != 1) continue;

        jumpLease_ = ctx.ownership().acquireLease(Resource::Jump, Owner::BlockIn);
        if (!jumpLease_.held()) return false;
        if (!view.setBoundKeyPressed(BoundKey::Jump, true)) {
            jumpLease_.release();
            return false;
        }
        roofAttempted_ = true;
        roofWaitStartMs_ = 0;
        roofWaitStartTick_ = 0;
        jumpTick_ = tick;
        jumpMs_ = GetTickCount();
        blockin::PlacementTarget& top = state_.targets[0];
        top.support = wall;
        top.placeCell = edge;
        top.face = blockin::Face::Up;
        top.hitPoint = blockin::Vec3(edge.x + 0.5, edge.y, edge.z + 0.5);
        blockin::PlacementTarget& cap = state_.targets[1];
        cap.support = edge;
        cap.placeCell = roof;
        cap.face = blockin::FaceToward(edge, roof);
        cap.hitPoint = blockin::Vec3(edge.x + 0.5 - offset.x * 0.5, edge.y + 0.5,
                                    edge.z + 0.5 - offset.z * 0.5);
        state_.targetCount = 2;
        state_.targetIndex = 0;
        state_.targetAttempts = 0;
        return true;
    }
    return false;
}

void BlockInModule::releaseJump(GameView& view) {
    if (jumpLease_.held() && (view.boundKeyDown(BoundKey::Jump) ||
        view.setBoundKeyPressed(BoundKey::Jump, false))) jumpLease_.release();
}

void BlockInModule::releaseOwnership(BridgeContext& ctx) {
    lookLease_.release();
    jumpLease_.release();
    roofAttempted_ = false;
    roofWaitStartMs_ = 0;
    roofWaitStartTick_ = 0;
    roofEdgeClicked_ = false;
    ctx.ownership().release(Resource::Hotbar, Owner::BlockIn);
    ctx.ownership().release(Resource::UseItem, Owner::BlockIn);
}

void BlockInModule::beginRestore(GameView& view, int tick) {
    blockin::BeginRestore(state_, tick);
    awaitingCrosshair_ = false;
    releaseJump(view);
    RestoreBlockInSlotAndLook(view, state_, hasBodyYaw_, originalBodyYaw_);
}

void BlockInModule::finishRun(BridgeContext& ctx, const char* status) {
    state_.Reset();
    active_.store(false, std::memory_order_release);
    pendingTrigger_.store(false, std::memory_order_release);
    startedAtMs_ = 0;
    waitStartMs_ = 0;
    hasBodyYaw_ = false;
    originalBodyYaw_ = 0.0;
    lastTick_ = -1;
    hasClicked_ = false;
    lastClickTick_ = 0;
    advancedCurrentUse_ = false;
    hasLastPlaceCell_ = false;
    lastPlaceCell_ = blockin::BlockPos();
    awaitingCrosshair_ = false;
    crosshairWaitStartTick_ = 0;
    releaseOwnership(ctx);
    SetBlockInStatus(ctx, status ? status : "");
}

void BlockInModule::abortRun(BridgeContext& ctx, GameView& view) {
    int tick = 0;
    if (view.readPlayerTick(tick)) {
        beginRestore(view, tick);
        return;
    }
    // No player tick available: restore synchronously and finish now instead
    // of leaving the run stuck in the restore settle phase.
    releaseJump(view);
    RestoreBlockInSlotAndLook(view, state_, hasBodyYaw_, originalBodyYaw_);
    finishRun(ctx);
}

void BlockInModule::reset(BridgeContext& ctx, GameView& view) {
    LockGuard lock(mutex_);
    triggerRequested_.store(false, std::memory_order_release);
    releaseJump(view);
    RestoreBlockInSlotAndLook(view, state_, hasBodyYaw_, originalBodyYaw_);
    finishRun(ctx);
    startedAtMs_ = 0;
    view.resetBlockInMappings();
}

void BlockInModule::clearState(BridgeContext& ctx) {
    LockGuard lock(mutex_);
    triggerRequested_.store(false, std::memory_order_release);
    finishRun(ctx);
}

bool BlockInModule::preAimTarget(GameView& view, const lc::SharedConfig& cfg,
                                 int tick,
                                 const blockin::PlacementTarget& target,
                                 const blockin::Vec3& aimEye,
                                 double yaw, double pitch) {
    const blockin::Angles angles = blockin::AnglesTo(aimEye, target.hitPoint);
    double yawStep = 0.0;
    double pitchStep = 0.0;
    ++state_.rotationSeed;
    blockin::ChooseAimStepsForDelay(state_.rotationSeed, cfg.blockInDelayMs,
                                    &yawStep, &pitchStep);
    awaitingCrosshair_ = false;
    blockin::SetAim(state_, tick, state_.targetIndex, target, target.hitPoint,
                    angles, yawStep, pitchStep);
    return StepBlockInLook(view, state_, tick, yaw, pitch);
}

bool BlockInModule::aimNextTarget(BridgeContext& ctx, GameView& view,
                                  const lc::SharedConfig& cfg, int tick,
                                  const blockin::BlockPos& origin,
                                  const blockin::Vec3& feet,
                                  const blockin::Vec3& eye,
                                  double yaw, double pitch,
                                  const blockin::BlockPos* ignored,
                                  int ignoredCount) {
    BlockInCellCache cache;
    while (!state_.hasAim && state_.targetIndex < state_.targetCount) {
        const blockin::PlacementTarget target = state_.targets[state_.targetIndex];
        const int cellState = BlockInCheckTargetCell(view, cache, target, origin, feet);
        if (cellState < 0) {
            SetBlockInStatus(ctx, "Missing Block In placement mappings");
            return false;
        }
        if (cellState == 0) {
            blockin::AdvanceTarget(state_);
            continue;
        }
        bool aimed = false;
        while (state_.targetAttempts < blockin::kMaxAimAttempts) {
            const int attempt = state_.targetAttempts;
            const blockin::Vec3 point = blockin::NudgeFacePoint(
                target.support, target.face, target.hitPoint, attempt);
            const int hitState = BlockInCheckTargetHit(
                view, cache, target, point, eye, ignored, ignoredCount);
            if (hitState < 0) {
                SetBlockInStatus(ctx, "Missing Block In placement mappings");
                return false;
            }
            if (hitState == 0) {
                blockin::RecordAimMiss(state_);
                continue;
            }
            blockin::Vec3 aimEye = eye;
            if (roofAttempted_ && state_.targetIndex == 0 &&
                !blockin::IsEyeInFrontOfFace(eye, target.support,
                                             blockin::Face::Up)) {
                // Aim for the apex only before the live eye clears the wall top.
                aimEye.y = origin.y + 2.70;
            }
            const blockin::Angles angles = blockin::AnglesTo(aimEye, point);
            double yawStep = 0.0;
            double pitchStep = 0.0;
            ++state_.rotationSeed;
            blockin::ChooseAimStepsForDelay(state_.rotationSeed, cfg.blockInDelayMs,
                                            &yawStep, &pitchStep);
            awaitingCrosshair_ = false;
            blockin::SetAim(state_, tick, state_.targetIndex, target, point,
                            angles, yawStep, pitchStep);
            if (!StepBlockInLook(view, state_, tick, yaw, pitch)) {
                beginRestore(view, tick);
                return false;
            }
            aimed = true;
            break;
        }
        if (!aimed) {
            blockin::AdvanceTarget(state_);
            continue;
        }
        return true;
    }
    return state_.hasAim;
}

void BlockInModule::tryClickCurrentTarget(BridgeContext& ctx, GameView& view,
                                          const lc::SharedConfig& cfg, int tick,
                                          const blockin::BlockPos& origin,
                                          const blockin::Vec3& feet,
                                          const blockin::Vec3& eye,
                                          const blockin::BlockPos* ignored,
                                          int ignoredCount,
                                          bool fastCrosshairPoll) {
    if (!BlockInLookMatches(view, state_.aimYaw, state_.aimPitch)) {
        awaitingCrosshair_ = false;
        blockin::RetryAim(state_);
        return;
    }
    if (fastCrosshairPoll) {
        if (!BlockInCrosshairMatches(view, state_.currentTarget.support,
                                     state_.currentTarget.face)) {
            return;
        }
    }
    BlockInCellCache cache;
    const int cellState = BlockInCheckTargetCell(
        view, cache, state_.currentTarget, origin, feet);
    if (cellState < 0) {
        awaitingCrosshair_ = false;
        SetBlockInStatus(ctx, "Missing Block In placement mappings");
        return;
    }
    if (cellState == 0) {
        awaitingCrosshair_ = false;
        blockin::AdvanceTarget(state_);
        return;
    }
    const int hitState = BlockInCheckTargetHit(
        view, cache, state_.currentTarget, state_.hitPoint, eye, ignored, ignoredCount);
    if (hitState < 0) {
        awaitingCrosshair_ = false;
        SetBlockInStatus(ctx, "Missing Block In placement mappings");
        return;
    }
    if (hitState == 0) {
        LogBlockInRateLimited(ctx,
            "placement ray no longer hits the planned support face");
        awaitingCrosshair_ = false;
        blockin::RetryAim(state_);
        return;
    }
    if (!fastCrosshairPoll &&
        !BlockInCrosshairMatches(view, state_.currentTarget.support,
                                 state_.currentTarget.face)) {
        if (!awaitingCrosshair_) {
            awaitingCrosshair_ = true;
            crosshairWaitStartTick_ = tick;
            return;
        }
        if (blockin::HasElapsedTicks(tick, crosshairWaitStartTick_,
                                     blockin::kCrosshairWaitTicks)) {
            LogBlockInRateLimited(ctx,
                "crosshair hit does not match the planned support face");
            awaitingCrosshair_ = false;
            blockin::RetryAim(state_);
        }
        return;
    }

    ItemStackInfo held;
    if (!view.readHotbarSlot(state_.targetSlot, held) || !IsUsableCoverStack(held)) {
        awaitingCrosshair_ = false;
        beginRestore(view, tick);
        return;
    }
    if (blockin::ShouldClearUseCooldown(cfg.blockInDelayMs) &&
        !view.clearUseCooldown()) {
        LogBlockInRateLimited(ctx,
            "use cooldown field unavailable; placement may wait for vanilla cooldown");
    }
    if (!view.rightClickInput()) {
        LogBlockInRateLimited(ctx, "right-click input failed");
        awaitingCrosshair_ = false;
        beginRestore(view, tick);
        return;
    }
    awaitingCrosshair_ = false;
    hasClicked_ = true;
    lastClickTick_ = tick;
    advancedCurrentUse_ = false;
    hasLastPlaceCell_ = true;
    lastPlaceCell_ = state_.currentTarget.placeCell;
    if (roofAttempted_ && state_.targetIndex == 0) {
        roofEdgeClicked_ = true;
    }
    blockin::RecordUse(state_, tick, cfg.blockInDelayMs);
}

void BlockInModule::resetMappings(GameView& view) {
    view.resetBlockInMappings();
}

void BlockInModule::tick(BridgeContext& ctx, GameView& view,
                         const lc::SharedConfig& cfg,
                         const BlockInBusy& busy) {
    LockGuard lock(mutex_);

    if (jumpLease_.held() && GetTickCount() - jumpMs_ >= 100) releaseJump(view);
    const bool requested =
        triggerRequested_.exchange(false, std::memory_order_acq_rel);
    if (requested) {
        if (state_.phase != blockin::Phase::Idle) {
            // A second press while a run is in flight cancels it cleanly and
            // restores the owned slot/look.
            pendingTrigger_ = false;
            waitStartMs_ = 0;
            abortRun(ctx, view);
            return;
        }
        if (cfg.blockInEnabled) {
            if (pendingTrigger_) {
                // Second press while waiting cancels the pending run.
                pendingTrigger_ = false;
                waitStartMs_ = 0;
                SetBlockInStatus(ctx, "");
                return;
            }
            pendingTrigger_ = true;
            waitStartMs_ = 0;
        }
    }

    if (!cfg.blockInEnabled && state_.phase == blockin::Phase::Idle) {
        pendingTrigger_.store(false, std::memory_order_release);
        waitStartMs_ = 0;
        SetBlockInStatus(ctx, "");
        return;
    }

    if (state_.phase == blockin::Phase::Idle) {
        if (!pendingTrigger_) return;

        const RuntimeFlags flags = view.runtimeFlags();
        const bool inWorld = flags.mapped && flags.inWorld;
        if (!inWorld || flags.screenOpen || flags.worldTransitionActive ||
            !flags.focused) {
            // A pending trigger never survives disable, a GUI, focus loss or a
            // world change.
            pendingTrigger_ = false;
            waitStartMs_ = 0;
            SetBlockInStatus(ctx, "");
            return;
        }

        const DWORD waitNow = GetTickCount();
        if (waitStartMs_ == 0) waitStartMs_ = waitNow;
        if (waitNow - waitStartMs_ >= kBlockInActivationWaitMs) {
            pendingTrigger_ = false;
            waitStartMs_ = 0;
            SetBlockInStatus(ctx,
                "Activation timed out while another action held the hand");
            return;
        }

        if (busy.any()) {
            SetBlockInStatus(ctx, "Waiting for another action to finish");
            return;
        }
        if (!view.prepareBlockInMappings()) {
            LogBlockInRateLimited(ctx, "placement mappings unavailable");
            SetBlockInStatus(ctx, "Missing Block In placement mappings");
            return;
        }

        int tick = 0;
        if (!view.readPlayerTick(tick)) return;

        blockin::Vec3 feet;
        blockin::Vec3 eye;
        double yaw = 0.0;
        double pitch = 0.0;
        if (!ReadBlockInPlayer(view, feet, eye, yaw, pitch)) return;

        bool usable[blockin::kHotbarSlots] = {};
        int currentSlot = blockin::kInvalidSlot;
        if (!ReadBlockInHotbar(view, usable, &currentSlot)) return;

        const int targetSlot = blockin::SelectCoverSlot(currentSlot, usable);
        if (targetSlot == blockin::kInvalidSlot) {
            pendingTrigger_ = false;
            waitStartMs_ = 0;
            SetBlockInStatus(ctx, "No usable cover block in hotbar");
            return;
        }

        const blockin::BlockPos origin = blockin::BlockPosFromVec(feet);
        blockin::PlacementTarget plan[blockin::kMaxTargets];
        BlockInCellCache planCache;
        auto kindFn = [&](const blockin::BlockPos& cell) -> int {
            int kind = -1;
            if (!planCache.Lookup(view, cell, &kind)) return -1;
            return kind == 0 ? 0 : (kind == 1 ? 1 : -1);
        };
        // A nearby defense can be hidden behind another block. Check the
        // whole chain before committing to it, then recheck each live click.
        const blockin::BlockPos ignored[] = {
            origin, blockin::BlockPos(origin.x, origin.y + 1, origin.z)
        };
        auto checkRoof = [&](blockin::PlacementTarget* path, int count) -> int {
            for (int i = 0; i < count; ++i) {
                blockin::PlacementTarget& target = path[i];
                if (blockin::CellCollidesWithPlayer(target.placeCell, feet)) return 0;
                const int empty = BlockInEntityQuery(view, target.placeCell);
                if (empty != 1) return empty;
                bool reachable = false;
                for (int attempt = 0; attempt < blockin::kMaxAimAttempts; ++attempt) {
                    const blockin::Vec3 point = blockin::NudgeFacePoint(
                        target.support, target.face, target.hitPoint, attempt);
                    const int hit = BlockInCheckTargetHit(
                        view, planCache, target, point, eye, ignored, 2);
                    if (hit < 0) return -1;
                    if (hit == 1) {
                        target.hitPoint = point;
                        reachable = true;
                        break;
                    }
                }
                if (!reachable) return 0;
            }
            return 1;
        };
        const int planCount = blockin::BuildBlockInPlan(
            origin, yaw, kindFn, plan, blockin::kMaxTargets, checkRoof);
        if (planCount < 0) {
            SetBlockInStatus(ctx, "Missing Block In placement mappings");
            return;
        }
        if (planCount == 0 && kindFn(blockin::BlockPos(origin.x, origin.y + 2, origin.z)) != 0) {
            pendingTrigger_ = false;
            waitStartMs_ = 0;
            SetBlockInStatus(ctx, "");
            return;
        }

        bool hasBodyYaw = false;
        double originalBodyYaw = 0.0;
        double bodyYaw = 0.0;
        if (view.readBodyYaw(bodyYaw) && std::isfinite(bodyYaw)) {
            hasBodyYaw = true;
            originalBodyYaw = bodyYaw;
        }

        if (!ctx.ownership().acquire(Resource::Hotbar, Owner::BlockIn)) {
            SetBlockInStatus(ctx, "Waiting for another action to finish");
            return;
        }
        if (!ctx.ownership().acquire(Resource::UseItem, Owner::BlockIn)) {
            ctx.ownership().release(Resource::Hotbar, Owner::BlockIn);
            SetBlockInStatus(ctx, "Waiting for another action to finish");
            return;
        }

        lookLease_ = ctx.ownership().acquireLease(Resource::Look, Owner::BlockIn);
        if (!lookLease_.held()) {
            releaseOwnership(ctx);
            SetBlockInStatus(ctx, "Waiting for another action to finish");
            return;
        }

        // Ownership is held from here through the restore settle tick.
        pendingTrigger_ = false;
        waitStartMs_ = 0;
        hasBodyYaw_ = hasBodyYaw;
        originalBodyYaw_ = originalBodyYaw;
        blockin::BeginRun(state_, tick, currentSlot, targetSlot, origin, feet,
                          yaw, pitch, plan, planCount);
        active_.store(true, std::memory_order_release);
        startedAtMs_ = GetTickCount();
        lastTick_ = tick;
        SetBlockInStatus(ctx, "");
        if (state_.slotChanged && !view.selectSlotField(targetSlot)) {
            LogBlockInRateLimited(ctx, "cover block selection failed");
            finishRun(ctx, "Cover block selection failed");
            return;
        }
        if (state_.targetIndex < state_.targetCount) {
            aimNextTarget(ctx, view, cfg, tick, origin, feet, eye, yaw, pitch,
                          ignored, 2);
        }
        if (state_.phase == blockin::Phase::Active && state_.hasAim &&
            (!hasClicked_ || lastClickTick_ != tick) &&
            blockin::CanUseNow(state_, tick,
                               blockin::AimSettleTicksForDelay(cfg.blockInDelayMs))) {
            tryClickCurrentTarget(ctx, view, cfg, tick, origin, feet, eye,
                                  ignored, 2);
        }
        return;
    }

    const DWORD nowMs = GetTickCount();
    const bool timedOut = nowMs - startedAtMs_ >= kBlockInSafetyTimeoutMs;

    if (state_.phase == blockin::Phase::Restoring) {
        int tick = 0;
        const bool tickOk = view.readPlayerTick(tick);
        releaseJump(view);
        if ((tickOk && blockin::RestoreReady(state_, tick) && !jumpLease_.held()) || timedOut) {
            finishRun(ctx);
        }
        return;
    }

    if (timedOut) {
        abortRun(ctx, view);
        return;
    }

    const RuntimeFlags flags = view.runtimeFlags();
    const bool inWorld = flags.mapped && flags.inWorld;
    if (!cfg.blockInEnabled || !inWorld || flags.screenOpen ||
        flags.worldTransitionActive || !flags.focused) {
        abortRun(ctx, view);
        return;
    }

    if (!view.prepareBlockInMappings()) {
        LogBlockInRateLimited(ctx, "placement mappings unavailable");
        return;
    }

    int tick = 0;
    if (!view.readPlayerTick(tick)) return;

    blockin::Vec3 feet;
    blockin::Vec3 eye;
    double yaw = 0.0;
    double pitch = 0.0;
    if (!ReadBlockInPlayer(view, feet, eye, yaw, pitch)) return;

    bool onGround = true;
    if (!view.readOnGround(onGround) && roofAttempted_) {
        beginRestore(view, tick);
        return;
    }
    const blockin::BlockPos origin = state_.originFeet;
    const blockin::BlockPos currentCell = blockin::BlockPosFromVec(feet);
    bool abort = currentCell.x != origin.x || currentCell.z != origin.z;
    if (std::fabs(feet.x - state_.originPos.x) > 0.15 ||
        std::fabs(feet.z - state_.originPos.z) > 0.15) {
        abort = true;
    }
    if (std::fabs(feet.y - state_.originPos.y) > 1.75) abort = true;
    if (onGround && std::fabs(feet.y - state_.originPos.y) > 0.6) abort = true;
    if (state_.lookChanged && (std::fabs(blockin::YawDifference(yaw, state_.writtenYaw)) > 1.0 ||
                               std::fabs(pitch - state_.writtenPitch) > 1.0)) {
        state_.lookChanged = false;
        abort = true;
    }
    if (!abort) {
        int currentSlot = blockin::kInvalidSlot;
        if (!view.readSelectedSlot(currentSlot)) {
            abort = true;
        } else if (currentSlot != state_.targetSlot) {
            abort = true;
        }
    }
    if (abort) {
        beginRestore(view, tick);
        return;
    }

    const int settleTicks = blockin::AimSettleTicksForDelay(cfg.blockInDelayMs);
    const blockin::BlockPos head(origin.x, origin.y + 1, origin.z);
    blockin::BlockPos ignored[4] = {
        origin,
        head,
        blockin::BlockPosFromVec(feet),
        blockin::BlockPosFromVec(blockin::Vec3(feet.x, feet.y + 1.8, feet.z))
    };

    // Re-poll a live crosshair match on the fast worker cadence without
    // burning an extra tick or discarding a valid aim point.
    if (lastTick_ == tick) {
        if (awaitingCrosshair_ && (!hasClicked_ || lastClickTick_ != tick) &&
            blockin::CanUseNow(state_, tick, settleTicks) &&
            !(roofAttempted_ && state_.targetIndex == 1 && !onGround) &&
            !(roofAttempted_ && state_.targetIndex == 0 &&
              !blockin::IsEyeInFrontOfFace(eye, state_.targets[0].support,
                                           blockin::Face::Up))) {
            tryClickCurrentTarget(ctx, view, cfg, tick, origin, feet, eye,
                                  ignored, 4, true);
        }
        return;
    }
    lastTick_ = tick;
    releaseJump(view);

    // Hold the just-clicked look and slot for one grace tick unless the placed
    // cell is already solid in the world, preventing queued SendInput clicks
    // from redirecting onto the next target or restored slot/look.
    if (hasLastPlaceCell_ && state_.awaitingAdvance) {
        int placedKind = -1;
        if (view.readBlockCell(lastPlaceCell_.x, lastPlaceCell_.y,
                               lastPlaceCell_.z, placedKind) &&
            placedKind == 1) {
            hasLastPlaceCell_ = false;
        } else if (!blockin::HasElapsedTicks(tick, state_.lastUseTick, 2)) {
            return;
        }
    }

    if (state_.phase == blockin::Phase::Selecting) {
        if (!blockin::SelectingDone(state_, tick)) {
            if (!state_.hasAim && state_.targetIndex < state_.targetCount) {
                aimNextTarget(ctx, view, cfg, tick, origin, feet, eye, yaw, pitch,
                              ignored, 4);
            } else if (state_.hasAim &&
                       !StepBlockInLook(view, state_, tick, yaw, pitch)) {
                beginRestore(view, tick);
            }
            return;
        }
    }

    if (state_.awaitingAdvance) {
        if (blockin::PostUseDelayComplete(state_, tick)) {
            if (!advancedCurrentUse_) {
                blockin::AdvanceTarget(state_);
            }
            advancedCurrentUse_ = false;
            hasLastPlaceCell_ = false;
            state_.awaitingAdvance = false;
        } else if (tick != state_.lastUseTick && !advancedCurrentUse_) {
            const int nextIndex = state_.targetIndex + 1;
            const bool dependsOnUnconfirmedPlace =
                hasLastPlaceCell_ && nextIndex < state_.targetCount &&
                blockin::SamePos(state_.targets[nextIndex].support, lastPlaceCell_);
            if (!dependsOnUnconfirmedPlace) {
                blockin::AdvanceTarget(state_);
                advancedCurrentUse_ = true;
            } else {
                // Keep waiting until the previous block confirms or the post-use
                // delay expires so dependent head/roof targets are never skipped.
                return;
            }
        }
    }

    if (state_.targetIndex >= state_.targetCount) {
        if (state_.awaitingAdvance) return;
        if (!roofAttempted_) {
            const Owner jumpOwner = ctx.ownership().ownerOf(Resource::Jump);
            const bool foreignJump = jumpOwner != Owner::None &&
                jumpOwner != Owner::BlockIn;
            bool grounded = false;
            const bool groundKnown = view.readOnGround(grounded);
            const bool airborne = !groundKnown || !grounded;
            if (foreignJump || airborne) {
                const DWORD nowMs = GetTickCount();
                if (roofWaitStartMs_ == 0) {
                    roofWaitStartMs_ = nowMs;
                    roofWaitStartTick_ = tick;
                }
                const bool wallElapsed =
                    static_cast<DWORD>(nowMs - roofWaitStartMs_) >= 1000u;
                const bool tickElapsed = tick >= roofWaitStartTick_ &&
                    tick - roofWaitStartTick_ >= 20;
                if (!wallElapsed && !tickElapsed) {
                    return; // Let Jump Reset finish and the player land.
                }
            }
        }
        if (startRoof(view, ctx, tick)) {
            blockin::Vec3 aimEye = eye;
            aimEye.y = origin.y + 2.70;
            if (!preAimTarget(view, cfg, tick, state_.targets[0], aimEye, yaw, pitch)) {
                beginRestore(view, tick);
            }
            return;
        }
        if (!blockin::ShouldInstantRestore(cfg.blockInDelayMs)) {
            // Slower runs ease back over several ticks. Fast runs and
            // cancellations restore immediately without trailing idle ticks.
            double nextYaw = yaw, nextPitch = pitch;
            if (state_.lookChanged && !blockin::StepRotationToward(
                    yaw, pitch, state_.originalYaw, state_.originalPitch,
                    blockin::kAimMaxYawStep, blockin::kAimMaxPitchStep,
                    &nextYaw, &nextPitch) &&
                ApplyBlockInLook(view, nextYaw, nextPitch, nextYaw)) {
                blockin::RecordLookWrite(state_, tick, nextYaw, nextPitch);
                return;
            }
        }
        beginRestore(view, tick);
        return;
    }
    if (roofAttempted_) {
        // The wall top is only visible during ascent. Pre-aim toward the apex
        // while rising and toward the roof edge side while falling so each
        // placement fires on the first valid tick.
        if (state_.targetIndex == 0 && !blockin::IsEyeInFrontOfFace(
                eye, state_.targets[0].support, blockin::Face::Up)) {
            if (blockin::HasElapsedTicks(tick, jumpTick_, 5)) {
                beginRestore(view, tick);
                return;
            }
            blockin::Vec3 aimEye = eye;
            aimEye.y = origin.y + 2.70;
            if (state_.hasAim) {
                if (!StepBlockInLook(view, state_, tick, yaw, pitch)) {
                    beginRestore(view, tick);
                }
            } else if (!preAimTarget(view, cfg, tick, state_.targets[0], aimEye, yaw, pitch)) {
                beginRestore(view, tick);
            }
            return;
        }
        if (state_.targetIndex == 1 && !onGround) {
            int supportKind = -1;
            if (!roofEdgeClicked_ &&
                (!view.readBlockCell(state_.targets[1].support.x,
                                     state_.targets[1].support.y,
                                     state_.targets[1].support.z, supportKind) ||
                 supportKind != 1)) {
                beginRestore(view, tick);
                return;
            }
            const blockin::Vec3 landEye(eye.x, origin.y + (eye.y - feet.y), eye.z);
            if (state_.hasAim && state_.currentTarget.placeCell.x == state_.targets[1].placeCell.x &&
                state_.currentTarget.placeCell.y == state_.targets[1].placeCell.y &&
                state_.currentTarget.placeCell.z == state_.targets[1].placeCell.z) {
                if (!StepBlockInLook(view, state_, tick, yaw, pitch)) {
                    beginRestore(view, tick);
                }
            } else if (!preAimTarget(view, cfg, tick, state_.targets[1], landEye, yaw, pitch)) {
                beginRestore(view, tick);
            }
            return;
        }
    }

    if (state_.hasAim) {
        if (!StepBlockInLook(view, state_, tick, yaw, pitch)) {
            beginRestore(view, tick);
            return;
        }
    } else {
        if (!aimNextTarget(ctx, view, cfg, tick, origin, feet, eye, yaw, pitch,
                           ignored, 4)) {
            return;
        }
    }

    if ((hasClicked_ && lastClickTick_ == tick) ||
        !blockin::CanUseNow(state_, tick, settleTicks)) {
        return;
    }
    tryClickCurrentTarget(ctx, view, cfg, tick, origin, feet, eye, ignored, 4);
}

} // namespace game
} // namespace lc
