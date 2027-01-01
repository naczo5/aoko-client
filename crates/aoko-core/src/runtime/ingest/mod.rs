use self::channels::QueueChannel;
use self::dial::client;
use self::dial::LinkGuard;
use self::pump::pump;
use self::pump::serve;

use crate::app::AppController;
use crate::runtime::commands::CommandSender;
use aoko_protocol::capabilities::BridgeCapabilities;
use aoko_protocol::transport::Transport;
use std::sync::atomic::AtomicBool;
use std::sync::atomic::Ordering;
use std::sync::Arc;
use std::sync::Mutex;
use std::sync::MutexGuard;
use std::sync::RwLock;
use std::thread;
use std::thread::JoinHandle;
use std::time::Duration;

mod channels;
mod dial;
mod pump;
#[cfg(test)]
mod tests;

/// `1000.0 / ticks_per_second`, so a rate that does not match the clock it is handed scales every
/// `ms/s` column by the wrong factor; the value used to be `20`, which no clock in this crate
/// produces and which would have misreported `parse=` and `configSerializeCpu=` five-fold.
///
/// The counters are off unless `AOKO_PERF_DIAGNOSTICS` is set; the object is required by
/// `aoko_protocol::codec::TransportClient` whether or not it is enabled.
const DIAGNOSTICS_TICKS_PER_SECOND: u64 = 1_000;

/// How long a dialled socket may block a read before the reader gets its thread back.
///
/// A socket `TcpBridgeTransport` dials carries no read timeout, so `recv_line` blocks until the
/// bridge speaks or closes - a replaced reader with no timeout sits on a live connection forever.
/// A quarter of a second is short enough that a dropped reader notices the stop flag promptly and
/// long enough that a streaming bridge rarely waits at all, since a frame at tens of hertz arrives
/// well inside one tick.
const READ_TICK: Duration = Duration::from_millis(250);

/// What the bridge link currently reports.
///
/// Read from the controller's store, so it is the same truth every consumer sees: no
/// second copy of "are we connected" exists in this crate.
#[derive(Debug, Clone, Copy, PartialEq, Eq)]
pub struct IngestStatus {
    /// Whether the reader has a live connection.
    pub connected: bool,
    /// How long ago the newest state arrived, `None` before the first frame.
    pub state_age: Option<Duration>,
    /// Whether that age is inside `crate::chest_stealer::FRESH_STATE_MS`.
    pub fresh: bool,
}

/// Why the link is not up, in the three shapes the loader panel names.
///
/// `IngestStatus::connected` says *whether* the link is up; this says why it is not, which is what
/// a user can act on. The managed host carried the same facts in one `StatusMessage` channel —
/// `"ERROR: Could not connect to agent on port " + _port` (`GameStateClient.cs:493`) when the dial
/// failed, `"Disconnected from agent."` (`:615`) when a live link went down, and
/// `"Reconnecting to agent..."` (`:637`) while it re-dialled — and this is the split that lets the
/// panel paint them as states instead of as one mutating string.
#[derive(Debug, Clone, Copy, PartialEq, Eq)]
pub enum LinkFailure {
    /// The dial never reached the bridge, so nothing was ever injected into.
    ///
    /// The port is carried rather than looked up by the painter: it is the endpoint the dial
    /// used, and the sentence that names it is a template.
    ConnectFailed {
        /// The bridge endpoint the reader dialled, [`aoko_protocol::BRIDGE_PORT`].
        port: u16,
    },
    /// The link was up and went down, which is the transition `connected` alone cannot express.
    ///
    /// It is published by the read loop's exit, so it stands for as long as the drop is the newest
    /// thing that happened: the session did go away, and a round that has not found the bridge again
    /// has nothing newer to say than that.
    Disconnected,
    /// The link went down and the reader is dialling it again, one attempt at a time.
    ///
    /// A live link that dropped is not the end of the session: `serve` re-dials it every
    /// `RECONNECT_DELAY` until the bridge answers or the handle is dropped, which is
    /// `ScheduleAutoReconnectAsync` (`GameStateClient.cs:626-660`). This is the reason that covers
    /// those rounds — `pump`'s exit publishes [`LinkFailure::Disconnected`] first, and the redial
    /// replaces it here, so a panel can name the wait instead of repeating the drop for as long as
    /// the bridge stays away.
    Reconnecting,
}

