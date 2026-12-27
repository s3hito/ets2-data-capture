# Current State — ETS2 Data Capture

> **Ground-Truth Baseline:** Legacy capture plugin baseline at `a3b7ff4` plus M0/M1 changes (`b6365a8`, `c06fdb5`, `fb01257`, `f8c266b`, `e4e0e7a`, plus evidence commit) compiles for Windows x64 (Debug/Release) with staged pinned kiero/MinHook patch, export-checked DLL, CPU writer suite and D3D11 WARP adapter integration suite. M0 complete including hosted CI; M1 offline + review follow-ups complete, fresh live pair/sidecar and live ETS2 behavior not verified; M2–M4 pending.
> **Last Verification:** 2026-12-27 — local isolated `scripts/build.ps1` `Release|x64`/`Debug|x64` and `scripts/test.ps1` passed (`CaptureWriterTests` `passed=58 skipped=0 failed=0` with session 12 fixture, `56/2/0` absent; `AdapterIntegrationTests` `passed=4 skipped=0 failed=0`; exports exactly two SCS exports); hosted GitHub Actions run [`52161786304`](https://github.com/s3hito/ets2-data-capture/actions/runs/52161786304) passed both Debug/Release on `e4e0e7a` (CPU 56/2/0 + adapter 4/0/0, artifacts uploaded); documentation audit passed (0 errors, 0 warnings). Live ETS2 run not performed (installation present but not modified).
> *This file is a claim. Verify with `git status` + an isolated x64 build/tests before planning.*

---

## 1. Status Summary

M0 offline implementation is in place: deployment-disabled build helper, pinned kiero/MinHook staging + patch, compiler include-trace/flag checks, export comparison, CPU-only x64 test project, independent legacy reader fixtures and accessible evidence logs. M1 offline implementation plus review follow-ups (rounds 1 and 2) are in place: validated CPU writer boundary, actual RTV/DSV descriptor inspection with resolved subresource and mip/array/MS rejection, corrected BMP/DP/DR encodings, orientation config with `orientation_confirmation` distinction, versioned schema-v2 `writer-session.json` sidecar with validated reopen/refuse-existing behavior, duplicate-snapshot rejection, incremental same-profile append, marked/unmarked import policy, `writeSnapshotOutputs` failure reporting, safe `TextureBuffer` failure detection, removal of premature success logs and `TakeScreenshot1()`, and D3D11 WARP adapter integration tests. M2–M4 remain pending; fresh in-game validation and hosted CI on round-2 commit are open. M0+M1 landed together in `b6365a8` (documented deviation; history not rewritten); review follow-ups are separate commits (`c06fdb5`, `fb01257`, `f8c266b`, and round-2 commit).

- [x] **Legacy baseline (through `a3b7ff4`)** — SCS SDK exports, kiero/MinHook DX11 hooks, capture controller, BMP/DP/DR writers, `telemetry.txt`, ImGui pause overlay, config/filename templates, logging. [ADR-001](decisions/adr-001-dx11-vtable-hooks-via-kiero-minhook.md), [ADR-002](decisions/adr-002-depth-source-preference-and-fallback.md).
- [x] **Rewrite M0 — baseline and reproducibility** — staged kiero/MinHook patch, deployment-disabled build helper, include-trace/flag/export checks, CPU-only test project, independent legacy reader fixtures; hosted CI run [`52158475772`](https://github.com/s3hito/ets2-data-capture/actions/runs/52158475772) passed Debug+Release x64 twice each on recursive checkout with evidence artifacts; retained logs in [`implementation-plans/evidence/`](implementation-plans/evidence/). See [M0 evidence](implementation-plans/m0-evidence.md), [ADR-004](decisions/adr-004-reproducible-kiero-staging-and-writer-tests.md). Upstream push blocked by READ permission; commits live locally/on fork `s3hito/ets2-data-capture`.
- [ ] **Rewrite M1 — writer correctness (offline + review follow-ups complete; live pair open)** — validated boundary/view descriptor/resolved subresource rejection, corrected BMP/DP/DR, orientation config + `orientation_confirmation`, schema-v2 `writer-session.json` with validated reopen/refusal, duplicate-id rejection, incremental append/benchmark and import policy, `writeSnapshotOutputs` failure propagation, safe TextureBuffer failure detection, premature-log/UAF cleanup, `TakeScreenshot1` removed, WARP adapter integration tests (`e4e0e7a`); [M1 evidence](implementation-plans/m1-evidence.md), [ADR-005](decisions/adr-005-writer-input-boundary-sidecar-and-orientation-profiles.md). Fresh in-game pair/sidecar and independent DR validation pending (M3; ETS2 installed but not launched/modified).
- [ ] **Rewrite M2–M4** — ownership/durability/manifest, live source validation, modularization/packaging/tooling remain pending. Plan: [`implementation-plans/README.md`](implementation-plans/README.md). Decision: [ADR-003](decisions/adr-003-rewrite-baseline-and-milestones.md) (Proposed).
- [ ] **Dataset quarantine/import tooling** — profile-specific orientation correction for legacy recordings, viewer fixes in separate sibling repo, training eligibility rules (follow-on to M4, see active plan); M1 adds the `resolveImportProfile` marked/unmarked policy used by tests.

> Milestone detail belongs in ADRs and the active plan; per-module maps live under [`functionality/`](functionality/main.md).

---

## 2. Solution Layout
```text
ETS2DataCapture.sln / .vcxproj   x64 DLL project (MSBuild, MSVC v142, C++17) + StageKiero target
tests/CaptureWriterTests.vcxproj CPU-only x64 writer/sidecar tests (part of solution)
tests/AdapterIntegrationTests.vcxproj D3D11 WARP software adapter integration tests (part of solution)
PropertySheet.props              include paths + post-build deploy to game plugins folders
scripts/build.ps1                isolated deployment-disabled build + include-trace/flag checks
scripts/stage_kiero.ps1          pinned kiero + MinHook git archive staging + strict patch apply
scripts/test.ps1                 build/run CaptureWriterTests with optional session 12 dir
patches/kiero-enable-d3d11-minhook.patch   tracked flags patch (effective 1/1)
dllmain.cpp / .def               SCS scs_telemetry_init/shutdown exports, config/log bootstrap
ets2dc_dx11hook.h/.cpp           staged kiero init/shutdown, D3D11 vtable trampolines
ETS2Hook.h/.cpp                  hook owner: capture state machine, textures/views, input, ImGui, worker, naming (TakeScreenshot1 removed)
TextureBuffer.h/.cpp             D3D11 staging texture capture adapter (CapturedView + orientation -> CPU codecs)
dx11_view_layout.h/.cpp          pure RTV/DSV descriptor -> format/dimension/mip/slice/array/subresource mapping
capture_writers.h/.cpp, half.hpp CPU-only validated BMP/DP/DR codecs + metadata/error results (no D3D)
session_metadata.h/.cpp          writer-session.json sidecar profiles/loader + writeSnapshotOutputs + import resolver (no D3D)
tests/*                          M1 writer/view/sidecar/failure/import tests, independent legacy reader, frozen fixtures, generator
docs/implementation-plans/evidence/  retained local build/exports/test logs (m0-*.log)
ets2dc_telemetry.h/.cpp          SCS events/channels + global telemetry state + stream operators
TelemetryFile.h/.cpp             telemetry.txt writer (flushed per snapshot)
ets2dc_imgui.h/.cpp              AppSettings overlay + AppLog ImGui appender
config.h/.cpp, utils.h/.cpp      Key=Value config, folders, filename tokens, diagnostics
globals.h                        shared include umbrella (cycles with TextureBuffer.h)
discarded-code.cpp, pch.*, framework.h, Color.h, log.h   excluded/unused legacy files
imgui/, scs_sdk_1_12/            vendored (not submodules; SDK not compiled)
kiero/ (nested minhook), plog/, fmt/, date/, readerwriterqueue/   git submodules
.github/workflows/ci.yml         Windows CI (Debug/Release x64, recursive checkout, tests, logs)
docs/                            layered agent documentation (this tree)
x64/                             gitignored build output
```

---

## 3. Accepted Architectural Decisions ([`docs/decisions/`](decisions/))
- **ADR-001 (Accepted):** Hook D3D11 vtable via kiero + MinHook; bind Present(8), CreateTexture2D(23), Draw(74), ClearRenderTargetView(111), ClearDepthStencilView(114); effective `KIERO_INCLUDE_D3D11 1` / `KIERO_USE_MINHOOK 1` supplied by staged pinned patch (ADR-004). [`adr-001`](decisions/adr-001-dx11-vtable-hooks-via-kiero-minhook.md)
- **ADR-002 (Accepted):** Prefer `R16G16B16A16_FLOAT` real-depth clear candidate, fall back to depth-stencil DSV; track color/depth resources independently; `depthTextureIsRealDepth` picks DR vs DP writer. [`adr-002`](decisions/adr-002-depth-source-preference-and-fallback.md)
- **ADR-003 (Proposed):** Freeze legacy compatibility and fix writer/ownership before live validation; staged milestones M0–M4; pause training-data collection until checks pass. [`adr-003`](decisions/adr-003-rewrite-baseline-and-milestones.md)
- **ADR-004 (Accepted):** Reproducible kiero/MinHook staging from pinned git archive + tracked patch with include-trace/flag checks; CPU-only `capture_writers` seam, CPU-only x64 test project, independent reader/goldens, defect `XFAIL`s (M0). [`adr-004`](decisions/adr-004-reproducible-kiero-staging-and-writer-tests.md)
- **ADR-005 (Accepted):** M1 explicit validated writer input boundary/error codes, orientation config defaults (`ColorOrientation=top-down`, `DpOrientation=bottom-up`, `DrOrientation=unknown`), corrected legacy encodings, versioned `writer-session.json` profile records and marked/unmarked import policy. [`adr-005`](decisions/adr-005-writer-input-boundary-sidecar-and-orientation-profiles.md)

---

## 4. Active Known Limitations & Environmental Notes
**Platform / environment**
- Windows x64 + ETS2 64-bit running the DirectX 11 renderer only; no headless capture path. GPU-independent x64 tests (`tests/CaptureWriterTests.vcxproj`) and Windows CI workflow (`.github/workflows/ci.yml`) exist; no linter. Live verification requires game + GPU (see [`reference/environment-matrix.md`](reference/environment-matrix.md)).
- Build requires MSVC v142 toolset (verified with VS 18/2026 Community 18.10.12224.181 + v142 14.29.30133 / `cl.exe` 19.29.30159 and Windows SDK 10.0.26100.0) and initialized recursive submodules (`kiero/minhook` included). `Win32` configurations are broken (missing `Source.def`, x64 lib paths).
- Pre-existing baseline working differences remain: `ETS2DataCapture.vcxproj` adds `stdcpp17`/`stdc17` to `Debug|x64` (needed for Debug build) and dirty `kiero/kiero.h` flags `1/1` (hidden by `ignore = dirty`). M0 staging ignores the dirty submodule and builds from pinned `git archive` + patch without resetting it.
- `.gitmodules` lists `tools/dataset-viewer` (SSH URL) but there is no matching gitlink or directory in this repo; plugin build does not use it.
- No live ETS2 run, GPU trace or DR sample was verified during this pass; historical DP orientation findings come from read-only analysis and the read-only session 12 frame 2 test.

**Open limitations (current code; details in active plan P0/P1 / [M1 evidence](implementation-plans/m1-evidence.md))**
- **Writer/layout fixed offline in M1 + follow-ups:** validated input boundary (pitch/dimensions/formats/view dimension/mip level/array slice+size/resolved subresource/MSAA/span/error codes), actual RTV/DSV descriptor inspection (`dx11_view_layout.*`) rejecting non-`Texture2D`/mip>0/array slices, corrected BMP padding/header, RGBA8/BGRA8 conversion, DP D24 validation/stencil strip, DR finite extrema/invalid counts/no-finite rejection, orientation row transform and sidecar metadata; TextureBuffer constructor shadowing fixed (type/valid correctly set on staging/map failure, staging texture released), obsolete commented type-detection removed, WARP adapter integration covers staging->worker->filesystem plus injected failures. Remaining: `TextureBuffer` still never calls `Unmap`; extensions hardcoded (`.bmp`/`.depth.raw`); legacy historical recordings remain malformed/inverted and require explicit import profiles; DR orientation defaults `unknown`/unverified until live validation; `validation_status: verified` means offline codec validation while `orientation_confirmation: configured` records that live orientation is not independently confirmed.
- **Sidecar/import (M1) limitations:** schema v2 `writer-session.json`; existing valid sidecars are loaded/validated on reopen and malformed/old/incompatible metadata is refused without truncation; duplicate snapshot ids rejected; same-profile snapshots append incrementally (300 snapshots ~1.6s local Debug/Release, 10s guard; profile changes still rewrite full JSON and all records stay in memory). Sidecar is written before output files; `writeSnapshotOutputs` reports sidecar/color/depth failures accurately and `ETS2Hook::saveBuffer` logs failed snapshot stage/stream/code/message; cross-file atomic commit/recovery remains M2 (a later image/depth write failure can leave a sidecar entry without its file). `TakeScreenshot2` no longer logs premature success or touches data after enqueue/delete; `TakeScreenshot1()` removed. Fresh in-game pair/sidecar not inspected yet.
- **Source selection:** heuristic float-target/depth-stencil selection lacks frame/pass/viewport/format validation; retained resources can change before capture; DSV fallback may not match float-depth semantics; DR path not live-validated; M1 only records selected RTV/DSV view formats.
- **Ownership/durability:** detached worker + unconditional device/context release + shutdown ordering hazards (use-after-free/dangling global); queue is initial-capacity-only with ignored `enqueue`; counters advance before successful writes; telemetry flushed on render thread before images, no atomic dataset/manifest; short writes unchecked in legacy writers now checked by codecs but cross-file commit pending M2.
- **Telemetry/config:** orientation serializer writes `heading;heading;roll` (pitch lost); `world_placement` requested as `fplacement` vs SDK `dplacement`; default `wofstream` precision/timing unverified; `SecondsBetweenCaptures` and `ImagefileFormat` inert; config/overlay fallback defaults disagree (`config.h` 10 FPS vs `AppSettings` 2; log fallback `"error"` vs `"debug"`); any settings change can restart capture session; unchecked numeric config parsing/unknown log level.
- **UI lifecycle:** overlay renders only while paused; shutdown before first `Present` is unsafe; config path/unknown-level crash risks; unused legacy files still tracked.
- **Build/CI:** GitHub-hosted Actions workflow has not executed yet; local clean-copy equivalent passed. `scripts/build.ps1` logs are large due to `/showIncludes`; `MSB8029` remains benign for temp dirs.

**Documentation drift fixed in docs**
- Old README claimed BMP screenshots of the swap-chain back buffer (active path grabs the last bound Draw render target), telemetry orientation `heading;pitch;roll` (actual serializer emits `heading;heading;roll`), a bounded queue of 100 (initial capacity only; can allocate), kiero init blocking until success (logs failure and returns without hooks), and a manual kiero submodule edit requirement (now staged pinned patch). Corrected in [`../README.md`](../README.md), contracts and rules; M1 updated writer formats, orientation config keys, sidecar/import contracts; legacy details live in `docs/functionality/`, `docs/reference/`, `docs/rules/`.

**Verification log**
- `2026-12-27` baseline (before M0 edits): isolated `Release|x64` and `Debug|x64` MSBuild cmds with temp OutDir/IntDir + absent deploy paths → exit 0, `MSB8029` only; `dumpbin /EXPORTS` showed exactly `scs_telemetry_init`/`scs_telemetry_shutdown`.
- `2026-12-27` `scripts/build.ps1 -Configuration Release|Debug`: exit 0 from fresh and repeated work dirs; staged kiero `35d4e4f...` + MinHook `8fda4f5...`; effective flags `1/1`; `/showIncludes` trace verified only staged `kiero.h`/`MinHook.h`; deployment paths absent; kiero submodule status unchanged.
- `2026-12-27` negative checks: disposable patch with `KIERO_USE_MINHOOK 0` failed flag assertion (exit 1); changed-context patch failed `git apply --check` (exit 1).
- `2026-12-27` M0 `scripts/test.ps1 -Configuration Debug|Release`: exit 0 both; M0 snapshot counts `passed=15 known_defects=9 skipped=0 failed=0` / `passed=14 known_defects=8 skipped=2 failed=0` (superseded by M1 tests below). Session 12 frame 2 read-only edge overlap: stored `6.7327%`, reversed `73.1202%`.
- `2026-12-27` M1 `scripts/build.ps1 -Configuration Release|Debug`: exit 0 both; new `capture_writers.cpp`/`session_metadata.cpp`/adapter compiled; include trace/flags/deployment/submodule checks pass.
- `2026-12-27` M1 `scripts/test.ps1 -Configuration Release|Debug`: exit 0 both; session 12 fixture present → `passed=51 skipped=0 failed=0`; fixture absent → `passed=49 skipped=2 failed=0`; legacy reader fixtures retained; sidecar profile-change/rollback and marked/unmarked import tests pass; session 12 frame 2 edge overlap stored `6.7327%` / reversed `73.1202%`. New Release DLL `dumpbin /EXPORTS`: still exactly `scs_telemetry_init`/`scs_telemetry_shutdown`.
- `2026-12-27` review follow-up: view descriptor/resolved-subresource fix, `writeSnapshotOutputs` failure propagation, `TakeScreenshot1` removal, `scripts/check_exports.ps1` + test/build evidence logs. Local `scripts/build.ps1` Release|Debug exit 0 with export comparison PASS; `scripts/test.ps1` Release|Debug exit 0 both `passed=54 skipped=0 failed=0` (fixture present) / `passed=52 skipped=2 failed=0` (fixture absent); evidence logs under [`implementation-plans/evidence/`](implementation-plans/evidence/); documentation audit **exit 0**, `0 error(s), 0 warning(s)`.
- `2026-12-27` GitHub-hosted CI run [`52158475772`](https://github.com/s3hito/ets2-data-capture/actions/runs/52158475772) (fork `s3hito/ets2-data-capture`, head `fb01257`; upstream push denied READ-only): **success** `windows-x64 (Debug)` and `windows-x64 (Release)` — recursive clean checkout, MSBuild v142, two isolated builds each, build-claim confirmation (flags `1/1`, staged include trace, exact exports, deployment disabled/no vendor diff), tests `passed=52 skipped=2 failed=0` both configs, submodules/worktree unchanged, artifacts `evidence-Debug`/`evidence-Release` uploaded. First run `52158285508` failed at staging `Expand-Archive`; fixed in `fb01257` with `ZipFile` extraction + `runner.temp` artifact path. Downloaded CI logs retained in [`implementation-plans/evidence/`](implementation-plans/evidence/) (`m0-ci-52158475772-*.log`).
- `2026-12-27` follow-up round 2 local verification: `scripts/build.ps1` Release/Debug exit 0 with export PASS; `scripts/test.ps1` Release/Debug exit 0 — `CaptureWriterTests` `passed=58 skipped=0 failed=0` (fixture present) / `56 skipped=2` (absent), `AdapterIntegrationTests` `passed=4 skipped=0 failed=0` (D3D11 WARP software device); sidecar 300-snapshot benchmark ~1.62s Release/~1.67s Debug; documentation audit **exit 0**, `0 error(s), 0 warning(s)`.
- `2026-12-27` GitHub-hosted CI run [`52161786304`](https://github.com/s3hito/ets2-data-capture/actions/runs/52161786304) on head `e4e0e7a` (fork `s3hito/ets2-data-capture`; upstream push READ-only): **success** Debug+Release x64 — recursive clean checkout, two isolated builds each, claim confirmation, CPU tests `56/2/0` missing-fixture + WARP adapter `4/0/0`, submodules/worktree unchanged, artifacts uploaded; downloaded logs retained in [`implementation-plans/evidence/`](implementation-plans/evidence/) (`m0-ci-52161786304-*`, `m1-ci-52161786304-adapter-tests-*`).
- `2026-12-27` clean-copy recursive-checkout simulation (temp copy without `x64`/`.vs`, submodule reset to pinned `0/0` in the disposable copy): Release+Debug builds twice each and Release tests with missing fixture → exit 0; kiero/minhook status clean after build.
- `2026-12-27` new Release DLL `dumpbin /EXPORTS`: still exactly `scs_telemetry_init`/`scs_telemetry_shutdown`.
- `2026-12-27` documentation audit (`python "C:\Users\hiro\.agents\skills\document-repo\scripts\audit_docs.py" --root .`): **exit 0**, `0 error(s), 0 warning(s)`.
- Live ETS2 capture/shutdown/DR validation: **not run** (no game/GPU runtime verification in this environment).
