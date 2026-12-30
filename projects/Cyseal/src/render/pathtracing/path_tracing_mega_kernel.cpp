#include "path_tracing_mega_kernel.h"
#include "render/gpu_scene.h"
#include "render/util/clear_resource_pass.h"
#include "world/scene_proxy.h"
#include "rhi/render_device.h"
#include "rhi/render_command.h"
#include "rhi/vertex_buffer_pool.h"
#include "rhi/hardware_raytracing.h"
#include "util/logging.h"

// I don't call TraceRays() recursively, so this constant actually doesn't matter.
// Rather see MAX_BOUNCE in path_tracing_mega_kernel.hlsl.
#define PATH_TRACING_MAX_RECURSION            2
#define PATH_TRACING_HIT_GROUP_NAME           L"PathTracing_HitGroup"
#define PATH_TRACING_HIT_GROUP_CB             "g_hitGroupCB"
#define RANDOM_SEQUENCE_LENGTH                (64 * 64)
#define MAX_FRAMES_IN_FLIGHT                  2
#define MAX_SAMPLES_PER_PIXEL                 16

DEFINE_LOG_CATEGORY_STATIC(LogPathTracingMegaKernel);

struct PassUniform
{
	float    randFloats0[RANDOM_SEQUENCE_LENGTH];
	float    randFloats1[RANDOM_SEQUENCE_LENGTH];
	uint32   renderTargetWidth;
	uint32   renderTargetHeight;
};

// Just to calculate size in bytes. Should match with RayPayload in path_tracing_mega_kernel.hlsl.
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

// Just to calculate size in bytes. Should match with IntersectionAttributes in path_tracing_mega_kernel.hlsl.
struct TriangleIntersectionAttributes
{
	float    texcoord[2];
};

struct HitGroupPushConstants
{
	uint32 objectID; // item index in gpu scene buffer
};
static_assert(sizeof(HitGroupPushConstants) % 4 == 0);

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

void PathTracingMegaKernel::initialize(RenderDevice* inDevice)
{
	device = inDevice;

	rng = RNG<float>(0.0f, 1.0f);

	passDescriptor.initialize(L"PathTracing_MegaKernel", MAX_FRAMES_IN_FLIGHT, sizeof(PassUniform));

	totalHitGroupShaderRecord.resize(MAX_FRAMES_IN_FLIGHT, 0);
	hitGroupShaderTable.initialize(MAX_FRAMES_IN_FLIGHT);

	// Raytracing pipeline
	{
		const wchar_t* kMegaKernelFilepath = L"pathtracing/path_tracing_mega_kernel.hlsl";

		// Shaders
		ShaderStage* raygenShader = device->createShader(EShaderStage::RT_RAYGEN_SHADER, "PathTracing_MegaKernel_Raygen");
		ShaderStage* anyHitShader = device->createShader(EShaderStage::RT_ANYHIT_SHADER, "PathTracing_MegaKernel_AnyHit");
		ShaderStage* closestHitShader = device->createShader(EShaderStage::RT_CLOSESTHIT_SHADER, "PathTracing_MegaKernel_ClosestHit");
		ShaderStage* missShader = device->createShader(EShaderStage::RT_MISS_SHADER, "PathTracing_MegaKernel_Miss");
		raygenShader->declarePushConstants({ {"pushConstants", 2} });
		anyHitShader->declarePushConstants({ {PATH_TRACING_HIT_GROUP_CB, 1} });
		closestHitShader->declarePushConstants({ {PATH_TRACING_HIT_GROUP_CB, 1} });
		missShader->declarePushConstants();
		raygenShader->loadFromFile(kMegaKernelFilepath, "MainRaygen");
		anyHitShader->loadFromFile(kMegaKernelFilepath, "MainAnyHit");
		closestHitShader->loadFromFile(kMegaKernelFilepath, "MainClosestHit");
		missShader->loadFromFile(kMegaKernelFilepath, "MainMiss");

		// RTPSO
		std::vector<StaticSamplerDesc> staticSamplers = {
			StaticSamplerDesc{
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
			},
			StaticSamplerDesc{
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
			},
			getLinearSamplerDesc(),
		};
		RaytracingPipelineStateObjectDesc pipelineDesc{
			.hitGroupName                 = PATH_TRACING_HIT_GROUP_NAME,
			.hitGroupType                 = ERaytracingHitGroupType::Triangles,
			.raygenShader                 = raygenShader,
			.anyHitShader                 = anyHitShader,
			.closestHitShader             = closestHitShader,
			.missShader                   = missShader,
			.raygenLocalParameters        = {},
			.anyHitLocalParameters        = { PATH_TRACING_HIT_GROUP_CB },
			.closestHitLocalParameters    = { PATH_TRACING_HIT_GROUP_CB },
			.missLocalParameters          = {},
			.maxPayloadSizeInBytes        = sizeof(RayPayload),
			.maxAttributeSizeInBytes      = sizeof(TriangleIntersectionAttributes),
			.maxTraceRecursionDepth       = PATH_TRACING_MAX_RECURSION,
			.staticSamplers               = std::move(staticSamplers),
		};
		raytracingPipeline = UniquePtr<RaytracingPipelineStateObject>(device->createRaytracingPipelineStateObject(pipelineDesc));

		// Raygen shader table
		{
			uint32 numShaderRecords = 1;
			raygenShaderTable = UniquePtr<RaytracingShaderTable>(
				device->createRaytracingShaderTable(raytracingPipeline.get(), numShaderRecords, 0, L"RayGenShaderTable"));
			raygenShaderTable->uploadRecord(0, raygenShader, nullptr, 0);
		}
		// Miss shader table
		{
			uint32 numShaderRecords = 1;
			missShaderTable = UniquePtr<RaytracingShaderTable>(
				device->createRaytracingShaderTable(raytracingPipeline.get(), numShaderRecords, 0, L"MissShaderTable"));
			missShaderTable->uploadRecord(0, missShader, nullptr, 0);
		}
		// Hit group shader table is created in resizeHitGroupShaderTable().
		// ...

		// Cleanup
		delete raygenShader;
		delete anyHitShader;
		delete closestHitShader;
		delete missShader;
	}
}

