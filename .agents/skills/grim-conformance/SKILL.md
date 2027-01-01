---
name: grim-conformance
description: >-
  Verify Aoko modules and the client against the open-source Grim anticheat, so a
  module can be shown to behave the way a vanilla client behaves on the wire. Use
  when adding or changing a packet-emitting module, when a Grim flag needs a root
  cause, or when a release needs a conformance run recorded.
---

# Grim Conformance

Grim is a server-side anticheat that replays vanilla movement and packet order. It
is a good oracle for one question: **does this module send what the game would
have sent?** It is a bad oracle for "is this module working", because several
modules exist to send something the game would not.

This skill is about the first question only.

Read `references/check_map.md` for every check, its stable key, and which module
owns it. Read `references/module_matrix.md` for the per-module verdict.

Related: **packet-and-call-hygiene** owns the sequencing rules the modules must
follow. **diagnose-bridge-crash** covers a JVM that died rather than a packet that
was rejected.

---

## 0. Prerequisites

The check map and the runbook read a local Grim clone. Nothing here requires one
to exist; a run without it is still valid, it just cannot cite stable keys.

```bash
# optional: the reference tree the check map is generated from
git clone --depth 1 https://github.com/GrimAnticheat/Grim.git _refs/Grim
```

Applicable only when the clone is in the refs folder. `_refs/` is gitignored, so
a fresh checkout will not have it.

To regenerate the check map after the clone moves forward:

```bash
cd .agents/skills/grim-conformance
python3 scripts/grim_check_inventory.py ../../../_refs/Grim > references/check_map.md
```

The script reads `@CheckData` annotations, `punishments/en.yml` and
`CheckManager` mechanically; the "Trips on" column in the generated table is
original summary text written for this skill. No Grim code is copied. Grim is
GPLv3 and this repository is not, so do not paste check bodies or comment blocks
into Aoko, into this skill, or into a PR. Name the check and describe the
observation.

A run needs:

- A Grim instance you control, not somebody else's server. Run it locally on
  Paper with the same Minecraft version as the client under test. Testing against
  a third-party server to see whether a module trips their anticheat is not what
  this skill is for and is not a thing to do.
- `experimental-checks: true` in `config.yml` if you want the full set. With the
  default `false`, 54 of the 130 checks never run, including most of
  `PacketOrder` and `MultiActions`, which are exactly the ones a broken
  transaction trips.
- `/grim verbose` for yourself, or `verbose.print-to-console: true`. Alerts alone
  are thresholded and will hide a single flag.

---

## 1. The four verdicts

The matrix assigns one per module; a run confirms or refutes it.

| Verdict | Meaning | Pass looks like |
| :--- | :--- | :--- |
| `clean` | Should never flag, on any config | Zero flags in the module's Watch checks |
| `clean, experimental off` | Zero flags on default Grim; experimental checks may flag a correct transaction | Zero flags with defaults, and the experimental flags are the documented order ones |
| `expected flag` | The module's output is the thing the check exists to catch | Flags present, module still doing its job |
| `local only` | Emits nothing the server can attribute | Zero flags, and the module visibly works |

A `clean` module that flags is a bug in the module or the bridge. An
`expected flag` module that stops flagging has probably stopped working, so check
the module still does its job before recording a pass.

---

## 2. Modules that cannot pass

Reach and Velocity change what the server sees on purpose. Reach extends the
interaction range; Velocity reduces the knockback the client accepts. Both are
visible to any server that measures the same thing, and Grim measures it well.

Record them like this:

```
module:  Reach
verdict: expected flag
watch:   Reach
result:  flag on 3 of 10 attacks with min 3.0 max 3.0
working: yes, hits landed at 3.4 blocks against a target dummy
```

The `working` line is the point. It separates "flagged because it works" from
"flagged because it is broken in a way that also happens to look like reach". A
Reach module with a bad entity filter will flag `Reach` and also fail to land
hits, and the two outcomes need different fixes.

