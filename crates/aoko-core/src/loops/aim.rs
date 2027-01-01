//! The aim-assist executor.
//!
//! Port of `Clicker.AimAssistLoop(CancellationToken)`
//! (`Aoko/Core/Clicker.cs:2657-2715`), spawned by `Task.Run` at `:2643`.
//!
//! Poll intervals:
//!
//! | Condition | Delay |
//! | --- | --- |
//! | the module's own switch is off | [`super::MODULE_OFF_POLL`] |
//! | bridge lacks the module / not connected / window inactive | 8 ms |
//! | GUI, text input or Block In owns the camera | 16 ms |
//! | state older than [`AIM_STATE_FRESH_MS`] | 8 ms |
//! | normal tick | 8 ms |
//!
//! The first row has no managed antecedent: `AimAssistEnabled = false` cancelled the loop
//! (`Clicker.cs:773-781`) instead of leaving it parked. The other four are the managed ones,
//! and the 8 ms idle poll is preserved for every condition that used to share it.
//!
//! The motion controller is reset on every early return, which is what stops a
//! stale filter state from flinging the crosshair when the module comes back.

mod adaptive;
pub use adaptive::AdaptiveSettings;

use crate::aim_assist::{AimAssistMotionController, AimAssistParams};

use super::{LoopRuntime, LoopSense};

/// `AimAssistStateFreshMs` (`Clicker.cs:15`).
pub const AIM_STATE_FRESH_MS: u64 = 220;
/// Poll interval while the module cannot run (`:2673`).
pub const IDLE_POLL: std::time::Duration = std::time::Duration::from_millis(8);
/// Poll interval while a GUI owns the cursor (`:2682`).
pub const GUI_POLL: std::time::Duration = std::time::Duration::from_millis(16);
/// Steady-state tick (`:2710`).
pub const TICK_POLL: std::time::Duration = IDLE_POLL;

/// Settings the loop reads each tick.
///
/// **`AimAssistEnabled` is not one of them.** The managed setter started or cancelled this
/// loop (`Clicker.cs:773-781`), so its existence was the switch; a ported body that outlives
/// the switch has to ask [`LoopSense::module_enabled`] every tick instead. Carrying a captured
/// `enabled: false` here is what made aim assist do nothing in the shipped build even with the
/// module switched on.
#[derive(Debug, Clone, Copy, PartialEq)]
pub struct AimLoopConfig {
    /// Configured FOV cone, range and strength. `width`/`height` are overwritten
    /// from the state each tick.
    pub params: AimAssistParams,
    /// Candidate ranking, body point, filters and handoff timing.
    pub targeting: crate::aim_assist::Targeting,
    /// Optional adaptive learning, kept entirely in the host.
    pub adaptive: Option<AdaptiveSettings>,
    /// `IsUsingLeftButton`: the click loop is holding the left button, so assist
    /// applies even without a physical press (`:2704-2705`).
    pub auto_left_clicking: bool,
}

