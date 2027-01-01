//! The Loader screen: discovery, injection and the mapping reload.
//!
//! Discovery and injection block on the OS — a scan can walk every process, an injection can
//! wait up to seconds for the library load — so both commands are `async` and hand the call to
//! the async runtime's blocking pool. A sync command body runs on the main thread, where that
//! wait would freeze the window and the event loop with it.
//!
//! Off the main thread is not enough on its own. A call that then took `Host`'s mutex would hold
//! it for the whole wait, and the tick thread — hotkeys, the panic key — plus every synchronous
//! command (`set_module_enabled`, `panic`, `update_profile`) would queue behind it. So the split
//! here is by lock rather than by command: `offload_detached` hands the pool a call that holds no
//! lock by construction, and `offload` takes the mutex for the short calls that need a `Core`.

use tauri::{AppHandle, State};

use crate::commands::offload::{offload, offload_detached};
use crate::host::targets::{self, InjectionDto, TargetDto};
use crate::host::Host;
use crate::ipc::errors::CommandError;

/// The processes the picker can offer, best first.
///
/// The scan walks every process and its PEB and reads nothing on the core, so it runs with the
/// host's mutex untouched: refreshing the picker must not stop the panic key from working.
///
/// # Errors
/// [`CommandError::UNAVAILABLE`] when this session cannot enumerate processes; a session
/// without `CAP_SYS_PTRACE` or a protected target reports it rather than an empty list.
#[tauri::command]
pub async fn list_targets() -> Result<Vec<TargetDto>, CommandError> {
    offload_detached(targets::list_targets).await
}

/// Injects the bridge into `pid` and dials the link.
///
/// The version comes from the target the UI picked, because
/// `resolve_bridge_library` chooses `bridge.dll` against `bridge_261.dll` from it — the
/// same choice the managed host made from `InjectionTarget.DetectedVersion`.
///
/// Two phases, and the mutex is held for neither of the waits in the first: `offload` runs the
/// executable lookup, the port probe (`netstat`), `inject_bridge` (`LoadLibrary`, then up to five
/// seconds of `WaitForSingleObject`) with the lock untouched; `offload_locked` then takes it for
/// `dial_injected_bridge` alone, which seeds the version, the target pid the foreground gate
/// pins to and the reader thread. A refused
/// press never takes it at all, so an attempt the port rules out leaves the session's version
/// where the last successful injection put it.
///
/// # Errors
/// [`CommandError::UNAVAILABLE`] when injection cannot work here or the library is missing.
#[tauri::command(rename_all = "camelCase")]
pub async fn inject_target(
    app: AppHandle,
    pid: u32,
    version: Option<String>,
) -> Result<InjectionDto, CommandError> {
    let seeded = version.clone();
    let injected =
        offload_detached(move || targets::inject_target(pid, version.as_deref())).await?;
    // The process the injection actually landed in, which is the one the foreground gate has to
    // see: the target's own pid, or the one the platform reported back. Read before `injected`
    // moves into the closure.
    let injected_pid = injected.pid;
    offload(app, move |host| {
        host.update(move |core| {
            core.dial_injected_bridge(injected_pid, seeded.as_deref());
            Ok(injected)
        })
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
