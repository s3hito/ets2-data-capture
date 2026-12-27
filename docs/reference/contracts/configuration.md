# Configuration & Naming Contracts

> **Paths:** `config.h/.cpp`, `ETS2Hook.cpp`, `ets2dc_imgui.cpp`, `utils.h`  
> **Scope:** Persistent configuration file schema, logging settings, filename template tokens, and overlay setting fields.

---

## Configuration file
- **Location:** `<Documents>\ETS2DataCapture\ETS2DataCapture.conf` (Documents from `SHGetKnownFolderPath(FOLDERID_Documents)`; folder created on demand via `GetProjectDataFolder()`). Log file: `<Documents>\ETS2DataCapture\ets2-data-capture.log`.
- **Format:** `Key=Value` UTF-8 text, one per line. Lines matching `^([^=]*)=(.*)$` are stored; lines whose key starts with `#` and non-matching lines are ignored. Keys are case-sensitive exact strings.
- **Write behavior:** `set<T>` stores value and immediately rewrites the whole file (sorted keys, `key=value\n`). `begin_save_session()` / `end_save_session()` wrap batches with a final `save()`, but `set<T>` still calls `save()` itself (`autoSave` is not consulted). Numeric reads use unchecked `std::stoi`/`stof`/`stod`; invalid values can throw. Missing key returns the caller-supplied default.

### Keys & defaults
| Key (`config.h` constant) | Type read | `config.h` default | Notes / current consumers |
|---|---|---|---|
| `ConsecutiveFrames` | int | `10` | Capture snapshots per second (`accumDelta >= 1 / ConsecutiveFrames`). GUI slider 1..30; `AppSettings` fallback is `2` when key missing. |
| `SecondsBetweenCaptures` | int | `1` | Stored/persisted/displayed (GUI slider 1..60; `AppSettings` fallback `3`) but **unused** in capture timing. |
| `ImageFolder` | wstring | `{projectFolder}data\\{year:04d}{month:02d}{day:02d}-{session:06d}\\` | Session output folder template. Read from config only (not persisted from GUI). |
| `ImageFileName` | wstring | `capture-{frame:010d}` | Per-snapshot file stem template (extension appended by writer). Read from config only. |
| `ImagefileFormat` | wstring | `bmp` | Stored but writers hardcode `.bmp` / `.depth.raw`. Read from config only. |
| `LogLevel` | string | `debug` (`config.h`) | One of `none`, `fatal`, `error`, `warning`, `info`, `debug`, `verbose`. `dllmain.cpp` bootstrap fallback when key missing is `"error"`. Unknown strings return `-1` from `LogLevelFromString`. |
| `CaptureDepth` | bool | `true` | Persisted from GUI; **note** GUI `captureDepth` is multiplied by 2 in `ETS2Hook::updateSettings()` (`captureDepth = appSettings->captureDepth * 2`), so enabled is `2` and float-depth discovery requires `captureDepth >= 2`. |
| `CaptureTelemetry` | bool | `true` | Persisted from GUI; line written per snapshot when true. |
| `LastSession` | int | `0` | Incremented and persisted when capture starts a new session (`capturing == 1`); first session is `1`. Also used as `stats.session` initial value. |
| `ColorOrientation` | string | `top-down` | Source row order for BMP capture: `top-down`, `bottom-up`, or `unknown` (case-insensitive). Default reflects observed upright BMP; used only by color codec. |
| `DpOrientation` | string | `bottom-up` | Source row order for DP depth-stencil capture: `top-down`, `bottom-up`, or `unknown`. Default corrects observed inverted DP profile by reversing rows once; never inherited by DR. |
| `DrOrientation` | string | `unknown` | Source row order for DR real-depth capture: `top-down`, `bottom-up`, or `unknown`. Default `unknown` keeps output unverified until explicit config/M3 validation; does not inherit DP settings. |

