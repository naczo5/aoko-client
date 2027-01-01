use super::*;
use crate::app::AppController;
use crate::loops::LoopSense;
use crate::runtime::sense::ControllerSense;
use crate::runtime::supervision::loop_for;
use crate::runtime::Runtime;
use crate::runtime::StepClock;
use crate::Clock;
use crate::Sleeper;
use aoko_platform::WindowInspector;
use aoko_protocol::module_catalog::EnabledFlag;
use aoko_protocol::module_catalog::{self as module_catalog};
use aoko_protocol::profile::Profile;
use std::sync::Arc;
use std::time::Duration;

/// The switch is the supervisor's only trigger: enabling a loop-driving module starts
/// the bundle, and turning the last one off stops it.
///
/// `autoclicker` is the catalog entry whose flag is `EnabledFlag::LeftClick`, and
/// `LeftClick` is the flag [`loop_for`] names `click-left`, so this is the click loop
/// asked about by name rather than by index.
#[test]
fn enabling_a_loop_module_starts_supervision_and_disabling_stops_it() {
    let controller = Arc::new(AppController::default());
    let source = Arc::new(StepClock::new());
    let clock: Arc<dyn Clock> = source.clone();
    let sleeper: Arc<dyn Sleeper> = source.clone();

    let mut runtime = Runtime::with_time(Arc::clone(&controller), clock, sleeper);
    runtime.start_supervision();

    assert!(runtime.loop_names().is_empty(), "nothing is on yet");
    assert_eq!(runtime.loops_owned(), 0);

    runtime.set_module_enabled("autoclicker", true);

    let names = runtime.loop_names();
    assert!(
        names.contains(&"click-left"),
        "the click loop must be registered by name: {names:?}"
    );
    assert_eq!(
        runtime.loops_owned(),
        7,
        "the bundle owns one thread per body: {names:?}"
    );

    runtime.set_module_enabled("autoclicker", false);

    assert!(
        runtime.loop_names().is_empty(),
        "the last loop-driving module off stops the bundle"
    );
    assert_eq!(runtime.loops_owned(), 0);
}

/// The two container modules drive bodies of their own, and the bundle outlives one of them.
///
/// `cheststealer` and `refill` had no `loop_for` arm, so their cards started no thread and
/// neither could press a button. The second half is the supervision rule the other five
/// already followed: one driver off is not the bundle off — the remaining module's body is
/// still allowed to act, and the body whose switch went off parks on it.
#[test]
fn the_container_modules_drive_their_own_bodies_and_one_driver_off_keeps_the_bundle() {
    let controller = Arc::new(AppController::default());
    let source = Arc::new(StepClock::new());
    let clock: Arc<dyn Clock> = source.clone();
    let sleeper: Arc<dyn Sleeper> = source.clone();

    let mut runtime = Runtime::with_time(controller, clock, sleeper);
    runtime.start_supervision();

    runtime.set_module_enabled("cheststealer", true);
    let names = runtime.loop_names();
    assert!(
        names.contains(&"chest-stealer"),
        "the chest stealer must be registered by name: {names:?}"
    );
    assert_eq!(runtime.loops_owned(), 7);

    runtime.set_module_enabled("refill", true);
    assert!(runtime.loop_names().contains(&"refill"));

    runtime.set_module_enabled("cheststealer", false);
    assert_eq!(
        runtime.loops_owned(),
        7,
        "refill is still a driver, so the bundle stays up"
    );

    runtime.set_module_enabled("refill", false);
    assert!(
        runtime.loop_names().is_empty(),
        "the last driver off stops every body"
    );
    assert_eq!(runtime.loops_owned(), 0);
}

/// A module that is only a setting starts nothing, even with supervision on.
#[test]
fn a_setting_only_module_starts_no_loops() {
    let controller = Arc::new(AppController::default());
    let source = Arc::new(StepClock::new());
    let clock: Arc<dyn Clock> = source.clone();
    let sleeper: Arc<dyn Sleeper> = source.clone();

    let mut runtime = Runtime::with_time(controller, clock, sleeper);
    runtime.start_supervision();
    runtime.set_module_enabled("jitter", true);

    assert!(runtime.module_enabled("jitter"));
    assert!(runtime.loop_names().is_empty(), "jitter is a setting");
    assert_eq!(runtime.loops_owned(), 0);
}

