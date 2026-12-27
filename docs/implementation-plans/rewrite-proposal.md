# ETS2 Data Capture — architecture review and rewrite proposal

**Recommendation — pause training-data collection until the source, pairing and lifetime checks below pass.** The current DLL can produce plausible files without proving that color and depth describe the same view or that depth represents distance. Preserve the existing SDK entry points and replace the capture path incrementally.

## Coding agent handoff

Use the [M0–M4 implementation checklists](README.md) for task order, affected files and exit evidence.

Start with **M0 and M1** below. Use separate reviewable changes for each milestone. The P0 list ranks risks, while the milestones define implementation order. The first deliverable is a reproducible build and a regression-tested capture writer. Keep the existing DLL exports, MSBuild x64 and C++17 for this work.

**Scope.** Work in `ets2-data-capture`. Preserve existing working-tree and submodule edits. The sibling viewer findings are a separate backlog. Leave the viewer, game installation, original recordings and vendor trees untouched during M0–M1. Disable post-build deployment for builds and tests. Defer deletions, broad dependency upgrades and build-system migration until the regression suite is in place.

### M0 — reproduce and freeze the baseline

- Record the starting revision, local differences, recursive submodule pins, compiler and exact build/test commands. Provide a repeatable, deployment-disabled x64 build. Make Kiero's required flags reproducible from a clean checkout, for example via a tracked patch applied to a build-local copy. Verify the effective flags. A successful link alone does not demonstrate working hooks.
- Add a GPU-independent test target and an independent file reader. Generate small asymmetric fixtures with distinct top/bottom and left/right markers, padded source rows and padding sentinels. Include golden expectations for legacy BMP, DP and DR. Keep real recordings out of Git. Where available, use the session 12 pair described below as a read-only integration fixture.
- Record which tests reproduce each defect before fixing it. Verify Debug and Release x64 or document the exact blocker for each untested configuration.

### M1 — correct the writer without changing what the hook selects

- Separate pixel decoding from GPU access. Accept format, dimensions, byte pitch and source orientation explicitly. Define output origin as top left, x right, y down, aligned with the upright RGB image. Respect pitch before row reversal. Test both orientations. Reject unsupported layouts with a diagnostic.
- Preserve the negative-height 24-bit BGR BMP and existing little-endian 28-byte DP/DR headers and payload encodings. For the observed inverted DP profile, reverse depth rows exactly once. Keep RGB unchanged. Do not infer orientation from DP magic alone or apply the DP correction to DR. If automatic profile identification is unavailable, expose an explicit source-orientation setting and mark unknown profiles unverified.
- Record writer revision, source type, input orientation, applied transform, output origin, dimensions and validation status in a versioned session sidecar. Unmarked historical files require an explicit import profile. Preserve normalized DP values. Do not bake palette inversion, guessed near/far planes or meter conversion into the writer.
- **Exit checks.** Independently decode emitted files. Assert exact pixel positions, channel order, payload lengths, BMP padding and unchanged depth codes after row permutation. Test an already-upright source to catch double flips. For session 12 frame 2, the documented comparison should favor corrected rows. This checks historical data only. Require a fresh in-game pair before claiming the DLL fix works live.

### After M1

1. **M2 — ownership and durability.** Address remaining P0 readback, lifecycle, queue, telemetry and write-failure defects. Include the minimal per-frame manifest needed to prove all-or-nothing publication. Exercise failure injection and shutdown before changing render-pass discovery.
2. **M3 — validate sources in game.** Run the diagnostic and calibration work below. Verify DP and DR independently. Treat unknown sources as diagnostic-only. Never promote a profile to metric training use based on palette similarity or edge overlap.
3. **M4 — finish modularization and packaging.** Complete the runtime split, dataset tools, UX and cleanup below. Retain the tested writer and compatibility fixtures throughout.

For each milestone report changed files, commands and results, remaining risks and any live tests still pending. If ETS2 is unavailable, continue offline work and leave the runtime acceptance gate open. Do not deploy the plugin or modify existing datasets as part of automated verification.

## Scope and evidence

Reviewed working tree at `a3b7ff4`, including the project, first-party sources, SDK channel declarations, queue implementation and Kiero settings. MSBuild Release x64 succeeded with deployment disabled and isolated temporary output (MSB8029 warned about temporary directories). Local changes include Debug x64 language settings and Kiero flags. The build used the local header. The follow-up below tested 39 stored DP/BMP pairs. No live ETS2 session, GPU trace, DR sample, Debug or Win32 run was verified. Source selection, actual thread scheduling and measured performance require runtime tests.

