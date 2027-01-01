use super::*;

#[test]
fn a_module_switch_flips_the_controller_and_refuses_an_unknown_id() {
    let mut core = Core::headless();
    let state = core.set_module_enabled("autoclicker", true).expect("flips");
    assert!(state.enabled);
    assert!(core.runtime().module_enabled("autoclicker"));

    let error = core
        .set_module_enabled("notARealModule", true)
        .expect_err("refused");
    assert_eq!(error.code, CommandError::INVALID);
}

#[test]
fn a_slider_patch_is_clamped_and_an_unknown_key_is_refused() {
    let mut core = Core::headless();
    let profile = core
        .update_profile(&serde_json::json!({ "autoRodExtensionTicks": 999 }))
        .expect("applies");
    assert_eq!(
        profile["autoRodExtensionTicks"], 40,
        "clamped to the maximum"
    );

    let error = core
        .update_profile(&serde_json::json!({ "notAProfileKey": 1 }))
        .expect_err("refused");
    assert!(error.message.contains("notAProfileKey"));
}

/// A settings edit is not an apply: the live switch set and the running bundle survive it.
///
/// `update_profile` used to route the patched document through `Runtime::apply_profile`, whose
/// apply step reseeds the switches from the profile it is handed. The document a patch is built
/// from is the last adopted one, not the live set a card press or a module key wrote, so moving
/// a slider with the AutoClicker on turned the module off and stopped every loop body.
#[test]
fn a_slider_patch_keeps_the_switches_and_the_running_bundle() {
    let (runtime, _clock) = aoko_core::runtime::Runtime::stepped();
    let mut core = Core::with_configs(
        runtime,
        crate::host::profiles::Configs::unavailable("test host"),
    );
    core.runtime_mut().start_supervision();
    core.set_module_enabled("autoclicker", true).expect("on");
    assert_eq!(
        core.runtime().loops_owned(),
        7,
        "the switch started the bundle: {:?}",
        core.runtime().loop_names()
    );

    let profile = core
        .update_profile(&serde_json::json!({ "minCPS": 6.5 }))
        .expect("applies");
    assert_eq!(profile["minCPS"], 6.5, "the slider reached the profile");

    assert!(
        core.runtime().module_enabled("autoclicker"),
        "the slider edit wiped the live switch set"
    );
    assert_eq!(
        core.runtime().loops_owned(),
        7,
        "the slider edit stopped the bundle: {:?}",
        core.runtime().loop_names()
    );
}

#[test]
fn multiple_modules_can_share_one_key_and_clearing_removes_only_that_module() {
    let mut core = Core::headless();
    core.set_module_keybind("autoclicker", 0x41)
        .expect("first bind");
    core.set_module_keybind("triggerbot", 0x41)
        .expect("shared module bind allowed");

    let keys = core.keybinds();
    assert_eq!(keys.module_keys.get("autoclicker").copied(), Some(0x41));
    assert_eq!(keys.module_keys.get("triggerbot").copied(), Some(0x41));

    let cleared = core.set_module_keybind("autoclicker", 0).expect("clear");
    assert_eq!(cleared.key, 0);
    assert_eq!(
        core.keybinds().module_keys.get("triggerbot").copied(),
        Some(0x41)
    );
}

#[test]
fn action_binds_can_share_keys_with_modules_and_other_triggers() {
    let mut core = Core::headless();
    core.set_module_keybind("autoclicker", 0x41).expect("bind");
    let keys = core
        .set_action_keybind("autoRod", 0x41)
        .expect("shared with module allowed");
    assert_eq!(keys.auto_rod_action_key, 0x41);

    let keys = core
        .set_action_keybind("throwpot", 0x41)
        .expect("shared with autoRod allowed");
    assert_eq!(keys.throwpot_action_key, 0x41);
    assert_eq!(core.profile_json()["throwpotActionKey"], 0x41);

    let keys = core
        .set_action_keybind("blockIn", 0x41)
        .expect("shared with other triggers allowed");
    assert_eq!(keys.block_in_action_key, 0x41);
    assert_eq!(core.profile_json()["blockInActionKey"], 0x41);

    let keys = core
        .set_action_keybind("clutch", 0x41)
        .expect("shared with other triggers allowed");
    assert_eq!(keys.clutch_action_key, 0x41);
    assert_eq!(core.profile_json()["clutchActionKey"], 0x41);
}

