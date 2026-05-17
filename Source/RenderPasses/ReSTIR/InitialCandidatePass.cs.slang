/***************************************************************************
 # Copyright (c) 2015-23, NVIDIA CORPORATION. All rights reserved.
 #
 # Redistribution and use in source and binary forms, with or without
 # modification, are permitted provided that the following conditions
 # are met:
 #  * Redistributions of source code must retain the above copyright
 #    notice, this list of conditions and the following disclaimer.
 #  * Redistributions in binary form must reproduce the above copyright
 #    notice, this list of conditions and the following disclaimer in the
 #    documentation and/or other materials provided with the distribution.
 #  * Neither the name of NVIDIA CORPORATION nor the names of its
 #    contributors may be used to endorse or promote products derived
 #    from this software without specific prior written permission.
 #
 # THIS SOFTWARE IS PROVIDED BY THE COPYRIGHT HOLDERS "AS IS" AND ANY
 # EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT LIMITED TO, THE
 # IMPLIED WARRANTIES OF MERCHANTABILITY AND FITNESS FOR A PARTICULAR
 # PURPOSE ARE DISCLAIMED.  IN NO EVENT SHALL THE COPYRIGHT OWNER OR
 # CONTRIBUTORS BE LIABLE FOR ANY DIRECT, INDIRECT, INCIDENTAL, SPECIAL,
 # EXEMPLARY, OR CONSEQUENTIAL DAMAGES (INCLUDING, BUT NOT LIMITED TO,
 # PROCUREMENT OF SUBSTITUTE GOODS OR SERVICES; LOSS OF USE, DATA, OR
 # PROFITS; OR BUSINESS INTERRUPTION) HOWEVER CAUSED AND ON ANY THEORY
 # OF LIABILITY, WHETHER IN CONTRACT, STRICT LIABILITY, OR TORT
 # (INCLUDING NEGLIGENCE OR OTHERWISE) ARISING IN ANY WAY OUT OF THE USE
 # OF THIS SOFTWARE, EVEN IF ADVISED OF THE POSSIBILITY OF SUCH DAMAGE.
 **************************************************************************/
import RenderPasses.RTXDIPass.LoadShadingData;
import Rendering.Lights.EmissiveLightSampler;
import Rendering.Lights.EnvMapSampler;
import Rendering.Lights.LightHelpers;
import Scene.RaytracingInline;
import Utils.Color.ColorHelpers;
import Utils.Geometry.GeometryHelpers;
import Utils.Sampling.TinyUniformSampleGenerator;
#include "ReSTIRData.slangh"

RWTexture2D<float4> gOutput;
RWTexture2D<uint> gSelectedLightID;
RWTexture2D<float> gReservoirWSum;
RWTexture2D<float> gReservoirM;
RWTexture2D<float> gReservoirW;
RWTexture2D<uint4> gCanonicalLightData;
RWTexture2D<float4> gCanonicalSamplePosDistance;
RWTexture2D<float4> gCanonicalSampleNormalPdf;
RWTexture2D<float4> gCanonicalSampleRadianceTarget;
RWTexture2D<float4> gCanonicalReservoirWeights;
RWTexture2D<uint4> gCanonicalReservoirMetadata;

static const bool kUseEmissiveLights = USE_EMISSIVE_LIGHTS;
static const bool kUseEnvLight = USE_ENV_LIGHT;
static const float kRayTMax = 1e30f;
static const uint kEncodedInvalidLightID = 0u;
static const uint kEncodedEnvironmentLightID = 0x80000000u;

struct InitialCandidatePass
{
    Texture2D<PackedHitInfo> vbuffer;
    Texture2D<float4> posW;
    Texture2D<float4> normW;
    Texture2D<float> depth;
    Texture2D<float4> diffuseOpacity;
    Texture2D<float4> specRough;
    Texture2D<float4> viewW;
    EmissiveLightSampler emissiveSampler;
    EnvMapSampler envMapSampler;

    uint2 frameDim;
    uint frameIndex;
    uint candidateCount;

    uint getCandidateSourceCount()
    {
        uint sourceCount = 0u;
        if (gScene.getLightCount() > 0u)
            ++sourceCount;
        if (kUseEmissiveLights)
            ++sourceCount;
        if (kUseEnvLight)
            ++sourceCount;
        return sourceCount;
    }

