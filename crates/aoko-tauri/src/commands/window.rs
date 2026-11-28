//! Window chrome: the drag strip and the three buttons.
//!
//! Tauri owns the window, so these are the only commands that touch it. Each is one call into
//! the window handle; the decisions about *when* a control is shown belong to the UI.

use tauri::Window;

use crate::ipc::errors::CommandError;

/// Minimises, maximises (or restores), closes, or starts a drag on the window.
///
/// # Errors
/// [`CommandError::INVALID`] for an action the host does not implement, or
/// [`CommandError::UNAVAILABLE`] when the platform refuses the window operation.
#[tauri::command(rename_all = "camelCase")]
pub fn window_control(window: Window, action: String) -> Result<(), CommandError> {
    match action.as_str() {
        "minimize" => window.minimize().map_err(window_error),
        "maximize" => toggle_maximized(&window),
        "close" => window.close().map_err(window_error),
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
