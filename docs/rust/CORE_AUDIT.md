# Core Wiring & Dead-Code Audit (Phase 0)

Scope: `docs/rust/TAURI_ORCHESTRATOR_PLAYBOOK.md` §3 Phase 0. Produced before any Tauri code exists.

Covers, one row each:

- every entry of `aoko_protocol::module_catalog::ALL` (**42** entries, `crates/aoko-protocol/src/module_catalog.rs:308-552`)
- the action binds `auto_rod_action_key`, `throwpot_action_key`, `panic_key`
- every file in `crates/aoko-core/src/loops/` (**6** loop bodies + 1 test module)
- the bridge actions `reloadMappings`, `account.getSession`, `account.setSession`, `account.restoreSession`, `server.join`

For every row: (1) the managed trigger and behaviour with a `dev:Aoko/...:line` citation, (2) the current Rust production caller with `file:line`, or `MISSING`, (3) the verified gap.

Every `file:line` in the Rust columns was read in this session. Every symbol was grepped across `crates/` with `-w` and each hit classified as production or test by locating the file's `#[cfg(test)]` region; a hit at or after that line is test-only and is never cited as a caller.

---

## 0. Status legend and production call chains

| Status | Meaning |
| --- | --- |
| `WIRED` | A production caller exists on a path reachable from `main.rs` → `Shell::startup` (`crates/aoko-app/src/shell.rs:534` → `Shell::from_system` :537, non-test build). |
| `PARTIAL` | A production caller exists, but a verified part of the managed behaviour is missing or diverges. |
| `UNWIRED` | Only tests, docs, or type declarations reference it. **Zero production callers** — the Phase 0 exit-gate flag. |
| `BRIDGE` | The gameplay effect runs inside the injected bridge (`McInjector/`); the app's whole duty is the `config` switch, so "wired" here means the switch is written and pushed. |

Chains referenced by short name in the tables:

- **Chain A — config push to the bridge.** `config_map::payload` (`crates/aoko-core/src/config_map.rs:254-486`) → `AppController::config_payload` (`crates/aoko-core/src/app.rs:692`) / `AppController::config_frame` (`:653`) → `ingest::sync_config` (`crates/aoko-app/src/ingest.rs:948`, frame read :953, `send_line` :968, called from the reader loop at `:782`) → `Ingest::serve` ← `Ingest::spawn` (`:602`) ← `Runtime::connect_bridge` (`crates/aoko-app/src/runtime.rs:567`) ← `Shell::from_system` (`crates/aoko-app/src/shell.rs:657`). `sync_config` sends on **change of the whole `ConfigFrame`**, so a switch flip reaches the wire on the next read iteration.
- **Chain B — module switch → loop supervisor.** Card switch → `Shell::toggle_module` (`shell.rs:3024`) → `Runtime::flip_module` (`runtime.rs:1275`) → `AppController::set_module_enabled` (`app.rs:514`) + `Runtime::reconcile_loops` (`runtime.rs:1159`) → `Runtime::start_loops` (`runtime.rs:1234`) → `ClickerLoops::start` (`crates/aoko-core/src/loops/mod.rs:629`).
- **Chain C — global keybind dispatch.** `Shell::render` → `Runtime::poll_module_keys` (`runtime.rs:795`, called at `shell.rs:4549`) → `Runtime::dispatch_module_key` (`runtime.rs:884`) → `Runtime::flip_module`.
- **Chain D — GTB solve.** `Shell::render` → `Runtime::poll_gtb` (`runtime.rs:719`, called at `shell.rs:4530`).
- **Chain E — stats.** `ClickerLoops` bodies → `StatsFeed` `ClickSink` (`runtime.rs:296`) → `Runtime::stats` (`runtime.rs:997`).

---

## 1. Catalog modules (42/42)

