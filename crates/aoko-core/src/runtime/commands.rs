//! The runtime's write path into the bridge link.
//!
//! The reader thread owns the transport — `Transport` gives one `&mut self` for both
//! directions, and a socket read blocks — so an outbound frame cannot be written by the caller
//! that produced it. This module is the seam that keeps one writer: [`CommandSender`] is a
//! handle the runtime holds, and [`CommandChannel`] is whatever the reader installs when a link
//! comes up.
//!
//! Two channels exist:
//!
//! * `SocketChannel` — a `try_clone` of the dialled socket, so a
//!   `moduleAction` frame reaches the bridge the instant the key is pressed rather than on the
//!   reader's next tick. `TcpBridgeTransport::try_clone_writer` is the platform half.
//! * `QueueChannel` — a queue the reader drains before each read,
//!   which is what a transport that cannot be cloned (every in-memory test transport) gets.
//!   Its latency is bounded by the reader's read timeout, which is why the shipped TCP path
//!   does not use it.
//!
//! A command with no link is dropped, not queued: the managed host's `SendMessageAsync` threw
//! when the client was not connected, and replaying a rod press into a connection that comes up
//! ten seconds later would act on a game state nobody asked about.

use std::collections::HashMap;
use std::sync::atomic::AtomicU64;
use std::sync::atomic::Ordering;
use std::sync::mpsc::{self, Receiver, RecvTimeoutError, Sender};
use std::sync::{Arc, Mutex, MutexGuard};
use std::time::Duration;

use aoko_protocol::command_result::{failure_message, BridgeCommandResult};
use aoko_protocol::transport::TransportError;

/// How long a correlated request waits for its `commandResult`.
///
/// The managed host's `SendMessageAsync` had no ceiling of its own: it awaited a
/// `TaskCompletionSource` the read loop completed, so a bridge that swallowed a request left the
/// button spinning for ever. Five seconds is far longer than a join's answer takes on loopback —
/// the helper replies as soon as it has asked Minecraft to connect — and short enough that a
/// command nobody will ever answer reports so instead of hanging. The sentence it reports is
/// [`aoko_protocol::command_result`]'s own `timeout` mapping, not one written here.
pub const COMMAND_REPLY_TIMEOUT: Duration = Duration::from_secs(5);

/// Why a correlated request got no reply.
#[derive(Debug, Clone, Copy, PartialEq, Eq)]
pub enum CommandReplyError {
    /// The link went down before the bridge answered.
    Disconnected,
    /// The bridge did not answer inside the timeout.
    Timeout,
}

impl CommandReplyError {
    /// The user-facing sentence, from the protocol's own error vocabulary.
    #[must_use]
    pub fn message(self) -> String {
        let code = match self {
            Self::Disconnected => aoko_protocol::command_result::error::CONNECTION_LOST,
            Self::Timeout => aoko_protocol::command_result::error::TIMEOUT,
        };
        failure_message(code)
    }
}

/// The requests waiting for a correlated `commandResult`, keyed by their request id.
///
/// `BridgeCommandProtocol` answers exactly one `commandResult` per `requestId`, and that reply is
/// the only place a refusal is visible: `in_world`, `no_session` and `helper_not_ready` all leave
/// the write itself succeeding, so a command that reported only "the line went out" said
/// `Join sent.` for a join the bridge had just refused.
///
/// Cheap to clone — one `Arc` over one mutex, held only for an insert or a remove — because both
/// threads hold it: the caller registers and waits, and the bridge reader
/// (`crate::runtime::ingest`'s pump) resolves. A poisoned lock is recovered: the worst outcome of
/// a panicked waiter is one request that has to time out, where answering "nobody is waiting"
/// would leave that command unanswered for the rest of the session.
#[derive(Debug, Clone, Default)]
pub struct PendingCommands {
    waiters: Arc<Mutex<HashMap<i32, Sender<BridgeCommandResult>>>>,
}

