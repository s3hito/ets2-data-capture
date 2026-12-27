# M0 Evidence — Reproduce and freeze the baseline

Companion evidence for [`m0-baseline.md`](m0-baseline.md). Generated 2026-12-27 on Windows x64. Logs were retained under session temp paths (not committed); rerun the commands below to regenerate them. **M1 note:** the `defect.*` `XFAIL` cases below were replaced by passing assertions in M1; legacy golden files remain as read-only legacy reader fixtures (see [`m1-evidence.md`](m1-evidence.md)).

## 1. Starting point

- Superproject `HEAD`: `a3b7ff4e15300974a014362961092fa1b9a4524d` (branch `main`).
- Pre-existing working differences at start: `ETS2DataCapture.vcxproj` Debug|x64 `LanguageStandard=stdcpp17` / `LanguageStandard_C=stdc17`; pre-existing `README.md` edits; untracked `AGENTS.md` and `docs/`; dirty `kiero/kiero.h` (local flags `KIERO_INCLUDE_D3D11 1`, `KIERO_USE_MINHOOK 1`).
- Recursive submodule pins (`git submodule status --recursive`):
  - `6e921e1b1d21e84a5c82416ba7ecd98e33a436d0` date (v3.0.1)
  - `841aad95b42704ea77e3eb05a2cbb075dc5b1137` fmt (7.1.3-265-g841aad95)
  - `35d4e4f7510f9123646f759beede172d22a85650` kiero (1.2.12)
  - `110f506ec0dd10999ed685c87c609553cb162028` kiero/examples/imgui/imgui (v1.62-1216-g110f506ec)
  - `8fda4f5481fed5797dc2651cd91e238e9b3928c6` kiero/minhook (v1.3.3-1-g8fda4f5)
  - `24ca863420ef3a03f92d4ada27eeded872753741` plog (1.1.5-42-g24ca863)
  - `09732844aff873e8ec489e9005c775b6b1c58fa2` readerwriterqueue (v1.0.5)
- Inner kiero diff: only `kiero.h` lines `KIERO_INCLUDE_D3D11 0 -> 1` and `KIERO_USE_MINHOOK 0 -> 1`.
- Toolchain: MSBuild 18.10.1.42706 (VS 18/2026 Community 18.10.12224.181), v142 toolset MSVC `14.29.30133` (`cl.exe` 19.29.30159 x64), Windows SDK `10.0.26100.0`.

## 2. Baseline isolated builds and exports

Commands (with `OutDir`/`IntDir` under temp and both `ETS_*_PROGRAM_FOLDER` overridden to nonexistent paths):
```powershell
msbuild ETS2DataCapture.sln /p:Configuration=Release /p:Platform=x64 /p:OutDir=<temp>\release\bin\ /p:IntDir=<temp>\release\obj\ /p:ETS_STEAM_PROGRAM_FOLDER=C:\nonexistent-ets2-m0-steam /p:ETS_PROGRAM_FOLDER=C:\nonexistent-ets2-m0-retail /m:1 /v:minimal
msbuild ETS2DataCapture.sln /p:Configuration=Debug /p:Platform=x64 /p:OutDir=<temp>\debug\bin\ /p:IntDir=<temp>\debug\obj\ /p:ETS_STEAM_PROGRAM_FOLDER=C:\nonexistent-ets2-m0-steam /p:ETS_PROGRAM_FOLDER=C:\nonexistent-ets2-m0-retail /m:1 /v:minimal
```
- Release|x64 exit 0; Debug|x64 exit 0; only `MSB8029` temp-output warning. DLLs produced (Release 1,018,368 bytes; Debug 2,779,648 bytes at baseline).
- `dumpbin /EXPORTS` on both DLLs: exactly two exports/names, `scs_telemetry_init` and `scs_telemetry_shutdown` (matches [`plugin-api.md`](../reference/contracts/plugin-api.md)).
- Logs retained at `C:\Users\hiro\AppData\Local\Temp\opencode\ets2-m0\baseline\{release,debug}-build.log`.

## 3. Reproducible build and kiero staging evidence

