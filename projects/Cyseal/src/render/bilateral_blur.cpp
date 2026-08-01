#include "bilateral_blur.h"
#include "rhi/render_device.h"
#include "rhi/render_command.h"

// #todo-renderer: scratch texture format
#define PF_scratch  EPixelFormat::R16G16B16A16_FLOAT
#define PF_variance EPixelFormat::R16_FLOAT

// This is not the max invocation count of renderBilateralBlur() per frame, probably less than that.
// Each renderBilateralBlur() call requires N blur count, where N is given by BilateralBlurInput::blurCount.
#define MAX_BLUR_COUNT_PER_FRAME 256

struct SimpleBlurPassUniform
{
	float     kernelAndOffset[4 * 49]; // (kernel, offsetX, offsetY, _unused)
	float     cPhi;
	float     nPhi;
	float     pPhi;
	float     _pad0;
	uint32    textureWidth;
	uint32    textureHeight;
	uint32    _pad1;
	uint32    _pad2;
};

struct SVGFPassUniform
{
	float     kernelAndOffset[4 * 25];
	float     cPhi;
	float     nPhi;
	float     pPhi;
	float     _pad0;
	uint32    textureWidth;
	uint32    textureHeight;
	uint32    bSkipBlur;
	uint32    lastPhase;
};

void BilateralBlur::initialize(RenderDevice* inDevice)
{
	device = inDevice;
	maxBlursPerFrame = MAX_BLUR_COUNT_PER_FRAME;

	const uint32 maxFramesInFlight = device->maxFramesInFlight();

	initPassDescriptor.initialize(L"BilateralBlurInit", maxFramesInFlight, 0);
	simpleBlurPassDescriptor.initialize(L"BilateralBlurSimple", maxFramesInFlight, sizeof(SimpleBlurPassUniform));
	varianceGuidedFilterPassDescriptor.initialize(L"BilateralBlurStep", maxFramesInFlight, sizeof(SVGFPassUniform));

	// Init pipeline
	{
		ShaderStage* shader = device->createShader(EShaderStage::COMPUTE_SHADER, "BilateralBlurInitCS");
		shader->declarePushConstants({ { "pushConstants", 2 } });
		shader->loadFromFile(L"bilateral_blur_init.hlsl", "mainCS");

		initPipelineState = UniquePtr<ComputePipelineState>(device->createComputePipelineState(
			ComputePipelineDesc{ .cs = shader, .nodeMask = 0 }
		));

		delete shader;
	}

	// SimpleBlur pipeline
	{
		ShaderStage* shader = device->createShader(EShaderStage::COMPUTE_SHADER, "BilateralBlurSimpleCS");
		shader->declarePushConstants();
		shader->loadFromFile(L"bilateral_blur_7x7.hlsl", "mainCS");

		simpleBlurPipelineState = UniquePtr<ComputePipelineState>(device->createComputePipelineState(
			ComputePipelineDesc{ .cs = shader, .nodeMask = 0 }
		));

		delete shader;

		CommandSignatureDesc commandSignatureDesc{
			.argumentDescs = { IndirectArgumentDesc{ .type = EIndirectArgumentType::DISPATCH, }, },
			.nodeMask = 0,
		};
		simpleBlurCommandSignature = UniquePtr<CommandSignature>(device->createCommandSignature(commandSignatureDesc, (ComputePipelineState*)nullptr));
		simpleBlurCommandGenerator = UniquePtr<IndirectCommandGenerator>(device->createIndirectCommandGenerator(commandSignatureDesc, 1));
	}

	// VarianceGuidedFilter pipeline
	{
		ShaderStage* shader = device->createShader(EShaderStage::COMPUTE_SHADER, "VarianceGuidedFilterCS");
		shader->declarePushConstants({ { "pushConstants", 2} });
		shader->loadFromFile(L"bilateral_blur.hlsl", "mainCS");

		varianceGuidedFilterPipelineState = UniquePtr<ComputePipelineState>(device->createComputePipelineState(
			ComputePipelineDesc{ .cs = shader, .nodeMask = 0 }
		));

		delete shader;
	}

	{
		int32 k = 0;
		float kernel1D[3] = { 1.0f, 2.0f / 3.0f, 1.0f / 6.0f };
		for (int32 y = -2; y <= 2; ++y)
		{
			for (int32 x = -2; x <= 2; ++x)
			{
				gaussianKernel5x5[k * 4 + 0] = kernel1D[std::abs(x)] * kernel1D[std::abs(y)];
				gaussianKernel5x5[k * 4 + 1] = (float)x;
				gaussianKernel5x5[k * 4 + 2] = (float)y;
				gaussianKernel5x5[k * 4 + 3] = 0.0f;
				++k;
			}
		}
	}
	{
		int32 k = 0;
		// https://demofox.org/gauss.html (sigma = 1.0, support = 0.9)
		float kernel1D[7] = { 0.0060f, 0.0606f, 0.2418f, 0.3831f, 0.2418f, 0.0606f, 0.0060f };
		for (int32 y = -3; y <= 3; ++y)
		{
			for (int32 x = -3; x <= 3; ++x)
			{
				gaussianKernel7x7[k * 4 + 0] = kernel1D[std::abs(x)] * kernel1D[std::abs(y)];
				gaussianKernel7x7[k * 4 + 1] = (float)x;
				gaussianKernel7x7[k * 4 + 2] = (float)y;
				gaussianKernel7x7[k * 4 + 3] = 0.0f;
				++k;
			}
		}
	}
}

