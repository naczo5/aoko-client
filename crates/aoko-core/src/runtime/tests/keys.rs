use super::*;
use crate::runtime::foreground::game_is_foreground;
use crate::runtime::keys::mouse_virtual_key;
use aoko_platform::InputBackend;
use aoko_platform::Key;
use aoko_platform::MouseButton;
use aoko_platform::MouseState;
use aoko_platform::PlatformError;
use aoko_platform::WindowInspector;
use aoko_protocol::capabilities::BridgeCapabilities;
use aoko_protocol::module_catalog::{self as module_catalog};
use std::sync::Arc;
use std::time::Instant;

/// A bind is one toggle per physical press, and the queue is drained as it is read.
#[test]
fn a_bound_key_flips_its_module_once_per_press() {
    let (mut runtime, input, controller) = keybind_runtime(Some(window("Minecraft 1.8.9", "java")));
    bind(&controller, "autoclicker", 0x41);

    input.press(Key::Char('a'));
    assert_eq!(runtime.poll_module_keys(), 1);
    assert!(runtime.module_enabled("autoclicker"));

    // The events were consumed: nothing is left to dispatch a second time.
    assert_eq!(runtime.poll_module_keys(), 0);
    assert!(runtime.module_enabled("autoclicker"));

    // A second physical press is a second toggle, not a repeat.
    input.press(Key::Char('a'));
    assert_eq!(runtime.poll_module_keys(), 1);
    assert!(!runtime.module_enabled("autoclicker"));
}

/// Both spellings of the same key reach one bind: evdev says lower case, a synthesised press
/// upper case, and the saved bind is the virtual-key code neither of them is.
#[test]
fn every_spelling_of_a_key_reaches_the_same_bind() {
    let (mut runtime, input, controller) = keybind_runtime(Some(window("Minecraft 1.8.9", "java")));
    bind(&controller, "autoclicker", 0x41);

    input.press(Key::Char('A'));
    assert_eq!(runtime.poll_module_keys(), 1, "the capital spelling");
    assert!(runtime.module_enabled("autoclicker"));

    input.press(Key::Char('a'));
    assert_eq!(runtime.poll_module_keys(), 1, "and the lower-case one");
    assert!(!runtime.module_enabled("autoclicker"));
}

/// The Windows hook reports every key as `Key::Other(vkCode)`, which is the spelling the
/// comparison has to answer or every bind on Windows is dead.
#[cfg(windows)]
#[test]
fn the_windows_hook_spelling_reaches_the_bind() {
    let (mut runtime, input, controller) = keybind_runtime(Some(window("Minecraft 1.8.9", "java")));
    bind(&controller, "autoclicker", 0x41);

    input.press(Key::Other(0x41));
    assert_eq!(runtime.poll_module_keys(), 1);
    assert!(runtime.module_enabled("autoclicker"));
}

/// Holding a bound key is one press: `WM_KEYDOWN` repeats and evdev sends `value == 2`, and a
/// toggle that believed either would flicker the module dozens of times a second.
#[test]
fn the_auto_repeat_of_a_held_key_is_not_another_toggle() {
    let (mut runtime, input, controller) = keybind_runtime(Some(window("Minecraft 1.8.9", "java")));
    bind(&controller, "autoclicker", 0x41);

    input.repeat(Key::Char('a'));
    assert_eq!(runtime.poll_module_keys(), 1, "the press itself");

    for _ in 0..8 {
        input.repeat(Key::Char('a'));
    }
    assert_eq!(runtime.poll_module_keys(), 0, "eight repeats, no toggle");
    assert!(runtime.module_enabled("autoclicker"));

    // Its release re-arms the key, so the next press is a press again.
    input.release(Key::Char('a'));
    assert_eq!(runtime.poll_module_keys(), 0);
    input.repeat(Key::Char('a'));
    assert_eq!(runtime.poll_module_keys(), 1);
    assert!(!runtime.module_enabled("autoclicker"));
}

