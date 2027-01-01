//! The two writers a link can install on the runtime's [`CommandSender`].
//!
//! See [`crate::runtime::commands`] for why the reader owns both of them.

use std::sync::Mutex;

use aoko_platform::TcpBridgeWriter;
use aoko_protocol::transport::TransportError;
use crossbeam_channel::{Receiver, Sender};

use crate::runtime::commands::CommandChannel;

/// A `try_clone` of the dialled socket.
///
/// `TcpBridgeTransport::try_clone_writer` (`aoko-platform/src/tcp.rs:142`) hands back a handle
/// that writes on the same connection without disturbing the reader's blocking read, which is
/// what makes an action frame immediate instead of "on the next read tick". The clone is
/// socket-only: there is no equivalent for a transport that is not a socket, and those get
/// [`QueueChannel`].
pub(crate) struct SocketChannel {
    writer: Mutex<TcpBridgeWriter>,
}

impl SocketChannel {
    pub(super) fn new(writer: TcpBridgeWriter) -> Self {
        Self {
            writer: Mutex::new(writer),
        }
    }
}

impl CommandChannel for SocketChannel {
    fn send_line(&self, line: &str) -> Result<(), TransportError> {
        let mut writer = self
            .writer
            .lock()
            .unwrap_or_else(std::sync::PoisonError::into_inner);
        writer.send_line(line)
    }
}

/// A queue the reader drains before each read.
///
/// The fallback for a transport that cannot be cloned — every in-memory test transport, and
/// the loopback fake bridge in `crates/aoko-core/tests/runtime_e2e.rs` when it uses one. Its
/// latency is the reader's read timeout (`READ_TICK`), which is why the shipped TCP path
/// installs [`SocketChannel`] instead.
pub(crate) struct QueueChannel {
    tx: Sender<String>,
}

impl QueueChannel {
    pub(super) fn pair() -> (Self, Receiver<String>) {
        let (tx, rx) = crossbeam_channel::unbounded();
        (Self { tx }, rx)
    }
}

impl CommandChannel for QueueChannel {
    fn send_line(&self, line: &str) -> Result<(), TransportError> {
        self.tx
            .send(line.to_owned())
            .map_err(|_| TransportError::Closed)
    }
}