/// A headless runtime starts nothing, whatever its switches do.
///
/// This is what keeps the suite and the capture harness free of automation threads: the
/// supervisor is off until `start_supervision`, and only the shipped path calls that.
#[test]
fn a_headless_runtime_starts_no_loops() {
    let mut runtime = Runtime::headless();

    assert!(runtime.loop_names().is_empty());
    assert_eq!(runtime.loops_owned(), 0);

    runtime.set_module_enabled("autoclicker", true);

    assert!(
        runtime.module_enabled("autoclicker"),
        "the switch still works"
    );
    assert!(
        runtime.loop_names().is_empty(),
        "no supervision, no threads"
    );
    assert_eq!(runtime.loops_owned(), 0);
}

// ---- playtime ---------------------------------------------------------------------

/// The session timer counts the seconds the clock moves, and only those.
///
/// The clock is [`StepClock`], so nothing here waits: `advance` is what crosses a second.
/// The game is reported foreground through the same `ControllerSense` the click bodies
/// read, over a fake window inspector — no window is opened and nothing is injected.
#[test]
fn the_session_timer_counts_playtime_from_the_clock() {
    let controller = Arc::new(AppController::default());
    let source = Arc::new(StepClock::new());
    let clock: Arc<dyn Clock> = source.clone();
    let sleeper: Arc<dyn Sleeper> = source.clone();
    let mut runtime = Runtime::with_time(Arc::clone(&controller), clock, sleeper);

    let game: Arc<dyn WindowInspector> = Arc::new(FakeWindows {
        foreground: Some(window("Minecraft 1.8.9", "java")),
        cursor: None,
    });
    let sense: Arc<dyn LoopSense> =
        Arc::new(ControllerSense::new(Arc::clone(&controller), Some(game)));

    // Before the session starts nothing counts, however far the clock moves.
    source.advance(Duration::from_secs(3));
    assert_eq!(runtime.sample_playtime(), 0, "no session, no tick");
    assert_eq!(runtime.stats().total_playtime(), Duration::ZERO);

    runtime.start_session_with(Arc::clone(&sense));

    source.advance(Duration::from_secs(3));
    assert_eq!(runtime.sample_playtime(), 3, "three whole seconds");
    assert_eq!(
        runtime.stats().total_playtime(),
        Duration::from_secs(3),
        "the tracker adds one second per sample"
    );

    // Half a second is not a sample, and it is not lost either: the next half completes
    // the second, which is what keeps the count from drifting behind the clock.
    source.advance(Duration::from_millis(500));
    assert_eq!(runtime.sample_playtime(), 0, "half a second is no sample");
    source.advance(Duration::from_millis(500));
    assert_eq!(runtime.sample_playtime(), 1, "the remainder is carried");
    assert_eq!(runtime.stats().total_playtime(), Duration::from_secs(4));

    // A closed window stops the counting and keeps the total, as `OnClosed` does.
    runtime.stop_session();
    source.advance(Duration::from_secs(10));
    assert_eq!(
        runtime.sample_playtime(),
        0,
        "a closed session counts nothing"
    );
    assert_eq!(
        runtime.stats().total_playtime(),
        Duration::from_secs(4),
        "StopSessionTimer disposes the timer, not the total"
    );
}

/// The two ways playtime must not accrue: no session at all, and an open menu.
///
/// A headless runtime never starts a session, so it samples nothing. The second half is
/// the tracker's own gate: connected, game foreground, cursor drawn and `GuiOpen` set is a
/// blocking GUI, and `StatsTracker.record_playtime_sample` returns before adding the second.
#[test]
fn playtime_counts_nothing_without_a_session_or_behind_an_open_menu() {
    use aoko_protocol::state::GameState;

    let mut headless = Runtime::headless();
    assert_eq!(headless.sample_playtime(), 0);
    assert_eq!(headless.stats().total_playtime(), Duration::ZERO);

    let controller = Arc::new(AppController::default());
    let source = Arc::new(StepClock::new());
    let clock: Arc<dyn Clock> = source.clone();
    let sleeper: Arc<dyn Sleeper> = source.clone();
    let mut runtime = Runtime::with_time(Arc::clone(&controller), clock, sleeper);

    let game: Arc<dyn WindowInspector> = Arc::new(FakeWindows {
        foreground: Some(window("Minecraft 1.8.9", "java")),
        cursor: Some(true),
    });
    runtime.start_session_with(Arc::new(ControllerSense::new(
        Arc::clone(&controller),
        Some(game),
    )));

    controller.store().set_connected(true);
    controller.store().publish(
        GameState {
            gui_open: true,
            ..GameState::default()
        },
        source.now(),
    );

    source.advance(Duration::from_secs(2));
    assert_eq!(runtime.sample_playtime(), 2, "the seconds were offered");
    assert_eq!(
        runtime.stats().total_playtime(),
        Duration::ZERO,
        "the tracker refuses them: connected, menu open, cursor drawn"
    );
}