| # | Module id | Managed trigger + behaviour (`dev:`) | Rust production caller | Status / verified gaps |
| --- | --- | --- | --- | --- |
| 1 | `autoclicker` | `IsArmed` `Clicker.cs:234`; `LeftClickEnabled` `:297`; `StartClicking` `:462-486` (refuses unless armed+enabled, one stream only); `StopClicking` `:488-509`; `ClickLoop` `:3117` | Body `loops/click.rs`, spawned `loops/mod.rs:655`; switch gate `click.rs:276`; hold gate `click.rs:298-336`; `loop_for(LeftClick)` `runtime.rs:1348`; Chain B; frame key `armed` `config_map.rs:268`; Chain A | `WIRED`. Gaps: `armed` and `left` are two flags in managed, one here (`runtime.rs:1285-1301`, recorded deviation); frame key `clicking` is never sent (`config_map.rs:269`, `IsClicking` at `Clicker.cs:247`) so the bridge overlay cannot show a running stream; `module_enabled(..) == Some(false)` means a sense answering `None` clicks with no switch at all (`loops/mod.rs:195-197`, default `None`). |
| 2 | `rightclick` | `RightClickEnabled` `:308`; deliberately independent of armed `:474-476`; same `ClickLoop` | Body `loops/click.rs` via `loops/mod.rs:655` (right arm); switch gate `click.rs:276`; frame key `right` `config_map.rs:273`; `loop_for(RightClick)` `runtime.rs:1349` | `WIRED`. Same `None`-sense fallback as row 1; same unsent `clicking` key. |
| 3 | `jitter` | `JitterEnabled` is *derived*: `RandomizationMode != Basic` `:350-360`; not keybindable (`ModuleCatalog.cs:61-62`) | Frame key derived `jitter: profile.randomization_mode() != Basic` `config_map.rs:278`; Chain A | `WIRED` (bridge-side). `EnabledFlag::Jitter` is written by **nothing** in production (`grep -w EnabledFlag::Jitter` → definition + doc + `module_catalog.rs:324` + `config_map.rs:33/177` + a test); intentional, matches the derived managed property. No GUI switch exists for it (`copy.rs`, `search.rs` carry no `jitter` id). |
| 4 | `clickinchests` | `ClickInChests` `:761`; consumed as the chest-GUI guard in `ClickLoop` | Frame key `config_map.rs:280`; guard `crates/aoko-core/src/clicker/tick.rs:95-99` (chest screen + `!click_in_chests` → `Wait`) | `WIRED`. |
| 5 | `breakblocks` | `BreakBlocksEnabled` `:411`; guards `ClickLoop` (`state.LookingAtBlock`) and `TriggerbotLoop` `:2890` | Frame key `config_map.rs:277`; guards `tick.rs:127-140` and `loops/triggerbot.rs:271` | `WIRED`. |
| 6 | `aimassist` | `AimAssistEnabled` `:772-783` starts/stops `AimAssistLoop` `:2657-2715`; acts only when `leftHeld \|\| autoLeftClicking` `:2704-2709`; 220 ms freshness `:15`, `:2697` | Body `loops/aim.rs`, spawned `loops/mod.rs:694`; switch gate `aim.rs:67`; freshness `AIM_STATE_FRESH_MS = 220` `aim.rs:28`; frame key `config_map.rs:281`; Chain A | `PARTIAL`. **`auto_left_clicking` is the AutoClicker module switch, not a live click stream**: `ControllerSense::left_clicking` `runtime.rs:1776-1779` → `ClickerLoopConfigs::from_profile(.., left_clicking)` `runtime.rs:1904` → `aim.rs:145`. Managed `IsUsingLeftButton` (`Clicker.cs:249`) is `Activity == Left` — a stream actually running. Consequence: with the AutoClicker armed and the mouse idle, this port aims where managed did not. This is Playbook Phase 1 task 3's known gap. |
| 7 | `triggerbot` | `TriggerbotEnabled` `:2194-2205` starts `TriggerbotLoop` `:2837`; 35 ms freshness `:16`, `:2875`; break-blocks guard `:2890`; `TriggerbotRequireClick` `:2897-2903`; four cooldown gates `:2930-2966` | Body `loops/triggerbot.rs`, spawned `loops/mod.rs:740`; switch gate `triggerbot.rs:212`; stale-before-GUI `:243`; freshness `TRIGGERBOT_STATE_FRESH_MS = 35` `:39`; `require_click` fail-closed `:295`; frame key `config_map.rs:285` | `WIRED`. Note `left_held != Some(true)` is fail-*closed*, not a bypass. |
| 8 | `killaura` | `KillAuraEnabled` `:2208-2221` — flag + settings only, **no managed loop**; dev-only + Beta (`ModuleCatalog.cs:69`); `ToggleModule` refuses it without DevMode `InputHooks.cs:265` | Frame key `kill_aura` `config_map.rs:286` (+ every `killAura*` setting `:287-350`); DevMode gate on the keybind path `runtime.rs:905`; Chain A | `WIRED` (bridge-side). Card hidden unless dev mode (`is_gui_visible`, `crates/aoko-protocol/src/module_catalog.rs:568`). |
| 9 | `speedbridge` | `SpeedBridgeEnabled` `:2465` — flag + settings, no managed loop | Frame key `config_map.rs:351` (+ `:352-355`); Chain A | `WIRED` (bridge-side). |
| 10 | `gtbhelper` | `GtbHelperEnabled` `:830-843` (clears the hint on off); hint/count/preview cached on the `Clicker` `:757-759` and shipped as `gtbHint`/`gtbCount`/`gtbPreview` `GameStateClient.cs:1413-1415` | Solver run each frame: `Runtime::poll_gtb` `runtime.rs:719`, called `shell.rs:4530` (Chain D); frame key `config_map.rs:356` | `PARTIAL`. The solve runs, but **the answer never leaves the process**: `Runtime::gtb_answer` (`runtime.rs:962`) and `Runtime::gtb_solves` (`:979`) have no production caller, and `gtbHint`/`gtbCount`/`gtbPreview` are three of the five keys with no source (`config_map.rs:51-57`), so the in-game overlay cannot render the word. |
| 11 | `pixelpartyassist` | `PixelPartyAssistEnabled` `:846-857` → `SyncPixelPartyAssistInputLoop` `:636-642`; runs only while `AutoLook \|\| AutoWalk` `:633-634`; `PixelPartyAssistInputLoop` `:2717-2836`; 120 ms freshness `:631` | Body `loops/pixel_party.rs`, spawned `loops/mod.rs:720`; switch gate `:193`; `walk_enabled`/`steer_enabled` from the live profile `:209-214`; freshness `:32`; frame keys `config_map.rs:357-360` | `WIRED`. |
| 12 | `nametags` | `NametagsEnabled` `:941` — flag + settings | Frame key `config_map.rs:364` (+ `:365-370`); Chain A | `WIRED` (bridge-side). |
| 13 | `nickhider` | `NickHiderEnabled` `:953`; effective only with a non-empty alias — `IsNickHiderActive` `:981` — and that is what ships `GameStateClient.cs:1417` | Frame key derived `config_map.rs:263` → `:365`; alias normalised `crates/aoko-protocol/src/nick_hider.rs` | `WIRED`. Derivation matches `:981` exactly. |
| 14 | `closestplayer` | `ClosestPlayerInfoEnabled` `:2025` | Frame key `config_map.rs:371`; Chain A | `WIRED` (bridge-side). |
| 15 | `fightstatus` | `FightStatusEnabled` `:2037` | Frame key `config_map.rs:372`; Chain A | `WIRED` (bridge-side). |
| 16 | `chestesp` | `ChestEspEnabled` `:1048` + range `:1060` | Frame key `config_map.rs:379` (+ `:380`); Chain A | `WIRED` (bridge-side). |
| 17 | `cheststealer` | `ChestStealerEnabled` `:1076-1090` starts/stops `ChestStealerController`; loop `ChestStealerController.cs:141-224`; 300 ms freshness `:78`, `:163-164`; menu checks `:166`; client-rect mapping `:328-329` | Body `loops/chest_stealer.rs`, spawned `loops/mod.rs:759`; switch gate `:89`; live delay/menu-check `:101-103`; 300 ms freshness `crates/aoko-core/src/chest_stealer.rs:54`, used `loops/chest_stealer.rs:134`; client rect `runtime.rs:1947-1967`; `loop_for(ChestStealer)` `runtime.rs:1355`; frame keys `config_map.rs:381-386` | `WIRED`. Parks (never clicks blindly) when no client rect — matches `ChestStealerCoordinateMapper.cs:20-23`. |
| 18 | `refill` | `RefillEnabled` `:1174-1188` starts/stops `RefillController`; loop `RefillController.cs:148-232`; 300 ms freshness `:85` | Body `loops/refill.rs`, spawned `loops/mod.rs:778`; switch gate `:81`; freshness `crates/aoko-core/src/refill.rs:213`; `loop_for(Refill)` `runtime.rs:1356`; frame keys `config_map.rs:387-388` | `WIRED`. |
| 19 | `blockesp` | `BlockEspEnabled` `:1209` + boxes/tracers/hud/max/range/blocks `:1222-1343` | Frame key `config_map.rs:389` (+ `:390-395`); target serialisation `config_map.rs:264`, `crates/aoko-protocol/src/block_esp.rs` | `WIRED` (bridge-side). |
| 20 | `bedplates` | `BedPlatesEnabled` `:1348` + show-distance/range `:1361-1374` | Frame key `config_map.rs:396` (+ `:397-398`); Chain A | `WIRED` (bridge-side). |
| 21 | `reach` | `ReachEnabled` `:1400` + 6 settings `:1454-1531` | Frame key `config_map.rs:399` (+ `:400-406`); Chain A | `WIRED` (bridge-side). |
| 22 | `velocity` | `VelocityEnabled` `:1531`; settings horizontal/vertical/chance `:1543-1575`, declared `ModuleCatalog.cs:83-88` | Frame key `config_map.rs:407` (+ `:408-410`); Chain A | `WIRED` (bridge-side). |
| 23 | `autototem` | `AutoTotemEnabled` `:1591` + 5 settings `:1603-1663` | Frame key `config_map.rs:411` (+ `:412-416`); Chain A | `WIRED` (bridge-side). |
| 24 | `autorod` | `AutoRodEnabled` `:1679` (flag only, feature lives in the bridge) **and** `AutoRodActionKey` `:1751` whose press sends `moduleAction`/`autoRod` (`InputHooks.cs:371-386`) | Module switch: frame key `config_map.rs:417` (+ `:418-421`), Chain A. Action key: **`MISSING`** — see §2 | `PARTIAL`. The module toggle reaches the bridge; the action key that sends `autoRod` press/release does not, and `aoko_core::auto_rod` (`AutoRodAction`, `action_message`, `release_message`, `ActionTracker`, `AutoRodSettings::from_profile`) has no production caller (§5). |
| 25 | `throwpot` | `ThrowpotEnabled` `:1762` **and** `ThrowpotActionKey` `:1774` → one-shot `moduleAction`/`throwPot` (`InputHooks.cs:389-402`) | Module switch: `config_map.rs:422`; action key: **`MISSING`** — see §2 | `PARTIAL`, same split as row 24. |
| 26 | `autoheal` | `AutoHealEnabled` `:1785` + health/delay `:1798-1814` | Frame key `config_map.rs:423` (+ `:424-425`); Chain A | `WIRED` (bridge-side). |
| 27 | `autotool` | `AutoToolEnabled` `:1830` + 8 settings `:1843-1936`; no managed loop | Frame key `config_map.rs:426` (+ `:427-434`); Chain A | `WIRED` (bridge-side) for the wire. The `AutoToolSettings` wrapper itself was deleted (no production caller). |
| 28 | `antidebuff` | `AntiDebuffEnabled` `:1949` | Frame key `config_map.rs:435`; Chain A | `WIRED` (bridge-side). |
| 29 | `hitdelayfix` | `HitDelayFixEnabled` `:1961` | Frame key `config_map.rs:436`; Chain A | `WIRED` (bridge-side). |
| 30 | `fireballwarning` | `FireballWarningEnabled` `:1973` + box/arrow/sound `:1986-2012` | Frame key `config_map.rs:437` (+ `:438-440`); Chain A | `WIRED` (bridge-side). |
| 31 | `fastplace` | `FastPlaceEnabled` `:2050` (Beta `ModuleCatalog.cs:97`) | Frame key `config_map.rs:441`; Chain A | `WIRED` (bridge-side). |
| 32 | `nohurtcam` | `NoHurtCamEnabled` `:2063` (Beta) | Frame key `config_map.rs:442`; Chain A | `WIRED` (bridge-side). |
| 33 | `sprint` | `SprintEnabled` `:2076` (Beta) | Frame key `config_map.rs:443`; Chain A | `WIRED` (bridge-side). |
| 34 | `tnttimer` | `TntTimerEnabled` `:2089` (Beta) | Frame key `config_map.rs:444`; Chain A | `WIRED` (bridge-side). |
| 35 | `wtap` | `WTapEnabled` `:2102` (Beta) | Frame key `config_map.rs:445`; Chain A | `WIRED` (bridge-side). |
| 36 | `jumpreset` | `JumpResetEnabled` `:2115` + `JumpResetChance` `:2180` (Beta; `ModuleCatalog.cs:102-103`) | Frame key `config_map.rs:446` + `:459`; Chain A | `WIRED` (bridge-side). |
| 37 | `hitselect` | `HitSelectEnabled` `:2128`; read inside the managed `ClickLoop` `while` (`:3218-3227`) so it was live | Frame key `config_map.rs:447`; **live guard read from the switch set** `loops/click.rs:360-366`; `HIT_SELECT_MODULE` `loops/mod.rs:100` | `WIRED`. The guard reads `EnabledFlag::HitSelect`, not the profile copy — the stale-snapshot trap Playbook Phase 1 warns about is already closed here. |
| 38 | `trajectories` | `TrajectoriesEnabled` `:2141` (Beta) | Frame key `config_map.rs:448`; Chain A | `WIRED` (bridge-side). |
| 39 | `murdermystery` | `MurderMysteryEnabled` `:2154` (Beta) | Frame key `config_map.rs:449`; Chain A | `WIRED` (bridge-side). |
| 40 | `breakprogress` | `BreakProgressEnabled` `:2167` (Beta) | Frame key `config_map.rs:450`; Chain A | `WIRED` (bridge-side). |
| 41 | `panic` | `InputHooks.ToggleModule` short-circuits on `panic` → `Clicker.TriggerPanic` (`InputHooks.cs:256-260`); reset list `Clicker.cs:543-593`; then disconnect + `Application.Shutdown()` `:598-605`; key gated by `ShouldBlockModuleKeybinds` like any other (`InputHooks.cs:406`) | GUI action row: `("PanicCard", "Trigger Panic Now") => Shell::panic` (`shell.rs:5704`) → `Shell::panic` (`shell.rs:3679`) → `AppController::panic_reset` (`app.rs:305`) → `Shell::close` (`shell.rs:3697`). **Keybind: `MISSING`** | `PARTIAL / keybind UNWIRED`. `flag_for_id("panic")` is filtered out (`module_catalog.rs:116`, `EnabledFlag::Never`), so `flip_module("panic")` returns `false` (`runtime.rs:1275-1279`) and `dispatch_module_key` (Chain C) can never fire it. `ModuleToggles::toggle`'s panic arm (`toggles.rs:158`) that would have done it is itself dead (§5). Also: managed sets `JitterEnabled = false` `:546` (i.e. `RandomizationMode = Basic`), while `panic_profile_reset` (`toggles.rs:269-286`) clears neither the randomization mode nor the two timing states `:547-548`. |
| 42 | `hudeditor` | `Clicker.HudEditorActive` `Clicker.cs:2614-2625`; toggled by `EditHudButton_Click` `MainWindow.xaml.cs:1406-1409` and by keybind `InputHooks.cs:308`; shipped as `hudEditor` `GameStateClient.cs:1540` | **`MISSING`**. `AppController::set_hud_editor` (`app.rs:259`) has zero production callers. The "Edit HUD" switch (`views/copy.rs:515`) resolves to `hudeditor` → `Runtime::flip_module` → `EnabledFlag::HudEditorActive` in the module set (`app.rs:514`), but the frame's `hudEditor` is read from the atomic (`app.rs:662`, `:697` → `config_map.rs:257`,`:483`), never from that set | **`UNWIRED`** — the switch flips a bit nothing reads. Both the modal mode and the in-game `hudEditor` flag are unreachable. |

