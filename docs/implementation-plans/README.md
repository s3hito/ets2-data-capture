# Implementation plans

The [rewrite proposal](rewrite-proposal.md) contains the review evidence and scope. [ADR-003](../decisions/adr-003-rewrite-baseline-and-milestones.md) remains proposed. These checklists describe future work. See [current state](../current-state.md) for verified progress.

## Execution order

- [M0 — Reproduce the baseline](m0-baseline.md) ([evidence](m0-evidence.md))
- [M1 — Correct the writer](m1-writer.md) ([evidence](m1-evidence.md))
- [M2 — Own samples and commit complete frames](m2-durability.md)
- [M3 — Validate render sources and calibration](m3-sources.md)
- [M4 — Finish runtime separation, tooling and packaging](m4-packaging.md)

Start with M0 and M1 as separate reviews. Preserve working edits, vendor trees, the game installation and original recordings. Keep the viewer out of scope. Pause training collection pending source, pairing and lifetime verification.

## Evidence for each review

Record changed files, commands, results, remaining risks and pending live checks. Use [isolated builds and the documentation audit](../rules/agent-onboarding.md#2-canonical-commands). Update affected contracts, module maps and status as implementation lands. Continue independent offline work when ETS2 is unavailable. Leave skipped checks open.

## Completed phases

- [M0 — Reproduce the baseline](m0-baseline.md) ([evidence](m0-evidence.md), [hosted CI run](https://github.com/s3hito/ets2-data-capture/actions/runs/52161786304)): all checks complete. Kept in place for link stability rather than moved to `archive/` yet.
- M1 offline + review follow-ups complete; fresh in-game pair/sidecar and DR validation remain open (M3).

## Archived completed phases

None yet.
