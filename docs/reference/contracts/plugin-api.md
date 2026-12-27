# Plugin API & Hook Contracts

> **Paths:** `dllmain.cpp`, `ETS2DataCapture.def`, `ets2dc_dx11hook.h/.cpp`, `ETS2Hook.h/.cpp`, `scripts/stage_kiero.ps1`, `patches/kiero-enable-d3d11-minhook.patch`  
> **Scope:** Exported SCS plugin entry points, SDK registration contract, DX11 hook bindings and `ETS2Hook` hook-handler signatures.

---

## Exported SCS plugin callbacks
Defined in [`dllmain.cpp`](../../../dllmain.cpp), exported by name via [`ETS2DataCapture.def`](../../../ETS2DataCapture.def):
```cpp
SCSAPI_RESULT scs_telemetry_init(const scs_u32_t version, const scs_telemetry_init_params_t* const params);
SCSAPI_VOID scs_telemetry_shutdown(void);
```

### `scs_telemetry_init`
- Rejects any `version != SCS_TELEMETRY_VERSION_1_00` (`SCS_MAKE_VERSION(1, 0)`) with `SCS_RESULT_unsupported`; the bundled SDK header defines `SCS_TELEMETRY_VERSION_CURRENT` as `1_01`, so only `1_00` is accepted.
- On first successful call in the process (`log_initialized` guard): `ets2dc_config::init()` (reads `Documents\ETS2DataCapture\ETS2DataCapture.conf`), initializes `plog` with rolling file appender to `Documents\ETS2DataCapture\ets2-data-capture.log` (severity from `LogLevel`, fallback `"error"`) plus `AppLog::appLog`, writes `***** Log initialized ******`.
- Calls `ets2dc_telemetry::init(version, params)`; if it is not `SCS_RESULT_ok`, returns that result and does not initialize DX11 hooks.
- Calls `ets2dc_dx11hook::init()` (`void`); DX11/kiero failure is only logged, and `scs_telemetry_init` still returns `SCS_RESULT_ok`.

### `scs_telemetry_shutdown`
- Calls `ets2dc_dx11hook::shutdown()` (deletes `ETS2Hook` if created, then unbinds kiero indices 8/23/74/111/114 and `kiero::shutdown()` if init succeeded) and logs `DLL Unloaded`. No explicit telemetry unregistration (SDK removes registrations automatically).

## Telemetry SDK registration
Implemented in [`ets2dc_telemetry.cpp`](../../../ets2dc_telemetry.cpp); state type `ets2dc_telemetry::telemetry_state` in [`ets2dc_telemetry.h`](../../../ets2dc_telemetry.h).

| Kind | SCS name / event | Requested value type | Storage / handler | Notes |
|---|---|---|---|---|
| Event | `SCS_TELEMETRY_EVENT_frame_start` | — | `telemetry_frame_start` | Current stub (no-op) |
| Event | `SCS_TELEMETRY_EVENT_frame_end` | — | `telemetry_frame_end` | Current stub (no-op) |
| Event | `SCS_TELEMETRY_EVENT_paused` | — | `telemetry_pause` | Sets `output_paused = true`, logs |
| Event | `SCS_TELEMETRY_EVENT_started` | — | `telemetry_pause` | Sets `output_paused = false`, logs |
| Channel | `SCS_TELEMETRY_TRUCK_CHANNEL_world_placement` | `fplacement` | `telemetry.truck_placement` (`scs_value_fplacement_t`) | SDK declares `dplacement`; registration result unchecked |
| Channel | `SCS_TELEMETRY_TRUCK_CHANNEL_local_linear_velocity` | `fvector` | `telemetry.linear_valocity` (field typo) | — |
| Channel | `SCS_TELEMETRY_TRUCK_CHANNEL_local_angular_velocity` | `fvector` | `telemetry.angular_velocity` | — |
| Channel | `SCS_TELEMETRY_TRUCK_CHANNEL_local_linear_acceleration` | `fvector` | `telemetry.linear_acceleration` | — |
| Channel | `SCS_TELEMETRY_TRUCK_CHANNEL_local_angular_acceleration` | `fvector` | `telemetry.angular_acceleration` | — |
| Channel | `SCS_TELEMETRY_CHANNEL_local_scale` | `float` | `telemetry.local_scale` (`scs_value_float_t`) | — |

- All event registrations must succeed (`== SCS_RESULT_ok`) or `init` calls `params->common.log(SCS_LOG_TYPE_error, "Unable to register event callbacks")` and returns `SCS_RESULT_generic_error`.
- Channels are registered with `SCS_U32_NIL` index and `SCS_TELEMETRY_CHANNEL_FLAG_no_value`; when the SDK invokes a handler with `value == nullptr`, stored fields are zeroed.
- `init` logs game id/version, warns for unknown game ids, game version below `SCS_TELEMETRY_EUT2_GAME_VERSION_1_00` (or ATS `1_00`), or major version above the SDK's implemented `VERSION_CURRENT` (ETS2 newest implemented `1_16`, mapped to patch 1.36; ATS `1_03`). Warnings do not reject init.
- Global pause state: `extern bool output_paused` starts `true` until a `started` event.

