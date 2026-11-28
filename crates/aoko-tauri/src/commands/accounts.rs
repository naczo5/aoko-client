//! The Accounts tab: the live-session commands are wired, the row store is not.
//!
//! The two `account.*` commands need nothing but the link, so they are real. Listing, adding,
//! removing and switching accounts needs `accounts.json`, whose only writer is
//! `views::file_store` inside `crates/aoko-app` — the crate Phase 4 deletes. A second writer
//! here would be two implementations of one file, so those four refuse by name and the UI
//! renders the reason.

use tauri::State;

use crate::host::Host;
use crate::ipc::errors::CommandError;

/// Asks the bridge for the live session: `account.getSession`.
///
/// # Errors
/// [`CommandError::UNAVAILABLE`] when no link is up.
#[tauri::command]
pub fn account_get_session(host: State<'_, Host>) -> Result<i32, CommandError> {
    host.read(|core| core.get_session())
}

/// Restores the account the game launched with: `account.restoreSession`.
///
/// # Errors
/// [`CommandError::UNAVAILABLE`] when no link is up.
#[tauri::command]
pub fn account_restore_session(host: State<'_, Host>) -> Result<i32, CommandError> {
    host.read(|core| core.restore_session())
}

/// The saved accounts.
///
/// # Errors
/// Always [`CommandError::NOT_BACKED`] until the `accounts.json` layer leaves `crates/aoko-app`.
#[tauri::command]
pub fn account_list() -> Result<Vec<serde_json::Value>, CommandError> {
    Err(refusal("the account list"))
}

/// Adds or edits a saved account.
///
/// The row is shape-checked before the refusal so a caller that sends a bare string hears
/// "an account row is an object" rather than a deserialization error.
///
/// # Errors
/// [`CommandError::INVALID`] for a row that is not an object, otherwise as [`account_list`].
#[tauri::command(rename_all = "camelCase")]
pub fn account_save(row: serde_json::Value) -> Result<Vec<serde_json::Value>, CommandError> {
    if !row.is_object() {
        return Err(CommandError::invalid("an account row is an object"));
    }
    Err(refusal("saving an account"))
}

/// Removes a saved account.
///
/// # Errors
/// [`CommandError::INVALID`] for an empty id, otherwise as [`account_list`].
#[tauri::command(rename_all = "camelCase")]
pub fn account_remove(id: String) -> Result<Vec<serde_json::Value>, CommandError> {
    if id.trim().is_empty() {
        return Err(CommandError::invalid("an account id is required"));
    }
    Err(refusal(&format!("removing the account '{id}'")))
}

/// Switches to a saved account: `account.setSession`.
///
/// # Errors
/// [`CommandError::INVALID`] for an empty id, otherwise as [`account_list`]: the tokens live in
/// the row store, not in this process yet.
#[tauri::command(rename_all = "camelCase")]
pub fn account_use(id: String) -> Result<i32, CommandError> {
    if id.trim().is_empty() {
        return Err(CommandError::invalid("an account id is required"));
    }
    Err(refusal(&format!("switching to the account '{id}'")))
}

fn refusal(what: &str) -> CommandError {
    CommandError::not_backed(
        what,
        "accounts.json is written by views::file_store in crates/aoko-app, which Phase 4 \
         deletes; this host refuses rather than writing a second copy",
    )
}
