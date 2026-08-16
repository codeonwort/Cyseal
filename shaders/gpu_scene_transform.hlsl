#include "common.hlsl"

// Don't need to handle eviction explicitly on GPU
// and alloc/update have the same behavior.
struct TransformCommand
{
	uint         transformIndex;
	uint         _pad0;
	uint         _pad1;
	uint         _pad2;
	float4x4     localToWorld;
	float4x4     prevLocalToWorld;
};

// ------------------------------------------------------------------------
// Resource bindings

struct PushConstants
{
    uint numCommands;
};

[[vk::push_constant]]
ConstantBuffer<PushConstants>         pushConstants;

RWStructuredBuffer<GPUSceneTransform> transformBuffer;
StructuredBuffer<TransformCommand>    commandBuffer;

// ------------------------------------------------------------------------
// Compute shader

[numthreads(1, 1, 1)]
void mainCS(uint3 tid : SV_DispatchThreadID)
{
	uint commandID = tid.x;
	if (commandID >= pushConstants.numCommands)
	{
		return;
	}

	TransformCommand cmd = commandBuffer.Load(commandID);
	
    transformBuffer[cmd.transformIndex].localToWorld = cmd.localToWorld;
	transformBuffer[cmd.transformIndex].prevLocalToWorld = cmd.prevLocalToWorld;
}
