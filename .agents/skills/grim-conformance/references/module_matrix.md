# Module conformance matrix

Every module in `module_catalog`, what it emits, which Grim checks it can reach, and
the honest verdict. Read `references/check_map.md` for the checks themselves.

Columns:

* **Emits** is what the module puts on the wire, from the code, not from the docs.
* **Verdict** is what "behaves like the game expects" means for that module:
  * `clean` should pass on a strict Grim with every check on, including experimental.
  * `clean, experimental off` passes with Grim's defaults; the flagged checks are
    experimental and need `experimental-checks: true` to run.
  * `expected flag` is a module whose entire purpose is an input the server would
    reject. The flag is the module working. See section 2 of `SKILL.md`.
  * `local only` emits nothing a server can see.
* **Watch** is the check that fires first when the module is broken. It is the
  one to read in the alert, not a list of everything that could theoretically go
  wrong.

---

## 1. Hotbar and item transactions

These are the modules with real packet state machines. They are also the ones
that fail loudly and repeatedly when a mapping or a tick delay is wrong.

| Module | Emits | Verdict | Watch |
| :--- | :--- | :--- | :--- |
| Auto Rod | `C09` on select, vanilla right-click use, `C09` on restore | `clean, experimental off` | `PacketOrderE`, `BadPacketsJ`, `PacketOrderG` |
| Throwpot | `C09`, use, `C09` | `clean, experimental off` | `PacketOrderE`, `BadPacketsJ`, `PacketOrderG` |
| AutoHeal | `C09`, use, `C09` | `clean, experimental off` | `PacketOrderE`, `BadPacketsJ` |
| AutoTool | `C09` (selected-slot field write only; vanilla emits `C09` on real change) | `clean, experimental off` | `PacketOrderE`, `BadPacketsA`, `WrongBreak` |
| AutoTotem | `C0E` click in a container (only after two idle non-sprint, non-sneak ticks) | `clean, experimental off` | `MultiActionsC`, `PacketOrderK`, `BadPacketsP` |
| Refill | OS shift-clicks (synthetic Shift held) in an open container | `clean, experimental off` | `MultiActionsC`, `PacketOrderA` |
| Chest Stealer | OS shift-clicks (synthetic Shift held) in an open container | `clean, experimental off` | `MultiActionsC`, `PacketOrderK` |
| Block In | `C09`, smooth visible look, vanilla right-click place with a settled tick, `C09` + look restore | `clean, experimental off` | `PacketOrderE`, `RotationPlace`, `DuplicateRotPlace`, `PacketOrderG` |

`MultiActionsA` (attack while using) is not in the AutoRod row on purpose. A rod
use is a right-click and produces no swing, so the check has nothing to flag
unless something else attacks during the cast. When it does fire during a rod
cast, the bug is a combat module that failed to yield, not AutoRod. That is the
conflict-matrix row, and `packet-and-call-hygiene` names the owner.

Why these are not plain `clean`: `PacketOrderE` and friends are marked
`experimental = true` upstream, so a default Grim does not run them. With
experimental checks on, a correct transaction can still be flagged for changing
the slot in the same tick as a use, because the check has no way to know the two
packets belong to one deliberate sequence. That is a real limitation of the
check, not a defect in the module. Report it as such.

### What "correct" looks like for a transaction

```
select slot (C09) -> at least 2 client ticks -> use -> 4 ticks -> restore slot -> 1 tick settle
```

The tick counts are `kSelectToUseTicks`, `kUseToRestoreTicks` and
`kRestoreSettleTicks` in `auto_rod_core.h`, shared by AutoRod, Throwpot and
AutoHeal. A module that drops below them produces `BadPacketsJ` or
`PacketOrderE` consistently, not occasionally. Occasional flags on a correct
sequence are latency, and section 3 of `SKILL.md` covers how to tell them apart.

---

## 2. Combat