/// A mouse bind is a bind: the capture stores `VK_LBUTTON`..`VK_XBUTTON2` for the five
/// buttons, so a button press has to take the same latch and the same lookup a keystroke
/// does. The queue used to drop both button events, which left every mouse bind storable in
/// the profile and dead at the press.
#[test]
fn a_mouse_bind_flips_its_module_once_per_press() {
    let (mut runtime, input, controller) = keybind_runtime(Some(window("Minecraft 1.8.9", "java")));
    bind(&controller, "autoclicker", 0x01);

    input.press_button(MouseButton::Left);
    assert_eq!(
        runtime.poll_module_keys(),
        1,
        "the press on the bound button"
    );
    assert!(runtime.module_enabled("autoclicker"));

    // A held button is one dispatch, exactly as a held key is.
    input.repeat_button(MouseButton::Left);
    assert_eq!(runtime.poll_module_keys(), 1, "the press itself");
    assert!(!runtime.module_enabled("autoclicker"));
    input.repeat_button(MouseButton::Left);
    assert_eq!(
        runtime.poll_module_keys(),
        0,
        "the auto-repeat of a held button"
    );
    input.release_button(MouseButton::Left);
    assert_eq!(runtime.poll_module_keys(), 0);

    // A different button is a different code, so it matches no bind.
    input.press_button(MouseButton::Middle);
    assert_eq!(
        runtime.poll_module_keys(),
        0,
        "the middle button is not the bind"
    );
    assert!(!runtime.module_enabled("autoclicker"));
}

/// The five buttons are the codes the capture stores, so the bind a user records is the bind
/// this dispatches: `VK_LBUTTON`..`VK_XBUTTON2`, with `0x03` skipped.
#[test]
fn the_mouse_codes_are_the_ones_the_capture_stores() {
    assert_eq!(mouse_virtual_key(MouseButton::Left), 0x01);
    assert_eq!(mouse_virtual_key(MouseButton::Right), 0x02);
    assert_eq!(mouse_virtual_key(MouseButton::Middle), 0x04);
    assert_eq!(mouse_virtual_key(MouseButton::X1), 0x05);
    assert_eq!(mouse_virtual_key(MouseButton::X2), 0x06);
}

/// A key no module claims is a scan and nothing else: no toggle, and nothing repainted.
#[test]
fn an_unbound_key_toggles_nothing() {
    let (mut runtime, input, controller) = keybind_runtime(Some(window("Minecraft 1.8.9", "java")));
    bind(&controller, "autoclicker", 0x41);

    input.press(Key::Char('z'));
    assert_eq!(runtime.poll_module_keys(), 0);
    assert!(!runtime.module_enabled("autoclicker"));
}

/// The managed guard: a bind does nothing unless the game is the foreground window, which is
/// what keeps a bound letter typed into this window's own search box from toggling a module.
#[test]
fn a_bind_does_nothing_while_this_window_is_in_front() {
    for foreground in [
        Some(window("aoko", "aoko-client.exe")),
        Some(window("Minecraft 1.8.9", "explorer.exe")),
        None,
    ] {
        let (mut runtime, input, controller) = keybind_runtime(foreground);
        bind(&controller, "autoclicker", 0x41);

        input.press(Key::Char('a'));
        assert_eq!(runtime.poll_module_keys(), 0);
        assert!(!runtime.module_enabled("autoclicker"));
    }
}

#[test]
fn the_panel_forwards_shortcuts_but_the_global_hook_ignores_typing() {
    let (mut runtime, input, controller) = keybind_runtime(Some(window("aoko", "aoko-client.exe")));
    bind(&controller, "autoclicker", 0x41);
    input.press(Key::Char('a'));
    assert_eq!(runtime.poll_module_keys(), 0);
    runtime.window_key(0x41, None);
    assert!(runtime.module_enabled("autoclicker"));

    controller.store().set_connected(true);
    controller.store().publish(
        aoko_protocol::state::GameState {
            gui_open: true,
            screen_name: String::from("GuiChest"),
            ..Default::default()
        },
        Instant::now(),
    );
    runtime.window_key(0x41, None);
    assert!(runtime.module_enabled("autoclicker"));
}

