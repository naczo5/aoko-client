//! Keybind and action-bind dispatch over the wired runtime, and the stop paths.

use std::time::Duration;

use super::*;

/// A module key toggles its switch once per physical press, through the hook queue.
#[test]
fn a_bound_key_toggles_its_module_over_the_wire() {
    let bridge = FakeBridge::start();
    let (mut runtime, input) = mounted(&bridge, FakeWindows::game());
    bridge.handshake(&["autototem"]);
    bridge.state(20.0, true, false);
    wait_until("the bridge to advertise autototem", || {
        runtime.module_supported("autototem")
    });
    runtime.controller().update_profile(|profile| {
        profile.module_keys.insert("autototem".to_owned(), 0x4B);
        true
    });

    input.press(Key::Char('k'));
    assert_eq!(runtime.poll_module_keys(), 1, "one press, one toggle");
    assert!(runtime.module_enabled("autototem"));
    bridge.wait_for("\"autoTotemEnabled\":true");

    input.press(Key::Char('k'));
    assert_eq!(
        runtime.poll_module_keys(),
        1,
        "the second press toggles back"
    );
    assert!(!runtime.module_enabled("autototem"));
}

/// The AutoRod action key sends its press and release over the socket, which is the bind Phase 0
/// found `UNWIRED`; this is the same path the shipped binary takes.
#[test]
fn the_auto_rod_action_key_reaches_the_socket() {
    let bridge = FakeBridge::start();
    let (mut runtime, input) = mounted(&bridge, FakeWindows::game());
    bridge.handshake(&["autorod"]);
    bridge.state(20.0, true, false);
    wait_until("the bridge to advertise autorod", || {
        runtime.module_supported("autorod")
    });
    // The action gates read the world fact off the state frame, which is the line after the
    // handshake on the same socket: a press before it lands is a press with no world yet.
    wait_until("the state frame to reach the store", || {
        runtime
            .controller()
            .store()
            .snapshot()
            .is_some_and(|snapshot| snapshot.state.in_world)
    });
    runtime.controller().update_profile(|profile| {
        profile.auto_rod_action_key = 0x52;
        true
    });
    // The card's toggle, not the profile's saved copy: the gate reads the live switch, and a
    // profile boolean left `false` used to make this press do nothing.
    runtime.set_module_enabled("autorod", true);

    input.push(InputEvent::KeyDown(Key::Char('r')));
    runtime.poll_module_keys();
    let press = bridge.wait_for("\"action\":\"autoRod\"");
    assert!(press.contains("\"phase\":\"press\""), "{press}");

    input.push(InputEvent::KeyUp(Key::Char('r')));
    runtime.poll_module_keys();
    let release = bridge.wait_for("\"phase\":\"release\"");
    assert!(release.contains("\"action\":\"autoRod\""), "{release}");
}

/// The panic key — a module key with no `EnabledFlag` — runs the reset and asks for the close.
#[test]
fn the_panic_key_stops_the_session() {
    let bridge = FakeBridge::start();
    let (mut runtime, input) = mounted(&bridge, FakeWindows::game());
    bridge.handshake(&["autoclicker"]);
    bridge.state(20.0, true, false);
    runtime.controller().update_profile(|profile| {
        profile.module_keys.insert("panic".to_owned(), 0x50);
        true
    });
    runtime.set_module_enabled("autoclicker", true);

    input.press(Key::Char('p'));
    assert_eq!(runtime.poll_module_keys(), 1, "the panic press moved state");
    assert!(runtime.take_panic_request(), "the shell closes on this");
    assert_eq!(runtime.loop_names().len(), 0, "the session ended");
}

/// A key with no bind toggles nothing and repaints nothing, however often it is pressed.
#[test]
fn an_unbound_key_changes_nothing() {
    let bridge = FakeBridge::start();
    let (mut runtime, input) = mounted(&bridge, FakeWindows::game());
    bridge.handshake(&["autoclicker"]);
    bridge.state(20.0, true, false);

    input.press(Key::Char('z'));
    assert_eq!(runtime.poll_module_keys(), 0);
    assert_eq!(runtime.enabled_count(), 0);
    std::thread::sleep(Duration::from_millis(20));
}
