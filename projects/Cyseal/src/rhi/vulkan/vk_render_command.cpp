#include "vk_render_command.h"

#if COMPILE_BACKEND_VULKAN

#include "vk_utils.h"
#include "vk_buffer.h"
#include "vk_texture.h"
#include "vk_pipeline_state.h"
#include "vk_descriptor.h"
#include "vk_resource_view.h"
#include "vk_swapchain.h"
#include "vk_into.h"

DEFINE_LOG_CATEGORY_STATIC(LogVulkanCommandList);

static void reportUndeclaredShaderParameter(const char* name)
{
	// #todo-log: How to stop error spam? Track same errors and report only once?
	//CYLOG(LogVulkanCommandList, Error, L"Undeclared parameter: %S", name);
}

//////////////////////////////////////////////////////////////////////////
// VulkanRenderCommandQueue

void VulkanRenderCommandQueue::initialize(RenderDevice* renderDevice)
{
	deviceWrapper = static_cast<VulkanDevice*>(renderDevice);
	vkGraphicsQueue = deviceWrapper->getVkGraphicsQueue();
}

void VulkanRenderCommandQueue::executeCommandList(RenderCommandList* commandList, SwapChain* swapChain)
{
	VulkanSwapchain* vulkanSwapChain = static_cast<VulkanSwapchain*>(swapChain);
	VulkanRenderCommandList* vkCmdList = static_cast<VulkanRenderCommandList*>(commandList);
	VkCommandBuffer vkCommandBuffer = vkCmdList->internal_getVkCommandBuffer();

	// - If commandList contains commands that access a swap chain image in swapChain,
	//   then commandList needs to wait for 'imageAvailableSemaphore' before being executed.
	// - Also need to signal 'renderFinishedSemaphore' after execution.
	std::vector<VkSemaphore> waitSemaphores;
	std::vector<VkPipelineStageFlags> waitStages;
	std::vector<VkSemaphore> signalSemaphores;
	if (vulkanSwapChain != nullptr)
	{
		VkSemaphore waitSem = vulkanSwapChain->internal_getCurrentImageAvailableSemaphore();
		if (waitSem != VK_NULL_HANDLE)
		{
			waitSemaphores.push_back(waitSem);
			waitStages.push_back(VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT);
		}

		VkSemaphore signalSem = deviceWrapper->getVkRenderFinishedSemaphore();
		signalSemaphores.push_back(signalSem);
	}

	VkSubmitInfo submitInfo{
		.sType                = VK_STRUCTURE_TYPE_SUBMIT_INFO,
		.pNext                = nullptr,
		.waitSemaphoreCount   = (uint32)waitSemaphores.size(),
		.pWaitSemaphores      = waitSemaphores.data(),
		.pWaitDstStageMask    = waitStages.data(),
		.commandBufferCount   = 1,
		.pCommandBuffers      = &vkCommandBuffer,
		.signalSemaphoreCount = (uint32)signalSemaphores.size(),
		.pSignalSemaphores    = signalSemaphores.data(),
	};

	VkResult ret = vkQueueSubmit(vkGraphicsQueue, 1, &submitInfo, VK_NULL_HANDLE);
	CHECK(ret == VK_SUCCESS);

	activeCommandLists.push_back(vkCmdList);
}

void VulkanRenderCommandQueue::internal_onFlush()
{
	for (VulkanRenderCommandList* cmd : activeCommandLists)
	{
		cmd->notifyReadbackAvailable();
	}
	activeCommandLists.clear();
}

//////////////////////////////////////////////////////////////////////////
// VulkanRenderCommandAllocator

void VulkanRenderCommandAllocator::initialize(RenderDevice* renderDevice)
{
	VulkanDevice* rawDevice = static_cast<VulkanDevice*>(renderDevice);
	vkDevice = rawDevice->getRaw();
	auto vkPhysicalDevice = rawDevice->getVkPhysicalDevice();
	auto vkSurfaceKHR = rawDevice->getVkSurface();

	{
		QueueFamilyIndices queueFamilyIndices = findQueueFamilies(vkPhysicalDevice, vkSurfaceKHR);
		VkCommandPoolCreateInfo poolInfo{
			.sType            = VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO,
			.pNext            = nullptr,
			.flags            = VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT,
			.queueFamilyIndex = (uint32)queueFamilyIndices.graphicsFamily,
		};

		VkResult ret = vkCreateCommandPool(vkDevice, &poolInfo, nullptr, &vkCommandPool);
		CHECK(ret == VK_SUCCESS);
	}
	{
		VkCommandBufferAllocateInfo allocInfo{
			.sType              = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO,
			.pNext              = nullptr,
			.commandPool        = vkCommandPool,
			.level              = VK_COMMAND_BUFFER_LEVEL_PRIMARY,
			.commandBufferCount = 1,
		};

		VkResult ret = vkAllocateCommandBuffers(vkDevice, &allocInfo, &vkCommandBuffer);
		CHECK(ret == VK_SUCCESS);
	}
}

