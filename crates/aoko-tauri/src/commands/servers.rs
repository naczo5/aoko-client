//! The Servers tab: `server.join` is wired, the row store is not.
//!
//! Joining needs only the parsed address and the link, so it is real. The saved server list is
//! `servers.json`, whose only writer was `views::file_store` in `crates/aoko-app` — a crate the
//! Tauri migration deleted — so the row commands refuse by name, the same reason the account
//! rows do.

use tauri::{AppHandle, Manager};

use crate::host::ops::finish_command;
use crate::host::Host;
use crate::ipc::errors::CommandError;

/// Runs one blocking call on the async runtime's blocking pool.
///
/// A command body that waits on the bridge must not run on the main thread, and the wait must not
/// hold `Host`'s mutex either: the tick thread — hotkeys, the panic key — plus every synchronous
/// command would queue behind a bridge that may never answer. The closure takes the lock itself,
/// through `host.read`, so it is released the moment the call it wraps returns.
///
/// The `AppHandle` travels into the closure rather than the `State<'_, Host>` it stands in for:
/// the state borrows from the command's arguments and cannot outlive the call, while the handle is
/// an owned, thread-safe clone the pool can keep.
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

/// Sends `server.join` for a validated address and reports what the bridge did with it.
///
/// Two phases, and the mutex is held for only the first: it registers the reply waiter and writes
/// the line, and the second — with no lock at all — waits for the bridge's `commandResult`. That
/// reply is what separates a join from a refusal: `in_world`, `no_session` and `helper_not_ready`
/// all arrive as `ok: false` results, and the tab used to paint `Join sent.` for every one of
/// them.
///
/// # Errors
/// [`CommandError::INVALID`] for an address that does not parse,
/// [`CommandError::UNAVAILABLE`] when no link is up, the bridge refused the join, or it did not
/// answer inside its timeout.
#[tauri::command(rename_all = "camelCase")]
pub async fn server_join(
    app: AppHandle,
    host_name: String,
    port: u16,
) -> Result<String, CommandError> {
    let waiter = offload(app.clone(), move |host| {
        host.read(|core| core.join_server(&host_name, port))
    })
    .await?;
    // The second phase takes no lock, which is what the unused host means: the wait runs with the
    // tick thread and every synchronous command free to use the core.
    offload(app, move |_host| finish_command(waiter)).await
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
        "servers.json has no store in this build: its only writer was removed in the \
         Tauri migration, so nothing here writes it",
    )
}
