#!/usr/bin/env python3
"""Regenerate src/main/cpp/jni_core/calamus_189.h.

Calamus gen2 ("intermediary gen2") is Ornithe's obfuscation generation for
1.8.9: every game class, field and method keeps a stable hash name
(net/minecraft/unmapped/C_<hash>, f_<hash>, m_<hash>), so a client built from
it exposes neither the MCP names (net/minecraft/client/Minecraft#thePlayer) nor
the Notch names (ave#h) the 1.8.9 bridge looks up.

The header this script emits is a trimmed translation table for exactly the
classes and members bridge.cpp, class_hints.h and SessionSwitcher.java name, so
the lookup helpers can keep their MCP spellings and have them rewritten at the
JNI boundary when a Calamus gen2 client is detected.

Sources (three files, all pinned to 1.8.9):

  mappings.tiny   net.ornithemc:calamus-intermediary-gen2:1.8.9
                  official (Notch) -> intermediary (Calamus gen2)
                  https://maven.ornithemc.net/releases/net/ornithemc/
                    calamus-intermediary-gen2/1.8.9/
                    calamus-intermediary-gen2-1.8.9-v2.jar

  joined.srg      de.oceanlabs.mcp:mcp:1.8.9:srg
                  Notch -> SRG (field_/func_ ids)
                  https://maven.minecraftforge.net/de/oceanlabs/mcp/mcp/1.8.9/
                    mcp-1.8.9-srg.zip

  fields.csv      de.oceanlabs.mcp:mcp_stable:22-1.8.9
  methods.csv       SRG -> MCP human names (thePlayer, getHealth, ...)
                  https://maven.minecraftforge.net/de/oceanlabs/mcp/mcp_stable/
                    22-1.8.9/mcp_stable-22-1.8.9.zip

The chain is MCP human name -> SRG id -> Notch name -> Calamus hash. Both the
MCP human name and the SRG id are emitted as keys because the bridge's candidate
lists use both spellings.

Usage:
  ./gen_calamus_189.py --gen2 DIR --srg FILE --csv DIR
  ./gen_calamus_189.py --check [...]   # exit 1 when the committed header is stale
"""

import argparse
import re
import sys

# ---------------------------------------------------------------------------
# mapping parsers
# ---------------------------------------------------------------------------


def parse_gen2(path):
    """tiny v2: `c <notch> <calamus>`, then `\tf\t<notchDesc> <notch> <cal>` rows."""
    classes, fields, methods, cur = {}, {}, {}, None
    with open(path, encoding="utf-8", errors="replace") as handle:
        for line in handle:
            if not line.strip():
                continue
            parts = line.rstrip("\n").split("\t")
            if parts and parts[0] == "":
                parts = parts[1:]
            if not parts or parts[0] == "tiny":
                continue
            if parts[0] == "c":
                cur = parts[1]
                classes[cur] = parts[2]
                fields[cur] = []
                methods[cur] = []
            elif parts[0] == "f":
                fields[cur].append((parts[1], parts[2], parts[3]))
            elif parts[0] == "m":
                methods[cur].append((parts[1], parts[2], parts[3]))
    return classes, fields, methods


def parse_srg(path):
    """joined.srg: CL (notch class -> mcp class), FD, MD (notch member -> mcp)."""
    classes, fields, methods = {}, {}, {}
    with open(path, encoding="utf-8", errors="replace") as handle:
        for line in handle:
            parts = line.split()
            if not parts:
                continue
            if parts[0] == "CL:":
                classes[parts[1]] = parts[2]
            elif parts[0] == "FD:":
                owner, name = parts[1].rsplit("/", 1)
                target = parts[2].rsplit("/", 1)
                fields[(owner, name)] = (target[0], target[1])
            elif parts[0] == "MD:":
                owner, name = parts[1].rsplit("/", 1)
                target = parts[3].rsplit("/", 1)
                methods[(owner, name, parts[2])] = (target[0], target[1], parts[4])
    return classes, fields, methods


def load_csv(path):
    """SRG id -> human MCP name (first two columns of fields.csv / methods.csv)."""
    out = {}
    with open(path, encoding="utf-8", errors="replace") as handle:
        next(handle, None)
        for line in handle:
            parts = line.rstrip("\n").split(",")
            if len(parts) >= 2 and parts[0] and parts[1]:
                out[parts[0]] = parts[1]
    return out


# ---------------------------------------------------------------------------
# mapping database
# ---------------------------------------------------------------------------

CLASS_IN_DESC = re.compile(r"L([A-Za-z0-9_/$]+);")

