//! Action-bind dispatch: the AutoRod, Throwpot and Block In keys, and panic.
//!
//! Phase 0 (`docs/rust/CORE_AUDIT.md` §2) found the managed action binds `UNWIRED`: the capture
//! side could store them, and nothing read `Profile::auto_rod_action_key`,
//! `Profile::throwpot_action_key` or the `panic` module key to act on a press. This module is
//! the reader. Block In's action key is the same one-shot shape as Throwpot.
//!
//! Ground truth, per bind:
//!
//! | Bind | Managed trigger | Wire |
//! | --- | --- | --- |
//! | AutoRod | `InputHooks.cs:371-386` — press latches `CanConsumeAutoRodAction()` then sends, release always sends | `moduleAction`/`autoRod` (`GameStateClient.cs:953-975`) |
//! | Throwpot | `InputHooks.cs:389-402` — one-shot press, no hold semantics | `moduleAction`/`throwPot` (`GameStateClient.cs:1034-1044`) |
//! | BlockIn | one-shot press, mirroring Throwpot: no hold or release semantics | `moduleAction`/`blockIn` |
//! | Panic | `InputHooks.cs:256-260` — `ToggleModule("panic")` short-circuits to `Clicker.TriggerPanic` before any capability check | none: it is local state |
//!
//! Three differences from the managed host, each deliberate:
//!
//! * The keys are read from the same hook drain the module binds use
//!   ([`Runtime::poll_module_keys`]), not from the hook thread, so one queue has one consumer.
//! * The gates are the live ones — profile, store, capabilities, foreground — re-read on the
//!   press. The managed host read the same properties from the `Clicker`, which is the same
//!   live-state rule.
//! * A panic key stops the loop bundle as well as resetting the switches, because the two click
//!   timing states the managed reset clears (`Clicker.cs:547-548`) are owned by the loop bodies
//!   here. Dropping the bodies is what resets them; recreating them from the reset profile is
//!   what starts a clean stream.

use crate::auto_rod::{ActionGates, ActionStep, ActionTracker, AutoRodAction, AutoRodSettings};
use crate::clicker::latch::PressLatch;
use crate::runtime::foreground::any_game_screen_open;
use crate::runtime::foreground::game_is_foreground;
use crate::runtime::supervision::loop_for;
use crate::runtime::Runtime;
use aoko_protocol::module_catalog;

/// The catalog id of the AutoRod switch, `ModuleCatalog`'s `autorod`.
const AUTO_ROD_MODULE: &str = "autorod";
/// The catalog id of the Throwpot switch, `ModuleCatalog`'s `throwpot`.
const THROW_POT_MODULE: &str = "throwpot";
/// The catalog id of the Block In switch, `ModuleCatalog`'s `blockin`.
const BLOCK_IN_MODULE: &str = "blockin";
/// The catalog id of the Clutch switch, `ModuleCatalog`'s `clutch`.
const CLUTCH_MODULE: &str = "clutch";
/// The catalog id panic has no [`EnabledFlag`](aoko_protocol::module_catalog::EnabledFlag) for.
///
/// `module_catalog::flag_for_id("panic")` is `None` (`EnabledFlag::Never`), which is what made
/// `flip_module("panic")` refuse before this module read the key itself.
pub const PANIC_MODULE: &str = "panic";

/// `GameStateClient.BuildThrowPotActionMessage` (`GameStateClient.cs:1034-1044`).
///
/// One physical line, LF-terminated, `requestId` always present and `0` used by the managed
/// test that pins the shape. `enabled` is `true` in the frame the managed host sends, because
/// the gate was already answered locally.
#[must_use]
pub fn throw_pot_message(request_id: u32) -> String {
    format!(
        "{{\"type\":\"moduleAction\",\"action\":\"throwPot\",\"phase\":\"press\",\
\"enabled\":true,\"requestId\":{request_id}}}\n"
    )
}

/// The Block In action bind's `moduleAction` frame, mirroring [`throw_pot_message`].
///
/// One physical line, LF-terminated, `requestId` always present. `enabled` is `true` because
/// the gates were already answered locally.
#[must_use]
pub fn block_in_message(request_id: u32) -> String {
    format!(
        "{{\"type\":\"moduleAction\",\"action\":\"blockIn\",\"phase\":\"press\",\
\"enabled\":true,\"requestId\":{request_id}}}\n"
    )
}

