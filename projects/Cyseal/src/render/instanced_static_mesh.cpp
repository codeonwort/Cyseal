#include "instanced_static_mesh.h"
#include "rhi/gpu_resource.h"
#include "world/scene.h"
#include "world/scene_proxy.h"
#include "memory/custom_new_delete.h"
#include "memory/mem_alloc.h"

static GPUSceneItem createGPUSceneItem(const StaticMeshSection& section, uint32 transformIndex, uint32 materialBufferOffset, uint32 materialUniformSize, uint32 instanceCount)
{
	VertexBuffer* posBuffer = section.positionBuffer->getGPUResource().get();
	VertexBuffer* nonPosBuffer = section.nonPositionBuffer->getGPUResource().get();
	IndexBuffer* ixBuffer = section.indexBuffer->getGPUResource().get();

	return GPUSceneItem{
		.localMinBounds                  = section.localBounds.minBounds,
		.positionBufferOffset            = (uint32)posBuffer->getBufferOffsetInBytes(), // #todo-gpuscene: uint64 offset
		.localMaxBounds                  = section.localBounds.maxBounds,
		.nonPositionBufferOffset         = (uint32)nonPosBuffer->getBufferOffsetInBytes(),
		.indexBufferOffset               = (uint32)ixBuffer->getBufferOffsetInBytes(),
		.positionCountAndStridePacked    = static_mesh::packVertexCountAndStride(posBuffer->getVertexCount(), posBuffer->getBufferStrideInBytes()),
		.nonPositionCountAndStridePacked = static_mesh::packVertexCountAndStride(nonPosBuffer->getVertexCount(), nonPosBuffer->getBufferStrideInBytes()),
		.indexSizeAndFormatPacked        = static_mesh::packIndexSizeAndFormat(ixBuffer->getBufferSizeInBytes(), ixBuffer->getIndexFormat()),
		.indexCount                      = ixBuffer->getIndexCount(),
		.transformIndex                  = transformIndex, // start index
		.materialBufferOffset            = materialBufferOffset,
		.materialConstantsSize           = materialUniformSize,
		.instanceCount                   = instanceCount,
		.flags                           = GPUSceneItem::FlagBits::IsValid | GPUSceneItem::FlagBits::Instancing,
	};
}

InstancedStaticMesh::InstancedStaticMesh(uint32 instanceCount)
{
	instanceTransforms.resize(instanceCount);
	prevCombinedModelMatrices.resize(instanceCount);
	instanceTransformDirtyCounters.resize(instanceCount, 0);
}

InstancedStaticMesh::~InstancedStaticMesh()
{
	// Just wanna rely on auto destruction but something funky happens :(
	// Manually unregister buffers from buffer pools before buffer destructors are called.
	for (const auto& lod : LODs)
	{
		for (const auto& sec : lod.sections)
		{
			sec.positionBuffer->getGPUResource()->removeFromPool();
			sec.nonPositionBuffer->getGPUResource()->removeFromPool();
			sec.indexBuffer->getGPUResource()->removeFromPool();
		}
	}
}

void InstancedStaticMesh::addSection(
	uint32 lod,
	SharedPtr<VertexBufferAsset> positionBuffer,
	SharedPtr<VertexBufferAsset> nonPositionBuffer,
	SharedPtr<IndexBufferAsset> indexBuffer,
	SharedPtr<MaterialAsset> material,
	const AABB& localBounds)
{
	if (LODs.size() <= lod)
	{
		LODs.resize(lod + 1);
	}
	LODs[lod].sections.emplace_back(
		StaticMeshSection{
			.positionBuffer    = positionBuffer,
			.nonPositionBuffer = nonPositionBuffer,
			.indexBuffer       = indexBuffer,
			.material          = material,
			.localBounds       = localBounds,
		}
	);
}