void VulkanRenderCommandAllocator::onReset()
{
	vkResetCommandBuffer(vkCommandBuffer, 0);
	//vkResetCommandPool(vkDevice, vkCommandPool, 0);
	//throw std::logic_error("The method or operation is not implemented.");
}

//////////////////////////////////////////////////////////////////////////
// VulkanRenderCommandList

void VulkanRenderCommandList::initialize(RenderDevice* renderDevice)
{
	device = static_cast<VulkanDevice*>(renderDevice);
	barrierTracker.initialize(this);
}

void VulkanRenderCommandList::reset(RenderCommandAllocator* allocator)
{
	VulkanRenderCommandAllocator* vkAllocator = static_cast<VulkanRenderCommandAllocator*>(allocator);
	currentCommandBuffer = vkAllocator->getRawCommandBuffer();

	VkCommandBufferBeginInfo beginInfo{
		.sType            = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO,
		.pNext            = nullptr,
		.flags            = VK_COMMAND_BUFFER_USAGE_SIMULTANEOUS_USE_BIT,
		.pInheritanceInfo = nullptr,
	};
	VkResult ret = vkBeginCommandBuffer(currentCommandBuffer, &beginInfo);
	CHECK(ret == VK_SUCCESS);

	barrierTracker.resetAll();
	bIsRecording = true;
}

void VulkanRenderCommandList::close()
{
	CHECK(bInDynamicRendering == false);

	VkResult ret = vkEndCommandBuffer(currentCommandBuffer);
	CHECK(ret == VK_SUCCESS);

	barrierTracker.flushFinalStates();
	bIsRecording = false;
}

void VulkanRenderCommandList::barrier(
	uint32 numBufferBarriers, const BufferBarrier* bufferBarriers,
	uint32 numTextureBarriers, const TextureBarrier* textureBarriers,
	uint32 numGlobalBarriers, const GlobalBarrier* globalBarriers)
{
	std::vector<VkBufferMemoryBarrier2> vkBufferBarriers(numBufferBarriers);
	std::vector<VkImageMemoryBarrier2> vkImageBarriers(numTextureBarriers);
	std::vector<VkMemoryBarrier2> vkGlobalBarriers(numGlobalBarriers);
	for (uint32 i = 0; i < numBufferBarriers; ++i)
	{
		vkBufferBarriers[i] = into_vk::bufferMemoryBarrier(bufferBarriers[i]);
	}
	for (uint32 i = 0; i < numTextureBarriers; ++i)
	{
		vkImageBarriers[i] = into_vk::imageMemoryBarrier(textureBarriers[i]);
	}
	for (uint32 i = 0; i < numGlobalBarriers; ++i)
	{
		vkGlobalBarriers[i] = into_vk::globalMemoryBarrier(globalBarriers[i]);
	}

	VkDependencyInfo dep{
		.sType                    = VK_STRUCTURE_TYPE_DEPENDENCY_INFO,
		.pNext                    = nullptr,
		.dependencyFlags          = (VkDependencyFlags)0,
		.memoryBarrierCount       = numGlobalBarriers,
		.pMemoryBarriers          = vkGlobalBarriers.data(),
		.bufferMemoryBarrierCount = numBufferBarriers,
		.pBufferMemoryBarriers    = vkBufferBarriers.data(),
		.imageMemoryBarrierCount  = numTextureBarriers,
		.pImageMemoryBarriers     = vkImageBarriers.data(),
	};
	vkCmdPipelineBarrier2(currentCommandBuffer, &dep);

	// Update tracker state.
	for (size_t i = 0; i < numBufferBarriers; ++i)
	{
		barrierTracker.applyBufferBarrier(bufferBarriers[i]);
	}
	for (size_t i = 0; i < numTextureBarriers; ++i)
	{
		barrierTracker.applyTextureBarrier(textureBarriers[i]);
	}
}

