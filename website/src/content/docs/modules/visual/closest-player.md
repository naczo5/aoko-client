---
title: Closest Player
description: On-screen panel tracking the nearest player's direction, distance, and gear.
---

*Closest Player* shows an on-screen panel tracking the nearest player's direction, exact distance, and equipment.

## Version support

1.8.9 · 26.1 · 26.2 · 26.3

## Usage notes

- The panel surfaces the closest player's direction relative to you, their precise distance, and visible gear.
- It pairs well with [Nametags](/aoko-client/modules/visual/nametags/) for situational awareness.
- The panel can be repositioned with the [HUD Editor](/aoko-client/modules/visual/hud-editor/).

## Target mode

Choose a **Target mode** in **Render → Closest Player**.

- **Nearest** follows the closest player and is the default.
- **Last attacked** keeps the player you attacked on screen for up to three seconds.
- **Crosshair** shows the player you are pointing at.

The last two modes hide the panel when there is no matching player. When health is visible, the amber part of the bar shows recent damage. **Show portrait** adds a pixel face generated locally from the player's name. It does not use the player's skin.
