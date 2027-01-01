//! The dial, the handshake, the config frame, the command frames, and the re-dial after a
//! drop — over a real socket.

use std::io::Read;
use std::net::Shutdown;
use std::sync::mpsc;
use std::time::Duration;

use super::*;

/// The reader dials the listener, takes the handshake, and publishes the state frame.
#[test]
fn the_reader_dials_the_loopback_bridge_and_publishes_its_state() {
    let bridge = FakeBridge::start();
    let (runtime, _input) = mounted(&bridge, FakeWindows::game());

    bridge.handshake(&["autoclicker", "aimassist"]);
    bridge.state(9.5, true, false);

    wait_until("a live link", || runtime.ingest_status().connected);
    wait_until("a fresh frame", || runtime.ingest_status().fresh);
    wait_until("the advertised module", || {
        runtime.module_supported("autoclicker")
    });
    assert!(
        runtime
            .controller()
            .store()
            .snapshot()
            .is_some_and(|snapshot| (snapshot.state.health - 9.5).abs() < f32::EPSILON),
        "the state frame reached the store"
    );
}

/// The config frame is written once on connect and again on every change, which is what makes
/// a switch flip reach the bridge (`GameStateClient.cs:1265-1345`).
#[test]
fn the_config_frame_reaches_the_bridge_and_follows_a_switch() {
    let bridge = FakeBridge::start();
    let (mut runtime, _input) = mounted(&bridge, FakeWindows::game());
    bridge.handshake(&["autototem"]);

    let first = bridge.wait_for("\"type\":\"config\"");
    assert!(first.contains("\"autoTotemEnabled\":false"), "{first}");

    runtime.set_module_enabled("autototem", true);
    wait_until("the frame to carry the switch", || {
        bridge
            .written("\"autoTotemEnabled\":true")
            .into_iter()
            .next()
            .is_some()
    });
}

/// `accountCommand` and `serverCommand` leave over the socket the reader owns.
#[test]
fn account_and_server_commands_reach_the_socket() {
    let bridge = FakeBridge::start();
    let (runtime, _input) = mounted(&bridge, FakeWindows::game());
    bridge.handshake(&["autoclicker"]);
    wait_until("a live link", || runtime.ingest_status().connected);

    let session =
        runtime.send_account_command(&aoko_protocol::commands::AccountCommand::get_session());
    assert!(session.is_some(), "a live link takes the command");
    let join = runtime.send_server_command("hypixel.net", 25565);
    assert!(join.is_some());

    let account = bridge.wait_for("\"type\":\"accountCommand\"");
    assert!(account.contains("\"action\":\"getSession\""), "{account}");
    let server = bridge.wait_for("\"type\":\"serverCommand\"");
    assert!(server.contains("\"host\":\"hypixel.net\""), "{server}");
    assert!(server.contains("\"port\":25565"), "{server}");
}

/// A command with no link is refused rather than queued: nothing replays an old press into a
/// connection that comes up later.
#[test]
fn a_command_with_no_link_is_refused() {
    let mut runtime = Runtime::headless();
    runtime.install_platform(
        FakeInput::new() as Arc<dyn InputBackend>,
        Some(FakeWindows::game() as Arc<dyn WindowInspector>),
    );
    assert!(runtime
        .send_account_command(&aoko_protocol::commands::AccountCommand::get_session())
        .is_none());
    assert!(runtime.send_server_command("hypixel.net", 25565).is_none());
}

/// The link going away is reported, which is what the loader panel paints.
#[test]
fn a_dropped_link_is_reported() {
    let bridge = FakeBridge::start();
    let (runtime, _input) = mounted(&bridge, FakeWindows::game());
    bridge.handshake(&["autoclicker"]);
    wait_until("a live link", || runtime.ingest_status().connected);

    bridge.drop_link();
    wait_until("the reader to notice", || {
        !runtime.ingest_status().connected
    });
}

/// One `capabilities` frame, the shape `FakeBridge::handshake` sends.
const CAPABILITIES_LINE: &str = "{\"type\":\"capabilities\",\"modules\":[\"autoclicker\"],\
\"settings\":[],\"state\":[],\"actions\":[\"account.getSession\",\"account.setSession\",\
\"account.restoreSession\",\"server.join\"]}";

/// One `state` frame carrying a health value the test can recognise.
const STATE_LINE: &str = "{\"health\":7.5,\"inWorld\":true,\"guiOpen\":false,\"inGame\":true}";

