#include "path_tracing_wavefront_kernel.h"
#include "render/gpu_scene.h"
#include "world/scene_proxy.h"
#include "rhi/render_device.h"
#include "rhi/render_command.h"
#include "rhi/vertex_buffer_pool.h"
#include "rhi/hardware_raytracing.h"
#include "util/logging.h"

#define RANDOM_SEQUENCE_LENGTH    (64 * 64)
#define MAX_FRAMES_IN_FLIGHT      2
#define PATH_POOL_MAX_COUNT      (3840 * 2160)

DEFINE_LOG_CATEGORY_STATIC(LogPathTracingWavefrontKernel);

// Should match with the definition in wavefront_common.hlsl
struct RayPath
{
	vec3      positionWS;
	uint32    sobolSeed;
	vec3      directionWS;
	float     indexOfRefraction;
	vec3      modulation;
	uint32    pathLength;
	vec3      directLighting;
	uint32    _pad0;
	vec3      indirectLighting;
	uint32    _pad1;
};

namespace NewPath
{
	struct PassUniform
	{
		uint32   sobolSeeds0[RANDOM_SEQUENCE_LENGTH];
		uint32   sobolSeeds1[RANDOM_SEQUENCE_LENGTH];
		uint32   renderTargetWidth;
		uint32   renderTargetHeight;
	};
}

namespace IntersectClosest
{
	const uint32 kMaxRecursion = 2;
	const wchar_t* kHitGroupName = L"PathTracing_Wavefront_IntersectClosest_HitGroup";
	const char* kHitGroupCB = "g_hitGroupCB";

	struct PassUniform
	{
		uint32   renderTargetWidth;
		uint32   renderTargetHeight;
	};

	// Just to calculate size in bytes. Should match with RayPayload in the shader.
	struct RayPayload
	{
		float    surfaceNormal[3];
		float    roughness;
		float    albedo[3];
		float    hitTime;
		float    emission[3];
		uint32   objectID;
		float    metalMask;
		uint32   materialID;
		float    indexOfRefraction;
		uint32   _pad0;
		float    transmittance[3];
		uint32   _pad1;
	};

	// Just to calculate size in bytes. Should match with IntersectionAttributes in the shader.
	struct TriangleIntersectionAttributes
	{
		float    texcoord[2];
	};

	struct HitGroupPushConstants
	{
		uint32 objectID; // item index in gpu scene buffer
	};
	static_assert(sizeof(HitGroupPushConstants) % 4 == 0);
}

static StaticSamplerDesc getAlbedoSamplerDesc()
{
	return StaticSamplerDesc{
		.name             = "albedoSampler",
		.filter           = ETextureFilter::MIN_MAG_MIP_LINEAR,
		.addressU         = ETextureAddressMode::Wrap,
		.addressV         = ETextureAddressMode::Wrap,
		.addressW         = ETextureAddressMode::Wrap,
		.mipLODBias       = 0.0f,
		.maxAnisotropy    = 0,
		.comparisonFunc   = EComparisonFunc::Always,
		.borderColor      = EStaticBorderColor::TransparentBlack,
		.minLOD           = 0.0f,
		.maxLOD           = FLT_MAX,
		.shaderVisibility = EShaderVisibility::All,
	};
}

static StaticSamplerDesc getSkyboxSamplerDesc()
{
	return StaticSamplerDesc{
		.name             = "skyboxSampler",
		.filter           = ETextureFilter::MIN_MAG_LINEAR_MIP_POINT,
		.addressU         = ETextureAddressMode::Wrap,
		.addressV         = ETextureAddressMode::Wrap,
		.addressW         = ETextureAddressMode::Wrap,
		.mipLODBias       = 0.0f,
		.maxAnisotropy    = 0,
		.comparisonFunc   = EComparisonFunc::Always,
		.borderColor      = EStaticBorderColor::TransparentBlack,
		.minLOD           = 0.0f,
		.maxLOD           = 0.0f,
		.shaderVisibility = EShaderVisibility::All,
	};
}

static StaticSamplerDesc getLinearSamplerDesc()
{
	return StaticSamplerDesc{
		.name             = "linearSampler",
		.filter           = ETextureFilter::MIN_MAG_LINEAR_MIP_POINT,
		.addressU         = ETextureAddressMode::Clamp,
		.addressV         = ETextureAddressMode::Clamp,
		.addressW         = ETextureAddressMode::Clamp,
		.mipLODBias       = 0.0f,
		.maxAnisotropy    = 0,
		.comparisonFunc   = EComparisonFunc::Always,
		.borderColor      = EStaticBorderColor::TransparentBlack,
		.minLOD           = 0.0f,
		.maxLOD           = FLT_MAX,
		.shaderVisibility = EShaderVisibility::All,
	};
}