#[test]
fn window_capture_and_hook_claim_once_in_either_order() {
    for window_first in [true, false] {
        let (mut runtime, input, controller) =
            keybind_runtime(Some(window("Minecraft 1.8.9", "java")));
        bind(&controller, "autoclicker", 0x41);
        runtime.begin_key_capture(crate::runtime::keys::KeyCapture::Module(
            "triggerbot".into(),
        ));
        if window_first {
            runtime.window_key(0x41, Some("triggerbot"));
        }
        input.repeat(Key::Char('a'));
        input.repeat(Key::Char('a'));
        assert_eq!(runtime.poll_module_keys(), 0);
        assert_eq!(runtime.take_captured_key().expect("press").1, 0x41);
        runtime.window_key(0x41, Some("triggerbot"));
        assert!(runtime.take_captured_key().is_none());
        assert!(!runtime.module_enabled("autoclicker"));
        input.release(Key::Char('a'));
        input.press(Key::Char('a'));
        assert_eq!(runtime.poll_module_keys(), 1);
    }
}

#[test]
fn window_panic_does_not_need_a_bridge_capability() {
    let (mut runtime, _, controller) = keybind_runtime(None);
    bind(&controller, "panic", 0x50);
    runtime.window_key(0x50, None);
    assert!(runtime.take_panic_request());
}

#[test]
fn window_escape_clears_an_action_without_a_hook() {
    let (mut runtime, _, _) = keybind_runtime(None);
    runtime.begin_key_capture(crate::runtime::keys::KeyCapture::Action("autoRod".into()));
    runtime.window_key(0x1b, Some("action:autoRod"));
    let (target, code) = runtime.take_captured_key().expect("Escape");
    assert_eq!(target.target(), "action:autoRod");
    assert_eq!(code, 0x1b);
}

/// Without a window surface the guard cannot confirm the game, so it fails closed — the same
/// answer the injection gate gives a session that cannot see windows.
#[test]
fn a_session_without_window_sense_dispatches_no_bind() {
    let (mut runtime, input, controller) = keybind_runtime(Some(window("Minecraft 1.8.9", "java")));
    bind(&controller, "autoclicker", 0x41);
    if let Some(platform) = runtime.platform.as_mut() {
        platform.windows = None;
    }

    input.press(Key::Char('a'));
    assert_eq!(runtime.poll_module_keys(), 0);
    assert!(!runtime.module_enabled("autoclicker"));
}

/// An open game screen is not gameplay, and the managed host blocked its module keybinds
/// there: a bind pressed in a chest or an inventory does nothing.
#[test]
fn a_bind_behind_an_open_game_screen_does_nothing() {
    let (mut runtime, input, controller) = keybind_runtime(Some(window("Minecraft 1.8.9", "java")));
    bind(&controller, "autoclicker", 0x41);

    let store = runtime.controller().store();
    store.set_connected(true);
    store.publish(
        aoko_protocol::state::GameState {
            gui_open: true,
            screen_name: String::from("GuiChest"),
            ..aoko_protocol::state::GameState::default()
        },
        Instant::now(),
    );

    input.press(Key::Char('a'));
    assert_eq!(runtime.poll_module_keys(), 0, "a chest is not gameplay");
    assert!(!runtime.module_enabled("autoclicker"));

    // The screen closes; the same press now lands.
    runtime.controller().store().publish(
        aoko_protocol::state::GameState {
            gui_open: false,
            screen_name: String::from("none"),
            ..aoko_protocol::state::GameState::default()
        },
        Instant::now(),
    );
    input.press(Key::Char('a'));
    assert_eq!(runtime.poll_module_keys(), 1);
    assert!(runtime.module_enabled("autoclicker"));
}

/// The two `InputHooks.ToggleModule` refusals: a module the bridge does not advertise is
/// ignored, and a dev-only module needs dev mode.
#[test]
fn a_bind_cannot_toggle_a_module_the_host_would_refuse() {
    let game = || Some(window("Minecraft 1.8.9", "java"));

    let (mut runtime, input, controller) = keybind_runtime(game());
    bind(&controller, "autoclicker", 0x41);
    *runtime.advertised.write().expect("cell") = BridgeCapabilities::empty();
    input.press(Key::Char('a'));
    assert_eq!(runtime.poll_module_keys(), 0, "unadvertised module");
    assert!(!runtime.module_enabled("autoclicker"));

    let (mut runtime, input, controller) = keybind_runtime(game());
    assert!(
        module_catalog::is_dev_only("killaura"),
        "the fixture is dev-only"
    );
    bind(&controller, "killaura", 0x42);
    input.press(Key::Char('b'));
    assert_eq!(runtime.poll_module_keys(), 0, "dev mode is off");
    assert!(!runtime.module_enabled("killaura"));

    let mut profile = controller.profile();
    profile.dev_mode = true;
    controller.replace_profile(profile);
    input.press(Key::Char('b'));
    assert_eq!(runtime.poll_module_keys(), 1, "dev mode is on");
    assert!(runtime.module_enabled("killaura"));
}

