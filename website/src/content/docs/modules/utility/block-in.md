---
title: Block In
description: Builds a two-block cover around the player from a hotbar block, then restores the previous slot.
---

*Block In* surrounds your current position with a roof (when a support is reachable) and four two-block walls using cover blocks from your hotbar. It places through the game's normal right-click path, turns your view visibly toward each exposed face instead of using silent rotations (direct below `100` ms, stepped at `100` ms and above), and restores your previous hotbar slot and look when it finishes or aborts.

## Version support

1.8.9 · 26.1 · 26.2 · 26.3

## Settings

| Setting | Description | Range / Default |
| ------- | ----------- | --------------- |
| Block In | Enables the module so the Action key can start a cover run. | Toggle / `Off` |
| Action key | Triggers one cover run while Block In is enabled. Pressing it again cancels an active or pending run. | Unbound by default |
| Place delay | Time between placements. Minimum `0` ms; values below four ticks (`200` ms) clear the local right-click cooldown. | `0`–`1000` ms / `200` ms |

## Usage notes

- Enable Block In, bind **Action key**, and press it while standing still in a world with at least one usable block in your hotbar. If the held slot already holds a usable block it is kept; otherwise the lowest usable hotbar slot is selected and restored afterward.
- The planner runs a roof pass first when a solid support is reachable around you, then builds the four cardinal wall columns (feet then head level) in perimeter order starting with your facing quadrant. A target must be air or replaceable, must not collide with the player or another entity, and must be within vanilla 4.5-block reach.
- Every target is checked with a voxel ray from your eye to the planned support face; hidden or occluded faces are skipped before any look change or click.
- Thin or utility block forms such as ladders, torches, doors, panes, slabs, stairs, plants and fences are skipped when choosing a cover block.
- Visible rotation and settle pacing scale with **Place delay**: below `100` ms it turns directly with zero extra idle settle ticks (so a placement can share its tick with a rotation delta) and restores look immediately; from `100`–`199` ms it steps up to `90°`/tick with a 1-tick settle; at `200` ms and above it keeps smooth capped steps and a 2-tick settle. Aiming overlaps the hotbar select wait, the post-use delay (once the previous block confirms or the 1-tick hold expires), and roof jump ascent/descent.
- Before each right-click, Block In checks the game's actual crosshair hit result (re-polled on the 5 ms worker interval while waiting for the client crosshair to catch up): the block position and face must match the planned support face, otherwise the aim point is retried rather than clicking a stale sampled ray. After each click, it holds the current look and slot for one grace tick if the placed block is not solid yet so a queued click lands on the intended target.
- Pressing **Action key** a second time cancels a pending or active run and restores your slot and look cleanly.
- The run also aborts safely on module disable, an open GUI, a world transition, lost window focus, player movement away from the starting position, or a manual hotbar change. Auto Rod, Throwpot, AutoHeal, AutoTool and FastPlace yield while Block In owns the hotbar and use-item resources (plus AutoCrystal, AutoTotem and AutoMace on modern bridges). Block In waits up to 3 seconds for another live owner or Kill Aura auto-block to clear, then times out cleanly; enabling Kill Aura or Triggerbot itself is not treated as a conflict. While Block In is active, Kill Aura yields in both bridges and Triggerbot yields through the bridge's `blockInActive` state.
- If you turn the camera during the run, camera restoration is skipped so your new aim is kept.
