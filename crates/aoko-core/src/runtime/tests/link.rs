use crate::app::AppController;
use crate::loops::LoopSense;
use crate::runtime::ingest::LinkFailure;
use crate::runtime::sense::ControllerSense;
use crate::runtime::Runtime;
use crate::runtime::CONNECT_DEADLINE_MS;
use aoko_protocol::capabilities::BridgeCapabilities;
use aoko_protocol::profile::Profile;
use std::sync::Arc;
use std::sync::RwLock;
use std::time::Duration;
use std::time::Instant;

/// A runtime a test builds must not touch the network, and must say so rather than
/// waiting on a dial.
///
/// The structural half is the decisive one: `ingest` is `None`, so no reader thread
/// exists that could connect later, and `connect_bridge` is the only thing that
/// starts one — the shipped path, never this constructor. The elapsed bound is the
/// only way to observe "does not block" directly: on a machine with a bridge, a
/// synchronous dial would succeed, and on one without it, a refused connect could
/// still stall a loaded loopback stack. Two seconds is far above either.
#[test]
fn a_headless_runtime_opens_no_socket() {
    let started = Instant::now();
    let runtime = Runtime::headless();
    let status = runtime.ingest_status();

    assert!(runtime.ingest.is_none(), "headless builds no bridge reader");
    assert!(!status.connected, "nothing connected, nothing claimed");
    assert_eq!(status.state_age, None, "no frame has arrived");
    assert!(!status.fresh, "a state that does not exist is not fresh");
    assert!(
        started.elapsed() < Duration::from_secs(2),
        "constructing a runtime must not dial"
    );
}

/// The status is the store's own truth, and freshness is measured from the frame's
/// arrival instant rather than from when the question is asked.
#[test]
fn status_reports_what_the_store_holds() {
    use aoko_protocol::state::GameState;

    let runtime = Runtime::headless();
    let store = runtime.controller().store();

    store.set_connected(true);
    // Stamped in the future, so the age saturates to zero: the fresh branch is then a
    // fact rather than a race against the 300 ms window.
    store.publish(
        GameState::default(),
        Instant::now() + Duration::from_secs(1),
    );

    let status = runtime.ingest_status();
    assert!(status.connected);
    assert_eq!(status.state_age, Some(Duration::ZERO));
    assert!(status.fresh);

    // A second in the past is outside the window whatever the scheduler does.
    store.publish(
        GameState::default(),
        Instant::now() - Duration::from_secs(1),
    );

    let status = runtime.ingest_status();
    assert!(
        status
            .state_age
            .is_some_and(|age| age >= Duration::from_secs(1)),
        "the age is measured from the publish instant"
    );
    assert!(!status.fresh, "an old frame is stale by definition");
}

/// A dial nobody answers becomes a failure at the deadline, on the injected clock.
///
/// This is the state `Connecting` had no exit from: the worker blocks in `connect`
/// (`aoko-platform/src/tcp.rs:90-92` dials without a timeout), the store never says connected,
/// and nothing else would ever change the panel. The deadline is [`Runtime::now_ms`], so the
/// test advances a step clock instead of sleeping three seconds — and the retry half is
/// asserted too, because a failure a user cannot act on is the same defect wearing a line.
#[test]
fn an_unanswered_dial_fails_at_its_deadline_and_can_be_retried() {
    let (mut runtime, clock) = Runtime::stepped();
    assert_eq!(runtime.link_failure(), None, "nothing has been dialled yet");

    runtime.connect_bridge();
    assert_eq!(
        runtime.link_failure(),
        None,
        "a fresh attempt is a dial in flight, not a failure"
    );

    clock.advance(Duration::from_millis(CONNECT_DEADLINE_MS as u64 - 1));
    assert_eq!(
        runtime.link_failure(),
        None,
        "one millisecond short of the deadline the dial is still whatever it is"
    );

    clock.advance(Duration::from_millis(1));
    assert_eq!(
        runtime.link_failure(),
        Some(LinkFailure::ConnectFailed {
            port: aoko_protocol::BRIDGE_PORT
        }),
        "at the deadline an unanswered dial is a failure with the endpoint in it"
    );

    runtime.connect_bridge();
    assert_eq!(
        runtime.link_failure(),
        None,
        "the press after a failure dials again and restarts the deadline"
    );
}

