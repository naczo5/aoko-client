---
name: add-client-module
description: >-
  Step-by-step workflow for adding or updating a module or setting across the full
  Aoko stack: module_catalog, UI, Profile, TCP config, string-list capabilities,
  overlay list, keybinds, and native bridges. Use when creating cheats, overlays,
  or utilities. Combat, hotbar, inventory, and JNI-mutation modules must also follow
  packet-and-call-hygiene.
---

# Adding a Client Module to Aoko

The Rust host + native bridge means a feature is unfinished until every
surface `module_catalog` declares is wired. The config-map test in
`crates/aoko-core/src/config_map.rs` is the contract: every key must have a live
source, in both directions.

If the module writes held items, uses items, attacks, opens inventories, or
otherwise mutates gameplay, stop and follow **packet-and-call-hygiene** first
(AutoRod / AutoTool / AutoTotem / KillAura conflicts). Overlay-only modules skip
that skill.

If the behavior is being reproduced from in-JVM Java (event bus, Mixins, mapping
wrappers), follow **java-to-jni-port** before writing JNI. Unwrap to vanilla
APIs; do not copy their types into the game JVM.

---

## 0. Register in `module_catalog` first

Canonical file: `crates/aoko-protocol/src/module_catalog.rs`.

1. Add an `Entry` with a stable `id` (lowercase, matches JSON keys).
2. Set `required_surfaces: Surfaces` (`Surfaces::KEYBIND_GUI`, `KEYBIND_MAPS`,
   `DISCORD_RPC`, `OVERLAY_LIST`, `CAPABILITY`). Use `STANDARD_SURFACES` unless
   the module is keybind-only, overlay-only, or similar.
3. Set `overlay_probe` to a unique string that must appear in the modern bridge
   `pushMod` block (e.g. `"cfg.autoToolEnabled"`).
4. Mark `dev_only` or `managed_only` when that is actually true.

Then satisfy every surface the entry requires. Do not start with the UI alone.

---

## 1. Architecture flow

```
module_catalog.rs ──> app.rs (controller) + profile.rs
        │
        ├── ui/src/data/tabs.ts + ModuleTab.tsx (card + keybind button id)
        ├── runtime/keys.rs (toggle / action binds)
        └── config_map.rs (config JSON, port 25590)
                    │
                    ▼
              bridge_capabilities.h  (string sets, not bitflags)
                    │
              bridge.cpp / bridge_261.cpp
                    │
              inbound state ──> game-state types in crates/aoko-protocol
```

Capabilities are **JSON name lists** (`modules`, `settings`, `state`), duplicated
in the capability name lists of `crates/aoko-protocol/src/capabilities.rs` and
`bridge_capabilities.h`. There are no `CAP_*` bitflags.

---

## 2. Implementation layers

### Layer 1 — Controller property (`crates/aoko-core/src/app.rs`)
The module's property and its switch live with the other controllers. Clamp in the setter.

### Layer 2 — Profile (`crates/aoko-protocol/src/profile.rs`)
Save/load and the patch key list (`apply_patch`, `patch_keys`). Round-trip in tests.

### Layer 3 — UI (`ui/src`)
Category card on the tab, controls in `ui/src/views/ModuleTab.tsx` fed from
`ui/src/data/tabs.ts`. Keybind button on the **module card** (id = catalog id),
not a separate page. Gate visibility with capabilities like neighboring modules.

### Layer 4 — TCP config (`crates/aoko-core/src/config_map.rs`)
If the bridge or overlay needs the setting, add it to the serialized config
object. Keep key names stable; the config-map test greps this payload.

### Layer 5 — Capabilities
* `crates/aoko-platform`'s capability table and
  `McInjector/src/main/cpp/bridge_capabilities.h` — add the module id and every
  setting/state field name to the correct version set (legacy vs 1.21/26.x).
* Gate UI from the live capabilities payload, not from assumed bit masks.

### Layer 6 — Keybinds (`crates/aoko-core/src/runtime/keys.rs`)
If the module is keybindable: register the dispatch, profile defaults, and the
toggle. Action binds (AutoRod use key) are extra and must not collide with the toggle.

### Layer 7 — Overlay list
Modern (and legacy if advertised) `pushMod` / module-list code must contain the
catalog `overlay_probe`. Overlay-only modules still parse config in `ParseConfig()`.

### Layer 8 — Native bridges
* 1.8.9: `McInjector/src/main/cpp/bridge.cpp` — `ParseConfig()`, mappings,
  tick/premotion logic or ImGui overlay.
* 1.21 / 26.x: `bridge_261.cpp` — Yarn-first then Mojmap arrays.
* Shared sequencing belongs in a header (`auto_rod_core.h`, `auto_tool_core.h`)
  plus `McInjector/tests`. Do not fork the lockout rules per bridge.
* Overlay drawing is draw-only unless the module owns mutation.
* Menu-injection (1.8.9): mappings must recover after injecting on the title screen.

### Layer 9 — Inbound game state (when the loader needs new JVM fields)
Bridge JSON → the game-state types in `crates/aoko-protocol` + capabilities
`state` list + parser. Config host→bridge is not enough for values the
overlay/loader reads back.

### Layer 10 — Tests
* `cargo test --workspace`, plus the native header harness
  `McInjector/run_tests.bat`.

### Layer 11 — Docs
User-visible modules: Starlight page, `astro.config.mjs` sidebar, README feature
line if it is a headline module. Follow **write-docs** (match current GUI; delete
old mentions instead of documenting removals).

---

## 3. Branch: overlay vs managed input vs native mutation

| Kind | Typical work | Extra skill |
| :--- | :--- | :--- |
| Overlay / ESP / HUD | ParseConfig + ImGui + WorldToScreen | none |
| Rust input (clicker, aim, SpeedBridge) | Controller loop + config so the UI matches | none unless it also swaps items |
| Native JNI / packets / hotbar | Both bridges + exclusive-resource lockout | **packet-and-call-hygiene** |
| Port from in-JVM Java | Unwrap to vanilla APIs, then pick a row above | **java-to-jni-port** |

---

## 4. Verification

```bash
cargo fmt --all -- --check
cargo clippy --workspace --all-targets -- -D warnings
cargo test --workspace
npm --prefix ui run typecheck && npm --prefix ui run build && npm --prefix ui run test:contract
cargo test -p aoko-tauri --test ipc_contract
```