void PathTracingWavefrontKernel::initialize(RenderDevice* inDevice)
{
	device = inDevice;

	sobolSeedRng.init(0, 64 * 64);

	initializePipelines();
	initializeResources();
}

PathTracingWavefrontKernel::PassOutput PathTracingWavefrontKernel::executeKernel(RenderCommandList* commandList, const FrameInfo& frameInfo, const PassInput& passInput)
{
	executeNewPathKernel(commandList, frameInfo, passInput);
	executeIntersectClosestKernel(commandList, frameInfo, passInput);
	executeDebugVisualization(commandList, frameInfo, passInput);

	return PathTracingWavefrontKernel::PassOutput{
		.bDebugOutput = true, // #wip: Temp always debug output
	};
}

void PathTracingWavefrontKernel::initializePipelines()
{
	// logicKernelPipeline
	{
		// #wip: logicKernelPipeline
	}

	// newPathKernelPipeline
	{
		newPathPassDescriptor.initialize(L"PathTracing_Wavefront_NewPath", MAX_FRAMES_IN_FLIGHT, sizeof(NewPath::PassUniform));

		ShaderStage* shader = device->createShader(EShaderStage::COMPUTE_SHADER, "PathTracing_Wavefront_NewPathCS");
		shader->declarePushConstants();
		shader->loadFromFile(L"pathtracing/wavefront_new_path.hlsl", "mainCS");

		newPathKernelPipeline = UniquePtr<ComputePipelineState>(device->createComputePipelineState(
			ComputePipelineDesc{ .cs = shader, .nodeMask = 0, }
		));

		delete shader;
	}

	// prepareIntersectClosestPipeline
	{
		CommandSignatureDesc commandSignatureDesc{
			.argumentDescs = { IndirectArgumentDesc{ .type = EIndirectArgumentType::DISPATCH_RAYS, }, },
			.nodeMask = 0,
		};
		// Pass null instead of RTPSO because root signature won't be changed by indirect commands.
		prepareIntersectClosestCommandSignature = UniquePtr<CommandSignature>(device->createCommandSignature(commandSignatureDesc, (RaytracingPipelineStateObject*)nullptr));
		prepareIntersectClosestCommandGenerator = UniquePtr<IndirectCommandGenerator>(device->createIndirectCommandGenerator(commandSignatureDesc, 1));
		prepareIntersectClosestCommandBuffer = UniquePtr<Buffer>(device->createBuffer(
			BufferCreateParams{
				.sizeInBytes = prepareIntersectClosestCommandGenerator->getCommandByteStride(),
				.alignment   = 0,
				.accessFlags = EBufferAccessFlags::CPU_WRITE | EBufferAccessFlags::UAV,
			}
		));
		prepareIntersectClosestCommandBufferUAV = UniquePtr<UnorderedAccessView>(device->createUAV(prepareIntersectClosestCommandBuffer.get(),
			UnorderedAccessViewDesc{
				.format        = EPixelFormat::UNKNOWN,
				.viewDimension = EUAVDimension::Buffer,
				.buffer        = BufferUAVDesc{
					.firstElement         = 0,
					.numElements          = 1,
					.structureByteStride  = prepareIntersectClosestCommandGenerator->getCommandByteStride(),
					.counterOffsetInBytes = 0,
					.flags                = EBufferUAVFlags::None,
				},
			}
		));

		prepareIntersectClosestPassDescriptor.initialize(L"PathTracing_Wavefront_PrepareIntersectClosest", MAX_FRAMES_IN_FLIGHT, 0);
		intersectClosestTotalHitGroupShaderRecord.resize(MAX_FRAMES_IN_FLIGHT, 0);
		intersectClosestHitGroupShaderTable.initialize(MAX_FRAMES_IN_FLIGHT);

		ShaderStage* shader = device->createShader(EShaderStage::COMPUTE_SHADER, "PathTracing_Wavefront_PrepareIntersectClosestCS");
		shader->declarePushConstants();
		shader->loadFromFile(L"pathtracing/wavefront_prepare_intersect_closest.hlsl", "mainCS");
		prepareIntersectClosestPipeline = UniquePtr<ComputePipelineState>(device->createComputePipelineState(
			ComputePipelineDesc{ .cs = shader, .nodeMask = 0, }
		));

		delete shader;
	}

	// intersectClosestKernelPipeline
	{
		intersectClosestPassDescriptor.initialize(L"PathTracing_Wavefront_IntersectClosest", MAX_FRAMES_IN_FLIGHT, sizeof(IntersectClosest::PassUniform));

		const wchar_t* kKernelFilepath = L"pathtracing/wavefront_intersect_closest.hlsl";

		// Shaders
		ShaderStage* raygenShader = device->createShader(EShaderStage::RT_RAYGEN_SHADER, "PathTracing_Wavefront_IntersectClosest_Raygen");
		ShaderStage* closestHitShader = device->createShader(EShaderStage::RT_CLOSESTHIT_SHADER, "PathTracing_Wavefront_IntersectClosest_ClosestHit");
		ShaderStage* missShader = device->createShader(EShaderStage::RT_MISS_SHADER, "PathTracing_Wavefront_IntersectClosest_Miss");
		raygenShader->declarePushConstants();
		closestHitShader->declarePushConstants({ {IntersectClosest::kHitGroupCB, 1} });
		missShader->declarePushConstants();
		raygenShader->loadFromFile(kKernelFilepath, "MainRaygen");
		closestHitShader->loadFromFile(kKernelFilepath, "MainClosestHit");
		missShader->loadFromFile(kKernelFilepath, "MainMiss");

		// Pipeline
		std::vector<StaticSamplerDesc> staticSamplers = {
			getAlbedoSamplerDesc(),
			getSkyboxSamplerDesc(),
			getLinearSamplerDesc(),
		};
		RaytracingPipelineStateObjectDesc pipelineDesc{
			.hitGroupName                 = IntersectClosest::kHitGroupName,
			.hitGroupType                 = ERaytracingHitGroupType::Triangles,
			.raygenShader                 = raygenShader,
			.anyHitShader                 = nullptr,
			.closestHitShader             = closestHitShader,
			.missShader                   = missShader,
			.raygenLocalParameters        = {},
			.anyHitLocalParameters        = {},
			.closestHitLocalParameters    = { IntersectClosest::kHitGroupCB },
			.missLocalParameters          = {},
			.maxPayloadSizeInBytes        = sizeof(IntersectClosest::RayPayload),
			.maxAttributeSizeInBytes      = sizeof(IntersectClosest::TriangleIntersectionAttributes),
			.maxTraceRecursionDepth       = IntersectClosest::kMaxRecursion,
			.staticSamplers               = std::move(staticSamplers),
		};
		intersectClosestPipeline = UniquePtr<RaytracingPipelineStateObject>(device->createRaytracingPipelineStateObject(pipelineDesc));

		// Raygen shader table
		{
			const uint32 numShaderRecords = 1;
			auto table = device->createRaytracingShaderTable(
				intersectClosestPipeline.get(), numShaderRecords, 0, L"Wavefront_IntersectClosest_RayGenShaderTable");
			table->uploadRecord(0, raygenShader, nullptr, 0);

			intersectClosestRaygenShaderTable = UniquePtr<RaytracingShaderTable>(table);
		}
		// Miss shader table
		{
			const uint32 numShaderRecords = 1;
			auto table = device->createRaytracingShaderTable(
				intersectClosestPipeline.get(), numShaderRecords, 0, L"Wavefront_IntersectClosest_MissShaderTable");
			table->uploadRecord(0, missShader, nullptr, 0);

			intersectClosestMissShaderTable = UniquePtr<RaytracingShaderTable>(table);
		}
		// Hit group shader table is created in executeIntersectClosestKernel().
		// ...

		// Cleanup shaders
		delete raygenShader;
		delete closestHitShader;
		delete missShader;
	}

	{
		// #wip: materialKernelPipeline
	}

	// prepareDebugPipeline
	{
		prepareDebugPassDescriptor.initialize(L"PathTracing_Wavefront_Debug", MAX_FRAMES_IN_FLIGHT, 0);

		ShaderStage* shader = device->createShader(EShaderStage::COMPUTE_SHADER, "PathTracing_Wavefront_DebugCS");
		shader->declarePushConstants();
		shader->loadFromFile(L"pathtracing/wavefront_debug.hlsl", "prepareDispatchCS");

		prepareDebugPipeline = UniquePtr<ComputePipelineState>(device->createComputePipelineState(
			ComputePipelineDesc{ .cs = shader, .nodeMask = 0, }
		));

		delete shader;
	}
	// debugPipelines
	for (uint32 i = 0; i < 2; ++i)
	{
		const uint32 poolType = i + 1;

		wchar_t wDebugName[256];
		swprintf_s(wDebugName, L"PathTracing_Wavefront_Debug_%u", poolType);

		debugPassDescriptors[i].initialize(wDebugName, MAX_FRAMES_IN_FLIGHT, 0);

		char debugName[256];
		sprintf_s(debugName, "PathTracing_Wavefront_DebugCS_%u", poolType);
		std::wstring POOL_TYPE = L"PATH_POOL_TYPE=" + std::to_wstring(poolType);

		ShaderStage* shader = device->createShader(EShaderStage::COMPUTE_SHADER, debugName);
		shader->declarePushConstants();
		shader->loadFromFile(L"pathtracing/wavefront_debug.hlsl", "mainCS", { POOL_TYPE });

		debugPipelines[i] = UniquePtr<ComputePipelineState>(device->createComputePipelineState(
			ComputePipelineDesc{ .cs = shader, .nodeMask = 0, }
		));

		debugDispatchHelpers[i].initialize(device);

		delete shader;
	}
}

