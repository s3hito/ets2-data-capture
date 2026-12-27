# Agent Onboarding — ETS2 Data Capture

Single canonical guide for conventions, navigation, commands and task routing. Read this first if you
are a fresh agent. For exact contracts see [`../reference/contracts.md`](../reference/contracts.md);
for traps see [`gotchas.md`](gotchas.md); for host-dependent verification see
[`../reference/environment-matrix.md`](../reference/environment-matrix.md).

## 1. Establish ground truth before planning
Do not plan from `docs/current-state.md` alone — it can be stale. At the start of a task:
```powershell
git status
git submodule status --recursive
```
Then run an isolated, deployment-disabled x64 build (`scripts/build.ps1`, see below). GPU-independent tests live
in `tests/CaptureWriterTests.vcxproj`; runtime verification still requires ETS2 on a DX11-capable Windows host with
a GPU (manual, see environment matrix).

If docs disagree with the tree, verify with the build/tests (or a live run where available), report the conflict,
and fix the stale doc.

## 2. Canonical commands
Run from the repo root in PowerShell.

| Purpose | Command |
|---|---|
| Init submodules | `git submodule update --init --recursive` |
| Build Release\|x64 (isolated, no game deployment) | `powershell -ExecutionPolicy Bypass -File scripts/build.ps1 -Configuration Release` |
| Build Debug\|x64 (isolated, no game deployment) | `powershell -ExecutionPolicy Bypass -File scripts/build.ps1 -Configuration Debug` |
| Raw MSBuild equivalent | `msbuild ETS2DataCapture.sln /p:Configuration=Release /p:Platform=x64 /p:OutDir=<isolated-out>\ /p:IntDir=<isolated-int>\ /p:ETS_STEAM_PROGRAM_FOLDER=<nonexistent> /p:ETS_PROGRAM_FOLDER=<nonexistent>` (staging is an MSBuild target) |
| GPU-independent tests | `powershell -ExecutionPolicy Bypass -File scripts/test.ps1 -Configuration Debug` (optional `-Session12Dir <dir>` read-only; writes `tests-<Configuration>.log`) |
| DLL export comparison | `powershell -ExecutionPolicy Bypass -File scripts/check_exports.ps1 -DllPath <dll> -OutputPath <log>` (also run by `scripts/build.ps1`) |
| Regenerate legacy goldens | `python tests/generate_legacy_goldens.py` |
| Real build/install | Open `ETS2DataCapture.sln` in Visual Studio (v142), pick `Release\|x64`, Build — see [`../../README.md`](../../README.md) |
| Doc audit | `python "<document-repo skill dir>/scripts/audit_docs.py" --root .` |
| Lint/format | None configured |
| Automated tests | `CaptureWriterTests` (CPU-only x64 Debug/Release; M1 writer matrix, view descriptor/unsupported-view rejection, bounds/error codes, sidecar reopen/refuse/duplicate/incremental benchmark, failure propagation/import, optional session 12) + `AdapterIntegrationTests` (D3D11 WARP software device; real `TextureBuffer` staging, staging/map failure injection, worker/filesystem/sidecar integration); live ETS2 remains manual |

Strictness / environment facts:
- **Toolset v142** (VS 2019, MSVC 14.29) and Windows 10 SDK `10.0`; C++17 for `Debug|x64` and `Release|x64`.
  A newer Visual Studio with the v142 toolset component works (`x64` only in practice).
- **Only x64 is supported.** `Win32` configurations reference a missing `Source.def` and x64 library paths; do not use them.
- **Deployment is a post-build event.** If `ETS_STEAM_PROGRAM_FOLDER` / `ETS_PROGRAM_FOLDER` exist on disk, the DLL
  is copied into their `plugins` folder. `scripts/build.ps1` overrides both to absent paths under its work directory; for raw MSBuild override them manually.
- **Kiero flags:** pinned kiero/MinHook defaults are `KIERO_INCLUDE_D3D11 0` / `KIERO_USE_MINHOOK 0`. The `StageKiero`
  MSBuild target runs [`scripts/stage_kiero.ps1`](../../scripts/stage_kiero.ps1), which archives the pinned revisions from
  Git (ignoring dirty working submodule files, never resetting them), applies
  [`patches/kiero-enable-d3d11-minhook.patch`](../../patches/kiero-enable-d3d11-minhook.patch) with strict
  `git apply --check`, and writes the staged tree to `$(IntDir)kiero_stage`. `scripts/build.ps1` verifies the
  `/showIncludes` trace resolves `kiero.h`/`MinHook.h` under that tree and effective flags are `1/1`.
- Isolated builds under `%TEMP%` emit `MSB8029` warning; it is benign for verification. `scripts/build.ps1` uses
  `/t:Rebuild` and separate per-project intermediate directories so repeated runs catch stale staging.
