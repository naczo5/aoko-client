# Phase 1 migration checklist

Live status of every Phase 1 row of [`TAURI_ORCHESTRATOR_PLAYBOOK.md`](TAURI_ORCHESTRATOR_PLAYBOOK.md)
section 3, and of every `UNWIRED`/dead row in [`CORE_AUDIT.md`](CORE_AUDIT.md). Kept current as the
work landed; the last section is the gate record.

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
