#pragma once

#include "scene_render_pass.h"
#include "rhi/rhi_forward.h"
#include "rhi/pipeline_state.h"
#include "rhi/descriptor_heap.h"
#include "util/volatile_descriptor.h"

struct BilateralBlurInput
{
	uint32               imageWidth;
	uint32               imageHeight;
	int32                blurCount;
	float                cPhi; // color weight
	float                nPhi; // normal weight
	float                pPhi; // position weight
	ConstantBufferView*  sceneUniformCBV;
	Texture*             inColorTexture;
	UnorderedAccessView* inColorUAV;
	Texture*             inMomentTexture; // x, y: first, second raw moment
	ShaderResourceView*  inMomentSRV;
	// #wip: These are assumed to be in ShaderResource state but is the assumption ok?
	ShaderResourceView*  inSceneDepthSRV;
	ShaderResourceView*  inGBuffer0SRV;
	ShaderResourceView*  inGBuffer1SRV;
	Texture*             outColorTexture;
	UnorderedAccessView* outColorUAV;
	uint32               feedbackPhase; // If (n > 0), the result is copied back to inColorTexture after blur is applied n times.
};

// Performs variance-guided edge-avoiding a-trous wavelet transform.
class BilateralBlur : public SceneRenderPass
{
public:
	void initialize(RenderDevice* inDevice);

	// Invoke every frame at the start of scene rendering.
	void resetPerFrameResources(const FrameInfo& frameInfo);

	void renderBilateralBlur(RenderCommandList* commandList, const FrameInfo& frameInfo, const BilateralBlurInput& passInput);

private:
	void resizeTexture(RenderCommandList* commandList, uint32 width, uint32 height);

	void initPhase(RenderCommandList* commandList, const FrameInfo& frameInfo, const BilateralBlurInput& passInput);
	void simpleBlurPhase(RenderCommandList* commandList, const FrameInfo& frameInfo, const BilateralBlurInput& passInput);
	void varianceGuidedFilterPhase(RenderCommandList* commandList, const FrameInfo& frameInfo, const BilateralBlurInput& passInput);

private:
	RenderDevice*                          device = nullptr;

	uint32                                 maxBlursPerFrame = 0;
	uint32                                 currentNumBlurs = 0;

	UniquePtr<ComputePipelineState>        initPipelineState;
	VolatileDescriptorHelper               initPassDescriptor;
	DescriptorIndexTracker                 initDescriptorTracker;

	UniquePtr<ComputePipelineState>        simpleBlurPipelineState;
	VolatileDescriptorHelper               simpleBlurPassDescriptor;
	DescriptorIndexTracker                 simpleBlurDescriptorTracker;

	// For indirect dispatch
	UniquePtr<CommandSignature>            simpleBlurCommandSignature;
	UniquePtr<IndirectCommandGenerator>    simpleBlurCommandGenerator;

	UniquePtr<ComputePipelineState>        varianceGuidedFilterPipelineState;
	VolatileDescriptorHelper               varianceGuidedFilterPassDescriptor;
	DescriptorIndexTracker                 varianceGuidedFilterDescriptorTracker;

	UniquePtr<Texture>                     colorScratchTextures[2];
	UniquePtr<UnorderedAccessView>         colorScratchUAVs[2];
	UniquePtr<Texture>                     varianceTextures[2];
	UniquePtr<UnorderedAccessView>         varianceUAVs[2];

	UniquePtr<Buffer>                      lowHistoryTileBuffer; // 8x8 tiles with any pixel history < 4 frames after disocclusion.
	UniquePtr<ShaderResourceView>          lowHistoryTileSRV;
	UniquePtr<UnorderedAccessView>         lowHistoryTileUAV;
	UniquePtr<Buffer>                      lowHistoryTileArgsBuffer;
	UniquePtr<UnorderedAccessView>         lowHistoryTileArgsUAV;

	float                                  gaussianKernel5x5[4 * 25]; // (weight, offsetX, offsetY, unused)
	float                                  gaussianKernel7x7[4 * 49];
};
