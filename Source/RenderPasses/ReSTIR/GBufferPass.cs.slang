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

RWTexture2D<float4> gOutput;
RWTexture2D<float4> gPosW;
RWTexture2D<float4> gNormW;
RWTexture2D<float> gDepth;
RWTexture2D<float4> gDiffuseOpacity;
RWTexture2D<float4> gSpecRough;
RWTexture2D<float4> gViewW;

#define is_valid(name) (is_valid_##name != 0)

struct PrepareSurfaceData
{
    Texture2D<PackedHitInfo> vbuffer;
    uint2 frameDim;

    void execute(const uint2 pixel)
    {
        if (any(pixel >= frameDim))
            return;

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
            return;
        }

        let lod = ExplicitLodTextureSampler(0.f);
        let mi = gScene.materials.getMaterialInstance(sd, lod, getMaterialInstanceHints());
        let bsdfProperties = mi.getProperties(sd);

        float depth = length(sd.posW - gScene.camera.getPosition());

        if (is_valid(gOutput))
            gOutput[pixel] = float4(bsdfProperties.diffuseReflectionAlbedo, 1.f);
        if (is_valid(gPosW))
            gPosW[pixel] = float4(sd.posW, 1.f);
        if (is_valid(gNormW))
            gNormW[pixel] = float4(sd.frame.N, 0.f);
        if (is_valid(gDepth))
            gDepth[pixel] = depth;
        if (is_valid(gDiffuseOpacity))
            gDiffuseOpacity[pixel] = float4(bsdfProperties.diffuseReflectionAlbedo, 1.f);
        if (is_valid(gSpecRough))
            gSpecRough[pixel] = float4(bsdfProperties.specularReflectance, bsdfProperties.roughness);
        if (is_valid(gViewW))
            gViewW[pixel] = float4(sd.V, 0.f);
    }
};

ParameterBlock<PrepareSurfaceData> gPrepareSurfaceData;

[numthreads(16, 16, 1)]
void main(uint3 dispatchThreadId: SV_DispatchThreadID)
{
    gPrepareSurfaceData.execute(dispatchThreadId.xy);
}
