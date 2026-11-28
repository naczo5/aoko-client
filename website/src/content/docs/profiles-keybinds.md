---
title: Profiles & keybinds
description: How aoko stores configs and how per-module keybinds work.
---

## Profiles & configs

aoko saves your full module configuration, including toggles, sliders, and active theme, as JSON config files.

- Configs live in `%AppData%\Aoko\profiles\`. Save, load, and delete them under **Settings**, Configs.
- Each saved config is a `*.json` file named after the config.
- A hidden internal `config.json` slot auto-saves your live working state on close and restores it on launch, so your settings persist between sessions even without manually saving.
- Profiles from older builds stored under the legacy folder are migrated automatically the first time aoko runs.

Saving a config captures the current state of aoko (CPS values, enabled modules, ESP targets, HUD layout, theme, keybinds, and more).

## Keybinds

Every module can be bound to a key with the **Bind** button at the top of its page. Click it, then press a key or a mouse side button. `Esc` clears the bind. Bindings are stored per config in the `moduleKeys` map.

- Keybinds are **unbound by default**.
- Bindable actions include: autoclicker, right-click, aim assist, triggerbot, auto rod, autotool, speedbridge, GTB helper, PixelParty assist, nametags, closest player, fight status, chest ESP, chest stealer, block ESP, bedplates, reach, velocity, autototem, HUD editor, and **panic**.
- A key toggles its module on/off while the Minecraft window is focused.

:::tip
Bind **Panic** to a key you can reach instantly. It disables every module and closes the client in one keypress. See the [Panic](/aoko-client/panic/) page.
:::
