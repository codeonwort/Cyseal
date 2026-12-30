#include "denoiser_plugin_pass.h"

#include "rhi/render_device.h"
#include "rhi/denoiser_device.h"
#include "rhi/render_command.h"
#include "rhi/pipeline_state.h"
#include "rhi/gpu_resource.h"
#include "rhi/gpu_resource_view.h"
#include "rhi/gpu_resource_binding.h"
#include "rhi/shader.h"

DEFINE_LOG_CATEGORY_STATIC(LogDenoiserPlugin);

// We will denoise only RGB but include A channel for UAV.
// Should provide proper stride so that the plugin only consider RGB channels.
static constexpr EPixelFormat DENOISER_INPUT_FORMAT = EPixelFormat::R32G32B32A32_FLOAT;

void DenoiserPluginPass::initialize(RenderDevice* inDevice)
{
	device = inDevice;

	if (!isOfflineDenoisingAvailable() && !isRealtimeDenoisingAvailable())
	{
		CYLOG(LogDenoiserPlugin, Warning, L"Denoiser device is unavailable. Denoiser pass will be disabled.");
		return;
	}

	const uint32 maxFramesInFlight = device->maxFramesInFlight();
	offline.toTexturesPassDescriptor.initialize(L"DenoiserPlugin_GBuffersToTextures", maxFramesInFlight, 0);
	realtime.toBuffersPassDescriptor.initialize(L"DenoiserPlugin_GBuffersToBuffers", maxFramesInFlight, 0);
	realtime.resolveResultPassDescriptor.initialize(L"DenoiserPlugin_BufferToTexture", maxFramesInFlight, 0);

	// Shaders
	{
		ShaderStage* shader = device->createShader(EShaderStage::COMPUTE_SHADER, "BlitDenoiserInput_GBuffersToTexturesCS");
		shader->declarePushConstants({ { "pushConstants", 1} });
		shader->loadFromFile(L"blit_denoiser_input.hlsl", "gbuffersToTexturesCS");

		offline.toTexturesPipeline = UniquePtr<ComputePipelineState>(device->createComputePipelineState(
			ComputePipelineDesc{ .cs = shader, .nodeMask = 0 }
		));

		delete shader;
	}
	{
		ShaderStage* shader = device->createShader(EShaderStage::COMPUTE_SHADER, "BlitDenoiserInput_GBuffersToBufferCS");
		shader->declarePushConstants({ { "pushConstants", 1} });
		shader->loadFromFile(L"blit_denoiser_input.hlsl", "gbuffersToBuffersCS");
	
		realtime.toBuffersPipeline = UniquePtr<ComputePipelineState>(device->createComputePipelineState(
			ComputePipelineDesc{ .cs = shader, .nodeMask = 0 }
		));
	
		delete shader;
	}
	{
		ShaderStage* shader = device->createShader(EShaderStage::COMPUTE_SHADER, "BlitDenoiserInput_BufferToTextureCS");
		shader->declarePushConstants({ { "pushConstants", 1} });
		shader->loadFromFile(L"blit_denoiser_input.hlsl", "bufferToTextureCS");

		realtime.resolveResultPipeline = UniquePtr<ComputePipelineState>(device->createComputePipelineState(
			ComputePipelineDesc{ .cs = shader, .nodeMask = 0 }
		));

		delete shader;
	}
}

bool DenoiserPluginPass::isOfflineDenoisingAvailable() const
{
	return device->getDenoiserDevice()->isOfflineDenoisingAvailable();
}

bool DenoiserPluginPass::isRealtimeDenoisingAvailable() const
{
	return device->getDenoiserDevice()->isRealtimeDenoisingAvailable();
}

