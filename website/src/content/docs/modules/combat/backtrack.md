---
title: Backtrack
description: Delay one player's incoming movement while you hold left click and see their latest position.
---

Open **Risky → Backtrack** and hold left click with another player under your crosshair. By default, Backtrack delays their movement by 120 ms when they move away. The outline shows their latest decoded position while updates are waiting. If you walk backward and the other player stands still, the delay stays off. Tracking stays armed for one second after you stop clicking, so brief click gaps and crosshair slips keep the target.

The delay applies to the target's own movement packets, including teleports and position syncs, so the in-world model lags behind and Aim Assist tracks that delayed model. The outline is a reference for the undelayed position the server has.

The server still checks attacks against its own view of the fight. A hit on the delayed model can miss. Use Backtrack only where the server allows it.

## Settings

| Setting | What it controls | Default |
| --- | --- | --- |
| Delay | How long each movement update waits, from 10 to 500 ms. | 120 ms |
| Min Range | Stop tracking closer than this distance, from 0 to 6 blocks. | 2 blocks |
| Max Range | Stop tracking beyond this distance, from 1 to 6 blocks. | 4.5 blocks |
| Cooldown | Wait after releasing a queue before tracking again, from 0 to 2000 ms. | 250 ms |
| Only when moving away | Start when the target increases the gap. Release if they turn back or the gap stops growing. | On |
| Release on damage | Release on your own knockback or an explosion. Local hurt time alone does not release. | On |
| Weapons only | Require a sword, axe or mace in your hand. | Off |
| Show undelayed position | Draw an outline at the latest position received for the target. | On |

## When tracking stops

Release left click, look away, open a menu or switch targets to let pending movement catch up in order. Target teleports and position syncs are tracked as updates; player-position corrections, your own knockback or explosions when enabled, and target removal end the delay. Disconnecting discards any remaining movement for that connection.

Both bridges support Backtrack on 1.8.9 and 26.x. It requires a recognized player and game channel. On modern versions, unrelated bundles pass through immediately; any bundle carrying target movement or a reset barrier flushes older held updates in order and passes through atomically so bundled server packets are never delayed. Backtrack leaves outgoing attacks, chat and keepalives alone.