#[test]
fn an_unknown_action_and_an_out_of_range_code_are_refused() {
    let mut core = Core::headless();
    let error = core.set_action_keybind("nope", 0x41).expect_err("action");
    assert_eq!(error.code, CommandError::INVALID);
    assert!(error.message.contains("blockIn"), "{}", error.message);
    assert_eq!(
        core.set_action_keybind("throwpot", 999)
            .expect_err("code")
            .code,
        CommandError::INVALID
    );
    assert_eq!(
        core.set_module_keybind("autoclicker", -1)
            .expect_err("code")
            .code,
        CommandError::INVALID
    );
}

#[test]
fn a_capture_targets_a_module_or_an_action_and_nothing_else() {
    let mut core = Core::headless();
    assert_eq!(
        core.start_capture("triggerbot").expect("module"),
        Some("triggerbot".to_owned())
    );
    assert_eq!(core.capture_target().as_deref(), Some("triggerbot"));
    assert_eq!(
        core.start_capture("action:autoRod").expect("action"),
        Some("action:autoRod".to_owned())
    );
    assert_eq!(
        core.start_capture("action:blockin").expect("action"),
        Some("action:blockIn".to_owned()),
        "the capture target spells the action canonically"
    );
    core.cancel_capture();
    assert!(core.capture_target().is_none());
    assert!(core.start_capture("nope").is_err());
    assert!(core.start_capture("action:nope").is_err());
}

#[test]
fn applying_a_builtin_palette_writes_the_profile_theme_and_custom_ones_refuse() {
    let mut core = Core::headless();
    let profile = core.apply_palette("nord").expect("case-insensitive");
    assert_eq!(profile["guiTheme"], "Nord");

    let error = core.apply_palette("My Custom").expect_err("not built-in");
    assert_eq!(error.code, CommandError::INVALID);
    assert!(Core::custom_palette_refusal("saving a palette").is_not_backed());
}

#[test]
fn the_bridge_commands_refuse_rather_than_dropping_a_frame_on_a_floor() {
    let core = Core::headless();
    for error in [
        core.get_session().expect_err("no link"),
        core.restore_session().expect_err("no link"),
        core.join_server("mc.example.net", 25565)
            .expect_err("no link"),
    ] {
        assert_eq!(error.code, CommandError::UNAVAILABLE);
        assert!(error.message.contains("bridge link"));
    }
    // An unusable address is a caller error, not a link problem.
    assert_eq!(
        core.join_server("not a host", 25_565)
            .expect_err("bad address")
            .code,
        CommandError::INVALID
    );
}

#[test]
fn the_config_commands_round_trip_through_a_real_directory() {
    let root = tempfile::tempdir().expect("a scratch root");
    let store = aoko_platform::ProfileStore::new(root.path());
    store.initialize().expect("the directory");
    let mut core = Core::with_configs(
        aoko_core::runtime::Runtime::headless(),
        crate::host::profiles::Configs::at(store),
    );

    core.set_module_enabled("autoclicker", true).expect("on");
    assert_eq!(core.save_config("Daily", false).expect("save"), "Daily");
    assert_eq!(core.list_configs().expect("list"), vec!["Daily".to_owned()]);

    // A second config, then loading the first restores its switch.
    core.set_module_enabled("autoclicker", false).expect("off");
    core.load_config("Daily").expect("load");
    assert!(
        core.runtime().module_enabled("autoclicker"),
        "the switch came back with the config"
    );

    assert_eq!(
        core.delete_config("Daily").expect("delete"),
        Vec::<String>::new()
    );
    assert_eq!(
        core.delete_config("Daily").expect_err("gone").code,
        CommandError::INVALID
    );
    assert_eq!(
        core.save_config("  ", false).expect_err("no name").code,
        CommandError::INVALID
    );
}

/// The auto-save slot's name is not a name a saved config can take.
///
/// `config.json` is the slot the app adopts at startup and the one `Configs::list` hides, so a
/// named config written over it replaced the startup profile while staying invisible in the
/// picker: the save looked lost and the next launch loaded the wrong settings.
#[test]
fn the_reserved_auto_save_name_cannot_be_saved_over() {
    let root = tempfile::tempdir().expect("a scratch root");
    let store = aoko_platform::ProfileStore::new(root.path());
    store.initialize().expect("the directory");
    let mut core = Core::with_configs(
        aoko_core::runtime::Runtime::headless(),
        crate::host::profiles::Configs::at(store),
    );
    core.set_module_enabled("autoclicker", true).expect("on");

    for name in ["config", "Config", "CONFIG", " config "] {
        let error = core.save_config(name, false).expect_err("reserved");
        assert_eq!(error.code, CommandError::INVALID, "{name}");
        assert!(error.message.contains("auto-save slot"), "{name}");
    }

    // Nothing was written under the reserved name: the picker is still empty, which is the
    // half the collision used to invert — the file was replaced and the name stayed hidden.
    assert!(core.list_configs().expect("list").is_empty());

    // A name that merely contains the word is fine.
    assert_eq!(
        core.save_config("config 2", true).expect("saves"),
        "config 2"
    );
}

