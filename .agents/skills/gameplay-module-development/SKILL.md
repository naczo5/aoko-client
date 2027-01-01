---
name: gameplay-module-development
description: Define and test behavior for Aoko modules that change gameplay through Rust input or native bridges. Use for new modules, behavior fixes and migrations. Skip cosmetic-only or purely visual features.
---

# Gameplay behavior

Read the affected entry in [module contracts](../packet-and-call-hygiene/references/module_contracts.md)
and, if present locally, search `docs/known-bugs.md` (gitignored) by symptom and function.
For new settings or registration follow `add-client-module`. For shared controls
follow `packet-and-call-hygiene`. Always check actual ownership and cleanup at
the call sites.

## Before changing behavior

Write down the trigger (one press or continuous demand), required observations,
affected versions, executing thread, controls, conflicts and terminal condition.
Name the visible result and at least one action that must never happen.
Trace disable and teardown separately from the enabled path. Check which existing
tests assert intended behavior and which merely capture a reported defect.

## Implementation and evidence

- Keep decisions in an existing testable core where possible. Pass observations
  and time explicitly. Use actual ticks for tick rules and monotonic deadlines for
  liveness. Preserve independent schedules and thread affinity.
- Distinguish invalid observations, refusal, partial execution and confirmed
  success. Recheck context before mutation. A stale snapshot may veto work but
  cannot establish exclusive ownership across processes.
- Emit concise edge logs (`ctx.log`) for state transitions and per-reason
  rate-limited skip logs (`ctx.logRateLimited("mod-<reason>", ...)`). A single
  shared rate-limit key hides changed skip reasons inside the cooldown window.
- When caching grounded state (`lastGroundY_`), require a readable matching
  world identity and invalidate on world/tick change, fluid/flying/climbing/riding
  states, ungrounded height gain above a jump, and single-tick teleports.
- Manual input wins. Restore only a value this operation changed that still
  matches the owned value in the same context. Release only exact ownership
  handles; complete `EndEffect` for every in-flight call before cancellation
  finishes. Exercise cleanup even when the module stops ticking. Never replay an
  interrupted one-shot on reconnect.
- Test exact effects, order and final state with existing native cores, fake
  `GameView` tests, or Rust fake backends. Cover normal use, a competing owner,
  a failed operation, cancellation, and manual override. For example, after the
  user scrolls during a pending restore, advance past the deadline and verify no
  later write. Source searches alone cannot prove this.
- Report unsupported versions and untested live paths. Send incidental findings
  to the lead for the backlog. A known issue only becomes required work when
  explicitly assigned or when it prevents the promised behavior.
