---
title: Chest Stealer
description: Quickly transfers items out of an open chest using the external cursor.
---

*Chest Stealer* empties an open chest/container by moving the external cursor over each slot and shift-clicking, with a configurable per-slot delay.

## Version support

1.8.9 · 26.1 · 26.2 · 26.3

## Settings

| Setting | Description | Range / Default |
| ------- | ----------- | --------------- |
| Delay | Delay between slot interactions (milliseconds). | `50`–`500` / `120` |
| Title check | Prevents stealing if the container title matches known menu keywords (e.g. shop, selector, lobby). | Toggle / `On` |
| Custom item check | Prevents stealing if over 50% of container items have custom display names (common in server GUI menus). | Toggle / `On` |
| Physical chest check | Requires an actual physical chest block near the player (within 6.5 blocks), preventing interaction with virtual or remote server GUIs. | Toggle / `On` |

## Usage notes

- The bridge reports the open container's slot layout and screen geometry; aoko drives the physical cursor over those slots.
- The three safety checks can be toggled independently:
  - **Title check** filters out GUIs whose title contains common shop or lobby keywords.
  - **Custom item check** detects GUIs using renamed items as clickable icons or buttons.
  - **Physical chest check** verifies that an actual chest block exists within 6.5 blocks. Disable this if playing on servers that open virtual storage via commands.
- The same three checks gate the autoclicker's **Click in chests** option, so shop menus, kit selectors, and other server GUIs are not clicked. With all three checks off, any chest-like GUI is allowed. On 26.x the checks cover chests, ender chests, barrels, shulker boxes, hoppers, and dispensers/droppers; hoppers and dispensers/droppers skip the physical chest check because they are not tracked as chest blocks.
- A higher **Delay** is slower but looks more human and is more reliable on laggy servers; a lower delay is faster but more obvious.
- Because it uses the real cursor, keep the Minecraft window focused and the chest GUI open while it runs.
- On 26.x the physical chest check stays fresh while a container screen is open: the bridge uses a throttled nearby block-state probe instead of touching the chunk block-entity map that the game thread mutates on screen transitions. On 1.8.9 it reads the world tile-entity list directly.

:::caution
Rapid, perfectly-timed slot clicks are easy to spot. Increase the **Delay** on servers that monitor inventory actions.
:::
