//! Chest Stealer: coordinate mapping, readiness gate, slot choice and cadence.
//!
//! Port of `Aoko/Core/ChestStealerController.cs` and
//! `Aoko/Core/ChestStealerCoordinateMapper.cs`, minus the two `user32` calls the
//! controller performed itself (`SetCursorPos` and the synthetic Shift press).
//! Those are I/O and belong to `aoko-platform::InputBackend`; everything that
//! *decides* what to do is here, so the interesting behaviour is testable
//! headlessly. The loop that owns the thread is the same shape as the C# one:
//!
//! ```text
//! gate -> nearest live slot -> click -> block that slot for 85 ms
//!      -> recompute distance -> sleep (interval - click elapsed)
//! ```
//!
//! `NextIntervalMs` is a distance-adaptive cadence: a slot near the cursor is
//! clicked faster than one across the window, and the whole thing stays inside
//! `35..=750 ms` so neither the client nor the server sees a burst.
//!
//! # Where the click body lives
//!
//! [`crate::loops::chest_stealer`] is the executor: `Runtime`'s supervisor maps
//! `EnabledFlag::ChestStealer` to it (`crate::runtime::supervision`), and it takes the client rect
//! from `LoopSense::client_rect` and the absolute cursor placement from `loops::place_cursor`,
//! which is the `SetCursorPos(x, y)` the managed click began with
//! (`ChestStealerController.cs:305`). Everything that *decides* is here: [`ChestGate::check`]
//! (refusal: [`IDLE_POLL_MS`]), [`WindowTracker::observe`], [`RetryBlocks::prune`],
//! [`nearest_live_slot`], a click shaped like [`crate::refill::plan_click`], a
//! [`slot_retry_cooldown_ms`] block, and then [`NO_SLOT_POLL_MS`] or [`next_interval_ms`] minus
//! the click time.

use std::collections::BTreeMap;

use aoko_protocol::state::{ChestStealerSlot, ChestStealerState, GameState};

use crate::clock::{next_below, Rng};

/// A chest whose state is older than this is ignored (`ChestStealerController.cs:76`).
pub const FRESH_STATE_MS: u64 = 300;
/// A clicked slot is skipped for this long, so one slot cannot be double-clicked
/// (`ChestStealerController.cs:77`).
pub const SLOT_RETRY_COOLDOWN_MS: u64 = 85;
/// Headroom a measured round trip is stretched by before a clicked slot is released again.
///
/// The server applies the click on the way back, so the click is only known to have landed once a
/// whole round trip has elapsed; the margin covers the bridge's once-a-second ping sample and the
/// state line's own publish cadence.
pub const SLOT_RETRY_RTT_MARGIN_MS: u64 = 80;
/// Ceiling on the round-trip-derived cooldown.
///
/// A bridge that reports a five second ping (a frozen server, or a sample taken during a
/// reload) must not hide a slot for five seconds: the click cadence is what keeps the module
/// usable, and a slot that is still listed after a sixth of a second is worth another press.
pub const SLOT_RETRY_COOLDOWN_MAX_MS: u64 = 600;
/// Poll interval while the container is not usable (`:174`).
pub const IDLE_POLL_MS: u64 = 45;
/// Poll interval while every slot is on cooldown (`:200`).
pub const NO_SLOT_POLL_MS: u64 = 20;
/// Back-off after an unexpected error (`:254`).
pub const ERROR_BACKOFF_MS: u64 = 150;
/// Configured delay clamp (`:249`).
pub const BASE_DELAY_RANGE_MS: (i32, i32) = (50, 500);
/// Final interval clamp (`:259`).
pub const INTERVAL_RANGE_MS: (i32, i32) = (35, 750);

/// A window client rect in screen coordinates, the four edges the C# `RECT`
/// carried.
#[derive(Debug, Clone, Copy, PartialEq, Eq)]
pub struct ScreenRect {
    /// Left edge.
    pub left: i32,
    /// Top edge.
    pub top: i32,
    /// Right edge (exclusive by subtraction, inclusive as a coordinate).
    pub right: i32,
    /// Bottom edge.
    pub bottom: i32,
}

