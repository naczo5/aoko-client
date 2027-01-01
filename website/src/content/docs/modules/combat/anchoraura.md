---
title: Anchor Aura
description: Places, charges and detonates respawn anchors near enemy players.
---

> **Beta (Developer mode).** This module lives in the Beta tab of the external GUI. Enable **Developer mode** in Settings to show it.

Anchor Aura selects a nearby enemy player and a reachable respawn-anchor position, places the
anchor, charges it with glowstone, then detonates it with a non-glowstone hotbar item. Each
action waits for the live block state to confirm it before moving on, changes the held slot
through vanilla slot selection, waits at least two ticks before using the item, and restores the
original slot afterwards.

## Version support

Modern bridge only. 26.1 · 26.2 · 26.3. Not available on 1.8.9.

26.x uses the Yarn-first, Mojmap-fallback path; end-to-end anchor conformance on 26.3 remains untested here.

## Settings

| Setting | Description | Range / Default |
| ------- | ----------- | --------------- |
| Target range | Maximum distance from you to an enemy player target. | 1–16 / 10 blocks |
| Minimum damage | Minimum estimated anchor damage to the target; a lethal hit can pass this threshold. | 0–36 / 6 HP |
| Maximum self damage | Maximum estimated anchor damage to yourself. | 0–36 / 6 HP |
| Place range | Maximum distance from your eyes to the clicked support face. | 0–6 / 4.5 blocks |
| Break range | Maximum distance from your eyes to an existing anchor. | 0–6 / 4.5 blocks |
| Delay | Minimum ticks between actions and slot changes; a slot change always waits at least two ticks. | 0–20 / 2 ticks |
| Rotate | Aim at the support face for placement, or the anchor block's centre for charging and detonation. | On |
| Rotation mode | Silent keeps your camera still. Visible turns your view and restores it after the action; moving the mouse off target cancels and keeps your new aim. | Silent / Visible, default Silent |
| Max rotation | Maximum change in yaw and pitch per tick. | 1–180 / 180° |
| Anti-suicide | Refuse an action when estimated self damage reaches your health plus absorption. | On |

The module is off by default.

## Behaviour

- Only another living, non-spectator player is targeted.
- Respawn anchors explode everywhere except the Nether. On 26.x the module asks the
  game's `RESPAWN_ANCHOR_WORKS` environment attribute, so custom dimensions follow
  vanilla's rule. If that attribute is unavailable, it falls back to the vanilla
  Overworld and End only; the Nether, unknown dimensions and failed reads leave the
  module idle.
- Anchor blocks are found and verified through the live world state and their charge property.
- Placement cells must be air or replaceable, free of entities, and have a non-replaceable
  support face to click.
- Existing anchors take priority over placing a new one: charged anchors detonate, empty anchors
  charge first. An anchor that cannot be acted on with the current hotbar is skipped.
- Damage uses the shared AutoCrystal explosion and mitigation model with power 5 (`f = 10`), the
  game's seen-percent exposure, armour, toughness, Resistance, and enchantment protection
  (Protection and Blast Protection EPF). Reach is measured from the eyes
  to the clicked face. Damage uses the distance from the explosion centre to each entity's feet.
  Plausible cells are sorted toward the target (and away from right under your own feet) before
  spending the 16-pair exposure budget, and placement checks all reachable support faces for a
  clear line of sight.
- After each use the module waits for the game to show the anchor appearing, its charge count
  increasing, or the anchor disappearing or emptying. A timed-out cell, a rejected use, a raycast
  miss after rotation settles, or a cell that no longer matches the plan is dropped for five
  seconds; transient tick or mapping races are re-planned instead.
- Before detonation, it checks reach and recalculates self damage from your current position,
  health and equipment, including after a hotbar swap.
- The module pauses while a screen is open, the game is unfocused, a world transition is active,
  you are using an item or breaking a block, or another
  exclusive hotbar user (AutoRod, Throwpot, AutoHeal, AutoCrystal, AutoTotem, AutoTool) is active.
  A single-tick AutoTotem or AutoCrystal action yields only for that tick without cancelling a
  pending anchor confirmation or transaction. Persistent owners still cancel and restore cleanly.
  Those modules in turn yield while an AnchorAura slot transaction is pending.
- You can leave Kill Aura and Triggerbot enabled. Anchor Aura waits for an attack or block
  use to finish. Kill Aura yields during the rotation, action and slot restore. Check
  `bridge_261_debug.log` for the current pause reason.
- Silent waits for the movement hook to apply the requested look. Visible checks your view on
  the next tick. Moving the mouse off target cancels the attempt and keeps your new aim. Turn Rotate off to skip aiming.
- The worker checks for actions every 50 ms and uses the main hand for placement and interaction.

## Known limitations

Placement and dimension mapping failures fail closed by skipping actions. No live anticheat
conformance run is claimed.
