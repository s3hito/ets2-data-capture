# M1 Evidence — Correct the writer

Companion evidence for [`m1-writer.md`](m1-writer.md). Verified 2026-12-27 on Windows x64; logs/artifacts stay in temp (not committed).

## Changed files
- Writer codec: `capture_writers.h/.cpp` (explicit input boundary, validation/error codes, corrected BMP/DP/DR encoders, orientation/transform metadata).
- Metadata/import: `session_metadata.h/.cpp` (versioned `writer-session.json` writer/loader, profile records, marked/unmarked import resolver).
- Plugin adapter: `TextureBuffer.h/.cpp` (staged bytes + view format + orientation -> CPU codecs, returns `CaptureResult`); `ETS2Hook.cpp/.h` (orientation config read, RTV/DSV view-format capture alongside retained textures, worker writes sidecar before accepting snapshot output; selection/timing/fallback untouched); `config.h` (`ColorOrientation`, `DpOrientation`, `DrOrientation` keys/defaults); project files.
- Tests: `tests/capture_writer_tests.cpp` rewritten for M1 (legacy reader fixtures retained; all `XFAIL` defect cases converted to passing assertions; sidecar/import/bounds/DR extrema tests added).
- Docs/contracts/ADR: updated dataset/configuration contracts, functionality maps, gotchas, environment matrix, README, current-state, roadmap, M1 plan, [ADR-005](../decisions/adr-005-writer-input-boundary-sidecar-and-orientation-profiles.md).

## Commands and results
```powershell
powershell -ExecutionPolicy Bypass -File scripts/build.ps1 -Configuration Release
powershell -ExecutionPolicy Bypass -File scripts/build.ps1 -Configuration Debug
powershell -ExecutionPolicy Bypass -File scripts/test.ps1 -Configuration Release
powershell -ExecutionPolicy Bypass -File scripts/test.ps1 -Configuration Debug
python "C:\Users\hiro\.agents\skills\document-repo\scripts\audit_docs.py" --root .
```
- `scripts/build.ps1` Debug and Release: exit 0; staged kiero `35d4e4f…` + MinHook `8fda4f5…`; effective flags `1/1`; include trace only staged; deployment disabled; no submodule diff; `check_exports.ps1` verifies exactly `scs_telemetry_init` + `scs_telemetry_shutdown` and writes `exports-<Configuration>.log`.
- `scripts/test.ps1` Debug/Release with session 12 fixture present: **exit 0**, `passed=54 skipped=0 failed=0` (both configs; logs in [`evidence/`](evidence/)).
- With missing session 12 fixture: **exit 0**, `passed=52 skipped=2 failed=0` (both session-12 integration tests reported `[SKIP]`).
- Session 12 frame 2 read-only edge overlap: stored `6.7327%`, reversed `73.1202%`; unmarked resolver reports `ExplicitImportProfileRequired` without a profile and `reverse-rows` with `legacy-inverted-dp`.
- Legacy reader fixtures (`tests/fixtures/legacy/`) unchanged and still parsed by `tests/independent_reader.*`, including declared/actual malformed BMP length reporting.
- Documentation audit: `0 error(s), 0 warning(s)`.

## Review follow-up evidence

