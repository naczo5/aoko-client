#!/usr/bin/env python3
"""Print the check inventory of a Grim clone as markdown.

Reads `@CheckData(...)` annotations from the clone, the punishment groups from
`punishments/en.yml`, and the registration list in `CheckManager`, so the table
cannot drift from the tree it describes.

    python3 grim_check_inventory.py _refs/Grim > references/check_map.md

No third-party dependencies. Grim is GPLv3: names, stable keys, experimental
flags, punishment groups and registration are extracted mechanically, and the
"Trips on" column is the hand-written NOTES summary beside them. It never copies
check logic.
"""

from __future__ import annotations

import argparse
import pathlib
import re
import sys

CHECK_IMPL = "common/src/main/java/ac/grim/grimac/checks/impl"
CHECK_MANAGER = "common/src/main/java/ac/grim/grimac/manager/CheckManager.java"
PUNISHMENTS = "common/src/main/resources/punishments/en.yml"
JAVA_ROOT = "common/src/main/java"

# Grim's own wording, shortened where the original sentence is long. Keys are
# check names so a renamed check shows up as a missing entry instead of silently
# keeping a stale sentence.
NOTES = {
    "AimDuplicateLook": "rotation packet whose yaw and pitch both repeat the previous one",
    "AimModulo360": "yaw snap of more than 320 degrees after a still tick",
    "BadPacketsA": "two held-item changes to the same slot in a row",
    "BadPacketsB": "server rotation packet not acknowledged",
    "BadPacketsC": "wake-up packet while not in a bed",
    "BadPacketsD": "pitch outside -90..90",
    "BadPacketsE": "more than 20 movement packets with no position update",
    "BadPacketsF": "sprint state sent twice without a movement packet between",
    "BadPacketsG": "sneak state sent twice without a movement packet between",
    "BadPacketsH": "interaction sequence id the server did not hand out",
    "BadPacketsI": "flying flag while the server says flight is off",
    "BadPacketsJ": "use-item packet rotation differs from the tick rotation",
    "BadPacketsK": "spectate packet outside spectator mode",
    "BadPacketsL": "dig action that cannot happen on the target block",
    "BadPacketsM": "respawn packet while alive",
    "BadPacketsN": "server teleport never accepted",
    "BadPacketsO": "keepalive id the server never sent",
    "BadPacketsP": "window click with an impossible button or click type",
    "BadPacketsQ": "horse jump with a bad entity, action or boost",
    "BadPacketsR": "transactions answered while position packets stop",
    "BadPacketsS": "window confirmation marked not accepted",
    "BadPacketsT": "spectate-interact outside spectator mode",
    "BadPacketsU": "1.8 use-item packet with a malformed position or empty stack",
    "BadPacketsV": "position packet whose delta is below the movement threshold",
    "BadPacketsW": "invalid flag byte in the flying packet",
    "BadPacketsX": "duplicate sneak or sprint action before the next movement packet",
    "BadPacketsY": "held-item slot outside 0..8",
    "BadPacketsZ": "two player-input packets in one client tick",
    "Baritone": "rotation deltas consistent with a pathfinder",
    "AirLiquidBreak": "breaking air, liquid or a protected block",
    "FarBreak": "break outside the block interaction range",
    "FastBreak": "block damage faster than the tool and state allow",
    "InvalidBreak": "break with an impossible face id",
    "MultiBreak": "two different blocks broken in one movement tick",
    "NoSwingBreak": "break finished with no swing in that tick",
    "PositionBreakA": "break face unreachable from the eye position",
    "PositionBreakB": "break cancelled with an impossible face id",
    "RotationBreak": "break while not looking at the block",
    "WrongBreak": "progress for a different block than the one being mined",
    "ChatA": "tab complete with no input",
    "ChatB": "chat message rejected by the server's own rules",
    "ChatC": "chat sent while moving",
    "ChatD": "chat sent while the chat screen is hidden",
    "FastStab": "spear stab before the attack charge is full",
    "Hitboxes": "hit registered outside the entity's hitbox",
    "InvalidInteractCursor": "interaction vector outside the target's hitbox",
    "InvalidInteractTarget": "interaction with an entity that does not exist",
    "MultiInteractCursor": "two interaction vectors against one entity in a tick",
    "MultiInteractTarget": "two different entities interacted with in a tick",
    "Reach": "attack beyond the entity interaction range",
    "SelfInteract": "interaction with yourself",
    "CrashA": "position outside the world border",
    "CrashB": "creative-only click outside creative mode",
    "CrashC": "non-finite position or rotation",
    "CrashD": "slot click in a lectern window",
    "CrashE": "client view distance below the server minimum",
    "CrashF": "inventory click with an invalid button or slot",
    "CrashG": "negative sequence id",
    "CrashH": "tab complete with an oversized payload",
    "CrashI": "bundle selection with a negative slot index",
    "ElytraAlreadyGliding": "glide start while already gliding",
    "ElytraFrequency": "glide starts too close together",
    "ElytraInput": "glide start without a jump",
    "FlyingElytra": "glide start while flying",
    "GroundElytra": "glide start while on the ground",
    "LevitationElytra": "glide start under levitation",
    "MissingElytra": "glide start without an elytra equipped",
    "VehicleElytra": "glide start while riding",
    "WaterElytra": "glide start in water",
    "ExploitA": "anvil rename beyond the length limit",
    "ExploitB": "book edit outside the page limits",
    "NoFall": "on-ground packet while not touching ground",
    "Post": "action packets after the movement packet in the same tick",
    "TransactionOrder": "transaction or ping responses out of order",
    "NoSlow": "full speed while the server expects item-use slowdown",
    "MultiActionsA": "attack while using an item",
    "MultiActionsB": "break while using an item",
    "MultiActionsC": "window click while sprinting, sneaking or holding input",
    "MultiActionsD": "window close while sprinting, sneaking or holding input",
    "MultiActionsE": "swing while using an item",
    "MultiActionsF": "block and entity interaction in one tick",
    "MultiActionsG": "attack or use while rowing",
    "PacketOrderA": "pickup and quick-move clicks in an impossible order",
    "PacketOrderB": "attack with no swing on the correct side of it",
    "PacketOrderC": "INTERACT and INTERACT_AT in the wrong order",
    "PacketOrderD": "offhand interaction before the mainhand one",
    "PacketOrderE": "held-item change during attack, use, sneak, sprint or glide",
    "PacketOrderF": "action packets after sneak or sprint input",
    "PacketOrderG": "swap, drop or inventory open during another action",
    "PacketOrderH": "sprint and sneak state changes in the wrong order",
    "PacketOrderI": "combat, use, release or dig in an impossible tick order",
    "PacketOrderJ": "use item after an attack with no interaction packet",
    "PacketOrderK": "open, click or close inventory in the wrong order",
    "PacketOrderL": "drop, inventory open or offhand swap in the wrong order",
    "PacketOrderM": "use item and entity interaction in the wrong order",
    "PacketOrderN": "use item and block place in the wrong order",
    "PacketOrderO": "packet sent after movement but before the tick end",
    "PacketOrderP": "keepalive and transaction packets out of order",
    "GroundSpoof": "on-ground claim the prediction disagrees with",
    "Simulation": "movement that the prediction cannot reproduce",
    "Phase": "movement into a solid block",
    "AirLiquidPlace": "block placed against air or liquid",
    "DuplicateRotPlace": "identical rotation delta across placements",
    "FabricatedPlace": "cursor position outside the block",
    "FarPlace": "place outside the block interaction range",
    "InvalidPlaceCursor": "cursor outside 0..1",
    "InvalidPlaceFace": "place with an impossible face id",
    "MultiPlace": "two different placements in one tick",
    "PositionPlace": "place against a face the player cannot see",
    "RotationPlace": "place while not looking at the block",
    "BlindSprint": "sprint start under blindness",
    "GlidingSprint": "sprint while gliding",
    "HungerSprint": "sprint with too little hunger",
    "ItemUseSprint": "sprint while using an item",
    "SneakSprint": "sprint while sneaking or crawling",
    "WallSprint": "sprint while touching a wall",
    "WaterSprint": "sprint in water",
    "NegativeTimer": "movement packets slower than the client tick rate",
    "TickTimer": "missing client tick end packet",
    "Timer": "game running faster than real time",
    "TimerLimit": "too many packets after a latency spike",
    "VehicleTimer": "vehicle packets faster than the client tick rate",
    "VehicleA": "impossible vehicle input values",
    "VehicleB": "vehicle claim with no vehicle",
    "VehicleC": "vehicle movement the prediction cannot reproduce",
    "VehicleD": "jump in a vehicle that cannot jump",
    "VehicleE": "boat paddle state outside a boat",
    "VehicleF": "boat paddle state that does not match input",
    "AntiExplosion": "explosion knockback not taken",
    "AntiKB": "entity knockback not taken",
}