| Module | Emits | Verdict | Watch |
| :--- | :--- | :--- | :--- |
| AutoClicker | OS left click, so the client sends `C0A` + `C02` in vanilla order | `clean` | `PacketOrderB` |
| Jitter | click timing variation from randomization mode; no packets of its own | `local only` | none |
| Right Click | OS right click | `clean` | `BadPacketsU`, `MultiPlace` |
| Aim Assist | relative OS mouse movement toward the target | `clean` | `AimModulo360` |
| Triggerbot | OS left click on a target | `clean` | `Reach`, `Hitboxes`, `PacketOrderB` |
| Kill Aura | pre-motion rotation (walking breakpoint or walking-entry injector on the packet fallback), then attack, then swing (`ServerboundPunchPacket` on 26.3+); first hit waits one delivered movement tick; category toggles wired on both bridges | `clean, experimental off`* | `AimDuplicateLook`, `AimModulo360`, `MultiInteractTarget`, `PacketOrderB` |
| AutoCrystal | `C09` select, rotation, `useItemOn` place, attack + swing | `clean, experimental off` | `PacketOrderB`, `MultiActionsF`, `RotationPlace` |
| Anchor Aura | `C09` select/restore, rotation, `useItemOn` place/charge/detonate | `clean, experimental off` | `PacketOrderE`, `PacketOrderB`, `RotationPlace` |
| Reach | extends the client's own interaction range | `expected flag` | `Reach` |
| Velocity | scales the client's motion vector after a hit (`motionX/Y/Z` on 1.8.9, delta movement on 1.21+) | `expected flag` | `AntiKB`, `AntiExplosion` |
| WTap | waits for the local game-thread attack signal, then taps forward/back (W-Tap/S-Tap) or sneak (Sneak Tap) through key bindings; vanilla emits sprint stop/start; no direct `setSprinting` or raw sprint packets | `clean, experimental off` | `PacketOrderH`, `BadPacketsF`, `BadPacketsG`, `SneakSprint`, `Simulation` |
| Hit Select | withholds a click the server would ignore | `local only` | none |
| Hit Delay Fix | resets the local miss cooldown | `local only` | none |
| Jump Reset | waits hurt edge + optional (optionally randomized) delay/filters, then presses the jump key binding for a configured (optionally jittered) hold; vanilla ticks emit the jump | `clean` | `PacketOrderI`, `Simulation` |

*The Kill Aura verdict excludes `AimDuplicateLook`, which is default-on rather
than experimental and can fire depending on sensitivity. See the rotation
paragraph below.

`FastStab` is in no module's Watch list. It fires on a spear STAB digging packet
sent before the weapon charge is full, and vanilla `startAttack` sends nothing
while the charge is short. Every Aoko click path goes through that gate, and no
Aoko module emits a STAB digging action, so there is no surface that can produce
it. (1.21.11 and newer clients only.)

WTap's row is about the sprint transition, not the module's purpose. It must
not call `setSprinting(false/true)` off-thread: the vanilla client compares
`isSprinting` against its own `serverSprintState` on player ticks and builds its
movement prediction from the same state, so an asynchronous flip produces
`Simulation` offsets and can collapse/duplicate `ENTITY_ACTION` sprint packets
(`BadPacketsF`, `PacketOrderH`). WTap instead triggers once on a rising
left-click attack edge while the player is already sprinting with a living entity
under the crosshair, waits for the local game-thread attack signal (modern attack
ticker reset / 1.8.9 swing start) before any key write, then taps the game key
binding: forward false for W-Tap/S-Tap (plus back true for
S-Tap) or sneak true for Sneak Tap. It waits a configurable hold and an observed
`isSprinting=false` before restoring the physical key state (bounded restore; no
server-synced target hurtTime dependency). Vanilla then stops and restarts sprint
from its normal input tick, emitting the stop and start actions in order with
ordinary movement packets between them. Holding LMB never fires the reset again.
Sneak Tap shares `Resource::Sneak` with SpeedBridge and skips/restores only state
it changed, so Toggle Crouch and manual input are not overwritten
(`BadPacketsG`, `SneakSprint` are the ones to watch for that mode).

Sprint and WTap used to write sprint state through different layers with no
arbitration: Sprint held the sprint key binding while WTap flipped the flag, so
the next client tick undid the reset. They now share one owner at a time. During
WTap's reset window Sprint releases its synthetic key press and does not re-press
until WTap restores, and WTap runs before Sprint in both dispatch loops so the
yield and the re-press land in the same pass when both are due, and within one
Sprint interval (10 ms) otherwise. The arbitration predicate lives in
`sprint_wtap_core.h`, and the conflict matrix in **packet-and-call-hygiene** has
the row. `BadPacketsF` in a combined run now means a third writer mutated sprint
state, not these two racing.

Block In's `DuplicateRotPlace` watch is about placement-tick rotation deltas. It
plans a roof pass (when a support is reachable) and four cardinal wall columns
with a voxel ray check, rotates visibly in capped steps, holds the final look
for two client ticks before clicking, and validates the live crosshair before
every right-click.

Kill Aura is the one to read carefully. The modern bridge syncs the held item,
sends the attack through `GameMode.attack`, then swings, which is the order
`PacketOrderB` wants for 1.9+. Because 26.3 removed the swing packet from
`LocalPlayer.swing(hand)`, the bridge sends `ServerboundPunchPacket` after the
local animated swing; without it every attack trips `PacketOrderB`. The 1.8.9
bridge swings first because 1.8 vanilla does. Both are right for their version.
A Kill Aura that sends the swing on the wrong side of the attack is the single
most common regression in this module, and `PacketOrderB` says so directly.
Kill Aura also holds the first attack for one delivered movement packet after
target acquisition or switch, so the silent rotation packet precedes the hit
instead of the hit being evaluated against the previous look.