void BilateralBlur::resetPerFrameResources(const FrameInfo& frameInfo)
{
	initDescriptorTracker.reset();
	simpleBlurDescriptorTracker.reset();
	varianceGuidedFilterDescriptorTracker.reset();
	currentNumBlurs = 0;

	// #todo-rhi: Now it's distant from actual SPT setup, more error prone.
	uint32 requiredVolatiles = 0;
	requiredVolatiles += 1; // pushConstants
	requiredVolatiles += 1; // momentTexture
	requiredVolatiles += 2; // rwTileCoordBuffer, rwTileCounterBuffer
	requiredVolatiles += 1; // rwVarianceTexture
	initPassDescriptor.resizeDescriptorHeap(frameInfo, requiredVolatiles * maxBlursPerFrame);

	requiredVolatiles = 0;
	requiredVolatiles += 1; // sceneUniform
	requiredVolatiles += 1; // passUniform
	requiredVolatiles += 1; // inTileCoordBuffer
	requiredVolatiles += 2; // inGBuffer0Texture, inGBuffer1Texture
	requiredVolatiles += 1; // inHistoryTexture
	requiredVolatiles += 1; // inDepthTexture
	requiredVolatiles += 1; // inColorTexture
	requiredVolatiles += 1; // outColorTexture
	simpleBlurPassDescriptor.resizeDescriptorHeap(frameInfo, requiredVolatiles * maxBlursPerFrame);

	requiredVolatiles = 0;
	requiredVolatiles += 1; // pushConstants
	requiredVolatiles += 1; // sceneUniform
	requiredVolatiles += 1; // blurUniform
	requiredVolatiles += 3; // inDepthTexture, inGBuffer0Texture, inGBuffer1Texture
	requiredVolatiles += 2; // inColorTexture, outColorTexture
	requiredVolatiles += 2; // inVarianceTexture, outVarianceTexture
	varianceGuidedFilterPassDescriptor.resizeDescriptorHeap(frameInfo, requiredVolatiles * maxBlursPerFrame);
}

void BilateralBlur::renderBilateralBlur(RenderCommandList* commandList, const FrameInfo& frameInfo, const BilateralBlurInput& passInput)
{
	SCOPED_DRAW_EVENT(commandList, BilateralBlur);

	CHECK(currentNumBlurs + (uint32)passInput.blurCount <= maxBlursPerFrame);
	currentNumBlurs += (uint32)passInput.blurCount;

	resizeTexture(commandList, passInput.imageWidth, passInput.imageHeight);

	initPhase(commandList, frameInfo, passInput);
	simpleBlurPhase(commandList, frameInfo, passInput);
	varianceGuidedFilterPhase(commandList, frameInfo, passInput);
}

