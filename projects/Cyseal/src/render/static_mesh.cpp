#include "static_mesh.h"
#include "rhi/gpu_resource.h"
#include "world/scene.h"
#include "world/scene_proxy.h"
#include "memory/custom_new_delete.h"
#include "memory/mem_alloc.h"

static GPUSceneItem createGPUSceneItem(const StaticMeshSection& section, uint32 transformIndex, uint32 materialBufferOffset, uint32 materialUniformSize)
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
		.transformIndex                  = transformIndex,
		.materialBufferOffset            = materialBufferOffset,
		.materialConstantsSize           = materialUniformSize,
		.instanceCount                   = 1,
		.flags                           = GPUSceneItem::FlagBits::IsValid,
	};
}

StaticMesh::~StaticMesh()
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

void StaticMesh::updateGPUSceneResidency(SceneProxy* sceneProxy, GPUSceneAllocators* gpuSceneAllocators)
{
	// NOTE: activeLOD should have been updated already.

	const std::vector<StaticMeshSection>& sections = LODs[activeLOD].sections;
	const size_t numSections = sections.size();
	const bool bIsTransformDirty = isTransformDirty();

	if (gpuSceneResidency.phase == EGPUResidencyPhase::Allocated)
	{
		if (bLodDirty || bIsTransformDirty)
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
				// Allocate transform.
				{
					gpuSceneResidency.transformIndexStart = gpuSceneAllocators->transformIndexAllocator.allocate();
					gpuSceneResidency.transformIndexCount = 1;

					GPUSceneTransformCommand cmd{
						.transformIndex   = gpuSceneResidency.transformIndexStart,
						.localToWorld     = transform.getMatrix(),
						.prevLocalToWorld = prevModelMatrix,
					};
					sceneProxy->gpuSceneTransformCommands.emplace_back(cmd);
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
						.sceneItem      = createGPUSceneItem(section, gpuSceneResidency.transformIndexStart, materialBufferOffset, materialUniformSize),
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
					const uint32 itemIx = gpuSceneResidency.itemIndexStart + (uint32)i;

					GPUSceneEvictCommand cmd{
						.sceneItemIndex = itemIx
					};
					sceneProxy->gpuSceneEvictCommands.emplace_back(cmd);
				}

				gpuSceneAllocators->itemIndexAllocator.deallocateChunk(gpuSceneResidency.itemIndexStart, gpuSceneResidency.itemIndexCount);
				gpuSceneAllocators->transformIndexAllocator.deallocate(gpuSceneResidency.transformIndexStart);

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
				if (bLodDirty)
				{
					// Deallocate things per section.
					for (size_t i = 0; i < gpuSceneResidency.itemIndexCount; ++i)
					{
						const uint32 itemIx = gpuSceneResidency.itemIndexStart + (uint32)i;

						GPUSceneEvictCommand cmd{
							.sceneItemIndex = itemIx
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
							.sceneItem      = createGPUSceneItem(section, gpuSceneResidency.transformIndexStart, materialBufferOffset, materialUniformSize),
						};
						sceneProxy->gpuSceneAllocCommands.emplace_back(allocCmd);
					}
				}
				if (bIsTransformDirty)
				{
					GPUSceneTransformCommand cmd{
						.transformIndex   = gpuSceneResidency.transformIndexStart,
						.localToWorld     = transform.getMatrix(),
						.prevLocalToWorld = prevModelMatrix,
					};
					sceneProxy->gpuSceneTransformCommands.emplace_back(cmd);
				}
				// Change the phase.
				gpuSceneResidency.phase = EGPUResidencyPhase::Allocated;
			}
			break;
		default:
			CHECK_NO_ENTRY();
			break;
	}
}

void StaticMesh::markToEvictFromGPUScene()
{
	CHECK(gpuSceneResidency.phase != EGPUResidencyPhase::NeedToEvict && gpuSceneResidency.phase != EGPUResidencyPhase::NotAllocated);
	gpuSceneResidency.phase = EGPUResidencyPhase::NeedToEvict;
}

StaticMeshProxy* StaticMesh::createStaticMeshProxy(StackAllocator* allocator) const
{
	StaticMeshProxy* proxy = static_cast<StaticMeshProxy*>(allocator->alloc(sizeof(StaticMeshProxy)));

	proxy->lod              = &(LODs[activeLOD]);
	proxy->raytracingLod    = &(LODs[0]);
	proxy->localToWorld     = transform.getMatrix();
	proxy->prevLocalToWorld = prevModelMatrix;
	proxy->bTransformDirty  = isTransformDirty();
	proxy->bLodDirty        = bLodDirty;
	proxy->blasIndex        = blasIndex;

	return proxy;
}

void StaticMesh::addSection(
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

bool StaticMesh::isTransformDirty() const
{
	return (transformDirtyCounter > 0) || (prevModelMatrix != transform.getMatrix());
}
