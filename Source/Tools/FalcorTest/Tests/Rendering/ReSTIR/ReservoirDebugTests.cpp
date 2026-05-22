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
#include "Testing/UnitTest.h"
#include "Core/Plugin.h"
#include "RenderGraph/RenderGraph.h"
#include "Scene/Scene.h"

#include <array>
#include <cmath>
#include <cstring>

namespace Falcor
{
namespace
{
struct ReservoirDebugResult
{
    uint32_t selectedLightID;
    float wSum;
    float M;
    float W;
};

struct InitialCandidateOutputs
{
    uint32_t width = 0;
    uint32_t height = 0;
    std::vector<uint32_t> selectedLightIDs;
    std::vector<float> reservoirWSum;
    std::vector<float> reservoirM;
    std::vector<float> reservoirW;
    std::vector<uint4> canonicalLightData;
    std::vector<float4> canonicalReservoirWeights;

    size_t getPixelCount() const { return size_t(width) * size_t(height); }
};

struct TemporalReservoirOutputs
{
    uint32_t width = 0;
    uint32_t height = 0;
    std::vector<uint4> canonicalLightData;
    std::vector<float4> canonicalReservoirWeights;
    std::vector<uint4> temporalLightData;
    std::vector<float4> temporalReservoirWeights;
    std::vector<uint4> temporalReservoirMetadata;
    std::vector<float> firstFrameReprojectionSuccess;
    std::vector<float> secondFrameReprojectionSuccess;
    std::vector<float> firstFrameDepthValidity;
    std::vector<float> secondFrameDepthValidity;
    std::vector<float> firstFrameNormalValidity;
    std::vector<float> secondFrameNormalValidity;
    std::vector<float> firstFrameObjectValidity;
    std::vector<float> secondFrameObjectValidity;
    std::vector<float> firstFrameDisocclusionRejected;
    std::vector<float> secondFrameDisocclusionRejected;
    std::vector<float> firstFrameTemporalValidity;
    std::vector<float> secondFrameTemporalValidity;

