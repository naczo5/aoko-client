---
title: Auto Rod
description: Cast once per press and control how long the rod stays out.
---

Enable **Auto Rod**, set its **Action key**, then aim and press once. Auto Rod selects a rod, waits for Minecraft to register the switch, right-clicks once and returns to your previous slot. Custom hotbar binds work.

## Version support

1.8.9 · 26.1 · 26.2 · 26.3 · 26.4.1.

## Binds

The module **Bind** toggles Auto Rod. The separate **Action key** casts while Auto Rod is enabled. Both start unbound. The action accepts keyboard keys, mouse buttons and X1/X2. Pick a key that is free of general module binds.

Release the action key before casting again. Pressing again while a non-hold cast is already out retracts it immediately instead of waiting for the remaining delay. Presses during selection, restoration, in menus or while Minecraft is out of focus do not queue another cast.

## Settings

One client tick takes about 50 ms.

| Setting | What it does | Default |
| --- | --- | --- |
| Slot mode | Auto finds the first rod in your hotbar. Slots 1–9 always use that slot. | Auto |
| Verify forced slot contains a fishing rod | Turn this off only if you want to right-click whatever occupies the forced slot. | On |
| Extension delay | Keeps the rod out for 1–40 ticks after use. | 4 ticks |
| Hold action bind to extend cast | Keeps the rod selected until release, with a minimum of one tick after use. | Off |

## Cast and return settings

| Setting | What it does | Default |
| --- | --- | --- |
| Auto slot priority | Rod first falls back to snowballs or eggs. Throwables first prefers either and falls back to a rod. Each group uses its first matching slot. | Rod only |
| Cast delay | Waits 2–10 ticks between selecting the item and using it. | 2 ticks |
| Extra random delay | Adds 0 to the chosen number of ticks independently to the cast delay and timed rod extension. The extension stays within 40 ticks. | 0 ticks |
| Estimate rod travel time | Estimates flight time to the nearest player along your aim within 12 blocks. Uses Extension delay if there is no match. | Off |
| Release on hit or miss | Retracts early once the bobber hooks an entity, lands, or disappears after spawning, within the configured or estimated extension delay (up to 40 ticks). Falls back to timed delay if bobber state is unavailable. | Off |
| Skip when aiming at an entity | Checks the crosshair before selecting a slot and again before use. | Off |
| Return to best weapon | After a successful click, selects the best weapon in your hotbar. Falls back to the original slot. | Off |

**For manual timing**, turn on hold mode. It takes precedence over estimated and fixed timing. Snowballs and eggs in Auto mode always return after one tick, even when held.

**For distance-based timing**, leave hold mode off and enable **Estimate rod travel time**. Aim yourself and lead moving players. The estimate uses your aim, launch angle and air drag. It cannot confirm a hit or account for obstacles.

If you start with the rod selected, Auto Rod briefly selects the next available slot without a rod to retract the line, then returns to the rod. Keep at least one hotbar slot free of rods for this to work. Choosing another slot yourself cancels the automatic return. A lost release times out after 10 seconds on 1.8.9 or 15 seconds on modern versions.

### Sharing an action key with Throwpot

If only one module has a usable item, that module runs. If both qualify, Auto Rod takes priority and shows a warning. If neither qualifies, the press is dropped with one warning. Auto Rod uses your slot priority when checking for a usable item.
