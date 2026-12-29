#pragma once

#include "renderer.h"
#include "renderer_constants.h"
#include "rhi/rhi_forward.h"
#include "rhi/gpu_resource_view.h"
#include "core/smart_pointer.h"

// Should match with common.hlsl
struct SceneUniform
{
	Float4x4      viewMatrix;
	Float4x4      projMatrix;
	Float4x4      viewProjMatrix;

	Float4x4      viewInvMatrix;
	Float4x4      projInvMatrix;
	Float4x4      viewProjInvMatrix;

	Float4x4      prevViewProjMatrix;
	Float4x4      prevViewProjInvMatrix;

	float         unscaledScreenResolution[4]; // (w, h, 1/w, 1/h)
	float         screenResolution[4];         // (w, h, 1/w, 1/h)
	float         prevScreenResolution[4];     // (w, h, 1/w, 1/h)
	CameraFrustum cameraFrustum;
	vec3          cameraPosition; float _pad0;
	vec3          sunDirection;   float _pad1;
	vec3          sunIlluminance; float _pad2;
};

class SimpleMovingAverage
{
public:
	void init(uint32 windowSize)
	{
		values.resize(windowSize);
	}
	void push(float x)
	{
		values[currIx] = x;
		currIx = (currIx + 1) % values.size();
		itemCount = itemCount + 1;
		if (itemCount > (uint32)values.size()) itemCount = (uint32)values.size();
	}
	float getAverage() const
	{
		float avg = 0.0f;
		for (uint32 i = 0; i < itemCount; ++i) avg += values[i];
		avg /= (float)itemCount;
		return avg;
	}
private:
	uint32 itemCount = 0;
	uint32 currIx = 0;
	std::vector<float> values;
};

// Render a 3D scene with hybrid rendering. (rasterization + raytracing)
class SceneRenderer final : public Renderer
{
public:
	~SceneRenderer() = default;

	virtual void initialize(RenderDevice* renderDevice) override;
	virtual void destroy() override;
	virtual void render(const SceneProxy* scene, const Camera* camera, const RendererOptions& renderOptions) override;

	/// <summary>
	/// Recreate internal render targets for the target render resolution.
	/// Do not apply render resolution scale to the arguments.
	/// </summary>
	/// <param name="sceneWidth">Width of new render resolution.</param>
	/// <param name="sceneHeight">Height of new render resolution.</param>
	virtual void recreateSceneTextures(uint32 sceneWidth, uint32 sceneHeight) override;

	virtual void enqueueCustomCommands(std::vector<RenderCommandList::CustomCommandType>&& inCommands) override;

private:
	void resetCommandList(RenderCommandAllocator* commandAllocator, RenderCommandList* commandList);
	void immediateFlushCommandQueue(RenderCommandQueue* commandQueue, RenderCommandAllocator* commandAllocator, RenderCommandList* commandList);

	void updateSceneUniform(RenderCommandList* commandList, uint32 frameIndex, const SceneProxy* scene, const Camera* camera, uint32 sceneWidth, uint32 sceneHeight);

	void rebuildFrameResources(RenderCommandList* commandList, const SceneProxy* scene);

	// Rebuild all BLASes and the TLAS.
	void rebuildAccelerationStructure(RenderCommandList* commandList, const SceneProxy* scene);

	// Only update some BLAS instance transforms and rebuild the TLAS.
	void refitAccelerationStructure(RenderCommandList* commandList, const SceneProxy* scene);

	void createFinalBlitRTV(RenderCommandList* commandList, const RendererOptions& renderOptions);

private:
	RenderDevice* device = nullptr;

	std::vector<RenderCommandList::CustomCommandType> customCommands;

	struct DeferredCleanup { GPUResource* resource; /*uint32 count;*/ }; // Don't remember why I put 'count' there...?
	std::vector<DeferredCleanup> deferredCleanupList;

	SceneUniform sceneUniformData;
	SceneUniform prevSceneUniformData;

	uint32 frameID = 0;
	SimpleMovingAverage avgFrameTime;
	float prevInterpTime = 0.0f;

	// ------------------------------------------------------------------------
	// #todo-renderer: Temporarily manage render targets in the renderer.

	// Unscaled render resolution. Render targets are created with this size.
	// The renderer might use only subregions of render targets if render scale is below 100%.
	uint32                                 renderResolutionX = 0;
	uint32                                 renderResolutionY = 0;

	// (render resolution) * (render scale) of prev frame.
	// Used for sampling prev frame render targets. (e.g., RT_prevSceneDepth)
	uint32                                 prevScaledRenderResolutionX = 0;
	uint32                                 prevScaledRenderResolutionY = 0;

	UniquePtr<Texture>                     RT_visibilityBuffers[2];
	UniquePtr<ShaderResourceView>          visibilityBufferSRVs[2];
	UniquePtr<RenderTargetView>            visibilityBufferRTVs[2];

	UniquePtr<Texture>                     RT_barycentricCoord;
	UniquePtr<ShaderResourceView>          barycentricCoordSRV;
	UniquePtr<UnorderedAccessView>         barycentricCoordUAV;

	// gbuffers constructed from visibility buffer.
	// #todo-visibility: Could just use RT_gbuffers when vis buffer is enabled,
	// but keep as separate resources for easy comparison in case something goes wrong.
	UniquePtr<Texture>                     RT_visGbuffers[NUM_GBUFFERS];
	UniquePtr<ShaderResourceView>          visGbufferSRVs[NUM_GBUFFERS];
	UniquePtr<UnorderedAccessView>         visGbufferUAVs[NUM_GBUFFERS];

