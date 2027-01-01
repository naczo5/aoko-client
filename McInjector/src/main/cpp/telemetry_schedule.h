#pragma once

namespace lc {

static const unsigned int kModernStateFastIntervalMs = 5;
static const unsigned int kModernStateNormalIntervalMs = 25;
static const unsigned int kChestEspScanIntervalMs = 100;
static const unsigned int kBlockEspScanIntervalMs = 150;
static const unsigned int kBedPlatesScanIntervalMs = 350;
static const unsigned int kBaseFinderScanIntervalMs = 250;

// Independent wall-clock cadences. Enabling one job must not change another
// job's interval, and none of these are frame/present ticks.
static const unsigned int kModuleFastIntervalMs = 5;
static const unsigned int kWorkerIdleIntervalMs = 50;
static const unsigned int kFastPollIntervalMs = 5;
static const unsigned int kStateReadIntervalMs = 25;
static const unsigned int kEntityPublishIntervalMs = 5;
static const unsigned int kSpeedBridgeIntervalMs = 5;
static const unsigned int kKillAuraWorkerIntervalMs = 50;
static const unsigned int kAutoMaceIntervalMs = 5;
static const unsigned int kAutoRodIntervalMs = 5;
static const unsigned int kBlockInIntervalMs = 5;
static const unsigned int kClutchIntervalMs = 5;
static const unsigned int kThrowPotIntervalMs = 5;
static const unsigned int kAutoHealIntervalMs = 25;
static const unsigned int kAutoToolIntervalMs = 5;
static const unsigned int kHitDelayFixIntervalMs = 5;
static const unsigned int kBacktrackIntervalMs = 10;
static const unsigned int kReachIntervalMs = 5;
static const unsigned int kVelocityIntervalMs = 5;
static const unsigned int kAutoTotemIntervalMs = 5;
// Poll for the player tick edge. Scans and transactions still run at most
// once per game tick, even when a client drain delays the worker.
static const unsigned int kAutoCrystalIntervalMs = 10;
static const unsigned int kAnchorAuraIntervalMs = 10;
static const unsigned int kAntiDebuffIntervalMs = 5;
static const unsigned int kPixelPartyIntervalMs = 5;
// Block scan cadence for Pixel Party Assist, shared by both bridges.
static const unsigned int kPixelPartyScanIntervalMs = 50;
static const unsigned int kFastPlaceIntervalMs = 5;
static const unsigned int kNoJumpDelayIntervalMs = 5;
static const unsigned int kFullbrightIntervalMs = 25;
static const unsigned int kFreecamIntervalMs = 20;
static const unsigned int kSprintIntervalMs = 10;
static const unsigned int kWTapIntervalMs = 10;
static const unsigned int kNoHurtCamIntervalMs = 5;
static const unsigned int kJumpResetIntervalMs = 5;
static const unsigned int kTrajectoryIntervalMs = 25;
static const unsigned int kMurderMysteryIntervalMs = 100;
static const unsigned int kBreakProgressIntervalMs = 100;
static const unsigned int kPlayerOverlayIntervalMs = 50;
static const unsigned int kVisualTickPollIntervalMs = 15;
static const unsigned int kCameraFallbackIntervalMs = 33;
static const unsigned int kClosestPlayerIntervalMs = 50;
static const unsigned int kOverlayCameraIntervalMs = 25;

inline bool IsTelemetryIntervalDue(
    unsigned int nowMs,
    unsigned int lastRunMs,
    unsigned int intervalMs)
{
    return static_cast<unsigned int>(nowMs - lastRunMs) >= intervalMs;
}

inline unsigned int MsUntilDue(
    unsigned int nowMs,
    unsigned int lastRunMs,
    unsigned int intervalMs)
{
    if (intervalMs == 0) return 0;
    const unsigned int elapsed = static_cast<unsigned int>(nowMs - lastRunMs);
    if (elapsed >= intervalMs) return 0;
    return intervalMs - elapsed;
}

inline void ConsiderJobSleep(
    unsigned int* sleepMs,
    unsigned int nowMs,
    unsigned int lastRunMs,
    unsigned int intervalMs,
    bool enabled)
{
    if (!sleepMs || !enabled) return;
    const unsigned int waitMs = MsUntilDue(nowMs, lastRunMs, intervalMs);
    if (waitMs < *sleepMs) *sleepMs = waitMs;
}

// Visual player snapshots run on their own tick-paced 20 Hz cadence regardless
// of AimAssist or Triggerbot; TCP SendState keeps ModernStateIntervalMs().
inline unsigned int PlayerOverlayIntervalMs(bool /*latencySensitive*/)
{
    return kPlayerOverlayIntervalMs;
}

inline unsigned int ModernStateIntervalMs(
    bool clicking,
    bool aimAssist,
    bool triggerbot,
    bool pixelPartyAutoLook,
    bool pixelPartyAutoWalk,
    bool hudEditor)
{
    const bool latencySensitive =
        clicking ||
        aimAssist ||
        triggerbot ||
        pixelPartyAutoLook ||
        pixelPartyAutoWalk ||
        hudEditor;
    return latencySensitive
        ? kModernStateFastIntervalMs
        : kModernStateNormalIntervalMs;
}

inline bool ModernStateNeedsFast(
    bool clicking,
    bool aimAssist,
    bool triggerbot,
    bool pixelPartyAutoLook,
    bool pixelPartyAutoWalk,
    bool hudEditor)
{
    return ModernStateIntervalMs(
        clicking,
        aimAssist,
        triggerbot,
        pixelPartyAutoLook,
        pixelPartyAutoWalk,
        hudEditor) == kModernStateFastIntervalMs;
}

inline bool ModernFullStateDue(
    unsigned int nowMs,
    unsigned int lastFullStateMs,
    bool fastState,
    unsigned int fullIntervalMs = kModernStateNormalIntervalMs)
{
    return !fastState || lastFullStateMs == 0 ||
        IsTelemetryIntervalDue(nowMs, lastFullStateMs, fullIntervalMs);
}

} // namespace lc
