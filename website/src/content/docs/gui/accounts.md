---
title: Account manager
description: What Aoko stores for alternate Minecraft accounts, including accounts that use browser cookies or Microsoft refresh tokens.
head:
  - tag: title
    content: Minecraft Account Manager | Aoko Docs
---

The **Accounts** tab manages your own alternate Minecraft accounts, often called alts. You can switch accounts without restarting Minecraft and return to the account you launched with.

Aoko supports browser cookie exports and Microsoft refresh tokens. Signing in can involve Microsoft, Xbox and Minecraft services.

## What Aoko saves

Aoko stores saved accounts separately from your [settings profiles](/aoko-client/profiles-keybinds/). Loading a different profile changes your module settings and keybinds. It leaves your account list alone.

:::caution[Keep account data private]
Aoko stores access tokens and any saved refresh tokens **unencrypted** in `accounts.json`. Someone with a copy of that file or a cookie export may be able to access your accounts. Keep both out of Discord messages, screenshots and bug reports.
:::

The file lives in `%AppData%\Aoko\` on Windows. On Linux, it lives in `$XDG_DATA_HOME/Aoko/`, which defaults to `~/.local/share/Aoko/`.