/// Runs the aim-assist loop until cancelled.
pub fn run(
    runtime: &LoopRuntime,
    sense: &dyn LoopSense,
    input: &dyn aoko_platform::InputBackend,
    config: &AimLoopConfig,
    controller: &mut AimAssistMotionController,
) {
    // The fallback settings, for a sense with no profile behind it (tests, captures).
    let started = *config;
    let mut session = Session::default();

    while !runtime.is_cancelled() {
        // `AimAssistEnabled`, read fresh. See [`AimLoopConfig`]: the managed switch owned this
        // loop's lifetime, so the ported body is the one that has to notice it went off.
        if !sense.module_enabled(super::AIM_ASSIST_MODULE) {
            controller.reset();
            session = Session::default();
            sense.report_aim_samples(Some(0));
            if !runtime.park(super::MODULE_OFF_POLL) {
                break;
            }
            continue;
        }

        // `Clicker`'s FOV, range and strength were read inside the managed `while`
        // (`:2712-2714`), so changing a slider took effect on the next tick.
        let config = sense.loop_configs().map_or(started, |configs| configs.aim);

        if config.adaptive.is_none() {
            session.profile_generation = None;
            session.last_saved_memory = None;
            session.model = adaptive::Model::default();
            session.reader = None;
            session.reader_retry_at = None;
            sense.report_aim_samples(Some(0));
        }
        if let Some(settings) = config.adaptive {
            let (generation, memory) = sense.aim_memory();
            if session.profile_generation != Some(generation) {
                session.interrupt(controller);
                session.profile_generation = Some(generation);
                session.last_saved_memory = Some(memory);
                session.model = adaptive::Model::restore(memory);
                sense.report_aim_samples(Some(session.model.samples()));
            }
            if !settings.remember {
                session.last_saved_memory = None;
            } else if session.model.samples() != 0 && session.model.memory() != memory {
                let current = session.model.memory();
                sense.remember_aim(generation, current);
                session.last_saved_memory = Some(current);
            }
        }
        let should_run = sense.supports_module(super::AIM_ASSIST_MODULE)
            && sense.is_connected()
            && sense.minecraft_active();

        if !should_run {
            session.interrupt(controller);
            if !runtime.park(IDLE_POLL) {
                break;
            }
            continue;
        }

        // A single snapshot supplies both the guard and the target. An open
        // screen still takes the slower GUI poll even when its state is stale.
        let Some((snapshot, generation)) = sense.snapshot_with_generation() else {
            session.interrupt(controller);
            if !runtime.park(IDLE_POLL) {
                break;
            }
            continue;
        };
        let state = &snapshot.state;
        if state.block_in_active
            || state.clutch_active
            || state.gui_open
            || super::pixel_party::screen_owns_text_input(&state.screen_name)
        {
            session.interrupt(controller);
            if !runtime.park(GUI_POLL) {
                break;
            }
            continue;
        }
        let now = runtime.now();
        if generation != sense.connection_generation()
            || now.saturating_duration_since(snapshot.at).as_millis()
                > u128::from(AIM_STATE_FRESH_MS)
        {
            session.interrupt(controller);
            if !runtime.park(IDLE_POLL) {
                break;
            }
            continue;
        }
        let held =
            config.auto_left_clicking || input.probe_mouse_state().is_some_and(|m| m.left_down);
        if !held {
            session.interrupt(controller);
        } else {
            if session.generation != generation {
                controller.reset();
                sense.report_aim_samples(Some(0));
                session.interrupt(controller);
                session.generation = generation;
                session.last_frame = None;
                if !config.adaptive.is_some_and(|s| s.remember) {
                    session.model = adaptive::Model::default();
                }
                sense.report_aim_samples(Some(session.model.samples()));
            }
            if session.last_frame != Some(snapshot.at) {
                session.last_frame = Some(snapshot.at);
                session.apply(sense, input, &config, controller, state, now);
            }
        }

        if !runtime.park(TICK_POLL) {
            break;
        }
    }
    sense.report_aim_samples(Some(0));
}

#[derive(Default)]
struct Session<'a> {
    profile_generation: Option<u64>,
    last_saved_memory: Option<aoko_protocol::profile::AimMemory>,
    generation: u64,
    last_frame: Option<std::time::Instant>,
    last_sample: Option<std::time::Instant>,
    rem_deg: [f64; 2],
    reader: Option<Box<dyn FnMut() -> (i32, i32) + 'a>>,
    reader_retry_at: Option<std::time::Instant>,
    model: adaptive::Model,
    handoff: Handoff,
}

impl<'a> Session<'a> {
    fn interrupt(&mut self, controller: &mut AimAssistMotionController) {
        controller.reset();
        self.handoff = Handoff::default();
        self.discard_motion();
        self.last_sample = None;
        self.rem_deg = [0.0; 2];
        self.model.interrupt();
    }

    /// Drops physical motion buffered since the previous read without closing the
    /// raw-input reader. The reader stays alive for the whole adaptive session so
    /// tap-clicking does not destroy and recreate the Win32 message window and its
    /// registration on every release, while buffered motion cannot leak across an
    /// interrupt into the next engagement.
    fn discard_motion(&mut self) {
        if let Some(read) = self.reader.as_mut() {
            let _ = read();
        }
    }