- Build logs contain full include traces; keep them in temp/CI artifacts, not Git.
- Live verification (actually running the DLL in ETS2) cannot be done headless; record it as "not run" unless performed.

## 3. Where things live
- Docs navigation: [`../README.md`](../README.md)
- Build/install/run guide: [`../../README.md`](../../README.md)
- Source: first-party C++ files in the repo root; CPU-only writer seam `capture_writers.*`, `session_metadata.*` (sidecar/import/failure helper), D3D view mapping `dx11_view_layout.*` (see [`../functionality/main.md`](../functionality/main.md))
- Tests/harness: `tests/` (`CaptureWriterTests.vcxproj` CPU-only, `AdapterIntegrationTests.vcxproj` WARP software-D3D11 adapter integration, `independent_reader.*`, frozen historical `fixtures/legacy/`, Python golden generator)
- Build scripts/patches/CI: `scripts/` (`stage_kiero.ps1`, `build.ps1`, `test.ps1`, `check_exports.ps1`), `patches/`, `.github/workflows/ci.yml`, evidence logs in `docs/implementation-plans/evidence/`
- Vendored: `imgui/`, `scs_sdk_1_12/`; submodules: `kiero/` (with nested `minhook`), `plog/`, `fmt/`, `date/`, `readerwriterqueue/`
- Active rewrite plan: [`../implementation-plans/README.md`](../implementation-plans/README.md) (evidence: [`m0-evidence.md`](../implementation-plans/m0-evidence.md), [`m1-evidence.md`](../implementation-plans/m1-evidence.md))

## 4. Project graph
One MSBuild solution with the x64 DLL project and a CPU-only x64 test project (`CaptureWriterTests`); no separate deployable modules.

| Component | Runtime / framework | Depends on | Owns / registers |
|---|---|---|---|
| `dllmain.cpp` + `ETS2DataCapture.def` | Win32 DLL + SCS SDK 1.12 | plog, config, telemetry, dx11hook, staged kiero | `scs_telemetry_init` / `scs_telemetry_shutdown`, bootstrap config/logging |
| `ets2dc_dx11hook.*` | D3D11 + staged kiero/MinHook | `ETS2Hook` | Kiero init/shutdown; vtable hooks 8/23/74/111/114 |
| `ETS2Hook.*` | D3D11 + Win32 + ImGui | `TextureBuffer`, `TelemetryFile`, `config`, `ets2dc_imgui`, `readerwriterqueue`, telemetry | Singleton hook owner: device/context, capture state machine, texture selection, input, overlay, worker thread, naming |
| `TextureBuffer.*` + `dx11_view_layout.*` + `capture_writers.*` + `session_metadata.*` + `half.hpp` | D3D11 staging/descriptor mapping (TextureBuffer/dx11_view_layout) + CPU-only writers/sidecar | `utils`/`globals` (TextureBuffer); std/`half.hpp` (capture_writers, session_metadata); d3d11 headers only (dx11_view_layout) | Staging copy/map; RTV/DSV descriptor -> view layout; validated `.bmp`/`.depth.raw` encoders; `writer-session.json` profiles, failure reporting and import resolver |
| `tests/CaptureWriterTests.vcxproj` + `tests/*` | CPU-only console exe (no D3D11 link) | `capture_writers.*`, `dx11_view_layout.*`, `session_metadata.*`, std | M1 writer/view-layout/failure-propagation/sidecar reopen/duplicate/persistence/import tests, legacy reader fixtures, optional session 12 checks |
| `tests/AdapterIntegrationTests.vcxproj` + `tests/adapter_integration_tests.cpp` | Software D3D11 WARP console exe (d3d11.lib, no physical GPU/game) | `TextureBuffer.*`, `dx11_view_layout.*`, `capture_writers.*`, `session_metadata.*`, `independent_reader.*`, plog/fmt/date headers | Real `TextureBuffer` -> worker helper -> filesystem/sidecar integration, staging-create/map failure injection, WARP color/DP/DR round-trips (WARP unavailable reports skip) |
| `scripts/*`, `patches/*`, `.github/workflows/ci.yml` | PowerShell/MSBuild/CI | Git submodule pins | Pinned kiero/MinHook staging + patch, deployment-disabled builds, include-trace/flag/export checks, tests, evidence artifacts |
| `ets2dc_telemetry.*` | SCS Telemetry SDK | SDK headers only | Event/channel registration and global `telemetry` state |
| `TelemetryFile.*` | C++ streams | `ets2dc_telemetry.h` | `telemetry.txt` per-snapshot line writer |
| `ets2dc_imgui.*` | Dear ImGui 1.83 WIP | ImGui, config, utils | Settings/start-stop overlay and ImGui log appender |
| `config.*`, `utils.*`, `globals.h` | Win32 / std | `fmt`, `date`, `ShlObj`, `filesystem` | Key=Value config, known folders, filename formatting, counters, shared includes |

