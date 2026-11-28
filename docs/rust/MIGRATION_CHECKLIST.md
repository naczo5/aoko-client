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

# Phase 3 — the window

Phase 3 replaces the proving surface with the nine tabs, the four overlays and the palette wiring.
It changes **no Rust**: the command surface, the DTO field names and the 18 × 10 palette table are
the ones frozen at `0478aad`. Every file below is under `ui/`.

## P3.1 Playbook section 3 Phase 3, item by item

| # | Item | Ground truth ref | Where it lands | Automated check | Visual check | Status |
| --- | --- | --- | --- | --- | --- | --- |
| 1 | Typography: Manrope / Inter, JetBrains Mono for values, Fraunces for the brand, never `LiberationSans` | playbook §3 P3.1 | `styles/index.css:8-10` imports `@fontsource-variable/{manrope,jetbrains-mono,fraunces}`; stacks at `styles/base.css:13-14`; applied `:39` (sans) and `:84` (mono). The fonts are bundled, so the window needs no network and satisfies the CSP's `default-src 'self'` | `npm --prefix ui run build` emits 13 woff2 subset files under `dist/assets/` (three families × their unicode ranges) and no `@import url(...)`: nothing is fetched at runtime | every capture renders Manrope + JetBrains Mono; the serif `aoko` wordmark is Fraunces | WIRED |
| 2 | Rail 180-200 px; search label + `Ctrl K` keycap with zero clipping | playbook §3 P3.2 | `shell/Rail.tsx:52-63`: the label is the only shrinkable child (`text-overflow: ellipsis`) and the keycap is `flex: none`, so the keycap can never be clipped; width 196 px via `--rail-width` at `styles/base.css:36`, consumed by `styles/shell.css:122` | — (layout; the two Phase 2 defects were CSS) | `1020x760/slate-combat.png` — narrowest window, label + keycap on one line | WIRED |
| 3 | Active tab: tinted surface, subtle border, left vertical accent bar | playbook §3 P3.2 | `Rail.tsx:72,99` set `aria-current="page"`; `styles/shell.css:238-270` keys the tint, border and the `::before` accent bar off that attribute, so the state is one attribute rather than a class race | — | active item carries the accent bar and tint in all 73 captures; `slate-loader.png` shows no tab current while the loader is up | WIRED |
| 4 | Footer: version and armed/module count, no two-line wrap | playbook §3 P3.2 | `Rail.tsx:110-133`: one row per fact, `nowrap`, value pinned right; the mode row says `mocked host` when the capture is mocked | — | `1280x820/cherry-stats.png` footer | WIRED |
| 5 | One heading scale across every card | playbook §3 P3.3 | `components/Card.tsx:38-41` renders `.card__subject` + `.card__title` once for every card; a single `.card__title` rule at `styles/cards.css:54`, no per-card overrides | — | all card titles are the same size and weight across the nine tabs | WIRED |
| 6 | Every slider/select shows a human value, never a raw enum integer | playbook §3 P3.3 | `data/settings.ts:262` `displayValue`; each setting declares its unit (`°`, `blocks`, `ticks`, `ms`, `%`, `HP`) and selects carry `{ value, label }` pairs, e.g. `Randomization` reads `Basic` / `Medium` / `Advanced` | the option lists mirror the `ProfilePatch` fields in the C# `MainWindow.xaml`; `MODULE_SETTINGS` declares settings for 22 of the 42 catalog ids (`views/ModuleCard.tsx:39`), so the other 20 render as a header-only card carrying their keybind and switch and no body (`views/ModuleCard.tsx:87`); where a setting does exist its label is a word, never the raw index | no capture shows a bare integer where a word belongs | WIRED |
| 7 | Switches / checkboxes / selects / keybinds have hover, focus, active and disabled states; disabled controls say why | playbook §3 P3.3 | `components/controls.tsx` (351 lines) holds every control once, the slider alone in `styles/slider.css` (116 lines) because its fill is three engine pseudo-elements rather than one rule; `styles/controls.css:39,54,58,168,334` and `styles/slider.css:95,105,110` define the four states; `Button`'s `reason` prop becomes a `title` on the button itself, used by the panic row, the inject row and the unbound-key row; the live pass hovered a disabled button in WebKitGTK and the reason rendered as a tooltip | — | `slate-loader.png` (disabled Inject with a reason), `inspect/combat.png` (unbound keybind) | WIRED |
| 8 | Config Load / Save / Delete on one horizontal row | playbook §3 P3.3 | `views/SettingsTab.tsx:71-120`: one `Card`, one row holding the config select, Load, the name field, Save, Delete and Open folder — each disabled with a reason until it can act | — | `inspect/settings.png` | WIRED |
| 9 | Palette picker is a grid of swatch cards (background + panel + accent preview) | playbook §3 P3.3 | `views/PaletteBoard.tsx`: 18 builtin cards, each drawing its own three-role preview, plus the custom studio with one swatch per role opening the shared picker | names and roles come from `bootstrap.palettes` (the protocol table), never a TS literal | `inspect/settings.png` | WIRED |
| 10 | All nine tabs | playbook §3 P3.4 | `data/tabs.ts:47` `TABS` (combat, render, utility, risky, beta + accounts, servers, stats, settings); five module tabs render from `data/tabs.ts` cards via `views/ModuleTabs.tsx`, the four session tabs are `views/{Accounts,Servers,Stats,Settings}Tab.tsx` | `data/tabs.ts` is the only list; `Rail.tsx` and `App.tsx` both read it | 27 tab captures per size (nine tabs × Slate/Nord/Cherry) and 32 PNGs per size with the overlays | WIRED |
| 11 | Overlays: `Ctrl+K` search, colour picker, window/process picker, loader ↔ panel | playbook §3 P3.4 | `overlays/CommandSearch.tsx` (open on `Ctrl+K` from `App.tsx:87`; ↑/↓/Enter, `F2` to toggle, `Esc`; each row carries its own inline switch); `overlays/ColorPicker.tsx` (HSV square, hue slider, hex + R/G/B); `views/Targets.tsx` (`LoaderView` and `TargetPickerModal` over `list_targets` / `inject_target`); the loader is a view, not a second window (`App.tsx:114`) | — | `slate-command-search.png`, `slate-color-picker.png`, `slate-window-picker.png`, `slate-loader.png` | WIRED |
| 12 | Theme switching updates CSS custom properties live from the Rust palette definitions | playbook §3 P3.4 | `theme/palette.ts:79` `rolesOf` + `:91` `cssVars` (10 roles → `--bg`, `--panel`, `--accent`, `--border`, `--text`, … plus derived alpha/blend/on-colour tokens); `App.tsx:82-84` writes them onto `:root` in an effect keyed on the active palette | the roles arrive in `bootstrap.palettes[].roles` from `aoko_protocol::palettes`; `palette.ts` maps names, never hex values | Slate / Nord / Cherry at both sizes; the accent, panels and chart colour all move | WIRED |
| 13 | Capture all nine tabs, the loader, `Ctrl+K` and three palettes at 1020×760 and 1280×820 | playbook §3 P3 visual gate | `ui/scripts/shots.mjs` (`npm --prefix ui run shots`): `SIZES` `:24`, `PALETTES` `:29`, `TABS` `:31`, 73 files under `ui/shots/` | the script fails on a missing selector, so a capture is a smoke test too | 73 images, all inspected | **73 captured** |
| 14 | Zero clipped text or overflowing badges | playbook §3 P3 inspection | — | — | checked on all 73; the defects this found were fixed: slider fill width, rail search label, four `TAB_TITLES` casing slips, a duplicated nick-hider hint, a duplicated AutoTotem warning, greyscale disabled switches | **pass** |
| 15 | Zero raw enum integers | playbook §3 P3 inspection | `data/settings.ts:262` | — | none found in 73 | **pass** |
| 16 | Consistent heading sizes and card padding | playbook §3 P3 inspection | `styles/cards.css:54` | — | one `.card__title` and one `.card` padding rule (`styles/cards.css:15`, `var(--s4)`) for every card | **pass** |
| 17 | Active tab indicator clearly visible | playbook §3 P3 inspection | `styles/shell.css:238-270` | — | accent bar + tint legible in all three palettes | **pass** |
| 18 | Compact button groups | playbook §3 P3 inspection | `SettingsTab.tsx:71-120`, `views/AccountsTab.tsx`, `views/ServersTab.tsx` | — | no stacked full-width bars | **pass** |
| 19 | Scrollbars clean, never over card borders or right-aligned values | playbook §3 P3 inspection | `styles/base.css:88-100`: a 4 px scrollbar with a reserved gutter, so it can never sit on a card border or a right-aligned value | — | `scrollbar-width: thin` + a gutter, so values keep their right edge; WebKitGTK paints its overlay bar only while scrolling, so several stills show none at all — the Settings captures show it inside the gutter, clear of the card edges | **pass** |
| 20 | Disabled controls visibly distinct, with working tooltips | playbook §3 P3 inspection | `styles/controls.css:58` and `styles/slider.css:110`; `Button` `reason` | — | disabled switch/inject/panic rows read as disabled and carry a reason | **pass** |

