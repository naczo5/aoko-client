//! The host: one mutex-guarded [`Core`] plus the thread that keeps it live.
//!
//! Two cadences, one thread. The tick runs every [`crate::ipc::TICK_PERIOD_MS`] because the
//! input hook's queue is drained here and a keypress must not wait for a repaint; the state
//! event leaves every [`crate::ipc::STATE_EVENT_PERIOD_MS`] and the sink decides whether the
//! window is in a state to receive it. Nothing else in this process reads the runtime, so the
//! mutex is never contended for longer than one tick.

pub mod auto_save;
pub mod config_ops;
pub mod core;
pub mod ops;
pub mod presence;
pub mod profiles;
pub mod snapshot;
pub mod targets;

use std::sync::atomic::{AtomicBool, Ordering};
use std::sync::{Arc, Mutex, MutexGuard};
use std::time::{Duration, Instant};

use crate::host::core::Core;
use crate::ipc::errors::CommandError;
use crate::ipc::{StateEventDto, STATE_EVENT_PERIOD_MS, TICK_PERIOD_MS};

/// Delivers one state event to the window. Suppression lives in the implementation.
///
/// The answer is whether the event actually reached the window. It is not cosmetic: the event
/// may carry a captured keybind, and a suppressed or refused emit has to hand that press back
/// to the core (`Core::confirm_state_delivery`) instead of losing it with the repaint.
pub type StateSink = Arc<dyn Fn(StateEventDto) -> bool + Send + Sync + 'static>;

/// The managed host state.
pub struct Host {
    core: Arc<Mutex<Core>>,
    stop: Arc<AtomicBool>,
}

impl Host {
    /// Wraps a core and starts the tick thread.
    pub fn start(core: Core, sink: StateSink) -> Self {
        let core = Arc::new(Mutex::new(core));
        let stop = Arc::new(AtomicBool::new(false));
        let ticker = Arc::clone(&core);
        let ticker_stop = Arc::clone(&stop);

        let spawned = std::thread::Builder::new()
            .name("aoko-runtime-tick".to_owned())
            .spawn(move || {
                let mut last_emit = Instant::now() - Duration::from_millis(STATE_EVENT_PERIOD_MS);
                while !ticker_stop.load(Ordering::Acquire) {
                    let now = Instant::now();
                    let event = {
                        let mut core = lock(&ticker);
                        core.tick(now);
                        if now.saturating_duration_since(last_emit)
                            >= Duration::from_millis(STATE_EVENT_PERIOD_MS)
                        {
                            last_emit = now;
                            Some(core.state(now))
                        } else {
                            None
                        }
                    };
                    // Emitted outside the lock: a slow receiver must not hold the tick up.
                    if let Some(event) = event {
                        let delivered = sink(event);
                        // ...then settled under it, because the event may have carried a captured
                        // key: an emit the window suppressed or refused has to give that press
                        // back, or the keybind the user just pressed is gone for good.
                        let mut core = lock(&ticker);
                        core.confirm_state_delivery(delivered);
                    }
                    std::thread::sleep(Duration::from_millis(TICK_PERIOD_MS));
                }
            });
        if let Err(error) = spawned {
            tracing::error!(%error, "the runtime tick thread could not be started");
        }

        Self { core, stop }
    }

    /// Runs one command against the core.
    ///
    /// # Errors
    /// Whatever the command refuses with. The mutex is recovered rather than propagated: a
    /// poisoned lock means a previous command panicked, and refusing every later command would
    /// leave a window that cannot be closed.
    pub fn update<T>(
        &self,
        command: impl FnOnce(&mut Core) -> Result<T, CommandError>,
    ) -> Result<T, CommandError> {
        let mut core = lock(&self.core);
        command(&mut core)
    }

    /// Runs one question against the core.
    pub fn read<T>(&self, question: impl FnOnce(&mut Core) -> T) -> T {
        let mut core = lock(&self.core);
        question(&mut core)
    }

    /// Stops the tick thread at its next wakeup.
    pub fn stop(&self) {
        self.stop.store(true, Ordering::Release);
    }

    /// Starts the Discord presence publisher on its own thread.
    ///
    /// Explicit rather than part of [`Host::start`]: the tests build hosts by the dozen, none of
    /// them has a Discord to talk to, and a publisher that probed a pipe in every one of them
    /// would be noise. The window always starts it — the profile decides whether it connects.
    pub fn start_presence(&self) {
        presence::spawn(Arc::clone(&self.core), Arc::clone(&self.stop));
    }

    /// Writes the live profile to the auto-save slot, reporting a failure instead of raising it.
    ///
    /// Every close path calls this before the window goes: the profile edits a session makes
    /// are *queued* for the auto-save writer, and a process that exits before the writer runs
    /// loses them. A failing write must not stop the close, because a window that refuses to
    /// close is worse than an edit that did not land — but it is logged rather than swallowed.
    pub fn flush_live_profile(&self) {
        if let Err(error) = self.read(|core| core.flush_live_profile()) {
            tracing::warn!(%error, "the live profile was not flushed before the window closed");
        }
    }
}

impl Drop for Host {
    fn drop(&mut self) {
        self.stop();
    }
}

/// Locks the core, recovering a poisoned lock instead of panicking a second time.
fn lock(core: &Mutex<Core>) -> MutexGuard<'_, Core> {
    core.lock().unwrap_or_else(|poisoned| poisoned.into_inner())
}

#[cfg(test)]
mod tests {
    use super::*;
    use std::sync::mpsc;

    #[test]
    fn the_tick_thread_publishes_state_events_until_it_is_stopped() {
        let (sender, receiver) = mpsc::channel();
        let host = Host::start(
            Core::headless(),
            Arc::new(move |event: StateEventDto| {
                let _ = sender.send(event);
                true
            }),
        );

        // Signalled, not slept: the thread emits on its own cadence and the channel reports it.
        let first = receiver
            .recv_timeout(Duration::from_secs(5))
            .expect("the tick thread emits");
        let second = receiver
            .recv_timeout(Duration::from_secs(5))
            .expect("and keeps emitting");
        assert_eq!(second.seq, first.seq + 1, "one counter, increasing");

        host.stop();
        drop(host);
    }

    #[test]
    fn a_command_runs_under_the_lock_and_reports_what_it_changed() {
        let host = Host::start(Core::headless(), Arc::new(|_event: StateEventDto| true));
        let state = host
            .update(|core| core.set_module_enabled("autoclicker", true))
            .expect("the command runs");
        assert!(state.enabled);
        assert!(host.read(|core| core.runtime().module_enabled("autoclicker")));
        host.stop();
    }

    #[test]
    fn a_refused_command_leaves_the_core_usable() {
        let host = Host::start(Core::headless(), Arc::new(|_event| true));
        assert!(host
            .update(|core| core.set_module_enabled("nope", true))
            .is_err());
        assert!(host
            .update(|core| core.set_module_enabled("autoclicker", true))
            .is_ok());
        host.stop();
    }
}