void VulkanRenderCommandList::barrierAuto(
	uint32 numBufferBarriers, const BufferBarrierAuto* bufferBarriers,
	uint32 numTextureBarriers, const TextureBarrierAuto* textureBarriers,
	uint32 numGlobalBarriers, const GlobalBarrier* globalBarriers)
{
	std::vector<BufferBarrier> fullBufferBarriers;
	std::vector<TextureBarrier> fullTextureBarriers;
	fullBufferBarriers.reserve(numBufferBarriers);
	fullTextureBarriers.reserve(numTextureBarriers);
	for (uint32 i = 0; i < numBufferBarriers; ++i)
	{
		BufferBarrier fullBarrier = barrierTracker.toBufferBarrier(bufferBarriers[i]);
		fullBufferBarriers.emplace_back(fullBarrier);
	}
	for (uint32 i = 0; i < numTextureBarriers; ++i)
	{
		TextureBarrier fullBarrier = barrierTracker.toTextureBarrier(textureBarriers[i]);
		fullTextureBarriers.emplace_back(fullBarrier);
	}

	this->barrier(
		numBufferBarriers, fullBufferBarriers.data(),
		numTextureBarriers, fullTextureBarriers.data(),
		numGlobalBarriers, globalBarriers);
}

void VulkanRenderCommandList::clearRenderTargetView(RenderTargetView* RTV, const float* rgba)
{
	uint32 attachmentIx = 0xffffffff;
	for (size_t i = 0; i < currentRTVs.size(); ++i)
	{
		if (currentRTVs[i] == RTV)
		{
			attachmentIx = (uint32)i;
			break;
		}
	}
	CHECK(attachmentIx != 0xffffffff);

	TextureKind* textureKind = static_cast<TextureKind*>(RTV->getOwnerResource());
	TextureKindShapeDesc shapeDesc = textureKind->internal_getShapeDesc();

	VkClearAttachment vkClear{
		.aspectMask      = VK_IMAGE_ASPECT_COLOR_BIT,
		.colorAttachment = attachmentIx,
		.clearValue      = VkClearValue{.color = {.float32 = { rgba[0], rgba[1], rgba[2], rgba[3] }}},
	};
	VkClearRect vkRect{
		.rect           = VkRect2D{ {0, 0}, {shapeDesc.width, shapeDesc.height} },
		.baseArrayLayer = 0,
		.layerCount     = 1,
	};
	vkCmdClearAttachments(currentCommandBuffer, 1, &vkClear, 1, &vkRect);
}

void VulkanRenderCommandList::clearDepthStencilView(DepthStencilView* DSV, EDepthClearFlags clearFlags, float depth, uint8_t stencil)
{
	// #todo-vulkan
	//throw std::logic_error("The method or operation is not implemented.");
	CHECK_NO_ENTRY();
}

void VulkanRenderCommandList::copyBufferRegion(Buffer* src, uint64 srcOffset, uint64 numBytes, Buffer* dst, uint64 dstOffset)
{
	// #todo-vulkan
	CHECK_NO_ENTRY();
}

void VulkanRenderCommandList::copyTexture2D(Texture* src, Texture* dst)
{
	// #todo-vulkan
	CHECK_NO_ENTRY();
}

void VulkanRenderCommandList::setGraphicsPipelineState(GraphicsPipelineState* state)
{
	// #todo-vulkan
	CHECK_NO_ENTRY();
}

void VulkanRenderCommandList::setComputePipelineState(ComputePipelineState* state)
{
	auto vulkanPipeline = static_cast<VulkanComputePipelineState*>(state);
	VkPipeline vkPipeline = vulkanPipeline->getVkPipeline();
	vkCmdBindPipeline(currentCommandBuffer, VK_PIPELINE_BIND_POINT_COMPUTE, vkPipeline);
}

void VulkanRenderCommandList::setRaytracingPipelineState(RaytracingPipelineStateObject* rtpso)
{
	// #todo-vulkan
	CHECK_NO_ENTRY();
}

void VulkanRenderCommandList::setDescriptorHeaps(uint32 count, DescriptorHeap* const* heaps)
{
	// #todo-vulkan: What to do here?
	// In Vulkan, we just bind a pipeline, update descriptor sets, and bind those sets...
}

