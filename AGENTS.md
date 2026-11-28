# AGENTS.md

## Purpose

Operating guide for coding agents working in `aoko-client` (`legoclickerC`). Build/test/lint commands, conventions, safety rules, and gotchas.

## Reference Priority

1. `.agents/skills/` — canonical procedural skills and architecture references:
   - `packet-and-call-hygiene`: Exclusive resources (hotbar, use, attack, inventory) for AutoRod, AutoTool, KillAura, and other mutating modules — not combat-only.
   - `java-to-jni-port`: Translate in-JVM Java (event buses, Mixins, mapping wrappers) into JNI/C#; unwrap to vanilla APIs.
   - `add-client-module`: `ModuleCatalog` first, then UI / Profile / TCP / string-list capabilities / bridges.
   - `diagnose-bridge-crash`: Root-cause runbook for JVM `hs_err` crash dumps and bridge debug logs.
   - `release-verification`: PR compile gate vs `New-GitHubRelease.ps1` on `main` (stable) or `dev` with `-Beta`.
   - `gui-media-showcase`: Regenerate external GUI screenshots, smooth MP4 video tours, and animated GIFs using `scripts\New-GuiScreenshots.ps1`.
   - `write-docs`: README, website/docs site, AGENTS.md, and skills stay aligned with current modules; silent on removals.
   - `design-aesthetic`: Visual design, typography, color palettes, and UI/UX aesthetic rules across website, docs, WPF GUI, and overlays (Mahoyo / Tsukihime blue glass style).
   - `karpathy-guidelines`: Behavioral guidelines for simpler, surgical code changes.
   - `unslop`: Cut AI tells and promotional puffery from any writing, docs, and communication.
2. `README.md` — user-facing feature list and quick start.

## Repository Overview

- `crates/aoko-protocol/`: pure data — wire codecs, `ModuleCatalog`, `Profile`, palettes, HUD
  layout, the GTB solver, stats aggregation. No OS, socket or UI dependency.
- `crates/aoko-platform/`: OS traits and the Windows/Linux implementations (`InputBackend`,
  `WindowInspector`, `ProcessInspector`, bridge injection, TCP transport, MC ping, Discord IPC, the
  low-level hook thread).
- `crates/aoko-core/`: every module controller, loop body, keybind/action dispatch, the link and
  the headless `AokoRuntime` — the whole automation surface, testable without a window.
- `crates/aoko-tauri/`: the Tauri v2 host. Commands in `src/commands/`, payload shaping in
  `src/host/`, the typed DTOs in `src/ipc/`. Thin by rule: a handler past 40 lines belongs in
  `aoko-core`.
- `ui/`: the window, React + TypeScript strict + Vite, plain CSS custom properties fed from the
  protocol palette table. A dumb control panel: no gameplay logic, no timers, no keybind dispatch.
- `McInjector/`: native bridge DLLs (`bridge.dll` for 1.8.9, `bridge_261.dll` for 26.x / 1.21.x).
  - `McInjector/src/main/cpp/`: JNI/Win32/OpenGL/Vulkan/ImGui/MinHook bridge sources.
    - `overlay_ui.h`: header-only shared HUD layer (theme tokens, watermark, module list, cards,
      HUD-editor outline). Both bridges include it; keep new overlay drawing here so the two
      versions stay visually in sync.
  - `McInjector/src/main/java/`: `com/aoko/helper/SessionSwitcher.java` is the embedded helper that
    swaps the game session and starts server joins. The rest of the directory is obsolete agent
    code. Bridges perform all JNI, rendering, and TCP duties themselves.
- `scripts/package-windows.mjs`: stages the runnable Windows folder (and its zip) — `Aoko.exe`, both
  bridges, the overlay face and a README. CI and a human run the same script.

The managed C# host is gone from this branch. Its behaviour is the ground truth for parity questions
and still lives in git: `git show dev:Aoko/Core/Clicker.cs`, `dev:Aoko/Core/InputHooks.cs`,
`dev:Aoko/MainWindow.xaml`. Never infer module behaviour from a Rust docstring when the C# is one
command away.


