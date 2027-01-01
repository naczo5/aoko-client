use super::*;
use crate::app::AppController;
use crate::runtime::commands::CommandSender;
use crate::runtime::ingest::Ingest;
use crate::runtime::ingest::LinkFailure;
use crate::runtime::ingest::LinkReport;
use aoko_protocol::transport::memory;
use aoko_protocol::transport::LineBuf;
use aoko_protocol::transport::RecvOutcome;
use aoko_protocol::transport::Transport;
use aoko_protocol::transport::TransportError;
use std::sync::atomic::AtomicBool;
use std::sync::Arc;
use std::time::Duration;
use std::time::Instant;

/// The proof this slice has to make: two lines fed by the peer arrive as one decoded
/// state in the controller's store, and the link reads connected while it is up.
///
/// The first line is a complete frame (screen name, health, world); the second is a
/// patch carrying only health and the action bar. The final state therefore proves
/// *both* lines were decoded and applied: dropping either one loses a field the
/// assertions check.
#[test]
fn two_frames_reach_the_store_and_the_link_reads_connected() {
    let controller = Arc::new(AppController::default());
    let gate = Gate::new();
    let (transport, peer) = memory::duplex();

    peer.feed(b"{\"screenName\":\"Arena\",\"health\":20.0,\"inWorld\":true}\n");
    peer.feed(b"{\"partial\":true,\"health\":7.5,\"actionBar\":\"frame two\"}\n");

    let report = LinkReport::new();
    let ingest = Ingest::attach(
        HeldTransport {
            inner: transport,
            gate: Arc::clone(&gate),
        },
        Arc::clone(&controller),
        advertised_cell(),
        report.clone(),
        CommandSender::new(),
    );

    let state = wait_for_state(&controller, |state| state.health == 7.5);

    assert_eq!(
        state.screen_name, "Arena",
        "the complete frame's fields survive the patch"
    );
    assert_eq!(
        state.action_bar, "frame two",
        "the patch reached the decoder"
    );
    assert!(state.in_world, "the complete frame's flags survive");
    assert!(
        state.is_connected,
        "the decoder marks a state as arriving on a live link"
    );

    assert!(
        controller.store().is_connected(),
        "a live reader means connected"
    );
    assert!(
        controller.store().age(Instant::now()).is_some(),
        "the snapshot records when it arrived"
    );

    gate.release();
    ingest.join();

    assert!(
        !controller.store().is_connected(),
        "end of stream disconnects the link"
    );
    assert_eq!(
        report.read(),
        Some(LinkFailure::Disconnected),
        "and the reader published why, which is the half `connected` cannot say"
    );
    assert_eq!(
        controller
            .store()
            .snapshot()
            .map(|snapshot| snapshot.state.health),
        Some(7.5),
        "the last decoded state survives the disconnect"
    );
}

/// A link that came up marks the session injected, and a link that ends keeps it.
///
/// `StateStore::injected` is `GameStateClient.IsInjected`, and it is the first half of the right
/// clicker's "only when holding block" guard
/// (`Clicker.cs:3183-3191`: `IsInjected && (!IsConnected || !HoldingBlock)`). Nothing wrote it
/// before, so the guard read `false` on every session and failed open — the right clicker fired
/// while a bow was held, which is the smoke-test report. The second half is why the flag survives
/// the disconnect: managed cleared it only in `Disconnect`/`DisconnectAsync` (`:700`, `:727`), so a
/// reader that lost its socket mid-session must keep the guard *refusing* rather than hand it back
/// to the fail-open path.
#[test]
fn a_live_link_marks_the_session_injected_and_a_drop_keeps_it() {
    let controller = Arc::new(AppController::default());
    assert!(
        !controller.store().is_injected(),
        "nothing is attached yet, which is the managed default"
    );

    let gate = Gate::new();
    let (transport, peer) = memory::duplex();
    peer.feed(b"{\"screenName\":\"Arena\",\"health\":20.0,\"inWorld\":true}\n");

    let ingest = Ingest::attach(
        HeldTransport {
            inner: transport,
            gate: Arc::clone(&gate),
        },
        Arc::clone(&controller),
        advertised_cell(),
        LinkReport::new(),
        CommandSender::new(),
    );

    let _ = wait_for_state(&controller, |state| state.health == 20.0);
    assert!(
        controller.store().is_injected(),
        "a link that came up is what the managed injection answered"
    );

    gate.release();
    ingest.join();

    assert!(!controller.store().is_connected(), "the link is down");
    assert!(
        controller.store().is_injected(),
        "and the session is still an injected one, so the guard keeps refusing"
    );
}

