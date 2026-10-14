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

void DepthPrepass::initialize(RenderDevice* inRenderDevice)
{
	device = inRenderDevice;

	const uint32 maxFramesInFlight = device->maxFramesInFlight();
	passDescriptor.initialize(L"DepthPrepass", maxFramesInFlight, 0);

	// Standard pipeline
	MaterialShaderDatabase& db = MaterialShaderDatabase::get();
	for (size_t i = 0; i < db.totalPipelineCount(); ++i)
	{
		GraphicsPipelineKey pipelineKey;
		MaterialShaderPasses passes;
		db.getPipeline(i, &pipelineKey, &passes);

		GraphicsPipelineState* pipelineState = passes.depthPrepass;

		IndirectDrawHelper* indirectDrawHelper = new(EMemoryTag::Renderer) IndirectDrawHelper;
		indirectDrawHelper->initialize(device, pipelineState, pipelineKey, L"DepthPrepass");

		pipelinePermutation.insertPipeline(pipelineKey, GraphicsPipelineItem{ pipelineState, indirectDrawHelper });
	}
	// Visibility buffer pipeline
	for (size_t i = 0; i < db.totalPipelineCount(); ++i)
	{
		GraphicsPipelineKey pipelineKey;
		MaterialShaderPasses passes;
		db.getPipeline(i, &pipelineKey, &passes);

		GraphicsPipelineState* pipelineState = passes.depthAndVisibility;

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
	ShaderParameterTable SPT{};
	SPT.constantBuffer("sceneUniform", passInput.sceneUniformBuffer);
	SPT.structuredBuffer("gpuSceneBuffer", passInput.gpuScene->getGPUSceneBufferSRV());
	SPT.structuredBuffer("transformBuffer", passInput.gpuScene->getTransformBufferSRV());
	SPT.structuredBuffer("materialBuffer", gpuSceneDesc.materialBufferSRV);
	SPT.texture("bindlessTextures", gpuSceneDesc.srvHeap, 0, gpuSceneDesc.srvCount);

	// #todo-material: Now pipelines may require different root signatures,
	// but it seems super wasteful due to bindless SRVs range.
	const uint32 kNumPipelines = (uint32)MaterialShaderDatabase::get().totalPipelineCount();
	uint32 requiredVolatiles = (1 + SPT.totalDescriptors()) * kNumPipelines; // +1 for a root constant not set here.

	auto descriptorHeap = passDescriptor.resizeDescriptorHeap(frameInfo, requiredVolatiles);
	descriptorIndexTracker.reset();

	StaticMeshRenderingInput meshDrawInput{
		.scene                  = passInput.scene,
		.camera                 = passInput.camera,
		.indirectDrawMode       = passInput.indirectDrawMode,
		.bGpuCulling            = passInput.bGPUCulling,
		.sceneUniformBuffer     = passInput.sceneUniformBuffer,
		.gpuScene               = passInput.gpuScene,
		.gpuCulling             = passInput.gpuCulling,
		.psoPermutation         = passInput.bVisibilityBuffer ? &visPipelinePermutation : &pipelinePermutation,
		.SPT                    = &SPT,
		.passDescriptor         = descriptorHeap,
		.descriptorIndexTracker = &descriptorIndexTracker,
	};
	StaticMeshRendering::renderStaticMeshes(commandList, frameInfo, meshDrawInput);
}