void VulkanRenderCommandList::iaSetPrimitiveTopology(EPrimitiveTopology inTopology)
{
	// The PSO should be created with VK_DYNAMIC_STATE_PRIMITIVE_TOPOLOGY
	// set in VkPipelineDynamicStateCreateInfo::pDynamicStates.
	VkPrimitiveTopology vkTopology = into_vk::primitiveTopology(inTopology);
	vkCmdSetPrimitiveTopology(currentCommandBuffer, vkTopology);
}

void VulkanRenderCommandList::iaSetVertexBuffers(
	int32 startSlot,
	uint32 numViews,
	VertexBuffer* const* vertexBuffers)
{
	std::vector<VkBuffer> vkBuffers(numViews, VK_NULL_HANDLE);
	std::vector<VkDeviceSize> vkOffsets(numViews, 0); // #todo-vulkan: Vertex buffer offsets?
	for (uint32 i = 0; i < numViews; ++i)
	{
		vkBuffers[i] = static_cast<VulkanVertexBuffer*>(vertexBuffers[i])->getVkBuffer();
	}
	vkCmdBindVertexBuffers(
		currentCommandBuffer,
		(uint32)startSlot,
		numViews,
		vkBuffers.data(),
		vkOffsets.data());
}

void VulkanRenderCommandList::iaSetIndexBuffer(IndexBuffer* inIndexBuffer)
{
	VulkanIndexBuffer* indexBuffer = static_cast<VulkanIndexBuffer*>(inIndexBuffer);
	VkBuffer vkBuffer = indexBuffer->getVkBuffer();
	VkIndexType vkIndexType = indexBuffer->getVkIndexType();

	vkCmdBindIndexBuffer(
		currentCommandBuffer,
		vkBuffer,
		indexBuffer->getBufferOffsetInBytes(),
		vkIndexType);
}

void VulkanRenderCommandList::rsSetViewport(const Viewport& inViewport)
{
	VkViewport vkViewport = into_vk::viewport(inViewport);
	vkCmdSetViewport(currentCommandBuffer, 0, 1, &vkViewport);
}

void VulkanRenderCommandList::rsSetScissorRect(const ScissorRect& scissorRect)
{
	VkRect2D vkScissor = into_vk::scissorRect(scissorRect);
	vkCmdSetScissor(currentCommandBuffer, 0, 1, &vkScissor);
}

void VulkanRenderCommandList::omSetRenderTarget(RenderTargetView* RTV, DepthStencilView* DSV)
{
	omSetRenderTargets(1, &RTV, DSV);
}

void VulkanRenderCommandList::omSetRenderTargets(uint32 numRTVs, RenderTargetView* const* RTVs, DepthStencilView* DSV)
{
	const uint32 maxRTVs = device->getVkPhysicalDeviceProperties2().properties.limits.maxColorAttachments;
	CHECK(numRTVs <= maxRTVs);
	CHECK(numRTVs > 0 || DSV != nullptr);

	// #todo-vulkan: No DSV support yet
	CHECK(DSV == nullptr);

	currentRTVs.resize(numRTVs);
	for (uint32 i = 0; i < numRTVs; ++i)
	{
		currentRTVs[i] = RTVs[i];
	}
	currentDSV = DSV;
}

void VulkanRenderCommandList::bindGraphicsShaderParameters(PipelineState* pipelineState, const ShaderParameterTable* parameters, DescriptorHeap* descriptorHeap, DescriptorIndexTracker* tracker)
{
	// #todo-vulkan
	CHECK_NO_ENTRY();
}

void VulkanRenderCommandList::updateGraphicsRootConstants(PipelineState* pipelineState, const ShaderParameterTable* parameters)
{
	// #todo-vulkan
	CHECK_NO_ENTRY();
}