/// The Clutch hold action bind's press frame.
#[must_use]
pub fn clutch_action_message(request_id: u32) -> String {
    format!(
        "{{\"type\":\"moduleAction\",\"action\":\"clutch\",\"phase\":\"press\",\
\"enabled\":true,\"requestId\":{request_id}}}\n"
    )
}

/// The Clutch hold action bind's release frame.
#[must_use]
pub fn clutch_release_message() -> String {
    "{\"type\":\"moduleAction\",\"action\":\"clutch\",\"phase\":\"release\",\
\"enabled\":true,\"requestId\":0}\n"
        .to_owned()
}

/// The action binds' own state, one object.
///
/// `AutoRodAction` owns the AutoRod press latch, `PressLatch` the one-shot binds (Throwpot,
/// Block In and panic), `ActionTracker` the pending request id, and `next_action_request` the
/// single id sequence the sending binds draw from.
#[derive(Debug, Default)]
pub(crate) struct ActionBinds {
    /// The AutoRod hold/release latch.
    auto_rod: AutoRodAction,
    /// The Throwpot press latch: one frame per physical press, no release frame.
    throw_pot: PressLatch,
    /// The Block In press latch: one frame per physical press, no release frame.
    block_in: PressLatch,
    /// The Clutch manual hold latch: sends press while gated and release when owned.
    clutch_owned: bool,
    clutch_down: bool,
    /// The panic press latch, so holding the key pans once.
    panic: PressLatch,
    /// Pending AutoRod acknowledgements.
    tracker: ActionTracker,
    /// Frames written to the bridge since the last read, for the caller's repaint decision.
    pub(crate) sent: usize,
    /// A panic press the shell has not consumed yet.
    panic_requested: bool,
    /// The last `moduleAction` request id handed out, `0` before the first press.
    ///
    /// **One counter for all sending binds** (`Interlocked.Increment(ref
    /// _nextActionRequestId)`, `GameStateClient.cs:111-139`,
    /// `docs/rust/WIRE_CONTRACT.md:266-271`). AutoRod, Throwpot and Block In share the wire, and
    /// the bridge acknowledges by the last id it saw (`SetLastActionResult` ignores an id lower
    /// than the last recorded one), so two counters would let two binds hand out the same number:
    /// the second acknowledgement would then be dropped as stale and the frame it belonged to
    /// left pending. Ids start at 1 because zero is the "nothing pending" sentinel on both ends.
    next_action_request: u32,
}

impl ActionBinds {
    pub(crate) fn new() -> Self {
        Self::default()
    }

    /// The next `moduleAction` request id, strictly increasing across every sending bind.
    fn next_request(&mut self) -> u32 {
        self.next_action_request = self.next_action_request.wrapping_add(1).max(1);
        self.next_action_request
    }
}

impl Runtime {
    /// One action-bind edge, called from the hook drain for each press and release.
    ///
    /// `down` is the physical state of the control; the latch inside each bind is what turns a
    /// repeat into a hold. Returns whether a frame reached the bridge.
    ///
    /// Every action bind is read, not just the first one that matches. `Profile::keybind_owner`
    /// refuses a module bind on a key an action holds, but nothing refused the action binds on
    /// each other, so a profile can hold one key for AutoRod, Throwpot and Block In at once -
    /// and the early `return` this used to do there is what made Throwpot inert for a whole
    /// session: the key never reached its dispatch, and switching AutoRod off did not help,
    /// because the AutoRod branch was still the one the code compared against first. Each
    /// dispatch is gated by its own module switch, so a switched-off AutoRod sends nothing and
    /// the same press still reaches the others.
    pub(crate) fn dispatch_action_key(&mut self, code: i32, down: bool) -> bool {
        let (auto_rod_key, throw_pot_key, block_in_key, clutch_key) =
            self.controller.with_profile(|profile| {
                (
                    profile.auto_rod_action_key,
                    profile.throwpot_action_key,
                    profile.block_in_action_key,
                    profile.clutch_action_key,
                )
            });

        let auto_rod_match = code == auto_rod_key && auto_rod_key > 0;
        let throw_pot_match = code == throw_pot_key && throw_pot_key > 0;
        let block_in_match = code == block_in_key && block_in_key > 0;
        let clutch_match = code == clutch_key && clutch_key > 0;

        let auto_rod_sent = auto_rod_match && self.dispatch_auto_rod(down);
        let throw_pot_sent = throw_pot_match && self.dispatch_throw_pot(down);
        let block_in_sent = block_in_match && self.dispatch_block_in(down);
        let clutch_sent = clutch_match && self.dispatch_clutch(down);

        if down {
            let mut active = Vec::new();
            if auto_rod_sent {
                active.push("AutoRod");
            }
            if throw_pot_sent {
                active.push("ThrowPot");
            }
            if block_in_sent {
                active.push("BlockIn");
            }
            if clutch_sent {
                active.push("Clutch");
            }
            if active.len() > 1 {
                self.notify(
                    "debug",
                    "keybinds",
                    "Shared trigger",
                    &format!("Dispatched {} on shared key", active.join(" + ")),
                );
            }
        }
        auto_rod_sent || throw_pot_sent || block_in_sent || clutch_sent
    }

