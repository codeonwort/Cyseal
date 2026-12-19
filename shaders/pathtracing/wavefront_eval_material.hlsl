#include "../common.hlsl"
#include "../material_eval.hlsl"
#include "wavefront_common.hlsl"

#define NUM_THREADS 64

#if !defined(EVAL_MATERIAL_ID)
	#error EVAL_MATERIAL_ID is undefined
#endif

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

[numthreads(NUM_THREADS, 1, 1)]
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