void BilateralBlur::resizeTexture(RenderCommandList* commandList, uint32 width, uint32 height)
{
	auto textureNullOrWrongSize = [](const UniquePtr<Texture>& texture, uint32 width, uint32 height) -> bool {
		return texture == nullptr
			|| texture->getCreateParams().width != width
			|| texture->getCreateParams().height != height;
	};
	auto bufferNullOrWrongSize = [](const UniquePtr<Buffer>& buffer, uint64 size) -> bool {
		return buffer == nullptr
			|| buffer->getCreateParams().sizeInBytes != size;
	};

	auto createSingleMipUAV = [device = device](Texture* texture, uint32 targetMip) -> UniquePtr<UnorderedAccessView> {
		return UniquePtr<UnorderedAccessView>(device->createUAV(texture,
			UnorderedAccessViewDesc{
				.format         = texture->getCreateParams().format,
				.viewDimension  = EUAVDimension::Texture2D,
				.texture2D      = Texture2DUAVDesc{ .mipSlice = targetMip, .planeSlice = 0 },
			}
		));
	};

	for (uint32 i = 0; i < 2; ++i)
	{
		if (textureNullOrWrongSize(colorScratchTextures[i], width, height))
		{
			commandList->enqueueDeferredDealloc(colorScratchTextures[i].release(), true);
			commandList->enqueueDeferredDealloc(colorScratchUAVs[i].release(), true);

			const TextureCreateParams colorDesc = TextureCreateParams::texture2D(
				PF_scratch, ETextureAccessFlags::UAV, width, height, 1, 1, 0);

			wchar_t debugName[128];
			std::swprintf(debugName, _countof(debugName), L"RT_SVGF_ColorScratch_%u", i);

			colorScratchTextures[i] = UniquePtr<Texture>(device->createTexture(colorDesc));
			colorScratchTextures[i]->setDebugName(debugName);

			colorScratchUAVs[i] = createSingleMipUAV(colorScratchTextures[i].get(), 0);
		}

		if (textureNullOrWrongSize(varianceTextures[i], width, height))
		{
			commandList->enqueueDeferredDealloc(varianceTextures[i].release(), true);
			commandList->enqueueDeferredDealloc(varianceUAVs[i].release(), true);

			const TextureCreateParams texDesc = TextureCreateParams::texture2D(
				PF_variance, ETextureAccessFlags::UAV, width, height);

			wchar_t debugName[128];
			std::swprintf(debugName, _countof(debugName), L"RT_SVGF_Variance_%u", i);

			varianceTextures[i] = UniquePtr<Texture>(device->createTexture(texDesc));
			varianceTextures[i]->setDebugName(debugName);

			varianceUAVs[i] = createSingleMipUAV(varianceTextures[i].get(), 0);
		}
	}

	const uint32 lowHistoryTileCount = ((width + 7) / 8) * ((height + 7) / 8);
	const uint64 lowHistoryTileBufferSize = sizeof(uint32) * lowHistoryTileCount;
	if (bufferNullOrWrongSize(lowHistoryTileBuffer, sizeof(uint32) * lowHistoryTileCount))
	{
		commandList->enqueueDeferredDealloc(lowHistoryTileBuffer.release(), true);
		commandList->enqueueDeferredDealloc(lowHistoryTileUAV.release(), true);

		lowHistoryTileBuffer = UniquePtr<Buffer>(device->createBuffer(
			BufferCreateParams{
				.sizeInBytes = lowHistoryTileBufferSize,
				.alignment   = 0,
				.accessFlags = EBufferAccessFlags::SRV | EBufferAccessFlags::UAV,
			}
		));
		lowHistoryTileBuffer->setDebugName(L"Buffer_SVGF_LowHistoryTileCoord");

		lowHistoryTileSRV = UniquePtr<ShaderResourceView>(device->createSRV(lowHistoryTileBuffer.get(),
			ShaderResourceViewDesc{
				.format        = EPixelFormat::UNKNOWN,
				.viewDimension = ESRVDimension::Buffer,
				.buffer        = BufferSRVDesc{
					.firstElement         = 0,
					.numElements          = lowHistoryTileCount,
					.structureByteStride  = sizeof(uint32),
					.flags                = EBufferSRVFlags::None,
				},
			}
		));
		lowHistoryTileUAV = UniquePtr<UnorderedAccessView>(device->createUAV(lowHistoryTileBuffer.get(),
			UnorderedAccessViewDesc{
				.format        = EPixelFormat::UNKNOWN,
				.viewDimension = EUAVDimension::Buffer,
				.buffer        = BufferUAVDesc{
					.firstElement         = 0,
					.numElements          = lowHistoryTileCount,
					.structureByteStride  = sizeof(uint32),
					.counterOffsetInBytes = 0,
					.flags                = EBufferUAVFlags::None,
				},
			}
		));
	}

	if (lowHistoryTileArgsBuffer == nullptr) // Fixed size; only null check
	{
		commandList->enqueueDeferredDealloc(lowHistoryTileArgsBuffer.release(), true);
		commandList->enqueueDeferredDealloc(lowHistoryTileArgsUAV.release(), true);

		const uint32 lowHistoryTileArgsCount = 4;
		lowHistoryTileArgsBuffer = UniquePtr<Buffer>(device->createBuffer(
			BufferCreateParams{
				.sizeInBytes = sizeof(uint32) * lowHistoryTileArgsCount,
				.alignment   = 0,
				.accessFlags = EBufferAccessFlags::UAV | EBufferAccessFlags::CPU_WRITE,
			}
		));
		lowHistoryTileArgsBuffer->setDebugName(L"Buffer_SVGF_LowHistoryTileCounter");

		lowHistoryTileArgsUAV = UniquePtr<UnorderedAccessView>(device->createUAV(lowHistoryTileArgsBuffer.get(),
			UnorderedAccessViewDesc{
				.format        = EPixelFormat::UNKNOWN,
				.viewDimension = EUAVDimension::Buffer,
				.buffer        = BufferUAVDesc{
					.firstElement         = 0,
					.numElements          = lowHistoryTileArgsCount,
					.structureByteStride  = sizeof(uint32),
					.counterOffsetInBytes = 0,
					.flags                = EBufferUAVFlags::None,
				},
			}
		));
	}
}

