#include "path_tracing_pass.h"
#include "render/static_mesh.h"
#include "render/gpu_scene.h"
#include "render/svgf_pass.h"

#include "rhi/render_device.h"
#include "rhi/render_command.h"
#include "rhi/pipeline_state.h"
#include "rhi/gpu_resource.h"
#include "rhi/gpu_resource_view.h"
#include "rhi/shader.h"
#include "rhi/texture_manager.h"

#define PF_raytracing       EPixelFormat::R16G16B16A16_FLOAT
#define PF_colorHistory     EPixelFormat::R16G16B16A16_FLOAT
#define PF_momentHistory    EPixelFormat::R16G16B16A16_FLOAT
#define PF_finalColor       EPixelFormat::R16G16B16A16_FLOAT

static const uint32 MAX_FRAMES_IN_FLIGHT = 2;

// SVGF parameters
static const int32 BLUR_COUNT = 5;
static float const cPhi       = 4.0f;
static float const nPhi       = 128.0f;
static float const pPhi       = 1.0f;

DEFINE_LOG_CATEGORY_STATIC(LogPathTracing);

struct TemporalPassUniform
{
	uint32   screenSize[2];
	float    invScreenSize[2];
	uint32   bInvalidateHistory;
	uint32   bLimitHistory;
	uint32   _pad0;
	uint32   _pad1;
};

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

	directColorHistory.initialize(PF_colorHistory, ETextureAccessFlags::UAV | ETextureAccessFlags::SRV, L"RT_PathTracing_DirectColorHistory");
	directMomentHistory.initialize(PF_momentHistory, ETextureAccessFlags::UAV | ETextureAccessFlags::SRV, L"RT_PathTracing_DirectMomentHistory");
	giColorHistory.initialize(PF_colorHistory, ETextureAccessFlags::UAV | ETextureAccessFlags::SRV, L"RT_PathTracing_GiColorHistory");
	giMomentHistory.initialize(PF_momentHistory, ETextureAccessFlags::UAV | ETextureAccessFlags::SRV, L"RT_PathTracing_GiMomentHistory");

	megaKernel.initialize(device);
	wavefrontKernel.initialize(device);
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

	const uint32 currFrame = frameInfo.frameID % 2;
	const uint32 prevFrame = (frameInfo.frameID + 1) % 2;

	FinalMergeParams finalMergeParams{}; // Determined by passInput.mode

	bool bDebugOutputFromRaytracingKernel = false;
	if (passInput.kernel == EPathTracingKernel::MegaKernel)
	{
		executeMegaKernel(commandList, frameInfo, passInput);
	}
	else
	{
		auto passOutput = executeWavefrontKernel(commandList, frameInfo, passInput);
		bDebugOutputFromRaytracingKernel = passOutput.bDebugOutput;
	}

	if (bDebugOutputFromRaytracingKernel == false)
	{
		// Prev history could be thrown away by passInput.bSkipReprojection.
		executeTemporalReconstruction(commandList, frameInfo, passInput);

		const bool bSkipSpatial = (passInput.mode == EPathTracingMode::Offline || passInput.mode == EPathTracingMode::RealtimeDenoising)
			|| (passInput.mode == EPathTracingMode::RealtimeReconstruction && passInput.bSkipReconstruction);

		if (bSkipSpatial)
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
}

void PathTracingPass::initializeTemporalPipeline()
{
	temporalPassDescriptor.initialize(L"PathTracing_TemporalPass", MAX_FRAMES_IN_FLIGHT, sizeof(TemporalPassUniform));

	ShaderStage* shader = device->createShader(EShaderStage::COMPUTE_SHADER, "PathTracingTemporalCS");
	shader->declarePushConstants();
	shader->loadFromFile(L"pathtracing/path_tracing_temporal.hlsl", "mainCS");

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
	shader->loadFromFile(L"pathtracing/path_tracing_final_merge.hlsl", "mainCS");

	finalMergePipeline = UniquePtr<ComputePipelineState>(device->createComputePipelineState(
		ComputePipelineDesc{ .cs = shader, .nodeMask = 0 }
	));

	delete shader;
}

void PathTracingPass::executeMegaKernel(RenderCommandList* commandList, const FrameInfo& frameInfo, const PathTracingInput& passInput)
{
	SCOPED_DRAW_EVENT(commandList, PathTracingMegaKernel);

	PathTracingMegaKernel::PassInput megaKernelPassInput
	{
		.scene              = passInput.scene,
		.gpuScene           = passInput.gpuScene,
		.clearResourcePass  = passInput.clearResourcePass,
		.raytracingScene    = passInput.raytracingScene,
		.sceneWidth         = passInput.sceneWidth,
		.sceneHeight        = passInput.sceneHeight,
		.randomSeed         = passInput.randomSeed,
		.samplesPerPixel    = passInput.samplesPerPixel,
		.sceneUniformBuffer = passInput.sceneUniformBuffer,
		.sceneDepthSRV      = passInput.sceneDepthSRV,
		.skyboxSRV          = passInput.skyboxSRV,
		.raytracingTextures = { raytracingTextures[0].get(), raytracingTextures[1].get() },
		.raytracingUAVs     = { raytracingUAVs[0].get(), raytracingUAVs[1].get() },
	};

	megaKernel.executeKernel(commandList, frameInfo, megaKernelPassInput);
}

PathTracingWavefrontKernel::PassOutput PathTracingPass::executeWavefrontKernel(RenderCommandList* commandList, const FrameInfo& frameInfo, const PathTracingInput& passInput)
{
	SCOPED_DRAW_EVENT(commandList, PathTracingWavefrontKernel);

	PathTracingWavefrontKernel::PassInput wavefrontKernelPassInput
	{
		.scene                  = passInput.scene,
		.gpuScene               = passInput.gpuScene,
		.clearResourcePass      = passInput.clearResourcePass,
		.indirectDispatchHelper = passInput.indirectDispatchHelper,
		.raytracingScene        = passInput.raytracingScene,
		.renderTargetWidth      = passInput.sceneWidth,
		.renderTargetHeight     = passInput.sceneHeight,
		.randomSeed             = passInput.randomSeed,
		.samplesPerPixel        = passInput.samplesPerPixel,
		.sceneUniformBuffer     = passInput.sceneUniformBuffer,
		.sceneDepthSRV          = passInput.sceneDepthSRV,
		.skyboxSRV              = passInput.skyboxSRV,
		.raytracingTextures     = { raytracingTextures[0].get(), raytracingTextures[1].get() },
		.raytracingUAVs         = { raytracingUAVs[0].get(), raytracingUAVs[1].get() },
		.sceneColorTexture      = passInput.sceneColorTexture,
		.sceneColorUAV          = passInput.sceneColorUAV,
	};

	return wavefrontKernel.executeKernel(commandList, frameInfo, wavefrontKernelPassInput);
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
		.bInvalidateHistory = (passInput.bCameraHasMoved && passInput.mode == EPathTracingMode::Offline) || (passInput.bSkipReprojection && passInput.mode != EPathTracingMode::Offline),
		.bLimitHistory      = (passInput.mode == EPathTracingMode::RealtimeReconstruction) || (passInput.mode == EPathTracingMode::RealtimeDenoising),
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
