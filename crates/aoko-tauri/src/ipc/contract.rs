//! The machine-checkable half of the IPC contract.
//!
//! The contract is three things: the payload *shapes* (field names), the *identifiers* that
//! cross the boundary (module ids, palette names, patch keys), and the *event name* the UI
//! listens on. This module derives all three from the compiled types and from
//! `aoko_protocol`, so `ui/src/ipc/contract.snapshot.json` is a generated artifact rather than
//! a hand-kept list, and `tests/ipc_contract.rs` fails when either side moves without the
//! other.
//!
//! Everything here is *structure*: no clock reading, no capability probe, no filesystem. That
//! is what makes the snapshot identical on every machine, so a drift failure means a real
//! change and never "a different box".

use serde_json::{json, Map, Value};

use crate::ipc::bootstrap::{
    BridgeStatusDto, CollectionStatusDto, ConfigsDto, HostInfoDto, KeybindsDto, ModuleStateDto,
    PaletteDto, PaletteRolesDto,
};
use crate::ipc::catalog::SettingSpecDto;
use crate::ipc::errors::CommandError;
use crate::ipc::state::{
    CaptureDto, GtbDto, LinkFailureDto, StateEventDto, StatsBucketDto, StatsDto,
};

/// The contract document.
///
/// Keys are `camelCase` because the document itself is read by TypeScript.
#[must_use]
pub fn snapshot() -> Value {
    let mut shapes = Map::new();
    for (name, keys) in shape_keys() {
        shapes.insert(name.to_owned(), json!(keys));
    }

    json!({
        "modules": modules(),
        "palettes": palettes(),
        "paletteRoleCount": aoko_protocol::palettes::BUILTIN_ROLE_COUNT,
        "patchKeys": patch_keys(),
        "errorCodes": error_codes(),
        "stateEvent": crate::ipc::STATE_EVENT,
        "stateEventPeriodMs": crate::ipc::STATE_EVENT_PERIOD_MS,
        "tickPeriodMs": crate::ipc::TICK_PERIOD_MS,
        "shapes": Value::Object(shapes),
    })
}

/// Every catalog id, in catalog order.
///
/// The list the UI's `ModuleId` is validated against, and the one
/// `tests/ipc_contract.rs` compares with `aoko_protocol::module_catalog::ALL`.
#[must_use]
pub fn modules() -> Vec<&'static str> {
    aoko_protocol::module_catalog::ALL
        .iter()
        .map(|entry| entry.id)
        .collect()
}

/// Every built-in palette name, in table order.
#[must_use]
pub fn palettes() -> Vec<&'static str> {
    aoko_protocol::palettes::builtin_names().collect()
}

/// Every `updateProfile` patch key, sorted.
///
/// Sorted here rather than trusted from the schema, because `serde_json::Map`'s iteration order
/// depends on whether the `preserve_order` feature is unified into the build: a workspace build
/// that pulls it in yields document order, a `-p` build yields key order, and the committed
/// snapshot would then differ between two builds of the same source. Sorting makes the artifact
/// a function of the schema alone.
#[must_use]
pub fn patch_keys() -> Vec<String> {
    let mut keys = aoko_protocol::profile::patch_keys();
    keys.sort();
    keys
}

/// The error codes a command can reject with.
#[must_use]
pub fn error_codes() -> Vec<&'static str> {
    vec![
        CommandError::INVALID,
        CommandError::EXISTS,
        CommandError::NOT_BACKED,
        CommandError::UNAVAILABLE,
        CommandError::INTERNAL,
    ]
}

/// The field names of every interface `ui/src/ipc/contract.ts` declares.
fn shape_keys() -> Vec<(&'static str, Vec<String>)> {
    let capture = keys_of(&json!(CaptureDto {
        target: String::new(),
        vk: 0,
        unbind: false,
    }));
    let failure = keys_of(&json!(LinkFailureDto {
        kind: String::new(),
        port: None,
        message: String::new(),
    }));
    let target = keys_of(&json!(crate::host::targets::TargetDto {
        pid: 0,
        title: String::new(),
        process_name: String::new(),
        client: String::new(),
        version: None,
        confidence: 0,
        reason: String::new(),
        label: String::new(),
        likely: false,
    }));
    let injection = keys_of(&json!(crate::host::targets::InjectionDto {
        pid: 0,
        library: String::new(),
        remote_base: None,
        report: String::new(),
    }));
    let error = keys_of(&json!(CommandError::invalid("")));
    let catalog_entry = keys_of(&json!(crate::ipc::CatalogEntryDto {
        id: String::new(),
        display_name: String::new(),
        dev_only: false,
        beta: false,
        keybindable: false,
        discord: false,
        overlay: false,
        capability: false,
        enabled_flag: String::new(),
        settings: Vec::new(),
    }));
    let setting = keys_of(&json!(SettingSpecDto {
        wire_key: String::new(),
        property: String::new(),
        min: 0,
        max: 0,
        default: 0,
    }));

    vec![
        ("Bootstrap", keys_of_bootstrap()),
        (
            "Catalog",
            keys_of(&json!({
                "entries": Vec::<serde_json::Value>::new(),
                "moduleCount": 0,
            })),
        ),
        ("CatalogEntry", catalog_entry),
        ("SettingSpec", setting),
        ("ModuleState", keys_of(&json!(empty_module_state()))),
        ("Keybinds", keys_of(&json!(empty_keybinds()))),
        ("BridgeStatus", keys_of(&json!(empty_bridge()))),
        ("Palette", keys_of(&json!(empty_palette()))),
        ("PaletteRoles", keys_of(&json!(empty_roles()))),
        ("Configs", keys_of(&json!(empty_configs()))),
        (
            "CollectionStatus",
            keys_of(&json!(CollectionStatusDto::unsupported(""))),
        ),
        ("HostInfo", keys_of(&json!(empty_host()))),
        ("Stats", keys_of(&json!(empty_stats()))),
        ("StatsBucket", keys_of(&json!(empty_bucket()))),
        ("Gtb", keys_of(&json!(empty_gtb()))),
        ("StateEvent", keys_of(&json!(empty_state()))),
        ("Capture", capture),
        ("LinkFailure", failure),
        ("Target", target),
        ("Injection", injection),
        ("CommandError", error),
    ]
}

