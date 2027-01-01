# Aoko on Linux

This build targets 64-bit Linux (x86_64) with full native Wayland support on
Hyprland and KDE Plasma, plus X11/XWayland fallback for stock Minecraft 1.8.9
(LWJGL 2). No `-javaagent`, ASM JARs, or compositor plugins are required.

## Run

1. Keep `Aoko`, `bridge.so` and `bridge_261.so` in the same directory. Run Aoko
   and Minecraft as the same user.
2. Start Minecraft normally (OpenGL or Vulkan).
3. At the title screen, run `./Aoko`, open the target picker, and choose
   **Connect**. Aoko injects the matching bridge (`bridge.so` for 1.8.9,
   `bridge_261.so` for 1.21 / 26.x) at runtime via `ptrace` + `dlopen` and
   attaches to its loopback listener on `127.0.0.1:25590`.

## Permissions

- **Runtime injection (`ptrace`):** Linux distributions with Yama
  `ptrace_scope=1` block attaching to sibling processes by default. Either grant
  the binary `CAP_SYS_PTRACE`:
  ```sh
  sudo setcap cap_sys_ptrace+ep /path/to/Aoko
  ```
  or allow same-user ptrace:
  ```sh
  echo 0 | sudo tee /proc/sys/kernel/yama/ptrace_scope
  ```
- **Input (`evdev` + `uinput`):** Keybinds and physical button holds read
  `/dev/input/event*` (including laptop touchpads that expose `BTN_LEFT`);
  synthetic clicks, keys and relative movement write `/dev/uinput`. Add your
  user to the `input` group and ensure a udev rule grants write access to
  `/dev/uinput`. On Wayland (or without X11 `XQueryPointer`), without read access
  to `/dev/input/event*`, `aoko.log` reports
  `CapabilityReport::pointer_state_sampling is false` and AutoClicker/keybinds
  stay parked. Avoid running Aoko or Minecraft as root.

## How Wayland parity works

- **In-process hooks (no Java agent):** Both bridges use an `hde64`-backed
  x86_64 inline hook engine with ±2 GiB relay stubs to hook
  `glfwSwapBuffers` / `glfwWindowShouldClose` / `glfwGetFramebufferSize`,
  `SDL_GL_SwapWindow` / `SDL_GetWindowFlags`, `glXSwapBuffers`,
  `eglSwapBuffers`, `glFogf` (1.8.9 AntiDebuff blindness-fog suppression), and
  Vulkan `vkQueuePresentKHR` dispatch trampolines when Vulkan is loaded.
- **Window state:** Focus, cursor capture, viewport pixels and key state are
  read directly from GLFW, SDL3, or X11/GLX inside the game process, so KDE
  Plasma and Hyprland use the exact same code path.
- **Container modules on Wayland:** When global window coordinates are not
  available (`SessionKind::Wayland`), Chest Stealer and Refill dispatch
  validated client-thread slot clicks directly over the bridge (`windowClick`
  on 1.8.9, `handleContainerInput` via `SessionSwitcher.drainClientActions` on
  1.21 / 26.x). Windows and X11 keep their OS cursor-move path.
- **Right-click fallback:** Bridge-side `rightClickInput()` requests (used by
  BlockIn, AutoRod, and ThrowPot) are forwarded over loopback as
  `hostAction: rightClick` and executed through the host's foreground-gated
  `uinput` backend.
- **1.8.9 note:** Stock Minecraft 1.8.9 uses LWJGL 2 (X11 only upstream), so
  the game runs under XWayland inside Hyprland/KDE. Aoko's own GUI stays native
  Wayland.
- **Verification scope:** Automated smoke tests verify runtime `ptrace` +
  `dlopen` injection for OpenGL on native Wayland (Weston) and LWJGL 2 (Xvfb).
  Live Vulkan swapchain presentation, Hyprland, KDE Plasma, and physical
  `evdev`/`uinput` interactions need live desktop validation.

## Build from the repository root

Install the pinned Rust toolchain, Node 22, npm, JDK 17 or 21, CMake 3.24+,
a C/C++11 compiler, GTK 3, WebKitGTK 4.1, librsvg, pkg-config, and OpenGL /
EGL / Vulkan development headers.

```sh
npm --prefix ui ci
scripts/package-linux.sh
```

Output is staged to `dist/Aoko-Linux/`. Use `scripts/package-linux.sh debug`
for a debug build with embedded UI, or `McInjector/build_linux.sh` to build
only `bridge.so` and `bridge_261.so`.

## Repeatable Wayland smoke test

Close any game using port 25590. Set `CLASSPATH` to LWJGL core, OpenGL and GLFW
JARs and their Linux natives, `AOKO_TEST_GLFW` to a Wayland-enabled
`libglfw.so.3`, and `AOKO_TEST_BRIDGE` to the built `bridge_261.so`. Focus the
test window and run:

```sh
cargo test -p aoko-platform --test wayland -- --ignored
```
