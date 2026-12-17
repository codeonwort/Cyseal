#pragma once

#include "core/cymath.h"
#include "core/smart_pointer.h"
#include "rhi/pipeline_state.h"
#include "render/util/volatile_descriptor.h"
#include "render/util/indirect_dispatch_helper.h"

class SceneProxy;

class PathTracingWavefrontKernel
{
public:
	struct PassInput
	{
		const SceneProxy*          scene;
		class GPUScene*            gpuScene;
		AccelerationStructure*     raytracingScene;
		uint32                     renderTargetWidth;
		uint32                     renderTargetHeight;
		uint32                     randomSeed;
		// Input resources
		ConstantBufferView*        sceneUniformBuffer;
		ShaderResourceView*        sceneDepthSRV;
		ShaderResourceView*        skyboxSRV;
		// Output resources; one for direct lighting, another for indirect lighting.
		Texture*                   raytracingTextures[2];
		UnorderedAccessView*       raytracingUAVs[2];
		// #wip: For debugging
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
	struct PathPoolResources
	{
		UniquePtr<Buffer>                    buffer;
		UniquePtr<ShaderResourceView>        bufferSRV;
		UniquePtr<UnorderedAccessView>       bufferUAV;
		UniquePtr<Buffer>                    counterBuffer;
		UniquePtr<ShaderResourceView>        counterBufferSRV;
		UniquePtr<UnorderedAccessView>       counterBufferUAV;
	};

	void initializePipelines();
	void initializeResources();
	void initializePathPoolResources(PathPoolResources* resources, uint32 maxPathCount, const wchar_t* bufferDebugName, const wchar_t* counterBufferDebugName);
	void executeNewPathKernel(RenderCommandList* commandList, const FrameInfo& frameInfo, const PassInput& passInput);
	void executeIntersectClosestKernel(RenderCommandList* commandList, const FrameInfo& frameInfo, const PassInput& passInput);
	void executeDebugVisualization(RenderCommandList* commandList, const FrameInfo& frameInfo, const PassInput& passInput);

private:
	RenderDevice*                            device = nullptr;

	RNGInt<uint32>                           sobolSeedRng;

	// Logic kernel

	UniquePtr<ComputePipelineState>          logicKernelPipeline;
	VolatileDescriptorHelper                 logicPassDescriptor;

	// NewPath kernel

	UniquePtr<ComputePipelineState>          newPathKernelPipeline;
	VolatileDescriptorHelper                 newPathPassDescriptor;

	PathPoolResources                        pathPool;
	PathPoolResources                        nextPathPool;
	PathPoolResources                        escapedPathPool;

	// IntersectClosest kernel

	UniquePtr<ComputePipelineState>          prepareIntersectClosestPipeline;
	VolatileDescriptorHelper                 prepareIntersectClosestPassDescriptor;
	UniquePtr<CommandSignature>              prepareIntersectClosestCommandSignature;
	UniquePtr<IndirectCommandGenerator>      prepareIntersectClosestCommandGenerator;
	UniquePtr<Buffer>                        prepareIntersectClosestCommandBuffer;
	UniquePtr<UnorderedAccessView>           prepareIntersectClosestCommandBufferUAV;

	UniquePtr<RaytracingPipelineStateObject> intersectClosestPipeline;
	VolatileDescriptorHelper                 intersectClosestPassDescriptor;
	UniquePtr<RaytracingShaderTable>         intersectClosestRaygenShaderTable;
	UniquePtr<RaytracingShaderTable>         intersectClosestMissShaderTable;
	BufferedUniquePtr<RaytracingShaderTable> intersectClosestHitGroupShaderTable;
	std::vector<uint32>                      intersectClosestTotalHitGroupShaderRecord;

	// Debug visualization

	UniquePtr<ComputePipelineState>          prepareDebugPipeline;
	VolatileDescriptorHelper                 prepareDebugPassDescriptor;
	UniquePtr<ComputePipelineState>          debugPipelines[2];
	VolatileDescriptorHelper                 debugPassDescriptors[2];
	IndirectDispatchComputeHelper            debugDispatchHelpers[2];
};