/// A link the store reports as up is never a failure, however old the attempt is.
///
/// The deadline is what to say about a dial *nobody answered*; a link that answered is not
/// that, so the store's `connected` wins over the clock. Without this ordering an attempt that
/// took longer than the deadline to come up would flip to "could not connect" the moment it
/// succeeded.
#[test]
fn a_connected_link_is_never_a_failure_however_old_the_attempt() {
    let (mut runtime, clock) = Runtime::stepped();
    runtime.connect_bridge();

    runtime.controller().store().set_connected(true);
    clock.advance(Duration::from_millis(CONNECT_DEADLINE_MS as u64 + 1));

    assert_eq!(
        runtime.link_failure(),
        None,
        "an attempt that answered is not a dial nobody answered"
    );
}

/// A link the reader is re-dialling is painted, and a press still replaces that reader.
///
/// The report answers for the round in flight, so the panel says the reader is reconnecting
/// rather than repeating the drop; the press after it dials again, because an attempt that is
/// re-dialling has nothing left to say about the link the press wants back.
#[test]
fn a_redialling_link_reports_the_wait_and_stays_retryable() {
    let (mut runtime, _clock) = Runtime::stepped();
    runtime.connect_bridge();

    runtime.link_report.publish(LinkFailure::Reconnecting);

    assert_eq!(
        runtime.link_failure(),
        Some(LinkFailure::Reconnecting),
        "the reader's own answer is the one the panel paints"
    );

    runtime.connect_bridge();
    assert_eq!(
        runtime.link_failure(),
        None,
        "a press after a redial is a fresh attempt, not the reason it replaced"
    );
}

/// The row facts' `supported` source: the bridge's advertised list, not a list of ours.
///
/// The cell starts on the codec's own fallback table, which is what a window opened before
/// the handshake would read, and an empty advertised set supports nothing — there is no
/// second list in this crate to fall back to.
#[test]
fn module_support_reads_the_advertised_cell() {
    let runtime = Runtime::headless();
    assert!(
        runtime.module_supported("autoclicker"),
        "the codec's fallback table advertises autoclicker"
    );
    assert!(
        runtime.module_supported("AutoClicker"),
        "the lookup is the codec's normalised one, so case does not matter"
    );

    *runtime.advertised.write().expect("cell") = BridgeCapabilities::empty();
    assert!(
        !runtime.module_supported("autoclicker"),
        "an empty advertised list supports nothing rather than everything"
    );
}

/// The action half of the same cell: a bridge that narrows `actions` narrows the tabs.
///
/// The fallback table carries all four session actions (`actions::ALL`), which is what lets the
/// Servers and Accounts tabs offer their commands before a handshake; an empty advertised set
/// answers "no" for every one of them, which is the managed `SupportsAction` against a bridge
/// that named none.
#[test]
fn action_support_reads_the_advertised_cell() {
    use aoko_protocol::capabilities::actions;

    let runtime = Runtime::headless();
    assert!(
        runtime.action_supported(actions::SERVER_JOIN),
        "the codec's fallback table advertises the join action"
    );
    assert!(
        runtime.action_supported(actions::ACCOUNT_SET_SESSION),
        "and the session write the Accounts tab sends"
    );

    *runtime.advertised.write().expect("cell") = BridgeCapabilities::empty();
    assert!(
        !runtime.action_supported(actions::SERVER_JOIN),
        "a bridge that advertises nothing supports no action"
    );
}

/// `SupportsModule` answers from the bridge's advertised lists, not from a constant.
///
/// The three assist loops gate on it (`Clicker.cs:2665`, `:2727-2729`, `:2853`), which is
/// why a hardcoded `false` made aim assist, Pixel Party assist and the triggerbot do
/// nothing; the cell is the same one [`Runtime::module_supported`] reads.
#[test]
fn module_support_reads_the_advertised_capabilities_cell() {
    let controller = Arc::new(AppController::default());

    let bare = ControllerSense::new(Arc::clone(&controller), None);
    assert!(
        !bare.supports_module("aimassist"),
        "no cell, nothing advertised, nothing supported"
    );
    assert!(!bare.supports_state_field("pixelpartyyawdelta"));

    let cell = Arc::new(RwLock::new(BridgeCapabilities::for_version_fallback(None)));
    let sense =
        ControllerSense::new(Arc::clone(&controller), None).with_advertised(Arc::clone(&cell));

    assert!(
        sense.supports_module("aimassist"),
        "the codec's fallback table is what a pre-handshake question gets"
    );
    assert!(
        sense.supports_module("AIMASSIST"),
        "the lookup normalises case, like `BridgeCapabilities`"
    );
    assert!(
        sense.supports_state_field("pixelpartyyawdelta"),
        "Pixel Party assist gates on its state field too"
    );

    *cell.write().expect("cell") = BridgeCapabilities::empty();
    assert!(
        !sense.supports_module("aimassist"),
        "a bridge that advertises nothing supports nothing rather than everything"
    );
}

