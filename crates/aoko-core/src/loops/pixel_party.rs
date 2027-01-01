//! The Pixel Party assist executor.
//!
//! Port of `Clicker.PixelPartyAssistInputLoop(CancellationToken)`
//! (`Aoko/Core/Clicker.cs:2717-2811`), spawned by `Task.Run` in
//! `StartPixelPartyAssistInputLoop` (`:2711-2716`).
//!
//! Delays, in order:
//!
//! | Condition | Delay |
//! | --- | --- |
//! | the module's own switch is off | [`super::MODULE_OFF_POLL`] |
//! | neither auto-look nor auto-walk enabled | 16 ms |
//! | GUI open *and* OS cursor visible | 16 ms |
//! | state older than [`PIXEL_PARTY_STATE_FRESH_MS`] | 8 ms |
//! | target found (steer or walk active) | 4 ms |
//! | no target, still enabled | 8 ms |
//!
//! The first row is the port's: `SyncPixelPartyAssistInputLoop` (`Clicker.cs:626-636`)
//! cancelled the loop when the module went off instead of parking it.
//!
//! Key presses are edge-tracked by [`WalkKeys`], which is what makes the loop
//! allocation-free and keeps the release on *every* exit path — including
//! cancellation, which the managed `catch (TaskCanceledException)` did.
//!
//! `WalkKeys` tracks synthetic attempts and backend-accepted delivery, not
//! physical-key ownership. An `Err` can leave the OS result uncertain, so cleanup
//! may issue a key-up for an attempted down; it never treats that attempt as
//! confirmed delivery. Refused releases remain pending for a later cleanup pass.

use std::time::{Duration, Instant};

use aoko_platform::{InputBackend, Key};

use super::{LoopRuntime, LoopSense};

/// True when the screen name is one that takes typed text. The bridge's
/// `gui_open` deliberately excludes chat for gameplay modules, but synthetic
/// OS input must not type into the chat box or drag its cursor.
pub(crate) fn screen_owns_text_input(screen_name: &str) -> bool {
    screen_name.contains("ChatScreen")
        || screen_name.contains("GuiChat")
        || screen_name.contains("class_408")
}

/// `PixelPartyAssistInputStateFreshMs` (`Clicker.cs:631`).
pub const PIXEL_PARTY_STATE_FRESH_MS: u64 = 120;
/// `PixelPartyTargetGraceMs` (`:89`).
pub const TARGET_GRACE_MS: i64 = 160;
/// `PixelPartyJumpPulseHalfMs` (`:81`).
pub const JUMP_PULSE_HALF_MS: i64 = 55;
/// `PixelPartyWalkAlignMaxDeg` (`:82`).
pub const WALK_ALIGN_MAX_DEG: f32 = 18.0;
/// `PixelPartyPrecisionAlignMaxDeg` (`:83`).
pub const PRECISION_ALIGN_MAX_DEG: f32 = 55.0;
/// `PixelPartyPrecisionDist` (`:84`).
pub const PRECISION_DIST: f32 = 4.0;
/// `PixelPartyJumpMinDist` (`:85`).
pub const JUMP_MIN_DIST: f32 = 5.0;
/// `PixelPartyMinWalkDist` (`:86`).
pub const MIN_WALK_DIST: f32 = 0.45;
/// Disabled/idle poll (`:2737`, `:2746`).
pub const IDLE_POLL: Duration = Duration::from_millis(16);
/// Stale-state poll (`:2766`).
pub const STALE_POLL: Duration = Duration::from_millis(8);
/// Steering poll while a target is tracked (`:2807`).
pub const TRACK_POLL: Duration = Duration::from_millis(4);
/// Poll while enabled but no target (`:2807`).
pub const NO_TARGET_POLL: Duration = Duration::from_millis(8);

