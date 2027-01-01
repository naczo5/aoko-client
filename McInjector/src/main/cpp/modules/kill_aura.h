#pragma once
// modules/kill_aura.h
// Shared KillAura targeting, rotation, attack cadence and premotion auto-block
// gate decisions used by both bridges. Version adapters own JNI scanning and
// entity facts, attack/auto-block packet execution, premotion registration and
// render snapshots; both call these helpers so the decision logic lives once.

#include "../bridge_config.h"
#include "../win_sync.h"
#include "../combat_target.h"
#include "../kill_aura_core.h"
#include "../kill_aura_gate_state.h"
#include "../silent_aura_aim.h"
#include <windows.h>
#include <functional>
#include <string>

namespace lc {
namespace game {

struct KillAuraRuntime {
    DWORD lastScanMs = 0;
    // Shared only for short state transitions. Never hold across game calls.
    Mutex actionMutex;
    ULONGLONG nextAttackMs = 0;
    int queuedDelayMs = 0;
    bool queuedRecorded = false;
    void CompleteAttack(bool fired, ULONGLONG now);
    int Remaining(ULONGLONG now) const {
        return nextAttackMs > now ? static_cast<int>(nextAttackMs - now) : 0;
    }
    size_t patternIndex = 0;
    std::string currentTarget;
    DWORD lastSwitchMs = 0;
    float combatYaw = 0.0f;
    float combatPitch = 0.0f;
    bool combatValid = false;
    float yawVel = 0.0f;
    float pitchVel = 0.0f;
    float grokOrbitPhase = 0.0f;
    bool grokEngaged = false;
    float aimFracX = 0.5f;
    float aimFracY = 0.55f;
    float aimFracZ = 0.5f;
    DWORD nextAimPointMs = 0;
    double prevTX = 0.0;
    double prevTY = 0.0;
    double prevTZ = 0.0;
    bool prevValid = false;
    killaura::AutoBlockState autoBlockState;
    void ResetCombatState(bool resetAutoBlock);
    void ResetForDisable(bool resetAutoBlock);
    // The scan cadence is independent of the client-thread attack clock.
    bool BeginScanTick(DWORD now);
};

// Atomic inputs published by the worker thread and consumed once per movement
// tick by the premotion callback.
class KillAuraGate {
public:
    KillAuraGate();
    void Publish(const lc::SharedConfig& cfg, bool hasTargetInRange, bool canBlock,
                 int currentSlot = -1, int emptySlot = -1, int swordSlot = -1);
    void Disarm() { armed_.Store(0); }
    void ClearTarget() { hasTarget_.Store(0); }
    void ClearForWorldTransition();
    bool Armed() { return armed_.Load() != 0; }
    bool CanBlock() { return canBlock_.Load() != 0; }
    struct Snapshot {
        int mode = 0;
        bool hasTarget = false;
        bool canBlock = false;
        int currentSlot = -1;
        int emptySlot = -1;
        int swordSlot = -1;
    };
    Snapshot Read();
    bool ClaimTick(int tick);
private:
    kill_aura_gate::AtomicU32 armed_;
    kill_aura_gate::AtomicU32 mode_;
    kill_aura_gate::AtomicU32 hasTarget_;
    kill_aura_gate::AtomicU32 canBlock_;
    kill_aura_gate::AtomicU32 currentSlot_;
    kill_aura_gate::AtomicU32 emptySlot_;
    kill_aura_gate::AtomicU32 swordSlot_;
    kill_aura_gate::AtomicU64 rangeSq_;
    kill_aura_gate::AtomicU32 lastTick_;
    Mutex snapshotMutex_;
};

// Version hooks used by RunKillAuraGateStep; one adapter per bridge.
class KillAuraGateHost {
public:
    virtual ~KillAuraGateHost() {}
    virtual bool ready() = 0;
    virtual int playerTick() = 0;
    virtual bool attackPending() = 0;
    virtual bool readUsingItem(bool& out) = 0;
    virtual void noteBlockReleased() = 0;
    virtual bool diggingOrPlacing() = 0;
    virtual bool slotsSynced() = 0;
    virtual bool stopBlock() = 0;
    virtual bool startBlock() = 0;
    virtual bool sendSlot(int slot) = 0;
    virtual void setBlocking(bool blocking) = 0;
    virtual void observeUseItem() = 0;
    virtual void releaseUseItem() = 0;
    virtual void setUnavailable(const std::string& reason) = 0;
};

bool RunKillAuraGateStep(KillAuraRuntime& rt, KillAuraGate& gate,
                         KillAuraGateHost& host, bool modern121);
struct KillAuraScanContext {
    double selfX = 0.0, selfY = 0.0, selfZ = 0.0;
    float clientYaw = 0.0f;
    double attackRange = 0.0;
    double aimRange = 0.0;
    double aimRangeSq = 0.0;
    float fovHalf = 0.0f;
    lc::target::Policy policy;
};
KillAuraScanContext BuildKillAuraScanContext(const lc::SharedConfig& cfg,
    double selfX, double selfY, double selfZ, float clientYaw);
// Shared range/FOV/angle filter for one candidate position.
bool KillAuraCandidatePosition(const KillAuraScanContext& scan,
    double x, double y, double z, double& distSq, double& distance,
    float& fovScore);
struct KillAuraCandidate {
    std::string stableName;
    double x = 0.0, y = 0.0, z = 0.0;
    double distSq = 0.0, distance = 0.0;
    float health = 0.0f;
    int hurtTime = 0;
    int rangeTier = 3;
    double score = 0.0;
};
KillAuraCandidate MakeKillAuraCandidate(const lc::SharedConfig& cfg,
    const KillAuraScanContext& scan, const std::string& stableName,
    double x, double y, double z, double distSq, double distance,
    float health, int armor, int hurtTime, float fovScore);
class KillAuraTargetAccumulator {
public:
    void Begin(const std::string& currentTarget);
    // Returns bit 0 when a new best target was recorded, bit 1 when the
    // retained current target was matched.
    int Consider(const KillAuraCandidate& candidate);
    bool hasBest() const { return haveBest_; }
    const KillAuraCandidate& best() const { return best_; }
    bool hasCurrent() const { return haveCurrent_; }
    const KillAuraCandidate& current() const { return current_; }
private:
    std::string currentTarget_;
    double bestScore_ = 1e18;
    bool haveBest_ = false;
    bool haveCurrent_ = false;
    KillAuraCandidate best_;
    KillAuraCandidate current_;
};
struct KillAuraChoice {
    bool haveChosen = false;
    bool chosenIsBest = true;
    bool resetState = false;
    std::string chosenName;
    double x = 0.0, y = 0.0, z = 0.0, distSq = 0.0;
    float health = 0.0f;
};

KillAuraChoice SelectKillAuraTarget(KillAuraRuntime& rt,
    const lc::SharedConfig& cfg, const KillAuraTargetAccumulator& targets,
    DWORD now);
int ComputeKillAuraPhase(bool haveChosen, bool blocking, int attackDelayMs);
std::string KillAuraConfigSummary(const lc::SharedConfig& cfg, int premotionBackend);
std::string KillAuraPremotionUnavailableReason(bool packetRetransform, bool operational);
void LogKillAuraPhaseChange(int phase, const std::function<void(const std::string&)>& log);
void LogKillAuraTargetAcquired(const std::string& name, bool hasEntity,
    const std::function<void(const std::string&)>& log);
// One scan's aim-point, rotation and attack-window step. The bridge supplies
// the target position and applies the chosen look through its version hooks.
struct KillAuraCombatStep {
    killaura::Angles desired = { 0.0f, 0.0f };
    saaim::Vec3 aimPoint = { 0.0, 0.0, 0.0 };
    bool anglesFinite = false;
    bool silentMode = false;
    bool stampSilent = false;
    bool onTarget = false;
    bool inAttackRange = false;
    float randomization = 0.0f;
};
KillAuraCombatStep ComputeKillAuraCombatStep(KillAuraRuntime& rt,
    const lc::SharedConfig& cfg, bool modern121, DWORD now,
    double selfX, double selfY, double selfZ, float clientYaw, float clientPitch,
    double targetX, double targetY, double targetZ, double targetDistSq,
    double attackRange, float mouseSensitivity);
// Extended entry point with the live player eye height (sneaking 1.54 etc.).
// Shared by both bridges; the legacy call uses the resolved getEyeHeight value.
KillAuraCombatStep ComputeKillAuraCombatStepEx(KillAuraRuntime& rt,
    const lc::SharedConfig& cfg, bool modern121, DWORD now,
    double selfX, double selfY, double selfZ, float playerEyeHeight,
    float clientYaw, float clientPitch,
    double targetX, double targetY, double targetZ, double targetDistSq,
    double attackRange, float mouseSensitivity);
enum class KillAuraAttackDispatch { None, Queued, WaitingForPremotion };
KillAuraAttackDispatch DispatchKillAuraAttack(KillAuraRuntime& rt,
    const lc::SharedConfig& cfg, bool premotionOperational, ULONGLONG now,
    const std::function<bool()>& queueAttack);
} // namespace game
} // namespace lc
