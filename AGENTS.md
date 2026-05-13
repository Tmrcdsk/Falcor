# AGENTS.md

## Instruction Scope

This file is the project-level Codex instruction file for the whole Falcor checkout.

Codex reads instructions by scope:

1. Global instructions.
2. This project-level `AGENTS.md`.
3. Any closer `AGENTS.md` in a subdirectory that contains the files being edited.

When instructions conflict, the closest applicable file wins, as long as it does not violate higher-priority system or developer rules. A subdirectory `AGENTS.md` should narrow or add rules for that subtree; it should not silently redefine the project goal.

## Project Goal

This repository is currently used to implement a minimal, research-oriented ReSTIR DI prototype in Falcor before any UE5 port.

Priorities, in order:

1. Algorithm correctness.
2. Clear debug visibility.
3. Incremental milestones.
4. Reproducible validation.
5. Readable documentation.

Do not implement full ReSTIR DI in one patch. Do not introduce ReSTIR GI, denoising, UE5 integration, RTXDI as a black-box replacement, or complex material support unless the active milestone explicitly asks for it.

## Status Source of Truth

Do not duplicate milestone status in this file. Read `restir_docs/CURRENT_STATUS.md` for the current milestone, last completed task, verified behavior, known gaps, and next recommended task.

If the implementation state changes, update `restir_docs/CURRENT_STATUS.md` rather than adding a new status summary here.

## Repository Layout

Main ReSTIR implementation:

- `Source/RenderPasses/ReSTIR/`
  - `ReSTIR.cpp`: plugin registration.
  - `CMakeLists.txt`: ReSTIR plugin source list.
  - `GBufferPass.*`: prepares explicit surface data from `VBufferRT`.
  - `InitialCandidatePass.*`: current direct-light candidate generation and initial RIS / reservoir implementation.
  - `ReSTIRData.slangh`: shared `ReSTIRLightSample`, `ReSTIRSurfaceData`, `ReSTIRReservoir`, and `ReSTIRHistoryData` contracts.
  - `TemporalResamplingPass.*`: temporal reuse pass implementation.
  - `SpatialResamplingPass.*`: spatial reuse pass implementation.
  - `FinalShadingPass.*`: final reservoir resolve / shading pass.

Tests:

- `Source/Tools/FalcorTest/Tests/Rendering/ReSTIR/`
  - `ReservoirDebugTests.cpp`
  - `ReservoirDebugTests.cs.slang`

Validation scenes:

- `media/test_scenes/tutorial.pyscene`: used by the focused initial candidate integration test.

Render graph:

- `scripts/ReSTIRDI.py`
  - Builds the current graph: `VBufferRT -> GBufferPass -> InitialCandidatePass -> TemporalResamplingPass -> SpatialResamplingPass -> FinalShadingPass -> AccumulatePass -> ToneMapper`.
  - Marks G-buffer and reservoir debug outputs.

Documentation:

- `restir_docs/CURRENT_STATUS.md`: current milestone, completed work, known gaps, next task.
- `restir_docs/ReSTIR_GBufferPass.md`: G-buffer design.
- `restir_docs/ReSTIR_DirectLightingBaseline.md`: direct-light baseline design.
- `restir_docs/ReSTIR_CoreDataStructures.md`: shared data structure contracts.
- `restir_docs/ReSTIR_Stage3_Implementation.md`: current initial RIS / reservoir implementation.
- `restir_docs/ReSTIR_stage_1.md`, `ReSTIR_stage_2.md`, `ReSTIR_stage_3.md`: stage notes.

Generated or external areas:

- `build/`, `bin/`, generated shader copies, generated Visual Studio files, screenshots, cache files, and downloaded dependencies are not source of truth and must not be committed.
- Do not edit unrelated Falcor framework files unless the current task makes it necessary.

## Generated Artifacts Policy

Do not commit build products, caches, generated Visual Studio files, or generated shader copies.

Validation screenshots or captures may only be committed if:

1. they are explicitly referenced by a validation document,
2. they are stored under an approved documentation/captures directory,
3. the current task is a validation/documentation task.

Otherwise, store captures locally and document their path.

## Required Reading Before Work

Before starting any ReSTIR task, read:

1. `restir_docs/CURRENT_STATUS.md`
2. `restir_docs/ReSTIR_CoreDataStructures.md`
3. the current milestone or stage document named in `CURRENT_STATUS.md`
4. the design note for the pass being changed, if it exists
5. the relevant source files under `Source/RenderPasses/ReSTIR/`

For the current M02/M03 transition, also read:

- `restir_docs/ReSTIR_Stage3_Implementation.md`

If a requested milestone document is missing, update or create the documentation task first.

## Milestone Order

Do not skip milestones:

1. M00: Project bootstrap and documentation system.
2. M01: Direct lighting baseline.
3. M02: Initial RIS / reservoir, no reuse.
4. M03: Temporal reuse.
5. M04: Spatial reuse.
6. M05: Confidence / history length / caps.
7. M06: Validation, debug views, comparison with reference.
8. M07: UE5 migration notes.

Rules:

- Never implement temporal reuse before M02 is verified.
- Never implement spatial reuse before M03 is verified.
- Before M03 merge logic, first expose the current-frame canonical reservoir/state as a cross-pass resource.
- Keep the current-frame canonical candidate, temporal reused candidate, and spatial reused candidate conceptually separate.

## Build Commands

Preferred targeted ReSTIR plugin build on this machine:

```powershell
& 'D:\vs\MSBuild\Current\Bin\amd64\MSBuild.exe' 'E:\GithubProject\Falcor\build\windows-vs2022\Source\RenderPasses\ReSTIR\ReSTIR.vcxproj' /t:Build '/p:Configuration=Release;Platform=x64' /m
```

Build all Release targets only when the change touches shared infrastructure or test binaries must be rebuilt:

```powershell
& 'D:\vs\MSBuild\Current\Bin\amd64\MSBuild.exe' 'E:\GithubProject\Falcor\build\windows-vs2022\Falcor.sln' /t:Build '/p:Configuration=Release;Platform=x64' /m
```

If build files are missing or stale, use the repository's existing Falcor/CMake setup instead of inventing a new build layout.
These paths are machine-specific defaults for the current workstation. If they do not exist, locate the existing generated build directory or report that setup must be regenerated.

## Test Commands

Testing is task-dependent. First define what behavior the task needs to validate, then implement or update the focused test for that behavior when the change needs automated coverage.

Only run the focused ReSTIR test commands when the current task implements new test code, modifies existing test code, changes behavior covered by those tests, or claims a validation result from those tests. If the task only edits documentation or makes a change unrelated to those test contracts, do not run these commands just because they are listed here.

Existing focused ReSTIR test commands:

```powershell
build\windows-vs2022\bin\Release\FalcorTest.exe --test-case ReSTIRReservoirDebugOutputs
```

```powershell
build\windows-vs2022\bin\Release\FalcorTest.exe --test-case ReSTIRInitialCandidatePassIntegration
```

Current expected behavior:

- Both tests run on D3D12 and Vulkan.
- `ReSTIRReservoirDebugOutputs` validates the reservoir helper/debug contract.
- `ReSTIRInitialCandidatePassIntegration` validates the real graph path for `candidateCount = 1 / 4 / 8 / 16`.

These paths are machine-specific defaults for the current workstation.
If they do not exist, do not rewrite project files to match them.
Instead, locate the existing generated build directory or report that setup must be regenerated.

When adding a new ReSTIR feature, prefer adding a focused test in `Source/Tools/FalcorTest/Tests/Rendering/ReSTIR/` or documenting a precise manual validation path if automated testing is not practical yet.

If a test cannot be run, document the exact command, failure, and likely reason in the final response and in the relevant status or milestone document when the task changes project state.

## Manual Validation Contract