/// Settings the loop reads each tick.
///
/// **`PixelPartyAssistEnabled` is not one of them**: `SyncPixelPartyAssistInputLoop`
/// (`Clicker.cs:626-636`) started or cancelled this loop on the switch, so the loop's
/// existence was the switch. A ported body that outlives it asks
/// [`LoopSense::module_enabled`] instead; a captured `enabled` flag here is what made the
/// fixture's "off" indistinguishable from a real module switch.
#[derive(Debug, Clone, Copy, PartialEq, Eq, Default)]
pub struct PixelPartyConfig {
    /// `PixelPartyAutoLookEnabled`.
    pub auto_look: bool,
    /// `PixelPartyAutoWalkEnabled`.
    pub auto_walk: bool,
}

const FORWARD_KEY: Key = Key::Char('w');
const STRAFE_LEFT_KEY: Key = Key::Char('a');
const STRAFE_RIGHT_KEY: Key = Key::Char('d');
const JUMP_KEY: Key = Key::Space;

/// Synthetic key evidence kept separately from confirmed backend delivery.
#[derive(Debug, Default, Clone, Copy)]
struct KeyState {
    /// A down was attempted and no successful key-up has cleared it. This is
    /// cleanup evidence, not proof of delivery or physical-key ownership.
    attempted_down: bool,
    /// The backend accepted a down and no successful key-up has cleared it.
    delivered_down: bool,
}

impl KeyState {
    fn needs_release(self) -> bool {
        self.attempted_down || self.delivered_down
    }
}

/// Edge-tracked walk keys, so a key is only sent when it changes state.
///
/// Delivery is committed only after a successful backend call. Attempt evidence
/// is retained separately so cleanup can safely release an uncertain partial
/// injection and retry a refused key-up.
#[derive(Debug, Default)]
pub struct WalkKeys {
    w: KeyState,
    a: KeyState,
    d: KeyState,
    space: KeyState,
}

impl WalkKeys {
    /// Sets one key, sending only when the delivered state or cleanup evidence
    /// requires an edge. An outstanding failed down is not blindly replayed;
    /// a successful release clears it so a later demand can retry.
    fn set(&mut self, input: &dyn InputBackend, key: Key, down: bool, tracked: &mut KeyState) {
        if down {
            if tracked.needs_release() {
                return;
            }
            // Do not mistake an attempted down for ownership or replay it while
            // its result is uncertain. Keeping the attempt bit lets release_all
            // issue a conservative key-up if the backend returned an error after
            // partially injecting it.
            tracked.attempted_down = true;
            match input.key_down(key) {
                Ok(()) => tracked.delivered_down = true,
                Err(error) => {
                    tracing::debug!(%error, ?key, down, "pixel party key down failed");
                }
            }
            return;
        }

        if !tracked.needs_release() {
            return;
        }
        match input.key_up(key) {
            Ok(()) => {
                tracked.attempted_down = false;
                tracked.delivered_down = false;
            }
            Err(error) => {
                // Retain both bits: a later release_all must retry the key-up,
                // and one failed key must not prevent the other releases.
                tracing::debug!(%error, ?key, down, "pixel party key up failed");
            }
        }
    }

    /// Releases every key this loop owns or may have partially injected.
    /// Idempotent after successful releases; refused releases remain pending.
    pub fn release_all(&mut self, input: &dyn InputBackend) {
        let (mut w, mut a, mut d, mut space) = (self.w, self.a, self.d, self.space);
        self.set(input, FORWARD_KEY, false, &mut w);
        self.set(input, STRAFE_LEFT_KEY, false, &mut a);
        self.set(input, STRAFE_RIGHT_KEY, false, &mut d);
        self.set(input, JUMP_KEY, false, &mut space);
        self.w = w;
        self.a = a;
        self.d = d;
        self.space = space;
    }

    /// `SetPixelPartyWalkKey(VK_A, false, ...)`, then D.
    fn release_strafe(&mut self, input: &dyn InputBackend) {
        let (mut a, mut d) = (self.a, self.d);
        self.set(input, STRAFE_LEFT_KEY, false, &mut a);
        self.set(input, STRAFE_RIGHT_KEY, false, &mut d);
        self.a = a;
        self.d = d;
    }