impl ScreenRect {
    /// Width, floored at zero.
    #[must_use]
    pub fn width(self) -> i32 {
        (self.right - self.left).max(0)
    }

    /// Height, floored at zero.
    #[must_use]
    pub fn height(self) -> i32 {
        (self.bottom - self.top).max(0)
    }

    /// Centre of the rect, used when the cursor position is unavailable
    /// (`ChestStealerController.cs:369-378`).
    #[must_use]
    pub fn centre(self) -> (i32, i32) {
        ((self.left + self.right) / 2, (self.top + self.bottom) / 2)
    }
}

/// `ChestStealerCoordinateMapper.TryMapScaledPoint` (`:7-27`).
///
/// A slot coordinate is expressed in the game's own screen space; the click has to
/// land in OS screen space, so it is scaled by the client rect. Out-of-range input
/// is rejected rather than clamped, because a clamped click would hit a different
/// slot.
#[must_use]
pub fn map_scaled_point(
    screen_width: i32,
    screen_height: i32,
    slot_x: i32,
    slot_y: i32,
    rect: ScreenRect,
) -> Option<(i32, i32)> {
    if screen_width <= 0 || screen_height <= 0 || rect.width() <= 0 || rect.height() <= 0 {
        return None;
    }
    if slot_x < 0 || slot_x >= screen_width || slot_y < 0 || slot_y >= screen_height {
        return None;
    }

    let scale_x = f64::from(rect.width()) / f64::from(screen_width);
    let scale_y = f64::from(rect.height()) / f64::from(screen_height);

    // `(int)Math.Round(...)`: midpoint-to-even, like the rest of the movement code.
    let x = f64::from(rect.left) + (f64::from(slot_x) * scale_x).round_ties_even();
    let y = f64::from(rect.top) + (f64::from(slot_y) * scale_y).round_ties_even();
    Some((x as i32, y as i32))
}

/// Why the stealer is not clicking.
#[derive(Debug, Clone, Copy, PartialEq, Eq)]
pub enum NotReady {
    /// The module is off.
    Disabled,
    /// The bridge is not connected.
    Disconnected,
    /// The game window is not foreground.
    Background,
    /// No GUI is open and the cursor is hidden.
    NoGui,
    /// The bridge has never sent state.
    NeverUpdated,
    /// The snapshot is older than [`FRESH_STATE_MS`].
    Stale,
    /// The bridge has no chest state for the open container.
    NoContainer,
    /// The container is not ready to click yet.
    NotReady,
    /// A menu check is on and the container is not a physical chest.
    VirtualContainer,
    /// The container reports no slots.
    NoSlots,
}

/// The C# gate (`ChestStealerController.cs:157-176`), as data.
#[derive(Debug, Clone, Copy, PartialEq, Eq)]
pub struct ChestGate {
    /// `ChestStealerEnabled`.
    pub enabled: bool,
    /// Transport connected.
    pub connected: bool,
    /// Game window foreground.
    pub foreground: bool,
    /// `GuiOpen || cursor visible`.
    pub gui_active: bool,
    /// Age of the snapshot, `None` when it was never updated.
    pub state_age_ms: Option<u64>,
    /// `ChestStealerMenuCheck`: require a physical chest.
    pub menu_check: bool,
}

impl ChestGate {
    /// Evaluates the gate against a snapshot.
    pub fn check<'a>(&self, state: &'a GameState) -> Result<&'a ChestStealerState, NotReady> {
        if !self.enabled {
            return Err(NotReady::Disabled);
        }
        if !self.connected {
            return Err(NotReady::Disconnected);
        }
        if !self.foreground {
            return Err(NotReady::Background);
        }
        if !self.gui_active {
            return Err(NotReady::NoGui);
        }
        let Some(age) = self.state_age_ms else {
            return Err(NotReady::NeverUpdated);
        };
        if age > FRESH_STATE_MS {
            return Err(NotReady::Stale);
        }

        let Some(chest) = state.chest_stealer_state.as_ref() else {
            return Err(NotReady::NoContainer);
        };
        if !chest.ready {
            return Err(NotReady::NotReady);
        }
        if self.menu_check && !chest.physical {
            return Err(NotReady::VirtualContainer);
        }
        if chest.slots.is_empty() {
            return Err(NotReady::NoSlots);
        }

        Ok(chest)
    }
}