## Active architecture

| Component | Responsibility and boundary |
|---|---|
| `ETS2DataCapture.def`, `dllmain.cpp` | Export SCS init/shutdown. Init loads configuration and plog, registers telemetry, then installs DX11 hooks. DllMain does essentially nothing. Keep work outside the loader lock. |
| `ets2dc_dx11hook` | Kiero/MinHook trampolines, original function pointers and global hook owner. Present (8), Draw (74) and ClearRenderTargetView (111) drive capture. CreateTexture2D (23) and ClearDepthStencilView (114) currently forward calls. |
| `ETS2Hook` | Owns device/context, window subclass, raw input, overlay, texture selection, timing, session paths, telemetry stream and worker. Present switches between capture and pause. This concentration makes session lifetime depend on UI and rendering state. |
| `TextureBuffer`, `half.hpp` | Create staging resources, copy and map synchronously. A worker encodes BMP, DP (packed 24-bit) or DR (third half-float channel). GPU ownership extends into disk I/O. |
| `ets2dc_imgui` | Settings, start/stop, simulation, demo and plog viewer. The paused overlay feeds mutable settings back into the hook. |
| `ets2dc_telemetry`, `TelemetryFile` | SDK events and six channels update global state. Capture writes a semicolon-delimited row and flushes it on the Present thread before the images are saved. |
| `config`, `utils`, `globals.h` | Key/value persistence, known folders, naming tokens, counters, diagnostics and shared includes. The globals/TextureBuffer include cycle obscures dependencies. |

## P0 — prevent bad labels, crashes and silent loss

1. **Unverified color and depth sources.** `ETS2Hook.cpp:530–591,628–689,723–759,797–834` remembers the last eligible Draw views, prefers the second clear if it is RGBA16F, otherwise accepts another such target or a DSV. The active path does not call swap-chain GetBuffer. It retains selected resources until pause, so a rotating buffer, new pass or resize can invalidate the choice. A retained resource can still change contents. No check establishes matching viewport, frame, camera, sample count or depth meaning. A float target could contain unrelated shading data. Reacquire per frame, identify the intended pass, copy before reuse, and reject ambiguous pairs. Never silently substitute DSV data for calibrated float depth.
2. **Incorrect pixel layout.** All three writers in `TextureBuffer.cpp` index by row × width, ignoring mapped RowPitch. Padded rows shift subsequent pixels. Color assumes RGBA8 and the DSV path always masks the low 24 bits. Validate resource and view formats, subresource and sample count before copying. Use byte-stride row reads, explicit RGBA/BGRA conversion and reject unsupported formats or MSAA until tested. `BMHead` adds four bytes even for aligned rows while the writer emits no padding. Use stride `(3 * width + 3) & ~3`, emit padding and derive sizes from actual bytes. DR extrema initialized to 1 and 0 fail for values entirely above 1 or below 0. Track finite extrema and invalid counts.
3. **Unsafe readback and failed captures.** `TextureBuffer.cpp` constructor immediately maps after CopyResource, never unmaps, and assigns Invalid to the shadowing parameter on failure. The caller tests the unchanged member. A failed buffer can be counted and queued even though save skips it. Return an explicit result, scope every successful Map with Unmap on the context owner and pass owned CPU bytes to the writer. Reject the entire requested sample on failure.
4. **Use after free and unload races.** `ETS2Hook.cpp:432–525` debug-logs through data after deletion or transfer to a consumer that can already have deleted it. Simulation leaks the allocation. Lines 60–98 detach the worker and later release device/context unconditionally, even if Present never initialized them. DX11 shutdown deletes the hook before unbinding, leaving a dangling global. Stop admission, quiesce callbacks while preserving original-call forwarding, restore input/window state, drain or explicitly cancel work, join the worker, release every view/device via ComPtr and clear globals. Support partial init and repeated shutdown. Log by value before moving ownership.
5. **Incomplete datasets under load.** `queue(100)` reserves capacity. `enqueue` can allocate more blocks and its result is ignored (`readerwriterqueue.h:233–269`). The worker spins while idle and stops consuming on Stop. Counters advance before success, telemetry can outlive failed images and writes ignore short counts. At 1080p, 100 RGBA8 + RGBA16F staging pairs alone approach 2.32 GiB. Bound bytes and slots, wake a sleeping consumer, drop whole samples with reason codes, and count committed samples separately.
6. **Incorrect orientation and uncertain time alignment.** Both Euler operators in `ets2dc_telemetry.h:87–95` emit heading, heading, roll. Write heading, pitch, roll with a versioned schema. `ets2dc_telemetry.cpp:71–98` ignores registration results and frame timing. The SDK declares world placement as dplacement (`scs_sdk_1_12/include/common/scssdk_telemetry_truck_common_channels.h:34–38`), while capture requests fplacement. Verify conversion support and use native precision with sufficient output digits. Publish a coherent end-of-frame sample with timestamps and channel validity. Synchronize reads if callbacks and Present run on different threads. Truck pose alone cannot establish camera pose.