# Classes the 1.8.9 code names without ever spelling them in a signature: the
# hint scan matches them by simple name, the session helper loads them by name,
# and SessionSwitcher reaches them through Minecraft's screen field. They are
# part of the documented translation surface even when no literal mentions them.
EXTRA_CLASSES = (
    "net/minecraft/client/Minecraft",
    "net/minecraft/client/entity/EntityPlayerSP",
    "net/minecraft/client/multiplayer/WorldClient",
    "net/minecraft/client/multiplayer/GuiConnecting",
    "net/minecraft/client/multiplayer/ServerData",
    "net/minecraft/client/multiplayer/ServerAddress",
    "net/minecraft/client/multiplayer/PlayerControllerMP",
    "net/minecraft/client/gui/GuiScreen",
    "net/minecraft/client/gui/GuiMainMenu",
    "net/minecraft/client/gui/GuiMultiplayer",
    "net/minecraft/client/gui/GuiChat",
    "net/minecraft/client/gui/GuiIngame",
    "net/minecraft/client/gui/GuiTextField",
    "net/minecraft/client/gui/GuiContainer",
    "net/minecraft/client/gui/inventory/GuiContainer",
    "net/minecraft/client/gui/FontRenderer",
    "net/minecraft/client/renderer/ActiveRenderInfo",
    "net/minecraft/client/renderer/GlStateManager",
    "net/minecraft/client/renderer/entity/RenderManager",
    "net/minecraft/util/Session",
    "net/minecraft/util/Timer",
    "net/minecraft/util/MovingObjectPosition",
    "net/minecraft/inventory/Slot",
    "net/minecraft/inventory/Container",
    "net/minecraft/entity/player/InventoryPlayer",
    "net/minecraft/client/settings/KeyBinding",
    "net/minecraft/client/settings/GameSettings",
    "net/minecraft/item/Item",
    "net/minecraft/item/ItemBlock",
    "net/minecraft/item/ItemStack",
)

# Members the session helper and the join path name in Java or through a name
# variable, so no literal in bridge.cpp reaches them.
#
# The last three are the members whose gen2 hash a source spells directly instead
# of through a mapping name: bridge.cpp's gen2 probe (f_33079084) and the session
# helper's candidate lists (f_69329575, m_27174212). Emitting their rows is what
# puts the hashes in the table, and check_hash_literals() below fails the run when
# such a literal stops being a Calamus member.
EXTRA_MEMBERS = (
    ("getMinecraft", "()Lnet/minecraft/client/Minecraft;", True),
    ("getSession", "()Lnet/minecraft/util/Session;", True),
    ("displayGuiScreen", "(Lnet/minecraft/client/gui/GuiScreen;)V", True),
    ("setServerData", "(Lnet/minecraft/client/multiplayer/ServerData;)V", True),
    ("getCurrentServerData", "()Lnet/minecraft/client/multiplayer/ServerData;", True),
    ("sendChatMessage", "(Ljava/lang/String;)V", True),
    ("connect", "(Ljava/lang/String;I)V", True),
    ("getUsername", "()Ljava/lang/String;", True),
    ("getToken", "()Ljava/lang/String;", True),
    ("getName", "()Ljava/lang/String;", True),
    ("drawScreen", "(IIF)V", True),
    ("drawDefaultBackground", "()V", True),
    ("thePlayer", "Lnet/minecraft/client/entity/EntityPlayerSP;", False),
    ("theWorld", "Lnet/minecraft/client/multiplayer/WorldClient;", False),
    ("currentScreen", "Lnet/minecraft/client/gui/GuiScreen;", False),
    ("markBlockRangeForRenderUpdate", "(IIIIII)V", True),
    ("moveForward", "F", False),
    ("setInvisible", "(Z)V", True),
    ("mainInventory", "[Lnet/minecraft/item/ItemStack;", False),
    ("stackSize", "I", False),
    ("inputField", "Lnet/minecraft/client/gui/GuiTextField;", False),
    ("fontRendererObj", "Lnet/minecraft/client/gui/FontRenderer;", False),
    ("playerEntities", "Ljava/util/List;", False),
    ("loadedTileEntityList", "Ljava/util/List;", False),
    ("theMinecraft", "Lnet/minecraft/client/Minecraft;", False),
    ("session", "Lnet/minecraft/util/Session;", False),
    ("getPlayerID", "()Ljava/lang/String;", True),
    ("setupCameraTransform", "(FI)V", True),
    ("func_78479_a", "(FI)V", True),
    ("getFloat", "(ILjava/nio/FloatBuffer;)V", True),
    ("func_179111_a", "(ILjava/nio/FloatBuffer;)V", True),
)

# A Calamus gen2 field/method hash. Sources that spell one of these instead of a
# mapping name are checked against the gen2 mappings, because nothing else can
# catch a hash that a mappings refresh moved: the literal still compiles.
GEN2_HASH = re.compile(r'^[fm]_[0-9]{8}$')

# The widest key in the emitted tables is the array MemberCandidates() fills. The
# generator emits that width as kMaxMemberCandidates and refuses to exceed this
# ceiling, so a mapping refresh that makes one key explode fails here instead of
# growing every lookup's stack frame.
CANDIDATE_HARD_CAP = 64

# The fixed buffer this constant replaced. Only its width is interesting today:
# it is what the generated comment counts the truncated keys against.
LEGACY_CANDIDATE_CAP = 4


