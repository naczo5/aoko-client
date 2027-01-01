---
title: AutoTotem
description: Keeps a Totem of Undying equipped with configurable health and swap settings.
---

*AutoTotem* keeps a Totem of Undying ready in your off-hand.

## Version support

26.1 · 26.2 · 26.3. Not available on 1.8.9.

## Settings

Find AutoTotem in the **Beta** tab. **Mode** controls when you need a totem. **Swap method** controls how you equip it.

| Setting | Description | Range / Default |
| ------- | ----------- | --------------- |
| Mode | `Smart` checks health, falls and elytra use. `Strict` tries to equip a totem at any health, even if another item occupies the offhand. | Smart / Strict / `Smart` |
| Swap method | `Legit` opens the inventory and closes it only if AutoTotem opened it. `Packet` swaps without opening a screen. Both use a single offhand swap. | Legit / Packet / `Legit` |
| Predict damage spikes | Uses the worst single-hit drop seen in the last 500 ms to move the totem into the offhand before health crosses the threshold. | Off |
| Prediction margin | Safety band added to that predicted spike. Read only when **Predict damage spikes** is on. | `0`–`20` HP / `4` |
| Offhand mode | `Totem only`, or `Smart` to fill an empty offhand with a golden apple or shield at full raw health. | Totem only / Smart / `Totem only` |
| Refill after a pop | After the offhand loses a totem, keep trying to put one back even when absorption pushed health above the threshold. | Off |

### Behavior notes

- Both methods wait for **two consecutive idle ticks** before swapping. Stop moving, jumping, sneaking, sprinting and using items. Leave the inventory cursor empty. AutoTotem leaves movement keys alone.
- With **Strict**, **Packet** and **Delay** set to zero ticks, the short swap timer starts on the first idle tick. Other modules can still hold the inventory until their actions finish.
- The client checks the source slot and offhand again before swapping. If you already equipped a totem or moved the source item, it skips the click.
- **Smart** offhand placement stays inert while **Predict damage spikes** is on, and only fills an empty offhand.
- AutoTotem yields while Auto Rod, Throwpot, AutoHeal, Anchor Aura, or Block In owns the inventory, and while Kill Aura is blocking or another explosive/melee action holds the tick.
