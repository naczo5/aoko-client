//! The three action binds, end to end over a memory link.

use super::*;
use aoko_protocol::commands::AccountCommand;
use aoko_protocol::state::GameState;
use aoko_protocol::transport::memory;
use std::time::Duration;
use std::time::Instant;

/// A runtime whose reader is attached to a memory duplex, so every frame an action bind
/// writes is observable, plus the scripted hook and the peer to read.
fn action_runtime() -> (Runtime, Arc<ScriptedInput>, memory::MemoryPeer) {
    let (mut runtime, scripted, _controller) =
        keybind_runtime(Some(window("Minecraft 1.8.9", "javaw.exe")));
    // **Open**, not closed: a queue that reads as end-of-stream lets the reader finish its first
    // read and exit, and then the queued `accountCommand` line is never drained and the exit resets
    // the advertised cell the binds gate on. The command path is a queue the *next* iteration
    // drains, so the link has to stay up for there to be a next iteration — the race this test used
    // to lose about one run in five, with the config frame as the only line the peer ever saw.
    let (transport, peer) = memory::duplex_open();
    runtime.attach_ingest(transport);
    (runtime, scripted, peer)
}

/// Has the fake bridge advertise the action modules the binds gate on.
///
/// The gates read the advertised cell (`InputHooks.SupportsModule`), and the reader resets it
/// to the codec's own fallback on entry — the legacy table, which advertises neither action
/// module. So a test that wants a press to reach the wire announces the handshake first,
/// exactly as a real modern bridge does.
fn announce(peer: &memory::MemoryPeer, runtime: &Runtime, modules: &[&str]) {
    let list = modules
        .iter()
        .map(|module| format!("\"{module}\""))
        .collect::<Vec<_>>()
        .join(",");
    peer.feed(
        format!(
            "{{\"type\":\"capabilities\",\"modules\":[{list}],\"settings\":[],\
\"state\":[],\"actions\":[]}}\n"
        )
        .as_bytes(),
    );
    let deadline = Instant::now() + Duration::from_secs(5);
    while !runtime.module_supported(modules[0]) {
        assert!(Instant::now() < deadline, "the handshake never landed");
        std::thread::sleep(Duration::from_millis(2));
    }
}

/// Every line the peer has written so far.
fn written(peer: &memory::MemoryPeer, needle: &str) -> Vec<String> {
    peer.sent_lines()
        .into_iter()
        .filter(|line| line.contains(needle))
        .collect()
}

/// Waits until the peer has written a line containing `needle`, and returns it.
fn wait_for_line(peer: &memory::MemoryPeer, needle: &str) -> String {
    let deadline = Instant::now() + Duration::from_secs(5);
    loop {
        if let Some(line) = peer
            .sent_lines()
            .into_iter()
            .find(|line| line.contains(needle))
        {
            return line;
        }
        assert!(
            Instant::now() < deadline,
            "no line carried {needle}: {:?}",
            peer.sent_lines()
        );
        std::thread::sleep(Duration::from_millis(2));
    }
}

/// Binds the AutoRod action key and switches its module on, with the gates satisfied.
///
/// The switch is set through `Runtime::set_module_enabled`, which is what the card's toggle
/// does — deliberately **not** `profile.auto_rod_enabled`, because the profile's boolean stays
/// at whatever was last saved and the action key must not read it.
fn arm_auto_rod(runtime: &mut Runtime, vk: i32) {
    runtime.controller().store().set_connected(true);
    runtime.controller().store().publish(
        GameState {
            in_world: true,
            ..GameState::default()
        },
        Instant::now(),
    );
    runtime.controller().update_profile(|profile| {
        profile.auto_rod_action_key = vk;
        profile.auto_rod_verify_forced_slot = true;
        profile.auto_rod_hold_to_extend = false;
        profile.set_auto_rod_slot_mode(3);
        profile.set_auto_rod_extension_ticks(8)
    });
    runtime.set_module_enabled("autorod", true);
}