    /// `InputHooks.HandleAutoRodKey` (`InputHooks.cs:120-135`, `:371-386`).
    ///
    /// The latch is fed on both edges: a press that fails the gates is consumed and silent, and
    /// a release is sent whenever the press was owned — even if the module was switched off in
    /// between, or the rod stays held.
    ///
    /// The switch is read **live** ([`Runtime::module_enabled`]), not from
    /// `profile.auto_rod_enabled`. The card's toggle writes the switch set and nothing else, so
    /// the profile's boolean stays at whatever was last saved and a press gated on it was inert
    /// for the whole session: turn AutoRod on in the UI and its action key did nothing.
    fn dispatch_auto_rod(&mut self, down: bool) -> bool {
        let settings = self.controller.with_profile(AutoRodSettings::from_profile);
        let gates = self.action_gates(AUTO_ROD_MODULE, self.module_enabled(AUTO_ROD_MODULE));

        match self.binds.auto_rod.on_key(down, &gates) {
            ActionStep::Press => {
                let request_id = self.binds.next_request();
                let line = crate::auto_rod::action_message(settings, request_id);
                let sent = self.send_command(&line);
                if sent {
                    self.binds.tracker.note_sent(request_id);
                    self.binds.sent += 1;
                }
                sent
            }
            // A held key repeats and the press is already out: nothing to send.
            ActionStep::Hold => false,
            ActionStep::Release => {
                let line = crate::auto_rod::release_message();
                let sent = self.send_command(&line);
                if sent {
                    self.binds.sent += 1;
                }
                sent
            }
            ActionStep::Idle => false,
        }
    }

    /// `InputHooks.HandleThrowPotKey` (`InputHooks.cs:389-402`).
    ///
    /// One frame per press and none on release: `SendThrowPotActionAsync` was a one-shot, and a
    /// release frame is not part of the protocol for `throwPot`.
    ///
    /// The switch is the live one for the same reason as [`Self::dispatch_auto_rod`]:
    /// `profile.throwpot_enabled` is only written by a save, and the card writes the switch set.
    fn dispatch_throw_pot(&mut self, down: bool) -> bool {
        let enabled = self.module_enabled(THROW_POT_MODULE);
        if !down {
            self.binds.throw_pot.end();
            return false;
        }

        let gates = self.action_gates(THROW_POT_MODULE, enabled);
        if !self.binds.throw_pot.begin(gates.allows()).trigger {
            return false;
        }

        let request_id = self.binds.next_request();
        let line = throw_pot_message(request_id);
        let sent = self.send_command(&line);
        if sent {
            self.binds.tracker.note_sent(request_id);
            self.binds.sent += 1;
        }
        sent
    }

    /// The Block In action bind, mirroring Throwpot: one frame per press and none on release.
    ///
    /// The switch is the live one for the same reason as [`Self::dispatch_auto_rod`]:
    /// `profile.block_in_enabled` is only written by a save, and the card writes the switch set.
    fn dispatch_block_in(&mut self, down: bool) -> bool {
        let enabled = self.module_enabled(BLOCK_IN_MODULE);
        if !down {
            self.binds.block_in.end();
            return false;
        }

        let gates = self.action_gates(BLOCK_IN_MODULE, enabled);
        if !self.binds.block_in.begin(gates.allows()).trigger {
            return false;
        }

        let request_id = self.binds.next_request();
        let line = block_in_message(request_id);
        let sent = self.send_command(&line);
        if sent {
            self.binds.tracker.note_sent(request_id);
            self.binds.sent += 1;
        }
        sent
    }

