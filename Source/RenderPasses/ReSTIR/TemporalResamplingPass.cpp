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
const char kPosW[] = "posW";
const char kNormW[] = "normW";
const char kDepth[] = "depth";
const char kInstanceID[] = "instanceID";
const char kPrimitiveID[] = "primitiveID";
const char kReprojectionSuccess[] = "reprojectionSuccess";
const char kDepthValidity[] = "depthValidity";
const char kNormalValidity[] = "normalValidity";
const char kObjectValidity[] = "objectValidity";
const char kDisocclusionRejected[] = "disocclusionRejected";
const char kTemporalValidity[] = "temporalValidity";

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
const ResourceBindFlags kDebugBindFlags = ResourceBindFlags::UnorderedAccess | ResourceBindFlags::ShaderResource;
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
    reflector.addInput(kPosW, "Current world-space position for temporal history validation.")
        .format(ResourceFormat::RGBA32Float)
        .texture2D(compileData.defaultTexDims.x, compileData.defaultTexDims.y);
    reflector.addInput(kNormW, "Current world-space normal for temporal history validation.")
        .format(ResourceFormat::RGBA32Float)
        .texture2D(compileData.defaultTexDims.x, compileData.defaultTexDims.y);
    reflector.addInput(kDepth, "Current linear camera depth for temporal history validation.")
        .format(ResourceFormat::R32Float)
        .texture2D(compileData.defaultTexDims.x, compileData.defaultTexDims.y);
    reflector.addInput(kInstanceID, "Current instance ID for temporal history validation.")
        .format(ResourceFormat::R32Uint)
        .texture2D(compileData.defaultTexDims.x, compileData.defaultTexDims.y);
    reflector.addInput(kPrimitiveID, "Current primitive ID for temporal history validation.")
        .format(ResourceFormat::R32Uint)
        .texture2D(compileData.defaultTexDims.x, compileData.defaultTexDims.y);

    reflector.addOutput(kOutput, "Temporal resampling output.")
        .format(ResourceFormat::RGBA32Float)
        .bindFlags(kDebugBindFlags)
        .texture2D(compileData.defaultTexDims.x, compileData.defaultTexDims.y);
    reflector.addOutput(kReprojectionSuccess, "First temporal debug mask: valid previous-frame reprojected reservoir exists.")
        .format(ResourceFormat::R32Float)
        .bindFlags(kDebugBindFlags)
        .texture2D(compileData.defaultTexDims.x, compileData.defaultTexDims.y);
    reflector.addOutput(kDepthValidity, "Temporal debug mask: reprojected history depth is compatible with current depth.")
        .format(ResourceFormat::R32Float)
        .bindFlags(kDebugBindFlags)
        .texture2D(compileData.defaultTexDims.x, compileData.defaultTexDims.y);
    reflector.addOutput(kNormalValidity, "Temporal debug mask: reprojected history normal is compatible with current normal.")
        .format(ResourceFormat::R32Float)
        .bindFlags(kDebugBindFlags)
        .texture2D(compileData.defaultTexDims.x, compileData.defaultTexDims.y);
    reflector.addOutput(kObjectValidity, "Temporal debug mask: reprojected history instance and primitive IDs match the current surface.")
        .format(ResourceFormat::R32Float)
        .bindFlags(kDebugBindFlags)
        .texture2D(compileData.defaultTexDims.x, compileData.defaultTexDims.y);
    reflector.addOutput(kDisocclusionRejected, "Temporal debug mask: reprojection succeeded but depth compatibility rejected history.")
        .format(ResourceFormat::R32Float)
        .bindFlags(kDebugBindFlags)
        .texture2D(compileData.defaultTexDims.x, compileData.defaultTexDims.y);
    reflector.addOutput(kTemporalValidity, "Temporal debug mask: all current M03 validity checks pass.")
        .format(ResourceFormat::R32Float)
        .bindFlags(kDebugBindFlags)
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
        mpPrevPosW = nullptr;
        mpPrevNormW = nullptr;
        mpPrevDepth = nullptr;
        mpPrevInstanceID = nullptr;
        mpPrevPrimitiveID = nullptr;
    }
}

