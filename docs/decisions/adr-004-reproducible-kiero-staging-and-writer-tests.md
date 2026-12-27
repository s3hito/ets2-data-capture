# ADR-004: Reproducible kiero staging and GPU-independent writer baseline tests

- **Status:** Accepted
- **Date:** 2026-12-27
- **Scope / Context:** M0 implementation: MSBuild staging for the pinned kiero/MinHook submodules, CPU-only writer seam and legacy-format test project.

---

## Context
The pinned `kiero` submodule ships `KIERO_INCLUDE_D3D11 0` and `KIERO_USE_MINHOOK 0`. Historically the working submodule carried an uncommitted local edit to `1/1`, so a clean recursive checkout would build a DLL whose `kiero::init` fails at runtime. `TextureBuffer.cpp` mixed D3D11 staging/Map code with the legacy BMP/DP/DR save loops, so writer output could not be tested without a GPU, and there was no automated test suite or CI workflow.

## Decision(s)
### 1. Stage pinned kiero and MinHook with a tracked patch
- `scripts/stage_kiero.ps1` reads the pinned superproject gitlink for `kiero` and the nested `minhook` gitlink, verifies the initialized submodules are at those revisions, then exports the pinned files with `git archive` into `$(IntDir)kiero_stage`. Working submodule files are ignored and never reset or modified.
- A tracked patch, [`patches/kiero-enable-d3d11-minhook.patch`](../../patches/kiero-enable-d3d11-minhook.patch), is applied with strict `git apply --check` / `git apply` so unexpected input or context mismatch fails the build. The staged `kiero.h` is asserted to define both flags as `1`.
- `ETS2DataCapture.vcxproj` includes the staged tree for plugin headers (`#include "kiero.h"`) and compiles staged `kiero.cpp`/MinHook sources; the `StageKiero` target runs before `ClCompile` and cleans the staging tree on every build.
- `scripts/build.ps1` runs deployment-disabled isolated Debug/Release x64 builds, captures `/showIncludes` (via `CL=/showIncludes`), proves every included `kiero.h`/`MinHook.h` came from the staged tree, verifies the staged flags, checks deployment paths stayed absent and verifies the kiero submodule working tree did not change.

### 2. Keep a CPU-only writer seam without changing legacy bytes
- The three legacy save routines and packed headers moved into [`capture_writers.h`](../../capture_writers.h) / [`capture_writers.cpp`](../../capture_writers.cpp), with no D3D11 dependency. `TextureBuffer` remains the thin staging/Map adapter.
- The loops intentionally preserve legacy behavior for M0 (including ignored `RowPitch`, BMP padding/header quirks and DR extrema initialization); M1 will replace the internals behind the same CPU-only boundary.

### 3. Add a CPU-only x64 test target and independent reader
- `tests/CaptureWriterTests.vcxproj` is part of `ETS2DataCapture.sln` (x64 Debug/Release, no GPU, no D3D link requirement).
- `tests/independent_reader.h/.cpp` decodes legacy files with explicit little-endian byte offsets and no production structs or row helpers; it reports declared and actual file/payload lengths separately.
- `tests/generate_legacy_goldens.py` produces independent tight-row goldens for widths 3, 4 and 1919 under `tests/fixtures/legacy/`; real recordings are never copied into Git.
- Historical legacy byte expectations are separate from correctness assertions. Known defects (pitch drift, BMP size/padding, DR extrema, session-12 inverted profile) are `XFAIL` expected failures; an unexpected pass fails CI. Missing optional session 12 fixture is a reported skip.

### 4. Add Windows CI and tracked verification helper
- `.github/workflows/ci.yml` runs Debug/Release x64 on `windows-2022` from a recursive checkout, builds twice per configuration, runs the test target with deployment disabled, checks vendor submodules and uploads logs.
- Local/canonical commands are `scripts/build.ps1` and `scripts/test.ps1`.

## Consequences
- Clean recursive checkouts build with effective `KIERO_INCLUDE_D3D11=1` / `KIERO_USE_MINHOOK=1` without any manual submodule edit; pre-existing local submodule edits are preserved but ignored by the build.
- Build logs with `/showIncludes` are large and belong in artifacts/temp, not tracked docs.
- M1 must flip the documented `XFAIL` tests to passing assertions while keeping legacy reader fixtures and goldens; live ETS2/GPU validation remains separate and unverified.
