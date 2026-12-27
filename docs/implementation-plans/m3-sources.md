# M3 — Validate render sources and calibration

[Plan index](README.md) · Requires [M2](m2-durability.md) ownership and manifest · Proposed

Deliver a reproducible evidence record per game build, renderer configuration and source. Keep calibration approval separate for DP and DR.

## 1. Observe before replacing selection

- [ ] Add opt-in probes in ets2dc_dx11hook.cpp and ETS2Hook.cpp. Trace Present boundaries, Draw and clear order, device/window, resource and view descriptors, subresource, sample count, viewport and candidate IDs. Capture bounded previews at the candidate pass before reuse. Associate each with its submission frame.
- [ ] Compare candidates against the intended scene including HUD, mirrors and moving edges. Record why competing views are excluded. Verify camera and frame correspondence independently of matching dimensions. Replay traces offline with rotated resources, repeated passes and missing clears.
- [ ] Replace retained views with per-frame acquisition for the intended swap chain. Require an unambiguous supported pair. Reject stale, mismatched and ambiguous candidates with reason codes. Never silently replace DR with DP. Release references before resize and invalidate discovery on device loss or profile changes.

## 2. Run the [live matrix](../reference/environment-matrix.md)

| Scenario | Evidence to retain |
|---|---|
| Static scene, motion, mirrors and camera changes | Paired previews, pass trace, frame IDs and timing. Check edges for lag and alternate views. |
| Resize, render scale, pause/resume, device reset | Rejection during transitions and fresh acquisition afterward. No old resource survives reset. |
| Multiple FOVs, weather, sky and occlusions | Validity masks, projection assumptions and limits of each profile. |
| Known targets near, middle and far at center and corners | Independent reference distances and residuals for each location and source. |

## 3. Decide eligibility

- [ ] Before evaluating, document the intended task, numeric distance tolerance, reference measurement method, valid range and timing budget. Leave metric approval pending if any is missing.
- [ ] For DP test forward versus reversed Z and projection parameters. For DR establish what the third half channel represents. Distinguish axial depth from ray distance using off-axis targets. Determine units, invalid sky and clipping. Validate on separate observations and retain raw samples.
- [ ] Store profile ID, version, settings, source signature, transform, calibration parameters, residuals and exclusions beside manifest evidence. Record rejected cases as well as accepted ones. Truck pose cannot substitute for camera calibration.

## Exit

A profile may claim metric use only when pairing, timing, lifetime and independent distance tests pass within its declared scope. Unknown profiles remain diagnostic-only. Re-test on signature changes. Without ETS2, ship only offline replay results and leave live acceptance open. Pass supported and rejected examples to [M4](m4-packaging.md).
