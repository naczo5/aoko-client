//! Window chrome: the drag strip and the three buttons.
//!
//! Tauri owns the window, so these are the only commands that touch it. Each is one call into
//! the window handle; the decisions about *when* a control is shown belong to the UI.

use tauri::{State, Window};

use crate::host::Host;
use crate::ipc::errors::CommandError;

/// Minimises, maximises (or restores), closes, or starts a drag on the window.
///
/// A close saves first. The profile edits of a session are queued for the auto-save writer, so
/// closing without a flush loses whatever the writer had not got to — the last slider move, the
/// module a keybind just toggled, the HUD layout dragged in the game. The window's own
/// `CloseRequested` and the run loop's `Exit` flush too, because a close can arrive from the OS
/// or from the panic path without passing through here.
///
/// # Errors
/// [`CommandError::INVALID`] for an action the host does not implement, or
/// [`CommandError::UNAVAILABLE`] when the platform refuses the window operation.
#[tauri::command(rename_all = "camelCase")]
pub fn window_control(
    host: State<'_, Host>,
    window: Window,
    action: String,
) -> Result<(), CommandError> {
    match action.as_str() {
        "minimize" => window.minimize().map_err(window_error),
        "maximize" => toggle_maximized(&window),
        "close" => {
            host.flush_live_profile();
            window.close().map_err(window_error)
        }
        "drag" => window.start_dragging().map_err(window_error),
        other => Err(CommandError::invalid(format!(
            "'{other}' is not a window action; use minimize, maximize, close or drag"
        ))),
    }
}

fn toggle_maximized(window: &Window) -> Result<(), CommandError> {
    if window.is_maximized().map_err(window_error)? {
        window.unmaximize().map_err(window_error)
    } else {
        window.maximize().map_err(window_error)
    }
}

fn window_error(error: tauri::Error) -> CommandError {
    CommandError::unavailable(format!("the window refused that operation: {error}"))
}
