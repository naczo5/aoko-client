//! The module switches.

use tauri::State;

use crate::host::Host;
use crate::ipc::errors::CommandError;
use crate::ipc::ModuleStateDto;

/// Flips one module and returns its new state.
///
/// # Errors
/// [`CommandError::INVALID`] for an id the catalog does not carry.
#[tauri::command(rename_all = "camelCase")]
pub fn set_module_enabled(
    host: State<'_, Host>,
    id: String,
    enabled: bool,
) -> Result<ModuleStateDto, CommandError> {
    host.update(move |core| core.set_module_enabled(&id, enabled))
}

/// Every catalog module's live state, in catalog order.
#[tauri::command]
pub fn module_list(host: State<'_, Host>) -> Vec<ModuleStateDto> {
    host.read(|core| core.modules())
}