	UniquePtr<Texture>                     RT_sceneColor;
	UniquePtr<ShaderResourceView>          sceneColorSRV;
	UniquePtr<UnorderedAccessView>         sceneColorUAV;
	UniquePtr<RenderTargetView>            sceneColorRTV;

	TextureCreateParams                    sceneDepthDesc;
	UniquePtr<Texture>                     RT_sceneDepth;
	UniquePtr<DepthStencilView>            sceneDepthDSV;
	UniquePtr<ShaderResourceView>          sceneDepthSRV;

	UniquePtr<Texture>                     RT_prevSceneDepth;
	UniquePtr<ShaderResourceView>          prevSceneDepthSRV;

	UniquePtr<Texture>                     RT_hiz;
	UniquePtr<ShaderResourceView>          hizSRV;
	BufferedUniquePtr<UnorderedAccessView> hizUAVs;

	UniquePtr<Texture>                     RT_velocityMap;
	UniquePtr<ShaderResourceView>          velocityMapSRV;
	UniquePtr<RenderTargetView>            velocityMapRTV;

	// Render gbuffers for hybrid raytracing.
	UniquePtr<Texture>                     RT_gbuffers[NUM_GBUFFERS];
	UniquePtr<RenderTargetView>            gbufferRTVs[NUM_GBUFFERS];
	UniquePtr<ShaderResourceView>          gbufferSRVs[NUM_GBUFFERS];
	UniquePtr<UnorderedAccessView>         gbufferUAVs[NUM_GBUFFERS];

	UniquePtr<Texture>                     RT_shadowMask;
	UniquePtr<RenderTargetView>            shadowMaskRTV;
	UniquePtr<ShaderResourceView>          shadowMaskSRV;
	UniquePtr<UnorderedAccessView>         shadowMaskUAV;

	UniquePtr<Texture>                     RT_indirectDiffuse;
	UniquePtr<ShaderResourceView>          indirectDiffuseSRV;
	UniquePtr<RenderTargetView>            indirectDiffuseRTV;
	UniquePtr<UnorderedAccessView>         indirectDiffuseUAV;

	UniquePtr<Texture>                     RT_indirectSpecular;
	UniquePtr<ShaderResourceView>          indirectSpecularSRV;
	UniquePtr<RenderTargetView>            indirectSpecularRTV;
	UniquePtr<UnorderedAccessView>         indirectSpecularUAV;
	UniquePtr<Buffer>                      indirectSpecularTileCoordBuffer;
	UniquePtr<UnorderedAccessView>         indirectSpecularTileCoordBufferUAV;
	UniquePtr<Buffer>                      indirectSpecularTileCounterBuffer;
	UniquePtr<UnorderedAccessView>         indirectSpecularTileCounterBufferUAV;

	UniquePtr<Texture>                     RT_pathTracing;
	UniquePtr<ShaderResourceView>          pathTracingSRV;
	UniquePtr<UnorderedAccessView>         pathTracingUAV;
	UniquePtr<RenderTargetView>            pathTracingRTV;

	// #todo-renderer: Temp dedicated memory and desc heap for scene uniforms
	UniquePtr<Buffer>                      sceneUniformMemory;
	UniquePtr<DescriptorHeap>              sceneUniformDescriptorHeap;
	BufferedUniquePtr<ConstantBufferView>  sceneUniformCBVs;

	UniquePtr<AccelerationStructure>       accelStructure;

	UniquePtr<ShaderResourceView>          grey2DSRV; // SRV for fallback texture
	UniquePtr<ShaderResourceView>          skyboxSRV;

	UniquePtr<Texture>                     RT_finalSceneColor; // This will be blitted to final target.
	UniquePtr<ShaderResourceView>          finalSceneColorSRV;
	UniquePtr<RenderTargetView>            finalSceneColorRTV;

	UniquePtr<RenderTargetView>            finalRenderTargetRTV; // Created if final target is not swapchain image.

	// ------------------------------------------------------------------------
	// Render passes
	class ClearResourcePass*      clearResourcePass      = nullptr;
	class IndirectDispatchHelper* indirectDispatchHelper = nullptr;
	class GPUScene*               gpuScene               = nullptr;
	class GPUCulling*             gpuCulling             = nullptr;
	class SVGFPass*               svgfPass               = nullptr;
	class RayTracedShadowsPass*   rayTracedShadowsPass   = nullptr;
	class DepthPrepass*           depthPrepass           = nullptr;
	class DecodeVisBufferPass*    decodeVisBufferPass    = nullptr;
	class BasePass*               basePass               = nullptr;
	class HiZPass*                hizPass                = nullptr;
	class SkyPass*                skyPass                = nullptr;
	class IndirectDiffusePass*    indirectDiffusePass    = nullptr;
	class IndirecSpecularPass*    indirectSpecularPass   = nullptr;
	class CombineLightingPass*    combineLightingPass    = nullptr;
	class ToneMapping*            toneMapping            = nullptr;
	class BufferVisualization*    bufferVisualization    = nullptr;
	class PathTracingPass*        pathTracingPass        = nullptr;
	class DenoiserPluginPass*     denoiserPluginPass     = nullptr;
	class StoreHistoryPass*       storeHistoryPass       = nullptr;
	class OpticalFlowPass*        opticalFlowPass        = nullptr;
	class FrameGenPass*           frameGenPass           = nullptr;
	class FinalBlitPass*          finalBlitPass          = nullptr;

	std::vector<class SceneRenderPass*> sceneRenderPasses;
};