---

## 2. Action binds (3/3)

| Bind | Managed trigger + behaviour (`dev:`) | Rust production caller | Status / verified gaps |
| --- | --- | --- | --- |
| `auto_rod_action_key` | `Profile.AutoRodActionKey` `Profile.cs:195`; set through `InputHooks.SetAutoRodActionKey` `InputHooks.cs:136-145` (refuses a key already bound to a module, ends the latch); press → `AutoRodActionLatch.Begin(CanConsumeAutoRodAction())` then `SendAutoRodActionAsync` `InputHooks.cs:371-379`; release → `SendAutoRodReleaseAsync` `:380-385`; wire frames `GameStateClient.cs:977-1032`; `moduleAction` schema `WIRE_CONTRACT.md:246-258` | Capture + conflict check only: `shell.rs:2806-2808` (write), `:2774` (read for the label), `:6651-6680` (collision rules), `views/copy.rs:376` (button). **Dispatch: `MISSING`** | **`UNWIRED`**. No code reads `profile.auto_rod_action_key` to act: `poll_module_keys`/`dispatch_module_key` (Chain C) only scans `profile.module_keys` (`runtime.rs:890-899`). The whole sender exists but is dead: `auto_rod::action_message`/`release_message`/`AutoRodAction`/`ActionTracker` have no production caller, and `commands::MODULE_ACTION` (`crates/aoko-protocol/src/commands.rs:19`) has no builder and no sender anywhere. |
| `throwpot_action_key` | `Profile.ThrowpotActionKey` `Profile.cs:196`; `SetThrowpotActionKey` `InputHooks.cs:147-156`; one-shot press → `SendThrowPotActionAsync` `:389-397`; `GameStateClient.cs:1034-1060` | Same capture path: `shell.rs:2809-2811`, `:2775`, `:6651-6680`. **Dispatch: `MISSING`** | **`UNWIRED`**, same absence as the AutoRod bind. |
| `panic_key` | There is **no** `PanicKey` field in managed: panic is a catalog-only module key. `Profile.ModuleKeys["panic"]` default `0` (`profile.rs:484`, `InputHooks.cs:116`); `GetModuleKey("panic")` `:158-159`; dispatch `InputHooks.cs:256-260` → `Clicker.TriggerPanic` → `Clicker.cs:530-615` | Keybind capture can write it (`shell.rs:2801-2803`), and `profile.module_keys` carries the default (`profile.rs:484`). **Dispatch: `MISSING`** | **`UNWIRED`**. `ModuleToggles::toggle`'s panic arm (`toggles.rs:158`) is dead code; the live dispatcher refuses it. That leaves panic reachable only from the GUI action row (`shell.rs:5704`), never from its keybind — which is exactly the "disarm while the game is focused" case Playbook Phase 4 gates on. |

