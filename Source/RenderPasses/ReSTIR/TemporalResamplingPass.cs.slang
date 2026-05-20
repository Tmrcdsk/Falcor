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

struct TemporalResamplingPass
{
    Texture2D<float4> inputColor;
    Texture2D<float2> motionVec;

    Texture2D<uint4> canonicalLightData;
    Texture2D<float4> canonicalSamplePosDistance;
    Texture2D<float4> canonicalSampleNormalPdf;
    Texture2D<float4> canonicalSampleRadianceTarget;
    Texture2D<float4> canonicalReservoirWeights;
    Texture2D<uint4> canonicalReservoirMetadata;

    Texture2D<uint4> prevTemporalLightData;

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

    bool hasValidReprojection(const uint2 pixel)
    {
        if (hasHistory == 0u)
            return false;

        if (canonicalLightData[pixel].x == uint(ReSTIRLightType::Invalid))
            return false;

        const int2 previousPixel = computePreviousPixel(pixel);
        if (!isInsideFrame(previousPixel))
            return false;

        return prevTemporalLightData[previousPixel].x != uint(ReSTIRLightType::Invalid);
    }

    void execute(const uint2 pixel)
    {
        if (any(pixel >= frameDim))
            return;

        gOutput[pixel] = inputColor[pixel];
        temporalLightData[pixel] = canonicalLightData[pixel];
        temporalSamplePosDistance[pixel] = canonicalSamplePosDistance[pixel];
        temporalSampleNormalPdf[pixel] = canonicalSampleNormalPdf[pixel];
        temporalSampleRadianceTarget[pixel] = canonicalSampleRadianceTarget[pixel];
        temporalReservoirWeights[pixel] = canonicalReservoirWeights[pixel];
        temporalReservoirMetadata[pixel] = canonicalReservoirMetadata[pixel];
        gReprojectionSuccess[pixel] = hasValidReprojection(pixel) ? 1.f : 0.f;
    }
};

ParameterBlock<TemporalResamplingPass> gTemporalResamplingPass;

[numthreads(16, 16, 1)]
void main(uint3 dispatchThreadId: SV_DispatchThreadID)
{
    gTemporalResamplingPass.execute(dispatchThreadId.xy);
}
