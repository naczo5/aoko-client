use super::DIAGNOSTICS_TICKS_PER_SECOND;
use super::READ_TICK;
use aoko_platform::TcpBridgeTransport;
use aoko_protocol::codec::Decoder;
use aoko_protocol::codec::TransportClient;
use aoko_protocol::diagnostics::ManagedTransportDiagnostics;
use aoko_protocol::transport::LineBuf;
use aoko_protocol::transport::RecvOutcome;
use aoko_protocol::transport::Transport;
use aoko_protocol::transport::TransportError;
use std::net::Shutdown;
use std::net::TcpStream;
use std::sync::atomic::AtomicBool;
use std::sync::atomic::AtomicU64;
use std::sync::atomic::Ordering;
use std::sync::Arc;
use std::sync::Mutex;
use std::sync::MutexGuard;
use std::thread;
use std::time::Duration;
use std::time::Instant;

/// How many dials one reader makes before it reports the failure.
///
/// `GameStateClient.ConnectAsync(maxAttempts: 30)` on the injection path
/// (`GameStateClient.cs:379-385`). Thirty attempts half a second apart is a fifteen second
/// window, which is the time the bridge needs between `LoadLibrary` returning and its listener
/// accepting: the DLL starts a thread that does its JNI setup before `bind`, and the injector's
/// `WaitForSingleObject` only waits for the module's entry point.
pub(super) const DIAL_ATTEMPTS: u32 = 30;

/// Delay between dial attempts: the managed `await Task.Delay(500, token)`
/// (`GameStateClient.cs:486`).
pub(super) const DIAL_RETRY: Duration = Duration::from_millis(500);

/// How long the reader waits between one re-dial round and the next.
///
/// `ScheduleAutoReconnectAsync`'s `await Task.Delay(1000)` inside its loop
/// (`GameStateClient.cs:626-660`) after the first 500 ms pause. A round is one attempt, so the game
/// gets a dial a second for as long as the reader lives, and the reader is stopped by [`Ingest`]'s
/// drop rather than by a count.
pub(super) const RECONNECT_DELAY: Duration = Duration::from_millis(1_000);

/// The socket a reader is blocked on, so the handle that owns the reader can cut it.
///
/// A stop flag ends a reader that is between reads, and nothing else: `recv_line` waits in the
/// kernel and never looks at the flag. Shutting the connection down does wake it - the blocked
/// read returns end of stream - which is what stops a replaced reader from keeping a socket
/// attached and publishing into the store its replacement owns. The duplicate is the same socket
/// (`TcpStream::try_clone`), so the shutdown reaches the read this thread is holding.
#[derive(Clone, Default)]
pub(super) struct LinkGuard(Arc<Mutex<Option<TcpStream>>>);

impl LinkGuard {
    /// Hands the dialled socket to the guard, which owns it until [`Self::cut`].
    pub(crate) fn arm(&self, socket: TcpStream) {
        *self.slot() = Some(socket);
    }

    /// Shuts the connection down, waking a reader blocked in `recv_line` with end of stream.
    ///
    /// An already-closed socket answers with an error and is dropped: the wake-up is the whole
    /// purpose, and a reader that finished first has nothing left to interrupt.
    pub(crate) fn cut(&self) {
        if let Some(socket) = self.slot().take() {
            let _ = socket.shutdown(Shutdown::Both);
        }
    }

    /// The slot, with a poisoned lock recovered rather than skipped: it guards one handle, not an
    /// invariant another thread's panic could have broken, and skipping it would leak exactly the
    /// connection this type exists to close.
    fn slot(&self) -> MutexGuard<'_, Option<TcpStream>> {
        self.0
            .lock()
            .unwrap_or_else(|poisoned| poisoned.into_inner())
    }
}