class Database:
    def __init__(self, gen2_dir, srg_file, csv_dir):
        g2c, g2f, g2m = parse_gen2(gen2_dir + "/mappings/mappings.tiny")
        srgc, srgf, srgm = parse_srg(srg_file)
        self.fields_human = load_csv(csv_dir + "/fields.csv")
        self.methods_human = load_csv(csv_dir + "/methods.csv")

        # calamus class name by MCP name and by Notch name
        self.cal_by_mcp = {srgc[n]: c for n, c in g2c.items() if n in srgc}
        self.cal_by_notch = dict(g2c)
        self.notch_by_mcp = {v: k for k, v in srgc.items()}

        # Every hash the gen2 mappings define, so a hash a source spells directly
        # can be checked against them without going through a mapping name.
        self.field_hashes = {cal for rows in g2f.values() for (_d, _n, cal) in rows}
        self.method_hashes = {cal for rows in g2m.values() for (_d, _n, cal) in rows}

        # (ownerCal, memberCal, calDesc) indexed by member name (SRG id and human)
        self.field_index = {}
        self.method_index = {}
        for (n_owner, n_name), (m_owner, m_name) in srgf.items():
            for desc, name, cal in g2f.get(n_owner, ()):
                if name != n_name:
                    continue
                row = (self.cal_by_mcp.get(m_owner, m_owner), cal, self.notch_to_cal_desc(desc))
                for key in {m_name, self.fields_human.get(m_name, m_name)}:
                    self.field_index.setdefault(key, set()).add(row)
        for (n_owner, n_name, n_desc), (m_owner, m_name, _m_desc) in srgm.items():
            for desc, name, cal in g2m.get(n_owner, ()):
                if name != n_name or desc != n_desc:
                    continue
                row = (self.cal_by_mcp.get(m_owner, m_owner), cal, self.notch_to_cal_desc(desc))
                for key in {m_name, self.methods_human.get(m_name, m_name)}:
                    self.method_index.setdefault(key, set()).add(row)

    def translate_class(self, name):
        if not name:
            return None
        direct = self.cal_by_mcp.get(name) or self.cal_by_notch.get(name)
        if direct:
            return direct
        # inner classes: outer$inner
        if "$" in name:
            outer, inner = name.split("$", 1)
            o = self.cal_by_mcp.get(outer) or self.cal_by_notch.get(outer)
            if o:
                n_outer = self.notch_by_mcp.get(outer)
                if n_outer:
                    cal = self.cal_by_notch.get(n_outer + "$" + inner)
                    if cal:
                        return cal
        return None

    @staticmethod
    def remap_desc(desc, fn):
        return CLASS_IN_DESC.sub(lambda m: "L" + fn(m.group(1)) + ";", desc)

    def mcp_to_notch_desc(self, desc):
        return self.remap_desc(desc, lambda c: self.notch_by_mcp.get(c, c))

    def notch_to_cal_desc(self, desc):
        return self.remap_desc(desc, lambda c: self.cal_by_notch.get(c, c))

    def to_cal_desc(self, desc):
        """MCP descriptor -> Calamus descriptor (MCP class names or already-Notch ones)."""
        return self.remap_desc(desc, lambda c: self.translate_class(c) or c)

    def candidates(self, name, cal_desc, is_method):
        """(owner, calamus) rows for one name, exact descriptor first.

        The owner is the Calamus class that declares the member: several unrelated
        1.8.9 classes spell a name the same way (getName answers 17 hashes,
        getUnlocalizedName 19, the field name 51), and nothing but the owner
        separates them. Callers that know the class being queried put its rows
        first, which is what stops a superclass field from answering for a
        subclass one.
        """
        index = self.method_index if is_method else self.field_index
        rows = index.get(name)
        if not rows:
            return ()
        exact = [r for r in rows if cal_desc is not None and r[2] == cal_desc]
        if exact:
            return tuple(sorted({(r[0], r[1]) for r in exact}))
        unique = {r[1] for r in rows}
        if len(unique) == 1:
            return tuple(sorted({(r[0], r[1]) for r in rows}))
        return ()


# ---------------------------------------------------------------------------
# source extraction
# ---------------------------------------------------------------------------


def strip_comments(text):
    text = re.sub(r"/\*.*?\*/", "", text, flags=re.S)
    return re.sub(r"//[^\n]*", "", text)


def balanced_call(text, open_idx):
    """Return the text of the parenthesised argument list starting at open_idx."""
    depth, i = 0, open_idx
    while i < len(text):
        if text[i] == "(":
            depth += 1
        elif text[i] == ")":
            depth -= 1
            if depth == 0:
                return text[open_idx : i + 1]
        i += 1
    return ""


LOOKUPS = (
    "lc::EnsureFieldID",
    "lc::EnsureStaticFieldID",
    "lc::EnsureFieldIDAnySig",
    "lc::EnsureStaticFieldIDAnySig",
    "lc::EnsureMethodID",
    "lc::EnsureStaticMethodID",
    "lc::EnsureMethodIDAnySig",
    # the single-shot wrappers the direct sites were converted to
    "lc::FieldID",
    "lc::StaticFieldID",
    "lc::MethodID",
    "lc::StaticMethodID",
    "env->GetFieldID",
    "env->GetStaticFieldID",
    "env->GetMethodID",
    "env->GetStaticMethodID",
)


def lookup_sites(text):
    """Every (names, sigs, is_method) tuple appearing at a JNI lookup site."""
    sites = []
    for needle in LOOKUPS:
        start = 0
        while True:
            at = text.find(needle, start)
            if at < 0:
                break
            paren = text.find("(", at + len(needle))
            if paren < 0:
                break
            body = balanced_call(text, paren)
            start = at + len(needle)
            literals = re.findall(r'"([^"\n]*)"', body)
            # A descriptor is a method signature, an array/object type, or a bare
            # primitive code. Everything else in the call is a member name.
            sigs = [
                s
                for s in literals
                if re.match(r"^[\(\[L]", s) or re.fullmatch(r"[ZBCSIJFDV]", s)
            ]
            names = [
                s
                for s in literals
                if s not in sigs and not s.startswith("net/") and not s.startswith("net.")
            ]
            if names and sigs:
                sites.append((names, sigs, "Method" in needle))
    return sites


