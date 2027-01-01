//! The triggerbot executor.
//!
//! Port of `Clicker.TriggerbotLoop(CancellationToken)` (`Aoko/Core/Clicker.cs:2837-2974`),
//! spawned by `Task.Run` at `:2820`.
//!
//! Delays, in evaluation order:
//!
//! | Condition | Delay |
//! | --- | --- |
//! | the module's own switch is off | [`super::MODULE_OFF_POLL`] |
//! | bridge lacks the module / disconnected / inactive / cursor visible | 25 ms |
//! | state older than [`TRIGGERBOT_STATE_FRESH_MS`] | 8 ms |
//! | GUI open *and* OS cursor visible | 20 ms |
//! | break-blocks owns a block target | 12 ms |
//! | `TriggerbotRequireClick` and the button is up | 8 ms |
//! | no valid target | 8 ms |
//! | end of tick | 4 ms |
//!
//! The first row is the port's: the managed arm path cancelled this loop when the module went
//! off (`Clicker.cs:2201`) instead of parking it.
//!
//! The stale check runs *before* the GUI check here, unlike the aim-assist loop.
//! That ordering is preserved because it decides whether a stale GUI state can
//! hold a target.
//!
//! The cooldown model is four nested gates (`:2930-2966`): server cooldown,
//! predicted cooldown at the reaction deadline, a minimum interval derived from the
//! tick length, and a hard cap of one full swing. All four must be ready.

//! Four v2 additions, each at its legacy default:

//! | Condition | Effect when on |
//! | --- | --- |
//! | `cooldown_aware` | a fifth gate on the bridge-reported attack strength scale |
//! | `only_crit` | fire only inside the vanilla crit window |
//! | `reaction_jitter_ms` | widens the reaction draw, from the loop RNG |
//! | `kill_aura_has_target` | a full yield to Kill Aura (unconditional) |
//! | `kill_aura_blocking` / `block_in_active` | a full yield to Kill Aura auto-block / Block In |

//! Every gate that means "not this tick" resets the reaction timer, because the
//! target it armed on is gone. The crit gate is the one exception and says so where
//! it is written: the target is still valid, only the crit window is shut.

use std::time::Duration;

use aoko_platform::{InputBackend, MouseButton};
use aoko_protocol::state::{EntityInfo, GameState};

use super::{LoopRuntime, LoopSense};
use crate::clicker::guards::normalize_cooldown_per_tick;

/// `TriggerbotStateFreshMs` (`Clicker.cs:16`).
pub const TRIGGERBOT_STATE_FRESH_MS: u64 = 35;
/// Not-runnable poll (`:2856`).
pub const IDLE_POLL: Duration = Duration::from_millis(25);
/// Stale-state poll (`:2877`).
pub const STALE_POLL: Duration = Duration::from_millis(8);
/// GUI poll (`:2883`).
pub const GUI_POLL: Duration = Duration::from_millis(20);
/// Break-blocks poll (`:2891`).
pub const BREAK_BLOCKS_POLL: Duration = Duration::from_millis(12);
/// Require-click and no-target poll (`:2897`, `:2915`).
pub const NO_TARGET_POLL: Duration = Duration::from_millis(8);
/// Steady-state tick (`:2972`).
pub const TICK_POLL: Duration = Duration::from_millis(4);

/// Crosshair radius for the screen-space entity fallback (`Clicker.cs:3041`).
pub const CROSSHAIR_FALLBACK_RADIUS: f64 = 24.0;
/// Attack radius for `CanAttackTargetNow` (`:3001`).
pub const ATTACK_RADIUS: f64 = 30.0;
/// Maximum attack range in blocks (`:3013`).
pub const MAX_ATTACK_RANGE: f64 = 3.8;

