//! User-defined GUI palettes, ported from `Aoko/Core/CustomPalette.cs`.
//!
//! All colours are stored as `#RRGGBB` hex strings so a palette is fully
//! self-contained on disk and forward-compatible with future editors that expose
//! more of the individual roles.
//!
//! Ten roles: this is `MainWindow.GuiPalettes`, which arbitration decision 1 makes
//! normative over the derived eight-role `ThemeManager.Themes` view.

use serde::{Deserialize, Serialize};

/// A user-defined GUI colour palette.
#[derive(Debug, Clone, PartialEq, Eq, Serialize, Deserialize)]
pub struct CustomPalette {
    #[serde(default = "default_name")]
    pub name: String,
    #[serde(default = "default_background")]
    pub background: String,
    #[serde(default = "default_panel")]
    pub panel: String,
    #[serde(rename = "sliderBackground", default = "default_slider_background")]
    pub slider_background: String,
    #[serde(rename = "sliderForeground", default = "default_slider_foreground")]
    pub slider_foreground: String,
    #[serde(default = "default_accent")]
    pub accent: String,
    #[serde(default = "default_text")]
    pub text: String,
    #[serde(rename = "dimText", default = "default_dim_text")]
    pub dim_text: String,
    #[serde(rename = "tabSelected", default = "default_tab_selected")]
    pub tab_selected: String,
    #[serde(rename = "tabHover", default = "default_tab_hover")]
    pub tab_hover: String,
}

fn default_name() -> String {
    "Custom".to_owned()
}
fn default_background() -> String {
    "#0A0B0F".to_owned()
}
fn default_panel() -> String {
    "#12141A".to_owned()
}
fn default_slider_background() -> String {
    "#181B22".to_owned()
}
fn default_slider_foreground() -> String {
    "#2A2F38".to_owned()
}
fn default_accent() -> String {
    "#C7625A".to_owned()
}
fn default_text() -> String {
    "#E8EAEE".to_owned()
}
fn default_dim_text() -> String {
    "#7A8290".to_owned()
}
fn default_tab_selected() -> String {
    "#1F2229".to_owned()
}
fn default_tab_hover() -> String {
    "#181B22".to_owned()
}

impl Default for CustomPalette {
    fn default() -> Self {
        Self {
            name: default_name(),
            background: default_background(),
            panel: default_panel(),
            slider_background: default_slider_background(),
            slider_foreground: default_slider_foreground(),
            accent: default_accent(),
            text: default_text(),
            dim_text: default_dim_text(),
            tab_selected: default_tab_selected(),
            tab_hover: default_tab_hover(),
        }
    }
}

/// Serialises the palette set the way `PaletteStore.JsonOptions` does: camelCase,
/// indented.
#[must_use]
pub fn to_palettes_json(palettes: &[CustomPalette]) -> String {
    serde_json::to_string_pretty(palettes).unwrap_or_default()
}

/// Parses a palette file. Malformed input degrades to an empty set, matching the
/// managed best-effort loader.
#[must_use]
pub fn from_palettes_json(json: &str) -> Vec<CustomPalette> {
    if json.trim().is_empty() {
        return Vec::new();
    }
    serde_json::from_str(json).unwrap_or_default()
}

/// Inserts or replaces a palette by name (case-insensitive).
pub fn upsert(palettes: &mut Vec<CustomPalette>, palette: CustomPalette) {
    match palettes
        .iter()
        .position(|existing| existing.name.eq_ignore_ascii_case(&palette.name))
    {
        Some(index) => palettes[index] = palette,
        None => palettes.push(palette),
    }
}

/// Removes every palette with the given name (case-insensitive).
pub fn delete(palettes: &mut Vec<CustomPalette>, name: &str) {
    palettes.retain(|existing| !existing.name.eq_ignore_ascii_case(name));
}

/// How many colour roles one `MainWindow.GuiPalettes` row carries.
///
/// Positional order, shared by every reader: background, panel, slider background,
/// slider foreground, accent, **accent secondary (inert)**, text, dim text, tab
/// selected, tab hover. `Aoko/Core/CustomPalette.cs` persists nine of these and
/// omits the inert one, which is why a custom palette leaves it absent.
pub const BUILTIN_ROLE_COUNT: usize = 10;

/// One row of the built-in palette table, `MainWindow.GuiPalettes`
/// (`MainWindow.xaml.cs:137-373`).
///
/// This table lives here rather than in the view layer because the web UI paints
/// it: the view receives these roles as CSS custom properties from a Rust command.
#[derive(Debug, Clone, Copy, PartialEq, Eq)]
pub struct BuiltinPalette {
    /// Managed palette name, used for lookup and for the profile's `GuiTheme`.
    pub name: &'static str,
    /// The ten roles, in [`BUILTIN_ROLE_COUNT`] order.
    pub roles: [u32; BUILTIN_ROLE_COUNT],
}

