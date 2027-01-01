---
title: AutoCrystal
description: Selects end-crystal placement and break actions using damage and safety limits.
---

> **Beta (Developer mode).** This module lives in the Beta tab of the external GUI. Enable **Developer mode** in Settings to show it.

AutoCrystal places end crystals on obsidian or bedrock — placing an obsidian support block first when the chosen cell has none — and breaks nearby crystals when the estimated damage meets its limits. It uses crystals and obsidian from the hotbar, waits after changing slots before placing, and aims at the crystal or placement point before acting.

- A bright outline marks the point AutoCrystal will click next. A translucent cube with a hollow crystal above it means obsidian comes first. Once the support is ready, the cube disappears and the crystal lights up. The preview shows the planned placement and can change before the server confirms it.

## Version support

26.1 · 26.2 · 26.3. Not available on 1.8.9.

26.x uses the Yarn-first, Mojmap-fallback path; end-to-end placement/break conformance on 26.3 remains untested here.

## Settings

| Setting | Description | Range / Default |
| ------- | ----------- | --------------- |
| Minimum damage | Minimum estimated damage to the target; a lethal hit can pass this threshold. | 0–36 / 6 HP |
| Maximum self damage | Maximum estimated damage to yourself. | 0–36 / 6 HP |
| Place range | Maximum distance from your eyes to the block face. | 0–6 / 4.5 blocks |
| Break range | Maximum distance from your eyes to the crystal. | 0–6 / 4.5 blocks |
| Delay | Minimum delay between actions. Changing slots counts as an action, and placement waits at least two ticks after a slot change. | 0–20 / 2 ticks |
| Require replacement before breaking | Only break when an eligible placement and a hotbar crystal are available. | Off |
| Face place | When the target has at most 8 health including absorption, lower the minimum damage threshold to 1.5 HP. | Off |
| Anti-suicide | Refuse an action when estimated self damage reaches your health plus absorption. | On |
| Players only | Target players rather than other living entities. Spectators are always skipped. | On |
| Rotate | Aim at the crystal or placement point before acting. | On |
| Rotation mode | Silent keeps your camera still. Visible turns your view, then restores it after acting; moving the mouse off target cancels and keeps your new aim. | Silent / Visible, default Silent |
| Max rotation | Degrees of yaw and of pitch the look may move per tick. | 1–180 / 180 |
| Obsidian base | Place an obsidian support block when the chosen cell has none, then the crystal one step later. | On |

The range sliders mirror Meteor and allow up to 6.0 blocks. A vanilla server only accepts block
interaction within roughly 4.5 blocks, and entity interaction within about 3.0 blocks plus the
target's hitbox, so values above those limits schedule interactions the server may reject. The
defaults stay at 4.5; raising them is your call.

## How damage is estimated

The exposure fraction comes from the game: the module calls the same helper vanilla uses
(`ExplosionImpl.calculateReceivedDamage`, `class_9892` / `method_61731`, `ServerExplosion.getSeenPercent`
in 26.x). It steps the entity's box with spacing `1/(2·size+1)` per axis — 3×5×3 = 45 samples for a
player box — raycasts each sample and returns hits ÷ samples, a number in 0..1. It is not damage,
and the module treats it as such. Both calls are made for a player-shaped entity here: self, and
the target when Players Only is on. Larger boxes cost proportionally more samples.

The impact formula is vanilla's `ExplosionBehavior.calculateDamage` for a crystal: `f = power * 2 = 12`,
`impact = (1 - distance / f) * exposure`, `damage = ((impact² + impact) / 2) * 7 * f + 1`. Vanilla
returns that as a float without truncating, and so does this module. Meteor casts to an integer;
the difference is under one hit point and this module prefers vanilla's value.

