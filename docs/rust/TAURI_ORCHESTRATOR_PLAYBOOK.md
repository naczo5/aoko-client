# Aoko Rust + Tauri Orchestrator Playbook

This document is the operating contract for an orchestrator agent (such as DeepSeek) migrating Aoko from the GPUI frontend (`crates/aoko-app`) to Tauri v2 while auditing and fixing all core runtime modules.

Follow this file literally. Do not skip phases, do not improvise architecture, and do not mark any task complete without the exact proof required below.

---

## 1. Architecture Boundaries (Non-Negotiable)

### What stays in Rust (do not rewrite from scratch)
- `McInjector/` (C++ bridges): immutable wire counterpart. Only touch if a verified bridge bug is proven against `docs/rust/WIRE_CONTRACT.md`.
- `crates/aoko-protocol/`: pure data, wire codecs, `ModuleCatalog`, `Profile`, palettes, HUD layout, GTB solver, stats aggregation. Zero OS, socket, or UI dependencies.
- `crates/aoko-platform/`: OS traits and Windows/Linux implementations (`InputBackend`, `WindowInspector`, `ProcessInspector`, `NativeBridgeInjector`, TCP transport, MC ping, Discord IPC).
- `crates/aoko-core/`: all module controllers, automation loops, state coordination, and the headless runtime owner (`AokoRuntime`).

### What gets replaced
- Delete `crates/aoko-app` (GPUI) once Tauri parity is proven.
- Replace it with:
  - `crates/aoko-tauri/` (thin Tauri v2 Rust host: commands, throttled event emitter, window lifecycle, asset bundling).
  - `ui/` (React + TypeScript strict + Vite + plain CSS variables). React + TypeScript is mandatory here because standard web UI tooling avoids custom framework hallucinations and maps cleanly onto Aoko's CSS design tokens.

### Hard runtime rules
1. **Zero gameplay logic in JavaScript.** Click loops, aim assist, triggerbot, chest stealer, refill, pixel party, keybind hooks, bridge TCP, and config persistence stay 100% in Rust. The WebView is a dumb control panel and throttled status viewer.
2. **Dedicated Win32 hook thread.** `WH_KEYBOARD_LL` and `WH_MOUSE_LL` must be installed and message-pumped on a dedicated Rust OS thread in `aoko-platform` / `aoko-core`. Never drive input hook polling from a UI frame loop or WebView timer. Keybinds and hold-to-click must work when the Aoko window is minimized or unfocused.
3. **Throttled IPC updates.** Never forward raw bridge ticks to JS. Emit one coalesced UI snapshot event at most 15 to 20 times per second, and pause snapshot emission when the window is minimized or hidden.
4. **No UI logic in `aoko-core`, no business logic in `crates/aoko-tauri`.** `AokoRuntime` must live in `aoko-core` so every module, keybind, action bind, bridge sync, and loop can be integration-tested without launching Tauri.
5. **Strict file size cap.** No new source file (Rust or TypeScript) may exceed 500 lines. Split by domain (one view per tab, one component per control, one IPC command module per domain). Never recreate a monolithic `shell.rs`.

---

## 2. Ground Truth Sources (Stop Guessing)

Never infer how a module works from docstrings or migration summaries. Always read the real source:

1. **C# behavior ground truth:** The working C# host is still in git history on branch `dev`. Read it directly with:
   - `git show dev:Aoko/Core/Clicker.cs`
   - `git show dev:Aoko/Core/InputHooks.cs`
   - `git show dev:Aoko/Core/GameStateClient.cs`
   - `git show dev:Aoko/Core/ChestStealerController.cs`
   - `git show dev:Aoko/Core/RefillController.cs`
   - `git show dev:Aoko/Core/AimAssistMotionController.cs`
   - `git show dev:Aoko/MainWindow.xaml`
   - `git show dev:Aoko/MainWindow.xaml.cs`
