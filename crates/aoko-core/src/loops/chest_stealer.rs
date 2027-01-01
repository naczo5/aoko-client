//! The chest-stealer executor.
//!
//! Port of `ChestStealerController.RunAsync` (`Aoko/Core/ChestStealerController.cs:143-207`).
//! The managed `Clicker` owned that controller and started or cancelled it from the module's
//! arm path (`Clicker.cs:1076-1090`), which is why no gate was needed inside the loop there;
//! this body outlives the switch, so it asks [`LoopSense::module_enabled`] every tick.
//!
//! ## Guards, in the managed order
//!
//! `ChestStealerController.cs:157-176` evaluates one conjunction and parks for 45 ms when any
//! term fails. [`crate::chest_stealer::ChestGate`] is that managed conjunction as data. This
//! body evaluates its terms in the same order, then applies the Rust generation check shown last:
//!
//! | Term | Managed |
//! | --- | --- |
//! | `ChestStealerEnabled` | the body's own switch, checked before anything else |
//! | `GameStateClient.IsConnected` | `:159` |
//! | `WindowDetection.IsMinecraftForeground()` | `:160` |
//! | `state.GuiOpen \|\| IsCursorVisible()` | `:156`, `:161` |
//! | state never updated, or older than `FreshStateMs` | `:162-163` |
//! | `ChestStealerState` absent / not `Ready` | `:164-165` |
//! | `ChestStealerMenuCheck && !Physical` | `:166` |
//! | `Slots.Count == 0` | `:167` |
//! | snapshot predates the live connection generation | Rust A7 reconnect hardening |
//!
//! ## After the gate
//!
//! The `-1` window sentinel is [`crate::chest_stealer::WindowTracker`]: a window-id change
//! releases the synthetic Shift, clears every retry block and resets the click counter
//! (`:178-185`), and every gate failure resets it to `-1` (`:169-176`). Then the slot retry
//! blocks are pruned against the live slots (`:190-191`), the nearest unmapped-or-cooling slot
//! is chosen (`:192-199`), and a slot whose click cannot be mapped or whose cursor move is
//! refused parks instead of being blocked (`:200-205`, `:304-306`: the managed `-1`
//! elapsed-time sentinel means "not clicked", so no cooldown is recorded).
//!
//! A click records its cooldown as [`slot_retry_cooldown_ms`] of the round trip the snapshot
//! carries, which is the managed 85 ms (`:77`) stretched to what a distant server actually needs.
//! The fixed window expired long before a 264 ms server could apply the click, so the next press
//! landed on a slot whose item was already gone — the "wrong/empty" slot the smoke test measured as
//! 28 clicks for 18 targets — while every state line the loop could read still listed it.
//!
//! A missing client rect is **not** one of those gate failures. The managed
//! `GetMinecraftClientRectOnScreen()` returning nothing left the retry blocks alone
//! (`:190-192`), so this body releases the synthetic controls and parks for [`IDLE_POLL_MS`]
//! without forgetting a single cooldown: a window that reads empty for one frame must not let
//! the slot it just clicked come back early.
//!
//! ## The click
//!
//! `ClickSlotAsync` (`:296-338`) is five steps, and every one of them is here: an absolute
//! cursor placement with `SetCursorPos` (`:305`), the synthetic-Shift ownership dance
//! (`EnsureShiftHeld`, `:300-316`), a 4..=10 ms settle, a left press, an 8..=18 ms hold, and a
//! release in a `finally` so a cancelled body cannot leave the button down. The clock starts
//! before the move (`:297`) and the elapsed time is subtracted from the next interval
//! (`:203-205`), because `NextIntervalMs` is a click cadence, not an idle delay.
//!
//! The jitter (±2 px), the settle and hold draws and the cadence maths all come from
//! [`crate::refill::plan_click`] and [`crate::chest_stealer::next_interval_ms`], so this body
//! owns sequencing and nothing else.
//!
//! # Synthetic left-button ownership (Rust regression)
//!
//! The managed `finally` sent at most one `MOUSEEVENTF_LEFTUP` and only gave Shift a retry.
//! This body tracks the synthetic left button with the same ownership discipline:
//! `SyntheticLeftButton` keeps a down attempt as cleanup evidence even when the backend
//! returns an error, clears it only after an accepted `button_up`, and retains a single
//! `release_pending` bit on a refused release. Attempted and delivered downs intentionally
//! share that bit because both owe the same conservative release. A refused release is
//! retried before the cursor moves or another press is allowed (fail-closed), on every
//! module-off/gate-failure poll, and on cancellation and final exit. Otherwise the click
//! finishes its normal accounting and cadence wait, so the retry is deferred to the next safe
//! poll rather than injected inline. Both controls are released with the left button first
//! and Shift second, while each retries independently so a refused mouse release cannot be
//! forgotten or hidden by Shift cleanup. The normal successful click sequence and cadence are
//! unchanged; retry and release robustness are the intentional behavior difference.