void DenoiserPluginPass::gbuffersToTextures(RenderCommandList* commandList, const FrameInfo& frameInfo, const DenoiserPluginInput& passInput)
{
	const uint32 width = passInput.imageWidth;
	const uint32 height = passInput.imageHeight;
	CHECK(width < 0xFFFF && height < 0xFFFF);
	const uint32 packedWidthHeight = ((width & 0xFFFF) << 16) | (height & 0xFFFF);

	resizeTextures(commandList, width, height);

	TextureBarrierAuto textureBarriers[] = {
		TextureBarrierAuto::toUnorderedAccess(offline.colorTexture.get(), EBarrierSync::COMPUTE_SHADING),
		TextureBarrierAuto::toUnorderedAccess(offline.albedoTexture.get(), EBarrierSync::COMPUTE_SHADING),
		TextureBarrierAuto::toUnorderedAccess(offline.normalTexture.get(), EBarrierSync::COMPUTE_SHADING),
	};
	commandList->barrierAuto(0, nullptr, _countof(textureBarriers), textureBarriers, 0, nullptr);

	ShaderParameterTable SPT{};
	SPT.pushConstant("pushConstants", packedWidthHeight);
	SPT.texture("inSceneColor", passInput.sceneColorSRV);
	SPT.texture("inGBuffer0", passInput.gbufferSRVs[0]);
	SPT.texture("inGBuffer1", passInput.gbufferSRVs[1]);
	SPT.texture("inGBuffer2", passInput.gbufferSRVs[2]);
	SPT.rwTexture("outColorTexture", offline.colorUAV.get());
	SPT.rwTexture("outAlbedoTexture", offline.albedoUAV.get());
	SPT.rwTexture("outNormalTexture", offline.normalUAV.get());

	uint32 requiredVolatiles = SPT.totalDescriptors();
	DescriptorHeap* descriptorHeap = offline.toTexturesPassDescriptor.resizeDescriptorHeap(frameInfo, requiredVolatiles);

	commandList->setComputePipelineState(offline.toTexturesPipeline.get());
	commandList->bindComputeShaderParameters(offline.toTexturesPipeline.get(), &SPT, descriptorHeap);

	const uint32 dispatchX = (width + 7) / 8, dispatchY = (height + 7) / 8;
	commandList->dispatchCompute(dispatchX, dispatchY, 1);

	Texture::ReadbackRegion region = Texture::ReadbackRegion::mip0(offline.colorTexture.get());
	offline.colorReadbackHandle = offline.colorTexture->requestReadback(commandList, region);
	offline.albedoReadbackHandle = offline.albedoTexture->requestReadback(commandList, region);
	offline.normalReadbackHandle = offline.normalTexture->requestReadback(commandList, region);
}

static void* tightenTextureData(void* pData, std::vector<uint8>& tightData, uint64 tightRowPitch, uint64 alignedRowPitch, uint32 height)
{
	if (tightRowPitch == alignedRowPitch) return pData;

	tightData.resize(tightRowPitch * height);

	uint8* pSrc = reinterpret_cast<uint8*>(pData);
	uint8* pDst = tightData.data();

	for (uint32 y = 0; y < height; ++y)
	{
		std::memcpy(pDst, pSrc, tightRowPitch);
		pSrc += alignedRowPitch;
		pDst += tightRowPitch;
	}

	return tightData.data();
}

static void* alignTextureData(void* pData, std::vector<uint8>& alignedData, uint64 tightRowPitch, uint64 alignedRowPitch, uint32 height)
{
	if (tightRowPitch == alignedRowPitch) return pData;

	alignedData.resize(alignedRowPitch * height);

	uint8* pSrc = reinterpret_cast<uint8*>(pData);
	uint8* pDst = alignedData.data();

	for (uint32 y = 0; y < height; ++y)
	{
		std::memcpy(pDst, pSrc, tightRowPitch);
		pSrc += tightRowPitch;
		pDst += alignedRowPitch;
	}

	return alignedData.data();
}

