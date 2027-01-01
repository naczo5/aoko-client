#include "clutch.h"
#include "placement.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <sstream>

namespace lc {
namespace game {
namespace {
using namespace blockin;

const int kMaxSimTicks = 32;
const int kMaxSearchTicks = 18;
const int kMaxSearchDepth = 8;
const int kMaxVoidScanDepth = 384;
const double kMaxJumpRiseBlocks = 1.6;
const double kTeleportDeltaY = 8.0;
const double kLookToleranceDeg = 0.5;
const DWORD kClutchSkipLogIntervalMs = 2000;

const char* FaceName(Face face) {
    switch (face) {
    case Face::Down: return "down";
    case Face::Up: return "up";
    case Face::North: return "north";
    case Face::South: return "south";
    case Face::West: return "west";
    case Face::East: return "east";
    }
    return "?";
}

void LogSkip(BridgeContext& ctx, const char* reason) {
    if (!reason) return;
    const std::string key = std::string("clutch-skip-") + reason;
    ctx.logRateLimited(key.c_str(), std::string("Clutch: skip ") + reason,
                       kClutchSkipLogIntervalMs);
}

std::string ToLowerAscii(const std::string& input) {
    std::string out = input;
    for (char& ch : out) {
        if (ch >= 'A' && ch <= 'Z') ch = static_cast<char>(ch + ('a' - 'A'));
    }
    return out;
}

bool IsBlacklisted(const std::string& lowerKey, const std::string& blacklist) {
    if (blacklist.empty()) return false;
    std::size_t pos = 0;
    while (pos < blacklist.size()) {
        std::size_t end = blacklist.find_first_of(",;\r\n", pos);
        if (end == std::string::npos) end = blacklist.size();
        std::size_t start = pos;
        while (start < end && (blacklist[start] == ' ' || blacklist[start] == '\t')) ++start;
        while (end > start && (blacklist[end - 1] == ' ' || blacklist[end - 1] == '\t')) --end;
        if (end > start) {
            const std::string token = ToLowerAscii(blacklist.substr(start, end - start));
            if (lowerKey.find(token) != std::string::npos) return true;
        }
        pos = end + 1;
    }
    return false;
}

enum class DropOutcome { QueryFailed, Landed, Void };

struct DropPrediction {
    DropOutcome outcome = DropOutcome::QueryFailed;
    double landingY = 0.0;
    int landingTick = 0;
    Vec3 endPos;
    int endTop = 0;
    bool isVoid = false;
};

bool Usable(const ItemStackInfo& item, const std::string& blacklist) {
    if (item.count <= 0 || item.coverKey.empty() || !IsUsableCoverStack(item)) return false;
    // A gravity block placed over air falls with the player. Legacy names
    // include tile.sand and tile.gravel, modern keys include the namespace.
    const std::string key = ToLowerAscii(item.coverKey);
    if (key == "tile.sand" || key == "block.minecraft.sand" ||
        key == "block.minecraft.red_sand") return false;
    static const char* excluded[] = {
        "gravel", "concrete_powder", "suspicious_sand", "dragon_egg", "dragonegg",
        "pointed_dripstone", "tnt", "chest", "shulker", "barrel", "scaffolding",
        "slab", "stairs", "fence", "trapdoor", "web", "magma", "thinglass",
        "snowlayer", "end_rod", "heavy_core", "amethyst_cluster", "amethyst_bud"
    };
    for (const char* token : excluded)
        if (key.find(token) != std::string::npos) return false;
    return !IsBlacklisted(key, blacklist);
}

int BlockPriorityScore(const std::string& rawKey) {
    const std::string key = ToLowerAscii(rawKey);
    static const char* common[] = {
        "wool", "cloth", "plank", "wood", "stone", "cobble", "terracotta",
        "hardened_clay", "sandstone", "brick", "dirt", "netherrack",
        "deepslate", "andesite", "granite", "diorite"
    };
    if (key.find("obsidian") != std::string::npos) return 1;
    if (key.find("end_stone") != std::string::npos || key.find("endstone") != std::string::npos)
        return 2;
    for (const char* token : common) {
        if (key.find(token) != std::string::npos) return 10;
    }
    if (key.find("glass") != std::string::npos) return 5;
    return 3;
}

int ChooseSlot(GameView& view, int held, bool autoSelect, int blockSelect,
               const std::string& blacklist) {
    ItemStackInfo stack;
    if (!view.readHotbarSlot(held, stack)) return -1;
    if (Usable(stack, blacklist)) return held;
    if (!autoSelect) return -1;
    int best = -1;
    int bestCount = -1;
    int bestScore = -1;
    for (int i = 0; i < kHotbarSlots; ++i) {
        if (i == held || !view.readHotbarSlot(i, stack) || !Usable(stack, blacklist)) continue;
        if (blockSelect == 1) {
            return i;
        }
        if (blockSelect == 2) {
            const int score = BlockPriorityScore(stack.coverKey);
            if (score > bestScore || (score == bestScore && stack.count > bestCount)) {
                best = i;
                bestScore = score;
                bestCount = stack.count;
            }
            continue;
        }
        if (stack.count > bestCount) {
            best = i;
            bestCount = stack.count;
        }
    }
    return best;
}

bool ReadFall(GameView& view, Vec3& feet, Vec3& eye, MotionState& motion,
              const char** skipReason = nullptr) {
    PlayerState p;
    bool water, lava;
    GameView::FallGuards guards;
    if (view.readFallGuards(guards) && (guards.flying || guards.climbing || guards.riding)) {
        if (skipReason) *skipReason = guards.flying ? "flying" : guards.climbing ? "climbing" : "riding";
        return false;
    }
    if (!view.readMotion(motion) || !motion.valid || !(motion.y < -0.01) ||
        !std::isfinite(motion.y) || !(std::abs(motion.x) < 4) || !(std::abs(motion.z) < 4)) {
        if (skipReason) *skipReason = "motion";
        return false;
    }
    if (!view.readFluidState(water, lava) || water || lava) {
        if (skipReason) *skipReason = "fluid";
        return false;
    }
    if (!view.readPlayer(p) || !p.available || !p.positionValid ||
        !(std::abs(p.x) < 31000000) || !(std::abs(p.z) < 31000000) ||
        !(std::abs(p.y) < 31000000)) {
        if (skipReason) *skipReason = "player";
        return false;
    }
    feet = Vec3(p.x, p.y, p.z);
    eye = Vec3(p.x, p.eyeYValid ? p.eyeY : p.y + 1.62, p.z);
    if (!(eye.y > feet.y && eye.y <= feet.y + 2)) {
        if (skipReason) *skipReason = "eye";
        return false;
    }
    return true;
}

// Prefer a landing near the center of the block. Among similar footholds
// favor horizontal side faces over open void, small turns, and center hits.
void ConsiderLanding(GameView& view, BlockInCellCache& cache, const BlockPos& cell,
                     const Vec3& pos, const Vec3& eye, double yaw, bool sidewaysOnly,
                     double& best, PlacementTarget& result) {
    const int x = cell.x, y = cell.y, z = cell.z;
    const double dx = std::abs(pos.x - x - 0.5);
    const double dz = std::abs(pos.z - z - 0.5);
    if (dx > 0.77 || dz > 0.77) return;
    int kind;
    struct Sample { double u, v; };
    static const Face allFaces[] = {Face::North, Face::South, Face::West, Face::East, Face::Up};
    const int faceCount = sidewaysOnly ? 4 : 5;
    for (int f = 0; f < faceCount; ++f) {
        const Face face = allFaces[f];
        const BlockPos n = FaceNormal(face);
        const BlockPos support(x - n.x, y - n.y, z - n.z);
        if (!IsEyeInFrontOfFace(eye, support, face) ||
            !cache.Lookup(view, support, &kind) || kind != 1) continue;
        PlacementTarget target;
        target.placeCell = cell;
        target.support = support;
        target.face = face;
        // Side faces try top-edge first so high edges in reach resolve cleanly;
        // top faces try center first and step inward along both horizontal axes.
        static const Sample sideSamples[] = {{0, 0.62}, {0, 0.90}, {0, 0.30},
                                             {-0.28, 0.62}, {0.28, 0.62}};
        static const Sample topSamples[] = {{0, 0}, {-0.28, 0}, {0.28, 0},
                                            {0, -0.28}, {0, 0.28}};
        const Sample* samples = (face == Face::Up) ? topSamples : sideSamples;
        const double facePenalty = (face == Face::Up) ? 0.25 : 0.0;
        for (int s = 0; s < 5; ++s) {
            const Sample& sample = samples[s];
            const Vec3 point = (face == Face::Up)
                ? Vec3(x + 0.5 + sample.u, static_cast<double>(y), z + 0.5 + sample.v)
                : Vec3(x + 0.5 - n.x * 0.5 + n.z * sample.u,
                       y + sample.v,
                       z + 0.5 - n.z * 0.5 + n.x * sample.u);
            const double turn = std::abs(YawDifference(AnglesTo(eye, point).yaw, yaw));
            const double offPenalty = (face == Face::Up)
                ? (std::abs(sample.u) + std::abs(sample.v))
                : (std::abs(sample.u) + std::abs(sample.v - 0.62));
            const double score = -dx * dx - dz * dz - turn / 1800 - offPenalty - facePenalty;
            if (score <= best || BlockInCheckTargetHit(view, cache, target,
                    point, eye, nullptr, 0) != 1) continue;
            if (BlockInEntityQuery(view, cell) != 1) return;
            best = score;
            result = target;
            result.hitPoint = point;
        }
    }
}

// Simulate forward until hitting a solid block or reaching the void horizon.
// Never stop early at minDrop so safe landings are always distinguished from
// drops that exceed the configured threshold.
template <typename Visit>
DropPrediction PredictDrop(GameView& view, BlockInCellCache& cache, const Vec3& feet,
                           MotionState v, bool constantHorizontal, Visit visit) {
    DropPrediction result;
    Vec3 pos = feet;
    int top = BlockPosFromVec(feet).y;
    const int first = top;
    for (int t = 0; t < kMaxSimTicks; ++t) {
        while (pos.y + v.y < top) {
            const int y = top - 1;
            --top;
            const int minX = static_cast<int>(std::floor(pos.x - 0.299));
            const int maxX = static_cast<int>(std::floor(pos.x + 0.299));
            const int minZ = static_cast<int>(std::floor(pos.z - 0.299));
            const int maxZ = static_cast<int>(std::floor(pos.z + 0.299));
            bool hitSolid = false;
            for (int x = minX; x <= maxX; ++x) {
                for (int z = minZ; z <= maxZ; ++z) {
                    const BlockPos cell(x, y, z);
                    int kind;
                    if (!cache.Lookup(view, cell, &kind)) {
                        result.outcome = DropOutcome::QueryFailed;
                        return result;
                    }
                    if (kind != 0) {
                        hitSolid = true;
                        break;
                    }
                }
                if (hitSolid) break;
            }
            if (hitSolid) {
                result.outcome = DropOutcome::Landed;
                result.landingY = static_cast<double>(y + 1);
                result.landingTick = t;
                result.endPos = pos;
                result.endTop = top;
                return result;
            }
            if (t <= kMaxSearchTicks && first - y <= kMaxSearchDepth) {
                for (int x = minX; x <= maxX; ++x) {
                    for (int z = minZ; z <= maxZ; ++z) {
                        visit(BlockPos(x, y, z), pos, t);
                    }
                }
            }
        }
        pos.x += v.x;
        pos.y += v.y;
        pos.z += v.z;
        if (!constantHorizontal) {
            v.x *= 0.91;
            v.z *= 0.91;
        }
        v.y = (v.y - 0.08) * 0.98;
    }
    result.outcome = DropOutcome::Void;
    result.landingTick = kMaxSimTicks;
    result.endPos = pos;
    result.endTop = top;
    return result;
}

bool IsColumnVoid(GameView& view, BlockInCellCache& cache, const DropPrediction& pred) {
    if (pred.outcome != DropOutcome::Void) return false;
    int minY = 0;
    if (!view.readWorldMinY(minY)) return false;
    const int startY = pred.endTop - 1;
    if (startY < minY) return true;
    const int floorY = std::max(minY, startY - kMaxVoidScanDepth);
    const int minX = static_cast<int>(std::floor(pred.endPos.x - 0.299));
    const int maxX = static_cast<int>(std::floor(pred.endPos.x + 0.299));
    const int minZ = static_cast<int>(std::floor(pred.endPos.z - 0.299));
    const int maxZ = static_cast<int>(std::floor(pred.endPos.z + 0.299));
    for (int y = startY; y >= floorY; --y) {
        for (int x = minX; x <= maxX; ++x) {
            for (int z = minZ; z <= maxZ; ++z) {
                int kind;
                if (!cache.Lookup(view, BlockPos(x, y, z), &kind)) return false;
                if (kind != 0) return false;
            }
        }
    }
    return floorY == minY;
}

bool DropQualifies(const DropPrediction& pred, int dropFloor) {
    if (pred.outcome == DropOutcome::Void) return true;
    if (pred.outcome == DropOutcome::Landed) {
        return pred.landingY <= static_cast<double>(dropFloor) + 1e-4;
    }
    return false;
}

bool LethalFallQualifies(GameView& view, const DropPrediction& pred, double refY) {
    if (pred.outcome == DropOutcome::Void) return true;
    if (pred.outcome != DropOutcome::Landed) return false;
    float hp = 0.0f;
    if (!view.readHealth(hp) || !std::isfinite(hp) || hp <= 0.0f) return false;
    const double damage = std::max(0.0, (refY - pred.landingY) - 3.0);
    return damage >= static_cast<double>(hp);
}

bool Plan(GameView& view, const Vec3& feet, const Vec3& eye, const MotionState& v,
          int dropFloor, double refY, bool bypassTriggers, bool antiJumpGapCheck,
          bool sidewaysOnly, bool voidOnly, bool lethalFall, int wait, double yaw,
          PlacementTarget& result, DropPrediction& predOut, const char** skipReason = nullptr) {
    BlockInCellCache cache;
    double best = -1e9;
    struct Candidate {
        BlockPos cell;
        Vec3 pos;
        int tick;
    };
    Candidate candidates[256];
    int candidateCount = 0;
    auto collect = [&](const BlockPos& cell, const Vec3& pos, int t) {
        if (t >= wait && candidateCount < 256) {
            candidates[candidateCount++] = Candidate{cell, pos, t};
        }
    };
    predOut = PredictDrop(view, cache, feet, v, false, collect);
    if (predOut.outcome == DropOutcome::QueryFailed) {
        if (skipReason) *skipReason = "query-failed";
        return false;
    }
    if (!bypassTriggers) {
        if (!DropQualifies(predOut, dropFloor)) {
            if (skipReason) *skipReason = "safe-landing";
            return false;
        }
        if (voidOnly) {
            predOut.isVoid = IsColumnVoid(view, cache, predOut);
            if (!predOut.isVoid) {
                if (skipReason) *skipReason = "not-void";
                return false;
            }
        }
        if (lethalFall && !LethalFallQualifies(view, predOut, refY)) {
            if (skipReason) *skipReason = "non-lethal";
            return false;
        }
        // While still near or above takeoff height on a sprint-jump, a player
        // holding forward keeps horizontal momentum and clears 1-3 block gaps.
        if (antiJumpGapCheck) {
            auto noop = [](const BlockPos&, const Vec3&, int) {};
            const DropPrediction momentumPred = PredictDrop(view, cache, feet, v, true, noop);
            if (momentumPred.outcome == DropOutcome::Landed &&
                !DropQualifies(momentumPred, dropFloor)) {
                if (skipReason) *skipReason = "jump-gap";
                return false;
            }
        }
    }
    // Rank alternatives on the highest reachable layer only.
    for (int i = 0; i < candidateCount; ++i) {
        const Candidate& c = candidates[i];
        if (best > -1e9 && result.placeCell.y != c.cell.y) break;
        ConsiderLanding(view, cache, c.cell, c.pos, eye, yaw, sidewaysOnly, best, result);
    }
    if (best <= -1e9) {
        if (skipReason) *skipReason = "no-support";
        return false;
    }
    return true;
}

// Knockback or a newly placed floor can change the landing without a new
// player tick. Recheck the footprint without retargeting a queued click.
bool StillLanding(GameView& view, BlockInCellCache& cache, const Vec3& feet,
                  const MotionState& v, int dropFloor, bool bypassTriggers,
                  const BlockPos& destination) {
    bool lands = false;
    auto check = [&](const BlockPos& cell, const Vec3& pos, int) {
        if (SamePos(cell, destination) && std::abs(pos.x - cell.x - 0.5) <= 0.77 &&
            std::abs(pos.z - cell.z - 0.5) <= 0.77) lands = true;
    };
    const DropPrediction pred = PredictDrop(view, cache, feet, v, false, check);
    if (pred.outcome == DropOutcome::QueryFailed || !lands) return false;
    return bypassTriggers || DropQualifies(pred, dropFloor);
}

// Rendered crosshair results may be a frame behind player movement. Intersect
// the current look ray with the target face as well, even for a matching hit.
bool PointsAtFace(const Vec3& eye, const Angles& look, const PlacementTarget& target,
                  Vec3& hitPoint) {
    const double yaw = look.yaw / kDegreesPerRadian;
    const double pitch = look.pitch / kDegreesPerRadian;
    const Vec3 dir(-std::sin(yaw) * std::cos(pitch), -std::sin(pitch),
                   std::cos(yaw) * std::cos(pitch));
    const BlockPos n = FaceNormal(target.face);
    const double toward = dir.x * n.x + dir.y * n.y + dir.z * n.z;
    if (toward >= -1e-6) return false;
    const double distance = ((target.hitPoint.x - eye.x) * n.x +
                             (target.hitPoint.y - eye.y) * n.y +
                             (target.hitPoint.z - eye.z) * n.z) / toward;
    if (!(distance > 0 && distance <= kReach)) return false;
    hitPoint = Vec3(eye.x + distance * dir.x, eye.y + distance * dir.y,
                    eye.z + distance * dir.z);
    return IsPointOnFace(target.support, target.face, hitPoint);
}

bool Matches(GameView& view, const PlacementTarget& target) {
    CrosshairInfo hit;
    return view.readCrosshair(hit) && hit.blockHit && !hit.entityHit && !hit.containerBlock &&
           hit.blockPosValid && hit.blockFaceValid && hit.blockX == target.support.x &&
           hit.blockY == target.support.y && hit.blockZ == target.support.z &&
           hit.blockFace == static_cast<int>(target.face);
}

bool SafeInput(GameView& view, const char** skipReason = nullptr) {
    const RuntimeFlags f = view.runtimeFlags();
    if (!f.mapped || !f.inWorld || !f.focused || f.screenOpen || f.worldTransitionActive ||
        f.breakingBlock) {
        if (skipReason) *skipReason = f.screenOpen ? "screen-open" : f.breakingBlock ? "breaking" : "runtime-flag";
        return false;
    }
    if (view.rawKeyDown(RawKey::LeftMouse) || view.rawKeyDown(RawKey::RightMouse)) {
        if (skipReason) *skipReason = "mouse-held";
        return false;
    }
    return true;
}
} // namespace

bool ClutchModule::ownsControls() const {
    return slotLease_.current() && useLease_.current() && lookLease_.current();
}

bool ClutchModule::ownsLook(GameView& view) const {
    double yaw, pitch;
    return view.readLook(yaw, pitch) &&
           std::abs(blockin::YawDifference(yaw, written_.yaw)) <= kLookToleranceDeg &&
           std::abs(pitch - written_.pitch) <= kLookToleranceDeg;
}

bool ClutchModule::sameWorld(GameView& view) const {
    int world;
    return view.readWorldIdentity(world) && world == world_;
}

DWORD ClutchModule::timeoutMs() const {
    const DWORD extraBlocks = static_cast<DWORD>(std::max(0, maxBlocks_ - 1)) * 400u;
    const DWORD delayMs = static_cast<DWORD>(std::max(slotReturnDelay_, snapbackDelay_)) * 60u;
    const DWORD snapMs = (snapbackSpeed_ < 180)
        ? static_cast<DWORD>((180 + std::max(5, snapbackSpeed_) - 1) / std::max(5, snapbackSpeed_)) * 60u
        : 0u;
    return 650u + extraBlocks + delayMs + snapMs;
}

void ClutchModule::restore(GameView& view) {
    int slot;
    if (selected_ && slotLease_.current() && view.readSelectedSlot(slot) && slot == slot_)
        view.selectSlotField(originalSlot_);
    if (turned_ && returnLook_ && lookLease_.current() && ownsLook(view))
        view.writeLook(written_.yaw + blockin::YawDifference(original_.yaw, written_.yaw),
                       original_.pitch, bodyYaw_);
    selected_ = turned_ = false;
    slotPending_ = lookPending_ = false;
}

void ClutchModule::beginRestore(GameView& view, int tick, bool fresh) {
    useLease_.release();
    confirmTick_ = tick;
    slotPending_ = selected_ && returnSlot_ && slotLease_.current();
    lookPending_ = turned_ && returnLook_ && lookLease_.current();
    if (!slotPending_) {
        selected_ = false;
        slotLease_.release();
    }
    if (!lookPending_) {
        turned_ = false;
        lookLease_.release();
    }
    phase_ = Phase::Restore;
    stepRestore(view, tick, fresh);
}

bool ClutchModule::stepRestore(GameView& view, int tick, bool allowStep) {
    if (slotPending_) {
        int slot = -1;
        if (!slotLease_.current() || !sameWorld(view) ||
            !view.readSelectedSlot(slot) || slot != slot_) {
            slotPending_ = selected_ = false;
            slotLease_.release();
        } else if (blockin::HasElapsedTicks(tick, confirmTick_, slotReturnDelay_)) {
            view.selectSlotField(originalSlot_);
            slotPending_ = selected_ = false;
            slotLease_.release();
        }
    }
    if (lookPending_) {
        if (!lookLease_.current() || !sameWorld(view) || !ownsLook(view)) {
            lookPending_ = turned_ = false;
            lookLease_.release();
        } else if (allowStep && blockin::HasElapsedTicks(tick, confirmTick_, snapbackDelay_)) {
            double yaw = 0.0, pitch = 0.0;
            if (!view.readLook(yaw, pitch) || !std::isfinite(yaw) || !std::isfinite(pitch)) {
                lookPending_ = turned_ = false;
                lookLease_.release();
            } else {
                const double diffYaw = blockin::YawDifference(original_.yaw, yaw);
                const double diffPitch = original_.pitch - pitch;
                if (snapbackSpeed_ >= 180 ||
                    (std::abs(diffYaw) <= static_cast<double>(snapbackSpeed_) &&
                     std::abs(diffPitch) <= static_cast<double>(snapbackSpeed_))) {
                    view.writeLook(written_.yaw + blockin::YawDifference(original_.yaw, written_.yaw),
                                   original_.pitch, bodyYaw_);
                    lookPending_ = turned_ = false;
                    lookLease_.release();
                } else {
                    double nextYaw = yaw, nextPitch = pitch;
                    blockin::StepRotationToward(yaw, pitch, original_.yaw, original_.pitch,
                                                static_cast<double>(snapbackSpeed_),
                                                static_cast<double>(snapbackSpeed_),
                                                &nextYaw, &nextPitch);
                    const float writeYaw = static_cast<float>(nextYaw);
                    const float writePitch = static_cast<float>(nextPitch);
                    if (!view.writeLook(writeYaw, writePitch, bodyYaw_)) {
                        lookPending_ = turned_ = false;
                        lookLease_.release();
                    } else {
                        written_ = blockin::Angles(writeYaw, writePitch);
                    }
                }
            }
        }
    }
    if (!slotPending_ && !lookPending_) {
        phase_ = Phase::Settle;
        phaseTick_ = tick;
        return false;
    }
    return true;
}

void ClutchModule::finish(GameView* view, BridgeContext* ctx, const char* reason) {
    const bool wasActive = active();
    // A respawn can replace the player without changing the world.
    int tick;
    if (wasActive && view && sameWorld(*view) &&
        view->readPlayerTick(tick) && tick >= lastTick_) restore(*view);
    selected_ = turned_ = false;
    slotPending_ = lookPending_ = false;
    manualRun_ = false;
    lookLease_.release();
    useLease_.release();
    slotLease_.release();
    active_ = false;
    if (wasActive && ctx && reason) {
        ctx->log(std::string("Clutch: done reason=") + reason);
    }
}

// Only a lost plan or a failed selection can retry, once and on a later
// tick. User intervention and actual click attempts always end the rescue.
void ClutchModule::abandonPlan(GameView* view, BridgeContext* ctx, const char* reason) {
    const bool retry = active() && blocksPlaced_ == 0 && !retried_;
    finish(view, ctx, reason);
    if (retry) {
        // The retry must observe the slot and look left after restoration.
        if (returnLook_) written_ = original_;
        spent_ = false;
        retried_ = true;
    }
}

void ClutchModule::clearGround() {
    hasLastGroundY_ = false;
    lastGroundY_ = 0.0;
    lastGroundWorld_ = 0;
    hasPrevFeetY_ = false;
    prevFeetY_ = 0.0;
}

void ClutchModule::reset(GameView& view) {
    LockGuard lock(mutex_);
    manualHold_.store(false);
    finish(&view);
    lastTick_ = -1;
    spent_ = retried_ = false;
    clearGround();
}

void ClutchModule::clearState() {
    LockGuard lock(mutex_);
    manualHold_.store(false);
    finish(nullptr);
    lastTick_ = -1;
    spent_ = retried_ = false;
    clearGround();
}

void ClutchModule::tick(BridgeContext& ctx, GameView& view, const SharedConfig& cfg,
                        DWORD now, bool busy) {
    LockGuard lock(mutex_);
    const bool retry = retried_ && !spent_;
    int tick = 0;
    const bool tickOk = cfg.clutchEnabled && view.readPlayerTick(tick);
    const bool timedOut = tickOk && (active() || retry) &&
        (now - started_ >= timeoutMs() || tick < lastTick_);
    if (!cfg.clutchEnabled || !tickOk || timedOut) {
        if (retry) spent_ = true;
        if (!cfg.clutchEnabled) manualHold_.store(false);
        if (!cfg.clutchEnabled || !tickOk || tick < lastTick_) clearGround();
        const char* reason = !cfg.clutchEnabled ? "disabled"
            : (!tickOk ? "tick-unreadable" : (tick < lastTick_ ? "respawn" : "timeout"));
        finish(&view, &ctx, reason);
        return;
    }
    const bool fresh = tick != lastTick_;
    if (!fresh && !active()) return;
    if (retry) {
        // Consume this chance even if the next tick is unsafe or missed.
        spent_ = true;
        if (static_cast<long long>(tick) - lastTick_ != 1 || !sameWorld(view)) return;
    }
    if (tick < lastTick_) clearGround();
    lastTick_ = tick;
    bool ground;
    if (!view.readOnGround(ground)) {
        finish(&view, &ctx, "ground-unreadable");
        return;
    }
    int curWorld = 0;
    const bool haveCurWorld = view.readWorldIdentity(curWorld);
    if (!haveCurWorld || (hasLastGroundY_ && curWorld != lastGroundWorld_)) {
        clearGround();
    }
    if (ground) {
        spent_ = retried_ = false;
        PlayerState gp;
        if (haveCurWorld && view.readPlayer(gp) && gp.available && gp.positionValid &&
            std::isfinite(gp.y) && std::abs(gp.y) < 31000000) {
            hasLastGroundY_ = true;
            lastGroundY_ = gp.y;
            lastGroundWorld_ = curWorld;
            hasPrevFeetY_ = true;
            prevFeetY_ = gp.y;
        }
    }
    const char* inputSkip = nullptr;
    if (busy || !SafeInput(view, &inputSkip)) {
        if (active()) finish(&view, &ctx, busy ? "busy" : (inputSkip ? inputSkip : "unsafe-input"));
        return;
    }
    const bool manualHeld = manualHold_.load();
    if (active()) {
        if (phase_ == Phase::Settle) {
            if (fresh) finish(nullptr, &ctx, "settled");
            return;
        }
        if (phase_ == Phase::Restore) {
            if (!fresh) return;
            stepRestore(view, tick, true);
            return;
        }
        int slot;
        if (!ownsControls() || !sameWorld(view) || !view.readSelectedSlot(slot) ||
            slot != slot_ || !ownsLook(view)) {
            finish(&view, &ctx, "override");
            return;
        }
        if (phase_ == Phase::Confirm) {
            if (!fresh) return;
            int kind;
            const blockin::BlockPos& cell = target_.placeCell;
            const bool placed = view.readBlockCell(cell.x, cell.y, cell.z, kind) && kind == 1;
            if (!placed && !blockin::HasElapsedTicks(tick, phaseTick_, 2)) return;
            if (placed) ++blocksPlaced_;
            std::ostringstream oss;
            oss << "Clutch: confirm placed=" << (placed ? 1 : 0)
                << " count=" << blocksPlaced_ << "/" << maxBlocks_
                << " target=(" << cell.x << "," << cell.y << "," << cell.z << ")";
            ctx.log(oss.str());
            if (placed && blocksPlaced_ < maxBlocks_ && !ground) {
                blockin::Vec3 feet, eye;
                MotionState motion;
                double yaw, pitch;
                ItemStackInfo heldItem;
                DropPrediction nextPred;
                if (ReadFall(view, feet, eye, motion) &&
                    view.readLook(yaw, pitch) && std::isfinite(yaw) && std::isfinite(pitch) &&
                    view.readHotbarSlot(slot_, heldItem) &&
                    Usable(heldItem, cfg.clutchBlockBlacklist) &&
                    Plan(view, feet, eye, motion, dropFloor_, refY_, manualRun_, false,
                         cfg.clutchSidewaysOnly, cfg.clutchVoidOnly, cfg.clutchLethalFall,
                         0, yaw, target_, nextPred)) {
                    phase_ = Phase::Aim;
                    phaseTick_ = tick;
                    return;
                }
            }
            beginRestore(view, tick, true);
            return;
        }
        if (ground || blockin::HasElapsedTicks(tick, phaseTick_, 5)) {
            finish(&view, &ctx, ground ? "landed" : "aim-timeout");
            return;
        }
    } else {
        int hurt;
        if (ground || (spent_ && !retry)) return;
        if (!manualHeld) {
            if (cfg.clutchDamageOnly && (!view.readHurtTime(hurt) || hurt <= 0)) return;
            if (cfg.clutchRequireBackwards && !view.boundKeyDown(BoundKey::Back)) return;
        }
    }

    if (fresh) {
        blockin::Vec3 feet, eye;
        MotionState motion;
        double yaw, pitch;
        int held;
        const char* fallSkip = nullptr;
        if (!ReadFall(view, feet, eye, motion, &fallSkip)) {
            if (fallSkip &&
                (std::strcmp(fallSkip, "flying") == 0 ||
                 std::strcmp(fallSkip, "climbing") == 0 ||
                 std::strcmp(fallSkip, "riding") == 0 ||
                 std::strcmp(fallSkip, "fluid") == 0)) {
                clearGround();
            }
            if (active()) finish(&view, &ctx, fallSkip ? fallSkip : "fall-ended");
            return;
        }
        // Invalidate stale takeoff height after ungrounded height gain (ladder,
        // water elevator, scaffolding, elytra) or a single-tick teleport.
        if ((hasLastGroundY_ && feet.y > lastGroundY_ + kMaxJumpRiseBlocks) ||
            (hasPrevFeetY_ && std::abs(feet.y - prevFeetY_) > kTeleportDeltaY)) {
            clearGround();
        }
        hasPrevFeetY_ = true;
        prevFeetY_ = feet.y;
        if (!view.prepareBlockInMappings() ||
            !view.readLook(yaw, pitch) || !std::isfinite(yaw) || !std::isfinite(pitch) ||
            !view.readSelectedSlot(held) || held < 0 || held >= 9) {
            if (active()) finish(&view, &ctx, "mappings");
            else LogSkip(ctx, "mappings");
            return;
        }
        if (retry && (held != originalSlot_ || !ownsLook(view))) return;
        const bool bypass = active() ? manualRun_ : manualHeld;
        const int chosen = active() ? slot_
            : ChooseSlot(view, held, cfg.clutchAutoSelect, cfg.clutchBlockSelect,
                         cfg.clutchBlockBlacklist);
        int wait = (chosen == held || blocksPlaced_ > 0) ? 0 : blockin::kSelectToUseTicks;
        if (blocksPlaced_ == 0 && selected_ &&
            !blockin::HasElapsedTicks(tick, phaseTick_, blockin::kSelectToUseTicks))
            wait = blockin::kSelectToUseTicks - (tick - phaseTick_);
        // Measure the threshold once against takeoff ground when known in the
        // same world so a jump arc does not inflate the drop distance.
        const bool groundValid = hasLastGroundY_ && haveCurWorld && curWorld == lastGroundWorld_;
        double curRefY = groundValid ? lastGroundY_ : feet.y;
        if (!active() && !retry) {
            refY_ = curRefY;
            dropFloor_ = static_cast<int>(std::floor(curRefY + 1e-4)) - cfg.clutchMinDrop;
        }
        if (chosen < 0) {
            if (active()) abandonPlan(&view, &ctx, "no-block");
            return;
        }
        const bool antiJumpGapCheck = !bypass && !active() && !retry && groundValid &&
            feet.y >= lastGroundY_ - 0.15 && motion.y > -0.35 &&
            view.boundKeyDown(BoundKey::Forward);
        DropPrediction pred;
        const char* planSkip = nullptr;
        if (!Plan(view, feet, eye, motion, dropFloor_, active() ? refY_ : curRefY,
                  bypass, antiJumpGapCheck, cfg.clutchSidewaysOnly,
                  cfg.clutchVoidOnly, cfg.clutchLethalFall, wait, yaw, target_, pred, &planSkip)) {
            if (active()) {
                abandonPlan(&view, &ctx, planSkip ? planSkip : "lost-plan");
            } else if (planSkip && std::strcmp(planSkip, "no-support") == 0) {
                LogSkip(ctx, planSkip);
            }
            return;
        }
        if (!active()) {
            auto& owners = ctx.ownership();
            auto slot = owners.acquireLease(Resource::Hotbar, Owner::Clutch);
            auto use = owners.acquireLease(Resource::UseItem, Owner::Clutch);
            auto look = owners.acquireLease(Resource::Look, Owner::Clutch);
            int current, currentTick;
            written_ = blockin::Angles(yaw, pitch);
            if (!slot.current() || !use.current() || !look.current() || !SafeInput(view) ||
                !view.readWorldIdentity(world_) || !view.readSelectedSlot(current) ||
                current != held || !ownsLook(view) || !view.readPlayerTick(currentTick) ||
                currentTick != tick || !view.readOnGround(ground) || ground) return;
            slotLease_ = std::move(slot);
            useLease_ = std::move(use);
            lookLease_ = std::move(look);
            originalSlot_ = held;
            slot_ = chosen;
            original_ = written_;
            if (!view.readBodyYaw(bodyYaw_) || !std::isfinite(bodyYaw_)) bodyYaw_ = yaw;
            returnSlot_ = cfg.clutchRestoreSlot;
            slotReturnDelay_ = std::max(0, std::min(10, cfg.clutchSlotReturnDelayTicks));
            returnLook_ = cfg.clutchRestoreLook;
            snapbackDelay_ = std::max(0, std::min(10, cfg.clutchSnapbackDelayTicks));
            snapbackSpeed_ = std::max(5, std::min(180, cfg.clutchSnapbackSpeed));
            maxBlocks_ = std::max(1, std::min(5, cfg.clutchMaxBlocks));
            blocksPlaced_ = 0;
            slotPending_ = lookPending_ = false;
            manualRun_ = manualHeld;
            phase_ = Phase::Aim;
            phaseTick_ = tick;
            started_ = now;
            spent_ = true;
            active_ = true;
            if (held != chosen) {
                if (!ownsControls()) {
                    finish(nullptr, &ctx, "lease-lost");
                    return;
                }
                selected_ = view.selectSlotField(chosen);
                if (!selected_) {
                    abandonPlan(nullptr, &ctx, "select-failed");
                    return;
                }
            }
            std::ostringstream oss;
            oss << "Clutch: armed target=(" << target_.placeCell.x << "," << target_.placeCell.y
                << "," << target_.placeCell.z << ") face=" << FaceName(target_.face)
                << " slot=" << held << "->" << chosen << " wait=" << wait
                << " manual=" << (manualRun_ ? 1 : 0) << " landing=";
            if (pred.outcome == DropOutcome::Void) oss << "void";
            else oss << pred.landingY;
            oss << " refY=" << curRefY << " floor=" << dropFloor_;
            ctx.log(oss.str());
        }
        blockin::Vec3 hitPoint;
        if (!PointsAtFace(eye, written_, target_, hitPoint) || !Matches(view, target_)) {
            const auto aim = blockin::AnglesTo(eye, target_.hitPoint);
            const double aimStep = static_cast<double>(std::max(5, std::min(180, cfg.clutchAimSpeed)));
            double nextYaw = aim.yaw;
            double nextPitch = aim.pitch;
            if (aimStep >= 180.0) {
                nextYaw = yaw + blockin::YawDifference(aim.yaw, yaw);
            } else {
                blockin::StepRotationToward(yaw, pitch, aim.yaw, aim.pitch,
                                            aimStep, aimStep, &nextYaw, &nextPitch);
            }
            const float writeYaw = static_cast<float>(nextYaw);
            const float writePitch = static_cast<float>(nextPitch);
            if (!ownsControls() || !ownsLook(view) || !view.writeLook(writeYaw, writePitch, writeYaw)) {
                finish(&view, &ctx, "look-failed");
                return;
            }
            written_ = blockin::Angles(writeYaw, writePitch);
            turned_ = true;
        }
    }
    if (blocksPlaced_ == 0 && selected_ &&
        !blockin::HasElapsedTicks(tick, phaseTick_, blockin::kSelectToUseTicks)) return;
    if (!Matches(view, target_)) return;

    // The crosshair can lag behind a turn. Re-read the destination, support,
    // inventory and player before handing a single click to vanilla.
    blockin::Vec3 feet, eye;
    MotionState motion;
    BlockInCellCache cache;
    const auto& cell = target_.placeCell;
    ItemStackInfo held;
    int kind, slot, currentTick;
    blockin::Vec3 hitPoint;
    if (!ReadFall(view, feet, eye, motion) || !sameWorld(view) ||
        !view.readOnGround(ground) || ground ||
        !PointsAtFace(eye, written_, target_, hitPoint) ||
        blockin::CellCollidesWithPlayer(cell, feet) ||
        !StillLanding(view, cache, feet, motion, dropFloor_, manualRun_, cell) ||
        !cache.Lookup(view, target_.support, &kind) || kind != 1 ||
        BlockInEntityQuery(view, cell) != 1 ||
        BlockInCheckTargetHit(view, cache, target_, hitPoint, eye, nullptr, 0) != 1 ||
        !view.readSelectedSlot(slot) || slot != slot_ ||
        !view.readHotbarSlot(slot, held) || !Usable(held, cfg.clutchBlockBlacklist) ||
        !ownsLook(view) || !SafeInput(view) || !Matches(view, target_) ||
        !view.readPlayerTick(currentTick) || currentTick != tick ||
        !ownsControls() || !view.rightClickInput()) {
        finish(&view, &ctx, "preclick-fail");
        return;
    }
    std::ostringstream oss;
    oss << "Clutch: click target=(" << cell.x << "," << cell.y << "," << cell.z
        << ") face=" << FaceName(target_.face) << " n=" << (blocksPlaced_ + 1)
        << "/" << maxBlocks_ << " tick=" << tick;
    ctx.log(oss.str());
    phase_ = Phase::Confirm;
    phaseTick_ = tick;
}

} // namespace game
} // namespace lc
