# ADR-002: Depth source preference (real float target) with depth-stencil fallback

- **Status:** Accepted
- **Date:** 2026-12-21
- **Scope / Context:** Depth texture discovery and selection in `ETS2Hook.cpp` / `TextureBuffer.cpp`; commits `80cbab0` and `a3b7ff4`.

---

## Context
ETS2 does not expose a depth buffer through the IMath swap chain. The game renders the main scene into temporary targets: the color render target and depth-stencil view are visible via `OMGetRenderTargets` during `Draw`, and in some game versions/paths a `R16G16B16A16_FLOAT` render target is cleared per frame and appears to carry a linear/depth-like channel. Clear order and count vary between game versions, and a float target may be absent. The plugin needs capture to keep working across these variants while preferring the higher-precision float source when available.

## Decision(s)
### 1. Track color and depth resources independently
- `DrawHook` queries `context->OMGetRenderTargets(1, &rtv, &dsv)` and stores the last bound color resource in `pLastScreenshotTexture` and the depth-stencil resource in `pLastDepthTexture` separately, only for whichever target is still missing.
- `ClearRenderTargetViewHook` inspects cleared RTV resources while `captureDepth >= 2`: any `DXGI_FORMAT_R16G16B16A16_FLOAT` resource becomes `pRealDepthCandidate`, preferring the second clear call (`clearCalls == 1`) but accepting other float clears when no candidate exists.
- `CaptureBlock` promotes textures in priority order: `pRealDepthCandidate` (sets `depthTextureIsRealDepth = true`, writes `DR` half-float z) then `pLastDepthTexture` (sets `false`, writes `DP` packed 24-bit depth-stencil).
- `TakeScreenshot2` chooses `RealDepthTexture` vs `DepthBuffer` from `depthTextureIsRealDepth` (not from `captureDepth == 1` as before commit `80cbab0`).
- `PauseBlock` releases all tracked textures/candidates and resets the flag so stale resources are not reused across pause/resize.
- GUI `captureDepth` checkbox is multiplied by `2` in `updateSettings()` so enabling depth satisfies the `>= 2` float-target discovery gate.

## Consequences
- Depth output format is self-describing by magic (`DP` vs `DR`) and capture continues if no float target is cleared.
- The heuristic does not prove the float target is depth, has no frame/pass/viewport/format validation, retains resources until pause, and falls back silently to DSV which may not match the float target's semantics; writer row pitch/padding issues apply to both. See rewrite proposal P0 items 1–2 and M1/M3.
- Historical DP recordings (sessions 7–12) appeared row-inverted relative to BMP; correction is currently profile-specific at import, and the DR path was not live-verified in the review. See [`../reference/contracts/dataset-formats.md`](../reference/contracts/dataset-formats.md) and [`../rules/gotchas.md`](../rules/gotchas.md).
- Verified: compile/link and read-only recording analysis only; live DP/DR source validation remains pending (proposal M3).
