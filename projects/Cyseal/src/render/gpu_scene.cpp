#include "gpu_scene.h"
#include "gpu_scene_command.h"
#include "static_mesh.h"
#include "material.h"
#include "rhi/gpu_resource.h"
#include "rhi/gpu_resource_binding.h"
#include "rhi/render_device.h"
#include "rhi/render_command.h"
#include "rhi/texture_manager.h"
#include "rhi/vertex_buffer_pool.h"
#include "core/matrix.h"
#include "world/scene_proxy.h"
#include "world/gpu_resource_asset.h"
#include "util/logging.h"

DEFINE_LOG_CATEGORY_STATIC(LogGPUScene);

namespace indirectDraw
{
	struct VertexBufferView
	{
		uint64 bufferLocation;
		uint32 sizeInBytes;
		uint32 strideInBytes;
	};
	struct IndexBufferView
	{
		uint64 bufferLocation;
		uint32 sizeInBytes;
		uint32 format;
	};
	struct DrawIndexedArguments
	{
		uint32 indexCountPerInstance;
		uint32 instanceCount;
		uint32 startIndexLocation;
		int32  baseVertexLocation;
		uint32 startInstanceLocation;
	};

#pragma pack(push, 4)
	struct StaticMeshDrawcall
	{
		uint32               sceneItemIndex;
		VertexBufferView     positionBufferView;
		VertexBufferView     nonPositionBufferView;
		IndexBufferView      indexBufferView;
		DrawIndexedArguments drawIndexedArguments;
	};
#pragma pack(pop)
}

struct DrawcallPassUniform
{
	uint64 vertexBufferPoolAddress;
	uint64 indexBufferPoolAddress;
	uint32 rawDeviceFormatR16UInt;
	uint32 rawDeviceFormatR32UInt;
	uint32 maxDrawcalls;
};

void GPUScene::initialize(RenderDevice* renderDevice)
{
	device = renderDevice;

	initializeSceneBufferPipeline();
	initializeTransformBufferPipeline();
	initializeMaterialBufferPipeline();
	initializeDrawcallPipeline();
}

void GPUScene::initializeSceneBufferPipeline()
{
	const uint32 maxFramesInFlight = device->maxFramesInFlight();

	gpuSceneEvictCommandBuffer.initialize(maxFramesInFlight);
	gpuSceneAllocCommandBuffer.initialize(maxFramesInFlight);

	gpuSceneEvictCommandBufferSRV.initialize(maxFramesInFlight);
	gpuSceneAllocCommandBufferSRV.initialize(maxFramesInFlight);

	passDescriptor.initialize(L"GPUScene", maxFramesInFlight, 0);

	// Shaders
	{
		ShaderStage* shader = device->createShader(EShaderStage::COMPUTE_SHADER, "GPUSceneEvictCS");
		shader->declarePushConstants({ { "pushConstants", 1} });
		shader->loadFromFile(L"gpu_scene.hlsl", "mainCS", { L"COMMAND_TYPE=0" });

		evictPipelineState = UniquePtr<ComputePipelineState>(device->createComputePipelineState(
			ComputePipelineDesc{ .cs = shader, .nodeMask = 0, }
		));

		delete shader;
	}
	{
		ShaderStage* shader = device->createShader(EShaderStage::COMPUTE_SHADER, "GPUSceneAllocCS");
		shader->declarePushConstants({ { "pushConstants", 1} });
		shader->loadFromFile(L"gpu_scene.hlsl", "mainCS", { L"COMMAND_TYPE=1" });

		allocPipelineState = UniquePtr<ComputePipelineState>(device->createComputePipelineState(
			ComputePipelineDesc{ .cs = shader, .nodeMask = 0, }
		));

		delete shader;
	}
}

void GPUScene::initializeTransformBufferPipeline()
{
	const uint32 maxFramesInFlight = device->maxFramesInFlight();

	transformCommandBuffer.initialize(maxFramesInFlight);
	transformCommandBufferSRV.initialize(maxFramesInFlight);

	transformPassDescriptor.initialize(L"GPUSceneTransform", maxFramesInFlight, 0);

	{
		ShaderStage* shader = device->createShader(EShaderStage::COMPUTE_SHADER, "GPUSceneTransformCS");
		shader->declarePushConstants({ { "pushConstants", 1} });
		shader->loadFromFile(L"gpu_scene_transform.hlsl", "mainCS");

		transformPipelineState = UniquePtr<ComputePipelineState>(device->createComputePipelineState(
			ComputePipelineDesc{ .cs = shader, .nodeMask = 0, }
		));

		delete shader;
	}
}

void GPUScene::initializeMaterialBufferPipeline()
{
	const uint32 maxFramesInFlight = device->maxFramesInFlight();

	materialPassDescriptor.initialize(L"GPUSceneMaterial", maxFramesInFlight, 0);
	materialCommandBuffer.initialize(maxFramesInFlight);
	materialCommandSRV.initialize(maxFramesInFlight);

	newMaterialPassDescriptor.initialize(L"GPUSceneNewMaterial", maxFramesInFlight, 0);
	newMaterialCommandBuffer.initialize(maxFramesInFlight);
	newMaterialCommandSRV.initialize(maxFramesInFlight);

	{
		ShaderStage* shader = device->createShader(EShaderStage::COMPUTE_SHADER, "GPUSceneMaterialUpdateCS");
		shader->declarePushConstants({ { "pushConstants", 1} });
		shader->loadFromFile(L"gpu_scene_material.hlsl", "mainCS");

		materialPipelineState = UniquePtr<ComputePipelineState>(device->createComputePipelineState(
			ComputePipelineDesc{ .cs = shader, .nodeMask = 0, }
		));

		delete shader; // No use after PSO creation.
	}
}

void GPUScene::initializeDrawcallPipeline()
{
	const uint32 maxFramesInFlight = device->maxFramesInFlight();

	drawcallPassDescriptor.initialize(L"DrawcallGen", maxFramesInFlight, sizeof(DrawcallPassUniform));

	{
		ShaderStage* shader = device->createShader(EShaderStage::COMPUTE_SHADER, "GPUSceneDrawcallCS");
		shader->declarePushConstants();
		shader->loadFromFile(L"generate_drawcall.hlsl", "mainCS");

		drawcallPipelineState = UniquePtr<ComputePipelineState>(device->createComputePipelineState(
			ComputePipelineDesc{ .cs = shader, .nodeMask = 0, }
		));

		delete shader;
	}
}

