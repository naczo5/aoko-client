//! The catalog as the UI receives it: one row per `aoko_protocol::module_catalog::ALL`
//! entry, plus the setting bounds each card needs.
//!
//! This module reads the protocol's catalog and never invents a fact: `dev_only`, `beta`
//! and the surface flags come from the `Entry`, and the enabled flag is the same switch the
//! runtime flips. Tab grouping is a design decision and stays in the UI, which is why no tab
//! name appears here.

use serde::{Deserialize, Serialize};

use aoko_protocol::module_catalog::{self, Entry, Surfaces};

/// Every catalog entry, in catalog order.
#[derive(Debug, Clone, PartialEq, Eq, Serialize, Deserialize)]
#[serde(rename_all = "camelCase")]
pub struct CatalogDto {
    /// The entries.
    pub entries: Vec<CatalogEntryDto>,
    /// How many there are. Carried so the UI can assert it received all of them without
    /// hardcoding 42 in a second place.
    pub module_count: usize,
}

/// One module card's data.
#[derive(Debug, Clone, PartialEq, Eq, Serialize, Deserialize)]
#[serde(rename_all = "camelCase")]
pub struct CatalogEntryDto {
    /// Catalog id, e.g. `autoclicker`.
    pub id: String,
    /// Managed display name.
    pub display_name: String,
    /// Hidden unless Dev Mode is on.
    pub dev_only: bool,
    /// Listed in the Beta tab.
    pub beta: bool,
    /// Has a keybind button and a module key entry.
    pub keybindable: bool,
    /// Counted by Discord Rich Presence.
    pub discord: bool,
    /// Shown in the in-game module list.
    pub overlay: bool,
    /// Listed in the bridge capability payloads.
    pub capability: bool,
    /// The switch this module writes, or `"never"` for the two keybind-only actions.
    ///
    /// A string rather than an integer so a profile file and a JSON payload stay readable,
    /// and so the UI can name a switch it does not model.
    pub enabled_flag: String,
    /// The card's numeric settings, with the bounds the profile enforces.
    pub settings: Vec<SettingSpecDto>,
}

/// One numeric setting on a card.
#[derive(Debug, Clone, PartialEq, Eq, Serialize, Deserialize)]
#[serde(rename_all = "camelCase")]
pub struct SettingSpecDto {
    /// Key in the `config` frame the bridge reads.
    pub wire_key: String,
    /// Property name on the profile, which is also the `updateProfile` patch key.
    pub property: String,
    /// Inclusive lower bound.
    pub min: i32,
    /// Inclusive upper bound.
    pub max: i32,
    /// Managed default.
    pub default: i32,
}

impl CatalogDto {
    /// Builds the catalog from the protocol table.
    #[must_use]
    pub fn from_catalog() -> Self {
        let entries = module_catalog::ALL.iter().map(entry).collect::<Vec<_>>();
        Self {
            module_count: entries.len(),
            entries,
        }
    }

    /// The ids, in catalog order.
    #[must_use]
    pub fn ids(&self) -> Vec<&str> {
        self.entries.iter().map(|entry| entry.id.as_str()).collect()
    }
}

fn entry(entry: &Entry) -> CatalogEntryDto {
    CatalogEntryDto {
        id: entry.id.to_owned(),
        display_name: entry.display_name.to_owned(),
        dev_only: entry.dev_only,
        beta: entry.beta,
        keybindable: entry.required_surfaces.contains(Surfaces::KEYBIND_MAPS),
        discord: entry.required_surfaces.contains(Surfaces::DISCORD_RPC),
        overlay: entry.required_surfaces.contains(Surfaces::OVERLAY_LIST),
        capability: entry.required_surfaces.contains(Surfaces::CAPABILITY),
        enabled_flag: flag_name(entry.enabled_flag),
        settings: entry
            .settings
            .iter()
            .map(|setting| SettingSpecDto {
                wire_key: setting.wire_key.to_owned(),
                property: setting.property.to_owned(),
                min: setting.min,
                max: setting.max,
                default: setting.default,
            })
            .collect(),
    }
}

/// The catalog's own spelling for a switch, lowercased from the variant name.
///
/// `EnabledFlag::LeftClick` becomes `leftClick`, so a TypeScript union and a JSON payload
/// read the same as the rest of the IPC surface.
#[must_use]
pub fn flag_name(flag: module_catalog::EnabledFlag) -> String {
    let managed = format!("{flag:?}");
    let mut out = String::with_capacity(managed.len());
    let mut first = true;
    for character in managed.chars() {
        if first {
            out.extend(character.to_lowercase());
            first = false;
        } else {
            out.push(character);
        }
    }
    out
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn every_catalog_module_reaches_the_payload_once() {
        let catalog = CatalogDto::from_catalog();
        assert_eq!(catalog.module_count, module_catalog::ALL.len());
        assert_eq!(catalog.entries.len(), module_catalog::ALL.len());
        let mut ids = catalog.ids();
        let before = ids.len();
        ids.sort_unstable();
        ids.dedup();
        assert_eq!(
            ids.len(),
            before,
            "a duplicated catalog id would double a card"
        );
    }

    #[test]
    fn the_surface_flags_follow_the_protocol_table() {
        let catalog = CatalogDto::from_catalog();
        let autoclicker = catalog
            .entries
            .iter()
            .find(|entry| entry.id == "autoclicker")
            .expect("autoclicker is a catalog row");
        assert!(autoclicker.keybindable);
        assert!(autoclicker.overlay);
        assert!(autoclicker.capability);
        assert_eq!(autoclicker.enabled_flag, "leftClick");

        let panic = catalog
            .entries
            .iter()
            .find(|entry| entry.id == "panic")
            .expect("panic is a catalog row");
        assert_eq!(panic.enabled_flag, "never");
    }

    #[test]
    fn setting_bounds_are_the_protocol_ones_and_ordered_min_under_max() {
        let catalog = CatalogDto::from_catalog();
        let with_settings: Vec<&CatalogEntryDto> = catalog
            .entries
            .iter()
            .filter(|entry| !entry.settings.is_empty())
            .collect();
        assert!(!with_settings.is_empty(), "some module carries settings");
        for entry in with_settings {
            for setting in &entry.settings {
                assert!(
                    setting.min <= setting.default,
                    "{}::{} default is under its minimum",
                    entry.id,
                    setting.property
                );
                assert!(
                    setting.default <= setting.max,
                    "{}::{} default is over its maximum",
                    entry.id,
                    setting.property
                );
                assert!(!setting.wire_key.is_empty());
                assert!(!setting.property.is_empty());
            }
        }
    }

    #[test]
    fn a_flag_name_is_camel_cased_with_a_lowercase_first_letter() {
        assert_eq!(flag_name(module_catalog::EnabledFlag::Never), "never");
        assert_eq!(
            flag_name(module_catalog::EnabledFlag::GtbHelper),
            "gtbHelper"
        );
        assert_eq!(
            flag_name(module_catalog::EnabledFlag::HudEditorActive),
            "hudEditorActive"
        );
    }
}
