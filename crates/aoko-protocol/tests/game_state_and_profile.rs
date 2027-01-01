//! Port of `Aoko.Tests/GameStateAndProfileTests.cs`.
//!
//! Two managed cases are out of scope for this crate and live elsewhere:
//! `ChestStealerCoordinateMapper_*` (Win32 client-rect scaling — `aoko-platform`) and
//! `ThemeManager_ContainsCuratedThemes` (palette tables — `aoko-core`).
//! `ProfileManager_*` splits: the directory helpers are pure path building and are
//! pinned here, while `InitializeProfileDirectory`/`TryWriteProfile` do file I/O and
//! belong to `aoko-platform`.

use aoko_protocol::config_payload::{module_list_style_to_index, ConfigPayload};
use aoko_protocol::hud::HudLayout;
use aoko_protocol::profile::{
    get_legacy_profiles_directory, get_profiles_directory, load_profile_from_json, to_profile_json,
    Profile,
};
use aoko_protocol::state::{ChestStealerSlot, ChestStealerState, EntityInfo, GameState};
use serde_json::Value;
use std::path::Path;

#[test]
fn visual_effects_preserve_old_defaults_and_clamp_profile_edits() {
    let old = load_profile_from_json(r#"{"name":"old"}"#).expect("old profile");
    assert!(!old.hit_particles_enabled && !old.jump_circles_enabled);
    assert!(old.closest_player_portrait && old.tnt_timer_pulse);
    assert_eq!(old.closest_player_mode, 0);
    assert!(!old.module_list_effects);
    let patch = serde_json::json!({
        "moduleListEffects": true,
        "hitParticlesEnabled": true, "jumpCirclesEnabled": true,
        "closestPlayerMode": 9, "closestPlayerPortrait": false,
        "hitParticleShape": -2, "hitParticleCount": 100,
        "jumpCircleRadius": 0, "trajectoryGlow": 130, "tntTimerPulse": false
    });
    let updated = aoko_protocol::profile::apply_patch(&old, &patch);
    assert!(updated.unknown.is_empty() && updated.problems.is_empty());
    let saved = to_profile_json(&updated.profile.expect("valid patch"));
    let p = load_profile_from_json(&saved).expect("round trip");
    assert!(p.hit_particles_enabled && p.jump_circles_enabled);
    assert!(p.module_list_effects);
    assert!(!p.closest_player_portrait && !p.tnt_timer_pulse);
    assert_eq!(p.closest_player_mode, 2);
    assert_eq!(p.hit_particle_shape, 0);
    assert_eq!(p.hit_particle_count, 32);
    assert_eq!(p.jump_circle_radius, 1);
    assert_eq!(p.trajectory_glow, 100);
}

fn state(text: &str) -> GameState {
    serde_json::from_str(text).expect("state decodes")
}

fn profile_node(profile: &Profile) -> Value {
    serde_json::from_str(&to_profile_json(profile)).expect("profile json")
}

#[test]
fn game_state_deserializes_expected_contract() {
    let state = state(
        r#"{
          "mapped": true,
          "guiOpen": false,
          "screenName": "HUD",
          "actionBar": "The theme is C_T",
          "health": 18.5,
          "viewportWidth": 1920,
          "viewportHeight": 1001,
          "entities": [
            { "sx": 120.5, "sy": 44.2, "dist": 3.25, "name": "Steve", "hp": 20.0 }
          ]
        }"#,
    );

    assert!(state.mapped);
    assert!(!state.gui_open);
    assert_eq!(state.screen_name, "HUD");
    assert_eq!(state.action_bar, "The theme is C_T");
    assert_eq!(state.health, 18.5);
    assert_eq!(state.viewport_width, 1920);
    assert_eq!(state.viewport_height, 1001);
    assert_eq!(state.entities.len(), 1);
    assert_eq!(state.entities[0].name, "Steve");
    assert_eq!(state.entities[0].distance(), 3.25);
}

