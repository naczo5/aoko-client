//! The Accounts tab: the live-session commands and the saved-account store.
//!
//! The two `account.*` session commands need nothing but the link, so they are real. The row
//! commands (`account_list`, `account_save`, `account_remove`, `account_use`,
//! `account_add_offline`) read and write `accounts.json` through `aoko_core::accounts::AccountStore`,
//! which persists under `<app data>/Aoko`. Switching sends `account.setSession` with the stored
//! tokens and awaits the bridge's correlated `commandResult`.
//!
//! The import commands (`account_import_paste`, `account_import_path`) use
//! `aoko_core::accounts::import` for format detection and bulk orchestration. Paste mode accepts
//! multi-line text (one account per line) and multi-account files; path mode accepts a single
//! file or a folder (scanned for .txt/.json/.cookies/.cookie). Format is auto-detected per
//! record: cookie exports, Localts tokens, MSA refresh tokens, MCA JWTs, mcToken JSON.

use tauri::AppHandle;

use crate::commands::offload::{offload, offload_detached};
use crate::host::ops::finish_command;
use crate::ipc::errors::CommandError;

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
    // No lock is taken while waiting: see the shared `offload` helper.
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
/// [`CommandError::NOT_BACKED`] when there is no app-data directory.
#[tauri::command]
pub async fn account_list(app: AppHandle) -> Result<Vec<serde_json::Value>, CommandError> {
    offload(app, |host| host.read(|core| core.account_list())).await
}

/// Adds or edits a saved account.
///
/// # Errors
/// [`CommandError::INVALID`] for a row missing required fields, or
/// [`CommandError::NOT_BACKED`] when there is no store.
#[tauri::command(rename_all = "camelCase")]
pub async fn account_save(
    app: AppHandle,
    row: serde_json::Value,
) -> Result<Vec<serde_json::Value>, CommandError> {
    offload(app, move |host| host.update(|core| core.account_save(&row))).await
}

/// Removes a saved account.
///
/// # Errors
/// [`CommandError::INVALID`] for an empty or unknown id, or
/// [`CommandError::NOT_BACKED`] when there is no store.
#[tauri::command(rename_all = "camelCase")]
pub async fn account_remove(
    app: AppHandle,
    id: String,
) -> Result<Vec<serde_json::Value>, CommandError> {
    offload(app, move |host| {
        host.update(|core| core.account_remove(&id))
    })
    .await
}

/// Switches to a saved account: `account.setSession`.
///
/// The stored tokens are sent to the bridge, which performs the swap. The
/// bridge's correlated `commandResult` is awaited, so a refusal (`in_world`,
/// `no_session`) reaches the caller as the sentence it is. The row is stamped as
/// used only after that reply says the switch happened, so a refused switch leaves
/// the list order alone.
///
/// # Errors
/// [`CommandError::INVALID`] for an empty or unknown id,
/// [`CommandError::NOT_BACKED`] when there is no store, or
/// [`CommandError::UNAVAILABLE`] when no link is up or the bridge refused.
#[tauri::command(rename_all = "camelCase")]
pub async fn account_use(app: AppHandle, id: String) -> Result<String, CommandError> {
    let used_id = id.clone();
    let waiter = offload(app.clone(), move |host| {
        host.update(|core| core.account_use(&id))
    })
    .await?;
    let message = offload(app.clone(), move |_host| finish_command(waiter)).await?;
    stamp_used(app, used_id).await;
    Ok(message)
}

/// Records the switch in the store once the bridge has confirmed it.
///
/// A failed rewrite is logged rather than reported: the game session already changed, so
/// answering with an error would tell the caller the switch failed when it did not. The
/// row keeps its previous stamp, which is what the log entry says.
async fn stamp_used(app: AppHandle, id: String) {
    let stamped = offload(app, move |host| {
        host.update(|core| core.mark_account_used(&id))
    })
    .await;
    if let Err(error) = stamped {
        tracing::warn!(%error, "the switched account could not be marked used");
    }
}