void DenoiserPluginPass::executeOfflineDenoiser(RenderCommandList* commandList, uint32 dstWidth, uint32 dstHeight, Texture* dst)
{
	SCOPED_DRAW_EVENT(commandList, OfflineDenoiser);

	CHECK(offline.colorReadbackHandle->bAvailable);
	CHECK(offline.albedoReadbackHandle->bAvailable);
	CHECK(offline.normalReadbackHandle->bAvailable);

	IDenoiserDevice* denoiserDevice = device->getDenoiserDevice();

	const uint32 width = offline.denoisedTexture->getCreateParams().width;
	const uint32 height = offline.denoisedTexture->getCreateParams().height;
	const uint64 dstRowPitch = offline.denoisedTexture->getRowPitch();
	const uint64 dstSlicePitch = dstRowPitch * height;
	const uint64 tightRowPitch = 4 * sizeof(float) * width;

	std::vector<uint8> tightColorData, tightAlbedoData, tightNormalData;
	void* pColorData = tightenTextureData(offline.colorReadbackHandle->readbackData, tightColorData, tightRowPitch, dstRowPitch, height);
	void* pAlbedoData = tightenTextureData(offline.albedoReadbackHandle->readbackData, tightAlbedoData, tightRowPitch, dstRowPitch, height);
	void* pNormalData = tightenTextureData(offline.normalReadbackHandle->readbackData, tightNormalData, tightRowPitch, dstRowPitch, height);

	IDenoiserDevice::OfflinePassInput denoiserInput{
		.inputWidth = width, .inputHeight = height, .outputWidth = width, .outputHeight = height,
		.noisyImage = pColorData, .albedoImage = pAlbedoData, .normalImage = pNormalData,
	};
	IDenoiserDevice::OfflinePassOutput denoiserOutput = denoiserDevice->denoiseOffline(denoiserInput);
	CHECK(denoiserOutput.bIsValid);
	std::vector<uint8>& denoisedBuffer = denoiserOutput.resultImage;

	// Reset for future readback request.
	offline.colorReadbackHandle = nullptr;
	offline.albedoReadbackHandle = nullptr;
	offline.normalReadbackHandle = nullptr;

	std::vector<uint8> alignedDenoisedBuffer;
	void* pDenoisedData = alignTextureData(denoisedBuffer.data(), alignedDenoisedBuffer, tightRowPitch, dstRowPitch, height);
	offline.denoisedTexture->uploadData(commandList, pDenoisedData, dstRowPitch, dstSlicePitch, 0);

	TextureBarrierAuto barrier{
		EBarrierSync::COPY, EBarrierAccess::COPY_SOURCE, EBarrierLayout::CopySource,
		offline.denoisedTexture.get(), BarrierSubresourceRange::singleMip(0), ETextureBarrierFlags::None,
	};
	commandList->barrierAuto(0, nullptr, 1, &barrier, 0, nullptr);

	commandList->copyTexture2D(offline.denoisedTexture.get(), dst);
}

void DenoiserPluginPass::preprocessRealtimeDenoiser(RenderCommandList* commandList, const FrameInfo& frameInfo, const DenoiserPluginInput& passInput)
{
	SCOPED_DRAW_EVENT(commandList, PreprocessRealtimeDenoiser);

	resizeBuffers(commandList, passInput.imageWidth, passInput.imageHeight);
	gbuffersToBuffers(commandList, frameInfo, passInput);
}

void DenoiserPluginPass::executeRealtimeDenoiser(RenderCommandList* commandList, const FrameInfo& frameInfo, const DenoiserPluginInput& passInput)
{
	SCOPED_DRAW_EVENT(commandList, RealtimeDenoiser);

	IDenoiserDevice* denoiserDevice = device->getDenoiserDevice();

	IDenoiserDevice::RealtimePassInput realtimePassInput{
		.inputWidth     = passInput.imageWidth,
		.inputHeight    = passInput.imageHeight,
		.outputWidth    = passInput.imageWidth,
		.outputHeight   = passInput.imageHeight,
		.noisyImage     = realtime.colorBuffer.get(),
		.albedoImage    = realtime.albedoBuffer.get(),
		.normalImage    = realtime.normalBuffer.get(),
		.outResultImage = realtime.resultBuffer.get(),
	};
	denoiserDevice->denoiseRealtime(commandList, realtimePassInput);

	resultBufferToTexture(commandList, frameInfo, passInput);
}

void DenoiserPluginPass::resizeTextures(RenderCommandList* commandList, uint32 newWidth, uint32 newHeight)
{
	bool bShouldRecreate = offline.colorTexture == nullptr
		|| offline.colorTexture->getCreateParams().width != newWidth
		|| offline.colorTexture->getCreateParams().height != newHeight;

	if (bShouldRecreate)
	{
		commandList->enqueueDeferredDealloc(offline.colorTexture.release(), true);
		commandList->enqueueDeferredDealloc(offline.albedoTexture.release(), true);
		commandList->enqueueDeferredDealloc(offline.normalTexture.release(), true);
		commandList->enqueueDeferredDealloc(offline.denoisedTexture.release(), true);

		const TextureCreateParams readbackTextureDesc = TextureCreateParams::texture2D(
			DENOISER_INPUT_FORMAT,
			ETextureAccessFlags::UAV | ETextureAccessFlags::CPU_READBACK,
			newWidth, newHeight, 1, 1, 0);

		offline.colorTexture = UniquePtr<Texture>(device->createTexture(readbackTextureDesc));
		offline.colorTexture->setDebugName(L"Texture_DenoiserInput_Color");

		offline.albedoTexture = UniquePtr<Texture>(device->createTexture(readbackTextureDesc));
		offline.albedoTexture->setDebugName(L"Texture_DenoiserInput_Albedo");

		offline.normalTexture = UniquePtr<Texture>(device->createTexture(readbackTextureDesc));
		offline.normalTexture->setDebugName(L"Texture_DenoiserInput_Normal");

		const TextureCreateParams uploadTextureDesc = TextureCreateParams::texture2D(
			DENOISER_INPUT_FORMAT,
			ETextureAccessFlags::UAV | ETextureAccessFlags::CPU_WRITE,
			newWidth, newHeight, 1, 1, 0);

		offline.denoisedTexture = UniquePtr<Texture>(device->createTexture(uploadTextureDesc));
		offline.denoisedTexture->setDebugName(L"Texture_DenoiserOutput");

		const UnorderedAccessViewDesc uavDesc{
			.format         = readbackTextureDesc.format,
			.viewDimension  = EUAVDimension::Texture2D,
			.texture2D      = Texture2DUAVDesc{ .mipSlice = 0, .planeSlice = 0 }
		};

		offline.colorUAV = UniquePtr<UnorderedAccessView>(device->createUAV(offline.colorTexture.get(), uavDesc));
		offline.albedoUAV = UniquePtr<UnorderedAccessView>(device->createUAV(offline.albedoTexture.get(), uavDesc));
		offline.normalUAV = UniquePtr<UnorderedAccessView>(device->createUAV(offline.normalTexture.get(), uavDesc));
	}
}

