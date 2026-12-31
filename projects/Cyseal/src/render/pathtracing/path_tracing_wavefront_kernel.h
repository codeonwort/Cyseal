#pragma once

#include "core/cymath.h"
#include "core/smart_pointer.h"
#include "rhi/pipeline_state.h"
#include "rhi/descriptor_heap.h"
#include "render/material.h"
#include "render/util/volatile_descriptor.h"

// #todo-wavefront: No perf improvement from SoA ??? :/
#define WAVEFRONT_SOA 1

class SceneProxy;
class GPUScene;
class ClearResourcePass;
class IndirectDispatchHelper;

class PathTracingWavefrontKernel
{
public:
	struct PassInput
	{
		const SceneProxy*          scene;
		GPUScene*                  gpuScene;
		ClearResourcePass*         clearResourcePass;
		IndirectDispatchHelper*    indirectDispatchHelper;
		AccelerationStructure*     raytracingScene;
		uint32                     renderTargetWidth;
		uint32                     renderTargetHeight;
		uint32                     randomSeed;
		int32                      samplesPerPixel;
		// Input resources
		ConstantBufferView*        sceneUniformBuffer;
		ShaderResourceView*        sceneDepthSRV;
		ShaderResourceView*        skyboxSRV;
		// Output resources; one for direct lighting, another for indirect lighting.
		Texture*                   raytracingTextures[2];
		UnorderedAccessView*       raytracingUAVs[2];
		// #todo-wavefront: For debug output
		Texture*                   sceneColorTexture;
		UnorderedAccessView*       sceneColorUAV;
	};
	struct PassOutput
	{
		bool                       bDebugOutput;
	};

	void initialize(RenderDevice* inDevice);

	PassOutput executeKernel(RenderCommandList* commandList, const FrameInfo& frameInfo, const PassInput& passInput);

private:
	// Guarantees that each SRVs and UAVs are consecutive in the descriptor heap,
	// so that they can be bound to SPT as an array of buffers.
	struct PathPoolResources
	{
		uint32                            itemSize = 0;
		uint32                            arrayLength = 0;
		uint32                            maxPathCount = 0;
		std::vector<Buffer*>              buffers;
		std::vector<ShaderResourceView*>  bufferSRVs;
		std::vector<UnorderedAccessView*> bufferUAVs;
		std::vector<Buffer*>              counterBuffers;
		std::vector<ShaderResourceView*>  counterBufferSRVs;
		std::vector<UnorderedAccessView*> counterBufferUAVs;

		~PathPoolResources();
	};

	void initializePipelines();
	void resizePathPools(RenderCommandList* commandList, uint32 maxPathCount);
	void resizePathPoolResources(RenderCommandList* commandList, PathPoolResources* resources, uint32 itemSize, uint32 arrayLength, uint32 maxPathCount, const wchar_t* bufferDebugName, const wchar_t* counterBufferDebugName);
	void resizeLightingBuffers(RenderCommandList* commandList, uint32 width, uint32 height);
	void resetWavefrontResources(RenderCommandList* commandList, const FrameInfo& frameInfo, const PassInput& passInput);
	void resetWavefrontCounters(RenderCommandList* commandList, const FrameInfo& frameInfo, const PassInput& passInput);
	void executeNewPathKernel(RenderCommandList* commandList, const FrameInfo& frameInfo, const PassInput& passInput, uint32 sppIndex);
	void executeIntersectClosestKernel(RenderCommandList* commandList, const FrameInfo& frameInfo, const PassInput& passInput, uint32 wavefrontDepth, uint32 sppIndex);
	void executeEvalMaterialKernel(RenderCommandList* commandList, const FrameInfo& frameInfo, const PassInput& passInput, uint32 wavefrontDepth, uint32 sppIndex);
	void executeExtensionRayKernel(RenderCommandList* commandList, const FrameInfo& frameInfo, const PassInput& passInput, uint32 wavefrontDepth, uint32 sppIndex);
	void executeResolveKernel(RenderCommandList* commandList, const FrameInfo& frameInfo, const PassInput& passInput);
	void executeDebugVisualization(RenderCommandList* commandList, const FrameInfo& frameInfo, const PassInput& passInput, uint32 debugMode);

private:
	RenderDevice*                            device = nullptr;