    uint encodeSelectedLightID(const ReSTIRLightSample sample)
    {
        if (sample.lightType == uint(ReSTIRLightType::Analytic))
            return sample.lightID + 1u;

        if (sample.lightType == uint(ReSTIRLightType::Emissive))
            return 0x40000000u | (sample.primitiveID & 0x3fffffffu);

        if (sample.lightType == uint(ReSTIRLightType::Environment))
            return kEncodedEnvironmentLightID;

        return kEncodedInvalidLightID;
    }

    bool evaluateCandidate(
        const ShadingData sd,
        const IMaterialInstance mi,
        inout TinyUniformSampleGenerator sg,
        const float3 dir,
        const float3 radiance,
        out float3 contribution,
        out float targetPdf
    )
    {
        contribution = float3(0.f);
        targetPdf = 0.f;

        if (!all(isfinite(radiance)) || !any(radiance > 0.f))
            return false;

        contribution = mi.eval(sd, dir, sg) * radiance;
        if (!all(isfinite(contribution)) || !any(contribution > 0.f))
            return false;

        targetPdf = max(luminance(contribution), 0.f);
        return targetPdf > 0.f;
    }

    bool sampleAnalyticCandidate(
        const float3 shadingPos,
        const float3 shadingNormal,
        const ShadingData sd,
        const IMaterialInstance mi,
        const uint sourceCount,
        inout TinyUniformSampleGenerator sg,
        out ReSTIRLightSample sample,
        out float3 contribution
    )
    {
        sample = createInvalidReSTIRLightSample();
        contribution = float3(0.f);

        const uint lightCount = gScene.getLightCount();
        if (lightCount == 0)
            return false;

        const uint lightIndex = min(uint(sampleNext1D(sg) * lightCount), lightCount - 1);
        const float typeSelectionPdf = 1.f / sourceCount;
        const float lightSelectionPdf = 1.f / lightCount;
        const LightData light = gScene.getLight(lightIndex);

        AnalyticLightSample lightSample;
        if (!sampleLight(shadingPos, light, sg, lightSample))
            return false;

        float proposalPdf = typeSelectionPdf * lightSelectionPdf;
        const bool analyticSampleCarriesInvPdf =
            light.type == LightType::Rect ||
            light.type == LightType::Sphere ||
            light.type == LightType::Disc;
        float3 incidentRadiance = analyticSampleCarriesInvPdf ? lightSample.Li * lightSample.pdf : lightSample.Li;

        if (lightSample.pdf > 0.f)
            proposalPdf *= lightSample.pdf;

        if (!isfinite(proposalPdf) || proposalPdf <= 0.f)
            return false;

        SceneRayQuery<1> rayQuery;
        const Ray ray = Ray(computeRayOrigin(shadingPos, shadingNormal), lightSample.dir, 0.f, lightSample.distance);
        if (!rayQuery.traceVisibilityRay(ray))
            return false;

        float targetPdf = 0.f;
        if (!evaluateCandidate(sd, mi, sg, lightSample.dir, incidentRadiance, contribution, targetPdf))
            return false;

        sample.lightType = uint(ReSTIRLightType::Analytic);
        sample.lightID = lightIndex;
        sample.instanceID = kInvalidReSTIRID;
        sample.primitiveID = kInvalidReSTIRID;
        sample.posW = lightSample.posW;
        sample.distance = lightSample.distance;
        sample.normalW = lightSample.normalW;
        sample.pdf = proposalPdf;
        sample.radiance = incidentRadiance;
        sample.targetPdf = targetPdf;
        return true;
    }

    bool sampleEnvCandidate(
        const float3 shadingPos,
        const float3 shadingNormal,
        const ShadingData sd,
        const IMaterialInstance mi,
        const uint sourceCount,
        inout TinyUniformSampleGenerator sg,
        out ReSTIRLightSample sample,
        out float3 contribution
    )
    {
        sample = createInvalidReSTIRLightSample();
        contribution = float3(0.f);

        if (!kUseEnvLight)
            return false;

        EnvMapSample lightSample;
        if (!envMapSampler.sample(sampleNext2D(sg), lightSample))
            return false;

        const float proposalPdf = (1.f / sourceCount) * lightSample.pdf;
        if (!isfinite(proposalPdf) || proposalPdf <= 0.f)
            return false;

        SceneRayQuery<1> rayQuery;
        const Ray ray = Ray(computeRayOrigin(shadingPos, shadingNormal), lightSample.dir, 0.f, kRayTMax);
        if (!rayQuery.traceVisibilityRay(ray))
            return false;

        float targetPdf = 0.f;
        if (!evaluateCandidate(sd, mi, sg, lightSample.dir, lightSample.Le, contribution, targetPdf))
            return false;

        sample.lightType = uint(ReSTIRLightType::Environment);
        sample.lightID = kInvalidReSTIRID;
        sample.instanceID = kInvalidReSTIRID;
        sample.primitiveID = kInvalidReSTIRID;
        sample.posW = float3(0.f);
        sample.distance = kRayTMax;
        sample.normalW = -lightSample.dir;
        sample.pdf = proposalPdf;
        sample.radiance = lightSample.Le;
        sample.targetPdf = targetPdf;
        return true;
    }

