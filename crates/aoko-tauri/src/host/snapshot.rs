//! Building the two payloads the UI reads: `bootstrap` and the `aoko://state` event.
//!
//! Every field comes from `aoko-core` or `aoko-protocol`; nothing is derived from a file, a
//! clock or a process here. The one thing this module decides is *shape*: a flat camelCase
//! document per event, so the TypeScript interface stays a mirror rather than a translation.

use std::time::Instant;

use aoko_core::runtime::ingest::LinkFailure;
use aoko_platform::BridgeSupport;
use aoko_protocol::module_catalog;
use aoko_protocol::palettes;
use aoko_protocol::profile::Profile;
use aoko_protocol::stats::StatsTracker;

use crate::host::core::Core;
use crate::ipc::bootstrap::{
    BootstrapDto, BridgeStatusDto, CollectionStatusDto, HostInfoDto, KeybindsDto, ModuleStateDto,
    PaletteDto, PaletteRolesDto,
};
use crate::ipc::catalog::{flag_name, CatalogDto};
use crate::ipc::state::{
    CaptureDto, GtbDto, LinkFailureDto, StateEventDto, StatsBucketDto, StatsDto,
};

/// Why the server rows are not served by this build.
///
/// Named once, quoted by `bootstrap` and by every refusal, because the reason is the same
/// reason: the JSON file layer behind those tabs was `views::file_store` in `crates/aoko-app`,
/// and the Tauri migration deleted that crate rather than copying it. Nothing writes
/// `servers.json` here, and the row is read-only until a store lands.
pub const UNBACKED_SERVERS: &str = "the servers file layer was removed in the \
     Tauri migration, and this build has no replacement; it reads and writes no servers.json";

impl Core {
    /// The startup payload.
    pub fn bootstrap(&mut self) -> BootstrapDto {
        let now = Instant::now();
        let state = self.state(now);
        let profile = self.profile();
        let configs = self.configs().status();
        let capabilities = self.runtime().controller().capabilities().clone();

        let accounts_status = match self.accounts.as_ref() {
            Some(store) => CollectionStatusDto {
                supported: true,
                count: store.accounts().len(),
                reason: None,
            },
            None => CollectionStatusDto::unsupported(
                "no app-data directory is available, so accounts.json has no home",
            ),
        };

        BootstrapDto {
            catalog: CatalogDto::from_catalog(),
            profile: serde_json::to_value(&profile).unwrap_or(serde_json::Value::Null),
            modules: module_states(self.runtime()),
            keybinds: KeybindsDto {
                module_keys: profile.module_keys.clone(),
                auto_rod_action_key: profile.auto_rod_action_key,
                throwpot_action_key: profile.throwpot_action_key,
                block_in_action_key: profile.block_in_action_key,
                clutch_action_key: profile.clutch_action_key,
            },
            bridge: bridge_status(self.runtime(), &capabilities),
            palettes: builtin_palettes(),
            current_palette: profile.gui_theme.clone(),
            configs,
            accounts: accounts_status,
            servers: CollectionStatusDto::unsupported(UNBACKED_SERVERS),
            stats: stats(&self.runtime().stats()),
            gtb: gtb(&self.runtime().gtb_frame()),
            state,
            host: HostInfoDto {
                version: env!("CARGO_PKG_VERSION").to_owned(),
                platform: platform_name(),
                open_path: capabilities.open_path,
                input_observation: capabilities.input_observation,
                input_synthesis: capabilities.input_synthesis,
                discord_rpc: capabilities.discord_rpc,
                srv_resolution: capabilities.srv_resolution,
            },
        }
    }

    /// The throttled snapshot.
    pub fn state(&mut self, now: Instant) -> StateEventDto {
        let seq = self.next_seq();
        let snapshot = self.runtime().controller().ui_snapshot(now);
        let capture = self.take_captured().map(|(target, vk)| CaptureDto {
            target: target.target(),
            vk,
            // `Escape` is the managed "clear this bind" (`InputHooks.CaptureKey`), so the UI
            // stores `0` for it instead of the key code.
            unbind: vk == ESCAPE_VK,
        });
        let capture_target = self.pending_capture_target();
        let frame = self.runtime().gtb_frame();

        StateEventDto {
            seq,
            at_ms: self.runtime().now_ms(),
            connected: snapshot.connected,
            injected: snapshot.injected,
            version: snapshot.version,
            capabilities_revision: self.runtime().controller().store().capabilities_revision(),
            state_age_ms: snapshot.state_age_ms,
            gui_open: snapshot.gui_open,
            screen_name: snapshot.screen_name,
            modules_on: snapshot.modules_on,
            can_click: snapshot.can_click,
            pointer_state_sampling: snapshot.pointer_state_sampling,
            bridge_usable: snapshot.bridge_usable,
            notes: snapshot.notes,
            armed: self.runtime().armed(),
            clicking: self.runtime().controller().is_clicking(),
            aim_samples: self.runtime().controller().store().aim_samples(),
            enabled: enabled_ids(self.runtime()),
            gtb: gtb(&frame),
            stats: stats(&self.runtime().stats()),
            link_failure: self.runtime().link_failure().map(link_failure),
            capture,
            capture_target,
        }
    }

