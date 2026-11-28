---
title: GUI Customization
description: Pick a theme for the aoko window and the in-game overlay.
---

The aoko window and the in-game overlay share one theme setting. It is saved with your config.

## Version support

Handled by the aoko app, so it applies on every supported version.

## Settings

All three are in **Settings**.

| Setting | Description | Default |
| ------- | ----------- | ------- |
| Theme | The color palette of the window. Twenty are built in, including `Frost Night` (dark blue) and `Frost` (light blue). | `Frost Night` |
| Module list style | Style of the in-game module list (see [Module List & Watermark](/aoko-client/modules/visual/module-list/)). | `Default` |
| Show the Aoko mark in-game | Toggles the latency / aoko / FPS segment above the module list. | On |

## Usage notes

- The theme name is also sent to the in-game overlay, which colors itself from it. The two Frost themes have no overlay colors of their own yet. Pick any other theme to match the overlay to the window.
- Theme, module-list style, and the in-game mark are stored per config, so different configs can carry different looks.
- A config saved by an older build keeps its old theme, for example `Slate`, until you pick another one.

:::tip
Pair a subtle theme with a `Minimal` module-list style for a low-profile on-screen footprint.
:::
