#include "path_tracing_wavefront_kernel.h"
#include "render/gpu_scene.h"
#include "render/util/clear_resource_pass.h"
#include "render/util/indirect_dispatch_helper.h"
#include "world/scene_proxy.h"
#include "rhi/render_device.h"
#include "rhi/render_command.h"
#include "rhi/vertex_buffer_pool.h"
#include "rhi/hardware_raytracing.h"
#include "util/logging.h"

#define RANDOM_SEQUENCE_LENGTH           (64 * 64)
#define MAX_FRAMES_IN_FLIGHT             2
// Path length 1 : (camera origin -> surface A)
// Path length 2 : (camera origin -> surface A -> surface B) or (camera origin -> surface A -> light source X)
// Path length 3 : (camera origin -> surface A -> surface B -> surface C) or (camera origin -> surface A -> surface B -> lihgt source Y) or ...
#define WAVEFRONT_MAX_PATH_LENGTH        6
#define MAX_SAMPLES_PER_PIXEL            16
#define EXECUTE_INDIRECT_RAYS_PER_FRAME  (24 * MAX_SAMPLES_PER_PIXEL)

// #todo-wavefront: Rather slow due to stream compaction cost? So InterlockedAdd was not the bottleneck?
#define EXTENSION_PATH_STREAM_COMPACTION 0

DEFINE_LOG_CATEGORY_STATIC(LogPathTracingWavefrontKernel);

namespace Common
{
	// Should match with the definition in wavefront_common.hlsl
	struct RayPath
	{
		vec3      positionWS;
		uint32    pathLength;
		vec3      directionWS;
		float     indexOfRefraction;
		vec3      modulation;
		uint32    imageCoordLinearIndex;
	};

	// #todo-wavefront: Must optimize struct sizes. (3840 * 2160 * 80 byte) = 632.81 MiB !!!
	// Should match with the definition in wavefront_common.hlsl
	struct SurfaceHitInfo
	{
		vec3   positionWS;
		uint32 materialBufferOffset;
		vec2   encodedNormalLS; // Octahedral encoded
		vec2   encodedTangentLS; // Octahedral encoded
		vec2   texcoord;
		uint32 transformIndex;
		uint32 imageCoordLinearIndex;
		vec3   inRayDir;
		uint32 currentPathLength;
		vec3   modulation;
		float  inIoR;
	};

	struct SurfaceHitInfo_SoA0
	{
		vec3   positionWS;
		float  inIoR;
	};
	struct SurfaceHitInfo_SoA1
	{
		uint32 materialBufferOffset;
		uint32 transformIndex;
		uint32 imageCoordLinearIndex;
		uint32 pathLength;
	};
	struct SurfaceHitInfo_SoA2
	{
		vec2   encodedNormalLS;
		vec2   encodedTangentLS;
	};
	struct SurfaceHitInfo_SoA3
	{
		vec2   texcoord;
		vec2   encodedInRayDir; // Direction of the ray that was used for tracing the surface hit point.
	};
	struct SurfaceHitInfo_SoA4
	{
		vec3   modulation;
		float  _pad0;
	};

	struct ExtensionRayPath
	{
		vec3   positionWS;
		uint32 imageCoordLinearIndex;
		vec3   surfaceNormalWS;
		uint32 pathLength;
		vec3   modulation;
		float  _pad0;
	};
}

namespace NewPath
{
	struct PassUniform
	{
		uint32   renderTargetWidth;
		uint32   renderTargetHeight;
	};
}

namespace IntersectClosest
{
	const uint32 kMaxRecursion = 1;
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
		vec3     surfaceNormal;
		float    hitTime;
		vec4     surfaceTangent;
		vec2     texcoord;
		uint32   objectID;
		uint32   materialID;
		uint32   materialBufferOffset;
		uint32   transformIndex;
		uint32   _pad0[2];
	};

	// Just to calculate size in bytes. Should match with IntersectionAttributes in the shader.
	struct TriangleIntersectionAttributes
	{
		vec2     texcoord;
	};

	struct HitGroupPushConstants
	{
		uint32 objectID; // item index in gpu scene buffer
	};
	static_assert(sizeof(HitGroupPushConstants) % 4 == 0);
}

namespace EvalMaterial
{
	struct PassUniform
	{
		float    randFloats0[RANDOM_SEQUENCE_LENGTH];
		float    randFloats1[RANDOM_SEQUENCE_LENGTH];
		uint32   renderTargetWidth;
		uint32   renderTargetHeight;
	};
}

namespace ExtensionRay
{
	const uint32 kMaxRecursion = 1;
	const wchar_t* kHitGroupName = L"PathTracing_Wavefront_ExtensionRay_HitGroup";
	const char* kHitGroupCB = "g_hitGroupCB";

	struct PassUniform
	{
		uint32   renderTargetWidth;
		uint32   renderTargetHeight;
	};

	// Just to calculate size in bytes. Should match with RayPayload in the shader.
	struct RayPayload
	{
		float    hitTime;
		uint32   objectID;
	};

