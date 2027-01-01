//! Each loop-driving module: nothing while disarmed, its real trigger starts it, and it stops.
//!
//! The click engines are the two bodies whose output is directly observable through the input
//! backend (a synthesised click is one `InputBackend::click`), so they carry the positive cases.
//! Every other body's *silence* is asserted the same way: with nothing enabled and the buttons
//! held, the whole bundle synthesises nothing at all.

use std::time::Duration;

use super::*;

/// One settled window, so a test reads the stream after it has had time to start or stop.
fn settle() {
    std::thread::sleep(Duration::from_millis(250));
}

/// Disarmed: holding the button synthesises nothing.
#[test]
fn the_clicker_does_nothing_while_disarmed() {
    let bridge = FakeBridge::start();
    let (runtime, input) = mounted(&bridge, FakeWindows::game());
    bridge.handshake(&["autoclicker", "rightclick"]);
    bridge.state(20.0, true, false);

    input.hold_left(true);
    input.hold_right(true);
    settle();

    assert_eq!(
        input.click_count(),
        0,
        "a disarmed session synthesised a click"
    );
    assert_eq!(runtime.loop_names().len(), 0, "no body is running");
}

/// Armed and held: the left stream runs; released: it stops within one interval.
#[test]
fn the_left_clicker_starts_on_a_held_button_and_stops_on_release() {
    let bridge = FakeBridge::start();
    let (mut runtime, input) = mounted(&bridge, FakeWindows::game());
    bridge.handshake(&["autoclicker"]);
    bridge.state(20.0, true, false);
    runtime.set_module_enabled("autoclicker", true);
    assert!(
        runtime.loop_names().contains(&"click-left"),
        "the bundle carries the left body: {:?}",
        runtime.loop_names()
    );

    input.hold_left(true);
    wait_until("the stream to click", || input.click_count() > 0);

    input.hold_left(false);
    settle();
    let after_release = input.click_count();
    settle();
    assert_eq!(
        input.click_count(),
        after_release,
        "the stream kept clicking after the release"
    );
}

/// A menu is not gameplay: the stream parks while a screen is open and resumes after it closes.
#[test]
fn an_open_menu_parks_the_clicker_and_closing_it_resumes() {
    let bridge = FakeBridge::start();
    let (mut runtime, input) = mounted(&bridge, FakeWindows::game_with_cursor());
    bridge.handshake(&["autoclicker"]);
    bridge.state(20.0, true, false);
    runtime.set_module_enabled("autoclicker", true);
    input.hold_left(true);
    wait_until("the stream to click", || input.click_count() > 0);

    bridge.state(20.0, true, true);
    wait_until("the menu to reach the store", || {
        runtime
            .controller()
            .store()
            .snapshot()
            .is_some_and(|snapshot| snapshot.state.gui_open)
    });
    settle();
    let parked = input.click_count();
    settle();
    assert_eq!(input.click_count(), parked, "a click landed in a menu");

    bridge.state(20.0, true, false);
    settle();
    wait_until("the stream to resume", || input.click_count() > parked);
}

/// Switching the module off stops the body, which is the switch-inside-the-loop rule.
#[test]
fn switching_the_clicker_off_stops_the_stream() {
    let bridge = FakeBridge::start();
    let (mut runtime, input) = mounted(&bridge, FakeWindows::game());
    bridge.handshake(&["autoclicker"]);
    bridge.state(20.0, true, false);
    runtime.set_module_enabled("autoclicker", true);
    input.hold_left(true);
    wait_until("the stream to click", || input.click_count() > 0);

    runtime.set_module_enabled("autoclicker", false);
    assert_eq!(runtime.loop_names().len(), 0, "the bundle stopped");
    settle();
    let stopped = input.click_count();
    settle();
    assert_eq!(input.click_count(), stopped, "a stopped body clicked again");
}

/// Panic runs the reset and ends the session: no body survives it.
#[test]
fn panic_stops_every_body_and_clears_the_switches() {
    let bridge = FakeBridge::start();
    let (mut runtime, input) = mounted(&bridge, FakeWindows::game());
    bridge.handshake(&["autoclicker", "aimassist", "triggerbot"]);
    bridge.state(20.0, true, false);
    runtime.set_module_enabled("autoclicker", true);
    runtime.set_module_enabled("aimassist", true);
    input.hold_left(true);
    wait_until("the stream to click", || input.click_count() > 0);

    assert!(runtime.panic(), "the panic moved state");
    assert!(runtime.take_panic_request());
    assert_eq!(runtime.loop_names().len(), 0, "the bundle stopped");
    assert!(
        !runtime.module_enabled("aimassist"),
        "the panic disarmed it"
    );

    settle();
    let stopped = input.click_count();
    settle();
    assert_eq!(input.click_count(), stopped, "a body outlived the panic");
}

/// No game in front: the stream parks, however the switch and the button read.
///
/// This is the unfocused half of the stop paths the playbook's item 5 lists. The managed click
/// loop's first guard is `WindowDetection.IsMinecraftActive` (`Clicker.cs:3127`), read here from
/// the window inspector rather than from the bridge.
#[test]
fn the_clicker_does_nothing_while_the_game_is_not_in_front() {
    let bridge = FakeBridge::start();
    let (mut runtime, input) = mounted(&bridge, FakeWindows::unfocused());
    bridge.handshake(&["autoclicker"]);
    bridge.state(20.0, true, false);
    wait_until("the bridge to advertise autoclicker", || {
        runtime.module_supported("autoclicker")
    });
    runtime.set_module_enabled("autoclicker", true);

    input.hold_left(true);
    settle();
    assert_eq!(
        input.click_count(),
        0,
        "an unfocused window synthesised a click"
    );
}
