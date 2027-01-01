# Aoko security and antivirus alerts

## Why antivirus software may flag Aoko

When you click **Connect**, Aoko loads a native library into the running Minecraft process. This is called **process injection**. The library reads game state, draws the HUD through the game’s renderer and carries out actions for enabled modules.

On Windows, Aoko uses **system-wide keyboard and mouse hooks** so your keybinds work while Minecraft has focus. Modules such as AutoClicker can also send simulated input. On Linux, Aoko reads input devices and can send events through a virtual input device.

[Behaviour-based antivirus checks](https://learn.microsoft.com/en-us/defender-endpoint/behavior-monitor) can flag these actions because other programs use them to interfere with applications or capture input. That overlap can cause false positives. It doesn’t establish whether a particular download is safe.

## What the account manager handles

The **Accounts** tab supports browser cookie exports and Microsoft refresh tokens for your own Minecraft accounts. Sign-in can contact Microsoft, Xbox and Minecraft services. You can switch accounts in game and restore the session you started with.

Aoko saves access tokens and any available refresh tokens **unencrypted** in `accounts.json` in the Aoko app data folder. Anyone who can read these tokens or your original cookie exports may be able to access your accounts. Never include them in a bug report or Discord message.

## Local connection and Discord

The desktop app and the in-game library exchange settings and game state over TCP at `127.0.0.1:25590`. Account switching also sends session data over this connection. The listener accepts connections from this computer only.

If you enable Discord Rich Presence, Aoko sends activity details such as your game version and active module count to the Discord app. Check logs for personal information before sharing an excerpt.

You can review the [Windows integration](../crates/aoko-platform/src/windows/), [Linux integration](../crates/aoko-platform/src/linux/) and [account storage](../crates/aoko-core/src/accounts/store.rs) in this repository.
