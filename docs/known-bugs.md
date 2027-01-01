# Known bugs and watchlist

Active defect and verification tracker. Search by module, symptom and function
before changing gameplay behavior. A listed defect is evidence to consider when
its area is touched; it does not automatically expand unrelated tasks.

## Recording findings

- Name the module, symptom, affected version and function, with the date and
  tested revision when known.
- Give the shortest trigger, expected vs actual outcome, evidence and impact.
  Label suspected causes. Omit credentials, player data and raw logs.
- Preserve the difference between a live report, a local reproduction, a local
  fix awaiting live verification, and a confirmed resolution.

## Backtrack on Minecraft 26.3, awaiting live verification

On 2026-12-26 a OneClient 2.16.1 session showed no obvious movement delay.
The original logs omitted Backtrack state. A local Netty test with Minecraft
26.3 movement packets reproduced immediate forwarding on `d600b463`.
`Backtrack.movement` expected direct axis fields, but 26.3 stores them in
a linear or stepped `VecDelta`. The updated helper held both forms, tracked
the final position and released them in order in the same test.

A 2026-12-27 26.3 session still logged only `Backtrack tracking combat target`
and no `Backtrack holding movement`, while its overlay projections reported
`projected=0`. Local tests against actual 26.3 packet classes found one
helper-side gap: 26.3 sends `ClientboundEntityPositionSyncPacket` for player
ground-state changes and periodic syncs, and the helper treated it as an
immediate release barrier. The helper now delays target position syncs as
absolute movement, keeps syncs inside bundles ordered after any held updates,
and handles additional entity-id collection shapes defensively. For a live
check, hold left click on a retreating player in range and look for
`Backtrack holding movement` in the bridge log and the preview outline. A
crosshair check alone does not confirm a hold.

After a 2026-12-27 cross-client comparison, target teleport packets are tracked
as position updates (including relative teleport flags) instead of flushing
the queue, while 1.21.4+ relative moves still decode against the pre-teleport
move codec base like the client. After a 2026-12-28 26.3 live report where
Backtrack froze the server view on first hit, `holdBundle` no longer queues
entire `ClientboundBundlePacket`s (which delayed unrelated bundled packets):
any bundle carrying target movement, syncs, teleports or a reset barrier now
flushes older held updates in order and passes through atomically. `drain()`
and `run()` are exception-safe with a `delay + 150 ms` max-hold cap, and
`backtrack.cpp` logs hold release edges with elapsed duration. Local hurt time
no longer releases Backtrack: release-on-hit follows your own knockback or
explosion packets, and the combat engagement window is 1000 ms. Live
confirmation is still pending.

## Local fixes awaiting live Grim verification

These items from the 2026-12-20 module pass and Windows 26.3 live logs have
code fixes and unit/module tests landed on `refactor/clean-bridges`, but have
not yet had a live Grim re-test:

- **Nametags display health double-count (`display_health.h`):** Fixed heart-glyph
  HP parsing and added unit coverage in `McInjector/tests/display_health_tests.cpp`.
- **Pixel Party sensitivity** — Both bridges accept zero sensitivity. Steering
  scales the mouse count cap with the sensitivity curve. Covered by the Rust
  steering test. Live minimum-sensitivity turns still need verification.
- **BlockIn rewrite (`modules/block_in.cpp`, `block_in_core.h`):** Rewritten
  roof-first + cardinal-wall planner with smooth visible look, live crosshair
  validation, action-key trigger (`blockInActionKey`), `0–1000 ms` place delay,
  and `block_in_module_tests`. A simulated jump now covers extending a wall
  and closing the roof on flat ground. Check jump timing on both live bridges.
- **WTap & Sprint (`modules/sprint_wtap.cpp`, `sprint_wtap_core.h`, `game/mc_121.cpp`):**
  LMB rising edge now arms a pending tap that waits for a local game-thread
  attack signal (modern attack ticker reset / 1.8.9 click/swing signal) before writing
  movement keys, with W-Tap/S-Tap/Sneak Tap modes, chance, reaction delay, hold
  length, wall-clock cooldown, ground/player/weapon filters, and focused/alive/
  world-transition/flight/fluid cancellation. Restore reads the live binding
  state so Toggle Crouch / manual input is not overwritten, and persistent
  restore failures give up after a bounded retry window. Sprint follows the
  bound forward key and focus/world-transition guards; modern `ToggleKeyMapping`
  handling on 26.x is preserved and Sneak physical-key detection now checks
  SDL/GLFW before its raw fallback (`movement_modules_tests`,
  `sprint_wtap_core_tests`). Live Grim verification is still pending.