## P3.2 The 35 commands, and what the window does with them

`ui/src/ipc/commands.ts` wraps all 35, so the surface is complete whatever the window does with it.
The count that matters is call sites: **22 of the 35 are called**. The scan behind that number looks
for `api.<command>` or `ipc.<command>` in every file under `ui/src` except the five that declare the
host rather than use it (`ipc/commands.ts`, `host/index.ts`, `host/live.ts`, `host/mock.ts`,
`host/types.ts`) — matching a direct call and a reference handed to `host.run`, since Phase 2 passed
half of them that way (`ipc.statsReset`). Six of the 22 gained their first caller in this phase:
`set_action_keybind`, `cancel_keybind_capture`, `palette_save`, `profile_list`, `list_targets`,
`inject_target`. The other sixteen already had one at `0478aad`.

The 13 without a caller are un-called on purpose, and the window says why rather than shipping a
button wired to nothing:

- **Four redundant reads** — `module_list`, `get_profile`, `keybind_list`, `palette_list`.
  `bootstrap` ships modules, profile, keybinds and palettes in one
  (`crates/aoko-tauri/src/host/snapshot.rs:38`), so a second read would only duplicate the first
  paint. They stay registered, typed and contract-checked for a later phase.
- **Seven store commands** — `account_list`, `account_save`, `account_remove`, `account_use`,
  `server_list`, `server_save`, `server_remove`. The host answers `notBacked` for every one of them,
  and a command whose only possible outcome is an error is not worth sending: the tabs render the
  refusal the host already published, `bootstrap.accounts.reason` / `bootstrap.servers.reason`
  (`CollectionStatus.reason`, `ui/src/ipc/contract.ts:149`), through `Card.tsx`'s `RefusalNote`
  (`views/AccountsTab.tsx:63-66`, `views/ServersTab.tsx:76-79`). The string those rows carry is the
  host’s own `UNBACKED_STORES` (`crates/aoko-tauri/src/host/snapshot.rs:32`), rendered verbatim:
  “the accounts and servers file layer still lives in crates/aoko-app, which the Tauri migration
  deletes in Phase 4; this host refuses rather than writing a second copy of accounts.json or
  servers.json”. That sentence names the crate the migration deletes; it is the host’s voice and not a
  window label, and Phase 3 may not change it. The per-command refusals of the seven uncalled commands
  say the same in the host’s `what is not wired to this host yet: why` wrapper
  (`commands/accounts.rs:84`, `commands/servers.rs:61`), and `host/mock.ts` repeats both shapes, so a
  mocked capture cannot disagree with a live one about the reason.
