---
title: Freecam
description: Detaches the camera to scout freely while keeping your player stationary.
---

*Freecam* detaches your camera from your player so you can fly around and inspect the area while your real character stays put. Uses native JVMTI hooks on the game camera and input handling.

## Version support

1.8.9 · 26.1 · 26.2 · 26.3 (including 26.3 `Camera.alignWithEntity` and SDL3 input).

## Settings

| Setting | Description | Range / Default |
| ------- | ----------- | --------------- |
| Speed | Flight speed multiplier (`1.0x` = 10 blocks/s). Hold sprint for `2x`. | `0.2`–`5.0` / `1.0x` |
| Stay sneaking | Keeps your player crouched if you enter Freecam while sneaking. | On |
| Disable on damage | Snaps back to your body when you take damage. | On |
| Allow interacting | Allows game clicks and native combat/tool modules while in Freecam. Does not pause external AutoClicker, Aim Assist, or Triggerbot. | Off |
| Show body marker | Draws a 3D box and distance label (`BODY <n>m`) at your real player position once you move away from it. | On |

## Usage notes

- Exits automatically on death, world change, or unmapped state, and on damage when **Disable on damage** is on.
- The active [module list](/aoko-client/modules/visual/module-list/) displays your current speed multiplier (for example `1.0x`).
- Move with your normal movement keys plus jump/sneak for vertical flight. Opening chat or another screen pauses camera movement until you close it.