Do not tune a module until a check goes quiet. That converts a conformance result
into an evasion result, and the skill is not for that. If a module's default
settings trip a check, the finding is "the default is detectable", which is a
product decision, not a test failure.

---

## 3. Reading a flag

A flag is one line:

```
Grim » Player failed Reach (x4) 3.40210 blocks, type=PLAYER
```

1. **Check name and stable key.** `Reach` / `grim.combat.reach`. Use the stable
   key in a report; names get renamed, keys do not. An experimental check carries
   `*` after the name.
2. **Violation count.** `x4` is the running count, not four separate events.
   Grim decays most checks, so a count that climbs is a pattern and a count that
   sits at 1 is a one-off.
3. **Verbose.** The text after the count is check-specific. `check_map.md` says
   what each check reports.
4. **Punishment group.** From `punishments/en.yml`. `Reach` alerts on the first
   flag; `BadPackets` waits for 20. A module can flag and stay silent for a while,
   so watch verbose, not alerts.

### Occasional versus consistent

One flag in a hundred actions is latency, a teleport, or a server tick hiccup.
Ten flags in ten actions is the module.

- Stand still and repeat the action 10 times. Movement and prediction checks
  should be silent; anything that still flags is packet content.
- Repeat with the client at 30 fps and at 200 fps. A flag that only appears at
  low fps is a tick-timing problem in the module. `Timer` and `NegativeTimer`
  are the exception: they compare against transaction round-trips, so they can
  fire on a lagging machine with no module involved.
- Repeat with 0 ms and with 150 ms simulated latency. A latency-dependent flag warrants checking
  ordering and stale observations. Latency alone does not establish a cause.

Write down which of the three reproduced. "Flags sometimes" is not a finding.

---

## 4. The run

### 4.1 Before touching the client

In delegated work the lead runs these checks once on the integrated tree.
Distinguish static hypotheses, local reproductions and live observations in
[known bugs](../../../docs/known-bugs.md). Record the tested version and build.

```bash
cargo fmt --all -- --check
cargo clippy --workspace --all-targets -- -D warnings
cargo test --workspace
npm --prefix ui run typecheck
```

A module that fails its unit tests is not worth a live run. The native
sequencing tests (`McInjector\run_tests.bat`) cover the tick delays that the
conformance run would otherwise be the first to exercise.

### 4.2 Server

- Paper, same Minecraft version as the client. Grim needs Java 17 or newer.
- Grim jar in `plugins/`, one clean start, then stop.
- `plugins/GrimAC/config.yml`:
  - `experimental-checks: true` for the full set.
  - `verbose.print-to-console: true` so flags land in the server log even when
    nobody is watching.
  - `alerts.print-to-console: true`, the default.
- Start again. `/grim version` should answer.

If the client is 1.8.9 and the server is modern, ViaVersion has to be on the
server, not on a proxy. Grim does not support ViaVersion on the proxy.

### 4.3 Client

- Fresh profile. A stale `%APPDATA%\Aoko` can carry a saved switch that disagrees
  with the card.
- One module at a time. Two modules that share a resource produce flags that
  belong to neither in isolation, and `packet-and-call-hygiene` already predicts
  which pairs conflict.
- Keep `logs/bridge_debug.log` (1.8.9) or `logs/bridge_261_debug.log` (modern) from
  the client directory. A module that fails to resolve a mapping usually says so
  there before it produces a wrong packet.

### 4.4 Rows, in order

A flag early makes the later rows unreadable, so run them in this order.

1. **Baseline.** Module off. Do the action by hand for 30 seconds. Any flag here
   is the server, the connection, or the client's own baseline, and has to be
   resolved before anything else counts.
2. **Enable, do nothing.** 30 seconds idle with the module on and no input. A
   flag here means the module acts when it should not.
3. **The action, 10 times.** Slow, deliberate, one at a time. Note the flag count
   after each.