2. **Bridge wire ground truth:** `McInjector/src/main/cpp/bridge.cpp`, `McInjector/src/main/cpp/bridge_261.cpp`, and `docs/rust/WIRE_CONTRACT.md`.
3. **Visual ground truth:**
   - Layout density, spacing, and control grouping: `screenshots/121_gui.png` and `git show dev:Aoko/MainWindow.xaml`.
   - Palette, typography, glass surfaces, and borders: `.agents/skills/design-aesthetic/SKILL.md`.
   - Complete control inventory: `docs/rust/UI_INVENTORY.md`.

---

## 3. Phased Goals and Exit Gates

Execute phases strictly in order. Do not start Phase N+1 until every exit gate in Phase N is verified with command output.

### Phase 0: Core Wiring & Dead-Code Audit (Before Any Tauri Code)
**Goal:** Find every module, keybind, action key, and command that is dead, partially wired, or diverges from `dev:Aoko/Core/`.

**Deliverable:** Create `docs/rust/CORE_AUDIT.md` containing a row for every item in:
- `aoko_protocol::module_catalog::ALL` (every module)
- Action binds: `auto_rod_action_key`, `throwpot_action_key`, `panic_key`
- Every loop in `crates/aoko-core/src/loops/`
- Every bridge action: `reloadMappings`, `account.getSession`, `account.setSession`, `account.restoreSession`, `server.join`

For each row, record:
1. Exact C# trigger and behavior (`dev:Aoko/...:line`).
2. Current Rust production caller (`file:line`, or `MISSING`).
3. Known gaps or mismatches.

**Exit gate:** Every single module and action bind is listed. Any code that only has unit tests and zero production callers is explicitly flagged `UNWIRED`.

---

### Phase 1: Headless `AokoRuntime` & Core Parity Fixes
**Goal:** Make every core module actually work end-to-end in Rust without any GUI attached.