void GPUScene::renderGPUScene(RenderCommandList* commandList, const FrameInfo& frameInfo, const GPUSceneInput& passInput)
{
	const SceneProxy* scene = passInput.scene;

	uint32 numMeshSections = 0;
	uint32 numStaticMeshes = (uint32)scene->staticMeshes.size();
	for (uint32 i = 0; i < numStaticMeshes; ++i)
	{
		StaticMeshProxy* sm = scene->staticMeshes[i];
		numMeshSections += (uint32)(sm->getSections().size());
	}

	if (numMeshSections == 0 && scene->hasAnyGPUSceneCommands() == false)
	{
		// #todo-zero-size: Release resources if any.
		return;
	}

	auto computeMaxElements = [](uint32 actualCount, uint32 allocatorMaxIndex) {
		if (allocatorMaxIndex != 0xffffffff && allocatorMaxIndex + 1 > actualCount)
		{
			return allocatorMaxIndex + 1;
		}
		return actualCount;
	};

	const uint32 maxElements = computeMaxElements(numMeshSections, scene->gpuSceneItemMaxValidIndex);
	const uint32 maxTransformElements = computeMaxElements(numStaticMeshes, scene->gpuSceneTransformMaxValidIndex);
	const uint32 maxNewMaterialElements = computeMaxElements(1, scene->gpuSceneMaterialMaxValidIndex);

	resizeGPUSceneItemAndTransformBuffers(commandList, maxElements, maxTransformElements);
	resizeGPUSceneCommandBuffers(frameInfo, scene);
	resizeTransformCommandBuffers(frameInfo, scene);

	resizeMaterialBuffer(commandList, maxElements, maxNewMaterialElements);
	resizeBindlessTextures(commandList, maxElements);
	resizeMaterialCommandBuffer(frameInfo, scene);
	
	executeGPUSceneCommands(commandList, frameInfo, scene);
	executeTransformCommands(commandList, frameInfo, scene);
	executeMaterialCommands(commandList, frameInfo, scene);
	executeNewMaterialCommands(commandList, frameInfo, scene);
}

void GPUScene::generateDrawcalls(RenderCommandList* commandList, const FrameInfo& frameInfo, const GPUSceneInput& passInput)
{
	SCOPED_DRAW_EVENT(commandList, GenerateDrawcall);

	const size_t numPermutations = GraphicsPipelineKeyDesc::numPipelineKeyDescs();

	resizeDrawcallBuffer(commandList, passInput.scene);

	std::vector<uint32> zeroCounters(numPermutations, 0);
	drawcallCounterBuffer->singleWriteToGPU(commandList, zeroCounters.data(), (uint32)(sizeof(uint32) * zeroCounters.size()), 0);

	// Calculate drawID offsets.
	drawIDOffsets.resize(numPermutations, 0);
	uint32 currentDrawOffset = 0;
	for (size_t pipelineFN = 0; pipelineFN < numPermutations; ++pipelineFN)
	{
		drawIDOffsets[pipelineFN] = currentDrawOffset;
		currentDrawOffset += passInput.scene->sceneItemsPerPipeline[pipelineFN];
	}
	const uint32 maxDrawcalls = currentDrawOffset;

	if (maxDrawcalls == 0)
	{
		return;
	}

	drawcallOffsetBuffer->singleWriteToGPU(commandList, drawIDOffsets.data(), (uint32)(sizeof(uint32) * drawIDOffsets.size()), 0);

	DrawcallPassUniform passUniformData{
		.vertexBufferPoolAddress = gVertexBufferPool->internal_getPoolBuffer()->internal_getGPUVirtualAddress(),
		.indexBufferPoolAddress  = gIndexBufferPool->internal_getPoolBuffer()->internal_getGPUVirtualAddress(),
		.rawDeviceFormatR16UInt  = device->getRawFormatR16UInt(),
		.rawDeviceFormatR32UInt  = device->getRawFormatR32UInt(),
		.maxDrawcalls            = maxDrawcalls,
	};
	ConstantBufferView* passUniformCBV = drawcallPassDescriptor.getUniformCBV(frameInfo);
	passUniformCBV->writeToGPU(commandList, &passUniformData, sizeof(passUniformData));

	BufferBarrierAuto bufferBarriers[] = {
		{ EBarrierSync::COMPUTE_SHADING, EBarrierAccess::CONSTANT_BUFFER, drawcallPassDescriptor.getUnifiedUniformBuffer() },
		// gpuSceneBuffer and materialBuffer were already handled.
		{ EBarrierSync::COMPUTE_SHADING, EBarrierAccess::UNORDERED_ACCESS, drawcallBuffer.get() },
		{ EBarrierSync::COMPUTE_SHADING, EBarrierAccess::UNORDERED_ACCESS, drawcallCounterBuffer.get() },
		{ EBarrierSync::COMPUTE_SHADING, EBarrierAccess::SHADER_RESOURCE, drawcallOffsetBuffer.get() },
	};
	commandList->barrierAuto(_countof(bufferBarriers), bufferBarriers, 0, nullptr, 0, nullptr);

	ShaderParameterTable SPT{};
	SPT.constantBuffer("passUniform", passUniformCBV);
	SPT.structuredBuffer("gpuSceneBuffer", gpuSceneBufferSRV.get());
	SPT.structuredBuffer("materialBuffer", materialConstantsSRV.get());
	SPT.structuredBuffer("drawOffsetBuffer", drawcallOffsetBufferSRV.get());
	SPT.rwStructuredBuffer("drawCommandBuffer", drawcallBufferUAV.get());
	SPT.rwStructuredBuffer("drawCounterBuffer", drawcallCounterBufferUAV.get());

	auto descriptorHeap = drawcallPassDescriptor.resizeDescriptorHeap(frameInfo, SPT.totalDescriptors());
	auto pipelineState = drawcallPipelineState.get();

	const uint32 dispatchX = std::min(maxDrawcalls, 1024u);
	commandList->setComputePipelineState(pipelineState);
	commandList->bindComputeShaderParameters(pipelineState, &SPT, descriptorHeap);
	commandList->dispatchCompute(dispatchX, 1, 1);

	GlobalBarrier globalBarrier{
		EBarrierSync::COMPUTE_SHADING, EBarrierSync::COMPUTE_SHADING,
		EBarrierAccess::UNORDERED_ACCESS, EBarrierAccess::UNORDERED_ACCESS,
	};
	commandList->barrier(0, nullptr, 0, nullptr, 1, &globalBarrier);
}

ShaderResourceView* GPUScene::getGPUSceneBufferSRV() const
{
	return gpuSceneBufferSRV.get();
}

ShaderResourceView* GPUScene::getTransformBufferSRV() const
{
	return transformBufferSRV.get();
}

GPUScene::MaterialDescriptorsDesc GPUScene::queryMaterialDescriptors() const
{
	return MaterialDescriptorsDesc{
		.constantsBufferSRV   = materialConstantsSRV.get(),
		.srvHeap              = bindlessTextureHeap.get(),
		.srvCount             = bindlessTextureHeap ? bindlessTextureHeap->getCreateParams().numDescriptors : 0,
		.newMaterialBufferSRV = newMaterialBufferSRV.get(),
		.newSrvHeap           = newBindlessTextureHeap.get(),
		.newSrvCount          = newBindlessTextureHeap ? newBindlessTextureHeap->getCreateParams().numDescriptors : 0,
	};
}

Buffer* GPUScene::getDrawcallBuffer() const
{
	return drawcallBuffer.get();
}