---

## 3. Loops (`crates/aoko-core/src/loops/`)

| File | Managed counterpart | Rust production caller | Status / verified gaps |
| --- | --- | --- | --- |
| `loops/click.rs` (464 lines) | `Clicker.ClickLoop` `Clicker.cs:3117-3300+` (both engines) | `loops/mod.rs:655-680` (two `LoopHandle::spawn`, names `click-left`/`click-right`) ← `ClickerLoops::start` `loops/mod.rs:629` ← Chain B | `WIRED`. Guards in `clicker/tick.rs:77-140`; hit-select live at `click.rs:360-366`; hold gate `:298-336`; shared `ClickStream` so one button owns the mouse (`loops/mod.rs:641`, claim/release at `click.rs:308`). Gaps: `None`-sense fallback (`:276`), unsent `clicking` key. |
| `loops/aim.rs` (195) | `AimAssistLoop` `Clicker.cs:2657-2715` | `loops/mod.rs:694` (name `aim-assist`) ← Chain B | `WIRED`, `PARTIAL` on the hold condition (§1 row 6). |
| `loops/triggerbot.rs` (395) | `TriggerbotLoop` `Clicker.cs:2837-2966+` | `loops/mod.rs:740` (name `triggerbot`) ← Chain B | `WIRED`. |
| `loops/pixel_party.rs` (317) | `PixelPartyAssistInputLoop` `Clicker.cs:2717-2836` | `loops/mod.rs:720` (name `pixel-party`) ← Chain B | `WIRED`. |
| `loops/chest_stealer.rs` (297) | `ChestStealerController.RunAsync` `ChestStealerController.cs:141-224` | `loops/mod.rs:759` (name `chest-stealer`) ← Chain B | `WIRED`. |
| `loops/refill.rs` (264) | `RefillController.RunAsync` `RefillController.cs:148-232` | `loops/mod.rs:778` (name `refill`) ← Chain B | `WIRED`. |
| `loops/mod.rs` (985) | `Clicker.Stop` `:514-523`, the five arm/stop paths | `ClickerLoops::start` `:629` ← `Runtime::start_loops` `runtime.rs:1234` ← `wants_loops` `:1180` ← Chain B | `WIRED`. Cross-cutting gap: `LoopSense::module_enabled`/`loop_configs`/`physical_mouse` are all `Option` with a permissive default (`:195-197`, `:208-210`, `:227-229`) — Playbook Phase 1 task 4. |
| `loops/tests.rs` (1895) | — | `#[cfg(test)] mod tests;` (`loops/mod.rs:51-52`) | Test-only by construction; not a loop body. Listed for completeness of the directory. |

