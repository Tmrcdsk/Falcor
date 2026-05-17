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
#include "TemporalResamplingPass.h"

namespace
{
const char kInput[] = "input";
const char kOutput[] = "output";
const char kCanonicalLightData[] = "canonicalLightData";
const char kCanonicalSamplePosDistance[] = "canonicalSamplePosDistance";
const char kCanonicalSampleNormalPdf[] = "canonicalSampleNormalPdf";
const char kCanonicalSampleRadianceTarget[] = "canonicalSampleRadianceTarget";
const char kCanonicalReservoirWeights[] = "canonicalReservoirWeights";
const char kCanonicalReservoirMetadata[] = "canonicalReservoirMetadata";
const char kTemporalLightData[] = "temporalLightData";
const char kTemporalSamplePosDistance[] = "temporalSamplePosDistance";
const char kTemporalSampleNormalPdf[] = "temporalSampleNormalPdf";
const char kTemporalSampleRadianceTarget[] = "temporalSampleRadianceTarget";
const char kTemporalReservoirWeights[] = "temporalReservoirWeights";
const char kTemporalReservoirMetadata[] = "temporalReservoirMetadata";

struct ReservoirChannel
{
    const char* canonicalName;
    const char* temporalName;
    const char* desc;
    ResourceFormat format;
};

const ReservoirChannel kReservoirChannels[] = {
    {kCanonicalLightData, kTemporalLightData, "Reservoir selected sample identifiers", ResourceFormat::RGBA32Uint},
    {kCanonicalSamplePosDistance, kTemporalSamplePosDistance, "Reservoir selected sample position and distance", ResourceFormat::RGBA32Float},
    {kCanonicalSampleNormalPdf, kTemporalSampleNormalPdf, "Reservoir selected sample normal and proposal PDF", ResourceFormat::RGBA32Float},
    {kCanonicalSampleRadianceTarget, kTemporalSampleRadianceTarget, "Reservoir selected sample radiance and target PDF", ResourceFormat::RGBA32Float},
    {kCanonicalReservoirWeights, kTemporalReservoirWeights, "Reservoir wSum/W/M/cachedTargetPdf", ResourceFormat::RGBA32Float},
    {kCanonicalReservoirMetadata, kTemporalReservoirMetadata, "Reservoir age/source frame/source pixel", ResourceFormat::RGBA32Uint},
};
} // namespace

TemporalResamplingPass::TemporalResamplingPass(ref<Device> pDevice, const Properties& props) : RenderPass(pDevice) {}

Properties TemporalResamplingPass::getProperties() const
{
    return {};
}

RenderPassReflection TemporalResamplingPass::reflect(const CompileData& compileData)
{
    RenderPassReflection reflector;
    reflector.addInput(kInput, "Input texture from the previous ReSTIR stage.");
    reflector.addOutput(kOutput, "Temporal resampling output.")
        .format(ResourceFormat::RGBA32Float)
        .texture2D(compileData.defaultTexDims.x, compileData.defaultTexDims.y);
    for (const auto& channel : kReservoirChannels)
    {
        reflector.addInput(channel.canonicalName, channel.desc)
            .format(channel.format)
            .texture2D(compileData.defaultTexDims.x, compileData.defaultTexDims.y);
        reflector.addOutput(channel.temporalName, channel.desc)
            .format(channel.format)
            .bindFlags(ResourceBindFlags::UnorderedAccess | ResourceBindFlags::ShaderResource)
            .texture2D(compileData.defaultTexDims.x, compileData.defaultTexDims.y);
    }
    return reflector;
}

void TemporalResamplingPass::execute(RenderContext* pRenderContext, const RenderData& renderData)
{
    const auto& pInput = renderData.getTexture(kInput);
    const auto& pOutput = renderData.getTexture(kOutput);
    if (!pInput || !pOutput)
    {
        logWarning("TemporalResamplingPass::execute() - missing input or output resource.");
        return;
    }

    pRenderContext->blit(pInput->getSRV(), pOutput->getRTV());

    for (const auto& channel : kReservoirChannels)
    {
        const auto& pCanonical = renderData.getTexture(channel.canonicalName);
        const auto& pTemporal = renderData.getTexture(channel.temporalName);
        if (!pCanonical || !pTemporal)
        {
            logWarning("TemporalResamplingPass::execute() - missing reservoir resource '{}' or '{}'.", channel.canonicalName, channel.temporalName);
            return;
        }

        pRenderContext->copyResource(pTemporal.get(), pCanonical.get());
    }
}

void TemporalResamplingPass::renderUI(Gui::Widgets& widget) {}
