#pragma once

#include "scene_render_pass.h"
#include "render/renderer_constants.h"
#include "render/renderer_options.h"
#include "rhi/pipeline_state.h"
#include "rhi/gpu_resource.h"
#include "rhi/gpu_resource_binding.h"
#include "util/volatile_descriptor.h"
#include "core/smart_pointer.h"

class RenderCommandList;
class ShaderResourceView;

struct BufferVisualizationInput
{
	Texture*                   renderTarget                       = nullptr;
	EBufferVisualizationMode   mode                               = (EBufferVisualizationMode)0;
	uint32                     scaledRenderWidth                  = 0;
	uint32                     scaledRenderHeight                 = 0;
	ConstantBufferView*        sceneUniformCBV                    = nullptr;
	EGBufferDebugMode          gbufferDebugMode                   = (EGBufferDebugMode)0;
	ShaderResourceView*        gbufferSRVs[NUM_GBUFFERS]          = { nullptr, };
	ShaderResourceView*        sceneColorSRV                      = nullptr;
	ShaderResourceView*        shadowMaskSRV                      = nullptr;
	EIndirectDiffuseDebugMode  indirectDiffuseDebugMode           = (EIndirectDiffuseDebugMode)0;
	ShaderResourceView*        indirectDiffuseSRV                 = nullptr;
	ShaderResourceView*        indirectDiffuseMomentSRV           = nullptr;
	ShaderResourceView*        indirectSpecularSRV                = nullptr;
	ShaderResourceView*        velocityMapSRV                     = nullptr;
	EVisibilityBufferDebugMode visibilityBufferDebugMode          = (EVisibilityBufferDebugMode)0;
	ShaderResourceView*        visibilityBufferSRVs[NUM_VBUFFERS] = { nullptr, };
	ShaderResourceView*        barycentricCoordSRV                = nullptr;
	ShaderResourceView*        visGbufferSRVs[NUM_GBUFFERS]       = { nullptr, };
	ShaderResourceView*        opticalFlowVectorXSRV              = nullptr;
	ShaderResourceView*        opticalFlowVectorYSRV              = nullptr;
	uint32                     opticalFlowVectorSizeX             = 0;
	uint32                     opticalFlowVectorSizeY             = 0;
	ShaderResourceView*        interpolatedFrameSRV               = nullptr;
};

// Visualize intermediate rendering data during frame rendering.
class BufferVisualization final : public SceneRenderPass
{
public:
	void initialize(RenderDevice* inRenderDevice);

	void renderVisualization(RenderCommandList* commandList, const FrameInfo& frameInfo, const BufferVisualizationInput& passInput);

private:
	GraphicsPipelineState* getPipelineState(Texture* renderTarget) const;

	std::vector<EPixelFormat>                rtvFormats;
	BufferedUniquePtr<GraphicsPipelineState> pipelineStates;

	VolatileDescriptorHelper                 passDescriptor;
};
