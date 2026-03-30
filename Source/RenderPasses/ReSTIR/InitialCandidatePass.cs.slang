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
import Utils.Geometry.GeometryHelpers;
import Utils.Sampling.TinyUniformSampleGenerator;

RWTexture2D<float4> gOutput;

static const bool kUseEmissiveLights = USE_EMISSIVE_LIGHTS;
static const bool kUseEnvLight = USE_ENV_LIGHT;
static const float kRayTMax = 1e30f;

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

    bool sampleAnalyticDirect(const float3 shadingPos, const float3 shadingNormal, const ShadingData sd, const IMaterialInstance mi, inout TinyUniformSampleGenerator sg, out float3 contribution)
    {
        contribution = float3(0.f);

        const uint lightCount = gScene.getLightCount();
        if (lightCount == 0)
            return false;

        const uint lightIndex = min(uint(sampleNext1D(sg) * lightCount), lightCount - 1);
        AnalyticLightSample lightSample;
        if (!sampleLight(shadingPos, gScene.getLight(lightIndex), sg, lightSample))
            return false;

        const float3 Li = lightSample.Li * lightCount;
        if (!any(Li > 0.f))
            return false;

        SceneRayQuery<1> rayQuery;
        const Ray ray = Ray(computeRayOrigin(shadingPos, shadingNormal), lightSample.dir, 0.f, lightSample.distance);
        if (!rayQuery.traceVisibilityRay(ray))
            return false;

        contribution = mi.eval(sd, lightSample.dir, sg) * Li;
        return any(contribution > 0.f);
    }

    bool sampleEnvDirect(const float3 shadingPos, const float3 shadingNormal, const ShadingData sd, const IMaterialInstance mi, inout TinyUniformSampleGenerator sg, out float3 contribution)
    {
        contribution = float3(0.f);

        if (!kUseEnvLight)
            return false;

        EnvMapSample lightSample;
        if (!envMapSampler.sample(sampleNext2D(sg), lightSample))
            return false;

        const float3 Li = lightSample.pdf > 0.f ? lightSample.Le / lightSample.pdf : float3(0.f);
        if (!any(Li > 0.f))
            return false;

        SceneRayQuery<1> rayQuery;
        const Ray ray = Ray(computeRayOrigin(shadingPos, shadingNormal), lightSample.dir, 0.f, kRayTMax);
        if (!rayQuery.traceVisibilityRay(ray))
            return false;

        contribution = mi.eval(sd, lightSample.dir, sg) * Li;
        return any(contribution > 0.f);
    }

    bool sampleEmissiveDirect(const float3 shadingPos, const float3 shadingNormal, const ShadingData sd, const IMaterialInstance mi, inout TinyUniformSampleGenerator sg, out float3 contribution)
    {
        contribution = float3(0.f);

        if (!kUseEmissiveLights)
            return false;

        TriangleLightSample lightSample;
        if (!emissiveSampler.sampleLight(shadingPos, shadingNormal, true, sg, lightSample))
            return false;

        const float3 Li = lightSample.pdf > 0.f ? lightSample.Le / lightSample.pdf : float3(0.f);
        if (!any(Li > 0.f))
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

        contribution = mi.eval(sd, dir, sg) * Li;
        return any(contribution > 0.f);
    }

    void execute(const uint2 pixel)
    {
        if (any(pixel >= frameDim))
            return;

        float3 color = float3(0.f);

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

                TinyUniformSampleGenerator sg = TinyUniformSampleGenerator(pixel, frameIndex);

                float3 directContribution = float3(0.f);
                if (sampleAnalyticDirect(shadingPos, shadingNormal, sd, mi, sg, directContribution))
                    color += directContribution;

                if (sampleEmissiveDirect(shadingPos, shadingNormal, sd, mi, sg, directContribution))
                    color += directContribution;

                if (sampleEnvDirect(shadingPos, shadingNormal, sd, mi, sg, directContribution))
                    color += directContribution;
            }
        }
        else
        {
#if USE_ENV_BACKGROUND
            color = gScene.envMap.eval(gScene.camera.computeRayPinhole(pixel, frameDim).dir);
#endif
        }

        gOutput[pixel] = float4(color, 1.f);
    }
};

ParameterBlock<InitialCandidatePass> gInitialCandidatePass;

[numthreads(16, 16, 1)]
void main(uint3 dispatchThreadId: SV_DispatchThreadID)
{
    gInitialCandidatePass.execute(dispatchThreadId.xy);
}
