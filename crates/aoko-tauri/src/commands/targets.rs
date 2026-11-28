//! The Loader screen: discovery, injection and the mapping reload.
//!
//! Discovery and injection block on the OS — a scan can walk every process, an injection can
//! wait up to seconds for the library load — so both commands are `async` and hand the call to
//! the async runtime's blocking pool. A sync command body runs on the main thread, where that
//! wait would freeze the window and the event loop with it.

use tauri::{AppHandle, Manager, State};

use crate::host::targets::{InjectionDto, TargetDto};
use crate::host::Host;
use crate::ipc::errors::CommandError;

/// Runs one blocking host call on the async runtime's blocking pool.
///
/// The `AppHandle` travels into the closure rather than the `State<'_, Host>` it stands in
/// for: the state borrows from the command's argument list and cannot outlive the call, while
/// the handle is an owned, thread-safe clone the pool can keep.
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

/// The processes the picker can offer, best first.
///
/// # Errors
/// [`CommandError::UNAVAILABLE`] when this session cannot enumerate processes; a session
/// without `CAP_SYS_PTRACE` or a protected target reports it rather than an empty list.
#[tauri::command]
pub async fn list_targets(app: AppHandle) -> Result<Vec<TargetDto>, CommandError> {
    offload(app, |host| host.read(|core| core.list_targets())).await
}

/// Injects the bridge into `pid` and dials the link.
///
/// The version comes from the target the UI picked, because
/// `resolve_bridge_library` chooses `bridge.dll` against `bridge_261.dll` from it — the
/// same choice the managed host made from `InjectionTarget.DetectedVersion`.
///
/// # Errors
/// [`CommandError::UNAVAILABLE`] when injection cannot work here or the library is missing.
#[tauri::command(rename_all = "camelCase")]
pub async fn inject_target(
    app: AppHandle,
    pid: u32,
    version: Option<String>,
) -> Result<InjectionDto, CommandError> {
    offload(app, move |host| {
        host.update(move |core| core.inject_target(pid, version.as_deref()))
    })
    .await
}

/// Bumps the mapping-reload nonce the bridge watches.
///
/// # Errors
/// [`CommandError::UNAVAILABLE`] when the attached bridge does not advertise the nonce.
#[tauri::command]
pub fn reload_mappings(host: State<'_, Host>) -> Result<i32, CommandError> {
    host.update(|core| core.reload_mappings())
}