#[test]
fn game_state_value_deserialization_matches_string_deserialization() {
    for hud_layout in [
        "",
        r#", "hudLayout": { "moduleList": { "x": 14, "y": 28 } }"#,
    ] {
        let json = format!(
            r#"{{
              "mapped": true,
              "guiOpen": false,
              "screenName": "HUD",
              "actionBar": "The theme is C_T",
              "health": 18.5,
              "viewportWidth": 1920,
              "viewportHeight": 1001,
              "entities": [
                {{ "sx": 120.5, "sy": 44.2, "dist": 3.25, "name": "Steve", "hp": 20.0 }}
              ]
              {hud_layout}
            }}"#
        );

        let from_string = state(&json);
        let node: Value = serde_json::from_str(&json).expect("json");
        let from_node: GameState = serde_json::from_value(node.clone()).expect("value to state");

        assert_eq!(from_string.mapped, from_node.mapped);
        assert_eq!(from_string.gui_open, from_node.gui_open);
        assert_eq!(from_string.screen_name, from_node.screen_name);
        assert_eq!(from_string.action_bar, from_node.action_bar);
        assert_eq!(from_string.health, from_node.health);
        assert_eq!(from_string.viewport_width, from_node.viewport_width);
        assert_eq!(from_string.viewport_height, from_node.viewport_height);
        assert_eq!(from_string.entities.len(), from_node.entities.len());
        assert_eq!(from_string.entities[0].name, from_node.entities[0].name);
        assert_eq!(
            from_string.entities[0].distance(),
            from_node.entities[0].distance()
        );
        assert_eq!(!hud_layout.is_empty(), node.get("hudLayout").is_some());
    }
}

#[test]
fn game_state_deserializes_chest_stealer_state() {
    let state = state(
        r#"{
          "mapped": true,
          "guiOpen": true,
          "screenName": "GuiChest",
          "chestStealerState": {
            "ready": true,
            "physical": true,
            "windowId": 2,
            "screenWidth": 854,
            "screenHeight": 480,
            "slots": [
              { "index": 4, "slotNumber": 4, "x": 381, "y": 128 }
            ]
          },
          "entities": []
        }"#,
    );

    let chest = state.chest_stealer_state.expect("chest stealer state");
    assert!(chest.ready);
    assert!(chest.physical);
    assert_eq!(chest.window_id, 2);
    assert_eq!(chest.slots.len(), 1);
    assert_eq!(chest.slots[0].x, 381);
}

