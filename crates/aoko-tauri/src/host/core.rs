//! The host's one piece of state: the runtime, the config store, and the tick.
//!
//! Everything an IPC command does is a method here, and every method runs under the host's
//! mutex so a command and the 60 Hz tick can never interleave. The tick is what makes the
//! runtime *live*: it drains the input hook, runs the GTB solver and samples playtime. Nothing
//! in `aoko-core` polls on its own, which is what lets the same runtime be driven by this
//! thread or by a test's step clock.

use std::sync::atomic::{AtomicBool, Ordering};
use std::sync::Arc;
use std::time::Instant;

use aoko_core::accounts::AccountStore;
use aoko_core::clicker::toggles::panic_disconnect_delay_ms;
use aoko_core::runtime::{KeyCapture, Runtime};

use crate::host::auto_save::AutoSaver;
use crate::host::profiles::Configs;

/// The app-close request, called from the tick thread.
pub type CloseSink = Arc<dyn Fn() + Send + Sync + 'static>;

/// Closes the application after the panic drain, on a thread of its own.
///
/// **The one close both panic paths take.** [`crate::host::core::Core::tick`] reaches it with a
/// close request the panic *key* recorded, and
/// [`crate::commands::modules::panic`] with the kill switch's. They answer the same way for the
/// same reason: the reset that switches every module off and the close are one action, separated by
/// [`aoko_core::clicker::toggles::panic_disconnect_delay_ms`] — the managed 250 ms between
/// `TriggerPanicAsync`'s reset and its `DisconnectAsync` (`Clicker.cs:586-587`).
///
/// The close used to run in the same tick as the reset, so the app went away before the ingest
/// thread reached its next `config` write (`crate::runtime`'s pump syncs the frame at the top of
/// every iteration): Minecraft kept running every module the user had just panicked out of, for
/// as long as the game outlived the app. Routed through here, the key gets the same quarter
/// second the card gets to put the final frame — every switch off — on the wire.
///
/// The wait runs off the caller's thread so the tick and the IPC command both answer at once:
/// holding the host mutex for a quarter of a second would freeze the very button that asked.
pub fn close_after_panic_drain(close: CloseSink, drain_ms: Option<u64>) {
    std::thread::spawn(move || {
        if let Some(millis) = drain_ms {
            std::thread::sleep(std::time::Duration::from_millis(millis));
        }
        close();
    });
}

/// Whether the window could show the last state event, shared by the emitter and the drain.
///
/// The emitter writes it outside the host mutex; `Core::take_captured` reads it inside the
/// lock. An atomic rather than a live window query, because a query from under the mutex
/// could deadlock against a sync command blocked on that same mutex on the main thread.
pub type StateGate = Arc<AtomicBool>;

/// The two window-facing hooks the shell wires up, absent from a headless core.
pub struct ShellHooks {
    /// Closes the application: the panic key's last act.
    pub close: CloseSink,
    /// Whether the window can currently receive a state event. A captured bind parks while
    /// this is closed and rides the first event the window can actually show.
    pub shown: StateGate,
}

/// The host state behind the mutex.
pub struct Core {
    runtime: Runtime,
    /// The named-config store.
    pub(super) configs: Configs,
    /// The saved-accounts store, `None` when there is no app-data directory.
    pub(super) accounts: Option<AccountStore>,
    /// The coalesced auto-save writer, `None` when there is no store.
    saver: Option<AutoSaver>,
    /// Monotonic counter for [`crate::ipc::StateEventDto::seq`].
    seq: u64,
    /// The capture the hook has recorded and the UI has not been told about yet.
    pending_capture: Option<KeyCapture>,
    /// The recorded press, delivered exactly once.
    captured: Option<(KeyCapture, i32)>,
    /// The press [`crate::host::snapshot`] handed to the event being emitted, held until the
    /// sink says whether that event reached the window.
    ///
    /// The drain cannot know, because the emitter samples visibility itself, outside this lock
    /// and after the event is built: the gate it consults here is the reading the *previous*
    /// emit published. A window minimised in the gap between the two readings — a `Win+D`
    /// between two frames — made them disagree, and the press was already out of `captured` when
    /// the repaint was suppressed, so the keybind the user had just pressed was never applied.
    /// [`Core::confirm_state_delivery`] decides: delivered, and the press is gone; suppressed or
    /// refused, and it goes back in `captured` to ride the next event the window can show.
    unsettled_capture: Option<(KeyCapture, i32)>,
    /// The window hooks, `None` for a headless core.
    shell: Option<ShellHooks>,
}