/// Which slot the next click targets.
#[derive(Debug, Clone, PartialEq)]
pub struct SlotChoice {
    /// Index into the slot list.
    pub index: usize,
    /// Distance from the cursor in client pixels.
    pub distance: f64,
}

/// Picks the live slot nearest the cursor.
///
/// `blocked` carries the per-slot retry cooldowns. Slots the bridge no longer
/// reports are pruned by [`RetryBlocks::prune`] before this runs, so a stale entry
/// cannot hide a slot that came back.
#[must_use]
pub fn nearest_live_slot(
    screen_width: i32,
    screen_height: i32,
    slots: &[ChestStealerSlot],
    blocked: &RetryBlocks,
    cursor: (i32, i32),
    rect: ScreenRect,
    now_ms: u64,
) -> Option<SlotChoice> {
    let mut best: Option<SlotChoice> = None;

    for (index, slot) in slots.iter().enumerate() {
        if blocked.is_blocked(slot.slot_number, now_ms) {
            continue;
        }
        let Some((x, y)) = map_scaled_point(screen_width, screen_height, slot.x, slot.y, rect)
        else {
            continue;
        };

        let dx = f64::from(x - cursor.0);
        let dy = f64::from(y - cursor.1);
        let distance = (dx * dx + dy * dy).sqrt();

        if best
            .as_ref()
            .is_none_or(|current| distance < current.distance)
        {
            best = Some(SlotChoice { index, distance });
        }
    }

    best
}

/// The per-slot retry cooldown for a measured server round trip, [`GameState::ping_ms`].
///
/// Anything `<= 0` is "not measured", which keeps the managed [`SLOT_RETRY_COOLDOWN_MS`] window
/// (`ChestStealerController.cs:77`). A measured round trip is stretched by
/// [`SLOT_RETRY_RTT_MARGIN_MS`] and capped at [`SLOT_RETRY_COOLDOWN_MAX_MS`]: a 264 ms server
/// holds the slot it was clicked on for 344 ms, a 1000 ms one for 600 ms, and a local one for
/// 85 ms.
///
/// This is the fix for the double-click the smoke test measured as 28 clicks for 18 targets. The
/// fixed 85 ms window is shorter than a 264 ms round trip, so on a distant server it expired while
/// every state line the loop could read still listed the item the server had already taken, and the
/// next click landed on an emptied slot. Waiting out the round trip is what the server itself says
/// the slot needs; waiting for the next *frame* was the earlier attempt at the same idea and could
/// not work, because frames arrive every ~25 ms while a click takes a quarter of a second to land.
#[must_use]
pub fn slot_retry_cooldown_ms(ping_ms: i32) -> u64 {
    if ping_ms <= 0 {
        return SLOT_RETRY_COOLDOWN_MS;
    }
    let round_trip = u64::try_from(ping_ms).unwrap_or(u64::MAX);
    SLOT_RETRY_COOLDOWN_MS.max(
        round_trip
            .saturating_add(SLOT_RETRY_RTT_MARGIN_MS)
            .min(SLOT_RETRY_COOLDOWN_MAX_MS),
    )
}

/// Per-slot retry cooldowns, keyed by the bridge's slot number.
///
/// A slot the loop has clicked is skipped for [`slot_retry_cooldown_ms`] of measured round trip, so
/// two clicks cannot land on one slot inside the window the server needs to apply the first.
///
/// [`Self::prune`] is the other half of the rule, and it is what keeps the cooldown from hiding a
/// slot that is still worth clicking: a slot the newest state line no longer reports has been
/// emptied, so it loses its block the moment it disappears instead of holding the window, and a
/// slot that refills into the container is clickable again immediately.
#[derive(Debug, Default)]
pub struct RetryBlocks {
    blocked_until: BTreeMap<i32, u64>,
}