---

## 4. Bridge actions (5/5)

| Action | Managed trigger + behaviour (`dev:`) | Rust production caller | Status / verified gaps |
| --- | --- | --- | --- |
| `reloadMappings` | `ReloadMappingsButton_Click` `MainWindow.xaml.cs:1398-1404`: return unless `SupportsSetting("reloadMappingsNonce")`, then `RequestBridgeMappingReload` (`GameStateClient.cs:238-242` bumps the nonce); the bridge re-reads mappings on a nonce change (`McInjector/src/main/cpp/bridge_261.cpp:472`, `:724-726`); key in the frame `GameStateClient.cs:1433` | Button `Shell::reload_mappings` (`shell.rs:3645-3658`, capability gate `:3652`, nonce `:3656`) → `AppController::request_mapping_reload` (`app.rs:283`) → frame field (`app.rs:663`, `:698`) → Chain A | `WIRED`. Gate is truthful: `reloadmappingsnonce` is advertised by the modern bridge only (`McInjector/src/main/cpp/bridge_capabilities.h:21`) and matched case-insensitively (`capabilities.rs:609`, `:622`), so it greys out against the legacy bridge exactly as managed did. |
| `account.getSession` | `GameStateClient.SendGetSessionAsync` `GameStateClient.cs:1071-1083` → `AccountCommand.GetSession` → `accountCommand` line; gate `AccountsView.xaml.cs:78-82`; wire `WIRE_CONTRACT.md:275-290`, `:1543` | Capability gate only: `shell.rs:2274` (`action_supported`). **Sender: `MISSING`** | **`UNWIRED`**. `TransportClient::send_account_command` (`crates/aoko-protocol/src/codec.rs:277-285`) and `build_account_command_line` (`commands.rs:181`) exist with **no production caller** — the only callers are `crates/aoko-protocol/tests/game_state_client_seam.rs:187`. `Runtime` exposes no command channel: the `TransportClient` lives on the ingest thread (`ingest.rs:782`) and `Ingest` has no send API (`ingest.rs:571-580`, `:602-680`). |
| `account.setSession` | `GameStateClient.SendSetSessionAsync` `:1087-1105` → `AccountCommand.SetSession`; gate `AccountsView.xaml.cs:78-82` | Capability gate `shell.rs:2272`; the press (`shell.rs:3765`) only sets `pending_account_switch`, which nothing consumes (`shell.rs:3349` has no caller). **Sender: `MISSING`** | **`UNWIRED`**, identical cause to `account.getSession`. |
| `account.restoreSession` | `GameStateClient.RestoreSessionAsync` `:1107-1108` | None at all: `ACCOUNT_RESTORE_SESSION` appears only in `capabilities.rs:33`/`:46` and tests, and the button (`accounts_view.rs:571`) calls `Shell::accounts_restore_session` (`shell.rs:3779`) which sets `pending_account_switch` (`shell.rs:3781`) — a flag only `Shell::pending_account_switch` (`shell.rs:3349`) reads, and that accessor has **no caller anywhere**. **Sender: `MISSING`** | **`UNWIRED`**: the constant is referenced only by `capabilities.rs:33`/`:46` and `tests/bridge_capabilities.rs`. |
| `server.join` | `GameStateClient.JoinServerAsync` `:1110-1128` (validates host/port, then `BridgeCommandWire.BuildServerCommandLine`); gate `ServersView.xaml.cs:50-53`; wire `WIRE_CONTRACT.md:292-300`, `:1546` | Capability gate only: `shell.rs:2257` → `views/servers_logic::evaluate_join_state`. **Sender: `MISSING`** | **`UNWIRED`**. `send_server_command` (`codec.rs:287-296`) / `build_server_command_line` (`commands.rs:210`) have no production caller; only `tests/game_state_client_seam.rs:201`. The Join button's enabled state is real, the press does nothing. |