/// A typed name is create-only until the user agrees to replace what it collides with.
///
/// The card's name box used to save straight over an existing config, so a typo or a stale
/// name silently destroyed a saved one. `overwrite: false` is what the box now sends: the
/// collision comes back as [`CommandError::EXISTS`] for the card's "Overwrite '…'?" question,
/// and the file the user never picked is left exactly as it was. `true` is the second answer,
/// and it must genuinely replace the document.
#[test]
fn a_typed_name_is_create_only_until_the_overwrite_is_confirmed() {
    let root = tempfile::tempdir().expect("a scratch root");
    let store = aoko_platform::ProfileStore::new(root.path());
    store.initialize().expect("the directory");
    let mut core = Core::with_configs(
        aoko_core::runtime::Runtime::headless(),
        crate::host::profiles::Configs::at(store),
    );

    core.set_module_enabled("autoclicker", true).expect("on");
    assert_eq!(
        core.save_config("Daily", false).expect("create"),
        "Daily",
        "a name nothing owns is still created by a create-only save"
    );

    // The collision is refused and nothing is written: turning the switch off and asking again
    // must leave the saved document — and therefore the switch — alone.
    core.set_module_enabled("autoclicker", false).expect("off");
    let error = core.save_config("Daily", false).expect_err("taken");
    assert_eq!(error.code, CommandError::EXISTS);
    assert!(error.message.contains("'Daily'"), "{}", error.message);
    core.load_config("Daily").expect("load");
    assert!(
        core.runtime().module_enabled("autoclicker"),
        "the refused save left the existing config untouched"
    );

    // A collision the sanitised name creates is the same question, because the refusal names
    // the stem the store would have replaced.
    core.save_config("my_config", false).expect("create");
    let error = core.save_config("my/config", false).expect_err("taken");
    assert_eq!(error.code, CommandError::EXISTS);
    assert!(error.message.contains("'my_config'"), "{}", error.message);

    // The confirmed overwrite replaces the document, which is what the prompt promised.
    core.set_module_enabled("autoclicker", false).expect("off");
    assert_eq!(core.save_config("Daily", true).expect("overwrite"), "Daily");
    core.set_module_enabled("autoclicker", true).expect("on");
    core.load_config("Daily").expect("load");
    assert!(
        !core.runtime().module_enabled("autoclicker"),
        "the confirmed save replaced the old document"
    );
    assert_eq!(core.list_configs().expect("list").len(), 2);
}

/// `DevOnly` and bridge support are host rules, not card cosmetics.
///
/// `F2` and any hand-written IPC call reach `set_module_enabled` without going through a card,
/// so a guard that lived only in the UI let both enable a module whose card is hidden outside
/// Developer Mode, or one the attached bridge never advertised.
#[test]
fn a_dev_only_or_unsupported_module_cannot_be_enabled_from_the_host() {
    let mut core = Core::headless();

    // Kill Aura is `DevOnly`; Developer Mode is off by default.
    let error = core
        .set_module_enabled("killaura", true)
        .expect_err("dev only");
    assert_eq!(error.code, CommandError::INVALID);
    assert!(
        error.message.contains("Developer Mode"),
        "{}",
        error.message
    );

    // Triggerbot is not in the legacy fallback table, so no bridge has advertised it yet.
    let error = core
        .set_module_enabled("triggerbot", true)
        .expect_err("unsupported");
    assert_eq!(error.code, CommandError::INVALID);
    assert!(error.message.contains("not supported"), "{}", error.message);

    // Disabling never takes the guard: a module already on has to stay reachable.
    assert!(
        !core
            .set_module_enabled("killaura", false)
            .expect("off is always allowed")
            .enabled
    );

    // With Developer Mode on, the dev-only switch closes like any other.
    core.update_profile(&serde_json::json!({ "devMode": true }))
        .expect("dev mode");
    assert!(
        core.set_module_enabled("killaura", true)
            .expect("dev mode covers it")
            .enabled
    );
}