// ---- GTB helper -----------------------------------------------------------------

/// A capabilities frame that arrives over an attached transport has to land in the cell
/// `Runtime::setting_supported` reads, or the Settings card's reload-mappings press can
/// never see the bridge agree to it.
#[test]
fn an_attached_capabilities_frame_reaches_the_setting_cell() {
    let mut runtime = Runtime::headless();
    let (transport, peer) = aoko_protocol::transport::memory::duplex_open();
    peer.feed(b"{\"type\":\"capabilities\",\"settings\":[\"reloadMappingsNonce\"]}\n");
    runtime.attach_ingest(transport);

    let deadline = Instant::now() + Duration::from_secs(5);
    while !runtime.setting_supported("reloadMappingsNonce") {
        assert!(Instant::now() < deadline, "the cell never filled");
        std::thread::sleep(Duration::from_millis(2));
    }
}

/// The resolved client version is what the pre-handshake capability answer is built from.
///
/// This is the 26.3 report: `triggerbot` and `autototem` (the only two ids the modern bridge adds
/// to the legacy list) showed as "not supported by the attached bridge" and could not be switched
/// on, while `bridge_261.dll` advertises both. The cause was not the bridge and not the catalog —
/// it was that the version the host resolved for the injection never reached this crate, so every
/// gate before the handshake read the codec's hardcoded `1.8.9` table, and the window caches that
/// answer in `bootstrap.modules[].supported` until the user acts.
///
/// Managed did both halves in `GameStateClient.InjectAsync`: the fallback from the resolved
/// version (`:275`) and `InjectedVersion` once the link answered (`:294`).
#[test]
fn the_resolved_client_version_seeds_the_pre_handshake_capability_answer() {
    let runtime = Runtime::headless();
    assert_eq!(
        runtime.controller().store().version(),
        None,
        "nothing has resolved a version yet"
    );
    assert!(
        !runtime.module_supported("triggerbot"),
        "the unknown-client default is the legacy table, which has no triggerbot"
    );

    runtime.set_client_version(Some("26.3"));
    assert_eq!(
        runtime.controller().store().version().as_deref(),
        Some("26.3"),
        "the version is what the panel shows beside the link"
    );
    for id in ["triggerbot", "autototem"] {
        assert!(
            runtime.module_supported(id),
            "{id} is on the 26.3 bridge's advertised list"
        );
    }
    assert!(
        !runtime.controller().ui_snapshot(Instant::now()).injected,
        "a resolved version is not a link: injection is the reader's answer"
    );

    // A legacy client is the other direction, and it has to narrow again rather than stay modern.
    runtime.set_client_version(Some("1.8.9"));
    assert!(!runtime.module_supported("triggerbot"));
    assert!(runtime.module_supported("aimassist"));
}

/// Re-selecting the app that is already connected keeps the table its bridge negotiated.
///
/// The picker's press calls `Runtime::set_injected_target` even when the process it selected is the
/// one it is already talking to, and `Runtime::reconnect_bridge` underneath it leaves a live link
/// alone — so the bridge never re-sends the `capabilities` frame a version seed would overwrite.
/// Seeding there therefore removed exactly what the running bridge had just claimed: on a 26.x
/// client `triggerbot` and `autototem` went back to "not supported by the attached bridge", a
/// modern bridge's Reload Mappings went with them, and nothing short of a reconnect brought the
/// real answer back. The seed belongs to the pre-handshake window, which this leaves intact.
#[test]
fn reselecting_the_connected_target_keeps_its_negotiated_capabilities() {
    let mut runtime = Runtime::headless();
    let (transport, peer) = aoko_protocol::transport::memory::duplex_open();
    peer.feed(
        b"{\"type\":\"capabilities\",\"modules\":[\"TRIGGERBOT\"],\"settings\":[\"reloadMappingsNonce\"]}\n",
    );
    runtime.attach_ingest(transport);

    let deadline = Instant::now() + Duration::from_secs(5);
    while !runtime.module_supported("triggerbot") {
        assert!(
            Instant::now() < deadline,
            "the reader never adopted the handshake"
        );
        std::thread::sleep(Duration::from_millis(2));
    }
    assert!(
        runtime.setting_supported("reloadMappingsNonce"),
        "the handshake carries the settings half too"
    );

    let store = runtime.controller().store();
    let negotiated = store.capabilities_revision();

    // The press: the same process, and the version its detector read. `1.8.9` is the legacy
    // fallback table, and adopting it here is what grayed the modern surface out.
    runtime.set_injected_target(Some(4242), Some("1.8.9"));

    assert!(
        runtime.module_supported("triggerbot"),
        "the live link's own answer stands: nothing re-dials, so nothing re-sends it"
    );
    assert!(
        runtime.setting_supported("reloadMappingsNonce"),
        "and Reload Mappings stays offered"
    );
    assert_eq!(
        store.capabilities_revision(),
        negotiated,
        "nothing was re-seeded, so the window has nothing to refetch"
    );
    assert_eq!(
        store.version().as_deref(),
        Some("1.8.9"),
        "the version the press carried is still the version the panel shows"
    );

    peer.close();
}