ShaderResourceView* GPUScene::getDrawcallBufferSRV() const
{
	return drawcallBufferSRV.get();
}

Buffer* GPUScene::getDrawcallCounterBuffer() const
{
	return drawcallCounterBuffer.get();
}

uint32 GPUScene::getDrawIDOffset(uint32 pipelineFreeNumber) const
{
	return drawIDOffsets[pipelineFreeNumber];
}

uint32 GPUScene::getDrawcallArgumentsStride() const
{
	return sizeof(indirectDraw::StaticMeshDrawcall);
}

void GPUScene::resizeGPUSceneItemAndTransformBuffers(RenderCommandList* commandList, uint32 inMaxElements, uint32 inMaxTransformElements)
{
	if (gpuSceneMaxElements < inMaxElements)
	{
		gpuSceneMaxElements = inMaxElements;
		resizeElementBufferUtil(commandList, ResizeElementBufferParams{
			.buffer          = gpuSceneBuffer,
			.srv             = gpuSceneBufferSRV,
			.uav             = gpuSceneBufferUAV,
			.bufferName      = L"Buffer_GPUScene",
			.oldBufferRename = L"Buffer_GPUScene_MarkedForDeath",
			.viewStride      = sizeof(GPUSceneItem),
			.maxElements     = gpuSceneMaxElements,
		});
	}
	if (transformMaxElements < inMaxTransformElements)
	{
		transformMaxElements = inMaxTransformElements;
		resizeElementBufferUtil(commandList, ResizeElementBufferParams{
			.buffer          = transformBuffer,
			.srv             = transformBufferSRV,
			.uav             = transformBufferUAV,
			.bufferName      = L"Buffer_Transform",
			.oldBufferRename = L"Buffer_Transform_MarkedForDeath",
			.viewStride      = sizeof(TransformItem),
			.maxElements     = transformMaxElements,
		});
	}
}

void GPUScene::resizeGPUSceneCommandBuffers(const FrameInfo& frameInfo, const SceneProxy* scene)
{
	resizeCommandBufferUtil(ResizeCommandBufferParams{
		.buffer      = gpuSceneEvictCommandBuffer[frameInfo.frameIndex],
		.srv         = gpuSceneEvictCommandBufferSRV[frameInfo.frameIndex],
		.stride      = (uint32)sizeof(GPUSceneEvictCommand),
		.count       = (uint32)scene->gpuSceneEvictCommands.size(),
		.commandName = L"GPUSceneEvictCommand",
		.frameIndex  = frameInfo.frameIndex,
	});
	resizeCommandBufferUtil(ResizeCommandBufferParams{
		.buffer      = gpuSceneAllocCommandBuffer[frameInfo.frameIndex],
		.srv         = gpuSceneAllocCommandBufferSRV[frameInfo.frameIndex],
		.stride      = (uint32)sizeof(GPUSceneAllocCommand),
		.count       = (uint32)scene->gpuSceneAllocCommands.size(),
		.commandName = L"GPUSceneAllocCommand",
		.frameIndex  = frameInfo.frameIndex,
	});
}

void GPUScene::executeGPUSceneCommands(RenderCommandList* commandList, const FrameInfo& frameInfo, const SceneProxy* scene)
{
	SCOPED_DRAW_EVENT(commandList, ExecuteGPUSceneCommands);

	std::vector<BufferBarrierAuto> barriersBefore = {
		{ EBarrierSync::COMPUTE_SHADING, EBarrierAccess::UNORDERED_ACCESS, gpuSceneBuffer.get() }
	};
	Buffer* buffers[] = {
		gpuSceneEvictCommandBuffer.at(frameInfo.frameIndex),
		gpuSceneAllocCommandBuffer.at(frameInfo.frameIndex),
	};
	for (size_t i = 0; i < _countof(buffers); ++i)
	{
		if (buffers[i] == nullptr) continue;
		barriersBefore.push_back({ EBarrierSync::COMPUTE_SHADING, EBarrierAccess::SHADER_RESOURCE, buffers[i] });
	}
	commandList->barrierAuto((uint32)barriersBefore.size(), barriersBefore.data(), 0, nullptr, 0, nullptr);

	{
		uint32 requiredVolatiles = 0;
		requiredVolatiles += 1; // gpuSceneBuffer
		requiredVolatiles += 1; // commandBuffer
		passDescriptor.resizeDescriptorHeap(frameInfo, requiredVolatiles * 2);
	}

	auto sceneBufferUAV = gpuSceneBufferUAV.get();
	auto descriptorHeap = passDescriptor.getDescriptorHeap(frameInfo);
	DescriptorIndexTracker tracker{};

	auto fn = [commandList, descriptorHeap, sceneBufferUAV, &tracker]<typename TCommandType>(
		const std::vector<TCommandType>& sceneCommands,
		Buffer*                          sceneCommandBuffer,
		ShaderResourceView*              sceneCommandSRV,
		ComputePipelineState*            pipelineState,
		const char*                      drawEventName)
	{
		const uint32 count = (uint32)sceneCommands.size();
		if (count > 0)
		{
			char eventString[128];
			sprintf_s(eventString, "%s (count=%u)", drawEventName, count);
			SCOPED_DRAW_EVENT_STRING(commandList, eventString);

			sceneCommandBuffer->singleWriteToGPU(
				commandList,
				(void*)sceneCommands.data(),
				(uint32)(sizeof(sceneCommands[0]) * count),
				0);

			BufferBarrierAuto cpuWriteBarrier{
				EBarrierSync::COMPUTE_SHADING, EBarrierAccess::SHADER_RESOURCE, sceneCommandBuffer
			};
			commandList->barrierAuto(1, &cpuWriteBarrier, 0, nullptr, 0, nullptr);

			ShaderParameterTable SPT{};
			SPT.pushConstant("pushConstants", count);
			SPT.rwStructuredBuffer("gpuSceneBuffer", sceneBufferUAV);
			SPT.structuredBuffer("commandBuffer", sceneCommandSRV);

			commandList->setComputePipelineState(pipelineState);
			commandList->bindComputeShaderParameters(pipelineState, &SPT, descriptorHeap, &tracker);
			commandList->dispatchCompute(count, 1, 1);

			// gpuSceneBuffer is updated in consecutive dispatches.
			GlobalBarrier globalBarrier{
				EBarrierSync::COMPUTE_SHADING, EBarrierSync::COMPUTE_SHADING,
				EBarrierAccess::UNORDERED_ACCESS, EBarrierAccess::UNORDERED_ACCESS,
			};
			commandList->barrier(0, nullptr, 0, nullptr, 1, &globalBarrier);
		}
	};

	fn(scene->gpuSceneEvictCommands, gpuSceneEvictCommandBuffer.at(frameInfo.frameIndex),
		gpuSceneEvictCommandBufferSRV.at(frameInfo.frameIndex), evictPipelineState.get(),
		"GPUSceneEvictItems");
	fn(scene->gpuSceneAllocCommands, gpuSceneAllocCommandBuffer.at(frameInfo.frameIndex),
		gpuSceneAllocCommandBufferSRV.at(frameInfo.frameIndex), allocPipelineState.get(),
		"GPUSceneAllocItems");

	BufferBarrierAuto barriersAfter[] = {
		{ EBarrierSync::ALL_SHADING, EBarrierAccess::SHADER_RESOURCE, gpuSceneBuffer.get() },
	};
	commandList->barrierAuto(_countof(barriersAfter), barriersAfter, 0, nullptr, 0, nullptr);
}

