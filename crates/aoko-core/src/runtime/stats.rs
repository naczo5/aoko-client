use crate::loops::ClickSink;
use crate::runtime::Runtime;
use aoko_protocol::stats::StatsTracker;
use std::sync::Arc;
use std::sync::Mutex;
use std::sync::MutexGuard;
use std::sync::PoisonError;

/// The click feed the loop supervisor writes and the Stats tab reads.
///
/// `crate::loops::ClickSink::record_click` is the production seam, and the two click engines
/// already call it once per accepted click — the other five bodies are handed the same sink by
/// the bundle but never record. That is also where the managed host records a click —
/// `Clicker.cs:3270`, `StatsTracker.Instance.RecordClick(cps, leftButton)`, one line before
/// `PerformClick`.
///
/// **Why not the ingest path:** nothing on the wire carries a click count or a CPS value.
/// `aoko_protocol::codec::Inbound` has `State`, `Capabilities`, `CommandResult` and `Ignored`,
/// and `GameState` has no click field, so there is no decoded message a tracker could be fed
/// from. The `ClickSink` is not a second feed path — it is the managed one.
pub(crate) struct StatsFeed {
    tracker: Mutex<StatsTracker>,
}

impl StatsFeed {
    pub(crate) fn new() -> Self {
        Self {
            tracker: Mutex::new(StatsTracker::new()),
        }
    }

    /// The tracker, ignoring poisoning.
    ///
    /// A loop body that panicked while holding the lock must not take the Stats tab down with
    /// it: the numbers are statistics, not state anything else is derived from.
    pub(crate) fn tracker(&self) -> MutexGuard<'_, StatsTracker> {
        self.tracker.lock().unwrap_or_else(PoisonError::into_inner)
    }
}

impl ClickSink for StatsFeed {
    fn record_click(&self, cps: f32, left_button: bool) {
        self.tracker().record_click(cps, left_button);
    }
}

impl Runtime {
    /// The Stats tab's tracker, borrowed.
    ///
    /// A guard rather than a copy: `StatsTracker` is not `Clone`, the view reads a dozen numbers
    /// from it, and a copy is exactly the stale second source this slice removes.
    ///
    /// **A guard for one read, not for a paint.** Everything that writes the tracker takes the same
    /// lock (`ClickSink::record_click` from a loop thread, [`Runtime::reset_stats`]), and
    /// `MutexGuard` is neither `Send` nor reentrant: a caller that keeps the guard alive across a
    /// callback which resets the stats — `views::stats_view::render`'s reset button — deadlocks the
    /// window against itself. Read out what is needed, or let the guard drop at the end of the
    /// statement.
    ///
    /// No `#[must_use]`: `MutexGuard` already carries one, and saying it twice is a clippy error
    /// rather than a stronger promise.
    pub fn stats(&self) -> MutexGuard<'_, StatsTracker> {
        self.stats.tracker()
    }

    /// The sink the loop bodies record into.
    ///
    /// The same object the supervisor was handed, so a test can feed a click through the
    /// production path without starting a thread.
    #[must_use]
    pub fn click_sink(&self) -> Arc<dyn ClickSink> {
        // `Arc::clone` does not unsize; the annotation on the binding is what coerces
        // `Arc<StatsFeed>` into `Arc<dyn ClickSink>`, so the clone has to land in one first.
        let sink: Arc<dyn ClickSink> = self.stats.clone();
        sink
    }

    /// `StatsTracker.Reset` (`MainWindow.xaml.cs:1978`), through the one owner of the tracker.
    ///
    /// Returns whether there was anything to clear, so a caller can repaint only on a real
    /// change.
    pub fn reset_stats(&self) -> bool {
        let mut tracker = self.stats.tracker();
        let had_samples = tracker.total_clicks() > 0;
        tracker.reset();
        had_samples
    }
}