void PathTracingWavefrontKernel::initializeResources()
{
	initializePathPoolResources(&pathPool, PATH_POOL_MAX_COUNT, L"PathPool", L"PathPoolCounter");
	initializePathPoolResources(&nextPathPool, PATH_POOL_MAX_COUNT, L"NextPathPool", L"NextPathPoolCounter");
	initializePathPoolResources(&escapedPathPool, PATH_POOL_MAX_COUNT, L"EscapedPathPool", L"EscapedPathPoolCounter");
}

void PathTracingWavefrontKernel::initializePathPoolResources(
	PathPoolResources* resources, uint32 maxPathCount,
	const wchar_t* bufferDebugName, const wchar_t* counterBufferDebugName)
{
	resources->buffer = UniquePtr<Buffer>(device->createBuffer(
		BufferCreateParams{
			.sizeInBytes = sizeof(RayPath) * maxPathCount,
			.alignment   = 0,
			.accessFlags = EBufferAccessFlags::UAV,
		}
	));
	resources->buffer->setDebugName(bufferDebugName);
	resources->bufferSRV = UniquePtr<ShaderResourceView>(device->createSRV(
		resources->buffer.get(),
		ShaderResourceViewDesc{
			.format        = EPixelFormat::UNKNOWN,
			.viewDimension = ESRVDimension::Buffer,
			.buffer        = BufferSRVDesc{
				.firstElement        = 0,
				.numElements         = maxPathCount,
				.structureByteStride = sizeof(RayPath),
				.flags               = EBufferSRVFlags::None,
			}
		}
	));
	resources->bufferUAV = UniquePtr<UnorderedAccessView>(device->createUAV(
		resources->buffer.get(),
		UnorderedAccessViewDesc{
			.format        = EPixelFormat::UNKNOWN,
			.viewDimension = EUAVDimension::Buffer,
			.buffer        = BufferUAVDesc{
				.firstElement         = 0,
				.numElements          = maxPathCount,
				.structureByteStride  = sizeof(RayPath),
				.counterOffsetInBytes = 0,
				.flags                = EBufferUAVFlags::None,
			},
		}
	));

	resources->counterBuffer = UniquePtr<Buffer>(device->createBuffer(
		BufferCreateParams{
			.sizeInBytes = sizeof(uint32) * 4u,
			.alignment   = 0,
			.accessFlags = EBufferAccessFlags::CPU_WRITE | EBufferAccessFlags::UAV,
		}
	));
	resources->counterBuffer->setDebugName(counterBufferDebugName);
	resources->counterBufferSRV = UniquePtr<ShaderResourceView>(device->createSRV(
		resources->counterBuffer.get(),
		ShaderResourceViewDesc{
			.format        = EPixelFormat::UNKNOWN,
			.viewDimension = ESRVDimension::Buffer,
			.buffer        = BufferSRVDesc{
				.firstElement        = 0,
				.numElements         = 4,
				.structureByteStride = sizeof(uint32),
				.flags               = EBufferSRVFlags::None,
			}
		}
	));
	resources->counterBufferUAV = UniquePtr<UnorderedAccessView>(device->createUAV(
		resources->counterBuffer.get(),
		UnorderedAccessViewDesc{
			.format        = EPixelFormat::UNKNOWN,
			.viewDimension = EUAVDimension::Buffer,
			.buffer        = BufferUAVDesc{
				.firstElement         = 0,
				.numElements          = 4,
				.structureByteStride  = sizeof(uint32),
				.counterOffsetInBytes = 0,
				.flags                = EBufferUAVFlags::None,
			},
		}
	));
}

