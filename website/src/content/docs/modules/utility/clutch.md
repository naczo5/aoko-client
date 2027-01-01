---
title: Clutch
description: Places a block against a nearby ledge to catch a fall.
---

Enable **Clutch** in **Utility** and keep full blocks such as wool or stone on your hotbar. Holding the block yourself saves two ticks when you have little time to land.

As you descend, Clutch tracks your last grounded height and simulates forward to your predicted landing so normal jumps, short drops, and sprint-jumps across small gaps do not trigger it. When a fall exceeds the drop threshold or heads toward open void, it finds a reachable side face beside your landing spot or a top face directly below it, turns toward it, and right-clicks once when the crosshair lines up. It returns to your previous slot after the attempt.

## Version support

1.8.9 · 26.x

## Settings

| Setting | What it does | Default |
| --- | --- | --- |
| Clutch | Watches for falls while enabled. You can bind a toggle key on the card. | Off |
| Hold key | While held with Clutch enabled, triggers a catch even when auto trigger filters do not match. | Unbound |
| Minimum drop | Skips a catch when the predicted landing is closer than this distance from your takeoff height. Choose 2–8 blocks. | 3 blocks |
| Aim speed | Maximum yaw and pitch turn per tick (`5`–`180°/tick`). `180` snaps in one tick. | `90°/tick` |
| Snap-back delay | Ticks to wait after placing before returning the camera (`0`–`10` ticks). | `0` ticks |
| Snap-back speed | Maximum camera turn per tick while restoring (`5`–`180°/tick`). `180` restores immediately. | `180°/tick` |
| Max blocks | Maximum blocks to place during one fall sequence (`1`–`5`). | `1` |
| Slot return delay | Ticks to wait after placing before returning to your previous slot (`0`–`10` ticks). | `0` ticks |
| Block selection | Chooses among usable hotbar blocks: `Largest stack`, `First slot`, or `Prefer common`. | `Largest stack` |
| Block blacklist | Comma-separated block ids or names to skip (for example `obsidian, end_stone`). | Empty |
| Select blocks from hotbar | Keeps a suitable block in hand or selects one from your hotbar. Turn this off to use only the held slot. | On |
| Restore slot | Returns to your previous slot after the catch unless you scrolled. | On |
| Restore camera | Returns to your original view unless you turn the camera yourself. | On |
| Sideways only | Skips placing on top faces and only catches against side faces. | Off |
| Only after damage | Starts an auto catch only while the game shows that you recently took damage. | Off |
| Only over void | Skips auto catches when solid ground exists below the predicted fall column. | Off |
| Only on lethal fall | Skips non-void auto catches whose estimated fall damage is below your current health. | Off |
| Require walking backwards | Starts an auto catch only while holding your back key. | Off |

## When a catch can miss

Clutch needs an exposed block face within reach and enough time to place before your feet pass the landing height. It cannot catch you over open void without a nearby support. If a ledge disappears or the hotbar switch fails before the click, Clutch checks for another catch on the next game tick. It clicks at most once per fall.

Release both mouse buttons to let Clutch take over. Turning more than 0.5°, scrolling, opening a screen or switching away from the game interrupts a catch. Clutch leaves any slot you changed alone, and skips camera restore if you turn more than 0.5°.