def java_literals(path):
    with open(path, encoding="utf-8", errors="replace") as handle:
        text = strip_comments(handle.read())
    return set(re.findall(r'"([^"\n]*)"', text))


def stale_hash_literals(db, paths):
    """(path, hash) for every gen2 hash a source spells that the mappings lack.

    A hand-written hash is the one translation in this build that no compiler and
    no test can check: it is a string literal, so a mappings refresh that moved it
    still builds and still looks right. Checking the literals against the gen2
    mappings is what makes `--check` cover them.
    """
    stale = []
    for path in paths:
        with open(path, encoding="utf-8", errors="replace") as handle:
            text = strip_comments(handle.read())
        for found in re.finditer(r'"([fm]_[0-9]{8})"', text):
            literal = found.group(1)
            known = db.method_hashes if literal[0] == "m" else db.field_hashes
            if not GEN2_HASH.match(literal) or literal not in known:
                stale.append((path, literal))
    return stale


def widest_key(field_rows, method_rows):
    """Most distinct hashes any one (name, method) key holds in the emitted tables."""
    widest = 0
    for rows in (field_rows, method_rows):
        per_name = {}
        for name, _desc, cal, _owner in rows:
            per_name.setdefault(name, set()).add(cal)
        for hashes in per_name.values():
            widest = max(widest, len(hashes))
    return widest


def truncated_keys(field_rows, method_rows):
    """Keys the fixed 4-candidate buffer this replaced would have truncated."""
    truncated = 0
    for rows in (field_rows, method_rows):
        per_name = {}
        for name, _desc, cal, _owner in rows:
            per_name.setdefault(name, set()).add(cal)
        truncated += sum(1 for hashes in per_name.values() if len(hashes) > LEGACY_CANDIDATE_CAP)
    return truncated


def assert_no_truncation(text):
    """Read the emitted tables back and prove no key exceeds kMaxMemberCandidates.

    The runtime hands MemberCandidates a `const char*[kMaxMemberCandidates]`, so a
    key wider than that constant is silently dropped at the end of the array - the
    exact failure this constant exists to rule out. Parsing the artifact instead of
    the intermediate rows also catches an emit-time dedupe or ordering bug.
    """
    cap = re.search(r"kMaxMemberCandidates = (\d+);", text)
    if not cap:
        raise SystemExit("error: emitted header has no kMaxMemberCandidates")
    capacity = int(cap.group(1))
    if capacity > CANDIDATE_HARD_CAP:
        raise SystemExit(
            "error: a table key holds %d candidates, over the %d cap"
            % (capacity, CANDIDATE_HARD_CAP))
    for kind in ("Field", "Method"):
        body = re.search(r"k%sRows\[\] = \{(.*?)\n\};" % kind, text, re.S)
        if not body:
            continue
        per_name = {}
        for line in body.group(1).splitlines():
            row = re.match(r'\s*\{"((?:[^"\\]|\\.)*)", "((?:[^"\\]|\\.)*)", "((?:[^"\\]|\\.)*)"', line)
            if row:
                per_name.setdefault(row.group(1), set()).add(row.group(3))
        for name, hashes in per_name.items():
            if len(hashes) > capacity:
                raise SystemExit(
                    "error: %s key %r emits %d candidates, over kMaxMemberCandidates=%d"
                    % (kind.lower(), name, len(hashes), capacity))


# ---------------------------------------------------------------------------
# header emission
# ---------------------------------------------------------------------------


