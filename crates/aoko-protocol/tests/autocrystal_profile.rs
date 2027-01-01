//! AutoCrystal profile and patch contract.
use aoko_protocol::profile::{apply_patch, Profile};
use serde_json::json;

#[test]
fn defaults_round_trip_and_patches_clamp() {
    let defaults = Profile::default();
    assert_eq!(
        (
            defaults.auto_crystal_min_damage,
            defaults.auto_crystal_max_self_damage
        ),
        (6.0, 6.0)
    );
    assert_eq!(
        (
            defaults.auto_crystal_place_range,
            defaults.auto_crystal_break_range
        ),
        (4.5, 4.5)
    );
    assert!(defaults.auto_crystal_anti_suicide);
    let patch = json!({"autoCrystalMinDamage": 99, "autoCrystalMaxSelfDamage": -1,
        "autoCrystalPlaceRange": 8, "autoCrystalBreakRange": -1, "autoCrystalDelayTicks": 50});
    let profile = apply_patch(&defaults, &patch)
        .profile
        .expect("patch accepted");
    assert_eq!(
        (
            profile.auto_crystal_min_damage,
            profile.auto_crystal_max_self_damage
        ),
        (36.0, 0.0)
    );
    assert_eq!(
        (
            profile.auto_crystal_place_range,
            profile.auto_crystal_break_range
        ),
        (6.0, 0.0)
    );
    assert_eq!(profile.auto_crystal_delay_ticks, 20);
    let text = serde_json::to_string(&profile).expect("serialize profile");
    let restored: Profile = serde_json::from_str(&text).expect("deserialize profile");
    assert_eq!(profile, restored);
}

#[test]
fn rotation_and_support_settings_reach_every_layer() {
    use aoko_protocol::capabilities::MODERN_SETTINGS;
    use aoko_protocol::config_payload::CONFIG_KEYS;
    use aoko_protocol::profile::patch_keys;

    let defaults = Profile::default();
    assert!(defaults.auto_crystal_rotate, "rotation is on by default");
    assert_eq!(
        defaults.auto_crystal_max_rotation_degrees, 180.0,
        "Meteor's yaw-steps default"
    );
    assert!(
        defaults.auto_crystal_obsidian_base,
        "obsidian bases on by default"
    );

    // The clamp is Meteor's yaw-steps range, applied on the same path as the
    // other numeric settings.
    let profile = apply_patch(
        &defaults,
        &json!({"autoCrystalMaxRotationDegrees": 0.0, "autoCrystalRotate": false,
                "autoCrystalObsidianBase": false}),
    )
    .profile
    .expect("patch accepted");
    assert_eq!(profile.auto_crystal_max_rotation_degrees, 1.0);
    assert!(!profile.auto_crystal_rotate);
    assert!(!profile.auto_crystal_obsidian_base);
    let profile = apply_patch(&defaults, &json!({"autoCrystalMaxRotationDegrees": 1000.0}))
        .profile
        .expect("patch accepted");
    assert_eq!(profile.auto_crystal_max_rotation_degrees, 180.0);

    // Thirteen AutoCrystal config keys, spelled the same in the profile, the
    // payload and the bridge.
    let own: Vec<&str> = CONFIG_KEYS
        .iter()
        .copied()
        .filter(|key| key.starts_with("autoCrystal"))
        .collect();
    assert_eq!(
        own,
        vec![
            "autoCrystalEnabled",
            "autoCrystalMinDamage",
            "autoCrystalMaxSelfDamage",
            "autoCrystalPlaceRange",
            "autoCrystalBreakRange",
            "autoCrystalDelayTicks",
            "autoCrystalSequential",
            "autoCrystalFacePlace",
            "autoCrystalAntiSuicide",
            "autoCrystalPlayersOnly",
            "autoCrystalRotate",
            "autoCrystalRotationMode",
            "autoCrystalMaxRotationDegrees",
            "autoCrystalObsidianBase",
        ]
    );
    assert_eq!(own.len(), 14);
    // The payload the bridge reads carries every one of them.
    let payload = serde_json::to_value(&defaults).expect("serialize profile");
    for key in &own {
        assert!(
            payload.get(*key).is_some(),
            "{key} missing from the payload"
        );
        assert!(
            patch_keys().iter().any(|patch| patch == key),
            "{key} missing from patch keys"
        );
    }
    // Capability strings are the lowercased key, as every other setting is.
    for key in &own {
        let lower = key.to_ascii_lowercase();
        assert!(
            MODERN_SETTINGS.contains(&lower.as_str()),
            "{lower} missing from MODERN_SETTINGS"
        );
    }
}
