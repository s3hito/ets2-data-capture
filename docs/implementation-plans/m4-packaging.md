# M4 — Finish runtime separation, tooling and packaging

[Plan index](README.md) · Uses [M2](m2-durability.md) contracts and [M3](m3-sources.md) profile decisions · Proposed

Preserve the x64 SDK exports, writer fixtures and manifest semantics during each extraction. Offline tooling may use synthetic profiles while live approval is pending.

## 1. Separate responsibilities

- [ ] Move bootstrap and teardown from dllmain.cpp into Plugin. Give HookBindings forwarding and callback lifetime, TelemetrySampler SDK snapshots, Overlay window/input and UI, CaptureSession scheduling and render-thread readback, and DatasetWriter the bounded consumer and publication. Remove the globals.h/TextureBuffer include cycle. Test each move against M2 faults.
- [ ] In config.cpp and utils.cpp validate FPS, log levels, filename tokens and path collisions. Reconcile conflicting defaults explicitly. Implement or retire unused controls with migration notes. Check known-folder failures, Unicode paths, writable destination and space. Save once via temporary replacement. Test malformed settings and non-ASCII paths.
- [ ] In ets2dc_imgui.cpp and ETS2Hook.cpp pair Begin/End even when collapsed, initialize and restore input on every exit and consume bounded logs on the UI thread. Show paired previews, source status, committed and dropped counts, fault reasons and drain progress. Verify settings edits cannot restart recording.

## 2. Deliver a read-only validator

- [ ] Reuse the independent reader for legacy BMP/DP/DR and versioned sessions. Report duplicate IDs, missing streams, lengths, ranges, invalid values, timing gaps, orphan data and incomplete tails. Produce alignment previews with explicit orientation. Return a failing status for corrupt fixtures and distinguish unknown calibration.
- [ ] Test clean, truncated, duplicated and interrupted sessions. Join historical rows by session and snapshot ID. Flag legacy pitch as unavailable. Preserve originals. Leave bulk import, route-based dataset splits and sibling viewer edits to follow-on work.

## 3. Clean and package after parity

- [ ] Review references in the solution, project and filters before removing discarded code, unused screenshot/input paths, stale PCH files or obsolete Boost paths. Smoke-test before retiring forwarding hooks. Preserve needed probes in diagnostics. Gate ImGui demo code and toggle together. Confirm no Win32 consumer before retiring mappings.
- [ ] Replace implicit deployment with explicit installation. Produce a versioned x64 package, sample configuration, dependency inventory, install/uninstall instructions and first-drive checklist. Test install and removal in a disposable directory with unrelated files. Preserve user settings and recordings.
- [ ] Rebuild both configurations from a recursive checkout. Check exports, fixtures, fault tests, validator results and package contents. Keep C++17 and MSBuild through parity.

## Release evidence

Compare a 30-minute capture drive with an uncaptured baseline on the same host, route and settings. Report p95 Present overhead, achieved FPS, peak bytes, queue age and drops by cause against budgets declared before the run. Exercise first drive, preview, Stop, drain, validation and unload. Publish limitations for unverified profiles and missing live runs. Update the user README, architecture, module maps, contracts and [environment matrix](../reference/environment-matrix.md) before release.