- **`palette_delete`** — the custom-palette studio has a save and no delete control, because the same
  `palette_store` refusal covers both writes. `palette_save` is enough to prove the refusal path
  exists: it is called at `views/PaletteBoard.tsx:167`, refused by the host, and the caught error is
  printed by the `RefusalNote` at `:176`.
- **`state_snapshot`** — `aoko://state` already carries `StateEvent` at 20 Hz, so the pull read has
  nothing to add.

What the phase did not invent, and the tabs say so instead of pretending:

- **No panic command.** The panic card's button is disabled with the reason spelled out
  (`views/ModuleCard.tsx:337` `PanicFooter`), and the keybind beside it still works because the
  hook dispatches that key. Nothing in `ui/` invents a disarm path.
- **No `server_ping`.** `views/ServersTab.tsx` renders `server_join` only and states that latency
  is not part of the surface, so no number is shown that the host did not measure.

Two other fabricated-value traps are closed the same way: a module the attached bridge does not
advertise disables its switch and explains itself in the catalog's own display name
(`views/ModuleCard.tsx:19-22`), and the title bar says `no address` until `bootstrap.bridge.address` arrives,
rather than printing a plausible endpoint before the host has reported one, and the Utility strip
says the same (`shell/Chrome.tsx:74`, `views/ModuleTabs.tsx:89`); the live capture shows the
host’s own `127.0.0.1:25590`.

## P3.3 The contract is still generated

The generated module is untouched: `ui/src/ipc/contract.ts`, `ui/src/ipc/contract.snapshot.json`
and `ui/scripts/contract.test.mjs` are byte-identical to `0478aad` (`git diff --stat 0478aad --
ui/src/ipc/contract.ts ui/src/ipc/contract.snapshot.json ui/scripts/contract.test.mjs` is empty). One
file under `ui/src/ipc/` did change — `commands.ts` gained five exported wrappers
(`account_save`, `account_remove`, `account_use`, `server_save`, `server_remove`, `:154-166`) so every
one of the 35 names has a typed function. Its `COMMANDS` table and the other 30 wrappers are
byte-identical to `0478aad`; nothing calls the five (P3.2). New TypeScript-only types live in
`host/types.ts` and `data/`, never in the generated module, so `cargo run -q -p aoko-tauri --bin
ipc_snapshot` still rewrites the same bytes and `npm --prefix ui run test:contract` still reads 6.

## P3.4 Known deviations and open items

- **The mock is a second implementation of the DTOs, in TypeScript.** `host/mock.ts` +
  `host/mock-data.ts` answer the same `HostApi` the live host does, which is what lets the visual
  gate run without Windows or a bridge. It is reachable only with `?mock=<Palette>`, and the rail
  footer prints `mocked host` in that mode, so a mocked capture cannot be mistaken for a live one.
  The mock is scaffolding for the gate; it is not a second writer and it is not on the shipped
  path. Its module array covers all 42 catalog ids: it used to drop three, which made the rail
  footer read `39 modules` under a `42 modules` header — a disagreement the live host does not
  have, and now the mock does not either. Its refusals quote the host’s own sentences: the
  `UNBACKED_STORES` line in `bootstrap.accounts` / `bootstrap.servers`, the palette refusal verbatim,
  and the `what is not wired to this host yet: why` wrapper for each uncalled command.
- **`perfDiagnostics` still has no panel.** The field has no source in the config frame (`P2.3`),
  so the Settings tab shows the two facts it can measure (event period, tick period) rather than a
  row of dashes.
- **`window_control` remains the one untested command** (`P2.4`); the title bar is its only caller.
- **`crates/aoko-tauri/src/host/ops.rs` is 573 lines**, over the 500-line cap that
  `TAURI_ORCHESTRATOR_PLAYBOOK.md` sets for a file in this migration (407 lines excluding its
  test module, which starts at `:408`). It was 573 at `0478aad` as well: Phase 3 may not touch Rust, so this is reported
  for the file-size gate, not fixed here.
- **No file in this phase’s diff exceeds 500 lines.** `styles/controls.css` reached 526 once the slider
  rules landed, so the slider moved to `styles/slider.css` (116 lines) and `styles/index.css` imports it
  directly after `controls.css`: the cascade order is unchanged, and the built stylesheet is the same
  42.12 kB before and after the split. The tallest file left under `ui/src` is `styles/shell.css` at 498.
