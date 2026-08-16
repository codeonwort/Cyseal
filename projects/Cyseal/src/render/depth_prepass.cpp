#include "depth_prepass.h"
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

void DepthPrepass::initialize(RenderDevice* inRenderDevice, EPixelFormat inVisBufferFormat)
{
	device = inRenderDevice;
	visBufferFormat = inVisBufferFormat;

	const uint32 maxFramesInFlight = device->maxFramesInFlight();
	passDescriptor.initialize(L"DepthPrepass", maxFramesInFlight, 0);

	// Standard pipeline
	for (size_t i = 0; i < GraphicsPipelineKeyDesc::numPipelineKeyDescs(); ++i)
	{
		GraphicsPipelineKey pipelineKey = GraphicsPipelineKeyDesc::assemblePipelineKey(GraphicsPipelineKeyDesc::kPipelineKeyDescs[i]);
		GraphicsPipelineState* pipelineState = MaterialShaderDatabase::get().findPasses(pipelineKey)->depthPrepass;

		IndirectDrawHelper* indirectDrawHelper = new(EMemoryTag::Renderer) IndirectDrawHelper;
		indirectDrawHelper->initialize(device, pipelineState, pipelineKey, L"DepthPrepass");

		pipelinePermutation.insertPipeline(pipelineKey, GraphicsPipelineItem{ pipelineState, indirectDrawHelper });
	}
	// Visibility buffer pipeline
	for (size_t i = 0; i < GraphicsPipelineKeyDesc::numPipelineKeyDescs(); ++i)
	{
		GraphicsPipelineKey pipelineKey = GraphicsPipelineKeyDesc::assemblePipelineKey(GraphicsPipelineKeyDesc::kPipelineKeyDescs[i]);
		GraphicsPipelineState* pipelineState = MaterialShaderDatabase::get().findPasses(pipelineKey)->depthAndVisibility;

		IndirectDrawHelper* indirectDrawHelper = new(EMemoryTag::Renderer) IndirectDrawHelper;
		indirectDrawHelper->initialize(device, pipelineState, pipelineKey, L"DepthAndVisibilityPass");

		visPipelinePermutation.insertPipeline(pipelineKey, GraphicsPipelineItem{ pipelineState, indirectDrawHelper });
	}
}

void DepthPrepass::renderDepthPrepass(RenderCommandList* commandList, const FrameInfo& frameInfo, const DepthPrepassInput& passInput)
{
	if (passInput.gpuScene->getGPUSceneItemMaxCount() == 0)
	{
		// #todo-zero-size: Release resources if any.
		return;
	}

	GPUScene::MaterialDescriptorsDesc gpuSceneDesc = passInput.gpuScene->queryMaterialDescriptors();

	// Bind shader parameters except for root constants.
	// #note: Assumes all permutation share the same root signature.
	{
		auto key = GraphicsPipelineKeyDesc::assemblePipelineKey(GraphicsPipelineKeyDesc::kDefaultPipelineKeyDesc);
		auto defaultPipeline = passInput.bVisibilityBuffer
			? visPipelinePermutation.findPipeline(key).pipelineState
			: pipelinePermutation.findPipeline(key).pipelineState;

		ShaderParameterTable SPT{};
		SPT.constantBuffer("sceneUniform", passInput.sceneUniformBuffer);
		SPT.structuredBuffer("gpuSceneBuffer", passInput.gpuScene->getGPUSceneBufferSRV());
		SPT.structuredBuffer("transformBuffer", passInput.gpuScene->getTransformBufferSRV());

		uint32 requiredVolatiles = SPT.totalDescriptors();
		passDescriptor.resizeDescriptorHeap(frameInfo, requiredVolatiles);

		DescriptorHeap* volatileHeap = passDescriptor.getDescriptorHeap(frameInfo);
		commandList->bindGraphicsShaderParameters(defaultPipeline, &SPT, volatileHeap);
	}

	StaticMeshRenderingInput meshDrawInput{
		.scene            = passInput.scene,
		.camera           = passInput.camera,
		.indirectDrawMode = passInput.indirectDrawMode,
		.bGpuCulling      = passInput.bGPUCulling,
		.gpuScene         = passInput.gpuScene,
		.gpuCulling       = passInput.gpuCulling,
		.psoPermutation   = passInput.bVisibilityBuffer ? &visPipelinePermutation : &pipelinePermutation,
	};
	StaticMeshRendering::renderStaticMeshes(commandList, frameInfo, meshDrawInput);
}