void PathTracingMegaKernel::executeKernel(RenderCommandList* commandList, const FrameInfo& frameInfo, const PassInput& passInput)
{
	auto gpuSceneDesc       = passInput.gpuScene->queryMaterialDescriptors();
	const uint32 currFrame  = frameInfo.frameID % 2;
	const uint32 prevFrame  = (frameInfo.frameID + 1) % 2;

	if (passInput.randomSeed > 0)
	{
		rng.resetSeed(passInput.randomSeed);
	}

	ConstantBufferView* uniformCBV = passDescriptor.getUniformCBV(currFrame);
	{
		PassUniform* uboData = new PassUniform; // Heap alloc due to randFloats0 and randFloats1 (too big for stack)

		for (uint32 i = 0; i < RANDOM_SEQUENCE_LENGTH; ++i)
		{
			uboData->randFloats0[i] = rng.get();
			uboData->randFloats1[i] = rng.get();
		}
		uboData->renderTargetWidth = passInput.sceneWidth;
		uboData->renderTargetHeight = passInput.sceneHeight;

		uniformCBV->writeToGPU(commandList, uboData, sizeof(PassUniform));

		delete uboData;
	}

	if (passInput.scene->bRebuildGPUScene || hitGroupShaderTable[currFrame] == nullptr)
	{
		resizeHitGroupShaderTable(currFrame, passInput.scene);
	}

	// Lighting will be accumulated to the textures, so clear them first.
	ClearResourcePass::ClearValue clearValue = ClearResourcePass::float4ClearValue(0.0f, 0.0f, 0.0f, 0.0f);
	passInput.clearResourcePass->enqueueClear(passInput.raytracingTextures[0], passInput.raytracingUAVs[0], clearValue);
	passInput.clearResourcePass->enqueueClear(passInput.raytracingTextures[1], passInput.raytracingUAVs[1], clearValue);
	passInput.clearResourcePass->executeClears(commandList, frameInfo);

	TextureBarrierAuto textureBarriers[] = {
		TextureBarrierAuto::toUnorderedAccess(passInput.raytracingTextures[0], EBarrierSync::COMPUTE_SHADING),
		TextureBarrierAuto::toUnorderedAccess(passInput.raytracingTextures[1], EBarrierSync::COMPUTE_SHADING),
	};
	commandList->barrierAuto(0, nullptr, _countof(textureBarriers), textureBarriers, 0, nullptr);

	const uint32 spp = (uint32)std::clamp(passInput.samplesPerPixel, 1, MAX_SAMPLES_PER_PIXEL);

	// Bind global shader parameters.
	ShaderParameterTable SPT{};
	SPT.pushConstants("pushConstants", { 0, spp });
	SPT.constantBuffer("sceneUniform", passInput.sceneUniformBuffer);
	SPT.constantBuffer("passUniform", uniformCBV);
	SPT.accelerationStructure("rtScene", passInput.raytracingScene->getSRV());
	SPT.byteAddressBuffer("gIndexBuffer", gIndexBufferPool->getByteAddressBufferView());
	SPT.byteAddressBuffer("gVertexBuffer", gVertexBufferPool->getByteAddressBufferView());
	SPT.structuredBuffer("gpuSceneBuffer", passInput.gpuScene->getGPUSceneBufferSRV());
	SPT.structuredBuffer("transformBuffer", passInput.gpuScene->getTransformBufferSRV());
	SPT.structuredBuffer("materialBuffer", gpuSceneDesc.materialBufferSRV);
	SPT.texture("skybox", passInput.skyboxSRV);
	SPT.texture("sceneDepthTexture", passInput.sceneDepthSRV);
	SPT.rwTexture("rwRaytracingTexture0", passInput.raytracingUAVs[0]);
	SPT.rwTexture("rwRaytracingTexture1", passInput.raytracingUAVs[1]);
	// Bindless
	SPT.texture("bindlessTextures", gpuSceneDesc.srvHeap, 0, gpuSceneDesc.srvCount);

	uint32 requiredVolatiles = SPT.totalDescriptors();
	DescriptorHeap* volatileHeap = passDescriptor.resizeDescriptorHeap(currFrame, requiredVolatiles);

	commandList->setRaytracingPipelineState(raytracingPipeline.get());
	commandList->bindRaytracingShaderParameters(raytracingPipeline.get(), &SPT, volatileHeap);
	
	for (uint32 i = 0; i < spp; ++i)
	{
		SPT.pushConstants("pushConstants", { i, spp });
		commandList->updateRaytracingRootConstants(raytracingPipeline.get(), &SPT);

		DispatchRaysDesc dispatchDesc{
			.raygenShaderTable = raygenShaderTable.get(),
			.missShaderTable   = missShaderTable.get(),
			.hitGroupTable     = hitGroupShaderTable.at(currFrame),
			.width             = passInput.sceneWidth,
			.height            = passInput.sceneHeight,
			.depth             = 1,
		};
		commandList->dispatchRays(dispatchDesc);

		GlobalBarrier globalBarrier{
			EBarrierSync::RAYTRACING | EBarrierSync::COMPUTE_SHADING, EBarrierSync::RAYTRACING | EBarrierSync::COMPUTE_SHADING,
			EBarrierAccess::UNORDERED_ACCESS, EBarrierAccess::UNORDERED_ACCESS,
		};
		commandList->barrier(0, nullptr, 0, nullptr, 1, &globalBarrier);
	}
}

void PathTracingMegaKernel::resizeHitGroupShaderTable(uint32 resourceIndex, const SceneProxy* scene)
{
	const uint32 totalRecords = scene->totalMeshSectionsLOD0;
	totalHitGroupShaderRecord[resourceIndex] = totalRecords;

	struct RootArguments
	{
		HitGroupPushConstants pushConstants;
	};

	hitGroupShaderTable[resourceIndex] = UniquePtr<RaytracingShaderTable>(
		device->createRaytracingShaderTable(
			raytracingPipeline.get(), totalRecords, sizeof(RootArguments), L"PathTracing_MegaKernel_HitGroupShaderTable"));

	for (uint32 i = 0; i < totalRecords; ++i)
	{
		RootArguments rootArguments{
			.pushConstants = HitGroupPushConstants{ .objectID = i }
		};

		hitGroupShaderTable[resourceIndex]->uploadRecord(i, PATH_TRACING_HIT_GROUP_NAME, &rootArguments, sizeof(rootArguments));
	}

	CYLOG(LogPathTracingMegaKernel, Log, L"Resize hit group shader table [%u]: %u records", resourceIndex, totalRecords);
}
