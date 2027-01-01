---
title: Base Finder
description: Scans loaded chunks for player-built bases, clusters storage, filters natural structures, and marks finds with beacons, tracers, and a HUD list.
---

*Base Finder* scans loaded chunks for storage block entities, non-block-entity clues, and optional underground 1×2 corridors, scores and clusters nearby signals into unified sites, remembers discovered locations across sessions per server and dimension, and filters out common natural structures.

## Version support

1.8.9 · 26.1 · 26.2 · 26.3.

## Settings

| Setting | Description | Range / Default |
| ------- | ----------- | --------------- |
| Scan range | Radius around the player scanned for storage and workstation blocks. | `2`–`16` chunks / `8` |
| Min score | Weighted score threshold to report a cluster (beacons `8`, shulkers `6`, enchanting tables and chest/hopper minecarts `3`, trapped chests/hoppers/brewing stands/beds/armor stands `2`, chests/barrels/furnaces/dispensers/droppers/crafters/item frames/ender chests `1`). Standalone ender-chest-only clusters are capped at `3`. Bonus: `+4` for `>= 5` villagers alongside storage, `+4`/`+6` for `>= 8`/`>= 20` tunnel blocks. | `2`–`100` / `6` |
| Min spawn distance | Ignores chunks closer than this horizontal distance from `(0, 0)`. | `0`–`20000` blocks / `0` |
| Filter natural structures | Suppresses dungeons (`spawner` + up to 2 chests), trial chambers (`trial_spawner`, `vault`), and small copper/tuff-supported rooms (`<= 6` storage blocks) unless a shulker box, beacon, minecart chest/hopper, enchanting table, brewing stand, bed, armor stand, furnace, `>= 8` chests, or `>= 8` tunnel blocks are present. | On |
| Beacon pillars & block highlights | Draws a 1×1 vertical beacon pillar at each site center, a floating summary pill, and close-range 3D highlights on detected containers and workstations (up to 32 per site within 96 blocks). | On |
| Tracers | Draws directional tracer lines to discovered sites and hides them once you arrive within 12 blocks. | On |
| HUD list | Displays the draggable Base Finder panel (`basefinder` in HUD Editor) with tier colors, directional arrows, coordinates, scores, and distances. | On |
| Toast alerts | Pushes an in-game notification when a new base is found or upgrades to a higher tier. | On |
| Save finds to CSV | Appends newly discovered bases and block counts to `basefinder_finds.csv` beside the bridge log. | Off |
| Entity clues | Scans loaded chest minecarts, hopper minecarts, item frames, armor stands, and villagers (villagers only add a trading-hall bonus to chunks that already hold storage, entities, or tunnels). | On |
| Underground tunnel scan | Scans 1 chunk per cycle (range capped at `6` chunks, 30 s per-chunk cooldown) for underground 1×2 corridors (`Y=6..49` on 1.8.9, `bottomY+4..bottomY+47` on 26.x). Torches, rails, ladders, carpets, and signs count as passable. Higher JNI read cost than block-entity scanning. | Off |
| Remember across sessions | Saves and reloads discovered chunks per server/singleplayer world and dimension in `basefinder_cache.json` beside the bridge log without firing duplicate alerts or CSV rows. | On |
| Redstone & amethyst clues | Palette-gated section scan (26.x) for pistons, observers, redstone components, crafted beehives, honey-bearing bee nests, and mature amethyst heat peaks (with immature-bud veto, empty-band fallback in `Y=-16..30`, and `DonutFolia` palette-only mode). | On |
| Light anomaly scan | Reads block-light nibble arrays (26.x, `Y=-58..30`) for air or amethyst-cluster cells at block light `0` directly beside an open cell at light `4` (with no neighbor `> 4`). | On |
| Growth-length clues | Optional activity clues (26.x) for long kelp (`>= 16`), vines (`>= 16`), cave vines (`>= 20`), bamboo (`>= 14`), cocoa, and immature amethyst formations. | Off |
| Live highlights & inspect card | Draws up to `2,048` category-colored outlines within `128` blocks (26.x) and shows a crosshair inspect card summarizing the target and grouped counts of objects within `12` blocks. | On |
| Auto-RTP cycle | Opt-in: sends `/rtp` on the Minecraft client thread after an initial settle and teleport-load window. Pauses while a screen is open and stops immediately on taking damage or finding any new base outside the initial baseline. | Off |
| Auto-RTP delay | Minimum seconds between `/rtp` commands. | `10`–`120` s / `20` |

## Usage notes

- Discovered chunks stay remembered up to 512 chunks (spawn-filtered, natural-flagged, and lowest-score chunks are evicted first). Opening inventory or other screens does not clear remembered finds.
- When *Remember across sessions* is enabled, cache writes are debounced to at most once every 5 seconds and flushed atomically on world switch or disconnect only when chunk data actually changed.
- Adjacent chunks within Chebyshev distance 2 merge into one base site with a weighted centroid and combined score.
- Rescanning a loaded chunk clears only that observation layer (block entities, entities, section signals, light anomalies, or tunnels); other layers on the same chunk are preserved until rescanned.
- Live object highlights and the crosshair inspect card stay in memory only (not written to `basefinder_cache.json`).
- Unloaded chunks (`EmptyChunk` / `EmptyLevelChunk` / Fabric Intermediary `net.minecraft.class_2812`) never overwrite remembered bases.
- Beds are tracked on 26.x where they are block entities; 1.8.9 tracks tile-entity containers and workstations (`chest`, `trapped_chest`, `ender_chest`, `furnace`, `hopper`, `dispenser`, `dropper`, `brewing_stand`, `beacon`, `enchanting_table`, and `spawner`).
- Auto-RTP detects damage via `hurtTime` on 1.8.9 and health drops on modern versions; verify `/rtp` is allowed on your server before enabling it.