    /// The working profile the UI edits.
    #[must_use]
    pub fn profile(&self) -> Profile {
        self.runtime().controller().profile()
    }
}

/// `VK_ESCAPE`.
const ESCAPE_VK: i32 = 0x1B;

/// Every catalog module's live state.
#[must_use]
pub fn module_states(runtime: &aoko_core::runtime::Runtime) -> Vec<ModuleStateDto> {
    let profile = runtime.controller().profile();
    module_catalog::ALL
        .iter()
        .map(|entry| ModuleStateDto {
            id: entry.id.to_owned(),
            enabled: runtime.module_enabled(entry.id),
            supported: runtime.module_supported(entry.id),
            key: profile.module_keys.get(entry.id).copied().unwrap_or(0),
            enabled_flag: flag_name(entry.enabled_flag),
        })
        .collect()
}

/// One module's state, or the refusal naming the id.
///
/// # Errors
/// [`crate::ipc::CommandError::INVALID`] for an id the catalog does not carry: a command that
/// invented a switch for an unknown id would be a switch nothing reads.
pub fn module_state(
    runtime: &aoko_core::runtime::Runtime,
    id: &str,
) -> Result<ModuleStateDto, crate::ipc::CommandError> {
    let entry = module_catalog::ALL
        .iter()
        .find(|entry| entry.id.eq_ignore_ascii_case(id))
        .ok_or_else(|| {
            crate::ipc::CommandError::invalid(format!("'{id}' is not a catalog module"))
        })?;
    let profile = runtime.controller().profile();
    Ok(ModuleStateDto {
        id: entry.id.to_owned(),
        enabled: runtime.module_enabled(entry.id),
        supported: runtime.module_supported(entry.id),
        key: profile.module_keys.get(entry.id).copied().unwrap_or(0),
        enabled_flag: flag_name(entry.enabled_flag),
    })
}

/// The catalog ids that are on, in catalog order.
#[must_use]
pub fn enabled_ids(runtime: &aoko_core::runtime::Runtime) -> Vec<String> {
    module_catalog::ALL
        .iter()
        .filter(|entry| runtime.module_enabled(entry.id))
        .map(|entry| entry.id.to_owned())
        .collect()
}

/// The ten roles of every built-in palette, from `aoko_protocol::palettes`.
#[must_use]
pub fn builtin_palettes() -> Vec<PaletteDto> {
    palettes::BUILTIN_PALETTES
        .iter()
        .map(|palette| {
            let roles = palettes::builtin_hex_roles(palette);
            PaletteDto {
                name: palette.name.to_owned(),
                builtin: true,
                roles: PaletteRolesDto {
                    background: roles[0].clone(),
                    panel: roles[1].clone(),
                    slider_background: roles[2].clone(),
                    slider_foreground: roles[3].clone(),
                    accent: roles[4].clone(),
                    accent_secondary: roles[5].clone(),
                    text: roles[6].clone(),
                    dim_text: roles[7].clone(),
                    tab_selected: roles[8].clone(),
                    tab_hover: roles[9].clone(),
                },
            }
        })
        .collect()
}

/// The bridge link and what the attached bridge advertises.
#[must_use]
pub fn bridge_status(
    runtime: &aoko_core::runtime::Runtime,
    capabilities: &aoko_platform::CapabilityReport,
) -> BridgeStatusDto {
    let advertised = runtime.advertised_capabilities();
    BridgeStatusDto {
        connected: runtime.controller().store().is_connected(),
        injected: runtime.controller().store().is_injected(),
        version: runtime.controller().store().version(),
        usable: capabilities.bridge.is_usable(),
        support: support_name(&capabilities.bridge),
        address: aoko_platform::BRIDGE_ADDRESS.to_string(),
        modules: advertised.modules().map(str::to_owned).collect(),
        settings: advertised.settings().map(str::to_owned).collect(),
        state_fields: advertised.state_fields().map(str::to_owned).collect(),
        actions: advertised.actions().map(str::to_owned).collect(),
        failure: runtime
            .link_failure()
            .map(|failure| link_failure(failure).message),
    }
}