void BilateralBlur::initPhase(RenderCommandList* commandList, const FrameInfo& frameInfo, const BilateralBlurInput& passInput)
{
	SCOPED_DRAW_EVENT(commandList, BilateralBlurInit);

	uint32 zeroValues[4] = { 0, 1, 1, 0 };
	lowHistoryTileArgsBuffer->singleWriteToGPU(commandList, zeroValues, sizeof(zeroValues), 0);

	auto varianceTexture = varianceTextures[0].get(); // index 0 continues to SVGF phase.
	auto varianceUAV = varianceUAVs[0].get();

	BufferBarrierAuto bufferBarriers[] = {
		{ EBarrierSync::COMPUTE_SHADING, EBarrierAccess::UNORDERED_ACCESS, lowHistoryTileBuffer.get() },
		{ EBarrierSync::COMPUTE_SHADING, EBarrierAccess::UNORDERED_ACCESS, lowHistoryTileArgsBuffer.get() },
	};
	TextureBarrierAuto textureBarriers[] = {
		TextureBarrierAuto::toShaderResource(passInput.inMomentTexture, EBarrierSync::COMPUTE_SHADING),
		TextureBarrierAuto::toUnorderedAccess(varianceTexture, EBarrierSync::COMPUTE_SHADING),
	};
	commandList->barrierAuto(0, nullptr, _countof(textureBarriers), textureBarriers, 0, nullptr);

	// When modified, check resetPerFrameResources() if SPT size is correct.
	ShaderParameterTable SPT{};
	SPT.pushConstants("pushConstants", { passInput.imageWidth, passInput.imageHeight });
	SPT.texture("momentTexture", passInput.inMomentSRV);
	SPT.rwBuffer("rwTileCoordBuffer", lowHistoryTileUAV.get());
	SPT.rwBuffer("rwTileCounterBuffer", lowHistoryTileArgsUAV.get());
	SPT.rwTexture("rwVarianceTexture", varianceUAV);

	auto pipelineState = initPipelineState.get();
	auto descriptorHeap = initPassDescriptor.getDescriptorHeap(frameInfo);

	commandList->setComputePipelineState(pipelineState);
	commandList->bindComputeShaderParameters(pipelineState, &SPT, descriptorHeap, &initDescriptorTracker);

	uint32 dispatchX = (passInput.imageWidth + 7) / 8;
	uint32 dispatchY = (passInput.imageHeight + 7) / 8;
	commandList->dispatchCompute(dispatchX, dispatchY, 1);
}