/// Settings the loop reads each tick.
///
/// **`TriggerbotEnabled` is not one of them**: the managed arm path started or cancelled this
/// loop on the switch (`Clicker.cs:2201`, `:725-728`), so the loop's existence was the switch.
/// A ported body that outlives it asks [`LoopSense::module_enabled`] every tick instead.
#[derive(Debug, Clone, Copy, PartialEq)]
pub struct TriggerbotConfig {
    /// `BreakBlocksEnabled`, shared with the click loop.
    pub break_blocks_enabled: bool,
    /// `TriggerbotRequireClick`.
    pub require_click: bool,
    /// `TriggerbotOnlyCrosshair`.
    pub only_crosshair: bool,
    /// `TriggerbotOnlyIfCanAttack`.
    pub only_if_can_attack: bool,
    /// `TriggerbotCooldownThreshold`, percent.
    pub cooldown_threshold: i32,
    /// `TriggerbotHitChance`, percent.
    pub hit_chance: i32,
    /// `triggerbotCooldownAware`: an additional gate on the attack strength scale
    /// the bridge already reports. Off is the shipping path.
    pub cooldown_aware: bool,
    /// `triggerbotMinCooldownScale`, x100 (`10..=100`).
    pub min_cooldown_scale: i32,
    /// `triggerbotOnlyCrit`: fire only inside the vanilla crit window.
    pub only_crit: bool,
    /// `triggerbotReactionJitterMs` (`0..=250`): extra reaction time drawn from the
    /// loop RNG. Never a sleep, and never a change to the post-click delay.
    pub reaction_jitter_ms: i32,
}

impl Default for TriggerbotConfig {
    fn default() -> Self {
        Self {
            break_blocks_enabled: false,
            require_click: true,
            only_crosshair: true,
            only_if_can_attack: true,
            // `Clicker.cs:2554`: the managed field initialiser, which is also what
            // `Profile::default()` stores. The port said 90.
            cooldown_threshold: 92,
            hit_chance: 100,
            cooldown_aware: false,
            min_cooldown_scale: 90,
            only_crit: false,
            reaction_jitter_ms: 0,
        }
    }
}

/// `IsCrosshairEntityFallback` (`Clicker.cs:2978-3010`).
///
/// A bridge that does not report `lookingAtEntity` still gives screen positions, so
/// a living entity inside a small radius of the crosshair counts as "on target".
#[must_use]
pub fn is_crosshair_entity_fallback(entities: &[EntityInfo], width: i32, height: i32) -> bool {
    if entities.is_empty() || width <= 0 || height <= 0 {
        return false;
    }

    let cx = f64::from(width) * 0.5;
    let cy = f64::from(height) * 0.5;
    let radius_sq = CROSSHAIR_FALLBACK_RADIUS * CROSSHAIR_FALLBACK_RADIUS;

    for entity in entities {
        if entity.hp <= 0.1 {
            continue;
        }
        if entity.sx < 0.0
            || entity.sx > width as f32
            || entity.sy < 0.0
            || entity.sy > height as f32
        {
            continue;
        }
        let dx = f64::from(entity.sx) - cx;
        let dy = f64::from(entity.sy) - cy;
        if dx * dx + dy * dy <= radius_sq {
            return true;
        }
    }

    false
}

/// `CanAttackTargetNow` (`Clicker.cs:2986-3025`).
#[must_use]
pub fn can_attack_target_now(
    entities: &[EntityInfo],
    width: i32,
    height: i32,
    looking_at_entity: bool,
    looking_at_entity_latched: bool,
) -> bool {
    if entities.is_empty() {
        return false;
    }
    if looking_at_entity || looking_at_entity_latched {
        return true;
    }
    if !is_crosshair_entity_fallback(entities, width, height) {
        return false;
    }
    if width <= 0 || height <= 0 {
        return false;
    }

    let cx = f64::from(width) * 0.5;
    let cy = f64::from(height) * 0.5;
    let radius_sq = ATTACK_RADIUS * ATTACK_RADIUS;

    let mut best_dist = f64::MAX;
    let mut found = false;

    for entity in entities {
        if entity.hp <= 0.1 {
            continue;
        }
        if entity.dist <= 0.01 || entity.dist > MAX_ATTACK_RANGE {
            continue;
        }
        if entity.sx < 0.0
            || entity.sx > width as f32
            || entity.sy < 0.0
            || entity.sy > height as f32
        {
            continue;
        }

        let dx = f64::from(entity.sx) - cx;
        let dy = f64::from(entity.sy) - cy;
        if dx * dx + dy * dy > radius_sq {
            continue;
        }

        found = true;
        if entity.dist < best_dist {
            best_dist = entity.dist;
        }
    }

    found && best_dist <= MAX_ATTACK_RANGE
}

