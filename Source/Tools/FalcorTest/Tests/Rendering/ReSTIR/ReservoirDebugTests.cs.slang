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
#include "../../../../../RenderPasses/ReSTIR/ReSTIRData.slangh"

struct ReservoirDebugResult
{
    uint selectedLightID;
    float wSum;
    float M;
    float W;
};

RWStructuredBuffer<ReservoirDebugResult> result;

static const uint kTestCount = 4;
static const uint kCandidateCount = 16;
static const uint kPrefixLength[kTestCount] = {1u, 4u, 8u, 16u};
static const float kRandom[kCandidateCount] = {
    0.5f, 0.7f, 0.4f, 0.5f,
    0.4f, 0.2f, 0.3f, 0.1f,
    0.3f, 0.1f, 0.2f, 0.1f,
    0.2f, 0.1f, 0.2f, 0.1f,
};

uint encodeSelectedLightID(const ReSTIRLightSample sample)
{
    return sample.lightType == uint(ReSTIRLightType::Analytic) ? sample.lightID + 1u : 0u;
}

[numthreads(1, 1, 1)]
void testReservoirDebugOutputs(uint3 dispatchThreadId: SV_DispatchThreadID)
{
    const uint testIndex = dispatchThreadId.x;
    if (testIndex >= kTestCount)
        return;

    ReSTIRReservoir reservoir = createEmptyReSTIRReservoir();

    [loop]
    for (uint i = 0u; i < kPrefixLength[testIndex]; ++i)
    {
        ReSTIRLightSample sample = createInvalidReSTIRLightSample();
        sample.lightType = uint(ReSTIRLightType::Analytic);
        sample.lightID = i;
        sample.targetPdf = float(i + 1u);
        sample.pdf = 1.f;

        const float weight = sample.targetPdf / sample.pdf;
        updateReSTIRReservoir(reservoir, sample, weight, kRandom[i]);
    }

    if (reservoir.y.lightType != uint(ReSTIRLightType::Invalid))
        finalizeReSTIRReservoir(reservoir, reservoir.y.targetPdf);

    ReservoirDebugResult debug = {};
    debug.selectedLightID = encodeSelectedLightID(reservoir.y);
    debug.wSum = reservoir.wSum;
    debug.M = reservoir.M;
    debug.W = reservoir.W;
    result[testIndex] = debug;
}
