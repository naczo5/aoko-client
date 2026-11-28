//! The Servers tab: `server.join` is wired, the row store is not.
//!
//! Joining needs only the parsed address and the link, so it is real. The saved server list is
//! `servers.json`, whose only writer was `views::file_store` in `crates/aoko-app` — a crate the
//! Tauri migration deleted — so the row commands refuse by name, the same reason the account
//! rows do.

use tauri::State;

use crate::host::Host;
use crate::ipc::errors::CommandError;

/// Sends `server.join` for a validated address.
///
/// # Errors
/// [`CommandError::INVALID`] for an address that does not parse,
/// [`CommandError::UNAVAILABLE`] when no link is up.
#[tauri::command(rename_all = "camelCase")]
pub fn server_join(
    host: State<'_, Host>,
    host_name: String,
    port: u16,
) -> Result<i32, CommandError> {
    host.read(|core| core.join_server(&host_name, port))
}

/// The saved servers.
///
/// # Errors
/// Always [`CommandError::NOT_BACKED`]: this build has no `servers.json` store.
#[tauri::command]
pub fn server_list() -> Result<Vec<serde_json::Value>, CommandError> {
    Err(refusal("the server list"))
}

/// Adds or edits a saved server.
///
/// The row is shape-checked before the refusal so a caller that sends a bare string hears
/// "a server row is an object" rather than a deserialization error.
///
/// # Errors
/// [`CommandError::INVALID`] for a row that is not an object, otherwise as [`server_list`].
#[tauri::command(rename_all = "camelCase")]
pub fn server_save(row: serde_json::Value) -> Result<Vec<serde_json::Value>, CommandError> {
    if !row.is_object() {
        return Err(CommandError::invalid("a server row is an object"));
    }
    Err(refusal("saving a server"))
}

/// Removes a saved server.
///
/// # Errors
/// [`CommandError::INVALID`] for an empty id, otherwise as [`server_list`].
#[tauri::command(rename_all = "camelCase")]
pub fn server_remove(id: String) -> Result<Vec<serde_json::Value>, CommandError> {
    if id.trim().is_empty() {
        return Err(CommandError::invalid("a server id is required"));
    }
    Err(refusal(&format!("removing the server '{id}'")))
}

fn refusal(what: &str) -> CommandError {
    CommandError::not_backed(
        what,
        "servers.json has no store in this build: its only writer went with the GPUI host \
         (crates/aoko-app) in the Tauri migration, so nothing here writes it",
    )
}
