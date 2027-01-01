#pragma once

#include "rhi_forward.h"
#include "gpu_resource.h"
#include "gpu_resource_view.h"
#include "buffer.h"
#include "texture.h"
#include "pipeline_state.h"
#include "shader.h"
#include "pixel_format.h"
#include "render_device_capabilities.h"
#include "util/logging.h"

class IDenoiserDevice;
class BufferSharedHandle;
class SwapChainImage;

enum class ERenderDeviceRawAPI
{
	DirectX12,
	Vulkan
};

enum class EWindowType
{
	FULLSCREEN,
	BORDERLESS,
	WINDOWED
};

struct SwapChainCreateParams
{
	bool                     bHeadless          = false; // If true, swap chain won't be created.
	void*                    nativeWindowHandle = nullptr;
	EWindowType              windowType         = EWindowType::WINDOWED;
	uint32                   windowWidth        = 1920;
	uint32                   windowHeight       = 1080;

	static SwapChainCreateParams noSwapChain()
	{
		return SwapChainCreateParams{ .bHeadless = true, };
	}
};

struct RenderDeviceCreateParams
{
	SwapChainCreateParams    swapChainParams     = SwapChainCreateParams::noSwapChain();

	ERenderDeviceRawAPI      rawAPI;

	// Required capability tiers
	ERaytracingTier          raytracingTier      = ERaytracingTier::MaxTier;
	EVariableShadingRateTier vrsTier             = EVariableShadingRateTier::MaxTier;
	EMeshShaderTier          meshShaderTier      = EMeshShaderTier::MaxTier;
	ESamplerFeedbackTier     samplerFeedbackTier = ESamplerFeedbackTier::MaxTier;

	// Enable debug layer (dx) or validation layer (vk)
	bool                     enableDebugLayer    = true;
	// Attach GPU debugger, for example PIX for DX12.
	bool                     bAttachGPUDebugger  = false;
};

// DXGI_QUERY_VIDEO_MEMORY_INFO
// #todo-rhi: No equivalent API in Vulkan?
struct VideoMemoryInfo
{
	uint64 currentUsage; // in bytes
};

// ID3D12Device
// VkDevice
class RenderDevice
{
	
public:
	RenderDevice() = default;
	virtual ~RenderDevice() = default;

	void initialize(const RenderDeviceCreateParams& inCreateParams);
	void destroy();

	virtual void onInitialize(const RenderDeviceCreateParams& createParams) = 0;
	virtual void onDestroy() {}

	/// Invoked by device users, then the device does something (like DRED report in D3D12).
	virtual void onDeviceRemoved() {}

	virtual void recreateSwapChain(void* nativeWindowHandle, uint32 width, uint32 height) = 0;

	virtual void flushCommandQueue() = 0;

	// ------------------------------------------------------------------------
	// Plugin: GPU debugger

	/// <summary>
	/// To use, this device should have been initialized with RenderDeviceCreateParams::bAttachGPUDebugger set to true.
	// Call after any in-flight GPU commands for prev frame are finished and before executing any GPU commands for current frame.
	/// </summary>
	/// <param name="filepath">Path to save the capture.</param>
	virtual void beginGPUCapture(const std::wstring& filepath) = 0;

	// To use, this device should have been initialized with RenderDeviceCreateParams::bAttachGPUDebugger set to true.
	// Call after any in-flight GPU commands for current frame are finished.
	virtual void endGPUCapture() = 0;

	// ------------------------------------------------------------------------
	// Plugin: DearImgui

	virtual void initializeDearImgui();
	virtual void beginDearImguiNewFrame() = 0;
	virtual void renderDearImgui(RenderCommandList* commandList, SwapChainImage* swapChainImage) = 0;
	virtual void shutdownDearImgui();
	inline DescriptorHeap* getDearImguiSRVHeap() const { return imguiSRVHeap; }

	// ------------------------------------------------------------------------
	// Plugin: Intel OpenImageDenoise

	void initializeDenoiserDevice();

