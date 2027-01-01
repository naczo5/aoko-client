# Aoko Client

[![Release](https://img.shields.io/github/v/release/naczo5/aoko-client?style=flat-square&color=ffbf91&labelColor=211931)](https://github.com/naczo5/aoko-client/releases/latest)
[![Minecraft](https://img.shields.io/badge/Minecraft-1.8.9%20%26%2026.1%E2%80%9326.4.1-ffbf91?style=flat-square&labelColor=211931)](https://naczo5.github.io/aoko-client/getting-started/#compatibility)
[![Downloads](https://img.shields.io/github/downloads/naczo5/aoko-client/total?style=flat-square&color=ffbf91&labelColor=211931)](https://github.com/naczo5/aoko-client/releases)
[![Stars](https://img.shields.io/github/stars/naczo5/aoko-client?style=flat-square&color=ffbf91&labelColor=211931&logo=github)](https://github.com/naczo5/aoko-client/stargazers)
[![License](https://img.shields.io/github/license/naczo5/aoko-client?style=flat-square&color=ffbf91&labelColor=211931)](https://github.com/naczo5/aoko-client/blob/main/LICENSE)

**English** | [简体中文](README.zh-CN.md)

[Download Aoko](https://github.com/naczo5/aoko-client/releases) · [Docs](https://naczo5.github.io/aoko-client/getting-started/) · [Join the Aoko Discord](https://discord.gg/tHyupG5GQm)

Aoko is a free open-source Minecraft injectable utility client for Windows and Linux.

## Showcase

![Aoko’s desktop GUI showing module settings, search and customization](website/public/screenshots/gui.gif)

[Showcase video (outdated)](https://www.youtube.com/watch?v=eR7QKAWw8D4)

## Current status

- Supported versions: **26.4.1**, **26.3**, **26.2**, **26.1**, and **1.8.9**.
- Supported environments: **[OneClient](https://github.com/Polyfrost/OneLauncher)**
- Other clients that may work but aren't officially tested are:
**Lunar Client**, **Badlion**, **Feather**, **Prism** and **Vanilla** (1.8.9 on Forge or OptiFine, modern versions on Fabric).

## Security and antivirus alerts

When you click **Connect**, Aoko loads a library into Minecraft to read game state and draw the HUD. Aoko also listens for keybinds, and enabled modules can simulate clicks and keystrokes.

Process injection and input monitoring can trigger antivirus alerts, including false positives. [Read what Aoko does and what data it handles](docs/client-security.md).

**Account privacy.** The account manager supports browser cookie exports and Microsoft refresh tokens. Saved access and refresh tokens are stored **unencrypted** in `accounts.json`. Keep that file and your cookie exports private.

## Modules

- **Combat** — AutoClicker, Right Click, Aim Assist, Triggerbot, Auto Rod, Throwpot, AutoHeal, Hit Delay Fix, Jump Reset
- **Render** — Nametags, Nick Hider, Fight Status, Chest ESP, Block ESP, BedPlates, Fireball Warning, Closest Player, Radar, Player ESP, Pointers, Fullbright, Freecam, Base Finder, Mascots, Trajectories, TNT Timer, Hit Particles, Jump Circles, Break Progress, HUD Editor, AntiDebuff
- **Utility** — SpeedBridge, Sprint, GTB Helper, Pixel Party Assist, Chest Stealer, Refill, AutoTool, Block In, Clutch, Panic
- **Risky** — Backtrack, Reach, Velocity

[Module guides](https://naczo5.github.io/aoko-client/).

## Gameplay

![Gameplay HUD](website/public/screenshots/gameplay.jpg)

## Requirements

- Windows 10/11 x64 or [Linux x86_64](docs/linux.md)
- Minecraft from any environment listed above. No particular launcher is required.
- Rust 1.100.0 (pinned by `rust-toolchain.toml`) and Node 22 + npm, to build
- MinGW-w64 + JDK 17 headers, to build the native bridges

## Quick start

1. Download the Windows x64 or Linux x86_64 build from [GitHub Releases](https://github.com/naczo5/aoko-client/releases) and extract the full bundle.
2. Start Minecraft, then run `Aoko.exe` on Windows or `./Aoko` on Linux from the extracted folder.
3. Click **Connect** and choose your game window if prompted.

_Connect while in a server or world so modules initialize cleanly._

## Install and update Aoko with Scoop

After installing [Scoop](https://scoop.sh/), add the bucket and install the stable Windows build.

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

### Windows (full bundle + bridges)

```powershell
npm --prefix ui ci
node scripts/build-release.mjs --out dist/Aoko --zip dist/Aoko.zip
```

### Linux (`x86_64`)

```sh
npm --prefix ui ci
scripts/package-linux.sh
```

For hot-reload dev (`npm --prefix ui run dev` + `cargo run -p aoko-tauri`), individual bridge scripts, and test suites, see [AGENTS.md](AGENTS.md#build-commands).

## Contributions

Pull requests are welcome for bug fixes and new modules.

- Share only the relevant lines from `logs` after removing personal details and tokens. Never attach `accounts.json`.

## Support

[Ko-fi](https://ko-fi.com/naczo5) · ETH `0x04166c3bec4e2e28799AdFa0b336b0159d90c699`

## Third-party assets

- Manrope font (`McInjector/assets/Manrope-Medium.ttf`), SIL Open Font License 1.1. The license text
  is bundled at `McInjector/assets/Manrope-OFL.md`. Both files ship beside the bridge DLLs, which
  load the face by name; `scripts/package-windows.mjs` copies them into every bundle.
