---
title: Kill Aura
description: Automated target selection, rotation calculation, auto-blocking, and attack execution.
---

> **Beta (Developer mode).** This module lives in the Beta tab of the external GUI. Enable **Developer mode** in Settings to show it.

*Kill Aura* automatically detects, tracks, and attacks valid targets within a configurable range and Field of View (FOV).

## Version support

1.8.9 · 26.1 · 26.2 · 26.3.

Every rotation mode waits for the client movement callback. If it is unavailable, Kill Aura pauses attacks and reports the reason.

## Settings

- **CPS Modes**: Static range (Min/Max CPS) or randomized CPS distribution.
- **Ranges**:
  - **Attack Range**: Maximum distance to register attack clicks against target entities.
  - **Swing Range**: Widens the distance over which a target stays tracked; targets between Attack Range and Swing Range are held but not hit. No swing animation is sent without an attack.
- **FOV Limit**: Restricts target acquisition to a configurable FOV cone in front of the player.
- **Auto-Block**:
  - Automatically holds block using swords/weapons when target entities are within block range.
  - **Require Press**: Requires holding right click to trigger auto-block. Modes `blink`, `interact` and `morden` need ordered packet buffering and are refused on both versions; `spoof` and `swap` additionally need slot adapters and are refused on 26.x (`swap` reports it instead of silently doing nothing).
- **Target Selection**:
  - The category toggles (Players, Bosses, Mobs, Animals, Golems, Silverfish) are wired on both bridges. Non-player targets are classified by exact class resolution; unknown classes are skipped, a selected category whose class mapping is missing shows an unavailable reason, and non-player targets use a `entity#id` key. Silverfish and bosses are classified before the broader mob group, and golems before animals.
  - Teams check & bot check options.
- **Rotations & Smoothing**:
  - Target categories share the same range/FOV/sort rules as players; teams and bot checks apply to players only.
  - Adjustable turn speeds (Min/Max turn speed).
  - Noise randomization and overshoot recovery.
  - After a target change, Kill Aura waits for a movement update and checks the last sent direction against the target before attacking. A rejected attack leaves the CPS timer unchanged.
  - Auto-block starts and releases on separate player ticks from attacks. A pending attack waits for an owned block to end. Manual item use pauses the attack.
  - On 1.8.9 the player swings before the controller attacks. On 26.x the controller attacks before the player swings.

### MoveFix

With **Rotation** set to **Silent** on the modern bridge, choose how movement follows your aim.

- **Silent** (default) picks the closest of eight keyboard directions to where you were moving relative to the camera. If the target is 90° to your right, holding W keeps you moving straight ahead. Between directions, the difference can be up to 22.5°.
- **Strict** keeps your keys relative to the combat rotation. Holding W moves you toward that aim direction.
- **Off** leaves movement relative to the camera without correcting the input.

Silent correction uses the keyboard input format in 26.3. It leaves movement alone while riding, when another module owns the controls, or when the input format is unavailable.

### Configuration options

| Setting | Type | Description |
| :--- | :--- | :--- |
| `KillAura` | Toggle | Enables or disables Kill Aura module. |
| `Min CPS` / `Max CPS` | Slider | Sets the clicks per second range for attacks. |
| `Attack Range` | Slider | Maximum distance (in blocks) to attack targets. |
| `Swing Range` | Slider | Range (in blocks) to start swinging. |
| `FOV` | Slider | Field of View angle (30° to 360°) for acquiring targets. |
| `Auto Block` | Mode | Blocking behaviour while targets are in range. Values: `none`, `vanilla`, `spoof`, `hypixel` (default), `blink`, `interact`, `swap`, `legit`, `fake`, `morden`. |
| `Through Walls` | Toggle | Allows targeting entities obscured by blocks. |
| `Weapons Only` | Toggle | Restricts attacks to when holding a weapon (sword/axe). |