Canonical helper commands:
```powershell
powershell -ExecutionPolicy Bypass -File scripts/build.ps1 -Configuration Release
powershell -ExecutionPolicy Bypass -File scripts/build.ps1 -Configuration Debug
powershell -ExecutionPolicy Bypass -File scripts/test.ps1 -Configuration Debug
```
- Both `scripts/build.ps1 -Configuration Debug` and `-Configuration Release` exit 0 from an isolated work directory; fresh work dir emits only `MSB8029` (`MSB8028` resolved by giving the test project a nested intermediate directory).
- Each build runs `stage_kiero.ps1`: staged kiero `35d4e4f7510f9123646f759beede172d22a85650` and MinHook `8fda4f5481fed5797dc2651cd91e238e9b3928c6` under `$(IntDir)kiero_stage`, applying `patches/kiero-enable-d3d11-minhook.patch`; effective header flags asserted `KIERO_INCLUDE_D3D11=1`, `KIERO_USE_MINHOOK=1`.
- Compiler include trace (via `CL=/showIncludes` in `scripts/build.ps1`) verified `kiero.h` and `MinHook.h` resolved only under the staged tree; no submodule header path appeared.
- Repeated builds with the same work directory (pass 1 and pass 2, Release and Debug) both exit 0, exercising stale-staging cleanup; no deployment paths were created; `kiero`/`kiero/minhook` submodule status was unchanged.
- Clean-checkout simulation: copied working tree to temp excluding `x64/`/`.vs`, restored the temp copy's `kiero.h` to the pinned default (`0/0`), then built Release and Debug x64 (twice each) and ran Release tests from temp work dirs: all exit 0; the staged effective header was `1/1`; `git -C kiero status --porcelain` stayed empty. Remote GitHub-hosted Actions run is still open (workflow added at `.github/workflows/ci.yml`).
- Negative checks on disposable copies: patch setting `KIERO_USE_MINHOOK 0` failed with `invalid effective kiero flags... (expected 1/1)` (exit 1); patch with changed context failed with `kiero patch does not apply cleanly...` (exit 1).
- Current new Release|x64 DLL `dumpbin /EXPORTS`: still exactly `scs_telemetry_init` / `scs_telemetry_shutdown`.

## 4. Legacy goldens, independent reader and defect table

- `python tests/generate_legacy_goldens.py` produced independent tight-row goldens (widths 3, 4, 1919; 3 rows) at `tests/fixtures/legacy/` for `.bmp`, DP `.depth.raw` and DR `.depth.raw`.
- Test build/run commands: `scripts/test.ps1 -Configuration Debug` and `-Configuration Release`, both exit 0.
- With read-only session 12 fixture present: `passed=15 known_defects=9 skipped=0 failed=0` in both Debug and Release.
- With `--session12-dir` pointing to a missing path (CI behavior): `passed=14 known_defects=8 skipped=2 failed=0`; both session-12 tests reported `[SKIP] optional session 12 frame 2 fixture not found`.
- Read-only session 12 frame 2 edge-overlap diagnostic: stored `6.7327%`, reversed `73.1202%` (matches proposal `6.7%` / `73.1%`).

| Defect | Reproducing tests (`XFAIL` until M1) | Current failure evidence |
|---|---|---|
| Row pitch ignored | `defect.bmp_pitch_drift`, `defect.dp_pitch_drift`, `defect.dr_pitch_drift` | mismatch at first byte of padded row 1 (`0xe7`/`0xee` sentinel read instead of source) |
| BMP row padding / header size | `defect.bmp_row_padding_w3`, `defect.bmp_row_padding_w1919`, `defect.bmp_aligned_header_size_w4` | payload 27 vs expected 36 (w3), 17271 vs 17280 (w1919); aligned w4 declares `img_size=48` while payload is 36 |
| Inverted DP profile | `defect.inverted_profile_session12_stored_rows` (optional fixture; passes `integration.session12_frame2_orientation` read-only) | stored alignment `6.7327%` below 50% correctness threshold |
| DR extrema initialization | `defect.dr_extrema_above_one`, `defect.dr_extrema_below_zero` | above-one min stays `1.0` instead of `2.0`; below-zero max stays `0.0` instead of `-1.0` |

Historical byte expectations are verified separately (`legacy_golden.*_tight`, `independent_reader.legacy_bmp_w4_declared_vs_actual`, `independent_reader.dp_dr_headers_explicit_offsets`); correctness pass tests are `correctness.bmp_width4_tight_bgr_pixels`, `correctness.dp_tight_codes_low24`, `correctness.dr_tight_z_half_bits`. Real recordings were read only; no files were copied into Git or modified.

## 5. Accessible completion evidence and review follow-ups

- Local concise build logs, test results and DLL export comparisons are retained in [`evidence/`](evidence/):
  - [`m0-build-Release.log`](evidence/m0-build-Release.log), [`m0-build-Debug.log`](evidence/m0-build-Debug.log) (concise MSBuild logs + verification summary; full `/showIncludes` logs stay in temp/CI artifacts only)
  - [`m0-exports-Release.log`](evidence/m0-exports-Release.log), [`m0-exports-Debug.log`](evidence/m0-exports-Debug.log)
  - [`m0-tests-Release.log`](evidence/m0-tests-Release.log), [`m0-tests-Debug.log`](evidence/m0-tests-Debug.log), [`m0-tests-Release-missing-fixture.log`](evidence/m0-tests-Release-missing-fixture.log)
