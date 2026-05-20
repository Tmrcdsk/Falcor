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
std::string resolveShaderPath(const std::filesystem::path& relativePath)
{
    const auto sourcePath = getProjectDirectory() / "Source" / relativePath;
    return std::filesystem::exists(sourcePath) ? sourcePath.string() : relativePath.generic_string();
}

const std::string kTemporalResamplingFile = resolveShaderPath("RenderPasses/ReSTIR/TemporalResamplingPass.cs.slang");

const char kInput[] = "input";
const char kOutput[] = "output";
const char kMotionVec[] = "motionVec";
const char kReprojectionSuccess[] = "reprojectionSuccess";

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

const ResourceBindFlags kHistoryBindFlags = ResourceBindFlags::ShaderResource | ResourceBindFlags::UnorderedAccess;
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
    reflector.addInput(kMotionVec, "Motion vectors used to locate previous-frame reservoir history.")
        .format(ResourceFormat::RG32Float)
        .texture2D(compileData.defaultTexDims.x, compileData.defaultTexDims.y);

    reflector.addOutput(kOutput, "Temporal resampling output.")
        .format(ResourceFormat::RGBA32Float)
        .bindFlags(ResourceBindFlags::UnorderedAccess | ResourceBindFlags::ShaderResource)
        .texture2D(compileData.defaultTexDims.x, compileData.defaultTexDims.y);
    reflector.addOutput(kReprojectionSuccess, "First temporal debug mask: valid previous-frame reprojected reservoir exists.")
        .format(ResourceFormat::R32Float)
        .bindFlags(ResourceBindFlags::UnorderedAccess | ResourceBindFlags::ShaderResource)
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

void TemporalResamplingPass::compile(RenderContext* pRenderContext, const CompileData& compileData)
{
    if (any(mFrameDim != compileData.defaultTexDims))
    {
        mFrameDim = compileData.defaultTexDims;
        mHasHistory = false;
        mpPrevTemporalLightData = nullptr;
        mpPrevTemporalSamplePosDistance = nullptr;
        mpPrevTemporalSampleNormalPdf = nullptr;
        mpPrevTemporalSampleRadianceTarget = nullptr;
        mpPrevTemporalReservoirWeights = nullptr;
        mpPrevTemporalReservoirMetadata = nullptr;
    }
}

void TemporalResamplingPass::execute(RenderContext* pRenderContext, const RenderData& renderData)
{
    if (!mpScene)
    {
        if (auto pOutput = renderData.getTexture(kOutput)) pRenderContext->clearUAV(pOutput->getUAV().get(), float4(0.f));
        if (auto pReprojectionSuccess = renderData.getTexture(kReprojectionSuccess))
            pRenderContext->clearUAV(pReprojectionSuccess->getUAV().get(), float4(0.f));
        return;
    }

    prepareHistoryTextures(pRenderContext);

    if (!mpTemporalPass)
    {
        ProgramDesc desc;
        desc.addShaderLibrary(kTemporalResamplingFile).csEntry("main");
        mpTemporalPass = ComputePass::create(mpDevice, desc, {}, true);
    }

    const auto& pInput = renderData.getTexture(kInput);
    const auto& pOutput = renderData.getTexture(kOutput);
    const auto& pMotionVec = renderData.getTexture(kMotionVec);
    const auto& pReprojectionSuccess = renderData.getTexture(kReprojectionSuccess);
    if (!pInput || !pOutput || !pMotionVec || !pReprojectionSuccess)
    {
        logWarning("TemporalResamplingPass::execute() - missing color, motion vector, or reprojection output resource.");
        return;
    }

    auto rootVar = mpTemporalPass->getRootVar();
    auto var = rootVar["gTemporalResamplingPass"];
    var["inputColor"] = pInput;
    var["motionVec"] = pMotionVec;
    var["prevTemporalLightData"] = mpPrevTemporalLightData;
    var["frameDim"] = mFrameDim;
    var["hasHistory"] = mHasHistory ? 1u : 0u;

    rootVar["gOutput"] = pOutput;
    rootVar["gReprojectionSuccess"] = pReprojectionSuccess;

    for (const auto& channel : kReservoirChannels)
    {
        const auto& pCanonical = renderData.getTexture(channel.canonicalName);
        const auto& pTemporal = renderData.getTexture(channel.temporalName);
        if (!pCanonical || !pTemporal)
        {
            logWarning("TemporalResamplingPass::execute() - missing reservoir resource '{}' or '{}'.", channel.canonicalName, channel.temporalName);
            return;
        }

        var[channel.canonicalName] = pCanonical;
        rootVar[channel.temporalName] = pTemporal;
    }

    mpTemporalPass->execute(pRenderContext, mFrameDim.x, mFrameDim.y);
    updateHistory(pRenderContext, renderData);
}

void TemporalResamplingPass::renderUI(Gui::Widgets& widget) {}

void TemporalResamplingPass::setScene(RenderContext* pRenderContext, const ref<Scene>& pScene)
{
    mpScene = pScene;
    mHasHistory = false;
    recreatePrograms();
}

void TemporalResamplingPass::recreatePrograms()
{
    mpTemporalPass = nullptr;
}

void TemporalResamplingPass::prepareHistoryTextures(RenderContext* pRenderContext)
{
    auto createHistoryTexture = [&](ref<Texture>& pTexture, ResourceFormat format)
    {
        if (pTexture && pTexture->getWidth() == mFrameDim.x && pTexture->getHeight() == mFrameDim.y)
            return;

        pTexture = mpDevice->createTexture2D(mFrameDim.x, mFrameDim.y, format, 1, 1, nullptr, kHistoryBindFlags);
        if (isIntegerFormat(format))
            pRenderContext->clearUAV(pTexture->getUAV().get(), uint4(0));
        else
            pRenderContext->clearUAV(pTexture->getUAV().get(), float4(0.f));
        mHasHistory = false;
    };

    createHistoryTexture(mpPrevTemporalLightData, ResourceFormat::RGBA32Uint);
    createHistoryTexture(mpPrevTemporalSamplePosDistance, ResourceFormat::RGBA32Float);
    createHistoryTexture(mpPrevTemporalSampleNormalPdf, ResourceFormat::RGBA32Float);
    createHistoryTexture(mpPrevTemporalSampleRadianceTarget, ResourceFormat::RGBA32Float);
    createHistoryTexture(mpPrevTemporalReservoirWeights, ResourceFormat::RGBA32Float);
    createHistoryTexture(mpPrevTemporalReservoirMetadata, ResourceFormat::RGBA32Uint);
}

void TemporalResamplingPass::updateHistory(RenderContext* pRenderContext, const RenderData& renderData)
{
    pRenderContext->copyResource(mpPrevTemporalLightData.get(), renderData.getTexture(kTemporalLightData).get());
    pRenderContext->copyResource(mpPrevTemporalSamplePosDistance.get(), renderData.getTexture(kTemporalSamplePosDistance).get());
    pRenderContext->copyResource(mpPrevTemporalSampleNormalPdf.get(), renderData.getTexture(kTemporalSampleNormalPdf).get());
    pRenderContext->copyResource(mpPrevTemporalSampleRadianceTarget.get(), renderData.getTexture(kTemporalSampleRadianceTarget).get());
    pRenderContext->copyResource(mpPrevTemporalReservoirWeights.get(), renderData.getTexture(kTemporalReservoirWeights).get());
    pRenderContext->copyResource(mpPrevTemporalReservoirMetadata.get(), renderData.getTexture(kTemporalReservoirMetadata).get());
    mHasHistory = true;
}
