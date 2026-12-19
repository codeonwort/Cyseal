#include "../common.hlsl"
#include "wavefront_common.hlsl"

#define PATH_POOL_TYPE_ESCAPED    1
#define PATH_POOL_TYPE_NEXT       2

StructuredBuffer<wavefront::RayPath>         pathPoolBuffer;
Buffer<uint>                                 pathPoolCounterBuffer;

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

[numthreads(64, 1, 1)]
void mainCS(uint3 tid : SV_DispatchThreadID)
{
	uint pathIx = tid.x;
	uint totalPaths = pathPoolCounterBuffer.Load(0);
	if (pathIx >= totalPaths)
	{
		return;
	}

	wavefront::RayPath path = pathPoolBuffer.Load(pathIx);
	uint2 coord = uint2(path.imageCoordX, path.imageCoordY);
	
#if PATH_POOL_TYPE == PATH_POOL_TYPE_ESCAPED
	rwColorTexture[coord] = float4(path.indirectLighting, 1);
#elif PATH_POOL_TYPE == PATH_POOL_TYPE_NEXT
	//rwColorTexture[coord] = float4(0.5 + 0.5 * path.directionWS, 1);
	rwColorTexture[coord] = float4(materialIdToRandomColor(path.materialID), 1);
#endif
}
