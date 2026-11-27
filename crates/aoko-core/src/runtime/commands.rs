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
//! * [`crate::runtime::ingest::SocketChannel`] — a `try_clone` of the dialled socket, so a
//!   `moduleAction` frame reaches the bridge the instant the key is pressed rather than on the
//!   reader's next tick. `TcpBridgeTransport::try_clone_writer` is the platform half.
//! * [`crate::runtime::ingest::QueueChannel`] — a queue the reader drains before each read,
//!   which is what a transport that cannot be cloned (every in-memory test transport) gets.
//!   Its latency is bounded by the reader's read timeout, which is why the shipped TCP path
//!   does not use it.
//!
//! A command with no link is dropped, not queued: the managed host's `SendMessageAsync` threw
//! when the client was not connected, and replaying a rod press into a connection that comes up
//! ten seconds later would act on a game state nobody asked about.

use std::sync::{Arc, Mutex};

use aoko_protocol::transport::TransportError;

/// One outbound writer, installed by the reader for the life of a link.
pub trait CommandChannel: Send + Sync {
    /// Writes one LF-terminated line.
    ///
    /// # Errors
    /// Whatever the transport reports: a closed socket, a short write, a timeout.
    fn send_line(&self, line: &str) -> Result<(), TransportError>;
}

/// The runtime's handle on the current link's write half.
///
/// Cheap to clone (one `Arc`), always present, and `is_live` is the question a caller asks
/// before it builds a frame it cannot send.
#[derive(Clone, Default)]
pub struct CommandSender {
    cell: Arc<Mutex<Option<Arc<dyn CommandChannel>>>>,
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
    /// on a dead socket would only produce a second error.
    pub fn send(&self, line: &str) -> bool {
        let Some(channel) = self.cell() else {
            tracing::debug!("no bridge link to carry a command frame");
            return false;
        };
        match channel.send_line(line) {
            Ok(()) => true,
            Err(error) => {
                tracing::warn!(%error, "bridge command frame failed");
                self.detach();
                false
            }
        }
    }

    /// Installs the writer for a link that just came up. Reader only.
    pub(crate) fn attach(&self, channel: Arc<dyn CommandChannel>) {
        *self.cell_guard() = Some(channel);
    }

    /// Forgets the writer, e.g. when the link closes. Reader only.
    pub(crate) fn detach(&self) {
        *self.cell_guard() = None;
    }

    fn cell(&self) -> Option<Arc<dyn CommandChannel>> {
        self.cell_guard().clone()
    }

    fn cell_guard(&self) -> std::sync::MutexGuard<'_, Option<Arc<dyn CommandChannel>>> {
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
    pub fn send_account_command(&self, command: &aoko_protocol::commands::AccountCommand) -> Option<i32> {
        let request_id = self.next_request_id();
        let line = aoko_protocol::commands::build_account_command_line(request_id, command);
        self.send_command(&line).then_some(request_id)
    }

    /// `GameStateClient.JoinServerAsync` (`GameStateClient.cs:1110-1128`).
    ///
    /// The host and port are validated by the caller (`ServerAddress` parsing in
    /// `aoko_protocol::srv`), which is where the managed host validated them too.
    pub fn send_server_command(&self, host: &str, port: u16) -> Option<i32> {
        let request_id = self.next_request_id();
        let line = aoko_protocol::commands::build_server_command_line(request_id, host, port);
        self.send_command(&line).then_some(request_id)
    }
}
