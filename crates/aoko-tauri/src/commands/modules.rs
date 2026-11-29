//! The module switches, and the panic card's kill switch.

use std::time::Duration;

use tauri::{Manager, State, Window};

use crate::host::Host;
use crate::ipc::errors::CommandError;
use crate::ipc::ModuleStateDto;

/// Flips one module and returns its new state.
///
/// # Errors
/// [`CommandError::INVALID`] for an id the catalog does not carry.
#[tauri::command(rename_all = "camelCase")]
pub fn set_module_enabled(
    host: State<'_, Host>,
    id: String,
    enabled: bool,
) -> Result<ModuleStateDto, CommandError> {
    host.update(move |core| core.set_module_enabled(&id, enabled))
}

/// Every catalog module's live state, in catalog order.
#[tauri::command]
pub fn module_list(host: State<'_, Host>) -> Vec<ModuleStateDto> {
    host.read(|core| core.modules())
}

/// The panic card's kill switch: every switch off, then the window closed.
///
/// The window's half of the panic key, and the reason it exists: a key that is unbound, taken by
/// another module, or eaten by the game leaves the kill switch unreachable, so the card needs a path
/// that does not go through the hook at all.
///
/// It is not `window_control("close")` after a loop of `set_module_enabled`, which is what the UI
/// used to compose: that cleared only the catalog switches, so `RandomizationMode`,
/// `ShowModuleList`, `ShowLogo` and `DiscordRpcEnabled` survived the panic, and the close landed
/// before anything had a chance to be sent.
///
/// The two halves are [`crate::host::core::Core::panic`] — the runtime state reset, the same one
/// the panic key performs — and the close. They are separated by the drain that function returns:
/// `TriggerPanicAsync`'s 250 ms between the reset and its `DisconnectAsync`
/// (`Clicker.cs:586-587`), which is the window the ingest thread needs to put the final config frame
/// on the wire. Closing first would leave the bridge running the modules the user just panicked
/// out of, for as long as the game outlives the app.
///
/// The wait runs on its own thread so the command answers at once: the reset has already happened
/// by the time it returns, and holding the IPC call for a quarter of a second would freeze the very
/// button that asked for it. Nothing here can refuse, which is deliberate: a kill switch one
/// refusal can block is not one.
#[tauri::command]
pub fn panic(host: State<'_, Host>, window: Window) {
    let drain = host.read(|core| core.panic().map(Duration::from_millis));
    std::thread::spawn(move || {
        if let Some(drain) = drain {
            std::thread::sleep(drain);
        }
        // The managed `Application.Shutdown()`, minus a window that refuses: the window is the app,
        // so a refused close ends the event loop instead of leaving the panic half-applied.
        if let Err(error) = window.close() {
            tracing::warn!(%error, "the panic close was refused; exiting instead");
            window.app_handle().exit(0);
        }
    });
}