## Required Toolchain

- Rust 1.100.0, pinned by `rust-toolchain.toml` (rustfmt + clippy). Do not select a version by hand.
- Node 22 + npm for `ui/`.
- To build the native bridges: Windows 10/11 x64, MinGW-w64 at `C:\mingw64\mingw64\bin\g++.exe`
  (override with `AOKO_GXX`), JDK 17 headers at `C:\Program Files\Java\jdk-17\include` (override with
  `JAVA_HOME`).
- To run the window: Windows 10/11 x64 with the WebView2 runtime, or a Linux desktop with
  `libwebkit2gtk-4.1-dev`, `libgtk-3-dev`, `librsvg2-dev` and `pkg-config` installed.
- `x86_64-pc-windows-gnu` (`rustup target add`) plus `gcc-mingw-w64-x86-64` and `wine` to compile and
  test the Windows platform crate from Linux.

## Build Commands

Run from repository root. Prefer PowerShell for compound commands.

### The window (Rust + Tauri)

- Dev, hot-reloading UI: `npm --prefix ui run dev` in one terminal and
  `cargo run -p aoko-tauri` in another (the host loads `http://localhost:5173`).
- Debug host: `cargo build -p aoko-tauri`
- Packaged host, the one that carries the UI inside the executable:
  `cargo build -p aoko-tauri --release --features custom-protocol` (run it after
  `npm --prefix ui run build`; the `custom-protocol` feature is what swaps `devUrl` for the
  embedded `ui/dist` bytes).
- The same through the Tauri CLI: `npx tauri build -c crates/aoko-tauri/tauri.conf.json --no-bundle`
  from the repository root. The CLI runs `beforeBuildCommand` from the repository root but resolves
  `frontendDist` relative to `crates/aoko-tauri/`, which is why the config says
  `../../ui/dist` and `npm --prefix ui run build`.

### The runnable Windows folder

- `node scripts/package-windows.mjs --out dist/Aoko` stages `Aoko.exe`, `bridge.dll`,
  `bridge_261.dll`, `Manrope-Medium.ttf`, `Manrope-OFL.md` and `README.txt`; add `--zip <path>` for
  the archive. It exits 2 when a bridge is missing, because a bundle without one cannot inject half
  the supported versions.
- CI: `.github/workflows/package-windows.yml` builds the bridges, the UI and the host, then runs the
  same script.

### Native bridge builds
- Build both bridges: `build_dll.bat`
- Build 1.8.9 bridge only: `McInjector\build.bat`
- Build 26.1 bridge only: `McInjector\build_261.bat`

Bridge build scripts auto-copy output to `McInjector/` and to the stale `Aoko\bin\...` folders; only
`McInjector\bridge.dll` / `bridge_261.dll` are read by the packaging script.

### Releases

- The working path is the workflow: **Actions → package windows**
  (`.github/workflows/package-windows.yml`), run with the tag to attach the zip to. It builds the
  bridges, the window and the host, then stages and zips through `scripts/package-windows.mjs`.
- `scripts/New-GitHubRelease.ps1` still calls `build_release.bat`, which went with the C# host; it
  throws at its first check. Do not run it until it is ported to the packaging script.
- `release.yml` builds the bridges and then stops before publishing, on purpose: publishing waits on
  the live Windows smoke gate in `docs/rust/WINDOWS_SMOKE.md`.
- Release notes: short 4–6 bullet diff from the previous release; list new modules explicitly, omit
  fixes for features that first ship in that release, mention HUD/renderer changes, Full Changelog
  last (see `release-verification`).

### Run locally
- `cargo run -p aoko-tauri` (the window is the shipped binary; `ui/dist` is only needed for the
  packaged build).

## Lint and Testing

- Rust gates, all of which CI runs: `cargo fmt --all -- --check`,
  `cargo clippy --workspace --all-targets -- -D warnings`, `RUSTDOCFLAGS="-D warnings" cargo doc
  --no-deps --workspace`, `cargo test --workspace`.
