# Dataset Formats Contract

> **Paths:** `capture_writers.h/.cpp` (CPU-only codecs, `BMHead`, `DEPTHHead`, `RealDepthData`), `session_metadata.h/.cpp` (sidecar + import profiles), `TextureBuffer.cpp` (staging adapter), `TelemetryFile.h/.cpp`, `ets2dc_telemetry.h` stream operators; independent decoder `tests/independent_reader.*`, frozen legacy reader fixtures `tests/fixtures/legacy/`  
> **Scope:** On-disk session layout, M1-corrected BMP/DP/DR formats, versioned session sidecar and import policy. Legacy historical files (sessions 7–12 and `tests/fixtures/legacy/`) remain readable/tolerant fixtures; the M1 writer emits corrected layouts.

---

## Session layout
Default session folder (`ImageFolder` template):
`<Documents>\ETS2DataCapture\data\{YYYYMMDD}-{session:06d}\` (e.g. `20261227-000001\`) containing:
- `<snapshot_name>.bmp` — color frame (e.g. `capture-0000000001.bmp`)
- `<snapshot_name>.depth.raw` — depth map when depth capture enabled (magic `DP` or `DR`)
- `telemetry.txt` — one line per snapshot (opened at session start, appended/flushed per snapshot)
- `writer-session.json` — versioned writer sidecar (written/updated by the worker before image/depth files for each accepted snapshot; see below)

Snapshot name format is `ImageFileName` (default `capture-{frame:010d}`, frame starts at 1 per session). All multi-byte integers/floats are x86 little-endian; depth headers are packed (`#pragma pack(2)`, 28 bytes, mixed 2/4-byte fields). Cross-file atomic commit/recovery is M2 scope; M1 writes the sidecar entry before output files but does not yet roll back across files.

## Color frame: `.bmp`
54-byte `BMHead` followed by pixel payload. Field offsets (packed):

| Offset | Size | Field | Value emitted (M1) |
|---:|---:|---|---|
| 0 | 2 | `magic` | `'B','M'` |
| 2 | 4 | `size` | `54 + stride * H` |
| 6 | 4 | `_reserved` | `0` |
| 10 | 4 | `offset` | `0x36` (54) |
| 14 | 4 | `hsize` | `40` |
| 18 | 4 | `width` | source width `W` |
| 22 | 4 | `height` | `-H` (top-down DIB; output origin top-left for verified layouts) |
| 26 | 2 | `planes` | `1` |
| 28 | 2 | `depth` | `24` |
| 30 | 4 | `compression` | `0` (BI_RGB) |
| 34 | 4 | `img_size` | `stride * H`, `stride = (3*W + 3) & ~3` |
| 38 | 4 | `rx` | `0x03C3` (963 px/m) |
| 42 | 4 | `ry` | `0x03C3` |
| 46 | 4 | `ncol` | `0` |
| 50 | 4 | `nimpcol` | `0` |
| 54 | `stride*H` | payload | 24-bit BGR rows, each zero-padded to `stride` bytes |

- Supported inputs: view `R8G8B8A8_UNORM` or `B8G8R8A8_UNORM`, resource same or matching `*_TYPELESS`; only subresource 0 and sample count 1 accepted. Source byte span must cover `(H-1)*RowPitch + W*4` active bytes; `RowPitch >= W*4`; padded/sentinel bytes are never read as pixels.
- Conversion writes `[B,G,R]` from RGBA8 (`B=src[2],G=src[1],R=src[0]`) or BGRA8 (`B=src[0],G=src[1],R=src[2]`). For verified `top-down` output row y reads source row y; verified `bottom-up` reads source row `H-1-y`; `unknown` keeps source order and is marked unverified (below).
- Legacy historical BMPs from before M1 may emit no row padding and may have `img_size` overstated by `4*H` for aligned widths (the old `E = 4 - ((W*3)%4)` gave 4 when aligned); `tests/fixtures/legacy/*.bmp` retain such malformed files and `independent_reader` reports declared vs actual lengths separately. Readers should be tolerant of historical files.

## Depth map: `.depth.raw`
28-byte packed `DEPTHHead` followed by payload:

| Offset | Size | Field | `DP` (depth-stencil) | `DR` (real depth) |
|---:|---:|---|---|---|
| 0 | 2 | `magic` | `'D','P'` | `'D','R'` |
| 2 | 4 | `size` | `28 + 3*W*H` | `28 + 2*W*H` |
| 6 | 4 | `width` | `W` | `W` |
| 10 | 4 | `height` | `H` (positive) | `H` (positive) |
| 14 | 4 | `min_val` (float) | min normalized DP value | min finite half `z` |
| 18 | 4 | `max_val` (float) | max normalized DP value | max finite half `z` |
| 22 | 2 | `depth` | `24` | `16` |
| 24 | 4 | `offset` | `28` | `28` |
| 28 | `W*H*3` | payload | 3 bytes/pixel | — |
| 28 | `W*H*2` | payload | — | 2 bytes/pixel (`half` z bits) |

