# Minecraft Packet Sequences Reference

Class names, constructors, and the select-then-use flow used by AutoRod / AutoTool.
Conflict rules live in `conflict_matrix.md`.

---

## 1. Held-item change (`C09`)

Any hotbar module (AutoRod, AutoTool, AutoTotem, KillAura weapons-only) eventually
produces a carried-item packet. Prefer letting the **client tick** send it.

### Minecraft 1.8.9

* Class: `net.minecraft.network.play.client.C09PacketHeldItemChange`
* Vanilla path: set `InventoryPlayer.currentItem`, then
  `PlayerControllerMP.syncCurrentPlayItem()` on the client tick.
* Bridge pattern for AutoTool: write `currentItem`, set the controller’s cached
  slot field to `-1`, **do not** call `syncCurrentPlayItem` from the JNI worker.

### Minecraft 1.21 / 26.1

* Yarn: `net.minecraft.class_2863` (`UpdateSelectedSlotC2SPacket` /
  `ServerboundSetCarriedItemPacket`)
* Mojmap: `net.minecraft.network.protocol.game.ServerboundSetCarriedItemPacket`

---

## 2. Combat & interaction

### Minecraft 1.8.9

#### `C02PacketUseEntity` (`net.minecraft.network.play.client.C02PacketUseEntity`)
* **Constructor:** `(Lnet/minecraft/entity/Entity;Lnet/minecraft/network/play/client/C02PacketUseEntity$Action;)V`
* **Action Enum:** `INTERACT` (0), `ATTACK` (1), `INTERACT_AT` (2)
* **Fields:** `entityId`, `action`, `hitVec`

#### `C0APacketAnimation`
* **Constructor:** `()V`
* Dispatch **before** `C02 ATTACK`.

KillAura 1.8.9 order (pre-`C03` premotion): swing → `syncCurrentPlayItem` → `C02`
ATTACK → `attackTargetEntityWithCurrentItem`.
KillAura 1.21+/26.x order: held-item sync → `MultiPlayerGameMode.attack` →
swing after attack, not before. 1.21–26.2 `LocalPlayer.swing(hand)` sends
`ServerboundSwingPacket`; 26.3+ has no client swing packet there (`Minecraft.startAttack`
sends `ServerboundPunchPacket` explicitly after the local animation), so the bridge must
send that packet itself. A queued KillAura attack waits one movement packet after target
acquisition/switch so the rotation packet is on the wire before the hit.

### Minecraft 1.21.x (Yarn) & 26.1+ (Mojmap)

#### Attack / interact
* Yarn: `net.minecraft.class_2824` — `method_34206(Entity, sneaking)`
* Mojmap: `net.minecraft.network.protocol.game.ServerboundInteractPacket.attack(Entity, sneaking)`

#### Hand swing
* Yarn: `net.minecraft.class_2879` (`HandSwingC2SPacket`)
* Mojmap: `net.minecraft.network.protocol.game.ServerboundSwingPacket`

---

## 3. Use item / place (AutoRod, AutoBlock, FastPlace)

### AutoRod (both versions) — do not packet-spam this

```
write rod slot ──> wait kSelectToUseTicks (2) ──> SendInput right-click
        ──> wait extension ticks ──> restore original slot ──> settle 1 tick
```

### Modern place / use transaction (AutoCrystal, Anchor Aura)

```
select slot (C09, own tick) ──> wait max(2, delay) ticks
        ──> deliver rotation (silent stamp or visible camera check)
        ──> useItemOn with the live block face / hit point
        ──> swing on accepted use; rejected use sends nothing more
```

Block In follows the same tick discipline with visible rotation only:

```
hotbar select (if needed) ──> wait 2 ticks
        ──> plan an exposed support face and interior face point (voxel ray check)
        ──> smooth visible look (<=45 deg/tick) ──> hold look 2 ticks
        ──> crosshair block+face match ──> vanilla right-click (SendInput)
        ──> confirm target cell becomes solid within 6 ticks; if still air, stop and restore
        ──> aim the next target during the >=4-tick vanilla use cooldown
```

The next use never overlaps an unconfirmed previous placement. Above-head ring cells can use
the jump key when standing eye height cannot see the wall top face; the jump key is released
as soon as the player leaves the ground and on every abort path. The centre roof cell is placed
from the ground against the inner side face of a ring block once the ring exists.

### Jump Reset (both versions)

```
hurtTime rises while onGround + eligible filters + Jump key up
        ──> optional 0–10 tick reaction delay (+0–2 ticks when randomized)
        ──> write Jump key binding true (owns Resource::Jump)
        ──> hold 20–500 ms (jittered when randomized) and at least one observed client tick (bounded stall release)
        ──> restore Jump to physical state unless user changed it
```

