#include "d3d_resource.h"
#include "d3d_resource_view.h"
#include "d3d_device.h"
#include "d3d_render_command.h"
#include "rhi/render_device.h"

//////////////////////////////////////////////////////////////////////////
// D3DAccelerationStructure

D3DAccelerationStructure::D3DAccelerationStructure(D3DDevice* inDevice)
	: device(inDevice)
{
}

D3DAccelerationStructure::~D3DAccelerationStructure()
{
	if (instanceDescBuffer)
	{
		instanceDescBuffer->Unmap(0, 0);
	}
}

ShaderResourceView* D3DAccelerationStructure::getSRV() const
{
	return srv.get();
}

void D3DAccelerationStructure::initialize(uint32 numBLASInstances, uint32 numBLAS)
{
	ID3D12DeviceLatest* rawDevice = device->getRawDevice();
	totalBLASInstances = numBLASInstances;
	totalBLASDescs = numBLAS;
	
	blasScratchResourceArray.resize(totalBLASDescs);
	blasResourceArray.resize(totalBLASDescs);
	blasAlreadyBuiltArray.resize(totalBLASDescs, false);

	allocateUploadBuffer(
		nullptr,
		totalBLASInstances * sizeof(D3D12_RAYTRACING_INSTANCE_DESC),
		&instanceDescBuffer,
		L"AccelStruct_InstanceDesc");
	instanceDescBuffer->Map(0, nullptr, (void**)(&instanceDescMapPtrStart));
	instanceDescMapPtrCurr = instanceDescMapPtrStart;

	instanceDescMapPtrPerBLAS.resize(totalBLASDescs, nullptr);

	D3D12_CPU_DESCRIPTOR_HANDLE cpuHandle = { NULL };
	srv = makeUnique<D3DShaderResourceView>(this, nullptr, 0xffffffff, cpuHandle);
	srv->temp_markNoSourceHeap();
}

void D3DAccelerationStructure::buildBLAS(
	ID3D12GraphicsCommandList4* commandList,
	uint32 blasIndex,
	const BLASInstanceInitDesc& blasInitDesc,
	const D3D12_BUILD_RAYTRACING_ACCELERATION_STRUCTURE_INPUTS& bottomLevelInputs)
{
	CHECK(blasIndex < totalBLASDescs);
	CHECK(blasAlreadyBuiltArray[blasIndex] == false);

	ID3D12DeviceLatest* rawDevice = device->getRawDevice();

	D3D12_RAYTRACING_ACCELERATION_STRUCTURE_PREBUILD_INFO prebuildInfo{};
	rawDevice->GetRaytracingAccelerationStructurePrebuildInfo(&bottomLevelInputs, &prebuildInfo);
	CHECK(prebuildInfo.ResultDataMaxSizeInBytes > 0);

	wchar_t debugName[256];
	swprintf_s(debugName, L"AccelStruct_BLASScratchBuffer_%u", blasIndex);
	allocateUAVBuffer(
		prebuildInfo.ScratchDataSizeInBytes,
		&blasScratchResourceArray[blasIndex],
		D3D12_RESOURCE_STATE_COMMON,
		debugName);

	swprintf_s(debugName, L"AccelStruct_BLAS_%u", blasIndex);
	allocateUAVBuffer(
		prebuildInfo.ResultDataMaxSizeInBytes,
		&blasResourceArray[blasIndex],
		D3D12_RESOURCE_STATE_RAYTRACING_ACCELERATION_STRUCTURE,
		debugName);

	D3D12_BUILD_RAYTRACING_ACCELERATION_STRUCTURE_DESC blasBuildDesc{};
	blasBuildDesc.Inputs = bottomLevelInputs;
	blasBuildDesc.ScratchAccelerationStructureData = blasScratchResourceArray[blasIndex]->GetGPUVirtualAddress();
	blasBuildDesc.DestAccelerationStructureData = blasResourceArray[blasIndex]->GetGPUVirtualAddress();

	commandList->BuildRaytracingAccelerationStructure(&blasBuildDesc, 0, nullptr);
	blasAlreadyBuiltArray[blasIndex] = true;

	// Write BLAS instances.
	instanceDescMapPtrPerBLAS[blasIndex] = instanceDescMapPtrCurr;
	for (uint32 i = 0; i < blasInitDesc.getInstanceCount(); ++i)
	{
		D3D12_RAYTRACING_INSTANCE_DESC instanceDesc{};
		memcpy(instanceDesc.Transform[0], blasInitDesc.instanceTransforms[i].m[0], sizeof(float) * 4);
		memcpy(instanceDesc.Transform[1], blasInitDesc.instanceTransforms[i].m[1], sizeof(float) * 4);
		memcpy(instanceDesc.Transform[2], blasInitDesc.instanceTransforms[i].m[2], sizeof(float) * 4);
		instanceDesc.InstanceID = i;
		instanceDesc.InstanceMask = 0xff;
		instanceDesc.InstanceContributionToHitGroupIndex = blasIndex;
		instanceDesc.Flags = D3D12_RAYTRACING_INSTANCE_FLAG_NONE;
		instanceDesc.AccelerationStructure = blasResourceArray[blasIndex]->GetGPUVirtualAddress();

		memcpy_s(instanceDescMapPtrCurr, sizeof(D3D12_RAYTRACING_INSTANCE_DESC), &instanceDesc, sizeof(D3D12_RAYTRACING_INSTANCE_DESC));
		instanceDescMapPtrCurr += sizeof(D3D12_RAYTRACING_INSTANCE_DESC);
	}
}

