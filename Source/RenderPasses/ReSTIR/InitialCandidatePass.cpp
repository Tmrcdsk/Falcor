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
#include "InitialCandidatePass.h"
#include "RenderGraph/RenderPassHelpers.h"
#include "RenderGraph/RenderPassStandardFlags.h"

namespace
{
std::string resolveShaderPath(const std::filesystem::path& relativePath)
{
    const auto sourcePath = getProjectDirectory() / "Source" / relativePath;
    return std::filesystem::exists(sourcePath) ? sourcePath.string() : relativePath.generic_string();
}

const std::string kDirectLightingFile = resolveShaderPath("RenderPasses/ReSTIR/InitialCandidatePass.cs.slang");
const char kCandidateCount[] = "candidateCount";

const ChannelList kInputChannels = {
    {"vbuffer", "gVBuffer", "Visibility buffer in packed format"},
    {"posW", "gPosW", "Position in world space"},
    {"normW", "gNormW", "Normal in world space"},
    {"depth", "gDepth", "Linear depth"},
    {"diffuseOpacity", "gDiffuseOpacity", "Diffuse reflection albedo and opacity"},
    {"specRough", "gSpecRough", "Specular reflectance and roughness"},
    {"viewW", "gViewW", "View direction in world space"},
};

const ChannelList kOutputChannels = {
    {"output", "gOutput", "Direct-light baseline output", false /* optional */, ResourceFormat::RGBA32Float},
    {"selectedLightID", "gSelectedLightID", "Encoded selected light identifier", false /* optional */, ResourceFormat::R32Uint},
    {"reservoirWSum", "gReservoirWSum", "Reservoir running weight sum", false /* optional */, ResourceFormat::R32Float},
    {"reservoirM", "gReservoirM", "Reservoir effective sample count", false /* optional */, ResourceFormat::R32Float},
    {"reservoirW", "gReservoirW", "Reservoir final contribution weight", false /* optional */, ResourceFormat::R32Float},
    {"canonicalLightData", "gCanonicalLightData", "Canonical reservoir selected sample identifiers", false /* optional */, ResourceFormat::RGBA32Uint},
    {"canonicalSamplePosDistance", "gCanonicalSamplePosDistance", "Canonical reservoir selected sample position and distance", false /* optional */, ResourceFormat::RGBA32Float},
    {"canonicalSampleNormalPdf", "gCanonicalSampleNormalPdf", "Canonical reservoir selected sample normal and proposal PDF", false /* optional */, ResourceFormat::RGBA32Float},
    {"canonicalSampleRadianceTarget", "gCanonicalSampleRadianceTarget", "Canonical reservoir selected sample radiance and target PDF", false /* optional */, ResourceFormat::RGBA32Float},
    {"canonicalReservoirWeights", "gCanonicalReservoirWeights", "Canonical reservoir wSum/W/M/cachedTargetPdf", false /* optional */, ResourceFormat::RGBA32Float},
    {"canonicalReservoirMetadata", "gCanonicalReservoirMetadata", "Canonical reservoir age/source frame/source pixel", false /* optional */, ResourceFormat::RGBA32Uint},
};
} // namespace

InitialCandidatePass::InitialCandidatePass(ref<Device> pDevice, const Properties& props) : RenderPass(pDevice)
{
    for (const auto& [key, value] : props)
    {
        if (key == kCandidateCount)
            mCandidateCount = std::max(1u, (uint32_t)value);
        else
            logWarning("Unknown property '{}' in InitialCandidatePass properties.", key);
    }
}

Properties InitialCandidatePass::getProperties() const
{
    Properties props;
    props[kCandidateCount] = mCandidateCount;
    return props;
}

RenderPassReflection InitialCandidatePass::reflect(const CompileData& compileData)
{
    RenderPassReflection reflector;
    addRenderPassInputs(reflector, kInputChannels);
    addRenderPassOutputs(reflector, kOutputChannels, ResourceBindFlags::UnorderedAccess, compileData.defaultTexDims);
    return reflector;
}

void InitialCandidatePass::compile(RenderContext* pRenderContext, const CompileData& compileData)
{
    mFrameDim = compileData.defaultTexDims;
}

