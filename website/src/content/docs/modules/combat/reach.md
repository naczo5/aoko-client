---
title: Reach
description: Extends your attack range with a configurable distance and hit chance.
---

*Reach* extends the distance from which you can attack entities.

## Version support

1.8.9 · 26.1 · 26.2 · 26.3

## Settings

| Setting | Description | Range / Default |
| ------- | ----------- | --------------- |
| Min distance | Lower bound of the randomized attack distance (blocks). | `3.0`–`6.0` / `3.0` |
| Max distance | Upper bound of the randomized attack distance (blocks). | `3.0`–`6.0` / `3.0` |
| Chance | Probability (%) that reach is applied. | `0`–`100` / `100` |
| Chance mode | `Normal` rolls per evaluation; `Advanced` latches per target for 10 ticks on 1.8.9. On 26.x this behaves as `Normal`. | `Normal` / `Advanced` (`Normal`) |
| Only while sprinting | Apply reach only while sprinting. | Off |
| Disable in water | Do not apply reach while in water or lava. | Off |
| Vertical check | Skip targets much higher than you on 1.8.9. On 26.x this setting has no effect because range is a player attribute. | Off |

## Usage notes

- The effective attack range is re-rolled between **Min** and **Max** while the module is on, so each attack uses the roll current at that tick.
- Leaving Min and Max equal gives a fixed reach; widening the gap randomizes the distance.
- **Chance** lets only a fraction of hits use extended reach, reducing how often the reach applies.
- Entity interaction range is the only range changed. Block interaction range stays at the vanilla 4.5 blocks.
- On 26.x, **Only while sprinting** and **Disable in water** are applied through the player's interaction-range attribute. **Vertical check** and **Advanced** chance mode are 1.8.9-only.

:::danger
Reach is detected on almost all anti-cheats. Use small distances (e.g. just above `3.0`) and a lower **Chance** on watched servers, or reserve it for private/anarchy use.
:::
