---
title: WTap
description: Sprint reset assist to maximize dealt knockback on hit and sustain combos.
---

> **Beta.** This module lives in the Beta tab of the external GUI. It was not thoroughly tested; use at your own risk.

*WTap* automatically resets player sprint on attack clicks to maximize outgoing knockback and maintain spacing during combat combos.

## Version support

1.8.9 · 26.1 · 26.2 · 26.3

## Settings

- **Mode** — `W-Tap` releases forward, `S-Tap` releases forward and taps back, and `Sneak Tap` taps sneak. All modes write the game's key bindings and let vanilla stop sprint; none calls `setSprinting` directly.
- **Chance** (`0–100%`, default `100%`) — chance of tapping after an eligible hit.
- **Reaction delay** (`0–10 ticks`, default `0`) — extra client ticks after the hit before the tap starts.
- **Hold length** (`1–10 ticks`, default `2`) — minimum time the tapped key stays held before it is restored.
- **Cooldown** (`0–40 ticks`, default `0`) — minimum time between completed resets.
- **Only on ground** (default off) — do not start or release a pending tap while airborne.
- **Players only** (default on) — only reset when the crosshair target is a player.
- **Require weapon** (default off) — only reset while holding a sword, axe, or mace.

## Usage notes

- A rising left-click edge while moving forward, sprinting, and looking at a living entity arms a pending tap. The tap waits for a local game-thread attack signal (the modern attack ticker reset or the 1.8.9 click/swing signal) before writing any key, so the attack is sent while still sprinting and the module does not race the game input pump. It never depends on server-synced target hurt time, so high ping does not delay or drop the tap.
- Releases the tapped key binding through the game's normal input state rather than flipping the sprint flag off-thread. Vanilla then stops sprinting on its own tick and sends the normal stop-sprint action and movement packet. Sneak Tap skips the write if sneak is already active (such as Toggle Crouch) and does not overwrite a key you changed during the hold.
- Restores the tapped key after at least the hold length and once the client has stopped sprinting, provided you are still physically holding forward. A bounded restore prevents a missing sprint mapping from keeping a key pressed. Sprint yields during that reset window so it does not fight the release or restore; SpeedBridge yields during Sneak Tap.
- Restores keys immediately on module disable, an open GUI, a world change or transition, focus loss, death, flying/climbing/riding/fluid movement, or if you release forward yourself.
- Can be bound to a custom key in the External GUI.