    bool sampleEmissiveCandidate(
        const float3 shadingPos,
        const float3 shadingNormal,
        const ShadingData sd,
        const IMaterialInstance mi,
        const uint sourceCount,
        inout TinyUniformSampleGenerator sg,
        out ReSTIRLightSample sample,
        out float3 contribution
    )
    {
        sample = createInvalidReSTIRLightSample();
        contribution = float3(0.f);

        if (!kUseEmissiveLights)
            return false;

        TriangleLightSample lightSample;
        if (!emissiveSampler.sampleLight(shadingPos, shadingNormal, true, sg, lightSample))
            return false;

        const float proposalPdf = (1.f / sourceCount) * lightSample.pdf;
        if (!isfinite(proposalPdf) || proposalPdf <= 0.f)
            return false;

        const float3 rayOrigin = computeRayOrigin(shadingPos, shadingNormal);
        const float3 lightPos = computeRayOrigin(lightSample.posW, lightSample.normalW);
        const float3 toLight = lightPos - rayOrigin;
        const float distance = length(toLight);
        if (distance <= 0.f)
            return false;

        const float3 dir = toLight / distance;

        SceneRayQuery<1> rayQuery;
        const Ray ray = Ray(rayOrigin, dir, 0.f, distance);
        if (!rayQuery.traceVisibilityRay(ray))
            return false;

        float targetPdf = 0.f;
        if (!evaluateCandidate(sd, mi, sg, dir, lightSample.Le, contribution, targetPdf))
            return false;

        sample.lightType = uint(ReSTIRLightType::Emissive);
        sample.lightID = kInvalidReSTIRID;
        sample.instanceID = kInvalidReSTIRID;
        sample.primitiveID = lightSample.triangleIndex;
        sample.posW = lightSample.posW;
        sample.distance = distance;
        sample.normalW = lightSample.normalW;
        sample.pdf = proposalPdf;
        sample.radiance = lightSample.Le;
        sample.targetPdf = targetPdf;
        return true;
    }

    bool sampleCandidate(
        const float3 shadingPos,
        const float3 shadingNormal,
        const ShadingData sd,
        const IMaterialInstance mi,
        const uint sourceCount,
        inout TinyUniformSampleGenerator sg,
        out ReSTIRLightSample sample,
        out float3 contribution
    )
    {
        sample = createInvalidReSTIRLightSample();
        contribution = float3(0.f);

        if (sourceCount == 0u)
            return false;

        uint sourceChoice = min(uint(sampleNext1D(sg) * sourceCount), sourceCount - 1u);

        if (gScene.getLightCount() > 0u)
        {
            if (sourceChoice == 0u)
                return sampleAnalyticCandidate(shadingPos, shadingNormal, sd, mi, sourceCount, sg, sample, contribution);
            --sourceChoice;
        }

        if (kUseEmissiveLights)
        {
            if (sourceChoice == 0u)
                return sampleEmissiveCandidate(shadingPos, shadingNormal, sd, mi, sourceCount, sg, sample, contribution);
            --sourceChoice;
        }

        if (kUseEnvLight && sourceChoice == 0u)
            return sampleEnvCandidate(shadingPos, shadingNormal, sd, mi, sourceCount, sg, sample, contribution);

        return false;
    }