- GUI `AppSettings::SaveSettings()` persists only `ConsecutiveFrames`, `SecondsBetweenCaptures`, `CaptureDepth`, `CaptureTelemetry`, `LogLevel` (batch save). `Simulate (log only)` and start/stop are runtime-only. Orientation keys are config-file only (read once in `ETS2Hook` ctor); invalid values log an error and are treated as `unknown` (unverified).
- Session sidecar output/import behavior is specified in [`dataset-formats.md`](dataset-formats.md#session-sidecar-writer-sessionjson) (`writer-session.json`, schema v1, import profiles for unmarked files).

## Logging
- `plog` rolling file appender (`plog::RollingFileAppender<plog::TxtFormatter>`) to `ets2-data-capture.log`, plus `AppLog` ImGui appender (`AppLog::appLog`) at severity from `LogLevel`.
- `ets2dc_utils::logLevels = {"none", "fatal", "error", "warning", "info", "debug", "verbose"}`; index maps to `plog::Severity`.
- Any GUI setting change calls `ETS2Hook::updateSettings()`, which sets `plog::get()->setMaxSeverity(...)` and sets `capturing = appSettings->isCapturing ? 1 : 0` — changing log level while capturing restarts the session (resets frame counters, bumps `LastSession`, recreates session folder/telemetry file). See [`../rules/gotchas.md`](../../rules/gotchas.md).

## Filename template tokens
`snapshot_stats::formatted(std::wstring format)` uses `fmt::format` with named arguments (wide strings):

| Token | Value |
|---|---|
| `{session}` | Current session number (`unsigned`; starts at `LastSession`, incremented at session start) |
| `{frame}` | Frames captured in current session (`unsigned`, incremented per snapshot) |
| `{snapshot}` | Unused counter (stays `0`) |
| `{totalFramesCaptured}` | `stats.total_frames` (`unsigned`) |
| `{totalSnapshotsTaken}` | Unused counter (stays `0`) |
| `{timestamp}` | Snapshot time as Unix epoch milliseconds (`system_clock`) |
| `{year}`, `{month}`, `{day}` | Local date components from snapshot time |
| `{hour}`, `{minute}`, `{second}`, `{millisecond}` | Time components from snapshot time |
| `{documentsFolder}` | Resolved Documents folder path (no trailing separator added explicitly) |
| `{projectFolder}` | `<Documents>\ETS2DataCapture\` (already ends with `\`) |

- Default combined path: `{projectFolder}data\{YYYYMMDD}-{session:06d}\` + `ImageFileName` (e.g. `20261227-000001\capture-0000000001`), then writer appends `.bmp` / `.depth.raw`.
- Folder is created recursively (`std::filesystem::create_directories`) when the session starts; failure is logged by `GenerateFileFormatString`, and formatting exceptions in `GenerateFileName` fall back to config defaults.
- `snapshotId = stats.formatted(imageFileName)` is written as the first field of `telemetry.txt` lines.

## Overlay/input controls (current behavior)
- Toggle settings overlay with **Ctrl + `` ` ``** (`VK_OEM_3` = `0xC0`, requires `VK_CONTROL` held) in the game window; `imGuiDrawEnabled` starts `false`.
- Overlay only renders while the game is paused/menu (`ets2dc_telemetry::output_paused == true`) and `imGuiDrawEnabled`; raw mouse capture (`RegisterRawInputDevices`, `RIDEV_NOLEGACY`) starts while overlay is open and ends otherwise/while capturing.
- Controls: `Show log window`, `Show ImGui demo`, `Log level`, `FPS recorded` (1..30), `Seconds between snapshots` (1..60), `Capture depth`, `Capture telemtry`, `Simulate (log only)`, `Start capturing`/`Stop capturing`; counters: total frames captured since start, current session, current frame.
- Decision: [`../../decisions/adr-002-depth-source-preference-and-fallback.md`](../../decisions/adr-002-depth-source-preference-and-fallback.md) for depth capture flag behavior; traps in [`../rules/gotchas.md`](../../rules/gotchas.md).
