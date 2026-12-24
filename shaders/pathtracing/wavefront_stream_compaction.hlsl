#include "wavefront_common.hlsl"

#define PATH_TYPE wavefront::ExtensionRayPath

struct PushConstants
{
	uint sparseBufferLength;
};

[[vk::push_constant]]
ConstantBuffer<PushConstants> pushConstants;

StructuredBuffer<PATH_TYPE>   sparseBuffer;
RWStructuredBuffer<PATH_TYPE> rwCompactBuffer;
RWStructuredBuffer<uint>      rwCompactCounterBuffer;

[numthreads(64, 1, 1)]
void mainCS(uint tid : SV_DispatchThreadID, uint groupIndex : SV_GroupIndex)
{
	if (tid < pushConstants.sparseBufferLength)
	{
		PATH_TYPE path = sparseBuffer.Load(tid);
		
		// path was zeroed and not written by prev kernel => any field is zero but pathLength is most reliable measure.
		bool isValid = path.pathLength > 0;
		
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