---

## 5. Dead code and unwired production surfaces (Phase 1 input)

Verified by workspace-wide `grep -w` with the test regions excluded. Each line is a production symbol with **zero** production callers.

| Item | Declared at | Evidence |
| --- | --- | --- |
| `AppController::set_hud_editor` | `crates/aoko-core/src/app.rs:259` | only `app.rs` itself + docs; the frame reads the atomic directly (`app.rs:662`) |
| `Runtime::gtb_answer` | `crates/aoko-app/src/runtime.rs:962` | only `runtime.rs` docs |
| `Runtime::gtb_solves` | `runtime.rs:979` | only `runtime.rs` |
| `aoko_core::auto_rod` (whole module) | `auto_rod.rs:37-326` | `action_message` `:106`, `release_message` `:124`, `AutoRodAction` `:181`, `ActionTracker` `:252`, `AutoRodSettings::from_profile` `:88` — callers are `auto_rod.rs` tests only |
| `aoko_core::auto_tool::AutoToolSettings` | `auto_tool.rs:25-128` | DELETED: `from_profile` `:99`, `apply_to` `:115` were tests-only |
| `aoko_core::resources` (exclusive-resource discipline) | `resources.rs:111-260` | DELETED: `ResourceLocks::begin_hotbar_transaction` `:215` had no production caller; the discipline lives in the bridge arbiter |
| `aoko_core::clicker::toggles::ModuleToggles` + `toggle` + `panic_reset` | `toggles.rs:77`, `:153`, `:296` | `aoko-app` constructs none (`runtime.rs:11-15`); `AppController::panic_reset` applies `PANIC_ON`/`PANIC_OFF` itself (`app.rs:305-329`) |
| `TransportClient::send_account_command` / `send_server_command` | `crates/aoko-protocol/src/codec.rs:277`, `:287` | only `tests/game_state_client_seam.rs` |
| `commands::MODULE_ACTION` | `crates/aoko-protocol/src/commands.rs:19` | no builder, no sender; `moduleAction` is never emitted |
| Frame keys with no source: `perfDiagnostics`, `clicking`, `gtbHint`, `gtbCount`, `gtbPreview` | `crates/aoko-core/src/config_map.rs:51-57` | always the payload default; pinned in both directions by that module's test |