## P1 — operational reliability

| Evidence | Change |
|---|---|
| `dllmain.cpp` reports success after void DX11 init. Failed binds only log. `PresentHook` ignores Init failure. | Roll back partial binds, expose a failure reason in the plugin log, and forward safely on failure. Filter the intended device/window. Release references before resize and reset discovery on device loss. |
| `ETS2Hook.cpp:692–795` resets the timer after Present, skips its wait, checks before adding delta and discards overshoot. `updateSettings` resets running capture to state 1 even on log-level changes. | Use steady-clock deadlines, skip missed intervals explicitly and separate Start/Stop from settings changes. Remove unused SecondsBetweenCaptures and ImagefileFormat controls/keys or implement explicit modes. |
| `config.cpp` converts unchecked numbers and truncates on every set despite autoSave. FPS defaults differ between config.h and AppSettings (10 versus 2). Unknown log level returns −1 and indexes logLevels in `ets2dc_imgui.cpp:170`. | Validate once, constrain FPS, reject invalid templates and unsafe collisions, default unknown levels, write once via temporary replacement. Check known-folder HRESULT in utils, join native filesystem paths and use Unicode-safe file APIs. Catch exceptions at SDK and hook boundaries. |
| `ETS2Hook.cpp:141–147,305–363` conditionally calls End, reads uninitialized ETS2RidMouse and assumes previous registration exists. Shutdown can leave raw input captured. AppLog writes directly into UI buffers from logging callers. | Always pair Begin/End, initialize and check input state, restore or unregister on all exits. Queue bounded log messages for UI-thread consumption. |

## Quarantine and build cleanup

- Remove `discarded-code.cpp` and its project/filter entries after review. All four configurations exclude it (vcxproj lines 288–293). No matching discarded header was tracked. Git history suffices for recovery.
- Remove unused `TakeScreenshot1` (leaks texture and buffer), dormant mouse-hook scaffolding and the two forwarding-only bindings after a smoke test. Keep experimental pass probes in a diagnostics-only target.
- `pch.cpp` is absent from the compilation list and all configurations disable PCH. Check and retire `pch.h`, `framework.h`, `Color.h` and `log.h` together with stale IDE references. The ImGui demo is actively called. Gate its toggle and translation unit together. Keep SDK headers, half.hpp and linked dependencies. SDK examples are reference projects outside the plugin build.
- Prefer x64 Debug and Release. Win32 references missing `Source.def` and imports x64 library paths. Retire the Win32 solution mappings and project groups unless a 32-bit consumer is confirmed. Keep the active x64 DEF. PropertySheet.props is imported by all configurations. Remove obsolete Boost paths after a clean build, consolidate duplicate deployment definitions and make installation explicit. Keep machine-specific .user and build output untracked.
- The pinned Kiero header disables D3D11 and MinHook. The working submodule enables both locally. Carry a reviewed patch or pinned fork and verify flags in CI. Correct README claims about guaranteed back-buffer capture, real depth, bounded queue, synchronized telemetry and pitch. The packed 28-byte depth header contains mixed field widths, not seven 32-bit fields.

## Acceptance checklist by topic

