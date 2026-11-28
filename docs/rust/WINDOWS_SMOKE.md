# Windows smoke gate (Phase 4)

`docs/rust/TAURI_ORCHESTRATOR_PLAYBOOK.md` section 3 Phase 4, task 4: the manual/live checklist,
run on Windows with a real Minecraft client and the real bridges.

**Status: not run.** Every row below needs a human at a Windows 10/11 x64 machine with Lunar
Client (and a standalone 1.8.9 or Fabric instance) installed. The phase was executed on Linux,
where Minecraft, the injected bridge and the Win32 input hooks do not exist; nothing in this file
is evidence that a row passed. What *was* verified mechanically is in section 4 and is not a
substitute.

## 1. Before you start

- Bundle: run `node scripts/package-windows.mjs --out dist/Aoko` after
  `cargo build -p aoko-tauri --release --features custom-protocol` and `build_dll.bat`. The folder
  must hold `Aoko.exe`, `bridge.dll`, `bridge_261.dll`, `Manrope-Medium.ttf`, `Manrope-OFL.md`,
  `README.txt`. The script exits 2 if either bridge is missing, because a bundle without one cannot
  inject half the supported versions.
- Clean state: `%APPDATA%\Aoko` renamed aside, so the auto-save profile starts from defaults.
- Two worlds: one singleplayer/superflat world for the clicking rows, one server for the session
  rows. Hotbar: a fishing rod, a healing splash potion, a sword and a pickaxe.
- Keep `bridge_debug.log` / `bridge_261_debug.log` from the client's working directory for the
  rows that fail.

## 2. The checklist

Record the outcome per row: `pass`, `fail` (with the log line) or `not run`. A row is only `pass`
when the expected observation was seen, not when nothing crashed.

| # | Row (playbook wording) | Steps | Expected observation | Evidence to keep | Result |
| --- | --- | --- | --- | --- | --- |
| 1 | Launch app → loader discovers running Minecraft/Lunar instance → inject succeeds → TCP bridge connects | Start Lunar with a 1.21.x instance, launch `Aoko.exe`, open *Windows*, refresh, pick the Minecraft window, press Inject | the row turns `likely`, injection reports success, the dock's link chip goes from `link down` to the port and `injected` disappears from the title bar; `bridge_261_debug.log` shows the TCP accept on 25590 | screenshot of the picker after injection, the log's first 40 lines | not run |
| 2 | Toggle AutoClicker → does **not** click until LMB is physically held → stops immediately on release → pauses in chests/menus | enable AutoClicker in Combat, hold LMB in the world, release, then open a chest and hold LMB | clicks only while the button is down; the release stops them immediately; a chest screen with *ClickInChests* off produces no clicks; the dock's `click stream` chip shows `left` while held and `idle` otherwise | a short screen recording or three screenshots (idle / held / chest) | not run |
| 3 | Hold LMB with AimAssist enabled → smooth assist, stops when menu opens | enable Aim Assist, hold LMB in front of a moving target, then press Escape with the button still down | the crosshair converges without snapping; opening the menu stops the assist at once (the guard is the menu, not the button) | recording; note whether the assist fought the manual aim | not run |
| 4 | Triggerbot fires only on a valid crosshair target and respects the cooldown threshold | enable Triggerbot with *Require click* off, sweep the crosshair across a mob and away from it; then set the cooldown threshold high and repeat | hits land only while the crosshair is on a target; the cooldown gap is visibly longer after the threshold change | recording of both passes, the triggerbot cooldown value used | not run |
| 5 | AutoRod and Throwpot action keys trigger bridge actions cleanly | bind both action keys in Combat, press each while in a world with a rod and a splash potion in the hotbar | the rod is used and the slot restored; the potion is thrown and the slot restored; no double-switch and no stuck slot; the frames appear in `bridge_261_debug.log` as `moduleAction` | the two log excerpts, the hotbar before/after | not run |
| 6 | Panic key disarms all active modules while the game is focused | enable AutoClicker + Aim Assist + Triggerbot, focus Minecraft, press the panic key | every module switch turns off, randomisation returns to *Basic*, and no click or aim happens after the press. **This build does not close the window**: the managed app ended with `Application.Shutdown()` and the Tauri host has no drain for `Runtime::take_panic_request` (see section 3) | the panel before/after, a note whether the window stayed open | not run |
| 7 | Save a named config → edit values → load the config → every UI control and bridge settings sync | save `smoke` with a distinctive MinCPS/range, change three sliders across tabs, load `smoke` | the sliders return to the saved values on their own (no reload), and the in-game overlay reflects the same CPS/range; `%APPDATA%\Aoko\profiles\smoke.json` matches what the panel shows | the panel before/after, the saved JSON | not run |
| 8 | Switch theme palette → instant live update, survives restart | pick `Nord`, then `Cherry`, close and relaunch | background, panel, accent and border colours change with the press; the relaunch comes up in the last palette | two screenshots per palette and the relaunch | not run |

