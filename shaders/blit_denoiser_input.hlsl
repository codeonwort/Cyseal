#include "common.hlsl"

// ------------------------------------------------------------------------
// Resource bindings

struct PushConstants
{
    uint packedWidthHeight;
};

[[vk::push_constant]]
ConstantBuffer<PushConstants> pushConstants;

Texture2D<float4>             inSceneColor;
Texture2D<GBUFFER0_DATATYPE>  inGBuffer0;
Texture2D<GBUFFER1_DATATYPE>  inGBuffer1;
Texture2D<GBUFFER2_DATATYPE>  inGBuffer2;
RWTexture2D<float4>           outColor;
RWTexture2D<float4>           outAlbedo;
RWTexture2D<float4>           outNormal;

// ------------------------------------------------------------------------
// Compute shader

[numthreads(8, 8, 1)]
void gbuffersToTexturesCS(uint2 tid : SV_DispatchThreadID)
{
    uint width = (pushConstants.packedWidthHeight >> 16) & 0xFFFF;
    uint height = pushConstants.packedWidthHeight & 0xFFFF;

    if (tid.x < width && tid.y < height)
    {
        GBUFFER0_DATATYPE gbuffer0Data = inGBuffer0.Load(int3(tid, 0));
        GBUFFER1_DATATYPE gbuffer1Data = inGBuffer1.Load(int3(tid, 0));
		GBUFFER2_DATATYPE gbuffer2Data = inGBuffer2.Load(int3(tid, 0));
        GBufferData gbufferData = decodeGBuffers(gbuffer0Data, gbuffer1Data, gbuffer2Data);

        outColor[tid] = float4(inSceneColor.Load(int3(tid, 0)).rgb, 1);
        outAlbedo[tid] = float4(gbufferData.albedo, 1);
        outNormal[tid] = float4(gbufferData.normalWS, 1);
    }
}