impl RetryBlocks {
    /// Empty set.
    #[must_use]
    pub fn new() -> Self {
        Self::default()
    }

    /// Blocks a slot for the chest-stealer cooldown, [`SLOT_RETRY_COOLDOWN_MS`].
    pub fn block(&mut self, slot_number: i32, now_ms: u64) {
        self.block_for(slot_number, now_ms, SLOT_RETRY_COOLDOWN_MS);
    }

    /// Blocks a slot for an explicit cooldown. Refill uses 150 ms rather than the
    /// chest stealer's 85 ms (`RefillController.cs:83`), and the chest stealer passes
    /// [`slot_retry_cooldown_ms`] of the round trip it measured.
    pub fn block_for(&mut self, slot_number: i32, now_ms: u64, cooldown_ms: u64) {
        self.blocked_until
            .insert(slot_number, now_ms.saturating_add(cooldown_ms));
    }

    /// Whether a slot is still cooling down.
    #[must_use]
    pub fn is_blocked(&self, slot_number: i32, now_ms: u64) -> bool {
        self.blocked_until
            .get(&slot_number)
            .is_some_and(|until| *until > now_ms)
    }

    /// Number of tracked slots.
    #[must_use]
    pub fn len(&self) -> usize {
        self.blocked_until.len()
    }

    /// Whether nothing is tracked.
    #[must_use]
    pub fn is_empty(&self) -> bool {
        self.blocked_until.is_empty()
    }

    /// Drops tracking for slots the container no longer reports
    /// (`ChestStealerController.cs:344-367`).
    ///
    /// A slot the frame still lists keeps its block; one that is gone loses it, which is what
    /// lets the emptied slot be skipped instead of held, and a refilled one be clicked again
    /// without waiting out the cooldown the previous occupant of that slot earned.
    pub fn prune(&mut self, live: &[ChestStealerSlot]) {
        let has = |slot_number: &i32| live.iter().any(|slot| slot.slot_number == *slot_number);
        self.blocked_until.retain(|slot_number, _| has(slot_number));
    }

    /// Forgets everything, e.g. when the container window changes (`:188`).
    pub fn clear(&mut self) {
        self.blocked_until.clear();
    }
}

/// `ChestStealerController.NextIntervalMs` (`:381-397`).
///
/// Distance-adaptive multiplier times the configured delay, plus up to ±1/6 of the
/// base as jitter, clamped to [`INTERVAL_RANGE_MS`].
pub fn next_interval_ms(configured_delay_ms: i32, distance_px: f64, rng: &mut dyn Rng) -> i32 {
    let base = configured_delay_ms.clamp(BASE_DELAY_RANGE_MS.0, BASE_DELAY_RANGE_MS.1);
    let base_f = f64::from(base);

    let multiplier = if distance_px <= 0.0 {
        1.0
    } else if distance_px <= 24.0 {
        0.78 + rng.next_f64() * 0.14
    } else if distance_px <= 70.0 {
        0.90 + rng.next_f64() * 0.16
    } else if distance_px <= 140.0 {
        1.00 + rng.next_f64() * 0.18
    } else if distance_px <= 240.0 {
        1.10 + rng.next_f64() * 0.22
    } else {
        1.22 + rng.next_f64() * 0.26
    };

    // `Math.Max(8, baseDelay / 6)`, then a symmetric jitter draw.
    //
    // The managed draw is `_random.Next(-jitter, jitter + 1)`: an integer in
    // `-jitter..=jitter` (`ChestStealerController.cs:394`). Drawing a float from
    // `[-jitter, jitter + 1)` and rounding it instead reaches `jitter + 1` for the top
    // half of the last unit interval, which is a millisecond above the managed bound at
    // the top of the range; a half-open integer draw cannot.
    let jitter = (base / 6).max(8);
    let span = u32::try_from(jitter.saturating_mul(2).saturating_add(1)).unwrap_or(1);
    let jitter_draw = f64::from(next_below(rng, span)) - f64::from(jitter);
    let interval = (base_f * multiplier).round_ties_even() + jitter_draw;

    #[allow(clippy::cast_possible_truncation)]
    let interval = interval as i32;
    interval.clamp(INTERVAL_RANGE_MS.0, INTERVAL_RANGE_MS.1)
}

