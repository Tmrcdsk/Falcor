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
#include "RenderPasses/ReSTIR/ReSTIRData.slangh"

RWTexture2D<float4> gOutput;
RWTexture2D<float4> gPosW;
RWTexture2D<float4> gNormW;
RWTexture2D<float> gDepth;
RWTexture2D<float4> gDiffuseOpacity;
RWTexture2D<float4> gSpecRough;
RWTexture2D<float4> gViewW;
RWTexture2D<float2> gMotionVec;
RWTexture2D<uint> gInstanceID;
RWTexture2D<uint> gPrimitiveID;

#define is_valid(name) (is_valid_##name != 0)

struct PrepareSurfaceData
{
    Texture2D<PackedHitInfo> vbuffer;
    Texture2D<float2> mvec;
    uint2 frameDim;

    void execute(const uint2 pixel)
    {
        if (any(pixel >= frameDim))
            return;

        ReSTIRSurfaceData surfaceData = createInvalidReSTIRSurfaceData();
        ShadingData sd;
        bool isValidSurface = loadShadingData(pixel, frameDim, gScene.camera, vbuffer, sd);

        if (!isValidSurface)
        {
            if (is_valid(gOutput))
                gOutput[pixel] = float4(0.f, 0.f, 0.f, 1.f);
            if (is_valid(gPosW))
                gPosW[pixel] = float4(0.f);
            if (is_valid(gNormW))
                gNormW[pixel] = float4(0.f);
            if (is_valid(gDepth))
                gDepth[pixel] = 0.f;
            if (is_valid(gDiffuseOpacity))
                gDiffuseOpacity[pixel] = float4(0.f);
            if (is_valid(gSpecRough))
                gSpecRough[pixel] = float4(0.f);
            if (is_valid(gViewW))
                gViewW[pixel] = float4(0.f);
            if (is_valid(gMotionVec))
                gMotionVec[pixel] = float2(0.f);
            if (is_valid(gInstanceID))
                gInstanceID[pixel] = kInvalidReSTIRID;
            if (is_valid(gPrimitiveID))
                gPrimitiveID[pixel] = kInvalidReSTIRID;
            return;
        }

        let lod = ExplicitLodTextureSampler(0.f);
        let mi = gScene.materials.getMaterialInstance(sd, lod, getMaterialInstanceHints());
        let bsdfProperties = mi.getProperties(sd);
        const HitInfo hit = HitInfo(vbuffer[pixel]);

        surfaceData.posW = sd.posW;
        surfaceData.depth = length(sd.posW - gScene.camera.getPosition());
        surfaceData.normalW = sd.frame.N;
        surfaceData.instanceID = hit.getInstanceID().index;
        surfaceData.diffuseOpacity = float4(bsdfProperties.diffuseReflectionAlbedo, 1.f);
        surfaceData.primitiveID = hit.getPrimitiveIndex();
        surfaceData.specRough = float4(bsdfProperties.specularReflectance, bsdfProperties.roughness);
        surfaceData.viewW = sd.V;
        surfaceData.motionVector = is_valid(mvec) ? mvec[pixel] : float2(0.f);
        surfaceData.valid = 1u;

        if (is_valid(gOutput))
            gOutput[pixel] = float4(bsdfProperties.diffuseReflectionAlbedo, 1.f);
        if (is_valid(gPosW))
            gPosW[pixel] = float4(surfaceData.posW, 1.f);
        if (is_valid(gNormW))
            gNormW[pixel] = float4(surfaceData.normalW, 0.f);
        if (is_valid(gDepth))
            gDepth[pixel] = surfaceData.depth;
        if (is_valid(gDiffuseOpacity))
            gDiffuseOpacity[pixel] = surfaceData.diffuseOpacity;
        if (is_valid(gSpecRough))
            gSpecRough[pixel] = surfaceData.specRough;
        if (is_valid(gViewW))
            gViewW[pixel] = float4(surfaceData.viewW, 0.f);
        if (is_valid(gMotionVec))
            gMotionVec[pixel] = surfaceData.motionVector;
        if (is_valid(gInstanceID))
            gInstanceID[pixel] = surfaceData.instanceID;
        if (is_valid(gPrimitiveID))
            gPrimitiveID[pixel] = surfaceData.primitiveID;
    }
};

ParameterBlock<PrepareSurfaceData> gPrepareSurfaceData;

[numthreads(16, 16, 1)]
void main(uint3 dispatchThreadId: SV_DispatchThreadID)
{
    gPrepareSurfaceData.execute(dispatchThreadId.xy);
}