void GPUScene::resizeTransformCommandBuffers(const FrameInfo& frameInfo, const SceneProxy* scene)
{
	resizeCommandBufferUtil(ResizeCommandBufferParams{
		.buffer      = transformCommandBuffer[frameInfo.frameIndex],
		.srv         = transformCommandBufferSRV[frameInfo.frameIndex],
		.stride      = (uint32)sizeof(GPUSceneTransformCommand),
		.count       = (uint32)scene->gpuSceneTransformCommands.size(),
		.commandName = L"TransformCommand",
		.frameIndex  = frameInfo.frameIndex,
	});
}

void GPUScene::executeTransformCommands(RenderCommandList* commandList, const FrameInfo& frameInfo, const SceneProxy* scene)
{
	SCOPED_DRAW_EVENT(commandList, ExecuteGPUSceneTransformCommands);

	std::vector<BufferBarrierAuto> barriersBefore = {
		{ EBarrierSync::COMPUTE_SHADING, EBarrierAccess::UNORDERED_ACCESS, transformBuffer.get() }
	};
	Buffer* buffers[] = {
		transformCommandBuffer.at(frameInfo.frameIndex),
	};
	for (size_t i = 0; i < _countof(buffers); ++i)
	{
		if (buffers[i] == nullptr) continue;
		barriersBefore.push_back({ EBarrierSync::COMPUTE_SHADING, EBarrierAccess::SHADER_RESOURCE, buffers[i] });
	}
	commandList->barrierAuto((uint32)barriersBefore.size(), barriersBefore.data(), 0, nullptr, 0, nullptr);

	uint32 requiredVolatiles = 0;
	requiredVolatiles += 1; // transformBuffer
	requiredVolatiles += 1; // commandBuffer
	transformPassDescriptor.resizeDescriptorHeap(frameInfo, requiredVolatiles);

	auto transformBufferUAV = this->transformBufferUAV.get();
	auto descriptorHeap = transformPassDescriptor.getDescriptorHeap(frameInfo);
	DescriptorIndexTracker tracker{};

	auto fn = [commandList, descriptorHeap, transformBufferUAV, &tracker]<typename TCommandType>(
		const std::vector<TCommandType>& transformCommands,
		Buffer*                          transformCommandBuffer,
		ShaderResourceView*              transformCommandSRV,
		ComputePipelineState*            pipelineState,
		const char*                      drawEventName)
	{
		const uint32 count = (uint32)transformCommands.size();
		if (count > 0)
		{
			char eventString[128];
			sprintf_s(eventString, "%s (count=%u)", drawEventName, count);
			SCOPED_DRAW_EVENT_STRING(commandList, eventString);

			transformCommandBuffer->singleWriteToGPU(
				commandList,
				(void*)transformCommands.data(),
				(uint32)(sizeof(transformCommands[0]) * count),
				0);

			BufferBarrierAuto cpuWriteBarrier{
				EBarrierSync::COMPUTE_SHADING, EBarrierAccess::SHADER_RESOURCE, transformCommandBuffer
			};
			commandList->barrierAuto(1, &cpuWriteBarrier, 0, nullptr, 0, nullptr);

			ShaderParameterTable SPT{};
			SPT.pushConstant("pushConstants", count);
			SPT.rwStructuredBuffer("transformBuffer", transformBufferUAV);
			SPT.structuredBuffer("commandBuffer", transformCommandSRV);

			commandList->setComputePipelineState(pipelineState);
			commandList->bindComputeShaderParameters(pipelineState, &SPT, descriptorHeap, &tracker);
			commandList->dispatchCompute(count, 1, 1);

			// Needed if fn() is called multiple times for different types of commands.
			//GlobalBarrier globalBarrier{
			//	EBarrierSync::COMPUTE_SHADING, EBarrierSync::COMPUTE_SHADING,
			//	EBarrierAccess::UNORDERED_ACCESS, EBarrierAccess::UNORDERED_ACCESS,
			//};
			//commandList->barrier(0, nullptr, 0, nullptr, 1, &globalBarrier);
		}
	};

	fn(scene->gpuSceneTransformCommands, transformCommandBuffer.at(frameInfo.frameIndex),
		transformCommandBufferSRV.at(frameInfo.frameIndex), transformPipelineState.get(),
		"GPUSceneUpdateTransforms");

	BufferBarrierAuto barriersAfter[] = {
		{ EBarrierSync::ALL_SHADING, EBarrierAccess::SHADER_RESOURCE, transformBuffer.get() },
	};
	commandList->barrierAuto(_countof(barriersAfter), barriersAfter, 0, nullptr, 0, nullptr);
}

void GPUScene::resizeMaterialBuffer(RenderCommandList* commandList, uint32 inMaxElements, uint32 inMaxNewElements)
{
	if (materialBufferMaxElements < inMaxElements)
	{
		materialBufferMaxElements = inMaxElements;
		resizeElementBufferUtil(commandList, ResizeElementBufferParams{
			.buffer          = materialConstantsBuffer,
			.srv             = materialConstantsSRV,
			.uav             = materialConstantsUAV,
			.bufferName      = L"Buffer_MaterialConstants",
			.oldBufferRename = L"Buffer_MaterialConstants_MarkedForDeath",
			.viewStride      = sizeof(MaterialConstants),
			.maxElements     = materialBufferMaxElements,
		});
	}
	if (newMaterialMaxElements < inMaxNewElements)
	{
		newMaterialMaxElements = inMaxNewElements;
		resizeElementBufferUtil(commandList, ResizeElementBufferParams{
			.buffer          = newMaterialBuffer,
			.srv             = newMaterialBufferSRV,
			.uav             = newMaterialBufferUAV,
			.bufferName      = L"Buffer_NewMaterialBuffer", // #wip: Rename new buffer later
			.oldBufferRename = L"Buffer_NewMaterialBuffer_MarkedForDeath",
			.viewStride      = sizeof(MaterialConstants),
			.maxElements     = newMaterialMaxElements,
		});
	}
}