/// Stores the freshness bookkeeping the loop needs between iterations.
#[derive(Debug)]
pub struct WindowTracker {
    active_window_id: i32,
    click_count: u32,
}

/// The managed loop starts at `-1`, the "no container" id
/// (`ChestStealerController.cs:143`), and that is what [`WindowTracker::reset`]
/// restores and [`WindowTracker::active_window_id`] promises. A derived default would
/// be `0`, which reads as a real container id before the loop has seen one.
impl Default for WindowTracker {
    fn default() -> Self {
        Self {
            active_window_id: -1,
            click_count: 0,
        }
    }
}

impl WindowTracker {
    /// A tracker that has not seen a window yet.
    #[must_use]
    pub fn new() -> Self {
        Self::default()
    }

    /// Notices a container change, resetting the retry set like the C# loop does.
    /// Returns whether the window changed.
    pub fn observe(&mut self, window_id: i32, blocked: &mut RetryBlocks) -> bool {
        if window_id == self.active_window_id {
            return false;
        }
        self.active_window_id = window_id;
        self.click_count = 0;
        blocked.clear();
        true
    }

    /// Forgets the active window, used whenever the gate closes (`:177-184`).
    pub fn reset(&mut self, blocked: &mut RetryBlocks) {
        self.active_window_id = -1;
        self.click_count = 0;
        blocked.clear();
    }

    /// Counts one accepted click.
    pub fn note_click(&mut self) {
        self.click_count = self.click_count.saturating_add(1);
    }

    /// Clicks accepted in the current window.
    #[must_use]
    pub fn click_count(&self) -> u32 {
        self.click_count
    }

    /// Active container window id, `-1` when none.
    #[must_use]
    pub fn active_window_id(&self) -> i32 {
        self.active_window_id
    }
}

#[cfg(test)]
mod tests {
    use super::*;
    use crate::clock::SplitMix64;

    fn rect() -> ScreenRect {
        ScreenRect {
            left: 100,
            top: 50,
            right: 1700,
            bottom: 950,
        }
    }

    fn slot(index: i32, slot_number: i32, x: i32, y: i32) -> ChestStealerSlot {
        ChestStealerSlot {
            index,
            slot_number,
            x,
            y,
        }
    }

    fn chest(ready: bool, physical: bool, slots: Vec<ChestStealerSlot>) -> ChestStealerState {
        ChestStealerState {
            ready,
            physical,
            window_id: 7,
            screen_width: 1600,
            screen_height: 900,
            slots,
        }
    }

    #[test]
    fn coordinate_mapping_scales_into_screen_space() {
        // 1600x900 game space into a 1600x900 client rect: identity, offset by the rect.
        let point = map_scaled_point(1600, 900, 800, 450, rect());
        assert_eq!(point, Some((900, 500)));

        // Half-size client rect: coordinates halve.
        let small = ScreenRect {
            left: 0,
            top: 0,
            right: 800,
            bottom: 450,
        };
        assert_eq!(
            map_scaled_point(1600, 900, 800, 450, small),
            Some((400, 225))
        );
    }

    #[test]
    fn coordinate_mapping_rejects_out_of_range_input() {
        assert_eq!(map_scaled_point(0, 900, 1, 1, rect()), None);
        assert_eq!(map_scaled_point(1600, 0, 1, 1, rect()), None);
        assert_eq!(
            map_scaled_point(
                1600,
                900,
                1,
                1,
                ScreenRect {
                    left: 0,
                    top: 0,
                    right: 0,
                    bottom: 0
                }
            ),
            None
        );
        // Exactly at the edge is out of range, matching `slot.X >= ScreenWidth`.
        assert_eq!(map_scaled_point(1600, 900, 1600, 0, rect()), None);
        assert_eq!(map_scaled_point(1600, 900, 0, 900, rect()), None);
        assert_eq!(map_scaled_point(1600, 900, -1, 0, rect()), None);
    }

