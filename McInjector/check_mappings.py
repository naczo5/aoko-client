#!/usr/bin/env python3
"""Verify Minecraft Intermediary/SRG identifiers in C++ sources against local /mappings/.

Usage:
  python3 McInjector/check_mappings.py
  python3 McInjector/check_mappings.py --files McInjector/src/main/cpp/freecam_jvmti.cpp
  python3 McInjector/check_mappings.py --lookup class_315 bobView fovEffectScale forwardKey
  python3 McInjector/check_mappings.py --lookup net/minecraft/class_304 boundKey getDefaultKey
"""

import argparse
import glob
import os
import re
import sys

REPO_ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
MAPPINGS_DIR = os.path.join(REPO_ROOT, "mappings")

STR_LIT_RE = re.compile(r'"(?:\\.|[^"\\])*"')
LINE_COMMENT_RE = re.compile(r"//[^\n]*")
BLOCK_COMMENT_RE = re.compile(r"/\*.*?\*/", re.DOTALL)

YARN_ID_RE = re.compile(r"\b(?:class|field|method)_\d+\b")
SRG_ID_RE = re.compile(r"\b(?:field|func)_\d+_[A-Za-z0-9]+\b")


def load_yarn_tiny_paths():
    pattern = os.path.join(MAPPINGS_DIR, "1.21*", "yarn-*.tiny")
    return sorted(glob.glob(pattern))


def load_yarn_index(tiny_paths):
    """Return (all_ids, class_members, id_to_info) across all tiny v2 files."""
    all_ids = set()
    # class_inter -> list of (kind, desc, inter, named, ver)
    class_members = {}
    id_to_info = {}
    for path in tiny_paths:
        ver = os.path.basename(os.path.dirname(path))
        cur_inter = None
        cur_named = None
        with open(path, encoding="utf-8", errors="replace") as fh:
            header = fh.readline()
            if not header.startswith("tiny\t2\t"):
                continue
            for raw in fh:
                line = raw.rstrip("\r\n")
                if not line:
                    continue
                if line.startswith("c\t"):
                    parts = line.split("\t")
                    if len(parts) >= 3:
                        cur_inter = parts[1]
                        cur_named = parts[2]
                        short = cur_inter.rsplit("/", 1)[-1]
                        for tok in short.split("$"):
                            if YARN_ID_RE.fullmatch(tok):
                                all_ids.add(tok)
                                id_to_info.setdefault(tok, set()).add(
                                    f"{ver}: c {cur_inter} -> {cur_named}"
                                )
                        class_members.setdefault(cur_inter, [])
                    else:
                        cur_inter = None
                elif cur_inter and line.startswith(("\tf\t", "\tm\t")):
                    parts = line.split("\t")
                    if len(parts) >= 5:
                        kind, desc, inter, named = parts[1], parts[2], parts[3], parts[4]
                        if YARN_ID_RE.fullmatch(inter):
                            all_ids.add(inter)
                            id_to_info.setdefault(inter, set()).add(
                                f"{ver}: {cur_named}.{named} ({inter} {desc})"
                            )
                        class_members[cur_inter].append((kind, desc, inter, named, ver))
    return all_ids, class_members, id_to_info


def load_srg_ids():
    srg_path = os.path.join(MAPPINGS_DIR, "1.8.9", "joined.srg")
    srg_ids = set()
    if not os.path.isfile(srg_path):
        return srg_ids
    with open(srg_path, encoding="utf-8", errors="replace") as fh:
        for line in fh:
            if line.startswith("FD: "):
                parts = line.split()
                if len(parts) >= 3:
                    member = parts[2].rsplit("/", 1)[-1]
                    if SRG_ID_RE.fullmatch(member):
                        srg_ids.add(member)
            elif line.startswith("MD: "):
                parts = line.split()
                if len(parts) >= 4:
                    member = parts[3].rsplit("/", 1)[-1]
                    if SRG_ID_RE.fullmatch(member):
                        srg_ids.add(member)
    return srg_ids


