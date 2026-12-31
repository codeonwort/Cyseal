#pragma once

#include "core/cymath.h"
#include "core/smart_pointer.h"
#include "render/util/volatile_descriptor.h"

class SceneProxy;

class PathTracingMegaKernel
{
public:
	struct PassInput
	{
		const SceneProxy*          scene;
		class GPUScene*            gpuScene;
		class ClearResourcePass*   clearResourcePass;
		AccelerationStructure*     raytracingScene;
		uint32                     sceneWidth;
		uint32                     sceneHeight;
		uint32                     randomSeed;
		int32                      samplesPerPixel;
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
	void resizeHitGroupShaderTable(uint32 resourceIndex, const SceneProxy* scene);

private:
	RenderDevice* device = nullptr;

	RNG<float>                               rng;

	UniquePtr<RaytracingPipelineStateObject> raytracingPipeline;
	UniquePtr<RaytracingShaderTable>         raygenShaderTable;
	UniquePtr<RaytracingShaderTable>         missShaderTable;
	BufferedUniquePtr<RaytracingShaderTable> hitGroupShaderTable;
	std::vector<uint32>                      totalHitGroupShaderRecord;
	VolatileDescriptorHelper                 passDescriptor;
};