- **View descriptor/subresource fix:** `ETS2Hook` now inspects full RTV/DSV descriptors and maps them through pure `dx11_view_layout::DescribeRenderTargetView/DescribeDepthStencilView` into `CapturedView` (format fallback, view dimension, mip level, array slice/size, resolved subresource via `mip + slice * MipLevels`). `TextureBuffer` passes those fields to CPU inputs instead of hardcoding `subresource = 0`; `capture_writers` rejects non-`Texture2D` with `UnsupportedViewDimension` and misp/slice/array-size/subresource with `UnsupportedSubresource`. Tests: `view_layout.rtv_dsv_descriptor_mapping`, `boundary.unsupported_view_configurations`.
- **Writer failure propagation:** `SessionSidecar` helper `writeSnapshotOutputs` calls `prepareSnapshot` before save hooks, invokes color/depth hooks, records `SnapshotWriteReport` (`sidecarPrepared`, `colorWritten`, `depthWritten`, `failedStages`, first failure code/message) and returns the failed `CaptureResult`. `ETS2Hook::saveBuffer` logs `Failed snapshot '<name>': stages=... code=...` on failure and only logs `Saved ETS2 snapshot` on complete success. Tests: `snapshot.writer_failure_propagation` covers success, color failure, depth failure, and sidecar failure skipping hooks.
- **Cleanup:** removed unused `TakeScreenshot1()` (swap-chain bypass inconsistent with sidecar workflow) from `ETS2Hook.h/.cpp`.
- **Evidence logs:** [`evidence/m0-build-Release.log`](evidence/m0-build-Release.log), [`evidence/m0-build-Debug.log`](evidence/m0-build-Debug.log), [`evidence/m0-exports-Release.log`](evidence/m0-exports-Release.log), [`evidence/m0-exports-Debug.log`](evidence/m0-exports-Debug.log), [`evidence/m0-tests-Release.log`](evidence/m0-tests-Release.log), [`evidence/m0-tests-Debug.log`](evidence/m0-tests-Debug.log), [`evidence/m0-tests-Release-missing-fixture.log`](evidence/m0-tests-Release-missing-fixture.log), plus hosted CI run `52158475772` downloaded logs `evidence/m0-ci-52158475772-*.log`. Full include-trace build logs remain CI artifacts/temp.
- **Hosted CI:** run [`52158475772`](https://github.com/s3hito/ets2-data-capture/actions/runs/52158475772) passed Debug+Release x64 on head `fb01257` (clean recursive checkout, two isolated builds each, tests 52/2/0, artifacts uploaded); run on fork because upstream account permission is READ-only. First run `52158285508` exposed/fixed `Expand-Archive` runner compatibility.

## Defect-to-passing-test table

| M0 defect | M1 passing tests |
|---|---|
| Row pitch ignored | `color.bmp_w{3,4,1919}_*`, `depth.dp_w{3,4,1919}_*`, `depth.dr_w{3,4,1919}_*` (tight + padded sentinel pitches) |
| BMP size/padding | same color matrix checks stride `(3W+3)&~3`, zero padding, `img_size=size=54+stride*H`, negative height |
| Inverted DP profile | DP bottom-up matrix verifies one exact row reversal; `import.marked_output_no_second_flip` proves marked output is not flipped again |
| DR extrema | `depth.dr_extrema_above_one`, `_below_zero`, `_constant`, `depth.dr_mixed_nan_infinity`, `depth.dr_no_finite_samples_rejected` |

Additional M1 coverage: error/rejection tests (`boundary.*`), unknown orientation unverified metadata (`orientation.unknown_unverified_*`), sidecar schema/profile-change/rollback (`sidecar.*`), unmarked explicit import profiles and sidecar errors (`import.*`), config value parser (`orientation.parse_values`).

## Remaining open checks / risks
- **Fresh live game pair + sidecar not inspected**: ETS2 install and old plugin DLL exist on this host, but no live/interactive run was performed and the game installation was not modified (verification rules); live correction and DR orientation remain unverified (M3). Defaults encode observed legacy evidence only: Color `top-down`, DP `bottom-up`, DR `unknown/unverified`.
- M2 still owns cross-file atomic/complete publication, recovery, ownership/queue/lifecycle/shutdown and telemetry defects. M1 sidecar is written before output files; failed color/depth saves are now reported accurately by `ETS2Hook::saveBuffer`, but a sidecar entry can still reference a missing/partial output file until M2 all-or-nothing publication.
- **Commit deviation:** M0+M1 landed together in `b6365a8` rather than separate milestone commits because edits/tests/docs were interleaved; history was not rewritten, and review follow-up fixes are in `c06fdb5` and CI staging/artifact fix in `fb01257`. Upstream push was denied (read-only); commits are on fork `s3hito/ets2-data-capture`.