void PathTracingWavefrontKernel::executeNewPathKernel(RenderCommandList* commandList, const FrameInfo& frameInfo, const PassInput& passInput)
{
	SCOPED_DRAW_EVENT(commandList, NewPathKernel);

	const uint32 currFrame = frameInfo.frameID % 2;
	const uint32 prevFrame = (frameInfo.frameID + 1) % 2;

	if (passInput.randomSeed > 0)
	{
		sobolSeedRng.resetSeed(passInput.randomSeed);
	}

	ConstantBufferView* uniformCBV = newPathPassDescriptor.getUniformCBV(currFrame);

	{
		auto uboData = new NewPath::PassUniform; // too big for stack, do heap alloc

		for (uint32 i = 0; i < RANDOM_SEQUENCE_LENGTH; ++i)
		{
			uboData->sobolSeeds0[i] = sobolSeedRng.get();
			uboData->sobolSeeds1[i] = sobolSeedRng.get();
		}
		uboData->renderTargetWidth = passInput.renderTargetWidth;
		uboData->renderTargetHeight = passInput.renderTargetHeight;

		uniformCBV->writeToGPU(commandList, uboData, sizeof(NewPath::PassUniform));
		delete uboData;
	}

	uint32 zeroValues[] = { 0u, 0u, 0u, 0u };
	pathPool.counterBuffer->singleWriteToGPU(commandList, zeroValues, sizeof(zeroValues), 0);

	BufferBarrierAuto bufferBarriers[] = {
		{ EBarrierSync::COMPUTE_SHADING, EBarrierAccess::UNORDERED_ACCESS, pathPool.buffer.get() },
		{ EBarrierSync::COMPUTE_SHADING, EBarrierAccess::UNORDERED_ACCESS, pathPool.counterBuffer.get() },
	};
	commandList->barrierAuto(_countof(bufferBarriers), bufferBarriers, 0, nullptr, 0, nullptr);

	ShaderParameterTable SPT{};
	SPT.constantBuffer("sceneUniform", passInput.sceneUniformBuffer);
	SPT.constantBuffer("passUniform", uniformCBV);
	SPT.rwStructuredBuffer("rwPathPoolBuffer", pathPool.bufferUAV.get());
	SPT.rwStructuredBuffer("rwPathPoolCounterBuffer", pathPool.counterBufferUAV.get());

	DescriptorHeap* volatileHeap = newPathPassDescriptor.resizeDescriptorHeap(currFrame, SPT.totalDescriptors());
	ComputePipelineState* pipelineState = newPathKernelPipeline.get();

	commandList->setComputePipelineState(pipelineState);
	commandList->bindComputeShaderParameters(pipelineState, &SPT, volatileHeap);

	uint32 dispatchX = (passInput.renderTargetWidth + 7) / 8;
	uint32 dispatchY = (passInput.renderTargetHeight + 7) / 8;
	commandList->dispatchCompute(dispatchX, dispatchY, 1);
}