    fn set_forward(&mut self, input: &dyn InputBackend, down: bool) {
        let mut w = self.w;
        self.set(input, FORWARD_KEY, down, &mut w);
        self.w = w;
    }

    fn set_jump(&mut self, input: &dyn InputBackend, down: bool) {
        let mut space = self.space;
        self.set(input, JUMP_KEY, down, &mut space);
        self.space = space;
    }

    /// Whether any key has a backend-accepted down without a successful key-up.
    /// This is local ownership evidence, not proof of current physical state.
    #[must_use]
    pub fn any_held(&self) -> bool {
        self.w.delivered_down
            || self.a.delivered_down
            || self.d.delivered_down
            || self.space.delivered_down
    }

    /// Whether any key needs a release attempt, including an uncertain down.
    #[must_use]
    pub fn any_release_pending(&self) -> bool {
        self.w.needs_release()
            || self.a.needs_release()
            || self.d.needs_release()
            || self.space.needs_release()
    }
}

/// Vanilla mouse-look scale for a sensitivity setting (`0..=1`). At the
/// default 0.5 this is 1.0, preserving the managed steering calibration.
pub(super) fn sensitivity_scale(sensitivity: f32) -> f32 {
    if !(0.0..=1.0).contains(&sensitivity) {
        return 1.0;
    }
    let f = sensitivity * 0.6 + 0.2;
    f * f * f * 8.0
}

/// The local result of a steering attempt.
///
/// `Delivered` means every emitted backend call returned `Ok`; it does not prove
/// that the game has already observed the resulting camera movement.
#[derive(Debug, Clone, Copy, PartialEq, Eq)]
pub enum SteerOutcome {
    /// The delta was below the injection threshold, so no call was needed.
    Skipped,
    /// Every emitted relative move was accepted by the backend.
    Delivered,
    /// At least one move was accepted before a later move failed. The remaining
    /// delta is uncertain and must be reconsidered from a fresh frame.
    Partial,
    /// The first move returned an error; no move was accepted by the backend,
    /// but downstream delivery remains unconfirmed.
    Failed,
}

/// `ApplyPixelPartySteer` (`Clicker.cs:690-717`): yaw snap in several passes.
/// Counts are divided by the game's mouse sensitivity scale so the turn lands
/// on the same yaw delta at every sensitivity setting.
///
/// This preserves the original unit-returning public API. The loop uses the
/// crate-local outcome form below when committing lifecycle state.
pub fn apply_steer(
    input: &dyn InputBackend,
    yaw_delta_deg: f32,
    aggressive: bool,
    mouse_sensitivity: f32,
) {
    let _ = apply_steer_with_outcome(input, yaw_delta_deg, aggressive, mouse_sensitivity);
}

/// Outcome-returning form of [`apply_steer`]. A partial result is not a license
/// to replay the already-delivered prefix on the same frame.
pub(crate) fn apply_steer_with_outcome(
    input: &dyn InputBackend,
    yaw_delta_deg: f32,
    aggressive: bool,
    mouse_sensitivity: f32,
) -> SteerOutcome {
    let mut remaining = yaw_delta_deg;
    if remaining.abs() < 0.35 {
        return SteerOutcome::Skipped;
    }

    let base_gain = if aggressive { 6.5_f32 } else { 5.0_f32 };
    let scale = sensitivity_scale(mouse_sensitivity);
    let gain = base_gain / scale;
    let max_step = ((if aggressive { 120.0 } else { 80.0 }) / scale).round() as i32;
    let max_passes = if aggressive { 10 } else { 7 };
    let mut delivered_any = false;

    for _ in 0..max_passes {
        if remaining.abs() <= 0.4 {
            break;
        }

        let mut move_x = (f64::from(remaining * gain)).round() as i32;
        if move_x == 0 {
            move_x = if remaining.is_sign_negative() { -1 } else { 1 };
        }
        move_x = move_x.clamp(-max_step, max_step);

        match input.move_relative(move_x, 0) {
            Ok(()) => delivered_any = true,
            Err(error) => {
                tracing::debug!(%error, "pixel party steer failed");
                return if delivered_any {
                    SteerOutcome::Partial
                } else {
                    SteerOutcome::Failed
                };
            }
        }

        remaining -= move_x as f32 / gain;
    }
    SteerOutcome::Delivered
}