def build_tables(db, cpp_paths, hints_path, java_path):
    if isinstance(cpp_paths, str):
        cpp_paths = (cpp_paths,)
    bridge_text = "\n".join(
        strip_comments(open(p, encoding="utf-8", errors="replace").read())
        for p in cpp_paths
    )
    sites = lookup_sites(bridge_text)
    # The reflection scans compare a name they read back with a literal instead of
    # looking it up, so those literals need rows too.
    for match in re.finditer(r"calamus189::MatchesMemberName\(\s*[^,]+,\s*\"([^\"]+)\",\s*\"([^\"]+)\",\s*(true|false)\s*\)", bridge_text):
        sites.append(([match.group(1)], [match.group(2)], match.group(3) == "true"))

    # Plenty of sites pass the name through a variable (getterNames[i], names[i),
    # sn.c_str()) so the literal never sits inside the call. Those candidate arrays
    # are still literals in the same file, so harvest every literal that resolves.
    # Only names a single Calamus member answers to are taken this way: a generic
    # spelling such as "name" or "size" belongs to authlib and JDK members too.
    for literal in set(re.findall(r'"([A-Za-z_][A-Za-z0-9_]*)"', bridge_text)):
        for is_method in (False, True):
            index = db.method_index if is_method else db.field_index
            rows = index.get(literal)
            if not rows:
                continue
            if len({row[1] for row in rows}) == 1:
                sites.append(([literal], [None], is_method))

    for name, sig, is_method in EXTRA_MEMBERS:
        sites.append(([name], [sig], is_method))

    # which members are worth a row: only those that resolve through the mapping
    member_keys = set()
    for names, sigs, is_method in sites:
        for name in names:
            for sig in sigs:
                cal_desc = None if sig is None else db.to_cal_desc(sig)
                if db.candidates(name, cal_desc, is_method):
                    member_keys.add((name, cal_desc, is_method))

    # The bridge's candidate lists mix the two spellings of one member (the MCP
    # human name and the SRG id), and a name reached through a variable is often
    # the SRG id while the array next to it holds the human one. Emit both.
    alias = {}
    for srg, human in list(db.fields_human.items()) + list(db.methods_human.items()):
        alias.setdefault(srg, human)
        alias.setdefault(human, srg)

    rows = []
    for name, cal_desc, is_method in member_keys:
        spellings = {name}
        if name in alias:
            spellings.add(alias[name])
        for owner, cal in db.candidates(name, cal_desc, is_method):
            for spelling in spellings:
                if db.candidates(spelling, cal_desc, is_method):
                    rows.append((spelling, cal_desc, cal, owner, is_method))

    # Collapse rows that all spellings share: when a name resolves to one Calamus
    # member whatever the descriptor, a single wildcard row replaces every exact
    # row, which is what keeps the table small.
    wildcard = set()
    by_name = {}
    for name, cal_desc, cal, owner, is_method in rows:
        by_name.setdefault((name, is_method), set()).add(cal)
    for (name, is_method), cals in by_name.items():
        all_descs = {
            r[2] for r in (db.method_index if is_method else db.field_index).get(name, ()) if r[1] in cals
        }
        if len(cals) == 1 and len(all_descs) == 1:
            wildcard.add((name, is_method))

    # A wildcard name has one candidate, so its owner only has to survive when the
    # rows agree on it: an exact-owner row still sorts first for the class that
    # declares it.
    wildcard_owner = {}
    for name, cal_desc, cal, owner, is_method in rows:
        wildcard_owner.setdefault((name, is_method, cal), set()).add(owner)

    final = set()
    for name, cal_desc, cal, owner, is_method in rows:
        if (name, is_method) in wildcard:
            owners = wildcard_owner[(name, is_method, cal)]
            final.add((name, "", cal, is_method, next(iter(owners)) if len(owners) == 1 else ""))
        else:
            final.add((name, cal_desc or "", cal, is_method, owner))

    # classes: every name a site or a descriptor mentions, plus the hint lists
    class_sources = set()
    texts = [open(p, encoding="utf-8", errors="replace").read() for p in cpp_paths]
    for extra in (hints_path,):
        texts.append(open(extra, encoding="utf-8", errors="replace").read())
    for text in texts:
        for literal in re.findall(r'"([^"\n]*)"', text):
            if literal.startswith("net/minecraft/") or literal.startswith("net.minecraft."):
                class_sources.add(literal.replace(".", "/"))
            for found in CLASS_IN_DESC.finditer(literal):
                class_sources.add(found.group(1))
    for literal in java_literals(java_path):
        if re.fullmatch(r"[A-Za-z0-9_$.]+", literal) and "." in literal:
            class_sources.add(literal.replace(".", "/"))
    for extra in EXTRA_CLASSES:
        class_sources.add(extra)
        # Also key the Notch spelling: the candidate lists still carry ave/awz/bde,
        # and a scan that reads a notch client's own name has to reach the same hash.
        notch = db.notch_by_mcp.get(extra)
        if notch:
            class_sources.add(notch)

    class_rows = []
    for name in sorted(class_sources):
        cal = db.translate_class(name)
        if cal and cal != name:
            class_rows.append((name, cal))
        elif cal is None and "$" in name:
            outer, inner = name.split("$", 1)
            if db.translate_class(outer):
                n_outer = db.notch_by_mcp.get(outer) or outer
                cal_inner = db.cal_by_notch.get(n_outer + "$" + inner)
                if cal_inner:
                    class_rows.append((name, cal_inner))

    # Sorted by name first: the header binary-searches these tables by name.
    field_rows = sorted((n, d, c, o) for n, d, c, m, o in final if not m)
    method_rows = sorted((n, d, c, o) for n, d, c, m, o in final if m)
    return class_rows, field_rows, method_rows


def cpp_str(value):
    return '"' + value.replace("\\", "\\\\").replace('"', '\\"') + '"'