/// The confirmation needs both halves of the managed rule: a game title and a Java launcher.
///
/// The pair is what makes it safe. `aoko_platform::is_game_window` is a title test, so it
/// answers `true` for an editor literally titled `Minecraft`, and the JVM name test is what
/// refuses that window; the name test alone answers `true` for any Java process, and the title
/// rule is what refuses that one.
///
/// The exception is the third case below: a window whose owning executable cannot be resolved
/// is not evidence against the title, and treating it as a refusal is what stopped every module
/// from acting in a session where the backend could not name the client's process.
#[test]
fn the_foreground_needs_a_java_launcher_and_a_game_title() {
    fn confirmed(title: &str, process: &str) -> bool {
        let windows: Arc<dyn WindowInspector> = Arc::new(FakeWindows {
            foreground: Some(window(title, process)),
            cursor: None,
        });
        game_is_foreground(windows.as_ref(), None)
    }

    assert!(confirmed("Minecraft 1.8.9", "java"));
    assert!(confirmed("Lunar Client v3.2.1", "javaw.exe"));
    assert!(confirmed("Badlion Client 1.8.9", "javaw"));

    // An unreadable owner: the title is the only fact there is, and it matched.
    let unresolved = FakeWindows {
        foreground: Some(aoko_platform::WindowInfo {
            process_name: None,
            ..window("Minecraft 1.8.9", "")
        }),
        cursor: None,
    };
    assert!(
        game_is_foreground(&unresolved, None),
        "an unreadable process name must not turn a titled game window into a refusal"
    );

    assert!(
        !confirmed("Minecraft 1.8.9", "explorer.exe"),
        "a game title in a non-Java process is not the game"
    );
    assert!(
        !confirmed("Minecraft", "code"),
        "an editor titled Minecraft is exactly why the pair needs the JVM name test"
    );
    assert!(
        !confirmed("fabric-mod-template - IntelliJ IDEA", "java"),
        "a Java process that is not titled as the game is not the game"
    );
    assert!(!confirmed("MainActivity.java - IntelliJ IDEA", "java"));

    let no_foreground = FakeWindows {
        foreground: None,
        cursor: None,
    };
    assert!(
        !game_is_foreground(&no_foreground, None),
        "no foreground window, no confirmation"
    );
}

/// The client launchers the name half accepts, and the two names it must refuse.
///
/// `process.rs` scores Lunar, Badlion and Feather as game clients, and those three run the
/// game as their own executable, so the gate has to accept exactly the same three; a browser
/// and an editor stay out even when the window title says Minecraft.
#[test]
fn the_name_half_accepts_the_client_launchers_and_refuses_a_browser_or_editor() {
    fn confirmed(title: &str, process: &str) -> bool {
        let windows: Arc<dyn WindowInspector> = Arc::new(FakeWindows {
            foreground: Some(window(title, process)),
            cursor: None,
        });
        game_is_foreground(windows.as_ref(), None)
    }

    assert!(confirmed("Minecraft 1.8.9", "Lunar Client.exe"));
    assert!(confirmed("Minecraft 1.8.9", "Badlion Client.exe"));
    assert!(confirmed("Minecraft 1.8.9", "Feather.exe"));

    assert!(
        !confirmed("Minecraft 1.8.9", "chrome.exe"),
        "a browser is not a game client"
    );
    assert!(
        !confirmed("Minecraft 1.8.9", "code.exe"),
        "an editor is not a game client"
    );
}