/// Per-loop target memory, so a brief loss can coast (`:2772-2792`).
#[derive(Debug, Default)]
struct TargetMemory {
    last_ms: i64,
    last_yaw_delta: f32,
    last_dist: f32,
    /// Snapshot of the last completely handled steering frame. A failed or
    /// partial attempt clears this marker rather than recording delivery.
    last_steer_at: Option<Instant>,
    /// Snapshot of the last failed or uncertain steering attempt. This is not a
    /// delivery marker; it only prevents a blind same-frame replay. A different
    /// snapshot may retry after fresh state has been observed.
    last_steer_attempt_at: Option<Instant>,
    /// Yaw associated with whichever steering marker is present.
    last_steer_yaw: f32,
}

impl TargetMemory {
    fn clear_steer(&mut self) {
        self.last_steer_at = None;
        self.last_steer_attempt_at = None;
        self.last_steer_yaw = 0.0;
    }

    fn reset(&mut self) {
        *self = Self::default();
    }

    fn record_steer(&mut self, at: Instant, yaw_delta: f32, outcome: SteerOutcome) {
        self.last_steer_yaw = yaw_delta;
        match outcome {
            SteerOutcome::Skipped | SteerOutcome::Delivered => {
                self.last_steer_at = Some(at);
                self.last_steer_attempt_at = None;
            }
            SteerOutcome::Partial | SteerOutcome::Failed => {
                self.last_steer_at = None;
                self.last_steer_attempt_at = Some(at);
            }
        }
    }

    fn steer_is_new_frame(&self, at: Instant, yaw_delta: f32) -> bool {
        match (self.last_steer_at, self.last_steer_attempt_at) {
            (Some(last_at), None) | (None, Some(last_at)) => {
                last_at != at || (yaw_delta - self.last_steer_yaw).abs() > 0.001
            }
            (None, None) => true,
            // Exactly one marker is the invariant. If a future change breaks
            // it, suppress steering rather than risk a duplicate relative move.
            (Some(_), Some(_)) => false,
        }
    }
}

