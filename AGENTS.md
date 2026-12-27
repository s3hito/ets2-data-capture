# AGENTS.md — ETS2 Data Capture

## Project
A Windows DLL plugin for Euro Truck Simulator 2 that hooks the DirectX 11 renderer and the SCS Telemetry SDK to capture color frames (BMP), raw depth buffers (DP/DR `.depth.raw`) and per-snapshot telemetry (`telemetry.txt`), with an in-game ImGui overlay. The project is a degree final project and is experimental; an active architecture review recommends staging a rewrite before treating captures as calibrated training data (see [`docs/implementation-plans/rewrite-proposal.md`](docs/implementation-plans/rewrite-proposal.md)).

## Technology
- C++17 (MSVC v142 / Visual Studio 2019 toolset, Windows 10 SDK `10.0`), single x64 DLL project (`ETS2DataCapture.vcxproj`, MSBuild).
- DirectX 11 hooking via vendored `kiero/` submodule (MinHook), SCS Telemetry SDK 1.12 headers (`scs_sdk_1_12/`), Dear ImGui 1.83 WIP (`imgui/`).
- Submodules: `kiero`, `plog`, `fmt`, `date`, `readerwriterqueue`.
- No automated test suite, linter or CI configuration exists yet.

## Source of Truth
Use these documents for project context:
- [`docs/README.md`](docs/README.md) — navigation index; start here.
- [`docs/rules/agent-onboarding.md`](docs/rules/agent-onboarding.md) — canonical onboarding, commands, task routing.
- [`docs/architecture.md`](docs/architecture.md) — subsystem boundaries and flows.
- [`docs/functionality/main.md`](docs/functionality/main.md) — module index; each module links its source files.
- [`docs/reference/contracts.md`](docs/reference/contracts.md) — contract index → per-subsystem files (exports, configuration, dataset formats).
- [`docs/reference/environment-matrix.md`](docs/reference/environment-matrix.md) — host/game-dependent features and manual verification.
- [`docs/decisions/`](docs/decisions/) — accepted/proposed architectural decisions (index in `current-state.md`).
- [`docs/current-state.md`](docs/current-state.md) — snapshot of status, verification and limitations; a claim to verify.
- [`docs/roadmap.md`](docs/roadmap.md) and [`docs/implementation-plans/`](docs/implementation-plans/README.md) — phases and the active rewrite plan.
- [`docs/rules/`](docs/rules/agent-onboarding.md) — short operational rules (`gotchas.md`, `documentation.md`).
- [`README.md`](README.md) — user-facing build, install and run instructions.

Treat `docs/current-state.md` as a claim, not fact. At the start of a task run `git status` and an isolated x64 build. When documents disagree with the tree, do not silently choose one: verify, report the conflict, and fix the stale doc.

## Documentation
Documentation is part of the deliverable. A code change is not done until affected docs are updated.

| Change | Must update |
|---|---|
| New/renamed/removed export, hook binding, config key, filename token, or output-format field | `docs/reference/contracts/` (matching subsystem file) |
| New/renamed script, build command, or verification gate | `docs/rules/agent-onboarding.md` §2 + `docs/current-state.md` |
| New/renamed source module, or changed source responsibilities | `docs/functionality/main.md` + matching module map |
| Subsystem boundary, hook/capture flow, or deployment/packaging change | `docs/architecture.md` + `docs/roadmap.md` |
| Important architectural decision, or deviation from plan | new ADR in `docs/decisions/`, listed in `docs/current-state.md` |
| Build/test procedure or live-verification rule | `docs/rules/agent-onboarding.md`, `docs/reference/environment-matrix.md` |
| New trap, gate, or non-obvious workflow | `docs/rules/gotchas.md` (and/or relevant rule file) |
| Verification performed, phase status, limitations | `docs/current-state.md` (and `docs/roadmap.md` if phase status changed) |

Navigation docs — `docs/rules/agent-onboarding.md`, `docs/rules/gotchas.md`, `docs/reference/contracts.md` — are what a fresh agent reads first. A change is not documented if it is only reachable from `current-state.md`.

## After Task Completion
1. Walk the change→doc table and update every affected document.
2. Update `docs/functionality/<module>.md` when source files or responsibilities changed.
3. Update `docs/current-state.md` with what was actually verified and known limitations.
4. Record important decisions/deviations as an ADR and list it in `docs/current-state.md`.
5. Confirm the change is reachable from a navigation doc; add new traps to `docs/rules/gotchas.md`.
6. Keep docs anti-bloated: present state over chronology; split files over 300 lines into an indexed folder; never prune active contracts, defaults, invariants, traps, or ADR links.
7. Run the documentation audit (`audit_docs.py`) and an isolated x64 build; do not claim live ETS2 verification unless it actually ran.
8. Commit the changes using git.