void GPUScene::resizeBindlessTextures(RenderCommandList* commandList, uint32 maxElements)
{
	if (bindlessTextureHeap == nullptr
		|| bindlessTextureHeap->getCreateParams().numDescriptors < maxElements)
	{
		DescriptorHeap* oldHeap = bindlessTextureHeap.release();
		std::vector<UniquePtr<ShaderResourceView>> oldSRVs = std::move(bindlessSRVs);

		bindlessTextureHeap = UniquePtr<DescriptorHeap>(device->createDescriptorHeap(
			DescriptorHeapDesc{
				.type           = EDescriptorHeapType::SRV,
				.numDescriptors = maxElements,
				.flags          = EDescriptorHeapFlags::None,
				.nodeMask       = 0,
				.purpose        = EDescriptorHeapPurpose::Volatile,
			}
		));
		bindlessSRVs = std::vector<UniquePtr<ShaderResourceView>>(maxElements);

		if (oldHeap != nullptr)
		{
			const uint32 oldDescCount = oldHeap->getCreateParams().numDescriptors;
			device->copyDescriptors(oldDescCount, bindlessTextureHeap.get(), 0, oldHeap, 0);
			bindlessTextureHeap->internal_copyAllDescriptorIndicesFrom(oldHeap);

			CHECK(oldSRVs.size() == oldDescCount);
			for (size_t i = 0; i < oldDescCount; ++i)
			{
				ShaderResourceView* oldSRV = oldSRVs[i].release();
				if (oldSRV == nullptr) continue;
				bindlessSRVs[i] = UniquePtr<ShaderResourceView>(device->internal_cloneSRVWithDifferentHeap(oldSRV, bindlessTextureHeap.get()));
				commandList->enqueueDeferredDealloc(oldSRV);
			}
			commandList->enqueueDeferredDealloc(oldHeap);
		}
	}
}

void GPUScene::resizeNewBindlessTextures(RenderCommandList* commandList, uint32 maxElements)
{
	CHECK(maxElements > 0);
	if (newBindlessTextureHeap == nullptr
		|| newBindlessTextureHeap->getCreateParams().numDescriptors < maxElements)
	{
		DescriptorHeap* oldHeap = newBindlessTextureHeap.release();
		std::vector<UniquePtr<ShaderResourceView>> oldSRVs = std::move(newBindlessSRVs);

		newBindlessTextureHeap = UniquePtr<DescriptorHeap>(device->createDescriptorHeap(
			DescriptorHeapDesc{
				.type           = EDescriptorHeapType::SRV,
				.numDescriptors = maxElements,
				.flags          = EDescriptorHeapFlags::None,
				.nodeMask       = 0,
				.purpose        = EDescriptorHeapPurpose::Volatile,
			}
		));
		newBindlessSRVs = std::vector<UniquePtr<ShaderResourceView>>(maxElements);

		if (oldHeap != nullptr)
		{
			const uint32 oldDescCount = oldHeap->getCreateParams().numDescriptors;
			device->copyDescriptors(oldDescCount, newBindlessTextureHeap.get(), 0, oldHeap, 0);
			newBindlessTextureHeap->internal_copyAllDescriptorIndicesFrom(oldHeap);

			CHECK(oldSRVs.size() == oldDescCount);
			for (size_t i = 0; i < oldDescCount; ++i)
			{
				ShaderResourceView* oldSRV = oldSRVs[i].release();
				if (oldSRV == nullptr) continue;
				newBindlessSRVs[i] = UniquePtr<ShaderResourceView>(device->internal_cloneSRVWithDifferentHeap(oldSRV, newBindlessTextureHeap.get()));
				commandList->enqueueDeferredDealloc(oldSRV);
			}
			commandList->enqueueDeferredDealloc(oldHeap);
		}
	}
}

void GPUScene::resizeMaterialCommandBuffer(const FrameInfo& frameInfo, const SceneProxy* scene)
{
	resizeCommandBufferUtil(ResizeCommandBufferParams{
		.buffer      = materialCommandBuffer[frameInfo.frameIndex],
		.srv         = materialCommandSRV[frameInfo.frameIndex],
		.stride      = (uint32)sizeof(GPUSceneMaterialCommand),
		.count       = (uint32)scene->gpuSceneMaterialCommands.size(),
		.commandName = L"GPUSceneMaterialCommand",
		.frameIndex  = frameInfo.frameIndex,
	});
	resizeCommandBufferUtil(ResizeCommandBufferParams{
		.buffer      = newMaterialCommandBuffer[frameInfo.frameIndex],
		.srv         = newMaterialCommandSRV[frameInfo.frameIndex],
		.stride      = (uint32)sizeof(GPUSceneNewMaterialCommand),
		.count       = (uint32)scene->gpuSceneNewMaterialCommands.size(),
		.commandName = L"GPUSceneNewMaterialCommand",
		.frameIndex  = frameInfo.frameIndex,
	});
}