- **DP (`writeDepthDp`):** accepts resource `D24_UNORM_S8_UINT` or `R24G8_TYPELESS` with view `D24_UNORM_S8_UINT` only; 4 bytes/pixel source, `RowPitch >= 4*W`. Strips high stencil byte and emits low 24 bits little-endian `[bits0-7,8-15,16-23]`; normalized value `raw24 / 16777215.0f` updates `min_val`/`max_val` over all pixels. Offset 28, length `28 + 3*W*H`; row permutation never changes codes or extrema.
- **DR (`writeDepthDr`):** accepts `R16G16B16A16_FLOAT` resource+view only; 8 bytes/pixel source (`x,y,z,a` halfs), `RowPitch >= 8*W`. Copies the `z` half bits (bytes 4–5 LE) unchanged, ignoring neighboring `x/y/a`. Extrema are computed over finite `z` only; NaN/Inf values increment `invalid_samples` and their bits still remain in payload. `min_val`/`max_val` support negative-only, above-one, constant and mixed invalid inputs. If `finite_samples == 0`, codec sets `no_finite_samples=true` in stats metadata, returns `CaptureErrorCode::NoFiniteSamples`, and writes no file.
- **Orientation:** `SourceOrientation` `top-down`/`bottom-up`/`unknown`; for each output row y known layouts read source row y or `H-1-y` times `RowPitch`. Config keys `ColorOrientation`/`DpOrientation`/`DrOrientation` (defaults `top-down`/`bottom-up`/`unknown`) never share settings; observed legacy DP profile is corrected by reversing rows once. Output for known layouts is top-left (`x` right, `y` down); `unknown` keeps source row order and is recorded `output_origin: "unknown"`, `validation_status: "unverified"`, `orientation_confirmation: "unverified"`.
- **What `verified` means:** `validation_status: "verified"` means only that the writer validated the input layout/format/transform applied *according to the configured orientation* and passed codec checks offline. It is **not** independent live-game confirmation: known configured orientations record `orientation_confirmation: "configured"` (including the default DP `bottom-up` assumption); only M3/live-evidence work may promote an orientation to independently confirmed, while DR stays `unknown`/`unverified` until supported by evidence.
- **View layout/subresource:** adapter inspects actual RTV/DSV descriptors (`dx11_view_layout.*`) and passes view format, view dimension, mip level, array slice/size and resolved subresource (`mip + slice * resource.MipLevels`). Only single-slice `Texture2D` at mip 0/slice 0/array size 1/subresource 0 is accepted; non-`Texture2D` fails `UnsupportedViewDimension`, mip/array/subresource violations fail `UnsupportedSubresource`.
- **Errors/bounds:** codecs validate null pointer, zero dimensions, header overflow, short pitch, truncated final row, unsupported resource/view format or mismatch, view dimension; MSAA (`sample_count != 1`) and subresource before memory access; return `CaptureResult { code, message }` and leave no partial file on validation/write failure. Palette, projection, near/far, meter conversion are outside the writer. `ETS2Hook::saveBuffer` uses `writeSnapshotOutputs` to propagate failed sidecar/color/depth `CaptureResult`s and logs failed snapshots with stage/stream/code/message.