use std::time::Duration;

use aoko_platform::{InputBackend, Key, MouseButton};

use super::{LoopRuntime, LoopSense, CHEST_STEALER_MODULE, MODULE_OFF_POLL};
use crate::chest_stealer::{
    nearest_live_slot, next_interval_ms, slot_retry_cooldown_ms, ChestGate, NotReady, RetryBlocks,
    WindowTracker, ERROR_BACKOFF_MS, IDLE_POLL_MS, NO_SLOT_POLL_MS,
};
use crate::refill::{plan_click, ShiftAction, SyntheticShift};

/// Settings the loop reads each tick.
///
/// **`ChestStealerEnabled` is not one of them** (`Clicker.cs:1076-1090`): the managed setter
/// started and cancelled the controller, so the loop's existence was the switch. See
/// [`LoopSense::module_enabled`].
#[derive(Debug, Clone, Copy, PartialEq, Eq, Default)]
pub struct ChestStealerLoopConfig {
    /// `ChestStealerDelayMs`, already clamped to `50..=500` (`Clicker.cs:1093-1106`).
    pub delay_ms: i32,
    /// `ChestStealerMenuCheck`: refuse a container the bridge did not confirm as a physical
    /// chest (`ChestStealerController.cs:166`).
    pub menu_check: bool,
}

