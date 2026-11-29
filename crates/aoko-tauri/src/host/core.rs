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
    /// The coalesced auto-save writer, `None` when there is no store.
    saver: Option<AutoSaver>,
    /// Monotonic counter for [`crate::ipc::StateEventDto::seq`].
    seq: u64,
    /// The capture the hook has recorded and the UI has not been told about yet.
    pending_capture: Option<KeyCapture>,
    /// The recorded press, delivered exactly once.
    captured: Option<(KeyCapture, i32)>,
    /// The window hooks, `None` for a headless core.
    shell: Option<ShellHooks>,
}

impl Core {
    /// Wraps a runtime and a store.
    #[must_use]
    pub fn new(runtime: Runtime, configs: Configs, shell: Option<ShellHooks>) -> Self {
        let saver = configs.open_saver();
        Self {
            runtime,
            configs,
            saver,
            seq: 0,
            pending_capture: None,
            captured: None,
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
        )
    }

    /// A host over an explicit store, for a test that wants real files in a temp directory.
    #[must_use]
    pub fn with_configs(runtime: Runtime, configs: Configs) -> Self {
        Self::new(runtime, configs, None)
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

    /// Takes the recorded capture, leaving nothing behind.
    ///
    /// A capture recorded while the window cannot receive a state event parks here: draining
    /// it into an event would hand it to an emitter that suppresses the event and loses the
    /// press. It rides the first event the gate opens for instead.
    pub(super) fn take_captured(&mut self) -> Option<(KeyCapture, i32)> {
        if self.captured.is_some() && !self.window_can_receive_state() {
            return None;
        }
        let taken = self.captured.take();
        if taken.is_some() {
            self.pending_capture = None;
        }
        taken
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
