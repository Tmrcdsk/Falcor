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
#include "ReSTIRData.slangh"

RWTexture2D<float4> gOutput;
RWTexture2D<uint4> temporalLightData;
RWTexture2D<float4> temporalSamplePosDistance;
RWTexture2D<float4> temporalSampleNormalPdf;
RWTexture2D<float4> temporalSampleRadianceTarget;
RWTexture2D<float4> temporalReservoirWeights;
RWTexture2D<uint4> temporalReservoirMetadata;
RWTexture2D<float> gReprojectionSuccess;
RWTexture2D<float> gDepthValidity;
RWTexture2D<float> gNormalValidity;
RWTexture2D<float> gObjectValidity;
RWTexture2D<float> gDisocclusionRejected;
RWTexture2D<float> gTemporalValidity;

static const float kTemporalDepthThreshold = 0.05f;
static const float kTemporalRelativeDepthThreshold = 0.05f;
static const float kTemporalNormalThreshold = 0.95f;

struct TemporalResamplingPass
{
    Texture2D<float4> inputColor;
    Texture2D<float2> motionVec;
    Texture2D<float4> posW;
    Texture2D<float4> normW;
    Texture2D<float> depth;
    Texture2D<uint> instanceID;
    Texture2D<uint> primitiveID;

    Texture2D<uint4> canonicalLightData;
    Texture2D<float4> canonicalSamplePosDistance;
    Texture2D<float4> canonicalSampleNormalPdf;
    Texture2D<float4> canonicalSampleRadianceTarget;
    Texture2D<float4> canonicalReservoirWeights;
    Texture2D<uint4> canonicalReservoirMetadata;

    Texture2D<uint4> prevTemporalLightData;
    Texture2D<float4> prevTemporalSamplePosDistance;
    Texture2D<float4> prevTemporalSampleNormalPdf;
    Texture2D<float4> prevTemporalSampleRadianceTarget;
    Texture2D<float4> prevTemporalReservoirWeights;
    Texture2D<uint4> prevTemporalReservoirMetadata;
    Texture2D<float4> prevPosW;
    Texture2D<float4> prevNormW;
    Texture2D<float> prevDepth;
    Texture2D<uint> prevInstanceID;
    Texture2D<uint> prevPrimitiveID;

    uint2 frameDim;
    uint hasHistory;

    bool isInsideFrame(const int2 pixel)
    {
        return all(pixel >= int2(0)) && all(pixel < int2(frameDim));
    }

    int2 computePreviousPixel(const uint2 pixel)
    {
        const float2 previousPixel = float2(pixel) + motionVec[pixel] * float2(frameDim);
        return int2(previousPixel + float2(0.5f));
    }

    bool hasValidCurrentReservoir(const uint2 pixel)
    {
        return canonicalLightData[pixel].x != uint(ReSTIRLightType::Invalid);
    }

    bool hasValidCurrentSurface(const uint2 pixel)
    {
        return depth[pixel] > 0.f && instanceID[pixel] != kInvalidReSTIRID && primitiveID[pixel] != kInvalidReSTIRID;
    }

    bool hasValidHistorySurface(const int2 previousPixel)
    {
        return prevDepth[previousPixel] > 0.f && prevInstanceID[previousPixel] != kInvalidReSTIRID &&
               prevPrimitiveID[previousPixel] != kInvalidReSTIRID;
    }

    bool hasValidReprojection(const uint2 pixel, out int2 previousPixel)
    {
        previousPixel = int2(-1, -1);

        if (hasHistory == 0u || !hasValidCurrentReservoir(pixel) || !hasValidCurrentSurface(pixel))
            return false;

        previousPixel = computePreviousPixel(pixel);
        if (!isInsideFrame(previousPixel))
            return false;

        return prevTemporalLightData[previousPixel].x != uint(ReSTIRLightType::Invalid) && hasValidHistorySurface(previousPixel);
    }

    bool isDepthCompatible(const uint2 pixel, const int2 previousPixel)
    {
        const float currentDepth = depth[pixel];
        const float historyDepth = prevDepth[previousPixel];
        const float threshold = max(kTemporalDepthThreshold, currentDepth * kTemporalRelativeDepthThreshold);
        return abs(currentDepth - historyDepth) <= threshold;
    }

    bool isNormalCompatible(const uint2 pixel, const int2 previousPixel)
    {
        const float3 currentNormal = normalize(normW[pixel].xyz);
        const float3 historyNormal = normalize(prevNormW[previousPixel].xyz);
        return dot(currentNormal, historyNormal) >= kTemporalNormalThreshold;
    }

    bool isObjectCompatible(const uint2 pixel, const int2 previousPixel)
    {
        return instanceID[pixel] == prevInstanceID[previousPixel] && primitiveID[pixel] == prevPrimitiveID[previousPixel];
    }

    uint hash(uint x)
    {
        x ^= x >> 16;
        x *= 0x7feb352du;
        x ^= x >> 15;
        x *= 0x846ca68bu;
        x ^= x >> 16;
        return x;
    }