impl PendingCommands {
    /// Registers a waiter for `request_id`.
    ///
    /// Called *before* the request is written: a bridge on loopback can answer inside the same
    /// millisecond, and a reply that arrived before the registration would be dropped.
    #[must_use]
    pub fn register(&self, request_id: i32) -> CommandWaiter {
        let (sender, receiver) = mpsc::channel();
        self.lock().insert(request_id, sender);
        CommandWaiter {
            request_id,
            receiver,
            pending: self.clone(),
        }
    }

    /// Hands one reply to the waiter registered for it, reporting whether there was one.
    ///
    /// `false` is the ordinary case of a reply nobody asked for — a command from a window that has
    /// since closed — and is logged rather than refused.
    pub fn resolve(&self, request_id: i32, result: BridgeCommandResult) -> bool {
        match self.lock().remove(&request_id) {
            Some(sender) => sender.send(result).is_ok(),
            None => false,
        }
    }

    /// Drops the waiter for `request_id`, if it is still registered.
    pub fn forget(&self, request_id: i32) {
        self.lock().remove(&request_id);
    }

    /// Fails every waiting request, returning how many there were.
    ///
    /// Dropping the senders *is* the failure: each receiver wakes with
    /// [`RecvTimeoutError::Disconnected`] immediately, so a link that dropped reports "the
    /// connection to the game dropped before the command finished" rather than sitting out the
    /// timeout and blaming the game for not answering.
    pub fn fail_all(&self) -> usize {
        let mut waiters = self.lock();
        let waiting = waiters.len();
        waiters.clear();
        waiting
    }

    /// How many requests are waiting, which is what the tests pin the cleanup with.
    #[must_use]
    pub fn waiting(&self) -> usize {
        self.lock().len()
    }

    fn lock(&self) -> MutexGuard<'_, HashMap<i32, Sender<BridgeCommandResult>>> {
        self.waiters
            .lock()
            .unwrap_or_else(std::sync::PoisonError::into_inner)
    }
}

/// One request waiting for its `commandResult`.
///
/// Dropping it unregisters, so a caller that gave up — a failed write, a timeout, an early return
/// — leaves nothing behind for the reader to find.
#[derive(Debug)]
pub struct CommandWaiter {
    request_id: i32,
    receiver: Receiver<BridgeCommandResult>,
    pending: PendingCommands,
}

impl CommandWaiter {
    /// The `requestId` the reply will carry.
    #[must_use]
    pub fn request_id(&self) -> i32 {
        self.request_id
    }

    /// Blocks until the bridge answers, the link drops, or `timeout` expires.
    ///
    /// # Errors
    /// [`CommandReplyError::Disconnected`] when the link went down first, and
    /// [`CommandReplyError::Timeout`] when nothing arrived in time. Both carry their sentence
    /// through [`CommandReplyError::message`].
    pub fn wait(&self, timeout: Duration) -> Result<BridgeCommandResult, CommandReplyError> {
        match self.receiver.recv_timeout(timeout) {
            Ok(result) => Ok(result),
            Err(RecvTimeoutError::Timeout) => Err(CommandReplyError::Timeout),
            Err(RecvTimeoutError::Disconnected) => Err(CommandReplyError::Disconnected),
        }
    }
}

impl Drop for CommandWaiter {
    fn drop(&mut self) {
        self.pending.forget(self.request_id);
    }
}

/// One outbound writer, installed by the reader for the life of a link.
pub trait CommandChannel: Send + Sync {
    /// Writes one LF-terminated line.
    ///
    /// # Errors
    /// Whatever the transport reports: a closed socket, a short write, a timeout.
    fn send_line(&self, line: &str) -> Result<(), TransportError>;
}

