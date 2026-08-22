#pragma once

#include "scene_render_pass.h"
#include "core/vec3.h"
#include "core/smart_pointer.h"
#include "rhi/rhi_forward.h"
#include "rhi/gpu_resource_view.h"
#include "util/volatile_descriptor.h"
#include "world/gpu_resource_asset.h"
#include "world/gpu_scene_allocators.h"

class SceneProxy;
class Camera;

struct GPUSceneInput
{
	const SceneProxy*   scene;
	const Camera*       camera;
};

class GPUScene final : public SceneRenderPass
{
public:
	struct MaterialDescriptorsDesc
	{
		ShaderResourceView* materialBufferSRV; // Structured buffer that contains all material constants per mesh section.
		DescriptorHeap*     srvHeap;           // Descriptor heap that contains all material textures.
		uint32              srvCount;          // Total material texture count.
	};

public:
	void initialize(RenderDevice* renderDevice);

	// Update GPU scene buffer.
	void renderGPUScene(RenderCommandList* commandList, const FrameInfo& frameInfo, const GPUSceneInput& passInput);

	void generateDrawcalls(RenderCommandList* commandList, const FrameInfo& frameInfo, const GPUSceneInput& passInput);

	// Might return null if no gpu scene item was allocated yet.
	ShaderResourceView* getGPUSceneBufferSRV() const;
	ShaderResourceView* getTransformBufferSRV() const;

	MaterialDescriptorsDesc queryMaterialDescriptors() const;

	inline uint32 getGPUSceneItemMaxCount() const { return gpuSceneMaxElements; }

	Buffer* getDrawcallBuffer() const;
	ShaderResourceView* getDrawcallBufferSRV() const;

	Buffer* getDrawcallCounterBuffer() const;

	uint32 getDrawIDOffset(uint32 pipelineFreeNumber) const;
	uint32 getDrawcallArgumentsStride() const;

private:
	void initializeSceneBufferPipeline();
	void initializeTransformBufferPipeline();
	void initializeMaterialBufferPipeline();
	void initializeDrawcallPipeline();

	void resizeGPUSceneItemAndTransformBuffers(RenderCommandList* commandList, uint32 maxElements, uint32 maxTransformElements);
	void resizeGPUSceneCommandBuffers(const FrameInfo& frameInfo, const SceneProxy* scene);
	void executeGPUSceneCommands(RenderCommandList* commandList, const FrameInfo& frameInfo, const SceneProxy* scene);

	void resizeTransformCommandBuffers(const FrameInfo& frameInfo, const SceneProxy* scene);
	void executeTransformCommands(RenderCommandList* commandList, const FrameInfo& frameInfo, const SceneProxy* scene);

	void resizeMaterialBuffer(RenderCommandList* commandList, uint32 maxNewElements);
	void resizeNewBindlessTextures(RenderCommandList* commandList, uint32 maxElements);
	void resizeMaterialCommandBuffer(const FrameInfo& frameInfo, const SceneProxy* scene);
	void executeMaterialCommands(RenderCommandList* commandList, const FrameInfo& frameInfo, const SceneProxy* scene);

	void resizeDrawcallBuffer(RenderCommandList* commandList, const SceneProxy* scene);

	// GPU scene buffer, transform buffer, material buffer, ... have the same logic.
	struct ResizeElementBufferParams
	{
		UniquePtr<Buffer>&              buffer;
		UniquePtr<ShaderResourceView>&  srv;
		UniquePtr<UnorderedAccessView>& uav;
		const wchar_t*                  bufferName;
		const wchar_t*                  oldBufferRename;
		uint32                          viewStride;
		uint32                          maxElements;
	};
	void resizeElementBufferUtil(RenderCommandList* commandList, const ResizeElementBufferParams& params);

	// GPU scene buffer, transform buffer, material buffer, ... have the same logic.
	struct ResizeCommandBufferParams
	{
		UniquePtr<Buffer>&              buffer;
		UniquePtr<ShaderResourceView>&  srv;
		uint32                          stride;
		uint32                          count;
		const wchar_t*                  commandName;
		uint32                          frameIndex;
	};
	void resizeCommandBufferUtil(const ResizeCommandBufferParams& params);

private:
	RenderDevice* device = nullptr;

