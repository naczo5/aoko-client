# Migration checklist (Phases 1 and 2)

Live status of every row of [`TAURI_ORCHESTRATOR_PLAYBOOK.md`](TAURI_ORCHESTRATOR_PLAYBOOK.md)
section 3, and of every `UNWIRED`/dead row in [`CORE_AUDIT.md`](CORE_AUDIT.md). Kept current as the
work landed. Sections 1 to 4 are Phase 1's record, unchanged; the Phase 2 record starts at the
rule below them.

Legend: **WIRED** = a production caller outside `#[cfg(test)]` plus a test that fails without it.
**PARTIAL** = the caller exists and a piece of the managed behaviour is still missing, named in the
row. **UNWIRED** = the audit's finding still stands.

## 1. Playbook section 3, item by item

| # | Item | Status | Where | Test |
| --- | --- | --- | --- | --- |
| 1 | Runtime orchestration out of `crates/aoko-app/src/runtime.rs` into `crates/aoko-core/src/runtime/`, by domain | WIRED | `runtime/mod.rs` (struct, constructors, switches, `flip_module`), `link.rs` (dial, status), `keys.rs` (hook drain), `actions.rs` (AutoRod/Throwpot/panic), `commands.rs` (outbound channel), `supervision.rs` (bundle, playtime), `surfaces.rs`, `foreground.rs`, `sense.rs`, `gtb.rs`, `stats.rs`; `aoko-app`'s `runtime.rs`/`ingest.rs` are re-export shims | `runtime/tests/*` (state, link, supervision, surfaces, sense, gtb, stats, keys, actions), `tests/runtime_e2e.rs` |
| 2 | `WH_KEYBOARD_LL`/`WH_MOUSE_LL` on a dedicated OS thread with a real `GetMessageW` pump | WIRED | `crates/aoko-platform/src/windows/hooks.rs` (`install_hooks`/`uninstall_hooks`, `pump`, `HookThread`); `windows/input.rs` keeps the procedures and the queue | `windows::hooks::tests::the_hook_pump_runs_on_its_own_thread_and_stops_on_uninstall` (runs under wine), `concurrent_installs_never_leave_more_than_one_pair` |
| 3a | `auto_rod_action_key` / `throwpot_action_key` dispatch as `moduleAction` frames | WIRED | `runtime/actions.rs` (`dispatch_action_key`, `dispatch_auto_rod`, `dispatch_throw_pot`), reached from `Runtime::poll_module_keys` → `press_virtual_key`/`release_virtual_key`; outbound path `runtime/commands.rs` (`CommandChannel`, `CommandSender`, `Runtime::send_command`) fed by `ingest/channels.rs` (`SocketChannel`, `QueueChannel`) | `runtime/tests/actions.rs` (press+release, held key, gate refusal, throwpot one-shot), `tests/runtime_e2e/binds.rs::the_auto_rod_action_key_reaches_the_socket` |
| 3b | `panic` keybind reaches `AppController::panic_reset`, the shell's close, and restores what `Clicker.cs:543-548` resets | WIRED | `runtime/keys.rs` (`is_panic_key`, `dispatch_panic_key`), `runtime/actions.rs::panic` (stops the bundle, resets, raises the shell flag), `app.rs::panic_reset` (now also sets `RandomizationMode = Basic`); the shell's `take_panic_request` closes the window | `runtime/tests/actions.rs::the_panic_key_resets_the_modules_and_asks_the_shell_to_close`, `tests/runtime_e2e/binds.rs::the_panic_key_stops_the_session`, `modules.rs::panic_stops_every_body_and_clears_the_switches` |
| 3c | `hudeditor` switch routes into the mode the frame reads | WIRED | `runtime/mod.rs::flip_module` calls `AppController::set_hud_editor` for `hudeditor` instead of writing an `EnabledFlag` nobody reads | `runtime/tests/actions.rs::the_hud_editor_switch_writes_the_mode_the_frame_reads` |
| 3d | The four bridge commands reach the link | WIRED | `runtime/commands.rs::send_account_command`/`send_server_command`; production callers in `aoko-app/src/shell.rs`: `accounts_use_selected` (`setSession`), `accounts_restore_session` (`restoreSession`), `reload_accounts` (`getSession`), `join_direct`/`join_selected` (`serverCommand`) | `runtime/tests/actions.rs::account_and_server_commands_reach_the_link`, `tests/runtime_e2e/link.rs::account_and_server_commands_reach_the_socket` |
| 3e | Aim assist's `auto_left_clicking` is the live click stream | WIRED | `AppController` owns the `ClickStream`; `Runtime::start_loops` hands it to the bundle and to `ControllerSense::with_click_stream`; `left_clicking` reads `ClickActivity::Left` (`Clicker.cs:249`) | `runtime/tests/sense.rs::auto_left_clicking_is_the_running_stream_not_the_auto_clicker_switch` |
| 3f | GTB frame keys and the solved word | WIRED (frame) | `Runtime::poll_gtb` publishes `mask`/`count`/`preview` into `AppController::set_gtb_frame`; `config_map::payload` ships `gtbHint`/`gtbCount`/`gtbPreview`; `clicking` ships `AppController::is_clicking` | `config_map::tests::every_payload_key_has_a_live_source`, `runtime/tests/gtb.rs` |
| 4 | `LoopSense` loses the `None`-means-enabled fallbacks | WIRED | `loops/mod.rs`: `module_enabled -> bool`, `loop_configs` and `physical_mouse` are required (no default bodies); implementors state their answer (`ControllerSense`, `StoreSense`, `StaticSense`, `LiveSense`, `FixedSense`, bench `Foreground`) | `loops/tests.rs` click suites now hold a button; `perf::tests::one_click_tick_allocates_nothing` holds the left button |
| 5 | `crates/aoko-core/tests/runtime_e2e.rs` over a real loopback TCP bridge and a scripted backend | PARTIAL | `tests/runtime_e2e.rs` + `runtime_e2e/{link,binds,modules}.rs`, 15 tests | **Coverage gap**: aim assist, triggerbot, chest stealer, refill and Pixel Party have no dedicated e2e test yet; their unit suites (`loops/tests.rs`) cover the bodies, and the bundle-wide e2e tests prove silence while disarmed |