impl Core {
    /// Wraps a runtime, a config store, and an account store.
    ///
    /// The account store is a parameter, not resolved here: `headless()` and
    /// the tests pass `None` so they never touch the developer's real
    /// `accounts.json`, and production wiring in `lib.rs` passes
    /// `AccountStore::at_default_root()`.
    #[must_use]
    pub fn new(
        runtime: Runtime,
        configs: Configs,
        accounts: Option<AccountStore>,
        shell: Option<ShellHooks>,
    ) -> Self {
        let saver = configs.open_saver();
        Self {
            runtime,
            configs,
            accounts,
            saver,
            seq: 0,
            pending_capture: None,
            captured: None,
            unsettled_capture: None,
            shell,
        }
    }

    /// A host with no store and a runtime that owns no platform surface.
    ///
    /// This is the seam the IPC contract test and the unit tests use: the same command bodies,
    /// no window, no hook, no file. `Runtime::headless` takes the default capability report, so
    /// nothing here probes the machine a test runs on.
    #[must_use]
    pub fn headless() -> Self {
        Self::new(
            Runtime::headless(),
            Configs::unavailable("headless host"),
            None,
            None,
        )
    }

    /// A host over an explicit store, for a test that wants real files in a temp directory.
    #[must_use]
    pub fn with_configs(runtime: Runtime, configs: Configs) -> Self {
        Self::new(runtime, configs, None, None)
    }

    /// The runtime, for a read-only question.
    #[must_use]
    pub fn runtime(&self) -> &Runtime {
        &self.runtime
    }

    /// The runtime, for a mutation.
    pub fn runtime_mut(&mut self) -> &mut Runtime {
        &mut self.runtime
    }

    /// One tick: drain the hook, run the solver, sample playtime, collect a captured key,
    /// honour the panic key.
    ///
    /// The order matters. The hook is drained first so a keypress binds or toggles before the
    /// solver looks at the state it produced, and the capture is read after the drain because
    /// the drain is what records it. The panic request is taken last: the runtime reset its
    /// loops and switches on the press, and what is left is the shell's close — the same clean
    /// `Application.Shutdown()` the managed host's `TriggerPanic` ended with.
    ///
    /// That close goes through [`close_after_panic_drain`], not straight at the sink. The reset
    /// has already happened by the time the request is read, so the drain is the link's own
    /// answer ([`Core::panic_drain`]): closing inside this tick shut the window before the
    /// ingest thread could send the config frame the reset produced, which is the whole reason
    /// the Panic card waits.
    pub fn tick(&mut self, now: Instant) -> TickReport {
        let flipped = self.runtime.poll_module_keys();
        self.runtime.poll_unsupported_version_notice();
        self.runtime.poll_gtb(now);
        let playtime_seconds = self.runtime.sample_playtime();
        if let Some((target, code)) = self.runtime.take_captured_key() {
            tracing::debug!(target = %target.target(), code, "a bind was captured");
            self.pending_capture = Some(target.clone());
            self.captured = Some((target, code));
        }
        if self.runtime.take_panic_request() {
            tracing::info!("the panic key asked the shell to close, after the drain");
            let drain = self.panic_drain();
            if let Some(shell) = self.shell.as_ref() {
                close_after_panic_drain(Arc::clone(&shell.close), drain);
            }
        }
        TickReport {
            flipped,
            playtime_seconds,
        }
    }

