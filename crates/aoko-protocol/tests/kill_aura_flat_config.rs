//! The flat Kill Aura settings-card fields and the nested `killAuraSettings` object must
//! describe one effective configuration.

use aoko_protocol::profile::{
    apply_patch, load_profile, load_profile_from_json, to_profile_json, Profile,
    PROFILE_SCHEMA_VERSION,
};
use serde_json::{json, Value};

fn stale_document(schema_version: i64) -> String {
    json!({
        "schemaVersion": schema_version,
        // What the settings card shows: Silent / 3.0 / 8-12 / require press / weapons only / single.
        "killAuraRange": 3.0,
        "killAuraMinCps": 8.0,
        "killAuraMaxCps": 12.0,
        "killAuraFov": 120,
        "killAuraRotMode": "silent",
        "killAuraRequirePress": true,
        "killAuraWeaponsOnly": true,
        "killAuraTargetMode": "single",
        "killAuraClickMode": "normal",
        // What the stale nested object still says.
        "killAuraSettings": {
            "attackRange": 4.6,
            "minCps": 8,
            "maxCps": 13,
            "fov": 90,
            "rotations": "legit",
            "requirePress": false,
            "weaponsOnly": false,
            "mode": "switch",
            "cpsMode": "record",
            // Fields the flat controls do not represent must survive.
            "autoBlock": "morden",
            "moveFix": "strict",
            "smoothing": 7,
            "sort": "fov",
            "switchDelay": 300,
            "bosses": true,
            "futureNestedKey": 42
        }
    })
    .to_string()
}

#[test]
fn profile_defaults_agree_between_flat_and_nested_fields() {
    let profile = Profile::default();
    let settings = &profile.kill_aura_settings;

    assert_eq!(profile.kill_aura_range, settings.attack_range());
    assert_eq!(profile.kill_aura_range, 3.0);
    assert_eq!(profile.kill_aura_min_cps, settings.min_cps() as f32);
    assert_eq!(profile.kill_aura_max_cps, settings.max_cps() as f32);
    assert_eq!(profile.kill_aura_min_cps, 14.0);
    assert_eq!(profile.kill_aura_max_cps, 14.0);
    assert_eq!(profile.kill_aura_fov, settings.fov());
    assert_eq!(profile.kill_aura_fov, 360);
    assert_eq!(profile.kill_aura_rot_mode, "silent");
    assert_eq!(settings.rotations(), "silent");
    assert_eq!(profile.kill_aura_require_press, settings.require_press());
    assert_eq!(profile.kill_aura_weapons_only, settings.weapons_only());
    assert_eq!(profile.kill_aura_target_mode, settings.mode());
    assert_eq!(profile.kill_aura_target_mode, "switch");
    assert_eq!(profile.kill_aura_click_mode, "normal");
    assert_eq!(settings.cps_mode(), "normal");
}

#[test]
fn a_versionless_flat_profile_still_migrates_legacy_values_into_nested() {
    let loaded = load_profile(
        &json!({
            "name": "Legacy Kill Aura",
            "killAuraRange": 4.2,
            "killAuraMinCps": 8.0,
            "killAuraMaxCps": 12.0,
            "killAuraFov": 150,
            "killAuraRotMode": "lock",
            "killAuraRequirePress": true,
            "killAuraWeaponsOnly": false,
            "killAuraTargetMode": "health",
            "killAuraSwitchDelayMs": 220,
            "killAuraClickMode": "cooldown"
        })
        .to_string(),
    );

    assert_eq!(loaded.schema_version, 1);
    assert!(loaded.problems.is_empty(), "{:?}", loaded.problems);
    let profile = loaded.profile.expect("versionless profile loads");
    let settings = &profile.kill_aura_settings;

    assert_eq!(settings.attack_range(), 4.2);
    assert_eq!(settings.min_cps(), 8);
    assert_eq!(settings.max_cps(), 12);
    assert_eq!(settings.fov(), 150);
    assert_eq!(settings.rotations(), "lockview");
    assert!(settings.require_press());
    assert!(!settings.weapons_only());
    // `health` was the legacy flat target *sort*; the current target-mode vocabulary must not
    // overwrite it.
    assert_eq!(settings.sort(), "health");
    assert_eq!(settings.switch_delay(), 220);
    assert_eq!(settings.mode(), "switch");
    assert_eq!(settings.cps_mode(), "normal");
    assert_eq!(profile.kill_aura_range, 4.2);
    assert_eq!(profile.kill_aura_rot_mode, "lock");
}

