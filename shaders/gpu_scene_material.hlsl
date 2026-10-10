#include "material.hlsl"

// ------------------------------------------------------------------------
// Resource bindings

struct PushConstants
{
	uint commandBaseOffset;
    uint numCommands;
};

[[vk::push_constant]]
ConstantBuffer<PushConstants>     pushConstants;

RWByteAddressBuffer               materialBuffer;

// pushConstants.commandBaseOffset  bytes : Memory chunk of material uniforms.
// (12 * pushConstants.numCommands) bytes : 3-tuples of (srcOffset, dstOffset, uniformSize).
ByteAddressBuffer                 commandBuffer;

// ------------------------------------------------------------------------
// Compute shader

[numthreads(1, 1, 1)]
void mainCS(uint3 tid: SV_DispatchThreadID)
{
    uint commandID = tid.x;
    if (commandID >= pushConstants.numCommands)
    {
        return;
    }
	
	uint srcOffset = commandBuffer.Load(pushConstants.commandBaseOffset + commandID * 12 + 0);
	uint dstOffset = commandBuffer.Load(pushConstants.commandBaseOffset + commandID * 12 + 4);
	uint size      = commandBuffer.Load(pushConstants.commandBaseOffset + commandID * 12 + 8);
	
	for (uint p = 0; p < size; p += 4)
	{
		materialBuffer.Store(dstOffset, commandBuffer.Load(srcOffset));
		srcOffset += 4;
		dstOffset += 4;
	}
}