## 3. Known gaps to expect while running the rows

These are recorded in `MIGRATION_CHECKLIST.md`'s Phase 4 section; they are not to be reported as
new findings unless they behave differently from this description.

- **Panic does not close the window** (row 6). `Runtime::panic` sets `panic_requested`
  (`crates/aoko-core/src/runtime/actions.rs:215`) and `take_panic_request` (`:242`) has no caller
  outside `#[cfg(test)]` in either host, so the disarm half runs and the shutdown half does not.
- **Accounts, servers and user palettes are absent.** Their file layer was deleted with the GPUI
  host (`crates/aoko-app`); the tabs render the host's refusal sentence and the commands answer
  `notBacked`.
- **`perfDiagnostics` has no panel**, because the config frame has no such key.
- **The window is a WebView2 surface.** A machine without the WebView2 runtime shows an empty
  window; Windows 10/11 ship it, stripped images may not.

## 4. What was verified without Windows (not a substitute)

Run in the phase worktree; raw output in the handoff.

| Check | Command | Result |
| --- | --- | --- |
| The packaged asset path resolves | `cargo build -p aoko-tauri --release --features custom-protocol` | `Finished`, exit 0, 7.7 MB binary — the `frontendDist` fix |
| The binary serves the UI with no dev server | the release binary under Xvfb, nothing listening on 5173 | the panel rendered: `42 modules`, `live host`, `offline`, Combat tab, real fonts |
| The Windows executable builds | `cargo build -p aoko-tauri --release --features custom-protocol --target x86_64-pc-windows-gnu` | exit 0; `aoko-tauri.exe` 7,322,112 bytes, `PE32+ executable (GUI) x86-64` |
| The bundle folder stages | `node scripts/package-windows.mjs --out dist/Aoko --triple x86_64-pc-windows-gnu --zip dist/aoko-windows.zip --allow-missing-bridges` | exit 0; 4 files (`Aoko.exe`, font, licence, README); the zip passes `unzip -t`. Without `--allow-missing-bridges` it exits 2, naming both missing bridges |
| The window's IPC surface | `cargo test -p aoko-tauri --test ipc_contract`, `npm --prefix ui run test:contract` | 9 passed, and `# pass 6` / `# fail 0` |
| The runtime's behaviour without a GUI | `cargo test --workspace` | 36 suites, 978 passed, 0 failed, 0 ignored |
| The Windows platform crate | `CARGO_TARGET_X86_64_PC_WINDOWS_GNU_RUNNER=wine cargo test -p aoko-platform --target x86_64-pc-windows-gnu` | 238 passed + 1, 0 failed |

## 5. Recording

Fill in and keep with the release notes:

```
bundle:            aoko-<tag>-windows.zip (sha256 <hash>)
windows:           <build>, WebView2 runtime <version>
client:            Lunar <version>, Minecraft <version> / standalone <version>
profile:           fresh %APPDATA%\Aoko / carried over
rows:              1 <pass|fail> 2 <..> 3 <..> 4 <..> 5 <..> 6 <..> 7 <..> 8 <..>
logs:              bridge_debug.log / bridge_261_debug.log attached?
```