void DenoiserPluginPass::resizeBuffers(RenderCommandList* commandList, uint32 newWidth, uint32 newHeight)
{
	const size_t stride = 4 * sizeof(float);
	const size_t newBufferSize = newWidth * newHeight * stride;

	bool bShouldRecreate = realtime.colorBuffer == nullptr
		|| realtime.colorBuffer->getCreateParams().sizeInBytes != newBufferSize;

	if (bShouldRecreate)
	{
		commandList->enqueueDeferredDealloc(realtime.colorBuffer.release(), true);
		commandList->enqueueDeferredDealloc(realtime.albedoBuffer.release(), true);
		commandList->enqueueDeferredDealloc(realtime.normalBuffer.release(), true);
		commandList->enqueueDeferredDealloc(realtime.resultBuffer.release(), true);

		const BufferCreateParams createParams{
			.sizeInBytes = newBufferSize,
			.alignment   = 0,
			.accessFlags = EBufferAccessFlags::SRV | EBufferAccessFlags::UAV | EBufferAccessFlags::SHARED,
		};

		realtime.colorBuffer = UniquePtr<Buffer>(device->createBuffer(createParams));
		realtime.colorBuffer->setDebugName(L"Buffer_DenoiserInput_Color");

		realtime.albedoBuffer = UniquePtr<Buffer>(device->createBuffer(createParams));
		realtime.albedoBuffer->setDebugName(L"Buffer_DenoiserInput_Albedo");

		realtime.normalBuffer = UniquePtr<Buffer>(device->createBuffer(createParams));
		realtime.normalBuffer->setDebugName(L"Buffer_DenoiserInput_Normal");

		realtime.resultBuffer = UniquePtr<Buffer>(device->createBuffer(createParams));
		realtime.resultBuffer->setDebugName(L"Buffer_DenoiserInput_Result");

		const UnorderedAccessViewDesc uavDesc{
			.format         = EPixelFormat::UNKNOWN,
			.viewDimension  = EUAVDimension::Buffer,
			.buffer         = BufferUAVDesc{
				.firstElement         = 0,
				.numElements          = (newWidth * newHeight),
				.structureByteStride  = stride,
				.counterOffsetInBytes = 0,
				.flags                = EBufferUAVFlags::None,
			},
		};
		const ShaderResourceViewDesc srvDesc{
			.format        = EPixelFormat::UNKNOWN,
			.viewDimension = ESRVDimension::Buffer,
			.buffer        = BufferSRVDesc{
				.firstElement        = 0,
				.numElements         = (newWidth * newHeight),
				.structureByteStride = stride,
				.flags               = EBufferSRVFlags::None,
			},
		};

		realtime.colorBufferUAV = UniquePtr<UnorderedAccessView>(device->createUAV(realtime.colorBuffer.get(), uavDesc));
		realtime.albedoBufferUAV = UniquePtr<UnorderedAccessView>(device->createUAV(realtime.albedoBuffer.get(), uavDesc));
		realtime.normalBufferUAV = UniquePtr<UnorderedAccessView>(device->createUAV(realtime.normalBuffer.get(), uavDesc));

		realtime.resultBufferSRV = UniquePtr<ShaderResourceView>(device->createSRV(realtime.resultBuffer.get(), srvDesc));
		realtime.resultBufferUAV = UniquePtr<UnorderedAccessView>(device->createUAV(realtime.resultBuffer.get(), uavDesc));
	}
}

