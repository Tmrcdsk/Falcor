# Current Status

## Current Milestone

Completed milestone: M02: Initial RIS / Reservoir, no reuse.

Active transition: prepare for M03 Temporal reuse by exporting reservoir/state across passes.

## Last Completed Task

Implemented `InitialCandidatePass` as a real initial RIS / reservoir pass instead of a direct-light-only baseline.

Current behavior:

- Runs `candidateCount` candidate sampling attempts per pixel through the runtime-controllable `candidateCount` property.
- Samples analytic lights, emissive lights, and environment light as candidate source families.
- Computes a per-candidate target weight at the current shading point.
- Uses weighted reservoir sampling to keep one selected sample `y`.
- Keeps `wSum`, final contribution weight `W`, and effective sample count `M` separate in `ReSTIRReservoir`.
- Produces the current visible output as `material emission + selectedContribution * reservoir.W`.
- Exposes the required M02 debug outputs:
  - `selectedLightID`
  - `reservoirWSum`
  - `reservoirM`
  - `reservoirW`

## Verified

- `GBufferPass` produces the surface data needed by the initial reservoir path, including world position, world normal, linear depth, material parameters, view direction, motion vector, instance ID, and primitive ID.
- `ReSTIRData.slangh` defines the shared `ReSTIRLightSample`, `ReSTIRSurfaceData`, `ReSTIRReservoir`, and `ReSTIRHistoryData` contracts.
- `InitialCandidatePass` consumes the G-buffer outputs directly and writes the four reservoir debug textures.
- `scripts/ReSTIRDI.py` connects and marks the G-buffer and reservoir debug outputs.
- `ReSTIRReservoirDebugOutputs` covers the reservoir helper/debug contract.
- `ReSTIRInitialCandidatePassIntegration` covers the real render graph path at `candidateCount = 1 / 4 / 8 / 16`.
- `restir_docs/ReSTIR_Stage3_Implementation.md` documents the current initial RIS / reservoir stage.

## Last Validation

- `build\windows-vs2022\bin\Release\FalcorTest.exe --test-case ReSTIRReservoirDebugOutputs`
  - Result: passed on D3D12 and Vulkan.
- `build\windows-vs2022\bin\Release\FalcorTest.exe --test-case ReSTIRInitialCandidatePassIntegration`
  - Result: passed on D3D12 and Vulkan.

## Known Issues / Not Started

- No temporal reuse yet.
- No history buffer ping-pong yet.
- `TemporalResamplingPass` is still a pass-through blit.
- No spatial reuse yet.
- `SpatialResamplingPass` is still a pass-through blit.
- `FinalShadingPass` still passes through the current color output and does not consume a structured reservoir.
- The full `ReSTIRReservoir` is not yet written as a cross-pass resource; only color plus debug textures are exported.
- No cross-light-family MIS beyond the current minimal source-family selection strategy.
- No reference comparison script yet.

## Next Task

Before implementing temporal reuse logic, make the selected reservoir/state from `InitialCandidatePass` available as a cross-pass resource that later passes can consume.

Recommended next step:

1. Add explicit reservoir/state output resources to `InitialCandidatePass`.
2. Keep the existing four debug outputs unchanged.
3. Update `TemporalResamplingPass` to consume the current-frame canonical reservoir while still doing no temporal merge.
4. Document the new cross-pass reservoir layout.

## Important Constraints

- Do not implement spatial reuse before temporal reuse is verified.
- Do not remove the existing reservoir debug outputs.
- Do not merge `wSum`, `W`, and `M`.
- Do not use RTXDI as a replacement for the custom learning implementation.
- Do not modify UE5 migration notes unless the current milestone explicitly requires it.