    /// The Clutch manual hold bind: sends `press` when pressed under live gates and `release`
    /// whenever an owned press is released (even if Clutch was switched off in between).
    fn dispatch_clutch(&mut self, down: bool) -> bool {
        if !down {
            self.binds.clutch_down = false;
            if !self.binds.clutch_owned {
                return false;
            }
            self.binds.clutch_owned = false;
            let line = clutch_release_message();
            let sent = self.send_command(&line);
            if sent {
                self.binds.sent += 1;
            }
            return sent;
        }
        if self.binds.clutch_down {
            return false;
        }
        self.binds.clutch_down = true;
        let gates = self.action_gates(CLUTCH_MODULE, self.module_enabled(CLUTCH_MODULE));
        if !gates.allows() {
            return false;
        }
        let request_id = self.binds.next_request();
        let line = clutch_action_message(request_id);
        let sent = self.send_command(&line);
        if sent {
            self.binds.clutch_owned = true;
            self.binds.tracker.note_sent(request_id);
            self.binds.sent += 1;
        }
        sent
    }

    /// The live gates every action bind shares (`InputHooks.CanConsumeAutoRodAction` `:161-186`,
    /// `CanConsumeThrowPotAction` `:190-200`).
    ///
    /// Same six facts in the same order: the module's own switch, the module the bridge says it
    /// supports, a live link, a world to act in, no GUI screen, and the game in front. The
    /// state facts come from the store's snapshot, and a missing or stale frame reads as "not
    /// in a world", which is the refusing direction.
    fn action_gates(&self, module: &str, enabled: bool) -> ActionGates {
        let store = self.controller.store();
        let connected = store.is_connected();
        let snapshot = store.snapshot();
        let fallback = aoko_protocol::state::GameState::default();
        let state = snapshot
            .as_deref()
            .map_or(&fallback, |snapshot| snapshot.state.as_ref());

        // The injected target pid, not just the title: with two Minecraft windows open the
        // title and the JVM name are identical, and this gate is what lets Chest Stealer or
        // Refill act ([`game_is_foreground`]).
        let injected_pid = store.injected_pid();
        let foreground = self
            .platform
            .as_ref()
            .and_then(|platform| platform.windows.as_deref())
            .is_some_and(|windows| game_is_foreground(windows, injected_pid));

        ActionGates {
            enabled,
            connected,
            supports_module: self.module_supported(module),
            in_world: state.in_world,
            screen_open: any_game_screen_open(state),
            foreground,
        }
    }

    /// Panic: the managed `Clicker.TriggerPanic` (`Clicker.cs:530-615`) at the state layer.
    ///
    /// The order matters and follows the managed method: stop the click streams first, so no
    /// loop clicks between this line and the reset, then reset the switches and the profile
    /// ([`crate::app::AppController::panic_reset`]), then raise the flag the shell reads to
    /// close the window (the managed `Disconnect` + `Application.Shutdown()` `:598-605` are the
    /// shell's half of the same action).
    ///
    /// **The reset's own arming is undone here, deliberately.** The managed reset applies
    /// `PANIC_ON = [autoclicker]` (`Clicker.cs:543`), so it leaves the merged arm/left-click flag
    /// on — and this port merged the two bits managed kept apart, so that one flag is also what
    /// [`Runtime::armed`] and the loop supervisor read. A flag left on beside a bundle that was
    /// just stopped is the defect this closes: the title chip and the frame said armed, and the
    /// clicker could not click until the switch was pressed twice. Clearing every loop driver is
    /// the managed `Disarm()`'s half of the same action, expressed in the one bit the port has:
    /// after a panic, `loops == None` and no loop-driving module is on.
    ///
    /// Returns whether the panic moved anything, which is what the caller repaints on.
    pub fn panic(&mut self) -> bool {
        let changed = self.panic_state();
        self.binds.panic_requested = true;
        self.notify("critical", "panic", "Panic", "All modules disabled");
        changed
    }

    /// The state half of [`Runtime::panic`], without asking the shell to close the window.
    ///
    /// The panic card's IPC command takes this and closes the window itself after the
    /// `crate::clicker::toggles::panic_disconnect_delay_ms` drain, because that close is the
    /// caller's to schedule: riding the tick's request would shut the window on the same frame the
    /// reset landed, before the final config frame — every switch off — reached the bridge.
    ///
    /// Returns whether the panic moved anything, which is what the caller repaints on.
    pub fn panic_state(&mut self) -> bool {
        self.stop_loops("panic");
        self.stop_session();
        let mut changed = self.controller.panic_reset();
        // `module_catalog::ALL` rather than a list here, and `loop_for` rather than a name
        // table: the set of flags that can raise a body is the supervisor's, so a new loop
        // cannot be stopped by the switch and missed by the panic.
        for entry in module_catalog::ALL.iter() {
            if loop_for(entry.enabled_flag).is_some() {
                changed |= self
                    .controller
                    .set_module_enabled(entry.enabled_flag, false);
            }
        }
        // `Clicker.TriggerPanicAsync` ended in `DisconnectAsync` (`Clicker.cs:598-605`), and that
        // is what cleared `IsInjected`. Nothing else notices the session ending here: the link is
        // still up, so no redial round will run to find the game gone.
        self.controller.store().set_injected(false);
        self.binds.tracker.clear();
        changed
    }

