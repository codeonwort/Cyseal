#include "decode_vis_buffer_pass.h"
#include "gpu_scene.h"
#include "rhi/render_device.h"
#include "rhi/vertex_buffer_pool.h"
#include "rhi/barrier_tracker.h"
#include "rhi/render_command.h"

void DecodeVisBufferPass::initialize(RenderDevice* inRenderDevice)
{
	device = inRenderDevice;
	const uint32 maxFramesInFlight = device->maxFramesInFlight();

	decodePassDescriptor.initialize(L"DecodeVisBufferPass", maxFramesInFlight, 0);

	ShaderStage* shader = device->createShader(EShaderStage::COMPUTE_SHADER, "DecodeVisBufferCS");
	shader->declarePushConstants({ { "pushConstants", 1 } });
	shader->loadFromFile(L"decode_vis_buffer.hlsl", "mainCS");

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

	decodePipeline = UniquePtr<ComputePipelineState>(device->createComputePipelineState(
		ComputePipelineDesc{
			.cs             = shader,
			.nodeMask       = 0,
			.staticSamplers = std::move(staticSamplers)
		}
	));

	delete shader;
}

void DecodeVisBufferPass::decodeVisBuffer(
	RenderCommandList* commandList,
	const FrameInfo& frameInfo,
	const DecodeVisBufferPassInput& passInput)
{
	// #todo-renderer: Assumes no gpu scene buffer == no meshes to draw.
	if (passInput.gpuScene->getGPUSceneBufferSRV() == nullptr)
	{
		return;
	}

	TextureBarrierAuto textureBarriers[] = {
		{
			EBarrierSync::DEPTH_STENCIL, EBarrierAccess::DEPTH_STENCIL_READ, EBarrierLayout::DepthStencilRead,
			passInput.sceneDepthTexture, BarrierSubresourceRange::allMips(), ETextureBarrierFlags::None
		},
		TextureBarrierAuto::toShaderResource(passInput.visBufferTexture, EBarrierSync::COMPUTE_SHADING),
		TextureBarrierAuto::toUnorderedAccess(passInput.barycentricTexture, EBarrierSync::COMPUTE_SHADING),
		TextureBarrierAuto::toUnorderedAccess(passInput.visGBuffers[0], EBarrierSync::COMPUTE_SHADING),
		TextureBarrierAuto::toUnorderedAccess(passInput.visGBuffers[1], EBarrierSync::COMPUTE_SHADING),
		TextureBarrierAuto::toUnorderedAccess(passInput.visGBuffers[2], EBarrierSync::COMPUTE_SHADING),
	};
	commandList->barrierAuto(0, nullptr, _countof(textureBarriers), textureBarriers, 0, nullptr);

	const uint32 packedSize = Cymath::packUint16x2(passInput.textureWidth, passInput.textureHeight);
	GPUScene::MaterialDescriptorsDesc materialDesc = passInput.gpuScene->queryMaterialDescriptors();

#define NEW_MATERIAL_BUFFER 1

	ShaderParameterTable SPT{};
	SPT.pushConstant("pushConstants", packedSize);
	SPT.constantBuffer("sceneUniform", passInput.sceneUniformBuffer);
	SPT.byteAddressBuffer("gIndexBuffer", gIndexBufferPool->getByteAddressBufferView());
	SPT.byteAddressBuffer("gVertexBuffer", gVertexBufferPool->getByteAddressBufferView());
	SPT.structuredBuffer("gpuSceneBuffer", passInput.gpuScene->getGPUSceneBufferSRV());
	SPT.structuredBuffer("transformBuffer", passInput.gpuScene->getTransformBufferSRV());
#if NEW_MATERIAL_BUFFER
	SPT.structuredBuffer("materialBuffer", materialDesc.newMaterialBufferSRV);
#else
	SPT.structuredBuffer("materialBuffer", materialDesc.constantsBufferSRV);
#endif
	SPT.texture("sceneDepthTexture", passInput.sceneDepthSRV);
	SPT.texture("visBufferTexture", passInput.visBufferSRV);
#if NEW_MATERIAL_BUFFER
	SPT.texture("albedoTextures", materialDesc.newSrvHeap, 0, materialDesc.newSrvCount);
#else
	SPT.texture("albedoTextures", materialDesc.srvHeap, 0, materialDesc.srvCount);
#endif
	SPT.rwTexture("rwBarycentricTexture", passInput.barycentricUAV);
	SPT.rwTexture("rwVisGBuffer0Texture", passInput.visGBufferUAVs[0]);
	SPT.rwTexture("rwVisGBuffer1Texture", passInput.visGBufferUAVs[1]);
	SPT.rwTexture("rwVisGBuffer2Texture", passInput.visGBufferUAVs[2]);

	uint32 requiredVolatiles = SPT.totalDescriptors();
	DescriptorHeap* volatileHeap = decodePassDescriptor.resizeDescriptorHeap(frameInfo, requiredVolatiles);

	commandList->setComputePipelineState(decodePipeline.get());
	commandList->bindComputeShaderParameters(decodePipeline.get(), &SPT, volatileHeap);

	uint32 dispatchX = (passInput.textureWidth + 7) / 8;
	uint32 dispatchY = (passInput.textureHeight + 7) / 8;
	commandList->dispatchCompute(dispatchX, dispatchY, 1);
}