- **`ui/shots/` and `ui/dist/` are gitignored.** The captures in `P3.5` are produced by
  `npm --prefix ui run shots` against a preview server on `localhost:4173`, and the live half by an
  Xvfb helper that lives outside the repository, into `ui/shots/live/`; the images themselves are not
  committed. The mocked run clears `ui/shots/` before it starts, so the two halves are taken in that
  order.
- **The live captures run through `devUrl`, not the embedded asset protocol.** A `cargo build`
  (debug or `--release`) binary of this crate loads `http://localhost:5173`, so the live pass
  served the same `ui/dist` from `vite preview` on that port while the window ran against the real
  host: the real `bootstrap`, the real 62.5 Hz tick, real `list_targets` / `profile_list` calls,
  and WebKitGTK — not Chromium — as the renderer. What that does *not* prove is the packaged asset
  path, because it cannot be built here:
  `crates/aoko-tauri/tauri.conf.json:7` sets `frontendDist` to `"../ui/dist"`, which Tauri resolves
  relative to the configuration file (`crates/ui/dist`) and not the workspace `ui/dist`, so
  `cargo build --release -p aoko-tauri --features tauri/custom-protocol` dies in
  `generate_context!` with *"The `frontendDist` configuration is set to `../ui/dist` but this path
  doesn't exist"*. The fix is one path in one Rust file — Phase 3 may not change Rust — so it is
  reported for Phase 4's packaging step, which is also where `tauri build` replaces this manual
  invocation. The playbook's "from the live Tauri build" is met in substance (real host, real
  window, real engine) and not in packaging: recorded here rather than glossed.
- **What the live pass caught, after the Chromium pass had approved every tab.**
  (a) WebKitGTK collapses a bare `input[type=range]` to an intrinsic stub and ignores a background
  on the input, so every slider in the live window was a 10 px dot while Chromium drew it
  correctly. The gradient moved to `::-webkit-slider-runnable-track` with a `::-webkit-slider-thumb`
  offset, plus `::-moz-*` equivalents (`styles/slider.css:38-93`), and both engines are now
  captured.
  (b) The dock printed the host's notes as a run of shrinkable flex items, so two long Linux notes
  overprinted the counters beside them. The notes are one ellipsising cell with a `title`
  (`shell/Chrome.tsx:152-157`, `styles/shell.css:463-499`).
  (c) Five cards used command names as kickers (`profile_list · profile_load · …`,
  `reloadMappingsNonce`, `list_targets`), which render as raw identifiers in the UI. They read as
  words now (`configs`, `bridge`, `windows`, `session`, `store`, `samples`, `theme`).
  The first two are defects no Chromium-only gate could have found, which is the argument for the
  live half of the gate existing at all.
- **Four labels a reviewer caught that every capture pass had approved.** The Accounts status line
  printed the command names it sends (`getSession: command #1 ...`), the command search printed a
  profile key under each setting hit (`setting · minCPS`), the HUD card named `hudLayout` in a note,
  and the refusal chip printed the wire code `notBacked`. They read as words now (a session name,
  `module setting` / `client setting`, a sentence about the stored layout, and `not backed` with the
  raw code kept in the chip’s `title`; the refusal banner takes the same label table, so the one place
  a code could reach the banner prints a word too). None of the seven inspection boxes would have caught these,
  because none of them is clipped, mis-sized or missing a state — which is why the ledger carries them
  as fixed rather than as passing on the first look.

## P3.5 Gate record

Run in `/home/debian/.t3/worktrees/aoko-client/t3-rust-phase3-ba8dbfa7cea601f3`.

| Gate | Command | Result |
| --- | --- | --- |
| Typecheck | `npm --prefix ui run typecheck` | `tsc --noEmit`, no diagnostics, `EXIT=0` |
| Build | `npm --prefix ui run build` | 59 modules; `dist/assets/index-CjqQ5cCM.css` 42.12 kB (gzip 11.70 kB), `index-DQWlNMtj.js` 303.44 kB (gzip 95.49 kB), 13 woff2 subsets; `EXIT=0`. The stylesheet came out at exactly the size the pre-split run emitted (`index-774TxfzT.css`, 42.12 kB), which is what makes the `slider.css` split provably cosmetic; the script hash moved once more when the last three strings changed |
| IPC contract, Rust side | `cargo test -p aoko-tauri --test ipc_contract` | `test result: ok. 9 passed; 0 failed; 0 ignored`, `EXIT=0` |
| IPC contract, TS side | `npm --prefix ui run test:contract` | `# pass 6`, `# fail 0`, `EXIT=0` |
| Host compiles | `cargo check -p aoko-tauri` | `Finished dev profile [optimized + debuginfo] target(s) in 2m 01s`, `EXIT=0` |
| Snapshot currency | `cargo run -q -p aoko-tauri --bin ipc_snapshot` then `git diff --exit-code -- ui/src/ipc/contract.snapshot.json` | the regenerated bytes equal the committed ones, `SNAPSHOT-DIFF-EXIT=0` |
| Workspace tests | `cargo test --workspace` | 39 suites, **1540 passed, 0 failed, 5 ignored by design**, `EXIT=0` — the totals `0478aad` reported; see the flake note below |
| Workspace clippy | `cargo clippy --workspace --all-targets -- -D warnings` | `Finished dev profile [optimized + debuginfo] target(s) in 3m 06s`, no `warning` or `error` diagnostic, `EXIT=0` |
| Captures, mocked IPC | `npm --prefix ui run shots` against `vite preview` on `localhost:4173` | 32 PNGs at 1020x760 (27 = 9 tabs × Slate/Nord/Cherry, plus loader, `Ctrl+K`, window picker, colour picker and dev-mode Beta), 32 at 1280x820, 9 contact sheets — 73 files, every one inspected against the seven boxes |
| Disabled-control tooltips | Xvfb, the built window, `xdotool mousemove` onto a disabled button, `import -window root` | the reason renders as a GTK tooltip in WebKitGTK (“The attached bridge does not offer the mappings reload, so a nonce would change nothing. Update aoko.”), so inspection box 7 is evidenced rather than assumed. This check also caught an identifier leak: that tooltip used to name the command `reloadMappings` |
| Captures, live host | `_live-shots.sh`: Xvfb, the built `target/debug/aoko-tauri`, `vite preview` on `localhost:5173` | 21 PNGs: the nine tabs, loader, `Ctrl+K` and window picker at 1020x760, the nine tabs at 1280x820 — WebKitGTK against the real host (`42 modules`, `offline`, `not injected`), every one inspected |

