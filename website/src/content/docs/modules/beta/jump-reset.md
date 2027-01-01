---
title: Jump Reset
description: Jumps on the first tick of a hit to take less knockback.
---

*Jump Reset* presses your jump key when you take a hit while standing on the ground and holding the forward key. Jumping on that tick cancels part of the knockback.

## Version support

1.8.9 · 26.1 · 26.2 · 26.3

## Settings

- **Chance (%)**: how often a hit triggers the jump. 100 jumps on every hit.

## Usage notes

- Requires ground contact, a closed Minecraft screen and a released jump key. The forward key filter is on by default.
- Holds the jump key binding for 70 ms by default and preserves manual jump input on release.
- Works alongside Velocity and No Hurt Cam; No Hurt Cam waits until Jump Reset has seen the hit, and the hit sample runs before Velocity clears hurtTime.

## Timing and filters

- Displays the configured chance percentage (for example `80%`) inline in the active [module list](/aoko-client/modules/visual/module-list/).
- **Reaction delay** (`0–10 ticks`): wait before pressing jump after the hurt edge.
- **Randomize** (default on): adds 0–2 ticks to a non-zero reaction delay and jitters hold length by 0–20 ms, with occasional 10–30 ms longer holds. Zero reaction delay still jumps on the hit tick.
- **Hold length** (`20–500 ms`, default `70 ms`): how long the synthetic jump key stays pressed; at least one client tick must observe it before release.
- **Cooldown** (`0–40 ticks`): minimum time between completed jump resets.
- **Require forward** (default on): checks the bound forward key physically rather than raw `W`, so rebinding works and typing elsewhere does not count.
- **Require sprinting**, **Players only**, **Require weapon**, and **Require mouse down**: optional trigger filters.
- **Only on upward knockback** (default on): waits briefly for upward knockback and ignores damage such as fall, fire, or poison; fails open if the motion mapping is unavailable.
- Always-on safety guards for focused window, alive/dead, world transitions, flying/climbing/riding, and water/lava; restore is bounded and preserves manual jump input, ownership conflicts report a status, and modern No Hurt Cam now waits for Jump Reset just like 1.8.9.
