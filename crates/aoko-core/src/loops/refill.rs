//! The refill executor.
//!
//! Port of `RefillController.RunAsync` (`Aoko/Core/RefillController.cs:143-296`). The managed
//! `Clicker` owned the controller and started or cancelled it from the module's arm path
//! (`Clicker.cs:1174-1188`), so the loop's existence was its switch; this body outlives the
//! switch and asks [`LoopSense::module_enabled`] every tick.
//!
//! ## Guards, in the managed order
//!
//! `RefillController.cs:150-166` is one conjunction, [`crate::refill::RefillGate`] as data. The
//! body evaluates its terms in order, then applies the Rust generation check shown last:
//!
//! | Term | Managed |
//! | --- | --- |
//! | `RefillEnabled` | the body's own switch, checked before anything else |
//! | `GameStateClient.IsConnected` | `:150` |
//! | `WindowDetection.IsMinecraftForeground()` | `:151` |
//! | `state.GuiOpen \|\| IsCursorVisible()` | `:152` |
//! | state never updated, or older than `FreshStateMs` | `:153-154` |
//! | `RefillState` absent / not `Ready` | `:155` |
//! | `Slots.Count == 0` | `:156` |
//! | snapshot predates the live connection generation | Rust A7 reconnect hardening |
//!
//! Refill has no menu-check term: it only ever clicks slots the bridge classified as a healing
//! item inside the survival inventory, so there is no server-menu shape to reject.
//!
//! ## Differences from the chest stealer, all managed
//!
//! * A window-id change clears the retry blocks but does **not** release the synthetic Shift
//!   (`:159-163`), where the chest stealer does both (`ChestStealerController.cs:178-185`).
//! * The wait is `Math.Max(1, RefillDelayMs - clickElapsedMs)` (`:230`) — a fixed cadence off
//!   the configured delay, not the chest stealer's distance-adaptive interval.
//! * No client rect means a [`NO_RECT_POLL_MS`] poll (`:167-172`) that **keeps** the retry
//!   blocks, where no live slot means a [`NO_SLOT_POLL_MS`] poll (`:222-226`). A window that
//!   reads empty for a frame is transient; the cooldowns it recorded still stand.
//!
//! The Shift ownership rule, the click shape and the per-slot cooldown come from
//! [`crate::refill`], which is where the managed constants for them live.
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
//! module-off/gate-failure/no-rect/snapshot poll, and on cancellation and final exit. Otherwise
//! the click finishes its normal accounting and cadence wait, so the retry is deferred to the
//! next safe poll rather than injected inline. Both controls are released with the left button
//! first and Shift second, while each retries independently so a refused mouse release cannot
//! be forgotten or hidden by Shift cleanup. The normal successful click sequence and cadence
//! are unchanged; retry and release robustness are the intentional behavior difference.

use std::time::Duration;

use aoko_platform::{InputBackend, Key, MouseButton};

use super::chest_stealer::SyntheticLeftButton;
use super::{LoopRuntime, LoopSense, MODULE_OFF_POLL, REFILL_MODULE};
use crate::chest_stealer::{nearest_live_slot, NotReady, RetryBlocks, ERROR_BACKOFF_MS};
use crate::refill::{
    next_wait_ms, note_click, plan_click, RefillGate, RefillWindow, ShiftAction, SyntheticShift,
    IDLE_POLL_MS, NO_SLOT_POLL_MS,
};

/// Settings the loop reads each tick.
///
/// **`RefillEnabled` is not one of them** (`Clicker.cs:1174-1188`): the managed setter started
/// and cancelled the controller. See [`LoopSense::module_enabled`].
#[derive(Debug, Clone, Copy, PartialEq, Eq, Default)]
pub struct RefillLoopConfig {
    /// `RefillDelayMs`, already clamped to `50..=500` (`Clicker.cs:1191-1204`).
    pub delay_ms: i32,
}