// ---- platform surfaces: the decision, and the sense behind it -------------------

/// The table is anchored to the catalog, not to a list of spellings.
///
/// Every id that answers "yes" must be a real `module_catalog::ALL` entry, the set of
/// them must be the seven bodies `ClickerLoops` starts, and the names must be the strings
/// those bodies register — a rename on either side fails here rather than leaving a
/// switch that starts a loop it cannot name.
#[test]
fn every_loop_driver_is_a_catalog_entry() {
    let mut drivers: Vec<&'static str> = module_catalog::ALL
        .iter()
        .filter(|entry| loop_for(entry.enabled_flag).is_some())
        .map(|entry| entry.id)
        .collect();
    drivers.sort_unstable();

    assert_eq!(
        drivers,
        vec![
            "aimassist",
            "autoclicker",
            "cheststealer",
            "pixelpartyassist",
            "refill",
            "rightclick",
            "triggerbot"
        ]
    );

    let mut names: Vec<&str> = module_catalog::ALL
        .iter()
        .filter_map(|entry| loop_for(entry.enabled_flag))
        .collect();
    names.sort_unstable();

    assert_eq!(
        names,
        vec![
            "aim-assist",
            "chest-stealer",
            "click-left",
            "click-right",
            "pixel-party",
            "refill",
            "triggerbot"
        ]
    );

    assert!(loop_for(EnabledFlag::Never).is_none(), "panic has no loop");
    assert!(
        loop_for(EnabledFlag::Jitter).is_none(),
        "a click setting, not a loop"
    );
    assert!(
        loop_for(EnabledFlag::HudEditorActive).is_none(),
        "the HUD editor is a modal, not a thread"
    );
}

/// A loaded profile is masked against the legacy table before its switches reach the wire.
#[test]
fn a_loaded_profile_cannot_enable_modern_only_modules_on_a_legacy_bridge() {
    let controller = Arc::new(AppController::default());
    let mut profile = Profile::default();
    profile.dev_mode = true;
    profile.auto_totem_enabled = true;
    profile.auto_mace_enabled = true;
    profile.auto_crystal_enabled = true;
    profile.anchor_aura_enabled = true;
    profile.triggerbot_enabled = true;
    profile.refill_enabled = true;
    controller.replace_profile(profile.clone());
    assert!(controller.is_module_enabled(EnabledFlag::AutoTotem));

    // Startup adoption and a later explicit apply must both mask the same saved switches.
    let mut runtime = Runtime::new(Arc::clone(&controller));
    runtime.set_client_version(Some("1.8.9"));
    assert!(!runtime.module_enabled("autototem"));
    runtime.apply_profile(profile);

    for id in [
        "autototem",
        "automace",
        "autocrystal",
        "anchoraura",
        "triggerbot",
    ] {
        assert!(!runtime.module_enabled(id), "{id} must be masked on legacy");
    }
    assert!(
        runtime.module_enabled("refill"),
        "a supported module stays enabled"
    );

    let payload = runtime.controller().config_payload();
    assert!(!payload.auto_totem_enabled);
    assert!(!payload.auto_mace_enabled);
    assert!(!payload.auto_crystal_enabled);
    assert!(!payload.anchor_aura_enabled);
    assert!(!payload.triggerbot);
    assert!(payload.refill_enabled);
    assert!(
        runtime.controller().profile().auto_totem_enabled,
        "masking changes live switches, not the saved profile fields"
    );
}