/// Waits until the attached reader has adopted a negotiated capability table and published
/// the revision that follows its masking pass.
fn wait_for_negotiated(runtime: &Runtime, revision_before: u64) {
    let deadline = Instant::now() + Duration::from_secs(5);
    let store = runtime.controller().store();
    while !(store.capabilities_negotiated()
        && store.capabilities_revision() >= revision_before.saturating_add(2))
    {
        assert!(
            Instant::now() < deadline,
            "the reader never adopted the handshake"
        );
        std::thread::sleep(Duration::from_millis(2));
    }
}

/// The unknown-version startup seed must not drop saved modern-only switches; a modern
/// handshake keeps them on.
#[test]
fn saved_modern_only_switches_survive_an_unknown_version_until_a_modern_handshake() {
    let controller = Arc::new(AppController::default());
    let mut profile = Profile::default();
    profile.dev_mode = true;
    profile.auto_totem_enabled = true;
    profile.auto_mace_enabled = true;
    profile.auto_crystal_enabled = true;
    profile.anchor_aura_enabled = true;
    profile.triggerbot_enabled = true;
    controller.replace_profile(profile);

    let mut runtime = Runtime::new(Arc::clone(&controller));
    let modern_only = [
        "autototem",
        "automace",
        "autocrystal",
        "anchoraura",
        "triggerbot",
    ];
    for id in modern_only {
        assert!(
            runtime.module_enabled(id),
            "{id} must survive unknown-version startup"
        );
    }

    let revision_before = runtime.controller().store().capabilities_revision();
    let (transport, peer) = aoko_protocol::transport::memory::duplex_open();
    peer.feed(
        b"{\"type\":\"capabilities\",\"modules\":[\"TRIGGERBOT\",\"AUTOTOTEM\",\"AUTOMACE\",\"AUTOCRYSTAL\",\"ANCHORAURA\"]}\n",
    );
    runtime.attach_ingest(transport);
    wait_for_negotiated(&runtime, revision_before);

    for id in modern_only {
        assert!(
            runtime.module_enabled(id),
            "{id} must remain on when the modern handshake is negotiated"
        );
    }
    peer.close();
}

/// A negotiated legacy table is authoritative and masks saved modern-only switches.
#[test]
fn a_negotiated_legacy_handshake_masks_saved_modern_only_switches() {
    let controller = Arc::new(AppController::default());
    let mut profile = Profile::default();
    profile.dev_mode = true;
    profile.auto_totem_enabled = true;
    profile.refill_enabled = true;
    controller.replace_profile(profile);

    let mut runtime = Runtime::new(Arc::clone(&controller));
    assert!(runtime.module_enabled("autototem"));
    assert!(runtime.module_enabled("refill"));

    let revision_before = runtime.controller().store().capabilities_revision();
    let (transport, peer) = aoko_protocol::transport::memory::duplex_open();
    peer.feed(b"{\"type\":\"capabilities\",\"modules\":[\"AUTOCLICKER\",\"REFILL\"]}\n");
    runtime.attach_ingest(transport);
    wait_for_negotiated(&runtime, revision_before);

    assert!(
        !runtime.module_enabled("autototem"),
        "a legacy handshake masks a saved modern-only switch"
    );
    assert!(
        runtime.module_enabled("refill"),
        "a supported module stays on"
    );
    peer.close();
}
