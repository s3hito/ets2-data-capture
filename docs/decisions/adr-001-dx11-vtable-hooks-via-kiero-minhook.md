# ADR-001: DX11 vtable hooks via kiero/MinHook

- **Status:** Accepted
- **Date:** 2026-12-21
- **Scope / Context:** DirectX 11 hooking in `ets2dc_dx11hook.cpp` / `ETS2Hook.cpp`; commit `39790d6` enabled the required kiero flags.

---

## Context
The DLL is loaded through the SCS Telemetry SDK export mechanism, not injected by a renderer. To capture frames it must intercept the game's existing D3D11 immediate context without modifying game files or shipping a new renderer. The game creates its own swap chain/device, so the plugin needs vtable-level hooks that can be installed after load.

## Decision(s)
### 1. Hook the D3D11 vtable through kiero with MinHook
- `ets2dc_dx11hook::init()` calls `kiero::init(kiero::RenderType::D3D11)`, then binds fixed vtable indices via `kiero::bind`:
  - `8` → `Present`
  - `23` → `CreateTexture2D` (forwarding only)
  - `74` → `Draw` (captures last bound RTV/DSV resources while capturing)
  - `111` → `ClearRenderTargetView` (detects float "real depth" clear candidates)
  - `114` → `ClearDepthStencilView` (forwarding only)
- Trampolines call through the original function pointers when the global `ETS2Hook` is unset or not initialized.
- Hook installation requires effective `KIERO_INCLUDE_D3D11 1` and `KIERO_USE_MINHOOK 1`. Since [ADR-004](adr-004-reproducible-kiero-staging-and-writer-tests.md), the build stages the pinned kiero + MinHook revisions into `$(IntDir)kiero_stage` and applies the tracked [`patches/kiero-enable-d3d11-minhook.patch`](../../patches/kiero-enable-d3d11-minhook.patch) with `git apply --check`; working submodule files are ignored and never reset (the original local edit is preserved if present).
- Failure of `kiero::init` logs `Kiero DX11 initialization failed ... DX11 not hooked` and skips creating `ETS2Hook` (no hooks, no overlay). Bind failures are logged individually.

## Consequences
- The plugin stays a thin in-process hook layer and needs no external injector; SCS SDK exports remain the only load-time contract.
- Clean checkouts reproduce the effective `1/1` flags through the staged pinned patch (ADR-004); no manual submodule edit is required, and the include trace is verified by `scripts/build.ps1`.
- The pin relies on kiero vtable indices and hooking the first D3D11 device; device recreation/resize or multiple devices are not handled by the current code (diagnostics P1 in rewrite proposal).
- Verified: compile/link of the hook code and historical live use per repository history; no live ETS2 run was performed during the 2026-12-27 documentation baseline.