## DX11 hook layer
Namespace `ets2dc_dx11hook` in [`ets2dc_dx11hook.h`](../../../ets2dc_dx11hook.h) / [`ets2dc_dx11hook.cpp`](../../../ets2dc_dx11hook.cpp):
```cpp
namespace ets2dc_dx11hook {
    void init();
    void shutdown();
}
```
`init()` calls `kiero::init(kiero::RenderType::D3D11)`; on non-success logs `Kiero DX11 initialization failed (status N), check kiero.h (KIERO_INCLUDE_D3D11 / KIERO_USE_MINHOOK), DX11 not hooked` and returns. On success it binds:

| Vtable index | Method | Original typedef | Effective handler behavior |
|---:|---|---|---|
| 8 | `Present` | `long(__stdcall*)(IDXGISwapChain*, UINT, UINT)` | `ETS2Hook::PresentHook`: lazy init, timer, capture/pause block, original call |
| 23 | `CreateTexture2D` | `long(__stdcall*)(ID3D11Device*, D3D11_TEXTURE2D_DESC*, D3D11_SUBRESOURCE_DATA*, ID3D11Texture2D**)` | `ETS2Hook::CreateTexture2DHook`: forwards original only |
| 74 | `Draw` | `void(__stdcall*)(ID3D11DeviceContext*, UINT, UINT)` | `ETS2Hook::DrawHook`: `OMGetRenderTargets(1, ...)` tracking while capturing, then original call |
| 111 | `ClearRenderTargetView` | `void(__stdcall*)(ID3D11DeviceContext*, ID3D11RenderTargetView*, const FLOAT[4])` | `ETS2Hook::ClearRenderTargetViewHook`: float-target candidate detection, original call, increments clear counter |
| 114 | `ClearDepthStencilView` | `void(__stdcall*)(ID3D11DeviceContext*, ID3D11DepthStencilView*, UINT, FLOAT, UINT8)` | `ETS2Hook::ClearDepthStencilViewHook`: forwards original only |

- Effective `kiero.h` must be compiled with `KIERO_INCLUDE_D3D11 1` and `KIERO_USE_MINHOOK 1`; pinned defaults are `0/0`. Since M0, `ETS2DataCapture.vcxproj` (`StageKiero` target) stages pinned `kiero` + nested `minhook` via `git archive` into `$(IntDir)kiero_stage`, applies the tracked patch strictly, compiles `kiero.cpp`/MinHook from that tree, and resolves plugin `#include "kiero.h"` there via `AdditionalIncludeDirectories`; the working submodule is never reset. `scripts/stage_kiero.ps1` asserts both flags are `1`; `scripts/build.ps1` verifies the `/showIncludes` trace contains only staged `kiero.h`/`MinHook.h`. See [`../rules/gotchas.md`](../../rules/gotchas.md), [ADR-004](../../decisions/adr-004-reproducible-kiero-staging-and-writer-tests.md).
- On successful kiero init, `new ETS2Hook()` is constructed and stored in a file-static global; `hook` stays non-null after `shutdown()` deletes it (dangling global currently).

## `ETS2Hook` seam
Declared in [`ETS2Hook.h`](../../../ETS2Hook.h), implemented in [`ETS2Hook.cpp`](../../../ETS2Hook.cpp):
```cpp
class ETS2Hook {
public:
    bool Initialized;
    HRESULT Init(IDXGISwapChain* swapChain);
    HRESULT PresentHook(ets2dc_dx11hook::Present oPresent, IDXGISwapChain* swapChain, UINT SyncInterval, UINT Flags);
    void DrawHook(ets2dc_dx11hook::Draw oDraw, ID3D11DeviceContext* context, UINT VertexCount, UINT StartVertexLocation);
    HRESULT CreateTexture2DHook(ets2dc_dx11hook::CreateTexture2D oCreateTexture2D, ID3D11Device* device,
        D3D11_TEXTURE2D_DESC* pDesc, D3D11_SUBRESOURCE_DATA* pInitialData, ID3D11Texture2D** ppTexture2D);
    void ClearDepthStencilViewHook(ets2dc_dx11hook::ClearDepthStencilView oClearDepthStencilView,
        ID3D11DeviceContext* deviceContext, ID3D11DepthStencilView* pDepthStencilView, UINT ClearFlags, FLOAT Depth, UINT8 Stencil);
    void ClearRenderTargetViewHook(ets2dc_dx11hook::ClearRenderTargetView oClearRenderTargetView,
        ID3D11DeviceContext* deviceContext, ID3D11RenderTargetView* pRenderTargetView, const FLOAT ColorRGBA[4]);
};
```
Invariants:
- `capturing`: `0` off, `1` just restarted (reinitialize session on next eligible frame), `2` running. `IsCapturing()` requires `capturing ∈ {1,2}` and `!ets2dc_telemetry::output_paused`.
- `Init` runs once on first `Present`; it detaches the `saveBuffer` worker thread.
- Hook bindings/decisions: [ADR-001](../../decisions/adr-001-dx11-vtable-hooks-via-kiero-minhook.md), [ADR-002](../../decisions/adr-002-depth-source-preference-and-fallback.md).