## 5. Dependency direction
```text
dllmain.cpp ──> config/utils, plog, ets2dc_telemetry, ets2dc_dx11hook, staged kiero
ets2dc_dx11hook.cpp ──> staged kiero, ETS2Hook
ETS2Hook.h/.cpp ──> TextureBuffer, TelemetryFile, ets2dc_telemetry, ets2dc_imgui, config, utils, imgui, fmt, readerwriterqueue
ets2dc_imgui.cpp ──> config, utils
TelemetryFile.cpp ──> ets2dc_telemetry
TextureBuffer.h/.cpp ──> globals.h (includes TextureBuffer.h, ets2dc_telemetry.h, utils.h, plog) + capture_writers.h + dx11_view_layout.h
dx11_view_layout.h/.cpp ──> capture_writers.h + d3d11.h types only (no device/COM calls)
capture_writers.h/.cpp ──> half.hpp, std only (no D3D/Windows dependency)
session_metadata.h/.cpp ──> capture_writers.h, std/filesystem only (no D3D/Windows dependency)
ETS2Hook.cpp ──> dx11_view_layout.h (descriptor capture), session_metadata.h (writeSnapshotOutputs/sidecar)
tests/* ──> capture_writers.h, dx11_view_layout.h, session_metadata.h + independent_reader.* (no production structs/row math)
```
Hard rules / notes:
- No game SDK telemetry headers are included by capture/writer code; telemetry flows through `ets2dc_telemetry::telemetry`.
- `capture_writers.*` and `session_metadata.*` are the CPU-only codec/sidecar seam; keep D3D/Windows includes out of them so `CaptureWriterTests` stays GPU-independent. Orientation defaults live in `config.h`/`ETS2Hook` (`ColorOrientation=top-down`, `DpOrientation=bottom-up`, `DrOrientation=unknown`); never share DP orientation with DR.
- `globals.h` and `TextureBuffer.h` include each other (header cycle); be careful when adding includes.
- ImGui overlay rendering only runs inside the DX11 `Present` hook while the game is paused; all hook classes are process-global singletons.
- Decisions: [ADR-001](../decisions/adr-001-dx11-vtable-hooks-via-kiero-minhook.md), [ADR-002](../decisions/adr-002-depth-source-preference-and-fallback.md), [ADR-003](../decisions/adr-003-rewrite-baseline-and-milestones.md).