/// Runs the chest stealer until cancelled.
pub fn run(
    runtime: &LoopRuntime,
    sense: &dyn LoopSense,
    input: &dyn InputBackend,
    config: &ChestStealerLoopConfig,
) {
    // The fallback settings, for a sense with no profile behind it (tests, captures).
    let started = *config;
    let mut tracker = WindowTracker::new();
    let mut blocked = RetryBlocks::new();
    let mut shift = SyntheticShift::new();
    let mut left = SyntheticLeftButton::default();

    while !runtime.is_cancelled() {
        // `ChestStealerEnabled`, read fresh: the managed setter cancelled the controller
        // (`Clicker.cs:1076-1090`) instead of leaving it parked.
        if !sense.module_enabled(CHEST_STEALER_MODULE) {
            release_inputs(input, &mut left, &mut shift);
            tracker.reset(&mut blocked);
            if !runtime.park(MODULE_OFF_POLL) {
                break;
            }
            continue;
        }

        // `ChestStealerDelayMs` and `ChestStealerMenuCheck` were read inside the managed loop
        // (`ChestStealerController.cs:156-166`, `:203`), so they come from the live profile.
        let config = sense
            .loop_configs()
            .map_or(started, |configs| configs.chest_stealer);

        // The slot geometry is mapped through the window's client rect, so a session that
        // cannot report one parks instead of clicking at a guessed position
        // (`ChestStealerCoordinateMapper.cs:20-23`).
        //
        // Both synthetic controls are given back here. The retry blocks are **not** cleared:
        // a window whose client area reads empty for a frame is a transient condition, and
        // `ChestStealerController.cs:190-192` keeps the per-slot cooldowns across it. Dropping
        // them let the slot just clicked come back one tick early and be clicked twice inside
        // one [`crate::chest_stealer::SLOT_RETRY_COOLDOWN_MS`] window.
        let client_rect = sense.client_rect();
        if client_rect.is_none() && !sense.supports_bridge_slot_click() {
            release_inputs(input, &mut left, &mut shift);
            if !runtime.park(Duration::from_millis(IDLE_POLL_MS)) {
                break;
            }
            continue;
        }
        let bridge_mode = client_rect.is_none();
        if bridge_mode {
            release_inputs(input, &mut left, &mut shift);
        }

        let now = runtime.now();
        // The frame and its publish generation must come from one atomic read; pairing separate
        // snapshot/generation calls could authorize a frame from different sides of a publish.
        let Some((snapshot, generation)) = sense.snapshot_with_generation() else {
            release_inputs(input, &mut left, &mut shift);
            tracker.reset(&mut blocked);
            if !runtime.park(Duration::from_millis(IDLE_POLL_MS)) {
                break;
            }
            continue;
        };
        let state = &snapshot.state;
        let state_age_ms = now.saturating_duration_since(snapshot.at).as_millis() as u64;

        let gate = ChestGate {
            // The switch was checked above, and it is the one term the gate cannot read from
            // the snapshot.
            enabled: true,
            connected: sense.is_connected(),
            foreground: sense.minecraft_active(),
            gui_active: state.gui_open || sense.cursor_visible(),
            state_age_ms: Some(state_age_ms),
            menu_check: config.menu_check,
        };

        // Age alone cannot detect a disconnect/reconnect inside the freshness window. Compare
        // the bound generation with the live counter after the managed terms, preserving their
        // reasons. A transition between the two reads fails closed; standalone senses default
        // to matching generation zero.
        let chest = match gate.check(state).and_then(|chest| {
            if generation == sense.connection_generation() {
                Ok(chest)
            } else {
                Err(NotReady::Stale)
            }
        }) {
            Ok(chest) => chest,
            Err(reason) => {
                tracing::trace!(?reason, "chest stealer idle");
                release_inputs(input, &mut left, &mut shift);
                tracker.reset(&mut blocked);
                if !runtime.park(Duration::from_millis(IDLE_POLL_MS)) {
                    break;
                }
                continue;
            }
        };

        // A refused release from an earlier click, or a down attempt whose backend result was
        // an error, stays pending until `button_up` succeeds. Retry it before selecting a slot
        // or moving the cursor, and fail closed: no new press may follow an unreleased press.
        if left.needs_release() && !release_left(input, &mut left) {
            if !runtime.park(Duration::from_millis(ERROR_BACKOFF_MS)) {
                break;
            }
            continue;
        }

        // A new container id drops the previous window's cooldowns (`:178-185`).
        tracker.observe(chest.window_id, &mut blocked);
        // Slots the bridge stopped reporting cannot be cooling down (`:190-191`), and that prune is
        // what lets a server that empties a slot faster than its own measured round trip release the
        // slot at once rather than at the end of the window.
        blocked.prune(&chest.slots);

        let rect = client_rect.unwrap_or(crate::chest_stealer::ScreenRect {
            left: 0,
            top: 0,
            right: chest.screen_width.max(1),
            bottom: chest.screen_height.max(1),
        });
        let cursor = input.mouse_position().unwrap_or_else(|| rect.centre());
        let now_ms = millis(runtime);
        let choice = nearest_live_slot(
            chest.screen_width,
            chest.screen_height,
            &chest.slots,
            &blocked,
            cursor,
            rect,
            now_ms,
        );
        let Some(choice) = choice else {
            if !runtime.park(Duration::from_millis(NO_SLOT_POLL_MS)) {
                break;
            }
            continue;
        };
        // `ChestStealerSlot` is `Copy`, so the slot outlives the borrow of the snapshot.
        let slot = chest.slots[choice.index];

        let click_started = runtime.now();
        let mut pressed = false;
        let mut next_cursor = rect.centre();

        if bridge_mode {
            pressed =
                sense.click_container_slot(chest.window_id, slot.slot_number, 0, 1, generation);
            if !pressed {
                if !runtime.park(Duration::from_millis(ERROR_BACKOFF_MS)) {
                    break;
                }
                continue;
            }
            if let Some(plan) = runtime.with_rng(|rng| {
                plan_click(chest.screen_width, chest.screen_height, &slot, rect, rng)
            }) {
                next_cursor = (plan.x, plan.y);
            }
        } else {
            let plan = runtime.with_rng(|rng| {
                plan_click(chest.screen_width, chest.screen_height, &slot, rect, rng)
            });
            let Some(plan) = plan else {
                // `ClickSlotAsync` returns `-1` when the slot cannot be mapped (`:301-303`), which
                // records no cooldown; a poll rather than a click is the port's answer to a slot
                // that is listed but unmappable.
                if !runtime.park(Duration::from_millis(NO_SLOT_POLL_MS)) {
                    break;
                }
                continue;
            };
            next_cursor = (plan.x, plan.y);

            // `SetCursorPos(x, y)` (`:305`): absolute, because a relative move cannot land on a
            // slot from an unknown cursor position.
            if let Err(error) = super::place_cursor(input, plan.x, plan.y) {
                tracing::debug!(%error, "chest stealer cursor move failed");
                if !runtime.park(Duration::from_millis(ERROR_BACKOFF_MS)) {
                    break;
                }
                continue;
            }

            ensure_shift(input, &mut shift);
            if !runtime.park(Duration::from_millis(plan.settle_ms)) {
                release_inputs(input, &mut left, &mut shift);
                break;
            }

            left.note_down_attempt();
            if let Err(error) = input.button_down(MouseButton::Left) {
                tracing::debug!(%error, "chest stealer press failed");
            } else {
                pressed = true;
                // The hold is a wait like any other: a stop during it must still release the
                // button, which is what the managed `finally` guaranteed (`:328-336`).
                let _ = runtime.park(Duration::from_millis(plan.hold_ms));
            }
            if pressed {
                // A successful release clears ownership. A refused one stays pending through the
                // normal accounting/cadence wait below; the next safe poll retries before moving.
                let _ = release_left(input, &mut left);
            }
        }

        let elapsed_ms = millis32(runtime.now().saturating_duration_since(click_started));

        if runtime.is_cancelled() {
            release_inputs(input, &mut left, &mut shift);
            break;
        }

        if pressed {
            // `:326-330` recorded the cooldown unconditionally because it never read
            // `SendInput`'s result. The port records it only for an accepted press, so a
            // refused one does not hide the slot for a cooldown it never spent.
            tracker.note_click();
            // The managed 85 ms window, stretched to the round trip the bridge measured: at 264 ms
            // the fixed window expired while every state line the loop could read still listed the
            // item the server had already taken, and the next click landed on an emptied slot.
            blocked.block_for(
                slot.slot_number,
                millis(runtime),
                slot_retry_cooldown_ms(state.ping_ms),
            );
        }

        // `NextIntervalMs(clicker.ChestStealerDelayMs, nextDistance)` minus the click time
        // (`:201-205`). The distance is measured from the cursor where it now is, which is the
        // slot just clicked, so the next wait is short for a neighbour and long across the GUI.
        let next_distance = nearest_live_slot(
            chest.screen_width,
            chest.screen_height,
            &chest.slots,
            &blocked,
            next_cursor,
            rect,
            millis(runtime),
        )
        .map_or(0.0, |next| next.distance);
        let interval =
            runtime.with_rng(|rng| next_interval_ms(config.delay_ms, next_distance, rng));
        let wait_ms = u64::try_from((interval - elapsed_ms).max(1)).unwrap_or(1);

        if !runtime.park(Duration::from_millis(wait_ms)) {
            break;
        }
    }

    // `finally { ReleaseSyntheticShift(); }` (`:203-206`), plus any still-pending synthetic
    // left-button release.
    release_inputs(input, &mut left, &mut shift);
}

