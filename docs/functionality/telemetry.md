# Telemetry SDK Integration — Functionality Map

> **Project:** `ETS2DataCapture.vcxproj` (header/source in repo root)  
> **Responsibility:** Register SCS Telemetry SDK events/channels and store latest channel values in a global `telemetry_state`; provide stream serialization for telemetry files. Does not manage capture sessions or image output.

---

### SDK integration & state
- [`ets2dc_telemetry.h`](../../ets2dc_telemetry.h):
  Includes ETS2 and ATS SDK headers; defines `namespace ets2dc_telemetry` with `telemetry_state` fields: `truck_placement` (`scs_value_fplacement_t`), `linear_valocity` (typo in field name; `scs_value_fvector_t`), `angular_velocity`, `linear_acceleration`, `angular_acceleration` (`scs_value_fvector_t`), `local_scale` (`scs_value_float_t`). Exposes `extern bool output_paused` (initialized `true`) and `extern telemetry_state telemetry`; declares `init(...)`, callbacks `telemetry_frame_start`, `telemetry_frame_end`, `telemetry_pause`, and `telemetry_store_*` handlers. Also defines inline `operator<<` for `scs_value_fvector_t`, `scs_value_euler_t`, `scs_value_float_t` (wide + narrow).
  **Invariant / bug:** both euler stream operators write `heading << ';' << heading << ';' << roll` (pitch is never emitted).
- [`ets2dc_telemetry.cpp`](../../ets2dc_telemetry.cpp):
  - `init(version, params)` accepts only `SCS_TELEMETRY_VERSION_1_00` (returns `SCS_RESULT_unsupported` otherwise). Logs game id/version; warns on unknown game, ETS2 game version below `1_00` or major above `VERSION_CURRENT`, ATS equivalents (SDK 1.12 headers map newest implemented EUT2 version to patch 1.36; ATS 1.03 also patch 1.36). Registers events `frame_start`, `frame_end`, `paused`, `started` (all must succeed else logs and returns `SCS_RESULT_generic_error`). Registers channels with `SCS_TELEMETRY_CHANNEL_FLAG_no_value` via `register_channel` macro, passing field pointer as callback context:
    `TRUCK_CHANNEL_world_placement` as `fplacement` → `truck_placement` (SDK header declares channel type `dplacement`; registration result is not checked),
    `local_linear_velocity` (fvector), `local_angular_velocity` (fvector), `local_linear_acceleration` (fvector), `local_angular_acceleration` (fvector), `CHANNEL_local_scale` (float).
  - `telemetry_pause` sets `output_paused = (event == SCS_TELEMETRY_EVENT_paused)` (called for both paused and started events; logs state).
  - `telemetry_frame_start` / `telemetry_frame_end` are currently empty stubs (frame timing is ignored).
  - `telemetry_store_fplacement`, `telemetry_store_dplacement`, `telemetry_store_float`, `telemetry_store_s32`, `telemetry_store_orientation`, `telemetry_store_fvector`: assert context; when `value != nullptr` assert matching value type and copy into storage; when `value == nullptr` (no_value flag) zero the stored fields.
  - State is written by SDK callbacks and read by `ETS2Hook`/`TelemetryFile` without locking/timestamps (threading/coherence assumptions unverified; proposal P0).

### Consumers
- `ETS2Hook::CaptureBlock` reads `ets2dc_telemetry::output_paused` for capture gating (`IsCapturing`) and overlay rendering; `PauseBlock` gates ImGui on it.
- `ETS2Hook::TakeScreenshot2` calls `telemetryFile->Save(snapshotId, ets2dc_telemetry::telemetry)` on the render thread and logs position/orientation at debug level.
- `TelemetryFile.cpp` serializes `telemetry_state` into `telemetry.txt`; format contract in [`../reference/contracts/dataset-formats.md`](../reference/contracts/dataset-formats.md).
- Decisions/rules: [`../rules/gotchas.md`](../rules/gotchas.md) (orientation bug, dplacement mismatch), [`../implementation-plans/rewrite-proposal.md`](../implementation-plans/rewrite-proposal.md) P0.