InstancedStaticMeshProxy* InstancedStaticMesh::createInstancedStaticMeshProxy(StackAllocator* allocator) const
{
	InstancedStaticMeshProxy* proxy = static_cast<InstancedStaticMeshProxy*>(allocator->alloc(sizeof(InstancedStaticMeshProxy)));
	const uint32 instances = getInstanceCount();
	const Matrix baseMatrix = baseTransform.getMatrix();
	const bool bBaseTransformDirty = isTransformDirty();

	uint32 dirtyTransformCount = 0;

	proxy->lod                   = &(LODs[activeLOD]);
	proxy->raytracingLod         = &(LODs[0]);
	proxy->bLodDirty             = isLodDirty();
	proxy->instanceCount         = instances;
	proxy->localToWorldArray     = (Matrix*)(allocator->alloc(instances * sizeof(Matrix)));
	proxy->prevLocalToWorldArray = (Matrix*)(allocator->alloc(instances * sizeof(Matrix)));
	proxy->bTransformDirtyArray  = (bool*)(allocator->alloc(instances * sizeof(bool)));
	for (uint32 i = 0; i < instances; ++i)
	{
		proxy->localToWorldArray[i]     = instanceTransforms[i].getMatrix() * baseMatrix;
		proxy->prevLocalToWorldArray[i] = prevCombinedModelMatrices[i];
		proxy->bTransformDirtyArray[i]  = bBaseTransformDirty || isInstanceTransformDirty(i);
		if (proxy->bTransformDirtyArray[i]) dirtyTransformCount += 1;
	}
	proxy->dirtyTransformCount   = dirtyTransformCount;
	proxy->blasIndex             = blasIndex;

	return proxy;
}