/// `LoopRuntime::now_ms` as the `u64` the retry blocks are keyed by.
///
/// Negative is impossible for a monotonic clock, and saturating at zero keeps it total.
fn millis(runtime: &LoopRuntime) -> u64 {
    u64::try_from(runtime.now_ms()).unwrap_or(0)
}

/// A click's elapsed time, clamped into `i32` for the interval subtraction.
fn millis32(elapsed: Duration) -> i32 {
    i32::try_from(elapsed.as_millis()).unwrap_or(i32::MAX)
}

/// Synthetic left-button cleanup ownership for one container loop.
///
/// One bit is sufficient: attempted and delivered downs owe the same conservative `button_up`,
/// and a backend error is not proof that the OS saw nothing. Recording separate attempt and
/// delivery bits would not change any release decision. The bit is set before the down call,
/// survives a refused release, and clears only after an accepted `button_up`, so every exit
/// path and the pre-click barrier retries instead of forgetting a possibly held button.
#[derive(Debug, Default, Clone, Copy, PartialEq, Eq)]
pub(crate) struct SyntheticLeftButton {
    /// A down was attempted or a release was refused, with no accepted release since.
    release_pending: bool,
}

impl SyntheticLeftButton {
    /// Whether a release attempt is owed, including an uncertain down attempt.
    #[must_use]
    pub(crate) fn needs_release(self) -> bool {
        self.release_pending
    }

