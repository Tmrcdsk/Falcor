# Current Status

## Current Milestone

Completed milestone: M02: Initial RIS / Reservoir, no reuse.

Active transition: M03 preparation. The current-frame canonical reservoir/state is now exported from `InitialCandidatePass` and consumed by `TemporalResamplingPass` as a pass-through resource.

## Last Completed Task

Added explicit cross-pass reservoir/state resources for the selected current-frame canonical reservoir.

Current behavior:

- `InitialCandidatePass` still runs `candidateCount` candidate sampling attempts per pixel and keeps one selected sample `y` with weighted reservoir sampling.
- The visible `InitialCandidatePass.output` remains `material emission + selectedContribution * reservoir.W`.
- The existing M02 debug outputs are unchanged:
  - `selectedLightID`
  - `reservoirWSum`
  - `reservoirM`
  - `reservoirW`
- `InitialCandidatePass` now also writes the canonical reservoir as six full-resolution textures:
  - `canonicalLightData`: `uint4(lightType, lightID, instanceID, primitiveID)`
  - `canonicalSamplePosDistance`: `float4(posW, distance)`
  - `canonicalSampleNormalPdf`: `float4(normalW, samplePdf)`
  - `canonicalSampleRadianceTarget`: `float4(radiance, targetPdf)`
  - `canonicalReservoirWeights`: `float4(wSum, W, M, cachedTargetPdf)`
  - `canonicalReservoirMetadata`: `uint4(age, sourceFrame, sourcePixel.x, sourcePixel.y)`
- `TemporalResamplingPass` consumes those canonical reservoir textures and forwards them unchanged to matching temporal reservoir outputs:
  - `temporalLightData`
  - `temporalSamplePosDistance`
  - `temporalSampleNormalPdf`
  - `temporalSampleRadianceTarget`
  - `temporalReservoirWeights`
  - `temporalReservoirMetadata`
- `scripts/ReSTIRDI.py` connects and marks the canonical and temporal reservoir resources.

## Verified

- `GBufferPass` produces the surface data needed by the initial reservoir path, including world position, world normal, linear depth, material parameters, view direction, motion vector, instance ID, and primitive ID.
- `ReSTIRData.slangh` defines the shared `ReSTIRLightSample`, `ReSTIRSurfaceData`, `ReSTIRReservoir`, and `ReSTIRHistoryData` contracts.
- `InitialCandidatePass` consumes the G-buffer outputs directly and writes the four reservoir debug textures plus the six canonical reservoir textures.
- `TemporalResamplingPass` reads the canonical reservoir textures and copies them to temporal reservoir textures without history lookup, reprojection, validity testing, or merge.
- `ReSTIRInitialCandidatePassIntegration` now also checks that canonical reservoir light type and `wSum/W/M` match the existing debug outputs.
- `ReSTIRTemporalReservoirPassthrough` checks that temporal reservoir outputs match canonical reservoir inputs on D3D12 and Vulkan.
- `restir_docs/ReSTIR_Stage3_Implementation.md` documents the current initial RIS / reservoir stage and the cross-pass canonical reservoir layout.

## Last Validation

- `& 'D:\vs\MSBuild\Current\Bin\amd64\MSBuild.exe' 'E:\GithubProject\Falcor\build\windows-vs2022\Source\RenderPasses\ReSTIR\ReSTIR.vcxproj' /t:Build '/p:Configuration=Release;Platform=x64' /m`
  - Result: passed.
- `& 'D:\vs\MSBuild\Current\Bin\amd64\MSBuild.exe' 'E:\GithubProject\Falcor\build\windows-vs2022\Source\Tools\FalcorTest\FalcorTest.vcxproj' /t:Build '/p:Configuration=Release;Platform=x64' /m`
  - Result: passed after rerunning outside the sandbox because MSBuild needed access to `C:\Users\Lin\AppData\Local\Microsoft SDKs`.
- `build\windows-vs2022\bin\Release\FalcorTest.exe --test-case ReSTIRReservoirDebugOutputs`
  - Result: passed on D3D12 and Vulkan.
- `build\windows-vs2022\bin\Release\FalcorTest.exe --test-case ReSTIRInitialCandidatePassIntegration`
  - Result: passed on D3D12 and Vulkan.
- `build\windows-vs2022\bin\Release\FalcorTest.exe --test-case ReSTIRTemporalReservoirPassthrough`
  - Result: passed on D3D12 and Vulkan.

## Known Issues / Not Started

- No temporal reuse yet.
- No history buffer ping-pong yet.
- `TemporalResamplingPass` is still a pass-through stage for both color and reservoir/state.
- No reprojection yet.
- No temporal validity checks yet.
- No reservoir merge between current and history samples yet.
- No spatial reuse yet.
- `SpatialResamplingPass` is still a pass-through blit.
- `FinalShadingPass` still passes through the current color output and does not consume the reservoir textures.
- No cross-light-family MIS beyond the current minimal source-family selection strategy.
- No reference comparison script yet.

## Next Task

Begin the smallest M03 temporal reuse slice:

1. Add previous-frame history storage for the temporal reservoir/state while keeping canonical, temporal, and future spatial resources separate.
2. Use motion vectors to locate the previous-frame pixel.
3. Add the first validity mask/debug output for reprojection success only.
4. Keep reservoir merge disabled until reprojection and history resource lifetime are validated.

## Important Constraints

- Do not implement spatial reuse before temporal reuse is verified.
- Do not remove the existing reservoir debug outputs.
- Do not merge `wSum`, `W`, and `M`.
- Keep canonical/current, temporal, spatial, and history reservoirs conceptually separate.
- Do not use RTXDI as a replacement for the custom learning implementation.
- Do not modify UE5 migration notes unless the current milestone explicitly requires it.