	// ----------------------------------------------
	// GPU scene buffer

	uint32                                gpuSceneMaxElements = 0;
	UniquePtr<Buffer>                     gpuSceneBuffer;
	UniquePtr<ShaderResourceView>         gpuSceneBufferSRV;
	UniquePtr<UnorderedAccessView>        gpuSceneBufferUAV;

	// ----------------------------------------------
	// GPU scene commands

	UniquePtr<ComputePipelineState>       evictPipelineState;
	UniquePtr<ComputePipelineState>       allocPipelineState;
	VolatileDescriptorHelper              passDescriptor; // For all 2 pipelines above

	BufferedUniquePtr<Buffer>             gpuSceneEvictCommandBuffer;
	BufferedUniquePtr<Buffer>             gpuSceneAllocCommandBuffer;
	BufferedUniquePtr<ShaderResourceView> gpuSceneEvictCommandBufferSRV;
	BufferedUniquePtr<ShaderResourceView> gpuSceneAllocCommandBufferSRV;

	// ----------------------------------------------
	// Transform buffer

	uint32                                transformMaxElements = 0;
	UniquePtr<Buffer>                     transformBuffer; // transformBuffer[gpuSceneItem.transformIx] = transform
	UniquePtr<ShaderResourceView>         transformBufferSRV;
	UniquePtr<UnorderedAccessView>        transformBufferUAV;

	// ----------------------------------------------
	// Transform commands

	UniquePtr<ComputePipelineState>       transformPipelineState;
	VolatileDescriptorHelper              transformPassDescriptor;

	BufferedUniquePtr<Buffer>             transformCommandBuffer;
	BufferedUniquePtr<ShaderResourceView> transformCommandBufferSRV;

	// ----------------------------------------------
	// Material buffer

	// #todo-gpuscene: Texture or TextureAsset? which is proper?
	using UniqueSrvVec = std::vector<UniquePtr<ShaderResourceView>>;
	using BindlessTextureIndexAllocator = GPUSceneAssetIndexAllocator<WeakPtr<TextureAsset>, std::owner_less<std::weak_ptr<TextureAsset>>>;

	uint32                                materialMaxElements = 0;
	UniquePtr<Buffer>                     materialBuffer; // materialBuffer[gpuSceneItem.materialIx] = material
	UniquePtr<ShaderResourceView>         materialBufferSRV;
	UniquePtr<UnorderedAccessView>        materialBufferUAV;

	BindlessTextureIndexAllocator         bindlessTextureIndexAllocator;
	UniquePtr<DescriptorHeap>             bindlessTextureHeap;
	UniqueSrvVec                          bindlessSRVs;

	// ----------------------------------------------
	// Material commands

	// Can reuse the same pipeline.
	UniquePtr<ComputePipelineState>       materialPipelineState;
	VolatileDescriptorHelper              materialPassDescriptor;

	BufferedUniquePtr<Buffer>             materialCommandBuffer;
	BufferedUniquePtr<ShaderResourceView> materialCommandSRV;

	// ----------------------------------------------
	// Drawcall generation

	UniquePtr<ComputePipelineState>       drawcallPipelineState;
	VolatileDescriptorHelper              drawcallPassDescriptor;

	UniquePtr<Buffer>                     drawcallBuffer;
	UniquePtr<Buffer>                     drawcallCounterBuffer;
	UniquePtr<Buffer>                     drawcallOffsetBuffer;
	UniquePtr<ShaderResourceView>         drawcallBufferSRV;
	UniquePtr<UnorderedAccessView>        drawcallBufferUAV;
	UniquePtr<UnorderedAccessView>        drawcallCounterBufferUAV;
	UniquePtr<ShaderResourceView>         drawcallOffsetBufferSRV;

	std::vector<uint32>                   drawIDOffsets;
};