/// A bare IPv6 host and a custom port stay two fields, so the join keeps the port.
#[test]
fn a_bare_ipv6_host_and_a_custom_port_are_joined_as_two_fields() {
    let core = Core::headless();
    // No link up, so the refusal is the link's. An address the parser mangled would answer
    // `invalid` instead, which is the bug this pins: `::1` + 25566 used to become the host
    // `::1:25566` on the default port.
    let error = core.join_server("::1", 25_566).expect_err("no link");
    assert_eq!(error.code, CommandError::UNAVAILABLE, "{}", error.message);
}

/// An `ok: true` reply is the panel's sentence, not "sent".
///
/// `finish_command` is the half of the join that used to be missing: the waiter is registered
/// before the line is written, the reader resolves it off the `requestId`, and this is the mapping
/// from that result to what the tab shows.
#[test]
fn an_answered_command_reports_the_bridges_own_sentence() {
    let accepted = BridgeCommandResult::new(true, Some("join"), None, None, false, false, None);
    assert_eq!(
        answer(Ok(accepted)).expect("accepted"),
        "Join started. The client is connecting to the server."
    );
}

/// An `ok: false` reply is `unavailable`, carrying the mapped reason rather than the wire code.
///
/// The three refusals a join can hit are all one shape on the wire, and each has its own sentence:
/// `in_world` means the user has to disconnect first, `no_session` means they have to sign in.
#[test]
fn a_refused_command_is_unavailable_with_the_mapped_reason() {
    for (code, expected) in [
        (
            "in_world",
            "Return to the main menu before switching accounts.",
        ),
        (
            "no_session",
            "The game has no active session to connect with. Sign in to an account, then retry \
             the join.",
        ),
    ] {
        let refused =
            BridgeCommandResult::new(false, Some("join"), None, None, true, true, Some(code));
        let error = answer(Ok(refused)).expect_err("refused");
        assert_eq!(error.code, CommandError::UNAVAILABLE, "{code}");
        assert_eq!(error.message, expected, "{code}");
        assert_eq!(
            error.message,
            failure_message(code),
            "the protocol's own mapping, not a second copy of the sentences"
        );
    }
}

/// A reply that never came says why, and neither reason is a success.
#[test]
fn a_command_without_a_reply_reports_the_protocols_reason() {
    let timeout = answer(Err(CommandReplyError::Timeout)).expect_err("no answer");
    assert_eq!(timeout.code, CommandError::UNAVAILABLE);
    assert_eq!(
        timeout.message,
        failure_message(aoko_protocol::command_result::error::TIMEOUT)
    );
    assert!(
        timeout.message.contains("did not answer"),
        "{}",
        timeout.message
    );

    let dropped = answer(Err(CommandReplyError::Disconnected)).expect_err("link gone");
    assert_eq!(dropped.code, CommandError::UNAVAILABLE);
    assert_eq!(
        dropped.message,
        failure_message(aoko_protocol::command_result::error::CONNECTION_LOST)
    );
}

/// The store's registry is what `finish_command` waits on, proved on the real waiter.
///
/// The reply is resolved before the wait starts, which is the ordering a loopback bridge can
/// produce: the answer may already be waiting in the channel when the caller gets to it.
#[test]
fn finish_command_returns_what_the_reader_resolved() {
    let core = Core::headless();
    let pending = core.runtime().controller().store().pending_commands();

    let waiter = pending.register(11);
    assert!(pending.resolve(
        11,
        BridgeCommandResult::new(
            true,
            Some("getSession"),
            Some("Notch"),
            None,
            false,
            true,
            None
        ),
    ));
    assert_eq!(
        finish_command(waiter).expect("answered"),
        "Signed in as Notch."
    );

    let waiter = pending.register(12);
    assert!(pending.resolve(
        12,
        BridgeCommandResult::new(
            false,
            Some("getSession"),
            None,
            None,
            true,
            true,
            Some("in_world")
        ),
    ));
    let error = finish_command(waiter).expect_err("refused");
    assert_eq!(error.code, CommandError::UNAVAILABLE);
    assert_eq!(error.message, failure_message("in_world"));
}

/// A state event carries the capability revision of the payload it describes.
///
/// The window refetches `bootstrap` when that number moves, because the module support flags live
/// there and not in the event: without it, a handshake that landed after the window opened left
/// `Triggerbot` and `AutoTotem` disabled for the session.
#[test]
fn a_state_event_carries_the_capability_revision() {
    let mut core = Core::headless();
    let before = core.state(std::time::Instant::now()).capabilities_revision;

    core.runtime_mut().set_client_version(Some("26.1"));

    let after = core.state(std::time::Instant::now()).capabilities_revision;
    assert_eq!(
        after,
        before + 1,
        "the table the version seeds is a change the event reports"
    );
    assert!(core.runtime().module_supported("autototem"));
}