/// Poll while the window's client rect is unavailable (`RefillController.cs:167-172`).
///
/// It is shorter than [`IDLE_POLL_MS`] because a window that is still being created is a
/// transient condition, not "the container is unusable"; the managed body made the same
/// distinction with the same two numbers.
pub const NO_RECT_POLL_MS: u64 = 20;

/// Runs the refill loop until cancelled.
pub fn run(
    runtime: &LoopRuntime,
    sense: &dyn LoopSense,
    input: &dyn InputBackend,
    config: &RefillLoopConfig,
) {
    // The fallback settings, for a sense with no profile behind it (tests, captures).
    let started = *config;
    let mut window = RefillWindow::new();
    let mut blocked = RetryBlocks::new();
    let mut shift = SyntheticShift::new();
    let mut left = SyntheticLeftButton::default();

    while !runtime.is_cancelled() {
        // `RefillEnabled`, read fresh: the managed setter cancelled the controller
        // (`Clicker.cs:1174-1188`) instead of leaving it parked.
        if !sense.module_enabled(REFILL_MODULE) {
            release_inputs(input, &mut left, &mut shift);
            window.reset(&mut blocked);
            if !runtime.park(MODULE_OFF_POLL) {
                break;
            }
            continue;
        }

        // `RefillDelayMs` was read on every iteration (`RefillController.cs:230`), so it comes
        // from the live profile rather than from the value the bundle started with.
        let config = sense
            .loop_configs()
            .map_or(started, |configs| configs.refill);

        // The slot geometry is mapped through the window's client rect
        // (`RefillController.cs:167-172`, `:241-247`).
        //
        // A rect that reads empty for a frame is transient, not a closed gate: the managed body
        // waited [`NO_RECT_POLL_MS`] and kept its retry blocks (`:189-194`), so the slot it just
        // clicked stays cooling for its full [`crate::refill::SLOT_RETRY_COOLDOWN_MS`]. Clearing
        // them here brought that slot back a tick early and clicked it twice inside one
        // cooldown, which is exactly what the block is for.
        let client_rect = sense.client_rect();
        if client_rect.is_none() && !sense.supports_bridge_slot_click() {
            release_inputs(input, &mut left, &mut shift);
            if !runtime.park(Duration::from_millis(NO_RECT_POLL_MS)) {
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
            window.reset(&mut blocked);
            if !runtime.park(Duration::from_millis(IDLE_POLL_MS)) {
                break;
            }
            continue;
        };
        let state = &snapshot.state;
        let state_age_ms = now.saturating_duration_since(snapshot.at).as_millis() as u64;

        let gate = RefillGate {
            // The switch was checked above; it is the one term the gate cannot read from the
            // snapshot.
            enabled: true,
            connected: sense.is_connected(),
            foreground: sense.minecraft_active(),
            gui_active: state.gui_open || sense.cursor_visible(),
            state_age_ms: Some(state_age_ms),
        };

        // Age alone cannot detect a disconnect/reconnect inside the freshness window. Compare
        // the bound generation with the live counter after the managed terms, preserving their
        // reasons. A transition between the two reads fails closed; standalone senses default
        // to matching generation zero.
        let refill = match gate.check(state).and_then(|refill| {
            if generation == sense.connection_generation() {
                Ok(refill)
            } else {
                Err(NotReady::Stale)
            }
        }) {
            Ok(refill) => refill,
            Err(reason) => {
                tracing::trace!(?reason, "refill idle");
                release_inputs(input, &mut left, &mut shift);
                window.reset(&mut blocked);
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

        // A new container id drops the previous window's cooldowns and nothing else
        // (`:159-163`).
        window.observe(refill.window_id, &mut blocked);
        // Slots the bridge stopped reporting cannot be cooling down (`:165`).
        blocked.prune(&refill.slots);

        let rect = client_rect.unwrap_or(crate::chest_stealer::ScreenRect {
            left: 0,
            top: 0,
            right: refill.screen_width.max(1),
            bottom: refill.screen_height.max(1),
        });
        let cursor = input.mouse_position().unwrap_or_else(|| rect.centre());
        let now_ms = millis(runtime);
        let choice = nearest_live_slot(
            refill.screen_width,
            refill.screen_height,
            &refill.slots,
            &blocked,
            cursor,
            rect,
            now_ms,
        );
        let Some(choice) = choice else {
            // Every reported pot was recently clicked; wait for the bridge to re-scan the
            // inventory (`:222-226`).
            if !runtime.park(Duration::from_millis(NO_SLOT_POLL_MS)) {
                break;
            }
            continue;
        };
        // `ChestStealerSlot` is `Copy`, so the slot outlives the borrow of the snapshot.
        let slot = refill.slots[choice.index];

        let click_started = runtime.now();
        let mut pressed = false;

        if bridge_mode {
            pressed =
                sense.click_container_slot(refill.window_id, slot.slot_number, 0, 1, generation);
            if !pressed {
                if !runtime.park(Duration::from_millis(ERROR_BACKOFF_MS)) {
                    break;
                }
                continue;
            }
        } else {
            let plan = runtime.with_rng(|rng| {
                plan_click(refill.screen_width, refill.screen_height, &slot, rect, rng)
            });
            let Some(plan) = plan else {
                // `ClickSlotAsync` returns `-1` for an unmappable slot (`:243-245`), which records
                // no cooldown; the port polls rather than clicking a position it could not compute.
                if !runtime.park(Duration::from_millis(NO_SLOT_POLL_MS)) {
                    break;
                }
                continue;
            };

            // `SetCursorPos(x, y)` (`:247`): absolute, because a relative move cannot land on a
            // slot from an unknown cursor position.
            if let Err(error) = super::place_cursor(input, plan.x, plan.y) {
                tracing::debug!(%error, "refill cursor move failed");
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
                tracing::debug!(%error, "refill press failed");
            } else {
                pressed = true;
                // A stop during the hold must still release the button, which is what the managed
                // `finally` guaranteed (`:262-270`).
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
            // `:227-228` recorded the cooldown unconditionally because it never read
            // `SendInput`'s result. The port records it only for an accepted press, so a refused
            // one does not hide the slot for a cooldown it never spent.
            note_click(&mut blocked, slot.slot_number, millis(runtime));
        }

        // `Task.Delay(Math.Max(1, RefillDelayMs - clickElapsedMs))` (`:230`).
        let wait_ms = next_wait_ms(config.delay_ms, elapsed_ms);
        if !runtime.park(Duration::from_millis(wait_ms)) {
            break;
        }
    }

    // `finally { ReleaseSyntheticShift(); }` (`:292-295`), plus any still-pending synthetic
    // left-button release.
    release_inputs(input, &mut left, &mut shift);
}

/// `LoopRuntime::now_ms` as the `u64` the retry blocks are keyed by.
fn millis(runtime: &LoopRuntime) -> u64 {
    u64::try_from(runtime.now_ms()).unwrap_or(0)
}

/// A click's elapsed time, clamped into `i32` for [`next_wait_ms`].
fn millis32(elapsed: Duration) -> i32 {
    i32::try_from(elapsed.as_millis()).unwrap_or(i32::MAX)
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
            tracing::debug!(%error, "refill release failed");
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

/// `EnsureShiftHeld` (`RefillController.cs:300-316`), the same rule as the chest stealer's:
/// re-send an owned press, never claim a genuine one.
fn ensure_shift(input: &dyn InputBackend, shift: &mut SyntheticShift) {
    let real_shift = input.probe_key_state(Key::Shift) == Some(true);
    if shift.action(real_shift) == ShiftAction::Press {
        shift.note_press(input.key_down(Key::Shift).is_ok());
    }
}

/// `ReleaseSyntheticShift` (`:318-326`): a refused release keeps ownership so it is retried.
fn release_shift(input: &dyn InputBackend, shift: &mut SyntheticShift) {
    if !shift.is_held() {
        return;
    }
    let _ = shift.note_release(input.key_up(Key::Shift).is_ok());
}
