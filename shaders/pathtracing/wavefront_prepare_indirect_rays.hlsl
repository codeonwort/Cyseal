#include "../common.hlsl"
#include "../indirect_arguments.hlsl"

struct PushConstants
{
	uint commandIndex;
};

[[vk::push_constant]]
ConstantBuffer<PushConstants>                pushConstants;

RWStructuredBuffer<uint>                     rwPathPoolCounterBuffer;
RWStructuredBuffer<D3D12_DISPATCH_RAYS_DESC> rwDispatchCommandBuffer;

[numthreads(1, 1, 1)]
void mainCS()
{
	D3D12_DISPATCH_RAYS_DESC desc = rwDispatchCommandBuffer[pushConstants.commandIndex];
	uint counter = rwPathPoolCounterBuffer[0];
	
	DeviceMemoryBarrier();
	
	// desc already contains data for gpu virtual addresses. Only modify dispatch count.
	desc.Width = counter;
	desc.Height = 1;
	desc.Depth = 1;
	
	rwDispatchCommandBuffer[pushConstants.commandIndex] = desc;
}