void VulkanRenderCommandList::beginRenderPass()
{
	CHECK(currentRTVs.size() > 0 || currentDSV != nullptr); // omSetRenderTarget(s) should have set something.

	CHECK(bInDynamicRendering == false); // already in a render pass
	bInDynamicRendering = true;

	const uint32 numRTVs = (uint32)currentRTVs.size();

	uint32 width = 0, height = 0;
	for (uint32 i = 0; i < numRTVs; ++i)
	{
		TextureKind* textureKind = static_cast<TextureKind*>(currentRTVs[i]->getOwnerResource());
		TextureKindShapeDesc shapeDesc = textureKind->internal_getShapeDesc();
		if (i != 0 && (shapeDesc.width != width || shapeDesc.height != height))
		{
			CHECK_NO_ENTRY(); // Inconsistent RT sizes
		}
		width = shapeDesc.width;
		height = shapeDesc.height;
	}
	if (currentDSV != nullptr)
	{
		TextureKind* textureKind = static_cast<TextureKind*>(currentDSV->getOwnerResource());
		TextureKindShapeDesc shapeDesc = textureKind->internal_getShapeDesc();
		if (numRTVs > 0 && (shapeDesc.width != width || shapeDesc.height != height))
		{
			CHECK_NO_ENTRY(); // Inconsistent RT sizes
		}
		width = shapeDesc.width;
		height = shapeDesc.height;
	}

	std::vector<VkRenderingAttachmentInfo> colorAttachments(numRTVs);
	for (uint32 i = 0; i < numRTVs; ++i)
	{
		VulkanRenderTargetView* vulkanRTV = static_cast<VulkanRenderTargetView*>(currentRTVs[i]);

		colorAttachments[i] = VkRenderingAttachmentInfo{
			.sType = VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO,
			.pNext = nullptr,
			.imageView = vulkanRTV->getVkImageView(),
			.imageLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
			.resolveMode = VK_RESOLVE_MODE_NONE,
			.resolveImageView = VK_NULL_HANDLE,
			.resolveImageLayout = VK_IMAGE_LAYOUT_UNDEFINED,
			.loadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE,
			.storeOp = VK_ATTACHMENT_STORE_OP_STORE,
			.clearValue = VkClearValue{ .color = { .float32 = { 0.0f, 0.0f, 0.0f, 1.0f } } },
		};
	}

	VkRenderingInfo info{
		.sType                = VK_STRUCTURE_TYPE_RENDERING_INFO,
		.pNext                = nullptr,
		.flags                = (VkRenderingFlags)0,
		.renderArea           = VkRect2D{ {0, 0}, {width, height} },
		.layerCount           = 1,
		.viewMask             = 0,
		.colorAttachmentCount = numRTVs,
		.pColorAttachments    = colorAttachments.data(),
		.pDepthAttachment     = VK_NULL_HANDLE,
		.pStencilAttachment   = VK_NULL_HANDLE,
	};

	vkCmdBeginRendering(currentCommandBuffer, &info);
}

void VulkanRenderCommandList::endRenderPass()
{
	CHECK(bInDynamicRendering);
	bInDynamicRendering = false;

	vkCmdEndRendering(currentCommandBuffer);

	currentRTVs.clear();
	currentDSV = nullptr;
}

void VulkanRenderCommandList::drawIndexedInstanced(
	uint32 indexCountPerInstance,
	uint32 instanceCount,
	uint32 startIndexLocation,
	int32 baseVertexLocation,
	uint32 startInstanceLocation)
{
	CHECK(bInDynamicRendering);

	vkCmdDrawIndexed(
		currentCommandBuffer,
		indexCountPerInstance,
		instanceCount,
		startIndexLocation,
		baseVertexLocation,
		startInstanceLocation);
}

void VulkanRenderCommandList::drawInstanced(
	uint32 vertexCountPerInstance,
	uint32 instanceCount,
	uint32 startVertexLocation,
	uint32 startInstanceLocation)
{
	CHECK(bInDynamicRendering);

	vkCmdDraw(
		currentCommandBuffer,
		vertexCountPerInstance,
		instanceCount,
		startVertexLocation,
		startInstanceLocation);
}

void VulkanRenderCommandList::executeIndirect(
	CommandSignature* commandSignature,
	uint32 maxCommandCount,
	Buffer* argumentBuffer,
	uint64 argumentBufferOffset,
	Buffer* countBuffer /*= nullptr*/,
	uint64 countBufferOffset /*= 0*/)
{
	// #todo-vulkan
	//CHECK(bInDynamicRendering); // What if there are only compute dispatch commands?
}

