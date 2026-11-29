---
title: Getting started
description: What aoko client is, supported versions and launchers, and how to attach it to the game.
---

aoko client is a free, open-source utility client for **OneClient**, **Lunar Client** and **standalone Minecraft instances** on Windows. It has two parts:

- **Aoko.exe**, a Rust and Tauri app that finds your game, injects the native bridge, and hosts the window, profiles, keybinds, and Discord Rich Presence; and
- a **C++ JNI bridge** that attaches to the JVM, reads game state, and draws the in-game overlay through OpenGL or Vulkan.

The two talk over TCP on `127.0.0.1:25590`.

## Supported versions

| Version | Bridge | Standalone loader |
| :--- | :--- | :--- |
| **1.8.9** | `bridge.dll` (legacy) | Forge, OptiFine, or Ornithe with Calamus gen2 mappings |
| **1.21.x** | `bridge_261.dll` | Fabric (Yarn mappings) |
| **26.1** | `bridge_261.dll` | Fabric (Mojmap) |
| **26.2** | `bridge_261.dll` | Fabric (OpenGL and Vulkan auto-detect) |
| **26.3** | `bridge_261.dll` | Fabric (OpenGL and Vulkan auto-detect, SDL3 windowing) |

## Supported environments

aoko finds the game by its process, so the launcher in front of it does not matter.

| Launcher | Versions |
| :--- | :--- |
| [OneClient](https://github.com/Polyfrost/OneLauncher) | 1.8.9 through Ornithe with Calamus gen2 mappings, and 1.21.x and 26.x through Fabric |
| Lunar Client | 1.8.9 and modern versions |
| Badlion, Feather, Prism | Any Forge, Fabric or OptiFine instance |
| Vanilla Minecraft | 1.8.9 and 1.21.x to 26.3 |

`bridge.dll` translates Calamus gen2 names to the ones it looks up, so a OneClient 1.8.9 cluster injects like any other 1.8.9 instance.

Some modules are version-gated. For example, **Triggerbot**, **AutoTotem**, and **Vulkan overlay rendering** are available on modern versions (1.21.x / 26.1 / 26.2 / 26.3). Each module page details its version support.

## Requirements

- Windows 10/11 x64
- Minecraft from OneClient, Lunar Client or any launcher above
- The WebView2 runtime, which Windows 10/11 already includes. Without it the window opens empty.
- Nothing else to install. Keep every file from the download in one folder: `Aoko.exe`, `WebView2Loader.dll`, `bridge.dll`, `bridge_261.dll`, and `Manrope-Medium.ttf`.
- To build from source you need Rust 1.100, Node 22, MinGW-w64, and the JDK 17 headers.

## Quick start

1. Start your game from OneClient, Lunar Client or any launcher above, and join a world.
2. Run `Aoko.exe`.
3. Click **Connect** at the top right. With one game running it connects on its own; with none, or several, it asks which window to use.
4. Switch modules on in the list, and set the keys with each module's **Bind** button.

:::tip
Connect while you are already in a world, so that every module starts correctly.
:::

:::caution
Use at your own risk. aoko is not affiliated with Mojang, Microsoft, Polyfrost, or Lunar Client, and is provided for educational purposes only.
:::