# Which Aoko surface can produce this check, and therefore which row of the
# module matrix owns a flag from it. `-` means no Aoko module should reach it; a
# flag there is a bridge or rig fault, not a module fault.
OWNERS = {
    "AimDuplicateLook": "KillAura",
    "AimModulo360": "KillAura, Pixel Party Assist",
    "BadPacketsA": "AutoRod, Throwpot, AutoHeal, AutoTool, AutoTotem",
    "BadPacketsB": "baseline",
    "BadPacketsD": "KillAura",
    "BadPacketsE": "baseline",
    "BadPacketsF": "Sprint, WTap",
    "BadPacketsG": "SpeedBridge",
    "BadPacketsH": "KillAura, Fast Place",
    "BadPacketsI": "baseline",
    "BadPacketsJ": "AutoRod, AutoHeal, Throwpot",
    "BadPacketsL": "AutoTool, Break Blocks",
    "BadPacketsN": "baseline, server join",
    "BadPacketsO": "baseline",
    "BadPacketsP": "Chest Stealer, Refill, AutoTotem",
    "BadPacketsR": "baseline",
    "BadPacketsU": "Fast Place, SpeedBridge",
    "BadPacketsV": "baseline",
    "BadPacketsW": "baseline",
    "BadPacketsX": "Sprint, SpeedBridge, WTap",
    "BadPacketsY": "AutoRod, Throwpot, AutoHeal, AutoTotem",
    "BadPacketsZ": "Sprint, SpeedBridge",
    "AirLiquidBreak": "Break Blocks",
    "FarBreak": "AutoTool, Break Blocks",
    "FastBreak": "AutoTool, Break Blocks",
    "InvalidBreak": "AutoTool, Break Blocks",
    "MultiBreak": "AutoTool, Break Blocks",
    "NoSwingBreak": "AutoTool, Break Blocks",
    "PositionBreakA": "AutoTool, Break Blocks",
    "PositionBreakB": "AutoTool, Break Blocks",
    "RotationBreak": "AutoTool, Break Blocks",
    "WrongBreak": "AutoTool",
    "FastStab": "-",
    "Hitboxes": "KillAura, Triggerbot, Reach",
    "InvalidInteractCursor": "KillAura, Reach",
    "InvalidInteractTarget": "KillAura",
    "MultiInteractCursor": "KillAura",
    "MultiInteractTarget": "KillAura",
    "Reach": "Reach, KillAura, Triggerbot",
    "SelfInteract": "KillAura",
    "CrashA": "baseline",
    "CrashB": "AutoTotem, Chest Stealer",
    "CrashC": "baseline",
    "CrashD": "Chest Stealer, Refill",
    "CrashE": "baseline",
    "CrashF": "Chest Stealer, Refill, AutoTotem",
    "CrashG": "baseline",
    "CrashI": "AutoTotem",
    "NoFall": "baseline",
    "Post": "baseline, every combat module",
    "TransactionOrder": "baseline",
    "NoSlow": "-",
    "MultiActionsA": "KillAura, AutoClicker, Triggerbot",
    "MultiActionsB": "AutoTool, Break Blocks",
    "MultiActionsC": "Chest Stealer, Refill, Click in Chests",
    "MultiActionsD": "Chest Stealer, Refill",
    "MultiActionsE": "KillAura",
    "MultiActionsF": "KillAura, AutoRod",
    "MultiActionsG": "KillAura",
    "PacketOrderA": "Chest Stealer, Refill",
    "PacketOrderB": "KillAura, Triggerbot, AutoClicker, Break Blocks",
    "PacketOrderC": "KillAura, AutoRod",
    "PacketOrderD": "KillAura",
    "PacketOrderE": "AutoRod, Throwpot, AutoHeal, AutoTool, AutoTotem, KillAura",
    "PacketOrderF": "Sprint, SpeedBridge",
    "PacketOrderG": "AutoRod, AutoTool, AutoTotem, Chest Stealer",
    "PacketOrderH": "Sprint, SpeedBridge, WTap",
    "PacketOrderI": "AutoRod, AutoHeal, Throwpot, KillAura, Fast Place",
    "PacketOrderJ": "KillAura, AutoRod",
    "PacketOrderK": "Chest Stealer, Refill, AutoTotem",
    "PacketOrderL": "Chest Stealer, AutoTotem",
    "PacketOrderM": "AutoRod, KillAura",
    "PacketOrderN": "Fast Place, SpeedBridge",
    "PacketOrderO": "baseline, every combat module",
    "PacketOrderP": "baseline",
    "GroundSpoof": "baseline",
    "Simulation": "baseline, SpeedBridge, Pixel Party Assist",
    "Phase": "baseline",
    "AirLiquidPlace": "Fast Place, SpeedBridge",
    "DuplicateRotPlace": "Fast Place",
    "FabricatedPlace": "Fast Place",
    "FarPlace": "Fast Place, SpeedBridge",
    "InvalidPlaceCursor": "Fast Place, SpeedBridge",
    "InvalidPlaceFace": "Fast Place",
    "MultiPlace": "Fast Place",
    "PositionPlace": "Fast Place",
    "RotationPlace": "Fast Place",
    "BlindSprint": "Sprint",
    "GlidingSprint": "Sprint",
    "HungerSprint": "Sprint",
    "ItemUseSprint": "Sprint, WTap",
    "SneakSprint": "Sprint, SpeedBridge",
    "WallSprint": "Sprint",
    "WaterSprint": "Sprint",
    "NegativeTimer": "baseline",
    "TickTimer": "baseline",
    "Timer": "baseline",
    "TimerLimit": "baseline",
    "VehicleTimer": "-",
    "VehicleA": "-",
    "VehicleB": "-",
    "VehicleC": "-",
    "VehicleD": "-",
    "VehicleE": "-",
    "VehicleF": "-",
    "AntiExplosion": "Velocity",
    "AntiKB": "Velocity",
}