#[test]
fn chest_stealer_state_deserializes_without_a_refill_payload() {
    // The slot and state defaults are the ones the native writer omits when they are
    // zero, so a sparse payload must still produce a usable snapshot.
    let state = state(r#"{"chestStealerState":{"ready":true,"slots":[{"slotNumber":9}]}}"#);

    let chest = state.chest_stealer_state.expect("chest stealer state");
    assert!(chest.ready);
    assert_eq!(
        chest.window_id, -1,
        "the managed default for a missing window"
    );
    assert_eq!(chest.slots[0].slot_number, 9);
    assert_eq!(chest.slots[0].index, 0);

    let empty = ChestStealerState::default();
    let slot = ChestStealerSlot {
        index: 0,
        slot_number: 0,
        x: 0,
        y: 0,
    };
    assert!(!empty.ready);
    assert!(empty.slots.is_empty());
    assert_eq!(slot.slot_number, 0);
    assert_eq!(EntityInfo::default().name, "");
}

#[test]
fn profile_default_values_remain_stable() {
    let profile = Profile::default();

    assert_eq!(profile.name, "Default");
    assert_eq!(profile.min_cps, 8.0);
    assert_eq!(profile.max_cps, 12.0);
    assert!(profile.left_click_enabled);
    assert!(!profile.triggerbot_enabled);
    assert!(!profile.kill_aura_enabled);
    assert_eq!(profile.kill_aura_range, 3.0);
    assert_eq!(profile.kill_aura_aim_range, 3.5);
    assert_eq!(profile.kill_aura_min_turn_speed, 10.0);
    assert_eq!(profile.kill_aura_max_turn_speed, 20.0);
    assert_eq!(profile.kill_aura_target_mode, "switch");
    assert_eq!(profile.kill_aura_switch_delay_ms, 350);
    assert_eq!(profile.kill_aura_randomization, 18);
    assert_eq!(profile.kill_aura_click_mode, "normal");
    assert_eq!(profile.kill_aura_min_cps, 14.0);
    assert_eq!(profile.kill_aura_max_cps, 14.0);
    assert_eq!(profile.kill_aura_fov, 360);
    assert_eq!(profile.kill_aura_rot_mode, "silent");
    assert!(!profile.kill_aura_require_press);
    assert!(profile.kill_aura_weapons_only);
    assert!(!profile.chest_stealer_enabled);
    assert_eq!(profile.chest_stealer_delay_ms, 120);
    assert!(profile.chest_stealer_menu_check());
    assert!(profile.chest_stealer_title_check());
    assert!(profile.chest_stealer_custom_items_check());
    assert!(profile.chest_stealer_physical_check());
    assert_eq!(profile.reach_chance, 100);
    assert_eq!(profile.module_keys.get("autoclicker"), Some(&0));
    assert!(profile.module_keys.contains_key("cheststealer"));
}

#[test]
fn profile_chest_stealer_menu_check_defaults_true_and_round_trips() {
    assert!(Profile::default().chest_stealer_menu_check());

    let mut profile = Profile::default();
    assert!(profile.set_chest_stealer_menu_check(false));

    let node = profile_node(&profile);
    assert_eq!(node["chestStealerMenuCheck"], false);

    let round = load_profile_from_json(&to_profile_json(&profile)).expect("profile");
    assert!(!round.chest_stealer_menu_check());
}

#[test]
fn profile_chest_stealer_sub_checks_default_true_and_round_trip() {
    let defaults = Profile::default();
    assert!(defaults.chest_stealer_title_check());
    assert!(defaults.chest_stealer_custom_items_check());
    assert!(defaults.chest_stealer_physical_check());

    let mut profile = Profile::default();
    profile.set_chest_stealer_title_check(false);
    profile.set_chest_stealer_custom_items_check(true);
    profile.set_chest_stealer_physical_check(false);

    let node = profile_node(&profile);
    assert_eq!(node["chestStealerTitleCheck"], false);
    assert_eq!(node["chestStealerCustomItemsCheck"], true);
    assert_eq!(node["chestStealerPhysicalCheck"], false);

    let round = load_profile_from_json(&to_profile_json(&profile)).expect("profile");
    assert!(!round.chest_stealer_title_check());
    assert!(round.chest_stealer_custom_items_check());
    assert!(!round.chest_stealer_physical_check());
}

#[test]
fn profile_legacy_menu_check_sets_sub_checks_when_omitted() {
    // The setter cascade from `WIRE_CONTRACT.md`: clearing the menu check clears the
    // three sub-checks it gates, even when the document omits them.
    let legacy_json = r#"{
        "name": "Legacy",
        "chestStealerMenuCheck": false
    }"#;

    let profile = load_profile_from_json(legacy_json).expect("profile");

    assert_eq!(profile.name, "Legacy");
    assert!(!profile.chest_stealer_menu_check());
    assert!(!profile.chest_stealer_title_check());
    assert!(!profile.chest_stealer_custom_items_check());
    assert!(!profile.chest_stealer_physical_check());
}

#[test]
fn profile_menu_check_setter_restores_the_sub_checks() {
    let mut profile = Profile::default();
    profile.set_chest_stealer_menu_check(false);
    assert!(!profile.chest_stealer_title_check());

    profile.set_chest_stealer_menu_check(true);
    assert!(profile.chest_stealer_menu_check());
    assert!(profile.chest_stealer_title_check());
    assert!(profile.chest_stealer_custom_items_check());
    assert!(profile.chest_stealer_physical_check());
}

#[test]
fn profile_camel_case_serialization_uses_expected_keys() {
    let mut profile = Profile::default();
    profile.name = "PvP".to_owned();
    profile.min_cps = 9.5;
    profile.triggerbot_enabled = true;
    profile.kill_aura_enabled = true;

    let node = profile_node(&profile);

    // `.NET`'s camelCase policy lowercases only the leading run of capitals, so a
    // trailing `CPS` stays upper case: the profile file has `minCPS`, not `minCps`.
    assert!(node.get("minCPS").is_some(), "{node}");
    assert!(node.get("minCps").is_none());
    assert_eq!(node["name"], "PvP");
    assert_eq!(node["minCPS"], 9.5);
    assert_eq!(node["triggerbotEnabled"], true);
    assert_eq!(node["killAuraEnabled"], true);
}

#[test]
fn profile_fight_status_defaults_disabled_and_serializes_round_trip() {
    let defaults = Profile::default();
    assert!(!defaults.fight_status_enabled);
    assert_eq!(defaults.module_keys.get("fightstatus"), Some(&0));

    let mut profile = Profile::default();
    profile.fight_status_enabled = true;

    let node = profile_node(&profile);
    assert_eq!(node["fightStatusEnabled"], true);

    let round = load_profile_from_json(&to_profile_json(&profile)).expect("profile");
    assert!(round.fight_status_enabled);
}