HEADER = r"""#pragma once
// jni_core/calamus_189.h
// 1.8.9 Calamus gen2 ("intermediary gen2") name translation.
//
// A Calamus gen2 client is a 1.8.9 client built from Ornithe's gen2 mappings:
// the game classes, fields and methods carry stable hash names
// (net/minecraft/unmapped/C_<hash>, f_<hash>, m_<hash>) instead of the Notch
// names (ave, ave/h, ave/d) or the MCP names (Minecraft, thePlayer,
// sendChatMessage) every 1.8.9 lookup in bridge.cpp is written against.
//
// This header is the translated view of exactly those names, generated from
//     net.ornithemc:calamus-intermediary-gen2:1.8.9  (official -> intermediary)
//     de.oceanlabs.mcp:mcp:1.8.9:srg                 (official -> SRG)
//     de.oceanlabs.mcp:mcp_stable:22-1.8.9           (SRG -> MCP human names)
// by McInjector/gen_calamus_189.py; regenerate with that script, never by hand.
//
// Nothing here touches JNI, so tests/calamus_189_tests.cpp drives it directly.
// Every entry point is a pass-through while Active() is false, which is the
// state on Vanilla Notch, Forge/MCP, Lunar, Badlion and on every 26.x client:
// bridge_261.cpp never sets it and pays one predictable branch.
//
// %(sizes)s

#include <algorithm>
#include <atomic>
#include <cstddef>
#include <cstring>
#include <string>

namespace calamus189 {
namespace detail {

struct ClassRow {
    const char* name;   // MCP (net/minecraft/...) or Notch (ave) class name
    const char* calamus;// net/minecraft/unmapped/C_... or a kept real name
};

struct MemberRow {
    const char* name;   // MCP human name or SRG id (field_/func_)
    const char* desc;   // Calamus descriptor, or "" for any descriptor
    const char* calamus;// f_<hash> / m_<hash>
    const char* owner;  // Calamus class that declares it, "" when rows disagree
};

%(classes)s

%(fields)s

%(methods)s

// The widest key in the two tables, which is the array MemberCandidates() fills
// and every caller sizes its candidate buffer to. Emitted from the tables, so no
// lookup can be handed a list narrower than the table: %(truncated)d keys are wider
// than the fixed 4 this replaced (getName answers 17 hashes, getUnlocalizedName 19,
// getBlock 5, the field name 51), and every candidate past the fourth used to be
// dropped before the JNI call that needed it.
static const std::size_t kMaxMemberCandidates = %(capacity)d;
static_assert(kMaxMemberCandidates <= %(capacity_cap)d,
              "calamus189: candidate table wider than the lookups allow");

// '/'-and-'.'-insensitive class-name equality: reflection hands back dotted
// names while every signature in the bridge is slashed.
inline bool SameClassName(const char* a, const char* b) {
    if (!a || !b) return false;
    for (;; ++a, ++b) {
        const char left = (*a == '.') ? '/' : *a;
        const char right = (*b == '.') ? '/' : *b;
        if (left != right) return false;
        if (left == '\0') return true;
    }
}

// Sorted by `name`; the comparator keeps the tables binary-searchable.
struct ClassLess {
    bool operator()(const ClassRow& row, const char* key) const {
        return std::strcmp(row.name, key) < 0;
    }
    bool operator()(const char* key, const ClassRow& row) const {
        return std::strcmp(key, row.name) < 0;
    }
};

inline bool NameLess(const MemberRow& row, const char* key) {
    return std::strcmp(row.name, key) < 0;
}

inline bool NameGreater(const char* key, const MemberRow& row) {
    return std::strcmp(key, row.name) < 0;
}

template <typename Row, typename Less, std::size_t N>
inline const Row* FindFirst(const Row (&rows)[N], const char* key, Less less) {
    const Row* begin = rows;
    const Row* end = rows + N;
    const Row* hit = std::lower_bound(begin, end, key, less);
    if (hit == end || std::strcmp(hit->name, key) != 0) return nullptr;
    return hit;
}

} // namespace detail

// Set once by the 1.8.9 discovery pass when it recognises a Calamus gen2 client.
// Never set by bridge_261.cpp, so 26.x and 1.21 keep the untranslated path.
//
// Atomic: the flag is written on the discovery thread and read from every thread
// that performs a lookup, so a plain bool was a formal data race even though the
// set-once shape made it benign. Relaxed ordering is enough - the flag carries no
// data of its own, and every row it gates is const.
inline std::atomic<bool>& ActiveRef() {
    static std::atomic<bool> s_active(false);
    return s_active;
}

inline bool Active() { return ActiveRef().load(std::memory_order_relaxed); }

inline void SetActive(bool active) { ActiveRef().store(active, std::memory_order_relaxed); }

// Translate one class name. Accepts MCP (net/minecraft/client/Minecraft),
// MCP dotted (net.minecraft.client.Minecraft), Notch (ave) and Calamus itself.
// Returns `name` unchanged when the name is not in the table, so callers may
// pass Java/JDK/LWJGL names through the same call.
inline const char* TranslateClass(const char* name) {
    if (!name || !*name) return name;
    if (!Active()) return name;

    // The table is slashed; a dotted name reaches here from the reflection name
    // checks, where Class.getName() hands back a dotted Calamus name.
    char buffer[160];
    const char* key = name;
    if (!std::strchr(name, '/') && std::strchr(name, '.')) {
        const std::size_t length = std::strlen(name);
        if (length < sizeof(buffer)) {
            for (std::size_t i = 0; i < length; ++i) buffer[i] = name[i] == '.' ? '/' : name[i];
            buffer[length] = '\0';
            key = buffer;
        }
    }

    const detail::ClassRow* row =
        detail::FindFirst(detail::kClassRows, key, detail::ClassLess());
    return row ? row->calamus : name;
}

// Rewrite every L<class>; inside a JNI descriptor. Primitives, arrays and
// method signatures need no special handling: the class names are the only part
// that moves between mapping generations.
inline std::string TranslateDescriptor(const char* descriptor) {
    if (!descriptor || !*descriptor || !Active()) return std::string(descriptor ? descriptor : "");

    std::string out;
    out.reserve(std::strlen(descriptor) + 32);
    const char* cursor = descriptor;
    while (const char* start = std::strchr(cursor, 'L')) {
        const char* end = std::strchr(start + 1, ';');
        if (!end) break;
        out.append(cursor, static_cast<std::size_t>(start - cursor) + 1);
        std::string name(start + 1, static_cast<std::size_t>(end - start - 1));
        out.append(TranslateClass(name.c_str()));
        cursor = end;
    }
    out.append(cursor);
    return out;
}

// Member candidates for one lookup. `translatedDesc` is the descriptor the
// caller already rewrote; `owner` is the class being queried, when the caller
// knows it, in any spelling this file translates (an MCP name or a Calamus one).
//
// A row is emitted only when its descriptor matches (or when the name resolves to
// one hash whatever the descriptor), because a wrong candidate cannot be told
// apart from the right one by JNI: any unresolved candidate just throws. Rows for
// `owner` come first, then every other matching row, so the lookup that resolves
// on the first try is the one the caller meant - and a field a subclass shadows is
// answered by the subclass's hash, not the superclass's. Returns 0 when the name
// is not a Calamus member, and the caller then keeps the name it was given.
inline std::size_t MemberCandidates(const char* name, const char* translatedDesc, bool method,
                                    const char** out, std::size_t capacity,
                                    const char* owner = nullptr) {
    if (!name || !out || capacity == 0) return 0;
    if (!Active()) return 0;

    const detail::MemberRow* const rows =
        method ? detail::kMethodRows : detail::kFieldRows;
    const std::size_t count = method ? detail::kMethodRowCount : detail::kFieldRowCount;
    if (count == 0) return 0;

    const detail::MemberRow* hit = std::lower_bound(
        rows, rows + count, name,
        [](const detail::MemberRow& row, const char* key) { return std::strcmp(row.name, key) < 0; });
    if (hit == rows + count || std::strcmp(hit->name, name) != 0) return 0;

    // The hint arrives in whatever spelling the caller has: an MCP or Notch name
    // from TranslateField, a dotted runtime name from the lookup helpers. Rows carry
    // the Calamus owner, so translate once; a name that is not a game class keeps
    // its spelling and simply matches no row.
    const char* ownerKey = owner ? TranslateClass(owner) : nullptr;
    const bool haveOwner = ownerKey && *ownerKey;
    std::size_t written = 0;
    // Two passes over the name's rows: the first keeps the rows declared on the
    // queried class, the second every other matching row.
    for (int pass = 0; pass < 2; ++pass) {
        for (const detail::MemberRow* row = hit;
             row != rows + count && std::strcmp(row->name, name) == 0; ++row) {
            if (row->desc[0] != '\0' && (!translatedDesc || std::strcmp(row->desc, translatedDesc) != 0)) {
                continue;
            }
            const bool owned = haveOwner && row->owner[0] != '\0'
                && detail::SameClassName(row->owner, ownerKey);
            if (owned != (pass == 0)) continue;
            bool duplicate = false;
            for (std::size_t i = 0; i < written; ++i) {
                if (std::strcmp(out[i], row->calamus) == 0) { duplicate = true; break; }
            }
            if (duplicate) continue;
            if (written >= capacity) return written;
            out[written++] = row->calamus;
        }
    }
    return written;
}

// Translate one field lookup. Returns false when neither the class nor the
// member is a Calamus name, in which case the caller must keep its own spelling.
inline bool TranslateField(const char* owner, const char* name, const char* sig,
                           std::string* outName, std::string* outSig) {
    if (!Active() || !name) return false;
    const std::string rewritten = TranslateDescriptor(sig);
    const char* ownerCal = TranslateClass(owner);
    const char* candidates[detail::kMaxMemberCandidates];
    const std::size_t count = MemberCandidates(name, rewritten.c_str(), false, candidates,
                                               detail::kMaxMemberCandidates, ownerCal);
    if (count == 0) {
        // A member that is not renamed (a constructor, an enum's values(), a
        // public helper) still needs its descriptor rewritten.
        if (!sig || rewritten == sig) {
            if (!ownerCal || std::strcmp(ownerCal, owner) == 0) return false;
        }
        if (outName) *outName = name;
        if (outSig) *outSig = rewritten;
        return true;
    }
    if (outName) *outName = candidates[0];
    if (outSig) *outSig = rewritten;
    return true;
}

// Same for a method lookup. Overloads are separated by the descriptor, so the
// rewritten descriptor is what makes an overloaded name resolve to one hash.
inline bool TranslateMethod(const char* owner, const char* name, const char* sig,
                            std::string* outName, std::string* outSig) {
    if (!Active() || !name) return false;
    const std::string rewritten = TranslateDescriptor(sig);
    const char* ownerCal = TranslateClass(owner);
    const char* candidates[detail::kMaxMemberCandidates];
    const std::size_t count = MemberCandidates(name, rewritten.c_str(), true, candidates,
                                               detail::kMaxMemberCandidates, ownerCal);
    if (count == 0) {
        if (!sig || rewritten == sig) {
            if (!ownerCal || std::strcmp(ownerCal, owner) == 0) return false;
        }
        if (outName) *outName = name;
        if (outSig) *outSig = rewritten;
        return true;
    }
    if (outName) *outName = candidates[0];
    if (outSig) *outSig = rewritten;
    return true;
}

// True when `observed` (a class name read back through reflection, so dotted) is
// the Calamus spelling of the MCP class `expected`. Accepts either separator,
// because the scan sites mix Class.getName() output with slashed signatures.
inline bool MatchesClass(const char* observed, const char* expected) {
    if (!observed || !expected) return false;
    // Separator-insensitive, because the scan sites compare Class.getName()
    // output (dotted) with the slashed spellings this file uses. That comparison
    // has to work before Calamus is detected too, or the check would stop
    // matching on the clients it already matches today.
    if (detail::SameClassName(observed, expected)) return true;
    if (!Active()) return false;
    return detail::SameClassName(observed, TranslateClass(expected));
}

// True when `observed` (a name read back through reflection) is the Calamus
// spelling of the MCP member `name`. The reflection scans in bridge.cpp compare
// Class.getDeclaredMethods() names against literals such as "getHealth"; on a
// Calamus client that name comes back as m_<hash>.
inline bool MatchesMemberName(const char* observed, const char* name, const char* sig, bool method) {
    if (!observed || !name) return false;
    if (std::strcmp(observed, name) == 0) return true;
    if (!Active()) return false;
    const std::string rewritten = TranslateDescriptor(sig);
    const char* candidates[detail::kMaxMemberCandidates];
    const std::size_t count = MemberCandidates(name, rewritten.c_str(), method, candidates,
                                              detail::kMaxMemberCandidates);
    for (std::size_t i = 0; i < count; ++i) {
        if (std::strcmp(observed, candidates[i]) == 0) return true;
    }
    return false;
}

} // namespace calamus189
"""


