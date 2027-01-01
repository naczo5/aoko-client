---
title: Block ESP
description: Highlights configurable block types through walls, with boxes, tracers, and a HUD list.
---

*Block ESP* highlights chosen block types through walls. You pick which blocks to search for, and aoko draws boxes and/or tracers to nearby matches and lists them on a HUD panel.

## Version support

1.8.9 · 26.1 · 26.2 · 26.3

## Settings

| Setting | Description | Range / Default |
| ------- | ----------- | --------------- |
| Boxes | Marks each matching block with corners and a light tint. Small markers use a single outline. | On |
| Tracers | Draws lines toward matching blocks. | Off |
| HUD list | Shows a HUD panel listing found blocks. | On |
| Max count | Maximum number of blocks highlighted at once. | `1`–`512` / `64` |
| Range | Search radius in chunks/blocks around you. | `1`–`8` / `4` |
| Blocks | The set of block types to search for (configurable target list). | Default preset |

## Usage notes

- The **Blocks** list defines which block registry IDs are highlighted; it ships with a default preset and is fully editable.
- **Range** trades coverage for performance. A larger range scans more area but requires more frame time.
- **Max count** caps how many matches render so dense areas stay readable.
- The block list HUD panel can be moved with the [HUD Editor](/aoko-client/modules/visual/hud-editor/).

:::caution
This acts as a targeted X-ray for selected block types. Expect it to be prohibited on public servers.
:::

## Box style

| Setting | Description | Default |
| ------- | ----------- | ------- |
| 3D boxes | Switches between 2D screen-space boxes and 3D world-space wireframe boxes when **Boxes** is enabled. | Off |

When **Boxes** is enabled, the active [module list](/aoko-client/modules/visual/module-list/) displays a `2D` or `3D` tag next to Block ESP.
