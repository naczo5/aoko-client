# Packet Conflict & Module Concurrency Matrix

BadPackets on Grim/Vulcan/Polar is usually two modules writing the same resource
in one tick. Apply these rules to **every** module, not only KillAura.

---

## 1. How to use this matrix

1. List the resources the new module writes (held slot, use-item, attack, window,
   look, break, sprint state).
2. Find every existing owner of those resources.
3. Pick a single winner for the overlapping window (pause, queue, or disable).
4. Encode the pause as an explicit ownership claim (`lc::game::Ownership` in
   `game/ownership.h`) or guard (`s_inStamp`, `g_killAuraBlocking`) — not as
   “hopefully the other loop is idle.”

---

## 2. Concurrency Conflict Matrix

| Active Module A | Active Module B | Collision Hazard | Arbitration |
| :--- | :--- | :--- | :--- |
| **AutoRod** | **AutoTool** | AutoRod writes the rod slot and waits ~2 ticks before a vanilla right-click. AutoTool weapon-swap (entity hover or held LMB) snaps the slot back, so the use/attack lands on the sword/tool. Grim treats that as BadPackets (wrong held item). | **Exclusive hotbar:** AutoRod acquires `Resource::Hotbar` in `lc::game::Ownership` (`modules/auto_rod.cpp`). AutoTool checks `Ownership::ownerOf(Resource::Hotbar)` and busy flags (`modules/auto_tool.cpp`) and must not swap-to or swap-back until the rod restore has settled. |
| **AutoRod** | **Autoclicker / Triggerbot / KillAura** | Left-click or attack during the select-to-use window uses the previous item or attacks while the server still has the old `C09`. | Pause combat and mining owners for the whole AutoRod transaction. AutoRod use is OS right-click on the game loop, not an off-thread `sendUseItem`. |
| **AutoRod / ThrowPot / AutoHeal** | **AutoTool / AutoTotem** | Ineligible action presses queued during a screen or another cast replay later and steal the hand. | Drop ineligible presses at the native boundary; never drain a stale request into an already-open screen or after focus returns. AutoTool pauses for the whole transaction. |
| **AutoRod** | **AutoTotem** | Totem offhand/hotbar swap during rod select/use/restore. | AutoTotem yields while any exclusive hotbar transaction is active. |
| **AutoTool** | **KillAura / Triggerbot** | AutoTool swaps to a tool or weapon while KillAura is mid swing/`C02` or AutoBlock `C08`. | Do not swap during `s_inStamp` / `g_killAuraBlocking`. Write only the selected-slot field (`view.selectSlotField`) and let the client tick emit `C09` on a real change (do not invalidate `currentPlayerItem = -1` and never call `syncCurrentPlayItem` from the worker). |
| **AutoTotem** | **KillAura AutoBlock** | Totem swap while the server still sees a sword-block `C08`. | KillAura holds `s_inStamp` / `g_killAuraBlocking`. AutoTotem yields mid-attack and while blocking. |
| **BlockIn** | **AutoRod / ThrowPot / AutoHeal / AutoTool / FastPlace / AutoCrystal / AnchorAura / AutoTotem / AutoMace** | BlockIn owns hotbar slot, use-item input and visible look while a cover run is active; another owner acting mid-run would fight the slot/look or interrupt a placement. | BlockIn acquires `Resource::Hotbar` and `Resource::UseItem` in `lc::game::Ownership` (`modules/block_in.cpp`) and checks busy owners before starting, aborting/restoring on conflict. The others yield while `g_blockInModule.active()`. Triggered by the `blockInActionKey` action bind while enabled; a second press cancels an active or pending run. Waiting up to 3 s for another live owner or Kill Aura auto-block to clear does not consume later presses; enabling Kill Aura or Triggerbot alone does not block activation. |
| **AutoTool** | **all hotbar owners** | A stale `swapped` latch made AutoTool look like a permanent hotbar owner when Swap back was off. | Ownership is transient: swap-to/swap-back pending is exclusive, and a completed swap with Swap back off releases the hotbar. A manual slot change cancels swap-back. AutoTool yields while KillAura is blocking. |
| **AutoCrystal** | **AutoTool / AutoTotem** | AutoTool can swap the selected slot while AutoCrystal is rotating; starting a crystal placement during AutoTotem `OPEN`/`SETTLE`/`HOVER` cuts across the totem transaction. | AutoCrystal holds `g_acPlacePending121` and defers its transaction slot (`DeferUse`) from slot select through rotation and use, re-checks the held item before `useItemOn`, and yields to `IsAutoTotemTransactionActive121()` (while AutoTotem aborts pre-pickup transactions on movement so it cannot starve AutoCrystal). Slot restore waits for idle (`ShouldRestoreOwnedSlot`). |
| **AnchorAura** | **AutoRod / ThrowPot / AutoHeal / AutoTool / AutoTotem / AutoCrystal** | Anchor Aura owns hotbar slot (including restore), use-item and look across a multi-step place/charge/detonate transaction; AutoCrystal and Anchor Aura share the combat look claim. | `AnchorAuraBusy121` / `IsAutoCrystalPlacePending121` + `ClaimExplosiveAction121`; persistent owners cancel and restore, single-tick AutoTotem/AutoCrystal actions only yield the current tick without wiping `g_aaPending`/`g_aaTx`; `CombatConflict121(tick)` reports the specific owner. |
| **KillAura / Triggerbot** | **Chest Stealer** | `C0A`/`C02` while a container is open (`C0E` clicks). Instant inventory-combat flag. | Combat (and AutoRod) require `currentScreen == null` unless a documented inventory-combat option is on (disallowed on strict servers). |
| **KillAura silent aim** | **Aim Assist `SendInput`** | Network yaw and OS mouse both try to own look. | Aim Assist only moves the physical camera. KillAura only patches outbound `C03` in pre-motion and restores before present. |
| **KillAura AutoBlock** | **FastPlace / BlockIn / SpeedBridge** | Two `C08`s in one tick (air-block vs real place) or sneak/place races. | FastPlace and BlockIn yield while `g_killAuraBlocking` / KillAura is blocking. SpeedBridge only writes the sneak key and currently does not gate on blocking; avoid combining it with auto-block if sneak release matters. |
| **Hit Delay Fix** | **KillAura / Triggerbot** | Resetting the miss counter out of step with attacks can mask the local cooldown without changing attack strength. | Hit Delay Fix writes only the local miss counter while enabled in a world outside screens. It must never touch attack strength or another module's cooldown. |
| **KillAura AutoBlock** | **Triggerbot** | Triggerbot injects a real OS click, invisibly to the bridge's per-tick use/attack gate; during the state-frame handover both can attack in one tick. | Triggerbot yields when `killAuraHasTarget`; the handover is best-effort (~50-100 ms state lag). Keep **Require click** on and expect one possible extra swing in the handover window. |
| **BlockIn roof / Freecam** | **Jump Reset** | Both own `Resource::Jump`; one holding or pressing jump while the other requests it can drop a BlockIn roof jump or produce duplicate synthetic jump state. | Jump Reset acquires `Resource::Jump` with `Owner::JumpReset` before pressing and reports a busy status when acquisition fails. BlockIn and Freecam also acquire `Resource::Jump`; Jump Reset skips its reset instead of stealing the key and restores only while the live binding still matches its synthetic write. BlockIn waits up to 1 s / 20 ticks for a transient Jump Reset lease to end and the player to land before giving up on the roof jump, and only marks the roof attempt consumed after the lease and press succeed. |
| **Sprint** | **WTap** | Sprint holds `keyBindSprint` pressed while WTap taps forward/back/sneak; both writing input state in one tick can fight the restore or produce duplicate sprint actions. | **WTap owns the sprint transition during its reset window:** `g_wTapInReset` / `g_wTapInReset121`. WTap waits for the local game-thread attack signal (modern attack ticker reset / 1.8.9 click/swing signal, no server-synced target hurtTime dependency), then releases forward (W-Tap/S-Tap) or presses sneak (Sneak Tap) through the game key bindings and lets vanilla emit the normal sprint stop/start; it never calls `setSprinting` directly. Sprint releases its synthetic key press while WTap owns the window and does not re-press until WTap restores; WTap runs before Sprint in both dispatch loops so a reset end is visible in the same pass when both are due. WTap only starts on a sprinting player already holding forward so the restore re-presses a key the player was holding rather than forcing movement. Decision logic lives in `sprint_wtap_core.h`. |
| **SpeedBridge** | **WTap (Sneak Tap)** | Both write the sneak key binding; one toggling/restoring sneak while the other holds it produces duplicate sneak actions or a stuck sneak state. | Sneak Tap acquires `Resource::Sneak` with `Owner::WTap`; SpeedBridge's `acquire(Resource::Sneak, Owner::SpeedBridge)` fails while WTap owns it and resumes after WTap restores and releases the lease. Sneak Tap skips the write when the binding is already pressed (for example Toggle Crouch on) and restores only when the live state still matches the value it wrote. |

