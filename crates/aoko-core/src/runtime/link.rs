use crate::app::StateSnapshot;
use crate::chest_stealer::FRESH_STATE_MS;
use crate::runtime::ingest::Ingest;
use crate::runtime::ingest::IngestStatus;
use crate::runtime::ingest::LinkFailure;
use crate::runtime::Runtime;
use crate::runtime::CONNECT_DEADLINE_MS;
use aoko_protocol::capabilities::BridgeCapabilities;
use std::sync::Arc;
use std::sync::PoisonError;
use std::sync::RwLock;
use std::sync::RwLockReadGuard;
use std::time::Instant;

/// The advertised-module cell's read guard, with a poisoned lock recovered rather than skipped.
///
/// The cell guards the bridge's advertised lists - a table a capability frame replaces wholesale -
/// so the value a panicking reader left behind is stale, not corrupt. Answering "nothing is
/// supported" instead would be worse than the stale table: every module gate in the app reads this
/// cell, so a panicked reader would switch off every capability-gated control and refuse every
/// module keybind for the rest of the session. `crate::ingest` recovers the write side the same way.
pub(crate) fn advertised_read(
    cell: &RwLock<BridgeCapabilities>,
) -> RwLockReadGuard<'_, BridgeCapabilities> {
    cell.read().unwrap_or_else(PoisonError::into_inner)
}

impl Runtime {
    /// The shared advertised-module cell, for the reader that fills it.
    ///
    /// [`Runtime::connect_bridge`] is the only caller: the ingest thread receives the
    /// capability frames, so it is the one writer, and this gives it the same cell
    /// [`Runtime::module_supported`] reads.
    pub(crate) fn advertised_handle(&self) -> Arc<RwLock<BridgeCapabilities>> {
        Arc::clone(&self.advertised)
    }

    /// Starts the bridge reader on its own thread, once per attempt.
    ///
    /// The dial itself happens on the worker (`crate::ingest::Ingest::spawn`), so this call
    /// returns without waiting for a bridge that is not there. A live link is never dialled again,
    /// and neither is an attempt that has answered nothing and still has time on its deadline —
    /// that is the same dial the panel is already waiting for, and two readers interleaving their
    /// `connected` writes on one store is what the guard exists to prevent.
    ///
    /// An attempt that *has* answered (the reader published a failure) or that has outlived
    /// [`CONNECT_DEADLINE_MS`] is replaced instead, because the press that follows a failure is a
    /// retry and has to actually dial. The reader being replaced is *stopped* before the
    /// replacement dials, not detached: dropping its handle raises its stop flag and shuts the
    /// socket it holds down (`Ingest`'s `Drop`), so it cannot keep the bridge's single accept slot
    /// while the new reader dials for it — which is what left the panel saying `connected` about a
    /// link the old reader no longer read.
    pub fn connect_bridge(&mut self) {
        self.connect_bridge_at(aoko_platform::BRIDGE_ADDRESS);
    }

    /// [`Runtime::connect_bridge`] against an explicit endpoint.
    ///
    /// The shipped path dials [`aoko_platform::BRIDGE_ADDRESS`]. A test binds its fake bridge on
    /// an ephemeral loopback port and dials that instead, so the socket path, the reader thread
    /// and the config-frame write are exercised for real without taking the port a developer's
    /// own game holds.
    pub fn connect_bridge_at(&mut self, address: std::net::SocketAddr) {
        if self.controller.store().is_connected() || self.attempt_is_live() {
            return;
        }

        // Disposed of as its own statement, before the new reader exists. `Ingest::spawn`
        // evaluates its dial when it is called, so assigning over the old handle would keep the
        // previous reader - and its socket - alive for the whole of the new attempt's first dial,
        // and the two would race for the one connection the bridge accepts.
        self.ingest = None;

        // A new attempt supersedes the last answer, and its deadline starts now.
        self.link_report.clear();
        self.connect_started_ms = Some(self.now_ms());

        // The dial is the reader's, and a test build's reader does not dial: see
        // [`Ingest::spawn`] and `crate::ingest`'s header.
        self.ingest = Some(Ingest::spawn_at(
            address,
            Arc::clone(&self.controller),
            self.advertised_handle(),
            self.link_report.clone(),
            self.commands.clone(),
        ));
    }

