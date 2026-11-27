# Phase Chain Contract (Phases 1 to 4)

How the chained phase threads of `TAURI_ORCHESTRATOR_PLAYBOOK.md` hand work to each other.
Read this file before doing anything in your thread. It is the operating contract for the
chain; the playbook remains the source of truth for what each phase must contain.

One thread per phase. Thread N finishes Phase N, then launches Thread N+1 with the handoff
prompt in section 5. Phase 4 hands back to the user, not to another thread.

---

## 1. Branches

| Phase | Branch | Based on | Base commit archived at |
| --- | --- | --- | --- |
| 1 | `t3/rust-phase1` | local `rust` (Phase 0 audit, `d50481d`) | `rust` |
| 2 | `t3/rust-phase2` | `t3/rust-phase1` | `t3/rust-phase1` |
| 3 | `t3/rust-phase3` | `t3/rust-phase2` | `t3/rust-phase2` |
| 4 | `t3/rust-phase4` | `t3/rust-phase3` | `t3/rust-phase3` |

- Work in your thread's worktree. Never edit the Phase 0 checkout (`rust`) or another phase's branch.
- **Commit everything before you hand off.** The next thread's worktree is created from your
  branch, so uncommitted work does not reach it and the chain silently loses it.
- Your phase's diff for review is `git diff <base branch>..HEAD`; keep it to your phase's scope.
- Do not push. Do not merge. Do not rebase a predecessor's branch.

## 2. Phase scope (nothing else)

| Phase | Scope | Never touch |
| --- | --- | --- |
| 1 | Playbook §3 Phase 1: `aoko-core::runtime` extraction, dedicated hook thread, every `UNWIRED` row in `CORE_AUDIT.md` wired, `LoopSense` fallbacks removed, `crates/aoko-core/tests/runtime_e2e.rs` | `crates/aoko-tauri`, `ui/`, deleting `crates/aoko-app` |
| 2 | Playbook §3 Phase 2: `crates/aoko-tauri` + `ui/`, typed IPC surface, throttled `aoko://state` | UI design work (Phase 3), deleting `crates/aoko-app` |
| 3 | Playbook §3 Phase 3: the nine tabs, dialogs, themes, and the visual verification gate | Core behaviour changes, `aoko-core` public API |
| 4 | Playbook §3 Phase 4: Windows bundle, delete `crates/aoko-app` + gpui, update `AGENTS.md`/`README.md`/CI, `docs/rust/WINDOWS_SMOKE.md` | Anything in `McInjector/` unless a bridge bug is proven against `WIRE_CONTRACT.md` |

Starting the next phase's work inside your thread is a failure, not a bonus.

## 3. Step 0 of every phase after Phase 1: review the predecessor

You are the only reviewer of the phase before you. Nothing about it reaches you through a
summary, so nothing can be taken on trust.

1. `git diff <base branch>..HEAD` — read it. Files over 500 lines, out-of-scope edits,
   `#[allow(...)]` without a stated reason, `todo!()`, stub handlers, `None`/`Option`
   shortcuts that let a test skip a real guard.
2. Re-run the predecessor's gate commands **yourself**, in your worktree, and keep the raw
   output. The playbook's gate for that phase is the list.
3. For every claim the predecessor made, `grep` for a production call site outside
   `#[cfg(test)]`. A feature that only a test calls did not ship.
4. Verdict: `APPROVE` or `REJECT` with numbered `file:line` blockers.

`REJECT` stops the chain. Fix nothing silently: record the verdict and the blockers in
`docs/rust/MIGRATION_CHECKLIST.md`, report to the user, and launch no successor.

## 4. The gate decides whether the chain continues

After your phase's work:

- **Gate green** (every command in the playbook gate ran and passed, raw output captured):
  commit, then launch the successor with section 5's prompt.
- **Gate red** after the playbook's stop-the-line rule (two failed attempts at the same
  error): stop. Report what passed, what failed, and the exact command output. Launch
  nothing. A red gate never becomes green by starting the next phase.
- **Gate unmeetable in this environment** (for example the Windows target without `wine` or
  a Windows host): do not weaken the command and do not mark it passed. Report it as unmet
  with the command that failed, and stop the chain there.

Never mark a phase complete without the command output that proves it. Never edit an exit
criterion in the playbook to match what you achieved.

## 5. Handoff prompt (fill the angle brackets, keep the rest)

Launch with `t3_thread_launch`: `title`, this `message`, and
`workspaceStrategy: { type: "worktree", branch: "<next branch>", baseRef: "<your branch>", startFromOrigin: false }`.

```markdown
## Task: execute Phase <N+1> of the Aoko Rust + Tauri migration. Nothing else.

You own Phase <N+1> only. Do not start Phase <N+2>, do not touch its files, and do not
delete crates/aoko-app before Phase 4.

Read first, in this order:
1. docs/rust/TAURI_ORCHESTRATOR_PLAYBOOK.md (the contract; §3 Phase <N+1> is your scope, §4 is the rules)
2. docs/rust/PHASE_CHAIN.md (branch names, the step-0 review, the gate rule, this template)
3. docs/rust/CORE_AUDIT.md (Phase 0's findings)
4. AGENTS.md

Your worktree started from branch `<your branch>` at <commit>. Phase <N> reported this gate:

<raw command list and output tail>

Step 0, before any of your own work: run PHASE_CHAIN.md §3 — review that diff and re-run
those gate commands yourself. If they do not pass, stop and report; launch nothing.

Then execute Phase <N+1> per the playbook and finish by following PHASE_CHAIN.md §4.
```

## 6. Ledger

`docs/rust/MIGRATION_CHECKLIST.md` is created by the Phase 1 thread and appended to by every
later thread. One row per item:
`Item | Phase | Ground Truth Ref | Production Caller | Automated Test | Visual/Live Check | Status`.
A phase is not finished until its rows carry `file:line` evidence.

## 7. End of the chain

Phase 4 has no successor. It hands back to the user with: the bundle path, the contents it
verified, the Windows smoke items a human must run on Windows with Minecraft, and the diff
range to review. The live smoke gate cannot be satisfied from a Linux workstation and must
not be reported as passed.