/// Dials the loopback bridge, and hands back a duplicate of the socket beside the transport.
///
/// The duplicate is how the reader gets the two things `Transport` cannot express: `READ_TICK` as
/// the socket's read timeout, so a read that blocks returns the thread instead of holding it until
/// the bridge next speaks, and a shutdown in [`Ingest`]'s drop, which wakes a read that is already
/// blocked. Socket options and the shutdown state belong to the socket, so setting either through
/// the duplicate is setting it for the reader.
///
/// The timeout is set after `from_stream`, which sets the read timeout to `None`, and on the
/// duplicate rather than on the stream the transport took: the option lands last, so the reader
/// runs on `READ_TICK` and not on the transport's default.
/// The dial, at an explicit endpoint.
///
/// The shipped path passes [`aoko_platform::BRIDGE_ADDRESS`]; `crates/aoko-core/tests/runtime_e2e.rs` binds a
/// listener on an ephemeral port and points the reader at it, which is the only way to exercise
/// the socket path without claiming the one port a developer's own game may hold.
pub(super) fn dial_at(
    address: std::net::SocketAddr,
) -> Result<(TcpBridgeTransport, TcpStream), TransportError> {
    let stream = TcpStream::connect(address)?;
    let socket = stream.try_clone()?;
    let transport = TcpBridgeTransport::from_stream(stream)?;
    socket.set_read_timeout(Some(READ_TICK))?;
    Ok((transport, socket))
}

/// Whether a read error is the socket's read timeout rather than a broken link.
///
/// `dial_loopback` puts `READ_TICK` on every socket this module dials, so a quiet bridge surfaces
/// as a timeout instead of as a block: Unix reports `WouldBlock`, Windows reports `TimedOut`, and
/// neither is a disconnect. `TcpBridgeTransport` keeps the bytes of a half-read frame across the
/// error, so the next read resumes the line rather than losing it.
pub(super) fn is_read_timeout(error: &TransportError) -> bool {
    matches!(
        error,
        TransportError::Io(io)
            if matches!(
                io.kind(),
                std::io::ErrorKind::WouldBlock | std::io::ErrorKind::TimedOut
            )
    )
}

/// Sleeps up to `delay`, in `READ_TICK` steps, and returns early once `stop` is raised.
pub(super) fn sleep_unless_stopped(stop: &AtomicBool, delay: Duration) {
    let deadline = Instant::now() + delay;
    loop {
        if stop.load(Ordering::SeqCst) {
            return;
        }
        let now = Instant::now();
        if now >= deadline {
            return;
        }
        thread::sleep((deadline - now).min(READ_TICK));
    }
}

/// Dials until `dial` answers, the window closes, or `stop` is raised.
///
/// `GameStateClient.ConnectAsync`'s retry loop (`GameStateClient.cs:464-489`) with the same
/// numbers: [`DIAL_ATTEMPTS`] tries, [`DIAL_RETRY`] apart. It is a free function over a closure
/// rather than a loop inside [`Ingest::spawn`] so the retry policy is exercised without a socket
/// and without waiting: the tests drive it with a zero delay and a dial that refuses twice.
///
/// `None` means the link never came up inside the window, or `stop` was raised while waiting. The
/// caller distinguishes the two by reading `stop`, because only one of them is a failure worth
/// publishing: a reader whose handle was dropped is being *replaced*, and the reader that replaced
/// it owns the next answer to "why is the link down".
pub(super) fn dial_with_retries<T>(
    mut dial: impl FnMut() -> Result<T, TransportError>,
    stop: &AtomicBool,
    attempts: u32,
    retry: Duration,
) -> Option<T> {
    for attempt in 1..=attempts {
        if stop.load(Ordering::SeqCst) {
            return None;
        }
        match dial() {
            Ok(connected) => return Some(connected),
            Err(error) => {
                // Debug, not warn: a refused dial while the bridge is still starting is the
                // expected case, and the outcome is logged by the caller. A warning per attempt
                // would put thirty lines in the shipped log for one slow bridge.
                tracing::debug!(%error, attempt = attempt, "bridge dial failed");
                if attempt < attempts {
                    // A nap a dropped handle can cut short: the window is fifteen seconds long and
                    // a replaced reader has no business finishing one of them.
                    sleep_unless_stopped(stop, retry);
                }
            }
        }
    }
    None
}

