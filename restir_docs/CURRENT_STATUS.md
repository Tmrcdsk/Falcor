# Current Status

## Current Milestone

Completed milestone: M02: Initial RIS / Reservoir, no reuse.

Active milestone: M03 temporal reuse. The current-frame canonical reservoir/state is exported from `InitialCandidatePass`; `TemporalResamplingPass` now owns previous-frame temporal reservoir and surface history textures, performs motion-vector reprojection, exposes temporal validity debug masks, and performs the first conservative temporal reservoir merge when `temporalValidity` passes.

## Last Completed Task

Added the first conservative temporal reservoir merge slice for M03.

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
- `TemporalResamplingPass` consumes those canonical reservoir textures and writes matching temporal reservoir outputs:
  - `temporalLightData`
  - `temporalSamplePosDistance`
  - `temporalSampleNormalPdf`
  - `temporalSampleRadianceTarget`
  - `temporalReservoirWeights`
  - `temporalReservoirMetadata`
- `TemporalResamplingPass` allocates previous-frame history textures for the temporal reservoir/state and updates them from the current temporal outputs after each frame.
- `TemporalResamplingPass` also allocates previous-frame surface history textures:
  - `posW`
  - `normW`
  - `depth`
  - `instanceID`
  - `primitiveID`
- `TemporalResamplingPass` reads `GBufferPass.motionVec`, reprojects each current pixel to a previous-frame pixel, and writes `reprojectionSuccess`.
- `reprojectionSuccess` validates:
  - previous temporal history exists,
  - current canonical light data is valid,
  - current surface data is valid,
  - the reprojected pixel is inside the frame,
  - previous temporal light data and previous surface data at that pixel are valid.
- Additional debug masks are now exposed:
  - `depthValidity`: current and reprojected previous linear depths pass the current threshold.
  - `normalValidity`: current and reprojected previous normals pass the current dot-product threshold.
  - `objectValidity`: current and reprojected previous instance/primitive IDs match.
  - `disocclusionRejected`: reprojection succeeded but depth compatibility rejected history.
  - `temporalValidity`: all current temporal validity checks pass.
- When `temporalValidity == 0`, temporal reservoir outputs remain pass-through copies of the canonical reservoir/state.
- When `temporalValidity == 1`, `TemporalResamplingPass` combines the current canonical reservoir and the reprojected previous temporal reservoir:
  - candidate reservoir selection uses each reservoir's `wSum` as the selection weight,
  - merged `wSum` is `current.wSum + history.wSum`,
  - merged `M` is `current.M + history.M`,
  - merged `W` is recomputed as `mergedWSum / (selectedCachedTarget * mergedM)`,
  - selected history samples increment metadata `age`.
- This first merge slice uses the selected sample's cached target estimate rather than re-evaluating the target function at the current surface. It is a documented approximation and requires human review before claiming algorithmic correctness.
- `scripts/ReSTIRDI.py` connects G-buffer motion/surface outputs to `TemporalResamplingPass` and marks the temporal validity debug outputs.

## Verified

- `GBufferPass` produces the surface data needed by the initial reservoir path, including world position, world normal, linear depth, material parameters, view direction, motion vector, instance ID, and primitive ID.
- `ReSTIRData.slangh` defines the shared `ReSTIRLightSample`, `ReSTIRSurfaceData`, `ReSTIRReservoir`, and `ReSTIRHistoryData` contracts.
- `InitialCandidatePass` consumes the G-buffer outputs directly and writes the four reservoir debug textures plus the six canonical reservoir textures.
- `TemporalResamplingPass` reads the canonical reservoir textures, keeps previous-frame temporal reservoir and surface history textures alive across frames, computes reprojection/depth/normal/object/disocclusion validity masks, and conservatively merges valid current/history reservoirs.
- `ReSTIRInitialCandidatePassIntegration` now also checks that canonical reservoir light type and `wSum/W/M` match the existing debug outputs.
- `ReSTIRTemporalReservoirPassthrough` checks that invalid temporal pixels still pass through canonical reservoir data, that first-frame temporal masks are all zero, that the second frame contains at least one valid static temporal reprojection, and that valid second-frame pixels merge current/history reservoir confidence.
- `restir_docs/ReSTIR_Stage3_Implementation.md` documents the current initial RIS / reservoir stage and the cross-pass canonical reservoir layout.
- Manual validity inspection reported:
  - static `temporalValidity` is mostly valid with a small changing set of Monte Carlo black points near edges,
  - slight camera motion lights `disocclusionRejected` at edges as expected,
  - `objectValidity` is black at object edges and smooth inside objects,
  - `depthValidity` turns largely black when rapidly approaching geometry, which is expected.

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
- `TemporalResamplingPass` still passes color through unchanged.
- Previous-frame history is held internally by `TemporalResamplingPass`; there is no external graph resource or explicit ping-pong contract yet.
- Temporal validity now controls the first temporal reservoir merge, but `FinalShadingPass` still does not consume temporal reservoirs.
- Depth compatibility currently uses an initial absolute/relative linear-depth threshold and needs human review before controlling reuse.
- Normal compatibility currently uses an initial world-normal dot threshold and needs human review before controlling reuse.
- Object compatibility currently requires exact instance and primitive ID match.
- No material-consistency rejection yet.
- Temporal reservoir merge currently uses cached target estimates instead of re-evaluating history samples under the current surface.
- No confidence cap, history length cap, or weighted MIS history strategy yet.
- No spatial reuse yet.
- `SpatialResamplingPass` is still a pass-through blit.
- `FinalShadingPass` still passes through the current color output and does not consume the reservoir textures.
- No cross-light-family MIS beyond the current minimal source-family selection strategy.
- No reference comparison script yet.

## Next Task

Continue M03 temporal reuse in the next smallest slice:

1. Manually inspect the temporal reservoir merge result in a static scene and during camera motion.
2. Decide whether the cached-target approximation is acceptable only as a scaffold or should immediately be replaced by target re-evaluation at the current surface.
3. Add debug visibility for selected history age / history-selected pixels if the existing metadata is not enough in Mogwai.
4. After human review, move toward current-surface target re-evaluation and confidence/history caps before allowing final shading to consume temporal reservoirs.

## Important Constraints

- Do not implement spatial reuse before temporal reuse is verified.
- Do not remove the existing reservoir debug outputs.
- Do not merge `wSum`, `W`, and `M`.
- Keep canonical/current, temporal, spatial, and history reservoirs conceptually separate.
- Do not use RTXDI as a replacement for the custom learning implementation.
- Do not modify UE5 migration notes unless the current milestone explicitly requires it.