    #[test]
    fn the_gate_requires_every_condition_in_order() {
        let slots = vec![slot(0, 0, 100, 100), slot(1, 1, 200, 200)];
        let mut state = GameState {
            chest_stealer_state: Some(chest(true, true, slots)),
            ..GameState::default()
        };

        let ready = ChestGate {
            enabled: true,
            connected: true,
            foreground: true,
            gui_active: true,
            state_age_ms: Some(10),
            menu_check: true,
        };
        assert!(ready.check(&state).is_ok());

        assert_eq!(
            ChestGate {
                enabled: false,
                ..ready
            }
            .check(&state),
            Err(NotReady::Disabled)
        );
        assert_eq!(
            ChestGate {
                connected: false,
                ..ready
            }
            .check(&state),
            Err(NotReady::Disconnected)
        );
        assert_eq!(
            ChestGate {
                foreground: false,
                ..ready
            }
            .check(&state),
            Err(NotReady::Background)
        );
        assert_eq!(
            ChestGate {
                gui_active: false,
                ..ready
            }
            .check(&state),
            Err(NotReady::NoGui)
        );
        assert_eq!(
            ChestGate {
                state_age_ms: None,
                ..ready
            }
            .check(&state),
            Err(NotReady::NeverUpdated)
        );
        assert_eq!(
            ChestGate {
                state_age_ms: Some(FRESH_STATE_MS + 1),
                ..ready
            }
            .check(&state),
            Err(NotReady::Stale)
        );
        // Exactly at the freshness limit is still usable.
        assert!(ChestGate {
            state_age_ms: Some(FRESH_STATE_MS),
            ..ready
        }
        .check(&state)
        .is_ok());

        // No container at all.
        let empty = GameState::default();
        assert_eq!(ready.check(&empty), Err(NotReady::NoContainer));

        // Virtual container with the menu check on.
        state.chest_stealer_state = Some(chest(true, false, vec![slot(0, 0, 10, 10)]));
        assert_eq!(ready.check(&state), Err(NotReady::VirtualContainer));
        assert!(ChestGate {
            menu_check: false,
            ..ready
        }
        .check(&state)
        .is_ok());

        // Not ready / no slots.
        state.chest_stealer_state = Some(chest(false, true, vec![slot(0, 0, 10, 10)]));
        assert_eq!(ready.check(&state), Err(NotReady::NotReady));
        state.chest_stealer_state = Some(chest(true, true, Vec::new()));
        assert_eq!(ready.check(&state), Err(NotReady::NoSlots));
    }

    #[test]
    fn the_nearest_live_slot_wins() {
        let slots = vec![
            slot(0, 10, 100, 100),
            slot(1, 11, 800, 450),
            slot(2, 12, 1500, 850),
        ];
        let blocked = RetryBlocks::new();
        // Cursor near the middle slot.
        let choice = nearest_live_slot(1600, 900, &slots, &blocked, (900, 500), rect(), 0)
            .expect("a slot is reachable");
        assert_eq!(choice.index, 1);
        assert!(choice.distance < 10.0);
    }

    #[test]
    fn retry_blocks_hide_a_slot_until_the_cooldown_expires() {
        let slots = vec![slot(0, 10, 800, 450), slot(1, 11, 1500, 850)];
        let mut blocked = RetryBlocks::new();
        blocked.block(10, 1_000);

        assert!(blocked.is_blocked(10, 1_000));
        assert!(blocked.is_blocked(10, 1_084));
        assert!(!blocked.is_blocked(10, 1_000 + SLOT_RETRY_COOLDOWN_MS));

        // The blocked slot is skipped, so the far one is chosen.
        let choice = nearest_live_slot(1600, 900, &slots, &blocked, (900, 500), rect(), 1_000)
            .expect("the second slot is still live");
        assert_eq!(choice.index, 1);

        // Once everything is blocked there is nothing to click.
        blocked.block(11, 1_000);
        assert!(
            nearest_live_slot(1600, 900, &slots, &blocked, (900, 500), rect(), 1_000).is_none()
        );
    }