fn support_name(support: &BridgeSupport) -> String {
    match support {
        BridgeSupport::Supported => "supported",
        BridgeSupport::SupportedWithLibrary { .. } => "supportedWithLibrary",
        BridgeSupport::UnsupportedOnLinuxYet => "unsupportedOnLinuxYet",
        BridgeSupport::Blocked { .. } => "blocked",
    }
    .to_owned()
}

fn link_failure(failure: LinkFailure) -> LinkFailureDto {
    match failure {
        LinkFailure::ConnectFailed { port } => LinkFailureDto {
            kind: "connectFailed".to_owned(),
            port: Some(port),
            message: format!(
                "the bridge at 127.0.0.1:{port} did not answer; inject the bridge and try again"
            ),
        },
        LinkFailure::Disconnected => LinkFailureDto {
            kind: "disconnected".to_owned(),
            port: None,
            message: "the bridge link dropped; the reader is dialling it again".to_owned(),
        },
        LinkFailure::Reconnecting => LinkFailureDto {
            kind: "reconnecting".to_owned(),
            port: None,
            message: "waiting for the bridge to come back".to_owned(),
        },
    }
}

fn gtb(frame: &aoko_core::app::GtbFrame) -> GtbDto {
    GtbDto {
        hint: frame.hint.clone(),
        count: frame.count,
        preview: frame.preview.clone(),
    }
}

/// The counters, read from a runtime.
#[must_use]
pub fn stats_of(runtime: &aoko_core::runtime::Runtime) -> StatsDto {
    stats(&runtime.stats())
}

fn stats(tracker: &StatsTracker) -> StatsDto {
    StatsDto {
        total_clicks: tracker.total_clicks(),
        left_clicks: tracker.left_clicks(),
        right_clicks: tracker.right_clicks(),
        average_cps: tracker.average_cps_text(),
        peak_cps: tracker.peak_cps_text(),
        playtime: tracker.total_playtime_text(),
        buckets: tracker
            .buckets()
            .iter()
            .map(|bucket| StatsBucketDto {
                label: bucket.label().to_owned(),
                count: bucket.count(),
            })
            .collect(),
    }
}

fn platform_name() -> String {
    match aoko_platform::probe_capabilities().session {
        aoko_platform::SessionKind::Windows => "windows",
        aoko_platform::SessionKind::X11 => "linuxX11",
        aoko_platform::SessionKind::Wayland => "linuxWayland",
        _ => "unknown",
    }
    .to_owned()
}

/// Whether a module's flag is one the profile stores, used by the tests that pin the catalog.
#[cfg(test)]
fn stored_flag(
    entry: &module_catalog::Entry,
) -> Option<aoko_protocol::module_catalog::EnabledFlag> {
    module_catalog::flag_for_id(entry.id)
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn every_catalog_module_reaches_the_module_state_list_once() {
        let runtime = aoko_core::runtime::Runtime::headless();
        let states = module_states(&runtime);
        assert_eq!(states.len(), module_catalog::ALL.len());
        assert_eq!(
            states
                .iter()
                .map(|state| state.id.as_str())
                .collect::<Vec<_>>(),
            module_catalog::ALL
                .iter()
                .map(|entry| entry.id)
                .collect::<Vec<_>>(),
            "the order is the catalog's"
        );
        for state in &states {
            assert!(!state.enabled, "a fresh controller has every switch off");
            assert!(
                stored_flag(
                    module_catalog::ALL
                        .iter()
                        .find(|entry| entry.id == state.id)
                        .expect("row")
                )
                .is_some()
                    || state.enabled_flag == "never",
                "{}: a flag or never",
                state.id
            );
        }
    }

    #[test]
    fn an_unknown_module_id_is_refused_by_name() {
        let runtime = aoko_core::runtime::Runtime::headless();
        let error = module_state(&runtime, "notARealModule").expect_err("refused");
        assert!(error.message.contains("notARealModule"));
    }

    #[test]
    fn the_palette_list_is_the_protocol_table_with_ten_hex_roles() {
        let list = builtin_palettes();
        assert_eq!(list.len(), palettes::BUILTIN_PALETTES.len());
        let first = list.first().expect("Frost Night is first");
        assert_eq!(first.name, "Frost Night");
        assert!(first.builtin);
        assert_eq!(first.roles.background, "#0A0F1B");
        assert_eq!(first.roles.accent, "#6C93FF");
        let slate = list
            .iter()
            .find(|palette| palette.name == "Slate")
            .expect("Slate stays");
        assert_eq!(slate.roles.accent, "#C7625A");
        for palette in &list {
            for role in [
                &palette.roles.background,
                &palette.roles.panel,
                &palette.roles.accent,
                &palette.roles.text,
            ] {
                assert_eq!(role.len(), 7, "a #RRGGBB role");
                assert!(role.starts_with('#'));
            }
        }
    }
}
