---
name: release-verification
description: >-
  Execution runbook for validating builds and publishing an Aoko GitHub release.
  Use when preparing a release, validating pull requests, or verifying pipeline builds.
---

# Release & Build Verification

Run from the repository root. Close Minecraft and any running `Aoko.exe` first so
files are not locked.

---

## 1. Default gate (PRs and everyday verification)

```
[cargo fmt] ──> [cargo clippy] ──> [cargo test] ──> [ui gates] ──> [ipc contract]
```

```bash
cargo fmt --all -- --check
cargo clippy --workspace --all-targets -- -D warnings
cargo test --workspace
npm --prefix ui run typecheck && npm --prefix ui run build && npm --prefix ui run test:contract
cargo test -p aoko-tauri --test ipc_contract
```

Everyday PRs stop at the gates above; do not package a release.

---

## 2. Publish a release

The working path is the workflow: **Actions → package windows**
(`.github/workflows/package-windows.yml`), run with the tag to attach the zip to.
It builds the bridges, the window and the host, then stages and zips through
`scripts/package-windows.mjs`. `release.yml` stops before publishing on purpose:
publishing waits on the live Windows smoke gate in `docs/rust/WINDOWS_SMOKE.md`.

- Manual: **Actions → package windows**, run with the tag.
- Releases go out from clean `main`; betas from `dev` (tag `v<version>-beta`).
- Do not merge or push `main` unless the user explicitly asked.

### Release notes style

Write the diff from the previous release, not a changelog of every commit.

- 4–6 bullets, one line each. No headings, tables, paragraphs, or emoji.
- New modules go in one explicit `New modules:` bullet. Do not bury them under a tab name or describe them as "native support".
- Do not list fixes for features that first ship in this same release. If the previous release never had the feature, its bug fixes are not user-facing.
- Mention internal rendering/UI work when users will notice it: HUD refresh, shared renderer, font, layout, driver risk, safe mode.
- Merge related items into one bullet instead of listing every commit.
- Describe what changed for the user, not commit titles or internal symbols.
- Beta builds: note that the new modules are not thoroughly tested.
- No marketing language. Plain, factual wording.
- End with a single `**Full Changelog**: https://github.com/naczo5/aoko-client/compare/<previous>...<tag>` line.

The published zip is enough. The Scoop manifest updates on release publish
(`scoop.yml` listens for the `published` event); docs deploy on push. Do not run
bucket/manifest scripts as part of the release.

---

## 3. Checklist

- [ ] `cargo fmt --all -- --check` exits 0
- [ ] `cargo clippy --workspace --all-targets -- -D warnings` passes
- [ ] `cargo test --workspace` passes (includes the IPC contract)
- [ ] `npm --prefix ui run typecheck` / `build` / `test:contract` pass
- [ ] Native bridge harness exits 0: `McInjector\run_tests.bat`
- [ ] Shipping: the tagged `package windows` workflow run
- [ ] Release body: short bullet list in the existing style, with Full Changelog last
- [ ] No locked `Aoko.exe` / Minecraft holding the files
