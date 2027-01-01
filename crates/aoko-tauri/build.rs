//! Build script for the Tauri v2 host.
//!
//! `tauri_build::build()` compiles the capability list, embeds the window metadata from
//! `tauri.conf.json` and emits the platform manifest Windows links against. A build that
//! fails here is a configuration error, never a source error, which is why it runs before
//! anything else in the crate.
//!
//! The other job is staging. The host opens the bridge DLL and the overlay font in its own
//! directory at run time (`aoko_platform::bridge_library_path`), so both have to sit beside
//! the executable Cargo produces. The release folder is staged by
//! `scripts/package-windows.mjs`; this is the same set of files for `target/<profile>/`, which
//! is the directory `cargo run -p aoko-tauri` and a debugger actually start from.

use std::fs;
use std::path::{Path, PathBuf};

/// The files the host opens at run time, as `(source under McInjector/, name beside the exe)`.
///
/// `GameStateClient.ResolveBridgeDllName` maps a detected version onto one of the two bridges,
/// and the managed build shipped both beside `Aoko.exe` (`Aoko.csproj:30`, `:35`). The font is
/// `Manrope-Medium.ttf`, which the in-game overlay loads by name for its bitmap face; it ships
/// from `McInjector/assets/`, the same place the packaging script reads it.
const RUN_TIME_FILES: [(&str, &str); 3] = [
    ("bridge.dll", "bridge.dll"),
    ("bridge_261.dll", "bridge_261.dll"),
    ("assets/Manrope-Medium.ttf", "Manrope-Medium.ttf"),
];

fn main() {
    if std::env::var("CARGO_CFG_TARGET_OS").as_deref() == Ok("windows") {
        stage_run_time_files();
    }
    watch_icons();
    tauri_build::build();
}

/// Makes a swapped icon rebuild the Windows resource instead of relinking the old one.
///
/// `tauri_build::build()` compiles the first `.ico` in `bundle.icon` into the executable's
/// `RT_GROUP_ICON` - the icon Explorer draws, and the one `tauri::generate_context!()` reads back
/// out of the resource at run time to set the window icon - and embeds `icon.png` for the same job
/// on Unix. It emits no `rerun-if-changed` for either file, and `stage_run_time_files` has already
/// turned off Cargo's "watch the whole package" default by printing one of its own, so replacing
/// the artwork on its own would keep the previous icon until some other source file moved.
fn watch_icons() {
    let icons = Path::new(env!("CARGO_MANIFEST_DIR")).join("icons");
    if icons.is_dir() {
        println!("cargo:rerun-if-changed={}", icons.display());
    }
}

/// Copies the bridge DLLs and the overlay font beside the built executable.
///
/// A missing source is not an error. The bridges are MinGW builds made on Windows
/// (`McInjector/build.bat`, `build_261.bat`), so a Linux checkout, a `cargo check` and a clone
/// taken before the bridges are built all have to keep compiling; the loader reports the path
/// it looked in when the file is actually needed. A copy that *fails* is a `cargo:warning`
/// rather than a build error for the same reason: the packaged folder is staged by the
/// packaging script, and this is the developer-convenience copy.
///
/// The dependencies are absolute and only emitted for paths that exist. A `rerun-if-changed`
/// on a file that is not there makes Cargo re-run the script on every build, which would
/// recompile this crate every time on the machines where the DLLs are absent - and it is
/// absent sources, not present ones, that need the tolerant path.
fn stage_run_time_files() {
    println!("cargo:rerun-if-changed=build.rs");

    let Some(profile_dir) = profile_output_dir() else {
        println!(
            "cargo:warning=OUT_DIR has no profile directory; nothing was staged beside the exe"
        );
        return;
    };
    let source_dir = workspace_root().join("McInjector");

    if source_dir.is_dir() {
        // The directory rather than the three files, so a bridge built after the last check is
        // picked up without touching a source file.
        println!("cargo:rerun-if-changed={}", source_dir.display());
    }

    for (source, name) in RUN_TIME_FILES {
        let source = source_dir.join(source);
        if !source.is_file() {
            continue;
        }

        let destination = profile_dir.join(name);
        if let Err(error) = fs::copy(&source, &destination) {
            println!(
                "cargo:warning=cannot stage {name} beside the executable ({}): {error}",
                destination.display()
            );
        }
    }
}

/// The repository root, two levels above this crate.
fn workspace_root() -> PathBuf {
    Path::new(env!("CARGO_MANIFEST_DIR"))
        .ancestors()
        .nth(2)
        .map_or_else(|| PathBuf::from(".."), Path::to_path_buf)
}

/// `target/<profile>/`: the directory the executable is linked into.
///
/// Found by the `build` component rather than by counting ancestors. Cargo's own layout is
/// `target/<profile>/build/<package>-<hash>/out`, three ancestors up, but a target directory
/// with a different intermediate layout (`.../build/<package>/<hash>/out`, which this workspace
/// is built with) puts it four up — and a copy that silently lands in `target/<profile>/build`
/// is a bridge that is never found. `build` is the one component both layouts share.
///
/// Taken from the environment rather than assembled from `CARGO_MANIFEST_DIR` because the
/// workspace may be built into a `CARGO_TARGET_DIR` on another volume, which is what the Windows
/// smoke machine does.
fn profile_output_dir() -> Option<PathBuf> {
    let out_dir = std::env::var_os("OUT_DIR")?;
    Path::new(&out_dir)
        .ancestors()
        .find(|dir| dir.file_name().is_some_and(|name| name == "build"))
        .and_then(Path::parent)
        .map(Path::to_path_buf)
}
