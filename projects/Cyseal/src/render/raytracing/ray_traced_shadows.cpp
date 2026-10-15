#include "ray_traced_shadows.h"

#include "render/static_mesh.h"
#include "render/gpu_scene.h"

#include "rhi/render_device.h"
#include "rhi/render_command.h"
#include "rhi/pipeline_state.h"
#include "rhi/gpu_resource.h"
#include "rhi/gpu_resource_view.h"
#include "rhi/vertex_buffer_pool.h"
#include "rhi/shader.h"
#include "rhi/hardware_raytracing.h"

#include "util/logging.h"

#define RAY_TRACED_SHADOWS_HIT_GROUP_NAME    L"RayTracedShadows_HitGroup"
#define RAY_TRACED_SHADOWS_HIT_CB_NAME       "g_hitGroupCB"

DEFINE_LOG_CATEGORY_STATIC(LogRayTracedShadows);

// Should match with RayPayload in ray_traced_shadows.hlsl.
struct RayPayload
{
	float  surfaceNormal[3];
	float  hitTime;
	uint32 objectID;
};
// Should match with MyAttributes in ray_traced_shadows.hlsl.
struct TriangleIntersectionAttributes
{
	float texcoord[2];
};
struct HitGroupPushConstants
{
	uint32 objectID; // item index in gpu scene buffer
};
static_assert(sizeof(HitGroupPushConstants) % 4 == 0);

