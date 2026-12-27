# ADR-005: Explicit writer boundary, session sidecar and orientation profiles

- **Status:** Accepted
- **Date:** 2026-12-27
- **Scope / Context:** M1 writer correction: CPU codec input validation, legacy-format encoding fixes, orientation configuration, versioned session sidecar and unmarked-recording import policy.

---

## Context
M0 froze the legacy byte layouts and reproduced writer defects with `XFAIL` tests: row pitch ignored, BMP padding/header math wrong, DR extrema initialized to `1/0`, orientation undocumented, and no metadata describing what was written. The writer also needed to keep `ETS2Hook.cpp` texture selection/timing/fallback unchanged while the hook selected DP vs DR separately. Historical DP recordings (sessions 7–12) are row-inverted relative to BMP; DR was not live-validated. Training-data collection remains paused until source validation.

## Decision(s)
### 1. CPU-only explicit input boundary and error results
- `capture_writers.h/.cpp` accepts `ColorInput`/`DepthInput` with source pointer+length, dimensions, byte pitch, resource/view `PixelFormat`, subresource, sample count and `SourceOrientation`. Validation happens before memory access or header narrowing and returns explicit `CaptureResult` codes/messages (`ZeroDimensions`, `PitchTooSmall`, `TruncatedSpan`, `UnsupportedResourceFormat`, `UnsupportedViewFormat`, `FormatMismatch`, `MultisampleUnsupported`, `UnsupportedSubresource`, `HeaderOverflow`, `NoFiniteSamples`, `IoOpenFailed`, `IoWriteFailed`).
- Supported views are concrete `R8G8B8A8_UNORM`/`B8G8R8A8_UNORM` color (resource may be matching typeless), `D24_UNORM_S8_UINT` DP (resource may be `R24G8_TYPELESS`), and `R16G16B16A16_FLOAT` DR only. Only subresource 0 and sample count 1 are accepted.
- `TextureBuffer` remains the D3D11 staging/Map adapter; `ETS2Hook` additionally records the bound RTV/DSV view formats alongside retained resources without changing selection, timing or fallback order.

### 2. Orientation configuration with explicit unverified state
- New config keys in `config.h`: `ColorOrientation` default `top-down`, `DpOrientation` default `bottom-up` (observed inverted DP profile; output reverses rows once), `DrOrientation` default `unknown` (DR never inherits DP settings). Accepted values: `top-down`, `bottom-up`, `unknown` (case-insensitive); invalid values log an error and become `unknown`.
- Known orientations produce top-left output (`x` right, `y` down) with `applied_transform` `none` or `reverse-rows` and `validation_status: verified`. `unknown` writes natural source rows with `applied_transform: none`, `output_origin: unknown`, `validation_status: unverified`; it never silently gains a verified origin.

### 3. Corrected legacy encodings
- BMP: RGBA8/BGRA8 to 24-bit BGR, negative height, zero-padded stride `(3*W+3)&~3`, pixel offset 54, header `img_size`/`size` derived from actual padded payload.
- DP: validated D24 layouts, strip high stencil byte, emit low 24 bits little-endian, normalized extrema over all codes, offset 28, length `28 + 3*W*H`.
- DR: copy third RGBA16F half bits unchanged, compute finite min/max ignoring NaN/Inf, count `invalid_samples`; if `finite_samples == 0`, return `NoFiniteSamples` and emit no file (`no_finite_samples` is defined in codec/sidecar stats metadata).
- Cross-file commit/atomicity is deferred to M2; palette/projection/distance conversion stays outside the writer.

### 4. Versioned session sidecar and import policy
- Worker writes `<session>/writer-session.json` (`schema: ets2dc.writer-session`, `schema_version: 2` after review update, `writer_revision: ets2dc-capture-writer/1.0`) **before** image/depth files for each accepted snapshot. Profiles contain per-stream `source_type`, `resource_format`, `view_format`, `width`, `height`, `input_pitch`, `input_orientation`, `applied_transform`, `output_origin`, `validation_status`, `orientation_confirmation`; snapshots map unique `name`/`profile_id`/files and depth stats. `validation_status: verified` means offline codec/layout checks for the configured orientation; `orientation_confirmation: configured` distinguishes it from independently live-confirmed orientation.
- Reopening/revisiting a session directory loads/validates existing sidecar metadata or refuses reuse without truncating it; duplicate snapshot identifiers are rejected (`DuplicateSnapshotId`); a changed stream layout/source type creates a new profile record. Same-profile snapshots append incrementally at the JSON tail; profile changes rewrite the full document. Sidecar I/O failures return `MetadataWriteFailed`/`MetadataReadFailed`/`InvalidSidecar` and `ETS2Hook::saveBuffer` refuses to write the snapshot's image/depth files.
- `resolveImportProfile`/`loadSessionSidecar` in `session_metadata.*` treat sidecar-marked output as already transformed (second read applies no flip) and require an explicit profile for unmarked legacy files (`legacy-upright` or DP-only `legacy-inverted-dp`; DP profile is rejected for DR/color).

## Consequences
- Offline tests cover widths 3/4/1919, tight/padded pitches, top-down/bottom-up/unknown, RGBA8/BGRA8/DP/DR, bounds errors, sidecar profile changes/errors and marked/unmarked import; legacy reader fixtures remain.
- Defaults reflect observed legacy BMP/DP evidence, not fresh live ETS2 verification; DR defaults to unverified and a fresh in-game color/depth/sidecar pair is still required before claiming live correction (M3).
- M2 must add all-or-nothing publication/recovery around sidecar+image+depth writes and fix remaining ownership/queue/lifecycle defects.