void DenoiserPluginPass::gbuffersToBuffers(RenderCommandList* commandList, const FrameInfo& frameInfo, const DenoiserPluginInput& passInput)
{
	const uint32 width = passInput.imageWidth;
	const uint32 height = passInput.imageHeight;
	CHECK(width < 0xFFFF && height < 0xFFFF);
	const uint32 packedWidthHeight = ((width & 0xFFFF) << 16) | (height & 0xFFFF);

	BufferBarrierAuto bufferBarriers[] = {
		{ EBarrierSync::COMPUTE_SHADING, EBarrierAccess::UNORDERED_ACCESS, realtime.colorBuffer.get() },
		{ EBarrierSync::COMPUTE_SHADING, EBarrierAccess::UNORDERED_ACCESS, realtime.albedoBuffer.get() },
		{ EBarrierSync::COMPUTE_SHADING, EBarrierAccess::UNORDERED_ACCESS, realtime.normalBuffer.get() },
	};
	commandList->barrierAuto(_countof(bufferBarriers), bufferBarriers, 0, nullptr, 0, nullptr);

	ShaderParameterTable SPT{};
	SPT.pushConstant("pushConstants", packedWidthHeight);
	SPT.texture("inSceneColor", passInput.sceneColorSRV);
	SPT.texture("inGBuffer0", passInput.gbufferSRVs[0]);
	SPT.texture("inGBuffer1", passInput.gbufferSRVs[1]);
	SPT.texture("inGBuffer2", passInput.gbufferSRVs[2]);
	SPT.rwStructuredBuffer("outColorBuffer", realtime.colorBufferUAV.get());
	SPT.rwStructuredBuffer("outAlbedoBuffer", realtime.albedoBufferUAV.get());
	SPT.rwStructuredBuffer("outNormalBuffer", realtime.normalBufferUAV.get());

	uint32 requiredVolatiles = SPT.totalDescriptors();
	DescriptorHeap* descriptorHeap = realtime.toBuffersPassDescriptor.resizeDescriptorHeap(frameInfo, requiredVolatiles);

	commandList->setComputePipelineState(realtime.toBuffersPipeline.get());
	commandList->bindComputeShaderParameters(realtime.toBuffersPipeline.get(), &SPT, descriptorHeap);

	const uint32 dispatchX = (width + 7) / 8, dispatchY = (height + 7) / 8;
	commandList->dispatchCompute(dispatchX, dispatchY, 1);
}

void DenoiserPluginPass::resultBufferToTexture(RenderCommandList* commandList, const FrameInfo& frameInfo, const DenoiserPluginInput& passInput)
{
	const uint32 width = passInput.imageWidth;
	const uint32 height = passInput.imageHeight;
	CHECK(width < 0xFFFF && height < 0xFFFF);
	const uint32 packedWidthHeight = ((width & 0xFFFF) << 16) | (height & 0xFFFF);

	BufferBarrierAuto bufferBarriers[] = {
		{ EBarrierSync::COMPUTE_SHADING, EBarrierAccess::SHADER_RESOURCE, realtime.resultBuffer.get() },
	};
	TextureBarrierAuto textureBarriers[] = {
		TextureBarrierAuto::toUnorderedAccess(passInput.outputTexture),
	};
	commandList->barrierAuto(_countof(bufferBarriers), bufferBarriers, _countof(textureBarriers), textureBarriers, 0, nullptr);

	ShaderParameterTable SPT{};
	SPT.pushConstant("pushConstants", packedWidthHeight);
	SPT.structuredBuffer("inResultBuffer", realtime.resultBufferSRV.get());
	SPT.rwTexture("outResultTexture", passInput.outputTextureUAV);

	uint32 requiredVolatiles = SPT.totalDescriptors();
	DescriptorHeap* descriptorHeap = realtime.resolveResultPassDescriptor.resizeDescriptorHeap(frameInfo, requiredVolatiles);

	commandList->setComputePipelineState(realtime.resolveResultPipeline.get());
	commandList->bindComputeShaderParameters(realtime.resolveResultPipeline.get(), &SPT, descriptorHeap);

	const uint32 dispatchX = (width + 7) / 8, dispatchY = (height + 7) / 8;
	commandList->dispatchCompute(dispatchX, dispatchY, 1);

	GlobalBarrier globalBarrier{
		EBarrierSync::COMPUTE_SHADING, EBarrierSync::ALL,
		EBarrierAccess::UNORDERED_ACCESS, EBarrierAccess::COMMON
	};
	commandList->barrier(0, nullptr, 0, nullptr, 1, &globalBarrier);
}