#[test]
fn loading_a_stale_current_schema_profile_reconciles_flat_controls_into_nested() {
    for schema_version in [2, PROFILE_SCHEMA_VERSION] {
        let loaded = load_profile(&stale_document(schema_version));
        assert_eq!(loaded.schema_version, schema_version);
        assert!(loaded.problems.is_empty(), "{:?}", loaded.problems);
        let profile = loaded.profile.expect("profile loads");
        let settings = &profile.kill_aura_settings;

        assert_eq!(settings.attack_range(), 3.0, "flat range wins");
        assert_eq!(settings.min_cps(), 8, "flat min CPS wins");
        assert_eq!(settings.max_cps(), 12, "flat max CPS wins");
        assert_eq!(settings.fov(), 120, "flat FOV wins");
        assert_eq!(settings.rotations(), "silent", "flat rotation wins");
        assert!(settings.require_press(), "flat require-press wins");
        assert!(settings.weapons_only(), "flat weapons-only wins");
        assert_eq!(settings.mode(), "single", "flat target mode wins");
        assert_eq!(settings.cps_mode(), "normal", "flat click mode wins");

        // Nested fields the flat controls do not represent stay put.
        assert_eq!(settings.auto_block(), "morden");
        assert_eq!(settings.move_fix(), "strict");
        assert_eq!(settings.smoothing(), 7);
        assert_eq!(settings.sort(), "fov");
        assert_eq!(settings.switch_delay(), 300);
        assert!(settings.bosses());
        assert_eq!(
            settings.unknown_keys.get("futureNestedKey"),
            Some(&json!(42))
        );

        // Both halves agree in memory too.
        assert_eq!(profile.kill_aura_range, 3.0);
        assert_eq!(profile.kill_aura_min_cps, 8.0);
        assert_eq!(profile.kill_aura_max_cps, 12.0);
        assert_eq!(profile.kill_aura_fov, 120);
        assert_eq!(profile.kill_aura_rot_mode, "silent");
        assert!(profile.kill_aura_require_press);
        assert!(profile.kill_aura_weapons_only);
        assert_eq!(profile.kill_aura_target_mode, "single");
        assert_eq!(profile.kill_aura_click_mode, "normal");
    }
}