void VulkanRenderCommandList::bindComputeShaderParameters(
	PipelineState* pipelineState,
	const ShaderParameterTable* inParameters,
	DescriptorHeap* inDescriptorHeap,
	DescriptorIndexTracker* tracker)
{
	VulkanComputePipelineState* computePSO = static_cast<VulkanComputePipelineState*>(pipelineState);
	VulkanDescriptorPool* pool = static_cast<VulkanDescriptorPool*>(inDescriptorHeap);
	CHECK(pool->getCreateParams().purpose == EDescriptorHeapPurpose::Volatile);

	VkDevice vkDevice = device->getRaw();
	VkPipelineLayout vkPipelineLayout = computePSO->getVkPipelineLayout();
	VkDescriptorPool vkDescPool = pool->getVkPool();
	const std::vector<VkDescriptorSetLayout>& vkDescriptorSetLayouts = computePSO->getVkDescriptorSetLayouts();

	// #todo-vulkan-shader: When to vkResetDescriptorPool()?
#if 0
	if (tracker == nullptr || tracker->lastIndex == 0)
	{
		vkResetDescriptorPool(vkDevice, vkDescPool, (VkDescriptorPoolResetFlags)0);
	}
#endif
	uint32 setGeneration = (tracker == nullptr) ? 0 : tracker->lastIndex;

	const uint32_t descSetCount = (uint32_t)vkDescriptorSetLayouts.size();
	const uint32_t firstSet = 0; // Assume firstSet=0 and consecutive set indices.
	std::vector<uint32_t> dynamicOffsets = {}; // Needed?

	const std::vector<VkDescriptorSet>* vkDescriptorSets = pool->findCachedDescriptorSets(computePSO, setGeneration);
	if (vkDescriptorSets == nullptr)
	{
		vkDescriptorSets = pool->createDescriptorSets(computePSO, setGeneration, vkDescriptorSetLayouts);
	}

	auto bindParameterClass = [computePSO, vkDescriptorSets]
		<typename T>(std::vector<VkCopyDescriptorSet>& outCopies, const std::vector<T>& parameters, VkDescriptorType vkDescriptorType)
	{
		for (const auto& inParam : parameters)
		{
			auto srcPool = static_cast<VulkanDescriptorPool*>(inParam.sourceHeap);
			CHECK(srcPool->getCreateParams().purpose == EDescriptorHeapPurpose::Persistent);

			const VulkanShaderParameter* param = computePSO->findShaderParameter(inParam.name);
			if (param == nullptr)
			{
				reportUndeclaredShaderParameter(inParam.name.c_str());
				continue;
			}

			VkCopyDescriptorSet copyDesc{
				.sType           = VK_STRUCTURE_TYPE_COPY_DESCRIPTOR_SET,
				.pNext           = nullptr,
				.srcSet          = srcPool->getVkDescriptorSetGlobal(),
				.srcBinding      = srcPool->getDescriptorBindingIndex(vkDescriptorType),
				.srcArrayElement = inParam.startIndex,
				.dstSet          = (*vkDescriptorSets)[param->set],
				.dstBinding      = param->binding,
				.dstArrayElement = 0,
				.descriptorCount = inParam.count,
			};
			outCopies.emplace_back(copyDesc);
		}
	};

	for (const auto& inParam : inParameters->_pushConstants)
	{
		const VulkanPushConstantParameter* param = computePSO->findPushConstantParameter(inParam.name);
		if (param == nullptr)
		{
			reportUndeclaredShaderParameter(inParam.name.c_str());
			continue;
		}

		// param->range.offset and param->range.size specifies the entire region of a push constant.
		// SPT may update only subregion of a push constant.
		uint32 offset = param->range.offset + 4 * inParam.destOffsetIn32BitValues; // offset by 1 => 4 bytes
		uint32 size = 4 * (uint32)inParam.values.size();
		CHECK(offset + size <= param->range.offset + param->range.size);

		vkCmdPushConstants(
			currentCommandBuffer,
			vkPipelineLayout,
			VK_SHADER_STAGE_COMPUTE_BIT,
			offset,
			size,
			inParam.values.data());
	}

	std::vector<VkCopyDescriptorSet> copies;
	bindParameterClass(copies, inParameters->rwStructuredBuffers, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER);
	bindParameterClass(copies, inParameters->rwBuffers, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER);
	bindParameterClass(copies, inParameters->structuredBuffers, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER);
	// #todo-vulkan-shader: sampled image or combined image sampler?
	bindParameterClass(copies, inParameters->textures, VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE);
	bindParameterClass(copies, inParameters->rwTextures, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE);

	vkUpdateDescriptorSets(vkDevice, 0, nullptr, static_cast<uint32_t>(copies.size()), copies.data());

	vkCmdBindDescriptorSets(
		currentCommandBuffer, VK_PIPELINE_BIND_POINT_COMPUTE,
		vkPipelineLayout, firstSet,
		(uint32_t)vkDescriptorSets->size(), vkDescriptorSets->data(),
		(uint32_t)dynamicOffsets.size(), dynamicOffsets.data());

	if (tracker != nullptr)
	{
		tracker->lastIndex += 1;
	}
}

