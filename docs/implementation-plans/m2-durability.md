# M2 — Own samples and commit complete frames

[Plan index](README.md) · Builds on [M1](m1-writer.md) · Proposed

Keep render-pass discovery unchanged. One accepted request owns its original identity, requested streams and telemetry through publication or cancellation.

## Implementation order

1. **Control lifetime.** In dllmain.cpp and ets2dc_dx11hook.cpp propagate initialization failures, unwind partial bindings in reverse order and contain exceptions at callback boundaries. Guard callback entry and original-call forwarding during shutdown. In ETS2Hook model idle → recording → draining → idle with an explicit fault and reset path. Separate settings changes from Start and Stop. Use steady-clock deadlines and record skipped intervals.
2. **Freeze telemetry.** In ets2dc_telemetry and TelemetryFile check every registration, request native dplacement and serialize with round-trip precision. Publish a synchronized immutable frame-end snapshot with channel validity, SDK time and host receipt time. Fix both Euler operators to heading, pitch, roll. Version the row schema. At submission attach session/frame IDs, render time and snapshot. Report skew only across comparable clocks.
3. **Own readback.** Replace constructor-side mapping in TextureBuffer with a bounded reusable staging ring. Store submission metadata in the slot. On the render thread poll completion on later frames, scope each successful Map with Unmap and copy rows into move-only CPU storage. Use ComPtr for graphics ownership. Cancel the entire request if any required stream fails.
4. **Bound work.** Budget staging and CPU bytes as well as slots before admission. Reject over-budget samples with reasons. Wake a sleeping joinable consumer on work or shutdown. Move only CPU samples across threads. Log IDs by value before transfer. Simulation must release reservations without publishing files.
5. **Publish last.** Create an exclusive session directory and extend M1 metadata with plugin/game versions, render settings and calibration status. Stage requested images and telemetry, check writes, flushes and closes, then rename files without overwriting. For shared telemetry.txt record a checked byte range keyed by sample ID. Append and flush a complete manifest record last. A failed or uncertain append faults the session pending reconciliation.
6. **Drain safely.** Stop admission, preserve forwarding and wait for active capture callbacks. Finish or explicitly cancel GPU slots on the context owner. Restore window procedure and raw input, drain or cancel queued work, join before releasing dependencies and clear globals. Keep original trampolines valid until callers are clear. Make partial and repeated teardown safe.

## Reader contract

Record IDs, requested streams, paths and lengths, dimensions, format/channel, encoding, units, invalid policy, telemetry validity and timing domains per entry. Accept only terminated, parseable entries with all references verified. Report trailing fragments, unreferenced telemetry ranges and orphan files without deleting originals. Never count a queued sample as committed.

## Fault matrix

| Inject or exercise | Required evidence |
|---|---|
| Failed bind, unload before Present, repeat shutdown, overlay open | Original calls forwarded once, no dangling callbacks, worker or input capture |
| Create/Map failure on second stream, delayed completion, simulation | Balanced maps and reservations, no partial entry, original frame ID retained |
| Slow consumer, byte/slot exhaustion, Stop with backlog, restart | Bounded memory, reasoned drops, no cross-session writes or idle spin |
| Short write, disk full, close/rename failure, interruption at each commit step | Reopen with independent reader. No partial sample accepted. Reconcile uncertain commits before retry. |
| Missing SDK channel, distinct angles, large coordinates, concurrent callbacks | Explicit validity, preserved pitch and precision, no mixed snapshots |

Automate deterministic cases with fake graphics, clock and file operations. Repeat shutdown and backlog checks on a DX11 host. At drain reconcile admitted requests against commits, cancellations and failures with zero outstanding work. Resolve ownership failures before [M3](m3-sources.md) changes discovery.