1. **Freeze compatibility and fix P0 first.** Keep MSBuild and C++17 initially. Add Windows x64 CI from a recursive clean checkout with deployment disabled. Extract pure codecs and telemetry serialization. Test widths 3, 4 and 1919 with padded pitch, known channel colors, DP endpoints, half-float NaNs and distinct Euler angles. Round-trip through an independent reader. Inject failed Create/Map, disk-full and queue-full conditions. Require zero partial committed samples and clean unload before first Present, during backlog and with overlay open.
2. **Prove the source in ETS2.** Add a diagnostic mode recording pass order, resource/view descriptors, viewport, frame ID and candidate previews. Compare color against the intended scene, inspect moving edges and check known distances at center and corners across FOV, weather, mirrors, pause, resize and render scale. Establish units, invalid sky, forward/reversed Z, projection and axial depth versus ray distance. Store calibration and game version per profile. Reject unsupported profiles. Keep uncalibrated values explicitly raw. Define a numeric distance tolerance for the intended training task before approving a profile.
3. **Split runtime ownership.** A Plugin owns HookBindings, TelemetrySampler, Overlay, CaptureSession and DatasetWriter. Only the render thread touches the immediate context. Use a reusable staging ring, poll completion on later frames, then copy rows into a move-only CPU sample. Attach the original frame metadata at submission. A joinable writer consumes a bounded queue. Exercise idle → recording → draining → idle and a recoverable fault state. Measure p95 Present overhead, achieved FPS, peak bytes, queue age and drops against an uncaptured baseline in a 30-minute drive.
4. **Publish a dataset contract.** Create exclusive session directories. Record schema, plugin/game versions, render settings and calibration in session metadata. Each manifest entry carries session/frame IDs, render and SDK times with clock domains and skew, paths, dimensions, source format/channel, depth encoding/units, invalid mask policy and telemetry validity. Write temporary files, check flush/close, rename, then append the manifest entry last. Readers accept only complete entries. Recover interrupted sessions by reporting orphan files and incomplete trailing records. Keep a legacy BMP/DP/DR reader and add a CLI validator for duplicate IDs, missing files, size, range, alignment previews and timing gaps.
5. **Simplify use.** Ship a versioned x64 package with explicit install/uninstall, a sample config, writable-folder and disk-space checks, live color/depth preview, source confidence, committed/dropped counts and a visible drain status. Document a short first-drive validation procedure. Consider CMake presets or C++20 jthread only after parity tests pass.

## Existing recordings

### Follow-up on the upside-down depth preview

The initial source review was followed by read-only testing of local recordings. Session `20261227-000012`, frame `capture-0000000002` matches the screenshot by position and velocity. The log selects the depth-stencil fallback. The file is DP, 1920 × 1080, 24 bits, offset 28, range 0.934033–1.0. Its first 100 rows average 0.93925 and last 100 average 0.99941. The BMP height is −1080 (top-down).

**Alignment test.** Decode the BMP in display order and DP as unsigned little-endian 24-bit values. For each row, compare pixels two columns apart. Among locations with absolute DP change above 3000 counts, measure the fraction with mean RGB intensity change above 25 on a 0–255 scale. Repeat with depth rows reversed. This is an edge-overlap diagnostic, not pixel accuracy or a calibration measurement.

| Session | Pairs | Stored | Depth rows reversed |
|---|---:|---:|---:|
| 7 | 5 | 5.6% | 48.0% |
| 8 | 3 | 5.3% | 49.5% |
| 10 | 6 | 5.1% | 49.4% |
| 11 | 19 | 4.9% | 50.5% |
| 12 | 6 | 6.1% | 70.7% |

Frame 2 alone improves from 6.7% to 73.1%. Commit `a3b7ff4` changed all three writer loops together. Changing both images preserves their relative inversion. For this capture profile, keep the BMP as written and read DP source row `height - 1 - y` for output row y using RowPitch. Apply the same transform once at import for affected recordings. Verify DR separately. Record orientation in new session metadata to prevent double correction. The exact GPU pass responsible remains unverified.

**Viewer fixes.** In the sibling viewer, `client/src/adapters/depth-data.js` generates a top-down preview in payload order. It feeds increasing normalized DP to magma, then copies RGB into a BGR bitmap. Reverse the palette direction for near-bright DP preview and swap red/blue when encoding BMP. For a diagnostic preview use `(max - d) / (max - min)` with a constant-range guard and a separate invalid mask. Keep raw values unchanged. In `client/src/components/viewer/DatasetViewer.js`, remove the unconditional negation and meter label for DP, derive bounds and stride from actual dimensions, and use the same coordinate transform for hover and display. Verify projection parameters before converting to distance. The paper figure alone cannot establish its encoding or calibration.

Preserve originals and inventory by producer revision. Group DP and DR separately. Check actual payload lengths independently of BMP header sizes, decode sample rows and inspect color/depth edges during motion. Join telemetry by unique session and snapshot ID, report missing pairs, and treat pitch from the affected serializer as unavailable. Do not infer it from heading. Exclude ambiguous calibration, stale frames and corrupted rows from supervised training. Split by drive or route to reduce adjacent-frame leakage across train and validation sets.