For rendering-affecting changes, document at least one manual validation path.

A manual validation record should include:

- scene name or script path,
- camera condition if relevant,
- candidate count or ReSTIR parameters,
- debug view selected,
- expected visual behavior,
- observed behavior,
- whether the result is accepted.

Minimum debug expectations:

### Initial Candidate / Reservoir

- Increasing `candidateCount` from 1 to 4/8/16 should generally reduce noise.
- Average brightness should not systematically explode with larger `candidateCount`.
- Selected light ID should vary in many-light scenes.
- `M` should be finite, non-negative, integer-like, and no greater than `candidateCount`.
- In controlled tests where every candidate is valid, `M` may match `candidateCount`.

### Temporal Reuse

- Static camera should reduce noise over frames.
- Disocclusion should reject invalid history.
- Temporal validity mask should not be uniformly valid during camera motion across edges.

### Spatial Reuse

- Accepted neighbor count should drop near depth/normal discontinuities.
- Excessive radius or weak rejection may cause edge bleeding and must be documented.

## Engineering Rules

For every task:

1. Start by summarizing the current milestone and task goal.
2. List files that will be modified.
3. Make the smallest code change that satisfies the task.
4. Follow existing Falcor render pass, resource reflection, shader include, and test patterns.
5. Keep debug toggles runtime-controllable where practical.
6. Keep debug outputs stable unless the task explicitly changes their contract.
7. Update documentation before considering the task complete.
8. Provide exact build/test commands and results.
9. If a command fails, record the failure and likely reason.
10. Do not use RTXDI as a replacement for the custom implementation.

For code changes:

- Prefer local pass-level changes over broad Falcor framework changes.
- Keep shader data contracts explicit and documented.
- Use existing Falcor samplers and scene binding patterns where they preserve the learning implementation.
- Do not hide important ReSTIR math inside large undocumented helpers.
- Do not remove existing debug views to simplify implementation.

## Task Start Protocol

Before editing ReSTIR code or algorithm documentation, first respond with:

1. current milestone,
2. current task goal,
3. files likely to be modified,
4. explicit non-goals,
5. validation plan,
6. documentation files that will be updated.

Do not edit ReSTIR code or algorithm documentation before this plan is stated.

For small documentation-only corrections that do not change algorithm status, it is enough to state the task goal and files being modified.

If the task scope is ambiguous, choose the smallest milestone-aligned interpretation and document the assumption.

## ReSTIR Invariants

Reservoir data must keep these concepts separate:

- selected sample `y`
- accumulated weight sum `wSum`
- final contribution weight `W`
- candidate count / confidence `M`

Do not merge `wSum`, `W`, and `M` into one variable.

Candidate/sample data must remain re-evaluable:

- `ReSTIRLightSample` is not just a light ID.
- Keep light type, selected identity, sampled position/direction context, generation PDF, radiance, and target estimate semantics clear.
- Do not treat environment, emissive, and analytic lights as if they all share the same identity model.

Temporal reuse must include validity checks:

- reprojected pixel valid
- depth compatible
- normal compatible
- object, instance, or primitive compatible when available

Spatial reuse must include neighborhood compatibility checks:

- depth threshold
- normal threshold
- optional material/object consistency

## ReSTIR Weight and PDF Contract

Keep the following concepts explicit in code and documentation:

- `pHat`: unnormalized target function evaluated at the current shading point for a candidate sample.
- `samplePdf`: probability density or discrete probability used to generate the candidate.
- `targetWeight`: the RIS candidate weight derived from the target function and proposal probability.
- `visibility`: binary or estimated visibility for the current shading point and candidate.
- `radiance`: emitted or incident radiance carried by the light sample.
- `W`: final reservoir contribution weight used during resolve.

Do not use one generic variable named `weight` when the distinction matters.

When reusing a temporal or spatial sample, re-evaluate the candidate under the current pixel's surface data unless the current milestone explicitly studies a cached approximation.

