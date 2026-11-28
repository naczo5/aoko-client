---
title: Getting started
description: What aoko client is, supported versions, and how to connect it to Lunar Client or Minecraft.
---

aoko client is a free, open-source utility client for **Lunar Client** and **standalone Minecraft instances** on Windows. It has two parts:

- **Aoko.exe**, a Rust and Tauri app that finds your game, injects the native bridge, and hosts the window, profiles, keybinds, and Discord Rich Presence; and
- a **C++ JNI bridge** that attaches to the JVM, reads game state, and draws the in-game overlay through OpenGL or Vulkan.

The two talk over TCP on `127.0.0.1:25590`.

## Supported versions & environments

aoko supports both **Lunar Client** and **standalone Minecraft instances** across four major version branches:

| Version | Bridge | Submodules / Environment | Status |
| :--- | :--- | :--- | :--- |
| **1.8.9** | `bridge.dll` (legacy) | Standalone Forge, OptiFine & Lunar | Supported |
| **1.21.x** | `bridge_261.dll` | Standalone Fabric (Yarn Mappings) & Lunar | Supported |
| **26.1** | `bridge_261.dll` | Standalone Fabric (Mojmap) & Lunar | Supported |
| **26.2** | `bridge_261.dll` | Standalone Fabric (OpenGL & Vulkan auto-detect) & Lunar | Supported |
| **26.3** | `bridge_261.dll` | Standalone Fabric (OpenGL & Vulkan auto-detect, SDL3 windowing) & Lunar | Supported |

Some modules are version-gated. For example, **Triggerbot**, **AutoTotem**, and **Vulkan overlay rendering** are available on modern versions (1.21.x / 26.1 / 26.2 / 26.3). Each module page details its version support.

## Requirements

- Windows 10/11 x64
- Lunar Client or a standalone Minecraft client (1.8.9 Forge, modern Fabric)
- The WebView2 runtime, which Windows 10/11 already includes. Without it the window opens empty.
- Nothing else to install. Keep every file from the download in one folder: `Aoko.exe`, `WebView2Loader.dll`, `bridge.dll`, `bridge_261.dll`, and `Manrope-Medium.ttf`.
- To build from source you need Rust 1.100, Node 22, MinGW-w64, and the JDK 17 headers.

## Quick start

1. Start Lunar Client or Minecraft and join a world.
2. Run `Aoko.exe`.
3. Click **Connect** at the top right. With one game running it connects on its own; with none, or several, it asks which window to use.
4. Switch modules on in the list, and set the keys with each module's **Bind** button.

:::tip
Connect while you are already in a world, so that every module starts correctly.
:::

:::caution
Use at your own risk. aoko is not affiliated with Mojang, Microsoft, or Lunar Client, and is provided for educational purposes only.
:::
