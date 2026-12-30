#pragma once

#include "core/smart_pointer.h"
#include "rhi/rhi_forward.h"
#include "rhi/texture.h"
#include "render/scene_render_pass.h"
#include "render/renderer_constants.h"
#include "render/util/volatile_descriptor.h"

struct DenoiserPluginInput
{
	uint32                 imageWidth;
	uint32                 imageHeight;
	ShaderResourceView*    sceneColorSRV;
	ShaderResourceView*    gbufferSRVs[NUM_GBUFFERS];
	Texture*               outputTexture; // Only used for realtime denoising.
	UnorderedAccessView*   outputTextureUAV;
};

class DenoiserPluginPass final : public SceneRenderPass
{
public:
	void initialize(RenderDevice* inDevice);

	// CPU denoising
	bool isOfflineDenoisingAvailable() const;
	void gbuffersToTextures(RenderCommandList* commandList, const FrameInfo& frameInfo, const DenoiserPluginInput& passInput);
	void executeOfflineDenoiser(RenderCommandList* commandList, uint32 dstWidth, uint32 dstHeight, Texture* dst);

	// GPU denoising
	bool isRealtimeDenoisingAvailable() const;
	void preprocessRealtimeDenoiser(RenderCommandList* commandList, const FrameInfo& frameInfo, const DenoiserPluginInput& passInput);
	void executeRealtimeDenoiser(RenderCommandList* commandList, const FrameInfo& frameInfo, const DenoiserPluginInput& passInput);

private:
	// CPU denoising
	void resizeTextures(RenderCommandList* commandList, uint32 newWidth, uint32 newHeight);

	// GPU denoising
	void resizeBuffers(RenderCommandList* commandList, uint32 newWidth, uint32 newHeight);
	void gbuffersToBuffers(RenderCommandList* commandList, const FrameInfo& frameInfo, const DenoiserPluginInput& passInput);
	void resultBufferToTexture(RenderCommandList* commandList, const FrameInfo& frameInfo, const DenoiserPluginInput& passInput);

private:
	RenderDevice*                      device = nullptr;

	struct OfflineResources
	{
		UniquePtr<ComputePipelineState>    toTexturesPipeline;
		VolatileDescriptorHelper           toTexturesPassDescriptor;

		UniquePtr<Texture>                 colorTexture;
		UniquePtr<Texture>                 albedoTexture;
		UniquePtr<Texture>                 normalTexture;
		UniquePtr<Texture>                 denoisedTexture;

		UniquePtr<UnorderedAccessView>     colorUAV;
		UniquePtr<UnorderedAccessView>     albedoUAV;
		UniquePtr<UnorderedAccessView>     normalUAV;

		SharedPtr<Texture::ReadbackHandle> colorReadbackHandle;
		SharedPtr<Texture::ReadbackHandle> albedoReadbackHandle;
		SharedPtr<Texture::ReadbackHandle> normalReadbackHandle;
	} offline;

	struct RealtimeResources
	{
		UniquePtr<ComputePipelineState>    toBuffersPipeline;
		VolatileDescriptorHelper           toBuffersPassDescriptor;

		UniquePtr<ComputePipelineState>    resolveResultPipeline;
		VolatileDescriptorHelper           resolveResultPassDescriptor;

		UniquePtr<Buffer>                  colorBuffer;
		UniquePtr<Buffer>                  albedoBuffer;
		UniquePtr<Buffer>                  normalBuffer;
		UniquePtr<Buffer>                  resultBuffer;

		UniquePtr<UnorderedAccessView>     colorBufferUAV;
		UniquePtr<UnorderedAccessView>     albedoBufferUAV;
		UniquePtr<UnorderedAccessView>     normalBufferUAV;
		UniquePtr<ShaderResourceView>      resultBufferSRV;
		UniquePtr<UnorderedAccessView>     resultBufferUAV;
	} realtime;
};