- UI gates: `npm --prefix ui run typecheck`, `npm --prefix ui run build`,
  `npm --prefix ui run test:contract` (the TypeScript side of the IPC contract).
- IPC contract, Rust side: `cargo test -p aoko-tauri --test ipc_contract`.
- Snapshot currency: `npm --prefix ui run contract:snapshot` then
  `git diff --exit-code -- ui/src/ipc/contract.snapshot.json`.
- Windows platform suite from Linux:
  `CARGO_TARGET_X86_64_PC_WINDOWS_GNU_RUNNER=wine cargo test -p aoko-platform --target
  x86_64-pc-windows-gnu`.
- Native test harness: `McInjector\run_tests.bat`.
- The mocked screenshot gate: `npm --prefix ui run shots` (writes `ui/shots/`, which is gitignored).
- On a Linux agent, `unset LD_LIBRARY_PATH` before any `cargo` command if the environment injects a
  library path older than the system toolchain; proc-macro dylibs fail to load otherwise.


## Debugging

- Bridge debug logs:
  - `bridge_debug.log` (legacy 1.8.9 bridge)
  - `bridge_261_debug.log` (modern 26.1 / 1.21 bridge)
- Rust logging goes through `tracing`; the host installs one subscriber, so `RUST_LOG=debug` (or
  `aoko_core=debug`) is the switch. The window is a WebView, so its console is not where the log
  goes: run the host from a terminal.
- The IPC surface is generated, not hand-written: `ui/src/ipc/contract.snapshot.json` is emitted by
  `cargo run -p aoko-tauri --bin ipc_snapshot`. Change a DTO in `crates/aoko-tauri/src/ipc/`, rerun
  that, and commit the snapshot with the change; the two contract suites compare it in both
  directions.
- For JVM crash dumps, check `hs_err_pid*.log` in Lunar's working directory, `%USERPROFILE%\.lunarclient\`, or `%TEMP%`.

## Architecture & Domain Safety Rules

- Loader and bridge communicate over TCP on port `25590`.
- The bridge binds `127.0.0.1:25590` only. That socket carries the live session, including the access token, so never widen it to `INADDR_ANY`.
- **Safety Rule:** Keep bridge code read-first. Do NOT add raw packet spam or unrelated gameplay mutation.
- Input simulation normally happens in Rust via Win32 `SendInput`, on the dedicated hook thread. Controlled bridge-side JNI/game interaction is allowed only when explicitly owned by a module (consult `packet-and-call-hygiene` skill before touching combat/packet methods).
- Accounts and servers reuse the same line protocol. The wire lives in `crates/aoko-protocol/src/commands.rs` (`build_account_command_line`, `build_server_command_line`) and is sent through `aoko_core::runtime::commands`; the host correlates each `commandResult` reply by `requestId`.
- Those commands are capability-gated by the bridge `actions` array: `account.getSession`, `account.setSession`, `account.restoreSession`, `server.join`. A bridge that omits an action leaves the matching tab control disabled behind an "update aoko" message, so never infer support from the module or settings lists.
- **The accounts, servers and user-palette stores do not exist in this build.** Their file layer was
  deleted with the GPUI host (`crates/aoko-app`); those commands answer `notBacked` and the tabs
  render the host's reason. Do not wire a second writer without moving `views::file_store` /
  `views::palette_store` out of git history first (`git show t3/rust-phase3:crates/aoko-app/src/views/file_store.rs`).
- Session writes and joins run in the embedded Java helper. `McInjector/src/main/java/com/aoko/helper/SessionSwitcher.java` is compiled to `jni_core/session_switcher.inc` by `McInjector/gen_java_helper.sh` and defined in the game JVM by `jni_core/session_helper_bridge.cpp`. Keep the class Java 8 bytecode compatible and rerun the script after editing it.
- `bridge_261.cpp` uses Yarn-first, Mojmap-fallback arrays for dual-version 1.21 / 26.1 support.
- **Renderer auto-detect (`bridge_261.dll`):** OpenGL (`wglSwapBuffers`) or Vulkan (`render_backend.cpp`). Whichever present path fires first claims the session (`RenderBackend_GetActiveKind()`). Kill-switch: `AOKO_BRIDGE261_VULKAN=0`.
- Preserve menu-injection compatibility (1.8.9): recover mappings when entering a world after injecting in title screen/lobby.