/// The attack strength the crit window needs, in percent.
///
/// Vanilla samples `getAttackStrengthScale(0.5f)` and requires `> 0.9F`. The
/// bridge samples `getAttackStrengthScale(0.0f)`, which is never larger than the
/// 0.5f reading for the same tick, so demanding 91 % of our own sample is a
/// stricter test than the server's - it cannot admit a tick the server would
/// refuse to crit.
pub const MIN_CRIT_ATTACK_STRENGTH_PERCENT: i32 = 91;

/// The part of the vanilla crit condition this loop can check.
///
/// Vanilla (`Player.attack`) grants a critical hit when
/// `fallDistance > 0 && !onGround && !onClimbable && !isInWater &&
/// !hasEffect(BLINDNESS) && !isPassenger() && attackStrengthScale(0.5f) > 0.9`.
/// This gate covers the three the bridge publishes: `fall_distance > 0`,
/// `!on_ground`, and an attack strength of at least
/// [`MIN_CRIT_ATTACK_STRENGTH_PERCENT`].
///
/// **Not checked, so a "crit only" session can still fire a non-crit there:**
/// water, climbables, blindness and being a passenger. Each needs state the
/// modern bridge does not publish, and a publish path per condition would put
/// four more mapping lookups between the user and a gate that works.
///
/// Sprinting is not gated either. The 1.8 rule that a sprinting player cannot
/// crit was removed with the 1.9 cooldown rewrite, so gating on it here would
/// suppress crits rather than guarantee them.
///
/// `fall_distance` and `on_ground` are modern-bridge state fields. A bridge that
/// does not publish them decodes to `0.0` / `true`, which closes the window - the
/// same answer a player standing still gives. Fail-closed is the only safe default:
/// a wrong "yes" fires a non-crit where the user asked for crits.
#[must_use]
pub fn crit_window_open(state: &GameState) -> bool {
    state.fall_distance > 0.0
        && !state.on_ground
        && ((state.attack_cooldown.clamp(0.0, 1.0) * 100.0).round() as i32)
            >= MIN_CRIT_ATTACK_STRENGTH_PERCENT
}

/// Per-loop timing state, mirroring the three locals in the managed method
/// (`Clicker.cs:2839-2841`).
#[derive(Debug, Default)]
struct Timing {
    had_target: bool,
    target_ready_at: i64,
    last_click_at: i64,
}

