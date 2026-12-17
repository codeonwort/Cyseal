#pragma once

#include "core/smart_pointer.h"
#include "rhi/pipeline_state.h"

/// <summary>
/// Not necessary, but reduce boilerplate code for compute indirect dispatch.
/// </summary>
class IndirectDispatchComputeHelper
{
public:
	void initialize(RenderDevice* device);

	void dispatchIndirect(RenderCommandList* commandList);

	inline Buffer* getCommandBuffer() const { return commandBuffer.get(); }
	inline UnorderedAccessView* getCommandBufferUAV() const { return commandBufferUAV.get(); }

private:
	UniquePtr<CommandSignature>            commandSignature;
	UniquePtr<IndirectCommandGenerator>    commandGenerator;
	UniquePtr<Buffer>                      commandBuffer;
	UniquePtr<UnorderedAccessView>         commandBufferUAV;
};
