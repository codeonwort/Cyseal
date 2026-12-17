#pragma once

#include "core/smart_pointer.h"
#include "rhi/pipeline_state.h"
#include "rhi/descriptor_heap.h"
#include "render/scene_render_pass.h"
#include "render/util/volatile_descriptor.h"

/// <summary>
/// Not necessary, but reduce boilerplate code for compute indirect dispatch.
/// </summary>
class IndirectDispatchHelper : public SceneRenderPass
{
public:
	void initialize(RenderDevice* device, uint32 maxDispatchesPerFrame);

	/// <summary>Need to invoke at the start of scene renderer.</summary>
	/// <param name="frameInfo"></param>
	void resetPerFrameResources(const FrameInfo& frameInfo);

	/// <summary>
	/// Reads counterBuffer and prepares indirect dispatch with threadGroupCount = ((counter + numThreads - 1) / numThreads, 1, 1).
	/// After calling this function, you should bind a compute pipeline and shader parameters, then invoke indirectDispatchX().
	/// </summary>
	/// <param name="commandList">Command list to record commands.</param>
	/// <param name="frameInfo">FrameInfo passed from SceneRenderer.</param>
	/// <param name="counterBuffer">Buffer that contains the counter value.</param>
	/// <param name="counterBufferSRV">SRV of counterBuffer.</param>
	/// <param name="numThreadsX">Thread group X size of your compute shader.</param>
	/// <param name="counterBuffer32BitsOffset">Assuming StructuredBuffer&lt;uint&gt; counterBuffer, the counter value will be read at counterBuffer[counterBuffer32BitsOffset].</param>
	void prepareIndirectDispatchX(
		RenderCommandList* commandList, const FrameInfo& frameInfo,
		Buffer* counterBuffer, ShaderResourceView* counterBufferSRV,
		uint32 numThreadsX, uint32 counterBuffer32BitsOffset = 0);

	/// <summary>
	/// Before calling this, you should have called a prepareIndirectDispatch... variant
	/// and configured your compute pipeline and shader parameters.
	/// </summary>
	/// <param name="commandList"></param>
	void executeIndirectDispatch(RenderCommandList* commandList);

	inline Buffer* getCommandBuffer() const { return commandBuffer.get(); }
	inline UnorderedAccessView* getCommandBufferUAV() const { return commandBufferUAV.get(); }

private:
	uint32                                 maxOperations = 0;
	uint32                                 currentNumOperations = 0;
	bool                                   bPrepared = false;

	UniquePtr<ComputePipelineState>        pipeline;
	VolatileDescriptorHelper               passDescriptor;
	DescriptorIndexTracker                 descriptorIndexTracker;

	UniquePtr<CommandSignature>            commandSignature;
	UniquePtr<IndirectCommandGenerator>    commandGenerator;
	UniquePtr<Buffer>                      commandBuffer;
	UniquePtr<UnorderedAccessView>         commandBufferUAV;
};
