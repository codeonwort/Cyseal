#include "../common.hlsl"
#include "../indirect_arguments.hlsl"

struct PushConstants
{
	uint counterBufferOffset;
	uint numThreadsX;
};

[[vk::push_constant]]
ConstantBuffer<PushConstants>                pushConstants;

StructuredBuffer<uint>                       counterBuffer;
RWStructuredBuffer<D3D12_DISPATCH_ARGUMENTS> rwCommandBuffer;

[numthreads(1, 1, 1)]
void mainCS()
{
	uint counter = counterBuffer.Load(pushConstants.counterBufferOffset);
	
	DeviceMemoryBarrier();
	
	D3D12_DISPATCH_ARGUMENTS desc;
	desc.ThreadGroupCountX = (counter + pushConstants.numThreadsX - 1) / pushConstants.numThreadsX;
	desc.ThreadGroupCountY = 1;
	desc.ThreadGroupCountZ = 1;
	
	rwCommandBuffer[0] = desc;
}
