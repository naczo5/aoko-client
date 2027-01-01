//! Angular aim assist tuned to the Drip / Logic-Client range: `0%` is off,
//! `40%–50%` sits around `64–86 °/s`, and `100%` caps at `220 °/s`. Time-scaled
//! in degrees per second so timer resolution and tick rate never change feel,
//! with a small deadzone and sub-count remainder for smooth low-strength tracking.

/// Default tick interval used by the fixed-step [`AimAssistMotionController::update`] entry point.
pub(crate) const DEFAULT_DT_S: f64 = 0.008;
/// Lower bound for elapsed tick duration fed to the time-scaled controller.
const MIN_DT_S: f64 = 0.001;
/// Upper bound for elapsed tick duration (matches Logic-Client's 50 ms cap).
const MAX_DT_S: f64 = 0.050;
/// Exponential smoothing time constant (~0.435 at 8 ms, dt-invariant).
const SMOOTH_TAU_S: f64 = 0.014;
/// Deadzone inside which assist stops steering so it does not fight micro-aim.
const DEADZONE_DEG: f64 = 0.5;
/// Top angular speed cap at 100% strength, in degrees per second.
const MAX_SPEED_DEG_PER_SEC: f64 = 220.0;
/// Curve exponent for the speed cap across `0..=100%` strength.
const SPEED_EXPONENT: f64 = 1.35;
/// Minimum proportional response rate (1/s) above 0% strength.
const MIN_RESPONSE_PER_SEC: f64 = 1.0;
/// Added proportional response rate (1/s) at 100% strength (matches Drip ~4–5/s around 35–40%).
const RESPONSE_RANGE_PER_SEC: f64 = 10.0;
/// Default Minecraft degrees per mouse count used by the fixed-sensitivity [`AimAssistMotionController::update`] path.
const COUNTS_TO_DEG: f64 = 0.15;
/// Game FOV used when the reported one is out of range (`:49`).
const DEFAULT_GAME_FOV: f32 = 70.0;
/// Lower bound of a usable reported game FOV (`:49`).
const MIN_GAME_FOV: f32 = 10.0;
/// Upper bound of a usable reported game FOV (`:49`).
const MAX_GAME_FOV: f32 = 170.0;
/// Floor for the derived focal length, so a degenerate viewport cannot divide by
/// zero (`:51`).
const MIN_FOCAL_LENGTH_PX: f64 = 1.0;
/// Smallest distance that still counts as a target (`:65`).
const MIN_TARGET_DIST: f64 = 0.01;
/// Upper bound of the configured aim-assist FOV, halved into a threshold (`:55`).
const MAX_AIM_ASSIST_FOV: f32 = 180.0;

use aoko_protocol::state::EntityInfo;

/// One candidate entity, borrowed from whatever state snapshot the caller holds.
#[derive(Debug, Clone, Copy, PartialEq)]
pub struct AimEntity<'a> {
    /// Display name; empty means the entity is identified by its index.
    pub name: &'a str,
    /// Screen-space X in viewport pixels.
    pub sx: f32,
    /// Screen-space Y in viewport pixels.
    pub sy: f32,
    /// Distance in blocks.
    pub dist: f64,
}

impl<'a> AimEntity<'a> {
    /// Builds a candidate.
    #[must_use]
    pub const fn new(name: &'a str, sx: f32, sy: f32, dist: f64) -> Self {
        Self { name, sx, sy, dist }
    }
}

/// Target selection shared by standard and adaptive aim.
#[derive(Debug, Clone, Copy, PartialEq, Default)]
pub struct Targeting {
    /// Crosshair, distance, lowest health or lowest armor.
    pub priority: i32,
    /// Use the bridge's selected area instead of the closest sample.
    pub custom_area: bool,
    /// Required positive checks for team, invisibility, sight and friends.
    pub checks: u8,
    /// Continuous preference needed before changing players.
    pub delay_ms: u64,
}

/// Per-tick inputs, in the order the C# `Update` takes them.
#[derive(Debug, Clone, Copy, PartialEq)]
pub struct AimAssistParams {
    /// Viewport width in pixels.
    pub width: i32,
    /// Viewport height in pixels.
    pub height: i32,
    /// Game FOV as reported by the bridge.
    pub game_fov: f32,
    /// Configured aim-assist FOV cone in degrees.
    pub aim_assist_fov: f32,
    /// Configured maximum distance in blocks.
    pub range: f32,
    /// Configured strength, `0..=100`.
    pub strength: i32,
}