    /// Whether an unanswered dial still has time on its deadline.
    fn attempt_is_live(&self) -> bool {
        if self.link_report.read().is_some() {
            return false;
        }
        self.connect_started_ms
            .is_some_and(|started| self.now_ms() - started < CONNECT_DEADLINE_MS)
    }

    /// What the attached bridge advertises: modules, settings, state fields and actions.
    ///
    /// A snapshot rather than a guard, because the readers are a UI payload that is built once
    /// per frame at most and a `BridgeCapabilities` is four `Vec<String>`s — a cell whose guard
    /// outlived the read would block the reader thread that fills it. The Tauri host sends these
    /// lists in `bootstrap` so a capability-gated control can disable itself with a reason,
    /// which is the same question [`Runtime::action_supported`] answers one name at a time.
    #[must_use]
    pub fn advertised_capabilities(&self) -> aoko_protocol::capabilities::BridgeCapabilities {
        advertised_read(&self.advertised).clone()
    }

    /// Why the link is down, or `None` while it is up or still being dialled.
    ///
    /// Three facts in one place, in this order: what the reader reported, whether the controller's
    /// store says the link is up, and whether the dial has outlived its deadline. The report wins
    /// because it is the socket's own answer; the store answers "is it up"; the deadline is the
    /// only thing anyone can say about a dial nobody answered.
    #[must_use]
    pub fn link_failure(&self) -> Option<LinkFailure> {
        if let Some(reported) = self.link_report.read() {
            return Some(reported);
        }

        let started = self.connect_started_ms?;
        if self.controller.store().is_connected() {
            return None;
        }
        (self.now_ms() - started >= CONNECT_DEADLINE_MS).then_some(LinkFailure::ConnectFailed {
            port: aoko_protocol::BRIDGE_PORT,
        })
    }

    /// Attaches a reader over a transport the caller already connected.
    ///
    /// The seam a test uses to bring the link up and take it down without a socket, the same shape
    /// `crate::ingest::Ingest::attach` gives `ingest`'s own suite: `memory::duplex` on one side,
    /// the reader on the other, so the disconnect the panel paints is the one the real reader
    /// reports rather than one a stub wrote.
    pub fn attach_ingest<T: aoko_protocol::transport::Transport + 'static>(
        &mut self,
        transport: T,
    ) {
        // The previous reader first, for the reason [`Runtime::connect_bridge`] gives: it is
        // stopped here rather than after the replacement has already claimed the store.
        self.ingest = None;
        self.link_report.clear();
        self.connect_started_ms = Some(self.now_ms());
        self.ingest = Some(Ingest::attach(
            transport,
            Arc::clone(&self.controller),
            self.advertised_handle(),
            self.link_report.clone(),
            self.commands.clone(),
        ));
    }

    /// What the bridge link currently reports.
    ///
    /// Read out of the controller's store, so it is the same truth the rest of the app
    /// sees; nothing in this crate keeps a second "connected" flag. `fresh` is
    /// `crate::app::UiSnapshot::is_state_fresh`, i.e. the age is inside
    /// `crate::chest_stealer::FRESH_STATE_MS` — answered from the one age this reads
    /// rather than through `AppController::ui_snapshot`, which clones the screen name, the
    /// version and the capability notes for a value nobody else here uses, and this runs
    /// once a frame.
    #[must_use]
    pub fn ingest_status(&self) -> IngestStatus {
        let now = Instant::now();
        let store = self.controller.store();
        let state_age = store.age(now);
        IngestStatus {
            connected: store.is_connected(),
            state_age,
            fresh: state_age.is_some_and(|age| age.as_millis() as u64 <= FRESH_STATE_MS),
        }
    }

    /// The current state when the bridge link is live and the frame is fresh, else `None`.
    ///
    /// Allocation-free on purpose: one atomic load, one `Arc` clone and a duration comparison.
    /// This is what a per-frame caller can afford, where `AppController::ui_snapshot` is not —
    /// that one clones `screen_name` and `version` into an owned `UiSnapshot`.
    pub(crate) fn fresh_state(&self, now: Instant) -> Option<Arc<StateSnapshot>> {
        let store = self.controller.store();
        if !store.is_connected() {
            return None;
        }
        if store.age(now)?.as_millis() as u64 > FRESH_STATE_MS {
            return None;
        }
        store.snapshot()
    }
}