	// Just to calculate size in bytes. Should match with IntersectionAttributes in the shader.
	struct TriangleIntersectionAttributes
	{
		vec2     texcoord;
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

static uint32 clampSPP(int32 spp) { return (uint32)std::clamp(spp, 1, MAX_SAMPLES_PER_PIXEL); }

PathTracingWavefrontKernel::PathPoolResources::~PathPoolResources()
{
	for (uint32 i = 0; i < arrayLength; ++i)
	{
		delete bufferSRVs[i];
		delete bufferUAVs[i];
		delete buffers[i];
		delete counterBufferSRVs[i];
		delete counterBufferUAVs[i];
		delete counterBuffers[i];
	}
}

void PathTracingWavefrontKernel::initialize(RenderDevice* inDevice)
{
	device = inDevice;

	sobolSeedRng.init(0, 64 * 64);

	initializePipelines();
}

PathTracingWavefrontKernel::PassOutput PathTracingWavefrontKernel::executeKernel(RenderCommandList* commandList, const FrameInfo& frameInfo, const PassInput& passInput)
{
	resizePathPools(commandList, passInput.renderTargetWidth * passInput.renderTargetHeight);
	resizeLightingBuffers(commandList, passInput.renderTargetWidth, passInput.renderTargetHeight);

	currentPathPoolIndex = 0;
	nextPathPoolIndex = 1;

	resetWavefrontResources(commandList, frameInfo, passInput);

	for (uint32 sppIndex = 0; sppIndex < (uint32)passInput.samplesPerPixel; ++sppIndex)
	{
		SCOPED_DRAW_EVENT(commandList, SppIteration);

		resetWavefrontCounters(commandList, frameInfo, passInput);

		// Generate new paths and put them to the path pool.
		executeNewPathKernel(commandList, frameInfo, passInput, sppIndex);

		for (uint32 wavefrontDepth = 0; wavefrontDepth < WAVEFRONT_MAX_PATH_LENGTH; ++wavefrontDepth)
		{
			SCOPED_DRAW_EVENT(commandList, Iteration);

			// Perform raytracing to find intersections and put the paths into escaped path pool or next path pool.
			executeIntersectClosestKernel(commandList, frameInfo, passInput, wavefrontDepth, sppIndex);

			// On the intersection points, evaluate materials to generate new rays.
			executeEvalMaterialKernel(commandList, frameInfo, passInput, wavefrontDepth, sppIndex);

			// Perform raytracing to find visible lights and accumulate lighting.
			executeExtensionRayKernel(commandList, frameInfo, passInput, wavefrontDepth, sppIndex);

			currentPathPoolIndex = (currentPathPoolIndex == 0) ? 1 : 0;
			nextPathPoolIndex = (nextPathPoolIndex == 0) ? 1 : 0;
		}
	}

	// Write final lighting buffers to raytracingTextures.
	executeResolveKernel(commandList, frameInfo, passInput);

	// #todo-wavefront: GUI for debugMode?
	// Directly write debug data to sceneColorTexture. Subsequent reconstruction passes are skipped.
	const uint32 debugMode = 0; // 0, 1 or 2. If 1, also set WAVEFRONT_MAX_PATH_LENGTH to 1.
	if (debugMode != 0)
	{
		executeDebugVisualization(commandList, frameInfo, passInput, debugMode);
	}

	return PathTracingWavefrontKernel::PassOutput{
		.bDebugOutput = (debugMode != 0),
	};
}

void PathTracingWavefrontKernel::initializePipelines()
{
#if WAVEFRONT_SOA
	std::wstring DEFINE_WAVEFRONT_SOA = L"WAVEFRONT_SOA=1";
#else
	std::wstring DEFINE_WAVEFRONT_SOA = L"WAVEFRONT_SOA=0";
#endif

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

	// intersectClosestKernelPipeline
	{
		intersectClosestPassDescriptor.initialize(L"PathTracing_Wavefront_IntersectClosest", MAX_FRAMES_IN_FLIGHT, sizeof(IntersectClosest::PassUniform));
		
		intersectClosestTotalHitGroupShaderRecord.resize(MAX_FRAMES_IN_FLIGHT, 0);
		intersectClosestHitGroupShaderTable.initialize(MAX_FRAMES_IN_FLIGHT);

		const wchar_t* kKernelFilepath = L"pathtracing/wavefront_intersect_closest.hlsl";

		// Shaders
		ShaderStage* raygenShader = device->createShader(EShaderStage::RT_RAYGEN_SHADER, "PathTracing_Wavefront_IntersectClosest_Raygen");
		ShaderStage* closestHitShader = device->createShader(EShaderStage::RT_CLOSESTHIT_SHADER, "PathTracing_Wavefront_IntersectClosest_ClosestHit");
		ShaderStage* missShader = device->createShader(EShaderStage::RT_MISS_SHADER, "PathTracing_Wavefront_IntersectClosest_Miss");
		raygenShader->declarePushConstants();
		closestHitShader->declarePushConstants({ {IntersectClosest::kHitGroupCB, 1} });
		missShader->declarePushConstants();
		raygenShader->loadFromFile(kKernelFilepath, "MainRaygen", { DEFINE_WAVEFRONT_SOA });
		closestHitShader->loadFromFile(kKernelFilepath, "MainClosestHit", { DEFINE_WAVEFRONT_SOA });
		missShader->loadFromFile(kKernelFilepath, "MainMiss", { DEFINE_WAVEFRONT_SOA });

		// Pipeline
		std::vector<StaticSamplerDesc> staticSamplers = { getSkyboxSamplerDesc() };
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

	// evalMaterialKernelPipeline
	for (uint32 i = 0; i < (uint32)EMaterialId::kLast; ++i)
	{
		const uint32 materialID = (uint32)EMaterialId::kFirst + i;
		const std::wstring EVAL_MATERIAL_ID = L"EVAL_MATERIAL_ID=" + std::to_wstring(materialID);
#if EXTENSION_PATH_STREAM_COMPACTION
		const std::wstring STREAM_COMPACTION = L"EXTENSION_PATH_STREAM_COMPACTION=1";
#else
		const std::wstring STREAM_COMPACTION = L"EXTENSION_PATH_STREAM_COMPACTION=0";
#endif

		// Share the first CBV for all material IDs.
		const uint32 cbvSize = (i == 0) ? sizeof(EvalMaterial::PassUniform) : 0;
		evalMaterialPassDescriptors[i].initialize(L"PathTracing_Wavefront_EvalMaterial", MAX_FRAMES_IN_FLIGHT, cbvSize);

		ShaderStage* shader = device->createShader(EShaderStage::COMPUTE_SHADER, "PathTracing_Wavefront_EvalMaterialCS");
		shader->declarePushConstants({ {"pushConstants", 1} });
		shader->loadFromFile(L"pathtracing/wavefront_eval_material.hlsl", "mainCS", { EVAL_MATERIAL_ID, STREAM_COMPACTION, DEFINE_WAVEFRONT_SOA });

		std::vector<StaticSamplerDesc> staticSamplers = { getAlbedoSamplerDesc() };
		evalMaterialKernelPipelines[i] = UniquePtr<ComputePipelineState>(device->createComputePipelineState(
			ComputePipelineDesc{ .cs = shader, .nodeMask = 0, .staticSamplers = std::move(staticSamplers) }
		));

		delete shader;
	}

	// extensionRayKernelPipeline
	{
		extensionRayPassDescriptor.initialize(L"PathTracing_Wavefront_ExtensionRay", MAX_FRAMES_IN_FLIGHT, sizeof(ExtensionRay::PassUniform));

		extensionRayTotalHitGroupShaderRecord.resize(MAX_FRAMES_IN_FLIGHT, 0);
		extensionRayHitGroupShaderTable.initialize(MAX_FRAMES_IN_FLIGHT);

		const wchar_t* kKernelFilepath = L"pathtracing/wavefront_extension_ray.hlsl";

		// Shaders
		ShaderStage* raygenShader = device->createShader(EShaderStage::RT_RAYGEN_SHADER, "PathTracing_Wavefront_ExtensionRay_Raygen");
		ShaderStage* closestHitShader = device->createShader(EShaderStage::RT_CLOSESTHIT_SHADER, "PathTracing_Wavefront_ExtensionRay_ClosestHit");
		ShaderStage* missShader = device->createShader(EShaderStage::RT_MISS_SHADER, "PathTracing_Wavefront_ExtensionRay_Miss");
		raygenShader->declarePushConstants();
		closestHitShader->declarePushConstants({ {ExtensionRay::kHitGroupCB, 1} });
		missShader->declarePushConstants();
		raygenShader->loadFromFile(kKernelFilepath, "MainRaygen");
		closestHitShader->loadFromFile(kKernelFilepath, "MainClosestHit");
		missShader->loadFromFile(kKernelFilepath, "MainMiss");

		// Pipeline
		RaytracingPipelineStateObjectDesc pipelineDesc{
			.hitGroupName                 = ExtensionRay::kHitGroupName,
			.hitGroupType                 = ERaytracingHitGroupType::Triangles,
			.raygenShader                 = raygenShader,
			.anyHitShader                 = nullptr,
			.closestHitShader             = closestHitShader,
			.missShader                   = missShader,
			.raygenLocalParameters        = {},
			.anyHitLocalParameters        = {},
			.closestHitLocalParameters    = { ExtensionRay::kHitGroupCB },
			.missLocalParameters          = {},
			.maxPayloadSizeInBytes        = sizeof(ExtensionRay::RayPayload),
			.maxAttributeSizeInBytes      = sizeof(ExtensionRay::TriangleIntersectionAttributes),
			.maxTraceRecursionDepth       = ExtensionRay::kMaxRecursion,
			.staticSamplers               = {},
		};
		extensionRayPipeline = UniquePtr<RaytracingPipelineStateObject>(device->createRaytracingPipelineStateObject(pipelineDesc));

		// Raygen shader table
		{
			const uint32 numShaderRecords = 1;
			auto table = device->createRaytracingShaderTable(
				extensionRayPipeline.get(), numShaderRecords, 0, L"Wavefront_ExtensionRay_RayGenShaderTable");
			table->uploadRecord(0, raygenShader, nullptr, 0);

			extensionRayRaygenShaderTable = UniquePtr<RaytracingShaderTable>(table);
		}
		// Miss shader table
		{
			const uint32 numShaderRecords = 1;
			auto table = device->createRaytracingShaderTable(
				extensionRayPipeline.get(), numShaderRecords, 0, L"Wavefront_ExtensionRay_MissShaderTable");
			table->uploadRecord(0, missShader, nullptr, 0);

			extensionRayMissShaderTable = UniquePtr<RaytracingShaderTable>(table);
		}
		// Hit group shader table is created in executeExtensionRayKernel().
		// ...

		// Cleanup shaders
		delete raygenShader;
		delete closestHitShader;
		delete missShader;
	}

	// resolvePipeline
	{
		resolvePassDescriptor.initialize(L"PathTracing_Wavefront_Resolve", MAX_FRAMES_IN_FLIGHT, 0);

		ShaderStage* shader = device->createShader(EShaderStage::COMPUTE_SHADER, "PathTracing_Wavefront_Resolve");
		shader->declarePushConstants({ {"pushConstants", 3} });
		shader->loadFromFile(L"pathtracing/wavefront_resolve.hlsl", "mainCS");

		resolvePipeline = UniquePtr<ComputePipelineState>(device->createComputePipelineState(
			ComputePipelineDesc{ .cs = shader, .nodeMask = 0, }
		));

		delete shader;
	}

	// prepareIndirectRaysPipeline
	{
		CommandSignatureDesc commandSignatureDesc{
			.argumentDescs = { IndirectArgumentDesc{ .type = EIndirectArgumentType::DISPATCH_RAYS, }, },
			.nodeMask = 0,
		};
		// Pass null instead of RTPSO because root signature won't be changed by indirect commands.
		prepareIndirectRaysCommandSignature = UniquePtr<CommandSignature>(device->createCommandSignature(commandSignatureDesc, (RaytracingPipelineStateObject*)nullptr));
		prepareIndirectRaysCommandGenerator = UniquePtr<IndirectCommandGenerator>(device->createIndirectCommandGenerator(commandSignatureDesc, EXECUTE_INDIRECT_RAYS_PER_FRAME));
		prepareIndirectRaysCommandBuffer = UniquePtr<Buffer>(device->createBuffer(
			BufferCreateParams{
				.sizeInBytes = prepareIndirectRaysCommandGenerator->getCommandByteStride() * EXECUTE_INDIRECT_RAYS_PER_FRAME,
				.alignment   = 0,
				.accessFlags = EBufferAccessFlags::CPU_WRITE | EBufferAccessFlags::UAV,
			}
		));
		prepareIndirectRaysCommandBufferUAV = UniquePtr<UnorderedAccessView>(device->createUAV(prepareIndirectRaysCommandBuffer.get(),
			UnorderedAccessViewDesc{
				.format        = EPixelFormat::UNKNOWN,
				.viewDimension = EUAVDimension::Buffer,
				.buffer        = BufferUAVDesc{
					.firstElement         = 0,
					.numElements          = EXECUTE_INDIRECT_RAYS_PER_FRAME,
					.structureByteStride  = prepareIndirectRaysCommandGenerator->getCommandByteStride(),
					.counterOffsetInBytes = 0,
					.flags                = EBufferUAVFlags::None,
				},
			}
		));

		prepareIndirectRaysPassDescriptor.initialize(L"PathTracing_Wavefront_PrepareIndirectRays", MAX_FRAMES_IN_FLIGHT, 0);

		ShaderStage* shader = device->createShader(EShaderStage::COMPUTE_SHADER, "PathTracing_Wavefront_PrepareIndirectRaysCS");
		shader->declarePushConstants({{ "pushConstants", 1 }});
		shader->loadFromFile(L"pathtracing/wavefront_prepare_indirect_rays.hlsl", "mainCS");
		prepareIndirectRaysPipeline = UniquePtr<ComputePipelineState>(device->createComputePipelineState(
			ComputePipelineDesc{ .cs = shader, .nodeMask = 0, }
		));

		delete shader;
	}

	// streamCompactionPipeline
	{
		streamCompactionPassDescriptor.initialize(L"PathTracing_Wavefront_StreamCompaction", MAX_FRAMES_IN_FLIGHT, 0);

		ShaderStage* shader = device->createShader(EShaderStage::COMPUTE_SHADER, "PathTracing_Wavefront_StreamCompactionCS");
		shader->declarePushConstants({{ "pushConstants", 2 }});
		shader->loadFromFile(L"pathtracing/wavefront_stream_compaction.hlsl", "mainCS");

		streamCompactionPipeline = UniquePtr<ComputePipelineState>(device->createComputePipelineState(
			ComputePipelineDesc{ .cs = shader, .nodeMask = 0, }
		));

		delete shader;
	}

	// debugPipelines
	for (uint32 i = 0; i < 2; ++i)
	{
		const uint32 debugMode = i + 1;

		std::wstring descHeapName = L"PathTracing_Wavefront_Debug_" + std::to_wstring(debugMode);
		std::string shaderName = "PathTracing_Wavefront_DebugCS_" + std::to_string(debugMode);
		std::wstring DEBUG_MODE = L"DEBUG_MODE=" + std::to_wstring(debugMode);

		debugPassDescriptors[i].initialize(descHeapName.c_str(), MAX_FRAMES_IN_FLIGHT, 0);

		ShaderStage* shader = device->createShader(EShaderStage::COMPUTE_SHADER, shaderName.c_str());
		shader->declarePushConstants({ {"pushConstants", 2} });
		shader->loadFromFile(L"pathtracing/wavefront_debug.hlsl", "mainCS", { DEBUG_MODE });

		debugPipelines[i] = UniquePtr<ComputePipelineState>(device->createComputePipelineState(
			ComputePipelineDesc{ .cs = shader, .nodeMask = 0, }
		));

		delete shader;
	}
}

void PathTracingWavefrontKernel::resizePathPools(RenderCommandList* commandList, uint32 maxPathCount)
{
	resizePathPoolResources(commandList, &pathPools, sizeof(Common::RayPath), 2, maxPathCount, L"PathPool", L"PathPoolCounter");
#if WAVEFRONT_SOA
	resizePathPoolResources(commandList, &evalMaterialPools_SoA0, sizeof(Common::SurfaceHitInfo_SoA0), (uint32)EMaterialId::kLast, maxPathCount, L"EvalMaterialPool_SoA0", L"EvalMaterialPoolCounter_SoA0");
	resizePathPoolResources(commandList, &evalMaterialPools_SoA1, sizeof(Common::SurfaceHitInfo_SoA1), (uint32)EMaterialId::kLast, maxPathCount, L"EvalMaterialPool_SoA1", L"EvalMaterialPoolCounter_SoA1");
	resizePathPoolResources(commandList, &evalMaterialPools_SoA2, sizeof(Common::SurfaceHitInfo_SoA2), (uint32)EMaterialId::kLast, maxPathCount, L"EvalMaterialPool_SoA2", L"EvalMaterialPoolCounter_SoA2");
	resizePathPoolResources(commandList, &evalMaterialPools_SoA3, sizeof(Common::SurfaceHitInfo_SoA3), (uint32)EMaterialId::kLast, maxPathCount, L"EvalMaterialPool_SoA3", L"EvalMaterialPoolCounter_SoA3");
	resizePathPoolResources(commandList, &evalMaterialPools_SoA4, sizeof(Common::SurfaceHitInfo_SoA4), (uint32)EMaterialId::kLast, maxPathCount, L"EvalMaterialPool_SoA4", L"EvalMaterialPoolCounter_SoA4");
#else
	resizePathPoolResources(commandList, &evalMaterialPools, sizeof(Common::SurfaceHitInfo), (uint32)EMaterialId::kLast, maxPathCount, L"EvalMaterialPool", L"EvalMaterialPoolCounter");
#endif
#if EXTENSION_PATH_STREAM_COMPACTION
	resizePathPoolResources(commandList, &extensionPathPools, sizeof(Common::ExtensionRayPath), 2, maxPathCount, L"ExtensionPathPool", L"ExtensionPathPoolCounter");
#else
	resizePathPoolResources(commandList, &extensionPathPools, sizeof(Common::ExtensionRayPath), 1, maxPathCount, L"ExtensionPathPool", L"ExtensionPathPoolCounter");
#endif
}

void PathTracingWavefrontKernel::resizePathPoolResources(
	RenderCommandList* commandList,
	PathPoolResources* resources, uint32 itemSize, uint32 arrayLength, uint32 maxPathCount,
	const wchar_t* bufferDebugName, const wchar_t* counterBufferDebugName)
{
	CHECK(arrayLength > 0);

	if (resources->itemSize == itemSize && resources->arrayLength == arrayLength && resources->maxPathCount == maxPathCount)
	{
		return;
	}

	for (uint32 i = 0; i < resources->arrayLength ; ++i)
	{
		commandList->enqueueDeferredDealloc(resources->buffers[i]);
		commandList->enqueueDeferredDealloc(resources->bufferSRVs[i]);
		commandList->enqueueDeferredDealloc(resources->bufferUAVs[i]);
		commandList->enqueueDeferredDealloc(resources->counterBuffers[i]);
		commandList->enqueueDeferredDealloc(resources->counterBufferSRVs[i]);
		commandList->enqueueDeferredDealloc(resources->counterBufferUAVs[i]);
	}

	// #todo-wavefront: At least I don't need to create counter buffers per material type?
	resources->itemSize = itemSize;
	resources->arrayLength = arrayLength;
	resources->maxPathCount = maxPathCount;
	resources->buffers.resize(arrayLength, nullptr);
	resources->bufferSRVs.resize(arrayLength, nullptr);
	resources->bufferUAVs.resize(arrayLength, nullptr);
	resources->counterBuffers.resize(arrayLength, nullptr);
	resources->counterBufferSRVs.resize(arrayLength, nullptr);
	resources->counterBufferUAVs.resize(arrayLength, nullptr);

	// Create buffers and view descs first
	const ShaderResourceViewDesc invalidSrvDesc = { EPixelFormat::UNKNOWN, ESRVDimension::Unknown, { .buffer = {} } };
	const UnorderedAccessViewDesc invalidUavDesc = { EPixelFormat::UNKNOWN, EUAVDimension::Unknown, { .buffer = {} } };
	std::vector<ShaderResourceViewDesc> bufferSRVDescs(arrayLength, invalidSrvDesc);
	std::vector<UnorderedAccessViewDesc> bufferUAVDescs(arrayLength, invalidUavDesc);
	std::vector<ShaderResourceViewDesc> counterBufferSRVDescs(arrayLength, invalidSrvDesc);
	std::vector<UnorderedAccessViewDesc> counterBufferUAVDescs(arrayLength, invalidUavDesc);
	for (uint32 i = 0; i < arrayLength; ++i)
	{
		resources->buffers[i] = device->createBuffer(
			BufferCreateParams{
				.sizeInBytes = itemSize * maxPathCount,
				.alignment   = 0,
				.accessFlags = EBufferAccessFlags::UAV,
			}
		);
		if (arrayLength == 1)
		{
			resources->buffers[i]->setDebugName(bufferDebugName);
		}
		else
		{
			wchar_t newDebugName[256];
			swprintf_s(newDebugName, L"%s_%u", bufferDebugName, i);
			resources->buffers[i]->setDebugName(newDebugName);
		}

		bufferSRVDescs[i] = ShaderResourceViewDesc{
			.format        = EPixelFormat::UNKNOWN,
			.viewDimension = ESRVDimension::Buffer,
			.buffer        = BufferSRVDesc{
				.firstElement        = 0,
				.numElements         = maxPathCount,
				.structureByteStride = itemSize,
				.flags               = EBufferSRVFlags::None,
			}
		};
		bufferUAVDescs[i] = UnorderedAccessViewDesc{
			.format        = EPixelFormat::UNKNOWN,
			.viewDimension = EUAVDimension::Buffer,
			.buffer        = BufferUAVDesc{
				.firstElement         = 0,
				.numElements          = maxPathCount,
				.structureByteStride  = itemSize,
				.counterOffsetInBytes = 0,
				.flags                = EBufferUAVFlags::None,
			},
		};

		resources->counterBuffers[i] = device->createBuffer(
			BufferCreateParams{
				.sizeInBytes = sizeof(uint32) * 4u,
				.alignment   = 0,
				.accessFlags = EBufferAccessFlags::CPU_WRITE | EBufferAccessFlags::UAV,
			}
		);
		if (arrayLength == 1)
		{
			resources->counterBuffers[i]->setDebugName(counterBufferDebugName);
		}
		else
		{
			wchar_t newDebugName[256];
			swprintf_s(newDebugName, L"%s_%u", counterBufferDebugName, i);
			resources->counterBuffers[i]->setDebugName(newDebugName);
		}

		counterBufferSRVDescs[i] = ShaderResourceViewDesc{
			.format        = EPixelFormat::UNKNOWN,
			.viewDimension = ESRVDimension::Buffer,
			.buffer        = BufferSRVDesc{
				.firstElement        = 0,
				.numElements         = 4,
				.structureByteStride = sizeof(uint32),
				.flags               = EBufferSRVFlags::None,
			}
		};
		counterBufferUAVDescs[i] = UnorderedAccessViewDesc{
			.format        = EPixelFormat::UNKNOWN,
			.viewDimension = EUAVDimension::Buffer,
			.buffer        = BufferUAVDesc{
				.firstElement         = 0,
				.numElements          = 4,
				.structureByteStride  = sizeof(uint32),
				.counterOffsetInBytes = 0,
				.flags                = EBufferUAVFlags::None,
			},
		};
	}

	// Create views
	device->createSRVArray(arrayLength, resources->bufferSRVs.data(), (GPUResource**)resources->buffers.data(), bufferSRVDescs.data());
	device->createUAVArray(arrayLength, resources->bufferUAVs.data(), (GPUResource**)resources->buffers.data(), bufferUAVDescs.data());
	device->createSRVArray(arrayLength, resources->counterBufferSRVs.data(), (GPUResource**)resources->counterBuffers.data(), counterBufferSRVDescs.data());
	device->createUAVArray(arrayLength, resources->counterBufferUAVs.data(), (GPUResource**)resources->counterBuffers.data(), counterBufferUAVDescs.data());
}

void PathTracingWavefrontKernel::resizeLightingBuffers(RenderCommandList* commandList, uint32 width, uint32 height)
{
	const uint32 requiredSize = sizeof(float) * 4 * width * height;
	for (uint32 i = 0; i < 2; ++i)
	{
		if (lightingBuffers[i] == nullptr || lightingBuffers[i]->getCreateParams().sizeInBytes != requiredSize)
		{
			commandList->enqueueDeferredDealloc(lightingBuffers[i].release(), true);
			commandList->enqueueDeferredDealloc(lightingBufferSRVs[i].release(), true);
			commandList->enqueueDeferredDealloc(lightingBufferUAVs[i].release(), true);

			BufferCreateParams createParams{
				.sizeInBytes = requiredSize,
				.alignment   = 0,
				.accessFlags = EBufferAccessFlags::SRV | EBufferAccessFlags::UAV,
			};
			lightingBuffers[i] = UniquePtr<Buffer>(device->createBuffer(createParams));

			std::wstring debugName = L"Wavefront_LightingBuffer_" + std::to_wstring(i);
			lightingBuffers[i]->setDebugName(debugName.c_str());

			ShaderResourceViewDesc srvDesc{
				.format        = EPixelFormat::UNKNOWN,
				.viewDimension = ESRVDimension::Buffer,
				.buffer        = BufferSRVDesc{
					.firstElement        = 0,
					.numElements         = width * height,
					.structureByteStride = sizeof(float) * 4,
					.flags               = EBufferSRVFlags::None,
				}
			};
			lightingBufferSRVs[i] = UniquePtr<ShaderResourceView>(device->createSRV(lightingBuffers[i].get(), srvDesc));

			UnorderedAccessViewDesc uavDesc{
				.format        = EPixelFormat::UNKNOWN,
				.viewDimension = EUAVDimension::Buffer,
				.buffer        = BufferUAVDesc{
					.firstElement         = 0,
					.numElements          = width * height,
					.structureByteStride  = sizeof(float) * 4,
					.counterOffsetInBytes = 0,
					.flags                = EBufferUAVFlags::None,
				},
			};
			lightingBufferUAVs[i] = UniquePtr<UnorderedAccessView>(device->createUAV(lightingBuffers[i].get(), uavDesc));
		}
	}
}

void PathTracingWavefrontKernel::resetWavefrontResources(RenderCommandList* commandList, const FrameInfo& frameInfo, const PassInput& passInput)
{
	SCOPED_DRAW_EVENT(commandList, ResetWavefrontResources);

	// PrepareIndirectRays
	{
		uint32 requiredVolatiles = 0;
		requiredVolatiles += 1; // pushConstants
		requiredVolatiles += 1; // rwPathPoolCounterBuffer
		requiredVolatiles += 1; // rwDispatchCommandBuffer

		requiredVolatiles *= EXECUTE_INDIRECT_RAYS_PER_FRAME;
		prepareIndirectRaysPassDescriptor.resizeDescriptorHeap(frameInfo, requiredVolatiles);
		prepareIndirectRaysTracker.reset();

		numIndirectRaysInvocations = 0;
	}

	// Lighting buffers
	{
		passInput.clearResourcePass->enqueueClear(lightingBuffers[0].get(), lightingBufferUAVs[0].get(), ClearResourcePass::float4ClearValue(0, 0, 0, 0));
		passInput.clearResourcePass->enqueueClear(lightingBuffers[1].get(), lightingBufferUAVs[1].get(), ClearResourcePass::float4ClearValue(0, 0, 0, 0));
		passInput.clearResourcePass->executeClears(commandList, frameInfo);
	}

	// DescriptorIndexTracker
	newPathPassDescriptorTracker.reset();
	intersectClosestPassDescriptorTracker.reset();
	for (uint32 i = 0; i < _countof(evalMaterialPassDescriptorTrackers); ++i)
	{
		evalMaterialPassDescriptorTrackers[i].reset();
	}
	extensionRayPassDescriptorTracker.reset();
	streamCompactionPassDescriptorTracker.reset();
}

void PathTracingWavefrontKernel::resetWavefrontCounters(RenderCommandList* commandList, const FrameInfo& frameInfo, const PassInput& passInput)
{
	SCOPED_DRAW_EVENT(commandList, ResetWavefrontCounters);

	const auto counterClearValue = ClearResourcePass::uint4ClearValue(0, 0, 0, 0);
	passInput.clearResourcePass->enqueueClear(pathPools.counterBuffers.at(currentPathPoolIndex), pathPools.counterBufferUAVs.at(currentPathPoolIndex), counterClearValue);
	passInput.clearResourcePass->enqueueClear(pathPools.counterBuffers.at(nextPathPoolIndex), pathPools.counterBufferUAVs.at(nextPathPoolIndex), counterClearValue);
	for (uint32 i = 0; i < extensionPathPools.arrayLength; ++i)
	{
		passInput.clearResourcePass->enqueueClear(extensionPathPools.counterBuffers.at(i), extensionPathPools.counterBufferUAVs.at(i), counterClearValue);
	}
#if WAVEFRONT_SOA
	for (uint32 i = 0; i < evalMaterialPools_SoA0.arrayLength; ++i)
	{
		passInput.clearResourcePass->enqueueClear(evalMaterialPools_SoA0.counterBuffers.at(i), evalMaterialPools_SoA0.counterBufferUAVs.at(i), counterClearValue);
	}
#else
	for (uint32 i = 0; i < evalMaterialPools.arrayLength; ++i)
	{
		passInput.clearResourcePass->enqueueClear(evalMaterialPools.counterBuffers.at(i), evalMaterialPools.counterBufferUAVs.at(i), counterClearValue);
	}
#endif
#if EXTENSION_PATH_STREAM_COMPACTION
	// It's enough to clear only once. Old paths will stay in the buffer at each iteration, but stream compaction shader can filter out them.
	const auto bufferClearValue = ClearResourcePass::uint4ClearValue(0, 0, 0, 0);
	passInput.clearResourcePass->enqueueClear(extensionPathPools.buffers.at(0), extensionPathPools.bufferUAVs.at(0), bufferClearValue);
#endif
	passInput.clearResourcePass->executeClears(commandList, frameInfo);
}

void PathTracingWavefrontKernel::executeNewPathKernel(RenderCommandList* commandList, const FrameInfo& frameInfo, const PassInput& passInput, uint32 sppIndex)
{
	SCOPED_DRAW_EVENT(commandList, NewPathKernel);

	const uint32 currFrame = frameInfo.frameID % 2;
	const uint32 prevFrame = (frameInfo.frameID + 1) % 2;

	if (passInput.randomSeed > 0)
	{
		sobolSeedRng.resetSeed(passInput.randomSeed);
	}

	ConstantBufferView* uniformCBV = newPathPassDescriptor.getUniformCBV(currFrame);
	if (sppIndex == 0)
	{
		NewPath::PassUniform uboData{
			.renderTargetWidth  = passInput.renderTargetWidth,
			.renderTargetHeight = passInput.renderTargetHeight,
		};
		uniformCBV->writeToGPU(commandList, &uboData, sizeof(NewPath::PassUniform));
	}

	BufferBarrierAuto bufferBarriers[] = {
		{ EBarrierSync::COMPUTE_SHADING, EBarrierAccess::UNORDERED_ACCESS, pathPools.buffers.at(currentPathPoolIndex) },
		{ EBarrierSync::COMPUTE_SHADING, EBarrierAccess::UNORDERED_ACCESS, pathPools.counterBuffers.at(currentPathPoolIndex) },
	};
	commandList->barrierAuto(_countof(bufferBarriers), bufferBarriers, 0, nullptr, 0, nullptr);

	ShaderParameterTable SPT{};
	SPT.constantBuffer("sceneUniform", passInput.sceneUniformBuffer);
	SPT.constantBuffer("passUniform", uniformCBV);
	SPT.rwStructuredBuffer("rwPathPoolBuffer", pathPools.bufferUAVs.at(currentPathPoolIndex));
	SPT.rwStructuredBuffer("rwPathPoolCounterBuffer", pathPools.counterBufferUAVs.at(currentPathPoolIndex));

	if (sppIndex == 0)
	{
		uint32 requiredVolatiles = MAX_SAMPLES_PER_PIXEL * SPT.totalDescriptors();
		newPathPassDescriptor.resizeDescriptorHeap(currFrame, requiredVolatiles);
	}
	DescriptorHeap* volatileHeap = newPathPassDescriptor.getDescriptorHeap(currFrame);
	ComputePipelineState* pipelineState = newPathKernelPipeline.get();

	commandList->setComputePipelineState(pipelineState);
	commandList->bindComputeShaderParameters(pipelineState, &SPT, volatileHeap, &newPathPassDescriptorTracker);

	uint32 dispatchX = (passInput.renderTargetWidth + 7) / 8;
	uint32 dispatchY = (passInput.renderTargetHeight + 7) / 8;
	commandList->dispatchCompute(dispatchX, dispatchY, 1);
}

void PathTracingWavefrontKernel::executeIntersectClosestKernel(RenderCommandList* commandList, const FrameInfo& frameInfo, const PassInput& passInput, uint32 wavefrontDepth, uint32 sppIndex)
{
	SCOPED_DRAW_EVENT(commandList, IntersectClosestKernel);

	const uint32 currFrame = frameInfo.frameID % 2;
	const uint32 prevFrame = (frameInfo.frameID + 1) % 2;

	if (wavefrontDepth == 0 && sppIndex == 0 && (passInput.scene->bRebuildGPUScene || intersectClosestHitGroupShaderTable[currFrame] == nullptr))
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
			.width             = 1, // Will be modified by prepareIndirectRaysPipeline.
			.height            = 1,
			.depth             = 1,
		};
		prepareIndirectRaysCommandGenerator->beginCommand(numIndirectRaysInvocations);
		prepareIndirectRaysCommandGenerator->writeDispatchRaysArguments(dispatchDesc);
		prepareIndirectRaysCommandGenerator->endCommand();
		const uint64 destOffset = prepareIndirectRaysCommandGenerator->getCommandByteStride() * numIndirectRaysInvocations;
		prepareIndirectRaysCommandGenerator->copyRangeToBuffer(commandList, numIndirectRaysInvocations, 1, prepareIndirectRaysCommandBuffer.get(), destOffset);

		BufferBarrierAuto bufferBarriers[] = {
			{ EBarrierSync::COMPUTE_SHADING, EBarrierAccess::UNORDERED_ACCESS, pathPools.counterBuffers.at(currentPathPoolIndex) },
			{ EBarrierSync::COMPUTE_SHADING, EBarrierAccess::UNORDERED_ACCESS, prepareIndirectRaysCommandBuffer.get() },
		};
		commandList->barrierAuto(_countof(bufferBarriers), bufferBarriers, 0, nullptr, 0, nullptr);

		ShaderParameterTable SPT{};
		SPT.pushConstant("pushConstants", numIndirectRaysInvocations);
		SPT.rwBuffer("rwPathPoolCounterBuffer", pathPools.counterBufferUAVs.at(currentPathPoolIndex));
		SPT.rwBuffer("rwDispatchCommandBuffer", prepareIndirectRaysCommandBufferUAV.get());

		DescriptorHeap* volatileHeap = prepareIndirectRaysPassDescriptor.getDescriptorHeap(currFrame);

		commandList->setComputePipelineState(prepareIndirectRaysPipeline.get());
		commandList->bindComputeShaderParameters(prepareIndirectRaysPipeline.get(), &SPT, volatileHeap, &prepareIndirectRaysTracker);

		commandList->dispatchCompute(1, 1, 1);

		GlobalBarrier globalBarrier = {
			EBarrierSync::COMPUTE_SHADING, EBarrierSync::COMPUTE_SHADING,
			EBarrierAccess::UNORDERED_ACCESS, EBarrierAccess::UNORDERED_ACCESS,
		};
		commandList->barrier(0, nullptr, 0, nullptr, 1, &globalBarrier);
	}

