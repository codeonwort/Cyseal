#pragma once

#include "rhi/render_command.h"
#include "d3d_device.h"
#include "d3d_util.h"

#define ID3D12GraphicsCommandListLatest ID3D12GraphicsCommandList10

class ShaderResourceView;
class SwapChain;

class D3DRenderCommandQueue : public RenderCommandQueue
{
public:
	virtual void initialize(RenderDevice* renderDevice) override;
	virtual void executeCommandList(RenderCommandList* commandList, SwapChain* swapChain) override;

	virtual void internal_onFlush() override;

	inline ID3D12CommandQueue* getRaw() const { return queue.Get(); }

private:
	D3DDevice* device;
	WRL::ComPtr<ID3D12CommandQueue> queue;
	std::vector<class D3DRenderCommandList*> activeCommandLists;
};

class D3DRenderCommandAllocator : public RenderCommandAllocator
{
public:
	virtual void initialize(RenderDevice* renderDevice) override;

	inline ID3D12CommandAllocator* getRaw() const { return allocator.Get(); }

protected:
	virtual void onReset() override;

private:
	D3DDevice* device;
	WRL::ComPtr<ID3D12CommandAllocator> allocator;
};

class D3DRenderCommandList : public RenderCommandList
{
public:
	virtual void initialize(RenderDevice* renderDevice) override;

	// ------------------------------------------------------------------------
	// Common

	virtual void reset(RenderCommandAllocator* allocator) override;

	virtual void close() override;

	virtual bool isRecording() const override { return bIsRecording; }

	virtual void barrier(
		uint32 numBufferBarriers, const BufferBarrier* bufferBarriers,
		uint32 numTextureBarriers, const TextureBarrier* textureBarriers,
		uint32 numGlobalBarriers, const GlobalBarrier* globalBarriers) override;

	virtual void barrierAuto(
		uint32 numBufferBarriers, const BufferBarrierAuto* bufferBarriers,
		uint32 numTextureBarriers, const TextureBarrierAuto* textureBarriers,
		uint32 numGlobalBarriers, const GlobalBarrier* globalBarriers) override;

	virtual void clearRenderTargetView(RenderTargetView* RTV, const float* rgba) override;

	virtual void clearDepthStencilView(DepthStencilView* DSV, EDepthClearFlags clearFlags, float depth, uint8_t stencil) override;

	virtual void copyBufferRegion(Buffer* src, uint64 srcOffset, uint64 numBytes, Buffer* dst, uint64 dstOffset) override;

	virtual void copyTexture2D(Texture* src, Texture* dst) override;

	// ------------------------------------------------------------------------
	// Pipeline state (graphics, compute, raytracing)

	virtual void setGraphicsPipelineState(GraphicsPipelineState* state) override;
	virtual void setComputePipelineState(ComputePipelineState* state) override;
	virtual void setRaytracingPipelineState(RaytracingPipelineStateObject* rtpso) override;

	virtual void setDescriptorHeaps(uint32 count, DescriptorHeap* const* heaps) override;

	// ------------------------------------------------------------------------
	// Graphics pipeline

	virtual void iaSetPrimitiveTopology(EPrimitiveTopology topology) override;
	virtual void iaSetVertexBuffers(
		int32 startSlot,
		uint32 numViews,
		VertexBuffer* const* vertexBuffers) override;
	virtual void iaSetIndexBuffer(IndexBuffer* indexBuffer) override;

	virtual void rsSetViewport(const Viewport& viewport) override;
	virtual void rsSetScissorRect(const ScissorRect& scissorRect) override;

	virtual void omSetRenderTarget(RenderTargetView* RTV, DepthStencilView* DSV) override;
	virtual void omSetRenderTargets(uint32 numRTVs, RenderTargetView* const* RTVs, DepthStencilView* DSV) override;

	virtual void beginRenderPass() override;
	virtual void endRenderPass() override;

	virtual void bindGraphicsShaderParameters(PipelineState* pipelineState, const ShaderParameterTable* parameters, DescriptorHeap* descriptorHeap, DescriptorIndexTracker* tracker) override;

	virtual void updateGraphicsRootConstants(PipelineState* pipelineState, const ShaderParameterTable* parameters) override;

	virtual void drawIndexedInstanced(
		uint32 indexCountPerInstance,
		uint32 instanceCount,
		uint32 startIndexLocation,
		int32 baseVertexLocation,
		uint32 startInstanceLocation) override;

	virtual void drawInstanced(
		uint32 vertexCountPerInstance,
		uint32 instanceCount,
		uint32 startVertexLocation,
		uint32 startInstanceLocation) override;

	virtual void executeIndirect(
		CommandSignature* commandSignature,
		uint32 maxCommandCount,
		Buffer* argumentBuffer,
		uint64 argumentBufferOffset,
		Buffer* countBuffer = nullptr,
		uint64 countBufferOffset = 0) override;

	// ------------------------------------------------------------------------
	// Compute pipeline

	virtual void bindComputeShaderParameters(PipelineState* pipelineState, const ShaderParameterTable* parameters, DescriptorHeap* descriptorHeap, DescriptorIndexTracker* tracker) override;

	virtual void updateComputeRootConstants(ComputePipelineState* pipelineState, const ShaderParameterTable* parameters) override;

	virtual void dispatchCompute(uint32 threadGroupX, uint32 threadGroupY, uint32 threadGroupZ) override;

	// ------------------------------------------------------------------------
	// Raytracing pipeline

	virtual AccelerationStructure* buildRaytracingAccelerationStructure(uint32 totalBLASInstances, uint32 numBLASDesc, BLASInstanceInitDesc* blasDescArray) override;

	virtual void bindRaytracingShaderParameters(RaytracingPipelineStateObject* pipelineState, const ShaderParameterTable* parameters, DescriptorHeap* descriptorHeap, DescriptorIndexTracker* tracker, DescriptorHeap* samplerHeap) override;

	virtual void updateRaytracingRootConstants(RaytracingPipelineStateObject* pipelineState, const ShaderParameterTable* parameters) override;

	virtual void dispatchRays(const DispatchRaysDesc& dispatchDesc) override;

	// ------------------------------------------------------------------------
	// Auxiliaries

	virtual void beginEventMarker(const char* eventName) override;
	virtual void endEventMarker() override;

	// ------------------------------------------------------------------------
	// !!! Internal use only !!!

	inline ID3D12GraphicsCommandListLatest* getRaw() const { return commandList.Get(); }
	void addReadbackHandle(SharedPtr<Buffer::ReadbackHandle> handle);
	void addReadbackHandle(SharedPtr<Texture::ReadbackHandle> handle);
	void notifyReadbackAvailable();

private:
	D3DDevice* device = nullptr;
	D3DRenderCommandAllocator* commandAllocator = nullptr;
	WRL::ComPtr<ID3D12GraphicsCommandListLatest> commandList;
	bool bIsRecording = false;
	BarrierTracker barrierTracker;

	// Raster context
	bool bInRenderPass = false;

	std::vector<SharedPtr<Buffer::ReadbackHandle>> bufferReadbackHandles;
	std::vector<SharedPtr<Texture::ReadbackHandle>> textureReadbackHandles;
};
