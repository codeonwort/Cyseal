#include "../common.hlsl"
#include "../material_eval.hlsl"
#include "wavefront_common.hlsl"

struct PushConstants
{
	uint imageWidth;
	uint imageHeight;
};

[[vk::push_constant]]
ConstantBuffer<PushConstants>                pushConstants;

StructuredBuffer<float4>                     lightingBuffer0;
StructuredBuffer<float4>                     lightingBuffer1;
RWTexture2D<float4>                          rwColorTexture;

// ---------------------------------------------------------
// Shader stages

bool getOutput(uint tid, out uint2 outImageCoord, out float3 outColor)
{
	uint x = tid % pushConstants.imageWidth;
	uint y = tid / pushConstants.imageWidth;
	if (x >= pushConstants.imageWidth || y >= pushConstants.imageHeight)
	{
		return false;
	}

	outImageCoord = uint2(x, y);
	outColor = lightingBuffer0[tid].xyz + lightingBuffer1[tid].xyz;
	return true;
}

[numthreads(64, 1, 1)]
void mainCS(uint3 tid : SV_DispatchThreadID)
{
	uint2 coord;
	float3 color;
	if (getOutput(tid.x, coord, color))
	{
		rwColorTexture[coord] = float4(color, 1);
	}
}
