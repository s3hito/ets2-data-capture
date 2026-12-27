# Capture & Output Writers — Functionality Map

> **Project:** `ETS2DataCapture.vcxproj` (header/source in repo root)  
> **Responsibility:** Copy GPU textures into staging memory, validate/encode color/depth payloads and headers, write versioned session sidecar metadata and `telemetry.txt` lines. Does not choose which textures to capture or schedule sessions.

---

### GPU staging & pixel/depth encoding
- [`TextureBuffer.h`](../../TextureBuffer.h) / [`TextureBuffer.cpp`](../../TextureBuffer.cpp):
  - GPU staging adapter only: stores original texture `D3D11_TEXTURE2D_DESC`, passed RTV/DSV `viewFormat`, and configured `SourceOrientation`, switches to `D3D11_USAGE_STAGING`/CPU read, `CopyResource`, `Map(READ)`; create/map failure logs, sets `type = Invalid`, `valid = false`. Still does not call `Unmap` (M2 ownership work).
  - Builds explicit `ets2dc_capture::ColorInput`/`DepthInput` (mapped bytes + computed span length, width/height, `RowPitch`, resource/view `PixelFormat` mapping, subresource 0, sample count from desc, orientation) and calls CPU codecs.
  - `analyze(StreamMetadata&, DepthStats*)` validates/analyzes without writing (used by worker to prepare sidecar); `save(const char*)` returns `CaptureResult`, writes `.bmp`/`.depth.raw`, logs rejected errors. `GetSize()` unchanged.
- [`capture_writers.h`](../../capture_writers.h) / [`capture_writers.cpp`](../../capture_writers.cpp):
  - CPU-only codec boundary (no D3D11/Windows includes) with packed legacy headers `BMHead` (54 bytes), `DEPTHHead` (28 bytes), `RealDepthData` (8 bytes), `PixelFormat`/`SourceOrientation`/`CaptureErrorCode`/`CaptureResult`, `StreamMetadata`, `ColorInput`/`DepthInput`, `ColorOutputInfo`/`DepthOutputInfo`/`DepthStats`.
  - **Validation before access:** null data, zero dims, signed-32-bit header overflow, row pitch < active row bytes, truncated final active row span, unsupported resource/view format or mismatch, MSAA (`sample_count != 1`), non-zero subresource. Returns explicit `CaptureResult { code, message }`; validation errors create no file and write failures remove partial output.
  - **Color (`writeColorBmp`):** RGBA8/BGRA8 (and matching typeless resource) -> 24-bit BGR rows, negative height, stride `(3*W+3)&~3`, zero padding, offset 54, corrected `img_size`/`size`. Row orientation maps output row y to source row y (`top-down`) or `H-1-y` (`bottom-up`).
  - **DP (`writeDepthDp`):** only `D24_UNORM_S8_UINT` view (resource same or `R24G8_TYPELESS`); strips high stencil byte; emits low 24 bits LE; computes normalized min/max; orientation row permutation; offset 28, `28 + 3*W*H`.
  - **DR (`writeDepthDr`):** only `R16G16B16A16_FLOAT` resource/view; copies z half bits unchanged; finite-only extrema; counts `finite_samples`/`invalid_samples`; `finite_samples == 0` sets `no_finite_samples=true`, returns `NoFiniteSamples`, writes no file; offset 28, `28 + 2*W*H`.
  - Metadata strings record source type, resource/view formats, dimensions, pitch, input orientation, `applied_transform` (`none`/`reverse-rows`), `output_origin` (`top-left` or `unknown`), `validation_status` (`verified` or `unverified`).
- [`session_metadata.h`](../../session_metadata.h) / [`session_metadata.cpp`](../../session_metadata.cpp):
  - `SessionSidecar`: writes/updates `<session>/writer-session.json` (`schema_version: 1`, `writer_revision`) before output files for each snapshot; stores per-stream profiles and snapshot mappings/depth stats; source layout/type change creates a new profile id; metadata write failure rolls back in-memory records and returns `MetadataWriteFailed`.
  - `loadSessionSidecar` (minimal JSON parser) and `resolveImportProfile`: marked output returns no further flip (`profile="marked-sidecar"`); unmarked recordings require explicit `legacy-upright` or DP-only `legacy-inverted-dp`; DP profile rejected for DR/color; sidecar missing snapshot/stream/source mismatch errors explicit.
- [`half.hpp`](../../half.hpp): header-only half-float library used by `RealDepthData`/DR payload. Not first-party authored.
- [`tests/`](../../tests/):
  - `CaptureWriterTests.vcxproj` (CPU-only x64 Debug/Release); `independent_reader.h/.cpp` (explicit LE offsets, declared vs actual lengths, no production structs/row math); `capture_writer_tests.cpp` (legacy reader fixtures + M1 matrix for widths 3/4/1919, tight/padded pitches, both orientations, RGBA8/BGRA8/DP/DR, error bounds, sidecar/import, optional read-only session 12).
  - `generate_legacy_goldens.py` + frozen `fixtures/legacy/` remain historical reader fixtures for widths 3/4/1919; writer tests no longer expect legacy buggy bytes.
  - Current expected run: `passed=51 skipped=0 failed=0` with session 12 fixture present; `passed=49 skipped=2 failed=0` without it.

### Telemetry file writer
- [`TelemetryFile.h`](../../TelemetryFile.h):
  Declares `TelemetryFile` wrapping `std::wofstream` with `SEPARATOR ';'`; ctor takes `const wchar_t*`; `Save(const std::wstring snapshot_name, telemetry_state telemetry)`.
- [`TelemetryFile.cpp`](../../TelemetryFile.cpp):
  Opens file in constructor (logs error via `PLOGE` if open fails). `Save` returns silently if not open; writes `snapshot_name;position;orientation;linear_velocity;angular_velocity;linear_acceleration;angular_acceleration;local_scale\n` using inline SCS stream operators from `ets2dc_telemetry.h`; calls `file.flush()` after every line. Destructor flushes and closes. Orientation operator bug (`heading;heading;roll`) lives in [`ets2dc_telemetry.h`](../../ets2dc_telemetry.h) — see [`telemetry.md`](telemetry.md).

### Key flows / seams
- `ETS2Hook::TakeScreenshot2` creates `TextureBuffer` objects with captured view format + configured orientation and calls `TelemetryFile::Save` before enqueueing the snapshot; `saveBuffer()` analyzes color/depth, writes sidecar via `SessionSidecar::prepareSnapshot`, then calls `TextureBuffer::save(fileName)` on the worker thread (adapter delegates to `capture_writers.*`). Analysis/sidecar failure drops the snapshot without writing images.
- Tests: `powershell -ExecutionPolicy Bypass -File scripts/test.ps1 -Configuration Debug` (no expected `XFAIL`s remain after M1).
- Output/sidecar/import contract: [`../reference/contracts/dataset-formats.md`](../reference/contracts/dataset-formats.md). M1 evidence: [`../implementation-plans/m1-evidence.md`](../implementation-plans/m1-evidence.md).