    float random01(const uint2 pixel, const uint frameIndex)
    {
        const uint seed = pixel.x * 1973u + pixel.y * 9277u + frameIndex * 26699u + 0x68bc21ebu;
        return (hash(seed) & 0x00ffffffu) / 16777216.f;
    }

    bool shouldSelectHistory(const uint2 pixel, const float currentWSum, const float historyWSum)
    {
        const float totalWSum = currentWSum + historyWSum;
        if (totalWSum <= 0.f)
            return false;

        const uint frameIndex = canonicalReservoirMetadata[pixel].y;
        return random01(pixel, frameIndex) < historyWSum / totalWSum;
    }

    void writeMergedReservoir(const uint2 pixel, const int2 previousPixel)
    {
        const float4 currentWeights = canonicalReservoirWeights[pixel];
        const float4 historyWeights = prevTemporalReservoirWeights[previousPixel];
        const float currentWSum = max(currentWeights.x, 0.f);
        const float historyWSum = max(historyWeights.x, 0.f);
        const float currentM = max(currentWeights.z, 0.f);
        const float historyM = max(historyWeights.z, 0.f);

        const bool selectHistory = shouldSelectHistory(pixel, currentWSum, historyWSum);

        float4 selectedReservoirWeights = selectHistory ? historyWeights : currentWeights;
        uint4 selectedMetadata = selectHistory ? prevTemporalReservoirMetadata[previousPixel] : canonicalReservoirMetadata[pixel];

        selectedReservoirWeights.x = currentWSum + historyWSum;
        selectedReservoirWeights.z = currentM + historyM;

        // First M03 merge slice: use the selected sample's cached target estimate.
        // This is intentionally documented as an approximation until target re-evaluation is implemented.
        const float selectedTarget = selectedReservoirWeights.w;
        if (selectedTarget > 0.f && selectedReservoirWeights.z > 0.f)
            selectedReservoirWeights.y = selectedReservoirWeights.x / (selectedTarget * selectedReservoirWeights.z);
        else
            selectedReservoirWeights.y = 0.f;

        if (selectHistory)
        {
            temporalLightData[pixel] = prevTemporalLightData[previousPixel];
            temporalSamplePosDistance[pixel] = prevTemporalSamplePosDistance[previousPixel];
            temporalSampleNormalPdf[pixel] = prevTemporalSampleNormalPdf[previousPixel];
            temporalSampleRadianceTarget[pixel] = prevTemporalSampleRadianceTarget[previousPixel];
            selectedMetadata.x += 1u;
        }
        else
        {
            temporalLightData[pixel] = canonicalLightData[pixel];
            temporalSamplePosDistance[pixel] = canonicalSamplePosDistance[pixel];
            temporalSampleNormalPdf[pixel] = canonicalSampleNormalPdf[pixel];
            temporalSampleRadianceTarget[pixel] = canonicalSampleRadianceTarget[pixel];
        }

        temporalReservoirWeights[pixel] = selectedReservoirWeights;
        temporalReservoirMetadata[pixel] = selectedMetadata;
    }

    void execute(const uint2 pixel)
    {
        if (any(pixel >= frameDim))
            return;

        gOutput[pixel] = inputColor[pixel];

        int2 previousPixel;
        const bool reprojectionSuccess = hasValidReprojection(pixel, previousPixel);
        const bool depthValid = reprojectionSuccess && isDepthCompatible(pixel, previousPixel);
        const bool normalValid = reprojectionSuccess && isNormalCompatible(pixel, previousPixel);
        const bool objectValid = reprojectionSuccess && isObjectCompatible(pixel, previousPixel);
        const bool temporalValid = reprojectionSuccess && depthValid && normalValid && objectValid;

        gReprojectionSuccess[pixel] = reprojectionSuccess ? 1.f : 0.f;
        gDepthValidity[pixel] = depthValid ? 1.f : 0.f;
        gNormalValidity[pixel] = normalValid ? 1.f : 0.f;
        gObjectValidity[pixel] = objectValid ? 1.f : 0.f;
        gDisocclusionRejected[pixel] = reprojectionSuccess && !depthValid ? 1.f : 0.f;
        gTemporalValidity[pixel] = temporalValid ? 1.f : 0.f;

        if (temporalValid)
        {
            writeMergedReservoir(pixel, previousPixel);
        }
        else
        {
            temporalLightData[pixel] = canonicalLightData[pixel];
            temporalSamplePosDistance[pixel] = canonicalSamplePosDistance[pixel];
            temporalSampleNormalPdf[pixel] = canonicalSampleNormalPdf[pixel];
            temporalSampleRadianceTarget[pixel] = canonicalSampleRadianceTarget[pixel];
            temporalReservoirWeights[pixel] = canonicalReservoirWeights[pixel];
            temporalReservoirMetadata[pixel] = canonicalReservoirMetadata[pixel];
        }
    }
};

ParameterBlock<TemporalResamplingPass> gTemporalResamplingPass;

[numthreads(16, 16, 1)]
void main(uint3 dispatchThreadId: SV_DispatchThreadID)
{
    gTemporalResamplingPass.execute(dispatchThreadId.xy);
}
