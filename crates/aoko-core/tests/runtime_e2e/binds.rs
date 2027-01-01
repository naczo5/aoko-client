//! Keybind and action-bind dispatch over the wired runtime, and the stop paths.

use std::time::Duration;

use super::*;

#[test]
fn clutch_toggle_sends_the_selected_rescue_settings() {
    let bridge = FakeBridge::start();
    let (mut runtime, input) = mounted(&bridge, FakeWindows::game());
    bridge.handshake(&["clutch"]);
    bridge.state(20.0, true, false);
    wait_until("clutch support", || runtime.module_supported("clutch"));
    runtime.controller().update_profile(|profile| {
        profile.module_keys.insert("clutch".to_owned(), 0x4B);
        profile.clutch_min_drop = 5;
        profile.clutch_auto_select = false;
        profile.clutch_restore_look = false;
        profile.clutch_damage_only = true;
        true
    });
    input.press(Key::Char('k'));
    assert_eq!(runtime.poll_module_keys(), 1);
    let frame = bridge.wait_for("\"clutchEnabled\":true");
    assert!(frame.contains("\"clutchMinDrop\":5"));
    assert!(frame.contains("\"clutchAutoSelect\":false"));
    assert!(frame.contains("\"clutchRestoreLook\":false"));
    assert!(frame.contains("\"clutchDamageOnly\":true"));
    assert!(frame.contains("\"keybindClutch\":75"));
}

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

/// The Block In action key mirrors Throwpot: one `blockIn` press frame over the socket and no
/// release frame.
#[test]
fn the_block_in_action_key_reaches_the_socket() {
    let bridge = FakeBridge::start();
    let (mut runtime, input) = mounted(&bridge, FakeWindows::game());
    bridge.handshake(&["blockin"]);
    bridge.state(20.0, true, false);
    wait_until("the bridge to advertise blockin", || {
        runtime.module_supported("blockin")
    });
    wait_until("the state frame to reach the store", || {
        runtime
            .controller()
            .store()
            .snapshot()
            .is_some_and(|snapshot| snapshot.state.in_world)
    });
    runtime.controller().update_profile(|profile| {
        profile.block_in_action_key = 0x42;
        true
    });
    runtime.set_module_enabled("blockin", true);

    input.push(InputEvent::KeyDown(Key::Char('b')));
    assert_eq!(runtime.poll_module_keys(), 1, "one press, one action frame");
    let press = bridge.wait_for("\"action\":\"blockIn\"");
    assert!(press.contains("\"type\":\"moduleAction\""), "{press}");
    assert!(press.contains("\"phase\":\"press\""), "{press}");
    assert!(press.contains("\"enabled\":true"), "{press}");
    assert!(press.contains("\"requestId\":1"), "{press}");
    assert_eq!(bridge.written("\"action\":\"blockIn\"").len(), 1);

    input.push(InputEvent::KeyUp(Key::Char('b')));
    assert_eq!(runtime.poll_module_keys(), 0, "the release sends no frame");
    assert_eq!(bridge.written("\"action\":\"blockIn\"").len(), 1);
}

#[test]
fn the_clutch_hold_key_sends_press_and_release() {
    let bridge = FakeBridge::start();
    let (mut runtime, input) = mounted(&bridge, FakeWindows::game());
    bridge.handshake(&["clutch"]);
    bridge.state(20.0, true, false);
    wait_until("the bridge to advertise clutch", || {
        runtime.module_supported("clutch")
    });
    wait_until("the state frame to reach the store", || {
        runtime
            .controller()
            .store()
            .snapshot()
            .is_some_and(|snapshot| snapshot.state.in_world)
    });
    runtime.controller().update_profile(|profile| {
        profile.clutch_action_key = 0x43;
        true
    });
    runtime.set_module_enabled("clutch", true);

    input.push(InputEvent::KeyDown(Key::Char('c')));
    assert_eq!(runtime.poll_module_keys(), 1);
    let press = bridge.wait_for("\"action\":\"clutch\"");
    assert!(press.contains("\"phase\":\"press\""), "{press}");
    assert!(press.contains("\"enabled\":true"), "{press}");

    runtime.set_module_enabled("clutch", false);
    input.push(InputEvent::KeyUp(Key::Char('c')));
    assert_eq!(runtime.poll_module_keys(), 1);
    let release = bridge.wait_for("\"phase\":\"release\"");
    assert!(release.contains("\"action\":\"clutch\""), "{release}");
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
