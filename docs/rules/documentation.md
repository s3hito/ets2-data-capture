# Documentation Rules — ETS2 Data Capture

Documentation is a deliverable. This is the operational checklist that keeps docs usable for the next
agent. Referenced from [`../../AGENTS.md`](../../AGENTS.md) and [`agent-onboarding.md`](agent-onboarding.md).

## Change → document mapping
| Change | Must update |
|---|---|
| New/renamed/removed export, hook binding, config key, filename token, or output-format field | `docs/reference/contracts/` (matching subsystem file) |
| New/renamed script, command, or verification gate | `docs/rules/agent-onboarding.md` §2 + `docs/current-state.md` |
| New/renamed source file or changed source responsibilities | `docs/functionality/main.md` + matching `docs/functionality/<module>.md` |
| Subsystem boundary, hook/capture flow, deployment/packaging change | `docs/architecture.md` + `docs/roadmap.md` |
| Important architectural decision or deviation from plan | new ADR in `docs/decisions/`, listed in `docs/current-state.md` |
| Build/test procedure or live-verification rule | `docs/rules/agent-onboarding.md` + `docs/reference/environment-matrix.md` |
| New trap, gate, or non-obvious workflow | `docs/rules/gotchas.md` (and/or relevant rule file) |
| Progress, verification results, limitations | `docs/current-state.md` (and `docs/roadmap.md` if status changed) |

## Navigation-doc rule
A fresh agent starts from `agent-onboarding.md`, then opens `gotchas.md` / `reference/contracts/` as needed.
A change is not documented if it is only reachable from `current-state.md`. Link new public exports, config
keys, file-format fields, commands and traps from a navigation doc.

## Definition of Done
1. Walk the mapping table; update every affected row in the same task.
2. Update the functionality map for any module whose files or responsibilities changed.
3. Update `current-state.md` with status, what was actually verified (exact commands/results) and limitations.
4. Add an ADR for decisions/deviations and list it in `current-state.md`.
5. Verify reachability from a navigation doc.
6. Keep docs lean:
   - Present state over chronological narratives; archive history instead of narrating it in active docs.
   - Split overgrown files (>300 lines or multiple independent topics) into a folder with a `main.md` index; never recreate a monolith.
   - Never prune active contracts, behavioral invariants, default values, traps/gotchas, commands, or ADR cross-references.
7. Run the documentation audit and an isolated x64 build; keep both green (or record the exact blocker).

## Automated freshness checks
No repo-local doc test exists; run the bundled `document-repo` skill audit against the repo root:
```bash
python "<document-repo skill dir>/scripts/audit_docs.py" --root .
```
It checks size budgets (300-line hard limit for active docs), broken relative links in `docs/`, root
`AGENTS.md` and `README.md`, ADR registration in `current-state.md`, and module/contract index coverage.
Other mechanically checkable expectations:
- every file under `docs/functionality/` (except `main.md`) is linked from `functionality/main.md`;
- every file under `docs/reference/contracts/` (except `main.md`) is linked from `contracts/main.md`;
- every `docs/decisions/adr-*.md` is listed in `docs/current-state.md`.

## Adding an ADR
- File name: `docs/decisions/adr-NNN-short-slug.md` (next number; never reuse).
- Sections: Status, Date, Scope/Context, Context, Decision(s), Consequences.
- Register the new ADR in `docs/current-state.md` §3.

## Style
- Prefer updating an existing doc over creating a parallel one; link instead of duplicating.
- Keep navigation docs and indexes scannable (≤80 lines for index files).
- When docs disagree with the tree, treat the tree as ground truth, fix the doc, and report the conflict.
- Refresh verification dates/claims in `current-state.md` only for checks actually run.