CATEGORY_ORDER = [
    "aim", "badpackets", "baritone", "breaking", "chat", "combat", "crash",
    "elytra", "exploit", "groundspoof", "misc", "movement", "multiactions",
    "packetorder", "prediction", "scaffolding", "sprint", "timer", "vehicle",
    "velocity",
]

CATEGORY_TITLE = {
    "aim": "Aim",
    "badpackets": "BadPackets",
    "baritone": "Baritone",
    "breaking": "Breaking",
    "chat": "Chat",
    "combat": "Combat",
    "crash": "Crash",
    "elytra": "Elytra",
    "exploit": "Exploit",
    "groundspoof": "Ground spoof",
    "misc": "Misc / order",
    "movement": "Movement",
    "multiactions": "Multi-actions",
    "packetorder": "Packet order",
    "prediction": "Prediction",
    "scaffolding": "Scaffolding",
    "sprint": "Sprint",
    "timer": "Timer",
    "vehicle": "Vehicle",
    "velocity": "Velocity",
}


def parse_checks(root: pathlib.Path) -> list[dict]:
    impl = root / CHECK_IMPL
    if not impl.is_dir():
        sys.exit(f"not a Grim clone: {impl} is missing")

    rows = []
    for path in sorted(impl.rglob("*.java")):
        text = path.read_text(errors="ignore")
        start = text.find("@CheckData(")
        if start < 0:
            continue
        # The annotation is short and single-line in practice; take a bounded
        # slice so a long file cannot slow this down.
        head = text[start:start + 800]

        def field(name: str) -> str | None:
            match = re.search(name + r'\s*=\s*"([^"]+)"', head)
            return match.group(1) if match else None

        name = field("name")
        if not name:
            continue
        declaration = re.search(r"public class (\w+) extends (\w+)([^{]*)", text)
        rows.append(
            {
                "name": name,
                "class": path.stem,
                "key": field("stableKey") or "-",
                "experimental": "experimental = true" in head,
                "category": path.parent.name,
                "file": path.relative_to(impl).as_posix(),
                # A check with no listener interface never observes a packet
                # itself; it only fires when another class calls its flag().
                "passive": bool(declaration) and "implements" not in declaration.group(3),
            }
        )
    return rows