/// Where the reader publishes why the link went down, one attempt at a time.
///
/// The reader is the only writer, because it is the thread that dials and the thread the link
/// closes on. The runtime holds the handle, clears it when a new attempt starts, and reads it to
/// answer [`crate::runtime::Runtime::link_failure`] — so the panel's reason is the reader's report
/// rather than a second guess about the same socket.
///
/// `Mutex` rather than `RwLock`: one writer, one reader, and the value is a `Copy` enum, so the
/// lock is held for a load and a store and never across a paint.
#[derive(Debug, Clone, Default)]
pub struct LinkReport(Arc<Mutex<Option<LinkFailure>>>);

impl LinkReport {
    /// An empty report: no attempt has answered yet.
    #[must_use]
    pub fn new() -> Self {
        Self::default()
    }

    /// Records why the link is down. Called by the reader thread only.
    pub fn publish(&self, failure: LinkFailure) {
        *self.cell() = Some(failure);
    }

    /// Forgets the last answer, which is what a new dial does before it starts.
    pub fn clear(&self) {
        *self.cell() = None;
    }

    /// The last answer, `None` while an attempt is still unanswered.
    #[must_use]
    pub fn read(&self) -> Option<LinkFailure> {
        *self.cell()
    }

    /// The cell, with a poisoned lock recovered rather than skipped: it guards one `Copy` value,
    /// not an invariant another thread's panic could have broken, and skipping it would leave the
    /// panel answering "still dialling" for the rest of the session.
    fn cell(&self) -> MutexGuard<'_, Option<LinkFailure>> {
        self.0
            .lock()
            .unwrap_or_else(|poisoned| poisoned.into_inner())
    }
}

/// A bridge reader running on its own thread.
pub struct Ingest {
    /// `None` only when the thread could not be started; the reason is logged.
    worker: Option<JoinHandle<()>>,
    /// Raised when this handle is dropped. Shared with the worker, which reads it before every
    /// attempt, before every read and on the way out of the loop, so a replaced reader stops
    /// instead of racing the reader that took the store over.
    stop: Arc<AtomicBool>,
    /// The socket that reader is on, so dropping this handle can cut it. Empty until the dial
    /// answers, and empty for a transport that was attached rather than dialled.
    link: LinkGuard,
}

impl Ingest {
    /// Dials the constant bridge endpoint on a worker thread and publishes what it reads.
    ///
    /// The dial happens inside the thread: a resolved-but-silent address can block for the
    /// OS SYN timeout, and the startup path must not wait for it. It is also *retried* inside the
    /// thread, up to `DIAL_ATTEMPTS` times `DIAL_RETRY` apart, because the press that injected
    /// the bridge races the bridge's own listener: see the module header and `dial_with_retries`.
    ///
    /// The worker outlives the first link. When the link drops it re-dials, one attempt
    /// `RECONNECT_DELAY` apart, for as long as this handle is alive - a game that restarts comes
    /// back on the same reader rather than waiting for a second press. See `serve`.
    ///
    /// A test build returns a reader with no worker instead of dialling. That is the rule this
    /// module's header states — no test opens a socket, because a bridge genuinely listening on the
    /// machine running the suite would flip the controller's `connected` under an assertion — and
    /// it lives here rather than behind a `cfg` on the caller so the shipped path is one function
    /// rather than two. The press that reaches it still proves itself by the counter in
    /// `Shell::dial`; a test that needs a live link uses [`Ingest::attach`] over a memory duplex.
    #[must_use]
    pub fn spawn(
        controller: Arc<AppController>,
        advertised: Arc<RwLock<BridgeCapabilities>>,
        report: LinkReport,
        commands: CommandSender,
    ) -> Self {
        Self::spawn_at(
            aoko_platform::BRIDGE_ADDRESS,
            controller,
            advertised,
            report,
            commands,
        )
    }

