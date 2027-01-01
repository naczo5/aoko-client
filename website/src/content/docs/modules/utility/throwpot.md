---
title: Throwpot
description: Use healing splash potions from your hotbar with one key press.
---

Enable **Throwpot**, set its **Action key** and keep healing splash potions in your hotbar. Press once to throw a potion and return to your original slot. You can switch slots yourself to take over.

## Version support

1.8.9 · 26.1 · 26.2 · 26.3 · 26.4.1.

## Healing mode

- **Efficient** (default) chooses the strongest splash you can use in full. Healing I needs at least 4 HP missing and Healing II needs 8 HP. If neither fits, Throwpot stops.
- **Top off** aims for full health. It can spend a potion on a partial final heal, using Healing I when you need 4 HP or less and have both strengths.
- **Single** throws the first Instant Health or Regeneration splash in your hotbar, regardless of health.

For example, at 3 out of 20 HP, two full Healing II splashes bring you to 19 HP. **Efficient** saves the next potion. **Top off** can spend a Healing I splash for the last HP.

## Timing and limits

Enable **Require looking down** to restrict all three modes to a 75–90 degree downward pitch so splashes land at your feet for full healing instead of flying forward. It is off by default. Efficient and Top off use only Instant Health splashes with a known strength. After each throw, Aoko checks that the stack lost a potion and your health increased. It recalculates how much healing you need before choosing the next potion. If either check is missing after eight ticks, the sequence stops.

| Setting | Range | Default |
| --- | --- | --- |
| Maximum potions per press | 1–9 | 9 |
| Minimum throw interval | 4–10 ticks | 4 ticks (about 200 ms) |
| Require looking down | On / Off | Off |

Set the maximum to 1 to keep the health check without chaining throws. Opening a menu, losing focus or changing slots stops the sequence. Extra presses during a sequence are ignored.

## Sharing an action key with Auto Rod

If the hotbar has both a healing splash and an item that [Auto Rod](/aoko-client/modules/combat/auto-rod/) can use, Auto Rod takes priority and shows a warning. This includes snowballs and eggs when Auto Rod allows them. With only one matching item, the corresponding module handles the press. With neither, Aoko shows a warning and drops the press.