/// Which entity the move was aimed at.
#[derive(Debug, Clone, Copy, PartialEq, Eq)]
pub enum AimTargetRef<'a> {
    /// The entity had a name.
    Named(&'a str),
    /// The entity was unnamed and is identified by its index, rendered `#index`.
    Indexed(usize),
}

/// Result of one tick.
#[derive(Debug, Clone, Copy, PartialEq, Eq, Default)]
pub struct AimAssistMotion<'a> {
    /// A target was selected.
    pub has_target: bool,
    /// The crosshair was already on an entity, so movement is suppressed.
    pub suppressed: bool,
    /// Relative mouse X to inject.
    pub move_x: i32,
    /// Relative mouse Y to inject.
    pub move_y: i32,
    /// The selected target, when [`Self::has_target`] is set.
    pub target: Option<AimTargetRef<'a>>,
}

/// Stateful aim-assist controller. One per session, driven with elapsed time in seconds.
#[derive(Debug, Default)]
pub struct AimAssistMotionController {
    filtered_deg: [f64; 2],
    rem_deg: [f64; 2],
    target_name: Option<Box<str>>,
    // Angular error before filtering, used for the last-step limit.
    pub(crate) error: [f64; 2],
    // Desired step for the current tick in degrees, before sensitivity/adaptive scaling.
    pub(crate) step_deg: [f64; 2],
    // Speed cap for the current tick in degrees.
    pub(crate) max_step_deg: f64,
    pub(crate) changed: bool,
}

impl AimAssistMotionController {
    /// A controller with no latched target.
    #[must_use]
    pub fn new() -> Self {
        Self::default()
    }

