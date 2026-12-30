#include "../common.hlsl"
#include "wavefront_common.hlsl"

struct PushConstants
{
	uint imageWidth;
	uint imageHeight;
	uint samplesPerPixel;
};

[[vk::push_constant]]
ConstantBuffer<PushConstants> pushConstants;

StructuredBuffer<float4>      lightingBuffer0;
StructuredBuffer<float4>      lightingBuffer1;
RWTexture2D<float4>           rwRaytracingTexture0;
RWTexture2D<float4>           rwRaytracingTexture1;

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
	uint x = tid.x % pushConstants.imageWidth;
	uint y = tid.x / pushConstants.imageWidth;
	uint2 coord = uint2(x, y);
	if (x < pushConstants.imageWidth && y < pushConstants.imageHeight)
	{
		// #todo-pathtracing: Sometimes NaN...
		rwRaytracingTexture0[coord] = max(0, lightingBuffer0.Load(tid.x)) / float(pushConstants.samplesPerPixel);
		rwRaytracingTexture1[coord] = max(0, lightingBuffer1.Load(tid.x)) / float(pushConstants.samplesPerPixel);
	}
}