## 6. Composition / registration
| Capability / action group | Handler/source | Registered by |
|---|---|---|
| SCS plugin exports | `dllmain.cpp` | `ETS2DataCapture.def` (`scs_telemetry_init`, `scs_telemetry_shutdown`) |
| SCS events (`frame_start`, `frame_end`, `paused`, `started`) and 6 truck channels | `ets2dc_telemetry.cpp` | `ets2dc_telemetry::init` via `params->register_for_event` / `register_for_channel` |
| DX11 hooks: Present(8), CreateTexture2D(23), Draw(74), ClearRenderTargetView(111), ClearDepthStencilView(114) | `ets2dc_dx11hook.cpp` | `kiero::bind` in `ets2dc_dx11hook::init` |
| Overlay settings/log windows | `ets2dc_imgui.cpp`, `ETS2Hook::renderImGui` | Created in `ETS2Hook::Init` on first `Present`; toggled by `Ctrl` + `` ` `` |

## 7. Task router (read only these)
| Task | Primary files |
|---|---|
| Change D3D11 hooking or capture source selection | `ets2dc_dx11hook.*`, `ETS2Hook.cpp` (`DrawHook`, `ClearRenderTargetViewHook`, `CaptureBlock`, `PauseBlock`), then [`../reference/contracts/plugin-api.md`](../reference/contracts/plugin-api.md), [`../functionality/entry-and-hooks.md`](../functionality/entry-and-hooks.md), [`gotchas.md`](gotchas.md) |
| Change pixel encoding / BMP or depth writers | `TextureBuffer.h/.cpp`, `half.hpp`, then [`../reference/contracts/dataset-formats.md`](../reference/contracts/dataset-formats.md), [`../functionality/capture-and-output.md`](../functionality/capture-and-output.md), [`gotchas.md`](gotchas.md) |
| Change telemetry channels or `telemetry.txt` | `ets2dc_telemetry.h/.cpp`, `TelemetryFile.cpp`, then [`../reference/contracts/dataset-formats.md`](../reference/contracts/dataset-formats.md), [`../functionality/telemetry.md`](../functionality/telemetry.md), [`gotchas.md`](gotchas.md) |
| Change overlay/settings/config/filename templates | `ets2dc_imgui.*`, `config.*`, `utils.*`, `ETS2Hook.cpp` (`renderImGui`, `updateSettings`, `GenerateFileFormatString`, `GenerateFileName`), then [`../reference/contracts/configuration.md`](../reference/contracts/configuration.md), [`../functionality/overlay-and-config.md`](../functionality/overlay-and-config.md) |
| Change build, toolset, kiero staging or DLL deployment | `ETS2DataCapture.vcxproj`, `PropertySheet.props`, `ETS2DataCapture.def`, `scripts/stage_kiero.ps1`, `scripts/build.ps1`, `patches/kiero-enable-d3d11-minhook.patch`, then this file, [`../reference/environment-matrix.md`](../reference/environment-matrix.md), [`gotchas.md`](gotchas.md), [`../../README.md`](../../README.md) |
| Change writer seam, view descriptor mapping, sidecar/import, legacy fixtures or tests | `capture_writers.*`, `dx11_view_layout.*`, `session_metadata.*`, `TextureBuffer.cpp`, `ETS2Hook.cpp` (view descriptors + worker output hook), `config.h` orientation keys, `tests/*`, `scripts/test.ps1`, `.github/workflows/ci.yml`, then [`../reference/contracts/dataset-formats.md`](../reference/contracts/dataset-formats.md), [`../reference/contracts/configuration.md`](../reference/contracts/configuration.md), [`../functionality/capture-and-output.md`](../functionality/capture-and-output.md), [`../implementation-plans/m1-evidence.md`](../implementation-plans/m1-evidence.md) |
| Change architecture/rewrite milestones | [`../architecture.md`](../architecture.md), [`../roadmap.md`](../roadmap.md), [`../implementation-plans/README.md`](../implementation-plans/README.md), ADR in [`../decisions/`](../decisions/) |
| Update docs after any change | [`documentation.md`](documentation.md) |

## 8. Project layout
- First-party source: repo-root `*.cpp` / `*.h` including CPU-only `capture_writers.*`, `session_metadata.*`, descriptor mapping `dx11_view_layout.*` (plus header-only `half.hpp`); excluded experiment: `discarded-code.cpp` (not built).
- Tests: `tests/` — CPU-only x64 `CaptureWriterTests.vcxproj` and software-WARP `AdapterIntegrationTests.vcxproj` (built/run by `scripts/test.ps1`), `independent_reader.*`, frozen historical `fixtures/legacy/`, `generate_legacy_goldens.py`; sidecar/import/failure/adapter tests use temp session dirs. Expected: CPU `passed=58 skipped=0` (`56/2` without session 12), adapter `passed=4 skipped=0` (or skip if WARP unavailable).
- Build tooling: `scripts/` (`stage_kiero.ps1`, `build.ps1`, `test.ps1`, `check_exports.ps1`), `patches/` (reviewed kiero flag patch), `.github/workflows/ci.yml`, retained evidence logs in `docs/implementation-plans/evidence/`.
- Vendored: `imgui/` (Dear ImGui 1.83 WIP + DX11/Win32 backends), `scs_sdk_1_12/` (SDK headers/examples; not compiled).
- Submodules: `kiero/` (nested `minhook`), `plog/`, `fmt/`, `date/`, `readerwriterqueue/`; kiero/MinHook sources are staged into `$(IntDir)kiero_stage` at build time.
- Build output: `x64/<Configuration>/ETS2DataCapture.dll` + `CaptureWriterTests.exe` (gitignored); runtime data under the user's Documents folder (`ETS2DataCapture\`).
- Docs: `docs/` with `functionality/`, `reference/`, `rules/`, `decisions/`, `implementation-plans/` (evidence in `implementation-plans/m0-evidence.md`, `implementation-plans/m1-evidence.md`; logs in `implementation-plans/evidence/`).
- Unused/dormant first-party files (`pch.*`, `framework.h`, `Color.h`, `log.h`, `TakeScreenshot1`, mouse-hook scaffold) are listed in [`../functionality/main.md`](../functionality/main.md).

## 9. Working with others
- Run `git status` first; never modify/revert pre-existing uncommitted changes you did not make (the working tree still has the pre-existing `ETS2DataCapture.vcxproj` Debug C++17 edit and dirty `kiero/kiero.h`; builds now use staged pinned sources + patch, so leave the dirty submodule untouched).
- Do not commit unless explicitly asked.
- Prefer [`../reference/contracts/`](../reference/contracts/main.md) over opening source just to learn a signature/format.
- Never claim live ETS2 verification or test passes that did not run; update `current-state.md` with exactly what was run. Report `passed`/`skipped`/`failed` counts and skipped session-12 checks accurately; M1 replaced the M0 `XFAIL` defect cases with passing assertions.
- Keep captures/recordings and build logs out of git; do not modify game installations or original datasets during verification (session 12 integration fixture is read-only).
