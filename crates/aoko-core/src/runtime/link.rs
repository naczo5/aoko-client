use crate::app::StateSnapshot;
use crate::chest_stealer::FRESH_STATE_MS;
use crate::runtime::ingest::Ingest;
use crate::runtime::ingest::IngestStatus;
use crate::runtime::ingest::LinkFailure;
use crate::runtime::Runtime;
use crate::runtime::CONNECT_DEADLINE_MS;
use aoko_protocol::capabilities::BridgeCapabilities;
use std::sync::atomic::Ordering;
use std::sync::Arc;
use std::sync::PoisonError;
use std::sync::RwLock;
use std::sync::RwLockReadGuard;
use std::sync::RwLockWriteGuard;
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

/// The advertised-module cell's write guard, with the same poisoned-lock recovery.
///
/// Two writers, both through this guard: the reader thread (`crate::runtime::ingest`) when a
/// `capabilities` frame arrives or a link ends, and [`Runtime::set_client_version`] when the host
/// hands over the version it resolved for the injection. Skipping a poisoned write would freeze
/// the list for the rest of the session and keep every capability-gated control on the last
/// answer, which is the failure this recovery exists to avoid.
pub(crate) fn advertised_write(
    cell: &RwLock<BridgeCapabilities>,
) -> RwLockWriteGuard<'_, BridgeCapabilities> {
    cell.write().unwrap_or_else(PoisonError::into_inner)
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
    /// returns without waiting for a bridge that is not there. Two things make it a no-op, and
    /// both are the reader the panel is already waiting for: a live link, which needs no second
    /// dial, and an attempt whose reader is still inside its retry window — two readers
    /// interleaving their `connected` writes on one store is what the guard exists to prevent.
    ///
    /// An attempt that *has* answered (the reader published a failure) is replaced instead,
    /// because the press that follows a failure is a retry and has to actually dial. So is one
    /// whose worker is gone, which is the only thing [`CONNECT_DEADLINE_MS`] is left for: a
    /// reader that could not start, or one that ended without publishing, has nobody left to
    /// answer. See `Runtime::attempt_is_live`.
    ///
    /// [`Runtime::reconnect_bridge`] is the unguarded form, for the press that has just loaded
    /// the bridge: that one must dial even while the launch attempt is still retrying.
    pub fn connect_bridge(&mut self) {
        self.connect_bridge_at(aoko_platform::BRIDGE_ADDRESS);
    }

    /// Dials the bridge again, replacing whatever attempt is in flight.
    ///
    /// The call after an injection: `host/targets.rs` loads the DLL and then asks for a dial, and
    /// the guarded [`Runtime::connect_bridge`] can answer with nothing at all — the reader started
    /// at launch retries for fifteen seconds (`DIAL_ATTEMPTS` × `DIAL_RETRY`, in
    /// `crate::runtime::ingest`'s dial module), so a press during that window used to leave the
    /// freshly loaded bridge waiting on a reader that was already giving up, with the panel still
    /// saying the bridge never answered.
    ///
    /// Only the in-flight guard is skipped. A link the store already reports as up is still left
    /// alone: reconnecting over a live session would drop the frames the game is sending for
    /// nothing, and the bridge that just bound is a different question from the reader holding it.
    ///
    /// The reader being replaced is *stopped* before the replacement dials, not detached: dropping
    /// its handle raises its stop flag and shuts the socket it holds down (`Ingest`'s `Drop`), so
    /// it cannot keep the bridge's single accept slot while the new reader dials for it.
    pub fn reconnect_bridge(&mut self) {
        self.connect_bridge_at_force(aoko_platform::BRIDGE_ADDRESS, true);
    }

    /// [`Runtime::connect_bridge`] against an explicit endpoint.
    ///
    /// The shipped path dials [`aoko_platform::BRIDGE_ADDRESS`]. A test binds its fake bridge on
    /// an ephemeral loopback port and dials that instead, so the socket path, the reader thread
    /// and the config-frame write are exercised for real without taking the port a developer's
    /// own game holds.
    pub fn connect_bridge_at(&mut self, address: std::net::SocketAddr) {
        self.connect_bridge_at_force(address, false);
    }

    /// The one dial path: `force` skips the in-flight guard, never the live-link one.
    fn connect_bridge_at_force(&mut self, address: std::net::SocketAddr, force: bool) {
        if self.controller.store().is_connected() || (!force && self.attempt_is_live()) {
            return;
        }

        // Disposed of as its own statement, before the new reader exists: assigning over the old
        // handle would create the replacement first and drop the previous reader only afterwards,
        // so that reader - its socket, and its dial still retrying on its own thread - would be
        // alive while the new one dials the same port, and the two would race for the one
        // connection the bridge accepts. Dropping the handle here raises its stop flag and shuts
        // the socket it holds down (`Ingest`'s `Drop`), so it is gone before the replacement
        // starts.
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

    /// Whether an unanswered attempt is still being worked on.
    ///
    /// A published reason ends it: the reader has answered, and the press that follows a failure
    /// is a retry. Otherwise the reader is the authority — `Ingest::dial_is_live` is true for the
    /// whole retry window its dial module sets, fifteen seconds — and [`CONNECT_DEADLINE_MS`] is
    /// the net under a reader that cannot answer at all: a thread the OS refused to start, or one
    /// that ended without publishing. Without the reader's half, a press during those fifteen
    /// seconds would spawn a second dial for a reader that is already dialling.
    fn attempt_is_live(&self) -> bool {
        if self.link_report.read().is_some() {
            return false;
        }
        if self.ingest.as_ref().is_some_and(Ingest::dial_is_live) {
            return true;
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

    /// Records the client version the host resolved for the pending injection, and re-seeds the
    /// advertised list from it — unless a live link has already negotiated that list.
    ///
    /// The managed equivalent is two lines of `GameStateClient.InjectAsync`: `Capabilities =
    /// BridgeCapabilities.ForVersionFallback(resolvedVersion)` before anything is loaded
    /// (`GameStateClient.cs:275`) and `InjectedVersion = resolvedVersion` once the link answered
    /// (`:294`, `:326`, `:402`). **This port had neither**, so every gate between app start and
    /// the bridge's `capabilities` frame read the codec's hardcoded `1.8.9` table — and on a
    /// 26.x client that table is missing exactly `triggerbot` and `autototem`, the two ids the
    /// modern bridge adds (`aoko_protocol::capabilities::{MODERN_MODULES, LEGACY_MODULES}`). The
    /// window's `bootstrap` snapshot is only refetched on a user action, so those two cards
    /// stayed grayed out for the session even though both bridges advertise them.
    ///
    /// `None` is *unknown*, and it keeps the managed default rather than inventing one: an
    /// unresolvable target is injected with `bridge.dll` (`resolve_bridge_dll_name("")`), which
    /// is the legacy bridge with the legacy surface.
    ///
    /// The seed is skipped while a live link has negotiated its own table
    /// ([`crate::app::StateStore::capabilities_negotiated`]). A press through the picker calls
    /// this even when it selected the process it is already connected to, and that press does not
    /// re-dial (`connect_bridge_at_force` returns on a live link), so overwriting the bridge's
    /// answer with a version guess hid exactly the modules the connected bridge had just claimed.
    /// A close or a fresh dial clears the flag first, so both still get their seed.
    ///
    /// The pid half is [`crate::app::StateStore::set_injected_pid`]: the window this session may
    /// act on. See [`Runtime::set_injected_target`].
    pub fn set_client_version(&self, version: Option<&str>) {
        let store = self.controller.store();
        store.set_version(version.map(str::to_owned));
        // Arm the warning before the early return below: re-selecting an already-connected
        // 1.21.x target still counts as an injection and still owes the notice.
        self.pending_unsupported_version_notice.store(
            version
                .map(str::trim)
                .is_some_and(|value| value.starts_with("1.21")),
            Ordering::Release,
        );

        // A live link that negotiated its own table keeps it. Re-selecting the app the client is
        // already connected to is exactly this call, and `reconnect_bridge` leaves a live link
        // alone (`connect_bridge_at_force`): nothing re-dials, so the bridge never re-sends its
        // `capabilities` frame, and a fallback written here would stay for the rest of the
        // session — Reload Mappings grayed out, `triggerbot` and `autototem` grayed out on a 26.x
        // client. The seed is for the pre-handshake window and for a fresh dial, which is what
        // "not connected with a negotiated table" means.
        if store.is_connected() && store.capabilities_negotiated() {
            tracing::debug!(
                version = version.unwrap_or("unknown"),
                "the live link negotiated its capability table; keeping it"
            );
            return;
        }

        *advertised_write(&self.advertised) = BridgeCapabilities::for_version_fallback(version);
        store.set_capabilities_negotiated(false);
        // Mask before publishing the revision: the next tick must never reconcile against a
        // new table before the live switches have been masked against that same table.
        self.mask_unsupported_switches();
        // The table this just seeded is what every capability-gated control reads, so it is a
        // change the window has to notice: `bootstrap` built before the injection carries the
        // unresolvable-target surface, and `Triggerbot`/`AutoTotem` stay disabled until something
        // else refetches. See `StateStore::capabilities_revision`.
        store.bump_capabilities_revision();
    }

    /// Records which process the press injected into, and the version it resolved for it.
    ///
    /// The pid is the foreground gate's third fact: two Minecraft windows carry the same title and
    /// the same JVM name, so the title-and-name rule accepts whichever one is focused, and a Chest
    /// Stealer holding a container it read from *this* client would then click the other window's
    /// inventory. [`crate::runtime::foreground::game_is_foreground`] requires the foreground
    /// window to be this pid whenever it is known, and `None` keeps the older rule for a bridge
    /// that was already in the game when the session started.
    ///
    /// Written beside the version by the Tauri host's `Core::dial_injected_bridge` — the press's
    /// one call into the core — so the two facts the press learns land together, and cleared by
    /// [`crate::app::StateStore::set_injected`] when the session ends.
    pub fn set_injected_target(&self, pid: Option<u32>, version: Option<&str>) {
        self.controller.store().set_injected_pid(pid);
        self.set_client_version(version);
    }

    /// Why the link is down, or `None` while it is up or still being dialled.
    ///
    /// Four facts in one place, in this order: what the reader reported, whether the controller's
    /// store says the link is up, whether a dial worker is still retrying, and whether the attempt
    /// has outlived [`CONNECT_DEADLINE_MS`]. The report wins because it is the socket's own
    /// answer; the store answers "is it up"; a live worker means the attempt has not answered yet
    /// and still has its retry window to run, which is a dial in progress rather than a failure;
    /// the deadline is the net under a reader that cannot answer at all.
    ///
    /// The third fact is the one this used to get wrong. The deadline is three seconds and the
    /// worker's window is fifteen, so a bridge that took four seconds to bind was reported as
    /// `ConnectFailed` while the reader was still dialling — and the panel then flipped to
    /// `connected` under the same attempt. A reader that is still working keeps the panel on
    /// "connecting", which is what it is doing.
    #[must_use]
    pub fn link_failure(&self) -> Option<LinkFailure> {
        if let Some(reported) = self.link_report.read() {
            return Some(reported);
        }

        if self.controller.store().is_connected() {
            return None;
        }

        // The reader publishes `ConnectFailed` itself when its retry window closes, so nothing is
        // synthesized while it is still dialling: the failure it names would be one the reader has
        // not reached and may still disprove. `attempt_is_live` carries the same test and its doc
        // says why the deadline stays as the net underneath.
        if self.ingest.as_ref().is_some_and(Ingest::dial_is_live) {
            return None;
        }

        let started = self.connect_started_ms?;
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
        let (snapshot, generation) = store.snapshot_with_generation()?;
        if now.saturating_duration_since(snapshot.at).as_millis() as u64 > FRESH_STATE_MS {
            return None;
        }
        if generation != store.connection_generation() {
            return None;
        }
        Some(snapshot)
    }
}

#[cfg(test)]
mod tests {
    use super::*;
    use crate::runtime::CONNECT_DEADLINE_MS;
    use std::time::Duration;

    /// Waits until the attached reader has claimed the link, so a later write on `connected` is
    /// the last word and the assertions are about the branch they name rather than a race.
    fn wait_for_the_reader(runtime: &Runtime) {
        let deadline = Instant::now() + Duration::from_secs(5);
        while !runtime.ingest_status().connected {
            assert!(
                Instant::now() < deadline,
                "the reader never claimed the link"
            );
            std::thread::sleep(Duration::from_millis(2));
        }
    }

    /// A reader that is still working is not a failed dial, however old the attempt is.
    ///
    /// This is the state the loader panel painted as `ConnectFailed` three seconds in. The dial
    /// worker retries for fifteen (`DIAL_ATTEMPTS` × `DIAL_RETRY` in `crate::runtime::ingest`'s
    /// dial module), so the deadline named a failure the reader had not reached — and a bridge
    /// that bound a second later flipped the same attempt back to `connected`. The open duplex
    /// gives the reader a live transport and no frames, which is exactly "dialling, no answer
    /// yet" for a worker that is not a socket.
    #[test]
    fn a_reader_still_working_keeps_a_dial_from_reading_as_a_failure() {
        let (mut runtime, clock) = Runtime::stepped();
        let (transport, peer) = aoko_protocol::transport::memory::duplex_open();
        runtime.attach_ingest(transport);
        wait_for_the_reader(&runtime);

        // The reader claims `connected` on its first line. Nothing writes it again until the
        // worker exits, so this is the "no answer yet" half.
        runtime.controller().store().set_connected(false);
        clock.advance(Duration::from_millis(
            u64::try_from(CONNECT_DEADLINE_MS).expect("a positive deadline") + 1,
        ));

        assert!(
            runtime.ingest.as_ref().is_some_and(Ingest::dial_is_live),
            "the reader's worker is still running, which is the fact under test"
        );
        assert_eq!(
            runtime.link_failure(),
            None,
            "a reader that is still working has not answered, so nothing may name a failure for it"
        );

        peer.close();
    }

    /// The press after an injection dials even while the launch attempt is still working.
    ///
    /// `connect_bridge` is the guarded call: the reader it would replace is the one already
    /// dialling, so it leaves it alone. A press that has just loaded the bridge cannot accept
    /// that — the reader it was waiting on may be seconds from giving up — which is why
    /// [`Runtime::reconnect_bridge`] replaces it outright. Both halves are asserted on the worker:
    /// the guarded call leaves the live one in place, the post-inject call stops it.
    #[test]
    fn reconnecting_replaces_the_reader_the_guarded_press_leaves_alone() {
        let (mut runtime, _clock) = Runtime::stepped();
        let (transport, peer) = aoko_protocol::transport::memory::duplex_open();
        runtime.attach_ingest(transport);
        wait_for_the_reader(&runtime);

        // The state a press arrives in: a reader with an open transport that has not been told
        // about a bridge yet, so the store is not connected.
        runtime.controller().store().set_connected(false);

        runtime.connect_bridge();
        assert!(
            runtime.ingest.as_ref().is_some_and(Ingest::dial_is_live),
            "the guarded press must not replace a reader that is still working"
        );

        runtime.reconnect_bridge();
        assert!(
            !runtime.ingest.as_ref().is_some_and(Ingest::dial_is_live),
            "the post-inject press replaces it: a test build's reader has no worker"
        );
        assert_eq!(
            runtime.link_failure(),
            None,
            "the replacement attempt starts unanswered, not failed"
        );

        peer.close();
    }
}
