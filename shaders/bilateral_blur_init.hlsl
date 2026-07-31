#include "common.hlsl"

// ------------------------------------------------------------------------
// Resource bindings

struct PushConstants
{
    uint width;
	uint height;
};

[[vk::push_constant]]
ConstantBuffer<PushConstants>  pushConstants;

Texture2D                      momentTexture; // (first moment, second moment, history, unused)

RWStructuredBuffer<uint>       rwTileCoordBuffer;
RWStructuredBuffer<uint>       rwTileCounterBuffer; // Init with 0 before executing this shader.
RWTexture2D<float>             rwVarianceTexture;

// ------------------------------------------------------------------------
// Compute shader

// x in low 16-bit, y in high 16-bit.
uint2 unpackUint16x2(uint packed)
{
	return uint2(packed & 0xffff, (packed >> 16) & 0xffff);
}
uint packUint16x2(uint x, uint y)
{
	return ((y & 0xffff) << 16) | (x & 0xffff);
}

[numthreads(8, 8, 1)]
void mainCS(uint3 tid : SV_DispatchThreadID, uint3 gtid : SV_GroupThreadID)
{
	if (tid.x >= pushConstants.width || tid.y >= pushConstants.height)
    {
        return;
    }
	
	float4 sampleData = momentTexture.Load(int3(tid.xy, 0));
	
	float2 moments = sampleData.xy;
	// In theory should not be negative, but it happens. Maybe precision issue?
	float variance = max(0, moments.y - moments.x * moments.x);
	
	float history = sampleData.z;
	bool shouldCheckAny = WaveActiveAllTrue(history <= 4);
	
	// history 1 -> zero variance -> no filter... Let's artificially boost variance.
	if (history <= 4.0) variance = max(variance, 8.0);
	rwVarianceTexture[tid.xy] = variance;
	
	if (gtid.x == 0 && gtid.y == 0 && shouldCheckAny)
	{
		uint tileIx;
		InterlockedAdd(rwTileCounterBuffer[0], 1, tileIx);
		
		rwTileCoordBuffer[tileIx] = packUint16x2(tid.x, tid.y);
	}
}