    #[test]
    fn pruning_forgets_slots_the_container_stopped_reporting() {
        let mut blocked = RetryBlocks::new();
        blocked.block(10, 0);
        blocked.block(11, 0);
        blocked.block(12, 0);
        assert_eq!(blocked.len(), 3);

        blocked.prune(&[slot(0, 10, 0, 0), slot(1, 12, 0, 0)]);
        assert_eq!(blocked.len(), 2);
        assert!(!blocked.is_blocked(11, 0));
        assert!(blocked.is_blocked(10, 0));
    }

    /// The cooldown is the measured round trip, not the fixed managed window.
    ///
    /// `SLOT_RETRY_COOLDOWN_MS` is 85 ms, so on a 264 ms server the managed window expired three
    /// times over before the server could have applied a click — and every state line the loop
    /// could read in that time still listed the item it had already taken, so the next click landed
    /// on an emptied slot. The two ends of the scale are pinned here as well: a round trip that was
    /// never measured keeps the managed window, and a bridge reporting a silly one is capped.
    #[test]
    fn the_retry_cooldown_follows_the_measured_round_trip() {
        assert_eq!(
            slot_retry_cooldown_ms(0),
            SLOT_RETRY_COOLDOWN_MS,
            "nothing measured keeps the managed 85 ms"
        );
        assert_eq!(
            slot_retry_cooldown_ms(-1),
            SLOT_RETRY_COOLDOWN_MS,
            "the bridges spell \"no sample\" as -1"
        );
        assert_eq!(
            slot_retry_cooldown_ms(5),
            SLOT_RETRY_COOLDOWN_MS,
            "a local round trip plus the margin is still inside the managed window"
        );
        assert_eq!(
            slot_retry_cooldown_ms(264),
            344,
            "a quarter-second server holds the slot for the round trip, not for 85 ms"
        );
        assert_eq!(
            slot_retry_cooldown_ms(1000),
            SLOT_RETRY_COOLDOWN_MAX_MS,
            "an unusable sample is capped instead of parking the module"
        );
    }

    /// A slot held for a round trip still drops the moment the server empties it.
    ///
    /// This is the other half of the rule: the cooldown must not outlive the item. `prune` drops a
    /// slot the newest state line no longer reports, so a server that applies the click faster than
    /// its own measured round trip is not penalised for it, and a slot that refills is clickable at
    /// once.
    #[test]
    fn a_slot_the_server_empties_is_cleared_before_its_cooldown_expires() {
        let slots = vec![slot(0, 10, 800, 450), slot(1, 11, 1500, 850)];
        let mut blocked = RetryBlocks::new();
        let cooldown = slot_retry_cooldown_ms(264);
        blocked.block_for(10, 1_000, cooldown);

        // Still cooling down two ticks later, and the near slot is not the one chosen.
        assert!(blocked.is_blocked(10, 1_200));
        let choice = nearest_live_slot(1600, 900, &slots, &blocked, (900, 500), rect(), 1_200)
            .expect("the far slot is still live");
        assert_eq!(choice.index, 1);

        // The item went away well inside the window: the block goes with it, not with the clock.
        blocked.prune(&[slot(1, 11, 1500, 850)]);
        assert!(!blocked.is_blocked(10, 1_200));
        assert!(blocked.is_empty());

        // A slot the frame still lists stays held until its window is spent.
        blocked.block_for(11, 1_000, cooldown);
        blocked.prune(&[slot(1, 11, 1500, 850)]);
        assert!(blocked.is_blocked(11, 1_000 + cooldown - 1));
        assert!(!blocked.is_blocked(11, 1_000 + cooldown));

        blocked.clear();
        assert!(blocked.is_empty());
        assert!(!blocked.is_blocked(11, 1_000));
    }