void BilateralBlur::simpleBlurPhase(RenderCommandList* commandList, const FrameInfo& frameInfo, const BilateralBlurInput& passInput)
{
	SCOPED_DRAW_EVENT(commandList, BilateralBlurForLowHistory);

	auto& passDescriptor = simpleBlurPassDescriptor;
	auto& tracker        = simpleBlurDescriptorTracker;
	auto pipelineState   = simpleBlurPipelineState.get();
	auto uniformCBV      = passDescriptor.getUniformCBV(frameInfo);
	auto volatileHeap    = passDescriptor.getDescriptorHeap(frameInfo);

	// Update uniforms.
	SimpleBlurPassUniform uboData;
	{
		std::memcpy(uboData.kernelAndOffset, gaussianKernel7x7, sizeof(gaussianKernel7x7));
		uboData.cPhi = 1.0f; //passInput.cPhi;
		uboData.nPhi = 1.0f; //passInput.nPhi;
		uboData.pPhi = 1.0f; //passInput.pPhi;
		uboData.textureWidth = passInput.imageWidth;
		uboData.textureHeight = passInput.imageHeight;
	}
	uniformCBV->writeToGPU(commandList, &uboData, sizeof(uboData));

	Texture*             blurInputTexture   = passInput.inColorTexture;
	UnorderedAccessView* blurInputUAV       = passInput.inColorUAV;
	// Watch out for the index; it relates to SVGF phase.
	Texture*             blurOutputTexture  = colorScratchTextures[0].get();
	UnorderedAccessView* blurOutputUAV      = colorScratchUAVs[0].get();

	// We will only modify low history pixels via indirect dispatch,
	// so first copy the entire texture, otherwise SVGF phase will not receive correct input.
	{
		TextureBarrierAuto barriersBefore[] = {
			TextureBarrierAuto::toCopySource(blurInputTexture),
			TextureBarrierAuto::toCopyDest(blurOutputTexture),
		};
		commandList->barrierAuto(0, nullptr, _countof(barriersBefore), barriersBefore, 0, nullptr);

		commandList->copyTexture2D(blurInputTexture, blurOutputTexture);
	}

	BufferBarrierAuto bufferBarriers[] = {
		{ EBarrierSync::COMPUTE_SHADING, EBarrierAccess::SHADER_RESOURCE, lowHistoryTileBuffer.get() },
	};
	TextureBarrierAuto textureBarriers[] = {
		// Skip gbuffer0, gbuffer1, and sceneDepth. They are assumed to be already in ShaderResource state.
		TextureBarrierAuto::toShaderResource(passInput.inMomentTexture, EBarrierSync::COMPUTE_SHADING),
		TextureBarrierAuto::toUnorderedAccess(blurInputTexture, EBarrierSync::COMPUTE_SHADING),
		TextureBarrierAuto::toUnorderedAccess(blurOutputTexture, EBarrierSync::COMPUTE_SHADING),
	};
	commandList->barrierAuto(_countof(bufferBarriers), bufferBarriers, _countof(textureBarriers), textureBarriers, 0, nullptr);

	// When modified, check resetPerFrameResources() if SPT size is correct.
	ShaderParameterTable SPT{};
	SPT.constantBuffer("sceneUniform", passInput.sceneUniformCBV);
	SPT.constantBuffer("passUniform", uniformCBV);
	SPT.structuredBuffer("inTileCoordBuffer", lowHistoryTileSRV.get());
	SPT.texture("inGBuffer0Texture", passInput.inGBuffer0SRV);
	SPT.texture("inGBuffer1Texture", passInput.inGBuffer1SRV);
	SPT.texture("inDepthTexture", passInput.inSceneDepthSRV);
	SPT.texture("inHistoryTexture", passInput.inMomentSRV);
	SPT.rwTexture("inColorTexture", blurInputUAV);
	SPT.rwTexture("outColorTexture", blurOutputUAV);

	commandList->setComputePipelineState(pipelineState);
	commandList->bindComputeShaderParameters(pipelineState, &SPT, volatileHeap, &tracker);

	commandList->executeIndirect(simpleBlurCommandSignature.get(), 1, lowHistoryTileArgsBuffer.get(), 0);

	GlobalBarrier globalBarrier = {
		EBarrierSync::COMPUTE_SHADING, EBarrierSync::COMPUTE_SHADING,
		EBarrierAccess::UNORDERED_ACCESS, EBarrierAccess::UNORDERED_ACCESS,
	};
	commandList->barrier(0, nullptr, 0, nullptr, 1, &globalBarrier);
}

