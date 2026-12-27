# Roadmap

Current plugin baseline is functional as a legacy capture prototype; the active work is the staged rewrite and validation plan from the architecture review. Authoritative status and limitations live in [`current-state.md`](current-state.md).

> Active plan: [`implementation-plans/README.md`](implementation-plans/README.md)
> Completed plans archive: none yet.
> Decisions: [`decisions/`](decisions/) (index in `current-state.md`).

### Baseline — experimental capture plugin
- [x] **Complete (legacy baseline through `a3b7ff4`).** SCS SDK exports, kiero/MinHook DX11 hooks, ImGui pause overlay, async snapshot writer (BMP + DP/DR depth + `telemetry.txt`), config/filename templates, logging. [ADR-001](decisions/adr-001-dx11-vtable-hooks-via-kiero-minhook.md), [ADR-002](decisions/adr-002-depth-source-preference-and-fallback.md).
- Existing recordings were audited read-only in the rewrite review; DP orientation mismatch relative to BMP was observed and drive/deployment hardening is outstanding.

### Rewrite — freeze, correct writer, validate sources (active)
- [x] **M0 — reproduce and freeze the baseline.** Deployment-disabled Debug/Release x64 build helper, staged pinned kiero/MinHook + tracked patch with include-trace/flag/export checks, CPU-only test project, independent reader + frozen legacy reader fixtures, retained evidence logs; hosted CI run [`52158475772`](https://github.com/s3hito/ets2-data-capture/actions/runs/52158475772) passed Debug+Release twice each on recursive checkout (fork due upstream READ-only permission); see [M0 evidence](implementation-plans/m0-evidence.md) and [ADR-004](decisions/adr-004-reproducible-kiero-staging-and-writer-tests.md).
- [ ] **M1 — correct the writer without changing what the hook selects (offline + review follow-ups complete; fresh live pair open).** Validated boundary/view descriptors/resolved subresource/pitch/orientation/error codes, corrected BMP/DP/DR encodings, orientation config + `orientation_confirmation`, schema-v2 `writer-session.json` with validated reopen/refuse-existing, duplicate-id rejection, incremental append and marked/unmarked import policy, `writeSnapshotOutputs` failure propagation, safe TextureBuffer failure detection, premature-log/UAF cleanup, `TakeScreenshot1` removal, WARP adapter integration tests; see [M1 evidence](implementation-plans/m1-evidence.md) and [ADR-005](decisions/adr-005-writer-input-boundary-sidecar-and-orientation-profiles.md). Fresh in-game pair/sidecar and DR validation remain pending (M3).
- [ ] **M2 — ownership and durability.** Readback/lifecycle/queue/telemetry/write-failure fixes and per-frame manifest for all-or-nothing publication.
- [ ] **M3 — validate sources in game.** Diagnostic/calibration passes for DP and DR independently; unknown sources diagnostic-only.
- [ ] **M4 — modularization and packaging.** Runtime split (`Plugin` / `HookBindings` / `TelemetrySampler` / `Overlay` / `CaptureSession` / `DatasetWriter`), dataset tools, UX and cleanup.
- [ ] **Follow-on dataset/training work.** Quarantine/import profiles for existing recordings, viewer fixes (sibling `ets2-dataset-viewer` repo), and training eligibility rules; details in the active plan.

Decisions: [ADR-003](decisions/adr-003-rewrite-baseline-and-milestones.md) (status Proposed for overall rewrite), [ADR-004](decisions/adr-004-reproducible-kiero-staging-and-writer-tests.md) (Accepted for M0 build/test approach), [ADR-005](decisions/adr-005-writer-input-boundary-sidecar-and-orientation-profiles.md) (Accepted for M1 writer/sidecar/import approach).