    /// Selects a target and produces the next relative move.
    ///
    /// `looking_at_entity` is the live crosshair state. The C# signature also has a
    /// `LookingAtEntityLatched` on the state object, but it is never read here;
    /// `AimAssistMotionControllerTests.LatchedStateAlone_DoesNotSuppressImmediateReacquisition`
    /// pins that.
    pub fn update<'e>(
        &mut self,
        entities: &'e [AimEntity<'e>],
        params: &AimAssistParams,
        looking_at_entity: bool,
    ) -> AimAssistMotion<'e> {
        self.update_over(
            params,
            looking_at_entity,
            DEFAULT_DT_S,
            entities.iter().enumerate().map(|(index, entity)| {
                (index, entity.name, entity.sx, entity.sy, entity.dist, 0.0)
            }),
        )
    }

    /// Same selection, fed straight from the bridge's `EntityInfo` list.
    ///
    /// The input loop runs at 125 Hz, so it must not build an adapter vector every
    /// tick; both entry points funnel into one monomorphised core instead.
    pub fn update_from_state<'e>(
        &mut self,
        entities: &'e [EntityInfo],
        params: &AimAssistParams,
        looking_at_entity: bool,
    ) -> AimAssistMotion<'e> {
        self.select(entities, params, looking_at_entity, Targeting::default())
    }

    pub(crate) fn select<'e>(
        &mut self,
        entities: &'e [EntityInfo],
        params: &AimAssistParams,
        looking_at_entity: bool,
        targeting: Targeting,
    ) -> AimAssistMotion<'e> {
        self.select_with_dt(entities, params, looking_at_entity, targeting, DEFAULT_DT_S)
    }

    pub(crate) fn select_with_dt<'e>(
        &mut self,
        entities: &'e [EntityInfo],
        params: &AimAssistParams,
        looking_at_entity: bool,
        targeting: Targeting,
        dt_s: f64,
    ) -> AimAssistMotion<'e> {
        self.update_over(
            params,
            looking_at_entity,
            dt_s,
            entities.iter().enumerate().filter_map(|(index, entity)| {
                if entity.aim_checks & targeting.checks != targeting.checks {
                    return None;
                }
                let [sx, sy] = if targeting.custom_area {
                    entity.aim_point?
                } else {
                    [entity.sx, entity.sy]
                };
                // Missing stats rank after known values. If none are available
                // the crosshair tie-breaker still provides a stable choice.
                let rank = match targeting.priority {
                    1 => entity.dist,
                    2 if entity.hp.is_finite() && entity.hp > 0.0 => f64::from(entity.hp),
                    2 => f64::INFINITY,
                    3 => entity.armor.map_or(f64::INFINITY, f64::from),
                    _ => 0.0,
                };
                Some((index, entity.name.as_str(), sx, sy, entity.dist, rank))
            }),
        )
    }

    /// The selection and filtering core shared by [`Self::update`] and
    /// [`Self::update_from_state`].
    ///
    /// The iterator yields `(index, name, screen_x, screen_y, distance, rank)` so neither
    /// caller has to materialise a candidate list.
    fn update_over<'e, I>(
        &mut self,
        params: &AimAssistParams,
        looking_at_entity: bool,
        dt_s: f64,
        candidates: I,
    ) -> AimAssistMotion<'e>
    where
        I: Iterator<Item = (usize, &'e str, f32, f32, f64, f64)>,
    {
        if looking_at_entity {
            self.reset();
            return AimAssistMotion {
                suppressed: true,
                ..AimAssistMotion::default()
            };
        }

        if params.width <= 0 || params.height <= 0 {
            self.reset();
            return AimAssistMotion::default();
        }

        let safe_game_fov = if (MIN_GAME_FOV..=MAX_GAME_FOV).contains(&params.game_fov) {
            f64::from(params.game_fov)
        } else {
            f64::from(DEFAULT_GAME_FOV)
        };

        let focal_length_px = (f64::from(params.height)
            / (2.0 * (safe_game_fov * std::f64::consts::PI / 360.0).tan()))
        .max(MIN_FOCAL_LENGTH_PX);

        let width = f64::from(params.width);
        let height = f64::from(params.height);
        let center_x = width * 0.5;
        let center_y = height * 0.5;
        let max_angle = f64::from(params.aim_assist_fov.clamp(1.0, MAX_AIM_ASSIST_FOV)) * 0.5;
        let range = f64::from(params.range).max(0.0);

        let mut best_score = (f64::INFINITY, f64::INFINITY);
        let mut best: Option<BestTarget<'e>> = None;
        for (index, name, sx, sy, dist, rank) in candidates {
            if !dist.is_finite() || dist <= MIN_TARGET_DIST || dist > range {
                continue;
            }
            if sx < 0.0 || sx > params.width as f32 || sy < 0.0 || sy > params.height as f32 {
                continue;
            }

            let dx = f64::from(sx) - center_x;
            let dy = f64::from(sy) - center_y;
            let radial = (dx * dx + dy * dy).sqrt();
            let angle = radial.atan2(focal_length_px) * 180.0 / std::f64::consts::PI;
            if !angle.is_finite() || angle > max_angle {
                continue;
            }

            // Require a challenger to be about 15% closer to the crosshair.
            // An unnamed entity's array position is too unstable for a bias.
            let retained = !name.is_empty() && self.target_name.as_deref() == Some(name);
            let score = (rank, radial * if retained { 0.85 } else { 1.0 });
            if score < best_score {
                best_score = score;
                best = Some(BestTarget {
                    dx,
                    dy,
                    index,
                    // `string.IsNullOrEmpty(entity.Name) ? $"#{index}" : entity.Name` (`:83-85`)
                    name: if name.is_empty() { None } else { Some(name) },
                });
            }
        }

        let Some(best) = best else {
            self.reset();
            return AimAssistMotion::default();
        };

        // The C# compares the rendered label, so an unnamed entity is `#index`
        // (`AimAssistMotionController.cs:95-100`).
        // Formatting into a stack buffer keeps this allocation-free; the boxed copy
        // is only replaced when the target actually changes.
        let index_label = IndexLabel::new(best.index);
        let candidate = best.name.unwrap_or_else(|| index_label.as_str());
        self.changed = self.target_name.as_deref() != Some(candidate);
        if self.changed {
            self.filtered_deg = [0.0; 2];
            self.rem_deg = [0.0; 2];
            self.target_name = Some(Box::from(candidate));
        }

        let dt = if dt_s.is_finite() && dt_s > 0.0 {
            dt_s.clamp(MIN_DT_S, MAX_DT_S)
        } else {
            DEFAULT_DT_S
        };
        let alpha = 1.0 - (-dt / SMOOTH_TAU_S).exp();
        self.error = [best.dx, best.dy].map(|d| d.atan2(focal_length_px).to_degrees());

        let strength_norm = f64::from(params.strength.clamp(0, 100)) / 100.0;
        if strength_norm <= 0.0 {
            self.step_deg = [0.0; 2];
            self.max_step_deg = 0.0;
            self.rem_deg = [0.0; 2];
            return AimAssistMotion {
                has_target: true,
                suppressed: false,
                move_x: 0,
                move_y: 0,
                target: Some(match best.name {
                    Some(name) => AimTargetRef::Named(name),
                    None => AimTargetRef::Indexed(best.index),
                }),
            };
        }

        let max_dps = MAX_SPEED_DEG_PER_SEC * strength_norm.powf(SPEED_EXPONENT);
        let max_step_deg = max_dps * dt;
        let response = MIN_RESPONSE_PER_SEC + RESPONSE_RANGE_PER_SEC * strength_norm;
        let max_counts = round_to_i32((max_step_deg / COUNTS_TO_DEG).ceil()).max(0);
        self.max_step_deg = max_step_deg;

        let mut moves = [0_i32; 2];
        for axis in 0..2 {
            let eff = apply_deadzone(self.error[axis], DEADZONE_DEG);
            if eff == 0.0 {
                self.filtered_deg[axis] = 0.0;
                self.step_deg[axis] = 0.0;
                self.rem_deg[axis] = 0.0;
                continue;
            }
            self.filtered_deg[axis] = smooth(self.filtered_deg[axis], eff, alpha);
            let desired_dps = (self.filtered_deg[axis].abs() * response).min(max_dps);
            let step_deg = (desired_dps * dt).min(eff.abs()).copysign(eff);
            self.step_deg[axis] = step_deg;

            if self.rem_deg[axis] * eff < 0.0 {
                self.rem_deg[axis] = 0.0;
            }
            self.rem_deg[axis] += step_deg;
            let raw_counts = round_to_i32(self.rem_deg[axis] / COUNTS_TO_DEG);
            let clamped = raw_counts.clamp(-max_counts, max_counts);
            self.rem_deg[axis] -= f64::from(clamped) * COUNTS_TO_DEG;
            moves[axis] = clamped;
        }

        AimAssistMotion {
            has_target: true,
            suppressed: false,
            move_x: moves[0],
            move_y: moves[1],
            target: Some(match best.name {
                Some(name) => AimTargetRef::Named(name),
                None => AimTargetRef::Indexed(best.index),
            }),
        }
    }

    /// Drops the latched target and the filter state.
    pub fn reset(&mut self) {
        self.filtered_deg = [0.0; 2];
        self.rem_deg = [0.0; 2];
        self.target_name = None;
        self.error = [0.0; 2];
        self.step_deg = [0.0; 2];
        self.max_step_deg = 0.0;
        self.changed = false;
    }

    /// Whether a target is currently latched. Diagnostics only.
    #[must_use]
    pub fn has_latched_target(&self) -> bool {
        self.target_name.is_some()
    }
}