**The one flake, and what it was.** The first `cargo test --workspace` of this gate came back red:
`test result: FAILED. 324 passed; 1 failed` in `aoko-core`'s own lib, on
`runtime::tests::actions::account_and_server_commands_reach_the_link`, which waits up to 5 s for a frame
on a memory duplex and found only the `config` line. That run shared the machine with the compile of 39
test binaries and a screenshot pass: the same 325-test binary took 5.15 s under it and 0.12–0.14 s when
re-run alone, and two isolated `cargo test -p aoko-core --lib` runs gave 325 passed each. The full
`cargo test --workspace` then returned 39 suites / 1540 passed / 0 failed / 5 ignored with `EXIT=0`. A
wall-clock deadline starved of a thread is the likely cause, and no Phase 3 change can be responsible:
`git diff t3/rust-phase2 -- crates/` is empty, so every Rust source here is byte-identical to the
predecessor's. Recorded rather than smoothed over: the first workspace run of this gate was red.


---

# Phase 4 — packaging, the deletion, and the Windows gate

[`TAURI_ORCHESTRATOR_PLAYBOOK.md`](TAURI_ORCHESTRATOR_PLAYBOOK.md) section 3 Phase 4, in the ledger
shape `PHASE_CHAIN.md` section 6 asks for. Phase 4 is the first phase since Phase 1 that may change
Rust: it repairs the packaged asset path, deletes the GPUI crate, and stops there. It adds no module
behaviour, changes no IPC command, and ships no window code.

## P4.0 Step 0: the Phase 3 review

Re-run on `5a40734` (the Phase 3 tip) before any Phase 4 change, in
`/home/debian/.t3/worktrees/aoko-client/t3-rust-phase4-d83b0905d1fd0ee9`. Raw log in the handoff.

| Gate | Command | Result |
| --- | --- | --- |
| Typecheck | `npm --prefix ui run typecheck` | `EXIT=0` |
| Build | `npm --prefix ui run build` | 59 modules; `index-CjqQ5cCM.css` 42.12 kB (gzip 11.70), `index-DQWlNMtj.js` 303.44 kB (gzip 95.49), 13 woff2; `EXIT=0` |
| IPC contract, Rust | `cargo test -p aoko-tauri --test ipc_contract` | 9 passed, 0 failed; `EXIT=0` |
| IPC contract, TS | `npm --prefix ui run test:contract` | `# pass 6`, `# fail 0` |
| Host compiles | `cargo check -p aoko-tauri` | `Finished` in 1m 53s; `EXIT=0` |
| Snapshot currency | `cargo run -q -p aoko-tauri --bin ipc_snapshot` + `git diff --exit-code` | `SNAPSHOT-DIFF-EXIT=0` |
| Workspace tests | `cargo test --workspace` | 39 suites, **1540 passed, 0 failed, 5 ignored**; `EXIT=0` |
| Clippy | `cargo clippy --workspace --all-targets -- -D warnings` | no diagnostics; `EXIT=0` |

Every command passed with the counts Phase 3 reported, so the predecessor's *gate* is reproducible
from a clean worktree. Its **diff** is not approvable as it stands. `git diff t3/rust-phase2..HEAD`
is 46 files, all under `ui/` plus this checklist — no Rust, no out-of-scope file, nothing over 500
lines, no `any`/`@ts-ignore`/`todo!()` — and it contains five defects, each read on disk:

1. **`list_targets` is re-issued at 20 Hz** while the loader or the window picker is mounted.
   `ui/src/views/Targets.tsx:87-95` keys its effect on `[host, nonce]`, and `host` is the context
   value that `ui/src/host/HostProvider.tsx:163-178` re-memoises on every `state` update, which the
   host emits every 50 ms (`crates/aoko-tauri/src/ipc/mod.rs`, `STATE_EVENT_PERIOD_MS = 50`). The
   mocked capture cannot show it because `ui/src/host/mock.ts` publishes state only on mutation.
2. **The `Injecting…` state is unreachable** and its guard is dead: `ui/src/views/Targets.tsx:62`
   sets `pending` and `:72` clears it in the same handler, so `:58` (`disabled={pending !== null}`)
   and `:75` never observe it, and a second Inject can fire into the same process.
3. **The Stats tab freezes after one Reset.** `ui/src/views/StatsTab.tsx:16-17` prefers `override`
   over the live `state.stats` and never clears it, so after `stats_reset` the tab ignores every
   later frame.