/// Creates an offline ("cracked") account from a username.
///
/// # Errors
/// [`CommandError::INVALID`] for an invalid username, or
/// [`CommandError::NOT_BACKED`] when there is no store.
#[tauri::command(rename_all = "camelCase")]
pub async fn account_add_offline(
    app: AppHandle,
    name: String,
) -> Result<Vec<serde_json::Value>, CommandError> {
    offload(app, move |host| {
        host.update(|core| core.account_add_offline(&name))
    })
    .await
}

/// Imports accounts from pasted text. Format is auto-detected: cookie
/// exports, Localts tokens, MSA refresh tokens, MCA JWTs, mcToken JSON.
/// Multi-line paste imports each line separately; multi-account files are
/// split automatically.
///
/// Three phases, and only the last takes the host mutex:
/// 1. Prepare jobs — pure text processing, no lock.
/// 2. Authenticate — blocking HTTP, no lock (a bulk import must not freeze
///    the tick thread or the panic key).
/// 3. Store — takes the lock for the accounts.json upserts only.
///
/// Returns an ImportResult JSON: imported rows, failures, duplicates, summary.
///
/// # Errors
/// [`CommandError::INVALID`] for empty text or no usable accounts, or
/// [`CommandError::NOT_BACKED`] when there is no store.
#[tauri::command(rename_all = "camelCase")]
pub async fn account_import_paste(
    app: AppHandle,
    text: String,
) -> Result<serde_json::Value, CommandError> {
    if text.trim().is_empty() {
        return Err(CommandError::invalid(
            "paste some cookie or token text first",
        ));
    }
    // Phase 1+2: prepare and authenticate, both without the host lock.
    let outcomes = offload_detached(move || {
        let jobs = aoko_core::accounts::import::prepare_jobs_from_text(&text);
        if jobs.is_empty() {
            return Err(CommandError::invalid(
                "no usable accounts found in the pasted text",
            ));
        }
        let auth = aoko_core::accounts::auth::AuthClient::new();
        Ok(aoko_core::accounts::import::authenticate_jobs(&jobs, &auth))
    })
    .await?;
    // Phase 3: store under the lock.
    offload(app, move |host| {
        host.update(|core| core.store_import_outcomes(&outcomes, Vec::new()))
    })
    .await
}

/// Imports accounts from a file or folder path. Folders are scanned for
/// .txt/.json/.cookies/.cookie files (bulk import). Format is auto-detected
/// per file.
///
/// Same three-phase structure as [`account_import_paste`].
///
/// Returns an ImportResult JSON: imported rows, failures, duplicates, summary.
///
/// # Errors
/// [`CommandError::INVALID`] for an empty path or no usable files, or
/// [`CommandError::NOT_BACKED`] when there is no store.
#[tauri::command(rename_all = "camelCase")]
pub async fn account_import_path(
    app: AppHandle,
    path: String,
) -> Result<serde_json::Value, CommandError> {
    let path = path.trim().to_owned();
    if path.is_empty() {
        return Err(CommandError::invalid("a file or folder path is required"));
    }
    // Phase 1+2: prepare and authenticate, both without the host lock.
    let (outcomes, read_errors) = offload_detached(move || {
        let (jobs, read_errors) =
            aoko_core::accounts::import::prepare_jobs_from_path(std::path::Path::new(&path));
        if jobs.is_empty() && read_errors.is_empty() {
            return Err(CommandError::invalid(format!(
                "no import files found at '{path}'"
            )));
        }
        let auth = aoko_core::accounts::auth::AuthClient::new();
        let outcomes = aoko_core::accounts::import::authenticate_jobs(&jobs, &auth);
        Ok((outcomes, read_errors))
    })
    .await?;
    // Phase 3: store under the lock.
    offload(app, move |host| {
        host.update(|core| core.store_import_outcomes(&outcomes, read_errors))
    })
    .await
}
