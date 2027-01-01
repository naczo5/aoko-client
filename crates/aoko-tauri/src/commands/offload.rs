//! Blocking-pool wrappers shared by the async command modules.
//!
//! Disk I/O, OS scans and bridge waits must never run on the main thread, and a wait must not
//! hold `Host`'s mutex either: the tick thread — hotkeys, the panic key — plus every synchronous
//! command would queue behind it. The closures take the lock themselves, through `host.read` or
//! `host.update`, so it is released the moment the call they wrap returns.

use tauri::{AppHandle, Manager};

use crate::host::Host;
use crate::ipc::errors::CommandError;

/// Runs one blocking call that needs no host state on the async runtime's blocking pool.
///
/// # Errors
/// [`CommandError::UNAVAILABLE`] when the pool itself failed the task, else whatever the call
/// refused with.
pub(crate) async fn offload_detached<T, F>(call: F) -> Result<T, CommandError>
where
    F: FnOnce() -> Result<T, CommandError> + Send + 'static,
    T: Send + 'static,
{
    tauri::async_runtime::spawn_blocking(call)
        .await
        .map_err(|error| {
            CommandError::unavailable(format!("the blocking task did not finish: {error}"))
        })?
}

/// Runs one blocking call against the managed host on the async runtime's blocking pool.
///
/// The `AppHandle` travels into the closure rather than the `State<'_, Host>` it stands in for:
/// the state borrows from the command's arguments and cannot outlive the call, while the handle
/// is an owned, thread-safe clone the pool can keep.
///
/// # Errors
/// [`CommandError::UNAVAILABLE`] when the pool itself failed the task, else whatever the call
/// refused with.
pub(crate) async fn offload<T, F>(app: AppHandle, call: F) -> Result<T, CommandError>
where
    F: FnOnce(&Host) -> Result<T, CommandError> + Send + 'static,
    T: Send + 'static,
{
    offload_detached(move || {
        let host = app.state::<Host>();
        call(&host)
    })
    .await
}