void InstancedStaticMesh::updateGPUSceneResidency(SceneProxy* sceneProxy, GPUSceneAllocators* gpuSceneAllocators)
{
	// NOTE: activeLOD should have been updated already.
	
	const std::vector<StaticMeshSection>& sections = LODs[activeLOD].sections;
	const size_t numSections = sections.size();

	const uint32 instanceCount = getInstanceCount();
	const Matrix baseMatrix = baseTransform.getMatrix();
	const bool bBaseTransformDirty = isTransformDirty();
	bool bAnyTransformDirty = bBaseTransformDirty;
	for (uint32 i = 0; i < instanceCount; ++i)
	{
		bAnyTransformDirty = bAnyTransformDirty || isInstanceTransformDirty(i);
	}

	if (gpuSceneResidency.phase == EGPUResidencyPhase::Allocated)
	{
		if (isLodDirty() || bAnyTransformDirty)
		{
			gpuSceneResidency.phase = EGPUResidencyPhase::NeedToUpdate;
		}
	}

	switch (gpuSceneResidency.phase)
	{
		case EGPUResidencyPhase::NotAllocated:
			{
				// Check first if GPU resources are valid.
				bool bInvalidResources = false;
				for (size_t i = 0; i < numSections; ++i)
				{
					const StaticMeshSection& section = sections[i];
					if (section.positionBuffer->getGPUResource() == nullptr
						|| section.nonPositionBuffer->getGPUResource() == nullptr
						|| section.indexBuffer->getGPUResource() == nullptr)
					{
						bInvalidResources = true;
						break;
					}
				}
				if (bInvalidResources)
				{
					break;
				}
				// Allocate transforms.
				{
					gpuSceneResidency.transformIndexStart = gpuSceneAllocators->transformIndexAllocator.allocateChunk(instanceCount);
					gpuSceneResidency.transformIndexCount = instanceCount;

					for (uint32 i = 0; i < instanceCount; ++i)
					{
						GPUSceneTransformCommand cmd{
							.transformIndex   = gpuSceneResidency.transformIndexStart + i,
							.localToWorld     = getInstanceTransformMatrix(i) * baseMatrix,
							.prevLocalToWorld = prevCombinedModelMatrices[i],
						};
						sceneProxy->gpuSceneTransformCommands.emplace_back(cmd);
					}
				}
				// Allocate things per section.
				gpuSceneResidency.itemIndexStart = gpuSceneAllocators->itemIndexAllocator.allocateChunk((uint32)numSections);
				gpuSceneResidency.itemIndexCount = (uint32)numSections;
				for (size_t i = 0; i < numSections; ++i)
				{
					const StaticMeshSection& section = sections[i];
					MaterialAsset* const materialAsset = section.material.get();
					WeakPtr<MaterialAsset> materialAssetPtr = WeakPtr<MaterialAsset>(section.material);

					uint32 materialBufferOffset, materialUniformSize;
					bool bQuery = gpuSceneAllocators->materialBufferOffsetAllocator.queryAsset(materialAssetPtr, &materialBufferOffset, &materialUniformSize);
					CHECK(bQuery);

					GPUSceneAllocCommand allocCmd{
						.sceneItemIndex = gpuSceneResidency.itemIndexStart + (uint32)i,
						.sceneItem      = createGPUSceneItem(section, gpuSceneResidency.transformIndexStart, materialBufferOffset, materialUniformSize, instanceCount),
					};
					sceneProxy->gpuSceneAllocCommands.emplace_back(allocCmd);
				}
				// Change the phase.
				gpuSceneResidency.phase = EGPUResidencyPhase::Allocated;
			}
			break;
		case EGPUResidencyPhase::Allocated:
			// Do nothing.
			break;
		case EGPUResidencyPhase::NeedToEvict:
			{
				// Deallocate things per section.
				for (size_t i = 0; i < numSections; ++i)
				{
					GPUSceneEvictCommand cmd{
						.sceneItemIndex = gpuSceneResidency.itemIndexStart + (uint32)i
					};
					sceneProxy->gpuSceneEvictCommands.emplace_back(cmd);
				}
				
				gpuSceneAllocators->itemIndexAllocator.deallocateChunk(gpuSceneResidency.itemIndexStart, gpuSceneResidency.itemIndexCount);
				gpuSceneAllocators->transformIndexAllocator.deallocateChunk(gpuSceneResidency.transformIndexStart, gpuSceneResidency.transformIndexCount);
				
				gpuSceneResidency.itemIndexStart = 0xffffffff;
				gpuSceneResidency.itemIndexCount = 0;
				gpuSceneResidency.transformIndexStart = 0xffffffff;
				gpuSceneResidency.transformIndexCount = 0;

				// Change the phase.
				gpuSceneResidency.phase = EGPUResidencyPhase::NotAllocated;
			}
			break;
		case EGPUResidencyPhase::NeedToUpdate:
			{
				// LOD or transforms are dirty.
				// - If transform is dirty, no need to reallocate because each transform index is unique for each instance.
				// - If LOD is dirty, need to reallocate GPUSceneItems because each LOD might have different numbers of sections.
				if (bAnyTransformDirty)
				{
					for (uint32 i = 0; i < instanceCount; ++i)
					{
						if (bBaseTransformDirty || isInstanceTransformDirty(i))
						{
							GPUSceneTransformCommand cmd{
								.transformIndex   = gpuSceneResidency.transformIndexStart + i,
								.localToWorld     = getInstanceTransformMatrix(i) * baseMatrix,
								.prevLocalToWorld = prevCombinedModelMatrices[i],
							};
							sceneProxy->gpuSceneTransformCommands.emplace_back(cmd);
						}
					}
				}
				if (isLodDirty())
				{
					// Deallocate things per section.
					for (size_t i = 0; i < gpuSceneResidency.itemIndexCount; ++i)
					{
						GPUSceneEvictCommand cmd{
							.sceneItemIndex = gpuSceneResidency.itemIndexStart + (uint32)i
						};
						sceneProxy->gpuSceneEvictCommands.emplace_back(cmd);
					}
					gpuSceneAllocators->itemIndexAllocator.deallocateChunk(gpuSceneResidency.itemIndexStart, gpuSceneResidency.itemIndexCount);

					// Allocate things per section.
					gpuSceneResidency.itemIndexStart = gpuSceneAllocators->itemIndexAllocator.allocateChunk((uint32)numSections);
					gpuSceneResidency.itemIndexCount = (uint32)numSections;
					for (size_t i = 0; i < numSections; ++i)
					{
						const StaticMeshSection& section = sections[i];
						MaterialAsset* const materialAsset = section.material.get();
						WeakPtr<MaterialAsset> materialAssetPtr = WeakPtr<MaterialAsset>(section.material);

						uint32 materialBufferOffset, materialUniformSize;
						bool bQuery = gpuSceneAllocators->materialBufferOffsetAllocator.queryAsset(materialAssetPtr, &materialBufferOffset, &materialUniformSize);
						CHECK(bQuery);

						GPUSceneAllocCommand allocCmd{
							.sceneItemIndex = gpuSceneResidency.itemIndexStart + (uint32)i,
							.sceneItem      = createGPUSceneItem(section, gpuSceneResidency.transformIndexStart, materialBufferOffset, materialUniformSize, instanceCount),
						};
						sceneProxy->gpuSceneAllocCommands.emplace_back(allocCmd);
					}
				}
				// Change the phase.
				gpuSceneResidency.phase = EGPUResidencyPhase::Allocated;
			}
			break;
		default:
			CHECK_NO_ENTRY();
	}
}

void InstancedStaticMesh::markToEvictFromGPUScene()
{
	CHECK(gpuSceneResidency.phase != EGPUResidencyPhase::NeedToEvict && gpuSceneResidency.phase != EGPUResidencyPhase::NotAllocated);
	gpuSceneResidency.phase = EGPUResidencyPhase::NeedToEvict;
}