/// Runs the triggerbot loop until cancelled.
pub fn run(
    runtime: &LoopRuntime,
    sense: &dyn LoopSense,
    input: &dyn InputBackend,
    config: &TriggerbotConfig,
) {
    let mut timing = Timing::default();
    // The fallback settings, for a sense with no profile behind it (tests, captures).
    let started = *config;

    while !runtime.is_cancelled() {
        // `TriggerbotEnabled`, read fresh. See [`TriggerbotConfig`].
        if !sense.module_enabled(super::TRIGGERBOT_MODULE) {
            timing.had_target = false;
            if !runtime.park(super::MODULE_OFF_POLL) {
                break;
            }
            continue;
        }

        // `TriggerbotRequireClick`, the cooldown threshold, the hit chance and the shared
        // break-blocks flag were all read inside the managed `while` (`:2898-2966`), so they
        // come from the live profile rather than from the value the bundle started with.
        let config = sense
            .loop_configs()
            .map_or(started, |configs| configs.triggerbot);

        let should_run = sense.supports_module(super::TRIGGERBOT_MODULE)
            && sense.is_connected()
            && sense.minecraft_active()
            && !sense.cursor_visible();

        if !should_run {
            timing.had_target = false;
            if !runtime.park(IDLE_POLL) {
                break;
            }
            continue;
        }

        let now = runtime.now();
        let now_ms = runtime.now_ms();

        // Stale before GUI, unlike the aim loop (`:2865-2871`). Read the snapshot
        // once so the age and the fields cannot come from two different frames.
        let Some(snapshot) = sense.fresh_state(now, TRIGGERBOT_STATE_FRESH_MS) else {
            timing.had_target = false;
            if !runtime.park(STALE_POLL) {
                break;
            }
            continue;
        };
        let state = &snapshot.state;

        // The bridge pulse is sampled on a separate publication cadence, so this
        // is best-effort and cannot guarantee same-tick exclusion.
        if state.auto_mace_smash_active {
            timing.had_target = false;
            if !runtime.park(NO_TARGET_POLL) {
                break;
            }
            continue;
        }

        if state.gui_open && sense.cursor_visible() {
            timing.had_target = false;
            if !runtime.park(GUI_POLL) {
                break;
            }
            continue;
        }

        if config.break_blocks_enabled
            && (state.looking_at_block || state.breaking_block)
            && !state.looking_at_entity
            && !state.looking_at_entity_latched
        {
            timing.had_target = false;
            if !runtime.park(BREAK_BLOCKS_POLL) {
                break;
            }
            continue;
        }

        // Triggerbot v2 arbitration: yield the attack/swing resource to Kill Aura.
        // Both modules emit a left click, and two owners in one tick is the shape
        // `packet-and-call-hygiene` is written about. This is unconditional - it is not
        // part of the v2 opt-in gates - and it is best-effort rather than tick-exact:
        // `killAuraHasTarget` reaches this loop through the state frame (25 ms cadence
        // plus the link), so the handover is a ~50-100 ms propagation.
        if state.kill_aura_has_target
            || state.kill_aura_blocking
            || state.block_in_active
            || state.clutch_active
        {
            timing.had_target = false;
            if !runtime.park(NO_TARGET_POLL) {
                break;
            }
            continue;
        }

        // `InputHooks.IsPhysicalLeftButtonDown` (`Clicker.cs:2897-2898`). The
        // trigger only fires on proof that the user is holding the button, so an
        // unobservable session (`None`: Wayland plus uinput, or no `/dev/input`
        // access) must not be read as "not held" and must not be read as "held"
        // either: it parks, exactly like a proven "not held", but for the recorded
        // reason. C# only had the always-answering `GetAsyncKeyState`, so the
        // unknown state is a new-platform decision rather than a parity difference.
        // The UI explains the inactivity from
        // `CapabilityReport::pointer_state_sampling` - the flag that agrees with
        // `probe_mouse_state`, not `input_observation`, which only says events are
        // delivered. Do not rewrite this as `unwrap_or(false)`.
        let left_held = input.probe_mouse_state().map(|mouse| mouse.left_down);
        if config.require_click && left_held != Some(true) {
            timing.had_target = false;
            if !runtime.park(NO_TARGET_POLL) {
                break;
            }
            continue;
        }

        let (width, height) = viewport(sense, state);
        let crosshair_on_entity = state.looking_at_entity
            || state.looking_at_entity_latched
            || is_crosshair_entity_fallback(&state.entities, width, height);
        let can_attack = can_attack_target_now(
            &state.entities,
            width,
            height,
            state.looking_at_entity,
            state.looking_at_entity_latched,
        );

        let has_target = (!config.only_crosshair || crosshair_on_entity)
            && (!config.only_if_can_attack || can_attack);

        if !has_target {
            timing.had_target = false;
            if !runtime.park(NO_TARGET_POLL) {
                break;
            }
            continue;
        }

        if !timing.had_target {
            timing.had_target = true;
            // Reaction time: 45..=220 ms, shorter with a lower cooldown threshold
            // (`:2918-2926`).
            let cooldown_threshold = config.cooldown_threshold as f32 / 100.0;
            let threshold_factor = 1.10 - cooldown_threshold.clamp(0.10, 1.00);
            let base_interval_ms = 40.0 + (threshold_factor * 110.0);
            let reaction_factor = 0.7 + (runtime.uniform() as f32 * 1.1);
            let reaction_ms = (base_interval_ms * reaction_factor).clamp(45.0, 220.0) as i64;
            // `triggerbotReactionJitterMs`: widens the reaction draw only, which is
            // what a human reaction spread looks like. It is drawn once per target
            // acquisition from the loop RNG - never `Sleep`, and never added to the
            // post-click delay, which would just read as a lower CPS. The draw is
            // skipped at the default so the RNG sequence of a legacy profile is
            // untouched.
            let jitter_ms = config.reaction_jitter_ms.clamp(0, 250);
            let reaction_ms = if jitter_ms > 0 {
                reaction_ms + i64::from(runtime.next_i32(0, jitter_ms + 1))
            } else {
                reaction_ms
            };
            timing.target_ready_at = now_ms + reaction_ms;
        }

        let server_cooldown = state.attack_cooldown.clamp(0.0, 1.0);
        let cooldown_per_tick = normalize_cooldown_per_tick(state.attack_cooldown_per_tick);
        let local_cooldown = if timing.last_click_at == 0 {
            1.0
        } else {
            (((now_ms - timing.last_click_at) as f32 / 50.0) * cooldown_per_tick).clamp(0.0, 1.0)
        };

        let mut predicted_cooldown = server_cooldown.min(local_cooldown);
        if timing.target_ready_at > now_ms {
            let ms_ahead = (timing.target_ready_at - now_ms) as f64;
            let local_ahead =
                (local_cooldown + (ms_ahead / 50.0) as f32 * cooldown_per_tick).clamp(0.0, 1.0);
            predicted_cooldown = server_cooldown.min(local_ahead);
        }

        let threshold = config.cooldown_threshold as f32 / 100.0;
        let cooldown_ready = server_cooldown >= threshold && predicted_cooldown >= threshold;
        let per_tick = cooldown_per_tick.max(0.01);
        let min_interval_ms = ((threshold / per_tick) * 50.0).ceil() as i64;
        let interval_ready =
            timing.last_click_at == 0 || (now_ms - timing.last_click_at) >= min_interval_ms;
        let full_cooldown_ms = (50.0 / per_tick).ceil() as i64;
        let hard_cap_ready =
            timing.last_click_at == 0 || (now_ms - timing.last_click_at) >= full_cooldown_ms;

        // `triggerbotCooldownAware`: a fifth gate on the attack strength scale the
        // bridge already reports. Off is the shipping path, bit for bit.
        //
        // Rounded, not truncated: the setting is a percentage, and `(0.90 * 100)`
        // truncates to 89 in f32, so a user asking for 90 would silently get 89.
        let scale_gate_ready = if config.cooldown_aware {
            let scale_x100 = (server_cooldown.clamp(0.0, 1.0) * 100.0).round() as i32;
            scale_x100 >= config.min_cooldown_scale.clamp(10, 100)
        } else {
            true
        };

        // `triggerbotOnlyCrit`: the vanilla crit window is `fallDistance > 0` and not
        // on the ground. This is the ONE guard in this loop that does not reset
        // `timing.had_target`, on purpose: the window opens and shuts inside a single
        // jump arc, and re-elapsing the whole 45..=220 ms reaction every time the
        // player lands would make crit-only unable to fire at all. The target is
        // still valid - only the crit precondition is shut for this tick.
        if config.only_crit && !crit_window_open(state) {
            if !runtime.park(NO_TARGET_POLL) {
                break;
            }
            continue;
        }

        if cooldown_ready
            && interval_ready
            && hard_cap_ready
            && scale_gate_ready
            && now_ms >= timing.target_ready_at
        {
            let hit_chance = config.hit_chance.clamp(0, 100);
            if runtime.next_i32(1, 101) <= hit_chance {
                // The managed triggerbot injects without a statistics sample: only
                // the two click loops call `StatsTracker.RecordClick`.
                if let Err(error) = input.click(MouseButton::Left) {
                    tracing::debug!(%error, "triggerbot click failed");
                }
                timing.last_click_at = now_ms;
                let mut post_click_delay = runtime.next_i32(18, 46);
                if runtime.uniform() < 0.10 {
                    post_click_delay += runtime.next_i32(20, 65);
                }
                timing.target_ready_at = now_ms + i64::from(post_click_delay);
            } else {
                timing.target_ready_at = now_ms + i64::from(runtime.next_i32(18, 34));
            }
        }

        if !runtime.park(TICK_POLL) {
            break;
        }
    }
}

/// Viewport size, falling back to the window size the sense reports.
fn viewport(sense: &dyn LoopSense, state: &GameState) -> (i32, i32) {
    if state.viewport_width > 0 && state.viewport_height > 0 {
        return (state.viewport_width, state.viewport_height);
    }
    sense.framebuffer_size().unwrap_or((0, 0))
}