---

## 6. Cross-cutting gaps handed to Phase 1

1. **`Option<bool>`-style bypasses in `LoopSense`** (`loops/mod.rs:195-197` `module_enabled`, `:208-210` `loop_configs`, `:227-229` `physical_mouse`). Every body reads `== Some(false)`, so a sense answering `None` runs with no switch, no settings and no hold signal. The production `ControllerSense` answers `Some`, which is why this has not bitten yet. Playbook Phase 1 task 4.
2. **`HudEditorActive` is a phantom switch** (§1 row 42). Either route `set_module_enabled(HudEditorActive)` into `set_hud_editor`, or stop the switch from claiming it.
3. **`panic` has a GUI path and no keybind** (§2). Also missing from the reset: the randomization mode (`Clicker.cs:546`) and the two timing states (`:547-548`).
4. **No outbound command channel from the UI to the bridge.** `reloadMappings` is the only one that works, because it rides the `config` frame as a nonce. The four command actions need one, and the sender is the ingest thread that owns the `TransportClient`.
5. **`auto_left_clicking` is a switch, not a stream** (§1 row 6).
6. **Three frame keys carry stale/absent runtime state**: `clicking` (§1 row 1) and the three GTB keys (§1 row 10).
7. **`armed`/`left` collapsed to one flag** — recorded at `runtime.rs:1285-1301`, kept deliberately; Phase 1 must not "fix" one side alone.

