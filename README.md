# ETS2 Data Capture

A Windows DLL plugin for **Euro Truck Simulator 2** that hooks the game's DirectX 11 renderer and the SCS Telemetry SDK to record, as you drive:

- **Color frames** — 24-bit BGR `.bmp` screenshots (top-down DIB)
- **Depth maps** — `.depth.raw` files: `DP` (packed 24-bit depth-stencil) or `DR` (16-bit half-float `z` from an `R16G16B16A16_FLOAT` target)
- **Telemetry** — `telemetry.txt`, one semicolon-separated line per snapshot (truck placement, velocities, accelerations, local scale)

The DLL is loaded automatically through the official SCS Telemetry SDK plugin mechanism and shows an in-game ImGui overlay to start/stop capture, tune capture rate, and view logs.

> [!WARNING]
> This software is highly experimental and not suitable for production. It was built as a degree final project to generate the [ETS2 Dataset](https://ets2-dataset.dmariaa.es) for depth-estimation neural networks. An architecture review recommends pausing training-data collection until the rewrite/validation milestones in [`docs/implementation-plans/rewrite-proposal.md`](docs/implementation-plans/rewrite-proposal.md) pass; see [`docs/current-state.md`](docs/current-state.md) for known defects (orientation, pitch, ownership, layout).

---

## Requirements

- **Windows 10/11 x64** with a DirectX 11-capable GPU.
- **Euro Truck Simulator 2** (Steam or retail), 64-bit, running the **DirectX 11 renderer** (DX11 is the default since patch 1.36; older DX9 builds will not be hooked). American Truck Simulator has partial telemetry support in the code path but is not the target.
- **Visual Studio 2019 toolset v142** and **Windows 10 SDK `10.0`** (Visual Studio 2019, or a newer Visual Studio with the v142 toolset component installed). Project uses **C++17** and builds **x64** only; `Win32` configurations are unsupported.
- **Git submodules** initialized: `kiero`, `plog`, `fmt`, `date`, `readerwriterqueue`.
- A writable Documents folder for config, logs and output.

## Clone & prepare

```powershell
git clone --recurse-submodules <repo-url>
# or, in an existing clone:
git submodule update --init --recursive
```

### Kiero build flags (handled automatically)
The pinned `kiero` submodule ships with D3D11 and MinHook disabled. The build does **not** require editing the submodule: MSBuild's `StageKiero` target stages the pinned `kiero` and nested `minhook` revisions into `$(IntDir)kiero_stage` and applies the tracked [`patches/kiero-enable-d3d11-minhook.patch`](patches/kiero-enable-d3d11-minhook.patch), asserting effective `KIERO_INCLUDE_D3D11 1` / `KIERO_USE_MINHOOK 1`. `scripts/build.ps1` also verifies the compiler include trace resolves `kiero.h`/`MinHook.h` from that staged tree. Do not hand-edit or reset submodule files; without the staged flags `kiero::init(D3D11)` fails and the log shows `Kiero DX11 initialization failed ... DX11 not hooked`.

## Configure the game path

Build/deploy paths live in [`PropertySheet.props`](PropertySheet.props):

```xml
<ETS_STEAM_PROGRAM_FOLDER>$(ProgramFiles)\Steam\steamapps\common\Euro Truck Simulator 2\bin\win_$(PlatformShortName)</ETS_STEAM_PROGRAM_FOLDER>
<ETS_PROGRAM_FOLDER>$(ProgramFiles)\Euro Truck Simulator 2\bin\win_$(PlatformShortName)</ETS_PROGRAM_FOLDER>
```

The post-build event copies the DLL into `<game>\bin\win_x64\plugins\` only if the configured folder exists. Adjust these properties if your game is installed elsewhere, or copy the DLL manually (see Install). The `BOOST_ROOT` path in the property sheet is legacy and not required by the current source.

## Build

In Visual Studio: open [`ETS2DataCapture.sln`](ETS2DataCapture.sln), choose **Release | x64** (or Debug | x64), and Build. Output: `x64\Release\ETS2DataCapture.dll`.

Safe command-line build that does **not** deploy to the game (isolated temp dirs, both `ETS_*_PROGRAM_FOLDER` paths overridden to absent locations, include-trace/flag verification):

```powershell
powershell -ExecutionPolicy Bypass -File scripts/build.ps1 -Configuration Release
powershell -ExecutionPolicy Bypass -File scripts/build.ps1 -Configuration Debug
```

GPU-independent/software-adapter tests (CPU writer matrix, view-descriptor/unsupported-view rejection, failure propagation, bounds/error codes, sidecar reopen/duplicate/incremental persistence, import policy, legacy reader fixtures, optional session 12 read-only check, plus D3D11 WARP adapter integration tests; no physical GPU/game needed):

```powershell
powershell -ExecutionPolicy Bypass -File scripts/test.ps1 -Configuration Debug
```

The raw MSBuild command still works (the `StageKiero` target runs inside the project): `msbuild ETS2DataCapture.sln /p:Configuration=Release /p:Platform=x64 /p:OutDir=<isolated-out>\ /p:IntDir=<isolated-int>\ /p:ETS_STEAM_PROGRAM_FOLDER=<nonexistent> /p:ETS_PROGRAM_FOLDER=<nonexistent>`. The solution also contains `tests/CaptureWriterTests.vcxproj`. There is no linter; live ETS2 verification remains manual, and `MSB8029` for temp output dirs is benign. See [`docs/current-state.md`](docs/current-state.md) for what was actually verified; M1 writer/sidecar changes are covered offline, while a fresh in-game pair/sidecar and DR validation remain pending (M3).

## Install

- With default config and the game installed at the default path, the post-build step copies `ETS2DataCapture.dll` into `<ETS2>\bin\win_x64\plugins\` automatically.
- Or copy `x64\Release\ETS2DataCapture.dll` manually to `<Euro Truck Simulator 2 install>\bin\win_x64\plugins\` (create `plugins` if needed).

## Use in game

1. Launch Euro Truck Simulator 2 (must be running on DirectX 11) and load into the driving world.
2. **Pause the game / open a menu** (the overlay only renders while the game is paused).
3. Press **Ctrl + `` ` ``** (backtick/tilde key, `VK_OEM_3`/`0xC0`) to toggle the `ETS2DataCapture settings` window.
4. Choose **FPS recorded** (`ConsecutiveFrames`), **Capture depth**, **Capture telemetry**; optionally **Simulate (log only)** to skip writing files.
5. Click **Start capturing**, then unpause and drive. Snapshots are taken at the configured rate while unpaused; pausing pauses capture without ending the session.
6. Pause again to open the overlay and click **Stop capturing**.

Check `%USERPROFILE%\Documents\ETS2DataCapture\ets2-data-capture.log` for startup/hook/capture messages.

## Output

Default session folder: `%USERPROFILE%\Documents\ETS2DataCapture\data\<YYYYMMDD>-<session:06d>\` (for example `20261227-000001\`), created recursively on capture start. Configurable via `ImageFolder` / `ImageFileName` tokens.

| File | Contents |
|---|---|
| `capture-0000000001.bmp` | 24-bit BGR BMP, top-down (negative height), 54-byte header, rows zero-padded to `(3*W+3)&~3` with matching header sizes (M1) |
| `capture-0000000001.depth.raw` | 28-byte packed header (`DP` = validated D24 low-24-bit codes, `DR` = 16-bit half-float `z` bits + finite extrema/invalid counts) + payload (M1) |
| `writer-session.json` | Versioned sidecar (schema v2) written before each accepted snapshot; per-stream source type/dimensions/pitch/orientation/transform/origin/validation status/`orientation_confirmation`, profile records on source changes, unique snapshot mappings, depth stats; reopened/validated rather than truncated when revisiting a session; same-profile snapshots append incrementally |
| `telemetry.txt` | One `;`-separated line per snapshot, flushed after each line |

Telemetry line values: snapshot name, position (3), orientation (3), linear velocity (3), angular velocity (3), linear acceleration (3), angular acceleration (3), local scale.

**Data caveats (current code):**
- Orientation config keys: `ColorOrientation=top-down` (default), `DpOrientation=bottom-up` (default corrects observed inverted DP profile once), `DrOrientation=unknown` (default stays unverified; never inherits DP). Values `top-down|bottom-up|unknown`; invalid becomes `unknown`/unverified. `validation_status: verified` means offline codec/layout validation for the configured orientation; `orientation_confirmation: configured` distinguishes it from independently confirmed live orientation (M3); DR stays `unknown`/`unverified` until supported by evidence.
- Writers validate resource/view format, dimensions, view dimension/mip/array/subresource, pitch, byte span, sample count 1; unsupported layouts/no-finite DR are rejected with explicit error codes and no output file. Marked output (`writer-session.json`) must not be flipped again; unmarked historical files require explicit import profile (`legacy-upright` or DP-only `legacy-inverted-dp`).
- Existing `writer-session.json` metadata is loaded/validated when reopening a session; malformed/old-schema metadata is refused without truncation; duplicate snapshot identifiers are rejected; profile changes create new profile ids.
- The orientation serializer currently emits `heading;heading;roll`; pitch is not written.
- Historical pre-M1 BMP/DP recordings may have malformed padding/header sizes and inverted DP rows; legacy reader fixtures remain historical. Fresh live game pair/sidecar and DR validation are still pending (M3).
- Sidecar is written before output files; failed color/depth writes are checked and logged as failed snapshots, but cross-file atomic commit/recovery and lifecycle/queue fixes are M2; `telemetry.txt` is written on the render thread before image files finish; pair by snapshot name.

Exact byte layouts, config keys/defaults and filename tokens are in [`docs/reference/contracts/`](docs/reference/contracts/main.md).

## Configuration & logs

- Config: `%USERPROFILE%\Documents\ETS2DataCapture\ETS2DataCapture.conf` (`Key=Value`; lines starting with `#` are ignored).
- Log: `%USERPROFILE%\Documents\ETS2DataCapture\ets2-data-capture.log`.
- Keys: `ConsecutiveFrames` (capture FPS; `config.h` default 10), `SecondsBetweenCaptures` (stored/displayed, currently unused), `ImageFolder`, `ImageFileName`, `ImagefileFormat` (stored; extensions hardcoded), `LogLevel` (`none|fatal|error|warning|info|debug|verbose`), `CaptureDepth`, `CaptureTelemetry`, `LastSession`, `ColorOrientation` (`top-down`), `DpOrientation` (`bottom-up`), `DrOrientation` (`unknown`).
- GUI changes persist only FPS, seconds, depth, telemetry and log level; template and orientation keys are config-file only. See [`docs/reference/contracts/configuration.md`](docs/reference/contracts/configuration.md) for defaults and caveats (including default mismatches between `config.h` and the overlay).

## Troubleshooting

| Symptom | Check |
|---|---|
| No overlay after Ctrl + `` ` `` | Game paused/in menu? Game on DX11? Did `StageKiero` succeed and stage effective flags `1/1` (run `scripts/build.ps1`)? Log says `DX11 hook for Present ... suceeded` and `Instantiated ETS2 Hook`? |
| DLL not copied to game | `ETS_STEAM_PROGRAM_FOLDER` / `ETS_PROGRAM_FOLDER` in `PropertySheet.props` match your install; otherwise copy manually to `bin\win_x64\plugins\` |
| Build/link errors on Win32 | Use `x64` configurations only |
| Capture folder/files missing | Log for `Error creating capture folder` / `Error opening telemetry file`; verify Documents path writable |
| Depth file type confusion | Check `.depth.raw` magic: `DP` = depth-stencil fallback, `DR` = float real depth; check `writer-session.json` `applied_transform`/`validation_status` (DR defaults `unknown`/`unverified` until configured/validated) |

More traps are listed in [`docs/rules/gotchas.md`](docs/rules/gotchas.md).

## Documentation & status

- Start here for agents/contributors: [`docs/README.md`](docs/README.md), [`AGENTS.md`](AGENTS.md), [`docs/rules/agent-onboarding.md`](docs/rules/agent-onboarding.md).
- Current verification, limitations and ADR index: [`docs/current-state.md`](docs/current-state.md) and [`docs/roadmap.md`](docs/roadmap.md).
- Active rewrite/validation plan: [`docs/implementation-plans/rewrite-proposal.md`](docs/implementation-plans/rewrite-proposal.md).

## License

GNU General Public License v3.0 — see [LICENSE](LICENSE).
