#include "../common.hlsl"
#include "wavefront_common.hlsl"

struct PassUniform
{
	uint pad0;
};

ConstantBuffer<SceneUniform>               sceneUniform;
ConstantBuffer<PassUniform>                passUniform;
StructuredBuffer<wavefront::RayPath>       pathPoolBuffer;
Buffer<uint>                               pathPoolCounterBuffer;

// ---------------------------------------------------------
// Shader stages

[numthreads(8, 8, 1)]
void mainCS(uint3 tid : SV_DispatchThreadID)
{
	uint pathIx = tid.x;
	uint totalPathCount = pathPoolCounterBuffer.Load(0);
	if (pathIx >= totalPathCount)
	{
		return;
	}

	//
}
