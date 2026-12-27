# Functionality Maps (per module)

Per-component file maps for the single `ETS2DataCapture.dll` plugin. **Read only the module(s) your task
touches** instead of scanning the repository. Each module lists key types, responsibilities and invariants;
it is descriptive and may lag the tree — verify against the code.

| Component | Module | Scope |
|---|---|---|
| Plugin lifecycle, DX11 hooks, capture controller | [`entry-and-hooks.md`](entry-and-hooks.md) | `dllmain.cpp`, exports, kiero hooks, `ETS2Hook` state machine/input/worker |
| Staging capture and output writers | [`capture-and-output.md`](capture-and-output.md) | `TextureBuffer`, `dx11_view_layout`, `capture_writers`, `session_metadata`, `half.hpp`, `TelemetryFile`, legacy reader fixtures/M1 CPU+WARP adapter tests |
| Telemetry SDK integration | [`telemetry.md`](telemetry.md) | `ets2dc_telemetry` events/channels/storage |
| Overlay, config, utilities | [`overlay-and-config.md`](overlay-and-config.md) | `ets2dc_imgui`, `config`, `utils`, `globals.h` |

## Not part of the active plugin
- `discarded-code.cpp` is excluded from all four build configurations (abandoned DirectInput8 / older capture experiments).
- `pch.cpp`, `pch.h`, `framework.h`, `Color.h`, `log.h` are not compiled or included by the active flow (PCH is disabled; legacy/unused helpers).
- Vendored trees: `imgui/` (Dear ImGui 1.83 WIP + DX11/Win32 backends), `scs_sdk_1_12/` (SDK headers/examples, not compiled), submodules `kiero/`, `plog/`, `fmt/`, `date/`, `readerwriterqueue/`.
- Build/test files: `ETS2DataCapture.sln`, `ETS2DataCapture.vcxproj`, `PropertySheet.props`, `ETS2DataCapture.def`, `tests/CaptureWriterTests.vcxproj`, `tests/AdapterIntegrationTests.vcxproj`, `scripts/*`, `patches/*`, `.github/workflows/ci.yml` (see [`../rules/agent-onboarding.md`](../rules/agent-onboarding.md) §2, [`../reference/contracts/plugin-api.md`](../reference/contracts/plugin-api.md), [`../implementation-plans/m0-evidence.md`](../implementation-plans/m0-evidence.md)).

## Keeping these current
When you add or change first-party source files, update the relevant module map. Do not recreate a monolith.