// Shrink angular error toward zero by the deadzone without crossing it.
fn apply_deadzone(error: f64, deadzone: f64) -> f64 {
    if error > 0.0 {
        (error - deadzone).max(0.0)
    } else if error < 0.0 {
        (error + deadzone).min(0.0)
    } else {
        0.0
    }
}

// Drop momentum immediately on a crossing, and never steer past a
// shrinking offset just because the previous frame was farther away.
fn smooth(previous: f64, offset: f64, alpha: f64) -> f64 {
    let start = if previous * offset > 0.0 {
        previous
    } else {
        0.0
    };
    let next = start + (offset - start) * alpha;
    next.clamp(-offset.abs(), offset.abs())
}

/// Best candidate seen so far in one tick.
#[derive(Clone, Copy)]
struct BestTarget<'e> {
    dx: f64,
    dy: f64,
    index: usize,
    name: Option<&'e str>,
}

/// `(int)Math.Round(value)`: midpoint-to-even, saturating instead of wrapping.
fn round_to_i32(value: f64) -> i32 {
    value.round_ties_even() as i32
}

/// `#<index>` in a stack buffer, so the per-tick label comparison never allocates.
struct IndexLabel {
    buffer: [u8; 24],
    len: usize,
}

impl IndexLabel {
    fn new(index: usize) -> Self {
        let mut buffer = [0_u8; 24];
        buffer[0] = b'#';

        // Render the decimal digits in reverse, then copy them in order.
        let mut digits = [0_u8; 20];
        let mut count = 0;
        let mut value = index;
        loop {
            digits[count] = b'0' + (value % 10) as u8;
            count += 1;
            value /= 10;
            if value == 0 {
                break;
            }
        }

        let mut len = 1;
        while count > 0 {
            count -= 1;
            buffer[len] = digits[count];
            len += 1;
        }

        Self { buffer, len }
    }

    fn as_str(&self) -> &str {
        // Only ASCII digits and `#` are ever written, so this cannot fail; the
        // fallback keeps the function total.
        std::str::from_utf8(&self.buffer[..self.len]).unwrap_or_default()
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    const DEFAULT_WIDTH: i32 = 1920;
    const DEFAULT_HEIGHT: i32 = 1080;

    fn params() -> AimAssistParams {
        AimAssistParams {
            width: DEFAULT_WIDTH,
            height: DEFAULT_HEIGHT,
            game_fov: 70.0,
            aim_assist_fov: 30.0,
            range: 4.5,
            strength: 40,
        }
    }

    fn entity(name: &str, sx: f32, sy: f32, dist: f64) -> AimEntity<'_> {
        AimEntity::new(name, sx, sy, dist)
    }

