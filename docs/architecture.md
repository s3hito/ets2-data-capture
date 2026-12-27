# ETS2 Data Capture — Architecture & Boundaries

**Product Identity:** In-process Euro Truck Simulator 2 plugin DLL that records synchronized color frames, raw depth buffers and truck telemetry for dataset generation.
**Target Framework / Stack:** C++17, Windows x64 DLL, DirectX 11 (`d3d11.lib`), SCS Telemetry SDK 1.12 headers, Dear ImGui (DX11 + Win32 backends), staged kiero/MinHook (pinned + tracked patch, MSBuild `StageKiero`), single-source C++17 dependencies, CPU-only x64 test executable.
**Architecture:** Single-binary in-process plugin with a DX11 vtable-hook layer, an immediate-mode capture pipeline and a consumer-thread disk writer.

## Philosophy Statement
The plugin must run inside the game process without modifying game files or shipping a renderer of its own. It piggybacks on the SCS Telemetry SDK loading mechanism (`plugins/*.dll` exports) and hooks the existing D3D11 device/context via kiero/MinHook. All state is process-global because the plugin owns one game window, one D3D11 device and one capture session at a time.

## 1. High-Level Overview & Technology Choices
- **Entry layer / host integration:** `dllmain.cpp` + `ETS2DataCapture.def` export `scs_telemetry_init` / `scs_telemetry_shutdown`; the game calls them when the DLL is present in `bin/win_x64/plugins`.
- **Telemetry layer:** SCS Telemetry SDK 1.12 headers (vendored `scs_sdk_1_12/`) register four events and six truck channels into a plain global struct (`ets2dc_telemetry::telemetry`).
- **Rendering hook layer:** kiero/MinHook (pinned `kiero` + nested `minhook` revisions archived into `$(IntDir)kiero_stage` with `patches/kiero-enable-d3d11-minhook.patch`) locates the D3D11 vtable and binds five hooks: `Present` (8), `CreateTexture2D` (23), `Draw` (74), `ClearRenderTargetView` (111), `ClearDepthStencilView` (114). `ETS2Hook` (singleton) implements every hook handler.
- **Capture layer:** While capturing, `DrawHook` remembers the last bound color render target and depth-stencil resource; `ClearRenderTargetViewHook` looks for an `R16G16B16A16_FLOAT` "real depth" render target. On `Present`, a delta-time accumulator triggers snapshots; `TextureBuffer` copies the GPU resources into staging textures and maps them on the render thread; CPU-only `capture_writers.*` encode legacy bytes for tests and production.
- **Output layer:** Background `saveBuffer()` thread dequeues `SnapshotData` from a `moodycamel::ReaderWriterQueue` (initial capacity 100), analyzes descriptors, loads/validates existing `writer-session.json` on reopen (refusing malformed/old metadata instead of truncating), appends/updates sidecar before accepting output (rejecting duplicate snapshot ids), then writes `.bmp` / `.depth.raw`. `TelemetryFile` writes and flushes one `;`-separated line per snapshot to `telemetry.txt`.
- **UI / input layer:** Dear ImGui 1.83 WIP overlay rendered inside `Present` only while the game is paused (`ets2dc_telemetry::output_paused`), with Win32 message subclassing and raw-mouse capture for input.
- **Configuration / diagnostics:** Custom `Key=Value` config (`config.*`) under the user's Documents folder, plog rolling file logger plus ImGui log appender (`ets2dc_imgui.*`), `fmt`/`date` for filename tokens.

## 2. Logical Module Hierarchy
- **Entry & lifecycle** (`dllmain.cpp`, `ETS2DataCapture.def`) — SCS callback exports and one-time config/log bootstrap.
- **DX11 hook layer** (`ets2dc_dx11hook.*`) — kiero init/shutdown against staged kiero, trampolines, global `ETS2Hook` owner.
- **Capture controller** (`ETS2Hook.*`) — device/context init, hook callbacks, depth-source selection, capture state machine (`capturing`: 0 off, 1 just restarted, 2 running), snapshot scheduling, filename generation, queue/worker thread, input and overlay integration.
- **Capture codecs / writers** (`TextureBuffer.*`, `capture_writers.*`, `session_metadata.*`, `half.hpp`) — GPU staging copy in `TextureBuffer` passing explicit view format/orientation; CPU-only validated BMP/DP/DR encoders in `capture_writers` (no D3D dependency); versioned `writer-session.json` sidecar/profile records and marked/unmarked import resolver in `session_metadata` (no D3D dependency).
- **Tests & build tooling** (`tests/`, `scripts/`, `patches/`, `.github/workflows/ci.yml`) — CPU-only writer matrix/bounds/sidecar/import/persistence tests, D3D11 WARP software-device adapter integration tests (`TextureBuffer` -> `writeSnapshotOutputs` -> filesystem/sidecar), independent legacy reader + frozen historical fixtures, pinned kiero/MinHook staging + patch, deployment-disabled build helper and Windows CI.
- **Telemetry** (`ets2dc_telemetry.*`, `TelemetryFile.*`) — SDK registration, channel storage, stream serializers, telemetry file writer.
- **Overlay & settings UI** (`ets2dc_imgui.*`) — settings window (`AppSettings`), start/stop, log window (`AppLog`), ImGui demo toggle.
- **Configuration & utilities** (`config.*`, `utils.*`, `globals.h`) — config persistence, Documents path resolution, directory creation, format-string tokens, counters, error text.