void PathTracingWavefrontKernel::executeIntersectClosestKernel(RenderCommandList* commandList, const FrameInfo& frameInfo, const PassInput& passInput)
{
	SCOPED_DRAW_EVENT(commandList, IntersectClosestKernel);

	const uint32 currFrame = frameInfo.frameID % 2;
	const uint32 prevFrame = (frameInfo.frameID + 1) % 2;

	if (passInput.scene->bRebuildGPUScene || intersectClosestHitGroupShaderTable[currFrame] == nullptr)
	{
		const uint32 totalRecords = passInput.scene->totalMeshSectionsLOD0;
		intersectClosestTotalHitGroupShaderRecord[currFrame] = totalRecords;

		struct RootArguments
		{
			IntersectClosest::HitGroupPushConstants pushConstants;
		};

		intersectClosestHitGroupShaderTable[currFrame] = UniquePtr<RaytracingShaderTable>(
			device->createRaytracingShaderTable(
				intersectClosestPipeline.get(), totalRecords, sizeof(RootArguments), L"PathTracing_Wavefront_IntersectClosest_HitGroupShaderTable"));

		for (uint32 i = 0; i < totalRecords; ++i)
		{
			RootArguments rootArguments{
				.pushConstants = IntersectClosest::HitGroupPushConstants{ .objectID = i }
			};

			intersectClosestHitGroupShaderTable[currFrame]->uploadRecord(i, IntersectClosest::kHitGroupName, &rootArguments, sizeof(rootArguments));
		}

		CYLOG(LogPathTracingWavefrontKernel, Log, L"Resize hit group shader table [%u]: %u records", currFrame, totalRecords);
	}

	{
		SCOPED_DRAW_EVENT(commandList, PrepareIndirectDispatch);

		DispatchRaysDesc dispatchDesc{
			.raygenShaderTable = intersectClosestRaygenShaderTable.get(),
			.missShaderTable   = intersectClosestMissShaderTable.get(),
			.hitGroupTable     = intersectClosestHitGroupShaderTable.at(currFrame),
			.width             = 1, // Will be modified by prepareIntersectClosestPipeline.
			.height            = 1,
			.depth             = 1,
		};
		prepareIntersectClosestCommandGenerator->beginCommand(0);
		prepareIntersectClosestCommandGenerator->writeDispatchRaysArguments(dispatchDesc);
		prepareIntersectClosestCommandGenerator->endCommand();
		prepareIntersectClosestCommandGenerator->copyToBuffer(commandList, 1, prepareIntersectClosestCommandBuffer.get(), 0);

		BufferBarrierAuto bufferBarriers[] = {
			{ EBarrierSync::COMPUTE_SHADING, EBarrierAccess::UNORDERED_ACCESS, pathPool.counterBuffer.get() },
			{ EBarrierSync::COMPUTE_SHADING, EBarrierAccess::UNORDERED_ACCESS, prepareIntersectClosestCommandBuffer.get() },
		};
		commandList->barrierAuto(_countof(bufferBarriers), bufferBarriers, 0, nullptr, 0, nullptr);

		ShaderParameterTable SPT{};
		SPT.rwBuffer("rwPathPoolCounterBuffer", pathPool.counterBufferUAV.get());
		SPT.rwBuffer("rwDispatchCommandBuffer", prepareIntersectClosestCommandBufferUAV.get());

		uint32 requiredVolatiles = SPT.totalDescriptors();
		DescriptorHeap* volatileHeap = prepareIntersectClosestPassDescriptor.resizeDescriptorHeap(currFrame, requiredVolatiles);

		commandList->setComputePipelineState(prepareIntersectClosestPipeline.get());
		commandList->bindComputeShaderParameters(prepareIntersectClosestPipeline.get(), &SPT, volatileHeap);

		commandList->dispatchCompute(1, 1, 1);

		GlobalBarrier globalBarrier = {
			EBarrierSync::COMPUTE_SHADING, EBarrierSync::COMPUTE_SHADING,
			EBarrierAccess::UNORDERED_ACCESS, EBarrierAccess::UNORDERED_ACCESS,
		};
		commandList->barrier(0, nullptr, 0, nullptr, 1, &globalBarrier);
	}

	{
		SCOPED_DRAW_EVENT(commandList, IntersectClosest);

		ConstantBufferView* uniformCBV = intersectClosestPassDescriptor.getUniformCBV(currFrame);
		IntersectClosest::PassUniform passUniform{
			.renderTargetWidth = passInput.renderTargetWidth,
			.renderTargetHeight = passInput.renderTargetHeight,
		};
		uniformCBV->writeToGPU(commandList, &passUniform, sizeof(passUniform));

		uint32 zeroValues[] = { 0u, 0u, 0u, 0u };
		nextPathPool.counterBuffer->singleWriteToGPU(commandList, zeroValues, sizeof(zeroValues), 0);
		escapedPathPool.counterBuffer->singleWriteToGPU(commandList, zeroValues, sizeof(zeroValues), 0);

		BufferBarrierAuto bufferBarriers[] = {
			{ EBarrierSync::RAYTRACING, EBarrierAccess::SHADER_RESOURCE, pathPool.buffer.get() },
			{ EBarrierSync::RAYTRACING, EBarrierAccess::SHADER_RESOURCE, pathPool.counterBuffer.get() },
			{ EBarrierSync::RAYTRACING, EBarrierAccess::UNORDERED_ACCESS, nextPathPool.buffer.get() },
			{ EBarrierSync::RAYTRACING, EBarrierAccess::UNORDERED_ACCESS, nextPathPool.counterBuffer.get() },
			{ EBarrierSync::RAYTRACING, EBarrierAccess::UNORDERED_ACCESS, escapedPathPool.buffer.get() },
			{ EBarrierSync::RAYTRACING, EBarrierAccess::UNORDERED_ACCESS, escapedPathPool.counterBuffer.get() },
		};
		commandList->barrierAuto(_countof(bufferBarriers), bufferBarriers, 0, nullptr, 0, nullptr);

		auto gpuSceneDesc = passInput.gpuScene->queryMaterialDescriptors();

		ShaderParameterTable SPT{};
		// Common resources
		SPT.constantBuffer("sceneUniform", passInput.sceneUniformBuffer);
		SPT.constantBuffer("passUniform", uniformCBV);
		SPT.accelerationStructure("rtScene", passInput.raytracingScene->getSRV());
		SPT.byteAddressBuffer("gIndexBuffer", gIndexBufferPool->getByteAddressBufferView());
		SPT.byteAddressBuffer("gVertexBuffer", gVertexBufferPool->getByteAddressBufferView());
		SPT.structuredBuffer("gpuSceneBuffer", passInput.gpuScene->getGPUSceneBufferSRV());
		SPT.structuredBuffer("transformBuffer", passInput.gpuScene->getTransformBufferSRV());
		SPT.structuredBuffer("materialBuffer", gpuSceneDesc.materialBufferSRV);
		SPT.texture("skyboxTexture", passInput.skyboxSRV);
		SPT.texture("sceneDepthTexture", passInput.sceneDepthSRV);
		// Path pool resources
		SPT.structuredBuffer("pathPoolBuffer", pathPool.bufferSRV.get());
		SPT.structuredBuffer("pathPoolCounterBuffer", pathPool.counterBufferSRV.get());
		SPT.rwStructuredBuffer("rwNextPathPoolBuffer", nextPathPool.bufferUAV.get());
		SPT.rwStructuredBuffer("rwNextPathPoolCounterBuffer", nextPathPool.counterBufferUAV.get());
		SPT.rwStructuredBuffer("rwEscapedPathPoolBuffer", escapedPathPool.bufferUAV.get());
		SPT.rwStructuredBuffer("rwEscapedPathPoolCounterBuffer", escapedPathPool.counterBufferUAV.get());
		// Bindless
		SPT.texture("bindlessTextures", gpuSceneDesc.srvHeap, 0, gpuSceneDesc.srvCount);

		// Resize volatile heaps if needed.
		uint32 requiredVolatiles = SPT.totalDescriptors();
		DescriptorHeap* volatileHeap = intersectClosestPassDescriptor.resizeDescriptorHeap(currFrame, requiredVolatiles);

		commandList->setRaytracingPipelineState(intersectClosestPipeline.get());
		commandList->bindRaytracingShaderParameters(intersectClosestPipeline.get(), &SPT, volatileHeap);

		commandList->executeIndirect(prepareIntersectClosestCommandSignature.get(), 1, prepareIntersectClosestCommandBuffer.get(), 0);

		GlobalBarrier globalBarrier = {
			EBarrierSync::EXECUTE_INDIRECT, EBarrierSync::COMPUTE_SHADING,
			EBarrierAccess::INDIRECT_ARGUMENT, EBarrierAccess::UNORDERED_ACCESS
		};
		commandList->barrier(0, nullptr, 0, nullptr, 1, &globalBarrier);
	}
}