def strip_comments(text):
    text = BLOCK_COMMENT_RE.sub(lambda m: "\n" * m.group(0).count("\n"), text)
    return LINE_COMMENT_RE.sub("", text)


def collect_source_files(explicit):
    if explicit:
        return [os.path.abspath(p) for p in explicit]
    base = os.path.join(REPO_ROOT, "McInjector", "src", "main", "cpp")
    out = []
    for root, dirs, files in os.walk(base):
        dirs[:] = [d for d in dirs if d not in ("imgui", "minhook", "build")]
        for name in sorted(files):
            if name.endswith((".h", ".hpp", ".cpp")):
                out.append(os.path.join(root, name))
    return out


def do_lookup(query_class, terms, class_members):
    norm = query_class.replace(".", "/")
    matches = [c for c in class_members if c == norm or c.endswith("/" + norm) or c.endswith("$" + norm)]
    if not matches:
        print(f"No class matched '{query_class}'.", file=sys.stderr)
        return 1
    term_set = set(terms)
    for cls in sorted(matches):
        seen = set()
        for kind, desc, inter, named, ver in class_members[cls]:
            if term_set and named not in term_set and inter not in term_set:
                continue
            row = (ver, kind, inter, named, desc)
            if row in seen:
                continue
            seen.add(row)
            print(f"{ver}\t{cls}\t{kind}\t{inter}\t{named}\t{desc}")
    return 0


def main():
    parser = argparse.ArgumentParser(description="Verify local Minecraft mappings references.")
    parser.add_argument("--files", nargs="*", help="Specific source files to scan.")
    parser.add_argument(
        "--lookup",
        nargs="+",
        metavar="ARG",
        help="Look up class members: --lookup <class_name> [member_name ...]",
    )
    parser.add_argument(
        "--show-members",
        nargs="*",
        metavar="ID",
        help="Print definitions for specific Intermediary IDs.",
    )
    args = parser.parse_args()

    tiny_paths = load_yarn_tiny_paths()
    if not tiny_paths:
        print(f"No Yarn tiny files found under {MAPPINGS_DIR}/1.21*/", file=sys.stderr)
        return 2
    yarn_ids, class_members, id_to_info = load_yarn_index(tiny_paths)
    srg_ids = load_srg_ids()

    if args.lookup:
        return do_lookup(args.lookup[0], args.lookup[1:], class_members)

    if args.show_members:
        for tok in args.show_members:
            infos = sorted(id_to_info.get(tok, ()))
            if not infos:
                print(f"{tok}: NOT FOUND")
            else:
                for info in infos:
                    print(f"{tok}: {info}")
        return 0

    files = collect_source_files(args.files)
    unknown_yarn = []
    unknown_srg = []
    for path in files:
        rel = os.path.relpath(path, REPO_ROOT)
        with open(path, encoding="utf-8", errors="replace") as fh:
            cleaned = strip_comments(fh.read())
        for lineno, line in enumerate(cleaned.splitlines(), 1):
            for lit in STR_LIT_RE.findall(line):
                for tok in YARN_ID_RE.findall(lit):
                    if tok not in yarn_ids:
                        unknown_yarn.append((rel, lineno, tok))
                if srg_ids:
                    for tok in SRG_ID_RE.findall(lit):
                        if tok not in srg_ids:
                            unknown_srg.append((rel, lineno, tok))

    print(
        f"Checked {len(files)} file(s) against "
        f"{len(tiny_paths)} Yarn file(s) ({len(yarn_ids)} IDs) "
        f"and {len(srg_ids)} 1.8.9 SRG IDs."
    )
    if unknown_yarn or unknown_srg:
        for rel, lineno, tok in unknown_yarn:
            print(f"MISSING YARN: {rel}:{lineno}: {tok}")
        for rel, lineno, tok in unknown_srg:
            print(f"MISSING SRG:  {rel}:{lineno}: {tok}")
        return 1
    print("OK: all referenced Intermediary and SRG IDs exist in local mappings.")
    return 0


if __name__ == "__main__":
    sys.exit(main())