4. **Disabled settings have no tooltip.** `Setting.disabledReason` (`ui/src/data/settings.ts:31`) is
   read at `ui/src/components/Card.tsx:113` and set by no setting, so every disabled slider,
   select and checkbox renders `title={undefined}`. Playbook section 3 P3.3 ("disabled controls show
   a tooltip explaining why") and inspection box 7 are unmet for settings; buttons do carry one.
5. **Two hardcoded colours where a palette token exists.** `ui/src/styles/controls.css:49` paints the
   on-state switch thumb `#f5f8fb` although `--accent-text` (`ui/src/theme/palette.ts:105`,
   `onColor(accent)`) exists for exactly that, and `ui/src/styles/shell.css:105` hardcodes `#1a0705`.
   Both are illegible on the light accents in the shipped table.

Verdict: **REJECT** for the Phase 3 diff. Phase 4's scope excludes the window (`PHASE_CHAIN.md`
section 2), so these are recorded and not repaired here. The one Phase 3 claim that could not be
checked at all is reachable evidence: `ui/shots/` is gitignored, so the 73 captures are not on disk
and the mocked half needs `npm --prefix ui run shots` to regenerate.

## P4.1 Playbook section 3 Phase 4, item by item

| # | Item | Phase | Ground truth ref | Where it lands | Verified how | Status |
| --- | --- | --- | --- | --- | --- | --- |
| 1 | `frontendDist` resolves, so the packaged asset protocol can build (the defect `P3.4` inherited) | 4 | playbook §3 P4.1; `MIGRATION_CHECKLIST.md` P3.4 | `crates/aoko-tauri/tauri.conf.json:7` `../../ui/dist`; `:9-10` the two hooks, which the CLI runs from the repository root while `frontendDist` resolves from the config's own directory; `crates/aoko-tauri/Cargo.toml:19-23` the `custom-protocol` feature `tauri build` passes | `cargo build -p aoko-tauri --release --features custom-protocol` → `Finished`, 7.7 MB binary; running that binary under Xvfb with **nothing on 5173** renders the panel (`42 modules`, `live host`, Combat) — the embedded bytes, not a dev server | WIRED |
| 2 | Run the Windows build and produce one runnable folder/zip with `Aoko.exe`, both bridges and the bundled assets | 4 | playbook §3 P4.1 | `scripts/package-windows.mjs` (staging + a store-only zip writer); `.github/workflows/package-windows.yml` (bridges → `npm ci`/`build` → `cargo build --features custom-protocol` → the same script → six-name assertion → upload/attach) | `cargo build -p aoko-tauri --release --features custom-protocol --target x86_64-pc-windows-gnu` → `aoko-tauri.exe` (see P4.4); the folder's contents and the zip are listed there | **PARTIAL** — the executable builds and the folder stages, but `bridge.dll` / `bridge_261.dll` cannot be produced on this workstation (they need MinGW-w64 + JDK 17 headers on Windows), so the two DLLs and the live launch are unmet here. The script exits 2 rather than staging a bundle without them |
| 3 | Delete `crates/aoko-app` and remove `gpui` / `gpui_platform` from the workspace manifest and lockfile | 4 | playbook §3 P4.2 | 66 files deleted; `Cargo.toml:2-7` members; the `gpui`, `gpui_platform` and `image` entries removed (the last two only that crate used); `Cargo.lock`: 4874 deletions, 227 insertions, `grep -c gpui` 41 → 0 | `cargo metadata` + `cargo test --workspace` green afterwards (P4.4) | WIRED |
| 4 | Update `AGENTS.md`, `README.md` and the CI workflows for the Rust + Tauri build | 4 | playbook §3 P4.3 | `AGENTS.md` (overview, toolchain, build, lint, debugging, config-sync layers, coding style); `README.md` (requirements, quick start, a "not in this build" section, build, tests, structure, architecture, third-party assets); `.github/workflows/rust.yml` (Tauri system deps, npm, contract + snapshot + packaged-path gates, the gpui `capture` job deleted); `package-windows.yml` (Tauri host, script staging); `release.yml` (the stop message now names the live smoke gate) | reviewed against the commands this phase actually ran; no command in the files is invented | WIRED |
| 5 | `docs/rust/WINDOWS_SMOKE.md`: the manual/live checklist, recorded | 4 | playbook §3 P4.4 | the file: eight rows, prerequisites, the known gaps a human should expect, and the mechanical checks that do *not* replace it | written; **every row is `not run`** — this is a Linux workstation with no Minecraft, no bridge and no Win32 hooks | **UNMET** (cannot be met here, reported not weakened) |
| 6 | Delete nothing else, wire nothing new: the host keeps its 36 commands | 4 | `PHASE_CHAIN.md` §2 | `crates/aoko-tauri/src/lib.rs` handler list untouched | `cargo test -p aoko-tauri --test ipc_contract` → 9 passed, including `the_registered_handlers_are_exactly_the_commands_the_ui_calls` | WIRED |

## P4.2 The deletion's consequences, corrected rather than hidden

Deleting the only implementation of a feature changes what the product can say about it. Every
user-facing sentence that named `crates/aoko-app` as a live writer was corrected in the same commit,
because after the deletion it would be false. The files, and the one rule they follow:

| Site | What it said | What it says |
| --- | --- | --- |
| `crates/aoko-tauri/src/host/snapshot.rs:24-33` (`UNBACKED_STORES`, rendered in both tabs) | "still lives in crates/aoko-app, which the Tauri migration deletes in Phase 4" | "was deleted with the GPUI host (crates/aoko-app) … this build has no replacement; it reads and writes neither accounts.json nor servers.json" |
| `crates/aoko-tauri/src/commands/accounts.rs:84`, `servers.rs:63` (the per-command refusal) | "is written by views::file_store in crates/aoko-app, which Phase 4 deletes" | "has no store in this build: its only writer went with the GPUI host (crates/aoko-app)" |
| `crates/aoko-tauri/src/host/ops.rs:236-242` (`custom_palette_refusal`) | "stored by views::palette_store in crates/aoko-app" | "user palettes have no store in this build" |
| `ui/src/host/mock.ts:21-42` | the three sentences above, quoted verbatim so a mocked capture cannot disagree with a live one | the same three, re-quoted |
| doc comments: `commands/accounts.rs:1-6`, `commands/servers.rs:1-6`, `commands/palettes.rs:1-8`, `ipc/errors.rs:29-33`, `ipc/bootstrap.rs:157-159` | present tense | past tense, with the gap named |

**The regression this is.** Accounts, saved servers and user palettes are *gone from the build*, not
merely unwired: `views::file_store`, `views::store_recovery` and `views::palette_store` were the only
writers of `accounts.json`, `servers.json` and the palette store, and they left with the crate. The
tabs say so and the commands refuse; nothing pretends otherwise. Restoring them is a port of those
three modules into `aoko-platform` plus a writer in the host — a feature, not a packaging step, and
deliberately not smuggled into this phase. The code is recoverable from
`git show t3/rust-phase3:crates/aoko-app/src/views/file_store.rs` and its neighbours.

## P4.3 Corrections to earlier phases, each provable

- **Phase 1's row 3b overstates the panic path.** It says "`Runtime::panic` … raises the shell flag;
  the shell's `take_panic_request` closes the window". `Runtime::take_panic_request`
  (`crates/aoko-core/src/runtime/actions.rs:242`) has **no caller outside `#[cfg(test)]`** in either
  host: `crates/aoko-app/src/shell.rs` never mentions it (its `Shell::panic` at `:3685` calls
  `panic_reset` directly), and `crates/aoko-tauri` does not either. So the panic *key* disarms the
  modules and stops the session — that half is real and tested — but nothing closes the window. The
  managed `Application.Shutdown()` (`Clicker.cs:598-605`) still has no counterpart. `WINDOWS_SMOKE.md`
  row 6 tells the human to expect the window to stay open.
- **The `cargo fmt` and `cargo doc` gates in `rust.yml` were red on `5a40734`.** Phase 1 and Phase 2
  never ran them (their gate lists do not include either). On the Phase 3 tip: `cargo fmt --all --
  --check` exits 1 with diffs in `crates/aoko-core/tests/runtime_e2e/{binds,link,modules}.rs`,
  `crates/aoko-core/src/loops/mod.rs`, `crates/aoko-protocol/src/palettes.rs`,
  `crates/aoko-platform/src/windows/*` and `crates/aoko-tauri/src/ipc/*`; `RUSTDOCFLAGS="-D warnings"
  cargo doc --no-deps --workspace` exits 101 with twelve errors — nine unresolved or private
  intra-doc links in `aoko-core` (`loops/mod.rs:195,223`, `runtime/commands.rs:11,14`,
  `runtime/keys.rs:87,88`, `runtime/supervision.rs:118,285`, `runtime/surfaces.rs:80`,
  `runtime/mod.rs:273`, `app.rs:1903`). `AGENTS.md`'s claim that every command in those files had
  been run by hand was therefore false. Phase 4 ran `cargo fmt --all` and reworded the ten link
  sites; both gates are green in P4.4.

## P4.4 Regressions and open items

- **The live gate is unmet, and is the reason this phase cannot be called green.** Playbook §3 P4.4
  needs Windows, Minecraft, Lunar, both bridges and a human. `docs/rust/WINDOWS_SMOKE.md` carries the
  eight rows; all are `not run`.
- **The two bridge DLLs cannot be built here.** `build_dll.bat` needs MinGW-w64 and JDK 17 headers on
  Windows. `.gitignore` excludes `*.dll`, so a checkout has none, and `scripts/package-windows.mjs`
  therefore exits 2 (or stages an explicitly-marked incomplete folder with
  `--allow-missing-bridges`).
- **The bundle produced in this phase is the executable half only.** Its `Aoko.exe` is a
  `x86_64-pc-windows-gnu` build — the target this workspace can compile and run under wine — not the
  MSVC build `package-windows.yml` produces on `windows-latest`. The workflow is the shippable path;
  the local bundle is the proof that the same script and the same feature set work end to end.
- **Inherited debt, unchanged and still open:** the eight `CORE_AUDIT.md` §5 symbols with no
  production caller; `perfDiagnostics` with no config-frame key; the aim-assist/triggerbot/chest
  stealer/refill/pixel-party e2e gap; the `actions::account_and_server_commands_reach_the_link`
  flake; `window_control` with no test; `scripts/New-GitHubRelease.ps1` still calling the deleted
  `build_release.bat`.
- **The 500-line cap now holds in `aoko-tauri` too.** `host/ops.rs` was 573 lines at `0478aad` and
  595 after this phase's string edits; its `#[cfg(test)] mod tests` moved to
  `crates/aoko-tauri/src/host/ops/tests.rs`, leaving `ops.rs` at 419 and the test module at 175. The
  move is mechanical: same tests, same names, 39 `aoko-tauri` lib tests before and after.
