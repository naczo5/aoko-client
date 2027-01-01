---
title: Pointers
description: Off-center directional arrows around the crosshair pointing toward nearby players.
---

*Pointers* places small directional triangles on a ring around your crosshair to show the horizontal bearing of nearby players outside your forward cone.

## Version support

1.8.9 · 26.1 · 26.2 · 26.3

## Settings

This module is a single toggle and can be bound to a key.

## Usage notes

- Tracks players within 64 blocks and skips anyone already within 32° of your crosshair direction.
- Arrow color reflects distance: red inside 25% of range, amber inside 55%, and the active theme accent farther out.
- Uses the same player overlay scan as Radar and Player ESP, so no extra range setting is required.