#[test]
fn nametag_opacity_defaults_clamps_and_reaches_the_bridge() {
    let default = Profile::default();
    assert_eq!(profile_node(&default)["nametagOpacity"], 100);
    for (saved, expected) in [(0, 0), (42, 42), (-1, 0), (101, 100)] {
        let json = serde_json::json!({ "nametagOpacity": saved }).to_string();
        let profile = load_profile_from_json(&json).expect("profile");
        assert_eq!(profile_node(&profile)["nametagOpacity"], expected);
    }

    let payload = ConfigPayload {
        nametag_opacity: 42,
        ..ConfigPayload::default()
    };
    let wire: Value =
        serde_json::from_str(&payload.to_line(&HudLayout::default())).expect("config");
    assert_eq!(wire["nametagOpacity"], 42);
}

#[test]
fn profile_anti_debuff_defaults_false() {
    assert!(!Profile::default().anti_debuff_enabled);
}

#[test]
fn profile_anti_debuff_serializes_round_trip() {
    let mut profile = Profile::default();
    profile.anti_debuff_enabled = true;

    let node = profile_node(&profile);
    assert_eq!(node["antiDebuffEnabled"], true);

    let round = load_profile_from_json(&to_profile_json(&profile)).expect("profile");
    assert!(round.anti_debuff_enabled);
}

#[test]
fn profile_new_modules_default_false_and_serialize_round_trip() {
    #[derive(Clone, Copy)]
    enum Field {
        FastPlace,
        NoHurtCam,
        Sprint,
        TntTimer,
        WTap,
        JumpReset,
        HitSelect,
        Trajectories,
        MurderMystery,
        BreakProgress,
        Radar,
        PlayerEsp,
        Pointers,
        Fullbright,
        NoJumpDelay,
        Freecam,
        BaseFinder,
        BlockIn,
    }

    let cases = [
        (Field::FastPlace, "fastPlaceEnabled"),
        (Field::NoHurtCam, "noHurtCamEnabled"),
        (Field::Sprint, "sprintEnabled"),
        (Field::TntTimer, "tntTimerEnabled"),
        (Field::WTap, "wTapEnabled"),
        (Field::JumpReset, "jumpResetEnabled"),
        (Field::HitSelect, "hitSelectEnabled"),
        (Field::Trajectories, "trajectoriesEnabled"),
        (Field::MurderMystery, "murderMysteryEnabled"),
        (Field::BreakProgress, "breakProgressEnabled"),
        (Field::Radar, "radarEnabled"),
        (Field::PlayerEsp, "playerEspEnabled"),
        (Field::Pointers, "pointersEnabled"),
        (Field::Fullbright, "fullbrightEnabled"),
        (Field::NoJumpDelay, "noJumpDelayEnabled"),
        (Field::Freecam, "freecamEnabled"),
        (Field::BaseFinder, "baseFinderEnabled"),
        (Field::BlockIn, "blockInEnabled"),
    ];

    for (field, json_key) in cases {
        let is_enabled = |profile: &Profile| match field {
            Field::FastPlace => profile.fast_place_enabled,
            Field::NoHurtCam => profile.no_hurt_cam_enabled,
            Field::Sprint => profile.sprint_enabled,
            Field::TntTimer => profile.tnt_timer_enabled,
            Field::WTap => profile.wtap_enabled,
            Field::JumpReset => profile.jump_reset_enabled,
            Field::HitSelect => profile.hit_select_enabled,
            Field::Trajectories => profile.trajectories_enabled,
            Field::MurderMystery => profile.murder_mystery_enabled,
            Field::BreakProgress => profile.break_progress_enabled,
            Field::Radar => profile.radar_enabled,
            Field::PlayerEsp => profile.player_esp_enabled,
            Field::Pointers => profile.pointers_enabled,
            Field::Fullbright => profile.fullbright_enabled,
            Field::NoJumpDelay => profile.no_jump_delay_enabled,
            Field::Freecam => profile.freecam_enabled,
            Field::BaseFinder => profile.base_finder_enabled,
            Field::BlockIn => profile.block_in_enabled,
        };
        let set_enabled = |profile: &mut Profile, value: bool| match field {
            Field::FastPlace => profile.fast_place_enabled = value,
            Field::NoHurtCam => profile.no_hurt_cam_enabled = value,
            Field::Sprint => profile.sprint_enabled = value,
            Field::TntTimer => profile.tnt_timer_enabled = value,
            Field::WTap => profile.wtap_enabled = value,
            Field::JumpReset => profile.jump_reset_enabled = value,
            Field::HitSelect => profile.hit_select_enabled = value,
            Field::Trajectories => profile.trajectories_enabled = value,
            Field::MurderMystery => profile.murder_mystery_enabled = value,
            Field::BreakProgress => profile.break_progress_enabled = value,
            Field::Radar => profile.radar_enabled = value,
            Field::PlayerEsp => profile.player_esp_enabled = value,
            Field::Pointers => profile.pointers_enabled = value,
            Field::Fullbright => profile.fullbright_enabled = value,
            Field::NoJumpDelay => profile.no_jump_delay_enabled = value,
            Field::Freecam => profile.freecam_enabled = value,
            Field::BaseFinder => profile.base_finder_enabled = value,
            Field::BlockIn => profile.block_in_enabled = value,
        };

        let default_profile = Profile::default();
        assert!(
            !is_enabled(&default_profile),
            "{json_key} must default false"
        );

        let mut enabled_profile = Profile::default();
        set_enabled(&mut enabled_profile, true);

        let node = profile_node(&enabled_profile);
        assert_eq!(node[json_key], true, "{json_key}");

        let round = load_profile_from_json(&to_profile_json(&enabled_profile)).expect("profile");
        assert!(is_enabled(&round), "{json_key} must survive the round trip");
    }
}

