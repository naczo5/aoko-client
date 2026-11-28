//! The desktop binary.
//!
//! Nothing but the entry point: `aoko_tauri::run` owns the window, because a binary that also
//! built a runtime would be a second place to wire one.

#![cfg_attr(not(debug_assertions), windows_subsystem = "windows")]

fn main() -> Result<(), tauri::Error> {
    aoko_tauri::run()
}