    fn apply(
        &mut self,
        sense: &dyn LoopSense,
        input: &'a dyn aoko_platform::InputBackend,
        config: &AimLoopConfig,
        controller: &mut AimAssistMotionController,
        state: &aoko_protocol::state::GameState,
        now: std::time::Instant,
    ) {
        let (mut width, mut height) = (state.viewport_width, state.viewport_height);
        if width <= 0 || height <= 0 {
            match sense.framebuffer_size() {
                Some((w, h)) if w > 0 && h > 0 => {
                    width = w;
                    height = h;
                }
                _ => {
                    self.interrupt(controller);
                    return;
                }
            }
        }

        let params = AimAssistParams {
            width,
            height,
            game_fov: state.fov,
            ..config.params
        };

        let elapsed = self.last_sample.replace(now).map_or(0.0, |at| {
            now.saturating_duration_since(at).as_secs_f64() * 1000.0
        });
        let dt_s = if elapsed > 0.0 {
            elapsed / 1000.0
        } else {
            crate::aim_assist::DEFAULT_DT_S
        };

        let motion = controller.select_with_dt(
            &state.entities,
            &params,
            state.looking_at_entity,
            config.targeting,
            dt_s,
        );
        if !self
            .handoff
            .accept(motion.target, now, config.targeting.delay_ms)
        {
            if motion.target.is_none() {
                controller.reset();
            }
            self.discard_motion();
            self.last_sample = None;
            self.rem_deg = [0.0; 2];
            self.model.interrupt();
            return;
        }
        let degrees_per_count = 0.15
            * f64::from(super::pixel_party::sensitivity_scale(
                state.mouse_sensitivity,
            ));
        let mut step = controller.step_deg;
        if controller.changed {
            self.rem_deg = [0.0; 2];
        }
        if let Some(settings) = config.adaptive {
            if controller.changed {
                self.model.interrupt();
            }
            if self.reader.is_none() && self.reader_retry_at.is_none_or(|retry| now >= retry) {
                self.reader = input.physical_motion_reader();
                self.reader_retry_at = self
                    .reader
                    .is_none()
                    .then(|| now + std::time::Duration::from_millis(500));
            }
            let (x, y) = self.reader.as_mut().map_or((0, 0), |read| read());
            let manual = [x, y].map(|v| f64::from(v) * degrees_per_count);
            self.model
                .adjust(settings, controller.error, &mut step, manual, elapsed);
            if settings.remember {
                if let Some(generation) = self.profile_generation {
                    let current = self.model.memory();
                    if self.last_saved_memory != Some(current) {
                        sense.remember_aim(generation, current);
                        self.last_saved_memory = Some(current);
                    }
                }
            }
            sense.report_aim_samples(self.reader.as_ref().map(|_| self.model.samples()));
        }
        let ceiling = controller.max_step_deg;
        let mut counts = |axis: usize| {
            let limit = controller.error[axis].abs().min(ceiling);
            let clamped = step[axis].clamp(-limit, limit);
            if clamped == 0.0 {
                self.rem_deg[axis] = 0.0;
                return 0_i32;
            }
            if self.rem_deg[axis] * clamped < 0.0 {
                self.rem_deg[axis] = 0.0;
            }
            self.rem_deg[axis] += clamped;
            let raw = (self.rem_deg[axis] / degrees_per_count).round() as i32;
            let max_counts = (limit / degrees_per_count).ceil() as i32;
            let out = raw.clamp(-max_counts, max_counts);
            self.rem_deg[axis] -= f64::from(out) * degrees_per_count;
            out
        };
        let delta = (counts(0), counts(1));
        if delta != (0, 0) {
            if let Err(error) = input.move_relative(delta.0, delta.1) {
                self.interrupt(controller);
                tracing::debug!(%error, "aim-assist move failed");
            }
        }
    }
}

#[derive(Default)]
struct Handoff {
    current: Option<Box<str>>,
    pending: Option<(Box<str>, std::time::Instant)>,
    lost_since: Option<std::time::Instant>,
}

impl Handoff {
    fn accept(
        &mut self,
        target: Option<crate::aim_assist::AimTargetRef<'_>>,
        now: std::time::Instant,
        delay_ms: u64,
    ) -> bool {
        use crate::aim_assist::AimTargetRef;
        if delay_ms == 0 {
            *self = Self::default();
            return target.is_some();
        }
        let label;
        let name = match target {
            None => {
                self.pending = None;
                let since = *self.lost_since.get_or_insert(now);
                if now.saturating_duration_since(since).as_millis() >= u128::from(delay_ms) {
                    self.current = None;
                }
                return false;
            }
            Some(AimTargetRef::Named(name)) => name,
            Some(AimTargetRef::Indexed(index)) => {
                label = format!("#{index}");
                &label
            }
        };
        self.lost_since = None;
        if self.current.as_deref() == Some(name) {
            self.pending = None;
            return true;
        }
        if self.current.is_some() {
            match &self.pending {
                Some((next, since)) if next.as_ref() == name => {
                    if now.saturating_duration_since(*since).as_millis() < u128::from(delay_ms) {
                        return false;
                    }
                }
                _ => {
                    self.pending = Some((name.into(), now));
                    return false;
                }
            }
        }
        self.current = Some(name.into());
        self.pending = None;
        true
    }
}

#[test]
fn switch_waits_for_a_continuous_challenger_and_cancels_on_loss() {
    use crate::aim_assist::AimTargetRef::Named;
    let mut gate = Handoff::default();
    let start = std::time::Instant::now();
    let at = |ms| start + std::time::Duration::from_millis(ms);
    assert!(gate.accept(Some(Named("A")), start, 100));
    assert!(!gate.accept(Some(Named("B")), at(1), 100));
    assert!(gate.accept(Some(Named("A")), at(50), 100));
    assert!(!gate.accept(Some(Named("B")), at(110), 100));
    assert!(!gate.accept(None, at(130), 100));
    assert!(!gate.accept(Some(Named("B")), at(150), 100));
    assert!(!gate.accept(Some(Named("B")), at(249), 100));
    assert!(gate.accept(Some(Named("B")), at(250), 100));
    assert!(!gate.accept(None, at(260), 100));
    assert!(!gate.accept(None, at(360), 100));
    assert!(gate.accept(Some(Named("C")), at(361), 100));
    assert!(gate.accept(Some(Named("A")), at(362), 0));
}