/// The keys of a serialized object, sorted.
fn keys_of(value: &Value) -> Vec<String> {
    let mut keys: Vec<String> = value
        .as_object()
        .map(|object| object.keys().cloned().collect())
        .unwrap_or_default();
    keys.sort();
    keys
}

fn keys_of_bootstrap() -> Vec<String> {
    // The payload is built by the same code the host runs, so this is the real shape. A
    // headless core contributes no platform facts, which is the point: only the keys cross
    // into the snapshot.
    let mut core = crate::host::core::Core::headless();
    let payload = core.bootstrap();
    keys_of(&serde_json::to_value(payload).unwrap_or(Value::Null))
}

fn empty_module_state() -> ModuleStateDto {
    ModuleStateDto {
        id: String::new(),
        enabled: false,
        supported: false,
        key: 0,
        enabled_flag: String::new(),
    }
}

fn empty_keybinds() -> KeybindsDto {
    KeybindsDto {
        module_keys: std::collections::BTreeMap::new(),
        auto_rod_action_key: 0,
        throwpot_action_key: 0,
        block_in_action_key: 0,
        clutch_action_key: 0,
    }
}

fn empty_bridge() -> BridgeStatusDto {
    BridgeStatusDto {
        connected: false,
        injected: false,
        version: None,
        usable: false,
        support: String::new(),
        address: String::new(),
        modules: Vec::new(),
        settings: Vec::new(),
        state_fields: Vec::new(),
        actions: Vec::new(),
        failure: None,
    }
}

fn empty_roles() -> PaletteRolesDto {
    PaletteRolesDto {
        background: String::new(),
        panel: String::new(),
        slider_background: String::new(),
        slider_foreground: String::new(),
        accent: String::new(),
        accent_secondary: String::new(),
        text: String::new(),
        dim_text: String::new(),
        tab_selected: String::new(),
        tab_hover: String::new(),
    }
}

fn empty_palette() -> PaletteDto {
    PaletteDto {
        name: String::new(),
        builtin: true,
        roles: empty_roles(),
    }
}

fn empty_configs() -> ConfigsDto {
    ConfigsDto {
        supported: false,
        names: Vec::new(),
        directory: None,
        error: None,
    }
}

fn empty_host() -> HostInfoDto {
    HostInfoDto {
        version: String::new(),
        platform: String::new(),
        open_path: false,
        input_observation: false,
        input_synthesis: false,
        discord_rpc: false,
        srv_resolution: false,
    }
}

fn empty_bucket() -> StatsBucketDto {
    StatsBucketDto {
        label: String::new(),
        count: 0,
    }
}

fn empty_stats() -> StatsDto {
    StatsDto {
        total_clicks: 0,
        left_clicks: 0,
        right_clicks: 0,
        average_cps: String::new(),
        peak_cps: String::new(),
        playtime: String::new(),
        buckets: Vec::new(),
    }
}

fn empty_gtb() -> GtbDto {
    GtbDto {
        hint: String::new(),
        count: 0,
        preview: String::new(),
    }
}

fn empty_state() -> StateEventDto {
    StateEventDto {
        seq: 0,
        at_ms: 0,
        connected: false,
        injected: false,
        version: None,
        capabilities_revision: 0,
        state_age_ms: None,
        gui_open: false,
        screen_name: None,
        modules_on: 0,
        can_click: false,
        pointer_state_sampling: false,
        bridge_usable: false,
        notes: Vec::new(),
        armed: false,
        clicking: false,
        aim_samples: Some(0),
        enabled: Vec::new(),
        gtb: empty_gtb(),
        stats: empty_stats(),
        link_failure: None,
        capture: None,
        capture_target: None,
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn the_snapshot_is_deterministic() {
        // The drift test compares this document with a committed file, so a value that moved
        // between two calls would make that test useless.
        assert_eq!(snapshot(), snapshot());
    }

    #[test]
    fn every_shape_carries_at_least_one_field_and_no_duplicates() {
        let document = snapshot();
        let shapes = document["shapes"].as_object().expect("an object");
        assert!(shapes.len() >= 21, "every interface is described");
        for (name, keys) in shapes {
            let keys: Vec<&str> = keys
                .as_array()
                .expect("an array")
                .iter()
                .filter_map(Value::as_str)
                .collect();
            assert!(!keys.is_empty(), "{name} has no fields");
            let mut sorted = keys.clone();
            sorted.sort_unstable();
            sorted.dedup();
            assert_eq!(sorted.len(), keys.len(), "{name} repeats a field");
        }
    }

    #[test]
    fn the_identifiers_are_the_protocols_own_lists() {
        let document = snapshot();
        assert_eq!(
            document["modules"].as_array().map(Vec::len),
            Some(aoko_protocol::module_catalog::ALL.len())
        );
        assert_eq!(
            document["palettes"].as_array().map(Vec::len),
            Some(aoko_protocol::palettes::BUILTIN_PALETTES.len())
        );
        assert_eq!(document["paletteRoleCount"], 10);
        assert_eq!(document["stateEvent"], "aoko://state");
    }
}
