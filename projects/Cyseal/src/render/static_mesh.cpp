#include "static_mesh.h"
#include "rhi/gpu_resource.h"
#include "world/scene.h"
#include "world/scene_proxy.h"
#include "memory/custom_new_delete.h"
#include "memory/mem_alloc.h"
#include "instanced_static_mesh.h"

static uint32 packVertexCountAndStride(uint32 count, uint32 stride)
{
	CHECK(count < (1 << 24));
	CHECK(stride < (1 << 10));
	return (stride << 24) | count;
}

static uint32 packIndexSizeAndFormat(uint32 size, EPixelFormat format)
{
	CHECK(size < (1 << 30));

	uint32 formatId = 0;
	switch (format)
	{
		case EPixelFormat::R16_UINT: formatId = 0b10; break;
		case EPixelFormat::R32_UINT: formatId = 0b11; break;
		default: CHECK_NO_ENTRY();
	}
	
	return (formatId << 30) | size;
}

static GPUSceneItem createGPUSceneItem(const StaticMeshSection& section, uint32 transformIndex, uint32 materialIndex)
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
		.positionCountAndStridePacked    = packVertexCountAndStride(posBuffer->getVertexCount(), posBuffer->getBufferStrideInBytes()),
		.nonPositionCountAndStridePacked = packVertexCountAndStride(nonPosBuffer->getVertexCount(), nonPosBuffer->getBufferStrideInBytes()),
		.indexSizeAndFormatPacked        = packIndexSizeAndFormat(ixBuffer->getBufferSizeInBytes(), ixBuffer->getIndexFormat()),
		.indexCount                      = ixBuffer->getIndexCount(),
		.transformIndex                  = transformIndex,
		.materialIndex                   = materialIndex,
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

	if (gpuSceneResidency.phase == EGPUResidencyPhase::Allocated)
	{
		if (bLodDirty)
		{
			gpuSceneResidency.phase = EGPUResidencyPhase::NeedToReallocate;
		}
		else if (isTransformDirty())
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

					uint32 materialIndex;
					gpuSceneAllocators->materialIndexAllocator.queryAsset(materialAssetPtr, &materialIndex);
					CHECK(materialIndex != GPUSceneIndexAllocator::INVALID_INDEX);

					GPUSceneAllocCommand allocCmd{
						.sceneItemIndex = gpuSceneResidency.itemIndexStart + (uint32)i,
						.sceneItem      = createGPUSceneItem(section, gpuSceneResidency.transformIndexStart, materialIndex),
					};
					sceneProxy->gpuSceneAllocCommands.emplace_back(allocCmd);
				}
				gpuSceneResidency.phase = EGPUResidencyPhase::Allocated;
			}
			break;
		case EGPUResidencyPhase::Allocated:
			// Do nothing.
			break;
		case EGPUResidencyPhase::NeedToEvict:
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

			gpuSceneResidency.phase = EGPUResidencyPhase::NotAllocated;
			gpuSceneResidency.itemIndexStart = 0xffffffff;
			gpuSceneResidency.itemIndexCount = 0;
			gpuSceneResidency.transformIndexStart = 0xffffffff;
			gpuSceneResidency.transformIndexCount = 0;
			break;
		case EGPUResidencyPhase::NeedToReallocate:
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

			// Each transform index is unique for each static mesh, so no need to reallocate. //
			
			// Allocate things per section.
			gpuSceneResidency.itemIndexStart = gpuSceneAllocators->itemIndexAllocator.allocateChunk((uint32)numSections);
			gpuSceneResidency.itemIndexCount = (uint32)numSections;
			for (size_t i = 0; i < numSections; ++i)
			{
				const StaticMeshSection& section = sections[i];
				MaterialAsset* const materialAsset = section.material.get();
				WeakPtr<MaterialAsset> materialAssetPtr = WeakPtr<MaterialAsset>(section.material);

				uint32 materialIndex;
				gpuSceneAllocators->materialIndexAllocator.queryAsset(materialAssetPtr, &materialIndex);
				CHECK(materialIndex != GPUSceneIndexAllocator::INVALID_INDEX);

				GPUSceneAllocCommand allocCmd{
					.sceneItemIndex = gpuSceneResidency.itemIndexStart + (uint32)i,
					.sceneItem      = createGPUSceneItem(section, gpuSceneResidency.transformIndexStart, materialIndex),
				};
				sceneProxy->gpuSceneAllocCommands.emplace_back(allocCmd);
			}
			gpuSceneResidency.phase = EGPUResidencyPhase::Allocated;
			break;
		case EGPUResidencyPhase::NeedToUpdate:
			if (isTransformDirty())
			{
				GPUSceneTransformCommand cmd{
					.transformIndex   = gpuSceneResidency.transformIndexStart,
					.localToWorld     = transform.getMatrix(),
					.prevLocalToWorld = prevModelMatrix,
				};
				sceneProxy->gpuSceneTransformCommands.emplace_back(cmd);
			}
			gpuSceneResidency.phase = EGPUResidencyPhase::Allocated;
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
	proxy->localToWorld     = transform.getMatrix();
	proxy->prevLocalToWorld = prevModelMatrix;
	proxy->bTransformDirty  = isTransformDirty();
	proxy->bLodDirty        = bLodDirty;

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
