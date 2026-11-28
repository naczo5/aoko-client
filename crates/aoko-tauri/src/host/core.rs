//! The host's one piece of state: the runtime, the config store, and the tick.
//!
//! Everything an IPC command does is a method here, and every method runs under the host's
//! mutex so a command and the 60 Hz tick can never interleave. The tick is what makes the
//! runtime *live*: it drains the input hook, runs the GTB solver and samples playtime. Nothing
//! in `aoko-core` polls on its own, which is what lets the same runtime be driven by this
//! thread, by the GPUI shell's frame, or by a test's step clock.

use std::time::Instant;

use aoko_core::runtime::{KeyCapture, Runtime};

use crate::host::profiles::{AutoSaver, Configs};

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
}

impl Core {
    /// Wraps a runtime and a store.
    #[must_use]
    pub fn new(runtime: Runtime, configs: Configs) -> Self {
        let saver = configs.open_saver();
        Self {
            runtime,
            configs,
            saver,
            seq: 0,
            pending_capture: None,
            captured: None,
        }
    }

    /// A host with no store and a runtime that owns no platform surface.
    ///
    /// This is the seam the IPC contract test and the unit tests use: the same command bodies,
    /// no window, no hook, no file. `Runtime::headless` takes the default capability report, so
    /// nothing here probes the machine a test runs on.
    #[must_use]
    pub fn headless() -> Self {
        Self::new(Runtime::headless(), Configs::unavailable("headless host"))
    }

    /// A host over an explicit store, for a test that wants real files in a temp directory.
    #[must_use]
    pub fn with_configs(runtime: Runtime, configs: Configs) -> Self {
        Self::new(runtime, configs)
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

    /// One tick: drain the hook, run the solver, sample playtime, collect a captured key.
    ///
    /// The order matters. The hook is drained first so a keypress binds or toggles before the
    /// solver looks at the state it produced, and the capture is read after the drain because
    /// the drain is what records it.
    pub fn tick(&mut self, now: Instant) -> TickReport {
        let flipped = self.runtime.poll_module_keys();
        self.runtime.poll_gtb(now);
        let playtime_seconds = self.runtime.sample_playtime();
        if let Some((target, code)) = self.runtime.take_captured_key() {
            tracing::debug!(target = %target.target(), code, "a bind was captured");
            self.pending_capture = Some(target.clone());
            self.captured = Some((target, code));
        }
        TickReport {
            flipped,
            playtime_seconds,
        }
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
    pub(super) fn take_captured(&mut self) -> Option<(KeyCapture, i32)> {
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
    use std::time::Duration;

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
}