    void execute(const uint2 pixel)
    {
        if (any(pixel >= frameDim))
            return;

        float3 color = float3(0.f);
        uint selectedLightID = kEncodedInvalidLightID;
        float reservoirWSum = 0.f;
        float reservoirM = 0.f;
        float reservoirW = 0.f;
        ReSTIRReservoir canonicalReservoir = createEmptyReSTIRReservoir();

        ShadingData sd;
        if (loadShadingData(pixel, frameDim, gScene.camera, vbuffer, sd))
        {
            const float4 pos = posW[pixel];
            const float4 normal = normW[pixel];
            const float4 view = viewW[pixel];

            if (pos.w != 0.f && any(normal.xyz != 0.f) && any(view.xyz != 0.f))
            {
                const float3 shadingPos = pos.xyz;
                const float3 shadingNormal = normalize(normal.xyz);

                let lod = ExplicitLodTextureSampler(0.f);
                let mi = gScene.materials.getMaterialInstance(sd, lod, getMaterialInstanceHints());
                let bsdfProperties = mi.getProperties(sd);

                color = bsdfProperties.emission;

                const uint sourceCount = getCandidateSourceCount();
                if (sourceCount > 0u && candidateCount > 0u)
                {
                    TinyUniformSampleGenerator sg = TinyUniformSampleGenerator(pixel, frameIndex);

                    ReSTIRReservoir reservoir = createEmptyReSTIRReservoir();
                    reservoir.sourcePixel = int2(pixel);
                    reservoir.sourceFrame = frameIndex;
                    reservoir.age = 0u;

                    float3 selectedContribution = float3(0.f);

                    [loop]
                    for (uint candidateIndex = 0u; candidateIndex < candidateCount; ++candidateIndex)
                    {
                        ReSTIRLightSample candidate = createInvalidReSTIRLightSample();
                        float3 candidateContribution = float3(0.f);
                        if (!sampleCandidate(shadingPos, shadingNormal, sd, mi, sourceCount, sg, candidate, candidateContribution))
                            continue;

                        const float candidateWeight = candidate.targetPdf / candidate.pdf;
                        if (!isfinite(candidateWeight) || candidateWeight <= 0.f)
                            continue;

                        if (updateReSTIRReservoir(reservoir, candidate, candidateWeight, sampleNext1D(sg)))
                            selectedContribution = candidateContribution;
                    }

                    if (reservoir.y.lightType != uint(ReSTIRLightType::Invalid))
                    {
                        finalizeReSTIRReservoir(reservoir, reservoir.y.targetPdf);
                        color += selectedContribution * reservoir.W;

                        selectedLightID = encodeSelectedLightID(reservoir.y);
                        reservoirWSum = reservoir.wSum;
                        reservoirM = reservoir.M;
                        reservoirW = reservoir.W;
                        canonicalReservoir = reservoir;
                    }
                }
            }
        }
        else
        {
#if USE_ENV_BACKGROUND
            color = gScene.envMap.eval(gScene.camera.computeRayPinhole(pixel, frameDim).dir);
#endif
        }

        gOutput[pixel] = float4(color, 1.f);
        gSelectedLightID[pixel] = selectedLightID;
        gReservoirWSum[pixel] = reservoirWSum;
        gReservoirM[pixel] = reservoirM;
        gReservoirW[pixel] = reservoirW;
        gCanonicalLightData[pixel] = uint4(
            canonicalReservoir.y.lightType,
            canonicalReservoir.y.lightID,
            canonicalReservoir.y.instanceID,
            canonicalReservoir.y.primitiveID
        );
        gCanonicalSamplePosDistance[pixel] = float4(canonicalReservoir.y.posW, canonicalReservoir.y.distance);
        gCanonicalSampleNormalPdf[pixel] = float4(canonicalReservoir.y.normalW, canonicalReservoir.y.pdf);
        gCanonicalSampleRadianceTarget[pixel] = float4(canonicalReservoir.y.radiance, canonicalReservoir.y.targetPdf);
        gCanonicalReservoirWeights[pixel] = float4(
            canonicalReservoir.wSum,
            canonicalReservoir.W,
            canonicalReservoir.M,
            canonicalReservoir.cachedTargetPdf
        );
        gCanonicalReservoirMetadata[pixel] = uint4(
            canonicalReservoir.age,
            canonicalReservoir.sourceFrame,
            uint(canonicalReservoir.sourcePixel.x),
            uint(canonicalReservoir.sourcePixel.y)
        );
    }
};

ParameterBlock<InitialCandidatePass> gInitialCandidatePass;

[numthreads(16, 16, 1)]
void main(uint3 dispatchThreadId: SV_DispatchThreadID)
{
    gInitialCandidatePass.execute(dispatchThreadId.xy);
}