/// Writes one line frame to a bridge-side socket.
fn write_line(mut stream: &TcpStream, line: &str) -> std::io::Result<()> {
    stream.write_all(format!("{line}\n").as_bytes())?;
    stream.flush()
}

/// A dropped link is not the end of the session: the reader re-dials on its own and
/// re-attaches when the bridge answers again — `serve`'s reconnect rounds, one dial a
/// `RECONNECT_DELAY` apart for as long as the reader's handle lives. `FakeBridge` accepts
/// exactly one connection, so this test binds its own listener and answers twice; without
/// it the re-dial half of `serve` had no end-to-end proof at all.
#[test]
fn a_dropped_link_reattaches_when_the_bridge_answers_again() {
    let listener = TcpListener::bind("127.0.0.1:0").expect("bind");
    let address = listener.local_addr().expect("address");
    let (drop_tx, drop_rx) = mpsc::channel::<()>();

    let bridge = std::thread::spawn(move || {
        // First connection: the handshake, then the hang-up the test asks for.
        let (first, _) = listener.accept().expect("accept the first dial");
        write_line(&first, CAPABILITIES_LINE).expect("write handshake");
        drop_rx.recv().expect("the test signals the drop");
        let _ = first.shutdown(Shutdown::Both);

        // The reader's own re-dial, answered with a fresh handshake and a state
        // frame. The state frame is re-sent on every read timeout so the
        // fresh-state wait cannot flake on a loaded runner: a single frame
        // ages past FRESH_STATE_MS during a thread stall even though the link
        // is healthy. The read timeout is what paces the resend, and the loop
        // ends when the host closes the link.
        let (mut second, _) = listener.accept().expect("accept the re-dial");
        second
            .set_read_timeout(Some(Duration::from_millis(100)))
            .expect("read timeout");
        write_line(&second, CAPABILITIES_LINE).expect("write handshake");
        write_line(&second, STATE_LINE).expect("write state");
        let mut buf = [0u8; 512];
        loop {
            match second.read(&mut buf) {
                Ok(0) => break,
                Ok(_) => {}
                Err(error)
                    if error.kind() == std::io::ErrorKind::WouldBlock
                        || error.kind() == std::io::ErrorKind::TimedOut =>
                {
                    if write_line(&second, STATE_LINE).is_err() {
                        break;
                    }
                }
                Err(_) => break,
            }
        }
    });

    let mut runtime = Runtime::headless();
    runtime.install_platform(
        FakeInput::new() as Arc<dyn InputBackend>,
        Some(FakeWindows::game() as Arc<dyn WindowInspector>),
    );
    runtime.connect_bridge_at(address);

    wait_until("the first link", || runtime.ingest_status().connected);
    drop_tx.send(()).expect("signal the drop");
    wait_until("the drop to be noticed", || {
        !runtime.ingest_status().connected
    });
    // The re-dial is the reader's own round, roughly a second after the drop.
    wait_until("the re-dial to re-attach", || {
        runtime.ingest_status().connected
    });
    wait_until("a fresh state on the new link", || {
        runtime.ingest_status().fresh
    });
    assert!(
        runtime
            .controller()
            .store()
            .snapshot()
            .is_some_and(|snapshot| (snapshot.state.health - 7.5).abs() < f32::EPSILON),
        "the state frame reached the store over the re-attached link"
    );

    // Dropping the runtime stops the reader, which closes the link and ends the bridge thread.
    drop(runtime);
    bridge.join().expect("the bridge thread ends with the host");
}

/// The dial deadline is the runtime's, so a listener that never answers is reported instead of
/// leaving the panel on `Connecting...` for the life of the process.
#[test]
fn an_unanswered_dial_reports_its_reason() {
    let mut runtime = Runtime::headless();
    // Port 0 refuses immediately on every platform. A bound-then-dropped ephemeral port waits
    // ~2 s per attempt on Windows for the refused SYN before reporting, which pushes thirty
    // retries past the wait deadline; this keeps the test about the report, not the OS's connect
    // retry timer.
    let address = std::net::SocketAddr::from(([127, 0, 0, 1], 0));

    runtime.connect_bridge_at(address);
    wait_until("the failure report", || runtime.link_failure().is_some());
    let failure = runtime.link_failure().expect("a reason");
    assert!(
        matches!(
            failure,
            aoko_core::runtime::ingest::LinkFailure::ConnectFailed { .. }
        ),
        "{failure:?}"
    );
    std::thread::sleep(Duration::from_millis(10));
}
