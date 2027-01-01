---
title: Trajectories
description: Draws the predicted flight path of the projectile you are holding.
---

*Trajectories* draws the arc and landing spot of the projectile in your main hand.

## Version support

1.8.9 · 26.1 · 26.2 · 26.3

## Usage notes

- Supports a drawn bow (the arc follows the current pull strength), snowballs, eggs, ender pearls, splash and lingering potions, and experience bottles.
- The path stops at the first solid block.
- The prediction ignores your own movement speed and entity hits, so it can drift while you are running.

In **Render**, a highlight travels along the projected path. A ripple marks the estimated impact point on the block face. Adjust **Glow** from 0 to 100% to change the light around the line. The default is 65%.
