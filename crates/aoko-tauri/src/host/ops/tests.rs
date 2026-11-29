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
fn a_second_bind_on_one_key_is_refused_and_clearing_is_allowed() {
    let mut core = Core::headless();
    core.set_module_keybind("autoclicker", 0x41)
        .expect("first bind");
    let error = core
        .set_module_keybind("triggerbot", 0x41)
        .expect_err("already bound");
    assert!(error.message.contains("module:autoclicker"));

    // Re-binding the same module is not a conflict with itself.
    core.set_module_keybind("autoclicker", 0x41)
        .expect("same owner");

    // Zero clears, and a cleared key is free for another module.
    let cleared = core.set_module_keybind("autoclicker", 0).expect("clear");
    assert_eq!(cleared.key, 0);
    core.set_module_keybind("triggerbot", 0x41)
        .expect("now free");
}

#[test]
fn an_action_bind_refuses_a_key_a_module_holds_and_reports_the_table() {
    let mut core = Core::headless();
    core.set_module_keybind("autoclicker", 0x41).expect("bind");
    let error = core
        .set_action_keybind("autoRod", 0x41)
        .expect_err("occupied");
    assert!(error.message.contains("module:autoclicker"));

    let keys = core.set_action_keybind("autoRod", 0x52).expect("free key");
    assert_eq!(keys.auto_rod_action_key, 0x52);
    assert_eq!(core.profile_json()["autoRodActionKey"], 0x52);
}

#[test]
fn an_unknown_action_and_an_out_of_range_code_are_refused() {
    let mut core = Core::headless();
    assert_eq!(
        core.set_action_keybind("nope", 0x41)
            .expect_err("action")
            .code,
        CommandError::INVALID
    );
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
    assert_eq!(core.save_config("Daily").expect("save"), "Daily");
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
        core.save_config("  ").expect_err("no name").code,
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
        let error = core.save_config(name).expect_err("reserved");
        assert_eq!(error.code, CommandError::INVALID, "{name}");
        assert!(error.message.contains("auto-save slot"), "{name}");
    }

    // Nothing was written under the reserved name: the picker is still empty, which is the
    // half the collision used to invert — the file was replaced and the name stayed hidden.
    assert!(core.list_configs().expect("list").is_empty());

    // A name that merely contains the word is fine.
    assert_eq!(core.save_config("config 2").expect("saves"), "config 2");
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
