# M0 — Reproduce the baseline

[Plan index](README.md) · First milestone · Complete, including hosted CI on recursive checkout ([evidence](m0-evidence.md))

Deliver a clean-checkout build and an independent way to detect writer regressions before changing output.

> **Commit note:** M0 and M1 were committed together in `b6365a8` instead of the requested separate milestone commits because their same-session changes were interleaved in shared files/tests/docs. History was not rewritten; review follow-up fixes are in `c06fdb5` and CI staging/artifact fix `fb01257`. See [evidence](m0-evidence.md#commit-history-deviation).

## 1. Capture the starting point

- [x] Record HEAD, working differences including untracked inputs, recursive submodule SHAs and the inner Kiero diff. Record MSBuild, cl.exe, SDK and toolset versions alongside commands and exit codes. Separate the local Debug language setting from the committed project. → [evidence](m0-evidence.md#1-starting-point)
- [x] Run both [isolated builds](../rules/agent-onboarding.md#2-canonical-commands). Inspect the DLL exports against [plugin API](../reference/contracts/plugin-api.md). Retain logs and identify any configuration blocked by missing tools. → [evidence](m0-evidence.md#2-baseline-isolated-builds-and-exports)

## 2. Make the build reproducible

- [x] Add a tracked build helper and reviewed patch for the pinned Kiero revision. Stage the pinned sources including MinHook under the intermediate directory. Check patch context and fail on unexpected input. Never reset the working submodule. → [`scripts/stage_kiero.ps1`](../../scripts/stage_kiero.ps1), [`scripts/build.ps1`](../../scripts/build.ps1), [`patches/kiero-enable-d3d11-minhook.patch`](../../patches/kiero-enable-d3d11-minhook.patch)
- [x] In ETS2DataCapture.vcxproj route both kiero.cpp and plugin includes to the staged tree. Check the compiler's include trace and assert KIERO_INCLUDE_D3D11 and KIERO_USE_MINHOOK equal 1 in the effective header. Break one flag in a disposable copy to prove the check fails. → [evidence](m0-evidence.md#3-reproducible-build-and-kiero-staging-evidence)
- [x] Run Windows CI from a recursive checkout with v142, separate output/intermediate directories per configuration and both deployment paths overridden to absent directories. Run twice to catch stale staging. Verify no plugin install or vendor diff. → GitHub Actions run [`52161786304`](https://github.com/s3hito/ets2-data-capture/actions/runs/52161786304) passed both `Debug` and `Release` x64 jobs on clean recursive checkout (two isolated builds each, claims confirmed, CPU tests 56 passed/2 skipped + WARP adapter tests 4 passed, submodules+working tree unchanged); earlier run `52158475772` also passed. Run executed on fork `s3hito/ets2-data-capture` because authenticated account has read-only upstream permission; see [evidence](m0-evidence.md#5-accessible-completion-evidence-and-review-follow-ups).
- [x] Retain accessible build logs, test results and DLL export comparisons as completion evidence. → Local concise logs/tests/exports and downloaded CI logs retained under [`evidence/`](evidence/) (`m0-*.log`, `m0-ci-52158475772-*.log`, `m0-ci-52161786304-*.log`, `m1-adapter-tests-*.log`, `m1-ci-52161786304-adapter-tests-*.log`); full logs uploaded as CI artifacts `evidence-Debug`/`evidence-Release` in run `52161786304`.

## 3. Characterize legacy output

- [x] Add a CPU-only x64 test project to ETS2DataCapture.sln. Introduce the smallest seam around the three TextureBuffer.cpp save routines to feed synthetic mapped bytes without a device. Preserve existing loops and compare tight-row output before and after extraction. → [`tests/CaptureWriterTests.vcxproj`](../../tests/CaptureWriterTests.vcxproj), [`capture_writers.cpp`](../../capture_writers.cpp)
- [x] Build an independent reader using explicit little-endian offsets from [dataset formats](../reference/contracts/dataset-formats.md). Do not share production structs or row math. Report declared and actual lengths separately so malformed legacy BMPs remain observable. → [`tests/independent_reader.cpp`](../../tests/independent_reader.cpp)
- [x] Generate 3-row images of widths 3, 4 and 1919. Mark each corner and middle row distinctly. Repeat with tight rows and extra sentinel bytes. Check hand-authored BGR bytes, DP codes 0, 0x123456 and 0xffffff with varying stencil, and DR half bits with distinct neighboring channels. → [`tests/generate_legacy_goldens.py`](../../tests/generate_legacy_goldens.py), [`tests/fixtures/legacy/`](../../tests/fixtures/legacy/)
- [x] Keep historical byte expectations separate from correctness assertions. Record failing cases by defect for pitch drift, BMP size/padding, inverted profile and DR extrema. Fail CI on unexpected outcomes. A missing optional session 12 fixture is a reported skip. → [defect table](m0-evidence.md#4-legacy-goldens-independent-reader-and-defect-table)

## Handoff to [M1](m1-writer.md)

Attach the two build logs, effective flag evidence, export comparison and defect-to-test table in [M0 evidence](m0-evidence.md). Reproducibility without local edits and deterministic fixture results are verified locally; the only open M0 item is a GitHub-hosted Windows CI run. A linked DLL gives no evidence that callbacks run.