/// The built-in palettes: the two Frost rows the Tauri window opens with, then the eighteen of
/// `MainWindow.GuiPalettes` in their managed order, followed by Sundown.
///
/// Rows from `Slate` through `Snowy Sky` are diffable against `MainWindow.xaml.cs:137-373` line for line. The
/// Frost rows are new: blue, one dark and one light, and the first row is the fallback for a
/// name nothing resolves.
pub const BUILTIN_PALETTES: [BuiltinPalette; 21] = [
    BuiltinPalette {
        name: "Frost Night",
        roles: [
            0x0A0F1B, 0x121A2B, 0x232F48, 0x6C93FF, 0x6C93FF, 0x6C93FF, 0xE4ECFA, 0x8D9DBB,
            0x121A2B, 0x172138,
        ],
    },
    BuiltinPalette {
        name: "Frost",
        roles: [
            0xE6EDF9, 0xFFFFFF, 0xDBE4F4, 0x2C5BFF, 0x2C5BFF, 0x2C5BFF, 0x0D1A35, 0x5A6B88,
            0xFFFFFF, 0xD9E3F5,
        ],
    },
    BuiltinPalette {
        name: "Slate",
        roles: [
            0x0A0B0F, 0x12141A, 0x181B22, 0x2A2F38, 0xC7625A, 0xC7625A, 0xE8EAEE, 0x7A8290,
            0x1F2229, 0x181B22,
        ],
    },
    BuiltinPalette {
        name: "Ink",
        roles: [
            0x08090B, 0x101115, 0x16181C, 0x262830, 0xB0B6C0, 0xB0B6C0, 0xE8EAEE, 0x7A828F,
            0x1D1F23, 0x16181C,
        ],
    },
    BuiltinPalette {
        name: "Graphite",
        roles: [
            0x0B0B0D, 0x131316, 0x19191C, 0x2A2A2D, 0xB89B82, 0xB89B82, 0xE8E8EA, 0x82827E,
            0x222226, 0x19191C,
        ],
    },
    BuiltinPalette {
        name: "Steel",
        roles: [
            0x08090C, 0x0F1218, 0x161A21, 0x262C35, 0x6B8DAB, 0x6B8DAB, 0xE5E8EE, 0x7286A0,
            0x1F232C, 0x161A21,
        ],
    },
    BuiltinPalette {
        name: "Blend",
        roles: [
            0x070B14, 0x0D1424, 0x131E33, 0x1C2B49, 0x4794FD, 0x47FDA0, 0xEDF3F7, 0x7B94B5,
            0x16233B, 0x10192A,
        ],
    },
    BuiltinPalette {
        name: "Lush",
        roles: [
            0x080D09, 0x0F1710, 0x17241A, 0x223325, 0xA8E063, 0x56AB2F, 0xEEF5EE, 0x7A9C7D,
            0x1B291D, 0x131D15,
        ],
    },
    BuiltinPalette {
        name: "Water",
        roles: [
            0x060B12, 0x0B1624, 0x102136, 0x18304D, 0x0CE8C7, 0x0CA3E8, 0xEAF7F8, 0x709CB8,
            0x12253D, 0x0E1D30,
        ],
    },
    BuiltinPalette {
        name: "Lime Water",
        roles: [
            0x060E0E, 0x0B1B1B, 0x112828, 0x1A3A3A, 0x12FFF7, 0xB3FFAB, 0xF0FAF9, 0x70A5A0,
            0x142E2E, 0x0E2222,
        ],
    },
    BuiltinPalette {
        name: "Digital Horizon",
        roles: [
            0x090A14, 0x121324, 0x1B1D33, 0x262947, 0x5FC3E4, 0xE55D87, 0xF3EDF5, 0x8E7FA8,
            0x1E213D, 0x15172C,
        ],
    },
    BuiltinPalette {
        name: "Coral",
        roles: [
            0x0A0B0F, 0x14151C, 0x1E202B, 0x2D3040, 0xF4A896, 0x348597, 0xF7EDEB, 0xA08785,
            0x222430, 0x191B24,
        ],
    },
    BuiltinPalette {
        name: "Magic",
        roles: [
            0x060714, 0x0D0F24, 0x151838, 0x202554, 0x7F9EFF, 0x8E2DE2, 0xEDF1FF, 0x808EC7,
            0x171B3D, 0x10132B,
        ],
    },
    BuiltinPalette {
        name: "Blossom",
        roles: [
            0x0B0812, 0x161121, 0x221B30, 0x302742, 0xE2D0F9, 0x317773, 0xF7F2FD, 0x9E8CAE,
            0x251D36, 0x1A1426,
        ],
    },
    BuiltinPalette {
        name: "Pastel",
        roles: [
            0x0D0A10, 0x18131E, 0x241D2B, 0x332A3D, 0xF39BB2, 0xCFC4F3, 0xFBF3F6, 0xA8909D,
            0x292131, 0x1C1722,
        ],
    },
    BuiltinPalette {
        name: "Sunkist",
        roles: [
            0x0E0B07, 0x1A150D, 0x262014, 0x382F1E, 0xF2C94C, 0xF2994A, 0xFFF9ED, 0xA89675,
            0x2E2517, 0x1E1810,
        ],
    },
    BuiltinPalette {
        name: "Nord",
        roles: [
            0x0B0E12, 0x12181F, 0x1B242E, 0x263340, 0x8FBCBB, 0xA3BE8C, 0xECEFF4, 0x7B889B,
            0x1E2833, 0x151C24,
        ],
    },
    BuiltinPalette {
        name: "Cherry",
        roles: [
            0x0F080C, 0x1C1018, 0x2B1925, 0x3D2434, 0xBB377D, 0xFBD3E9, 0xFCF2F7, 0xA87C93,
            0x301D2A, 0x21141D,
        ],
    },
    BuiltinPalette {
        name: "Aubergine",
        roles: [
            0x0E060D, 0x1A0C18, 0x281325, 0x3B1D37, 0xAA076B, 0x61045F, 0xFAEBF7, 0x9E6E95,
            0x2F162B, 0x200F1E,
        ],
    },
    BuiltinPalette {
        name: "Snowy Sky",
        roles: [
            0x060C10, 0x0C1820, 0x132430, 0x1D3445, 0x01ABB3, 0x12E8E8, 0xEAF8FA, 0x75A2AC,
            0x152836, 0x0E1B24,
        ],
    },
    BuiltinPalette {
        name: "Sundown",
        roles: [
            0x1E172C, 0x2B213A, 0x493959, 0xFFC092, 0xFFC092, 0xD0B4FF, 0xFFF3E1, 0xD2C4DC,
            0x4A3446, 0x3B2D46,
        ],
    },
];