    /// `AimAssistMotionControllerTests.EquivalentTelemetry_ProducesEquivalentMovementWithoutVersionInput`.
    #[test]
    fn equivalent_telemetry_produces_equivalent_movement() {
        let entities = [entity("Player", 1030.0, 520.0, 3.0)];
        let mut legacy = AimAssistMotionController::new();
        let mut modern = AimAssistMotionController::new();

        let legacy_move = legacy.update(&entities, &params(), false);
        let modern_move = modern.update(&entities, &params(), false);

        assert_eq!(legacy_move, modern_move);
        assert!(legacy_move.has_target);
    }

    #[test]
    fn strength_always_produces_bounded_movement() {
        let entities = [entity("Player", 1400.0, 800.0, 3.0)];

        for strength in [10, 50, 100] {
            let mut controller = AimAssistMotionController::new();
            let mut tick = params();
            tick.aim_assist_fov = 120.0;
            tick.strength = strength;

            let movement = controller.update(&entities, &tick, false);
            let max_dps =
                MAX_SPEED_DEG_PER_SEC * (f64::from(strength) / 100.0).powf(SPEED_EXPONENT);
            let expected_max = round_to_i32((max_dps * DEFAULT_DT_S / COUNTS_TO_DEG).ceil());

            assert!(movement.has_target);
            assert!(movement.move_x.abs() <= expected_max);
            assert!(movement.move_y.abs() <= expected_max);
        }
    }

    /// `AimAssistMotionControllerTests.ReportedGameFov_ControlsAngularEligibility`.
    #[test]
    fn reported_game_fov_controls_angular_eligibility() {
        let entities = [entity("Player", 1180.0, 540.0, 3.0)];

        for (game_fov, expected) in [(30.0_f32, true), (70.0, false), (110.0, false)] {
            let mut controller = AimAssistMotionController::new();
            let mut tick = params();
            tick.game_fov = game_fov;
            tick.aim_assist_fov = 30.0;

            assert_eq!(
                controller.update(&entities, &tick, false).has_target,
                expected,
                "game FOV {game_fov}"
            );
        }
    }

    /// `AimAssistMotionControllerTests.InvalidGameFov_UsesSafeDefault`.
    #[test]
    fn invalid_game_fov_uses_the_safe_default() {
        let entities = [entity("Player", 1040.0, 540.0, 3.0)];

        let mut invalid_controller = AimAssistMotionController::new();
        let mut invalid = params();
        invalid.game_fov = 0.0;
        let invalid_move = invalid_controller.update(&entities, &invalid, false);

        let mut fallback_controller = AimAssistMotionController::new();
        let mut fallback = params();
        fallback.game_fov = 70.0;
        let fallback_move = fallback_controller.update(&entities, &fallback, false);

        assert_eq!(fallback_move, invalid_move);
    }

    /// `AimAssistMotionControllerTests.ResolutionScaling_PreservesEquivalentAngularTargeting`.
    #[test]
    fn resolution_scaling_preserves_angular_targeting() {
        let full_hd_entities = [entity("Player", 1060.0, 540.0, 3.0)];
        let qhd_entities = [entity("Player", 1413.333, 720.0, 3.0)];

        let mut full_hd_controller = AimAssistMotionController::new();
        let mut full_hd_params = params();
        full_hd_params.aim_assist_fov = 20.0;
        let full_hd = full_hd_controller.update(&full_hd_entities, &full_hd_params, false);

        let mut qhd_controller = AimAssistMotionController::new();
        let mut qhd_params = params();
        qhd_params.width = 2560;
        qhd_params.height = 1440;
        qhd_params.aim_assist_fov = 20.0;
        let qhd = qhd_controller.update(&qhd_entities, &qhd_params, false);

        assert!(full_hd.has_target);
        assert!(qhd.has_target);
        assert_eq!(full_hd.move_x, qhd.move_x);
    }

    /// `AimAssistMotionControllerTests.RangeAndScreenBounds_ExcludeInvalidTargets`.
    #[test]
    fn range_and_screen_bounds_exclude_invalid_targets() {
        let entities = [
            entity("TooFar", 970.0, 540.0, 8.0),
            entity("Offscreen", -1.0, 540.0, 3.0),
        ];
        let mut controller = AimAssistMotionController::new();

        let movement = controller.update(&entities, &params(), false);

        assert!(!movement.has_target);
        assert_eq!(movement.move_x, 0);
        assert_eq!(movement.move_y, 0);
    }

