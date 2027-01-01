---
title: PixelParty Assist
description: Helps reach the correct block in the PixelParty minigame via auto-look and auto-walk.
---

*PixelParty Assist* helps you reach the correct safe block during the PixelParty minigame. The bridge locates the target block and reports the yaw delta and distance; aoko can then steer your view and walk you toward it.

## Version support

1.8.9 · 26.1 · 26.2 · 26.3

## Settings

| Setting | Description | Range / Default |
| ------- | ----------- | --------------- |
| Scan radius | How far (in blocks) the bridge searches for the target block. | `8`–`48` / `28` |
| Auto look | Steers your view toward the target block using mouse movement. | Off |
| Auto walk | Walks (and jumps when needed) toward the target block. | Off |

## Usage notes

- **Auto look** steers your view toward the target block using relative mouse movement, once per bridge state frame. Both bridges publish the game's `mouseSensitivity`, and the steering counts are scaled by the vanilla sensitivity curve, so non-default sensitivity tracks the same turn instead of overshooting or falling short. The bridge scans the floor every 50 ms on both versions and publishes fast state while auto-look/auto-walk is active.
- **Auto walk** drives the `W`/jump keys and uses that same steering to stay aligned. The keys follow the bridge state and release on every exit path. Scan cadence is shared by 1.8.9 and modern.
- When the target is briefly lost (for example mid-jump), the assist coasts on the last known position for a short grace window so movement doesn't stutter.
- Walking stops automatically once you are close enough to the target block, switching to fine alignment.
- Both helpers pause for menus that own the cursor, the chat screen, a stale bridge state, or an unfocused Minecraft window.
- If **Sprint** is also enabled it sees the synthetic forward key and may start sprinting; turn Sprint off if you want the assist to control walking speed alone.

:::tip
Enable **Auto look** alone first to get a feel for the steering before turning on **Auto walk**.
:::
