---
name: multi-agent-orchestration
description: Coordinate authorized Aoko subagents in a shared checkout, serialize builds and coordinate reviews. Use when leading or joining delegated tasks.
---

# Shared checkout

Use when delegation is authorized in a shared checkout.

## Lead

- Capture `HEAD`, staged/unstaged changes, and untracked inputs first. Define
  acceptance criteria and assign disjoint files to parallel writers. Keep shared
  integration files and local `docs/known-bugs.md` (gitignored) under one writer.
- Include clear scope and build rules in each child brief so parallel writers do
  not step on each other's files or run concurrent Cargo/MinGW builds against
  the same target directory.
- Freeze edits before running integrated builds, tests, or reviews. Deduplicate
  build/test commands and run heavy builds sequentially so target locks don't
  collide.
- When independent review is useful, send a fresh reviewer a frozen diff and
  concrete repro/invariant questions. Record unrelated bugs once in
  local `docs/known-bugs.md` (gitignored) without derailing the current slice.

## Child

Work only on your assigned files and task. Report changed paths, any checks run
(or suggested if builds are serialized by the lead), and incidental findings. A
review child is read-only and reports the smallest reproducer, affected version,
named function, expected vs. observed behavior, and remaining uncertainty.
