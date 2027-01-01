//! Module keys, action binds and the capture.

use tauri::State;

use crate::host::Host;
use crate::ipc::bootstrap::KeybindsDto;
use crate::ipc::errors::CommandError;
use crate::ipc::ModuleStateDto;

/// Binds a module key, or clears it with `vk: 0`.
///
/// # Errors
/// [`CommandError::INVALID`] for an unknown module, a code outside `0..=0xFF`, or a code
/// another bind already holds.
#[tauri::command(rename_all = "camelCase")]
pub fn set_module_keybind(
    host: State<'_, Host>,
    id: String,
    vk: i32,
) -> Result<ModuleStateDto, CommandError> {
    host.update(move |core| core.set_module_keybind(&id, vk))
}

/// Binds an action key: `autoRod` or `throwpot`.
///
/// # Errors
/// As [`set_module_keybind`].
#[tauri::command(rename_all = "camelCase")]
pub fn set_action_keybind(
    host: State<'_, Host>,
    action: String,
    vk: i32,
) -> Result<KeybindsDto, CommandError> {
    host.update(move |core| core.set_action_keybind(&action, vk))
}

/// Arms the capture for the next key or mouse button.
///
/// The answer arrives in `aoko://state` as `capture`, after the hook or WebView
/// records the press.
///
/// # Errors
/// [`CommandError::INVALID`] when the target is not a catalog module or a known action.
#[tauri::command(rename_all = "camelCase")]
pub fn start_keybind_capture(
    host: State<'_, Host>,
    target: String,
) -> Result<Option<String>, CommandError> {
    host.update(move |core| core.start_capture(&target))
}

/// Forwards a focused WebView shortcut or a keyboard capture to the hook's runtime.
#[tauri::command]
pub fn window_key(
    host: State<'_, Host>,
    window: tauri::WebviewWindow,
    vk: i32,
    target: Option<String>,
) {
    if window.is_focused().unwrap_or(false) {
        host.read(|core| core.runtime_mut().window_key(vk, target.as_deref()));
    }
}

/// Drops a pending capture, leaving the next press dispatching as usual.
#[tauri::command]
pub fn cancel_keybind_capture(host: State<'_, Host>) {
    host.read(|core| core.cancel_capture());
}

/// The keybinds the hook dispatches.
#[tauri::command]
pub fn keybind_list(host: State<'_, Host>) -> KeybindsDto {
    host.read(|core| core.keybinds())
}