    /// Marks a release pending before calling the backend; either down result keeps it set.
    pub(crate) fn note_down_attempt(&mut self) {
        self.release_pending = true;
    }

    /// Records one release attempt and returns whether a release is still owed.
    pub(crate) fn note_release(&mut self, accepted: bool) -> bool {
        self.release_pending = !accepted;
        self.needs_release()
    }
}

/// Attempts the synthetic left-button release owed by a click.
///
/// A refused `button_up` leaves the pending bit set so the next safe poll or cleanup retries
/// it. Returns whether no release remains owed.
fn release_left(input: &dyn InputBackend, left: &mut SyntheticLeftButton) -> bool {
    if !left.needs_release() {
        return true;
    }
    match input.button_up(MouseButton::Left) {
        Ok(()) => {
            let _ = left.note_release(true);
            true
        }
        Err(error) => {
            let _ = left.note_release(false);
            tracing::debug!(%error, "chest stealer release failed");
            false
        }
    }
}

/// Releases the synthetic left button before Shift. Each control keeps its own ownership and
/// retry, so a refused mouse release does not prevent Shift from being given back.
fn release_inputs(
    input: &dyn InputBackend,
    left: &mut SyntheticLeftButton,
    shift: &mut SyntheticShift,
) {
    let _ = release_left(input, left);
    release_shift(input, shift);
}

/// `EnsureShiftHeld` (`ChestStealerController.cs:300-316`).
///
/// A genuine Shift press short-circuits **unless** this body already owns a synthetic press,
/// in which case the press is re-sent: a focus change can drop it without telling either side,
/// and re-sending is idempotent while a missing press turns the click into a plain pickup.
fn ensure_shift(input: &dyn InputBackend, shift: &mut SyntheticShift) {
    // `GetAsyncKeyState` answers for the physical key; an unobservable session is read as "not
    // held", which is the managed answer when the call fails.
    let real_shift = input.probe_key_state(Key::Shift) == Some(true);
    if shift.action(real_shift) == ShiftAction::Press {
        shift.note_press(input.key_down(Key::Shift).is_ok());
    }
}

/// `ReleaseSyntheticShift` (`:318-326`).
///
/// Ownership survives a refused release, so the next call retries instead of leaving a
/// synthetic Shift held with nothing tracking it.
fn release_shift(input: &dyn InputBackend, shift: &mut SyntheticShift) {
    if !shift.is_held() {
        return;
    }
    let _ = shift.note_release(input.key_up(Key::Shift).is_ok());
}
