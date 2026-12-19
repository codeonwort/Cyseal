#include "indirect_dispatch_helper.h"
#include "rhi/render_device.h"
#include "rhi/render_command.h"

void IndirectDispatchHelper::initialize(RenderDevice* device, uint32 maxDispatchesPerFrame)
{
	maxOperations = maxDispatchesPerFrame;

	// -----------------------------------------------------------------------
	// Compute pipeline

	const uint32 totalDescriptorsPerFrame = 2 * maxDispatchesPerFrame;
	passDescriptor.initialize(L"IndirectDispatchHelper", totalDescriptorsPerFrame, 0);

	ShaderStage* shader = device->createShader(EShaderStage::COMPUTE_SHADER, "IndirectDispatchHelperCS");
	shader->declarePushConstants({ { "pushConstants", 2 } });
	shader->loadFromFile(L"util/indirect_dispatch_helper.hlsl", "mainCS");

	pipeline = UniquePtr<ComputePipelineState>(device->createComputePipelineState(
		ComputePipelineDesc{ .cs = shader, .nodeMask = 0, }
	));

	delete shader;

	CommandSignatureDesc sigDesc{
		.argumentDescs = { IndirectArgumentDesc{ .type = EIndirectArgumentType::DISPATCH, }, },
		.nodeMask = 0,
	};

	// -----------------------------------------------------------------------
	// ExecuteIndirect resources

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

void IndirectDispatchHelper::resetPerFrameResources(const FrameInfo& frameInfo)
{
	descriptorIndexTracker.reset();
	currentNumOperations = 0;

	uint32 requiredVolatiles = 0;
	requiredVolatiles += 1; // pushConstants
	requiredVolatiles += 1; // counterBuffer
	requiredVolatiles += 1; // rwCommandBuffer
	passDescriptor.resizeDescriptorHeap(frameInfo, requiredVolatiles * maxOperations);
}

void IndirectDispatchHelper::prepareIndirectDispatchX(
	RenderCommandList* commandList, const FrameInfo& frameInfo,
	Buffer* counterBuffer, ShaderResourceView* counterBufferSRV,
	uint32 numThreadsX, uint32 counterBuffer32BitsOffset)
{
	SCOPED_DRAW_EVENT(commandList, PrepareIndirectDispatchX);

	BufferBarrierAuto bufferBarriers[] = {
		{ EBarrierSync::COMPUTE_SHADING, EBarrierAccess::SHADER_RESOURCE, counterBuffer },
		{ EBarrierSync::COMPUTE_SHADING, EBarrierAccess::UNORDERED_ACCESS, commandBuffer.get() },
	};
	commandList->barrierAuto(_countof(bufferBarriers), bufferBarriers, 0, nullptr, 0, nullptr);

	ShaderParameterTable SPT{};
	SPT.pushConstants("pushConstants", { counterBuffer32BitsOffset, numThreadsX }, 0);
	SPT.structuredBuffer("counterBuffer", counterBufferSRV);
	SPT.rwStructuredBuffer("rwCommandBuffer", commandBufferUAV.get());

	DescriptorHeap* volatileHeap = passDescriptor.getDescriptorHeap(frameInfo);

	commandList->setComputePipelineState(pipeline.get());
	commandList->bindComputeShaderParameters(pipeline.get(), &SPT, volatileHeap, &descriptorIndexTracker);
	commandList->dispatchCompute(1, 1, 1);

	GlobalBarrier globalBarrier = {
		EBarrierSync::COMPUTE_SHADING, EBarrierSync::EXECUTE_INDIRECT,
		EBarrierAccess::UNORDERED_ACCESS, EBarrierAccess::INDIRECT_ARGUMENT,
	};
	commandList->barrierAuto(0, nullptr, 0, nullptr, 1, &globalBarrier);
}

void IndirectDispatchHelper::executeIndirectDispatch(RenderCommandList* commandList)
{
	SCOPED_DRAW_EVENT(commandList, ExecuteIndirectDispatch);

	commandList->executeIndirect(commandSignature.get(), 1, commandBuffer.get(), 0);
}
