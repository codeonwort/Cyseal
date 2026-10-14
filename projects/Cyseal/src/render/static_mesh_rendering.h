#pragma once

#include "renderer_options.h"
#include "scene_render_pass.h"
#include "rhi/rhi_forward.h"
#include "rhi/gpu_resource_binding.h"
#include "rhi/gpu_resource.h"
#include "rhi/gpu_resource_view.h"
#include "material/material_shader.h"

#include <vector>
#include <string>

struct StaticMeshSection;
class SceneProxy;
class Camera;
class GPUScene;
class GPUCulling;

struct IndirectDrawHelper
{
	void initialize(
		RenderDevice* inRenderDevice,
		GraphicsPipelineState* pipelineState,
		GraphicsPipelineKey inPipelineKey,
		const wchar_t* inDebugName);

	void resizeResources(const FrameInfo& frameInfo, uint32 maxDrawCount);

	RenderDevice*                          device = nullptr;
	GraphicsPipelineKey                    pipelineKey;

	UniquePtr<CommandSignature>            commandSignature;
	UniquePtr<IndirectCommandGenerator>    argumentBufferGenerator;

	BufferedUniquePtr<Buffer>              argumentBuffer;
	BufferedUniquePtr<Buffer>              culledArgumentBuffer;
	BufferedUniquePtr<Buffer>              culledDrawCounterBuffer;

	BufferedUniquePtr<ShaderResourceView>  argumentBufferSRV;
	BufferedUniquePtr<UnorderedAccessView> culledArgumentBufferUAV;
	BufferedUniquePtr<UnorderedAccessView> culledDrawCounterBufferUAV;

	std::wstring                           debugName;
};

// Can't think of better name
struct GraphicsPipelineItem
{
	GraphicsPipelineState* pipelineState;
	IndirectDrawHelper* indirectDrawHelper;
};

class GraphicsPipelineStatePermutation
{
public:
	~GraphicsPipelineStatePermutation();

	GraphicsPipelineItem findPipeline(GraphicsPipelineKey key) const;

	void insertPipeline(GraphicsPipelineKey key, GraphicsPipelineItem item);

private:
	std::map<GraphicsPipelineKey, GraphicsPipelineItem> pipelines;
};

// -----------------------------------------
// Mesh rendering

// Per-pipeline draw list.
struct StaticMeshDrawList
{
	std::vector<const StaticMeshSection*> meshes;
	std::vector<uint32> objectIDs;

	void reserve(size_t n)
	{
		meshes.reserve(n);
		objectIDs.reserve(n);
	}
};

struct StaticMeshRenderingInput
{
	const SceneProxy*                       scene;
	const Camera*                           camera;
	EIndirectDrawMode                       indirectDrawMode;
	bool                                    bGpuCulling;

	ConstantBufferView*                     sceneUniformBuffer;
	GPUScene*                               gpuScene;
	GPUCulling*                             gpuCulling;
	const GraphicsPipelineStatePermutation* psoPermutation;

	ShaderParameterTable*                   SPT;
	DescriptorHeap*                         passDescriptor;
	DescriptorIndexTracker*                 descriptorIndexTracker;
};

class StaticMeshRendering final
{
public:
	static void renderStaticMeshes(
		RenderCommandList* commandList,
		const FrameInfo& frameInfo,
		const StaticMeshRenderingInput& input);

private:
	static void renderForPipeline(
		RenderCommandList* commandList,
		const FrameInfo& frameInfo,
		const StaticMeshRenderingInput& input,
		GraphicsPipelineKey pipelineKey,
		const StaticMeshDrawList& drawList);
};
