//! The dial, the handshake, the config frame, and the command frames — over a real socket.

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

/// The dial deadline is the runtime's, so a listener that never answers is reported instead of
/// leaving the panel on `Connecting...` for the life of the process.
#[test]
fn an_unanswered_dial_reports_its_reason() {
    let mut runtime = Runtime::headless();
    // A port nothing listens on: `connect` refuses immediately, which is the same shape the
    // reader reports for a bridge that is not running yet.
    let listener = std::net::TcpListener::bind("127.0.0.1:0").expect("bind");
    let address = listener.local_addr().expect("address");
    drop(listener);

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
