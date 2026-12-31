#pragma once

#include "path_tracing_mega_kernel.h"
#include "path_tracing_wavefront_kernel.h"

#include "core/int_types.h"
#include "core/cymath.h"
#include "core/smart_pointer.h"
#include "rhi/rhi_forward.h"
#include "rhi/gpu_resource_view.h"
#include "rhi/texture.h"
#include "render/renderer_constants.h"
#include "render/scene_render_pass.h"
#include "render/renderer_options.h"
#include "render/util/volatile_descriptor.h"
#include "render/util/texture_sequence.h"

class SceneProxy;
class Camera;
class ClearResourcePass;
class IndirectDispatchHelper;

struct PathTracingInput
{
	const SceneProxy*          scene;
	const Camera*              camera;
	EPathTracingMode           mode;
	EPathTracingKernel         kernel;
	uint32                     randomSeed;
	int32                      samplesPerPixel;

	bool                       bCameraHasMoved;
	bool                       bSkipReprojection;
	bool                       bSkipReconstruction;
	uint32                     sceneWidth;
	uint32                     sceneHeight;

	class GPUScene*            gpuScene;
	class SVGFPass*            svgfPass;
	ClearResourcePass*         clearResourcePass;
	IndirectDispatchHelper*    indirectDispatchHelper;

	AccelerationStructure*     raytracingScene;
	ConstantBufferView*        sceneUniformBuffer;
	Texture*                   sceneColorTexture;
	UnorderedAccessView*       sceneColorUAV;
	RenderTargetView*          sceneColorRTV;
	ShaderResourceView*        sceneDepthSRV;
	ShaderResourceView*        prevSceneDepthSRV;
	ShaderResourceView*        velocityMapSRV;
	ShaderResourceView*        gbufferSRVs[NUM_GBUFFERS];
	ShaderResourceView*        skyboxSRV;
};


class PathTracingPass final : public SceneRenderPass
{
public:
	void initialize(RenderDevice* inDevice);

	bool isAvailable() const;

	void renderPathTracing(RenderCommandList* commandList, const FrameInfo& frameInfo, const PathTracingInput& passInput);

private:
	void initializeTemporalPipeline();
	void initializeFinalMergePipeline();

	void executeMegaKernel(RenderCommandList* commandList, const FrameInfo& frameInfo, const PathTracingInput& passInput);
	PathTracingWavefrontKernel::PassOutput executeWavefrontKernel(RenderCommandList* commandList, const FrameInfo& frameInfo, const PathTracingInput& passInput);
	void executeTemporalReconstruction(RenderCommandList* commandList, const FrameInfo& frameInfo, const PathTracingInput& passInput);
	void executeVarianceGuidedFilter(RenderCommandList* commandList, const FrameInfo& frameInfo, const PathTracingInput& passInput);

	struct FinalMergeParams
	{
		Texture*             inputTexture0 = nullptr;
		UnorderedAccessView* inputUAV0     = nullptr;
		Texture*             inputTexture1 = nullptr;
		UnorderedAccessView* inputUAV1     = nullptr;
	};
	void executeFinalMerge(RenderCommandList* commandList, const FrameInfo& frameInfo, const PathTracingInput& passInput, const FinalMergeParams& mergeInput);

	void resizeTextures(RenderCommandList* commandList, uint32 newWidth, uint32 newHeight);

private:
	RenderDevice*                            device = nullptr;

	// Raytracing kernels //

	PathTracingMegaKernel                    megaKernel;
	PathTracingWavefrontKernel               wavefrontKernel;
	// Noisy result of raytracing kernels. One for direct lighting, another for indirect lighting.
	UniquePtr<Texture>                       raytracingTextures[2];
	UniquePtr<ShaderResourceView>            raytracingSRVs[2];
	UniquePtr<UnorderedAccessView>           raytracingUAVs[2];

	// Spatiotemporal reconstruction //

	UniquePtr<ComputePipelineState>          temporalPipeline;
	VolatileDescriptorHelper                 temporalPassDescriptor;
	uint32                                   historyWidth = 0;
	uint32                                   historyHeight = 0;
	TextureSequence                          directColorHistory;
	TextureSequence                          directMomentHistory;
	TextureSequence                          giColorHistory;
	TextureSequence                          giMomentHistory;

	// Final merge //

	UniquePtr<ComputePipelineState>          finalMergePipeline;
	VolatileDescriptorHelper                 finalMergePassDescriptor;
	UniquePtr<Texture>                       finalTextures[2]; // Final direct lighting.
	UniquePtr<UnorderedAccessView>           finalUAVs[2]; // Final indirect lighting.
};