void TemporalResamplingPass::execute(RenderContext* pRenderContext, const RenderData& renderData)
{
    if (!mpScene)
    {
        if (auto pOutput = renderData.getTexture(kOutput)) pRenderContext->clearUAV(pOutput->getUAV().get(), float4(0.f));
        if (auto pReprojectionSuccess = renderData.getTexture(kReprojectionSuccess))
            pRenderContext->clearUAV(pReprojectionSuccess->getUAV().get(), float4(0.f));
        if (auto pDepthValidity = renderData.getTexture(kDepthValidity)) pRenderContext->clearUAV(pDepthValidity->getUAV().get(), float4(0.f));
        if (auto pNormalValidity = renderData.getTexture(kNormalValidity)) pRenderContext->clearUAV(pNormalValidity->getUAV().get(), float4(0.f));
        if (auto pObjectValidity = renderData.getTexture(kObjectValidity)) pRenderContext->clearUAV(pObjectValidity->getUAV().get(), float4(0.f));
        if (auto pDisocclusionRejected = renderData.getTexture(kDisocclusionRejected))
            pRenderContext->clearUAV(pDisocclusionRejected->getUAV().get(), float4(0.f));
        if (auto pTemporalValidity = renderData.getTexture(kTemporalValidity)) pRenderContext->clearUAV(pTemporalValidity->getUAV().get(), float4(0.f));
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
    const auto& pPosW = renderData.getTexture(kPosW);
    const auto& pNormW = renderData.getTexture(kNormW);
    const auto& pDepth = renderData.getTexture(kDepth);
    const auto& pInstanceID = renderData.getTexture(kInstanceID);
    const auto& pPrimitiveID = renderData.getTexture(kPrimitiveID);
    const auto& pReprojectionSuccess = renderData.getTexture(kReprojectionSuccess);
    const auto& pDepthValidity = renderData.getTexture(kDepthValidity);
    const auto& pNormalValidity = renderData.getTexture(kNormalValidity);
    const auto& pObjectValidity = renderData.getTexture(kObjectValidity);
    const auto& pDisocclusionRejected = renderData.getTexture(kDisocclusionRejected);
    const auto& pTemporalValidity = renderData.getTexture(kTemporalValidity);
    if (!pInput || !pOutput || !pMotionVec || !pPosW || !pNormW || !pDepth || !pInstanceID || !pPrimitiveID || !pReprojectionSuccess ||
        !pDepthValidity || !pNormalValidity || !pObjectValidity || !pDisocclusionRejected || !pTemporalValidity)
    {
        logWarning("TemporalResamplingPass::execute() - missing color, surface, motion vector, or temporal validity resource.");
        return;
    }

    auto rootVar = mpTemporalPass->getRootVar();
    auto var = rootVar["gTemporalResamplingPass"];
    var["inputColor"] = pInput;
    var["motionVec"] = pMotionVec;
    var["posW"] = pPosW;
    var["normW"] = pNormW;
    var["depth"] = pDepth;
    var["instanceID"] = pInstanceID;
    var["primitiveID"] = pPrimitiveID;
    var["prevTemporalLightData"] = mpPrevTemporalLightData;
    var["prevTemporalSamplePosDistance"] = mpPrevTemporalSamplePosDistance;
    var["prevTemporalSampleNormalPdf"] = mpPrevTemporalSampleNormalPdf;
    var["prevTemporalSampleRadianceTarget"] = mpPrevTemporalSampleRadianceTarget;
    var["prevTemporalReservoirWeights"] = mpPrevTemporalReservoirWeights;
    var["prevTemporalReservoirMetadata"] = mpPrevTemporalReservoirMetadata;
    var["prevPosW"] = mpPrevPosW;
    var["prevNormW"] = mpPrevNormW;
    var["prevDepth"] = mpPrevDepth;
    var["prevInstanceID"] = mpPrevInstanceID;
    var["prevPrimitiveID"] = mpPrevPrimitiveID;
    var["frameDim"] = mFrameDim;
    var["hasHistory"] = mHasHistory ? 1u : 0u;

    rootVar["gOutput"] = pOutput;
    rootVar["gReprojectionSuccess"] = pReprojectionSuccess;
    rootVar["gDepthValidity"] = pDepthValidity;
    rootVar["gNormalValidity"] = pNormalValidity;
    rootVar["gObjectValidity"] = pObjectValidity;
    rootVar["gDisocclusionRejected"] = pDisocclusionRejected;
    rootVar["gTemporalValidity"] = pTemporalValidity;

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
    createHistoryTexture(mpPrevPosW, ResourceFormat::RGBA32Float);
    createHistoryTexture(mpPrevNormW, ResourceFormat::RGBA32Float);
    createHistoryTexture(mpPrevDepth, ResourceFormat::R32Float);
    createHistoryTexture(mpPrevInstanceID, ResourceFormat::R32Uint);
    createHistoryTexture(mpPrevPrimitiveID, ResourceFormat::R32Uint);
}

void TemporalResamplingPass::updateHistory(RenderContext* pRenderContext, const RenderData& renderData)
{
    pRenderContext->copyResource(mpPrevTemporalLightData.get(), renderData.getTexture(kTemporalLightData).get());
    pRenderContext->copyResource(mpPrevTemporalSamplePosDistance.get(), renderData.getTexture(kTemporalSamplePosDistance).get());
    pRenderContext->copyResource(mpPrevTemporalSampleNormalPdf.get(), renderData.getTexture(kTemporalSampleNormalPdf).get());
    pRenderContext->copyResource(mpPrevTemporalSampleRadianceTarget.get(), renderData.getTexture(kTemporalSampleRadianceTarget).get());
    pRenderContext->copyResource(mpPrevTemporalReservoirWeights.get(), renderData.getTexture(kTemporalReservoirWeights).get());
    pRenderContext->copyResource(mpPrevTemporalReservoirMetadata.get(), renderData.getTexture(kTemporalReservoirMetadata).get());
    pRenderContext->copyResource(mpPrevPosW.get(), renderData.getTexture(kPosW).get());
    pRenderContext->copyResource(mpPrevNormW.get(), renderData.getTexture(kNormW).get());
    pRenderContext->copyResource(mpPrevDepth.get(), renderData.getTexture(kDepth).get());
    pRenderContext->copyResource(mpPrevInstanceID.get(), renderData.getTexture(kInstanceID).get());
    pRenderContext->copyResource(mpPrevPrimitiveID.get(), renderData.getTexture(kPrimitiveID).get());
    mHasHistory = true;
}