    /// `AimAssistMotionControllerTests.LookingAtEntity_SuppressesAndClearsResidualMovement`.
    #[test]
    fn looking_at_entity_suppresses_and_clears_residual_movement() {
        let entities = [entity("Player", 1080.0, 540.0, 3.0)];
        let mut controller = AimAssistMotionController::new();
        let _ = controller.update(&entities, &params(), false);
        let _ = controller.update(&entities, &params(), false);

        let suppressed = controller.update(&entities, &params(), true);
        let reacquired = controller.update(&entities, &params(), false);
        let fresh = AimAssistMotionController::new().update(&entities, &params(), false);

        assert!(suppressed.suppressed);
        assert!(!suppressed.has_target);
        assert_eq!(suppressed.move_x, 0);
        assert_eq!(suppressed.move_y, 0);
        assert_eq!(fresh, reacquired);
    }

    /// `AimAssistMotionControllerTests.LatchedStateAlone_DoesNotSuppressImmediateReacquisition`.
    #[test]
    fn a_latched_crosshair_does_not_suppress_reacquisition() {
        // `lookingAtEntity: false` with a latched state on the snapshot: the
        // controller reads only the live flag, so a reacquisition is immediate.
        let entities = [entity("Player", 1080.0, 540.0, 3.0)];
        let mut controller = AimAssistMotionController::new();

        let movement = controller.update(&entities, &params(), false);

        assert!(!movement.suppressed);
        assert!(movement.has_target);
        assert_ne!(movement.move_x, 0);
    }

    /// `AimAssistMotionControllerTests.TargetHandoff_DoesNotCarryPreviousDirection`.
    #[test]
    fn target_handoff_does_not_carry_the_previous_direction() {
        let first = [entity("Alpha", 1160.0, 540.0, 3.0)];
        let second = [entity("Beta", 840.0, 540.0, 3.0)];
        let mut controller = AimAssistMotionController::new();
        let _ = controller.update(&first, &params(), false);
        let _ = controller.update(&first, &params(), false);
        let _ = controller.update(&first, &params(), false);

        let switched = controller.update(&second, &params(), false);
        let fresh = AimAssistMotionController::new().update(&second, &params(), false);

        assert_eq!(switched.target, Some(AimTargetRef::Named("Beta")));
        assert_eq!(switched.move_x, fresh.move_x);
        assert!(switched.move_x < 0);
    }

    /// `AimAssistMotionControllerTests.SameMovingTarget_PreservesSmoothingDirection`.
    #[test]
    fn a_moving_target_keeps_the_smoothing_direction() {
        let first = [entity("Player", 1080.0, 540.0, 3.0)];
        let moved = [entity("Player", 1100.0, 540.0, 3.0)];
        let mut controller = AimAssistMotionController::new();

        let first_move = controller.update(&first, &params(), false);
        let moved_move = controller.update(&moved, &params(), false);

        assert_eq!(moved_move.target, Some(AimTargetRef::Named("Player")));
        assert!(first_move.move_x > 0);
        assert!(moved_move.move_x >= first_move.move_x);
    }

    /// `AimAssistMotionControllerTests.NoEligibleTarget_ResetsTrackingState`.
    #[test]
    fn no_eligible_target_resets_the_tracking_state() {
        let target = [entity("Player", 1080.0, 540.0, 3.0)];
        let mut controller = AimAssistMotionController::new();
        let _ = controller.update(&target, &params(), false);
        let _ = controller.update(&target, &params(), false);

        let none = controller.update(&[], &params(), false);
        let reacquired = controller.update(&target, &params(), false);
        let fresh = AimAssistMotionController::new().update(&target, &params(), false);

        assert!(!none.has_target);
        assert_eq!(fresh, reacquired);
    }