/// Runs the Pixel Party input loop until cancelled.
pub fn run(
    runtime: &LoopRuntime,
    sense: &dyn LoopSense,
    input: &dyn InputBackend,
    config: &PixelPartyConfig,
    keys: &mut WalkKeys,
) {
    let mut memory = TargetMemory::default();
    // The fallback settings, for a sense with no profile behind it (tests, captures).
    let started = *config;

    while !runtime.is_cancelled() {
        // `PixelPartyAssistEnabled`, read fresh. See [`PixelPartyConfig`].
        if !sense.module_enabled(super::PIXEL_PARTY_MODULE) {
            keys.release_all(input);
            memory.reset();
            if !runtime.park(super::MODULE_OFF_POLL) {
                break;
            }
            continue;
        }

        // The two sub-switches were read inside the managed `while` too
        // (`Clicker.cs:2731-2733`), so they come from the live profile rather than from the
        // value the bundle started with.
        let config = sense
            .loop_configs()
            .map_or(started, |configs| configs.pixel_party);

        let module_ok = sense.supports_module(super::PIXEL_PARTY_MODULE)
            && sense.supports_state_field("pixelpartyyawdelta")
            && sense.is_connected()
            && sense.minecraft_active();

        let walk_enabled = module_ok && config.auto_walk;
        let steer_enabled = module_ok && (config.auto_look || walk_enabled);

        if !steer_enabled && !walk_enabled {
            keys.release_all(input);
            memory.reset();
            if !runtime.park(IDLE_POLL) {
                break;
            }
            continue;
        }

        // GUI before freshness (`:2741-2748` then `:2750-2768`), so a stale GUI
        // still takes the 16 ms path. Chat does not set `gui_open` on modern
        // bridges, so block it explicitly for synthetic input.
        if sense.snapshot().is_some_and(|snapshot| {
            snapshot.state.block_in_active
                || snapshot.state.clutch_active
                || (snapshot.state.gui_open && sense.cursor_visible())
                || screen_owns_text_input(&snapshot.state.screen_name)
        }) {
            keys.release_all(input);
            memory.reset();
            if !runtime.park(IDLE_POLL) {
                break;
            }
            continue;
        }

        let now = runtime.now();
        let now_ms = runtime.now_ms();
        let Some(snapshot) = sense.fresh_state(now, PIXEL_PARTY_STATE_FRESH_MS) else {
            keys.release_all(input);
            memory.reset();
            if !runtime.park(STALE_POLL) {
                break;
            }
            continue;
        };
        let state = &snapshot.state;

        let mut target_found = state.pixel_party_target_found;
        let mut yaw_delta = state.pixel_party_yaw_delta;
        let mut dist = state.pixel_party_target_dist;

        if target_found {
            memory.last_ms = now_ms;
            memory.last_yaw_delta = yaw_delta;
            memory.last_dist = dist;
        } else if memory.last_ms != 0 && (now_ms - memory.last_ms) <= TARGET_GRACE_MS {
            // Coast on the last known values: a target lost mid-jump must not make
            // the movement stutter (`:2774-2791`).
            target_found = true;
            yaw_delta = memory.last_yaw_delta;
            dist = memory.last_dist;
        }

        let precision_range = target_found && dist < PRECISION_DIST;
        let can_walk = target_found && dist > MIN_WALK_DIST;

        if steer_enabled && target_found && state.pixel_party_target_found {
            if memory.steer_is_new_frame(snapshot.at, yaw_delta) {
                let outcome = apply_steer_with_outcome(
                    input,
                    yaw_delta,
                    walk_enabled,
                    state.mouse_sensitivity,
                );
                memory.record_steer(snapshot.at, yaw_delta, outcome);
            }
        } else {
            // No eligible steering on this tick (including target loss, grace,
            // or no-walk/no-look demand) invalidates both frame markers. If
            // auto-look still steers while walking is unavailable, the branch
            // above records that attempt instead; clearing it here would resend
            // the same relative move every 4 ms.
            memory.clear_steer();
        }

        if walk_enabled {
            if !can_walk {
                keys.release_all(input);
            } else {
                keys.release_strafe(input);

                let yaw_abs = yaw_delta.abs();
                let align_max = if precision_range {
                    PRECISION_ALIGN_MAX_DEG
                } else {
                    WALK_ALIGN_MAX_DEG
                };
                let aligned_forward = yaw_abs < align_max;
                // Close range: step onto the block even without perfect alignment.
                let walk_forward =
                    aligned_forward || (precision_range && dist < 2.2 && yaw_abs < 75.0);
                keys.set_forward(input, walk_forward);

                let jump_down = walk_forward
                    && !precision_range
                    && dist >= JUMP_MIN_DIST
                    && (now_ms / JUMP_PULSE_HALF_MS).rem_euclid(2) == 0;
                keys.set_jump(input, jump_down);
            }
        } else {
            keys.release_all(input);
        }

        let delay = if (steer_enabled || walk_enabled) && target_found {
            TRACK_POLL
        } else {
            NO_TARGET_POLL
        };
        if !runtime.park(delay) {
            break;
        }
    }

    // The managed `catch (TaskCanceledException)` releases the keys; so does this
    // loop, on every exit.
    keys.release_all(input);
}
