# ETS2 Data Capture Documentation Index

Start here, then load only the documents a task actually needs. `docs/current-state.md` is a
**claim to verify** (`git status` + an isolated x64 MSBuild), not ground truth.

| If you need to… | Read |
|---|---|
| Build, install or run the plugin as a user | [`../README.md`](../README.md) |
| Get productive fast, learn the module graph, commands and where code goes | [`rules/agent-onboarding.md`](rules/agent-onboarding.md) |
| Know exact exports, hook bindings, config keys, or on-disk dataset formats | [`reference/contracts.md`](reference/contracts.md) |
| Know host/game-dependent behavior and manual verification | [`reference/environment-matrix.md`](reference/environment-matrix.md) |
| Avoid traps that break the build, data or runtime | [`rules/gotchas.md`](rules/gotchas.md) |
| Find which source file does what | [`functionality/main.md`](functionality/main.md) (then one module) |
| Understand architecture boundaries and runtime flow | [`architecture.md`](architecture.md) |
| Know current status, verification results and limitations | [`current-state.md`](current-state.md) + [`roadmap.md`](roadmap.md) |
| Understand why a design decision was made | [`decisions/`](decisions/) (ADR index in `current-state.md`) |
| Work on the active rewrite/validation plan | [`implementation-plans/README.md`](implementation-plans/README.md) |

## Working rules (short)
- [`rules/agent-onboarding.md`](rules/agent-onboarding.md) — onboarding, canonical commands, task routing, conventions
- [`rules/gotchas.md`](rules/gotchas.md) — build/data/lifecycle traps (read before changing capture or formats)
- [`rules/documentation.md`](rules/documentation.md) — change→doc table, Definition of Done, freshness checks

## Freshness
- **Authoritative / keep in sync:** `architecture.md`, `roadmap.md`, `decisions/`, `rules/*.md`.
- **Descriptive, may lag behind code (verify against the tree):** `functionality/*.md`, `reference/contracts/*.md`, `reference/environment-matrix.md`.
- **Snapshot, must be re-verified:** `current-state.md` (includes the ADR index and verification date).
- **Historical narrative:** `docs/implementation-plans/rewrite-proposal.md` is a point-in-time review with an active milestone plan; re-check its evidence against the tree before acting.