**Tasks:**
1. Extract runtime orchestration (`ingest`, loop supervision, keybind dispatch, action bind dispatch, GTB polling, stats tracking, Discord RPC, profile autosave) out of `crates/aoko-app/src/runtime.rs` into a clean, modular `crates/aoko-core/src/runtime/` directory.
2. Put Windows low-level hooks (`WH_KEYBOARD_LL`, `WH_MOUSE_LL`) on a dedicated OS thread with a real Win32 `GetMessageW` pump so key events, mouse held state, and action keys fire immediately even when the UI is hidden or idle.
3. Wire every `UNWIRED` feature from Phase 0. Known gaps to fix immediately:
   - Dispatch `auto_rod_action_key` (press + release to bridge), `throwpot_action_key`, and `panic_key` (disarms all active modules immediately).
   - Verify `AutoClicker` and `RightClick` hold-to-click behavior, chest guards, break-blocks guard, and `HitSelect` live toggle.
   - Verify `AimAssist` reads live `auto_left_clicking` from the active click stream, not a stale snapshot.
   - Verify `Triggerbot`, `ChestStealer`, `Refill`, and `PixelPartyAssist` coordinate mapping, client rect, freshness checks, and cooldown gates against `dev:Aoko/Core/`.
   - Verify config push to bridge happens on every module toggle and setting change (debounced where C# debounced, never dropped).
4. **Ban bypass fallbacks in production traits.** Remove `Option<bool>` / "if `None`, pretend enabled or held" behavior from `LoopSense`. Switches and physical mouse buttons must be explicit `bool` values so tests cannot silently skip real guards.
5. Write an end-to-end integration test suite (`crates/aoko-core/tests/runtime_e2e.rs`) using a real loopback TCP fake bridge and a scripted fake `InputBackend`. Every module must have a test proving:
   - It does nothing while disarmed.
   - It activates on its real trigger (hold mouse button, keybind press, action key, or bridge state).
   - It stops immediately on release, disarm, panic key, menu open, or window unfocused.

**Exit gate:**
- `cargo test --workspace` passes with 0 failures.
- `cargo clippy --workspace --all-targets -- -D warnings` passes with 0 warnings.
- `CARGO_TARGET_X86_64_PC_WINDOWS_GNU_RUNNER=wine cargo test -p aoko-platform --target x86_64-pc-windows-gnu` passes (or Windows native `cargo test`).
- Every row in `docs/rust/CORE_AUDIT.md` has a verified production caller and an E2E test in `runtime_e2e.rs`.

---

### Phase 2: Tauri v2 Shell & Typed IPC Contract
**Goal:** Stand up a minimal, rock-solid Tauri v2 host wrapping `AokoRuntime`.

**Tasks:**
1. Add `crates/aoko-tauri` (Tauri v2) and `ui/` (Vite + React + TypeScript strict).
2. Define a small, explicit IPC surface in `crates/aoko-tauri/src/commands/`:
   - `bootstrap()`: returns catalog metadata, active profile, module states, bridge status, palettes, saved configs, accounts, servers.
   - `set_module_enabled(id, enabled)`
   - `update_profile(patch)` (validated and clamped in Rust, persisted asynchronously, pushed to bridge)
   - `set_module_keybind(id, vk)` and `set_action_keybind(action, vk)`
   - `start_keybind_capture()` / `cancel_keybind_capture()` (captured via Rust input hook or window keydown, supporting mouse side buttons X1/X2 and Escape to unbind)
   - `inject_target(pid)` / `list_targets()` / `reload_mappings()`
   - `profile_list()`, `profile_load(name)`, `profile_save(name)`, `profile_delete(name)`, `open_configs_folder()`
   - `palette_*`, `account_*`, `server_*`, `stats_reset()`, `window_controls` (minimize/maximize/close/drag)
3. Push one throttled event `aoko://state` (max 15 to 20 Hz, suppressed while minimized) carrying dynamic telemetry: connection state, bridge capabilities, active module flags, stats snapshot, GTB solved text, ping updates.
4. Keep `crates/aoko-tauri` thin. If a command handler grows past 40 lines, the logic belongs in `aoko-core`.

**Exit gate:**
- `cargo check -p aoko-tauri` and `npm --prefix ui run typecheck` and `npm --prefix ui run build` all succeed cleanly.
- Automated IPC contract test verifies every catalog module ID round-trips cleanly between Rust and TypeScript types.

---

### Phase 3: Frontend UI (Beat C# Visually, Zero Layout Defects)
**Goal:** Build a sharp, cohesive UI that matches C# layout ergonomics while upgrading aesthetics per `.agents/skills/design-aesthetic/SKILL.md`.

**Design and layout requirements (explicitly fixing GPUI defects):**
1. **Typography:** Load crisp sans (`Manrope` / `Inter` / `Segoe UI`), monospace (`JetBrains Mono`) for values/binds, and understated serif (`Fraunces`) for the brand title if used. Never ship fallback Linux `LiberationSans`.
2. **Sidebar rail (180px to 200px):**
   - Search trigger button displays label + `Ctrl K` keycap cleanly with zero clipping or overflow.
   - Tab buttons have crisp active styling (tinted surface, subtle border, left vertical accent bar matching C#).
   - Footer shows version/update status and compact armed/module count without awkward two-line wrapping.
3. **Cards and controls:**
   - Consistent heading scale across all cards (`AutoClicker`, `Right Click`, `Aim Assist`, etc. all use the same heading class).
   - Every slider displays human-formatted values (e.g. `Randomization` displays `Basic` / `Medium` / `Advanced`, never raw `2`; decimals formatted consistently).
   - Toggle switches (smooth pill transition), checkboxes, custom dropdowns, and keybind buttons have visible hover, focus, active, and disabled states. Disabled controls show a tooltip explaining why (e.g. missing bridge capability).
   - Compact action rows: Config Load / Save / Delete sit horizontally on one row, not stacked as giant full-width bars.
   - Palette picker renders a multi-column grid of visual swatch cards (background + panel + accent preview), not a flat vertical list of tiny squares.
4. **All 9 tabs + dialogs:**
   - Tabs: `Combat`, `Render`, `Utility`, `Risky`, `Beta` (dev mode), `Accounts`, `Servers`, `Stats`, `Settings`.
   - Overlays/Modals: `Ctrl+K` Command Search overlay (true floating modal with backdrop, keyboard navigation, inline toggle switches), Color Picker modal, Window/Process Picker modal, Loader view (pre-injection) <-> Control Panel view.
   - Theme switching updates CSS custom properties (`--bg`, `--panel`, `--accent`, `--border`, `--text`, etc.) live from Rust palette definitions.

**Visual verification gate (mandatory):**
- Capture screenshots of all 9 tabs, the Loader screen, the `Ctrl+K` modal, and at least 3 palettes (`Slate`, `Nord`, `Cherry`) at `1020x760` and `1280x820` via Playwright against the Vite dev/preview build (with mocked IPC data) AND from the live Tauri build.
- Inspect every screenshot against this checklist before approving:
  - [ ] Zero clipped text or overflowing badges anywhere.
  - [ ] Zero raw enum integers displayed to users.
  - [ ] Consistent heading sizes and card padding across every tab.
  - [ ] Active tab indicator clearly visible.
  - [ ] Compact button groups (no giant stacked Load/Save/Delete bars).
  - [ ] Scrollbars clean and never overlapping card borders or right-aligned values.
  - [ ] Disabled controls visibly distinct with working tooltips.

---

### Phase 4: Windows Build, Packaging, and Live Smoke Gate
**Goal:** Ship a runnable Windows bundle and verify it against real Minecraft + `bridge.dll` / `bridge_261.dll`.

**Tasks:**
1. Verify Windows build produces a single runnable folder/zip containing `Aoko.exe`, `bridge.dll`, `bridge_261.dll`, and any bundled assets.
2. Delete `crates/aoko-app` (GPUI) and remove `gpui` / `gpui_platform` from workspace `Cargo.toml` and `Cargo.lock` once Tauri passes all checks.
3. Update `AGENTS.md`, `README.md`, and CI workflows (`.github/workflows/`) for the new Tauri build steps.
4. Run the manual/live Windows smoke checklist (recorded in `docs/rust/WINDOWS_SMOKE.md`):
   - Launch app -> Loader discovers running Minecraft/Lunar instance -> Inject succeeds -> TCP bridge connects.
   - Toggle AutoClicker -> does NOT click until LMB is physically held -> stops immediately on release -> pauses in chests/menus.
   - Hold LMB with AimAssist enabled -> smooth assist, stops when menu opens.
   - Triggerbot fires only on valid crosshair target and respects cooldown threshold.
   - AutoRod action key and Throwpot action key trigger bridge actions cleanly.
   - Panic key disarms all active modules while game is focused.
   - Save named config -> edit values -> load config -> all UI controls and bridge settings sync.
   - Switch theme palette -> instant live update, survives restart.

---

## 4. DeepSeek Orchestrator Rules (Mistake Prevention)

These rules exist specifically to stop common DeepSeek orchestrator failure patterns. Violating any rule invalidates the task.

### Rule 1: Never trust a subagent's summary
Subagents frequently claim "implemented and tested" while leaving dead code, skipped guards, or broken builds. After every worker finishes, the orchestrator must independently verify:
1. `git diff --stat` and `git diff` on every touched file.
2. Exact command outputs (compile, clippy, tests) run directly by the orchestrator or an independent verifier.
3. Production call-site check: `grep` for every new function/struct to prove it is actually called from the real runtime path, not only from `#[cfg(test)]`.

### Rule 2: Keep every worker task tiny and bounded
Never assign broad prompts like "port all Combat modules" or "build the Settings tab and backend".
- One worker = one module fix OR one tab OR one IPC command group.
- Hard limit: each worker task should touch at most 2 to 5 files and change under 400 lines.
- If a task needs more than 400 lines, split it into two sequential tasks first.

### Rule 3: Require ground-truth citations in every brief and every PR
Before assigning any core bug fix or module port, the orchestrator must inspect `git show dev:Aoko/...` itself and paste the relevant C# line numbers and behavior rules directly into the worker's brief. Workers are forbidden from coding module behavior from memory.

### Rule 4: The "Mutation / Repro First" rule for bug fixes
For every core bug fix:
1. First write a failing test against `AokoRuntime` (not a stubbed unit helper) that reproduces the bug.
2. Run it and confirm it fails for the expected reason.
3. Apply the minimal fix.
4. Confirm the test passes and no unrelated tests broke.

If a fix does not have a failing-before / passing-after test, reject it.

### Rule 5: Stop-the-line after 2 failed attempts
If the same build error, test failure, or runtime bug fails twice in a row:
- STOP patching symptoms.
- Read the actual compiler output, stack trace, or ground-truth C# code from scratch.
- Write down the exact root cause in 3 sentences before touching code a third time.

### Rule 6: No silent stubs, placeholders, or `todo!()`
- Never ship a UI button wired to a no-op handler or `console.log`.
- Never ship a Rust trait method that returns `Ok(())` or `None` to hide missing platform support unless the UI explicitly surfaces the unsupported state to the user.
- Never suppress clippy warnings with `#[allow(...)]` unless a one-line comment explains why the lint is mathematically wrong there.

### Rule 7: Maintain one live ledger file
Keep `docs/rust/MIGRATION_CHECKLIST.md` updated after every merged task. Each row tracks:
`Item | Phase | Ground Truth Ref | Production Caller | Automated Test | Visual/Live Check | Status`
The orchestrator is forbidden from starting a new task until the previous task's row is updated with file:line evidence.

### Rule 8: Use an adversarial reviewer at every phase boundary
At the end of Phase 1, Phase 2, Phase 3, and Phase 4, run a separate reviewer pass with ONLY:
- The git diff since the previous phase gate.
- The phase exit criteria from Section 3.
- Zero builder summaries or self-praise.

The reviewer's job is to try to break the build, find unwired controls, find visual defects in fresh screenshots, and fail the gate if any exit criterion lacks hard proof.

---

## 5. Worker Brief Template (Copy for Every Subtask)

```markdown
## Task: <short concrete title>
## Phase: <0 | 1 | 2 | 3 | 4>

### Ground truth to match
- C# reference: `git show dev:Aoko/<path>` (lines X-Y)
- Wire / UI reference: `<path>` (lines X-Y)

### Files you own (do not edit anything outside this list)
- `<file 1>`
- `<file 2>`

### Concrete acceptance criteria
1. <observable behavior 1>
2. <observable behavior 2>
3. <real production caller proof>

### Out of scope
- Do not refactor unrelated files.
- Do not add new crates or dependencies without orchestrator approval.
- Keep every new/modified file under 500 lines.

### Required verification output in your reply
- Exact command(s) run and raw pass/fail counts.
- `file:line` proving production wiring (not just test code).
- For bug fixes: test name that failed before the fix and passes after.
```

---

## 6. Adversarial Reviewer Prompt Template

```markdown
You are reviewing Phase <N> of the Aoko Rust + Tauri migration.
Ignore all claims about what "should" work. Verify everything from disk and live command output.

1. Run the Phase <N> exit gate commands from `docs/rust/TAURI_ORCHESTRATOR_PLAYBOOK.md` yourself.
2. Check `git diff --stat <base>..HEAD` for files > 500 lines, out-of-scope edits, stubbed handlers, or `None`-bypass test doubles.
3. For every claimed feature or bug fix, verify a live production caller exists outside `#[cfg(test)]`.
4. For UI changes, regenerate fresh screenshots and inspect every image for clipping, raw enum numbers, inconsistent typography, or broken layouts.
5. Output one verdict: `APPROVE` or `REJECT`, followed by a numbered list of exact `file:line` blockers.
```