    #[test]
    fn the_window_tracker_resets_on_a_container_change() {
        let mut tracker = WindowTracker::new();
        assert_eq!(
            tracker.active_window_id(),
            -1,
            "a tracker that has not seen a container must not name one"
        );
        let mut blocked = RetryBlocks::new();
        blocked.block(10, 0);

        assert!(tracker.observe(7, &mut blocked));
        assert_eq!(tracker.active_window_id(), 7);
        assert!(blocked.is_empty(), "a new window clears retry blocks");

        tracker.note_click();
        tracker.note_click();
        assert_eq!(tracker.click_count(), 2);

        // Same window: nothing resets.
        assert!(!tracker.observe(7, &mut blocked));
        assert_eq!(tracker.click_count(), 2);

        // Different window: counters and blocks reset.
        blocked.block(11, 0);
        assert!(tracker.observe(8, &mut blocked));
        assert_eq!(tracker.click_count(), 0);
        assert!(blocked.is_empty());

        tracker.note_click();
        tracker.reset(&mut blocked);
        assert_eq!(tracker.active_window_id(), -1);
        assert_eq!(tracker.click_count(), 0);
    }

    #[test]
    fn the_interval_is_distance_adaptive_and_clamped() {
        let mut rng = SplitMix64::new(7);

        // Long distance: the multiplier is above 1.
        for _ in 0..200 {
            let interval = next_interval_ms(120, 400.0, &mut rng);
            assert!(
                (INTERVAL_RANGE_MS.0..=INTERVAL_RANGE_MS.1).contains(&interval),
                "{interval} out of range"
            );
            assert!(
                interval > 100,
                "far slots should not be clicked at full speed: {interval}"
            );
        }

        // Near distance: the multiplier is below 1.
        let near: Vec<i32> = (0..50)
            .map(|_| next_interval_ms(120, 10.0, &mut rng))
            .collect();
        assert!(near
            .iter()
            .all(|interval| (INTERVAL_RANGE_MS.0..INTERVAL_RANGE_MS.1).contains(interval)));
        assert!(
            near.iter().sum::<i32>() / near.len() as i32 <= 120,
            "near slots should be clicked no slower than the configured delay"
        );

        // Zero distance means the close-slot branch is skipped (multiplier 1.0).
        for _ in 0..50 {
            let interval = next_interval_ms(120, 0.0, &mut rng);
            assert!((INTERVAL_RANGE_MS.0..=INTERVAL_RANGE_MS.1).contains(&interval));
        }

        // Clamps hold for absurd configuration.
        assert!(next_interval_ms(0, 0.0, &mut rng) >= INTERVAL_RANGE_MS.0);
        assert!(next_interval_ms(i32::MAX, 1000.0, &mut rng) <= INTERVAL_RANGE_MS.1);
    }

    /// The jitter is an integer draw in `-jitter..=jitter`, exactly as
    /// `_random.Next(-jitter, jitter + 1)` is (`ChestStealerController.cs:393-395`).
    ///
    /// At the 50 ms floor the jitter is `max(8, 50 / 6) = 8` and the largest multiplier is
    /// below 1.48, so `(int)Math.Round(50 * 1.48) + 8 = 82` is the ceiling. A float draw
    /// in `[-jitter, jitter + 1)` that is then rounded reaches 83 for the top half of one
    /// unit interval, which is what this pins shut.
    #[test]
    fn the_jitter_stays_inside_the_managed_integer_range() {
        let mut rng = SplitMix64::new(0x5EED);

        for _ in 0..512 {
            let interval = next_interval_ms(50, 400.0, &mut rng);
            assert!(interval <= 82, "{interval} ms is above the 82 ms ceiling");
            assert!(
                interval >= INTERVAL_RANGE_MS.0,
                "{interval} ms is below the floor"
            );
        }
    }

    #[test]
    fn a_rect_with_no_area_has_no_centre_offset() {
        let degenerate = ScreenRect {
            left: 10,
            top: 20,
            right: 10,
            bottom: 20,
        };
        assert_eq!(degenerate.width(), 0);
        assert_eq!(degenerate.height(), 0);
        assert_eq!(degenerate.centre(), (10, 20));
    }
}