/// The identity of one installed writer, handed out by [`CommandSender::attach`].
///
/// A replaced reader is not joined: a press installs the new reader, and the one it replaced leaves
/// whenever its own thread notices. That exit can run *after* the replacement installed its writer,
/// so a detach that cleared the slot unconditionally took the new link's write half with it while
/// the new reader kept publishing telemetry — the window said connected, states kept arriving, and
/// every action command silently failed. The token is what makes the clear conditional: see
/// [`CommandSender::detach`].
pub(crate) type WriterToken = u64;

/// One writer in the slot, with the token its install was handed.
struct InstalledWriter {
    token: WriterToken,
    channel: Arc<dyn CommandChannel>,
}

/// The runtime's handle on the current link's write half.
///
/// Cheap to clone (one `Arc`), always present, and `is_live` is the question a caller asks
/// before it builds a frame it cannot send.
#[derive(Clone, Default)]
pub struct CommandSender {
    cell: Arc<Mutex<Option<InstalledWriter>>>,
    /// The next [`WriterToken`], shared by every clone so the sequence is the process's: a token
    /// is never handed out twice while a reader holding an older one is still on its way out.
    next_token: Arc<AtomicU64>,
}

impl std::fmt::Debug for CommandSender {
    fn fmt(&self, f: &mut std::fmt::Formatter<'_>) -> std::fmt::Result {
        f.debug_struct("CommandSender")
            .field("live", &self.is_live())
            .finish()
    }
}

impl CommandSender {
    /// A sender with no link behind it.
    #[must_use]
    pub fn new() -> Self {
        Self::default()
    }

    /// Whether a link is attached, i.e. whether [`Self::send`] can reach the bridge.
    #[must_use]
    pub fn is_live(&self) -> bool {
        self.cell().is_some()
    }

    /// Writes one line, reporting whether it reached a link.
    ///
    /// A failed write detaches the channel: the reader owns the reconnect, and a second frame
    /// on a dead socket would only produce a second error. The detach is the token's, so a write
    /// that failed on a writer the slot has already replaced leaves the replacement alone.
    pub fn send(&self, line: &str) -> bool {
        let Some((token, channel)) = self.cell() else {
            tracing::debug!("no bridge link to carry a command frame");
            return false;
        };
        match channel.send_line(line) {
            Ok(()) => true,
            Err(error) => {
                tracing::warn!(%error, "bridge command frame failed");
                self.detach(token);
                false
            }
        }
    }

    /// Installs the writer for a link that just came up, returning the token its own detach needs.
    /// Reader only.
    pub(crate) fn attach(&self, channel: Arc<dyn CommandChannel>) -> WriterToken {
        let token = self.next_token.fetch_add(1, Ordering::Relaxed) + 1;
        *self.cell_guard() = Some(InstalledWriter { token, channel });
        token
    }

    /// Forgets the writer `token` was handed out for — and only that writer.
    ///
    /// The token guard is the whole point: a reader that was replaced reaches this on its exit
    /// path while the reader that replaced it is already on a live link, and clearing the slot
    /// there would break every action command on a link nothing else noticed.
    pub(crate) fn detach(&self, token: WriterToken) {
        let mut slot = self.cell_guard();
        if slot.as_ref().is_some_and(|writer| writer.token == token) {
            *slot = None;
        }
    }

    fn cell(&self) -> Option<(WriterToken, Arc<dyn CommandChannel>)> {
        self.cell_guard()
            .as_ref()
            .map(|writer| (writer.token, Arc::clone(&writer.channel)))
    }

    fn cell_guard(&self) -> std::sync::MutexGuard<'_, Option<InstalledWriter>> {
        // A reader that panicked mid-write must not take the runtime's command path with it:
        // the worst outcome of recovering is one more failed write, which detaches anyway.
        self.cell
            .lock()
            .unwrap_or_else(std::sync::PoisonError::into_inner)
    }
}

impl crate::runtime::Runtime {
    /// The command handle, for a caller that needs to ask whether a link is up.
    #[must_use]
    pub fn commands(&self) -> &CommandSender {
        &self.commands
    }