/// `InputHooks.cs:371-386`: a press sends one `moduleAction`/`autoRod` frame and the release
/// sends the matching release frame — the bind Phase 0 found `UNWIRED`.
#[test]
fn the_auto_rod_key_sends_a_press_and_a_release_frame() {
    let (mut runtime, scripted, peer) = action_runtime();
    announce(&peer, &runtime, &["autorod"]);
    arm_auto_rod(&mut runtime, 0x52);

    scripted.press(Key::Char('r'));
    assert_eq!(
        runtime.poll_module_keys(),
        2,
        "a press and a release, two frames"
    );

    let press = wait_for_line(&peer, "\"phase\":\"press\"");
    assert!(press.contains("\"action\":\"autoRod\""), "{press}");
    assert!(press.contains("\"slotMode\":3"), "{press}");
    assert!(press.contains("\"extensionTicks\":8"), "{press}");
    assert!(press.contains("\"requestId\":1"), "{press}");

    let release = wait_for_line(&peer, "\"phase\":\"release\"");
    assert!(release.contains("\"action\":\"autoRod\""), "{release}");
}

/// A held key repeats and the press is already out: the latch is what keeps one press one frame.
#[test]
fn a_held_auto_rod_key_does_not_send_a_second_press() {
    let (mut runtime, scripted, peer) = action_runtime();
    announce(&peer, &runtime, &["autorod"]);
    arm_auto_rod(&mut runtime, 0x52);

    scripted.push(InputEvent::KeyDown(Key::Char('r')));
    runtime.poll_module_keys();
    let _press = wait_for_line(&peer, "\"phase\":\"press\"");
    assert_eq!(written(&peer, "\"phase\":\"press\"").len(), 1);

    scripted.repeat(Key::Char('r'));
    runtime.poll_module_keys();
    assert_eq!(
        written(&peer, "\"phase\":\"press\"").len(),
        1,
        "an auto-repeat sent a second press"
    );
}

/// The gates are the managed ones: a switched-off module sends nothing.
#[test]
fn the_auto_rod_key_is_refused_when_a_gate_is_closed() {
    let (mut runtime, scripted, peer) = action_runtime();
    announce(&peer, &runtime, &["autorod"]);
    arm_auto_rod(&mut runtime, 0x52);
    runtime.set_module_enabled("autorod", false);

    scripted.press(Key::Char('r'));
    runtime.poll_module_keys();
    assert!(
        written(&peer, "\"action\":\"autoRod\"").is_empty(),
        "a switched-off module sent a frame"
    );
}

/// The action keys gate on the live switch, not on the profile's saved booleans.
///
/// The card's toggle writes the controller's switch set and the profile's
/// `AutoRodEnabled`/`ThrowPotEnabled`/`BlockInEnabled` stay at whatever was last saved —
/// `false` by default. A press gated on the profile was therefore inert for the whole session:
/// turning a module on in the UI left its action key doing nothing until a save and a reload.
#[test]
fn toggling_the_action_modules_arms_their_action_keys() {
    for (module, action_key, key, action, needle) in [
        ("autorod", 0x52, 'r', "autoRod", "\"action\":\"autoRod\""),
        ("throwpot", 0x54, 't', "throwPot", "\"action\":\"throwPot\""),
        ("blockin", 0x42, 'b', "blockIn", "\"action\":\"blockIn\""),
    ] {
        let (mut runtime, scripted, peer) = action_runtime();
        announce(&peer, &runtime, &[module]);
        runtime.controller().store().set_connected(true);
        runtime.controller().store().publish(
            GameState {
                in_world: true,
                ..GameState::default()
            },
            Instant::now(),
        );
        runtime.controller().update_profile(|profile| {
            // Only the bind under test, so each iteration's press exercises exactly one
            // dispatch. The shared-key case is its own test
            // (`one_key_bound_to_both_action_binds_dispatches_both`).
            match module {
                "autorod" => profile.auto_rod_action_key = action_key,
                "throwpot" => profile.throwpot_action_key = action_key,
                _ => profile.block_in_action_key = action_key,
            }
            // The saved copy of every switch stays off, which is what a fresh profile holds.
            profile.auto_rod_enabled = false;
            profile.throwpot_enabled = false;
            profile.block_in_enabled = false;
            true
        });

        // Switch off: the press is consumed and silent.
        scripted.press(Key::Char(key));
        runtime.poll_module_keys();
        assert!(
            written(&peer, needle).is_empty(),
            "{module} sent a frame while its switch was off"
        );

        // Switch on through the same path the card uses, with no save in between.
        runtime.set_module_enabled(module, true);
        assert!(
            runtime.module_enabled(module),
            "the toggle moved the live switch"
        );
        assert!(
            !runtime.controller().profile().auto_rod_enabled
                && !runtime.controller().profile().throwpot_enabled
                && !runtime.controller().profile().block_in_enabled,
            "the fixture left the saved copies off"
        );

        scripted.press(Key::Char(key));
        runtime.poll_module_keys();
        // Wake the memory reader so it drains the queued action frame (`QueueChannel`).
        peer.feed(b"{\"inWorld\":true}\n");
        let frame = wait_for_line(&peer, needle);
        assert!(
            frame.contains(&format!("\"action\":\"{action}\"")),
            "{module}: {frame}"
        );
    }
}