	RNGInt<uint32>                           sobolSeedRng;
	RNG<float>                               rng;

	PathPoolResources                        pathPools;
	uint32                                   currentPathPoolIndex;
	uint32                                   nextPathPoolIndex;
#if WAVEFRONT_SOA
	// Since counters will be always same, use SoA0's counter buffer whenever counter is needed.
	PathPoolResources                        evalMaterialPools_SoA0;
	PathPoolResources                        evalMaterialPools_SoA1;
	PathPoolResources                        evalMaterialPools_SoA2;
	PathPoolResources                        evalMaterialPools_SoA3;
	PathPoolResources                        evalMaterialPools_SoA4;
#else
	PathPoolResources                        evalMaterialPools;
#endif
	PathPoolResources                        extensionPathPools; // 0 = sparse, 1 = stream compaction

	UniquePtr<Buffer>                        lightingBuffers[2]; // 0 = direct lighting, 1 = indirect lighting
	UniquePtr<ShaderResourceView>            lightingBufferSRVs[2];
	UniquePtr<UnorderedAccessView>           lightingBufferUAVs[2];

	// NewPath kernel

	UniquePtr<ComputePipelineState>          newPathKernelPipeline;
	VolatileDescriptorHelper                 newPathPassDescriptor;
	DescriptorIndexTracker                   newPathPassDescriptorTracker;

	// IntersectClosest kernel

	UniquePtr<RaytracingPipelineStateObject> intersectClosestPipeline;
	VolatileDescriptorHelper                 intersectClosestPassDescriptor;
	DescriptorIndexTracker                   intersectClosestPassDescriptorTracker;
	UniquePtr<RaytracingShaderTable>         intersectClosestRaygenShaderTable;
	UniquePtr<RaytracingShaderTable>         intersectClosestMissShaderTable;
	BufferedUniquePtr<RaytracingShaderTable> intersectClosestHitGroupShaderTable;
	std::vector<uint32>                      intersectClosestTotalHitGroupShaderRecord;

	// EvalMaterial kernel

	UniquePtr<ComputePipelineState>          evalMaterialKernelPipelines[(uint32)EMaterialId::kLast];
	VolatileDescriptorHelper                 evalMaterialPassDescriptors[(uint32)EMaterialId::kLast];
	DescriptorIndexTracker                   evalMaterialPassDescriptorTrackers[(uint32)EMaterialId::kLast];

	// ExtensionRay kernel

	UniquePtr<RaytracingPipelineStateObject> extensionRayPipeline;
	VolatileDescriptorHelper                 extensionRayPassDescriptor;
	DescriptorIndexTracker                   extensionRayPassDescriptorTracker;
	UniquePtr<RaytracingShaderTable>         extensionRayRaygenShaderTable;
	UniquePtr<RaytracingShaderTable>         extensionRayMissShaderTable;
	BufferedUniquePtr<RaytracingShaderTable> extensionRayHitGroupShaderTable;
	std::vector<uint32>                      extensionRayTotalHitGroupShaderRecord;

	// Resolve kernel

	UniquePtr<ComputePipelineState>          resolvePipeline;
	VolatileDescriptorHelper                 resolvePassDescriptor;

	// Util: Indirect dispatch rays

	UniquePtr<ComputePipelineState>          prepareIndirectRaysPipeline;
	VolatileDescriptorHelper                 prepareIndirectRaysPassDescriptor;
	DescriptorIndexTracker                   prepareIndirectRaysTracker;
	UniquePtr<CommandSignature>              prepareIndirectRaysCommandSignature;
	UniquePtr<IndirectCommandGenerator>      prepareIndirectRaysCommandGenerator;
	UniquePtr<Buffer>                        prepareIndirectRaysCommandBuffer;
	UniquePtr<UnorderedAccessView>           prepareIndirectRaysCommandBufferUAV;
	uint32                                   numIndirectRaysInvocations;

	// Util: Stream compaction

	UniquePtr<ComputePipelineState>          streamCompactionPipeline;
	VolatileDescriptorHelper                 streamCompactionPassDescriptor;
	DescriptorIndexTracker                   streamCompactionPassDescriptorTracker;

	// Debug visualization

	UniquePtr<ComputePipelineState>          debugPipelines[2];
	VolatileDescriptorHelper                 debugPassDescriptors[2];
};