def emit(class_rows, field_rows, method_rows):
    def class_block(rows):
        lines = ["// %d classes: MCP or Notch spelling -> Calamus gen2 class." % len(rows)]
        if not rows:
            return lines + ["// (none)", "static const ClassRow kClassRows[] = {{nullptr, nullptr}};"]
        lines.append("static const ClassRow kClassRows[] = {")
        for name, cal in rows:
            lines.append("    {%s, %s}," % (cpp_str(name), cpp_str(cal)))
        lines.append("};")
        return lines

    def member_block(rows, kind):
        lines = ["// %d %ss: MCP human name or SRG id -> Calamus gen2 hash. An empty" % (len(rows), kind)]
        lines.append("// descriptor means the name resolves to the same hash whatever the descriptor;")
        lines.append("// the owner is the class that declares it, empty when unrelated rows share one hash.")
        if not rows:
            return lines + ["static const MemberRow k%sRows[] = {{nullptr, nullptr, nullptr, nullptr}};" % kind.capitalize(),
                            "static const std::size_t k%sRowCount = 0;" % kind.capitalize()]
        lines.append("static const MemberRow k%sRows[] = {" % kind.capitalize())
        for name, desc, cal, owner in rows:
            lines.append("    {%s, %s, %s, %s}," % (cpp_str(name), cpp_str(desc), cpp_str(cal), cpp_str(owner)))
        lines.append("};")
        lines.append("static const std::size_t k%sRowCount = %d;" % (kind.capitalize(), len(rows)))
        return lines

    sizes = "%d classes, %d fields, %d methods." % (len(class_rows), len(field_rows), len(method_rows))
    return (
        HEADER
        % {
            "sizes": sizes,
            "classes": "\n".join(class_block(class_rows)),
            "fields": "\n".join(member_block(field_rows, "field")),
            "methods": "\n".join(member_block(method_rows, "method")),
            "capacity": widest_key(field_rows, method_rows),
            "capacity_cap": CANDIDATE_HARD_CAP,
            "truncated": truncated_keys(field_rows, method_rows),
        }
    )