/// `InputHooks.cs:389-402` / `GameStateClient.cs:1034-1044`: one `throwPot` press frame per
/// physical press and no release frame.
#[test]
fn the_throwpot_key_sends_one_frame_per_press() {
    let (mut runtime, scripted, peer) = action_runtime();
    announce(&peer, &runtime, &["throwpot"]);
    runtime.controller().store().set_connected(true);
    runtime.controller().store().publish(
        GameState {
            in_world: true,
            ..GameState::default()
        },
        Instant::now(),
    );
    runtime.controller().update_profile(|profile| {
        profile.throwpot_action_key = 0x54;
        true
    });
    runtime.set_module_enabled("throwpot", true);

    scripted.press(Key::Char('t'));
    runtime.poll_module_keys();

    let frame = wait_for_line(&peer, "\"action\":\"throwPot\"");
    assert!(frame.contains("\"phase\":\"press\""), "{frame}");
    assert!(frame.contains("\"requestId\":1"), "{frame}");
    assert_eq!(
        written(&peer, "\"action\":\"throwPot\"").len(),
        1,
        "one press, one frame"
    );
}

/// The Block In key mirrors Throwpot: one `blockIn` press frame per physical press, no release
/// frame, and the latch re-arms after the key is let go.
#[test]
fn the_block_in_key_sends_one_frame_per_press_and_none_on_release() {
    let (mut runtime, scripted, peer) = action_runtime();
    announce(&peer, &runtime, &["blockin"]);
    runtime.controller().store().set_connected(true);
    runtime.controller().store().publish(
        GameState {
            in_world: true,
            ..GameState::default()
        },
        Instant::now(),
    );
    runtime.controller().update_profile(|profile| {
        profile.block_in_action_key = 0x42;
        true
    });
    runtime.set_module_enabled("blockin", true);

    scripted.push(InputEvent::KeyDown(Key::Char('b')));
    runtime.poll_module_keys();
    peer.feed(b"{\"inWorld\":true}\n");

    let frame = wait_for_line(&peer, "\"action\":\"blockIn\"");
    assert!(frame.contains("\"type\":\"moduleAction\""), "{frame}");
    assert!(frame.contains("\"phase\":\"press\""), "{frame}");
    assert!(frame.contains("\"enabled\":true"), "{frame}");
    assert!(frame.contains("\"requestId\":1"), "{frame}");
    assert_eq!(
        written(&peer, "\"action\":\"blockIn\"").len(),
        1,
        "one press, one frame"
    );

    scripted.repeat(Key::Char('b'));
    runtime.poll_module_keys();
    assert_eq!(
        written(&peer, "\"action\":\"blockIn\"").len(),
        1,
        "an auto-repeat sent a second press"
    );

    scripted.release(Key::Char('b'));
    runtime.poll_module_keys();
    assert_eq!(
        written(&peer, "\"action\":\"blockIn\"").len(),
        1,
        "a release sent a frame"
    );

    scripted.press(Key::Char('b'));
    runtime.poll_module_keys();
    peer.feed(b"{\"inWorld\":true}\n");
    let next = wait_for_line(&peer, "\"requestId\":2");
    assert!(next.contains("\"action\":\"blockIn\""), "{next}");
    assert_eq!(
        written(&peer, "\"action\":\"blockIn\"").len(),
        2,
        "the latch re-armed for the next press"
    );
}

