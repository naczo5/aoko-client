//! What `bootstrap()` hands the UI once, at startup.
//!
//! One call rather than a dozen, because every tab needs part of it and a page that renders
//! before its data arrives is a page that flashes. Everything here is either straight from
//! `aoko-protocol`/`aoko-core` or a status flag saying a family of controls cannot work yet.

use std::collections::BTreeMap;

use serde::{Deserialize, Serialize};

use crate::ipc::catalog::CatalogDto;
use crate::ipc::state::{GtbDto, StateEventDto, StatsDto};

/// The whole startup payload.
#[derive(Debug, Clone, PartialEq, Eq, Serialize, Deserialize)]
#[serde(rename_all = "camelCase")]
pub struct BootstrapDto {
    /// Every catalog module with its bounds.
    pub catalog: CatalogDto,
    /// The working profile as the wire shape `aoko_protocol::profile::to_profile_json`
    /// writes, so the UI edits exactly what a saved config contains.
    pub profile: serde_json::Value,
    /// The switch state of every catalog module.
    pub modules: Vec<ModuleStateDto>,
    /// The keybinds the hook dispatches.
    pub keybinds: KeybindsDto,
    /// The bridge link and what the attached bridge advertises.
    pub bridge: BridgeStatusDto,
    /// The built-in palettes, with their ten roles as hex strings.
    pub palettes: Vec<PaletteDto>,
    /// The palette the profile selects.
    pub current_palette: String,
    /// The named configs on disk.
    pub configs: ConfigsDto,
    /// Saved accounts. Phase 2 cannot serve them; see [`CollectionStatusDto`].
    pub accounts: CollectionStatusDto,
    /// Saved servers, same status.
    pub servers: CollectionStatusDto,
    /// The counters at startup.
    pub stats: StatsDto,
    /// The GTB answer at startup.
    pub gtb: GtbDto,
    /// The first state snapshot, so the first paint needs no second call.
    pub state: StateEventDto,
    /// Host identity and the platform flags the shell needs.
    pub host: HostInfoDto,
}

/// One module's live state.
#[derive(Debug, Clone, PartialEq, Eq, Serialize, Deserialize)]
#[serde(rename_all = "camelCase")]
pub struct ModuleStateDto {
    /// Catalog id.
    pub id: String,
    /// Its switch, read from the controller.
    pub enabled: bool,
    /// Whether the attached bridge advertises it.
    pub supported: bool,
    /// Its stored virtual-key code, `0` when unbound.
    pub key: i32,
    /// The enabled flag it writes, as [`crate::ipc::catalog::flag_name`] spells it.
    pub enabled_flag: String,
}

/// The action binds plus every module key.
#[derive(Debug, Clone, PartialEq, Eq, Serialize, Deserialize)]
#[serde(rename_all = "camelCase")]
pub struct KeybindsDto {
    /// Module id to virtual-key code, including `panic`.
    pub module_keys: BTreeMap<String, i32>,
    /// `Profile.AutoRodActionKey`.
    pub auto_rod_action_key: i32,
    /// `Profile.ThrowpotActionKey`.
    pub throwpot_action_key: i32,
    /// `Profile.BlockInActionKey`.
    pub block_in_action_key: i32,
    /// `Profile.ClutchActionKey`.
    pub clutch_action_key: i32,
}

/// The link, the attached bridge's advertisements, and the platform's own capability flags.
#[derive(Debug, Clone, PartialEq, Eq, Serialize, Deserialize)]
#[serde(rename_all = "camelCase")]
pub struct BridgeStatusDto {
    /// The socket is up.
    pub connected: bool,
    /// A bridge is attached to a game.
    pub injected: bool,
    /// The client version, when known.
    pub version: Option<String>,
    /// Injection can work in this build and session.
    pub usable: bool,
    /// `supported`, `supportedWithLibrary`, `unsupportedOnLinuxYet` or `blocked`.
    pub support: String,
    /// The endpoint.
    pub address: String,
    /// Modules the attached bridge advertises.
    pub modules: Vec<String>,
    /// Settings it advertises.
    pub settings: Vec<String>,
    /// State fields it advertises.
    pub state_fields: Vec<String>,
    /// Command actions it advertises, which is what gates the Accounts and Servers buttons.
    pub actions: Vec<String>,
    /// Why the link is down, when it is.
    pub failure: Option<String>,
}

/// One built-in palette.
#[derive(Debug, Clone, PartialEq, Eq, Serialize, Deserialize)]
#[serde(rename_all = "camelCase")]
pub struct PaletteDto {
    /// Managed name.
    pub name: String,
    /// False for a user palette. Phase 2 only serves built-ins.
    pub builtin: bool,
    /// The ten roles.
    pub roles: PaletteRolesDto,
}

/// The ten `MainWindow.GuiPalettes` roles, as `#RRGGBB`.
#[derive(Debug, Clone, PartialEq, Eq, Serialize, Deserialize)]
#[serde(rename_all = "camelCase")]
pub struct PaletteRolesDto {
    /// Window background, which becomes `--bg`.
    pub background: String,
    /// Card surface, `--panel`.
    pub panel: String,
    /// Slider trough.
    pub slider_background: String,
    /// Slider fill.
    pub slider_foreground: String,
    /// `--accent`.
    pub accent: String,
    /// Inert in the managed host; carried for schema completeness.
    pub accent_secondary: String,
    /// `--text`.
    pub text: String,
    /// `--dim-text`.
    pub dim_text: String,
    /// Selected tab surface.
    pub tab_selected: String,
    /// Hovered tab surface.
    pub tab_hover: String,
}