void InitialCandidatePass::execute(RenderContext* pRenderContext, const RenderData& renderData)
{
    if (!mpScene)
    {
        clearRenderPassChannels(pRenderContext, kOutputChannels, renderData);
        return;
    }

    if (is_set(mpScene->getUpdates(), IScene::UpdateFlags::RecompileNeeded) ||
        is_set(mpScene->getUpdates(), IScene::UpdateFlags::GeometryChanged) ||
        is_set(mpScene->getUpdates(), IScene::UpdateFlags::LightCollectionChanged) ||
        is_set(mpScene->getUpdates(), IScene::UpdateFlags::EmissiveMaterialsChanged) ||
        is_set(mpScene->getUpdates(), IScene::UpdateFlags::EnvMapChanged) ||
        is_set(mpScene->getUpdates(), IScene::UpdateFlags::RenderSettingsChanged))
    {
        recreatePrograms();
    }

    for (const auto& channel : kInputChannels)
    {
        if (!renderData.getTexture(channel.name))
        {
            clearRenderPassChannels(pRenderContext, kOutputChannels, renderData);
            logWarning("InitialCandidatePass::execute() - missing input resource '{}'.", channel.name);
            return;
        }
    }

    mGBufferAdjustShadingNormals = renderData.getDictionary().getValue(Falcor::kRenderPassGBufferAdjustShadingNormals, false);

    if (mpScene->getRenderSettings().useEmissiveLights)
        mpScene->getILightCollection(pRenderContext);

    if (mpScene->useEmissiveLights())
    {
        if (!mpEmissiveSampler)
            mpEmissiveSampler = std::make_unique<EmissiveUniformSampler>(pRenderContext, mpScene->getILightCollection(pRenderContext));
        else
            mpEmissiveSampler->update(pRenderContext, mpScene->getILightCollection(pRenderContext));
    }
    else if (mpEmissiveSampler)
    {
        mpEmissiveSampler = nullptr;
    }

    if (mpScene->useEnvLight())
    {
        if (!mpEnvMapSampler)
            mpEnvMapSampler = std::make_unique<EnvMapSampler>(mpDevice, mpScene->getEnvMap());
    }
    else if (mpEnvMapSampler)
    {
        mpEnvMapSampler = nullptr;
    }

    if (!mpDirectLightingPass)
    {
        ProgramDesc desc;
        desc.addShaderModules(mpScene->getShaderModules());
        desc.addShaderLibrary(kDirectLightingFile).csEntry("main");
        desc.addTypeConformances(mpScene->getTypeConformances());

        auto defines = mpScene->getSceneDefines();
        defines.add("GBUFFER_ADJUST_SHADING_NORMALS", mGBufferAdjustShadingNormals ? "1" : "0");
        defines.add("USE_ENV_BACKGROUND", mpScene->useEnvBackground() ? "1" : "0");
        defines.add("USE_ENV_LIGHT", mpScene->useEnvLight() ? "1" : "0");
        defines.add("USE_EMISSIVE_LIGHTS", mpScene->useEmissiveLights() ? "1" : "0");
        if (mpEmissiveSampler) defines.add(mpEmissiveSampler->getDefines());

        mpDirectLightingPass = ComputePass::create(mpDevice, desc, defines, true);
    }

    mpDirectLightingPass->addDefine("GBUFFER_ADJUST_SHADING_NORMALS", mGBufferAdjustShadingNormals ? "1" : "0");
    mpDirectLightingPass->addDefine("USE_ENV_BACKGROUND", mpScene->useEnvBackground() ? "1" : "0");
    mpDirectLightingPass->addDefine("USE_ENV_LIGHT", mpScene->useEnvLight() ? "1" : "0");
    mpDirectLightingPass->addDefine("USE_EMISSIVE_LIGHTS", mpScene->useEmissiveLights() ? "1" : "0");

    auto rootVar = mpDirectLightingPass->getRootVar();
    mpScene->bindShaderData(rootVar["gScene"]);

    auto var = rootVar["gInitialCandidatePass"];
    for (const auto& channel : kInputChannels)
        var[channel.name] = renderData.getTexture(channel.name);
    var["frameDim"] = mFrameDim;
    var["frameIndex"] = mFrameIndex;
    var["candidateCount"] = mCandidateCount;
    if (mpEmissiveSampler) mpEmissiveSampler->bindShaderData(var["emissiveSampler"]);
    if (mpEnvMapSampler) mpEnvMapSampler->bindShaderData(var["envMapSampler"]);

    for (const auto& channel : kOutputChannels)
        rootVar[channel.texname] = renderData.getTexture(channel.name);

    mpDirectLightingPass->execute(pRenderContext, mFrameDim.x, mFrameDim.y);
    ++mFrameIndex;
}

void InitialCandidatePass::renderUI(Gui::Widgets& widget)
{
    widget.var("Candidate count", mCandidateCount, 1u, 64u, 1u);
}

void InitialCandidatePass::setScene(RenderContext* pRenderContext, const ref<Scene>& pScene)
{
    mpScene = pScene;
    recreatePrograms();
    mFrameIndex = 0;
}

void InitialCandidatePass::recreatePrograms()
{
    mpDirectLightingPass = nullptr;
    mpEmissiveSampler = nullptr;
    mpEnvMapSampler = nullptr;
}
