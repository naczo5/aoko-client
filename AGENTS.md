# AGENTS.md

## Purpose

Operating guide for coding agents working on Aoko Client. Build/test/lint commands, conventions, safety rules, and gotchas.

## Reference Priority

1. `.agents/skills/` — canonical procedural skills and architecture references:
   - `gameplay-module-development` — Behavior, cancellation and behavioral tests for input and JNI writers.
   - `multi-agent-orchestration` — Shared checkout ownership, serialized builds and independent reviews when delegation is authorized.
   - `packet-and-call-hygiene`: Exclusive resources (hotbar, use, attack, inventory) for AutoRod, AutoTool, KillAura, and other mutating modules — not combat-only.
   - `java-to-jni-port`: Translate in-JVM Java (event buses, Mixins, mapping wrappers) into JNI and Rust; unwrap to vanilla APIs.
   - `add-client-module`: `ModuleCatalog` first, then UI / Profile / TCP / string-list capabilities / bridges.
   - `diagnose-bridge-crash`: Root-cause runbook for JVM `hs_err` crash dumps and bridge debug logs.
   - `grim-conformance`: Verify a module or the client against a local Grim anticheat; separates real packet bugs from modules whose output a server is meant to reject.
   - `write-docs`: README, website/docs site, AGENTS.md, and skills stay aligned with current modules; silent on removals.
   - `design-aesthetic`: Visual design, typography, color palettes, and UI/UX aesthetic rules across website, docs, app GUI, and overlays (Mahoyo / Tsukihime blue glass style).
   - `karpathy-guidelines`: Behavioral guidelines for simpler, surgical code changes.
   - `unslop`: Cut AI tells and promotional puffery from any writing, docs, and communication.
2. `README.md` — user-facing feature list and quick start.

## Repository Overview

- `crates/aoko-protocol/`: pure data — wire codecs, `ModuleCatalog`, `Profile`, palettes, HUD
  layout, the GTB solver, stats aggregation. No OS, socket or UI dependency.