## 2. `CORE_AUDIT.md` rows

Rows not listed here were already `WIRED` in Phase 0 and are untouched.

| Row | Symbol | Status | Evidence |
| --- | --- | --- | --- |
| §1.6 | `aimassist` / `auto_left_clicking` | WIRED | `runtime/sense.rs::left_clicking`, `AppController::click_stream` |
| §1.10 | `gtbhelper` / hint, count, preview | WIRED | `runtime/gtb.rs::poll_gtb` → `AppController::set_gtb_frame` → `config_map.rs` |
| §1.24 | `autorod` action key | WIRED | `runtime/actions.rs`, e2e `the_auto_rod_action_key_reaches_the_socket` |
| §1.25 | `throwpot` action key | WIRED | `runtime/actions.rs::dispatch_throw_pot`, `runtime/tests/actions.rs` |
| §1.41 | `panic` | WIRED | `runtime/actions.rs::panic`, `app.rs::panic_reset` |
| §1.42 | `hudeditor` | WIRED | `runtime/mod.rs::flip_module` |
| §2 | the three action binds | WIRED | as §1.24/25/41 |
| §4 | `account.getSession`, `account.setSession`, `account.restoreSession`, `server.join` | WIRED | `shell.rs` call sites named in 3d |
| §5 | `AppController::set_hud_editor` | WIRED | `flip_module` |
| §5 | `Runtime::gtb_answer` | **UNWIRED** | the getter has no caller: the frame now carries the same value from the controller (`AppController::gtb_frame`), which is the bridge's reader. The GUI label that would call it is Phase 3 |
| §5 | `Runtime::gtb_solves` | **UNWIRED** | work evidence for tests only; no production reader in Phase 1 |
| §5 | `aoko_core::auto_rod` | WIRED | `runtime/actions.rs` |
| §5 | `aoko_core::auto_tool::AutoToolSettings` | **UNWIRED** | out of Phase 1's four binds; the AutoTool loop is not in the seven bodies |
| §5 | `aoko_core::resources` | **UNWIRED** | `begin_hotbar_transaction` has no production caller; the exclusive-resource discipline is not yet taken by the AutoRod/Throwpot path |
| §5 | `clicker::toggles::ModuleToggles` | **UNWIRED** | `AppController` applies `PANIC_ON`/`PANIC_OFF` itself; the managed-shaped wrapper stays test-only |
| §5 | `TransportClient::send_account_command` / `send_server_command` | **UNWIRED (deviation)** | the shipped path cannot use them: the reader thread owns the only `TransportClient`, so `runtime/commands.rs` builds the same line and writes through `CommandChannel`. The `TransportClient` methods remain for the seam test |
| §5 | `commands::MODULE_ACTION` | **UNWIRED (by design)** | the constant names the frame type; the builder is `aoko_core::auto_rod::action_message`, because the payload is the AutoRod settings struct, which `aoko-protocol` does not own |
| §5 | frame keys `perfDiagnostics`, `clicking`, `gtbHint`, `gtbCount`, `gtbPreview` | WIRED except `perfDiagnostics` | `clicking` + the three `gtb*` keys are wired (3f). `perfDiagnostics` has no profile field and no switch: `config_map`'s no-source list says so in both directions |