void GPUScene::executeMaterialCommands(RenderCommandList* commandList, const FrameInfo& frameInfo, const SceneProxy* scene)
{
	SCOPED_DRAW_EVENT(commandList, ExecuteGPUSceneMaterialCommands);

	std::vector<BufferBarrierAuto> barriersBefore = {
		{ EBarrierSync::COMPUTE_SHADING, EBarrierAccess::UNORDERED_ACCESS, materialConstantsBuffer.get() },
	};
	Buffer* buffers[] = {
		materialCommandBuffer.at(frameInfo.frameIndex),
	};
	for (size_t i = 0; i < _countof(buffers); ++i)
	{
		if (buffers[i] == nullptr) continue;
		barriersBefore.push_back({ EBarrierSync::COMPUTE_SHADING, EBarrierAccess::SHADER_RESOURCE, buffers[i] });
	}
	commandList->barrierAuto((uint32)barriersBefore.size(), barriersBefore.data(), 0, nullptr, 0, nullptr);

	// ---------------------------------------------------------------------
	// Evict materials. Simply reset SRVs.

	for (size_t i = 0; i < scene->gpuSceneEvictMaterialCommands.size(); ++i)
	{
		const GPUSceneEvictMaterialCommand& cmd = scene->gpuSceneEvictMaterialCommands[i];
		const uint32 itemIx = cmd.sceneItemIndex;
		bindlessSRVs[itemIx].reset();
	}

	// Deep copy to modify albedoTextureIndex... Wasteful, but don't wanna break constness for now.
	std::vector<GPUSceneMaterialCommand> materialCommands = scene->gpuSceneMaterialCommands;

	// Update albedo SRVs.
	{
		Texture* fallback = gTextureManager->getSystemTextureGrey2D()->getGPUResource().get();
		DescriptorHeap* albedoHeap = bindlessTextureHeap.get();

		for (size_t i = 0; i < materialCommands.size(); ++i)
		{
			Texture* albedo = scene->gpuSceneAlbedoTextures[i];
			if (albedo == nullptr) albedo = fallback;

			const uint32 itemIx = materialCommands[i].sceneItemIndex;

			ShaderResourceViewDesc srvDesc{
				.format              = albedo->getCreateParams().format,
				.viewDimension       = ESRVDimension::Texture2D,
				.texture2D           = Texture2DSRVDesc{
					.mostDetailedMip = 0,
					.mipLevels       = albedo->getCreateParams().mipLevels,
					.planeSlice      = 0,
					.minLODClamp     = 0.0f,
				}
			};
			auto albedoSRV = device->createSRV(albedo, albedoHeap, srvDesc);

			bindlessSRVs[itemIx] = UniquePtr<ShaderResourceView>(albedoSRV);
			materialCommands[i].materialData.albedoTextureIndex = albedoSRV->getDescriptorIndexInHeap();
		}
	}

	// ---------------------------------------------------------------------
	// Update material buffer.

	{
		uint32 requiredVolatiles = 0;
		requiredVolatiles += 1; // material buffer
		requiredVolatiles += 1; // command buffer
		materialPassDescriptor.resizeDescriptorHeap(frameInfo, requiredVolatiles);
	}

	auto materialBufferUAV = materialConstantsUAV.get();
	auto descriptorHeap = materialPassDescriptor.getDescriptorHeap(frameInfo);

	auto fn = [commandList, descriptorHeap, materialBufferUAV]<typename TCommandType>(
		const std::vector<TCommandType>& sceneCommands,
		Buffer*                          sceneCommandBuffer,
		ShaderResourceView*              sceneCommandSRV,
		ComputePipelineState*            pipelineState,
		const char*                      drawEventName)
	{
		const uint32 count = (uint32)sceneCommands.size();
		if (count > 0)
		{
			char eventString[128];
			sprintf_s(eventString, "%s (count=%u)", drawEventName, count);
			SCOPED_DRAW_EVENT_STRING(commandList, eventString);

			sceneCommandBuffer->singleWriteToGPU(
				commandList,
				(void*)sceneCommands.data(),
				(uint32)(sizeof(sceneCommands[0]) * count),
				0);

			BufferBarrierAuto cpuWriteBarrier{
				EBarrierSync::COMPUTE_SHADING, EBarrierAccess::SHADER_RESOURCE, sceneCommandBuffer
			};
			commandList->barrierAuto(1, &cpuWriteBarrier, 0, nullptr, 0, nullptr);

			ShaderParameterTable SPT{};
			SPT.pushConstant("pushConstants", count);
			SPT.rwStructuredBuffer("materialBuffer", materialBufferUAV);
			SPT.structuredBuffer("commandBuffer", sceneCommandSRV);

			commandList->setComputePipelineState(pipelineState);
			commandList->bindComputeShaderParameters(pipelineState, &SPT, descriptorHeap);
			commandList->dispatchCompute(count, 1, 1);

			// Needed if fn() is called multiple times for different types of commands.
			//GlobalBarrier globalBarrier{
			//	EBarrierSync::COMPUTE_SHADING, EBarrierSync::COMPUTE_SHADING,
			//	EBarrierAccess::UNORDERED_ACCESS, EBarrierAccess::UNORDERED_ACCESS,
			//};
			//commandList->barrier(0, nullptr, 0, nullptr, 1, &globalBarrier);
		}
	};

	fn(materialCommands, materialCommandBuffer.at(frameInfo.frameIndex),
		materialCommandSRV.at(frameInfo.frameIndex), materialPipelineState.get(),
		"GPUSceneUpdateMaterials");

	BufferBarrierAuto barriersAfter[] = {
		{ EBarrierSync::ALL_SHADING, EBarrierAccess::SHADER_RESOURCE, materialConstantsBuffer.get() },
	};
	commandList->barrierAuto(_countof(barriersAfter), barriersAfter, 0, nullptr, 0, nullptr);
}

void GPUScene::executeNewMaterialCommands(RenderCommandList* commandList, const FrameInfo& frameInfo, const SceneProxy* scene)
{
	SCOPED_DRAW_EVENT(commandList, ExecuteGPUSceneNewMaterialCommands);

	std::vector<BufferBarrierAuto> barriersBefore = {
		{ EBarrierSync::COMPUTE_SHADING, EBarrierAccess::UNORDERED_ACCESS, newMaterialBuffer.get() },
	};
	Buffer* buffers[] = {
		newMaterialCommandBuffer.at(frameInfo.frameIndex),
	};
	for (size_t i = 0; i < _countof(buffers); ++i)
	{
		if (buffers[i] == nullptr) continue;
		barriersBefore.push_back({ EBarrierSync::COMPUTE_SHADING, EBarrierAccess::SHADER_RESOURCE, buffers[i] });
	}
	commandList->barrierAuto((uint32)barriersBefore.size(), barriersBefore.data(), 0, nullptr, 0, nullptr);

	// ---------------------------------------------------------------------
	// Update bindless textures.

	// Precompute new max size of texture heap.
	// To do so, preallocate all texture indices before creating SRVs.
	WeakPtr<Texture> fallback = gTextureManager->getSystemTextureGrey2D()->getGPUResource();
	{
		uint32 texNumRef, texIndex;
		bindlessTextureIndexAllocator.queryAsset(fallback, &texNumRef, &texIndex);
		if (texNumRef == 0)
		{
			bindlessTextureIndexAllocator.getOrAllocAsset(fallback, &texNumRef, &texIndex);
		}
	}
	for (size_t i = 0; i < scene->gpuSceneNewMaterialCommands.size(); ++i)
	{
		const GPUSceneNewTexturesCommand& texturesCmd = scene->gpuSceneNewTexturesCommands[i];
		if (texturesCmd.albedo.lock() == nullptr) continue;

		uint32 texNumRef, texIndex;
		bindlessTextureIndexAllocator.getOrAllocAsset(texturesCmd.albedo, &texNumRef, &texIndex);
	}
	uint32 requiredMaxDescriptors = bindlessTextureIndexAllocator.getMaxValidIndex() + 1;
	if (requiredMaxDescriptors == 0) requiredMaxDescriptors = 1;
	resizeNewBindlessTextures(commandList, requiredMaxDescriptors);

	for (size_t i = 0; i < scene->gpuSceneNewMaterialCommands.size(); ++i)
	{
		GPUSceneNewMaterialCommand& materialCmd = scene->gpuSceneNewMaterialCommands[i]; // mutable vector so no const
		const GPUSceneNewTexturesCommand& texturesCmd = scene->gpuSceneNewTexturesCommands[i];

		WeakPtr<Texture> albedoTexture = texturesCmd.albedo;
		if (albedoTexture.lock() == nullptr) albedoTexture = fallback;

		// #wip: texIndex is not an index in descriptor heap. So convoluted :(
		uint32 texNumRef, texIndex;
		bindlessTextureIndexAllocator.queryAsset(albedoTexture, &texNumRef, &texIndex); // getOrAllocAsset() already above, safe to just query

		ShaderResourceView* srv = newBindlessSRVs[texIndex].get();
		// Due to precomputation with getOrAllocAsset(), numRef > 0 is possible when there's no srv. Just null check srv.
		if (srv == nullptr)
		{
			Texture* texture = albedoTexture.lock().get();

			ShaderResourceViewDesc srvDesc{
				.format              = texture->getCreateParams().format,
				.viewDimension       = ESRVDimension::Texture2D,
				.texture2D           = Texture2DSRVDesc{
					.mostDetailedMip = 0,
					.mipLevels       = texture->getCreateParams().mipLevels,
					.planeSlice      = 0,
					.minLODClamp     = 0.0f,
				}
			};
			srv = device->createSRV(texture, newBindlessTextureHeap.get(), srvDesc);
			newBindlessSRVs[texIndex] = UniquePtr<ShaderResourceView>(srv);
		}
		materialCmd.materialData.albedoTextureIndex = srv->getDescriptorIndexInHeap();
	}

	// #wip: Need to deallocate unused/destroyed textures from the texture heap.
	// It's not easy to track texture changes in material assets...
	// Rather than tracking all alloc/dealloc of textures maybe just sweep the allocator
	// and remove all SRVs whose corresponding weak ptr is null?

	// ---------------------------------------------------------------------
	// Update material buffer.

	{
		uint32 requiredVolatiles = 0;
		requiredVolatiles += 1; // material buffer
		requiredVolatiles += 1; // command buffer
		newMaterialPassDescriptor.resizeDescriptorHeap(frameInfo, requiredVolatiles);
	}

	auto materialBufferUAV = newMaterialBufferUAV.get();
	auto descriptorHeap = newMaterialPassDescriptor.getDescriptorHeap(frameInfo);

	auto fn = [commandList, descriptorHeap, materialBufferUAV]<typename TCommandType>(
		const std::vector<TCommandType>& sceneCommands,
		Buffer*                          sceneCommandBuffer,
		ShaderResourceView*              sceneCommandSRV,
		ComputePipelineState*            pipelineState,
		const char*                      drawEventName)
	{
		const uint32 count = (uint32)sceneCommands.size();
		if (count > 0)
		{
			char eventString[128];
			sprintf_s(eventString, "%s (count=%u)", drawEventName, count);
			SCOPED_DRAW_EVENT_STRING(commandList, eventString);

			sceneCommandBuffer->singleWriteToGPU(
				commandList,
				(void*)sceneCommands.data(),
				(uint32)(sizeof(sceneCommands[0]) * count),
				0);

			BufferBarrierAuto cpuWriteBarrier{
				EBarrierSync::COMPUTE_SHADING, EBarrierAccess::SHADER_RESOURCE, sceneCommandBuffer
			};
			commandList->barrierAuto(1, &cpuWriteBarrier, 0, nullptr, 0, nullptr);

			ShaderParameterTable SPT{};
			SPT.pushConstant("pushConstants", count);
			SPT.rwStructuredBuffer("materialBuffer", materialBufferUAV);
			SPT.structuredBuffer("commandBuffer", sceneCommandSRV);

			commandList->setComputePipelineState(pipelineState);
			commandList->bindComputeShaderParameters(pipelineState, &SPT, descriptorHeap);
			commandList->dispatchCompute(count, 1, 1);

			// Needed if fn() is called multiple times for different types of commands.
			//GlobalBarrier globalBarrier{
			//	EBarrierSync::COMPUTE_SHADING, EBarrierSync::COMPUTE_SHADING,
			//	EBarrierAccess::UNORDERED_ACCESS, EBarrierAccess::UNORDERED_ACCESS,
			//};
			//commandList->barrier(0, nullptr, 0, nullptr, 1, &globalBarrier);
		}
	};

	fn(scene->gpuSceneNewMaterialCommands, newMaterialCommandBuffer.at(frameInfo.frameIndex),
		newMaterialCommandSRV.at(frameInfo.frameIndex), materialPipelineState.get(),
		"GPUSceneUpdateNewMaterials");

	BufferBarrierAuto barriersAfter[] = {
		{ EBarrierSync::ALL_SHADING, EBarrierAccess::SHADER_RESOURCE, newMaterialBuffer.get() },
	};
	commandList->barrierAuto(_countof(barriersAfter), barriersAfter, 0, nullptr, 0, nullptr);
}