	// ------------------------------------------------------------------------
	// Create

	virtual RenderCommandList* createRenderCommandList() = 0;
	virtual RenderCommandAllocator* createRenderCommandAllocator() = 0;

	// #todo-renderdevice: Remove createVertexBuffer and createIndexBuffer?
	// #todo-renderdevice: uint64 for sizeInBytes
	virtual VertexBuffer* createVertexBuffer(uint32 sizeInBytes, EBufferAccessFlags usageFlags, const wchar_t* inDebugName = nullptr) = 0;
	virtual VertexBuffer* createVertexBuffer(VertexBufferPool* pool, uint64 offsetInPool, uint32 sizeInBytes) = 0;

	virtual IndexBuffer* createIndexBuffer(uint32 sizeInBytes, EPixelFormat format, EBufferAccessFlags usageFlags, const wchar_t* inDebugName = nullptr) = 0;
	virtual IndexBuffer* createIndexBuffer(IndexBufferPool* pool, uint64 offsetInPool, uint32 sizeInBytes, EPixelFormat format) = 0;

	virtual Buffer* createBuffer(const BufferCreateParams& createParams) = 0;
	virtual Texture* createTexture(const TextureCreateParams& createParams) = 0;

	virtual ShaderStage* createShader(EShaderStage shaderStage, const char* debugName) = 0;

	virtual GraphicsPipelineState* createGraphicsPipelineState(const GraphicsPipelineDesc& desc) = 0;
	virtual ComputePipelineState* createComputePipelineState(const ComputePipelineDesc& desc) = 0;
	
	virtual RaytracingPipelineStateObject* createRaytracingPipelineStateObject(const RaytracingPipelineStateObjectDesc& desc) = 0;

	// NOTE: shaderRecordSize = shaderIdentifierSize + rootArgumentSize,
	// but shaderIdentifierSize is API-specific, so we specify only rootArgumentSize here.
	virtual RaytracingShaderTable* createRaytracingShaderTable(
		RaytracingPipelineStateObject* RTPSO,
		uint32 numShaderRecords,
		uint32 rootArgumentSize,
		const wchar_t* debugName) = 0;

	virtual DescriptorHeap* createDescriptorHeap(const DescriptorHeapDesc& desc) = 0;

	/// <summary>Creates a view with given descriptor heap. Descriptor index is randomly assigned.</summary>
	virtual ConstantBufferView* createCBV(Buffer* buffer, DescriptorHeap* descriptorHeap, uint32 sizeInBytes, uint32 offsetInBytes) = 0;
	virtual ShaderResourceView* createSRV(GPUResource* gpuResource, DescriptorHeap* descriptorHeap, const ShaderResourceViewDesc& createParams) = 0;
	virtual UnorderedAccessView* createUAV(GPUResource* gpuResource, DescriptorHeap* descriptorHeap, const UnorderedAccessViewDesc& createParams) = 0;
	virtual RenderTargetView* createRTV(GPUResource* gpuResource, DescriptorHeap* descriptorHeap, const RenderTargetViewDesc& createParams) = 0;
	virtual DepthStencilView* createDSV(GPUResource* gpuResource, DescriptorHeap* descriptorHeap, const DepthStencilViewDesc& createParams) = 0;

	/// <summary>Creates a view with given descriptor heap and index. Fails if the index is already occupied.</summary>
	virtual ShaderResourceView* createSRVAtIndex(GPUResource* gpuResource, DescriptorHeap* descriptorHeap, uint32 descriptorIndex, const ShaderResourceViewDesc& createParams) = 0;

	/// <summary>Creates an array of views with given descriptor heap. First descriptor index is randomly assigned, but it's guaranteed that returned views will have consecutive descriptor indices.</summary>
	virtual void createSRVArray(uint32 numViews, ShaderResourceView** outViews, DescriptorHeap* descriptorHeap, GPUResource** inGpuResources, const ShaderResourceViewDesc* inCreateParams) = 0;
	virtual void createUAVArray(uint32 numViews, UnorderedAccessView** outViews, DescriptorHeap* descriptorHeap, GPUResource** inGpuResources, const UnorderedAccessViewDesc* inCreateParams) = 0;

