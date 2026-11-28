//! The named configs on disk.

use tauri::State;

use crate::host::Host;
use crate::ipc::errors::CommandError;

/// The config names the store lists.
///
/// # Errors
/// The store's refusal when there is no directory or it cannot be read.
#[tauri::command]
pub fn profile_list(host: State<'_, Host>) -> Result<Vec<String>, CommandError> {
    host.read(|core| core.list_configs())
}

/// Loads a named config into the working profile.
///
/// # Errors
/// A miss for a name that is not on disk, or a document that will not parse.
#[tauri::command(rename_all = "camelCase")]
pub fn profile_load(
    host: State<'_, Host>,
    name: String,
) -> Result<serde_json::Value, CommandError> {
    host.update(move |core| core.load_config(&name))
}

/// Saves the current settings under a name, returning the sanitised name.
///
/// # Errors
/// [`CommandError::INVALID`] for a name that sanitises to nothing, else the store's error.
#[tauri::command(rename_all = "camelCase")]
pub fn profile_save(host: State<'_, Host>, name: String) -> Result<String, CommandError> {
    host.update(move |core| core.save_config(&name))
}

/// Deletes a named config and returns the remaining names.
///
/// # Errors
/// A miss for a name that is not on disk, else the store's error.
#[tauri::command(rename_all = "camelCase")]
pub fn profile_delete(
    host: State<'_, Host>,
    name: String,
) -> Result<Vec<String>, CommandError> {
    host.update(move |core| core.delete_config(&name))
}

/// Reveals the config directory in the OS file manager.
///
/// # Errors
/// [`CommandError::UNAVAILABLE`] when there is no directory or no file manager to open it.
#[tauri::command]
pub fn open_configs_folder(host: State<'_, Host>) -> Result<(), CommandError> {
    host.read(|core| core.open_configs_folder())
}
