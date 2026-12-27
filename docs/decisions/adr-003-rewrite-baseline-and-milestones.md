# ADR-003: Freeze the legacy baseline and fix the writer/ownership before live validation

- **Status:** Proposed
- **Date:** 2026-12-27
- **Scope / Context:** Repository-wide rewrite and dataset-validation strategy documented in [`../implementation-plans/rewrite-proposal.md`](../implementation-plans/rewrite-proposal.md).

---

## Context
The architecture review at working tree `a3b7ff4` found that the current DLL can emit plausible color/depth/telemetry files without proving that color and depth describe the same view, that depth represents distance, that row layout/pitch is correct, or that snapshots are published atomically. Observed legacy recordings (sessions 7–12) show DP rows inverted relative to BMP and a telemetry serializer that drops pitch. Review scope excluded a live ETS2 session, GPU trace and DR sample, so runtime acceptance remains open.

## Decision(s)
### 1. Adopt staged milestones M0–M4 in the active plan
- **M0** — reproduce and freeze the baseline: repeatable deployment-disabled x64 build, reproducible kiero flags handling, GPU-independent test target and independent file reader with golden legacy BMP/DP/DR fixtures.
- **M1** — correct the writer without changing what the hook selects: explicit format/dimensions/pitch/orientation, preserve legacy encodings, versioned session sidecar, independent decode checks.
- **M2** → **M4** — ownership/durability/manifest fixes, live source validation/calibration, then modularization/packaging/tooling.
- Keep the existing DLL exports, MSBuild x64 and C++17 for M0–M1; disable post-build deployment for builds/tests; leave game install, original recordings and sibling viewer untouched during M0–M1.

### 2. Pause training-data collection until the checks pass (recommendation pending acceptance)
- Treat current outputs as legacy/unverified for metric supervised training until M1/M3 exit checks and a fresh in-game pair pass.
- Preserve legacy readers/import profiles for existing recordings and record orientation/calibration per producer revision.

## Consequences
- Future work is scheduled around testable writer/ownership milestones rather than ad-hoc feature changes; documentation and contracts remain the legacy baseline until each milestone lands.
- Requires new files/scripts (test target, fixture generator, sidecar/manifest schema) and docs updates at each milestone.
- Only static review, compile/link checks and read-only historical recording analysis back this decision so far; no live ETS2/GPU validation has been performed for this ADR.