void PathTracingWavefrontKernel::executeDebugVisualization(RenderCommandList* commandList, const FrameInfo& frameInfo, const PassInput& passInput)
{
	SCOPED_DRAW_EVENT(commandList, DebugVisualization);

	const uint32 currFrame = frameInfo.frameID % 2;
	const uint32 prevFrame = (frameInfo.frameID + 1) % 2;

	auto outTexture = passInput.sceneColorTexture;
	auto outTextureUAV = passInput.sceneColorUAV;

	// Barriers at once
	{
		BufferBarrierAuto bufferBarriers[] = {
			{ EBarrierSync::COMPUTE_SHADING, EBarrierAccess::SHADER_RESOURCE, escapedPathPool.buffer.get() },
			{ EBarrierSync::COMPUTE_SHADING, EBarrierAccess::SHADER_RESOURCE, escapedPathPool.counterBuffer.get() },
			{ EBarrierSync::COMPUTE_SHADING, EBarrierAccess::SHADER_RESOURCE, nextPathPool.buffer.get() },
			{ EBarrierSync::COMPUTE_SHADING, EBarrierAccess::SHADER_RESOURCE, nextPathPool.counterBuffer.get() },
			{ EBarrierSync::COMPUTE_SHADING, EBarrierAccess::UNORDERED_ACCESS, debugDispatchHelpers[0].getCommandBuffer() },
			{ EBarrierSync::COMPUTE_SHADING, EBarrierAccess::UNORDERED_ACCESS, debugDispatchHelpers[1].getCommandBuffer() },
		};
		TextureBarrierAuto textureBarriers[] = {
			TextureBarrierAuto::toUnorderedAccess(outTexture, EBarrierSync::COMPUTE_SHADING),
		};
		commandList->barrierAuto(_countof(bufferBarriers), bufferBarriers, _countof(textureBarriers), textureBarriers, 0, nullptr);
	}

	// Prepare indirect dispatch
	{
		DescriptorIndexTracker tracker{};

		ShaderParameterTable SPT{};
		SPT.structuredBuffer("pathPoolCounterBuffer", escapedPathPool.counterBufferSRV.get());
		SPT.rwStructuredBuffer("rwDispatchCommandBuffer", debugDispatchHelpers[0].getCommandBufferUAV());

		const uint32 requiredDescriptors = 2 * SPT.totalDescriptors(); // dispatch twice, so (* 2)
		DescriptorHeap* volatileHeap = prepareDebugPassDescriptor.resizeDescriptorHeap(currFrame, requiredDescriptors);
		ComputePipelineState* pipelineState = prepareDebugPipeline.get();

		commandList->setComputePipelineState(pipelineState);

		commandList->bindComputeShaderParameters(pipelineState, &SPT, volatileHeap, &tracker);
		commandList->dispatchCompute(1, 1, 1);

		SPT = ShaderParameterTable{};
		SPT.structuredBuffer("pathPoolCounterBuffer", nextPathPool.counterBufferSRV.get());
		SPT.rwStructuredBuffer("rwDispatchCommandBuffer", debugDispatchHelpers[1].getCommandBufferUAV());

		commandList->bindComputeShaderParameters(pipelineState, &SPT, volatileHeap, &tracker);
		commandList->dispatchCompute(1, 1, 1);

		GlobalBarrier globalBarrier = {
			EBarrierSync::COMPUTE_SHADING, EBarrierSync::COMPUTE_SHADING,
			EBarrierAccess::UNORDERED_ACCESS, EBarrierAccess::UNORDERED_ACCESS,
		};
		commandList->barrierAuto(0, nullptr, 0, nullptr, 1, &globalBarrier);
	}

	for (uint32 i = 0; i < 2; ++i)
	{
		const auto& pool = (i == 0) ? escapedPathPool : nextPathPool;

		ShaderParameterTable SPT{};
		SPT.structuredBuffer("pathPoolBuffer", pool.bufferSRV.get());
		SPT.structuredBuffer("pathPoolCounterBuffer", pool.counterBufferSRV.get());
		SPT.rwTexture("rwColorTexture", outTextureUAV);

		DescriptorHeap* volatileHeap = debugPassDescriptors[i].resizeDescriptorHeap(currFrame, SPT.totalDescriptors());
		ComputePipelineState* pipelineState = debugPipelines[i].get();

		commandList->setComputePipelineState(pipelineState);
		commandList->bindComputeShaderParameters(pipelineState, &SPT, volatileHeap);
		
		debugDispatchHelpers[i].dispatchIndirect(commandList);

		GlobalBarrier globalBarrier = {
			EBarrierSync::COMPUTE_SHADING, EBarrierSync::COMPUTE_SHADING,
			EBarrierAccess::UNORDERED_ACCESS, EBarrierAccess::UNORDERED_ACCESS,
		};
		commandList->barrierAuto(0, nullptr, 0, nullptr, 1, &globalBarrier);
	}
}
