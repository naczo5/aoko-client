---
title: GUI Customization
description: Pick a theme for the aoko window and the in-game overlay.
head:
  - tag: title
    content: GUI Themes & Overlay Customization | Aoko Client
---

The aoko window and the in-game overlay share one theme setting. It is saved with your config.

## Version support

Handled by the aoko app, so it applies on every supported version.

## Settings

These controls are in **Settings**.

| Setting | Description | Default |
| ------- | ----------- | ------- |
| Theme | The color palette of the window. Choose from 21 themes, including `Frost Night` (dark blue), `Frost` (light blue) and `Sundown` (plum and peach). | `Sundown` |
| Module list style | Style of the in-game module list (see [Module List & Watermark](/aoko-client/modules/visual/module-list/)). | `Default` |
| Show logo, ping and FPS | Toggles the header above the module list. | On |
| In-game notifications | Shows module errors, trigger conflicts, and client events on screen. | On |
| Notification level | Controls verbosity: `Critical only`, `Important` (warnings and critical), `Info`, or `Debug`. | `Important` |
| Friends | Shared username list for the current profile (used by **Ignore friends** in [Aim Assist](/aoko-client/modules/combat/aim-assist/)). | Empty |

## Usage notes

- Frost Night uses blue accents in the HUD. Frost uses lighter blue accents on a dark background for readability. Sundown pairs peach and lilac with deep plum.
- Theme, module-list style, and the in-game mark are stored per config, so different configs can carry different looks.
- A config saved by an older build keeps its old theme, for example `Slate`, until you pick another one.

:::tip
Pair a subtle theme with a `Minimal` module-list style for a low-profile on-screen footprint.
:::
