#pragma once

#include "scene_render_pass.h"
#include "renderer_constants.h"
#include "core/smart_pointer.h"
#include "rhi/rhi_forward.h"
#include "rhi/pipeline_state.h"
#include "util/volatile_descriptor.h"

class GPUScene;

struct DecodeVisBufferPassInput
{
	uint32                  textureWidth;
	uint32                  textureHeight;
	GPUScene*               gpuScene;
	ConstantBufferView*     sceneUniformBuffer;
	Texture*                sceneDepthTexture;
	ShaderResourceView*     sceneDepthSRV;
	Texture*                visBufferTextures[NUM_VBUFFERS];
	ShaderResourceView*     visBufferSRVs[NUM_VBUFFERS];
	Texture*                barycentricTexture;
	UnorderedAccessView*    barycentricUAV;
	Texture*                visGBuffers[NUM_GBUFFERS];
	UnorderedAccessView*    visGBufferUAVs[NUM_GBUFFERS];
};

class DecodeVisBufferPass final : public SceneRenderPass
{
public:
	void initialize(RenderDevice* inRenderDevice);

	void decodeVisBuffer(RenderCommandList* commandList, const FrameInfo& frameInfo, const DecodeVisBufferPassInput& passInput);

private:
	RenderDevice* device = nullptr;

	UniquePtr<ComputePipelineState> decodePipeline;
	VolatileDescriptorHelper        decodePassDescriptor;
};
