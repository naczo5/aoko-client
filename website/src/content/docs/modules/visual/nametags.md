---
title: Nametags
description: See player names, armor, health and held items above players.
---

**Nametags** shows armor points beside a diamond to the left of the player’s name and health beside a heart to the right. The held item gets a second line when available.

## Version support

1.8.9 · 26.1 · 26.2 · 26.3

## Settings

| Setting | Description | Default |
| ------- | ----------- | ------- |
| Show Health | Show health points. Low health appears in red. | On |
| Show Armor | Show available armor points. | On |
| Show Item | Include the held item when available. | On |
| Hide vanilla tags | Hide the game’s own nametags while Nametags is on. | Off |
| Scan Range | Look for players within 1 to 8 chunks. | 4 chunks |

## Preview and health display

- **Background Opacity** (`0`–`100%`, default `100%`) fades only the backdrop while keeping text and icons opaque.
- A live **Nametags** sample preview under **Render → Nametags** lets you adjust settings without a game connection.
- Uses scoreboard display health when available.
- Uses frame-synced `partialTicks` interpolation on 1.8.9 (replacing the older screen-space lag smoothing) and 50 ms linear interpolation between worker samples on 26.x.
