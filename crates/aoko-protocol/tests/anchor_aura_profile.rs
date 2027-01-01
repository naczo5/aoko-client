//! AnchorAura profile and patch contract.
use aoko_protocol::profile::{apply_patch, Profile};
use serde_json::json;

#[test]
fn defaults_are_safe_and_patches_clamp() {
    let defaults = Profile::default();
    assert!(!defaults.anchor_aura_enabled, "off by default");
    assert_eq!(defaults.anchor_aura_target_range, 10.0);
    assert_eq!(
        (
            defaults.anchor_aura_min_damage,
            defaults.anchor_aura_max_self_damage
        ),
        (6.0, 6.0)
    );
    assert_eq!(
        (
            defaults.anchor_aura_place_range,
            defaults.anchor_aura_break_range
        ),
        (4.5, 4.5)
    );
    assert_eq!(defaults.anchor_aura_delay_ticks, 2);
    assert!(defaults.anchor_aura_rotate);
    assert_eq!(defaults.anchor_aura_rotation_mode, "silent");
    assert_eq!(defaults.anchor_aura_max_rotation_degrees, 180.0);
    assert_eq!(defaults.auto_crystal_rotation_mode, "silent");
    assert!(defaults.anchor_aura_anti_suicide);

    let patch = json!({
        "anchorAuraEnabled": true,
        "anchorAuraTargetRange": 99,
        "anchorAuraMinDamage": -1,
        "anchorAuraMaxSelfDamage": 99,
        "anchorAuraPlaceRange": 8,
        "anchorAuraBreakRange": -1,
        "anchorAuraDelayTicks": 50,
        "anchorAuraRotate": false,
        "anchorAuraRotationMode": "visible",
        "autoCrystalRotationMode": "visible",
        "anchorAuraMaxRotationDegrees": 0,
        "anchorAuraAntiSuicide": false
    });
    let profile = apply_patch(&defaults, &patch)
        .profile
        .expect("patch accepted");
    assert!(profile.anchor_aura_enabled);
    assert_eq!(profile.anchor_aura_target_range, 16.0);
    assert_eq!(profile.anchor_aura_min_damage, 0.0);
    assert_eq!(profile.anchor_aura_max_self_damage, 36.0);
    assert_eq!(profile.anchor_aura_place_range, 6.0);
    assert_eq!(profile.anchor_aura_break_range, 0.0);
    assert_eq!(profile.anchor_aura_delay_ticks, 20);
    assert!(!profile.anchor_aura_rotate);
    assert_eq!(profile.anchor_aura_rotation_mode, "visible");
    assert_eq!(profile.auto_crystal_rotation_mode, "visible");
    assert_eq!(profile.anchor_aura_max_rotation_degrees, 1.0);
    assert!(!profile.anchor_aura_anti_suicide);

    let lower = apply_patch(&defaults, &json!({"anchorAuraTargetRange": 0.0}))
        .profile
        .expect("patch accepted");
    assert_eq!(lower.anchor_aura_target_range, 1.0);

    let text = serde_json::to_string(&profile).expect("serialize profile");
    let restored: Profile = serde_json::from_str(&text).expect("deserialize profile");
    assert_eq!(profile, restored);
}

#[test]
fn settings_reach_every_layer() {
    use aoko_protocol::capabilities::MODERN_SETTINGS;
    use aoko_protocol::config_payload::CONFIG_KEYS;
    use aoko_protocol::profile::patch_keys;

    let defaults = Profile::default();
    let own: Vec<&str> = CONFIG_KEYS
        .iter()
        .copied()
        .filter(|key| key.starts_with("anchorAura"))
        .collect();
    assert_eq!(
        own,
        vec![
            "anchorAuraEnabled",
            "anchorAuraTargetRange",
            "anchorAuraMinDamage",
            "anchorAuraMaxSelfDamage",
            "anchorAuraPlaceRange",
            "anchorAuraBreakRange",
            "anchorAuraDelayTicks",
            "anchorAuraRotate",
            "anchorAuraRotationMode",
            "anchorAuraMaxRotationDegrees",
            "anchorAuraAntiSuicide",
        ]
    );
    assert_eq!(own.len(), 11);
    let payload = serde_json::to_value(&defaults).expect("serialize profile");
    for key in &own {
        assert!(
            payload.get(*key).is_some(),
            "{key} missing from the profile"
        );
        assert!(
            patch_keys().iter().any(|patch| patch == key),
            "{key} missing from patch keys"
        );
        let lower = key.to_ascii_lowercase();
        assert!(
            MODERN_SETTINGS.contains(&lower.as_str()),
            "{lower} missing from MODERN_SETTINGS"
        );
    }
    assert!(
        defaults.module_keys.contains_key("anchoraura"),
        "the keybind map carries AnchorAura"
    );
}
