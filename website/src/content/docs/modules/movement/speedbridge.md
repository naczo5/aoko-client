---
title: SpeedBridge
description: Edge-sneak bridging assist with timing and condition gates.
---

*SpeedBridge* assists with bridging by automating the sneak-at-the-edge technique, gated by conditions so it only engages when you are actually bridging.

## Version support

1.8.9 · 26.1 · 26.2 · 26.3

## Settings

| Setting | Description | Range / Default |
| ------- | ----------- | --------------- |
| Block only | Only engage while you are holding a placeable block. | On |
| Delay | Edge look-ahead. Lower values sneak later (about 0.09 blocks ahead), higher values earlier (about 0.45 blocks ahead). | `20`–`250` / `85` |
| Holding sneak only | Only engage while you are holding the sneak key. | On |
| Looking down only | Only engage while you are looking downward (as you do when bridging). | On |

## Usage notes

- The condition gates (**Block only**, **Holding sneak only**, **Looking down only**) keep the assist from triggering during normal movement.
- **Delay** maps linearly onto how far ahead of the edge the sneak is pressed, not onto milliseconds. The probe is per-axis, so diagonal bridging sneaks slightly earlier.
- SpeedBridge writes the sneak key binding and leaves the packet to vanilla. It does not release a sneaking player while airborne.

:::tip
The default gates are conservative on purpose. If the assist feels like it isn't engaging, relax one gate at a time rather than disabling all of them.
:::
