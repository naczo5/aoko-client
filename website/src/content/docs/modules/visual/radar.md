---
title: Radar
description: Top-down HUD panel showing nearby players relative to your facing direction.
---

*Radar* draws a compact top-down map of nearby players rotated to match your camera yaw. Your own position sits in the center facing up.

## Version support

1.8.9 · 26.1 · 26.2 · 26.3

## Settings

This module is a single toggle and can be bound to a key.

## Usage notes

- Displays players within 64 blocks on a rotated grid. Dots outside the square edge clamp to the border so off-edge players stay visible.
- Dots inside the closest 25% of the radius render in red. Farther dots use the active theme accent.
- The panel header shows the count of plotted players.
- Move and resize the panel in the [HUD Editor](/aoko-client/modules/visual/hud-editor/).