    /// The panic card's kill switch: reset every switch, and report how long the caller has to
    /// hold the link open before closing the window.
    ///
    /// The reset itself is [`Runtime::panic_state`], i.e. the state half of the panic key's
    /// [`Runtime::panic`] without the tick's close request: the caller closes the window its own
    /// way, after the drain. The drain is
    /// [`aoko_core::clicker::toggles::panic_disconnect_delay_ms`] — the managed 250 ms between
    /// `TriggerPanicAsync`'s reset and its `DisconnectAsync` (`Clicker.cs:586-587`) — and it is
    /// `None` when there is no link, because there is then no socket to flush and nothing to wait
    /// for.
    #[must_use]
    pub fn panic(&mut self) -> Option<u64> {
        self.runtime.panic_state();
        self.panic_drain()
    }

    /// How long a panic close has to wait for the final `config` frame to reach the bridge.
    ///
    /// Reads the link rather than resetting anything, so the two paths can share it: the card
    /// asks before its reset ([`Core::panic`]) and the tick asks after the key's
    /// ([`Runtime::panic`]). Both answers are the same, because the reset does not touch the
    /// link — `panic_state` stops the loops and the session, and the socket stays up until the
    /// close takes the process with it.
    #[must_use]
    pub fn panic_drain(&self) -> Option<u64> {
        panic_disconnect_delay_ms(self.runtime.controller().store().is_connected())
    }

    /// The capture request the UI asked for, if it is still armed.
    #[must_use]
    pub fn capture_target(&self) -> Option<String> {
        self.runtime.capture_target().map(KeyCapture::target)
    }

    /// The store handle the config commands write through.
    pub(super) fn configs(&self) -> &Configs {
        &self.configs
    }

    /// The auto-save writer, when there is a store.
    pub(super) fn saver(&self) -> Option<&AutoSaver> {
        self.saver.as_ref()
    }

    /// Takes the next sequence number for a state event.
    pub(super) fn next_seq(&mut self) -> u64 {
        self.seq += 1;
        self.seq
    }

    /// Takes the recorded capture, leaving nothing behind but the unsettled copy.
    ///
    /// A capture recorded while the window cannot receive a state event parks here: draining
    /// it into an event would hand it to an emitter that suppresses the event and loses the
    /// press. It rides the first event the gate opens for instead.
    ///
    /// The gate can only be as fresh as the last emit, though, so a press that passes it is not
    /// delivered yet — nothing has tried to emit it. It is kept in `unsettled_capture` until
    /// [`Core::confirm_state_delivery`] reports whether the event carrying it reached the window.
    pub(super) fn take_captured(&mut self) -> Option<(KeyCapture, i32)> {
        if self.captured.is_some() && !self.window_can_receive_state() {
            return None;
        }
        let taken = self.captured.take();
        if let Some(press) = taken.as_ref() {
            self.pending_capture = None;
            self.unsettled_capture = Some((press.0.clone(), press.1));
        }
        taken
    }

    /// Records what became of the event the last state snapshot was built into.
    ///
    /// `delivered` is the sink's answer: `true` means the event reached the window, so the press
    /// it carried has been delivered and is dropped; `false` means the window was minimised or
    /// hidden when the sink sampled it, or the runtime refused the event, and the press goes back
    /// in the buffer. The next event that can be shown carries it — exactly once, because the
    /// restore puts back what the take removed.
    pub(super) fn confirm_state_delivery(&mut self, delivered: bool) {
        let Some((target, code)) = self.unsettled_capture.take() else {
            return;
        };
        if !delivered {
            self.pending_capture = Some(target.clone());
            self.captured = Some((target, code));
        }
    }

    /// The capture target still owed to the UI.
    pub(super) fn pending_capture_target(&self) -> Option<String> {
        self.pending_capture.as_ref().map(KeyCapture::target)
    }