#[test]
fn config_payload_defaults_dash_the_gtb_strings() {
    // `Clicker` initialises `_gtbCurrentHint` and `_gtbMatchesPreview` to `"-"`, not to
    // an empty string: the shipped UI renders a dash until the solver has a hint, and
    // the bridge parses whatever config it is given.
    let payload = ConfigPayload::default();

    assert_eq!(payload.gtb_hint, "-");
    assert_eq!(payload.gtb_preview, "-");
    assert_eq!(payload.gtb_count, 0);

    let line = payload.to_line(&HudLayout::default());
    assert!(
        line.contains("\"gtbHint\":\"-\""),
        "{}",
        &line[..line.len().min(200)]
    );
    assert!(
        line.contains("\"gtbPreview\":\"-\""),
        "{}",
        &line[..line.len().min(200)]
    );
    assert!(
        line.contains("\"gtbCount\":0"),
        "{}",
        &line[..line.len().min(200)]
    );
}

#[test]
fn profile_directories_use_the_aoko_and_legacy_folders() {
    let app_data = Path::new("/tmp/aoko-appdata");

    assert_eq!(
        get_profiles_directory(app_data),
        app_data.join("Aoko").join("profiles")
    );
    assert_eq!(
        get_legacy_profiles_directory(app_data),
        app_data.join("LegoClicker").join("profiles")
    );
}

#[test]
fn profile_unknown_fields_are_ignored_and_missing_fields_default() {
    let profile = load_profile_from_json(
        r#"{"name":"Kept","futureField":{"nested":1},"futureList":[1,2,3]}"#,
    )
    .expect("profile");

    assert_eq!(profile.name, "Kept");
    assert_eq!(profile.min_cps, 8.0, "missing fields keep their default");
    assert!(profile.left_click_enabled);

    let round = load_profile_from_json(&to_profile_json(&profile)).expect("profile");
    assert_eq!(round.name, "Kept");
}

#[test]
fn existing_profiles_round_trip_byte_stable() {
    // Indented output plus a stable key order means an untouched profile is rewritten
    // identically, which is what lets the shipped app reload its own file.
    let mut profile = Profile::default();
    profile.name = "Round Trip".to_owned();
    profile.kill_aura_settings.set_rotations("grok");
    profile.set_auto_rod_slot_mode(2);

    let first = to_profile_json(&profile);
    let reloaded = load_profile_from_json(&first).expect("profile");
    let second = to_profile_json(&reloaded);

    assert_eq!(first, second);
    assert!(first.contains("\n  \""), "output is indented");
    // `File.WriteAllText` writes the serialiser output verbatim, and
    // `System.Text.Json` does not terminate with a newline.
    assert!(!first.ends_with('\n'), "no trailing newline");
    assert!(first.ends_with('}'), "one JSON object, no wrapper");
}