    /// The same reader, dialling an explicit endpoint.
    ///
    /// The e2e suite binds its fake bridge on an ephemeral port, so this is the seam that lets
    /// the socket path run without the fixed port. Production calls [`Ingest::spawn`].
    #[must_use]
    pub fn spawn_at(
        address: std::net::SocketAddr,
        controller: Arc<AppController>,
        advertised: Arc<RwLock<BridgeCapabilities>>,
        report: LinkReport,
        commands: CommandSender,
    ) -> Self {
        let stop = Arc::new(AtomicBool::new(false));
        let link = LinkGuard::default();
        if cfg!(test) {
            return Self {
                worker: None,
                stop,
                link,
            };
        }

        let reading = {
            let stop = Arc::clone(&stop);
            let link = link.clone();
            move || {
                serve(
                    address,
                    &controller,
                    &advertised,
                    &report,
                    stop.as_ref(),
                    &link,
                    &commands,
                )
            }
        };

        Self::start("aoko-bridge-dial", stop, link, reading)
    }

    /// Attaches an already-connected transport and starts the reader.
    ///
    /// This is the seam a test uses: `aoko_protocol::transport::memory::duplex` gives a
    /// connected pair without a socket, so the decode-and-publish path is exercised for
    /// real and nothing touches the network.
    #[must_use]
    pub fn attach<T: Transport + 'static>(
        transport: T,
        controller: Arc<AppController>,
        advertised: Arc<RwLock<BridgeCapabilities>>,
        report: LinkReport,
        commands: CommandSender,
    ) -> Self {
        let stop = Arc::new(AtomicBool::new(false));
        let (channel, queued) = QueueChannel::pair();
        // The token, not a bare detach: this reader can be replaced while it is still exiting, and
        // the reader that replaced it installs its own writer. See `CommandSender::detach`.
        let token = commands.attach(Arc::new(channel));
        let reading = {
            let stop = Arc::clone(&stop);
            move || {
                let version = controller.store().version();
                let (reader, counts) = client(transport, version.as_deref());
                pump(
                    reader,
                    counts,
                    &controller,
                    &advertised,
                    &report,
                    stop.as_ref(),
                    &queued,
                );
                commands.detach(token);
            }
        };
        Self::start("aoko-bridge-read", stop, LinkGuard::default(), reading)
    }

    /// Waits for the reader to finish.
    ///
    /// Only a transport that ends on its own can finish, which is [`Ingest::attach`]'s memory
    /// duplex: a socket reader re-dials instead of returning when its link drops (`serve`), so this
    /// would wait for as long as the handle exists. Tests call it to prove the disconnect path;
    /// dropping the handle is how a dialled reader is stopped.
    pub fn join(mut self) {
        if let Some(worker) = self.worker.take() {
            if worker.join().is_err() {
                tracing::warn!("the bridge reader thread panicked");
            }
        }
    }

    /// Starts the worker, logging rather than panicking when the OS refuses a thread.
    fn start<F>(name: &str, stop: Arc<AtomicBool>, link: LinkGuard, body: F) -> Self
    where
        F: FnOnce() + Send + 'static,
    {
        match thread::Builder::new().name(name.to_owned()).spawn(body) {
            Ok(worker) => Self {
                worker: Some(worker),
                stop,
                link,
            },
            Err(error) => {
                tracing::warn!("cannot start the bridge reader thread: {error}");
                Self {
                    worker: None,
                    stop,
                    link,
                }
            }
        }
    }
}

impl Drop for Ingest {
    fn drop(&mut self) {
        // Two halves, because neither is enough on its own. The flag ends a reader that is between
        // dial attempts or between reads, so replacing the reader does not leave two of them
        // dialling the same port; cutting the socket is what ends one that is *inside* `recv_line`,
        // which no flag reaches. Together they are what stops a re-dial from leaving the old reader
        // attached to a live link and publishing into the store its replacement owns.
        self.stop.store(true, Ordering::SeqCst);
        self.link.cut();
    }
}
