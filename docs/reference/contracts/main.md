# Contracts (Cheat Sheets)

Copy-paste signatures and on-disk formats for the interfaces most code and data consumers touch. Prefer this
over opening source just to learn a signature or byte layout. Source of truth is still the tree — if this
disagrees with the code, fix this file.

## Subsystem Contract Index
| Subsystem | Contract module | Scope |
|---|---|---|
| **Plugin API & hooks** | [`plugin-api.md`](plugin-api.md) | `scs_telemetry_init`/`shutdown`, SCS events/channels, kiero vtable bindings, `ETS2Hook` hooks |
| **Configuration & naming** | [`configuration.md`](configuration.md) | `ETS2DataCapture.conf` keys/defaults, log levels, config behavior, filename tokens, GUI settings |
| **Dataset formats** | [`dataset-formats.md`](dataset-formats.md) | `.bmp` header/payload, `.depth.raw` DP/DR headers, `telemetry.txt` line format, session layout |

## Navigation Rule
Read **only the contract module for the component you are modifying**. Do not load all contracts into context
when only one subsystem is needed. Cross-references: traps in [`../rules/gotchas.md`](../../rules/gotchas.md),
decisions in [`../decisions/`](../../decisions/), active rewrite/validation in [`../implementation-plans/rewrite-proposal.md`](../../implementation-plans/rewrite-proposal.md).
