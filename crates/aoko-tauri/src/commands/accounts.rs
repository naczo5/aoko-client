//! The Accounts tab: the live-session commands are wired, the row store is not.
//!
//! The two `account.*` commands need nothing but the link, so they are real. Listing, adding,
//! removing and switching accounts needs `accounts.json`, whose only writer was
//! `views::file_store` inside `crates/aoko-app` — a crate the Tauri migration deleted. Nothing
//! writes that file in this build, so those four refuse by name and the UI renders the reason.

use tauri::{AppHandle, Manager};

use crate::host::ops::finish_command;
use crate::host::Host;
use crate::ipc::errors::CommandError;

/// Runs one blocking call on the async runtime's blocking pool.
///
/// The two session commands wait on the bridge for its correlated `commandResult`, and that wait
/// must not happen on the main thread or with `Host`'s mutex in hand: the tick thread and every
/// synchronous command share that mutex, and a bridge that never answers would freeze them. The
/// `AppHandle` travels into the closure because the `State<'_, Host>` borrows from the command's
/// arguments and cannot outlive the call.
///
/// # Errors
/// [`CommandError::UNAVAILABLE`] when the pool itself failed the task, else whatever the call
/// refused with.
async fn offload<T, F>(app: AppHandle, call: F) -> Result<T, CommandError>
where
    F: FnOnce(&Host) -> Result<T, CommandError> + Send + 'static,
    T: Send + 'static,
{
    tauri::async_runtime::spawn_blocking(move || {
        let host = app.state::<Host>();
        call(&host)
    })
    .await
    .map_err(|error| {
        CommandError::unavailable(format!("the blocking task did not finish: {error}"))
    })?
}

/// Asks the bridge for the live session: `account.getSession`.
///
/// The reply is awaited, so a refusal (`in_world`, `not_ready`) reaches the caller as the sentence
/// it is instead of "the frame went out"; the answer's own success sentence — "Signed in as X." —
/// is what the panel shows.
///
/// # Errors
/// [`CommandError::UNAVAILABLE`] when no link is up, the bridge refused, or it did not answer in
/// time.
#[tauri::command]
pub async fn account_get_session(app: AppHandle) -> Result<String, CommandError> {
    let waiter = offload(app.clone(), |host| host.read(|core| core.get_session())).await?;
    // No lock is taken while waiting: see this module's `offload`.
    offload(app, move |_host| finish_command(waiter)).await
}

/// Restores the account the game launched with: `account.restoreSession`.
///
/// # Errors
/// As [`account_get_session`].
#[tauri::command]
pub async fn account_restore_session(app: AppHandle) -> Result<String, CommandError> {
    let waiter = offload(app.clone(), |host| host.read(|core| core.restore_session())).await?;
    offload(app, move |_host| finish_command(waiter)).await
}

/// The saved accounts.
///
/// # Errors
/// Always [`CommandError::NOT_BACKED`]: this build has no `accounts.json` store.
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
        "accounts.json has no store in this build: its only writer was removed in the \
         Tauri migration, so nothing here writes it",
    )
}