/// A transport that counts the bytes it reads, for the transport diagnostics.
///
/// `TransportClient::pump` decodes one line and hands back a frame; it does not report how many
/// characters that line held, and that count is the one number
/// `ManagedTransportDiagnostics::record_inbound` records. The client keeps its line buffer private,
/// so the count has to be taken one layer down, here, where every frame already passes through.
///
/// The counter is shared (`Arc<AtomicU64>`) rather than a field because the client owns the
/// transport: the reader keeps the other handle and swaps the counter to zero after each read. One
/// thread touches both, so the atomic is about ownership, not contention.
///
/// **Bytes, not characters.** The managed host counted `line.Length`, UTF-16 units. A frame is
/// ASCII-dominant JSON, so the two agree except for a payload carrying a non-ASCII name; the
/// `chars=` column of the summary is therefore bytes on this side. Counting characters would mean
/// copying and decoding every frame a second time to make a diagnostic one percent more precise.
pub(super) struct Counted<T> {
    pub(super) inner: T,
    pub(super) bytes_read: Arc<AtomicU64>,
}

impl<T: Transport> Transport for Counted<T> {
    fn recv_line(&mut self, out: &mut LineBuf) -> Result<RecvOutcome, TransportError> {
        // `recv_line` appends to `out`, so the frame's length is the growth.
        let before = out.len();
        let outcome = self.inner.recv_line(out)?;
        let read = out.len().saturating_sub(before);
        self.bytes_read
            .fetch_add(u64::try_from(read).unwrap_or(u64::MAX), Ordering::Relaxed);
        Ok(outcome)
    }

    fn send_line(&mut self, line: &[u8]) -> Result<(), TransportError> {
        self.inner.send_line(line)
    }
}

/// The byte counter a [`Counted`] transport fills, from the reader's side.
#[derive(Clone, Default)]
pub(super) struct ByteCount(pub(super) Arc<AtomicU64>);

impl ByteCount {
    /// Takes the bytes read since the last call, leaving the counter at zero.
    ///
    /// A swap rather than a load-and-subtract: the reader is the only consumer, so this cannot
    /// lose a count even if the transport gained another byte in between.
    pub(crate) fn take(&self) -> u64 {
        self.0.swap(0, Ordering::Relaxed)
    }
}

/// A decoder over one transport, its byte counter, and diagnostics taken from the environment.
///
/// `TransportClient` clears its line buffer before every read (`codec.rs:250-256`), which
/// is the half of the `Transport` contract `4f50b00` restored; the reader is that client
/// and nothing of our own.
///
/// `version` is the client the host injected into, and it seeds the decoder's capability
/// fallback. It has to be passed in here because the *fallback* is what every gate reads
/// between the dial answering and the bridge's `capabilities` frame arriving, and the
/// hardcoded `Decoder::new()` default names `1.8.9`: on a 26.x client that made the app answer
/// "unsupported" for exactly the modules the legacy table lacks (`triggerbot`, `autototem`)
/// for as long as the handshake took, and the window's `bootstrap` snapshot — which the UI
/// only refetches on a user action — cached that answer. `None` (nothing resolved yet) is
/// *unknown*, not legacy; `BridgeCapabilities::for_version_fallback` treats it as such.
pub(super) fn client<T: Transport>(
    transport: T,
    version: Option<&str>,
) -> (TransportClient<Counted<T>>, ByteCount) {
    let count = ByteCount::default();
    let counted = Counted {
        inner: transport,
        bytes_read: Arc::clone(&count.0),
    };
    let client = TransportClient::new(
        counted,
        Decoder::with_injected_version(version.unwrap_or_default()),
        ManagedTransportDiagnostics::from_environment(DIAGNOSTICS_TICKS_PER_SECOND, 0),
    );
    (client, count)
}

/// Flushes the transport window when it is due, as `LogTransportDiagnosticsIfReady` did
/// (`GameStateClient.cs:1612-1619`).
///
/// A no-op unless `AOKO_PERF_DIAGNOSTICS` is set: a disabled instance records nothing and
/// `try_take_snapshot` returns `None`, so a shipped session pays one atomic load per frame. `info!`
/// rather than `debug!` because the environment variable is itself the opt-in - a user who set it
/// wants the line with the default filter.
pub(super) fn log_transport_diagnostics<T: Transport>(client: &TransportClient<T>, epoch: Instant) {
    let now = i64::try_from(epoch.elapsed().as_millis()).unwrap_or(i64::MAX);
    if let Some(window) = client.diagnostics().try_take_snapshot(now) {
        tracing::info!("{}", window.to_log_message(DIAGNOSTICS_TICKS_PER_SECOND));
    }
}