    /// Whether the window can receive a state event, as far as the shell has reported.
    ///
    /// A core with no shell — the tests' headless seam — always can.
    fn window_can_receive_state(&self) -> bool {
        self.shell
            .as_ref()
            .is_none_or(|shell| shell.shown.load(Ordering::Acquire))
    }
}

/// What one tick did, for a caller that wants to repaint or log.
#[derive(Debug, Clone, Copy, PartialEq, Eq, Default)]
pub struct TickReport {
    /// Module switches that moved.
    pub flipped: usize,
    /// Whole seconds of playtime the tracker was offered.
    pub playtime_seconds: u64,
}

#[cfg(test)]
mod tests {
    use super::*;
    use std::sync::mpsc;
    use std::time::Duration;

    fn shelled(shown: bool) -> (Core, StateGate) {
        let gate: StateGate = Arc::new(AtomicBool::new(shown));
        let core = Core::new(
            Runtime::headless(),
            Configs::unavailable("test host"),
            None,
            Some(ShellHooks {
                close: Arc::new(|| {}),
                shown: Arc::clone(&gate),
            }),
        );
        (core, gate)
    }

    #[test]
    fn a_capture_parks_while_the_window_cannot_receive_state() {
        let (mut core, shown) = shelled(false);
        core.captured = Some((KeyCapture::Module("triggerbot".to_owned()), 0x70));
        core.pending_capture = Some(KeyCapture::Module("triggerbot".to_owned()));

        assert!(
            core.take_captured().is_none(),
            "a gated capture is not drained into an event nobody can show"
        );
        assert!(core.captured.is_some(), "the press is still parked");

        shown.store(true, Ordering::Release);
        let taken = core.take_captured().expect("the gate opened");
        assert_eq!(taken.1, 0x70, "the parked code, not a replacement");
        assert!(core.pending_capture.is_none(), "delivered exactly once");
    }

    #[test]
    fn a_headless_core_delivers_a_capture_without_a_gate() {
        let mut core = Core::headless();
        core.captured = Some((KeyCapture::Action("autoRod".to_owned()), 0x52));
        assert_eq!(
            core.take_captured().expect("no gate to park behind").0,
            KeyCapture::Action("autoRod".to_owned())
        );
    }

    /// The press an event carries survives the window going away in between.
    ///
    /// The drain reads the gate the *previous* emit published; the sink samples visibility again
    /// when it actually emits. A window minimised in that gap — `Win+D` between two frames — made
    /// the two disagree, and the press was already out of `captured` when the repaint was
    /// suppressed: the keybind the user had just pressed was never applied, and nothing was left
    /// in the core to retry with. The sink's answer settles it now, so a suppressed event hands
    /// the press back and the next event that can be shown carries it.
    #[test]
    fn a_capture_a_suppressed_event_carried_rides_the_next_one() {
        let (mut core, shown) = shelled(true);
        let press = KeyCapture::Module("triggerbot".to_owned());
        core.captured = Some((press.clone(), 0x70));
        core.pending_capture = Some(press.clone());

        let built = core.state(Instant::now());
        assert!(
            built.capture.is_some(),
            "the gate was open when the event was built, so it carried the press"
        );
        assert!(
            core.captured.is_none(),
            "and the press left the buffer with it"
        );

        // The window went away between that reading and the emit, so the sink suppressed the
        // event. The press must come back rather than die with the repaint.
        shown.store(false, Ordering::Release);
        core.confirm_state_delivery(false);
        assert_eq!(
            core.captured.as_ref().map(|(target, code)| (target, *code)),
            Some((&press, 0x70)),
            "the press is back in the buffer"
        );
        assert_eq!(
            core.pending_capture_target(),
            Some(press.target()),
            "and the UI is owed its target again"
        );

        // The gate opens: the parked press rides the next event, and the delivery settles it.
        shown.store(true, Ordering::Release);
        let carried = core.state(Instant::now());
        let capture = carried.capture.expect("the parked press rides this one");
        assert_eq!(capture.vk, 0x70);
        core.confirm_state_delivery(true);
        assert!(core.captured.is_none(), "delivered, so it is gone");
        assert!(core.pending_capture.is_none(), "and nothing is owed");
        assert!(
            core.state(Instant::now()).capture.is_none(),
            "a delivered press is never delivered twice"
        );
    }

