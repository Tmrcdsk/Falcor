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
#include "GBufferPass.h"
#include "RenderGraph/RenderPassHelpers.h"
#include "RenderGraph/RenderPassStandardFlags.h"

namespace
{
std::string resolveShaderPath(const std::filesystem::path& relativePath)
{
    const auto sourcePath = getProjectDirectory() / "Source" / relativePath;
    return std::filesystem::exists(sourcePath) ? sourcePath.string() : relativePath.generic_string();
}

const std::string kPrepareSurfaceDataFile = resolveShaderPath("RenderPasses/ReSTIR/GBufferPass.cs.slang");
const std::string kInputVBuffer = "vbuffer";
const std::string kInputMotionVector = "mvec";

const ChannelList kInputChannels = {
    {kInputVBuffer, "gVBuffer", "Visibility buffer in packed format"},
    {kInputMotionVector, "mvec", "Motion vector buffer used later by temporal reuse", true /* optional */, ResourceFormat::RG32Float},
};

const ChannelList kOutputChannels = {
    {"output", "gOutput", "Debug output for the current scaffold chain", true /* optional */, ResourceFormat::RGBA32Float},
    {"posW", "gPosW", "Position in world space", true /* optional */, ResourceFormat::RGBA32Float},
    {"normW", "gNormW", "Normal in world space", true /* optional */, ResourceFormat::RGBA32Float},
    {"depth", "gDepth", "Linear depth from the camera", true /* optional */, ResourceFormat::R32Float},
    {"diffuseOpacity", "gDiffuseOpacity", "Diffuse reflection albedo and opacity", true /* optional */, ResourceFormat::RGBA32Float},
    {"specRough", "gSpecRough", "Specular reflectance and roughness", true /* optional */, ResourceFormat::RGBA32Float},
    {"viewW", "gViewW", "View direction in world space", true /* optional */, ResourceFormat::RGBA32Float},
    {"motionVec", "gMotionVec", "Motion vector needed for temporal reprojection", true /* optional */, ResourceFormat::RG32Float},
    {"instanceID", "gInstanceID", "Geometry instance identifier for history validation", true /* optional */, ResourceFormat::R32Uint},
    {"primitiveID", "gPrimitiveID", "Primitive identifier for history validation", true /* optional */, ResourceFormat::R32Uint},
};
} // namespace

GBufferPass::GBufferPass(ref<Device> pDevice, const Properties& props) : RenderPass(pDevice) {}

Properties GBufferPass::getProperties() const
{
    return {};
}

RenderPassReflection GBufferPass::reflect(const CompileData& compileData)
{
    RenderPassReflection reflector;
    addRenderPassInputs(reflector, kInputChannels);
    addRenderPassOutputs(reflector, kOutputChannels, ResourceBindFlags::UnorderedAccess, compileData.defaultTexDims);
    return reflector;
}

void GBufferPass::compile(RenderContext* pRenderContext, const CompileData& compileData)
{
    mFrameDim = compileData.defaultTexDims;
}

void GBufferPass::execute(RenderContext* pRenderContext, const RenderData& renderData)
{
    if (!mpScene)
    {
        clearRenderPassChannels(pRenderContext, kOutputChannels, renderData);
        return;
    }

    if (is_set(mpScene->getUpdates(), IScene::UpdateFlags::RecompileNeeded) ||
        is_set(mpScene->getUpdates(), IScene::UpdateFlags::GeometryChanged))
    {
        recreatePrograms();
    }

    const auto& pVBuffer = renderData.getTexture(kInputVBuffer);
    if (!pVBuffer)
    {
        clearRenderPassChannels(pRenderContext, kOutputChannels, renderData);
        logWarning("GBufferPass::execute() - missing input resource '{}'.", kInputVBuffer);
        return;
    }

    mGBufferAdjustShadingNormals = renderData.getDictionary().getValue(Falcor::kRenderPassGBufferAdjustShadingNormals, false);

    if (!mpPrepareSurfaceDataPass)
    {
        ProgramDesc desc;
        desc.addShaderModules(mpScene->getShaderModules());
        desc.addShaderLibrary(kPrepareSurfaceDataFile).csEntry("main");
        desc.addTypeConformances(mpScene->getTypeConformances());

        auto defines = mpScene->getSceneDefines();
        defines.add("GBUFFER_ADJUST_SHADING_NORMALS", mGBufferAdjustShadingNormals ? "1" : "0");
        defines.add(getValidResourceDefines(kInputChannels, renderData));
        defines.add(getValidResourceDefines(kOutputChannels, renderData));

        mpPrepareSurfaceDataPass = ComputePass::create(mpDevice, desc, defines, true);
    }

    mpPrepareSurfaceDataPass->addDefine("GBUFFER_ADJUST_SHADING_NORMALS", mGBufferAdjustShadingNormals ? "1" : "0");
    mpPrepareSurfaceDataPass->getProgram()->addDefines(getValidResourceDefines(kInputChannels, renderData));
    mpPrepareSurfaceDataPass->getProgram()->addDefines(getValidResourceDefines(kOutputChannels, renderData));

    auto rootVar = mpPrepareSurfaceDataPass->getRootVar();
    mpScene->bindShaderData(rootVar["gScene"]);

    auto var = rootVar["gPrepareSurfaceData"];
    for (const auto& channel : kInputChannels)
        var[channel.name] = renderData.getTexture(channel.name);
    var["frameDim"] = mFrameDim;

    for (const auto& channel : kOutputChannels)
        rootVar[channel.texname] = renderData.getTexture(channel.name);

    mpPrepareSurfaceDataPass->execute(pRenderContext, mFrameDim.x, mFrameDim.y);
}

void GBufferPass::renderUI(Gui::Widgets& widget) {}

void GBufferPass::setScene(RenderContext* pRenderContext, const ref<Scene>& pScene)
{
    mpScene = pScene;
    recreatePrograms();
}

void GBufferPass::recreatePrograms()
{
    mpPrepareSurfaceDataPass = nullptr;
}
