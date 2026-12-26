#include "wavefront_common.hlsl"

#define PATH_TYPE wavefront::ExtensionRayPath

struct PushConstants
{
	uint maxPathCount;
	uint currentWavefrontDepth;
};

[[vk::push_constant]]
ConstantBuffer<PushConstants> pushConstants;

StructuredBuffer<PATH_TYPE>   sparseBuffer;
RWStructuredBuffer<PATH_TYPE> rwCompactBuffer;
RWStructuredBuffer<uint>      rwCompactCounterBuffer;

Buffer<uint>                  evalMaterialPoolCounterBuffers[MATERIAL_ID_COUNT] : register(t0, space1);
RWStructuredBuffer<uint>      rwPathCounterBuffer                               : register(u0, space1);

[numthreads(64, 1, 1)]
void mainCS(uint tid : SV_DispatchThreadID, uint groupIndex : SV_GroupIndex)
{
	if (tid < pushConstants.maxPathCount)
	{
		PATH_TYPE path = sparseBuffer.Load(tid);
		
		// sparseBuffer contains old paths; filter in only the paths that were generated in current iteration.
		bool isValid = path.pathLength == (pushConstants.currentWavefrontDepth + 1);
		
		uint laneAppendOffset = WavePrefixCountBits(isValid);
		uint appendCount = WaveActiveCountBits(isValid);
	
		uint appendOffset;
		if (WaveIsFirstLane())
		{
			InterlockedAdd(rwCompactCounterBuffer[0], appendCount, appendOffset);
		}
		appendOffset = WaveReadLaneFirst(appendOffset);
		
		if (isValid)
		{
			rwCompactBuffer[appendOffset + laneAppendOffset] = path;
		}
	}
}
