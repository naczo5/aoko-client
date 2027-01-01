---
title: Aim Assist
description: Subtle mouse-movement aim assistance toward the player body point nearest your crosshair.
---

*Aim Assist* nudges your aim toward the nearest on-screen body point of a player inside a configurable field of view while you are attacking. It applies small `SendInput` mouse movements rather than snapping, so motion stays smooth.

## Version support

1.8.9 · 26.1 · 26.2 · 26.3

## Settings

| Setting | Description | Range / Default |
| ------- | ----------- | --------------- |
| FOV | Total width of the cone (in degrees) around your crosshair; a target must be within half of it. | `1`–`180` / `30` |
| Range | Maximum distance (in blocks) to a candidate target. | `1`–`12` / `4.5` |
| Strength | How aggressively your aim is pulled toward the target. | `1`–`100` / `40` |

## Usage notes

- Assistance only applies while you are holding the left mouse button **or** the left autoclicker is actively clicking.
- The target is the player whose nearest on-screen body point is closest to your crosshair, within both the FOV cone and the range. Mobs are not considered.
- A light temporal filter is applied to suppress jitter/orbiting around the target point.
- Movement strength and step size use one curve on both bridges; the reported FOV and viewport scale it.

:::caution
Aim assistance is detectable. Lower **Strength** and a tighter **FOV** look more legitimate than aggressive values.
:::

## Targeting and adaptive aim

Configure targeting filters or turn on **Adaptive aim** to adapt to your mouse movement.

| Setting | Description | Range / Default |
| ------- | ----------- | --------------- |
| Target priority | Chooses among players inside range and FOV. Crosshair breaks ties. | `Crosshair`, `Distance`, `Lowest health`, `Lowest armor` / `Crosshair` |
| Aim area | Body point tracked on the target. `Closest` picks the nearest point. `Optimal` stays inside the hitbox edges. | `Closest`, `Center`, `Head`, `Chest`, `Pelvis`, `Optimal` / `Closest` |
| Switch delay | Time a new player must stay preferred before aim switches. | `0`–`1000` ms / `0` |
| Ignore teammates | Skips players on your game team. | Off |
| Ignore invisible players | Skips invisible players. | Off |
| Require line of sight | Skips players behind walls. | Off |
| Ignore friends | Skips usernames listed in **Settings → Friends**. | Off |
| Advanced aim assist | Enables the Adaptive aim card below. | Off |

### Adaptive aim

Shown when **Advanced aim assist** is enabled. It tracks your physical relative mouse input separately for yaw and pitch, and separately for fine corrections and wider turns. Target movement and Aim Assist's own output are never counted as training samples.

| Setting | Description | Range / Default |
| ------- | ----------- | --------------- |
| Save learning with profile | Keeps learned correction speeds and sample counts on save and exit. Turning it off clears them from the working profile. | Off |
| Learn from my mouse | Updates the model while you aim and click. Turn off to freeze the current response. | On |
| Learned influence | Blends from the standard curve toward your usual correction speed. | `0`–`100` % / `65` |
| Vertical assist | Scales vertical pitch correction independently. Set to `0` to handle pitch yourself. | `0`–`100` % / `70` |
| Reset learning | Button that clears accumulated samples and speeds. | Action |

- When you pull away from the target or already close the gap with your mouse, Adaptive aim yields instead of stacking extra movement on top.
- If **Save learning with profile** is off, learning clears when you disable Advanced or Aim Assist, reconnect, or load a profile.
- Requires physical mouse input; the card header displays live status and sample count (or notes when physical mouse input is unavailable).