- `scripts/build.ps1` now runs `scripts/check_exports.ps1` on each built DLL and fails unless exactly `scs_telemetry_init`/`scs_telemetry_shutdown` are exported; `scripts/test.ps1` writes `tests-<Configuration>.log`.
- CI workflow confirms the build summary claims (effective Kiero flags `1/1`, staged include trace, export match, deployment disabled/no vendor diff), checks submodules and working tree are unchanged, and uploads `evidence-Debug`/`evidence-Release` artifacts.
- **Hosted GitHub Actions CI (latest):** run [`52161786304`](https://github.com/s3hito/ets2-data-capture/actions/runs/52161786304) on head `e4e0e7a` — **success** for both `windows-x64 (Debug)` and `windows-x64 (Release)`: clean recursive checkout, MSBuild v142, two isolated builds per config, build-claim confirmation, CPU tests `passed=56 skipped=2 failed=0` (missing fixture skip) plus WARP adapter tests `passed=4 skipped=0 failed=0` both configs, submodules/working tree unchanged, `evidence-Debug`/`evidence-Release` artifacts uploaded; downloaded concise logs retained as `evidence/m0-ci-52161786304-*` and `evidence/m1-ci-52161786304-adapter-tests-*`.
- **Previous hosted run:** run [`52158475772`](https://github.com/s3hito/ets2-data-capture/actions/runs/52158475772) on head `fb01257` (push to fork `s3hito/ets2-data-capture`, because `s3hito` has `READ` only on upstream `dmariaa/ets2-data-capture`; upstream was not updated) — **success** for both `windows-x64 (Debug)` and `windows-x64 (Release)`:
  - clean recursive checkout (`actions/checkout@v4`, `submodules: recursive`), MSBuild v142
  - Isolated build pass 1 + pass 2 (same work directory, `/t:Rebuild`, stale staging check, deployment paths absent) success
  - Confirm build verification claims: effective flags `KIERO_INCLUDE_D3D11=1 KIERO_USE_MINHOOK=1`, staged include trace, exact two SCS exports, deployment/vendor claims present
  - GPU-independent tests: `passed=52 skipped=2 failed=0` (missing session 12 fixture reported skip) both configs
  - vendor submodules and working tree unchanged
  - artifacts `evidence-Debug`/`evidence-Release` uploaded (full `build-<cfg>-full.log`, concise `build-<cfg>.log`, `build-summary-<cfg>.log`, `exports-<cfg>.log`, `tests-<cfg>.log`)
  - First hosted run `52158285508` failed in staging (`Expand-Archive` `.NET` overload on runner); fixed in `fb01257` with `ZipFile` extraction and `runner.temp` artifact paths, rerun passed.
  - Downloaded CI concise logs/tests/exports retained as `evidence/m0-ci-52158475772-*.log` (historical) and `evidence/m0-ci-52161786304-*.log` (round-2).
- Follow-up implementation fixes (commits `c06fdb5`, `fb01257`, `f8c266b`, `e4e0e7a` after `b6365a8`): actual RTV/DSV view descriptor inspection + resolved subresource and rejection of mip/array/MS view configurations (`dx11_view_layout.*`, `capture_writers.*`, `ETS2Hook.*`), CPU helper `writeSnapshotOutputs` with `CaptureResult` propagation for failed snapshots, expanded regression tests (CPU 58 with fixture / 56+2 skipped without; WARP adapter 4), removal of unused `TakeScreenshot1()` sidecar bypass, export check/evidence logs, CI staging/artifact fixes, sidecar preservation/duplicate/incremental persistence, TextureBuffer failure fixes, orientation_confirmation and adapter integration suite.

## Commit history deviation

M0 and M1 were intended as separate reviewable commits, but landed together in `b6365a8` (`Implement M0 baseline harness and M1 writer/sidecar fixes`) because their working-tree edits, tests and documentation were interleaved in the same session. History was not rewritten; review follow-up fixes are in `c06fdb5` (`Address M0/M1 review follow-ups`) and `fb01257` (`Fix CI staging archive extraction and artifact paths`) on top of `b6365a8`, keeping the combined commit auditable and recoverable. Upstream push was denied (`s3hito` has READ only), so CI ran from fork `s3hito/ets2-data-capture`; local `origin/main` remains behind these commits.

## Open checks / risks

- Upstream `dmariaa/ets2-data-capture` has not received commits `b6365a8`..`fb01257` because authenticated account lacks push permission; they exist locally and on fork `s3hito/ets2-data-capture`.
- Live ETS2/GPU verification was not performed (none required for offline M0; M1+ live checks remain open).
- All M1 writer defects above were intentionally unfixed in M0 and replaced by M1 passing assertions; legacy golden files remain historical reader fixtures only.
- `MSB8029` still warns for isolated temp directories (benign); full logs contain `/showIncludes` output and stay in temp/CI artifacts, not Git.
