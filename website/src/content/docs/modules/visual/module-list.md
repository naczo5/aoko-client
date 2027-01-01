---
title: Module List & Watermark
description: The in-game active-module list and the live client watermark.
---

aoko draws an in-game **module list** of your active modules under a live **watermark** with local latency and FPS. Both are styled to match your chosen GUI theme.

## Version support

1.8.9 · 26.1 · 26.2 · 26.3

## Settings

| Setting | Description | Options / Default |
| ------- | ----------- | ----------------- |
| Show module list | Toggles the active-module list overlay. | On |
| Module list style | Visual style of the list entries. | Default · Minimal · Outlined · Glass · Bold · Classic · Modern · Eclipse / `Default` |
| Show logo, ping and FPS | Toggles the compact row with the Aoko mark, latency and FPS. | On |

## Usage notes

- The module list shows which modules are currently active and updates live as you toggle them.
- The watermark shows tab-list latency and the current ImGui frame rate. It is tied to the module list visibility.
- Choose a **style** that matches your overlay preference, such as `Default`, `Glass`, or `Bold`.
- The module list position can be moved with the [HUD Editor](/aoko-client/modules/visual/hud-editor/).

:::tip
Both the module list and watermark are disabled automatically by [Panic](/aoko-client/panic/) for a clean screen.
:::

## Styles and module tags

In **Settings**, choose **Module list style** to style the rows and the logo together. Each row fits its name and value. Turn off **Show logo, ping and FPS** to keep just the rows.

Turn on **Animate module list and logo** for a moving highlight, color changes or twinkling stars, depending on the style. It defaults to off. Rows still fade in and out when you toggle a module.

| Style | Appearance |
| ----- | ---------- |
| Default | Dark rows with an accent stripe on the right |
| Minimal | Text and logo with shadows and no background |
| Outlined | A thin line around the stepped edge of the list |
| Glass | Rounded translucent rows with a highlight along the top |
| Bold | Larger names on angled bands of color |
| Classic | A compact stepped list with a continuous stripe |
| Modern | Lowercase names with a background that fades to the left |
| Eclipse | A crescent beside the logo and a star beside each module |

Aoko shows values next to active modules.

| Module | Tag shown |
| ------ | --------- |
| Rightclick | Configured CPS range (for example `10-14`) |
| Reach | Configured reach range (for example `3.0-3.2`) |
| Velocity | Horizontal / vertical percentages (for example `90/100`) |
| Jump Reset | Chance percentage (for example `80%`) |
| Chest ESP | `2D` or `3D` |
| Block ESP | `2D` or `3D` (when **Boxes** is on) |
| Player ESP | `2D` or `3D` |
| Fireball Warning | `2D` or `3D` (when **Box warning** is on) |
| Freecam | Flight speed multiplier (for example `1.0x`) |
| Base Finder | Number of discovered base sites (when > 0) |