/// OneClient (Polyfrost OneLauncher) spawns the game as a plain JVM, including the
/// `javaw-legacygl.exe` copies it patches for legacy Intel GPUs, so those JVM names pass
/// the same name test; the launcher app itself is a Rust binary that is neither a JVM
/// nor a client executable, so a game-titled window it owns stays out.
#[test]
fn the_gate_accepts_oneclients_jvm_names_and_refuses_the_launcher_app() {
    fn confirmed(title: &str, process: &str) -> bool {
        let windows: Arc<dyn WindowInspector> = Arc::new(FakeWindows {
            foreground: Some(window(title, process)),
            cursor: None,
        });
        game_is_foreground(windows.as_ref(), None)
    }

    assert!(confirmed("Minecraft 1.8.9", "javaw-legacygl.exe"));
    assert!(confirmed("Minecraft* 1.21.4", "java-legacygl.exe"));
    assert!(confirmed("Minecraft 26.3", "javaw"));

    assert!(
        !confirmed("Minecraft 1.8.9", "oneclient_app.exe"),
        "the OneClient launcher app is not the game"
    );
    assert!(
        !confirmed("Minecraft 1.8.9", "OneClient.exe"),
        "the OneClient launcher app is not the game under its shipped name either"
    );
}

/// A focused IDE on a mod workspace must not enable injection.
///
/// This is the case the score test missed: `aoko_platform::describe_target`'s markers include
/// `fabric`, `forge` and `quilt`, so a mod workspace scores as the game. The gate does not
/// score — it requires a Java launcher name *and* a game title — and this window passes
/// neither, so every acting call is refused before the platform backend is reached.
#[test]
fn a_focused_ide_on_a_mod_workspace_cannot_inject() {
    let editor = gated(Some(window("fabric-mod-template - IntelliJ IDEA", "java")));

    assert!(!editor.confirmed(), "the title names a mod, not the game");
    assert!(
        matches!(
            editor.click(MouseButton::Left),
            Err(PlatformError::Unsupported { .. })
        ),
        "a click must be refused, not aimed at the editor"
    );
    assert!(
        matches!(
            editor.key_press(Key::Char('a')),
            Err(PlatformError::Unsupported { .. })
        ),
        "a key press must be refused for the same reason"
    );
    assert!(
        editor.button_up(MouseButton::Left).is_ok(),
        "a release is never gated: a focus change must not strand a button"
    );
    assert_eq!(
        editor.probe_mouse_state(),
        Some(MouseState::default()),
        "observation is not gated: the hold guards still see the button"
    );

    // The same backend with the game in front: the gate opens, and it is the gate that
    // decides, since `AcceptingInput` would accept on either side.
    let game = gated(Some(window("Minecraft 1.8.9", "java")));

    assert!(game.confirmed());
    assert!(game.click(MouseButton::Left).is_ok());
    assert!(game.move_relative(4, 0).is_ok());
    assert!(game.key_press(Key::Char('a')).is_ok());
}

/// A capture owns the next press: the key that becomes a bind must not also toggle the module
/// it is being bound to, and a mouse side button has to be recordable because a WebView can
/// never see one.
#[test]
fn a_capture_takes_the_press_instead_of_dispatching_it() {
    let (mut runtime, input, controller) = keybind_runtime(Some(window("Minecraft 1.8.9", "java")));
    bind(&controller, "autoclicker", 0x41);

    runtime.begin_key_capture(crate::runtime::keys::KeyCapture::Module(
        "triggerbot".to_owned(),
    ));
    assert!(
        runtime.capture_target().is_some(),
        "the prompt knows what it is for"
    );

    // The press is recorded, and the module the key is already bound to does not move.
    input.press(Key::Char('a'));
    assert_eq!(
        runtime.poll_module_keys(),
        0,
        "a captured press flips nothing"
    );
    assert!(!runtime.module_enabled("autoclicker"));

    let (target, code) = runtime
        .take_captured_key()
        .expect("the capture recorded the press");
    assert_eq!(target.target(), "triggerbot");
    assert_eq!(code, 0x41);
    assert!(runtime.take_captured_key().is_none(), "one-shot");
    assert!(runtime.capture_target().is_none(), "disarmed by the press");

    // With the capture spent, the same key dispatches again.
    input.press(Key::Char('a'));
    assert_eq!(runtime.poll_module_keys(), 1);
    assert!(runtime.module_enabled("autoclicker"));
}