    /// Writes one command line to the bridge, reporting whether it reached a link.
    ///
    /// This is the runtime's only write path: `moduleAction`, `accountCommand` and
    /// `serverCommand` frames all leave through it, and none of them is queued for a link that
    /// does not exist yet.
    pub fn send_command(&self, line: &str) -> bool {
        self.commands.send(line)
    }

    /// The next bridge request id, from the shared monotonic source.
    ///
    /// `BridgeCommandProtocol` correlates one `commandResult` per `requestId`, so the ids are
    /// one sequence for the whole process: two tabs polling at once must not collide.
    pub fn next_request_id(&self) -> i32 {
        self.request_ids.next_id()
    }
}

impl crate::runtime::Runtime {
    /// `GameStateClient.SendGetSessionAsync` / `SendSetSessionAsync` / `RestoreSessionAsync`
    /// (`GameStateClient.cs:1071-1108`).
    ///
    /// The capability gate is the caller's — `AccountsView.xaml.cs:78-82` greyed the control
    /// when the bridge did not advertise `account.getSession` and friends — and the reply is a
    /// `commandResult` carrying the id this returns. `None` means no link was up, so nothing was
    /// written; the caller paints the same disabled state it paints for a missing capability.
    ///
    /// This is the fire-and-forget form: the reply is dropped.
    /// [`Self::request_account_command`] is the one a caller that shows the outcome should use.
    pub fn send_account_command(
        &self,
        command: &aoko_protocol::commands::AccountCommand,
    ) -> Option<i32> {
        self.write_request(|request_id| {
            aoko_protocol::commands::build_account_command_line(request_id, command)
        })
    }

    /// [`Self::send_account_command`], keeping the reply.
    ///
    /// The waiter is registered *before* the line is written, so a bridge that answers inside the
    /// same read tick is still correlated; `None` means the write did not reach a link and the
    /// waiter is already gone.
    pub fn request_account_command(
        &self,
        command: &aoko_protocol::commands::AccountCommand,
    ) -> Option<CommandWaiter> {
        self.begin_request(|request_id| {
            aoko_protocol::commands::build_account_command_line(request_id, command)
        })
    }

    /// `GameStateClient.JoinServerAsync` (`GameStateClient.cs:1110-1128`).
    ///
    /// The host and port are validated by the caller (`ServerAddress` parsing in
    /// `aoko_protocol::srv`), which is where the managed host validated them too.
    pub fn send_server_command(&self, host: &str, port: u16) -> Option<i32> {
        self.write_request(|request_id| {
            aoko_protocol::commands::build_server_command_line(request_id, host, port)
        })
    }

    /// [`Self::send_server_command`], keeping the reply.
    ///
    /// The reply is what separates "the line was written" from "the bridge started the join": a
    /// refused join (`in_world`, `no_session`, `helper_not_ready`) is an `ok: false` result, and
    /// the panel used to paint `Join sent.` for it.
    pub fn request_server_command(&self, host: &str, port: u16) -> Option<CommandWaiter> {
        self.begin_request(|request_id| {
            aoko_protocol::commands::build_server_command_line(request_id, host, port)
        })
    }

    /// Picks the next request id, builds the line and writes it, reporting the id.
    fn write_request(&self, build: impl FnOnce(i32) -> String) -> Option<i32> {
        let request_id = self.next_request_id();
        let line = build(request_id);
        self.send_command(&line).then_some(request_id)
    }

    /// The correlated form of [`Self::write_request`].
    ///
    /// The registration comes first, deliberately: the reply is resolved off the id the reader
    /// decodes, and a bridge that answered before the map held the id would have its answer
    /// dropped. A write that reaches no link drops the waiter with the line, which unregisters it.
    fn begin_request(&self, build: impl FnOnce(i32) -> String) -> Option<CommandWaiter> {
        let request_id = self.next_request_id();
        let waiter = self
            .controller()
            .store()
            .pending_commands()
            .register(request_id);
        let line = build(request_id);
        self.send_command(&line).then_some(waiter)
    }
}