    /// Drip/Logic-Client-calibrated curve: `0%` is off, `30%–50%` stays in the
    /// `43–86 °/s` legit band, `100%` caps at `220 °/s`, errors inside `0.5°` do
    /// not steer, and elapsed time scales step size without changing speed.
    #[test]
    fn the_strength_curve_matches_drip_logic_and_is_dt_invariant() {
        let entities = [entity("Player", 1060.0, 540.0, 3.0)];

        let mut zero = AimAssistMotionController::new();
        let mut tick = params();
        tick.strength = 0;
        let step0 = zero.update(&entities, &tick, false);
        assert!(step0.has_target);
        assert_eq!((step0.move_x, step0.move_y), (0, 0), "0% must not move");

        // Target within the 0.5° deadzone (1080p, 70° FOV -> 1° ≈ 13.46 px, 5 px ≈ 0.37°).
        let deadzone_target = [entity("Player", 965.0, 540.0, 3.0)];
        let mut dz = AimAssistMotionController::new();
        tick.strength = 100;
        let inside = dz.update(&deadzone_target, &tick, false);
        assert!(inside.has_target);
        assert_eq!(
            (inside.move_x, inside.move_y),
            (0, 0),
            "inside 0.5° deadzone"
        );

        // Speed caps scale smoothly with strength and match the Drip/Logic band.
        let mut prev_cap = 0.0_f64;
        for (strength, lo_dps, hi_dps) in [
            (30, 40.0, 48.0),
            (40, 60.0, 68.0),
            (50, 82.0, 92.0),
            (100, 215.0, 225.0),
        ] {
            let mut c = AimAssistMotionController::new();
            let mut p = params();
            p.aim_assist_fov = 120.0;
            p.strength = strength;
            let far = [entity("Player", 1400.0, 800.0, 3.0)];
            for _ in 0..8 {
                let _ = c.update(&far, &p, false);
            }
            let dps = c.step_deg[0].abs() / DEFAULT_DT_S;
            assert!(
                dps >= prev_cap && (lo_dps..=hi_dps).contains(&dps),
                "strength {strength}% gave {dps:.1} deg/s (expected {lo_dps}..={hi_dps})"
            );
            prev_cap = dps;
        }

        // Doubling dt delivers the same angular velocity (within smoothing).
        let state = [EntityInfo {
            name: "Player".into(),
            sx: 1400.0,
            sy: 540.0,
            dist: 3.0,
            ..Default::default()
        }];
        let mut p = params();
        p.aim_assist_fov = 120.0;
        p.strength = 40;
        let mut fast = AimAssistMotionController::new();
        let mut slow = AimAssistMotionController::new();
        for _ in 0..20 {
            let _ = fast.select_with_dt(&state, &p, false, Targeting::default(), 0.008);
        }
        for _ in 0..10 {
            let _ = slow.select_with_dt(&state, &p, false, Targeting::default(), 0.016);
        }
        let dps_fast = fast.step_deg[0] / 0.008;
        let dps_slow = slow.step_deg[0] / 0.016;
        assert!(
            (dps_fast - dps_slow).abs() < 0.5,
            "8 ms ({dps_fast:.2}) vs 16 ms ({dps_slow:.2}) deg/s drifted"
        );
    }

    #[test]
    fn ranking_uses_only_eligible_players_and_the_requested_body_point() {
        let players = [
            ("cross", 965., 3., 12., None),
            ("near", 990., 1., 15., Some(10)),
            ("weak", 1010., 2., 2., Some(5)),
            ("bare", 1030., 2., 10., Some(0)),
            ("outside", 960., 9., 1., Some(0)),
        ]
        .map(|(name, sx, dist, hp, armor)| EntityInfo {
            name: name.into(),
            sx,
            sy: 540.,
            dist,
            hp,
            armor,
            ..Default::default()
        });
        let mut controller = AimAssistMotionController::new();
        for (priority, expected) in [(0, "cross"), (1, "near"), (2, "weak"), (3, "bare")] {
            let options = Targeting {
                priority,
                ..Default::default()
            };
            assert_eq!(
                controller
                    .select(&players, &params(), false, options)
                    .target,
                Some(AimTargetRef::Named(expected))
            );
        }
        let mut players = players;
        players[1].aim_checks = 15;
        players[1].aim_point = Some([900., 480.]);
        for checks in [1, 2, 4, 8, 15] {
            let options = Targeting {
                checks,
                ..Default::default()
            };
            assert_eq!(
                controller
                    .select(&players, &params(), false, options)
                    .target,
                Some(AimTargetRef::Named("near"))
            );
            let custom = Targeting {
                custom_area: true,
                ..options
            };
            let _ = controller.select(&players, &params(), false, custom);
            let step = controller.select(&players, &params(), false, custom);
            assert!(
                step.move_x < 0 && step.move_y < 0,
                "checks={checks} step={step:?}"
            );
            assert!(
                !controller
                    .select(&players[..1], &params(), false, custom)
                    .has_target
            );
        }
    }