Kill Aura's rotation is the other risk, and it is subtler than a wrong packet
order. `ApplySensitivityPatch` in `silent_aura_aim.h` snaps the new yaw and pitch
onto the mouse GCD grid, so two consecutive ticks can land on the same quantized
angle when the target has barely moved. `AimDuplicateLook` is default-on and flags
exactly that: a rotation packet whose yaw and pitch both repeat the previous
values. Whether it fires depends on the sensitivity and the target's motion, so
treat it as the check to watch rather than as a verdict. A run that flags it
consistently at one sensitivity and not another is the module's step size, not the
check being wrong.

Reach and Velocity are the two modules that cannot pass, by design. A pass would
mean the module stopped working. Section 2 of `SKILL.md` has the rules for
reporting them so the result is not mistaken for a failure.

---

## 3. Movement

| Module | Emits | Verdict | Watch |
| :--- | :--- | :--- | :--- |
| Sprint | key binding press (method first, field fallback), yields to WTap reset window; bound forward key and focus/world-transition guards | `clean` | `BadPacketsF`, `PacketOrderH` |
| SpeedBridge | sneak key binding state | `clean, experimental off` | `BadPacketsG`, `SneakSprint` |
| Pixel Party Assist | rotation scaled by reported mouse sensitivity and movement keys | `clean, experimental off` | `AimModulo360`, `Simulation` |

SpeedBridge holds the sneak key, so the client sends the sneak state change in
vanilla order. If the bridge writes the key state directly instead of going
through the binding, `BadPacketsG` fires on every bridge. That distinction is
what the row is for.

---

## 4. Inventory

Covered in section 1 for the modules that click. Click in Chests is the
AutoClicker variant that clicks while a container is open, so it inherits the
container rules:

| Module | Emits | Verdict | Watch |
| :--- | :--- | :--- | :--- |
| Click in Chests | OS left click with a container open | `clean, experimental off` | `MultiActionsC`, `PacketOrderK` |
| Break Blocks | withholds the click when the crosshair is on a block | `local only` | none |
| Fast Place | nothing directly; zeroes the local right-click delay so the client's own use or place fires sooner | `clean, experimental off` | `PacketOrderI`, `PacketOrderN` |

Click in Chests and Break Blocks are click guards rather than emitters. Click in
Chests allows the click through when a chest screen is open; Break Blocks blocks
it when the crosshair is on a block and not on an entity. Neither adds a packet.
`MultiActionsC` and `PacketOrderK` appear in the Click in Chests row because the
click it lets through is the one those checks inspect, not because the module
produces it.

Fast Place is also not an emitter. It only resets `rightClickDelayTimer` on
1.8.9 and `itemUseCooldown` on modern, then yields while AutoRod or KillAura
blocking owns the hand. The use or place packet that follows is the client's own,
sent at the client's own rotation and cursor, which is why the Watch checks are
the ordering ones rather than the scaffolding set.

---

## 5. Render and local only

Nothing here sends a packet the server can attribute to the player. A flag while
only these modules are on means the rig is wrong, not the module.

| Module | Why it is local |
| :--- | :--- |
| Nametags, Nick Hider | Render and string substitution |
| Chest ESP, Block ESP, BedPlates | Read-only scans |
| Trajectories | Local projection from held item |
| TNT Timer, Fireball Warning | Local timers on observed entities |
| No Hurt Cam | Local `hurtTime` write, camera only |
| Closest Player, Fight Status | Read-only HUD |
| HUD Editor, Module List | Overlay layout |
| GTB Helper | Local wordlist solve |
| Murder Mystery, Break Progress | Read-only HUD |
| AntiDebuff | Removes nausea and darkness locally; blindness stays applied and only its fog is suppressed |

AntiDebuff is worth a note because the 1.8.9 and modern bridges do different
things. The legacy bridge calls `removePotionEffect` for nausea only, keeping
blindness in the effect map so sprint and crit gating stay in sync with the
server. The modern bridge removes nausea and darkness and leaves blindness to a
render-side `hasEffect` rewrite. Neither writes a packet. A flag from AntiDebuff
means some other module is the actual source.

---

## 6. Not in the matrix

`Panic` is a keybind action with no switch and no packets. `HUD Editor` is a mode,
not a module. Both are catalog entries that never reach the network.

---

## 7. Bridge coverage differences

`bridge.dll` (1.8.9) and `bridge_261.dll` advertise different module lists:
AutoTotem and Triggerbot are modern-only. A conformance run on 1.8.9 cannot test
them, and a row for them on 1.8.9 is `not applicable`, not `fail`. Check the
`modules` array in the capability payload before recording a result, not the
settings list.
