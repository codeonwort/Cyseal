#include "indirect_dispatch_helper.h"
#include "rhi/render_device.h"
#include "rhi/render_command.h"

// #wip: Compile the pipeline here?
// - Take a counter buffer and write it to command buffer.
// - Define IndirectDispatchComputeHelper::Resources and share the pipeline?
void IndirectDispatchComputeHelper::initialize(RenderDevice* device)
{
	CommandSignatureDesc sigDesc{
		.argumentDescs = { IndirectArgumentDesc{ .type = EIndirectArgumentType::DISPATCH, }, },
		.nodeMask = 0,
	};

	// Pass null instead of pipeline state because root signature won't be changed by indirect commands.
	commandSignature = UniquePtr<CommandSignature>(device->createCommandSignature(sigDesc, (ComputePipelineState*)nullptr));

	commandGenerator = UniquePtr<IndirectCommandGenerator>(device->createIndirectCommandGenerator(sigDesc, 1));

	commandBuffer = UniquePtr<Buffer>(device->createBuffer(
		BufferCreateParams{
			.sizeInBytes = commandGenerator->getCommandByteStride(),
			.alignment   = 0,
			.accessFlags = EBufferAccessFlags::UAV,
		}
	));

	commandBufferUAV = UniquePtr<UnorderedAccessView>(device->createUAV(commandBuffer.get(),
		UnorderedAccessViewDesc{
			.format        = EPixelFormat::UNKNOWN,
			.viewDimension = EUAVDimension::Buffer,
			.buffer        = BufferUAVDesc{
				.firstElement         = 0,
				.numElements          = 1,
				.structureByteStride  = commandGenerator->getCommandByteStride(),
				.counterOffsetInBytes = 0,
				.flags                = EBufferUAVFlags::None,
			},
		}
	));
}

void IndirectDispatchComputeHelper::dispatchIndirect(RenderCommandList* commandList)
{
	commandList->executeIndirect(commandSignature.get(), 1, commandBuffer.get(), 0);
}