void GPUScene::resizeDrawcallBuffer(RenderCommandList* commandList, const SceneProxy* scene)
{
	const size_t numPermutations = GraphicsPipelineKeyDesc::numPipelineKeyDescs();
	const uint32 stride = sizeof(indirectDraw::StaticMeshDrawcall);
	const uint32 maxDrawcallCount = gpuSceneMaxElements;

	if (maxDrawcallCount == 0)
	{
		drawcallBufferSRV.reset();
		drawcallBufferUAV.reset();
		drawcallBuffer.reset();
	}
	else if (drawcallBuffer == nullptr
		|| drawcallBuffer->getCreateParams().sizeInBytes / stride < maxDrawcallCount
		|| drawcallBuffer->getCreateParams().sizeInBytes / stride > (maxDrawcallCount * 2))
	{
		if (drawcallBuffer != nullptr)
		{
			drawcallBuffer->setDebugName(L"Buffer_Drawcall_MarkedForDeath");
			commandList->enqueueDeferredDealloc(drawcallBuffer.release());
			commandList->enqueueDeferredDealloc(drawcallBufferSRV.release());
			commandList->enqueueDeferredDealloc(drawcallBufferUAV.release());
		}

		drawcallBuffer = UniquePtr<Buffer>(device->createBuffer(
			BufferCreateParams{
				.sizeInBytes = stride * maxDrawcallCount,
				.alignment   = 0,
				.accessFlags = EBufferAccessFlags::SRV | EBufferAccessFlags::UAV,
			}
		));
		drawcallBuffer->setDebugName(L"Buffer_Drawcall");

		uint64 bufferSize = drawcallBuffer->getCreateParams().sizeInBytes;
		CYLOG(LogGPUScene, Log, L"Resize Drawcall buffer: %llu bytes (%.3f MiB)",
			bufferSize, (double)bufferSize / (1024.0f * 1024.0f));
	
		ShaderResourceViewDesc srvDesc{
			.format                     = EPixelFormat::UNKNOWN,
			.viewDimension              = ESRVDimension::Buffer,
			.buffer = BufferSRVDesc{
				.firstElement           = 0,
				.numElements            = maxDrawcallCount,
				.structureByteStride    = stride,
				.flags                  = EBufferSRVFlags::None,
			},
		};
		drawcallBufferSRV = UniquePtr<ShaderResourceView>(
			device->createSRV(drawcallBuffer.get(), srvDesc));

		UnorderedAccessViewDesc uavDesc{
			.format                      = EPixelFormat::UNKNOWN,
			.viewDimension               = EUAVDimension::Buffer,
			.buffer = BufferUAVDesc{
				.firstElement            = 0,
				.numElements             = maxDrawcallCount,
				.structureByteStride     = stride,
				.counterOffsetInBytes    = 0,
				.flags                   = EBufferUAVFlags::None,
			},
		};
		drawcallBufferUAV = UniquePtr<UnorderedAccessView>(
			device->createUAV(drawcallBuffer.get(), uavDesc));
	}

	if (drawcallCounterBuffer == nullptr)
	{
		if (drawcallCounterBuffer != nullptr)
		{
			drawcallCounterBuffer->setDebugName(L"Buffer_DrawcallCounter_MarkedForDeath");
			commandList->enqueueDeferredDealloc(drawcallCounterBuffer.release());
			commandList->enqueueDeferredDealloc(drawcallCounterBufferUAV.release());
		}

		drawcallCounterBuffer = UniquePtr<Buffer>(device->createBuffer(
			BufferCreateParams{
				.sizeInBytes = sizeof(uint32) * numPermutations,
				.alignment   = 0,
				.accessFlags = EBufferAccessFlags::CPU_WRITE | EBufferAccessFlags::UAV,
			}
		));
		drawcallCounterBuffer->setDebugName(L"Buffer_DrawcallCounter");

		UnorderedAccessViewDesc uavDesc{
			.format                      = EPixelFormat::UNKNOWN,
			.viewDimension               = EUAVDimension::Buffer,
			.buffer = BufferUAVDesc{
				.firstElement            = 0,
				.numElements             = (uint32)numPermutations,
				.structureByteStride     = sizeof(uint32),
				.counterOffsetInBytes    = 0,
				.flags                   = EBufferUAVFlags::None,
			},
		};
		drawcallCounterBufferUAV = UniquePtr<UnorderedAccessView>(
			device->createUAV(drawcallCounterBuffer.get(), uavDesc));
	}

	if (drawcallOffsetBuffer == nullptr)
	{
		if (drawcallOffsetBuffer != nullptr)
		{
			drawcallOffsetBuffer->setDebugName(L"Buffer_DrawcallOffset_MarkedForDeath");
			commandList->enqueueDeferredDealloc(drawcallOffsetBuffer.release());
			commandList->enqueueDeferredDealloc(drawcallOffsetBufferSRV.release());
		}

		drawcallOffsetBuffer = UniquePtr<Buffer>(device->createBuffer(
			BufferCreateParams{
				.sizeInBytes = sizeof(uint32) * numPermutations,
				.alignment   = 0,
				.accessFlags = EBufferAccessFlags::CPU_WRITE | EBufferAccessFlags::SRV,
			}
		));
		drawcallOffsetBuffer->setDebugName(L"Buffer_DrawcallOffset");

		ShaderResourceViewDesc srvDesc{
			.format                     = EPixelFormat::UNKNOWN,
			.viewDimension              = ESRVDimension::Buffer,
			.buffer = BufferSRVDesc{
				.firstElement           = 0,
				.numElements            = (uint32)numPermutations,
				.structureByteStride    = sizeof(uint32),
				.flags                  = EBufferSRVFlags::None,
			},
		};
		drawcallOffsetBufferSRV = UniquePtr<ShaderResourceView>(
			device->createSRV(drawcallOffsetBuffer.get(), srvDesc));
	}
}