Jump Reset must never emit packets or force a jump through movement/JNI calls; vanilla reads the
key binding on its own tick. Restore is retried and bounded, manual input wins, and pending/hold
cancels on disable, GUI, focus loss, world transition, death, or unsafe movement. Pending waits
briefly for upward knockback and does not cancel merely because knockback lifted the player.
No Hurt Cam clears hurtTime only after Jump Reset has sampled the same hit on both bridges.

### WTap sprint reset (both versions)

```
rising LMB attack edge + physical forward held + living entity crosshair + isSprinting
        ──> arm pending tap; do not write keys before the attack tick
        ──> local game-thread attack signal confirms vanilla processed the attack
            (modern attack ticker reset / 1.8.9 click/swing signal)
        ──> optional 0–10 tick reaction delay
        ──> mode W-Tap/S-Tap: write forward key binding false
            mode S-Tap: also write back key binding true
            mode Sneak Tap: write sneak key binding true
        ──> vanilla tick reads the key bindings, stops sprint, emits STOP_SPRINTING + movement
        ──> wait 1–10 tick hold length and observed isSprinting=false (bounded restore)
        ──> restore each written key to its physical state unless the user changed it
        ──> vanilla tick emits START_SPRINTING on its normal schedule
```

WTap must never call `setSprinting` off-thread or emit raw sprint-action packets, and it does not
depend on server-synced target hurtTime for its trigger. Restore written keys to their physical
state on disable, GUI open, world change/transition, focus loss, death, flight/climb/ride/fluid,
or forward release. Sprint yields its synthetic sprint-key press for the same window
(`sprint_wtap_core.h`).

The worker must not emit interaction or held-item packets. Minecraft’s input loop
sends the use after `C09` has had time to land. Constants: `auto_rod_core.h`.
The 2-tick wait is measured in the player tick (`field_6012` / `tickCount` on modern, `ticksExisted` on 1.8.9); an ineligible
request is dropped, never drained into an already-open screen or after focus returns.

### Minecraft 1.8.9 AutoBlock / place

#### `C07PacketPlayerDigging` (release use)
* Action: `RELEASE_USE_ITEM` (ordinal 5)
* `BlockPos.ORIGIN`, `EnumFacing.DOWN`

#### `C08PacketPlayerBlockPlacement` (reblock / place)
* Sword block: `BlockPos(-1, -1, -1)`, facing `255`, held `ItemSword`

### Modern use / release
* Yarn use: player `interactItem` / `interactBlock` equivalents (`class_1713` click
  types for inventories; item use goes through client interaction manager).
* Mojmap: `ServerboundUseItemPacket` / `ServerboundUseItemOnPacket` /
  `ServerboundPlayerActionPacket` release.

Prefer vanilla `SendInput` or the client interaction manager on the game thread
over constructing these packets from a worker.

---

## 4. Movement & rotation (`C03`)

### Minecraft 1.8.9 subclasses
* `C03PacketPlayer` (onGround)
* `C04PacketPlayerPosition` (`x, y, z, onGround`)
* `C05PacketPlayerLook` (`yaw, pitch, onGround`)
* `C06PacketPlayerPosLook` (`x, y, z, yaw, pitch, onGround`)

Silent rotation fields: `yaw` (`field_149476_e`), `pitch` (`field_149473_f`),
`rotating` (`field_149481_i`).

On the packet-retransformation fallback (no breakpoint capability), the broker injects an entry
callback into `EntityPlayerSP.onUpdateWalkingPlayer()` / modern `sendMovementPackets`/`sendPosition`
that stamps the combat look on the player for the walking method. Outbound silent yaw is kept
continuous relative to the last sent yaw (`UnwrapYawNear`) so crossing ±180 does not emit a
wrap jump (`AimModulo360`), and duplicate stamps carrying the exact same `(yaw, pitch)` or an
already-completed auxiliary command ID are suppressed (`AimDuplicateLook`). Vanilla then builds a
look-carrying `C05`/`C06` or `Rot`/`PosRot` packet even while standing still; the send hook
patches it and restores the camera before the method's tail records the real look as last-reported.
The injected call is a plain `invokestatic` at method entry; no breakpoints are required.

### Modern
* Yarn: `net.minecraft.class_2828` (`PlayerMoveC2SPacket`)
* Mojmap: `net.minecraft.network.protocol.game.ServerboundMovePlayerPacket`