## 3. Known deviations and open items

- **One flag where managed had two.** `armed` reports the left clicker, so `PANIC_ON` turning it on
  is the panic's definition rather than a second `IsArmed` bit. `Runtime::panic` stops the loop
  bundle, which is what keeps a held button from clicking after the key.
- **`ClickStream` is owned by `AppController`,** not by the loop bundle: the frame's `clicking` and
  the aim assist's `auto_left_clicking` are two readers of one cell.
- **e2e coverage gap** named in 1.5. Every module has a unit suite and the bundle has e2e tests for
  disarmed/armed/release/menu/unfocus/panic; aim, triggerbot, chest stealer, refill and Pixel Party
  do not yet have their own loopback-bridge test.
- **`runtime::tests::actions::account_and_server_commands_reach_the_link` flaked twice** under the
  full-suite parallelism (5 s deadline, 10/10 green in isolation, green in the standalone suite
  runs). The pump drains the outbound queue between reads, so the wait is a read tick; on a loaded
  box with ~320 tests that tick can exceed the deadline. Not weakened: the deadline stands and the
  flake is recorded here rather than hidden.
- **`crates/aoko-app`'s `shell.rs` was touched** only to add the four command call sites and the
  two private helpers; no view, no layout, no Tauri code.

## 4. Gate record

Recorded from the runs at the end of Phase 1; the raw output is in the handoff.

| Gate | Command | Result |
| --- | --- | --- |
| Tests | `cargo test --workspace` | **pass** — 34 suites, 1478 passed, 0 failed, `EXIT=0` (`aoko-core` 322 lib + 16 e2e, `aoko-app` 561 + 3 perf, `aoko-platform`, `aoko-protocol`; 5 ignored by design) |
| Lints | `cargo clippy --workspace --all-targets -- -D warnings` | **pass** — `Finished`, `EXIT=0`, no diagnostics |
| Windows | `CARGO_TARGET_X86_64_PC_WINDOWS_GNU_RUNNER=wine cargo test -p aoko-platform --target x86_64-pc-windows-gnu` | **pass** — 236 passed, 0 failed, plus 1 in the integration target; `EXIT=0` |

### The exit gate: not met

The three commands are green, but the phase's exit condition — *every* `CORE_AUDIT.md` row has a verified production caller **and** an E2E test — is **not** satisfied:

- eight §5 symbols still have no production caller (`gtb_answer`, `gtb_solves`, `AutoToolSettings`, `resources::begin_hotbar_transaction`, `ModuleToggles`, both `TransportClient` command methods, `commands::MODULE_ACTION`), each with its reason in the §2 table;
- `perfDiagnostics` still has no source;
- aim assist, triggerbot, chest stealer, refill and Pixel Party have unit suites but no dedicated test in `crates/aoko-core/tests/runtime_e2e.rs`.

Per the playbook's gate rule the chain stops here: no Phase 2 thread was launched.

The migration owner then directed the chain on anyway. Phase 2 inherits that debt rather than
closing it; `P2.3` repeats every item so it cannot be lost between the two records.

---

# Phase 2 migration checklist

[`TAURI_ORCHESTRATOR_PLAYBOOK.md`](TAURI_ORCHESTRATOR_PLAYBOOK.md) section 3 Phase 2, in the
ledger shape `PHASE_CHAIN.md` section 6 asks for. Paths are relative to the repository root.

