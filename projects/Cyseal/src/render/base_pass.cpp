#include "base_pass.h"
#include "material.h"
#include "static_mesh.h"
#include "gpu_scene.h"
#include "gpu_culling.h"
#include "material/material_database.h"

#include "rhi/render_device.h"
#include "rhi/rhi_policy.h"
#include "rhi/gpu_resource_binding.h"
#include "rhi/gpu_resource_view.h"
#include "rhi/shader.h"
#include "rhi/render_command.h"
#include "rhi/texture_manager.h"
#include "rhi/vertex_buffer_pool.h"

void BasePass::initialize(RenderDevice* inRenderDevice, EPixelFormat inSceneColorFormat, const EPixelFormat inGbufferFormats[], uint32 numGBuffers, EPixelFormat inVelocityMapFormat)
{
	device = inRenderDevice;
	sceneColorFormat = inSceneColorFormat;
	gbufferFormats.assign(inGbufferFormats, inGbufferFormats + numGBuffers);
	velocityMapFormat = inVelocityMapFormat;

	passDescriptor.initialize(L"BasePass", device->maxFramesInFlight(), 0);

	for (size_t i = 0; i < GraphicsPipelineKeyDesc::numPipelineKeyDescs(); ++i)
	{
		GraphicsPipelineKey pipelineKey = GraphicsPipelineKeyDesc::assemblePipelineKey(GraphicsPipelineKeyDesc::kPipelineKeyDescs[i]);
		GraphicsPipelineState* pipelineState = MaterialShaderDatabase::get().findPasses(pipelineKey)->basePass;

		IndirectDrawHelper* indirectDrawHelper = new(EMemoryTag::Renderer) IndirectDrawHelper;
		indirectDrawHelper->initialize(device, pipelineState, pipelineKey, L"BasePass");

		pipelinePermutation.insertPipeline(pipelineKey, GraphicsPipelineItem{ pipelineState, indirectDrawHelper });
	}
}

void BasePass::renderBasePass(RenderCommandList* commandList, const FrameInfo& frameInfo, const BasePassInput& passInput)
{
	auto scene    = passInput.scene;
	auto gpuScene = passInput.gpuScene;

	if (gpuScene->getGPUSceneItemMaxCount() == 0)
	{
		// #todo-zero-size: Release resources if any.
		return;
	}

	GPUScene::MaterialDescriptorsDesc gpuSceneDesc = gpuScene->queryMaterialDescriptors();

	// Bind shader parameters except for root constants.
	// #note: Assumes all permutation share the same root signature.
	{
		auto key = GraphicsPipelineKeyDesc::assemblePipelineKey(GraphicsPipelineKeyDesc::kDefaultPipelineKeyDesc);
		auto defaultPipeline = pipelinePermutation.findPipeline(key).pipelineState;

#define NEW_MATERIAL_BUFFER 1

		ShaderParameterTable SPT{};
		SPT.constantBuffer("sceneUniform", passInput.sceneUniformBuffer);
		SPT.structuredBuffer("gpuSceneBuffer", gpuScene->getGPUSceneBufferSRV());
		SPT.structuredBuffer("transformBuffer", gpuScene->getTransformBufferSRV());
#if NEW_MATERIAL_BUFFER
		SPT.structuredBuffer("materials", gpuSceneDesc.newMaterialBufferSRV);
#else
		SPT.structuredBuffer("materials", gpuSceneDesc.constantsBufferSRV);
#endif
		SPT.texture("shadowMask", passInput.shadowMaskSRV);
#if NEW_MATERIAL_BUFFER
		SPT.texture("albedoTextures", gpuSceneDesc.newSrvHeap, 0, gpuSceneDesc.newSrvCount);
#else
		SPT.texture("albedoTextures", gpuSceneDesc.srvHeap, 0, gpuSceneDesc.srvCount);
#endif

		uint32 requiredVolatiles = SPT.totalDescriptors();
		DescriptorHeap* volatileHeap = passDescriptor.resizeDescriptorHeap(frameInfo, requiredVolatiles);

		commandList->bindGraphicsShaderParameters(defaultPipeline, &SPT, volatileHeap);
	}

	StaticMeshRenderingInput meshDrawInput{
		.scene            = passInput.scene,
		.camera           = passInput.camera,
		.indirectDrawMode = passInput.indirectDrawMode,
		.bGpuCulling      = passInput.bGPUCulling,
		.gpuScene         = passInput.gpuScene,
		.gpuCulling       = passInput.gpuCulling,
		.psoPermutation   = &pipelinePermutation,
	};
	StaticMeshRendering::renderStaticMeshes(commandList, frameInfo, meshDrawInput);
}