Document whether visibility is freshly traced, reused, or ignored for the current milestone.

## Cross-Pass Resource Contract

Keep reservoir resources stage-specific until the pipeline is validated.

Recommended logical resources:

- `canonicalReservoir`: output of `InitialCandidatePass`.
- `temporalReservoir`: output of `TemporalResamplingPass`.
- `spatialReservoir`: output of `SpatialResamplingPass`.
- `finalReservoir`: reservoir selected for final shading or resolve.
- `historyReservoir`: previous-frame reservoir used for temporal reuse.

Do not overwrite the canonical reservoir in-place during temporal or spatial reuse unless the milestone explicitly approves it.

`TemporalResamplingPass` should read canonical/current reservoir and previous history reservoir, then write temporal reservoir.

`SpatialResamplingPass` should read temporal reservoir, sample compatible neighbors, then write spatial reservoir.

`FinalShadingPass` should read the latest validated reservoir stage selected by the current milestone.

If a pass is still pass-through, document exactly which input is forwarded to which output.

## Documentation Rules

Every completed task must update at least one of:

- `restir_docs/CURRENT_STATUS.md`
- an existing relevant document under `restir_docs/`, such as:
  - `restir_docs/ReSTIR_GBufferPass.md`
  - `restir_docs/ReSTIR_DirectLightingBaseline.md`
  - `restir_docs/ReSTIR_CoreDataStructures.md`
  - `restir_docs/ReSTIR_Stage3_Implementation.md`
  - `restir_docs/ReSTIR_stage_N.md`
- a future milestone document, if added
- a future ADR under `restir_docs/decisions/`, if added

Use existing documentation filenames exactly.
Do not create near-duplicate files that differ only by capitalization, spacing, or stage naming.

If a new stage document is needed, prefer the naming pattern:

`restir_docs/ReSTIR_stage_N.md`

Before creating a new document, search `restir_docs/` for an existing equivalent document.

Documentation must state:

- what changed
- what is still not implemented
- how it was tested
- the next recommended task

Do not leave `CURRENT_STATUS.md` claiming an earlier milestone state after code advances.

## PR Expectations

Each PR or logical change should be small and milestone-aligned.

A PR description should include:

- milestone and task goal
- summary of changed files
- algorithm contract changes
- debug outputs added, changed, or preserved
- exact build/test commands and results
- documentation files updated
- known limitations and next recommended task

Use Conventional Commit style:

- `feat(restir): add reservoir buffer layout`
- `fix(validation): correct target weight normalization`
- `docs(milestone): update M02 validation notes`
- `refactor(pass): split initial sampling from resolve`
- `test(debug): add selected-light-id output`

Each commit should correspond to one logical change.

## Definition of Done

A task is complete only when:

1. The code compiles, or the build failure is documented with the exact command and likely reason.
2. Relevant focused tests pass, or failures are documented.
3. Rendering-affecting changes preserve or add debug visibility.
4. Documentation is updated.
5. `CURRENT_STATUS.md` reflects the current stage.
6. The next recommended task is written down.
7. The git diff is small, explainable, and does not include generated artifacts.

For documentation-only changes, build and tests are not required unless the document claims a new validation result. State that they were not run and why.


## Human Review Required

The human developer must review and approve changes that affect:

- reservoir update equations,
- target function definition,
- light sampling PDF convention,
- visibility handling,
- temporal reuse validity criteria,
- spatial reuse validity criteria,
- confidence / history length behavior,
- final shading normalization.

The agent may implement, test, and document these changes, but must not claim algorithmic correctness without human review.

## Forbidden Shortcuts

Do not:

- implement multiple ReSTIR milestones in one patch
- implement temporal and spatial reuse together
- rely on RTXDI as the ReSTIR implementation
- remove debug outputs to make code easier
- collapse reservoir fields into a single packed value before the algorithm is validated
- commit generated binaries, build output, screenshots, shader cache files, or downloaded dependencies
- change unrelated Falcor framework files unless necessary