/// Looks a built-in palette up the way `NormalizeThemeName` does: trimmed and
/// case-insensitive. `None` for a blank or unknown name, so the caller decides what
/// the fallback is.
#[must_use]
pub fn builtin(name: &str) -> Option<&'static BuiltinPalette> {
    let trimmed = name.trim();
    BUILTIN_PALETTES
        .iter()
        .find(|palette| palette.name.eq_ignore_ascii_case(trimmed))
}

/// The built-in palette names, in table order (which is the Settings listing order).
pub fn builtin_names() -> impl Iterator<Item = &'static str> {
    BUILTIN_PALETTES.iter().map(|palette| palette.name)
}

/// Renders one palette's roles as `#RRGGBB` strings, in [`BUILTIN_ROLE_COUNT`] order.
///
/// The wire form the host sends and the TS theme applies: a palette crosses the IPC
/// boundary as data, never as a Rust colour type.
#[must_use]
pub fn builtin_hex_roles(palette: &BuiltinPalette) -> [String; BUILTIN_ROLE_COUNT] {
    palette
        .roles
        .map(|role| format!("#{:06X}", role & 0x00FF_FFFF))
}

#[cfg(test)]
mod builtin_tests {
    use super::*;

    #[test]
    fn the_table_keeps_the_managed_order_and_names() {
        let names: Vec<&'static str> = builtin_names().collect();
        assert_eq!(names.len(), 21);
        assert_eq!(&names[..3], ["Frost Night", "Frost", "Slate"]);
        assert_eq!(names[16], "Nord");
        assert_eq!(names[17], "Cherry");
        assert_eq!(names[19], "Snowy Sky");
        assert_eq!(names[20], "Sundown");
    }

    #[test]
    fn slate_carries_the_managed_roles() {
        let slate = builtin("slate").expect("Slate resolves case-insensitively");
        assert_eq!(
            builtin_hex_roles(slate),
            [
                "#0A0B0F", "#12141A", "#181B22", "#2A2F38", "#C7625A", "#C7625A", "#E8EAEE",
                "#7A8290", "#1F2229", "#181B22"
            ]
        );
        assert_eq!(builtin("  Nord  ").map(|p| p.name), Some("Nord"));
        assert!(builtin("").is_none());
        assert!(builtin("no such palette").is_none());
    }

    #[test]
    fn no_two_rows_share_a_name() {
        let mut names: Vec<&'static str> = builtin_names().collect();
        names.sort_unstable();
        let before = names.len();
        names.dedup();
        assert_eq!(names.len(), before);
    }
}