	/// <summary>Creates a view with global descriptor heap. Descriptor index is randomly assigned.</summary>
	virtual ShaderResourceView* createSRV(GPUResource* gpuResource, const ShaderResourceViewDesc& createParams) = 0;
	virtual UnorderedAccessView* createUAV(GPUResource* gpuResource, const UnorderedAccessViewDesc& createParams) = 0;
	virtual RenderTargetView* createRTV(GPUResource* gpuResource, const RenderTargetViewDesc& createParams) = 0;
	virtual DepthStencilView* createDSV(GPUResource* gpuResource, const DepthStencilViewDesc& createParams) = 0;

	/// <summary>Creates an array of views with global descriptor heap. First descriptor index is randomly assigned, but it's guaranteed that returned views will have consecutive descriptor indices.</summary>
	virtual void createSRVArray(uint32 numViews, ShaderResourceView** outViews, GPUResource** inGpuResources, const ShaderResourceViewDesc* inCreateParams) = 0;
	virtual void createUAVArray(uint32 numViews, UnorderedAccessView** outViews, GPUResource** inGpuResources, const UnorderedAccessViewDesc* inCreateParams) = 0;

	// #todo-gpuscene: Definitely super bad API design :( Use at your own risk.
	// - Used for reconstructing descriptors and SRVs, keeping their allocated indices, in another descriptor heap.
	// - 1. Use RenderDevice::copyDescriptors() to copy 'real' descriptors between heaps.
	// - 2. Use DescriptorHeap::internal_copyAllDescriptorIndicesFrom() to copy internal data structure of DescriptorHeap.
	// - 3. Use this method to create a SRV that has the same owner and descriptorIndex, but different source heap.
	virtual ShaderResourceView* internal_cloneSRVWithDifferentHeap(ShaderResourceView* src, DescriptorHeap* anotherHeap) = 0;

	// Indirect draw and dispatch //
	
	// Create a command signature that defines indirect commands for the given pipeline.
	// @param inDesc          Defines indirect command layout.
	// @param inPipelineState Can be null if root signature won't change across indirect commands.
	virtual CommandSignature* createCommandSignature(const CommandSignatureDesc& inDesc, GraphicsPipelineState* inPipelineState) = 0;
	// Create a command signature that defines indirect commands for the given pipeline.
	// @param inDesc          Defines indirect command layout.
	// @param inPipelineState Can be null if root signature won't change across indirect commands.
	virtual CommandSignature* createCommandSignature(const CommandSignatureDesc& inDesc, ComputePipelineState* inPipelineState) = 0;
	// Create a command signature that defines indirect commands for the given pipeline.
	// @param inDesc          Defines indirect command layout.
	// @param inPipelineState Can be null if root signature won't change across indirect commands.
	virtual CommandSignature* createCommandSignature(const CommandSignatureDesc& inDesc, RaytracingPipelineStateObject* inPipelineState) = 0;
	virtual IndirectCommandGenerator* createIndirectCommandGenerator(const CommandSignatureDesc& inDesc, uint32 maxCommandCount) = 0;

	// ------------------------------------------------------------------------
	// Copy

	virtual void copyDescriptors(
		uint32 numDescriptors,
		DescriptorHeap* destHeap,
		uint32 destHeapDescriptorStartOffset,
		DescriptorHeap* srcHeap,
		uint32 srcHeapDescriptorStartOffset) = 0;

	// ------------------------------------------------------------------------
	// Interop

	/// <summary>Creates a handle for external access of a GPU buffer. (e.g., DX12/CUDA interop)</summary>
	virtual BufferSharedHandle* createSharedHandle(Buffer* buffer) = 0;

	// ------------------------------------------------------------------------
	// Getters

	inline const RenderDeviceCreateParams& getCreateParams() const { return createParams; }

	inline bool isHeadless() const { return createParams.swapChainParams.bHeadless; }
	uint32 maxFramesInFlight() const;

