---
title: Getting started
description: Download the free injectable Aoko client for Windows or Linux, check 1.8.9 and 26.1–26.4.1 compatibility, and connect to OneClient, Lunar Client, Forge or Fabric.
head:
  - tag: title
    content: Getting started with Aoko | Minecraft Client Setup
---

Aoko is a free, open-source injectable Minecraft utility client for Windows and Linux. [Download Aoko on GitHub](https://github.com/naczo5/aoko-client/releases).

The desktop app manages profiles and keybinds. A native bridge draws the in-game overlay and sends game state to the app over TCP on `127.0.0.1:25590`.

## Compatibility

Aoko supports Minecraft 1.8.9 and 26.1–26.4.1 and is tested on [OneClient](https://github.com/Polyfrost/OneLauncher). Compatibility with other launchers depends on the Minecraft version and loader.

| Version | Bridge | Standalone loader |
| :--- | :--- | :--- |
| **1.8.9** | `bridge.dll` (legacy) | Forge, OptiFine, or Ornithe with Calamus gen2 mappings |
| **26.1** | `bridge_261.dll` | Fabric (Mojmap) |
| **26.2** | `bridge_261.dll` | Fabric (OpenGL and Vulkan auto-detect) |
| **26.3** | `bridge_261.dll` | Fabric (OpenGL and Vulkan auto-detect, SDL3 windowing) |
| **26.4.1** | `bridge_261.dll` | Fabric (OpenGL and Vulkan auto-detect, SDL3 windowing) |

Both bridges detect OpenGL or Vulkan when the game presents frames. This also applies to clients that offer Vulkan on 1.8.9 or 26.x. Restart the game when switching renderers.

On OneClient, 1.8.9 uses Ornithe with Calamus gen2 mappings and modern versions use Fabric. The 1.8.9 bridge translates the Calamus gen2 names it needs.

Some modules are version-gated. For example, **Triggerbot**, **AutoTotem**, and **AutoMace** are available on modern versions (26.1 / 26.2 / 26.3 / 26.4.1). Each module page details its version support.

## Requirements

- Windows 10/11 x64 or Linux `x86_64`
- A supported Minecraft version and loader

## Quick start

1. Download the archive for your operating system from [GitHub Releases](https://github.com/naczo5/aoko-client/releases).
2. Extract the package for your system and keep all the files together. On Windows, keep `Aoko.exe`, `bridge.dll` and `bridge_261.dll` in the same folder.
3. Start Minecraft and join a world.
4. Run `Aoko.exe` on Windows or `./Aoko` on Linux.
5. Select **Connect** at the top right and choose your game window if prompted.
6. Switch modules on in the list, and set the keys with each module's **Bind** button.

For setup help, open a support ticket on the [Aoko Discord](https://discord.gg/zuPveAbGmV).

:::tip
Connect while you are already in a world, so that every module starts correctly.
:::

:::caution
Use at your own risk. aoko is not affiliated with Mojang, Microsoft, Polyfrost, or Lunar Client, and is provided for educational purposes only.
:::

---

## Linux

Aoko runs on 64-bit Linux (`x86_64`) with native Wayland support on Hyprland and KDE Plasma, plus X11/XWayland fallback for stock Minecraft 1.8.9 (LWJGL 2).

### Run

1. Keep `Aoko`, `bridge.so`, and `bridge_261.so` in the same directory. Run Aoko and Minecraft as the same user.
2. Start Minecraft normally (OpenGL or Vulkan).
3. At the title screen, run `./Aoko`, open the target picker, and choose **Connect**. Aoko injects the matching bridge at runtime via `ptrace` + `dlopen` and connects over `127.0.0.1:25590`.

### Permissions

- **Runtime injection (`ptrace`):** On systems with Yama `ptrace_scope=1`, grant `CAP_SYS_PTRACE` to the binary (`sudo setcap cap_sys_ptrace+ep /path/to/Aoko`) or allow same-user ptrace (`echo 0 | sudo tee /proc/sys/kernel/yama/ptrace_scope`).
- **Input (`evdev` + `uinput`):** Add your user to the `input` group and grant write access to `/dev/uinput` via udev. Without read access to `/dev/input/event*` on Wayland, AutoClicker and keybinds stay parked (`pointer_state_sampling is false` in `aoko.log`). Avoid running Aoko or Minecraft as root.
- **Containers on Wayland:** Chest Stealer and Refill dispatch validated client-thread slot clicks over the bridge on Wayland instead of moving the OS cursor.
- **Verification scope:** Automated smoke tests verify runtime `ptrace` + `dlopen` injection for OpenGL on native Wayland (Weston) and LWJGL 2 (Xvfb). Live Vulkan swapchain presentation, Hyprland, KDE Plasma, and physical `evdev`/`uinput` interactions require live desktop validation.