## 3. Domain / Capability Matrix
| Capability | Owner | Output / effect |
|---|---|---|
| Plugin load/unload | `dllmain.cpp`, `ets2dc_dx11hook.*` | Config/log init, SDK registrations, kiero hooks installed/removed |
| Truck state sampling | `ets2dc_telemetry.*` | Global `telemetry` struct updated by SDK callbacks; `output_paused` tracks pause/menu state |
| Color frame capture | `ETS2Hook::DrawHook` → `CaptureBlock` → `TextureBuffer::saveScreenshot` | `<name>.bmp` (24-bit BGR, top-down) |
| Depth capture | `ClearRenderTargetViewHook` / `DrawHook` → `CaptureBlock` → `TextureBuffer::saveDepth` / `saveRealDepth` | `<name>.depth.raw` with magic `DR` (half-float z) or `DP` (packed 24-bit), fallback order real-depth then depth-stencil |
| Telemetry recording | `ETS2Hook::TakeScreenshot2` → `TelemetryFile::Save` | `telemetry.txt`, one semicolon line per snapshot, flushed every snapshot |
| Session management | `capturing == 1` branch in `CaptureBlock`, `GenerateFileFormatString` | Increments `LastSession`, creates date-session folder, opens `telemetry.txt` |
| Interactive control | `hWndProc` (Ctrl + `` ` ``), `PauseBlock` → `renderImGui` | Overlay window while paused; raw mouse input while open |
| Configuration | `config.*`, `ETS2Hook` ctor, `AppSettings` | Config file read at load; GUI-persisted subset written on change |

## 4. Runtime / Request Flow (Conceptual)
1. Game scans `plugins/` and calls `scs_telemetry_init(1.00, params)`. `dllmain.cpp` initializes config/logging once, registers telemetry events/channels, then calls `ets2dc_dx11hook::init()`.
2. kiero locates the D3D11 vtable and binds the five hooks; `new ETS2Hook()` loads config values. If kiero init fails, it logs and returns without hooks or overlay.
3. First hooked `Present` calls `ETS2Hook::Init`: fetches `ID3D11Device`/immediate context, initializes ImGui and Win32 input subclassing, detaches the `saveBuffer()` worker; first `Init` only runs when `pDevice == nullptr`.
4. Each frame, while not paused and `capturing != 0`: `DrawHook` records the last color RTV resource and DSV resource; `ClearRenderTargetViewHook` records an `R16G16B16A16_FLOAT` clear candidate (prefers second clear). `PresentHook` checks `capturing` and drives either `CaptureBlock` or `PauseBlock`.
5. `CaptureBlock` adopts the tracked textures (`pScreenshotTexture`; `pDepthTexture` preferring the float candidate, otherwise DSV fallback), waits until required resources exist, and on the first pass of a session resets counters, bumps `LastSession`, creates the session folder and opens `telemetry.txt`. When `accumDelta >= 1 / ConsecutiveFrames`, it calls `TakeScreenshot2()`.
6. `TakeScreenshot2` maps staging textures into CPU memory (`TextureBuffer`), writes the telemetry line immediately (flush), and enqueues `SnapshotData` for the worker to write `.bmp` + `.depth.raw`.
7. `PauseBlock` releases tracked textures and, when the overlay is enabled and the game is paused, captures raw mouse input and renders ImGui; unpausing pauses capture without resetting session state until Start is toggled again.
8. `scs_telemetry_shutdown` deletes the hook and unbinds kiero hooks (current shutdown ordering has known lifetime hazards; see [`current-state.md`](current-state.md) and the rewrite proposal).

## 5. Boundaries & Constraints
- **Platform:** Windows x64 + DirectX 11 game runtime only; no headless mode, no unit-test target, no portable abstraction. Game must run on the DX11 renderer.
- **Data path invariants:** Capture copies happen synchronously on the render thread; file I/O is expected to happen off-thread via the queue worker, except telemetry line writes/flush occur on the render thread. The queue is an initial-capacity ring that may allocate; it is not a hard memory bound.
- **Format boundaries:** M1 `capture_writers` validates explicit resource/view formats, dimensions, pitch, span, view dimension/mip/array/resolved subresource, sample count and orientation; honors `RowPitch` and row orientation; emits corrected padded BMP, validated D24 DP and finite-extrema DR with explicit error results; hardcoded `.bmp` / `.depth.raw` suffixes remain. `validation_status: verified` means offline codec/layout validation for configured orientation, while `orientation_confirmation` distinguishes configured vs independently live-confirmed orientation. Raw headers stay custom packed structs (54/28 bytes). M2 still owns cross-file atomic commit/recovery.
- **State coupling:** One global `ETS2Hook`, one global telemetry state, process-global kiero trampolines. The game pause state controls overlay rendering and capture gating.
- **Rewrite progress:** M0 offline baseline (reproducible staged kiero build, CPU-only writer seam, independent reader/goldens) and M1 offline writer correction (explicit boundary/validation, corrected BMP/DP/DR, orientation config, versioned sidecar/import policy) landed; M2 ownership/durability, M3 live validation and M4 packaging remain. See [`implementation-plans/m0-evidence.md`](implementation-plans/m0-evidence.md), [`implementation-plans/m1-evidence.md`](implementation-plans/m1-evidence.md), [`implementation-plans/rewrite-proposal.md`](implementation-plans/rewrite-proposal.md), [ADR-003](decisions/adr-003-rewrite-baseline-and-milestones.md), [ADR-004](decisions/adr-004-reproducible-kiero-staging-and-writer-tests.md), [ADR-005](decisions/adr-005-writer-input-boundary-sidecar-and-orientation-profiles.md), and current limitations in [`current-state.md`](current-state.md).
- Exact interfaces: [`reference/contracts/main.md`](reference/contracts/main.md). File-level map: [`functionality/main.md`](functionality/main.md). Traps: [`rules/gotchas.md`](rules/gotchas.md).