- **`crates/aoko-protocol/src/gtb.rs:77-81` still says the wordlist "lives in `Aoko/Data/`; `aoko-app`
  ships it".** It lives in `crates/aoko-core/assets/gtb_wordlist.js` now
  (`crates/aoko-core/src/runtime/gtb.rs:34`). Pre-existing and outside this phase's files; recorded
  rather than fixed.

## P4.5 Gate record

Run in `/home/debian/.t3/worktrees/aoko-client/t3-rust-phase4-d83b0905d1fd0ee9`, in this order, on
the committed tree's content. Raw log in the handoff.

| Gate | Command | Result |
| --- | --- | --- |
| Formatting | `cargo fmt --all -- --check` | no diff; `EXIT=0` (`EXIT=1` on `5a40734`, see P4.3) |
| Lints | `cargo clippy --workspace --all-targets -- -D warnings` | `Finished` in 12.20 s, no diagnostics; `EXIT=0` |
| Documentation | `RUSTDOCFLAGS="-D warnings" cargo doc --no-deps --workspace` | `EXIT=0` (`EXIT=101` on `5a40734`, see P4.3) |
| Types | `npm --prefix ui run typecheck` | `EXIT=0` |
| Bundle | `npm --prefix ui run build` | 59 modules; `index-CjqQ5cCM.css` 42.12 kB (gzip 11.70), `index-BvgsPX25.js` 303.49 kB (gzip 95.49), 13 woff2; `EXIT=0` |
| Tests | `cargo test --workspace` | **36 suites, 978 passed, 0 failed, 0 ignored**; `EXIT=0`. The drop from `5a40734`'s 39 / 1540 / 5 ignored is the deleted crate: `aoko-app` owned 561 of those tests and all five ignores |
| IPC contract, Rust | `cargo test -p aoko-tauri --test ipc_contract` | 9 passed, 0 failed; `EXIT=0` |
| IPC contract, TS | `npm --prefix ui run test:contract` | `# pass 6`, `# fail 0`; `EXIT=0` |
| Snapshot currency | `cargo run -q -p aoko-tauri --bin ipc_snapshot` then `git diff --exit-code -- ui/src/ipc/contract.snapshot.json` | `SNAPSHOT-DIFF-EXIT=0` — no DTO moved, so no snapshot byte changed |
| Packaged host, Linux | `cargo build -p aoko-tauri --release --features custom-protocol` | `Finished`, 7.7 MB binary; `EXIT=0` |
| Packaged host serves the embedded UI | the release binary under Xvfb `:97`, `vite` not running, nothing on 5173 | the window rendered Combat with `42 modules`, `live host`, `offline`, Manrope + its serif wordmark, and the rail's footer read `version 13.0.0` — the bytes compiled into the binary, because a `devUrl` fetch would have failed with no server |
| Packaged host, Windows | `cargo build -p aoko-tauri --release --features custom-protocol --target x86_64-pc-windows-gnu` | `Finished`, `WIN-PKG-EXIT=0`; `aoko-tauri.exe` 7,322,112 bytes, `PE32+ executable (GUI) x86-64` |
| Bundle folder | `node scripts/package-windows.mjs --out dist/Aoko --triple x86_64-pc-windows-gnu --zip dist/aoko-windows.zip --allow-missing-bridges` | `STAGE-EXIT=0`: `Aoko.exe` 7,322,112; `Manrope-Medium.ttf` 144,696; `Manrope-OFL.md` 4,480; `README.txt` 1,059 |
| The script refuses an incomplete bundle | the same command without `--allow-missing-bridges` | `STRICT-EXIT=2`, naming both bridge DLLs — the behaviour the workflow's six-name assertion also depends on |
| Zip | `unzip -t dist/aoko-windows.zip` | `No errors detected`, 4 files, 7,472,773 bytes, sha256 `c82b057ddf3aa524…` |
| Windows platform suite | `CARGO_TARGET_X86_64_PC_WINDOWS_GNU_RUNNER=wine cargo test -p aoko-platform --target x86_64-pc-windows-gnu` | 238 passed + 1 passed, 0 failed; `EXIT=0` — the same counts Phase 2 reported |

**What this gate does not prove, and must not be read as proving.** No Windows machine ran this
workstation's bundle; `bridge.dll` and `bridge_261.dll` were not built or launched; no Minecraft
client was injected; and the eight live rows in `docs/rust/WINDOWS_SMOKE.md` are all `not run`. The
playbook's Phase 4 exit condition includes that live pass, so **the phase's exit gate is unmet** —
the chain's rule for a gate that cannot be met in this environment, reported rather than weakened.

The diff to review is `git diff t3/rust-phase3..HEAD`, in four commits: the packaged asset path with
the staging script and the workflows; the GPUI crate's deletion with the strings it invalidated; the
`cargo fmt` pass and the ten doc links it could not fix; and this phase's record plus
`WINDOWS_SMOKE.md`, `AGENTS.md` and `README.md`. Two thirds of the Rust file count in that range is
`cargo fmt --all` on `aoko-core`, `aoko-platform` and `aoko-protocol`: `git diff -w` over those three
crates shows 414 insertions and 294 deletions against 2878 and 2758 without it, i.e. nothing in them
changed but line breaks.
