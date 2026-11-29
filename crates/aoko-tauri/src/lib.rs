//! The Tauri v2 host: a thin shell around `aoko-core`'s headless runtime.
//!
//! What lives here and nowhere else: the window, the IPC commands, and the throttled
//! `aoko://state` emitter. Every gameplay decision — click loops, aim assist, triggerbot, chest
//! stealer, refill, Pixel Party, keybinds, action binds, the bridge link, config persistence —
//! is in `aoko-core`, `aoko-platform` or `aoko-protocol`, so the whole automation surface is
//! testable without launching a window (`crates/aoko-core/tests/runtime_e2e.rs`).
//!
//! The rules this crate answers to are `docs/rust/TAURI_ORCHESTRATOR_PLAYBOOK.md` sections 1
//! and 3, Phase 2.

pub mod commands;
pub mod host;
pub mod ipc;

use std::sync::atomic::{AtomicBool, Ordering};
use std::sync::Arc;

use aoko_core::app::AppController;
use aoko_core::runtime::Runtime;
use aoko_protocol::profile::{load_profile, AUTO_SAVE_CONFIG_NAME};
use tauri::{Emitter, Manager};

use crate::host::core::{CloseSink, Core, ShellHooks, StateGate};
use crate::host::profiles::Configs;
use crate::host::{Host, StateSink};
use crate::ipc::StateEventDto;

/// The window label the capability file grants the IPC surface to.
pub const MAIN_WINDOW: &str = "main";

/// Builds the window and runs until it closes.
///
/// # Errors
/// Whatever Tauri reports while building or running the application.
pub fn run() -> Result<(), tauri::Error> {
    install_logging();

    tauri::Builder::default()
        .setup(|app| {
            let host = build_host(app.handle().clone());
            app.manage(host);
            Ok(())
        })
        .invoke_handler(tauri::generate_handler![
            commands::bootstrap::bootstrap,
            commands::bootstrap::palette_list,
            commands::palettes::palette_apply,
            commands::palettes::palette_save,
            commands::palettes::palette_delete,
            commands::modules::set_module_enabled,
            commands::modules::module_list,
            commands::modules::panic,
            commands::profile::update_profile,
            commands::profile::get_profile,
            commands::keybinds::set_module_keybind,
            commands::keybinds::set_action_keybind,
            commands::keybinds::start_keybind_capture,
            commands::keybinds::cancel_keybind_capture,
            commands::keybinds::keybind_list,
            commands::configs::profile_list,
            commands::configs::profile_load,
            commands::configs::profile_save,
            commands::configs::profile_delete,
            commands::configs::open_configs_folder,
            commands::targets::list_targets,
            commands::targets::inject_target,
            commands::targets::reload_mappings,
            commands::accounts::account_get_session,
            commands::accounts::account_restore_session,
            commands::accounts::account_list,
            commands::accounts::account_save,
            commands::accounts::account_remove,
            commands::accounts::account_use,
            commands::servers::server_join,
            commands::servers::server_list,
            commands::servers::server_save,
            commands::servers::server_remove,
            commands::stats::stats_reset,
            commands::stats::state_snapshot,
            commands::window::window_control,
        ])
        .run(tauri::generate_context!())
}

/// Builds the runtime the window drives, with the auto-save slot loaded and the link dialling.
///
/// The order is the one the GPUI shell's `Shell::from_system` established, kept through the
/// migration: adopt the saved profile, probe the machine once, dial the bridge, switch
/// supervision on, then start the playtime session.
fn build_host(handle: tauri::AppHandle) -> Host {
    let capabilities = aoko_platform::probe_capabilities();
    let controller = Arc::new(AppController::new(capabilities));
    let configs = Configs::from_system();
    adopt_auto_save(&controller, &configs);

    let mut runtime = Runtime::new(Arc::clone(&controller));
    runtime.connect_bridge();
    runtime.start_supervision();
    runtime.start_session();

    // The emitter measures each event's deliverability and shares it with the capture drain,
    // so a bind captured while the window is minimised or hidden parks in the core and rides
    // the first event the window can actually receive instead of dying with a dropped one.
    let shown: StateGate = Arc::new(AtomicBool::new(true));
    let sink: StateSink = {
        let handle = handle.clone();
        let shown = Arc::clone(&shown);
        Arc::new(move |event| emit_state(&handle, event, &shown))
    };

    // The panic key's close path. Closing the main window is the same whole-app shutdown the
    // managed host's `Application.Shutdown()` performed; a window that is already gone (or
    // refuses the close) falls back to ending the event loop directly.
    let close: CloseSink = {
        let handle = handle.clone();
        Arc::new(move || match handle.get_webview_window(MAIN_WINDOW) {
            Some(window) => {
                if let Err(error) = window.close() {
                    tracing::warn!(%error, "the panic close was refused; exiting instead");
                    handle.exit(0);
                }
            }
            None => handle.exit(0),
        })
    };

    Host::start(
        Core::new(runtime, configs, Some(ShellHooks { close, shown })),
        sink,
    )
}

/// Loads `config.json` into the controller, which is the managed startup profile.
///
/// A missing or unreadable slot is not an error at startup: the first launch has none, and the
/// default profile is the same one the managed host started with.
fn adopt_auto_save(controller: &AppController, configs: &Configs) {
    let Ok(document) = configs.read(AUTO_SAVE_CONFIG_NAME) else {
        return;
    };
    match load_profile(&document).profile {
        Some(profile) => {
            controller.replace_profile(profile);
        }
        None => tracing::warn!("the auto-save slot is not a profile document"),
    }
}

/// Emits one state event, unless the window cannot show it.
///
/// Suppression is the playbook's rule 3: a minimised or hidden window gets no snapshot, and the
/// runtime keeps ticking underneath because keybinds must work while the app is out of the way.
/// The reading is published on `shown` — written here, outside the host lock, because the
/// capture drain reads it from under the lock and a live window query there could deadlock
/// against a sync command waiting on the same mutex.
fn emit_state(handle: &tauri::AppHandle, event: StateEventDto, shown: &AtomicBool) {
    let can_show = match handle.get_webview_window(MAIN_WINDOW) {
        Some(window) => {
            let minimized = window.is_minimized().unwrap_or(false);
            let visible = window.is_visible().unwrap_or(true);
            !minimized && visible
        }
        // No window to ask: deliver, the same answer the emitter gave before this gate.
        None => true,
    };
    shown.store(can_show, Ordering::Release);
    if !can_show {
        return;
    }
    if let Err(error) = handle.emit(ipc::STATE_EVENT, event) {
        tracing::debug!(%error, "the state event was not delivered");
    }
}

/// Installs the `tracing` subscriber once, honouring `RUST_LOG`.
///
/// Fallback only: the binary (`main.rs`) installs its subscriber first — it also writes a log
/// file, which a `windows_subsystem = "windows"` build needs — so this `try_init` answers
/// "already installed" in the app and only takes effect for a caller that runs the window
/// without the binary.
fn install_logging() {
    let filter = tracing_subscriber::EnvFilter::try_from_default_env()
        .unwrap_or_else(|_| tracing_subscriber::EnvFilter::new("info"));
    let _ = tracing_subscriber::fmt()
        .with_env_filter(filter)
        .with_target(false)
        .try_init();
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn the_main_window_label_is_the_one_the_capability_file_grants() {
        // A mismatch silently denies every command at runtime, so the label is pinned here and
        // repeated by `capabilities/default.json`.
        assert_eq!(MAIN_WINDOW, "main");
    }
}
