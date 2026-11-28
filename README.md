# aoko client

[![Release](https://img.shields.io/github/v/release/naczo5/aoko-client?style=flat-square&color=475569&labelColor=1e293b)](https://github.com/naczo5/aoko-client/releases/latest)
[![Downloads](https://img.shields.io/github/downloads/naczo5/aoko-client/total?style=flat-square&color=475569&labelColor=1e293b)](https://github.com/naczo5/aoko-client/releases)
[![Stars](https://img.shields.io/github/stars/naczo5/aoko-client?style=flat-square&color=475569&labelColor=1e293b&logo=github)](https://github.com/naczo5/aoko-client/stargazers)
[![License](https://img.shields.io/github/license/naczo5/aoko-client?style=flat-square&color=475569&labelColor=1e293b)](https://github.com/naczo5/aoko-client/blob/main/LICENSE)

aoko client is an open-source Windows utility client and external overlay for Lunar Client and Forge/Fabric Minecraft instances.

# Showcase
[![Watch the showcase video](website/public/screenshots/thumbnail.png)](https://www.youtube.com/watch?v=eR7QKAWw8D4)

## Current status

- Supported versions: **26.3**, **26.2**, **26.1**, **1.21.x**, and **1.8.9**.
- Supported environments: **Lunar Client** as well as **standalone Minecraft instances** (1.8.9 on Forge, modern versions on Fabric).
- On **modern 26.2+** the game can present via OpenGL or the new **Vulkan** renderer; `bridge_261.dll` auto-detects OpenGL vs Vulkan at runtime and renders the overlay natively on either (kill-switch: set `AOKO_BRIDGE261_VULKAN=0` to force-disable the Vulkan path).
- The external GUI is a Rust + Tauri window rendered by WebView2 (Edge on Windows 10/11). It needs no runtime download: the UI, its fonts and the GTB word list are compiled into `Aoko.exe`.

## Features (current)

- Kill Aura (Beta; configurable CPS, attack/swing ranges, FOV, auto-block, smooth rotations)
- Autoclicker (left/right, CPS range, jitter, block-only options)
- Aim Assist
- Triggerbot
- SpeedBridge
- Reach and Velocity controls
- AutoTotem (inventory-only and anarchy modes)
- Auto Rod (auto/forced hotbar selection, one-use action bind, exact slot restoration)
- Throwpot (action bind instantly throws the first healing splash potion in your hotbar and restores your slot)
- AutoHeal (automatically throws a healing splash potion when your health drops below a configurable threshold)
- AutoTool (weapon swap on hover, optimal tool selection, Bedwars mode)
- AntiDebuff (hides Blindness/Nausea client-side, plus Darkness on 1.21/26.1/26.2/26.3)
- Nick Hider (JVMTI-based local name spoofing)
- Hit Delay Fix (removes 1.8.9 attack cooldown delays)
- Beta modules (Beta tab, not thoroughly tested): Fast Place, No Hurt Cam, Sprint, TNT Timer, WTap, Jump Reset, Hit Select, Trajectories, Murder Mystery helper, Break Progress
- Chest Stealer (external cursor-based with menu check)
- Refill (shift-clicks Instant Health/Regen pots and golden apples into empty hotbar slots while your inventory is open)
- GTB Helper & Pixel Party Assist
- Discord Rich Presence
- Nametags, Closest Player panel, Fight Status, Chest ESP, Block ESP, BedPlates, Fireball Warning
- In-game HUD Editor & module list styling
- Per-module keybinds (all unbound by default, configurable in the external GUI)
- Profiles saved in `%AppData%\Aoko\profiles\`
- GUI customization (slate palettes, module list style, client watermark)
- Module search (Search button, Ctrl+K, or start typing in the window; Enter jumps to the card, Ctrl+Space toggles it)
- Accounts tab (asks the bridge for the live session and restores the launch account; the saved-token store is not part of this build)
- Servers tab (direct connect through the client's own join path; the saved list and server pings are not part of this build)

## Screenshots

![GUI Showcase GIF](website/public/screenshots/gui.gif)
![Gameplay HUD](website/public/screenshots/gameplay.jpg)

## Requirements

- Windows 10/11 x64 with the WebView2 runtime (shipped with Windows; Microsoft Edge WebView2
  Runtime is the install for images without it)
- Lunar Client
- Rust 1.100.0 (pinned by `rust-toolchain.toml`) and Node 22 + npm, to build
- MinGW-w64 + JDK 17 headers, to build the native bridges

## Quick start

1. Start Lunar Client.
2. Run `Aoko.exe` from the bundle folder, keeping `bridge.dll`, `bridge_261.dll` and
   `Manrope-Medium.ttf` beside it.
3. Click **Inject** (or pick the window yourself under **Windows**).
4. Use the external GUI.

_Inject while in a server or world so modules initialize cleanly._

## Accounts, servers and palettes: not in this build

The Rust + Tauri host answers `notBacked` for the saved-account, saved-server and user-palette
commands, and the tabs print the host's reason where the control would be. Their file layer lived in
the GPUI host that this migration deleted. What does work in those tabs: the bridge session commands
(`getSession`, `restoreSession`) and direct server join, plus the 18 built-in palettes.

## Accounts and servers

The **Accounts** tab asks the bridge for the session the game is running and switches back to the
launch account; the **Servers** tab joins an address through the client's own connect path. Both
need the client injected and connected. Switching or restoring a session needs the main menu, so
the tab refuses while you are in a world.

## Install and update with Scoop

Aoko is distributed through this repository's Scoop bucket. After installing
[Scoop](https://scoop.sh/), add the bucket and install Aoko:

```powershell
scoop bucket add aoko https://github.com/naczo5/aoko-client
scoop install aoko
```

Close Aoko before updating, then run:

```powershell
scoop update aoko
```

To remove it, run `scoop uninstall aoko`. Scoop updates only the application
files; your profiles stay in `%AppData%\Aoko`.

## Build

Run from repository root unless noted.

### The window (Rust + Tauri)

- Install the toolchain both sides need: `rustup show` (picks up `rust-toolchain.toml`) and
  `npm --prefix ui ci`.
- Debug host, hot-reloading UI: `npm --prefix ui run dev` in one terminal, `cargo run -p aoko-tauri`
  in another.
- Packaged host (the UI is embedded, no dev server needed):
  `npm --prefix ui run build` then `cargo build -p aoko-tauri --release --features custom-protocol`.
- Same through the Tauri CLI from the repository root:
  `npx tauri build -c crates/aoko-tauri/tauri.conf.json --no-bundle`.

### Native bridge DLLs

- Build both: `build_dll.bat`
- Build 26.1 only: `McInjector\build_261.bat`
- Build 1.8.9 only: `McInjector\build.bat`

### The runnable Windows folder

`node scripts/package-windows.mjs --out dist/Aoko` stages `Aoko.exe`, both bridges, the overlay
font and its licence, and a README; add `--zip dist/aoko-windows.zip` for the archive. CI runs the
same script (`.github/workflows/package-windows.yml`), so a local bundle and a released one have the
same contents.

## Tests

- Rust: `cargo test --workspace`, `cargo clippy --workspace --all-targets -- -D warnings`,
  `cargo fmt --all -- --check`.
- The window's IPC contract: `cargo test -p aoko-tauri --test ipc_contract` and
  `npm --prefix ui run test:contract`.
- UI: `npm --prefix ui run typecheck`, `npm --prefix ui run build`.
- Windows platform suite from Linux:
  `CARGO_TARGET_X86_64_PC_WINDOWS_GNU_RUNNER=wine cargo test -p aoko-platform --target x86_64-pc-windows-gnu`.
- Native harness tests: `McInjector\run_tests.bat`.

## Notes on versions

- `bridge_261.dll` is the modern bridge used for both 26.1 and 1.21 injection.
- `bridge.dll` is used for 1.8.9 injection, sometimes referred to as 'legacy'.
## Project structure

```text
aoko/
|- crates/
|  |- aoko-protocol/          # Wire codecs, module catalog, profile, palettes, GTB, stats
|  |- aoko-platform/          # OS traits + Windows/Linux: input, windows, processes, bridge, TCP
|  |- aoko-core/              # Module controllers, loops, keybinds, the headless runtime
|  `- aoko-tauri/             # Tauri v2 host: commands, host state, typed IPC contract
|- ui/                        # React + TypeScript window (Vite, plain CSS custom properties)
|- McInjector/
|  |- build.bat               # 1.8.9 bridge build (legacy)
|  |- build_261.bat           # 26.1 bridge build
|  |- assets/                 # Overlay font + its licence, ship beside the DLLs
|  |- src/main/java/          # Embedded Java helper (session switch, join)
|  `- src/main/cpp/           # Native bridge sources
|- scripts/package-windows.mjs # Stages the runnable Windows folder
|- website/                   # Docs site (Astro + Starlight) + landing page in public/
`- README.md
```

## Architecture

- The Rust host (`crates/aoko-tauri`) owns the window and the IPC surface; every gameplay decision
  lives in `aoko-core`, every OS call in `aoko-platform`, every wire type in `aoko-protocol`.
- The window is a React control panel. It sends one command per press and repaints from the answer;
  a coalesced `aoko://state` event carries the live counters at 20 Hz.
- The host injects the bridge DLL into Lunar and talks to it over TCP (`25590`).
- Bridge renders overlays through OpenGL/ImGui and reads game state via JNI.
- Input actions are usually sent through Win32 `SendInput`, from the hook thread.
- Bridge capabilities gate version-specific modules and controls.


## Contributions

Pull requests are welcome for bug fixes and new modules.

- When reporting bugs on the Issues tab, attach log files from the client directory.
- New modules should be tested on major/actest servers.
- Note whether new modules bypass anticheats, or if they are intended for private/anarchy servers.

## Support

ETH - `0x04166c3bec4e2e28799AdFa0b336b0159d90c699`

## Third-party assets

- Manrope font (`McInjector/assets/Manrope-Medium.ttf`), SIL Open Font License 1.1. The license text
  is bundled at `McInjector/assets/Manrope-OFL.md`. Both files ship beside the bridge DLLs, which
  load the face by name; `scripts/package-windows.mjs` copies them into every bundle.
