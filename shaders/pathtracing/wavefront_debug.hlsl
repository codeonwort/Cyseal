#include "../common.hlsl"
#include "../material_eval.hlsl"
#include "wavefront_common.hlsl"

#define DEBUG_MODE_REFLECTED_DIR 1
#define DEBUG_MODE_LIGHTING      2

#if !defined(DEBUG_MODE) || DEBUG_MODE == 0
	#error DEBUG_MODE is not defined
#endif

struct PushConstants
{
	uint imageWidth;
	uint imageHeight;
};

[[vk::push_constant]]
ConstantBuffer<PushConstants>                pushConstants;

#if DEBUG_MODE == DEBUG_MODE_REFLECTED_DIR
StructuredBuffer<wavefront::RayPath>         pathBuffer;
StructuredBuffer<uint>                       pathCounterBuffer;
#elif DEBUG_MODE == DEBUG_MODE_LIGHTING
StructuredBuffer<float4>                     lightingBuffer0;
StructuredBuffer<float4>                     lightingBuffer1;
#endif
RWTexture2D<float4>                          rwColorTexture;

// ---------------------------------------------------------
// Shader stages

#if DEBUG_MODE == DEBUG_MODE_REFLECTED_DIR
bool getOutput(uint tid, out uint2 outImageCoord, out float3 outColor)
{
	uint totalCount = pathCounterBuffer.Load(0);
	if (tid >= totalCount)
	{
		return false;
	}

	wavefront::RayPath path = pathBuffer.Load(tid);
	uint x = path.imageCoordLinearIndex % pushConstants.imageWidth;
	uint y = path.imageCoordLinearIndex / pushConstants.imageWidth;

	outImageCoord = uint2(x, y);
	outColor = 0.5 + 0.5 * path.directionWS;
	return true;
}
#endif

#if DEBUG_MODE == DEBUG_MODE_LIGHTING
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
#endif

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
