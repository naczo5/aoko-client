use crate::runtime::commands::CommandSender;
use super::dial::ByteCount;
use super::dial::Counted;
use super::dial::dial_with_retries;
use super::pump::adopt_inbound_hud_layout;

mod config;
mod link;

use std::sync::Arc;
use std::sync::Condvar;
use std::sync::Mutex;
use std::sync::RwLock;
use std::sync::atomic::AtomicBool;
use std::sync::atomic::Ordering;
use std::thread;
use std::time::Duration;
use std::time::Instant;
use aoko_protocol::capabilities::BridgeCapabilities;
use aoko_protocol::state::GameState;
use aoko_protocol::transport::LineBuf;
use aoko_protocol::transport::RecvOutcome;
use aoko_protocol::transport::Transport;
use aoko_protocol::transport::TransportError;
use aoko_protocol::transport::memory;
use crate::app::AppController;
use crate::runtime::ingest::Ingest;
use crate::runtime::ingest::LinkReport;

    /// A gate the test opens when it is done watching the link.
    ///
    /// `memory::MemoryTransport` reports end of stream as soon as its queue is empty,
    /// which would race every assertion about "connected": the reader could finish before
    /// the test looks. This holds the reader at end of stream until the test releases it,
    /// so "connected while the peer is there" and "disconnected after the peer closes"
    /// are both facts rather than timing.
    struct Gate {
        open: Mutex<bool>,
        signal: Condvar,
    }

    impl Gate {
        fn new() -> Arc<Self> {
            Arc::new(Self {
                open: Mutex::new(false),
                signal: Condvar::new(),
            })
        }

        fn release(&self) {
            if let Ok(mut open) = self.open.lock() {
                *open = true;
            }
            self.signal.notify_all();
        }

        /// Blocks until `release`, then reports end of stream exactly once.
        fn wait_for_release(&self) {
            let Ok(mut open) = self.open.lock() else {
                return;
            };
            while !*open {
                let Ok(next) = self.signal.wait(open) else {
                    return;
                };
                open = next;
            }
        }
    }

    /// A memory transport whose end of stream waits for the gate.
    ///
    /// The only thing it adds is the gate; reading, framing and the appending contract are
    /// the fake's own, so this test goes through the same `TransportClient` a socket does.
    struct HeldTransport {
        inner: memory::MemoryTransport,
        gate: Arc<Gate>,
    }

    impl Transport for HeldTransport {
        fn recv_line(&mut self, out: &mut LineBuf) -> Result<RecvOutcome, TransportError> {
            let outcome = self.inner.recv_line(out)?;
            if outcome == RecvOutcome::EndOfStream {
                self.gate.wait_for_release();
            }
            Ok(outcome)
        }

        fn send_line(&mut self, line: &[u8]) -> Result<(), TransportError> {
            self.inner.send_line(line)
        }
    }

    /// Waits for the store to hold a state the predicate accepts, then hands it back.
    fn wait_for_state(
        controller: &AppController,
        predicate: impl Fn(&GameState) -> bool,
    ) -> Arc<GameState> {
        let deadline = Instant::now() + Duration::from_secs(10);
        loop {
            if let Some(snapshot) = controller.store().snapshot() {
                if predicate(&snapshot.state) {
                    return Arc::clone(&snapshot.state);
                }
            }
            if Instant::now() >= deadline {
                panic!("the ingest never published the expected state");
            }
            thread::sleep(Duration::from_millis(2));
        }
    }

    /// A link the test drives: the memory transport for the wire, plus the one property it
    /// lacks — a read that waits instead of reporting end of stream.
    ///
    /// `MemoryTransport` answers `EndOfStream` as soon as its queue is empty, which a socket
    /// never does, so a reader on it would leave at the first quiet moment and no later frame
    /// could be observed. The wait is a 1 ms poll on a flag: a real socket blocks in the
    /// kernel, and nothing asserted below depends on how long the fake waits.
    struct Driven {
        inner: memory::MemoryTransport,
        closed: Arc<AtomicBool>,
    }

    impl Transport for Driven {
        fn recv_line(&mut self, out: &mut LineBuf) -> Result<RecvOutcome, TransportError> {
            loop {
                match self.inner.recv_line(out)? {
                    RecvOutcome::EndOfStream if !self.closed.load(Ordering::SeqCst) => {
                        thread::sleep(Duration::from_millis(1));
                    }
                    other => return Ok(other),
                }
            }
        }

        fn send_line(&mut self, line: &[u8]) -> Result<(), TransportError> {
            self.inner.send_line(line)
        }
    }

    /// A reader on a [`Driven`] link, plus the peer that feeds it and records what it writes.
    fn connect(controller: &Arc<AppController>) -> (memory::MemoryPeer, Arc<AtomicBool>, Ingest) {
        let (peer, closed, ingest, _advertised) = connect_with_cell(controller);
        (peer, closed, ingest)
    }

    /// The same reader, handing back the advertised cell it fills.
    ///
    /// The cell is not reachable from `Ingest` — it belongs to the caller that passed it in —
    /// so a test that wants to read what the reader wrote has to keep its own handle.
    fn connect_with_cell(
        controller: &Arc<AppController>,
    ) -> (
        memory::MemoryPeer,
        Arc<AtomicBool>,
        Ingest,
        Arc<RwLock<BridgeCapabilities>>,
    ) {
        let closed = Arc::new(AtomicBool::new(false));
        let (transport, peer) = memory::duplex();
        let advertised = advertised_cell();
        let ingest = Ingest::attach(
            Driven {
                inner: transport,
                closed: Arc::clone(&closed),
            },
            Arc::clone(controller),
            Arc::clone(&advertised),
            LinkReport::new(),
            CommandSender::new(),
        );
        (peer, closed, ingest, advertised)
    }

    /// The advertised-module cell a reader fills, seeded the way `Runtime` seeds its own.
    fn advertised_cell() -> Arc<RwLock<BridgeCapabilities>> {
        Arc::new(RwLock::new(BridgeCapabilities::for_version_fallback(None)))
    }

    /// Waits until the reader has written a cell the predicate accepts.
    ///
    /// The reader is on its own thread, so this is a poll with a deadline rather than a fixed
    /// sleep: when it returns, the frame has been taken and the cell is what the next read of
    /// `Runtime::module_supported` sees.
    fn wait_for_advertised(
        advertised: &Arc<RwLock<BridgeCapabilities>>,
        predicate: impl Fn(&BridgeCapabilities) -> bool,
    ) {
        let deadline = Instant::now() + Duration::from_secs(10);
        loop {
            if advertised.read().is_ok_and(|cell| predicate(&cell)) {
                return;
            }
            if Instant::now() >= deadline {
                panic!("the reader never published the capability frame");
            }
            thread::sleep(Duration::from_millis(2));
        }
    }

    /// Waits until the client has written `count` lines, then hands back everything it wrote.
    fn wait_for_lines(peer: &memory::MemoryPeer, count: usize) -> Vec<String> {
        let deadline = Instant::now() + Duration::from_secs(10);
        loop {
            let lines = peer.sent_lines();
            if lines.len() >= count {
                return lines;
            }
            if Instant::now() >= deadline {
                panic!(
                    "the client wrote {} lines, expected at least {count}: {lines:?}",
                    lines.len()
                );
            }
            thread::sleep(Duration::from_millis(2));
        }
    }

    /// One written line as the bridge would read it.
    fn json(line: &str) -> serde_json::Value {
        serde_json::from_str(line).unwrap_or_else(|error| panic!("{line}: {error}"))
    }

    /// Feeds one state frame and waits until the reader published it.
    ///
    /// The wait is what makes a tick a fact rather than a timing assumption: when this
    /// returns, the reader has taken the frame, so its next config sync is the one that runs
    /// before the *next* read.
    fn tick(controller: &AppController, peer: &memory::MemoryPeer, health: f32) {
        peer.feed(
            format!("{{\"screenName\":\"Arena\",\"health\":{health},\"inWorld\":true}}\n")
                .as_bytes(),
        );
        wait_for_state(controller, |state| state.health == health);
    }