void BilateralBlur::varianceGuidedFilterPhase(RenderCommandList* commandList, const FrameInfo& frameInfo, const BilateralBlurInput& passInput)
{
	SCOPED_DRAW_EVENT(commandList, BilateralBlurIteration);

	CHECK(passInput.blurCount > 0);
	CHECK(passInput.inColorTexture != passInput.outColorTexture);

	auto& passDescriptor = varianceGuidedFilterPassDescriptor;
	auto& tracker        = varianceGuidedFilterDescriptorTracker;
	auto pipelineState   = varianceGuidedFilterPipelineState.get();
	auto uniformCBV      = passDescriptor.getUniformCBV(frameInfo);
	auto volatileHeap    = passDescriptor.getDescriptorHeap(frameInfo);

	// Update uniforms.
	{
		SVGFPassUniform uboData;
		std::memcpy(uboData.kernelAndOffset, gaussianKernel5x5, sizeof(gaussianKernel5x5));
		uboData.cPhi = passInput.cPhi;
		uboData.nPhi = passInput.nPhi;
		uboData.pPhi = passInput.pPhi;
		uboData.textureWidth = passInput.imageWidth;
		uboData.textureHeight = passInput.imageHeight;
		uboData.bSkipBlur = (uint32)false;
		uboData.lastPhase = (uint32)(passInput.blurCount - 1);

		uniformCBV->writeToGPU(commandList, &uboData, sizeof(SVGFPassUniform));
	}

	commandList->setComputePipelineState(pipelineState);

	// Bind shader parameters and dispatch.
	
	Texture*             blurInputTexture   = colorScratchTextures[0].get();
	UnorderedAccessView* blurInputUAV       = colorScratchUAVs[0].get();
	Texture*             blurOutputTexture  = colorScratchTextures[1].get();
	UnorderedAccessView* blurOutputUAV      = colorScratchUAVs[1].get();
	Texture*             inVarianceTexture  = varianceTextures[0].get();
	UnorderedAccessView* inVarianceUAV      = varianceUAVs[0].get();
	Texture*             outVarianceTexture = varianceTextures[1].get();
	UnorderedAccessView* outVarianceUAV     = varianceUAVs[1].get();

	// They are always UAVs in blur iterations, so transition once and just issue a global barrier at each iteration.
	TextureBarrierAuto textureBarriers[] = {
		TextureBarrierAuto::toUnorderedAccess(blurInputTexture, EBarrierSync::COMPUTE_SHADING),
		TextureBarrierAuto::toUnorderedAccess(blurOutputTexture, EBarrierSync::COMPUTE_SHADING),
		TextureBarrierAuto::toUnorderedAccess(inVarianceTexture, EBarrierSync::COMPUTE_SHADING),
		TextureBarrierAuto::toUnorderedAccess(outVarianceTexture, EBarrierSync::COMPUTE_SHADING),
		TextureBarrierAuto::toUnorderedAccess(passInput.outColorTexture, EBarrierSync::COMPUTE_SHADING),
	};
	commandList->barrierAuto(0, nullptr, _countof(textureBarriers), textureBarriers, 0, nullptr);

	for (int32 phase = 0; phase < passInput.blurCount; ++phase)
	{
		if (phase == passInput.blurCount - 1)
		{
			blurOutputTexture = passInput.outColorTexture;
			blurOutputUAV = passInput.outColorUAV;
		}

		// When modified, check resetPerFrameResources() if SPT size is correct.
		ShaderParameterTable SPT{};
		SPT.pushConstants("pushConstants", { (uint32)(phase + 1), (uint32)phase });
		SPT.constantBuffer("sceneUniform", passInput.sceneUniformCBV);
		SPT.constantBuffer("blurUniform", uniformCBV);
		SPT.texture("inGBuffer0Texture", passInput.inGBuffer0SRV);
		SPT.texture("inGBuffer1Texture", passInput.inGBuffer1SRV);
		SPT.texture("inDepthTexture", passInput.inSceneDepthSRV);
		SPT.rwTexture("inColorTexture", blurInputUAV);
		SPT.rwTexture("inVarianceTexture", inVarianceUAV);
		SPT.rwTexture("outColorTexture", blurOutputUAV);
		SPT.rwTexture("outVarianceTexture", outVarianceUAV);

		commandList->bindComputeShaderParameters(pipelineState, &SPT, volatileHeap, &tracker);

		uint32 groupX = (passInput.imageWidth + 7) / 8, groupY = (passInput.imageHeight + 7) / 8;
		commandList->dispatchCompute(groupX, groupY, 1);

		// All UAVs need to be finalized, so just issue a global barrier.
		GlobalBarrier globalBarrier{
			EBarrierSync::COMPUTE_SHADING, EBarrierSync::COMPUTE_SHADING,
			EBarrierAccess::UNORDERED_ACCESS, EBarrierAccess::UNORDERED_ACCESS,
		};
		commandList->barrier(0, nullptr, 0, nullptr, 1, &globalBarrier);

		if (phase + 1 == passInput.feedbackPhase)
		{
			TextureBarrierAuto barriersBefore[] = {
				TextureBarrierAuto::toCopySource(blurOutputTexture),
				TextureBarrierAuto::toCopyDest(passInput.inColorTexture),
			};
			commandList->barrierAuto(0, nullptr, _countof(barriersBefore), barriersBefore, 0, nullptr);

			commandList->copyTexture2D(blurOutputTexture, passInput.inColorTexture);

			TextureBarrierAuto barriersAfter[] = {
				TextureBarrierAuto::toUnorderedAccess(blurOutputTexture, EBarrierSync::COMPUTE_SHADING),
				TextureBarrierAuto::toUnorderedAccess(passInput.inColorTexture, EBarrierSync::COMPUTE_SHADING),
			};
			commandList->barrierAuto(0, nullptr, _countof(barriersAfter), barriersAfter, 0, nullptr);
		}

		auto tempTex = blurInputTexture; blurInputTexture = blurOutputTexture; blurOutputTexture = tempTex;
		auto tempUAV = blurInputUAV; blurInputUAV = blurOutputUAV; blurOutputUAV = tempUAV;
		tempTex = inVarianceTexture; inVarianceTexture = outVarianceTexture; outVarianceTexture = tempTex;
		tempUAV = inVarianceUAV; inVarianceUAV = outVarianceUAV; outVarianceUAV = tempUAV;
	}
}
