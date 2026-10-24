#pragma once

#include "core/cymath.h"
#include "core/smart_pointer.h"
#include "render/util/volatile_descriptor.h"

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
	};

	void initialize(RenderDevice* inDevice);

	void executeKernel(RenderCommandList* commandList, const FrameInfo& frameInfo, const PassInput& passInput);

private:
	void initializePipelines();
	void initializeResources();
	void executeNewPathKernel(RenderCommandList* commandList, const FrameInfo& frameInfo, const PassInput& passInput);
	void resizeHitGroupShaderTable(uint32 resourceIndex, const SceneProxy* scene);

private:
	RenderDevice* device = nullptr;

	RNGInt<uint32>                           sobolSeedRng;

	UniquePtr<ComputePipelineState>          logicKernelPipeline;
	VolatileDescriptorHelper                 logicPassDescriptor;

	UniquePtr<ComputePipelineState>          newPathKernelPipeline;
	VolatileDescriptorHelper                 newPathPassDescriptor;

	UniquePtr<ComputePipelineState>          materialKernelPipeline;
	VolatileDescriptorHelper                 materialPassDescriptor;

	UniquePtr<RaytracingPipelineStateObject> raytracingPipeline;
	VolatileDescriptorHelper                 raytracingPassDescriptor;
	UniquePtr<RaytracingShaderTable>         raygenShaderTable;
	UniquePtr<RaytracingShaderTable>         missShaderTable;
	BufferedUniquePtr<RaytracingShaderTable> hitGroupShaderTable;
	std::vector<uint32>                      totalHitGroupShaderRecord;

	UniquePtr<Buffer>                        pathPoolBuffer;
	UniquePtr<UnorderedAccessView>           pathPoolBufferUAV;
	UniquePtr<Buffer>                        pathPoolCounterBuffer;
	UniquePtr<UnorderedAccessView>           pathPoolCounterBufferUAV;
};