/// The named configs on disk.
#[derive(Debug, Clone, PartialEq, Eq, Serialize, Deserialize)]
#[serde(rename_all = "camelCase")]
pub struct ConfigsDto {
    /// The profile directory opened, i.e. whether the list is real.
    pub supported: bool,
    /// Config names, sorted the way the store lists them.
    pub names: Vec<String>,
    /// The directory, for the "open configs folder" row's tooltip.
    pub directory: Option<String>,
    /// Why the store could not be opened, when it could not.
    pub error: Option<String>,
}

/// A family of rows this build cannot serve yet.
///
/// `supported` is the only honest answer when nothing behind the rows can be read or written:
/// the UI renders the reason instead of an empty list that looks like "you have no accounts".
#[derive(Debug, Clone, PartialEq, Eq, Serialize, Deserialize)]
#[serde(rename_all = "camelCase")]
pub struct CollectionStatusDto {
    /// Whether this build can list and edit these rows.
    pub supported: bool,
    /// How many rows there are, which is `0` while unsupported.
    pub count: usize,
    /// Why not, in one sentence, when unsupported.
    pub reason: Option<String>,
}

impl CollectionStatusDto {
    /// The status for a family this build refuses.
    #[must_use]
    pub fn unsupported(reason: &str) -> Self {
        Self {
            supported: false,
            count: 0,
            reason: Some(reason.to_owned()),
        }
    }
}

/// Host identity and the platform flags the shell's chrome needs.
#[derive(Debug, Clone, PartialEq, Eq, Serialize, Deserialize)]
#[serde(rename_all = "camelCase")]
pub struct HostInfoDto {
    /// Crate version, which is the workspace version.
    pub version: String,
    /// `windows`, `linuxX11` or `linuxWayland`.
    pub platform: String,
    /// A path can be revealed in the file manager.
    pub open_path: bool,
    /// Keyboard events are being delivered.
    pub input_observation: bool,
    /// Synthetic input is available.
    pub input_synthesis: bool,
    /// Discord IPC is reachable.
    pub discord_rpc: bool,
    /// SRV resolution works.
    pub srv_resolution: bool,
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn the_bootstrap_keys_are_camel_case_and_stable() {
        // The contract test owns the full key list; this pins the shape's stability so a
        // renamed field is a test failure here before it is a broken UI.
        let json = serde_json::to_value(BootstrapDto {
            catalog: CatalogDto {
                entries: Vec::new(),
                module_count: 0,
            },
            profile: serde_json::json!({}),
            modules: Vec::new(),
            keybinds: KeybindsDto {
                module_keys: BTreeMap::new(),
                auto_rod_action_key: 0,
                throwpot_action_key: 0,
                block_in_action_key: 0,
                clutch_action_key: 0,
            },
            bridge: BridgeStatusDto {
                connected: false,
                injected: false,
                version: None,
                usable: false,
                support: "blocked".to_owned(),
                address: "127.0.0.1:25590".to_owned(),
                modules: Vec::new(),
                settings: Vec::new(),
                state_fields: Vec::new(),
                actions: Vec::new(),
                failure: None,
            },
            palettes: Vec::new(),
            current_palette: "Frost Night".to_owned(),
            configs: ConfigsDto {
                supported: false,
                names: Vec::new(),
                directory: None,
                error: None,
            },
            accounts: CollectionStatusDto::unsupported("later"),
            servers: CollectionStatusDto::unsupported("later"),
            stats: StatsDto {
                total_clicks: 0,
                left_clicks: 0,
                right_clicks: 0,
                average_cps: "0.0".to_owned(),
                peak_cps: "0.0".to_owned(),
                playtime: "00:00:00".to_owned(),
                buckets: Vec::new(),
            },
            gtb: GtbDto {
                hint: "-".to_owned(),
                count: 0,
                preview: "-".to_owned(),
            },
            state: crate::ipc::state::StateEventDto {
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
                gtb: GtbDto {
                    hint: "-".to_owned(),
                    count: 0,
                    preview: "-".to_owned(),
                },
                stats: StatsDto {
                    total_clicks: 0,
                    left_clicks: 0,
                    right_clicks: 0,
                    average_cps: "0.0".to_owned(),
                    peak_cps: "0.0".to_owned(),
                    playtime: "00:00:00".to_owned(),
                    buckets: Vec::new(),
                },
                link_failure: None,
                capture: None,
                capture_target: None,
            },
            host: HostInfoDto {
                version: "13.1.0".to_owned(),
                platform: "linuxX11".to_owned(),
                open_path: true,
                input_observation: true,
                input_synthesis: true,
                discord_rpc: false,
                srv_resolution: true,
            },
        })
        .expect("serializes");
        let mut keys: Vec<&str> = json
            .as_object()
            .map(|object| object.keys().map(String::as_str).collect())
            .unwrap_or_default();
        // `serde_json` keeps object keys sorted, so the contract is the set, not the order.
        keys.sort_unstable();
        let mut expected = vec![
            "catalog",
            "profile",
            "modules",
            "keybinds",
            "bridge",
            "palettes",
            "currentPalette",
            "configs",
            "accounts",
            "servers",
            "stats",
            "gtb",
            "state",
            "host",
        ];
        expected.sort_unstable();
        assert_eq!(keys, expected);
    }

    #[test]
    fn an_unsupported_family_says_why_rather_than_showing_an_empty_list() {
        let status = CollectionStatusDto::unsupported("the store does not exist in this build");
        assert!(!status.supported);
        assert_eq!(status.count, 0);
        assert!(status
            .reason
            .as_deref()
            .is_some_and(|reason| reason.contains("does not exist")));
    }
}
