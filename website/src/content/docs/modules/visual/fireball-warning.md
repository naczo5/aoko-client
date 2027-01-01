---
title: Fireball Warning
description: Warns when a nearby player holds a fireball, with box, arrow, and sound alerts.
---

*Fireball Warning* watches nearby players' held items and warns you when someone holds a fireball / fire charge.

## Version support

1.8.9 · 26.1 · 26.2 · 26.3

## Settings

| Setting | Description | Range / Default |
| ------- | ----------- | --------------- |
| Enable Fireball Warning | Toggles the warning overlay. | Toggle / `Off` |
| Box warning | Draws a box around the holder with their name and distance. | Toggle / `On` |
| Arrow warning | Renders a directional arrow pointing toward the holder. | Toggle / `On` |
| Sound warning | Plays an in-game note-block pling (client-side only, never a Windows ding). | Toggle / `On` |

## Usage notes

- Detection is read-only: it inspects held-item names, never swaps slots or sends packets.
- Works through the existing player overlay scan, so no extra range setting is needed.
- Keybindable from its page in the GUI.

## Box style

| Setting | Description | Default |
| ------- | ----------- | ------- |
| 3D box | Switches between a 2D screen-space box and a 3D world-space wireframe box when **Box warning** is enabled. | Off |

When **Box warning** is enabled, the active [module list](/aoko-client/modules/visual/module-list/) displays a `2D` or `3D` tag next to Fireball Warning.