#[test]
fn patching_flat_controls_updates_nested_and_preserves_other_nested_settings() {
    let current = load_profile_from_json(
        &json!({
            "killAuraSettings": {
                "autoBlock": "morden",
                "moveFix": "strict",
                "smoothing": 7,
                "sort": "fov",
                "switchDelay": 300,
                "bosses": true
            }
        })
        .to_string(),
    )
    .expect("fixture loads");

    let applied = apply_patch(
        &current,
        &json!({
            "killAuraRange": 4.2,
            "killAuraMinCps": 8.0,
            "killAuraMaxCps": 12.0,
            "killAuraFov": 180,
            "killAuraRotMode": "silent",
            "killAuraRequirePress": true,
            "killAuraWeaponsOnly": false,
            "killAuraTargetMode": "single",
            "killAuraClickMode": "cooldown"
        }),
    );
    assert!(applied.problems.is_empty(), "{:?}", applied.problems);
    let profile = applied.profile.expect("patch applies");
    let settings = &profile.kill_aura_settings;

    assert_eq!(settings.attack_range(), 4.2);
    assert_eq!(settings.min_cps(), 8);
    assert_eq!(settings.max_cps(), 12);
    assert_eq!(settings.fov(), 180);
    assert_eq!(settings.rotations(), "silent");
    assert!(settings.require_press());
    assert!(!settings.weapons_only());
    assert_eq!(settings.mode(), "single");
    assert_eq!(settings.cps_mode(), "normal");

    assert_eq!(settings.auto_block(), "morden");
    assert_eq!(settings.move_fix(), "strict");
    assert_eq!(settings.smoothing(), 7);
    assert_eq!(settings.sort(), "fov");
    assert_eq!(settings.switch_delay(), 300);
    assert!(settings.bosses());

    // The flat label the card chose is preserved, and the saved file is consistent.
    assert_eq!(profile.kill_aura_click_mode, "cooldown");
    let saved_text = to_profile_json(&profile);
    let saved: Value = serde_json::from_str(&saved_text).expect("saved profile is JSON");
    assert_eq!(saved["schemaVersion"], json!(PROFILE_SCHEMA_VERSION));
    assert_eq!(saved["killAuraRange"], json!(4.2));
    assert_eq!(saved["killAuraSettings"]["attackRange"], json!(4.2));
    assert_eq!(saved["killAuraClickMode"], json!("cooldown"));
    assert_eq!(saved["killAuraSettings"]["cpsMode"], json!("normal"));
    assert_eq!(saved["killAuraSettings"]["autoBlock"], json!("morden"));
    assert_eq!(saved["killAuraSettings"]["smoothing"], json!(7));

    let reloaded = load_profile_from_json(&saved_text).expect("saved profile loads");
    assert_eq!(reloaded.kill_aura_settings, profile.kill_aura_settings);
    assert_eq!(reloaded.kill_aura_range, profile.kill_aura_range);
    assert_eq!(to_profile_json(&reloaded), saved_text);
}

#[test]
fn patching_nested_settings_wins_and_mirrors_the_flat_controls() {
    let applied = apply_patch(
        &Profile::default(),
        &json!({
            "killAuraSettings": {
                "attackRange": 5.0,
                "minCps": 11,
                "maxCps": 15,
                "fov": 90,
                "rotations": "grok",
                "requirePress": true,
                "weaponsOnly": false,
                "mode": "single",
                "cpsMode": "record",
                "autoBlock": "swap"
            }
        }),
    );
    assert!(applied.problems.is_empty(), "{:?}", applied.problems);
    let profile = applied.profile.expect("nested patch applies");
    let settings = &profile.kill_aura_settings;

    assert_eq!(settings.attack_range(), 5.0);
    assert_eq!(settings.min_cps(), 11);
    assert_eq!(settings.max_cps(), 15);
    assert_eq!(settings.fov(), 90);
    assert_eq!(settings.rotations(), "grok");
    assert!(settings.require_press());
    assert!(!settings.weapons_only());
    assert_eq!(settings.mode(), "single");
    assert_eq!(settings.cps_mode(), "record");
    assert_eq!(settings.auto_block(), "swap");

    assert_eq!(profile.kill_aura_range, 5.0);
    assert_eq!(profile.kill_aura_min_cps, 11.0);
    assert_eq!(profile.kill_aura_max_cps, 15.0);
    assert_eq!(profile.kill_aura_fov, 90);
    assert_eq!(profile.kill_aura_rot_mode, "grok");
    assert!(profile.kill_aura_require_press);
    assert!(!profile.kill_aura_weapons_only);
    assert_eq!(profile.kill_aura_target_mode, "single");
    assert_eq!(profile.kill_aura_click_mode, "record");
}