---

## 7. Phase 0 exit gate

| Requirement | Evidence | Observed |
| --- | --- | --- |
| Every catalog module listed | §1 has one row per entry of `pub const ALL: [Entry; 42]` (`module_catalog.rs:308-552`) | `grep -cE '^\| [0-9]+ \|'` → **42**; catalog ids extracted → **42**; ids in catalog but absent from this file → **0**; ids in this file but absent from the catalog → **0** |
| Every action bind listed | §2 | **3** rows (`grep -c '^| \`'` over §2) |
| Every loop listed | §3, one row per file in `crates/aoko-core/src/loops/` | **8** rows, **8** files on disk (`ls crates/aoko-core/src/loops/*.rs \| wc -l`), incl. `mod.rs` and `tests.rs` |
| Every bridge action listed | §4 | **5** rows |
| `UNWIRED` flagged where only tests exist | §1 row 42 (`hudeditor`), §2 all three binds, §4 four of five command actions, plus the 10 dead symbols in §5 | every such row carries the word `UNWIRED` and the grep that proves it |
| Every `file:line` resolves to the symbol claimed | spot-checked by `sed -n '<line>p' <file>` on each cited line after drafting; 24 citations were wrong on the first pass (`armed`/`right`/`clicking` offsets, three `LoopSense` defaults, `loop_for` arms, `is_gui_visible`, `set_hud_editor` range) and were corrected from disk | no row rests on a summary |

Commands used for the counts above (repo root):

```
$ awk 'NR>=308 && NR<=552' crates/aoko-protocol/src/module_catalog.rs \
    | grep -oE '^\s+"[a-z]+",$|entry\("[a-z]+"' | grep -oE '"[a-z]+"' | tr -d '"' | sort -u | wc -l
42
$ grep -cE '^\| [0-9]+ \|' docs/rust/CORE_AUDIT.md
42
$ sed -n '/## 2. Action binds/,/## 3/p' docs/rust/CORE_AUDIT.md | grep -c '^| `'    # 3
$ sed -n '/## 3. Loops/,/## 4/p'       docs/rust/CORE_AUDIT.md | grep -c '^| `loops/' # 8
$ sed -n '/## 4. Bridge actions/,/## 5/p' docs/rust/CORE_AUDIT.md | grep -c '^| `'   # 5
```

Phase 0 stops here. No Phase 1 work (`AokoRuntime` extraction, loop supervision, the §6 parity fixes) has been started, and `crates/aoko-app`, `crates/aoko-tauri` and `ui/` are untouched.