4. **The action, continuously, 60 seconds.** This is where tick-delay bugs show
   up, because two transactions overlap.
5. **The action with the GUI open.** Every module that touches the hotbar or the
   hand has to no-op here.
6. **The action with a second module on.** Only for pairs the conflict matrix
   names. This is the row that catches "works alone, flags together".

Record the count from verbose, not from memory.

### 4.5 Two versions

Run the modern bridge on a modern server, and the 1.8.9 bridge on a 1.8.9 server.
The two bridges emit different packet orders because the game did, and a
conformance result from one says nothing about the other. `bridge_261.dll` only
advertises AutoTotem and Triggerbot, so those rows are `not applicable` on 1.8.9.

---

## 5. Turning a flag into a cause

Cheapest first. Most flags stop at step 2.

1. **Is it experimental?** `check_map.md` has the `Default` column. An
   experimental check firing on a default server is not a finding, because it is
   not running. Confirm `experimental-checks` is what you think it is.
2. **Is the owning module the one that was on?** The `Owner` column. A
   `BadPacketsJ` with AutoRod off is not AutoRod's problem.
3. **Does the verbose name a slot, a tick count, or a position?** That is usually
   the whole answer. `BadPacketsA slot=3` means two `C09` packets for slot 3.
4. **Is the module's tick delay intact?** `kSelectToUseTicks`,
   `kUseToRestoreTicks`, `kRestoreSettleTicks` in `auto_rod_core.h`, and the
   per-module intervals in `telemetry_schedule.h`. A delay that a refactor
   dropped is the most common cause of a new order flag.
5. **Is another module writing the same resource?** Read
   `packet-and-call-hygiene/references/conflict_matrix.md`. Shared modules enforce
   exclusive claims through `game/ownership.h` (`lc::game::Ownership`), while the
   shadow observer (`exclusive_resource_arbiter.h`) logs conflict lines where
   `ObserveExclusiveResource` is instrumented. Observation does not enforce
   ownership, so a silent log cannot exclude an uninstrumented conflict.
6. **Is the mapping right for this version?** Yarn first, then Mojmap, on modern.
   A field resolved against the wrong class produces a plausible wrong value, and
   the bridge log is where the resolve failure is.

If none of those explain it, read the check itself. That is the one place the
clone is required: read the check, not a summary of it, and describe the
condition in the report rather than quoting it.

---

## 6. What a run does not cover

- **Client-side rendering and input feel.** Grim sees packets, so a module that
  looks wrong on screen but sends correct packets passes here.
- **Server plugins.** A plugin can rewrite packets after Grim sees them or before
  the client does, and the result is a flag that no client change fixes.
- **Timing under load.** `Timer` is tied to transaction round-trips rather than
  wall-clock, so it is less sensitive to low fps than its name suggests, but a
  machine at 15 fps with a lagging server still produces a run nobody can compare
  against another. Record the fps and the server TPS with the result, or the
  numbers mean nothing.
- **Anything about a server you do not own.** See section 0.

---

## 7. Recording the result

One block per module, in the PR or the release notes.

```
module:  Auto Rod
bridge:  bridge.dll (1.8.9) / bridge_261.dll (1.21.x)
verdict: clean, experimental off
rows:    baseline pass | idle pass | x10 pass (0 flags) | 60s pass (0 flags)
         gui pass | with AutoTool on: pass, no arbiter conflict line
watch:   PacketOrderE
note:    AutoRod acquires Resource::Hotbar in game/ownership.h for the whole rod
         transaction and AutoTool yields to it, so the pair stays clean; the
         single-module rows are the ones that would catch a dropped kSelectToUseTicks
```

The last line is the useful one. A conformance run that only says "passed" is not
reproducible and does not help the next person.

### When a module fails

Report the module, the check, the stable key, the count, and which of the three
reproduction axes from section 3 matched. Do not report "Grim flags it" without
those, because that sentence is true of every module that does anything.
