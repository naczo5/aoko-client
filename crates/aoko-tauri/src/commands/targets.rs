//! The Loader screen: discovery, injection and the mapping reload.

use tauri::State;

use crate::host::targets::{InjectionDto, TargetDto};
use crate::host::Host;
use crate::ipc::errors::CommandError;

/// The processes the picker can offer, best first.
///
/// # Errors
/// [`CommandError::UNAVAILABLE`] when this session cannot enumerate processes.
#[tauri::command]
pub fn list_targets(host: State<'_, Host>) -> Result<Vec<TargetDto>, CommandError> {
    host.read(|core| core.list_targets())
}

/// Injects the bridge into `pid` and dials the link.
///
/// # Errors
/// [`CommandError::UNAVAILABLE`] when injection cannot work here or the library is missing.
#[tauri::command(rename_all = "camelCase")]
pub fn inject_target(
    host: State<'_, Host>,
    pid: u32,
    version: Option<String>,
) -> Result<InjectionDto, CommandError> {
    host.update(move |core| core.inject_target(pid, version.as_deref()))
}

/// Bumps the mapping-reload nonce the bridge watches.
///
/// # Errors
/// [`CommandError::UNAVAILABLE`] when the attached bridge does not advertise the nonce.
#[tauri::command]
pub fn reload_mappings(host: State<'_, Host>) -> Result<i32, CommandError> {
    host.update(|core| core.reload_mappings())
}