    #[test]
    fn crossing_center_reverses_immediately_and_a_tie_keeps_the_current_player() {
        let mut controller = AimAssistMotionController::new();
        let a = entity("A", 1060.0, 540.0, 2.0);
        controller.update(&[a], &params(), false);
        assert_eq!(
            controller
                .update(&[entity("B", 1055.0, 540.0, 2.0), a], &params(), false)
                .target,
            Some(AimTargetRef::Named("A"))
        );
        assert!(
            controller
                .update(&[entity("A", 860.0, 540.0, 2.0)], &params(), false)
                .move_x
                < 0
        );
        assert_eq!(
            controller
                .update(&[entity("A", 960.0, 540.0, 2.0)], &params(), false)
                .move_x,
            0
        );
    }

    #[test]
    fn an_unnamed_target_is_identified_by_its_index() {
        let entities = [
            entity("", 1080.0, 540.0, 3.0),
            entity("", 500.0, 540.0, 3.0),
        ];
        let mut controller = AimAssistMotionController::new();

        let movement = controller.update(&entities, &params(), false);

        assert!(movement.has_target);
        assert_eq!(movement.target, Some(AimTargetRef::Indexed(0)));
        assert!(controller.has_latched_target());
    }

    #[test]
    fn a_target_change_clears_the_filter_but_a_stable_target_does_not() {
        // 100 px off centre, so the strength clamp does not saturate the first
        // step and the ramp is observable.
        let alpha = [entity("Alpha", 1060.0, 540.0, 3.0)];
        let beta = [entity("Beta", 1060.0, 540.0, 3.0)];
        let mut controller = AimAssistMotionController::new();

        // Same geometry, different name: the filter restarts, so the first move is
        // the same as a cold start.
        let mut p = params();
        p.strength = 100;
        let first = controller.update(&alpha, &p, false);
        let second = controller.update(&alpha, &p, false);
        assert!(
            second.move_x > first.move_x,
            "a stable target keeps ramping ({} -> {})",
            first.move_x,
            second.move_x
        );

        let switched = controller.update(&beta, &p, false);
        assert_eq!(switched.move_x, first.move_x);
    }

    #[test]
    fn a_reset_controller_behaves_like_a_fresh_one() {
        let entities = [entity("Player", 1080.0, 540.0, 3.0)];
        let mut controller = AimAssistMotionController::new();
        let _ = controller.update(&entities, &params(), false);
        let _ = controller.update(&entities, &params(), false);

        controller.reset();
        assert!(!controller.has_latched_target());

        let after_reset = controller.update(&entities, &params(), false);
        let fresh = AimAssistMotionController::new().update(&entities, &params(), false);
        assert_eq!(after_reset, fresh);
    }

    #[test]
    fn a_degenerate_viewport_is_rejected_without_panicking() {
        let entities = [entity("Player", 0.0, 0.0, 3.0)];
        let mut controller = AimAssistMotionController::new();

        for (width, height) in [(0, 1080), (1920, 0), (-5, -5)] {
            let mut tick = params();
            tick.width = width;
            tick.height = height;
            let movement = controller.update(&entities, &tick, false);
            assert!(!movement.has_target);
            assert_eq!(movement.move_x, 0);
        }
    }

    /// A NaN-scored candidate must be skipped, not selected: the managed code
    /// compares against `double.MaxValue` (`AimAssistMotionController.cs:57,78`),
    /// and every NaN comparison is false.
    #[test]
    fn a_nan_candidate_never_wins_over_a_real_one() {
        let entities = [
            entity("nan", f32::NAN, 540.0, 3.0),
            entity("second", 1030.0, 540.0, 3.0),
        ];
        let mut controller = AimAssistMotionController::new();
        let movement = controller.update(&entities, &params(), false);

        assert!(movement.has_target);
        assert_eq!(movement.target, Some(AimTargetRef::Named("second")));
        assert_ne!(movement.move_x, 0, "the real target is still aimed at");
    }

    /// With only the NaN candidate every candidate is rejected, so the tick reports
    /// no target instead of emitting a NaN-derived move.
    #[test]
    fn a_nan_only_candidate_yields_no_target() {
        let entities = [entity("nan", f32::NAN, f32::NAN, 3.0)];
        let mut controller = AimAssistMotionController::new();
        let movement = controller.update(&entities, &params(), false);

        assert!(!movement.has_target);
        assert_eq!(movement.target, None);
        assert_eq!(movement.move_x, 0);
        assert_eq!(movement.move_y, 0);
        assert!(!controller.has_latched_target());
    }

    #[test]
    fn the_index_label_formats_without_allocating_digits_wrong() {
        for index in [0_usize, 7, 42, 8_675_309, usize::MAX] {
            assert_eq!(IndexLabel::new(index).as_str(), format!("#{index}"));
        }
    }
}
