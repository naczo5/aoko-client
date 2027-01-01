//! Per-profile estimates of how fast the user closes an angular gap.
//! Only relative device input trains these estimates. Target motion and
//! the controller's own output never count as observations.

/// Preferences for the optional adaptive controller.
#[derive(Debug, Clone, Copy, PartialEq)]
pub struct AdaptiveSettings {
    /// Include learned speeds in the next profile save.
    pub remember: bool,
    /// Update the model while the user is aiming.
    pub learning: bool,
    /// Blend from the standard response to the learned response, in percent.
    pub influence: i32,
    /// Vertical correction as a percentage of the requested step.
    pub vertical: i32,
}

/// Reference interval the learned pace is stored at. The state normally arrives every 8 ms,
/// but Windows' default timer granularity can stretch a tick to ~15.6 ms; rates are converted
/// to this interval for learning/blending and converted back for the actual elapsed time.
const REFERENCE_MS: f64 = 8.0;

#[derive(Default)]
struct Pace {
    speed: f64,
    samples: u32,
}

impl Pace {
    fn observe(&mut self, speed: f64) {
        // Warm up with a running mean, then follow changes over ~32 samples.
        self.samples = self.samples.saturating_add(1);
        self.speed += (speed - self.speed) / f64::from(self.samples.min(32));
    }

    fn blend(&self, base: f64, influence: i32) -> f64 {
        let confidence = f64::from(self.samples.min(16)) / 16.0;
        let weight = confidence * f64::from(influence.clamp(0, 100)) / 100.0;
        let learned = self.speed.clamp(base * 0.35, base * 1.4);
        base + (learned - base) * weight
    }
}

#[derive(Default)]
pub(super) struct Model {
    // Separate pitch from yaw, and fine corrections from wider sweeps.
    pace: [[Pace; 2]; 2],
    previous_error: Option<[f64; 2]>,
}

impl Model {
    pub(super) fn restore(memory: aoko_protocol::profile::AimMemory) -> Self {
        Self {
            pace: memory.map(|axis| axis.map(|(speed, samples)| Pace { speed, samples })),
            previous_error: None,
        }
    }

    pub(super) fn memory(&self) -> aoko_protocol::profile::AimMemory {
        self.pace
            .each_ref()
            .map(|axis| axis.each_ref().map(|p| (p.speed, p.samples)))
    }

    pub(super) fn samples(&self) -> u32 {
        self.pace
            .iter()
            .flatten()
            .fold(0_u32, |n, pace| n.saturating_add(pace.samples))
            .min(u32::MAX - 1)
    }

    pub(super) fn interrupt(&mut self) {
        self.previous_error = None;
    }

    pub(super) fn adjust(
        &mut self,
        settings: AdaptiveSettings,
        error: [f64; 2],
        step: &mut [f64; 2],
        manual: [f64; 2],
        elapsed_ms: f64,
    ) {
        let previous = self.previous_error.replace(error);
        let period_ms = if elapsed_ms.is_finite() && elapsed_ms > 0.0 {
            elapsed_ms
        } else {
            REFERENCE_MS
        };
        let to_reference = REFERENCE_MS / period_ms;
        for axis in 0..2 {
            let input = manual[axis];
            let input_rate = input.abs() * to_reference;
            if let Some(last) = previous {
                // Use the error at the START of the user's movement. Ignore
                // pauses, reversals, oversized flicks and target handoffs.
                if settings.learning
                    && (2.0..=80.0).contains(&elapsed_ms)
                    && last[axis] * input > 0.0
                    && input.abs() <= last[axis].abs()
                    && last[axis] * error[axis] > 0.0
                {
                    let speed = input_rate;
                    if (0.01..=5.0).contains(&speed) {
                        self.pace[axis][usize::from(last[axis].abs() > 4.0)].observe(speed);
                    }
                }
            }
            // Give the user priority when pulling away or already closing
            // the entire gap. Do not spend a second full step on the same turn.
            if input * error[axis] < 0.0 || input.abs() >= error[axis].abs() {
                step[axis] = 0.0;
                continue;
            }
            let pace = &self.pace[axis][usize::from(error[axis].abs() > 4.0)];
            if pace.samples == 0 || settings.influence <= 0 {
                // Nothing observed yet (or the model is switched out): keep the
                // standard step untouched instead of subtracting manual movement
                // from a response the model has not learned.
                continue;
            }
            let base_rate = step[axis].abs() * to_reference;
            let speed = pace.blend(base_rate, settings.influence);
            let remaining_rate = (speed - input_rate).max(0.0);
            step[axis] = (remaining_rate * period_ms / REFERENCE_MS).copysign(step[axis]);
        }
        step[1] *= f64::from(settings.vertical.clamp(0, 100)) / 100.0;
    }
}