    /// A panic press, once, from the key path.
    ///
    /// The panic key is a module key in the managed host (`Profile.ModuleKeys["panic"]`), gated
    /// by the same `ShouldBlockModuleKeybinds` as any other bind (`InputHooks.cs:406`), and it
    /// short-circuits before the capability check (`:256-260`).
    pub(crate) fn dispatch_panic_key(&mut self) -> bool {
        if !self.binds.panic.begin(true).trigger {
            return false;
        }
        self.panic()
    }

    /// The release of the panic key, which re-arms its next press.
    pub(crate) fn release_panic_key(&mut self) {
        self.binds.panic.end();
    }

    /// Takes the panic request the state layer recorded.
    ///
    /// `Shell::render` asks once a frame: a `true` means a panic key was pressed and the window
    /// has to run its own close path — the same one the GUI's *Trigger Panic Now* button takes.
    /// Taking it clears it, so the close runs once.
    pub fn take_panic_request(&mut self) -> bool {
        std::mem::take(&mut self.binds.panic_requested)
    }

    /// How many action frames reached the bridge since the last call.
    ///
    /// The frame that only paints when something moved reads this beside
    /// [`Runtime::poll_module_keys`]'s count.
    pub fn take_action_frames(&mut self) -> usize {
        std::mem::take(&mut self.binds.sent)
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn block_in_message_is_the_wire_shape() {
        assert_eq!(
            block_in_message(0),
            "{\"type\":\"moduleAction\",\"action\":\"blockIn\",\"phase\":\"press\",\
\"enabled\":true,\"requestId\":0}\n"
        );
    }

    /// Every sending bind draws from one counter, so a press of any takes the next id.
    ///
    /// `Interlocked.Increment(ref _nextActionRequestId)` (`GameStateClient.cs:111-139`): one
    /// sequence for every `moduleAction`, which is what makes the bridge's "ignore an id lower
    /// than the last one" acknowledgement rule safe. Two counters handed out 1, 1, 2, 2 for
    /// strictly alternating presses, so the second acknowledgement looked stale.
    #[test]
    fn the_sending_binds_share_one_request_id_sequence() {
        let mut binds = ActionBinds::new();
        assert_eq!(
            (1..=4).map(|_| binds.next_request()).collect::<Vec<_>>(),
            vec![1, 2, 3, 4]
        );
        // Zero is the "nothing pending" sentinel on both ends, so the sequence never wraps to it.
        binds.next_action_request = u32::MAX;
        assert_eq!(binds.next_request(), 1);
    }

    /// The panic ends the session **and** leaves the switches agreeing with it.
    ///
    /// Managed kept `IsArmed` and `LeftClickEnabled` apart, so its `TriggerPanic` could leave the
    /// `PANIC_ON` arming (`Clicker.cs:543`) in place beside a clicker it had just stopped. This
    /// port merged the two bits into the one flag `armed()` and the supervisor read, so the same
    /// state became `armed() == true` with no bundle behind it: the chip and the frame said armed,
    /// and no press could click until the switch was flipped twice.
    #[test]
    fn the_panic_leaves_no_armed_switch_beside_a_stopped_bundle() {
        let mut runtime = Runtime::headless();
        runtime.set_module_enabled("autoclicker", true);
        runtime.set_module_enabled("refill", true);
        assert!(runtime.armed(), "the fixture armed the clicker");
        assert!(runtime.wants_loops(), "the fixture turned a second body on");

        assert!(runtime.panic(), "the panic moved state");

        assert!(!runtime.armed(), "the merged armed flag still reads on");
        assert!(
            !runtime.wants_loops(),
            "a loop-driving module survived the panic"
        );
        assert!(
            runtime.loop_names().is_empty(),
            "no bundle survives a panic"
        );
        assert!(runtime.take_panic_request(), "the shell has to close");
    }
}