def parse_groups(root: pathlib.Path) -> dict[str, list[str]]:
    path = root / PUNISHMENTS
    groups: dict[str, list[str]] = {}
    current = None
    for line in path.read_text(errors="ignore").splitlines():
        if line.startswith("    ") or line.startswith("#") or not line.strip():
            if current and line.strip().startswith('- "'):
                groups[current].append(line.strip()[3:-1])
            continue
        if line.strip().endswith(":"):
            current = line.strip()[:-1]
            groups[current] = []
    return groups


def group_for(name: str, groups: dict[str, list[str]]) -> str:
    lowered = name.lower()
    for group, items in groups.items():
        names = [
            item
            for item in items
            if not item.startswith("!") and not re.match(r"^\d", item)
        ]
        excluded = [item[1:] for item in items if item.startswith("!")]
        if any(n.lower() in lowered for n in names) and not any(
            e.lower() in lowered for e in excluded
        ):
            return group
    return "-"


def registered_classes(root: pathlib.Path) -> set[str]:
    path = root / CHECK_MANAGER
    text = path.read_text(errors="ignore")
    return set(re.findall(r"\.put\((\w+)\.class", text))


def external_reference(root: pathlib.Path, cls: str, own_file: str) -> str | None:
    """First file outside the check's own source that names the class."""
    pattern = re.compile(rf"\b{cls}\.class\b")
    for path in sorted((root / JAVA_ROOT).rglob("*.java")):
        if path.name == own_file:
            continue
        if pattern.search(path.read_text(errors="ignore")):
            return path.relative_to(root / JAVA_ROOT).as_posix()
    return None