void D3DAccelerationStructure::waitForBLASBuild(ID3D12GraphicsCommandList7* commandList)
{
	CHECK(std::find(blasAlreadyBuiltArray.begin(), blasAlreadyBuiltArray.end(), false) == blasAlreadyBuiltArray.end());
	CHECK(instanceDescMapPtrCurr == instanceDescMapPtrStart + totalBLASInstances * sizeof(D3D12_RAYTRACING_INSTANCE_DESC));

	D3D12_GLOBAL_BARRIER globalBarrier{
		.SyncBefore   = D3D12_BARRIER_SYNC_BUILD_RAYTRACING_ACCELERATION_STRUCTURE,
		.SyncAfter    = D3D12_BARRIER_SYNC_BUILD_RAYTRACING_ACCELERATION_STRUCTURE,
		.AccessBefore = D3D12_BARRIER_ACCESS_RAYTRACING_ACCELERATION_STRUCTURE_WRITE,
		.AccessAfter  = D3D12_BARRIER_ACCESS_RAYTRACING_ACCELERATION_STRUCTURE_READ,
	};
	D3D12_BARRIER_GROUP group{
		.Type            = D3D12_BARRIER_TYPE_GLOBAL,
		.NumBarriers     = 1,
		.pGlobalBarriers = &globalBarrier,
	};
	commandList->Barrier(1, &group);
}

void D3DAccelerationStructure::buildTLAS(
	ID3D12GraphicsCommandList4* commandList,
	D3D12_RAYTRACING_ACCELERATION_STRUCTURE_BUILD_FLAGS buildFlags)
{
	ID3D12DeviceLatest* rawDevice = device->getRawDevice();
	tlasBuildFlags = buildFlags;

	D3D12_BUILD_RAYTRACING_ACCELERATION_STRUCTURE_INPUTS topLevelInputs{
		.Type          = D3D12_RAYTRACING_ACCELERATION_STRUCTURE_TYPE_TOP_LEVEL,
		.Flags         = buildFlags,
		.NumDescs      = totalBLASInstances,
		.DescsLayout   = D3D12_ELEMENTS_LAYOUT_ARRAY,
		.InstanceDescs = instanceDescBuffer->GetGPUVirtualAddress(),
	};

	D3D12_RAYTRACING_ACCELERATION_STRUCTURE_PREBUILD_INFO prebuildInfo{};
	rawDevice->GetRaytracingAccelerationStructurePrebuildInfo(&topLevelInputs, &prebuildInfo);
	CHECK(prebuildInfo.ResultDataMaxSizeInBytes > 0);

	allocateUAVBuffer(
		prebuildInfo.ScratchDataSizeInBytes,
		&tlasScratchResource,
		D3D12_RESOURCE_STATE_COMMON, /*D3D12_RESOURCE_STATE_UNORDERED_ACCESS*/
		L"AccelStruct_TLASScratchBuffer");

	allocateUAVBuffer(
		prebuildInfo.ResultDataMaxSizeInBytes,
		&tlasResource,
		D3D12_RESOURCE_STATE_RAYTRACING_ACCELERATION_STRUCTURE,
		L"AccelStruct_TLAS");

	D3D12_BUILD_RAYTRACING_ACCELERATION_STRUCTURE_DESC tlasBuildDesc{};
	tlasBuildDesc.Inputs = topLevelInputs;
	tlasBuildDesc.DestAccelerationStructureData = getTLASGpuVirtualAddress();
	tlasBuildDesc.ScratchAccelerationStructureData = tlasScratchResource->GetGPUVirtualAddress();

	commandList->BuildRaytracingAccelerationStructure(&tlasBuildDesc, 0, nullptr);
}