/// Block In gates on the same live facts as the other action binds: connection, world, screen
/// and the module's own switch.
#[test]
fn the_block_in_key_is_refused_when_a_gate_is_closed() {
    let (mut runtime, scripted, peer) = action_runtime();
    announce(&peer, &runtime, &["blockin"]);
    let publish = |runtime: &Runtime, connected: bool, in_world: bool, gui_open: bool| {
        let store = runtime.controller().store();
        store.set_connected(connected);
        store.publish(
            GameState {
                in_world,
                gui_open,
                screen_name: if gui_open {
                    "GuiChest".to_owned()
                } else {
                    "none".to_owned()
                },
                ..GameState::default()
            },
            Instant::now(),
        );
    };
    publish(&runtime, true, true, false);
    runtime.controller().update_profile(|profile| {
        profile.block_in_action_key = 0x42;
        true
    });
    runtime.set_module_enabled("blockin", true);

    for (connected, in_world, gui_open) in [
        (false, true, false),
        (true, false, false),
        (true, true, true),
    ] {
        publish(&runtime, connected, in_world, gui_open);
        scripted.press(Key::Char('b'));
        runtime.poll_module_keys();
        assert!(
            written(&peer, "\"action\":\"blockIn\"").is_empty(),
            "a closed gate ({connected}, {in_world}, {gui_open}) let the frame through"
        );
    }

    publish(&runtime, true, true, false);
    scripted.press(Key::Char('b'));
    runtime.poll_module_keys();
    peer.feed(b"{\"inWorld\":true}\n");
    wait_for_line(&peer, "\"action\":\"blockIn\"");
    assert_eq!(
        written(&peer, "\"action\":\"blockIn\"").len(),
        1,
        "an open gate sent one frame"
    );

    runtime.set_module_enabled("blockin", false);
    scripted.press(Key::Char('b'));
    runtime.poll_module_keys();
    assert_eq!(
        written(&peer, "\"action\":\"blockIn\"").len(),
        1,
        "a switched-off module sent a frame"
    );
}

/// One key bound to Throwpot and Block In reaches both dispatches, not just the first.
#[test]
fn one_key_bound_to_throwpot_and_block_in_dispatches_both() {
    let (mut runtime, scripted, peer) = action_runtime();
    announce(&peer, &runtime, &["throwpot", "blockin"]);
    runtime.controller().store().set_connected(true);
    runtime.controller().store().publish(
        GameState {
            in_world: true,
            ..GameState::default()
        },
        Instant::now(),
    );
    runtime.controller().update_profile(|profile| {
        profile.throwpot_action_key = 0x42;
        profile.block_in_action_key = 0x42;
        true
    });
    runtime.set_module_enabled("throwpot", true);
    runtime.set_module_enabled("blockin", true);

    scripted.press(Key::Char('b'));
    runtime.poll_module_keys();
    peer.feed(b"{\"inWorld\":true}\n");

    let pot = wait_for_line(&peer, "\"action\":\"throwPot\"");
    let block = wait_for_line(&peer, "\"action\":\"blockIn\"");
    assert!(pot.contains("\"phase\":\"press\""), "{pot}");
    assert!(block.contains("\"phase\":\"press\""), "{block}");
    assert_eq!(written(&peer, "\"action\":\"throwPot\"").len(), 1);
    assert_eq!(written(&peer, "\"action\":\"blockIn\"").len(), 1);
}

/// One virtual key stored in **both** action binds reaches both dispatches.
///
/// `Profile::keybind_owner` refuses a module bind on a key an action holds, but nothing
/// refused the two action binds on each other, so a profile can hold one key in
/// `AutoRodActionKey` and `ThrowpotActionKey` at once. `dispatch_action_key` compared the
/// AutoRod key first and returned, so the key never reached Throwpot — and switching
/// AutoRod off did not hand it over, because the branch that swallowed it was still the
/// AutoRod one. The 1.8.9 OneClient smoke test behind this test reported exactly that:
/// AutoRod answered the key while Throwpot did nothing, and disabling AutoRod changed
/// nothing. Each dispatch is gated by its own live switch, so the switched-off AutoRod
/// sends no frame and the same press still reaches Throwpot.
#[test]
fn one_key_bound_to_both_action_binds_dispatches_both() {
    let (mut runtime, scripted, peer) = action_runtime();
    announce(&peer, &runtime, &["autorod", "throwpot"]);
    runtime.controller().store().set_connected(true);
    runtime.controller().store().publish(
        GameState {
            in_world: true,
            ..GameState::default()
        },
        Instant::now(),
    );
    runtime.controller().update_profile(|profile| {
        profile.auto_rod_action_key = 0x54;
        profile.throwpot_action_key = 0x54;
        true
    });
    // The reported state: AutoRod off, Throwpot on, one key for both.
    runtime.set_module_enabled("autorod", false);
    runtime.set_module_enabled("throwpot", true);

    scripted.press(Key::Char('t'));
    runtime.poll_module_keys();

    let frame = wait_for_line(&peer, "\"action\":\"throwPot\"");
    assert!(frame.contains("\"phase\":\"press\""), "{frame}");
    assert!(
        written(&peer, "\"action\":\"autoRod\"").is_empty(),
        "the switched-off AutoRod answered the shared key: {:?}",
        written(&peer, "\"action\":\"autoRod\"")
    );
}