    size_t getPixelCount() const { return size_t(width) * size_t(height); }
};

void expectNear(GPUUnitTestContext& ctx, float actual, float expected, float epsilon, const char* label, uint32_t i)
{
    EXPECT_GE(actual, expected - epsilon) << label << " i = " << i;
    EXPECT_LE(actual, expected + epsilon) << label << " i = " << i;
}

void expectFloat4Near(GPUUnitTestContext& ctx, const float4& actual, const float4& expected, float epsilon, const char* label, uint32_t i)
{
    expectNear(ctx, actual.x, expected.x, epsilon, label, i);
    expectNear(ctx, actual.y, expected.y, epsilon, label, i);
    expectNear(ctx, actual.z, expected.z, epsilon, label, i);
    expectNear(ctx, actual.w, expected.w, epsilon, label, i);
}

uint32_t expectedLightTypeFromEncodedID(uint32_t selectedLightID)
{
    if (selectedLightID == 0u)
        return 0u;
    if ((selectedLightID & 0x80000000u) != 0u)
        return 3u;
    if ((selectedLightID & 0x40000000u) != 0u)
        return 2u;
    return 1u;
}

template<typename T>
std::vector<T> readTextureData(RenderContext* pRenderContext, const ref<Resource>& pResource)
{
    FALCOR_CHECK(pResource, "Trying to read a null render graph resource.");

    const ref<Texture> pTexture = pResource->asTexture();
    FALCOR_CHECK(pTexture, "Render graph resource is not a texture.");

    const size_t pixelCount = size_t(pTexture->getWidth()) * size_t(pTexture->getHeight());
    const std::vector<uint8_t> raw = pRenderContext->readTextureSubresource(pTexture.get(), 0);
    FALCOR_CHECK(raw.size() == pixelCount * sizeof(T), "Unexpected texture readback size.");

    std::vector<T> data(pixelCount);
    std::memcpy(data.data(), raw.data(), raw.size());
    return data;
}

ref<Scene> loadIntegrationScene(GPUUnitTestContext& ctx)
{
    const auto scenePath = getProjectDirectory() / "media/test_scenes/tutorial.pyscene";
    ref<Scene> pScene = Scene::create(ctx.getDevice(), scenePath);

    auto renderSettings = pScene->getRenderSettings();
    renderSettings.useAnalyticLights = true;
    renderSettings.useEmissiveLights = true;
    renderSettings.useEnvLight = true;
    pScene->setRenderSettings(renderSettings);
    pScene->update(ctx.getRenderContext(), 0.0);

    return pScene;
}

ref<RenderGraph> createInitialCandidateGraph(const ref<Device>& pDevice, uint32_t candidateCount)
{
    ref<RenderGraph> pGraph = RenderGraph::create(pDevice, "ReSTIRInitialCandidateIntegration");

    Properties vbufferProps;
    vbufferProps["useAlphaTest"] = true;

    Properties initialCandidateProps;
    initialCandidateProps["candidateCount"] = candidateCount;

    ref<RenderPass> pVBuffer = RenderPass::create("VBufferRT", pDevice, vbufferProps);
    ref<RenderPass> pGBuffer = RenderPass::create("GBufferPass", pDevice);
    ref<RenderPass> pInitialCandidate = RenderPass::create("InitialCandidatePass", pDevice, initialCandidateProps);

    FALCOR_CHECK(pVBuffer, "Could not create render pass 'VBufferRT'.");
    FALCOR_CHECK(pGBuffer, "Could not create render pass 'GBufferPass'.");
    FALCOR_CHECK(pInitialCandidate, "Could not create render pass 'InitialCandidatePass'.");

    pGraph->addPass(pVBuffer, "VBufferRT");
    pGraph->addPass(pGBuffer, "GBufferPass");
    pGraph->addPass(pInitialCandidate, "InitialCandidatePass");

    pGraph->addEdge("VBufferRT.vbuffer", "GBufferPass.vbuffer");
    pGraph->addEdge("VBufferRT.vbuffer", "InitialCandidatePass.vbuffer");
    pGraph->addEdge("GBufferPass.posW", "InitialCandidatePass.posW");
    pGraph->addEdge("GBufferPass.normW", "InitialCandidatePass.normW");
    pGraph->addEdge("GBufferPass.depth", "InitialCandidatePass.depth");
    pGraph->addEdge("GBufferPass.diffuseOpacity", "InitialCandidatePass.diffuseOpacity");
    pGraph->addEdge("GBufferPass.specRough", "InitialCandidatePass.specRough");
    pGraph->addEdge("GBufferPass.viewW", "InitialCandidatePass.viewW");

    pGraph->markOutput("InitialCandidatePass.selectedLightID");
    pGraph->markOutput("InitialCandidatePass.reservoirWSum");
    pGraph->markOutput("InitialCandidatePass.reservoirM");
    pGraph->markOutput("InitialCandidatePass.reservoirW");
    pGraph->markOutput("InitialCandidatePass.canonicalLightData");
    pGraph->markOutput("InitialCandidatePass.canonicalReservoirWeights");

    return pGraph;
}

ref<RenderGraph> createTemporalPassthroughGraph(const ref<Device>& pDevice, uint32_t candidateCount)
{
    ref<RenderGraph> pGraph = RenderGraph::create(pDevice, "ReSTIRTemporalReservoirPassthrough");

    Properties vbufferProps;
    vbufferProps["useAlphaTest"] = true;

    Properties initialCandidateProps;
    initialCandidateProps["candidateCount"] = candidateCount;

    ref<RenderPass> pVBuffer = RenderPass::create("VBufferRT", pDevice, vbufferProps);
    ref<RenderPass> pGBuffer = RenderPass::create("GBufferPass", pDevice);
    ref<RenderPass> pInitialCandidate = RenderPass::create("InitialCandidatePass", pDevice, initialCandidateProps);
    ref<RenderPass> pTemporal = RenderPass::create("TemporalResamplingPass", pDevice);

    FALCOR_CHECK(pVBuffer, "Could not create render pass 'VBufferRT'.");
    FALCOR_CHECK(pGBuffer, "Could not create render pass 'GBufferPass'.");
    FALCOR_CHECK(pInitialCandidate, "Could not create render pass 'InitialCandidatePass'.");
    FALCOR_CHECK(pTemporal, "Could not create render pass 'TemporalResamplingPass'.");

    pGraph->addPass(pVBuffer, "VBufferRT");
    pGraph->addPass(pGBuffer, "GBufferPass");
    pGraph->addPass(pInitialCandidate, "InitialCandidatePass");
    pGraph->addPass(pTemporal, "TemporalResamplingPass");

    pGraph->addEdge("VBufferRT.vbuffer", "GBufferPass.vbuffer");
    pGraph->addEdge("VBufferRT.mvec", "GBufferPass.mvec");
    pGraph->addEdge("VBufferRT.vbuffer", "InitialCandidatePass.vbuffer");
    pGraph->addEdge("GBufferPass.posW", "InitialCandidatePass.posW");
    pGraph->addEdge("GBufferPass.normW", "InitialCandidatePass.normW");
    pGraph->addEdge("GBufferPass.depth", "InitialCandidatePass.depth");
    pGraph->addEdge("GBufferPass.diffuseOpacity", "InitialCandidatePass.diffuseOpacity");
    pGraph->addEdge("GBufferPass.specRough", "InitialCandidatePass.specRough");
    pGraph->addEdge("GBufferPass.viewW", "InitialCandidatePass.viewW");
    pGraph->addEdge("InitialCandidatePass.output", "TemporalResamplingPass.input");
    pGraph->addEdge("InitialCandidatePass.canonicalLightData", "TemporalResamplingPass.canonicalLightData");
    pGraph->addEdge("InitialCandidatePass.canonicalSamplePosDistance", "TemporalResamplingPass.canonicalSamplePosDistance");
    pGraph->addEdge("InitialCandidatePass.canonicalSampleNormalPdf", "TemporalResamplingPass.canonicalSampleNormalPdf");
    pGraph->addEdge("InitialCandidatePass.canonicalSampleRadianceTarget", "TemporalResamplingPass.canonicalSampleRadianceTarget");
    pGraph->addEdge("InitialCandidatePass.canonicalReservoirWeights", "TemporalResamplingPass.canonicalReservoirWeights");
    pGraph->addEdge("InitialCandidatePass.canonicalReservoirMetadata", "TemporalResamplingPass.canonicalReservoirMetadata");
    pGraph->addEdge("GBufferPass.motionVec", "TemporalResamplingPass.motionVec");
    pGraph->addEdge("GBufferPass.posW", "TemporalResamplingPass.posW");
    pGraph->addEdge("GBufferPass.normW", "TemporalResamplingPass.normW");
    pGraph->addEdge("GBufferPass.depth", "TemporalResamplingPass.depth");
    pGraph->addEdge("GBufferPass.instanceID", "TemporalResamplingPass.instanceID");
    pGraph->addEdge("GBufferPass.primitiveID", "TemporalResamplingPass.primitiveID");

    pGraph->markOutput("InitialCandidatePass.canonicalLightData");
    pGraph->markOutput("InitialCandidatePass.canonicalReservoirWeights");
    pGraph->markOutput("TemporalResamplingPass.temporalLightData");
    pGraph->markOutput("TemporalResamplingPass.temporalReservoirWeights");
    pGraph->markOutput("TemporalResamplingPass.temporalReservoirMetadata");
    pGraph->markOutput("TemporalResamplingPass.reprojectionSuccess");
    pGraph->markOutput("TemporalResamplingPass.depthValidity");
    pGraph->markOutput("TemporalResamplingPass.normalValidity");
    pGraph->markOutput("TemporalResamplingPass.objectValidity");
    pGraph->markOutput("TemporalResamplingPass.disocclusionRejected");
    pGraph->markOutput("TemporalResamplingPass.temporalValidity");

    return pGraph;
}

InitialCandidateOutputs runInitialCandidatePassIntegration(GPUUnitTestContext& ctx, const ref<Scene>& pScene, uint32_t candidateCount)
{
    constexpr uint32_t kWidth = 64;
    constexpr uint32_t kHeight = 64;

    ref<RenderGraph> pGraph = createInitialCandidateGraph(ctx.getDevice(), candidateCount);
    ref<Fbo> pTargetFbo = Fbo::create2D(ctx.getDevice(), kWidth, kHeight, ResourceFormat::BGRA8Unorm);

    pGraph->setScene(pScene);
    pGraph->onResize(pTargetFbo.get());
    pGraph->execute(ctx.getRenderContext());

    InitialCandidateOutputs outputs;
    outputs.width = kWidth;
    outputs.height = kHeight;
    outputs.selectedLightIDs = readTextureData<uint32_t>(ctx.getRenderContext(), pGraph->getOutput("InitialCandidatePass.selectedLightID"));
    outputs.reservoirWSum = readTextureData<float>(ctx.getRenderContext(), pGraph->getOutput("InitialCandidatePass.reservoirWSum"));
    outputs.reservoirM = readTextureData<float>(ctx.getRenderContext(), pGraph->getOutput("InitialCandidatePass.reservoirM"));
    outputs.reservoirW = readTextureData<float>(ctx.getRenderContext(), pGraph->getOutput("InitialCandidatePass.reservoirW"));
    outputs.canonicalLightData = readTextureData<uint4>(ctx.getRenderContext(), pGraph->getOutput("InitialCandidatePass.canonicalLightData"));
    outputs.canonicalReservoirWeights =
        readTextureData<float4>(ctx.getRenderContext(), pGraph->getOutput("InitialCandidatePass.canonicalReservoirWeights"));

    return outputs;
}

TemporalReservoirOutputs runTemporalReservoirPassthrough(GPUUnitTestContext& ctx, const ref<Scene>& pScene, uint32_t candidateCount)
{
    constexpr uint32_t kWidth = 64;
    constexpr uint32_t kHeight = 64;

    ref<RenderGraph> pGraph = createTemporalPassthroughGraph(ctx.getDevice(), candidateCount);
    ref<Fbo> pTargetFbo = Fbo::create2D(ctx.getDevice(), kWidth, kHeight, ResourceFormat::BGRA8Unorm);

    pGraph->setScene(pScene);
    pGraph->onResize(pTargetFbo.get());
    pGraph->execute(ctx.getRenderContext());

    std::vector<float> firstFrameReprojectionSuccess =
        readTextureData<float>(ctx.getRenderContext(), pGraph->getOutput("TemporalResamplingPass.reprojectionSuccess"));
    std::vector<float> firstFrameDepthValidity =
        readTextureData<float>(ctx.getRenderContext(), pGraph->getOutput("TemporalResamplingPass.depthValidity"));
    std::vector<float> firstFrameNormalValidity =
        readTextureData<float>(ctx.getRenderContext(), pGraph->getOutput("TemporalResamplingPass.normalValidity"));
    std::vector<float> firstFrameObjectValidity =
        readTextureData<float>(ctx.getRenderContext(), pGraph->getOutput("TemporalResamplingPass.objectValidity"));
    std::vector<float> firstFrameDisocclusionRejected =
        readTextureData<float>(ctx.getRenderContext(), pGraph->getOutput("TemporalResamplingPass.disocclusionRejected"));
    std::vector<float> firstFrameTemporalValidity =
        readTextureData<float>(ctx.getRenderContext(), pGraph->getOutput("TemporalResamplingPass.temporalValidity"));

    pGraph->execute(ctx.getRenderContext());

    TemporalReservoirOutputs outputs;
    outputs.width = kWidth;
    outputs.height = kHeight;
    outputs.canonicalLightData = readTextureData<uint4>(ctx.getRenderContext(), pGraph->getOutput("InitialCandidatePass.canonicalLightData"));
    outputs.canonicalReservoirWeights =
        readTextureData<float4>(ctx.getRenderContext(), pGraph->getOutput("InitialCandidatePass.canonicalReservoirWeights"));
    outputs.temporalLightData = readTextureData<uint4>(ctx.getRenderContext(), pGraph->getOutput("TemporalResamplingPass.temporalLightData"));
    outputs.temporalReservoirWeights =
        readTextureData<float4>(ctx.getRenderContext(), pGraph->getOutput("TemporalResamplingPass.temporalReservoirWeights"));
    outputs.temporalReservoirMetadata =
        readTextureData<uint4>(ctx.getRenderContext(), pGraph->getOutput("TemporalResamplingPass.temporalReservoirMetadata"));
    outputs.firstFrameReprojectionSuccess = std::move(firstFrameReprojectionSuccess);
    outputs.secondFrameReprojectionSuccess =
        readTextureData<float>(ctx.getRenderContext(), pGraph->getOutput("TemporalResamplingPass.reprojectionSuccess"));
    outputs.firstFrameDepthValidity = std::move(firstFrameDepthValidity);
    outputs.secondFrameDepthValidity = readTextureData<float>(ctx.getRenderContext(), pGraph->getOutput("TemporalResamplingPass.depthValidity"));
    outputs.firstFrameNormalValidity = std::move(firstFrameNormalValidity);
    outputs.secondFrameNormalValidity = readTextureData<float>(ctx.getRenderContext(), pGraph->getOutput("TemporalResamplingPass.normalValidity"));
    outputs.firstFrameObjectValidity = std::move(firstFrameObjectValidity);
    outputs.secondFrameObjectValidity = readTextureData<float>(ctx.getRenderContext(), pGraph->getOutput("TemporalResamplingPass.objectValidity"));
    outputs.firstFrameDisocclusionRejected = std::move(firstFrameDisocclusionRejected);
    outputs.secondFrameDisocclusionRejected =
        readTextureData<float>(ctx.getRenderContext(), pGraph->getOutput("TemporalResamplingPass.disocclusionRejected"));
    outputs.firstFrameTemporalValidity = std::move(firstFrameTemporalValidity);
    outputs.secondFrameTemporalValidity = readTextureData<float>(ctx.getRenderContext(), pGraph->getOutput("TemporalResamplingPass.temporalValidity"));

    return outputs;
}
} // namespace

GPU_TEST(ReSTIRReservoirDebugOutputs)
{
    ctx.createProgram(
        getProjectDirectory() / "Source/Tools/FalcorTest/Tests/Rendering/ReSTIR/ReservoirDebugTests.cs.slang",
        "testReservoirDebugOutputs"
    );
    ctx.allocateStructuredBuffer("result", 4);
    ctx.runProgram(4, 1, 1);

    const std::vector<ReservoirDebugResult> result = ctx.readBuffer<ReservoirDebugResult>("result");
    ASSERT_EQ(result.size(), 4);

    const uint32_t expectedSelectedLightID[4] = {1u, 3u, 8u, 16u};
    const float expectedWSum[4] = {1.f, 10.f, 36.f, 136.f};
    const float expectedM[4] = {1.f, 4.f, 8.f, 16.f};
    const float expectedW[4] = {1.f, 10.f / 12.f, 36.f / 64.f, 136.f / 256.f};

    constexpr float kEpsilon = 1e-6f;

    for (uint32_t i = 0; i < 4; ++i)
    {
        EXPECT_EQ(result[i].selectedLightID, expectedSelectedLightID[i]) << "i = " << i;
        expectNear(ctx, result[i].wSum, expectedWSum[i], kEpsilon, "wSum", i);
        expectNear(ctx, result[i].M, expectedM[i], kEpsilon, "M", i);
        expectNear(ctx, result[i].W, expectedW[i], kEpsilon, "W", i);
    }
}

GPU_TEST(ReSTIRInitialCandidatePassIntegration)
{
    PluginManager::instance().loadPluginByName("PythonImporter");
    PluginManager::instance().loadPluginByName("GBuffer");
    PluginManager::instance().loadPluginByName("ReSTIR");

    ref<Scene> pScene = loadIntegrationScene(ctx);
    ASSERT_TRUE(pScene != nullptr);

    constexpr std::array<uint32_t, 4> kCandidateCounts = {1u, 4u, 8u, 16u};
    std::array<InitialCandidateOutputs, kCandidateCounts.size()> outputs;

    for (size_t run = 0; run < kCandidateCounts.size(); ++run)
        outputs[run] = runInitialCandidatePassIntegration(ctx, pScene, kCandidateCounts[run]);

    const size_t pixelCount = outputs[0].getPixelCount();
    ASSERT_GT(pixelCount, 0);

    constexpr float kEpsilon = 1e-5f;
    size_t validPixelCount = 0;
    size_t changedSelectionCount = 0;
    size_t analyticSelectionCount = 0;
    size_t emissiveSelectionCount = 0;

    for (size_t pixel = 0; pixel < pixelCount; ++pixel)
    {
        for (size_t run = 0; run < outputs.size(); ++run)
        {
            const uint32_t candidateCount = kCandidateCounts[run];
            const float reservoirM = outputs[run].reservoirM[pixel];
            const float reservoirWSum = outputs[run].reservoirWSum[pixel];
            const float reservoirW = outputs[run].reservoirW[pixel];
            const uint32_t selectedLightID = outputs[run].selectedLightIDs[pixel];
            const uint4 canonicalLightData = outputs[run].canonicalLightData[pixel];
            const float4 canonicalReservoirWeights = outputs[run].canonicalReservoirWeights[pixel];

            EXPECT_TRUE(std::isfinite(reservoirM)) << "pixel = " << pixel << ", run = " << run;
            EXPECT_TRUE(std::isfinite(reservoirWSum)) << "pixel = " << pixel << ", run = " << run;
            EXPECT_TRUE(std::isfinite(reservoirW)) << "pixel = " << pixel << ", run = " << run;

            EXPECT_GE(reservoirM, -kEpsilon) << "pixel = " << pixel << ", run = " << run;
            EXPECT_LE(reservoirM, float(candidateCount) + kEpsilon) << "pixel = " << pixel << ", run = " << run;
            EXPECT_GE(reservoirWSum, -kEpsilon) << "pixel = " << pixel << ", run = " << run;
            EXPECT_GE(reservoirW, -kEpsilon) << "pixel = " << pixel << ", run = " << run;
            expectNear(ctx, reservoirM, std::round(reservoirM), kEpsilon, "reservoirMInteger", uint32_t(pixel));
            EXPECT_EQ(canonicalLightData.x, expectedLightTypeFromEncodedID(selectedLightID)) << "pixel = " << pixel << ", run = " << run;
            expectNear(ctx, canonicalReservoirWeights.x, reservoirWSum, kEpsilon, "canonicalWSum", uint32_t(pixel));
            expectNear(ctx, canonicalReservoirWeights.y, reservoirW, kEpsilon, "canonicalW", uint32_t(pixel));
            expectNear(ctx, canonicalReservoirWeights.z, reservoirM, kEpsilon, "canonicalM", uint32_t(pixel));

            if (reservoirM > 0.5f)
            {
                EXPECT_NE(selectedLightID, 0u) << "pixel = " << pixel << ", run = " << run;
                EXPECT_GT(reservoirWSum, 0.f) << "pixel = " << pixel << ", run = " << run;
                EXPECT_GT(reservoirW, 0.f) << "pixel = " << pixel << ", run = " << run;
            }
            else
            {
                EXPECT_EQ(selectedLightID, 0u) << "pixel = " << pixel << ", run = " << run;
                expectNear(ctx, reservoirWSum, 0.f, kEpsilon, "reservoirWSumZero", uint32_t(pixel));
                expectNear(ctx, reservoirW, 0.f, kEpsilon, "reservoirWZero", uint32_t(pixel));
            }
        }

        for (size_t run = 0; run + 1 < outputs.size(); ++run)
        {
            EXPECT_LE(outputs[run].reservoirM[pixel], outputs[run + 1].reservoirM[pixel] + kEpsilon)
                << "pixel = " << pixel << ", run = " << run;
            EXPECT_LE(outputs[run].reservoirWSum[pixel], outputs[run + 1].reservoirWSum[pixel] + kEpsilon)
                << "pixel = " << pixel << ", run = " << run;
        }

        if (outputs.back().reservoirM[pixel] > 0.5f)
        {
            ++validPixelCount;

            const uint32_t selectedLightID = outputs.back().selectedLightIDs[pixel];
            if ((selectedLightID & 0x40000000u) != 0u)
                ++emissiveSelectionCount;
            else if ((selectedLightID & 0x80000000u) == 0u)
                ++analyticSelectionCount;

            if (outputs.front().selectedLightIDs[pixel] != selectedLightID)
                ++changedSelectionCount;
        }
    }

    EXPECT_GE(validPixelCount, pixelCount / 20) << "The scene should produce enough shaded pixels for a meaningful integration test.";
    EXPECT_GT(analyticSelectionCount, 0u) << "Tutorial scene should exercise analytic-light selection.";
    EXPECT_GT(emissiveSelectionCount, 0u) << "Tutorial scene should exercise emissive-light selection.";
    EXPECT_GE(changedSelectionCount, std::max<size_t>(16u, validPixelCount / 100))
        << "Increasing candidateCount should change the selected light on a noticeable set of pixels.";
}

GPU_TEST(ReSTIRTemporalReservoirPassthrough)
{
    PluginManager::instance().loadPluginByName("PythonImporter");
    PluginManager::instance().loadPluginByName("GBuffer");
    PluginManager::instance().loadPluginByName("ReSTIR");

    ref<Scene> pScene = loadIntegrationScene(ctx);
    ASSERT_TRUE(pScene != nullptr);

    const TemporalReservoirOutputs outputs = runTemporalReservoirPassthrough(ctx, pScene, 8u);
    const size_t pixelCount = outputs.getPixelCount();
    ASSERT_GT(pixelCount, 0);

    constexpr float kEpsilon = 1e-6f;
    size_t firstFrameAcceptedCount = 0;
    size_t secondFrameAcceptedCount = 0;
    size_t firstFrameTemporalValidCount = 0;
    size_t secondFrameTemporalValidCount = 0;
    size_t mergedReservoirCount = 0;
    size_t selectedHistoryCount = 0;
    for (size_t pixel = 0; pixel < pixelCount; ++pixel)
    {
        EXPECT_GE(outputs.firstFrameReprojectionSuccess[pixel], 0.f) << "pixel = " << pixel;
        EXPECT_LE(outputs.firstFrameReprojectionSuccess[pixel], 1.f) << "pixel = " << pixel;
        EXPECT_GE(outputs.secondFrameReprojectionSuccess[pixel], 0.f) << "pixel = " << pixel;
        EXPECT_LE(outputs.secondFrameReprojectionSuccess[pixel], 1.f) << "pixel = " << pixel;
        EXPECT_GE(outputs.firstFrameDepthValidity[pixel], 0.f) << "pixel = " << pixel;
        EXPECT_LE(outputs.firstFrameDepthValidity[pixel], 1.f) << "pixel = " << pixel;
        EXPECT_GE(outputs.secondFrameDepthValidity[pixel], 0.f) << "pixel = " << pixel;
        EXPECT_LE(outputs.secondFrameDepthValidity[pixel], 1.f) << "pixel = " << pixel;
        EXPECT_GE(outputs.firstFrameNormalValidity[pixel], 0.f) << "pixel = " << pixel;
        EXPECT_LE(outputs.firstFrameNormalValidity[pixel], 1.f) << "pixel = " << pixel;
        EXPECT_GE(outputs.secondFrameNormalValidity[pixel], 0.f) << "pixel = " << pixel;
        EXPECT_LE(outputs.secondFrameNormalValidity[pixel], 1.f) << "pixel = " << pixel;
        EXPECT_GE(outputs.firstFrameObjectValidity[pixel], 0.f) << "pixel = " << pixel;
        EXPECT_LE(outputs.firstFrameObjectValidity[pixel], 1.f) << "pixel = " << pixel;
        EXPECT_GE(outputs.secondFrameObjectValidity[pixel], 0.f) << "pixel = " << pixel;
        EXPECT_LE(outputs.secondFrameObjectValidity[pixel], 1.f) << "pixel = " << pixel;
        EXPECT_GE(outputs.firstFrameDisocclusionRejected[pixel], 0.f) << "pixel = " << pixel;
        EXPECT_LE(outputs.firstFrameDisocclusionRejected[pixel], 1.f) << "pixel = " << pixel;
        EXPECT_GE(outputs.secondFrameDisocclusionRejected[pixel], 0.f) << "pixel = " << pixel;
        EXPECT_LE(outputs.secondFrameDisocclusionRejected[pixel], 1.f) << "pixel = " << pixel;
        EXPECT_GE(outputs.firstFrameTemporalValidity[pixel], 0.f) << "pixel = " << pixel;
        EXPECT_LE(outputs.firstFrameTemporalValidity[pixel], 1.f) << "pixel = " << pixel;
        EXPECT_GE(outputs.secondFrameTemporalValidity[pixel], 0.f) << "pixel = " << pixel;
        EXPECT_LE(outputs.secondFrameTemporalValidity[pixel], 1.f) << "pixel = " << pixel;

        if (outputs.firstFrameReprojectionSuccess[pixel] > 0.5f)
            ++firstFrameAcceptedCount;
        if (outputs.secondFrameReprojectionSuccess[pixel] > 0.5f)
            ++secondFrameAcceptedCount;
        if (outputs.firstFrameTemporalValidity[pixel] > 0.5f)
            ++firstFrameTemporalValidCount;
        if (outputs.secondFrameTemporalValidity[pixel] > 0.5f)
        {
            ++secondFrameTemporalValidCount;
            EXPECT_GE(outputs.temporalReservoirWeights[pixel].x, outputs.canonicalReservoirWeights[pixel].x - kEpsilon) << "pixel = " << pixel;
            EXPECT_GE(outputs.temporalReservoirWeights[pixel].z, outputs.canonicalReservoirWeights[pixel].z + 0.5f) << "pixel = " << pixel;
            EXPECT_GT(outputs.temporalReservoirWeights[pixel].y, 0.f) << "pixel = " << pixel;
            ++mergedReservoirCount;
            if (outputs.temporalReservoirMetadata[pixel].x > 0u)
                ++selectedHistoryCount;
        }
        else
        {
            EXPECT_EQ(outputs.temporalLightData[pixel].x, outputs.canonicalLightData[pixel].x) << "pixel = " << pixel;
            EXPECT_EQ(outputs.temporalLightData[pixel].y, outputs.canonicalLightData[pixel].y) << "pixel = " << pixel;
            EXPECT_EQ(outputs.temporalLightData[pixel].z, outputs.canonicalLightData[pixel].z) << "pixel = " << pixel;
            EXPECT_EQ(outputs.temporalLightData[pixel].w, outputs.canonicalLightData[pixel].w) << "pixel = " << pixel;
            expectFloat4Near(
                ctx,
                outputs.temporalReservoirWeights[pixel],
                outputs.canonicalReservoirWeights[pixel],
                kEpsilon,
                "temporalReservoirWeights",
                uint32_t(pixel)
            );
        }
    }

    EXPECT_EQ(firstFrameAcceptedCount, 0u) << "The first frame must not accept temporal history before history textures are populated.";
    EXPECT_GT(secondFrameAcceptedCount, 0u) << "The second frame should find valid previous-frame reservoir history for static pixels.";
    EXPECT_EQ(firstFrameTemporalValidCount, 0u) << "The first frame must not pass full temporal validity before history textures are populated.";
    EXPECT_GT(secondFrameTemporalValidCount, 0u) << "The second frame should pass full temporal validity for static pixels.";
    EXPECT_GT(mergedReservoirCount, 0u) << "Valid temporal pixels should merge current and history reservoir confidence.";
    EXPECT_GT(selectedHistoryCount, 0u) << "At least one valid temporal pixel should select the reprojected history sample.";
}
} // namespace Falcor