Mitigation is vanilla's too: `DamageUtil.getDamageLeft` with no weapon stack (`kept = clamp(armor -
damage / (2 + toughness/4), armor * 0.2, 20)`, `damage *= 1 - kept/25`), then
`LivingEntity.modifyAppliedDamage`'s Resistance branch (`amount * (25 - (amp+1)*5) / 25`), and then
armour-enchantment protection (`amount *= 1 - clamp(epf, 0, 20) / 25`, where Protection adds `1` per
level and Blast Protection adds `2` per level across the four armour slots).

Not modelled: the difficulty scaling vanilla applies to damage from a player attacker. That only
removes further damage, so estimates remain an upper bound — with one practical exception: the
exposure fraction itself comes from the client's view of the world, so a stale or partial world read
can move it either way.

Damage uses distances from the explosion to each entity's feet; reach uses your eye position.
Occupied crystal spaces are rejected, exactly as `EndCrystalItem` rejects them.

## Rotation

With Rotate on, AutoCrystal aims at the crystal’s centre for a break and the clicked block face for
a placement. Max rotation limits yaw and pitch separately each tick.

**Silent** waits for the movement hook to apply the final angle before each action. Each delivery
allows one action, and a delivered angle still authorizes the action while it hits the live block
face or crystal box as you move. If the hook is unavailable, AutoCrystal skips the action.

**Visible** turns your camera and checks the angle on the next player tick (tolerating tiny
sub-degree camera jitter). Moving the mouse off target cancels the attempt and keeps your new
camera angle. AutoCrystal restores your view after acting.

AutoCrystal and Anchor Aura use the same rotation rules and never aim at the same time. Only one
can aim at a time. If a turn takes more than 40 passes (including a continuously drifting target),
the module releases its look claim and pauses briefly before retrying. Raise Max rotation if large
turns keep timing out.

## Obsidian bases

When the best cell has no obsidian or bedrock under it and `Obsidian base` is on, the module places an
obsidian into that cell first and returns to the same cell one step later for the crystal. The two
steps never share a tick, and the spacing between them is the `Delay` setting with a floor of two
ticks. A cell that already has a support block is always preferred, so no obsidian is spent when a
ready cell exists — Meteor's `support` mode does the same (`CrystalAura.java:238-244, 1056-1062`).

Before the obsidian is spent, the future crystal's damage gate has already passed and the future
crystal's placement box is already free of entities: a spot vanilla would refuse costs no block. The
support cell itself must be air, and the block underneath it must be clickable and not replaceable — a
grass block or a snow layer would be replaced by the click instead of supporting the obsidian, so such
a cell is never used. Skip conditions, all graceful: no obsidian in the hotbar, no valid support cell,
the gates reject the future crystal.

If the server refuses the support block, the cell is retried once and then refused for about five
seconds, so a rejected cell cannot become a retry loop that starves the break scan. A missing obsidian
mapping in the bridge turns the support step off for the session and says so in the log instead of
looking like an empty hotbar.

Meteor ships its `support` setting as `Disabled`, because its users build on obsidian they placed
themselves. This module defaults it on; what makes that default safe is the gating above — the future
crystal's damage verdict, its free placement box, a real surface below and an obsidian actually in the
hotbar - so the most a wrong guess can cost is one block for a cell that already passed every check.

## Behaviour

The module pauses while a screen is open, the game is unfocused, or you are using an item.
AutoCrystal waits while Auto Rod, Throwpot, AutoHeal, AutoTool, or an AutoTotem slot transaction
owns a conflicting action. AutoTool pauses while a crystal placement is pending. After the
action delay, when idle, on disable and on cache reset, it restores the hotbar slot it left —
but only if the player has not changed away from the slot AutoCrystal selected; a manual slot
change gives up the restore instead of overwriting your choice.

You can leave Kill Aura and Triggerbot enabled. AutoCrystal waits for an attack or block use
to finish, then takes priority for its rotation, hotbar change and action. Kill Aura picks
a fresh target afterward. Check `bridge_261_debug.log` for the current pause reason.

A break rotates, attacks, and swings, matching `MinecraftClient.doAttack` with the look written
first. A placement rotates, uses the item, and swings, matching `doItemUse` and Meteor
(`CrystalAura.java:1031`); a rejected placement does not swing. One action per tick:
a slot change, an obsidian placement, a crystal placement and a break each take their own tick.

Face place uses the low-health portion of Meteor's rule (`CrystalAura.java:256-294, 803-804`,
`1104-1113`): below 8 health the target minimum drops to 1.5 HP. It does not check armour
durability or offer a force key. Meteor defaults face place on; this module defaults it off. It is
a damage threshold, not a placement permission: a cell the target occupies is still refused,
because vanilla refuses to spawn a crystal whose box contains any entity.

## Cost bound

One exposure query costs one raycast per sample, and the sample count depends on the entity's box:
`floor(2·size+1)+1` per axis, so a player box is 3×5×3 = 45 samples and a pair (self plus target) is
90. Each scan checks up to 16 break crystals, up to 96 non-dropped placement support checks, and up
to 48 visibility/exposure placement candidates per pass, sharing a soft 8 ms wall-clock budget.
Placement checks multi-face/inset-point visibility and self-damage exposure before spending a target
exposure query, and checks the elapsed time between candidates and aim-point rays. When both scans
can run, the break scan aims to leave half the 8 ms budget for placement. Each scan gets at least
one candidate when available. An unfinished scan resumes on a later pass until the target cell shifts
by more than one block, a placement passes, or a plan is latched.

With Players Only on, which is the default, exposure pairs cap at `64 × 2 × 45 = 5760` samples
before the soft 8 ms deadline (typically far fewer because occluded and self-unsafe cells skip the
target query; visibility raycasts and support reads run separately under the same soft deadline).
With Players Only off the target can be any living entity, and the per-pair cost scales with its
box. A single large-box exposure query can overshoot 8 ms on its own.

The break scan checks reach and self damage. For placement, AutoCrystal checks the support,
space, face visibility across multiple face points, and damage limits. An obstructed face allows
another candidate to win even if it would deal less damage.

AutoCrystal keeps the chosen cell while switching slots and turning, re-aiming across visible face
points from your live eyes each pass (reusing the scan's aim point on the latch tick). Client-thread
revalidation accepts the delivered ray as long as it still hits the planned block face (or crystal
box) within reach, and only confirmed target, charge, or interaction-result refusals blacklist
obsidian cells; transient aim/occlusion misses do not. If a latched cell fails damage or safety
gates, the module re-targets without dropping a settled crystal slot transaction (switching to a
break clears any kept placement transaction). After a crystal use, the module waits for a crystal in
that exact cell. If none appears within ten ticks, it searches other cells and allows the original
cell again after four more ticks. The configured action delay still applies.

## Known limitations

AutoCrystal restores the hotbar slot only when idle (no pending transaction, active look claim, or
placement reservation for at least `max(4, delay + 2)` ticks), on disable, or on cache reset, and
only when the selected slot still belongs to the action it started. Occluded or out-of-reach
support faces are skipped before switching slots, and plausible placement cells are sorted toward
the target before spending the 16-pair exposure budget. While a silent or visible rotation is
settling, the transaction holds the selected slot rather than restoring and re-selecting it.
Spectator players are skipped in the target scan even with Players Only off.

Silent rotation requires the walking hook or packet rewrite. Visible rotation requires access to
the player’s look and body angles. The rotation is stepped from the client's own
world read, so on a lagging connection the look the server has may trail the one the client thinks it
sent. Recovery items, blocking and eating are not modelled: a face-place target that eats or blocks is
still treated by its health alone.

Before this module is used on a live server, run a conformance pass on:

* **NoSwingBreak** — Grim's check is breaking-only, so the placement swing above is about packet
  order, not about satisfying that check. Confirm breaks are accepted, not just placements.
* **Rotation checks** — Silent mode rotates by stamping the walking frame (or
  rewriting the movement packet), but the implied rotation-to-interaction angle, the per-tick speed
  and the one-degree tolerance are only unit-tested here. Confirm your server accepts the turn speed
  you configure.
* **BadPackets** — slot change, block placement, crystal placement and break each land on their own
  tick; confirm the server does not see two interactions in one tick.
* **MultiActions** — slot change and use land on separate ticks by design; confirm nothing
  interleaves.
* **Packet order** — rotation before action, attack then swing, use then swing.
* **Reach** — the sliders reach 6.0 blocks; confirm what the target server accepts.
* **Break, place and obsidian separately** — they are independent passes with independent failure
  modes; a green break run does not vouch for placement, and a supported placement does not vouch for
  the two-step obsidian sequence.

No live Grim, anti-cheat or server run has been performed for this module, and none is claimed.