- `crates/aoko-platform/`: OS traits and the Windows/Linux implementations (`InputBackend`,
  `WindowInspector`, `ProcessInspector`, bridge injection, TCP transport, Discord IPC, the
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
    - `game/`: shared `GameView`, `BridgeContext`, and `Ownership` (`game/ownership.h`, RAII
      leases with monotonic tokens) plus version adapters (`mc_189.*`, `mc_121*.*`).
    - `modules/`: unified cross-version gameplay modules (`anti_debuff`, `auto_rod`, `auto_tool`, `backtrack`,
      `block_in`, `clutch`, `fast_place`, `hit_delay_fix`, `jump_reset`, `kill_aura`, `reach`,
      `speed_bridge`, `sprint_wtap`, `throw_pot`, `velocity`), modern-only combat/inventory
      modules (`anchor_aura`, `auto_crystal`, `auto_mace`, `auto_totem`), and shared draw modules
      in `modules/overlays/`.
    - `transport/`: shared TCP listener, line connection, config parsing (`config_parse.*`),
      action acks, and state JSON serialization.
    - `overlay_ui.h`: header-only shared HUD layer (theme tokens, watermark, module list, cards,
      HUD-editor outline). Both bridges include it; keep new overlay drawing here so the two
      versions stay visually in sync.
  - `McInjector/src/main/java/`: `com/aoko/helper/SessionSwitcher.java` is the embedded helper that
    swaps the game session, starts server joins, and drains client-thread actions for modern
    combat/inventory mutations. `AokoHelper.java` supports entity snapshots. Native bridges own
    rendering and TCP. KillAura and AutoCrystal share synchronous vanilla interactions in
    `CombatHelper.java`. Regenerate with `McInjector/gen_combat_helper.sh` and test with
    `McInjector/tests/java/run_combat.sh`. Backtrack loads its own Java 8 Netty handler on demand.
    Regenerate it with `NETTY_JAR=/path/to/netty-all-4.0.23.Final.jar McInjector/gen_backtrack.sh`
    and run `McInjector/tests/java/run_backtrack.sh` with the same environment. Set
    `NETTY_MODERN_CP` to a modern Netty classpath to run the suite against both versions.
- `scripts/package-windows.mjs`: stages the runnable Windows folder (and its zip) — `Aoko.exe`, both
  bridges, the overlay face and a README.

The managed C# host is gone from this branch. Its behaviour is the ground truth for parity questions
and still lives in git: `git show v12.0:Aoko/Core/Clicker.cs`, `v12.0:Aoko/Core/InputHooks.cs`,
`v12.0:Aoko/MainWindow.xaml`. Never infer module behaviour from a Rust docstring when the C# is one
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
  `bridge_261.dll`, `Manrope-Medium.ttf`, `Manrope-OFL.md`, `LICENSE`, `THIRD_PARTY_NOTICES.md` and `README.txt`. GNU builds also
  include `WebView2Loader.dll` when the executable imports it. Add `--zip <path>` for
  the archive. It exits 2 when a bridge is missing, because a bundle without one cannot inject half
  the supported versions.
- `node scripts/build-release.mjs` does it all in one step: builds both bridges (arguments parsed
  from `McInjector/build.bat` / `build_261.bat`, translation units compiled in parallel), the UI and
  the host concurrently, then stages and zips; on Linux it cross-compiles for Windows. `--dry-run`
  prints the plan first.

### Native bridge builds
- Build both bridges: `build_dll.bat`
- Build 1.8.9 bridge only: `McInjector\build.bat`
- Build 26.1 bridge only: `McInjector\build_261.bat`

Bridge build scripts write output to `McInjector\bridge.dll` / `bridge_261.dll`; those are
the files the packaging script reads.

### Releases

- Skip any build or test gate that already passed on the same code with no relevant edits.
- Version bump files: `Cargo.toml`, `Cargo.lock`, `crates/aoko-tauri/tauri.conf.json`,
  `crates/aoko-tauri/src/ipc/bootstrap.rs`, `ui/package.json`, `ui/package-lock.json`.
- Tag releases and betas from clean `main`; beta tags carry the `-beta` suffix (`v<version>-beta`).
- `.github/workflows/release.yml` builds Windows (`Aoko.zip`) and Linux (`aoko-<tag>-linux.tar.gz`)
  on `v*` tag pushes or manual `workflow_dispatch` and creates a **draft** GitHub Release.
  Publishing the draft in GitHub triggers `docs.yml` and `scoop.yml` automatically.
- To package locally, run `node scripts/build-release.mjs --out dist/Aoko --zip dist/Aoko.zip`
  (and `scripts/package-linux.sh` on Linux for `aoko-<tag>-linux.tar.gz`), then publish with
  `gh release create`. Run [docs/rust/WINDOWS_SMOKE.md](docs/rust/WINDOWS_SMOKE.md) before publishing.
- Use `Aoko.zip` for Windows to match the Scoop manifest and `aoko-<tag>-linux.tar.gz` for Linux.
- Release notes style (diff from the previous release, not every commit):
  - Short one-line bullets (typically 4–8). No headings, tables, paragraphs, or emoji.
  - List new modules explicitly in one `New modules:` bullet; omit fixes for features first shipping
    in that same release.
  - Mention rendering/UI changes users will notice, merge related items, and use plain, factual,
    user-facing wording (no commit titles or internal symbols). Note untested modules on beta builds.
  - End with a `Full Changelog` link comparing the previous tag to the new tag.
- Example changelog:

```markdown
- New modules: Backtrack, Base Finder, Block In, Clutch, Freecam, Fullbright, Mascots, Player ESP, Pointers, Radar, AutoMace (Beta), and No Jump Delay (Beta)
- Rewrote the desktop app in Rust with module search, account switching, direct server join, and a friends list
- Added Linux support
- Upgraded Aim Assist, Triggerbot, and AutoTotem
- Added 3D ESP boxes, Nametags opacity and preview, in-game notifications, module list tags, and scoreboard display health
- Added Vulkan overlay support on 1.8.9 and smoother overlay tracking
- Graduated Jump Reset, Trajectories, TNT Timer, Break Progress, and Sprint from Beta
- Improved BedPlates detection and shared keybind handling

Full Changelog: https://github.com/naczo5/aoko-client/compare/<prev>...<tag>
```

### Run locally
- `cargo run -p aoko-tauri` (the window is the shipped binary; `ui/dist` is only needed for the
  packaged build).

## Lint and Testing

- Rust gates: `cargo fmt --all -- --check`,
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

- Bridge debug logs live in the client directory's `logs/` folder and keep the current file plus
  ten previous sessions (`*.1.log` ... `*.10.log`):
  - `bridge_debug.log` (legacy 1.8.9 bridge)
  - `bridge_261_debug.log` (modern 26.1 / 1.21 bridge)
- On Windows, the Rust host writes `logs/aoko.log` beside the executable (`%AppData%\Aoko\logs`
  only when that directory is not writable), also keeping ten previous sessions. Set
  `RUST_LOG=debug` or `RUST_LOG=aoko_core=debug` before launch to get more detail.
- The IPC surface is generated, not hand-written: `ui/src/ipc/contract.snapshot.json` is emitted by
  `cargo run -p aoko-tauri --bin ipc_snapshot`. Change a DTO in `crates/aoko-tauri/src/ipc/`, rerun
  that, and commit the snapshot with the change; the two contract suites compare it in both
  directions.
- For JVM crash dumps, check `hs_err_pid*.log` in Lunar's working directory, `%USERPROFILE%\.lunarclient\`, or `%TEMP%`.

## Architecture & Domain Safety Rules

- Loader and bridge communicate over TCP on port `25590`.
- The bridge binds `127.0.0.1:25590` only. That socket carries the live session, including the access token, so never widen it to `INADDR_ANY`.
- **Mutation Rule:** Bridge code may read and write game state. Keep gameplay writes inside the module that owns the resource and follow `packet-and-call-hygiene`; avoid raw packet spam and unrelated gameplay mutation.
- Input simulation normally happens in Rust via Win32 `SendInput`, on the dedicated hook thread. Controlled bridge-side JNI/game interaction is allowed only when explicitly owned by a module (consult `packet-and-call-hygiene` skill before touching combat/packet methods).
- Accounts and servers reuse the same line protocol. The wire lives in `crates/aoko-protocol/src/commands.rs` (`build_account_command_line`, `build_server_command_line`) and is sent through `aoko_core::runtime::commands`; the host correlates each `commandResult` reply by `requestId`.
- Those commands are capability-gated by the bridge `actions` array: `account.getSession`, `account.setSession`, `account.restoreSession`, `server.join`. A bridge that omits an action leaves the matching tab control disabled behind an "update aoko" message, so never infer support from the module or settings lists.
- Accounts are backed by `aoko_core::accounts::AccountStore`. The Servers tab supports direct
  joins. Saved servers and custom palettes have no store in this build, so those commands still
  answer `notBacked`. Add a persistent store before enabling those controls.
- Session writes, server joins, and modern client-thread action draining run in the embedded Java helper. `McInjector/src/main/java/com/aoko/helper/SessionSwitcher.java` is compiled to `jni_core/session_switcher.inc` by `McInjector/gen_java_helper.sh` and defined in the game JVM by `jni_core/session_helper_bridge.cpp`. Keep the class Java 8 bytecode compatible and rerun the script after editing it.
- Modern bridge code (`game/mc_121*.cpp`, `modules/`, `bridge_261.cpp`) uses Yarn-first, Mojmap-fallback arrays for dual-version 1.21 / 26.x support.
- **Renderer auto-detect (both bridges):** OpenGL (`SwapBuffers` or `wglSwapBuffers`) or Vulkan (`render_backend.cpp`). Whichever present path fires first claims the session (`RenderBackend_GetActiveKind()`). Kill-switch: `AOKO_BRIDGE261_VULKAN=0`.
- Preserve menu-injection compatibility (1.8.9): recover mappings when entering a world after injecting in title screen/lobby.

## Configuration Sync

When adding or modifying a module or setting, start in `crates/aoko-protocol/src/module_catalog.rs`, then update every surface that entry requires (see `add-client-module` skill). In this workspace the layers are:
1. `module_catalog` registration in `crates/aoko-protocol/src/module_catalog.rs` (id, surfaces, overlay probe, DevOnly/ManagedOnly)
2. The controller property and its switch in `crates/aoko-core/src/app.rs`
3. Profile save/load and the patch key list in `crates/aoko-protocol/src/profile.rs` (`apply_patch`, `patch_keys`)
4. The TCP **config** payload in `crates/aoko-core/src/config_map.rs` — its test asserts every key has a live source, in both directions
5. `bridge_capabilities.h` plus the capability name lists in `crates/aoko-protocol/src/capabilities.rs` **string lists** (not bitflags) if gating changes
6. Keybind dispatch in `crates/aoko-core/src/runtime/keys.rs` if the module is keybindable
7. Bridge config parsing (`transport/config_parse.*`), module logic (`modules/`, `modules/overlays/`), version adapters (`game/mc_189.*`, `game/mc_121*.*`), and bridge wiring / overlay `pushMod` in `bridge.cpp` / `bridge_261.cpp`
8. Inbound JVM fields: bridge JSON → the game-state types in `crates/aoko-protocol`, plus the capabilities `state` list
9. The card and its controls in `ui/src/data/tabs.ts` and `ui/src/views/ModuleTab.tsx`

Hotbar, use-item, attack, or inventory modules must follow `packet-and-call-hygiene` (AutoRod/AutoTool exclusive slot lockouts). Overlay rendering must not bypass ownership when mutating game state.

## Coding Style

- Match the touched file; do not reformat unrelated code. Keep changes minimal.
- **Rust:** 4-space indent, `///` on every public item, `Result<T, CommandError>` at the IPC boundary, no `unwrap` on input the wire can carry. Loops take an explicit `bool`, never `Option<bool>` that a test can read as "allowed". Keep files focused on a single responsibility. Treat 500 lines as a review threshold. Split by domain when doing so improves cohesion, readability or testability. Avoid arbitrary fragmentation solely to satisfy a line count. Large test suites, declarative tables and generated code may naturally exceed this threshold.
- **TypeScript:** strict mode, no `any`, no `@ts-ignore`. Components read the host context, never a copy of the host's state; a mutation sends one command and repaints from the answer. Colours come from the CSS custom properties the palette effect writes, never from a literal hex.
- **C++:** C++11, existing include order, `Mutex`/`LockGuard` for shared globals. Keep the swap-buffer/present hook light; cache JNI IDs. Check nulls, clear JNI exceptions, manage local refs in loops.

## High-Signal Gotchas

- `JNIEnv*` is thread-local. Never use across threads. Always call `AttachCurrentThread` from non-render worker threads.
- Module JNI cadences are independent wall-clock intervals in `telemetry_schedule.h`. Never `Sleep(moduleA || moduleB ? 5 : 50)` and never tick modules from `wglSwapBuffers` / present. Enabling SpeedBridge must not accelerate overlay scans or `ReadGameState`.
- Modern bridge fallback-array parsing (`game/mc_121*.cpp`, `bridge_261.cpp`): Yarn names MUST be checked first, then Mojmap.
- Exclusive resource claims (`Hotbar`, `UseItem`, `Attack`, `Look`, movement keys) live in `game/ownership.h` (`lc::game::Ownership`); never invent ad-hoc permanent lockouts.
- Never hand-edit `McInjector/src/main/cpp/jni_core/calamus_189.h`. Regenerate it with `McInjector/gen_calamus_189.py` using `_refs/minecraft/1.8.9-mappings/` (`--gen2`, `--srg`, `--csv`), verify with `--check`, and sync `_refs/minecraft/1.8.9-mappings/calamus_189.h`. Add any new source file that spells `C_*`/`f_*`/`m_*` hashes directly to the generator's `sources` list.
- During `IsWorldTransitionActive()`, skipped module deadlines stop advancing; gate per-module `ConsiderJobSleep` calls on `!IsWorldTransitionActive()` or the worker spins at 0 ms.
- 1.8.9 `setupCameraTransform` bakes eye/bob/F5 translation into `viewProj[15]`, so `IsValidWorldMatrix` must not reject `|m[15]| > 0.25`. On both bridges, advance fallback `sampleMs` only when an entity's `(prev, cur)` tick pair moves (`PlayerTickStamp18` / `PlayerTickStamp121`), never per scan.
- `movement_modules_tests.exe` asserts a 40 ms wall-clock SpeedBridge hysteresis window and can flake under parallel build load; rerun standalone before treating it as a regression.

## Git & Branch Policy

- **Do not push directly to `main` unless explicitly asked.** This is a public repository: work on a topic branch or worktree (or keep changes local for review), and open a pull request or wait for explicit permission before pushing to `main`.
- Agents may stage, commit, and create/switch local branches. Pushing any branch, pushing to `main`, or opening/merging pull requests requires explicit permission from the user. Link pull requests in progress reports when they exist.
- Always confirm the current branch (`git rev-parse --abbrev-ref HEAD`) before committing.
- Destructive git operations (`reset --hard`, `clean -f`, `branch -D`, `push --force`) require explicit permission on ANY branch.
- `.gitattributes` enforces LF repo / CRLF checkout (`* text=auto eol=crlf`). Use `git add --renormalize .` if diff churns line endings.

## Agent Workflow

- Keep the README compact. Put detailed module, build and troubleshooting information in the relevant docs and link to it.
- If a local `docs/known-bugs.md` file exists on disk (gitignored, local-only — never commit or push it), check it for the affected area before changing behavior. Keep unrelated fixes outside the current task.
- If the fundamentals or architecture of the client are bad and can be obviously improved, propose the improvement instead of silently building on top of broken foundations; sometimes a rewrite is more worthwhile than layering fixes on a broken design.
- Run relevant build command(s) and test suites before finishing.
- Report exact commands run and results.
- Do not revert unrelated user changes.
- When a reference artifact helped with the work and will help future work (a mapping file, a deobfuscated Minecraft jar, a reference client or its source), save a copy locally inside the project — for example under the gitignored `_refs/` or `mappings/` directories — instead of leaving it only in a user cache or `/tmp`. Mention the local path in the report.