#[cfg(test)]
mod tests {
    use super::*;
    const ON: AdaptiveSettings = AdaptiveSettings {
        remember: false,
        learning: true,
        influence: 100,
        vertical: 100,
    };

    #[test]
    fn only_observed_motion_trains_the_matching_axis_and_distance() {
        let mut model = Model::default();
        for _ in 0..32 {
            model.adjust(ON, [6., 6.], &mut [1., 1.], [0.5, 0.], 8.);
        }
        let mut step = [1., 1.];
        model.adjust(ON, [6., 6.], &mut step, [0.; 2], 8.);
        assert_eq!(step, [0.5, 1.]);
        let mut fine = [1., 1.];
        model.adjust(ON, [3., 3.], &mut fine, [0.; 2], 8.);
        assert_eq!(fine, [1., 1.]);
        let frozen = AdaptiveSettings {
            learning: false,
            ..ON
        };
        for _ in 0..64 {
            model.adjust(frozen, [6., 6.], &mut [1.; 2], [2.; 2], 8.);
        }
        let mut after = [1.; 2];
        model.adjust(frozen, [6., 6.], &mut after, [0.; 2], 8.);
        assert_eq!(step, after);
    }

    #[test]
    fn manual_reversal_and_handoffs_do_not_train() {
        let mut model = Model::default();
        let mut step = [1., 1.];
        model.adjust(ON, [6.; 2], &mut step, [-1., 6.], 8.);
        assert_eq!(step, [0.; 2]);
        model.interrupt();
        let mut step = [1.; 2];
        model.adjust(
            AdaptiveSettings { vertical: 0, ..ON },
            [6.; 2],
            &mut step,
            [0.5, 0.],
            8.,
        );
        assert_eq!(
            step,
            [1., 0.],
            "without a previous observation the standard step is not reduced"
        );
        assert_eq!(model.pace[0][1].samples, 0);
    }

    #[test]
    fn elapsed_time_does_not_halve_the_learned_speed() {
        fn run(elapsed_ms: f64) -> (f64, f64) {
            let mut model = Model::default();
            let manual = 0.5 * elapsed_ms / 8.0;
            for _ in 0..32 {
                model.adjust(ON, [6.; 2], &mut [1.; 2], [manual, 0.], elapsed_ms);
            }
            let learned = model.memory()[0][1].0;
            let mut step = [1.; 2];
            model.adjust(ON, [6.; 2], &mut step, [0.; 2], elapsed_ms);
            (learned, step[0])
        }

        let (learned_8, step_8) = run(8.0);
        let (learned_16, step_16) = run(16.0);
        assert!((learned_8 - 0.5).abs() < 1e-9, "{learned_8}");
        assert!((learned_16 - learned_8).abs() < 1e-9, "{learned_16}");
        assert!((step_8 - 0.5).abs() < 1e-9, "{step_8}");
        assert!((step_16 - 1.0).abs() < 1e-9, "{step_16}");
        assert!(
            (step_16 / 16.0 - step_8 / 8.0).abs() < 1e-9,
            "16 ms ticks must deliver the same angular velocity as 8 ms ticks"
        );
    }

    #[test]
    fn assist_is_not_reduced_before_any_samples_exist() {
        let frozen = AdaptiveSettings {
            learning: false,
            ..ON
        };
        let mut model = Model::default();
        let mut step = [1.; 2];
        model.adjust(frozen, [6.; 2], &mut step, [0.5, 0.], 8.);
        assert_eq!(
            step, [1.; 2],
            "pre-sample adaptive must match the standard response"
        );
        assert_eq!(model.samples(), 0);

        // Once a pace bucket has observations, manual progress still reduces the
        // assist step so the user and the assist do not spend a second step together.
        let mut trained = Model::default();
        for _ in 0..32 {
            trained.adjust(ON, [6.; 2], &mut [1.; 2], [0.5, 0.], 8.);
        }
        let mut after = [1.; 2];
        trained.adjust(ON, [6.; 2], &mut after, [0.25, 0.], 8.);
        assert!(after[0] < 1.0, "{after:?}");
    }
}