void GPUScene::resizeElementBufferUtil(RenderCommandList* commandList, const ResizeElementBufferParams& params)
{
	Buffer* oldBuffer = nullptr;
	if (params.buffer != nullptr)
	{
		oldBuffer = params.buffer.release();
		auto oldSRV = params.srv.release();
		auto oldUAV = params.uav.release();
		oldBuffer->setDebugName(params.oldBufferRename);
		commandList->enqueueDeferredDealloc(oldBuffer);
		commandList->enqueueDeferredDealloc(oldSRV);
		commandList->enqueueDeferredDealloc(oldUAV);
	}

	params.buffer = UniquePtr<Buffer>(device->createBuffer(
		BufferCreateParams{
			.sizeInBytes = params.viewStride * params.maxElements,
			.alignment   = 0,
			.accessFlags = EBufferAccessFlags::SRV | EBufferAccessFlags::UAV,
		}
	));
	params.buffer->setDebugName(params.bufferName);

	uint64 bufferSize = params.buffer->getCreateParams().sizeInBytes;
	CYLOG(LogGPUScene, Log, L"Resize %s: count=%u, %llu bytes (%.3f MiB)",
		params.bufferName, params.maxElements, bufferSize, (double)bufferSize / (1024.0f * 1024.0f));

	if (oldBuffer != nullptr)
	{
		BufferBarrierAuto barriers[] = {
			{ EBarrierSync::COPY, EBarrierAccess::COPY_SOURCE, oldBuffer },
			{ EBarrierSync::COPY, EBarrierAccess::COPY_DEST, params.buffer.get() },
		};
		commandList->barrierAuto(_countof(barriers), barriers, 0, nullptr, 0, nullptr);

		size_t oldSize = oldBuffer->getCreateParams().sizeInBytes;
		size_t newSize = params.buffer->getCreateParams().sizeInBytes;
		size_t copySize = std::min(oldSize, newSize);
		commandList->copyBufferRegion(oldBuffer, 0, copySize, params.buffer.get(), 0);
	}

	ShaderResourceViewDesc srvDesc{
		.format         = EPixelFormat::UNKNOWN,
		.viewDimension  = ESRVDimension::Buffer,
		.buffer         = BufferSRVDesc{
			.firstElement        = 0,
			.numElements         = params.maxElements,
			.structureByteStride = params.viewStride,
			.flags               = EBufferSRVFlags::None,
		}
	};
	params.srv = UniquePtr<ShaderResourceView>(device->createSRV(params.buffer.get(), srvDesc));
	
	UnorderedAccessViewDesc uavDesc{
		.format        = EPixelFormat::UNKNOWN,
		.viewDimension = EUAVDimension::Buffer,
		.buffer        = BufferUAVDesc{
			.firstElement         = 0,
			.numElements          = params.maxElements,
			.structureByteStride  = params.viewStride,
			.counterOffsetInBytes = 0,
			.flags                = EBufferUAVFlags::None,
		}
	};
	params.uav = UniquePtr<UnorderedAccessView>(device->createUAV(params.buffer.get(), uavDesc));
}

void GPUScene::resizeCommandBufferUtil(const ResizeCommandBufferParams& params)
{
	if (params.count == 0)
	{
		params.buffer.reset();
		params.srv.reset();
	}
	else if (params.buffer == nullptr
		|| (params.buffer->getCreateParams().sizeInBytes / (uint64)params.stride) < (uint64)params.count
		|| (params.buffer->getCreateParams().sizeInBytes / (uint64)params.stride) > (uint64)(params.count * 2))
	{
		params.buffer = UniquePtr<Buffer>(device->createBuffer(
			BufferCreateParams{
				.sizeInBytes = params.stride * params.count,
				.alignment   = 0,
				.accessFlags = EBufferAccessFlags::CPU_WRITE | EBufferAccessFlags::SRV
			}
		));

		wchar_t debugName[256];
		swprintf_s(debugName, L"Buffer_%s_%u", params.commandName, params.frameIndex);
		params.buffer->setDebugName(debugName);

		ShaderResourceViewDesc srvDesc{
			.format        = EPixelFormat::UNKNOWN,
			.viewDimension = ESRVDimension::Buffer,
			.buffer        = BufferSRVDesc{
				.firstElement        = 0,
				.numElements         = (uint32)params.count,
				.structureByteStride = (uint32)params.stride,
				.flags               = EBufferSRVFlags::None,
			}
		};
		params.srv = UniquePtr<ShaderResourceView>(device->createSRV(params.buffer.get(), srvDesc));
	}
}
