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
- `scripts/test.ps1` Debug/Release runs both suites. With session 12 fixture present: `CaptureWriterTests` **passed=58 skipped=0 failed=0**; `AdapterIntegrationTests` **passed=4 skipped=0 failed=0** (logs in [`evidence/`](evidence/)).
- With missing session 12 fixture: `CaptureWriterTests` **passed=56 skipped=2 failed=0** (both session-12 tests `[SKIP]`); adapter suite `4/0/0`.
- Session 12 frame 2 read-only edge overlap: stored `6.7327%`, reversed `73.1202%`; unmarked resolver reports `ExplicitImportProfileRequired` without a profile and `reverse-rows` with `legacy-inverted-dp`.
- Legacy reader fixtures (`tests/fixtures/legacy/`) unchanged and still parsed by `tests/independent_reader.*`, including declared/actual malformed BMP length reporting.
- Documentation audit: `0 error(s), 0 warning(s)`.

## Review follow-up evidence

- **View descriptor/subresource fix:** `ETS2Hook` now inspects full RTV/DSV descriptors and maps them through pure `dx11_view_layout::DescribeRenderTargetView/DescribeDepthStencilView` into `CapturedView` (format fallback, view dimension, mip level, array slice/size, resolved subresource via `mip + slice * MipLevels`). `TextureBuffer` passes those fields to CPU inputs instead of hardcoding `subresource = 0`; `capture_writers` rejects non-`Texture2D` with `UnsupportedViewDimension` and misp/slice/array-size/subresource with `UnsupportedSubresource`. Tests: `view_layout.rtv_dsv_descriptor_mapping`, `boundary.unsupported_view_configurations`.
- **Writer failure propagation:** `SessionSidecar` helper `writeSnapshotOutputs` calls `prepareSnapshot` before save hooks, invokes color/depth hooks, records `SnapshotWriteReport` (`sidecarPrepared`, `colorWritten`, `depthWritten`, `failedStages`, first failure code/message) and returns the failed `CaptureResult`. `ETS2Hook::saveBuffer` logs `Failed snapshot '<name>': stages=... code=...` on failure and only logs `Saved ETS2 snapshot` on complete success. Tests: `snapshot.writer_failure_propagation` covers success, color failure, depth failure, and sidecar failure skipping hooks.
- **Cleanup:** removed unused `TakeScreenshot1()` (swap-chain bypass inconsistent with sidecar workflow) from `ETS2Hook.h/.cpp`.
- **Evidence logs:** [`evidence/m0-build-Release.log`](evidence/m0-build-Release.log), [`evidence/m0-build-Debug.log`](evidence/m0-build-Debug.log), [`evidence/m0-exports-Release.log`](evidence/m0-exports-Release.log), [`evidence/m0-exports-Debug.log`](evidence/m0-exports-Debug.log), [`evidence/m0-tests-Release.log`](evidence/m0-tests-Release.log), [`evidence/m0-tests-Debug.log`](evidence/m0-tests-Debug.log), [`evidence/m0-tests-Release-missing-fixture.log`](evidence/m0-tests-Release-missing-fixture.log), [`evidence/m1-adapter-tests-Release.log`](evidence/m1-adapter-tests-Release.log), [`evidence/m1-adapter-tests-Debug.log`](evidence/m1-adapter-tests-Debug.log), plus hosted CI logs `m0-ci-52161786304-*` / `m1-ci-52161786304-adapter-tests-*` (historical `m0-ci-52158475772-*` retained). Full include-trace build logs remain CI artifacts/temp.
- **Hosted CI:** latest run [`52161786304`](https://github.com/s3hito/ets2-data-capture/actions/runs/52161786304) passed Debug+Release x64 on round-2 head `e4e0e7a` (clean recursive checkout, two isolated builds each, CPU 56/2/0 missing-fixture + WARP adapter 4/0/0, artifacts uploaded including adapter logs); previous run `52158475772` passed on `fb01257`; run on fork because upstream account permission is READ-only. First run `52158285508` exposed/fixed `Expand-Archive` runner compatibility.

## Follow-up round-2 evidence

- **Sidecar preservation/reopen:** `SessionSidecar::reset` loads/validates existing schema-v2 sidecar and preserves profiles/snapshots; malformed, old-schema, wrong-revision or non-file existing metadata is refused and left byte-identical (`sidecar.reopen_preserves_existing_metadata`, `sidecar.revisit_refuses_invalid_or_incompatible_metadata`). Sidecar schema bumped to v2; existing v1 sidecars are refused rather than truncated.
- **Invalid buffer detection:** `TextureBuffer` parameter renamed `textureType`; failure branches set member `type=Invalid`, `valid=false`, release staging texture; `TakeScreenshot2` checks `valid && type != Invalid`; obsolete commented type-detection removed. Adapter tests inject staging-create and map failure (`adapter.staging_create_failure_invalidates_buffer`, `adapter.mapping_failure_invalidates_buffer`).
- **UAF/success logs:** `TakeScreenshot2` no longer touches `SnapshotData` after enqueue/delete or logs success prematurely; logs `Queuing snapshot` before enqueue, handles enqueue rejection, worker logs actual outcome.
- **Duplicate snapshot ids:** rejected with `DuplicateSnapshotId` across profile changes and after reopen with sidecar byte-unchanged assertion (`sidecar.duplicate_snapshot_id_rejected_across_profile_changes`); loader rejects duplicate profile/snapshot ids.
- **Orientation semantics:** stream metadata/sidecar now carries `orientation_confirmation` (`configured`/`unverified`); docs state `validation_status: verified` means offline codec/layout checks for configured orientation only (default DP bottom-up is configured, not live-confirmed); DR remains unknown/unverified.
- **Scalability:** same-profile snapshots append at fixed JSON tail in O(1) bytes (no accumulated copy/reserialization); profile changes/first snapshot rewrite full document. `sidecar.many_snapshots_linear_append` appends 300 snapshots (Release ~1.62s, Debug ~1.67s locally; 10s regression guard), reloads and appends 301st. Acceptable test limit 10s for 300 snapshots; profile-change heavy sessions still pay O(n) per change.
- **Adapter integration:** `tests/AdapterIntegrationTests.vcxproj` uses D3D11 WARP software device: actual `TextureBuffer` staging for RGBA8 color, `R24G8_TYPELESS`/D24 DP view, `RGBA16F` DR, `CapturedView` descriptor mapping, `writeSnapshotOutputs` -> files -> independent reader + sidecar consistency, plus injected staging/map failures. All 4 pass in Debug and Release locally.

## Defect-to-passing-test table

| M0 defect | M1 passing tests |
|---|---|
| Row pitch ignored | `color.bmp_w{3,4,1919}_*`, `depth.dp_w{3,4,1919}_*`, `depth.dr_w{3,4,1919}_*` (tight + padded sentinel pitches) |
| BMP size/padding | same color matrix checks stride `(3W+3)&~3`, zero padding, `img_size=size=54+stride*H`, negative height |
| Inverted DP profile | DP bottom-up matrix verifies one exact row reversal; `import.marked_output_no_second_flip` proves marked output is not flipped again |
| DR extrema | `depth.dr_extrema_above_one`, `_below_zero`, `_constant`, `depth.dr_mixed_nan_infinity`, `depth.dr_no_finite_samples_rejected` |

Additional M1 coverage: error/rejection tests (`boundary.*`), unknown orientation unverified metadata (`orientation.unknown_unverified_*`), sidecar schema/profile-change/rollback (`sidecar.*`), unmarked explicit import profiles and sidecar errors (`import.*`), config value parser (`orientation.parse_values`).

## Remaining open checks / risks
- **Fresh live game pair + sidecar not inspected**: ETS2 install and old plugin DLL exist on this host, but no live/interactive run was performed and the game installation was not modified (verification rules); live correction and DR orientation remain unverified (M3). Defaults encode observed legacy evidence only: Color `top-down`, DP `bottom-up`, DR `unknown/unverified`; sidecar records `orientation_confirmation: configured`/`unverified`, not live grade.
- **Sidecar growth/long sessions:** incremental append keeps per-snapshot write work linear; 300-snapshot benchmark passed guard, but very large sessions still hold all snapshot records in memory and profile changes rewrite full JSON (acceptable for M1; M2 manifest/durability work can revisit).
- M2 still owns cross-file atomic/complete publication, recovery, ownership/queue/lifecycle/shutdown and telemetry defects. M1 sidecar is written before output files; failed color/depth saves are now reported accurately by `ETS2Hook::saveBuffer`, but a sidecar entry can still reference a missing/partial output file until M2 all-or-nothing publication.
- **Commit deviation:** M0+M1 landed together in `b6365a8` rather than separate milestone commits because edits/tests/docs were interleaved; history was not rewritten, and review follow-up fixes are in `c06fdb5`, CI staging/artifact fix in `fb01257`, CI evidence commit `f8c266b`, round-2 hardening commit `e4e0e7a`, and evidence update commit. Upstream push was denied (read-only); commits are on fork `s3hito/ets2-data-capture`.