## Session sidecar: `writer-session.json`
Written by `SessionSidecar::prepareSnapshot` before image/depth files; `schema: "ets2dc.writer-session"`, `schema_version: 2`, `writer_revision: "ets2dc-capture-writer/1.0"`.
```json
{
  "schema": "ets2dc.writer-session",
  "schema_version": 2,
  "writer_revision": "ets2dc-capture-writer/1.0",
  "profiles": [
    {
      "id": 0,
      "streams": {
        "color": { "source_type": "R8G8B8A8_UNORM", "resource_format": "...", "view_format": "...",
                   "width": 1920, "height": 1080, "input_pitch": 7680,
                   "input_orientation": "top-down", "applied_transform": "none",
                   "output_origin": "top-left", "validation_status": "verified",
                   "orientation_confirmation": "configured" },
        "depth": { "source_type": "DP", "...": "same fields", "input_orientation": "bottom-up",
                   "applied_transform": "reverse-rows", "output_origin": "top-left",
                   "validation_status": "verified", "orientation_confirmation": "configured" }
      }
    }
  ],
  "snapshots": [
    { "name": "capture-0000000001", "profile_id": 0,
      "color_file": "capture-0000000001.bmp", "depth_file": "capture-0000000001.depth.raw",
      "depth_stats": { "min_value": 0.0, "max_value": 1.0, "finite_samples": 2073600,
                       "invalid_samples": 0, "no_finite_samples": false } }
  ]
}
```
- Every stream profile records writer revision (top-level), source type (`RGBA8/BGRA8` format or `DP`/`DR`), resource/view format names, dimensions, input pitch, input orientation, applied transform (`none`/`reverse-rows`), output origin (`top-left`/`unknown`), validation status (`verified`/`unverified`) and `orientation_confirmation` (`configured`/`unverified`; see “What `verified` means”). `depth_stats` records finite/invalid counts and `no_finite_samples` (false for accepted output; rejection happens before acceptance).
- **Reopen/reuse:** `SessionSidecar::reset` loads and validates an existing `writer-session.json` (schema/version/writer revision/profile ids/snapshot ids/profile references) and continues appending instead of clearing/truncating it. Invalid, wrong-version, incompatible-revision or non-file existing metadata causes `InvalidSidecar`/`MetadataReadFailed` and is left untouched; directory reuse is explicitly refused rather than destroying prior captures.
- **Duplicate identifiers:** snapshot names must be unique across the session sidecar; `prepareSnapshot` rejects a duplicate with `DuplicateSnapshotId` (no stale-profile replacement) both within a process and after reopen. Loader also rejects duplicate snapshot/profile ids.
- **Profile changes:** if stream presence, source type, resource/view format, dimensions, pitch, orientation, transform, origin, validation or orientation-confirmation metadata changes, `SessionSidecar` appends a **new profile record** and maps subsequent snapshots to its id; stale metadata is never reused.
- **Persistence/scalability:** first snapshot or a profile change rewrites the full document (O(n) on profile changes, rare); same-profile snapshots append only the new snapshot object at the fixed JSON tail in O(1) bytes without copying/reserializing prior snapshots. Regression benchmark `sidecar.many_snapshots_linear_append` appends 300 same-profile snapshots (measured ~1.6s locally Debug/Release; guard `<10s`) and verifies reopen+append.
- A metadata write error returns `MetadataWriteFailed`, leaves in-memory records unchanged, and the worker drops the snapshot without writing image/depth files. Historical/unmarked recordings (including legacy `session.json` without `writer-session.json`) are unmarked.

## Marked output / import policy
`resolveImportProfile(sidecar_path, snapshot_name, stream, source_type, explicit_profile, decision)`:
- Sidecar exists and contains snapshot/stream: returns `apply_reverse_rows=false`, `transform="none"`, own `validation_status`, `profile="marked-sidecar"` — a second read never flips rows again. Missing snapshot/stream/source mismatch returns `SnapshotNotInSidecar`, `StreamNotInSidecar`, or `ImportProfileMismatch`; malformed/duplicate/incompatible sidecar returns `InvalidSidecar`.
- No sidecar (unmarked legacy file): empty `explicit_profile` returns `ExplicitImportProfileRequired`. Explicit profiles: `legacy-upright` -> no transform for any stream; `legacy-inverted-dp` -> `reverse-rows` only for `stream="depth"` + `source_type="DP"` (rejected for DR/color with `ImportProfileMismatch`); unknown profile -> `InvalidImportProfile`. Apply the resulting row transform at import once; never apply DP settings to DR.

## Telemetry file: `telemetry.txt`
Opened per session in the session folder (`std::wofstream`), one line per captured snapshot, flushed after every line. Default wide-stream number formatting (typically 6 significant digits; no fixed precision). Semicolon-separated fields, no header row:
```text
snapshot_name;position_x;position_y;position_z;orientation_a;orientation_b;orientation_c;linear_velocity_x;linear_velocity_y;linear_velocity_z;angular_velocity_x;angular_velocity_y;angular_velocity_z;linear_acceleration_x;linear_acceleration_y;linear_acceleration_z;angular_acceleration_x;angular_acceleration_y;angular_acceleration_z;local_scale
```
- `snapshot_name` is the formatted `ImageFileName` for the snapshot (first column; pair images by this name).
- Field groups (`TelemetryFile::Save`): `truck_placement.position` (3), `truck_placement.orientation` (3), `linear_valocity` (3), `angular_velocity` (3), `linear_acceleration` (3), `angular_acceleration` (3), `local_scale` (1) → 19 values + name = 20 `;`-separated tokens.
- **Orientation bug:** the euler stream operator in `ets2dc_telemetry.h` emits `heading;heading;roll`, so the intended pitch (`orientation_b`) is never written; treat second orientation value as duplicate heading, pitch unavailable from this serializer (M2 pending).
- Channel `world_placement` is requested as `fplacement` although the SDK declares `dplacement`; conversion/precision is unverified. No timestamps, validity flags, or units are stored in the line.
- `telemetry.txt` is written on the render thread before image buffers are dequeued/saved; files are not atomically published as a trio (M2).

- Decisions: [ADR-002](../../decisions/adr-002-depth-source-preference-and-fallback.md), [ADR-004](../../decisions/adr-004-reproducible-kiero-staging-and-writer-tests.md), [ADR-005](../../decisions/adr-005-writer-input-boundary-sidecar-and-orientation-profiles.md). M0/M1 evidence: [`m0-evidence.md`](../../implementation-plans/m0-evidence.md), [`m1-evidence.md`](../../implementation-plans/m1-evidence.md); traps in [`../rules/gotchas.md`](../../rules/gotchas.md).