- **Jump Reset (`modules/jump_reset.cpp`, `jump_reset_core.h`, `bridge_261.cpp`):**
  Bound-forward detection replaces raw W; focus/alive/world-transition/flight/
  fluid guards, optional upward-knockback and target/weapon/sprint/mouse
  filters, configurable reaction delay, randomized delay/hold timing, hold, and
  wall-clock cooldown are wired across both bridges and all settings surfaces. Restore uses live binding state
  with bounded retry and manual-input preservation; modern No Hurt Cam now waits
  for Jump Reset `seenHurt` like 1.8.9 (`jump_reset_core_tests`,
  `movement_modules_tests`). Live Grim verification is still pending.
- **AutoTotem (`modules/auto_totem.cpp`):** Same-tick polls now return without
  pausing timers, disabling unwinds immediately before movement/combat gates,
  and container clicks plus screen open/close run on the client thread via
  `SessionSwitcher.drainClientActions`. Still intentionally waits for two idle
  ticks before clicking.
- **AutoCrystal & Anchor Aura (`modules/auto_crystal.cpp`, `modules/anchor_aura.cpp`,
  `auto_crystal_core.h`, `game/mc_121_combat.cpp`):** Interactions route through
  the client-thread drain queue, damage models Protection/Blast Protection EPF,
  stale original slots clear on manual change, `DeferUse` keeps rotation
  transactions alive without slot theft, and `CombatRays121::Click` cleans up
  JNI local refs.
- **Premotion & KillAura (`kill_aura_premotion.cpp`, `modules/kill_aura.cpp`,
  `bridge_261.cpp`):** Fixed duplicate-look suppression, saved-player packet-stamp
  restoration on exit/suspend/watchdog paths, near-camera `RequestLook` aux
  completion, bounded drain waits, digging-field mappings (`breakingBlock` /
  `field_3717`), and rotation/gating order. Packet-retransform silent walking
  rotation can still produce `Simulation`/`AntiKB` offsets when moving toward an
  off-angle target, and `Reach` flags from the 26.3 session still need a live
  recheck.
  On 2026-12-27 the MoveFix tests verified the rewritten keyboard and player
  classes and checked 6,489 input samples per version against 1.21.11 and
  26.3. Live check pending on both versions. With silent rotation and a
  target 90° to the right, hold W. Silent should keep the camera-relative
  direction and Strict should turn movement toward the target. Stop moving,
  disable Kill Aura and check that the camera and keys return to normal.
- **AutoTool duplicate `C09` (`modules/auto_tool.cpp`):** Stopped forcing
  `currentPlayerItem = -1` so vanilla emits `C09` only on real slot changes.
- **1.8.9 render-sync, matrix check, and transition spin (`3180554`):**
  Added 1.8.9 `setupCameraTransform` hook parity (`calamus_189.h`,
  `render_frame_jvmti.cpp`, `bridge.cpp`) with Polydium Vulkan GL-matrix
  capture, fixed `IsValidWorldMatrix` rejecting `|m[15]| > 0.25`, added
  `g_playerTickStamps18` fallback `sampleMs` tracking, gated per-module
  `ConsiderJobSleep` checks on `!IsWorldTransitionActive()` on both bridges,
  and cleared hook/tick flags on fallback refresh. Needs live 1.8.9/26.x
  verification.
- **Clutch landing prediction and fall guards (`921b3df`):** Replaced
  early-stop `ClearDrop` with 32-tick `PredictDrop` against invalidated
  same-world `lastGroundY_`, added `Forward`-gated constant-momentum gap check,
  expanded search to 18 ticks / 8 layers with `Face::Up` support, stepped
  rotation (`90°/tick`) during switch wait, relaxed `ownsLook` jitter tolerance
  to `0.5°`, added `readFallGuards` on both adapters (Yarn-first on modern),
  and added edge/per-reason rate-limited logs. Needs live 1.8.9/26.x
  verification; check `Clutch:` lines in `bridge_debug.log` /
  `bridge_261_debug.log`.