void VulkanRenderCommandList::updateComputeRootConstants(ComputePipelineState* pipelineState, const ShaderParameterTable* inParameters)
{
	VulkanComputePipelineState* computePSO = static_cast<VulkanComputePipelineState*>(pipelineState);
	VkPipelineLayout vkPipelineLayout = computePSO->getVkPipelineLayout();

	for (const auto& inParam : inParameters->_pushConstants)
	{
		const VulkanPushConstantParameter* param = computePSO->findPushConstantParameter(inParam.name);
		if (param == nullptr)
		{
			reportUndeclaredShaderParameter(inParam.name.c_str());
			continue;
		}

		// param->range.offset and param->range.size specifies the entire region of a push constant.
		// SPT may update only subregion of a push constant.
		uint32 offset = param->range.offset + 4 * inParam.destOffsetIn32BitValues; // offset by 1 => 4 bytes
		uint32 size = 4 * (uint32)inParam.values.size();
		CHECK(offset + size <= param->range.offset + param->range.size);

		vkCmdPushConstants(
			currentCommandBuffer,
			vkPipelineLayout,
			VK_SHADER_STAGE_COMPUTE_BIT,
			offset,
			size,
			inParam.values.data());
	}
}

void VulkanRenderCommandList::dispatchCompute(uint32 threadGroupX, uint32 threadGroupY, uint32 threadGroupZ)
{
	CHECK(bInDynamicRendering == false); // #todo-vulkan: Should I end current render pass before compute dispatch?

	vkCmdDispatch(currentCommandBuffer, threadGroupX, threadGroupY, threadGroupZ);
}

AccelerationStructure* VulkanRenderCommandList::buildRaytracingAccelerationStructure(uint32 totalBLASInstances, uint32 numBLASDesc, BLASInstanceInitDesc* blasDescArray)
{
	// #todo-vulkan
	CHECK_NO_ENTRY();
	return nullptr;
}

void VulkanRenderCommandList::bindRaytracingShaderParameters(RaytracingPipelineStateObject* pipelineState, const ShaderParameterTable* parameters, DescriptorHeap* descriptorHeap, DescriptorIndexTracker* tracker, DescriptorHeap* samplerHeap)
{
	// #todo-vulkan
	CHECK_NO_ENTRY();
}

void VulkanRenderCommandList::updateRaytracingRootConstants(RaytracingPipelineStateObject* pipelineState, const ShaderParameterTable* parameters)
{
	// #todo-vulkan: updateRaytracingRootConstants
	CHECK_NO_ENTRY();
}

void VulkanRenderCommandList::dispatchRays(const DispatchRaysDesc& dispatchDesc)
{
	// #todo-vulkan
	CHECK_NO_ENTRY();
}

void VulkanRenderCommandList::beginEventMarker(const char* eventName)
{
	device->beginVkDebugMarker(currentCommandBuffer, eventName);
}

void VulkanRenderCommandList::endEventMarker()
{
	device->endVkDebugMarker(currentCommandBuffer);
}

void VulkanRenderCommandList::internal_overrideLastImageLayout(TextureKind* textureKind, EBarrierLayout layout)
{
	barrierTracker.internal_overrideLastImageLayout(textureKind, layout);
}

void VulkanRenderCommandList::addReadbackHandle(SharedPtr<Buffer::ReadbackHandle> handle)
{
	bufferReadbackHandles.push_back(handle);
}

void VulkanRenderCommandList::addReadbackHandle(SharedPtr<Texture::ReadbackHandle> handle)
{
	textureReadbackHandles.push_back(handle);
}

void VulkanRenderCommandList::notifyReadbackAvailable()
{
	for (auto& req : bufferReadbackHandles)
	{
		auto buffer = static_cast<VulkanBuffer*>(req->owner);
		buffer->internal_finalizeReadbackBuffer();
	}
	for (auto& req : textureReadbackHandles)
	{
		auto texture = static_cast<VulkanTexture*>(req->owner);
		texture->internal_finalizeReadbackBuffer();
	}
	bufferReadbackHandles.clear();
	textureReadbackHandles.clear();
}

#endif
