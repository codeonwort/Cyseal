#pragma once

#include "rhi/gpu_resource.h"
#include "rhi/gpu_resource_binding.h"
#include "rhi/descriptor_heap.h"
#include "rhi/hardware_raytracing.h"
#include "core/smart_pointer.h"
#include "core/assertion.h"
#include "d3d_util.h"

class D3DDevice;
class D3DShaderResourceView;
class D3DUnorderedAccessView;

// --------------------------------------------------------------

// https://docs.microsoft.com/en-us/windows/win32/api/d3d12/nn-d3d12-id3d12descriptorheap
class D3DDescriptorHeap : public DescriptorHeap
{
public:
	D3DDescriptorHeap(const DescriptorHeapDesc& desc)
		: DescriptorHeap(desc)
	{}

	virtual void setDebugName(const wchar_t* name)
	{
		rawState->SetName(name);
	}

	void initialize(ID3D12Device* device, const D3D12_DESCRIPTOR_HEAP_DESC& desc)
	{
		HR( device->CreateDescriptorHeap(&desc, IID_PPV_ARGS(&rawState)) );
	}

	ID3D12DescriptorHeap* getRaw() const { return rawState.Get(); }

private:
	WRL::ComPtr<ID3D12DescriptorHeap> rawState;
};

class D3DAccelerationStructure : public AccelerationStructure
{
public:
	D3DAccelerationStructure(D3DDevice* inDevice);
	virtual ~D3DAccelerationStructure();

	virtual void* getRawResource() const override { return tlasResource.Get(); }

	virtual ShaderResourceView* getSRV() const override;

	void initialize(uint32 totalBLASInstances, uint32 numBLAS);

	void prebuild(
		uint32 numBLASDesc,
		BLASInstanceInitDesc* blasDescArray,
		D3D12_BUILD_RAYTRACING_ACCELERATION_STRUCTURE_INPUTS* bottomLevelInputsArray);

	void buildBLAS(
		ID3D12GraphicsCommandList4* commandList,
		uint32 blasIndex,
		const BLASInstanceInitDesc& blasDesc,
		const D3D12_BUILD_RAYTRACING_ACCELERATION_STRUCTURE_INPUTS& bottomLevelInputs);

	void waitForBLASBuild(ID3D12GraphicsCommandList7* commandList);

	void buildTLAS(
		ID3D12GraphicsCommandList4* commandList,
		D3D12_RAYTRACING_ACCELERATION_STRUCTURE_BUILD_FLAGS buildFlags);

	virtual void rebuildTLAS(
		RenderCommandList* commandList,
		uint32 numInstanceUpdates,
		const BLASInstanceUpdateDesc* updateDescs) override;

	// TLAS is bound as SRV when setting root parameters.
	inline D3D12_GPU_VIRTUAL_ADDRESS getTLASGpuVirtualAddress() const {
		return tlasResource->GetGPUVirtualAddress();
	}

private:
	// #todo-dx12: Promote to common utils.
	// They are all around in my D3D wrapper classes...
	void allocateUAVBuffer(
		UINT64 bufferSize,
		ID3D12Resource** ppResource,
		D3D12_RESOURCE_STATES initialResourceState = D3D12_RESOURCE_STATE_COMMON,
		const wchar_t* resourceName = nullptr);

	void allocateUploadBuffer(
		void* pData,
		UINT64 datasize,
		ID3D12Resource** ppResource,
		const wchar_t* resourceName = nullptr);

private:
	D3DDevice* device = nullptr;
	UniquePtr<D3DShaderResourceView> srv;

	uint32 totalBLASInstances = 0;
	uint32 totalBLASDescs = 0;
	WRL::ComPtr<ID3D12Resource> blasResource;
	WRL::ComPtr<ID3D12Resource> blasScratchResource;
	std::vector<UINT64> blasScratchOffset;
	std::vector<UINT64> blasResultOffset;
	std::vector<bool> blasAlreadyBuiltArray;

	D3D12_RAYTRACING_ACCELERATION_STRUCTURE_BUILD_FLAGS tlasBuildFlags = D3D12_RAYTRACING_ACCELERATION_STRUCTURE_BUILD_FLAG_NONE;
	WRL::ComPtr<ID3D12Resource> tlasResource;
	WRL::ComPtr<ID3D12Resource> tlasScratchResource;

	WRL::ComPtr<ID3D12Resource> instanceDescBuffer;
	uint8* instanceDescMapPtrStart = nullptr;
	uint8* instanceDescMapPtrCurr = nullptr;
	std::vector<uint8*> instanceDescMapPtrPerBLAS;
};
