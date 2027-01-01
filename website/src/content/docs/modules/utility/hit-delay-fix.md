---
title: Hit Delay Fix
description: Removes the client-side delay after a missed attack.
---

Hit Delay Fix removes the built-in post-miss / block-hit attack lockout when enabled and in a world with no blocking screen.

## Overview

In Minecraft 1.8.9, a missed click or a click on a block sets an internal click counter delay of 10 ticks (0.5 seconds), preventing subsequent attacks during that interval. Hit Delay Fix resets this local counter every evaluation tick so a re-aimed hit is not throttled by the earlier click.

On modern Minecraft, Hit Delay Fix uses the corresponding miss-delay field when the bridge can resolve it. If the mapping is unavailable, the module stays idle and logs that once. It never changes attack strength or invokes combat methods or packets.

## Configuration Options

| Setting | Type | Description |
| :--- | :--- | :--- |
| `Hit Delay Fix` | Toggle | Enables or disables hit delay removal. |