	// Clear counters
	{
		SCOPED_DRAW_EVENT(commandList, ClearCounters);

		const auto counterClearValue = ClearResourcePass::uint4ClearValue(0, 0, 0, 0);
#if WAVEFRONT_SOA
		for (uint32 i = 0; i < evalMaterialPools_SoA0.arrayLength; ++i)
		{
			passInput.clearResourcePass->enqueueClear(evalMaterialPools_SoA0.counterBuffers.at(i), evalMaterialPools_SoA0.counterBufferUAVs.at(i), counterClearValue);
		}
#else
		for (uint32 i = 0; i < evalMaterialPools.arrayLength; ++i)
		{
			passInput.clearResourcePass->enqueueClear(evalMaterialPools.counterBuffers.at(i), evalMaterialPools.counterBufferUAVs.at(i), counterClearValue);
		}
#endif
		passInput.clearResourcePass->executeClears(commandList, frameInfo);
	}

	{
		SCOPED_DRAW_EVENT(commandList, IntersectClosest);

		ConstantBufferView* uniformCBV = intersectClosestPassDescriptor.getUniformCBV(currFrame);
		if (wavefrontDepth == 0)
		{
			IntersectClosest::PassUniform passUniform{
				.renderTargetWidth  = passInput.renderTargetWidth,
				.renderTargetHeight = passInput.renderTargetHeight,
			};
			uniformCBV->writeToGPU(commandList, &passUniform, sizeof(passUniform));
		}

		std::vector<BufferBarrierAuto> bufferBarriers = {
			{ EBarrierSync::RAYTRACING | EBarrierSync::COMPUTE_SHADING, EBarrierAccess::SHADER_RESOURCE, pathPools.buffers.at(currentPathPoolIndex) },
			{ EBarrierSync::RAYTRACING | EBarrierSync::COMPUTE_SHADING, EBarrierAccess::SHADER_RESOURCE, pathPools.counterBuffers.at(currentPathPoolIndex) },
			{ EBarrierSync::RAYTRACING | EBarrierSync::COMPUTE_SHADING, EBarrierAccess::UNORDERED_ACCESS, lightingBuffers[0].get() },
			{ EBarrierSync::RAYTRACING | EBarrierSync::COMPUTE_SHADING, EBarrierAccess::UNORDERED_ACCESS, lightingBuffers[1].get() },
		};
#if WAVEFRONT_SOA
		for (uint32 i = 0; i < evalMaterialPools_SoA0.arrayLength; ++i)
		{
			bufferBarriers.push_back({ EBarrierSync::RAYTRACING | EBarrierSync::COMPUTE_SHADING, EBarrierAccess::UNORDERED_ACCESS, evalMaterialPools_SoA0.counterBuffers.at(i) });
			bufferBarriers.push_back({ EBarrierSync::RAYTRACING | EBarrierSync::COMPUTE_SHADING, EBarrierAccess::UNORDERED_ACCESS, evalMaterialPools_SoA0.buffers.at(i) });
			bufferBarriers.push_back({ EBarrierSync::RAYTRACING | EBarrierSync::COMPUTE_SHADING, EBarrierAccess::UNORDERED_ACCESS, evalMaterialPools_SoA1.buffers.at(i) });
			bufferBarriers.push_back({ EBarrierSync::RAYTRACING | EBarrierSync::COMPUTE_SHADING, EBarrierAccess::UNORDERED_ACCESS, evalMaterialPools_SoA2.buffers.at(i) });
			bufferBarriers.push_back({ EBarrierSync::RAYTRACING | EBarrierSync::COMPUTE_SHADING, EBarrierAccess::UNORDERED_ACCESS, evalMaterialPools_SoA3.buffers.at(i) });
			bufferBarriers.push_back({ EBarrierSync::RAYTRACING | EBarrierSync::COMPUTE_SHADING, EBarrierAccess::UNORDERED_ACCESS, evalMaterialPools_SoA4.buffers.at(i) });
		}
#else
		for (uint32 i = 0; i < evalMaterialPools.arrayLength; ++i)
		{
			bufferBarriers.push_back({ EBarrierSync::RAYTRACING | EBarrierSync::COMPUTE_SHADING, EBarrierAccess::UNORDERED_ACCESS, evalMaterialPools.buffers.at(i) });
			bufferBarriers.push_back({ EBarrierSync::RAYTRACING | EBarrierSync::COMPUTE_SHADING, EBarrierAccess::UNORDERED_ACCESS, evalMaterialPools.counterBuffers.at(i) });
		}
#endif
		commandList->barrierAuto((uint32)bufferBarriers.size(), bufferBarriers.data(), 0, nullptr, 0, nullptr);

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
		// Path pool resources
		SPT.structuredBuffer("pathPoolBuffer", pathPools.bufferSRVs.at(currentPathPoolIndex));
		SPT.structuredBuffer("pathPoolCounterBuffer", pathPools.counterBufferSRVs.at(currentPathPoolIndex));
		SPT.rwStructuredBuffer("rwLightingBuffer0", lightingBufferUAVs[0].get());
		SPT.rwStructuredBuffer("rwLightingBuffer1", lightingBufferUAVs[1].get());
#if WAVEFRONT_SOA
		SPT.rwStructuredBuffer("rwEvalMaterialPoolBuffers_SoA0", evalMaterialPools_SoA0.bufferUAVs.at(0)->getSourceHeap(), evalMaterialPools_SoA0.bufferUAVs.at(0)->getDescriptorIndexInHeap(), evalMaterialPools_SoA0.arrayLength);
		SPT.rwStructuredBuffer("rwEvalMaterialPoolBuffers_SoA1", evalMaterialPools_SoA1.bufferUAVs.at(0)->getSourceHeap(), evalMaterialPools_SoA1.bufferUAVs.at(0)->getDescriptorIndexInHeap(), evalMaterialPools_SoA1.arrayLength);
		SPT.rwStructuredBuffer("rwEvalMaterialPoolBuffers_SoA2", evalMaterialPools_SoA2.bufferUAVs.at(0)->getSourceHeap(), evalMaterialPools_SoA2.bufferUAVs.at(0)->getDescriptorIndexInHeap(), evalMaterialPools_SoA2.arrayLength);
		SPT.rwStructuredBuffer("rwEvalMaterialPoolBuffers_SoA3", evalMaterialPools_SoA3.bufferUAVs.at(0)->getSourceHeap(), evalMaterialPools_SoA3.bufferUAVs.at(0)->getDescriptorIndexInHeap(), evalMaterialPools_SoA3.arrayLength);
		SPT.rwStructuredBuffer("rwEvalMaterialPoolBuffers_SoA4", evalMaterialPools_SoA4.bufferUAVs.at(0)->getSourceHeap(), evalMaterialPools_SoA4.bufferUAVs.at(0)->getDescriptorIndexInHeap(), evalMaterialPools_SoA4.arrayLength);
		SPT.rwStructuredBuffer("rwEvalMaterialPoolCounterBuffers", evalMaterialPools_SoA0.counterBufferUAVs.at(0)->getSourceHeap(), evalMaterialPools_SoA0.counterBufferUAVs.at(0)->getDescriptorIndexInHeap(), evalMaterialPools_SoA0.arrayLength);
#else
		SPT.rwStructuredBuffer("rwEvalMaterialPoolBuffers", evalMaterialPools.bufferUAVs.at(0)->getSourceHeap(), evalMaterialPools.bufferUAVs.at(0)->getDescriptorIndexInHeap(), evalMaterialPools.arrayLength);
		SPT.rwStructuredBuffer("rwEvalMaterialPoolCounterBuffers", evalMaterialPools.counterBufferUAVs.at(0)->getSourceHeap(), evalMaterialPools.counterBufferUAVs.at(0)->getDescriptorIndexInHeap(), evalMaterialPools.arrayLength);
#endif

		// Resize volatile heaps if needed.
		if (wavefrontDepth == 0 && sppIndex == 0)
		{
			uint32 requiredVolatiles = WAVEFRONT_MAX_PATH_LENGTH * MAX_SAMPLES_PER_PIXEL * SPT.totalDescriptors();
			intersectClosestPassDescriptor.resizeDescriptorHeap(currFrame, requiredVolatiles);
		}
		DescriptorHeap* volatileHeap = intersectClosestPassDescriptor.getDescriptorHeap(currFrame);

		commandList->setRaytracingPipelineState(intersectClosestPipeline.get());
		commandList->bindRaytracingShaderParameters(intersectClosestPipeline.get(), &SPT, volatileHeap, &intersectClosestPassDescriptorTracker);

		const uint64 argumentBufferOffset = prepareIndirectRaysCommandGenerator->getCommandByteStride() * numIndirectRaysInvocations;
		commandList->executeIndirect(prepareIndirectRaysCommandSignature.get(), 1, prepareIndirectRaysCommandBuffer.get(), argumentBufferOffset);
		numIndirectRaysInvocations += 1;

		GlobalBarrier globalBarrier = {
			EBarrierSync::EXECUTE_INDIRECT, EBarrierSync::COMPUTE_SHADING,
			EBarrierAccess::INDIRECT_ARGUMENT, EBarrierAccess::UNORDERED_ACCESS
		};
		commandList->barrier(0, nullptr, 0, nullptr, 1, &globalBarrier);
	}
}

void PathTracingWavefrontKernel::executeEvalMaterialKernel(RenderCommandList* commandList, const FrameInfo& frameInfo, const PassInput& passInput, uint32 wavefrontDepth, uint32 sppIndex)
{
	SCOPED_DRAW_EVENT(commandList, EvalMaterialKernel);

	auto gpuSceneDesc = passInput.gpuScene->queryMaterialDescriptors();
	const uint32 currFrame = frameInfo.frameID % 2;
	const uint32 prevFrame = (frameInfo.frameID + 1) % 2;

	if (passInput.randomSeed > 0)
	{
		rng.resetSeed(passInput.randomSeed);
	}

	// Share the first CBV for all material IDs.
	ConstantBufferView* uniformCBV = evalMaterialPassDescriptors[0].getUniformCBV(currFrame);
	if (wavefrontDepth == 0 && sppIndex == 0)
	{
		// Heap alloc due to randFloats0 and randFloats1 (too big for stack)
		EvalMaterial::PassUniform* uboData = new EvalMaterial::PassUniform;

		for (uint32 i = 0; i < RANDOM_SEQUENCE_LENGTH; ++i)
		{
			uboData->randFloats0[i] = rng.get();
			uboData->randFloats1[i] = rng.get();
		}
		uboData->renderTargetWidth = passInput.renderTargetWidth;
		uboData->renderTargetHeight = passInput.renderTargetHeight;

		uniformCBV->writeToGPU(commandList, uboData, sizeof(EvalMaterial::PassUniform));

		delete uboData;
	}

	// Clear buffers
	{
		SCOPED_DRAW_EVENT(commandList, ClearCounters);

		const auto counterClearValue = ClearResourcePass::uint4ClearValue(0, 0, 0, 0);
		passInput.clearResourcePass->enqueueClear(pathPools.counterBuffers.at(nextPathPoolIndex), pathPools.counterBufferUAVs.at(nextPathPoolIndex), counterClearValue);
#if !EXTENSION_PATH_STREAM_COMPACTION
		passInput.clearResourcePass->enqueueClear(extensionPathPools.counterBuffers.at(0), extensionPathPools.counterBufferUAVs.at(0), counterClearValue);
#endif
		passInput.clearResourcePass->executeClears(commandList, frameInfo);
	}

	std::vector<BufferBarrierAuto> bufferBarriers = {
		{ EBarrierSync::RAYTRACING | EBarrierSync::COMPUTE_SHADING, EBarrierAccess::UNORDERED_ACCESS, pathPools.buffers.at(nextPathPoolIndex) },
		{ EBarrierSync::RAYTRACING | EBarrierSync::COMPUTE_SHADING, EBarrierAccess::UNORDERED_ACCESS, pathPools.counterBuffers.at(nextPathPoolIndex) },
		{ EBarrierSync::RAYTRACING | EBarrierSync::COMPUTE_SHADING, EBarrierAccess::UNORDERED_ACCESS, extensionPathPools.buffers.at(0) },
		{ EBarrierSync::RAYTRACING | EBarrierSync::COMPUTE_SHADING, EBarrierAccess::UNORDERED_ACCESS, extensionPathPools.counterBuffers.at(0) },
		{ EBarrierSync::RAYTRACING | EBarrierSync::COMPUTE_SHADING, EBarrierAccess::UNORDERED_ACCESS, lightingBuffers[0].get() },
		{ EBarrierSync::RAYTRACING | EBarrierSync::COMPUTE_SHADING, EBarrierAccess::UNORDERED_ACCESS, lightingBuffers[1].get() },
	};
#if WAVEFRONT_SOA
	for (uint32 i = 0; i < (uint32)EMaterialId::kLast; ++i)
	{
		bufferBarriers.push_back({ EBarrierSync::COMPUTE_SHADING, EBarrierAccess::SHADER_RESOURCE, evalMaterialPools_SoA0.counterBuffers.at(i) });
		bufferBarriers.push_back({ EBarrierSync::COMPUTE_SHADING, EBarrierAccess::SHADER_RESOURCE, evalMaterialPools_SoA0.buffers.at(i) });
		bufferBarriers.push_back({ EBarrierSync::COMPUTE_SHADING, EBarrierAccess::SHADER_RESOURCE, evalMaterialPools_SoA1.buffers.at(i) });
		bufferBarriers.push_back({ EBarrierSync::COMPUTE_SHADING, EBarrierAccess::SHADER_RESOURCE, evalMaterialPools_SoA2.buffers.at(i) });
		bufferBarriers.push_back({ EBarrierSync::COMPUTE_SHADING, EBarrierAccess::SHADER_RESOURCE, evalMaterialPools_SoA3.buffers.at(i) });
		bufferBarriers.push_back({ EBarrierSync::COMPUTE_SHADING, EBarrierAccess::SHADER_RESOURCE, evalMaterialPools_SoA4.buffers.at(i) });
	}
#else
	for (uint32 i = 0; i < (uint32)EMaterialId::kLast; ++i)
	{
		bufferBarriers.push_back({ EBarrierSync::COMPUTE_SHADING, EBarrierAccess::SHADER_RESOURCE, evalMaterialPools.buffers.at(i) });
		bufferBarriers.push_back({ EBarrierSync::COMPUTE_SHADING, EBarrierAccess::SHADER_RESOURCE, evalMaterialPools.counterBuffers.at(i) });
	}
#endif
	commandList->barrierAuto((uint32)bufferBarriers.size(), bufferBarriers.data(), 0, nullptr, 0, nullptr);

	for (uint32 i = 0; i < (uint32)EMaterialId::kLast; ++i)
	{
		const uint32 kNumThreads = 64;
#if WAVEFRONT_SOA
		passInput.indirectDispatchHelper->prepareIndirectDispatchX(
			commandList, frameInfo, evalMaterialPools_SoA0.counterBuffers.at(i), evalMaterialPools_SoA0.counterBufferSRVs.at(i), kNumThreads);
#else
		passInput.indirectDispatchHelper->prepareIndirectDispatchX(
			commandList, frameInfo, evalMaterialPools.counterBuffers.at(i), evalMaterialPools.counterBufferSRVs.at(i), kNumThreads);
#endif

		// #todo-rhi: Caching SPT? This is too costly when running in a loop.
		// Caching just SPT instance myself is a bit meaningless because bindComputeShaderParameters() still need to copy descriptors.
		// I need a way to only rebind root parameters, given descriptor copy is already done.
		ShaderParameterTable SPT{};
		SPT.pushConstant("pushConstants", sppIndex);
		SPT.constantBuffer("passUniform", uniformCBV);
#if WAVEFRONT_SOA
		SPT.structuredBuffer("evalMaterialPoolBuffer_SoA0", evalMaterialPools_SoA0.bufferSRVs.at(i));
		SPT.structuredBuffer("evalMaterialPoolBuffer_SoA1", evalMaterialPools_SoA1.bufferSRVs.at(i));
		SPT.structuredBuffer("evalMaterialPoolBuffer_SoA2", evalMaterialPools_SoA2.bufferSRVs.at(i));
		SPT.structuredBuffer("evalMaterialPoolBuffer_SoA3", evalMaterialPools_SoA3.bufferSRVs.at(i));
		SPT.structuredBuffer("evalMaterialPoolBuffer_SoA4", evalMaterialPools_SoA4.bufferSRVs.at(i));
		SPT.structuredBuffer("evalMaterialPoolCounterBuffer", evalMaterialPools_SoA0.counterBufferSRVs.at(i));
#else
		SPT.structuredBuffer("evalMaterialPoolBuffer", evalMaterialPools.bufferSRVs.at(i));
		SPT.structuredBuffer("evalMaterialPoolCounterBuffer", evalMaterialPools.counterBufferSRVs.at(i));
#endif
		SPT.structuredBuffer("transformBuffer", passInput.gpuScene->getTransformBufferSRV());
		SPT.structuredBuffer("materialBuffer", gpuSceneDesc.materialBufferSRV);
		SPT.rwStructuredBuffer("rwNextPathBuffer", pathPools.bufferUAVs.at(nextPathPoolIndex));
		SPT.rwStructuredBuffer("rwNextPathCounterBuffer", pathPools.counterBufferUAVs.at(nextPathPoolIndex));
		SPT.rwStructuredBuffer("rwExtensionPathBuffer", extensionPathPools.bufferUAVs.at(0));
#if !EXTENSION_PATH_STREAM_COMPACTION
		SPT.rwStructuredBuffer("rwExtensionPathCounterBuffer", extensionPathPools.counterBufferUAVs.at(0));
#endif
		SPT.rwStructuredBuffer("rwLightingBuffer0", lightingBufferUAVs[0].get());
		SPT.rwStructuredBuffer("rwLightingBuffer1", lightingBufferUAVs[1].get());
		SPT.texture("bindlessTextures", gpuSceneDesc.srvHeap, 0, gpuSceneDesc.srvCount);

		if (wavefrontDepth == 0 && sppIndex == 0)
		{
			uint32 requiredDescriptors = WAVEFRONT_MAX_PATH_LENGTH * MAX_SAMPLES_PER_PIXEL * SPT.totalDescriptors();
			evalMaterialPassDescriptors[i].resizeDescriptorHeap(currFrame, requiredDescriptors);
		}
		DescriptorHeap* volatileHeap = evalMaterialPassDescriptors[i].getDescriptorHeap(currFrame);
		ComputePipelineState* pipelineState = evalMaterialKernelPipelines[i].get();

		commandList->setComputePipelineState(pipelineState);
		commandList->bindComputeShaderParameters(pipelineState, &SPT, volatileHeap, &evalMaterialPassDescriptorTrackers[i]);

		passInput.indirectDispatchHelper->executeIndirectDispatch(commandList);

		GlobalBarrier globalBarrier = {
			EBarrierSync::COMPUTE_SHADING, EBarrierSync::COMPUTE_SHADING,
			EBarrierAccess::UNORDERED_ACCESS, EBarrierAccess::UNORDERED_ACCESS,
		};
		commandList->barrierAuto(0, nullptr, 0, nullptr, 1, &globalBarrier);
	}
}

void PathTracingWavefrontKernel::executeExtensionRayKernel(RenderCommandList* commandList, const FrameInfo& frameInfo, const PassInput& passInput, uint32 wavefrontDepth, uint32 sppIndex)
{
	SCOPED_DRAW_EVENT(commandList, ExtensionRayKernel);

	const uint32 currFrame = frameInfo.frameID % 2;

#if EXTENSION_PATH_STREAM_COMPACTION
	const uint32 kSparseIndex = 0;
	const uint32 kCompactIndex = 1;
#else
	const uint32 kSparseIndex = 0;
	const uint32 kCompactIndex = 0;
#endif

	if (wavefrontDepth == 0 && sppIndex == 0 && (passInput.scene->bRebuildGPUScene || extensionRayHitGroupShaderTable[currFrame] == nullptr))
	{
		const uint32 totalRecords = passInput.scene->totalMeshSectionsLOD0;
		extensionRayTotalHitGroupShaderRecord[currFrame] = totalRecords;

		struct RootArguments
		{
			ExtensionRay::HitGroupPushConstants pushConstants;
		};

		extensionRayHitGroupShaderTable[currFrame] = UniquePtr<RaytracingShaderTable>(
			device->createRaytracingShaderTable(
				extensionRayPipeline.get(), totalRecords, sizeof(RootArguments), L"PathTracing_Wavefront_ExtensionRay_HitGroupShaderTable"));

		for (uint32 i = 0; i < totalRecords; ++i)
		{
			RootArguments rootArguments{
				.pushConstants = ExtensionRay::HitGroupPushConstants{ .objectID = i }
			};

			extensionRayHitGroupShaderTable[currFrame]->uploadRecord(i, ExtensionRay::kHitGroupName, &rootArguments, sizeof(rootArguments));
		}

		CYLOG(LogPathTracingWavefrontKernel, Log, L"Resize extensionRayHitGroupShaderTable [%u]: %u records", currFrame, totalRecords);
	}

	// Clear counters
#if EXTENSION_PATH_STREAM_COMPACTION
	{
		SCOPED_DRAW_EVENT(commandList, ClearCounters);

		const auto counterClearValue = ClearResourcePass::uint4ClearValue(0, 0, 0, 0);

		passInput.clearResourcePass->enqueueClear(extensionPathPools.counterBuffers.at(kCompactIndex), extensionPathPools.counterBufferUAVs.at(kCompactIndex), counterClearValue);
		passInput.clearResourcePass->executeClears(commandList, frameInfo);
	}
	{
		SCOPED_DRAW_EVENT(commandList, StreamCompaction);

		BufferBarrierAuto bufferBarriers[] = {
			{ EBarrierSync::COMPUTE_SHADING, EBarrierAccess::SHADER_RESOURCE, extensionPathPools.buffers[kSparseIndex] },
			{ EBarrierSync::COMPUTE_SHADING, EBarrierAccess::UNORDERED_ACCESS, extensionPathPools.buffers[kCompactIndex] },
		};
		commandList->barrierAuto(_countof(bufferBarriers), bufferBarriers, 0, nullptr, 0, nullptr);

		ShaderParameterTable SPT{};
		SPT.pushConstants("pushConstants", { extensionPathPools.maxPathCount, wavefrontDepth });
		SPT.structuredBuffer("sparseBuffer", extensionPathPools.bufferSRVs[kSparseIndex]);
		SPT.rwStructuredBuffer("rwCompactBuffer", extensionPathPools.bufferUAVs[kCompactIndex]);
		SPT.rwStructuredBuffer("rwCompactCounterBuffer", extensionPathPools.counterBufferUAVs[kCompactIndex]);

		if (wavefrontDepth == 0 && sppIndex == 0)
		{
			uint32 requiredVolatiles = WAVEFRONT_MAX_PATH_LENGTH * MAX_SAMPLES_PER_PIXEL * SPT.totalDescriptors();
			streamCompactionPassDescriptor.resizeDescriptorHeap(currFrame, requiredVolatiles);
		}
		DescriptorHeap* volatileHeap = streamCompactionPassDescriptor.getDescriptorHeap(currFrame);

		commandList->setComputePipelineState(streamCompactionPipeline.get());
		commandList->bindComputeShaderParameters(streamCompactionPipeline.get(), &SPT, volatileHeap, &streamCompactionPassDescriptorTracker);
		commandList->dispatchCompute((extensionPathPools.maxPathCount + 63) / 64, 1, 1);
	}
#endif

	{
		SCOPED_DRAW_EVENT(commandList, PrepareIndirectDispatchRays);

		DispatchRaysDesc dispatchDesc{
			.raygenShaderTable = extensionRayRaygenShaderTable.get(),
			.missShaderTable   = extensionRayMissShaderTable.get(),
			.hitGroupTable     = extensionRayHitGroupShaderTable.at(currFrame),
			.width             = 1, // Will be modified by prepareIndirectRaysPipeline.
			.height            = 1,
			.depth             = 1,
		};
		prepareIndirectRaysCommandGenerator->beginCommand(numIndirectRaysInvocations);
		prepareIndirectRaysCommandGenerator->writeDispatchRaysArguments(dispatchDesc);
		prepareIndirectRaysCommandGenerator->endCommand();
		const uint64 destOffset = prepareIndirectRaysCommandGenerator->getCommandByteStride() * numIndirectRaysInvocations;
		prepareIndirectRaysCommandGenerator->copyRangeToBuffer(commandList, numIndirectRaysInvocations, 1, prepareIndirectRaysCommandBuffer.get(), destOffset);

		BufferBarrierAuto bufferBarriers[] = {
			{ EBarrierSync::COMPUTE_SHADING, EBarrierAccess::UNORDERED_ACCESS, extensionPathPools.counterBuffers.at(kCompactIndex) },
			{ EBarrierSync::COMPUTE_SHADING, EBarrierAccess::UNORDERED_ACCESS, prepareIndirectRaysCommandBuffer.get() },
		};
		commandList->barrierAuto(_countof(bufferBarriers), bufferBarriers, 0, nullptr, 0, nullptr);

		ShaderParameterTable SPT{};
		SPT.pushConstant("pushConstants", numIndirectRaysInvocations);
		SPT.rwBuffer("rwPathPoolCounterBuffer", extensionPathPools.counterBufferUAVs.at(kCompactIndex));
		SPT.rwBuffer("rwDispatchCommandBuffer", prepareIndirectRaysCommandBufferUAV.get());

		DescriptorHeap* volatileHeap = prepareIndirectRaysPassDescriptor.getDescriptorHeap(currFrame);

		commandList->setComputePipelineState(prepareIndirectRaysPipeline.get());
		commandList->bindComputeShaderParameters(prepareIndirectRaysPipeline.get(), &SPT, volatileHeap, &prepareIndirectRaysTracker);

		commandList->dispatchCompute(1, 1, 1);

		GlobalBarrier globalBarrier = {
			EBarrierSync::COMPUTE_SHADING, EBarrierSync::COMPUTE_SHADING,
			EBarrierAccess::UNORDERED_ACCESS, EBarrierAccess::UNORDERED_ACCESS,
		};
		commandList->barrier(0, nullptr, 0, nullptr, 1, &globalBarrier);
	}

	{
		SCOPED_DRAW_EVENT(commandList, ExtensionRay);

		ConstantBufferView* uniformCBV = extensionRayPassDescriptor.getUniformCBV(currFrame);
		if (wavefrontDepth == 0)
		{
			ExtensionRay::PassUniform passUniform{
				.renderTargetWidth  = passInput.renderTargetWidth,
				.renderTargetHeight = passInput.renderTargetHeight,
			};
			uniformCBV->writeToGPU(commandList, &passUniform, sizeof(passUniform));
		}

		std::vector<BufferBarrierAuto> bufferBarriers = {
			{ EBarrierSync::RAYTRACING | EBarrierSync::COMPUTE_SHADING, EBarrierAccess::SHADER_RESOURCE, extensionPathPools.buffers.at(kCompactIndex) },
			{ EBarrierSync::RAYTRACING | EBarrierSync::COMPUTE_SHADING, EBarrierAccess::SHADER_RESOURCE, extensionPathPools.counterBuffers.at(kCompactIndex) },
			{ EBarrierSync::RAYTRACING | EBarrierSync::COMPUTE_SHADING, EBarrierAccess::UNORDERED_ACCESS, lightingBuffers[0].get() },
			{ EBarrierSync::RAYTRACING | EBarrierSync::COMPUTE_SHADING, EBarrierAccess::UNORDERED_ACCESS, lightingBuffers[1].get() },
		};
		commandList->barrierAuto((uint32)bufferBarriers.size(), bufferBarriers.data(), 0, nullptr, 0, nullptr);

		auto gpuSceneDesc = passInput.gpuScene->queryMaterialDescriptors();

		ShaderParameterTable SPT{};
		// Common resources
		SPT.constantBuffer("sceneUniform", passInput.sceneUniformBuffer);
		SPT.constantBuffer("passUniform", uniformCBV);
		SPT.accelerationStructure("rtScene", passInput.raytracingScene->getSRV());
		SPT.structuredBuffer("extensionPathBuffer", extensionPathPools.bufferSRVs.at(kCompactIndex));
		SPT.rwStructuredBuffer("rwLightingBuffer0", lightingBufferUAVs[0].get());
		SPT.rwStructuredBuffer("rwLightingBuffer1", lightingBufferUAVs[1].get());

		// Resize volatile heaps if needed.
		if (wavefrontDepth == 0 && sppIndex == 0)
		{
			uint32 requiredVolatiles = WAVEFRONT_MAX_PATH_LENGTH * MAX_SAMPLES_PER_PIXEL * SPT.totalDescriptors();
			extensionRayPassDescriptor.resizeDescriptorHeap(currFrame, requiredVolatiles);
		}
		DescriptorHeap* volatileHeap = extensionRayPassDescriptor.getDescriptorHeap(currFrame);

		commandList->setRaytracingPipelineState(extensionRayPipeline.get());
		commandList->bindRaytracingShaderParameters(extensionRayPipeline.get(), &SPT, volatileHeap, &extensionRayPassDescriptorTracker);

		const uint64 argumentBufferOffset = prepareIndirectRaysCommandGenerator->getCommandByteStride() * numIndirectRaysInvocations;
		commandList->executeIndirect(prepareIndirectRaysCommandSignature.get(), 1, prepareIndirectRaysCommandBuffer.get(), argumentBufferOffset);
		numIndirectRaysInvocations += 1;

		GlobalBarrier globalBarrier = {
			EBarrierSync::EXECUTE_INDIRECT | EBarrierSync::COMPUTE_SHADING, EBarrierSync::COMPUTE_SHADING,
			EBarrierAccess::INDIRECT_ARGUMENT | EBarrierAccess::UNORDERED_ACCESS, EBarrierAccess::UNORDERED_ACCESS
		};
		commandList->barrier(0, nullptr, 0, nullptr, 1, &globalBarrier);
	}
}

void PathTracingWavefrontKernel::executeResolveKernel(RenderCommandList* commandList, const FrameInfo& frameInfo, const PassInput& passInput)
{
	SCOPED_DRAW_EVENT(commandList, ResolveKernel);

	const uint32 currFrame = frameInfo.frameID % 2;

	// #note: No need to clear raytracingTextures because lighting buffers cover all pixels.

	std::vector<BufferBarrierAuto> bufferBarriers = {
		{ EBarrierSync::COMPUTE_SHADING, EBarrierAccess::SHADER_RESOURCE, lightingBuffers[0].get() },
		{ EBarrierSync::COMPUTE_SHADING, EBarrierAccess::SHADER_RESOURCE, lightingBuffers[1].get() },
	};
	TextureBarrierAuto textureBarriers[] = {
		TextureBarrierAuto::toUnorderedAccess(passInput.raytracingTextures[0], EBarrierSync::COMPUTE_SHADING),
		TextureBarrierAuto::toUnorderedAccess(passInput.raytracingTextures[1], EBarrierSync::COMPUTE_SHADING),
	};
	commandList->barrierAuto((uint32)bufferBarriers.size(), bufferBarriers.data(), _countof(textureBarriers), textureBarriers, 0, nullptr);

	ShaderParameterTable SPT{};
	SPT.pushConstants("pushConstants", { passInput.renderTargetWidth, passInput.renderTargetHeight, clampSPP(passInput.samplesPerPixel) });
	SPT.structuredBuffer("lightingBuffer0", lightingBufferSRVs[0].get());
	SPT.structuredBuffer("lightingBuffer1", lightingBufferSRVs[1].get());
	SPT.rwTexture("rwRaytracingTexture0", passInput.raytracingUAVs[0]);
	SPT.rwTexture("rwRaytracingTexture1", passInput.raytracingUAVs[1]);

	DescriptorHeap* volatileHeap = resolvePassDescriptor.resizeDescriptorHeap(currFrame, SPT.totalDescriptors());

	commandList->setComputePipelineState(resolvePipeline.get());
	commandList->bindComputeShaderParameters(resolvePipeline.get(), &SPT, volatileHeap);
	commandList->dispatchCompute((passInput.renderTargetWidth * passInput.renderTargetHeight + 63) / 64, 1, 1);

	GlobalBarrier globalBarrier = {
		EBarrierSync::COMPUTE_SHADING, EBarrierSync::COMPUTE_SHADING,
		EBarrierAccess::UNORDERED_ACCESS, EBarrierAccess::UNORDERED_ACCESS,
	};
	commandList->barrierAuto(0, nullptr, 0, nullptr, 1, &globalBarrier);
}

void PathTracingWavefrontKernel::executeDebugVisualization(RenderCommandList* commandList, const FrameInfo& frameInfo, const PassInput& passInput, uint32 debugMode)
{
	SCOPED_DRAW_EVENT(commandList, DebugVisualization);

	CHECK(debugMode == 1 || debugMode == 2);

	const uint32 currFrame = frameInfo.frameID % 2;
	const uint32 prevFrame = (frameInfo.frameID + 1) % 2;

	auto outTexture = passInput.sceneColorTexture;
	auto outTextureUAV = passInput.sceneColorUAV;

	if (debugMode == 1)
	{
		auto pathBuffer = pathPools.buffers.at(currentPathPoolIndex);
		auto pathBufferSRV = pathPools.bufferSRVs.at(currentPathPoolIndex);
		auto pathCounterBuffer = pathPools.counterBuffers.at(currentPathPoolIndex);
		auto pathCounterBufferSRV = pathPools.counterBufferSRVs.at(currentPathPoolIndex);

		std::vector<BufferBarrierAuto> bufferBarriers = {
			{ EBarrierSync::COMPUTE_SHADING, EBarrierAccess::SHADER_RESOURCE, pathBuffer },
			{ EBarrierSync::COMPUTE_SHADING, EBarrierAccess::SHADER_RESOURCE, pathCounterBuffer },
			{ EBarrierSync::COMPUTE_SHADING, EBarrierAccess::SHADER_RESOURCE, lightingBuffers[0].get() },
			{ EBarrierSync::COMPUTE_SHADING, EBarrierAccess::SHADER_RESOURCE, lightingBuffers[1].get() },
		};
		TextureBarrierAuto textureBarriers[] = {
			TextureBarrierAuto::toUnorderedAccess(outTexture, EBarrierSync::COMPUTE_SHADING),
		};
		commandList->barrierAuto((uint32)bufferBarriers.size(), bufferBarriers.data(), _countof(textureBarriers), textureBarriers, 0, nullptr);

		const uint32 kNumThreads = 64;
		passInput.indirectDispatchHelper->prepareIndirectDispatchX(
			commandList, frameInfo, pathCounterBuffer, pathCounterBufferSRV, kNumThreads);

		ShaderParameterTable SPT{};
		SPT.pushConstants("pushConstants", { passInput.renderTargetWidth, passInput.renderTargetHeight });
		SPT.structuredBuffer("pathBuffer", pathBufferSRV);
		SPT.structuredBuffer("pathCounterBuffer", pathCounterBufferSRV);
		SPT.rwTexture("rwColorTexture", outTextureUAV);

		DescriptorHeap* volatileHeap = debugPassDescriptors[0].resizeDescriptorHeap(currFrame, SPT.totalDescriptors());

		commandList->setComputePipelineState(debugPipelines[0].get());
		commandList->bindComputeShaderParameters(debugPipelines[0].get(), &SPT, volatileHeap);

		passInput.indirectDispatchHelper->executeIndirectDispatch(commandList);

		GlobalBarrier globalBarrier = {
			EBarrierSync::COMPUTE_SHADING, EBarrierSync::COMPUTE_SHADING,
			EBarrierAccess::UNORDERED_ACCESS, EBarrierAccess::UNORDERED_ACCESS,
		};
		commandList->barrierAuto(0, nullptr, 0, nullptr, 1, &globalBarrier);
	}
	else if (debugMode == 2)
	{
		std::vector<BufferBarrierAuto> bufferBarriers = {
			{ EBarrierSync::COMPUTE_SHADING, EBarrierAccess::SHADER_RESOURCE, lightingBuffers[0].get() },
			{ EBarrierSync::COMPUTE_SHADING, EBarrierAccess::SHADER_RESOURCE, lightingBuffers[1].get() },
		};
		TextureBarrierAuto textureBarriers[] = {
			TextureBarrierAuto::toUnorderedAccess(outTexture, EBarrierSync::COMPUTE_SHADING),
		};
		commandList->barrierAuto((uint32)bufferBarriers.size(), bufferBarriers.data(), _countof(textureBarriers), textureBarriers, 0, nullptr);

		ShaderParameterTable SPT{};
		SPT.pushConstants("pushConstants", { passInput.renderTargetWidth, passInput.renderTargetHeight });
		SPT.structuredBuffer("lightingBuffer0", lightingBufferSRVs[0].get());
		SPT.structuredBuffer("lightingBuffer1", lightingBufferSRVs[1].get());
		SPT.rwTexture("rwColorTexture", outTextureUAV);

		DescriptorHeap* volatileHeap = debugPassDescriptors[1].resizeDescriptorHeap(currFrame, SPT.totalDescriptors());

		commandList->setComputePipelineState(debugPipelines[1].get());
		commandList->bindComputeShaderParameters(debugPipelines[1].get(), &SPT, volatileHeap);
		commandList->dispatchCompute((passInput.renderTargetWidth * passInput.renderTargetHeight + 63) / 64, 1, 1);

		GlobalBarrier globalBarrier = {
			EBarrierSync::COMPUTE_SHADING, EBarrierSync::COMPUTE_SHADING,
			EBarrierAccess::UNORDERED_ACCESS, EBarrierAccess::UNORDERED_ACCESS,
		};
		commandList->barrierAuto(0, nullptr, 0, nullptr, 1, &globalBarrier);
	}
}