def main():
    parser = argparse.ArgumentParser(description="Regenerate jni_core/calamus_189.h")
    parser.add_argument("--gen2", default="/tmp/cal/gen2", help="extracted calamus-intermediary-gen2 jar directory")
    parser.add_argument("--srg", default="/tmp/cal/joined.lf.srg", help="1.8.9 joined.srg (LF line endings)")
    parser.add_argument("--csv", default="/tmp/cal/w/mcp", help="directory holding fields.csv and methods.csv")
    parser.add_argument("--out", default="src/main/cpp/jni_core/calamus_189.h")
    parser.add_argument("--check", action="store_true", help="exit 1 when the committed header is stale")
    args = parser.parse_args()

    db = Database(args.gen2, args.srg, args.csv)
    sources = (
        "src/main/cpp/bridge.cpp",
        "src/main/cpp/modules/overlays/visual_observer.h",
        "src/main/cpp/freecam_jvmti.cpp",
        "src/main/cpp/render_frame_jvmti.cpp",
        "src/main/cpp/game/mc_189.cpp",
        "src/main/cpp/jni_core/class_hints.h",
        "src/main/java/com/aoko/helper/SessionSwitcher.java",
    )
    stale = stale_hash_literals(db, sources)
    if stale:
        for path, literal in stale:
            sys.stderr.write("error: %s spells %s, which the gen2 mappings do not define\n" % (path, literal))
        return 1

    class_rows, field_rows, method_rows = build_tables(
        db,
        (
            "src/main/cpp/bridge.cpp",
            "src/main/cpp/modules/overlays/visual_observer.h",
            "src/main/cpp/freecam_jvmti.cpp",
            "src/main/cpp/game/mc_189.cpp",
        ),
        "src/main/cpp/jni_core/class_hints.h",
        "src/main/java/com/aoko/helper/SessionSwitcher.java",
    )
    text = emit(class_rows, field_rows, method_rows)
    assert_no_truncation(text)

    if args.check:
        try:
            current = open(args.out, encoding="utf-8").read()
        except FileNotFoundError:
            sys.stderr.write("error: %s missing; run without --check\n" % args.out)
            return 1
        if current.replace("\r\n", "\n") == text:
            print("%s is up to date (%d classes, %d fields, %d methods)." % (args.out, len(class_rows), len(field_rows), len(method_rows)))
            return 0
        sys.stderr.write("error: %s is stale; rerun ./gen_calamus_189.py\n" % args.out)
        return 1

    with open(args.out, "w", encoding="utf-8", newline="\r\n") as handle:
        handle.write(text)
    print("Wrote %s (%d classes, %d fields, %d methods)." % (args.out, len(class_rows), len(field_rows), len(method_rows)))
    return 0


if __name__ == "__main__":
    sys.exit(main())
