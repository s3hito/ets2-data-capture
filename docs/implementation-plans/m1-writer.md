# M1 — Correct the writer

[Plan index](README.md) · Requires [M0](m0-baseline.md) fixtures · Offline + review follow-ups complete; live fresh-pair check open ([evidence](m1-evidence.md))

Keep ETS2Hook.cpp selection, timing and fallback unchanged. Limit the adapter to passing layout and profile information into CPU codecs extracted from TextureBuffer.cpp.

## 1. Define the input boundary

- [x] Pass a byte span represented by pointer and length, dimensions, byte pitch, resource and view formats, view dimension/mip level/array slice+size, resolved subresource, sample count and orientation. Check arithmetic before accessing memory or narrowing header fields. Reject zero dimensions, short pitch, truncated final rows, unsupported views (non-`Texture2D`, mip > 0, array slice != 0/size != 1), MSAA and untested subresources with a reason. RTV/DSV descriptors are inspected in `ETS2Hook` via `dx11_view_layout.*`; `subresource` is resolved, not hardcoded.
- [x] Resolve orientation per source. For each output row y choose source row y or height − 1 − y, then multiply by byte pitch. Read only active pixels. Use top-left output with x right and y down for verified layouts.
- [x] Keep the observed BMP upright. Reverse only the identified inverted DP input. Provide explicit orientation via config.h/config.cpp if descriptors cannot identify the profile. Unknown orientation stays unverified and must not silently acquire a verified origin. Never inherit DP settings for DR.

## 2. Encode the [existing formats](../reference/contracts/dataset-formats.md)

| Path | Implementation | Independent assertion |
|---|---|---|
| BMP | Convert supported RGBA8 and BGRA8 to BGR24. Keep negative height. Zero-pad rows to stride (3 × width + 3) & ~3. | Pixel offset 54, file length 54 + stride × height, correct colors and no extra aligned padding. |
| DP | Accept validated D24 layouts only. Strip stencil and emit three low bytes little-endian. Compute normalized extrema from codes. | Offset 28, length 28 + 3 × pixel count. Every code survives the row permutation. |
| DR | Copy third RGBA16F channel bits unchanged. Compute extrema over finite samples and count invalids. Define the no-finite-samples case in metadata and reject it for validated output. | Offset 28, length 28 + 2 × pixel count. Test negative-only, above-one, constant, NaN and infinity inputs. |

- [x] Return explicit codec and I/O errors to the caller. Leave cross-file commit semantics for M2. Preserve mixed-width depth headers. Keep palette, projection and distance conversion outside the writer.

## 3. Make correction traceable

- [x] Write a versioned session sidecar before accepting output. Include writer revision, source type, dimensions, input orientation, transform, output origin and validation status per stream. If a source changes, prevent stale metadata by ending the session or starting a new profile record. Fail on metadata write errors.
- [x] Test a second read of marked output without another flip. Require an explicit import profile for unmarked recordings. Update format and configuration contracts with chosen names, defaults and failure behavior.

## Exit evidence

- [x] Run all M0 widths, pitches and orientations through each codec. Replace expected failures with passing assertions while retaining legacy reader fixtures. Verify corner positions, channel order, padding and bounds errors. → [evidence](m1-evidence.md)
- [x] If available, run the [historical comparison](rewrite-proposal.md#existing-recordings) read-only on session 12 frame 2. Expect reversed rows to outperform stored rows (historically 73.1% versus 6.7%). Record a skip if absent. → `integration.session12_*` tests; missing fixture reports skip.
- [ ] Inspect a fresh game pair and sidecar before claiming live correction. Record DR separately. Offline results allow [M2](m2-durability.md) engineering while live checks remain open. → **Not run / open**: ETS2 installation and old plugin DLL are present, but no live/interactive run was performed and the game installation was not modified (verification rule); DR stays explicitly `unknown`/unverified.

## Review follow-ups

- [x] `TextureBuffer`/`ETS2Hook` inspect actual RTV/DSV descriptors (dimension, mip slice, array slice/size, resolved subresource) and reject unsupported GPU view configurations (`dx11_view_layout.*` + CPU boundary); regression tests cover descriptor mapping and rejection.
- [x] `ETS2Hook::saveBuffer()` checks every `CaptureResult` through CPU-only `writeSnapshotOutputs` and reports failed snapshot stage/stream/code/message accurately; regression test covers sidecar/color/depth failure propagation and hook skipping on metadata failure.
- [x] Removed unused `TakeScreenshot1()` swap-chain capture bypass path (no sidecar workflow) from `ETS2Hook.h/.cpp`.
- [x] Updated checklists, evidence and current-state; documented combined M0+M1 commit deviation without rewriting history.