    /// A refused emit gives the press back exactly like a suppressed one.
    #[test]
    fn an_undelivered_emit_hands_the_capture_back() {
        let (mut core, _gate) = shelled(true);
        core.captured = Some((KeyCapture::Action("throwpot".to_owned()), 0x54));

        let built = core.state(Instant::now());
        assert!(built.capture.is_some());
        core.confirm_state_delivery(false);

        assert_eq!(
            core.take_captured().expect("still buffered").1,
            0x54,
            "the queued press, not a placeholder"
        );
    }

    #[test]
    fn a_headless_tick_drives_the_solver_and_the_hook_without_a_platform() {
        let mut core = Core::headless();
        let start = Instant::now();

        // No hook and no session: the tick is a no-op that must not panic and must not claim
        // playtime it did not see.
        for step in 0..5 {
            let report = core.tick(start + Duration::from_millis(16 * step));
            assert_eq!(report.flipped, 0);
            assert_eq!(report.playtime_seconds, 0);
        }
    }

    #[test]
    fn a_headless_core_still_refuses_the_store_commands_by_name() {
        let core = Core::headless();
        let error = core.configs().list().expect_err("no store");
        assert!(error.message.contains("headless host"));
    }

    #[test]
    fn the_sequence_counter_moves_once_per_event() {
        let mut core = Core::headless();
        assert_eq!(core.next_seq(), 1);
        assert_eq!(core.next_seq(), 2);
    }

    /// The panic key's close waits for the link, exactly like the Panic card's.
    ///
    /// With a link up the drain is the managed 250 ms
    /// (`aoko_core::clicker::toggles::panic_disconnect_delay_ms`), and the close must leave on a
    /// thread rather than land inside the tick: the tick used to close the app in the same frame
    /// as the reset, before the ingest thread ran its next config write, so the bridge kept
    /// running every module the panic had just switched off.
    #[test]
    fn the_panic_key_closes_the_shell_after_the_drain() {
        let (sender, receiver) = mpsc::channel();
        let mut core = Core::new(
            Runtime::headless(),
            Configs::unavailable("test host"),
            None,
            Some(ShellHooks {
                close: Arc::new(move || {
                    let _ = sender.send(());
                }),
                shown: Arc::new(AtomicBool::new(true)),
            }),
        );
        core.runtime().controller().store().set_connected(true);

        // A panic press, as the hook drain would have recorded it.
        core.runtime_mut().panic();
        core.tick(Instant::now());

        assert!(
            receiver.try_recv().is_err(),
            "the close landed inside the tick, before the config frame could go out"
        );
        receiver
            .recv_timeout(Duration::from_secs(5))
            .expect("the panic key closed the shell");
    }

    /// The drain is the link's answer, and the reset does not change it.
    ///
    /// Both panic halves read it: the card before its reset and the tick after the key's, which
    /// is the same number because `Runtime::panic_state` stops the loops and the session, not
    /// the socket.
    #[test]
    fn both_panic_paths_read_the_same_drain() {
        let mut core = Core::headless();
        assert_eq!(core.panic_drain(), None, "no link, nothing to flush them");
        assert_eq!(core.panic(), None, "the card waits for nothing either");
        assert_eq!(core.panic_drain(), None, "the reset invented a link");

        core.runtime().controller().store().set_connected(true);
        assert_eq!(
            core.panic_drain(),
            Some(250),
            "the managed `TriggerPanicAsync` interval"
        );
        assert_eq!(core.panic(), Some(250), "the card's answer is the same one");
        assert_eq!(
            core.panic_drain(),
            Some(250),
            "and the link survives the reset, which is what the drain is waiting for"
        );
    }
}