/// `InputHooks.cs:256-260` + `Clicker.cs:543-548`: the panic key stops the modules, turns the
/// randomization mode off (`JitterEnabled = false`) and asks the shell to close.
#[test]
fn the_panic_key_resets_the_modules_and_asks_the_shell_to_close() {
    let (mut runtime, scripted, _peer) = action_runtime();
    bind(runtime.controller(), "panic", 0x50);
    bind(runtime.controller(), "autototem", 0x4B);
    runtime.set_module_enabled("autototem", true);
    runtime.controller().update_profile(|profile| {
        profile.set_randomization_mode(crate::clicker::ClickRandomizationMode::Advanced)
    });
    // The session a panic ends: `TriggerPanicAsync` finished with `DisconnectAsync`, and that is
    // what cleared `IsInjected` (`Clicker.cs:598-605`).
    runtime.controller().store().set_injected(true);
    assert!(runtime.module_enabled("autototem"));

    scripted.press(Key::Char('p'));
    let flipped = runtime.poll_module_keys();

    assert_eq!(flipped, 1, "the panic press moved state");
    assert!(
        !runtime.module_enabled("autototem"),
        "the panic disarmed it"
    );
    assert!(
        !runtime.controller().store().is_injected(),
        "the panic's disconnect is what clears the session flag"
    );
    assert_eq!(
        runtime.controller().profile().randomization_mode(),
        crate::clicker::ClickRandomizationMode::Basic,
        "`JitterEnabled = false` is the mode, not a second bit"
    );
    assert!(
        runtime.take_panic_request(),
        "the shell has to run its own close path"
    );
    assert!(
        !runtime.take_panic_request(),
        "the request is taken once, so the close runs once"
    );
}

/// The HUD editor is a mode, not a switch: the frame key reads the controller's atomic, so the
/// switch has to write it.
#[test]
fn the_hud_editor_switch_writes_the_mode_the_frame_reads() {
    let mut runtime = Runtime::headless();
    assert!(!runtime.module_enabled("hudeditor"));

    runtime.set_module_enabled("hudeditor", true);
    assert!(runtime.module_enabled("hudeditor"));
    assert!(runtime.controller().hud_editor());
    assert!(
        runtime
            .controller()
            .config_frame()
            .to_line()
            .contains("\"hudEditor\":true"),
        "the frame the bridge receives carries the mode"
    );

    assert!(runtime.flip_module("hudeditor"), "the flip names a mode");
    assert!(!runtime.controller().hud_editor(), "the second flip is off");
}

/// `GameStateClient.cs:1071-1108`: an account command leaves as `accountCommand`, and a server
/// join as `serverCommand`, both over the same link the reader owns.
#[test]
fn account_and_server_commands_reach_the_link() {
    let (runtime, _scripted, peer) = action_runtime();

    let session = runtime.send_account_command(&AccountCommand::get_session());
    assert_eq!(session, Some(1), "the first command takes request id 1");
    let restore = runtime.send_account_command(&AccountCommand::restore_session());
    assert_eq!(restore, Some(2), "ids are one sequence");

    // The queue is drained at the top of the reader's *next* iteration, and a memory transport
    // has no read timeout to wake it: feed one frame so the reader turns the loop over. On the
    // socket a `READ_TICK` expiry does this; without either, the two lines wait for whatever the
    // peer sends next, which is the race this test used to lose about one run in five.
    peer.feed(b"{\"screenName\":\"Arena\",\"health\":20.0,\"inWorld\":true}\n");

    let get = wait_for_line(&peer, "\"action\":\"getSession\"");
    assert!(get.contains("\"type\":\"accountCommand\""), "{get}");
    let restore = wait_for_line(&peer, "\"action\":\"restoreSession\"");
    assert!(restore.contains("\"requestId\":2"), "{restore}");
}