#[test]
fn module_list_style_to_index_maps_all_styles() {
    let cases = [
        ("Default", 0),
        ("default", 0),
        ("Minimal", 1),
        ("minimal", 1),
        ("Outlined", 2),
        ("outlined", 2),
        ("Glass", 3),
        ("glass", 3),
        ("Bold", 4),
        ("bold", 4),
        ("Classic", 5),
        ("classic", 5),
        ("Modern", 6),
        ("modern", 6),
        ("Eclipse", 7),
        (" eclipse ", 7),
        ("Unknown", 0),
    ];

    for (style, expected) in cases {
        assert_eq!(
            module_list_style_to_index(Some(style)),
            expected,
            "style {style:?}"
        );
    }

    assert_eq!(module_list_style_to_index(None), 0);
}

#[test]
fn auto_rod_slot_mode_clamps_like_the_managed_setter() {
    let mut profile = Profile::default();

    profile.set_auto_rod_slot_mode(99);
    assert_eq!(profile.auto_rod_slot_mode(), 9, "clamped to the hotbar");
    assert!(profile.auto_rod_extension_ticks() == 0 || profile.auto_rod_extension_ticks() > 0);
}

#[test]
fn freecam_speed_clamps_and_rejects_non_finite() {
    assert_eq!(Profile::default().freecam_speed, 1.0);
    for (raw, expected) in [
        ("0.05", 0.2_f32),
        ("1.5", 1.5_f32),
        ("9.9", 5.0_f32),
        // Overflows f32 to infinity; non-finite values reset to 1.0.
        ("1e39", 1.0_f32),
    ] {
        let json = format!(r#"{{"freecamSpeed": {raw}}}"#);
        let profile = load_profile_from_json(&json).expect("profile");
        assert!(
            (profile.freecam_speed - expected).abs() < 1e-4,
            "raw={raw} got={} expected={expected}",
            profile.freecam_speed
        );
    }
    let nan_profile = load_profile_from_json(r#"{"freecamSpeed": "NaN"}"#).expect("profile");
    assert_eq!(
        nan_profile.freecam_speed, 1.0,
        "wrong-typed freecamSpeed falls back to the default"
    );
}

#[test]
fn base_finder_settings_default_and_clamp() {
    let defaults = Profile::default();
    assert!(!defaults.base_finder_enabled);
    assert_eq!(defaults.base_finder_range, 8);
    assert_eq!(defaults.base_finder_min_score, 6);
    assert_eq!(defaults.base_finder_min_spawn_dist, 0);
    assert!(defaults.base_finder_ignore_natural);
    assert!(defaults.base_finder_columns);
    assert!(defaults.base_finder_tracers);
    assert!(defaults.base_finder_hud);
    assert!(defaults.base_finder_notify);
    assert!(!defaults.base_finder_save_log);
    assert!(defaults.base_finder_entities);
    assert!(!defaults.base_finder_tunnels);
    assert!(defaults.base_finder_persist);
    assert!(!defaults.base_finder_auto_rtp);
    assert_eq!(defaults.base_finder_rtp_delay_sec, 20);

    let clamped = load_profile_from_json(
        r#"{"baseFinderRange": 99, "baseFinderMinScore": -5, "baseFinderMinSpawnDist": 500000, "baseFinderRtpDelaySec": 500}"#,
    )
    .expect("profile");
    assert_eq!(clamped.base_finder_range, 16);
    assert_eq!(clamped.base_finder_min_score, 2);
    assert_eq!(clamped.base_finder_min_spawn_dist, 20000);
    assert_eq!(clamped.base_finder_rtp_delay_sec, 120);

    let low = load_profile_from_json(
        r#"{"baseFinderRange": 0, "baseFinderMinScore": 999, "baseFinderMinSpawnDist": -100, "baseFinderRtpDelaySec": 1}"#,
    )
    .expect("profile");
    assert_eq!(low.base_finder_range, 2);
    assert_eq!(low.base_finder_min_score, 100);
    assert_eq!(low.base_finder_min_spawn_dist, 0);
    assert_eq!(low.base_finder_rtp_delay_sec, 10);
}
