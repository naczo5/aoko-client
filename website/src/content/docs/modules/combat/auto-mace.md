---
title: AutoMace
description: Attacks the player under your crosshair during a fall.
---

> **Beta.** This module lives in the Beta tab of the external GUI.

AutoMace is available on 26.x. It attacks the living player under your crosshair within three blocks, measured between player positions, while you are falling. It requires downward movement and does not attack while you are gliding. The attack uses Minecraft's normal interaction path and does not change your aim. The crosshair is sampled by a background worker, so aim can change between the sample and the attack. By default, hold a mace in your main hand and fall more than 1.5 blocks.

## Settings

| Setting | Description | Default |
| --- | --- | --- |
| Minimum fall distance | Current fall distance must exceed this value, in tenths of a block; range 0–500. | 15 |
| Only with mace | Require a mace in the main hand. | On |
| Cooldown aware | Check the attack cooldown before attacking. | On |
| Minimum cooldown | Required cooldown percentage, 0–100. | 90% |
| Once per fall | Limit attacks to one until landing is confirmed. | On |

Cooldown is sampled at partial tick 0.0; the server uses 0.5, so this is conservative during normal recovery. If the cooldown cannot be read, AutoMace skips the update.

A reset of the current fall distance, such as landing in water, suppresses the attack even if the earlier fall was long enough. Landing is confirmed after three consecutive player ticks on the ground. AutoMace attempts at most one attack per player tick even when Once per fall is off. A failure before an attack is attempted can be retried; with Once per fall on, a failed attack call keeps the latch until landing because the server may already have received it.

Before attacking, AutoMace checks for Auto Rod, Throwpot, AutoHeal, AutoCrystal, Anchor Aura, Block In, a pending AutoTotem swap, and Kill Aura reporting that it is blocking, and yields if any is active. It also yields to Kill Aura when its target is in attack range using eye-to-box distance and a 0.55-block margin. That margin covers expected motion lead of roughly 0.44 blocks; Kill Aura's lead is unclamped, so teleports or lag can exceed it. The Kill Aura snapshot can be about 50 ms old, making this arbitration best-effort. AutoMace still uses Kill Aura's shared interaction path directly from the worker rather than the premotion queue, but it opens a 50 ms melee window around the attack: Kill Aura's premotion gate and worker attack yield during that window, and both paths share the native CombatCall/attack arbiter, so a use-item tick cannot overlap the attack.

Triggerbot also yields while AutoMace attacks through the published attack pulse; because the pulse is sampled on the fast state cadence (5 ms when Triggerbot is enabled), the handover is best-effort across one loop/state boundary rather than a shared lock.
