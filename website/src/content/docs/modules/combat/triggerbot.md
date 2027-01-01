---
title: Triggerbot
description: Attacks automatically when an entity is under your crosshair and the attack cooldown is ready.
---

*Triggerbot* automatically left-clicks when an entity is under your crosshair and the attack cooldown has recovered. It uses the bridge's attack-cooldown state to time hits and adds randomized reaction delays.

## Version support

26.1 · 26.2 · 26.3. Not available on 1.8.9.

## Settings

| Setting | Description | Range / Default |
| ------- | ----------- | --------------- |
| Only on crosshair | Only fire when an entity is actually under the crosshair. | On |
| Only if can attack | Only fire when a valid, attackable target is in range. | On |
| Cooldown threshold | Minimum attack-cooldown recovery (%) required before firing. Higher values wait for a fuller charge. | `1`–`100` / `92` |
| Hit chance | Probability (%) that any given ready opportunity actually fires. | `1`–`100` / `100` |
| Require click | Only operate while you are physically holding the left mouse button. | On |

## Usage notes

- Triggerbot pauses whenever the OS cursor is visible (which covers an open GUI), while breaking a block, and when the bridge state is stale.
- Timing combines the server-reported cooldown with a locally predicted cooldown, plus a randomized human-like reaction delay before each click.
- **Hit chance** below 100% randomly skips some opportunities for a less robotic pattern.

:::caution
Auto-attacking on cooldown is detectable. Keep **Require click** on so it only acts while you are genuinely fighting, and consider lowering **Hit chance**.
:::

## Attack strength and timing

| Setting | Description | Range / Default |
| ------- | ----------- | --------------- |
| Wait for full attack strength | Adds a fifth gate on the attack-strength scale reported by the bridge. | Off |
| Minimum attack strength | Scale required when **Wait for full attack strength** is on. | `10`–`100` % / `90` |
| Only attack while falling | Fires only while falling (`fallDistance > 0`), off the ground, and at least 91% attack strength. | Off |
| Reaction jitter | Extra reaction time drawn once per target acquisition. Widens reaction spread on the first shot without altering the pause between hits. | `0`–`250` ms / `0` |

### Behavior notes

- **Only attack while falling** keeps the reaction timer active when the crit window closes instead of restarting it each time you land.
- **Only attack while falling** checks three of the vanilla crit conditions: falling, off the ground, and attack strength. Water, climbables, blindness, and being a passenger are not checked.
- The bridge publishes state every 5 ms while Triggerbot is enabled, so Triggerbot yields quickly when Block In or another active combat owner holds the attack/use action.
