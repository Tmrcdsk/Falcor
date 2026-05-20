# Current Status

## Current Milestone

Completed milestone: M02: Initial RIS / Reservoir, no reuse.

Active transition: M03 temporal reuse. The current-frame canonical reservoir/state is exported from `InitialCandidatePass`; `TemporalResamplingPass` now owns previous-frame temporal history textures, performs a first motion-vector reprojection lookup, and exposes a reprojection-success debug mask while keeping reservoir merge disabled.

## Last Completed Task

Added the first temporal history/reprojection slice for M03.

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
- `TemporalResamplingPass` allocates previous-frame history textures for the temporal reservoir/state and updates them from the current temporal outputs after each frame.
- `TemporalResamplingPass` reads `GBufferPass.motionVec`, reprojects each current pixel to a previous-frame pixel, and writes `reprojectionSuccess`.
- `reprojectionSuccess` currently validates only:
  - previous temporal history exists,
  - current canonical light data is valid,
  - the reprojected pixel is inside the frame,
  - previous temporal light data at that pixel is valid.
- Reservoir merge remains disabled. Temporal reservoir outputs are still pass-through copies of the canonical reservoir/state.
- `scripts/ReSTIRDI.py` connects `GBufferPass.motionVec` to `TemporalResamplingPass.motionVec` and marks `TemporalResamplingPass.reprojectionSuccess`.

## Verified

- `GBufferPass` produces the surface data needed by the initial reservoir path, including world position, world normal, linear depth, material parameters, view direction, motion vector, instance ID, and primitive ID.
- `ReSTIRData.slangh` defines the shared `ReSTIRLightSample`, `ReSTIRSurfaceData`, `ReSTIRReservoir`, and `ReSTIRHistoryData` contracts.
- `InitialCandidatePass` consumes the G-buffer outputs directly and writes the four reservoir debug textures plus the six canonical reservoir textures.
- `TemporalResamplingPass` reads the canonical reservoir textures, keeps previous-frame temporal history textures alive across frames, computes a first reprojection-success mask, and copies canonical reservoir/state to temporal outputs without merge.
- `ReSTIRInitialCandidatePassIntegration` now also checks that canonical reservoir light type and `wSum/W/M` match the existing debug outputs.
- `ReSTIRTemporalReservoirPassthrough` checks that temporal reservoir outputs match canonical reservoir inputs on D3D12 and Vulkan, that first-frame reprojection success is all zero, and that the second frame contains at least one successful reprojection.
- `restir_docs/ReSTIR_Stage3_Implementation.md` documents the current initial RIS / reservoir stage and the cross-pass canonical reservoir layout.

## Last Validation

- `& 'D:\vs\MSBuild\Current\Bin\amd64\MSBuild.exe' 'E:\GithubProject\Falcor\build\windows-vs2022\Source\RenderPasses\ReSTIR\ReSTIR.vcxproj' /t:Build '/p:Configuration=Release;Platform=x64' /m`
  - Result: passed with 0 warnings and 0 errors.
- `& 'D:\vs\MSBuild\Current\Bin\amd64\MSBuild.exe' 'E:\GithubProject\Falcor\build\windows-vs2022\Source\Tools\FalcorTest\FalcorTest.vcxproj' /t:Build '/p:Configuration=Release;Platform=x64' /m`
  - Result: initial sandbox run failed because MSBuild needed access to `C:\Users\Lin\AppData\Local\Microsoft SDKs`; the same command passed with elevated permissions, 0 warnings and 0 errors.
- `build\windows-vs2022\bin\Release\FalcorTest.exe --test-case ReSTIRReservoirDebugOutputs`
  - Result: passed on D3D12 and Vulkan.
- `build\windows-vs2022\bin\Release\FalcorTest.exe --test-case ReSTIRInitialCandidatePassIntegration`
  - Result: passed on D3D12 and Vulkan.
- `build\windows-vs2022\bin\Release\FalcorTest.exe --test-case ReSTIRTemporalReservoirPassthrough`
  - Result: passed on D3D12 and Vulkan.

## Known Issues / Not Started

- Full temporal reuse is not implemented yet.
- `TemporalResamplingPass` is still a pass-through stage for color and reservoir/state; it does not combine current and history reservoirs.
- Previous-frame history is held internally by `TemporalResamplingPass`; there is no external graph resource or explicit ping-pong contract yet.
- Reprojection validity is currently limited to history existence, frame bounds, and valid light-data sentinels.
- No depth, normal, object/instance, primitive, material, or disocclusion rejection yet.
- No reservoir merge between current and history samples yet.
- No spatial reuse yet.
- `SpatialResamplingPass` is still a pass-through blit.
- `FinalShadingPass` still passes through the current color output and does not consume the reservoir textures.
- No cross-light-family MIS beyond the current minimal source-family selection strategy.
- No reference comparison script yet.

## Next Task

Continue M03 temporal reuse in the next smallest slice:

1. Add current/previous surface history needed for temporal validity checks, or expose enough G-buffer history for validation.
2. Expand `reprojectionSuccess` into explicit temporal validity debug outputs for depth, normal, object/instance, and disocclusion rejection.
3. Keep reservoir merge disabled until those validity masks are validated on camera motion and disocclusion cases.
4. After validity is reviewed, implement the first human-reviewed temporal reservoir merge path.

## Important Constraints

- Do not implement spatial reuse before temporal reuse is verified.
- Do not remove the existing reservoir debug outputs.
- Do not merge `wSum`, `W`, and `M`.
- Keep canonical/current, temporal, spatial, and history reservoirs conceptually separate.
- Do not use RTXDI as a replacement for the custom learning implementation.
- Do not modify UE5 migration notes unless the current milestone explicitly requires it.