## Configuration Sync

When adding or modifying a module or setting, start in `crates/aoko-protocol/src/module_catalog.rs`, then update every surface that entry requires (see `add-client-module` skill for the managed-era list). In this workspace the layers are:
1. `module_catalog` registration in `crates/aoko-protocol/src/module_catalog.rs` (id, surfaces, overlay probe, DevOnly/ManagedOnly)
2. The controller property and its switch in `crates/aoko-core/src/app.rs`
3. Profile save/load and the patch key list in `crates/aoko-protocol/src/profile.rs` (`apply_patch`, `patch_keys`)
4. The TCP **config** payload in `crates/aoko-core/src/config_map.rs` — its test asserts every key has a live source, in both directions
5. `bridge_capabilities.h` plus `crates/aoko-platform`'s capability tables **string lists** (not bitflags) if gating changes
6. Keybind dispatch in `crates/aoko-core/src/runtime/keys.rs` if the module is keybindable
7. Bridge `ParseConfig` / logic / overlay `pushMod` in `bridge.cpp` / `bridge_261.cpp`
8. Inbound JVM fields: bridge JSON → the game-state types in `crates/aoko-protocol`, plus the capabilities `state` list
9. The card and its controls in `ui/src/data/tabs.ts` and `ui/src/views/ModuleCard.tsx`

Hotbar, use-item, attack, or inventory modules must follow `packet-and-call-hygiene` (AutoRod/AutoTool exclusive slot lockouts). Overlay drawing stays draw-only unless the module owns mutation.

## Coding Style

- Match the touched file; do not reformat unrelated code. Keep changes minimal.
- **Rust:** 4-space indent, `///` on every public item, `Result<T, CommandError>` at the IPC boundary, no `unwrap` on input the wire can carry. Loops take an explicit `bool`, never `Option<bool>` that a test can read as "allowed". No file over 500 lines: split by domain.
- **TypeScript:** strict mode, no `any`, no `@ts-ignore`. Components read the host context, never a copy of the host's state; a mutation sends one command and repaints from the answer. Colours come from the CSS custom properties the palette effect writes, never from a literal hex.
- **C++:** C++11, existing include order, `Mutex`/`LockGuard` for shared globals. Keep the swap-buffer/present hook light; cache JNI IDs. Check nulls, clear JNI exceptions, manage local refs in loops.

## High-Signal Gotchas

- `JNIEnv*` is thread-local. Never use across threads. Always call `AttachCurrentThread` from non-render worker threads.
- Module JNI cadences are independent wall-clock intervals in `telemetry_schedule.h`. Never `Sleep(moduleA || moduleB ? 5 : 50)` and never tick modules from `wglSwapBuffers` / present. Enabling SpeedBridge must not accelerate overlay scans or `ReadGameState`.
- `bridge_261.cpp` fallback-array parsing: Yarn names MUST be checked first, then Mojmap.
- `build_release.bat` already runs `build_dll.bat` and copies DLLs from `McInjector\`. Everyday PRs do not need it. Publishing a GitHub release uses `scripts\New-GitHubRelease.ps1`, which calls `build_release.bat` itself.

## Git & Branch Policy

- **`dev` is the working branch.** Agents may stage, commit, create/switch local branches, and merge into `dev`.
- **`main` is protected.** Do NOT commit, merge, rebase, push, or force-push to `main` without explicit user permission.
- Always confirm the current branch (`git rev-parse --abbrev-ref HEAD`) before committing.
- Destructive git operations (`reset --hard`, `clean -f`, `branch -D`, `push --force`) require explicit permission on ANY branch.
- `.gitattributes` enforces LF repo / CRLF checkout (`* text=auto eol=crlf`). Use `git add --renormalize .` if diff churns line endings.

## Agent Workflow

- Run relevant build command(s) and test suites before finishing.
- Report exact commands run and results.
- Do not revert unrelated user changes.
