#include "../common.hlsl"
#include "../material_eval.hlsl"
#include "wavefront_common.hlsl"

#define PATH_POOL_TYPE_ESCAPED    1
#define PATH_POOL_TYPE_LIGHTING   2

struct PushConstants
{
	uint imageWidth;
	uint imageHeight;
};

[[vk::push_constant]]
ConstantBuffer<PushConstants>                pushConstants;

#if PATH_POOL_TYPE == PATH_POOL_TYPE_ESCAPED
StructuredBuffer<wavefront::RayPath>         pathPoolBuffer;
Buffer<uint>                                 pathPoolCounterBuffer;
#elif PATH_POOL_TYPE == PATH_POOL_TYPE_LIGHTING
StructuredBuffer<float4>                     lightingBuffer0;
StructuredBuffer<float4>                     lightingBuffer1;
#endif
RWTexture2D<float4>                          rwColorTexture;

// ---------------------------------------------------------
// Shader stages

float3 materialIdToRandomColor(uint id)
{
	float x = float((id * (id + 17) * (id + 15)) & 0xFF) / 255.0;
	float y = float(((id + 4) * (id + 13) * (id + 11)) & 0xFF) / 255.0;
	float z = float(((id * 5) * (id + 21) * (id + 19)) & 0xFF) / 255.0;
	return float3(x, y, z);
}

#if PATH_POOL_TYPE == PATH_POOL_TYPE_ESCAPED
bool getOutput(uint tid, out uint2 outImageCoord, out float3 outColor)
{
	uint pathIx = tid.x;
	uint totalPaths = pathPoolCounterBuffer.Load(0);
	if (pathIx >= totalPaths)
	{
		return false;
	}
	
	wavefront::RayPath path = pathPoolBuffer.Load(pathIx);

	outImageCoord = uint2(path.imageCoordX, path.imageCoordY);
	outColor = path.indirectLighting;
	return true;
}
#endif

#if PATH_POOL_TYPE == PATH_POOL_TYPE_LIGHTING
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