/// A session ends when a live link is gone *and* nothing answers the redial — not before.
///
/// The flag used to latch: `set_injected(true)` on the link's first frame was the only write in the
/// whole crate, so once a game had been injected into, exiting it left the right clicker refusing
/// (`IsInjected && (!IsConnected || !HoldingBlock)`) and Discord RPC publishing "Injected" for the
/// rest of the process. The two halves this pins are the rule that separates the cases: a read drop
/// keeps the flag, because the reader keeps retrying and the guard must keep refusing, and the dial
/// round that finds no listener after a live link clears it, because that is the game process
/// exiting rather than a socket that hiccuped.
#[test]
fn a_dropped_link_keeps_the_session_and_an_ended_one_clears_it() {
    let controller = Arc::new(AppController::default());
    let gate = Gate::new();
    let (transport, peer) = memory::duplex();
    peer.feed(b"{\"screenName\":\"Arena\",\"health\":20.0,\"inWorld\":true}\n");

    let ingest = Ingest::attach(
        HeldTransport {
            inner: transport,
            gate: Arc::clone(&gate),
        },
        Arc::clone(&controller),
        advertised_cell(),
        LinkReport::new(),
        CommandSender::new(),
    );

    let _ = wait_for_state(&controller, |state| state.health == 20.0);
    assert!(
        controller.store().is_injected(),
        "a link that came up is an injected session"
    );

    // The transient half: the peer goes away and the reader ends on its own, which is a drop and
    // not the end of the session.
    gate.release();
    ingest.join();
    assert!(!controller.store().is_connected(), "the link is down");
    assert!(
        controller.store().is_injected(),
        "a drop keeps the session, so the right clicker's guard keeps refusing"
    );

    // The other half: the round that follows a live link found no listener, which is the game
    // exiting. `Runtime::panic` is the second writer, and it is the same transition.
    session_ended(&controller);
    assert!(
        !controller.store().is_injected(),
        "the session ended with the link, so nothing is left claiming an attached bridge"
    );
}

/// A frame is stamped with the generation captured when its connection started, not with
/// whatever generation is live at publish time.
///
/// A replaced reader whose read was already in flight can publish after a later
/// connect/disconnect transition; stamping at publish time would make its stale frame look
/// like it came from the new connection.
#[test]
fn a_frame_keeps_the_generation_captured_when_its_connection_started() {
    let controller = Arc::new(AppController::default());
    let (peer, closed, ingest, _advertised) = connect_with_cell(&controller);
    // The initial config frame is written after the reader captured its generation.
    wait_for_lines(&peer, 1);

    let store = controller.store();
    let captured = store.connection_generation();
    assert!(store.is_connected());

    // A later connection transition advances the live generation.
    store.set_connected(false);
    store.set_connected(true);
    let live = store.connection_generation();
    assert_ne!(captured, live);

    peer.feed(b"{\"screenName\":\"Arena\",\"health\":9.0,\"inWorld\":true}\n");
    let _ = wait_for_state(&controller, |state| {
        (state.health - 9.0).abs() < f32::EPSILON
    });

    let (snapshot, generation) = store.snapshot_with_generation().expect("published state");
    assert!((snapshot.state.health - 9.0).abs() < f32::EPSILON);
    assert_eq!(
        generation, captured,
        "the frame carries the generation captured at connection start"
    );
    assert_eq!(snapshot.generation, captured);
    assert_ne!(generation, live);
    assert!(!store.snapshot_matches_connection_generation());

    closed.store(true, Ordering::SeqCst);
    ingest.join();
}

