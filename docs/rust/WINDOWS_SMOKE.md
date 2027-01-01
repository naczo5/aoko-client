# Windows smoke checklist for Aoko

Run on Windows 10/11 x64 against the bundle you intend to release. Record the
build, launcher, game version, and renderer. Exercise both bridge families.
Test OpenGL and Vulkan in separate sessions wherever the client offers both.
Include OneClient 1.8.9 (Ornithe), 1.21.x and 26.x. Inject after the game opens,
check the active renderer in the bridge log, then verify the HUD and nametags
in a world. Resize, toggle fullscreen, change worlds and detach. Check that
the overlay draws once per frame and nametags stay aligned as the camera moves.

## 1. Before you start

- Run `node scripts/build-release.mjs` to build and stage the bundle. To stage a manual build, run
  `node scripts/package-windows.mjs --out dist/Aoko` after
  `cargo build -p aoko-tauri --release --features custom-protocol` and `build_dll.bat`. The folder
  must hold `Aoko.exe`, `bridge.dll`, `bridge_261.dll`, `Manrope-Medium.ttf`, `Manrope-OFL.md`,
  `LICENSE`, `THIRD_PARTY_NOTICES.md` and `README.txt`. The script exits 2 if either bridge is missing, because a bundle without one cannot
  inject half the supported versions.
- Clean state: `%APPDATA%\Aoko` renamed aside, so the auto-save profile starts from defaults.
- Two worlds: one singleplayer/superflat world for the clicking rows, one server for the session
  rows. Hotbar: a fishing rod, a healing splash potion, a sword and a pickaxe.
- Keep `logs/bridge_debug.log` / `logs/bridge_261_debug.log` from the client directory for the
  rows that fail.
- Keep the host log too: `logs/aoko.log` beside the client executable (`%APPDATA%\Aoko\logs\aoko.log`
  only when the client directory is not writable; path overridden by the `AOKO_LOG_FILE`
  environment variable when set). A release build has no console (`windows_subsystem = "windows"`),
  so this file is the only record of the host's own `tracing` events — and of any panic, whose
  payload, location and backtrace the panic hook appends there. A host that vanishes mid-session
  is diagnosable only from this file plus the bridge log.

## 2. The checklist

Record the outcome per row: `pass`, `fail` (with the log line) or `not run`. A row is only `pass`
when the expected observation was seen, not when nothing crashed.

| # | Check | Steps | Expected observation | Evidence to keep | Result |
| --- | --- | --- | --- | --- | --- |
| 1 | Connect to Minecraft | Launch a supported game and open Aoko. Press **Connect** and pick the game window if prompted. Repeat for both bridge families. | The top bar shows the connected Minecraft version. The bridge log records a connection on port 25590. | Window and bridge log | not run |
| 2 | Toggle AutoClicker → does **not** click until LMB is physically held → stops immediately on release → pauses in chests/menus | enable AutoClicker in Combat, hold LMB in the world, release, then open a chest and hold LMB | clicks only while the button is down; the release stops them immediately; a chest screen with *ClickInChests* off produces no clicks; the dock's `click stream` chip shows `left` while held and `idle` otherwise | a short screen recording or three screenshots (idle / held / chest) | not run |
| 3 | Hold LMB with AimAssist enabled → smooth assist, stops when menu opens | enable Aim Assist, hold LMB in front of a moving target, then press Escape with the button still down | the crosshair converges without snapping; opening the menu stops the assist at once (the guard is the menu, not the button) | recording; note whether the assist fought the manual aim | not run |
| 4 | Triggerbot fires only on a valid crosshair target and respects the cooldown threshold | enable Triggerbot with *Require click* off, sweep the crosshair across a mob and away from it; then set the cooldown threshold high and repeat | hits land only while the crosshair is on a target; the cooldown gap is visibly longer after the threshold change | recording of both passes, the triggerbot cooldown value used | not run |
| 5 | AutoRod and Throwpot action keys trigger bridge actions cleanly | bind both action keys in Combat, press each while in a world with a rod and a splash potion in the hotbar | the rod is used and the slot restored; the potion is thrown and the slot restored; no double-switch and no stuck slot; the frames appear in `bridge_261_debug.log` as `moduleAction` | the two log excerpts, the hotbar before/after | not run |
| 6 | Panic disarms modules and closes Aoko | Enable modules and press the panic key while the game is focused. Relaunch and repeat with **Utility → Panic → Trigger Panic**. | Input stops, enabled modules and overlay indicators turn off, and the Aoko window closes. | Recording or notes on both paths | not run |
| 7 | Save a named config → edit values → load the config → every UI control and bridge settings sync | save `smoke` with a distinctive MinCPS/range, change three sliders across tabs, load `smoke` | the sliders return to the saved values on their own (no reload), and the in-game overlay reflects the same CPS/range; `%APPDATA%\Aoko\profiles\smoke.json` matches what the panel shows | the panel before/after, the saved JSON | not run |
| 8 | Switch theme palette → instant live update, survives restart | pick `Nord`, then `Cherry`, close and relaunch | background, panel, accent and border colours change with the press; the relaunch comes up in the last palette | two screenshots per palette and the relaunch | not run |

## 3. Accounts

Verify that a test account remains listed after restarting Aoko. From the Minecraft menu, verify
account switching and restoring the original session. Keep credentials out of
screenshots and logs attached to the record.

## 4. Recording

Fill in and keep with the release notes:

```
bundle:            Aoko.zip (sha256 <hash>)
windows:           <build>, WebView2 runtime <version>
client:            Lunar <version>, Minecraft <version> / standalone <version>
profile:           fresh %APPDATA%\Aoko / carried over
rows:              1 <pass|fail> 2 <..> 3 <..> 4 <..> 5 <..> 6 <..> 7 <..> 8 <..>
logs:              logs/bridge_debug.log / logs/bridge_261_debug.log attached?
host log:          logs/aoko.log in the client directory (or $AOKO_LOG_FILE) attached?
```