	inline EPixelFormat getBackbufferFormat() const { return backbufferFormat; }
	inline EPixelFormat getBackbufferDepthFormat() const { return backbufferDepthFormat; }
	inline SwapChain* getSwapChain() const { return swapChain; }

	inline RenderCommandAllocator* getCommandAllocator(uint32 swapchainIndex) const { return commandAllocators[swapchainIndex]; }
	inline RenderCommandList* getCommandList(uint32 swapchainIndex) const { return commandLists[swapchainIndex]; }
	inline RenderCommandQueue* getCommandQueue() const { return commandQueue; }

	virtual uint32 getMultiSampleQuality(EMultiSampleLevel level) const = 0;
	virtual bool supportsMultiSampleLevel(EMultiSampleLevel level) const = 0;

	inline ERaytracingTier getRaytracingTier() const { return raytracingTier; }
	inline EVariableShadingRateTier getVRSTier() const { return vrsTier; }
	inline EMeshShaderTier getMeshShaderTier() const { return meshShaderTier; }
	inline ESamplerFeedbackTier getSamplerFeedbackTier() const { return samplerFeedbackTier; }
	inline bool supportsEnhancedBarrier() const { return bSupportsEnhancedBarrier; }

	inline IDenoiserDevice* getDenoiserDevice() { return denoiserDevice; }

	virtual uint32 getConstantBufferDataAlignment() const = 0;

	virtual uint32 getRawFormatR16UInt() const = 0;
	virtual uint32 getRawFormatR32UInt() const = 0;

	/// Returns false if query has failed.
	virtual bool queryVideoMemory(VideoMemoryInfo* outInfo) = 0;

protected:
	RenderDeviceCreateParams createParams;

	// #todo-renderdevice: Move backbuffer formats to swapchain
	EPixelFormat            backbufferFormat = EPixelFormat::R8G8B8A8_UNORM;
	EPixelFormat            backbufferDepthFormat = EPixelFormat::D32_FLOAT_S8_UINT; //EPixelFormat::D24_UNORM_S8_UINT;
	SwapChain*              swapChain = nullptr;

	// Plugin: DearImGui
	DescriptorHeap*         imguiSRVHeap = nullptr;
	// Plugin: Intel OpenImageDenoise
	IDenoiserDevice*        denoiserDevice = nullptr;

	// https://learn.microsoft.com/en-us/windows/win32/direct3d12/recording-command-lists-and-bundles
	// Command allocators should hold memory for render commands while GPU is accessing them,
	// but command lists can immediately reset after a recording set is done.
	// So, it would be...
	//   0. Prepare alloc0 and alloc1 for double buffering
	//   1. cmdList->reset(alloc0)
	//   2. Record commands
	//   3. Wait until commands allocated in alloc1 are finished
	//   4. Submit commands allocated in alloc0 to the queue
	//   5. Repeat 1~4, but allocators swapped.
	// Therefore only one command list is needed in theory, but
	// RenderCommandList also has some utils like customCommands and deferredDeallocs.
	// So I'll just create command lists as many as allocators.
	std::vector<RenderCommandAllocator*> commandAllocators;
	std::vector<RenderCommandList*> commandLists;
	RenderCommandQueue* commandQueue = nullptr; // Primary graphics queue. Later other queues can be added (e.g., async compute queue).

	// Capabilities
	ERaytracingTier raytracingTier = ERaytracingTier::NotSupported;
	EVariableShadingRateTier vrsTier = EVariableShadingRateTier::NotSupported;
	EMeshShaderTier meshShaderTier = EMeshShaderTier::NotSupported;
	ESamplerFeedbackTier samplerFeedbackTier = ESamplerFeedbackTier::NotSupported;
	bool bSupportsEnhancedBarrier = false;
};

// #note-rhi: RHI module specifically should not use gRenderDevice. If so, fix it.
extern RenderDevice* gRenderDevice;
DECLARE_LOG_CATEGORY(LogDevice);