Status vocabulary for this phase, because the host layer and the window ship at different times:

- **WIRED** — a caller outside `#[cfg(test)]` in the shipped window (`ui/`) or on the tick
  thread, plus a test that fails without it.
- **REGISTERED** — the command is in `generate_handler!`, typed in `ui/src/ipc/commands.ts`, and
  compared with it by the contract test, but nothing in `ui/` calls it yet. Its first caller is
  a Phase 3 tab, which may not change Rust.
- **REFUSING** — the command exists, is typed, and answers `notBacked` with the reason, because
  the file it would write still has its only writer in `crates/aoko-app` (Phase 4 deletes that
  crate). It refuses rather than opening a second writer.

## P2.1 Playbook section 3 Phase 2, item by item

| # | Item | Phase | Ground truth ref | Production caller | Automated test | Visual/live check | Status |
| --- | --- | --- | --- | --- | --- | --- | --- |
| 1 | `crates/aoko-tauri`, Tauri v2 | 2 | playbook §3 P2.1 | `Cargo.toml:8` (workspace member), `crates/aoko-tauri/src/lib.rs:35` (`run`, the `tauri::Builder`), `tauri.conf.json:7` (`frontendDist`), `:17-18` (1020×760), `:27` (csp), `capabilities/default.json` (`core:default`, window `main` — the same label as `lib.rs:30`) | `lib.rs:118` `the_main_window_label_is_the_one_the_capability_file_grants` | `cargo check -p aoko-tauri` with `ui/dist` **absent**, `EXIT=0` (see P2.5) | WIRED |
| 2 | `ui/`, Vite + React + TS strict | 2 | playbook §3 P2.1 | `ui/package.json:7-12`, `ui/tsconfig.json:8` (`"strict": true`), `ui/vite.config.ts`, `ui/src/main.tsx` | `npm --prefix ui run typecheck`, `npm --prefix ui run build`, `npm --prefix ui run test:contract` (6) | built `dist/`: 234.38 kB js, 5.02 kB css | WIRED |
| 3 | `bootstrap()` | 2 | playbook §3 P2.2 | `commands/bootstrap.rs:16` → `host/snapshot.rs:38`; DTOs in `ipc/bootstrap.rs` | `tests/ipc_contract.rs::a_bootstrap_payload_round_trips_through_the_typed_structs`, `ipc/bootstrap.rs::the_bootstrap_keys_are_camel_case_and_stable` | `ui/src/hooks/useHost.ts:55` (first paint) | WIRED |
| 4 | `set_module_enabled(id, enabled)` | 2 | playbook §3 P2.2 | `commands/modules.rs:14` → `host/ops.rs:37` (`Runtime::flip_module`) | `host/ops.rs::a_module_switch_flips_the_controller_and_refuses_an_unknown_id` | `ui/src/App.tsx:92` | WIRED |
| 5 | `update_profile(patch)`, validated and clamped in Rust, persisted asynchronously, pushed to the bridge | 2 | playbook §3 P2.2 | `commands/profile.rs:13` → `host/ops.rs:56` → `aoko_protocol::profile::apply_patch` (`crates/aoko-protocol/src/profile.rs:2006`); persistence `host/profiles.rs:185` (`AutoSaver::start`), `:214` (`queue`, latest-wins) | `host/ops.rs::a_slider_patch_is_clamped_and_an_unknown_key_is_refused`, `host/profiles.rs::queueing_replaces_a_document_that_has_not_been_written_yet`, `::the_auto_saver_writes_the_document_it_was_handed` | `ui/src/App.tsx:102`; the clamped value returns in the same call | WIRED |
| 6 | `set_module_keybind` / `set_action_keybind` / `start_keybind_capture` / `cancel_keybind_capture` (mouse X1/X2, Escape unbinds) | 2 | playbook §3 P2.2 | `commands/keybinds.rs:16,29,45,54` → `host/ops.rs:75,104,120,128`; capture state in `aoko-core` (`runtime/keys.rs:47` `KeyCapture`, `:182` `begin_key_capture`, `:203` `take_captured_key`, `:208` `capture_press`), drained by `host/core.rs:77` and reported on the event | `host/ops.rs::a_second_bind_on_one_key_is_refused_and_clearing_is_allowed`, `::an_action_bind_refuses_a_key_a_module_holds_and_reports_the_table`, `::an_unknown_action_and_an_out_of_range_code_are_refused`, `::a_capture_targets_a_module_or_an_action_and_nothing_else`; `aoko-core`'s `runtime/tests/keys.rs:368`, `:400`, `:415` (a capture records instead of dispatching, a side button keeps its VK, a cancelled capture dispatches again) | `ui/src/App.tsx` capture chip; unbind is `vk: 0` | WIRED (module key); REGISTERED (`set_action_keybind`, `cancel_keybind_capture`, `keybind_list`) |
| 7 | `inject_target(pid)` / `list_targets()` / `reload_mappings()` | 2 | playbook §3 P2.2 | `commands/targets.rs:14,23,36` → `host/targets.rs:56,74,104` | `host/targets.rs::the_target_row_carries_the_managed_label_and_the_join_gate`, `::reloading_mappings_refuses_when_the_bridge_does_not_advertise_it` | `ui/src/App.tsx` (reload button) | WIRED (reload); REGISTERED (`list_targets`, `inject_target` — a process picker is Phase 3) |
| 8 | `profile_list` / `profile_load` / `profile_save` / `profile_delete` / `open_configs_folder` | 2 | playbook §3 P2.2 | `commands/configs.rs:13,22,34,43,55` → `host/ops.rs:147,155,179,193,203`; `aoko_platform::profile::ProfileStore::delete_profile` (`crates/aoko-platform/src/profile.rs:227`) added because the store had no delete | `host/ops.rs::the_config_commands_round_trip_through_a_real_directory`, `host/profiles.rs::a_config_round_trips_through_the_store_and_the_listing_follows`, `aoko-platform`'s two profile tests | `ui/src/App.tsx` (config row: load / save / delete / folder) | WIRED (`profile_list` is REGISTERED; the list arrives in `bootstrap`) |
| 9 | `palette_list` / `palette_apply` / `palette_save` / `palette_delete` | 2 | playbook §3 P2.2 | `commands/bootstrap.rs:22`; `commands/palettes.rs:26,39,48` → `host/ops.rs:226` (`apply_palette` writes `guiTheme` through `update_profile`), `:236` (`custom_palette_refusal`); the table is `aoko_protocol::palettes` (`crates/aoko-protocol/src/palettes.rs:144`, 18 rows × `:124` 10 roles) | `host/ops.rs::applying_a_builtin_palette_writes_the_profile_theme_and_custom_ones_refuse`, `host/snapshot.rs::the_palette_list_is_the_protocol_table_with_ten_hex_roles`, `tests/ipc_contract.rs::the_palette_table_crosses_with_ten_roles_per_row` | `ui/src/App.tsx:115-120` (select), `:59` (`data-palette`) | WIRED (`list`, `apply`); REFUSING (`save`, `delete` — user palette store, see P2.4) |
| 10 | `account_*` | 2 | playbook §3 P2.2 | `commands/accounts.rs:19,28` are real (`account.getSession`, `account.restoreSession` over the link); `:37,49,61,74` refuse | `host/ops.rs::the_bridge_commands_refuse_rather_than_dropping_a_frame_on_a_floor`, `host/core.rs::a_headless_core_still_refuses_the_store_commands_by_name` | `ui/src/App.tsx` (session row) | WIRED (`getSession`, `restoreSession`); REFUSING (`list`, `save`, `remove`, `use`) |
| 11 | `server_*` | 2 | playbook §3 P2.2 | `commands/servers.rs:18` is real (`server.join`); `:27,39,51` refuse | as row 10 | `ui/src/App.tsx` (join row) | WIRED (`join`); REFUSING (`list`, `save`, `remove`); no `server_ping`, see P2.4 |
| 12 | `stats_reset()` | 2 | playbook §3 P2.2 | `commands/stats.rs:10` → `host/ops.rs:245` (`Runtime::reset_stats`) | `aoko-core`'s stats suite owns the counter; the handler is asserted through `host/core.rs::a_headless_tick_drives_the_solver_and_the_hook_without_a_platform` | `ui/src/App.tsx` (stats panel) | WIRED |
| 13 | `window_controls` (minimize / maximize / close / drag) | 2 | playbook §3 P2.2 | `commands/window.rs:16` (the longest handler in the crate at 11 lines: a `match` onto Tauri's `Window`) | **none** — `tauri::Window` cannot be built in a unit test; the string action is the whole surface | `ui/src/App.tsx` (title-bar buttons) | WIRED, untested (recorded in P2.4) |
| 14 | The rest of the surface: `module_list`, `get_profile`, `keybind_list`, `state_snapshot`, `palette_list`, `list_targets`, `inject_target`, `set_action_keybind`, `cancel_keybind_capture` | 2 | playbook §3 P2.2 | `commands/` (35 handlers, `lib.rs:44-80`) | `tests/ipc_contract.rs::the_registered_handlers_are_exactly_the_commands_the_ui_calls` compares all 35 with the UI table; `host/snapshot.rs::every_catalog_module_reaches_the_module_state_list_once`, `ipc/catalog.rs`'s four | none yet | REGISTERED (see P2.4) |
| 15 | One throttled `aoko://state` (15-20 Hz ceiling, suppressed while minimised) with connection, capabilities, module flags, stats, GTB text, ping | 2 | playbook §3 P2.3 | `ipc/mod.rs:30` (`STATE_EVENT`), `:36` (`STATE_EVENT_PERIOD_MS = 50`, i.e. 20 Hz), `:43` (`TICK_PERIOD_MS = 16`); thread `host/mod.rs:34`, emit-beside-the-lock `:44-58`, suppression `lib.rs:125` (`is_minimized` / `is_visible` before `emit`); payload `host/snapshot.rs:76` | `host/mod.rs::the_tick_thread_publishes_state_events_until_it_is_stopped`, `host/core.rs::the_sequence_counter_moves_once_per_event`, `ipc/state.rs::the_state_event_round_trips_through_json` + `::the_keys_are_camel_case_so_the_ts_interface_mirrors_them`, `tests/ipc_contract.rs::the_state_event_shape_is_a_subset_of_what_the_ui_reads_per_frame` | `ui/src/hooks/useHost.ts:67` (`listen<StateEvent>`) | WIRED |
| 16 | Keep `crates/aoko-tauri` thin; a handler past 40 lines moves its logic into `aoko-core` | 2 | playbook §3 P2.4 | the longest command handler is `commands/window.rs:16` at **11 lines**; the rest are 3-7. Behaviour that needed to exist went into the owning crate, not the host (P2.2) | the handler-set test plus `commands/mod.rs`'s doc state the rule | — | WIRED |
| 17 | Exit gate: the three commands | 2 | playbook §3 P2 exit gate | — | `cargo check -p aoko-tauri`, `npm --prefix ui run typecheck`, `npm --prefix ui run build` | P2.5 | **pass**, `EXIT=0` each |
| 18 | Exit gate: the automated IPC contract test over every catalog module id | 2 | playbook §3 P2 exit gate | `crates/aoko-tauri/tests/ipc_contract.rs` (9 tests) and `ui/scripts/contract.test.mjs` (6) | `every_catalog_module_id_crosses_the_boundary_in_order`, `the_registered_handlers_are_exactly_the_commands_the_ui_calls`, `the_committed_snapshot_matches_the_compiled_contract`, `every_rust_payload_has_a_typescript_interface_with_exactly_its_fields` | both green | **pass** |

The contract document is generated, not written: `crates/aoko-tauri/src/ipc/contract.rs:30`
(`snapshot`) emits 42 module ids, 18 palette names, 10 roles, 144 patch keys, 4 error codes, the
event name and its two periods, and the field names of 21 payload shapes;
`cargo run -p aoko-tauri --bin ipc_snapshot` (`npm --prefix ui run contract:snapshot`) rewrites
`ui/src/ipc/contract.snapshot.json`, and `ui/src/ipc/contract.ts` derives `MODULE_IDS`,
`PALETTE_NAMES`, `PATCH_KEYS` (`:21` onward) and `STATE_EVENT` (`:25`) from it rather than
repeating a list.

## P2.2 What moved out of the host, and why

A Tauri host that clamps, resolves palettes or captures keys itself would be a second
implementation of rules `aoko-core` and `aoko-protocol` already own. Four pieces were therefore
added to the crate that owns the rule, and the host only calls them:

| Piece | From | To | Why | Test |
| --- | --- | --- | --- | --- |
| The 18 × 10 palette table | `crates/aoko-app/src/theme/mod.rs` (a `NAMES` const and 18 literal rows) | `crates/aoko-protocol/src/palettes.rs:144` (`BUILTIN_PALETTES`), `:223` `builtin`, `:231` `builtin_names`, `:240` `builtin_hex_roles`; `aoko-app`'s `theme/mod.rs:489` now maps the protocol table | Phase 3 turns palette roles into CSS custom properties and **may not change Rust**, so the table had to cross a crate boundary once, here | `palettes.rs`'s three tests, `host/snapshot.rs::the_palette_list_is_the_protocol_table_with_ten_hex_roles` |
| Patch application and its key list | — (new) | `crates/aoko-protocol/src/profile.rs:1985` (`ProfilePatch`), `:2006` (`apply_patch`), `:2061` (`patch_keys`) | The IPC patch must be clamped by the same code that loads a config file; a per-field clamp table in the host would drift from `load_profile` on the first change | `profile.rs`'s `apply_patch_tests`, `host/ops.rs::a_slider_patch_is_clamped_and_an_unknown_key_is_refused` |
| `ProfileStore::delete_profile` | — (the store had list / read / write only) | `crates/aoko-platform/src/profile.rs:227` | `profile_delete` is in the playbook's surface; deleting through `write` would leave an empty document that loads as a profile | `aoko-platform`'s two profile tests |
| Key capture | — (GPUI read `cx` focus and mouse buttons directly) | `crates/aoko-core/src/runtime/keys.rs:47` (`KeyCapture::Module`/`Action`), `:182`, `:187`, `:203`, `:208` | X1/X2 exist only as VK `0x05`/`0x06` inside the low-level hook, and the hook is the only pipe that sees them; a `keydown` listener in the webview would miss every side button. Captured presses are recorded and **not** dispatched, so binding a key does not fire the module | `crates/aoko-core/src/runtime/tests/keys.rs:368`, `:400`, `:415` (three capture tests), `host/ops.rs::a_capture_targets_a_module_or_an_action_and_nothing_else` |

`apply_patch` refuses a patch whole when any key is unknown: a partial write would leave the
profile in a state neither the file nor the UI describes.

## P2.3 Carried debt from Phase 1

Unchanged, repeated here so the Phase 2 record cannot read as if it closed them:

- the eight `CORE_AUDIT.md` §5 symbols with no production caller (`Runtime::gtb_answer`,
  `Runtime::gtb_solves`, `AutoToolSettings`, `resources::begin_hotbar_transaction`,
  `ModuleToggles`, `TransportClient::send_account_command`/`send_server_command`,
  `commands::MODULE_ACTION`) — Phase 2 wires none of them and claims none;
- `perfDiagnostics` still has no source in the config frame. **Phase 3 cannot fix this either**
  (its scope excludes Rust), so it is parked for the owner's decision rather than dropped;
- aim assist, triggerbot, chest stealer, refill and Pixel Party still have unit suites but no
  dedicated `crates/aoko-core/tests/runtime_e2e.rs` test;
- the `actions::account_and_server_commands_reach_the_link` flake recorded in section 3 stands.

## P2.4 Known deviations and open items

- **Accounts, servers and user palettes refuse instead of writing.** Their files
  (`accounts.json`, `servers.json`, the palette store) have exactly one writer today:
  `views::file_store` / `views::palette_store` in `crates/aoko-app`, which Phase 4 deletes. A
  second writer in the host would be two implementations of one file, so those commands answer
  `notBacked` naming the control, the reason and what would make it work
  (`ipc/errors.rs:71` `not_backed`). They still take their arguments and shape-check them
  (`commands/accounts.rs:49`, `commands/servers.rs:39`), so the refusal is what a caller sees —
  not Tauri's deserialization error.
- **No `server_ping`.** The managed tab pings through `ServersState` plus
  `aoko_platform::mcping` and a per-tick drain (`crates/aoko-app/src/shell.rs:3941-3970`); that is
  a job and polling layer, not a wire, and the playbook's Phase 2 surface does not name it. The
  two existing commands (`server_join`, `bridge_status` in the event) are what the window can
  honestly do today.
- **`ui/` is a proving surface, not the nine tabs.** It exists to prove the IPC surface end to
  end: 16 of the 35 commands have a caller in `ui/` (`bootstrap`, `palette_apply`,
  `set_module_enabled`, `update_profile`, `set_module_keybind`, `start_keybind_capture`,
  `profile_load` / `profile_save` / `profile_delete`, `open_configs_folder`,
  `account_get_session`, `account_restore_session`, `server_join`, `reload_mappings`,
  `stats_reset`, `window_control`). The other 19 are REGISTERED: typed, contract-checked and
  unit-tested, with a Phase 3 tab as their first shipped caller. The layout, typography, tab
  shell and modals are Phase 3's, by `PHASE_CHAIN.md` section 2.
- **`window_control` has no test.** It is a `match` onto Tauri's window methods, and the window
  does not exist in a test process; the alternative was a mock trait for four calls.
- **The bundle icon is a generated 128 × 128 PNG** (`crates/aoko-tauri/icons/icon.png`). A Windows
  `.ico` and the installer set belong to Phase 4's packaging.
- **What this phase's own review caught, before the gate.**
  (a) `Core::apply_palette` and `Core::custom_palette_refusal` had no caller: the picker sent
  `update_profile({ guiTheme })` instead, so a user-palette selection would have been written as
  a theme name the managed app never had. `palette_apply` / `palette_save` / `palette_delete`
  were added and the picker moved onto them (`ui/src/App.tsx:120`).
  (b) The account and server refusal commands took `_row` / `_id`, which would have made their
  refusals unreachable behind Tauri's argument check. They now take the documented names.
  (c) The node contract test kept a hard-coded list of Rust command modules, so a new module
  escaped it; it reads the directory now (`ui/scripts/contract.test.mjs`).
- **This workstation needed GTK/WebKit headers** before `cargo check -p aoko-tauri` would
  compile: `libwebkit2gtk-4.1-dev`, `libgtk-3-dev`, `librsvg2-dev`, `pkg-config`,
  `build-essential`, installed with apt on this machine. Not a repository change; a fresh Linux
  agent needs the same.

## P2.5 Gate record

Raw output kept in the phase thread's handoff. Run in
`/home/debian/.t3/worktrees/aoko-client/t3-rust-phase2-b503f37a2dc408fe`.

| Gate | Command | Result |
| --- | --- | --- |
| Shell | `cargo check -p aoko-tauri` | **pass** — `Finished`, `EXIT=0`. Also run with `ui/dist` moved aside: `EXIT=0`, so the three commands can run in any order on a fresh checkout |
| Types | `npm --prefix ui run typecheck` | **pass** — `tsc --noEmit`, no diagnostics, `EXIT=0` |
| Bundle | `npm --prefix ui run build` | **pass** — `dist/assets/index-*.js 234.38 kB` (gzip 73.02), `index-*.css 5.02 kB`, `✓ built`, `EXIT=0` |
| IPC contract (Rust) | `cargo test -p aoko-tauri --test ipc_contract` | **pass** — 9 passed, 0 failed, `EXIT=0` |
| IPC contract (TS) | `npm --prefix ui run test:contract` | **pass** — `# pass 6`, `# fail 0` |
| Workspace tests | `cargo test --workspace` | **pass** — 39 suites, 1540 passed, 0 failed, 5 ignored by design, `EXIT=0` (Phase 1 was 34 / 1478) |
| Lints | `cargo clippy --workspace --all-targets -- -D warnings` | **pass** — `Finished`, `EXIT=0`, no diagnostics |
| Windows target | `CARGO_TARGET_X86_64_PC_WINDOWS_GNU_RUNNER=wine cargo test -p aoko-platform --target x86_64-pc-windows-gnu` | **pass** — 238 + 1 passed, 0 failed, `EXIT=0` |
| Snapshot currency | `cargo run -q -p aoko-tauri --bin ipc_snapshot` vs the committed file | **pass** — byte-identical (`diff -q` clean) |

Every playbook Phase 2 exit-gate command ran and passed, so the chain continues; the debt in
`P2.3` and the refusals in `P2.4` are reported, not hidden.