---

## 3. Shared State Synchronization Rules

1. **Active item / hotbar lock**
   - At most one exclusive transaction (`AutoRodLegacyTransaction` phases:
     Selected → Used → Restoring → Idle).
   - Other modules read that flag every tick. “Correcting” a slot that looks
     wrong during the wait window is how AutoTool caused rod BadPackets.
   - Prefer a selected-slot field write (`view.selectSlotField`) and let vanilla's
     client tick emit `C09` only when the slot actually differs; do not invalidate
     `currentPlayerItem = -1` and never call `syncCurrentPlayItem` off-thread.

2. **Use-item lock**
   - Do not emit use/place while another module owns the hand (AutoRod cast,
     AutoBlock, or player eating).
   - AutoRod must not call `sendUseItem` from the JNI worker; the synthetic
     right-click is handled by Minecraft’s normal input loop.

3. **Window / container lock**
   - Combat, AutoRod, and AutoTool suspend when a GUI is open.

4. **Rotation lockout**
   - `s_silentEngaged` / `s_combatYaw` / `s_combatPitch` only during movement
     packet serialization. Restore local camera before the swap-buffer/present.

5. **Sprint state lock**
   - Sprint (key binding) and WTap (forward/back/sneak key bindings) both influence the
     same sprint transition through different input keys. WTap owns the transition during
     `g_wTapInReset`; Sprint releases its synthetic key press for that window and resumes after
     the restore. Sneak Tap also owns `Resource::Sneak`, so SpeedBridge yields for that window.
   - WTap must trigger only on an attack edge and only while `isSprinting` and physical forward
     are already true; it must not call `setSprinting` directly or fire repeatedly while LMB is
     held. It waits for the local game-thread attack signal before tapping, restores only keys whose live
     state still matches what it wrote, and bounds both restore retries and the hold/sprint-stop
     window. Vanilla emits the stop/start actions from the tapped key binding in normal tick order.