// ---- the config frame ------------------------------------------------------------

/// A bridge that is not listening yet is dialled again rather than given up on.
///
/// This is the regression that mattered: one dial issued from the press that injected the
/// bridge lost the race with the bridge's own `bind`, and nothing retried, so the app stayed
/// attached to nothing for the rest of the session and every state-driven control (aim assist,
/// chest stealer, the HUD layout send) behaved as if the game were dead.
#[test]
fn a_bridge_that_refuses_twice_is_still_dialled() {
    let stop = AtomicBool::new(false);
    let mut dials = 0u32;

    let connected = dial_with_retries(
        || {
            dials += 1;
            if dials < 3 {
                Err(TransportError::Closed)
            } else {
                Ok(dials)
            }
        },
        &stop,
        30,
        Duration::ZERO,
    );

    assert_eq!(
        connected,
        Some(3),
        "the attempt that answered is the one returned"
    );
    assert_eq!(dials, 3, "two refusals and then the success, in that order");
}

/// An exhausted window answers `None` after exactly `attempts` dials, so a bridge that is
/// never coming costs a bounded number of syscalls and then one published failure.
#[test]
fn an_exhausted_dial_window_stops_at_the_last_attempt() {
    let stop = AtomicBool::new(false);
    let mut dials = 0u32;

    let connected: Option<u32> = dial_with_retries(
        || {
            dials += 1;
            Err(TransportError::Closed)
        },
        &stop,
        4,
        Duration::ZERO,
    );

    assert_eq!(connected, None);
    assert_eq!(dials, 4, "one dial per attempt and not one more");
}

/// A reader that was replaced dials nothing at all, which is what keeps the replacement's
/// answer the only one published: `Runtime` shares one `LinkReport` across attempts.
#[test]
fn a_raised_stop_is_read_before_the_first_dial() {
    let stop = AtomicBool::new(true);
    let mut dials = 0u32;

    let connected: Option<u32> = dial_with_retries(
        || {
            dials += 1;
            Ok(dials)
        },
        &stop,
        30,
        Duration::ZERO,
    );

    assert_eq!(connected, None);
    assert_eq!(
        dials, 0,
        "a stopped reader must not race the one that replaced it"
    );
}

// ---- the transport diagnostics ------------------------------------------------------

/// The counting transport reports the bytes of the frame it read, and a `take` drains them.
///
/// This is the number `AOKO_PERF_DIAGNOSTICS` prints as `chars=`/`inbound=`, and before this
/// wrapper it was never taken: `TransportClient::pump` returns a decoded frame and keeps its
/// line buffer private, so nothing in the shipped path ever called `record_inbound` and the
/// summary had no window to print.
#[test]
fn the_counted_transport_reports_the_bytes_it_read() {
    let (transport, peer) = memory::duplex();
    let count = ByteCount::default();
    let mut counted = Counted {
        inner: transport,
        bytes_read: Arc::clone(&count.0),
    };

    peer.feed(b"{\"a\":1}\n");
    let mut line = LineBuf::new();
    assert_eq!(
        counted.recv_line(&mut line).expect("read the frame"),
        RecvOutcome::Line
    );

    assert_eq!(
        line.as_str_lossy(),
        "{\"a\":1}",
        "the frame itself is unchanged"
    );
    assert_eq!(count.take(), 7, "seven bytes, the terminator stripped");
    assert_eq!(count.take(), 0, "a take leaves the counter at zero");
}

// ---- the inbound HUD layout ---------------------------------------------------------