def main() -> None:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("clone", type=pathlib.Path, help="path to the Grim clone")
    parser.add_argument(
        "--only",
        help="restrict to one category directory name (for example: badpackets)",
    )
    args = parser.parse_args()

    root = args.clone
    checks = parse_checks(root)
    groups = parse_groups(root)
    wired = registered_classes(root)

    experimental = sum(1 for ch in checks if ch["experimental"])
    passive = [ch for ch in checks if ch["passive"]]

    print("<!-- Generated by scripts/grim_check_inventory.py. Do not edit by hand. -->")
    print()
    print(f"`{len(checks)}` `@CheckData`-annotated checks declared in `{CHECK_IMPL}`.")
    print(f"`{experimental}` are experimental, so they only run with `experimental-checks: true`.")
    print(f"`{len(passive)}` have no packet listener of their own and only fire when another")
    print("class calls their `flag()`: " + ", ".join(f"`{ch['name']}`" for ch in passive) + ".")
    print()
    print("`Owner` is the Aoko surface whose packets can reach the check. `-` means")
    print("nothing in this client should produce it; a flag there is a rig or bridge")
    print("fault before it is a module fault.")
    print()

    categories = [c for c in CATEGORY_ORDER if any(ch["category"] == c for ch in checks)]
    for category in categories:
        if args.only and category != args.only:
            continue
        rows = [ch for ch in checks if ch["category"] == category]
        print(f"### {CATEGORY_TITLE.get(category, category.title())}")
        print()
        print("| Check | stable key | Default | Trips on | Owner |")
        print("| :--- | :--- | :--- | :--- | :--- |")
        for ch in rows:
            note = NOTES.get(ch["name"], "")
            owner = OWNERS.get(ch["name"], "-")
            state = "experimental" if ch["experimental"] else "on"
            print(f"| `{ch['name']}` | `{ch['key']}` | {state} | {note} | {owner} |")
        print()

    # Checks that exist in the tree but never run. Two different reasons matter:
    # a stub another listener flags, and a class nobody references at all.
    unwired = [ch for ch in checks if ch["class"] not in wired]
    if unwired and not args.only:
        print("### Declared but not registered in `CheckManager`")
        print()
        print("| Check | Called from | Meaning |")
        print("| :--- | :--- | :--- |")
        for ch in unwired:
            source = external_reference(root, ch["class"], pathlib.Path(ch["file"]).name)
            if source:
                print(f"| `{ch['name']}` | `{source}` | stub, flagged by that code |")
            else:
                print(f"| `{ch['name']}` | nothing | cannot fire in this tree |")
        print()

    missing = sorted(set(NOTES) - {ch["name"] for ch in checks})
    if missing:
        print(f"<!-- notes without a check: {', '.join(missing)} -->")


if __name__ == "__main__":
    main()