/// A saved modern-only switch must not be dropped merely because the client version was
/// unknown at `Runtime::new` / supervision startup.
#[test]
fn saved_modern_only_switches_survive_unknown_version_startup_until_modern_resolution() {
    let controller = Arc::new(AppController::default());
    let mut profile = Profile::default();
    profile.dev_mode = true;
    profile.auto_totem_enabled = true;
    profile.auto_mace_enabled = true;
    profile.auto_crystal_enabled = true;
    profile.anchor_aura_enabled = true;
    profile.triggerbot_enabled = true;
    controller.replace_profile(profile.clone());

    let source = Arc::new(StepClock::new());
    let clock: Arc<dyn Clock> = source.clone();
    let sleeper: Arc<dyn Sleeper> = source.clone();
    let mut runtime = Runtime::with_time(Arc::clone(&controller), clock, sleeper);

    let modern_only = [
        "autototem",
        "automace",
        "autocrystal",
        "anchoraura",
        "triggerbot",
    ];
    for id in modern_only {
        assert!(
            runtime.module_enabled(id),
            "{id} must survive unknown-version construction"
        );
    }

    // An explicit apply before the version is known must defer the capability mask too.
    runtime.apply_profile(profile.clone());
    for id in modern_only {
        assert!(
            runtime.module_enabled(id),
            "{id} must survive an apply while the version is unknown"
        );
    }

    runtime.start_supervision();
    for id in modern_only {
        assert!(
            runtime.module_enabled(id),
            "{id} must survive startup supervision while the version is unknown"
        );
    }

    runtime.set_client_version(Some("26.1"));
    for id in modern_only {
        assert!(
            runtime.module_enabled(id),
            "{id} must still be on once the version resolves to 26.1"
        );
    }
    runtime.apply_profile(profile);
    for id in modern_only {
        assert!(
            runtime.module_enabled(id),
            "{id} must remain on after an explicit apply on 26.1"
        );
    }
    runtime.stop_loops("test cleanup");
}

/// A resolved legacy version still masks saved modern-only switches, one-way until re-apply.
#[test]
fn legacy_version_still_masks_saved_modern_only_switches() {
    let controller = Arc::new(AppController::default());
    let mut profile = Profile::default();
    profile.dev_mode = true;
    profile.auto_totem_enabled = true;
    profile.triggerbot_enabled = true;
    controller.replace_profile(profile.clone());

    let mut runtime = Runtime::new(Arc::clone(&controller));
    assert!(
        runtime.module_enabled("autototem") && runtime.module_enabled("triggerbot"),
        "unknown-version startup leaves the saved switches alone"
    );

    runtime.set_client_version(Some("1.8.9"));
    for id in ["autototem", "triggerbot"] {
        assert!(!runtime.module_enabled(id), "{id} must be masked on legacy");
    }

    runtime.set_client_version(Some("26.1"));
    for id in ["autototem", "triggerbot"] {
        assert!(
            !runtime.module_enabled(id),
            "{id} stays masked until an explicit re-apply"
        );
    }

    runtime.apply_profile(profile);
    for id in ["autototem", "triggerbot"] {
        assert!(
            runtime.module_enabled(id),
            "{id} returns on explicit re-apply"
        );
    }
}

/// A broader table does not undo a mask; only an explicit profile re-apply does.
#[test]
fn capability_masking_is_one_way_until_explicit_reapply() {
    let mut runtime = Runtime::headless();
    let mut profile = Profile::default();
    profile.dev_mode = true;
    profile.triggerbot_enabled = true;

    runtime.set_client_version(Some("26.1"));
    runtime.apply_profile(profile.clone());
    assert!(runtime.module_enabled("triggerbot"));

    runtime.set_client_version(Some("1.8.9"));
    assert!(!runtime.module_enabled("triggerbot"));

    runtime.set_client_version(Some("26.1"));
    assert!(
        !runtime.module_enabled("triggerbot"),
        "broadening the table must not restore a masked switch"
    );

    runtime.apply_profile(profile);
    assert!(
        runtime.module_enabled("triggerbot"),
        "an explicit re-apply seeds and masks against the current table"
    );
}

/// A narrowed table stops a running loop bundle on the next runtime tick.
#[test]
fn narrowing_capabilities_reconciles_loops_on_the_next_tick() {
    let controller = Arc::new(AppController::default());
    let source = Arc::new(StepClock::new());
    let clock: Arc<dyn Clock> = source.clone();
    let sleeper: Arc<dyn Sleeper> = source.clone();
    let mut runtime = Runtime::with_time(controller, clock, sleeper);

    runtime.set_client_version(Some("26.1"));
    runtime.start_supervision();
    runtime.set_module_enabled("triggerbot", true);
    assert!(runtime.module_enabled("triggerbot"));
    assert_eq!(runtime.loops_owned(), 7);

    runtime.set_client_version(Some("1.8.9"));
    assert!(!runtime.module_enabled("triggerbot"));
    runtime.poll_module_keys();
    assert_eq!(runtime.loops_owned(), 0);
}