void D3DAccelerationStructure::rebuildTLAS(
	RenderCommandList* commandListWrapper,
	uint32 numInstanceUpdates,
	const BLASInstanceUpdateDesc* updateDescs)
{
	ID3D12GraphicsCommandList4* commandList = static_cast<D3DRenderCommandList*>(commandListWrapper)->getRaw();
	
	for (uint32 i = 0; i < numInstanceUpdates; ++i)
	{
		const uint32 blasIndex = updateDescs[i].blasIndex;
		const uint32 instanceIndex = updateDescs[i].instanceIndex;
		CHECK(blasIndex < totalBLASDescs);
		CHECK(instanceDescMapPtrPerBLAS[blasIndex] != nullptr);

		uint8* destPtr = instanceDescMapPtrPerBLAS[blasIndex] + (instanceIndex * sizeof(D3D12_RAYTRACING_INSTANCE_DESC));

		D3D12_RAYTRACING_INSTANCE_DESC instanceDesc{};
		memcpy_s(&instanceDesc, sizeof(D3D12_RAYTRACING_INSTANCE_DESC), destPtr, sizeof(D3D12_RAYTRACING_INSTANCE_DESC));

		memcpy(instanceDesc.Transform[0], updateDescs[i].instanceTransform[0], sizeof(float) * 4);
		memcpy(instanceDesc.Transform[1], updateDescs[i].instanceTransform[1], sizeof(float) * 4);
		memcpy(instanceDesc.Transform[2], updateDescs[i].instanceTransform[2], sizeof(float) * 4);

		memcpy_s(destPtr, sizeof(D3D12_RAYTRACING_INSTANCE_DESC), &instanceDesc, sizeof(D3D12_RAYTRACING_INSTANCE_DESC));
	}

	D3D12_BUILD_RAYTRACING_ACCELERATION_STRUCTURE_INPUTS topLevelInputs{
		.Type          = D3D12_RAYTRACING_ACCELERATION_STRUCTURE_TYPE_TOP_LEVEL,
		.Flags         = tlasBuildFlags,
		.NumDescs      = totalBLASInstances,
		.DescsLayout   = D3D12_ELEMENTS_LAYOUT_ARRAY,
		.InstanceDescs = instanceDescBuffer->GetGPUVirtualAddress(),
	};

	D3D12_BUILD_RAYTRACING_ACCELERATION_STRUCTURE_DESC tlasBuildDesc{
		.DestAccelerationStructureData    = getTLASGpuVirtualAddress(),
		.Inputs                           = topLevelInputs,
		.SourceAccelerationStructureData  = NULL,
		.ScratchAccelerationStructureData = tlasScratchResource->GetGPUVirtualAddress(),
	};

	commandList->BuildRaytracingAccelerationStructure(&tlasBuildDesc, 0, nullptr);
}

void D3DAccelerationStructure::allocateUAVBuffer(
	UINT64 bufferSize,
	ID3D12Resource** ppResource,
	D3D12_RESOURCE_STATES initialResourceState /*= D3D12_RESOURCE_STATE_COMMON*/,
	const wchar_t* resourceName /*= nullptr*/)
{
	ID3D12DeviceLatest* rawDevice = device->getRawDevice();

	auto uploadHeapProperties = CD3DX12_HEAP_PROPERTIES(D3D12_HEAP_TYPE_DEFAULT);
	auto bufferDesc = CD3DX12_RESOURCE_DESC::Buffer(bufferSize, D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS);
	HR(rawDevice->CreateCommittedResource(
		&uploadHeapProperties,
		D3D12_HEAP_FLAG_NONE,
		&bufferDesc,
		initialResourceState,
		nullptr,
		IID_PPV_ARGS(ppResource)));
	if (resourceName)
	{
		(*ppResource)->SetName(resourceName);
	}
}

void D3DAccelerationStructure::allocateUploadBuffer(
	void* pData,
	UINT64 datasize,
	ID3D12Resource** ppResource,
	const wchar_t* resourceName /*= nullptr*/)
{
	ID3D12DeviceLatest* rawDevice = device->getRawDevice();

	auto uploadHeapProperties = CD3DX12_HEAP_PROPERTIES(D3D12_HEAP_TYPE_UPLOAD);
	auto bufferDesc = CD3DX12_RESOURCE_DESC::Buffer(datasize);
	HR(rawDevice->CreateCommittedResource(
		&uploadHeapProperties,
		D3D12_HEAP_FLAG_NONE,
		&bufferDesc,
		D3D12_RESOURCE_STATE_GENERIC_READ,
		nullptr,
		IID_PPV_ARGS(ppResource)));
	if (resourceName != nullptr)
	{
		(*ppResource)->SetName(resourceName);
	}
	if (pData != nullptr)
	{
		void* pMappedData;
		(*ppResource)->Map(0, nullptr, &pMappedData);
		memcpy(pMappedData, pData, datasize);
		(*ppResource)->Unmap(0, nullptr);
	}
}