/// A mouse side button is the code the profile stores (`VK_XBUTTON2` = `0x06`), which is the
/// whole reason the capture lives on the hook rather than in the WebView.
#[test]
fn a_capture_records_a_mouse_side_button_by_its_virtual_key() {
    let (mut runtime, input, _controller) =
        keybind_runtime(Some(window("Minecraft 1.8.9", "java")));
    runtime.begin_key_capture(crate::runtime::keys::KeyCapture::Action(
        "autoRod".to_owned(),
    ));

    input.press_button(MouseButton::X2);
    assert_eq!(runtime.poll_module_keys(), 0);
    let (target, code) = runtime.take_captured_key().expect("recorded");
    assert_eq!(
        target,
        crate::runtime::keys::KeyCapture::Action("autoRod".to_owned())
    );
    assert_eq!(target.target(), "action:autoRod");
    assert_eq!(code, 0x06);
}

/// While a capture is armed, Left and Right are still gameplay buttons: they are never
/// recorded, the armed capture survives them, and a bound one still dispatches. Middle, X1
/// and X2 are the capture's buttons, recorded by the codes the profile stores.
#[test]
fn a_capture_leaves_the_gameplay_buttons_and_takes_the_other_three() {
    let (mut runtime, input, controller) = keybind_runtime(Some(window("Minecraft 1.8.9", "java")));
    bind(&controller, "autoclicker", 0x01);

    runtime.begin_key_capture(crate::runtime::keys::KeyCapture::Module(
        "triggerbot".to_owned(),
    ));

    // `VK_LBUTTON` is bound to the autoclicker, so the normal dispatch is observable: the
    // press toggles the module instead of being swallowed by the capture.
    input.press_button(MouseButton::Left);
    assert_eq!(
        runtime.poll_module_keys(),
        1,
        "the left button is gameplay, not the capture"
    );
    assert!(runtime.module_enabled("autoclicker"));
    assert!(runtime.take_captured_key().is_none());
    assert!(
        runtime.capture_target().is_some(),
        "the armed capture survives a gameplay button"
    );

    input.press_button(MouseButton::Right);
    assert_eq!(runtime.poll_module_keys(), 0, "right is unbound here");
    assert!(runtime.take_captured_key().is_none());
    assert!(runtime.capture_target().is_some());

    for (button, code) in [
        (MouseButton::Middle, 0x04),
        (MouseButton::X1, 0x05),
        (MouseButton::X2, 0x06),
    ] {
        runtime.begin_key_capture(crate::runtime::keys::KeyCapture::Module(
            "triggerbot".to_owned(),
        ));
        input.press_button(button);
        assert_eq!(
            runtime.poll_module_keys(),
            0,
            "a captured press flips nothing"
        );
        let (target, captured) = runtime.take_captured_key().expect("recorded");
        assert_eq!(target.target(), "triggerbot");
        assert_eq!(captured, code);
        assert!(runtime.capture_target().is_none(), "disarmed by the press");
    }
}

/// Cancelling leaves the next press dispatching, which is what the button's second press means.
#[test]
fn a_cancelled_capture_leaves_the_key_dispatched() {
    let (mut runtime, input, controller) = keybind_runtime(Some(window("Minecraft 1.8.9", "java")));
    bind(&controller, "autoclicker", 0x41);

    runtime.begin_key_capture(crate::runtime::keys::KeyCapture::Module(
        "aimassist".to_owned(),
    ));
    runtime.cancel_key_capture();
    assert!(runtime.capture_target().is_none());

    input.press(Key::Char('a'));
    assert_eq!(runtime.poll_module_keys(), 1);
    assert!(runtime.module_enabled("autoclicker"));
    assert!(runtime.take_captured_key().is_none());
}

#[test]
fn two_modules_bound_to_the_same_key_both_toggle() {
    let (mut runtime, input, controller) = keybind_runtime(Some(window("Minecraft 1.8.9", "java")));
    bind(&controller, "autoclicker", 0x41);
    bind(&controller, "nametags", 0x41);

    input.press(Key::Char('a'));
    assert_eq!(runtime.poll_module_keys(), 1);
    assert!(runtime.module_enabled("autoclicker"));
    assert!(runtime.module_enabled("nametags"));
}
