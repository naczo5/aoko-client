//! Build script for the Tauri v2 host.
//!
//! `tauri_build::build()` compiles the capability list, embeds the window metadata from
//! `tauri.conf.json` and emits the platform manifest Windows links against. A build that
//! fails here is a configuration error, never a source error, which is why it runs before
//! anything else in the crate.

fn main() {
    tauri_build::build();
}