#[test]
fn flat_rotation_and_click_modes_map_to_the_nested_vocabulary() {
    let patched = |patch: Value| {
        apply_patch(&Profile::default(), &patch)
            .profile
            .expect("flat patch applies")
    };

    let client = patched(json!({ "killAuraRotMode": "client" }));
    assert_eq!(client.kill_aura_settings.rotations(), "legit");
    assert_eq!(client.kill_aura_rot_mode, "client");

    let legit = patched(json!({ "killAuraRotMode": "legit" }));
    assert_eq!(legit.kill_aura_settings.rotations(), "legit");
    assert_eq!(legit.kill_aura_rot_mode, "legit");

    let record = patched(json!({ "killAuraClickMode": "record" }));
    assert_eq!(record.kill_aura_settings.cps_mode(), "record");
    assert_eq!(record.kill_aura_click_mode, "record");

    let cooldown = patched(json!({ "killAuraClickMode": "cooldown" }));
    assert_eq!(cooldown.kill_aura_settings.cps_mode(), "normal");
    assert_eq!(cooldown.kill_aura_click_mode, "cooldown");

    let switch = patched(json!({ "killAuraTargetMode": "switch" }));
    assert_eq!(switch.kill_aura_settings.mode(), "switch");
    assert_eq!(switch.kill_aura_target_mode, "switch");

    let single = patched(json!({ "killAuraTargetMode": "single" }));
    assert_eq!(single.kill_aura_settings.mode(), "single");
    assert_eq!(single.kill_aura_target_mode, "single");
}

#[test]
fn flat_clamps_and_cps_ordering_show_up_on_both_sides() {
    let applied = apply_patch(
        &Profile::default(),
        &json!({
            "killAuraRange": 99.0,
            "killAuraMinCps": 19.6,
            "killAuraMaxCps": 2.0,
            "killAuraFov": 1,
            "killAuraRotMode": "not-a-mode"
        }),
    );
    let profile = applied.profile.expect("patch applies");
    let settings = &profile.kill_aura_settings;

    assert_eq!(settings.attack_range(), 6.0);
    assert_eq!(settings.fov(), 30);
    // Setting min (rounded to 20) then max (2) leaves both at the new maximum.
    assert_eq!((settings.min_cps(), settings.max_cps()), (2, 2));
    assert_eq!(settings.rotations(), "silent");
    assert_eq!(profile.kill_aura_range, 6.0);
    assert_eq!(profile.kill_aura_fov, 30);
    assert_eq!(
        (profile.kill_aura_min_cps, profile.kill_aura_max_cps),
        (2.0, 2.0)
    );
    assert_eq!(profile.kill_aura_rot_mode, "silent");
}

#[test]
fn saving_after_a_nested_edit_mirrors_the_flat_fields() {
    let mut profile = Profile::default();
    profile.kill_aura_settings.set_attack_range(5.2);
    profile.kill_aura_settings.set_rotations("liquidbounce");
    profile.kill_aura_settings.set_cps_mode("record");
    profile.kill_aura_settings.set_mode("single");
    profile.kill_aura_settings.set_auto_block("swap");

    let saved_text = to_profile_json(&profile);
    let saved: Value = serde_json::from_str(&saved_text).expect("saved profile is JSON");
    assert_eq!(saved["killAuraRange"], json!(5.2));
    assert_eq!(saved["killAuraRotMode"], json!("liquidbounce"));
    assert_eq!(saved["killAuraClickMode"], json!("record"));
    assert_eq!(saved["killAuraTargetMode"], json!("single"));
    assert_eq!(saved["killAuraSettings"]["attackRange"], json!(5.2));
    assert_eq!(saved["killAuraSettings"]["autoBlock"], json!("swap"));

    let reloaded = load_profile_from_json(&saved_text).expect("saved profile loads");
    assert_eq!(reloaded.kill_aura_settings.attack_range(), 5.2);
    assert_eq!(reloaded.kill_aura_settings.rotations(), "liquidbounce");
    assert_eq!(reloaded.kill_aura_settings.cps_mode(), "record");
    assert_eq!(reloaded.kill_aura_settings.mode(), "single");
    assert_eq!(reloaded.kill_aura_settings.auto_block(), "swap");
    assert_eq!(reloaded.kill_aura_range, 5.2);
}
