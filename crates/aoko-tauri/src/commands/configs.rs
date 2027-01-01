//! The named configs on disk.
//!
//! Every command here does disk I/O, so every one is `async` and hands the call to the async
//! runtime's blocking pool: a slow disk (or a network-mounted profile directory) must never
//! block the main thread's event loop, and a sync command body runs on exactly that thread.

use tauri::AppHandle;

use crate::commands::offload::offload;
use crate::ipc::errors::CommandError;

/// The config names the store lists.
///
/// # Errors
/// The store's refusal when there is no directory or it cannot be read.
#[tauri::command]
pub async fn profile_list(app: AppHandle) -> Result<Vec<String>, CommandError> {
    offload(app, |host| host.read(|core| core.list_configs())).await
}

/// Loads a named config into the working profile.
///
/// # Errors
/// A miss for a name that is not on disk, or a document that will not parse.
#[tauri::command(rename_all = "camelCase")]
pub async fn profile_load(app: AppHandle, name: String) -> Result<serde_json::Value, CommandError> {
    offload(app, move |host| {
        host.update(move |core| core.load_config(&name))
    })
    .await
}

/// Saves the current settings under a name, returning the sanitised name.
///
/// `overwrite` is optional on the wire and defaults to `true`, which is the behaviour every
/// existing caller had. The card sends `false` for a name typed into its name box: the save is
/// then create-only, and a name that already exists — after sanitisation, or on the
/// case-insensitive volume the shipped host targets — comes back as [`CommandError::EXISTS`],
/// which is what turns the collision into the card's "Overwrite '…'?" question instead of a
/// silently replaced config.
///
/// # Errors
/// [`CommandError::INVALID`] for a name that sanitises to nothing or is the auto-save slot's,
/// [`CommandError::EXISTS`] for a taken name when `overwrite` is false, else the store's error.
#[tauri::command(rename_all = "camelCase")]
pub async fn profile_save(
    app: AppHandle,
    name: String,
    overwrite: Option<bool>,
) -> Result<String, CommandError> {
    offload(app, move |host| {
        host.update(move |core| core.save_config(&name, overwrite.unwrap_or(true)))
    })
    .await
}

/// Deletes a named config and returns the remaining names.
///
/// # Errors
/// A miss for a name that is not on disk, else the store's error.
#[tauri::command(rename_all = "camelCase")]
pub async fn profile_delete(app: AppHandle, name: String) -> Result<Vec<String>, CommandError> {
    offload(app, move |host| {
        host.update(move |core| core.delete_config(&name))
    })
    .await
}

/// Reveals the config directory in the OS file manager.
///
/// # Errors
/// [`CommandError::UNAVAILABLE`] when there is no directory or no file manager to open it.
#[tauri::command]
pub async fn open_configs_folder(app: AppHandle) -> Result<(), CommandError> {
    offload(app, |host| host.read(|core| core.open_configs_folder())).await
}
