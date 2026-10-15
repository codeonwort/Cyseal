#include "path_tracing_pass.h"
#include "render/static_mesh.h"
#include "render/gpu_scene.h"
#include "render/svgf_pass.h"

#include "rhi/render_device.h"
#include "rhi/render_command.h"
#include "rhi/pipeline_state.h"
#include "rhi/gpu_resource.h"
#include "rhi/gpu_resource_view.h"
#include "rhi/vertex_buffer_pool.h"
#include "rhi/shader.h"
#include "rhi/texture_manager.h"
#include "rhi/hardware_raytracing.h"

// I don't call TraceRays() recursively, so this constant actually doesn't matter.
// Rather see MAX_BOUNCE in path_tracing.hlsl.
#define PATH_TRACING_MAX_RECURSION            2
#define PATH_TRACING_HIT_GROUP_NAME           L"PathTracing_HitGroup"
#define PATH_TRACING_HIT_GROUP_CB             "g_hitGroupCB"

#define SHADER_SOURCE_FILE                    L"path_tracing.hlsl"
#define MAIN_RAYGEN                           "MainRaygen"
#define MAIN_ANY_HIT                          "MainAnyHit"
#define MAIN_CLOSEST_HIT                      "MainClosestHit"
#define MAIN_MISS                             "MainMiss"

#define RANDOM_SEQUENCE_LENGTH                (64 * 64)

#define PF_raytracing                         EPixelFormat::R16G16B16A16_FLOAT
#define PF_colorHistory                       EPixelFormat::R16G16B16A16_FLOAT
#define PF_momentHistory                      EPixelFormat::R16G16B16A16_FLOAT
#define PF_finalColor                         EPixelFormat::R16G16B16A16_FLOAT

static const uint32 MAX_FRAMES_IN_FLIGHT = 2;

static const int32 BLUR_COUNT = 5;
static float const cPhi       = 4.0f;
static float const nPhi       = 128.0f;
static float const pPhi       = 1.0f;

DEFINE_LOG_CATEGORY_STATIC(LogPathTracing);

struct RayPassUniform
{
	float    randFloats0[RANDOM_SEQUENCE_LENGTH];
	float    randFloats1[RANDOM_SEQUENCE_LENGTH];
	uint32   renderTargetWidth;
	uint32   renderTargetHeight;
};
struct TemporalPassUniform
{
	uint32   screenSize[2];
	float    invScreenSize[2];
	uint32   bInvalidateHistory;
	uint32   bLimitHistory;
	uint32   _pad0;
	uint32   _pad1;
};

