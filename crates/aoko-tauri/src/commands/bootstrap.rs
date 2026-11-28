//! The startup payload and the palette table.

use tauri::State;

use crate::host::snapshot::builtin_palettes;
use crate::host::Host;
use crate::ipc::bootstrap::BootstrapDto;
use crate::ipc::PaletteDto;

/// Everything the first paint needs, in one call.
///
/// Infallible on purpose: a store that cannot list its configs still lets the window open, and
/// carries its refusal as `configs.error` rather than rejecting the call that also fetches the
/// catalog, the profile and the palette table.
#[tauri::command]
pub fn bootstrap(host: State<'_, Host>) -> BootstrapDto {
    host.read(|core| core.bootstrap())
}

/// The eighteen built-in palettes, with their ten roles as `#RRGGBB`.
#[tauri::command]
pub fn palette_list() -> Vec<PaletteDto> {
    builtin_palettes()
}
