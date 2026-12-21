# ETS2 Data Capture

A Windows DLL plugin for **Euro Truck Simulator 2** (and, by design, American Truck Simulator — see `ets2dc_telemetry.cpp`) that hooks the game's DirectX 11 renderer and the SCS Telemetry SDK to capture, as you drive:

- **Color frames** (BMP screenshots of the back buffer)
- **Depth maps** (raw depth buffers — either the 24-bit depth-stencil buffer or the game's real `R16G16B16A16_FLOAT` depth buffer)
- **Telemetry** (truck world placement, linear/angular velocity and acceleration, local scale) written as a semicolon-separated text file synchronized with each snapshot

The DLL is automatically loaded by the game via the official SCS Telemetry SDK plugin mechanism, and provides an in-game ImGui overlay to start/stop capture, tune capture frequency, and watch logs.

> [!WARNING]
> This software is highly experimental and not suitable for production environments. It was built as a degree final project to generate the [ETS2 Dataset](https://ets2-dataset.dmariaa.es) used to train depth-estimation neural networks.

---

## Core Functionality (high level)

1. **Game integration through the SCS Telemetry SDK**
   - Exports `scs_telemetry_init` / `scs_telemetry_shutdown` (see `ETS2DataCapture.def` and `dllmain.cpp`), which is what the game looks for in `plugins/*.dll`.
   - Registers telemetry event callbacks (`frame_start`, `frame_end`, `paused`, `started`) and channel callbacks (truck `world_placement`, `local_linear_velocity`, `local_angular_velocity`, `local_linear_acceleration`, `local_angular_acceleration`, `local_scale`).
   - Pause/start events suppress capture while in menus or paused, and are also used to know when the in-game GUI is safe to draw.

2. **DirectX 11 hooking via [kiero](kiero/)**
   - `ets2dc_dx11hook.cpp` initializes kiero for D3D11 and binds hooks to vtable slots:
     - `8` → `Present`
     - `23` → `CreateTexture2D`
     - `74` → `Draw`
     - `111` → `ClearRenderTargetView`
     - `114` → `ClearDepthStencilView`
   - `ETS2Hook` (in `ETS2Hook.cpp`) is the singleton that implements all hook behavior, capture state machine, ImGui rendering and input interception.
   - **kiero configuration:** `kiero/kiero.h` must have `KIERO_INCLUDE_D3D11 1` and `KIERO_USE_MINHOOK 1`. If either is `0`, `kiero::init(D3D11)` fails with `NotSupportedError` (logged as `Kiero DX11 initialization failed... DX11 not hooked`) and no hooks — including the ImGui settings window — are installed. Because `kiero/` is a submodule, re-apply this edit after re-checking out or updating the submodule.

3. **Frame capture pipeline**
   - While capturing, the hook tracks render/depth textures from the game's draw calls:
     - `DrawHook` grabs the currently bound render target view and depth-stencil view resources (`OMGetRenderTargets`) right before the main scene draw — the last draw revealing the final render target/depth buffer. The depth-stencil buffer is kept as a fallback depth source.
     - `ClearRenderTargetViewHook` looks for the "real" depth texture (an `R16G16B16A16_FLOAT` render target), preferring the second clear of a frame but accepting other clears of float targets as candidates.
     - `ClearDepthStencilViewHook` is present but currently just passes through.
   - `PresentHook` drives a delta-time accumulator: a snapshot is taken whenever `accumDelta >= 1 / ConsecutiveFrames` (i.e. at the configured capture FPS). It also holds the capture state machine (`capturing`: 0 = off, 1 = just restarted, 2 = running).
   - Snapshots are copied into a `TextureBuffer` (a `D3D11_USAGE_STAGING` texture) on the render thread and pushed into a bounded `moodycamel::ReaderWriterQueue` (capacity 100). A dedicated background `saveBuffer()` thread dequeues and writes images to disk so the game thread is not blocked by file I/O.
   - `SnapshotData` owns the color/depth `TextureBuffer`s and metadata for one snapshot.

4. **In-game ImGui overlay**
   - Rendered inside the `Present` hook only while the game is paused (`ets2dc_telemetry::output_paused`) and the overlay is enabled.
   - Toggle with **Ctrl** + `` ` `` (the backtick/tilde key, virtual-key code `0xC0` / `VK_OEM_3`, while CTRL is held). The window procedure of the game window is subclassed (`SetWindowLongPtr(GWLP_WNDPROC)`) to intercept this key and route input to ImGui while the GUI is open.
   - While the GUI is open, raw mouse input is captured with `RegisterRawInputDevices` (`RIDEV_NOLEGACY`) and converted to ImGui mouse button state.
   - Overlay controls: start/stop capture, **FPS recorded** (`ConsecutiveFrames`), **Seconds between snapshots**, **Capture depth**, **Capture telemetry**, **Simulate (log only)**, log level, show log window, show ImGui demo window, plus counters for total frames / session / current frame.
   - An `AppLog` plog appender shows log messages in an ImGui log window with filtering.

5. **Configuration and logging**
   - Simple `Key=Value` config file persisted to disk; values can be set from the GUI or read at startup.
   - Logging through [plog](plog/) with rolling file appender + the ImGui log appender.

---

## Low-Level Specifics

### Entry point (`dllmain.cpp`)
- First `scs_telemetry_init` call loads the config, initializes plog (rolling file + `AppLog`), initializes telemetry, then initializes the DX11 hook (`ets2dc_dx11hook::init()`), which blocks until kiero succeeds.
- `scs_telemetry_shutdown` destroys the hook and unbinds kiero.

### Telemetry channels (`ets2dc_telemetry.cpp`)
- Only accepts `SCS_TELEMETRY_VERSION_1_00`; warns (but continues) on unknown game IDs or mismatched major versions.
- Uses `SCS_TELEMETRY_CHANNEL_FLAG_no_value` (callbacks are invoked with `value == nullptr` when the channel becomes unavailable; handlers zero the stored field in that case).
- Generic channel registration macro passes a pointer to the destination field as the callback `context`.
- Telemetry state struct:

| Field | Type |
|---|---|
| `truck_placement` | `scs_value_fplacement_t` |
| `linear_valocity` / `angular_velocity` | `scs_value_fvector_t` |
| `linear_acceleration` / `angular_acceleration` | `scs_value_fvector_t` |
| `local_scale` | `scs_value_float_t` |

### Output formats (`TextureBuffer.cpp`)
- **Color** → `<name>.bmp`: custom 54-byte `BMHead` BMP writer (24-bit BGR, bottom-up rows).
- **DepthBuffer** → `<name>.depth.raw`: custom `DEPTHHead` with magic `DP`, 24-bit depth (3 bytes per pixel re-packed from the low 24 bits of a 32-bit texel), plus `min_val`/`max_val` normalized 0..1.
- **RealDepthTexture** → `<name>.depth.raw`: `DEPTHHead` with magic `DR`, 16-bit half-float depth per pixel (`half.hpp`), extracted as the `z` component of an `R16G16B16A16_FLOAT` texel, with `min_val`/`max_val`. Uses `DEPTHHead::offset = 28` (7 × 4-byte fields) and header size as defined in the struct — parses the raw file header before the pixel data.
- Note: the configured `ImagefileFormat` value is stored but the writers currently hardcode `.bmp` / `.depth.raw` extensions.

### Telemetry file (`TelemetryFile.cpp`)
- Per-session file named `telemetry.txt` in the same folder as the images.
- One line per snapshot, `;`-separated:
  `snapshot_name;position(x;y;z);orientation(heading;pitch;roll);linear_velocity;angular_velocity;linear_acceleration;angular_acceleration;local_scale`
- Stream operators for SCS vectors/floats are defined inline in `ets2dc_telemetry.h` (values inside a vector are `;`-separated too).

### File naming and folders (`utils.h` / `snapshot_stats::formatted`, `config.h`)
- Uses `fmt::format` (via [fmt](fmt/)) with named arguments. Available placeholders in format strings:
  `{session}`, `{frame}`, `{snapshot}`, `{totalFramesCaptured}`, `{totalSnapshotsTaken}`, `{timestamp}`, `{year}`, `{month}`, `{day}`, `{hour}`, `{minute}`, `{second}`, `{millisecond}`, `{documentsFolder}`, `{projectFolder}`.
- Defaults:
  - `ImageFolder` = `{projectFolder}data\{year:04d}{month:02d}{day:02d}-{session:06d}\`
  - Note: `{projectFolder}` already ends with a backslash, so the default template does not add another separator.
  - `ImageFileName` = `capture-{frame:010d}`
  - `projectFolder` = `%USERPROFILE%\Documents\ETS2DataCapture\`
- Each capture session increments `LastSession` in the config and creates its output folder if needed.

### Configuration file
- Location: `%USERPROFILE%\Documents\ETS2DataCapture\ETS2DataCapture.conf` (same folder is created on demand).
- Log file: `%USERPROFILE%\Documents\ETS2DataCapture\ets2-data-capture.log`.
- Keys (`config.h`): `ConsecutiveFrames` (capture FPS, default 10), `SecondsBetweenCaptures` (default 1), `ImageFolder`, `ImageFileName`, `ImagefileFormat` (`bmp`), `LogLevel` (`none|fatal|error|warning|info|debug|verbose`, default `debug`), `CaptureDepth` (default true), `CaptureTelemetry` (default true), `LastSession` (default 0).
- Lines starting with `#` and lines not matching `^([^=]*)=(.*)$` are ignored when loading.
- `TelemetryFile` and the hook's capturing state are initialized via config; the GUI writes changed settings back with a batched save (`begin_save_session` / `end_save_session`).

### Notes / known quirks
- Capture session folders are created recursively (`data\<timestamp>-<session>\`) when capture starts. If folder creation or file opening fails, the error is logged instead of passing a null stream to `fwrite`.
- `updateSettings()` multiplies the GUI `captureDepth` flag by 2 (so enabling depth capture yields `captureDepth == 2`). Each frame prefers the float `RealDepthTexture` candidate; if none was cleared (for example, the game only issues one `ClearRenderTargetView` call per frame), it falls back to the depth-stencil buffer (`DepthBuffer`) so capture still proceeds instead of logging "Depth or Render buffer not grabbed" indefinitely. The log reports which source was used.
- `SaveSettings()` persists only a subset of settings (FPS, seconds between snapshots, depth, telemetry, log level); image folder/name/format are read-only from the config file.
- `discarded-code.cpp` contains abandoned experiments (DirectInput8 hooking and older texture-capture code) and is not part of the active flow.
- `log.h` provides legacy debug console helpers (`DEBUG_INIT`, `DEBUG_PRINT`) that are unused by the main flow.
- `imGuiDrawEnabled` starts as `false`; the overlay is toggled at runtime with the shortcut (and only renders while the game is paused). `ETS2Hook::initInput` is only reached after kiero binds `Present` and the first present triggers `ETS2Hook::Init`.

---

## Project Layout

| Path | Purpose |
|---|---|
| `dllmain.cpp` | DLL entry, SCS telemetry init/shutdown exports, logging/config bootstrap |
| `ETS2Hook.h/.cpp` | Main hook class: capture state machine, DX11 hooks, ImGui, input, snapshot queue, file naming |
| `ets2dc_dx11hook.h/.cpp` | kiero initialization and low-level hook trampolines |
| `ets2dc_telemetry.h/.cpp` | SCS Telemetry SDK channel/event registration and state storage |
| `ets2dc_imgui.h/.cpp` | ImGui settings window (`AppSettings`) and log window appender (`AppLog`) |
| `TextureBuffer.h/.cpp` | GPU staging texture capture and `.bmp` / `.depth.raw` writers |
| `TelemetryFile.h/.cpp` | `telemetry.txt` writer |
| `config.h/.cpp` | `Key=Value` configuration manager |
| `utils.h/.cpp` | Paths, error messages, log-level parsing, `snapshot_stats` formatting |
| `half.hpp` | Half-float header-only library (for real depth) |
| `scs_sdk_1_12/` | SCS Telemetry SDK 1.12 headers (ETS2 / ATS) |
| `imgui/` | Dear ImGui sources (DX11 + Win32 backends) |
| `kiero/`, `plog/`, `fmt/`, `date/`, `readerwriterqueue/` | Git submodules (see `.gitmodules`) |
| `PropertySheet.props` | Shared VS property sheet: include paths and post-build copy destination |

---

## Game Version Requirements

- **Game:** Euro Truck Simulator 2 (Steam or retail), 64-bit build (`Release|x64` is the intended configuration). American Truck Simulator is partially supported by the telemetry code path (`SCS_GAME_ID_ATS`) but the project targets ETS2.
- **Minimum practical version: ETS2 patch 1.36 or newer.** The plugin hooks DirectX 11 vtable functions and only works when the game runs on the **DX11 renderer**; ETS2 1.36 is the release where DX11 became the default Windows renderer (1.35 offered it as experimental via `-rdevice dx11`). The bundled SDK's newest telemetry definition is `SCS_TELEMETRY_EUT2_GAME_VERSION_1_16`, which the header maps to **Patch 1.36** (`scs_sdk_1_12/include/eurotrucks2/scssdk_telemetry_eut2.h`). Older versions below the minimum are accepted with a warning (`SCS_TELEMETRY_EUT2_GAME_VERSION_1_00` = ETS2 1.0), but DX9-era builds will not be hooked.
- **Telemetry API negotiation:** the plugin only accepts `SCS_TELEMETRY_VERSION_1_00` and returns `SCS_RESULT_unsupported` otherwise (`ets2dc_telemetry.cpp`). The game negotiates downward from its current API version (`SCS_TELEMETRY_VERSION_CURRENT` = 1.01 in the bundled SDK), so the minor 1.01 bump does not break loading. Future game major-version jumps produce a warning but are still attempted.
- **Bundled SDK:** SCS Telemetry SDK **1.12** (`scs_sdk_1_12/`); game-versions implemented for ATS = 1.03 (also Patch 1.36).
- **Tested era:** the repository's last activity is September 2021, i.e. ETS2 ~1.41.x with VS 2019 / v142.
- **No Steam requirement for the hook itself** (the DLL can be placed in any game install's `bin/win_x64/plugins` folder); the default post-build copy targets the Steam install path from `PropertySheet.props`.

## Requirements & Setup

### Prerequisites
- **Windows 10 x64** (the DLL targets DirectX 11)
- **Visual Studio 2019** with the **v142** platform toolset and Windows 10 SDK (project settings: `WindowsTargetPlatformVersion=10.0`, C++17 for `Release|x64`)
- **Windows SDK / DirectX SDK headers** for D3D11, WIC (`wincodec.h`), `ShlObj`, `Shlwapi` (linked automatically; `d3d11.lib` via `#pragma comment`, `shlwapi.lib` in `config.cpp`)
- **Euro Truck Simulator 2 (Steam)** installed under the path configured in `PropertySheet.props`
- All git submodules initialized:
  ```powershell
  git clone --recurse-submodules <repo-url>
  # or, in an existing clone:
  git submodule update --init --recursive
  ```
  Submodules: `plog`, `kiero`, `fmt`, `date`, `readerwriterqueue` (and `tools/dataset-viewer`, which is fetched over SSH and only needed for the companion dataset viewer).
- `imgui/` and `scs_sdk_1_12/` are vendored directly in the repository (not submodules) and are included as-is.

### Build configuration (`PropertySheet.props`)
The shared property sheet defines the environment needed by the build and post-build step; adjust these paths to match your machine:

```xml
<BOOST_ROOT>C:\Program Files\boost\boost_1_75_0\</BOOST_ROOT>
<ETS2_DATA_FOLDER>$(USERPROFILE)\Documents\Euro Truck Simulator 2</ETS2_DATA_FOLDER>
<ETS_PROGRAM_FOLDER>$(ProgramFiles)\Euro Truck Simulator 2\bin\win_$(PlatformShortName)</ETS_PROGRAM_FOLDER>
<ETS_STEAM_PROGRAM_FOLDER>$(ProgramFiles)\Steam\steamapps\common\Euro Truck Simulator 2\bin\win_$(PlatformShortName)</ETS_STEAM_PROGRAM_FOLDER>
```

It also adds `fmt\include`, `plog\include`, `date\include` (and `BOOST_ROOT`) to the include path.

### Build & install
1. Open `ETS2DataCapture.sln` in Visual Studio 2019 (choose `Release|x64` for the game's 64-bit binary; `Win32` configurations exist but the plugin must match the game architecture).
2. Build the solution. The post-build event copies the produced DLL into the game's `plugins` folder:
   ```
   xcopy /R /Y "$(ProjectDir)$(PlatformShortName)\$(Configuration)\$(ProjectName).dll" "$(ETS_STEAM_PROGRAM_FOLDER)\plugins"
   ```
   (in the `.vcxproj` this points to the Steam path; `PropertySheet.props` also copies to the retail path if applicable.)
3. Launch Euro Truck Simulator 2. The DLL is loaded automatically because it exports `scs_telemetry_init` / `scs_telemetry_shutdown` via `ETS2DataCapture.def`.
4. Make sure the game runs on **DirectX 11** (the hook only supports D3D11).

### Using it
- Get into the game world, drive, and pause / open a menu, then press **Ctrl** + `` ` `` to open the settings window.
- Pick capture FPS (`FPS recorded`), interval in seconds, whether to capture depth/telemetry, and press **Start capturing**. Unpause the game to begin recording.
- Captured data lands in `%USERPROFILE%\Documents\ETS2DataCapture\data\<date>-<session>\` by default:
  - `capture-<frame>.bmp` — color frames
  - `capture-<frame>.depth.raw` — depth maps (see formats above)
  - `telemetry.txt` — per-frame telemetry lines
- The log is at `%USERPROFILE%\Documents\ETS2DataCapture\ets2-data-capture.log`.

> The dataset viewer referenced in `.gitmodules` lives in `tools/dataset-viewer` (`git@github.com:dmariaa/ets2-dataset-viewer.git`).

---

## License

GNU General Public License v3.0 — see [LICENSE](LICENSE).