// Just to calculate size in bytes.
// Should match with RayPayload in path_tracing.hlsl.
struct RayPayload
{
	float  surfaceNormal[3];
	float  roughness;
	float  albedo[3];
	float  hitTime;
	float  emission[3];
	uint32 objectID;
	float  metalMask;
	uint32 materialID;
	float  indexOfRefraction;
	uint32 _pad0;
	float  transmittance[3];
	uint32 _pad1;
};
// Just to calculate size in bytes.
// Should match with IntersectionAttributes in path_tracing.hlsl.
struct TriangleIntersectionAttributes
{
	float texcoord[2];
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
static StaticSamplerDesc getPointSamplerDesc()
{
	return StaticSamplerDesc{
		.name             = "pointSampler",
		.filter           = ETextureFilter::MIN_MAG_MIP_POINT,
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

void PathTracingPass::initialize(RenderDevice* inDevice)
{
	device = inDevice;
	if (isAvailable() == false)
	{
		CYLOG(LogDevice, Warning, L"HardwareRT is not available. Path Tracing will be disabled.");
		return;
	}

	rng = RNG<float>(0.0f, 1.0f);

	initializeRaytracingPipeline();
	initializeTemporalPipeline();
	initializeFinalMergePipeline();
}

bool PathTracingPass::isAvailable() const
{
	return device->getRaytracingTier() != ERaytracingTier::NotSupported;
}

void PathTracingPass::renderPathTracing(RenderCommandList* commandList, const FrameInfo& frameInfo, const PathTracingInput& passInput)
{
	if (isAvailable() == false)
	{
		return;
	}
	if (passInput.gpuScene->getGPUSceneItemMaxCount() == 0)
	{
		// #todo-zero-size: Release resources if any.
		return;
	}

	resizeTextures(commandList, passInput.sceneWidth, passInput.sceneHeight);

	if (passInput.randomSeed > 0)
	{
		rng.resetSeed(passInput.randomSeed);
	}

	const uint32 currFrame = frameInfo.frameID % 2;
	const uint32 prevFrame = (frameInfo.frameID + 1) % 2;

	FinalMergeParams finalMergeParams{}; // Determined by passInput.mode

	if (passInput.kernel == EPathTracingKernel::MegaKernel)
	{
		executeMegaKernel(commandList, frameInfo, passInput);
	}
	else
	{
		// #todo-pathtracing: Implement wavefront kernel.
	}

	executeTemporalReconstruction(commandList, frameInfo, passInput);

	if (passInput.mode == EPathTracingMode::Offline || passInput.mode == EPathTracingMode::RealtimeDenoising)
	{
		// Skip spatial filter and use the result of temporal reconstruction.
		finalMergeParams.inputTexture0 = directColorHistory.getTexture(currFrame);
		finalMergeParams.inputUAV0     = directColorHistory.getUAV(currFrame);
		finalMergeParams.inputTexture1 = giColorHistory.getTexture(currFrame);
		finalMergeParams.inputUAV1     = giColorHistory.getUAV(currFrame);
	}
	else
	{
		executeVarianceGuidedFilter(commandList, frameInfo, passInput);

		finalMergeParams.inputTexture0 = finalTextures[0].get();
		finalMergeParams.inputUAV0     = finalUAVs[0].get();
		finalMergeParams.inputTexture1 = finalTextures[1].get();
		finalMergeParams.inputUAV1     = finalUAVs[1].get();
	}
	
	executeFinalMerge(commandList, frameInfo, passInput, finalMergeParams);
}

void PathTracingPass::initializeRaytracingPipeline()
{
	rayPassDescriptor.initialize(L"PathTracing_RayPass", MAX_FRAMES_IN_FLIGHT, sizeof(RayPassUniform));

	totalHitGroupShaderRecord.resize(MAX_FRAMES_IN_FLIGHT, 0);
	hitGroupShaderTable.initialize(MAX_FRAMES_IN_FLIGHT);

	directColorHistory.initialize(PF_colorHistory, ETextureAccessFlags::UAV | ETextureAccessFlags::SRV, L"RT_PathTracing_DirectColorHistory");
	directMomentHistory.initialize(PF_momentHistory, ETextureAccessFlags::UAV | ETextureAccessFlags::SRV, L"RT_PathTracing_DirectMomentHistory");

	giColorHistory.initialize(PF_colorHistory, ETextureAccessFlags::UAV | ETextureAccessFlags::SRV, L"RT_PathTracing_GiColorHistory");
	giMomentHistory.initialize(PF_momentHistory, ETextureAccessFlags::UAV | ETextureAccessFlags::SRV, L"RT_PathTracing_GiMomentHistory");

	// Raytracing pipeline
	{
		// Shaders
		ShaderStage* raygenShader = device->createShader(EShaderStage::RT_RAYGEN_SHADER, "PathTracing_Raygen");
		ShaderStage* anyHitShader = device->createShader(EShaderStage::RT_ANYHIT_SHADER, "PathTracing_AnyHit");
		ShaderStage* closestHitShader = device->createShader(EShaderStage::RT_CLOSESTHIT_SHADER, "PathTracing_ClosestHit");
		ShaderStage* missShader = device->createShader(EShaderStage::RT_MISS_SHADER, "PathTracing_Miss");
		raygenShader->declarePushConstants();
		anyHitShader->declarePushConstants({ {PATH_TRACING_HIT_GROUP_CB, 1} });
		closestHitShader->declarePushConstants({ {PATH_TRACING_HIT_GROUP_CB, 1} });
		missShader->declarePushConstants();
		raygenShader->loadFromFile(SHADER_SOURCE_FILE, MAIN_RAYGEN);
		anyHitShader->loadFromFile(SHADER_SOURCE_FILE, MAIN_ANY_HIT);
		closestHitShader->loadFromFile(SHADER_SOURCE_FILE, MAIN_CLOSEST_HIT);
		missShader->loadFromFile(SHADER_SOURCE_FILE, MAIN_MISS);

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
}

void PathTracingPass::initializeTemporalPipeline()
{
	temporalPassDescriptor.initialize(L"PathTracing_TemporalPass", MAX_FRAMES_IN_FLIGHT, sizeof(TemporalPassUniform));

	ShaderStage* shader = device->createShader(EShaderStage::COMPUTE_SHADER, "PathTracingTemporalCS");
	shader->declarePushConstants();
	shader->loadFromFile(L"path_tracing_temporal.hlsl", "mainCS");

	std::vector<StaticSamplerDesc> staticSamplers = {
		getLinearSamplerDesc(),
		getPointSamplerDesc(),
	};
	temporalPipeline = UniquePtr<ComputePipelineState>(device->createComputePipelineState(
		ComputePipelineDesc{
			.cs             = shader,
			.nodeMask       = 0,
			.staticSamplers = std::move(staticSamplers),
		}
	));

	delete shader;
}

void PathTracingPass::initializeFinalMergePipeline()
{
	finalMergePassDescriptor.initialize(L"PathTracing_FinalMergePass", MAX_FRAMES_IN_FLIGHT, 0);

	ShaderStage* shader = device->createShader(EShaderStage::COMPUTE_SHADER, "PathTracingFinalMergeCS");
	shader->declarePushConstants({ {"pushConstants", 2} });
	shader->loadFromFile(L"path_tracing_final_merge.hlsl", "mainCS");

	finalMergePipeline = UniquePtr<ComputePipelineState>(device->createComputePipelineState(
		ComputePipelineDesc{ .cs = shader, .nodeMask = 0 }
	));

	delete shader;
}

void PathTracingPass::executeMegaKernel(RenderCommandList* commandList, const FrameInfo& frameInfo, const PathTracingInput& passInput)
{
	SCOPED_DRAW_EVENT(commandList, PathTracingMegaKernel);

	auto scene              = passInput.scene;
	auto sceneWidth         = passInput.sceneWidth;
	auto sceneHeight        = passInput.sceneHeight;
	auto gpuSceneDesc       = passInput.gpuScene->queryMaterialDescriptors();

	const uint32 currFrame  = frameInfo.frameID % 2;
	const uint32 prevFrame  = (frameInfo.frameID + 1) % 2;

	// Update uniforms.
	{
		RayPassUniform* uboData = new RayPassUniform;

		for (uint32 i = 0; i < RANDOM_SEQUENCE_LENGTH; ++i)
		{
			uboData->randFloats0[i] = rng.get();
			uboData->randFloats1[i] = rng.get();
		}
		uboData->renderTargetWidth = sceneWidth;
		uboData->renderTargetHeight = sceneHeight;

		auto uniformCBV = rayPassDescriptor.getUniformCBV(currFrame);
		uniformCBV->writeToGPU(commandList, uboData, sizeof(RayPassUniform));

		delete uboData;
	}

	// Resize hit group shader table if needed.
	if (scene->bRebuildGPUScene || hitGroupShaderTable[currFrame] == nullptr)
	{
		resizeHitGroupShaderTable(currFrame, scene);
	}

	commandList->setRaytracingPipelineState(RTPSO.get());

	TextureBarrierAuto textureBarriers[] = {
		TextureBarrierAuto::toUnorderedAccess(raytracingTextures[0].get(), EBarrierSync::COMPUTE_SHADING),
		TextureBarrierAuto::toUnorderedAccess(raytracingTextures[1].get(), EBarrierSync::COMPUTE_SHADING),
	};
	commandList->barrierAuto(0, nullptr, _countof(textureBarriers), textureBarriers, 0, nullptr);

	// Bind global shader parameters.
	{
		ConstantBufferView* uniformCBV = rayPassDescriptor.getUniformCBV(currFrame);

		ShaderParameterTable SPT{};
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
		SPT.rwTexture("rwRaytracingTexture0", raytracingUAVs[0].get());
		SPT.rwTexture("rwRaytracingTexture1", raytracingUAVs[1].get());
		// Bindless
		SPT.texture("bindlessTextures", gpuSceneDesc.srvHeap, 0, gpuSceneDesc.srvCount);

		uint32 requiredVolatiles = SPT.totalDescriptors();
		DescriptorHeap* volatileHeap = rayPassDescriptor.resizeDescriptorHeap(currFrame, requiredVolatiles);

		commandList->bindRaytracingShaderParameters(RTPSO.get(), &SPT, volatileHeap);
	}
	
	DispatchRaysDesc dispatchDesc{
		.raygenShaderTable = raygenShaderTable.get(),
		.missShaderTable   = missShaderTable.get(),
		.hitGroupTable     = hitGroupShaderTable.at(currFrame),
		.width             = sceneWidth,
		.height            = sceneHeight,
		.depth             = 1,
	};
	commandList->dispatchRays(dispatchDesc);
}

void PathTracingPass::executeTemporalReconstruction(RenderCommandList* commandList, const FrameInfo& frameInfo, const PathTracingInput& passInput)
{
	SCOPED_DRAW_EVENT(commandList, PathTracingTemporal);

	const uint32 currFrame = frameInfo.frameID % 2;
	const uint32 prevFrame = (frameInfo.frameID + 1) % 2;

	auto currentDirectColorTexture  = directColorHistory.getTexture(currFrame);
	auto currentDirectColorUAV      = directColorHistory.getUAV(currFrame);
	auto prevDirectColorTexture     = directColorHistory.getTexture(prevFrame);
	auto prevDirectColorSRV         = directColorHistory.getSRV(prevFrame);

	auto currentGiColorTexture      = giColorHistory.getTexture(currFrame);
	auto currentGiColorUAV          = giColorHistory.getUAV(currFrame);
	auto prevGiColorTexture         = giColorHistory.getTexture(prevFrame);
	auto prevGiColorSRV             = giColorHistory.getSRV(prevFrame);

	auto currentDirectMomentTexture = directMomentHistory.getTexture(currFrame);
	auto currentDirectMomentUAV     = directMomentHistory.getUAV(currFrame);
	auto prevDirectMomentTexture    = directMomentHistory.getTexture(prevFrame);
	auto prevDirectMomentSRV        = directMomentHistory.getSRV(prevFrame);

	auto currentGiMomentTexture     = giMomentHistory.getTexture(currFrame);
	auto currentGiMomentUAV         = giMomentHistory.getUAV(currFrame);
	auto prevGiMomentTexture        = giMomentHistory.getTexture(prevFrame);
	auto prevGiMomentSRV            = giMomentHistory.getSRV(prevFrame);

	TemporalPassUniform uboData{
		.screenSize         = { historyWidth, historyHeight },
		.invScreenSize      = { 1.0f / (float)historyWidth, 1.0f / (float)historyHeight },
		.bInvalidateHistory = passInput.bCameraHasMoved && passInput.mode == EPathTracingMode::Offline,
		.bLimitHistory      = passInput.mode == EPathTracingMode::Realtime,
	};
	auto uniformCBV = temporalPassDescriptor.getUniformCBV(currFrame);
	uniformCBV->writeToGPU(commandList, &uboData, sizeof(TemporalPassUniform));

	TextureBarrierAuto textureBarriers[] = {
		TextureBarrierAuto::toShaderResource(raytracingTextures[0].get(), EBarrierSync::COMPUTE_SHADING),
		TextureBarrierAuto::toShaderResource(raytracingTextures[1].get(), EBarrierSync::COMPUTE_SHADING),
		TextureBarrierAuto::toShaderResource(prevDirectColorTexture, EBarrierSync::COMPUTE_SHADING),
		TextureBarrierAuto::toShaderResource(prevGiColorTexture, EBarrierSync::COMPUTE_SHADING),
		TextureBarrierAuto::toShaderResource(prevDirectMomentTexture, EBarrierSync::COMPUTE_SHADING),
		TextureBarrierAuto::toShaderResource(prevGiMomentTexture, EBarrierSync::COMPUTE_SHADING),
		TextureBarrierAuto::toUnorderedAccess(currentDirectColorTexture, EBarrierSync::COMPUTE_SHADING),
		TextureBarrierAuto::toUnorderedAccess(currentGiColorTexture, EBarrierSync::COMPUTE_SHADING),
		TextureBarrierAuto::toUnorderedAccess(currentDirectMomentTexture, EBarrierSync::COMPUTE_SHADING),
		TextureBarrierAuto::toUnorderedAccess(currentGiMomentTexture, EBarrierSync::COMPUTE_SHADING),
	};
	commandList->barrierAuto(0, nullptr, _countof(textureBarriers), textureBarriers, 0, nullptr);

	ShaderParameterTable SPT{};
	SPT.constantBuffer("sceneUniform", passInput.sceneUniformBuffer);
	SPT.constantBuffer("passUniform", uniformCBV);
	SPT.texture("sceneDepthTexture", passInput.sceneDepthSRV);
	SPT.texture("raytracingTexture0", raytracingSRVs[0].get());
	SPT.texture("raytracingTexture1", raytracingSRVs[1].get());
	SPT.texture("prevSceneDepthTexture", passInput.prevSceneDepthSRV);
	SPT.texture("prevDirectColorTexture", prevDirectColorSRV);
	SPT.texture("prevDirectMomentTexture", prevDirectMomentSRV);
	SPT.texture("prevGiColorTexture", prevGiColorSRV);
	SPT.texture("prevGiMomentTexture", prevGiMomentSRV);
	SPT.texture("velocityMapTexture", passInput.velocityMapSRV);
	SPT.rwTexture("currentDirectColorTexture", currentDirectColorUAV);
	SPT.rwTexture("currentDirectMomentTexture", currentDirectMomentUAV);
	SPT.rwTexture("currentGiColorTexture", currentGiColorUAV);
	SPT.rwTexture("currentGiMomentTexture", currentGiMomentUAV);

	uint32 requiredVolatiles = SPT.totalDescriptors();
	DescriptorHeap* volatileHeap = temporalPassDescriptor.resizeDescriptorHeap(currFrame, requiredVolatiles);

	commandList->setComputePipelineState(temporalPipeline.get());
	commandList->bindComputeShaderParameters(temporalPipeline.get(), &SPT, volatileHeap);

	uint32 dispatchX = (historyWidth + 7) / 8;
	uint32 dispatchY = (historyHeight + 7) / 8;
	commandList->dispatchCompute(dispatchX, dispatchY, 1);
}

void PathTracingPass::executeVarianceGuidedFilter(RenderCommandList* commandList, const FrameInfo& frameInfo, const PathTracingInput& passInput)
{
	SCOPED_DRAW_EVENT(commandList, PathTracingDenoising);

	const uint32 currFrame = frameInfo.frameID % 2;
	const uint32 prevFrame = (frameInfo.frameID + 1) % 2;

	auto currentDirectColorTexture  = directColorHistory.getTexture(currFrame);
	auto currentDirectColorUAV      = directColorHistory.getUAV(currFrame);

	auto currentGiColorTexture      = giColorHistory.getTexture(currFrame);
	auto currentGiColorUAV          = giColorHistory.getUAV(currFrame);

	auto currentDirectMomentTexture = directMomentHistory.getTexture(currFrame);
	auto currentDirectMomentSRV     = directMomentHistory.getSRV(currFrame);

	auto currentGiMomentTexture     = giMomentHistory.getTexture(currFrame);
	auto currentGiMomentSRV         = giMomentHistory.getSRV(currFrame);

	TextureBarrierAuto textureBarriers[] = {
		TextureBarrierAuto::toUnorderedAccess(currentDirectColorTexture, EBarrierSync::COMPUTE_SHADING),
		TextureBarrierAuto::toShaderResource(currentDirectMomentTexture, EBarrierSync::COMPUTE_SHADING),
		TextureBarrierAuto::toUnorderedAccess(currentGiColorTexture, EBarrierSync::COMPUTE_SHADING),
		TextureBarrierAuto::toShaderResource(currentGiMomentTexture, EBarrierSync::COMPUTE_SHADING),
		TextureBarrierAuto::toUnorderedAccess(finalTextures[0].get(), EBarrierSync::COMPUTE_SHADING),
		TextureBarrierAuto::toUnorderedAccess(finalTextures[1].get(), EBarrierSync::COMPUTE_SHADING),
	};
	commandList->barrierAuto(0, nullptr, _countof(textureBarriers), textureBarriers, 0, nullptr);

	SVGFPassInput directBlurPassInput{
		.imageWidth      = passInput.sceneWidth,
		.imageHeight     = passInput.sceneHeight,
		.blurCount       = BLUR_COUNT,
		.cPhi            = cPhi,
		.nPhi            = nPhi,
		.pPhi            = pPhi,
		.sceneUniformCBV = passInput.sceneUniformBuffer,
		.inColorTexture  = currentDirectColorTexture,
		.inColorUAV      = currentDirectColorUAV,
		.inMomentTexture = currentDirectMomentTexture,
		.inMomentSRV     = currentDirectMomentSRV,
		.inSceneDepthSRV = passInput.sceneDepthSRV,
		.inGBufferSRVs   = { passInput.gbufferSRVs[0], passInput.gbufferSRVs[1], passInput.gbufferSRVs[2] },
		.outColorTexture = finalTextures[0].get(),
		.outColorUAV     = finalUAVs[0].get(),
		.feedbackPhase   = 1, // Copy the result of first iteration back to color history.
	};
	passInput.svgfPass->renderSVGF(commandList, frameInfo, directBlurPassInput);

	SVGFPassInput giBlurPassInput{
		.imageWidth      = passInput.sceneWidth,
		.imageHeight     = passInput.sceneHeight,
		.blurCount       = BLUR_COUNT,
		.cPhi            = cPhi,
		.nPhi            = nPhi,
		.pPhi            = pPhi,
		.sceneUniformCBV = passInput.sceneUniformBuffer,
		.inColorTexture  = currentGiColorTexture,
		.inColorUAV      = currentGiColorUAV,
		.inMomentTexture = currentGiMomentTexture,
		.inMomentSRV     = currentGiMomentSRV,
		.inSceneDepthSRV = passInput.sceneDepthSRV,
		.inGBufferSRVs   = { passInput.gbufferSRVs[0], passInput.gbufferSRVs[1], passInput.gbufferSRVs[2] },
		.outColorTexture = finalTextures[1].get(),
		.outColorUAV     = finalUAVs[1].get(),
		.feedbackPhase   = 1, // Copy the result of first iteration back to color history.
	};
	passInput.svgfPass->renderSVGF(commandList, frameInfo, giBlurPassInput);
}

void PathTracingPass::executeFinalMerge(RenderCommandList* commandList, const FrameInfo& frameInfo, const PathTracingInput& passInput, const FinalMergeParams& mergeParams)
{
	SCOPED_DRAW_EVENT(commandList, PathTracingFinalMerge);

	const uint32 currFrame = frameInfo.frameID % 2;
	const uint32 prevFrame = (frameInfo.frameID + 1) % 2;

	TextureBarrierAuto textureBarriers[] = {
		TextureBarrierAuto::toUnorderedAccess(mergeParams.inputTexture0, EBarrierSync::COMPUTE_SHADING),
		TextureBarrierAuto::toUnorderedAccess(mergeParams.inputTexture1, EBarrierSync::COMPUTE_SHADING),
		TextureBarrierAuto::toUnorderedAccess(passInput.sceneColorTexture, EBarrierSync::COMPUTE_SHADING),
	};
	commandList->barrierAuto(0, nullptr, _countof(textureBarriers), textureBarriers, 0, nullptr);

	ShaderParameterTable SPT{};
	SPT.pushConstants("pushConstants", { passInput.sceneWidth, passInput.sceneHeight });
	SPT.rwTexture("inputTexture0", mergeParams.inputUAV0);
	SPT.rwTexture("inputTexture1", mergeParams.inputUAV1);
	SPT.rwTexture("outputTexture", passInput.sceneColorUAV);

	ComputePipelineState* pipelineState = finalMergePipeline.get();
	DescriptorHeap* volatileHeap = finalMergePassDescriptor.resizeDescriptorHeap(currFrame, SPT.totalDescriptors());

	commandList->setComputePipelineState(pipelineState);
	commandList->bindComputeShaderParameters(pipelineState, &SPT, volatileHeap);

	uint32 dispatchX = (historyWidth + 7) / 8;
	uint32 dispatchY = (historyHeight + 7) / 8;
	commandList->dispatchCompute(dispatchX, dispatchY, 1);
}

void PathTracingPass::resizeTextures(RenderCommandList* commandList, uint32 newWidth, uint32 newHeight)
{
	if (historyWidth == newWidth && historyHeight == newHeight)
	{
		return;
	}
	historyWidth = newWidth;
	historyHeight = newHeight;

	directColorHistory.resizeTextures(commandList, historyWidth, historyHeight);
	directMomentHistory.resizeTextures(commandList, historyWidth, historyHeight);

	giColorHistory.resizeTextures(commandList, historyWidth, historyHeight);
	giMomentHistory.resizeTextures(commandList, historyWidth, historyHeight);

	const TextureCreateParams rayTexDesc = TextureCreateParams::texture2D(
		PF_raytracing, ETextureAccessFlags::SRV | ETextureAccessFlags::UAV, historyWidth, historyHeight);

	for (uint32 i = 0; i < 2; ++i)
	{
		commandList->enqueueDeferredDealloc(raytracingTextures[i].release(), true);

		std::wstring debugName = L"RT_PathTracing_RaytracingTexture" + std::to_wstring(i);

		raytracingTextures[i] = UniquePtr<Texture>(device->createTexture(rayTexDesc));
		raytracingTextures[i]->setDebugName(debugName.data());

		raytracingSRVs[i] = UniquePtr<ShaderResourceView>(device->createSRV(raytracingTextures[i].get(),
			ShaderResourceViewDesc{
				.format              = rayTexDesc.format,
				.viewDimension       = ESRVDimension::Texture2D,
				.texture2D           = Texture2DSRVDesc{
					.mostDetailedMip = 0,
					.mipLevels       = rayTexDesc.mipLevels,
					.planeSlice      = 0,
					.minLODClamp     = 0.0f,
				},
			}
		));
		raytracingUAVs[i] = UniquePtr<UnorderedAccessView>(device->createUAV(raytracingTextures[i].get(),
			UnorderedAccessViewDesc{
				.format         = rayTexDesc.format,
				.viewDimension  = EUAVDimension::Texture2D,
				.texture2D      = Texture2DUAVDesc{ .mipSlice = 0, .planeSlice = 0 },
			}
		));
	}

	const TextureCreateParams finalTexDesc = TextureCreateParams::texture2D(
		PF_finalColor, ETextureAccessFlags::UAV, historyWidth, historyHeight);

	for (uint32 i = 0; i < 2; ++i)
	{
		commandList->enqueueDeferredDealloc(finalTextures[i].release(), true);

		std::wstring debugName = L"RT_PathTracing_FinalTexture" + std::to_wstring(i);

		finalTextures[i] = UniquePtr<Texture>(device->createTexture(finalTexDesc));
		finalTextures[i]->setDebugName(debugName.data());

		finalUAVs[i] = UniquePtr<UnorderedAccessView>(device->createUAV(finalTextures[i].get(),
			UnorderedAccessViewDesc{
				.format         = finalTexDesc.format,
				.viewDimension  = EUAVDimension::Texture2D,
				.texture2D      = Texture2DUAVDesc{ .mipSlice = 0, .planeSlice = 0 },
			}
		));
	}
}

void PathTracingPass::resizeHitGroupShaderTable(uint32 resourceIndex, const SceneProxy* scene)
{
	const uint32 totalRecords = scene->totalMeshSectionsLOD0;
	totalHitGroupShaderRecord[resourceIndex] = totalRecords;

	struct RootArguments
	{
		HitGroupPushConstants pushConstants;
	};

	hitGroupShaderTable[resourceIndex] = UniquePtr<RaytracingShaderTable>(
		device->createRaytracingShaderTable(
			RTPSO.get(), totalRecords, sizeof(RootArguments), L"PathTracing_HitGroupShaderTable"));

	for (uint32 i = 0; i < totalRecords; ++i)
	{
		RootArguments rootArguments{
			.pushConstants = HitGroupPushConstants{ .objectID = i }
		};

		hitGroupShaderTable[resourceIndex]->uploadRecord(i, PATH_TRACING_HIT_GROUP_NAME, &rootArguments, sizeof(rootArguments));
	}

	CYLOG(LogPathTracing, Log, L"Resize hit group shader table [%u]: %u records", resourceIndex, totalRecords);
}