## Open defects

### ChestStealer physical-probe flag data race (fixed locally, awaiting live verification)
- **Area:** `McInjector/src/main/cpp/bridge_261.cpp` —
  `g_chestStealerBlockProbeFound`, `g_chestStealerBlockProbeAtMs`,
  `IsModernChestStealerPhysicalContainer`, `UpdateChestStealerPhysicalProbe`,
  `ScheduleWorldTransition`.
- **Problem:** The probe flag was written on `ChestScanThread` and read on
  `FastPollThread` through the chest-stealer state builder using plain `bool`
  and `DWORD`. `UpdateChestStealerPhysicalProbe` also called `EnsureEntityMethods`
  and block-probe cache initializers without `g_jniRemapMtx`, racing the
  FastPollThread's cache resets during remap/world transitions. The flag was
  also cleared at the start of every probe, so the 500 ms refresh window could
  publish `physical:false` and reset the host's slot retry blocks mid-loot.
- **Fix:** Both fields are atomic; the probe runs under `g_jniRemapMtx` and
  publishes its result only after a complete scan. The Wayland slot-click path
  now retries transient `CLIENT_ACTION_WAIT` results instead of dropping them.

### AnchorAura `ShouldCancelForOtherOwner` is dead/no-op logic
- **Area:** `McInjector/src/main/cpp/anchor_aura_core.h`,
  `McInjector/tests/anchor_aura_core_tests.cpp`, `modules/anchor_aura.cpp`.
- **Problem:** `persistentOwner && !actedThisTick ? true : persistentOwner`
  simplifies to `persistentOwner`, is not called by the bridge, and the test
  omits the `(true, true)` case. The module duplicates the rule inline.
- **Direction:** Either move the real rule into the helper and call it from
  `modules/anchor_aura.cpp`, or remove the helper and test the module behavior.

### Mapping alias coverage gaps
- **Area:** `McInjector/src/main/cpp/game/mc_121.cpp` (`missTime` lookup).
- **Problem:** HitDelayFix only tries `{"field_1771", "missTime"}` and omits the
  Yarn `attackCooldown` alias, so Yarn-named/mixed runtimes can leave it idle.
- **Direction:** Add the missing aliases or resolve by signature/type, and add
  mapping-compatibility tests for named, intermediary, and Mojmap spellings.

### Legacy item and potion aliases

On 2026-12-26, `check_mappings.py` and the 1.8.9 MCP table showed two stale
aliases in `game/mc_189.cpp` at `b206f792`. If sword or axe class detection
fails on an SRG client, `EnsureAutoToolScoringLocked` tries `func_150891_a`
for the weapon ID fallback. The table maps `getIdFromItem` to `func_150891_b`.
`EnsureItemClassificationLocked` also lists the unknown `func_76456_e` after
the correct `func_76456_a` for `getPotionID`. No live failure confirmed.

### AutoTool container guard false positives
- **Area:** `McInjector/src/main/cpp/game/mc_121.cpp` — `IsContainerBlockLocked`.
- **Problem:** Keys such as `bookshelf` match as container blocks despite having
  no container UI, and broad `chest` substring matching can over-match. Bedwars
  mode can skip useful tool swaps while mining these blocks.
- **Direction:** Match concrete container block types/tags rather than broad
  substrings.

### `calamus_189.h` `getFloat` alias collision
- **Area:** `McInjector/src/main/cpp/jni_core/calamus_189.h` (`func_150288_h` row).
- **Problem:** Adding `getFloat` to `gen_calamus_189.py` emitted an unused
  `func_150288_h` `(ILjava/nio/FloatBuffer;)V` row pointing at `m_29750671`
  (an NBT SRG id collision with no current callers).
- **Direction:** Leave or filter the unused SRG alias in `gen_calamus_189.py`
  only if a lookup ever queries `func_150288_h`.

## Remaining test coverage gaps

- No native test covers AutoTotem pause/resume accounting, live idle input
  sampling, or disabling mid-transaction while moving (only the pure
  `auto_totem_core.h` state machine is unit-tested).
- `ShouldCancelForOtherOwner` lacks the `(true, true)` case.
- No tests cover Pixel Party sensitivity `0.0`/low-sensitivity convergence or
  ChestStealer physical-probe thread safety.