void RayTracedShadowsPass::initialize(RenderDevice* inDevice)
{
	device = inDevice;
	if (isAvailable() == false)
	{
		CYLOG(LogDevice, Warning, L"HardwareRT is not available. Ray Traced Shadows will be disabled.");
		return;
	}

	// #todo-shadows: Force 2 if gonna implement soft shadows using temporal accumulation.
	const uint32 swapchainCount = device->maxFramesInFlight();

	rayPassDescriptor.initialize(L"RayTracedShadows_RayPass", swapchainCount, 0);

	totalHitGroupShaderRecord.resize(swapchainCount, 0);
	hitGroupShaderTable.initialize(swapchainCount);

	ShaderStage* raygenShader = device->createShader(EShaderStage::RT_RAYGEN_SHADER, "RTShadows_Raygen");
	ShaderStage* anyHitShader = device->createShader(EShaderStage::RT_ANYHIT_SHADER, "RTShadows_AnyHit");
	ShaderStage* closestHitShader = device->createShader(EShaderStage::RT_CLOSESTHIT_SHADER, "RTShadows_ClosestHit");
	ShaderStage* missShader = device->createShader(EShaderStage::RT_MISS_SHADER, "RTShadows_Miss");
	raygenShader->declarePushConstants();
	anyHitShader->declarePushConstants({ {RAY_TRACED_SHADOWS_HIT_CB_NAME, 1} });
	closestHitShader->declarePushConstants({ {RAY_TRACED_SHADOWS_HIT_CB_NAME, 1} });
	missShader->declarePushConstants();
	raygenShader->loadFromFile(L"ray_traced_shadows.hlsl", "MainRaygen");
	anyHitShader->loadFromFile(L"ray_traced_shadows.hlsl", "MainAnyHit");
	closestHitShader->loadFromFile(L"ray_traced_shadows.hlsl", "MainClosestHit");
	missShader->loadFromFile(L"ray_traced_shadows.hlsl", "MainMiss");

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
	};
	RaytracingPipelineStateObjectDesc pipelineDesc{
		.hitGroupName                 = RAY_TRACED_SHADOWS_HIT_GROUP_NAME,
		.hitGroupType                 = ERaytracingHitGroupType::Triangles,
		.raygenShader                 = raygenShader,
		.anyHitShader                 = anyHitShader,
		.closestHitShader             = closestHitShader,
		.missShader                   = missShader,
		.raygenLocalParameters        = {},
		.anyHitLocalParameters        = { RAY_TRACED_SHADOWS_HIT_CB_NAME },
		.closestHitLocalParameters    = { RAY_TRACED_SHADOWS_HIT_CB_NAME },
		.missLocalParameters          = {},
		.maxPayloadSizeInBytes        = sizeof(RayPayload),
		.maxAttributeSizeInBytes      = sizeof(TriangleIntersectionAttributes),
		.maxTraceRecursionDepth       = 1,
		.staticSamplers               = std::move(staticSamplers),
	};
	RTPSO = UniquePtr<RaytracingPipelineStateObject>(device->createRaytracingPipelineStateObject(pipelineDesc));

	// Raygen shader table
	{
		uint32 numShaderRecords = 1;
		raygenShaderTable = UniquePtr<RaytracingShaderTable>(
			device->createRaytracingShaderTable(RTPSO.get(), numShaderRecords, 0, L"RayGenShaderTable"));
		raygenShaderTable->uploadRecord(0, raygenShader, nullptr, 0);
	}
	// Miss shader table
	{
		uint32 numShaderRecords = 1;
		missShaderTable = UniquePtr<RaytracingShaderTable>(
			device->createRaytracingShaderTable(RTPSO.get(), numShaderRecords, 0, L"MissShaderTable"));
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

bool RayTracedShadowsPass::isAvailable() const
{
	return device->getRaytracingTier() != ERaytracingTier::NotSupported;
}

void RayTracedShadowsPass::renderRayTracedShadows(RenderCommandList* commandList, const FrameInfo& frameInfo, const RayTracedShadowsInput& passInput)
{
	auto scene               = passInput.scene;
	auto camera              = passInput.camera;
	auto sceneWidth          = passInput.sceneWidth;
	auto sceneHeight         = passInput.sceneHeight;
	auto gpuScene            = passInput.gpuScene;
	auto raytracingScene     = passInput.raytracingScene;
	auto sceneUniformBuffer  = passInput.sceneUniformBuffer;

	if (isAvailable() == false)
	{
		return;
	}
	if (gpuScene->getGPUSceneItemMaxCount() == 0)
	{
		// #todo-zero-size: Release resources if any.
		return;
	}
	GPUScene::MaterialDescriptorsDesc gpuSceneDesc = gpuScene->queryMaterialDescriptors();

	// -------------------------------------------------------------------
	// Phase: Setup

	// #todo-shadows: (frameInfo.frameID % 2) if gonna implement soft shadows using temporal accumulation.
	const uint32 resourceIndex = frameInfo.frameIndex;

	// -------------------------------------------------------------------
	// Phase: Raytracing

	// Resize hit group shader table if needed.
	{
		// #todo-lod: Raytracing does not support LOD...
		uint32 requiredRecordCount = scene->totalMeshSectionsLOD0;
		if (requiredRecordCount > totalHitGroupShaderRecord[resourceIndex])
		{
			resizeHitGroupShaderTable(resourceIndex, requiredRecordCount);
		}
	}

	commandList->setRaytracingPipelineState(RTPSO.get());

	// Bind global shader parameters.
	{
		ShaderParameterTable SPT{};
		SPT.constantBuffer("sceneUniform", sceneUniformBuffer);
		SPT.accelerationStructure("rtScene", raytracingScene->getSRV());
		SPT.byteAddressBuffer("gIndexBuffer", gIndexBufferPool->getByteAddressBufferView());
		SPT.byteAddressBuffer("gVertexBuffer", gVertexBufferPool->getByteAddressBufferView());
		SPT.structuredBuffer("gpuSceneBuffer", gpuScene->getGPUSceneBufferSRV());
		SPT.structuredBuffer("transformBuffer", passInput.gpuScene->getTransformBufferSRV());
		SPT.structuredBuffer("materialBuffer", gpuSceneDesc.materialBufferSRV);
		SPT.rwTexture("renderTarget", passInput.shadowMaskUAV);
		// Bindless
		SPT.texture("bindlessTextures", gpuSceneDesc.srvHeap, 0, gpuSceneDesc.srvCount);

		uint32 requiredVolatiles = SPT.totalDescriptors();
		DescriptorHeap* volatileHeap = rayPassDescriptor.resizeDescriptorHeap(resourceIndex, requiredVolatiles);

		commandList->bindRaytracingShaderParameters(RTPSO.get(), &SPT, volatileHeap);
	}

	DispatchRaysDesc dispatchDesc{
		.raygenShaderTable = raygenShaderTable.get(),
		.missShaderTable   = missShaderTable.get(),
		.hitGroupTable     = hitGroupShaderTable.at(resourceIndex),
		.width             = sceneWidth,
		.height            = sceneHeight,
		.depth             = 1,
	};
	commandList->dispatchRays(dispatchDesc);
}

void RayTracedShadowsPass::resizeHitGroupShaderTable(uint32 resourceIndex, uint32 maxRecords)
{
	totalHitGroupShaderRecord[resourceIndex] = maxRecords;

	struct RootArguments
	{
		HitGroupPushConstants pushConstants;
	};

	hitGroupShaderTable[resourceIndex] = UniquePtr<RaytracingShaderTable>(
		device->createRaytracingShaderTable(RTPSO.get(), maxRecords, sizeof(RootArguments), L"Shadows_HitGroupShaderTable"));

	for (uint32 i = 0; i < maxRecords; ++i)
	{
		RootArguments rootArguments{
			.pushConstants = HitGroupPushConstants{ .objectID = i }
		};

		hitGroupShaderTable[resourceIndex]->uploadRecord(i, RAY_TRACED_SHADOWS_HIT_GROUP_NAME, &rootArguments, sizeof(rootArguments));
	}

	CYLOG(LogRayTracedShadows, Log, L"Resize hit group shader table [%u]: %u records", resourceIndex, maxRecords);
}
