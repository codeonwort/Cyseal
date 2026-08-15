#include "static_mesh.h"
#include "rhi/gpu_resource.h"
#include "world/scene.h"
#include "world/scene_proxy.h"
#include "memory/custom_new_delete.h"
#include "memory/mem_alloc.h"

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

static GPUSceneItem createGPUSceneItem(const StaticMeshSection& section, const Matrix& localToWorld, const Matrix& prevLocalToWorld)
{
	VertexBuffer* posBuffer = section.positionBuffer->getGPUResource().get();
	VertexBuffer* nonPosBuffer = section.nonPositionBuffer->getGPUResource().get();
	IndexBuffer* ixBuffer = section.indexBuffer->getGPUResource().get();

	return GPUSceneItem{
		.localToWorld                    = localToWorld,
		.prevLocalToWorld                = prevLocalToWorld,
		.localMinBounds                  = section.localBounds.minBounds,
		.positionBufferOffset            = (uint32)posBuffer->getBufferOffsetInBytes(), // #todo-gpuscene: uint64 offset
		.localMaxBounds                  = section.localBounds.maxBounds,
		.nonPositionBufferOffset         = (uint32)nonPosBuffer->getBufferOffsetInBytes(),
		.indexBufferOffset               = (uint32)ixBuffer->getBufferOffsetInBytes(),
		.positionCountAndStridePacked    = packVertexCountAndStride(posBuffer->getVertexCount(), posBuffer->getBufferStrideInBytes()),
		.nonPositionCountAndStridePacked = packVertexCountAndStride(nonPosBuffer->getVertexCount(), nonPosBuffer->getBufferStrideInBytes()),
		.indexSizeAndFormatPacked        = packIndexSizeAndFormat(ixBuffer->getBufferSizeInBytes(), ixBuffer->getIndexFormat()),
		.indexCount                      = ixBuffer->getIndexCount(),
		.flags                           = GPUSceneItem::FlagBits::IsValid,
	};
}

static MaterialConstants createMaterialConstants(MaterialAsset* material, uint32 gpuSceneItemIx)
{
	MaterialConstants constants{};
	if (material != nullptr)
	{
		constants.albedoMultiplier   = material->getAlbedoMultiplier();
		constants.roughness          = material->getRoughness();
		constants.emission           = material->getEmission();
		constants.metalMask          = material->getMetalMask();
		constants.materialID         = (uint32)material->getMaterialID();
		constants.indexOfRefraction  = material->getIndexOfRefraction();
		constants.pipelineFreeNumber = material->getPipelineFreeNumber();
		constants.transmittance      = material->getTransmittance();
		constants.pipelineKey        = material->getPipelineKey();
	}
	// Filled by GPUScene when processing gpu scene commands.
	constants.albedoTextureIndex    = 0xffffffff;

	return constants;
}

static Texture* getAlbedoTexture(const SharedPtr<MaterialAsset>& material)
{
	if (material != nullptr && material->getAlbedoTexture() != nullptr)
	{
		return material->getAlbedoTexture()->getGPUResource().get();
	}
	return nullptr;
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

	bool isMaterialDirty = false;
	for (const auto& section : sections)
	{
		isMaterialDirty = isMaterialDirty || section.material->isDirty();
	}

	if (gpuSceneResidency.phase == EGPUResidencyPhase::Allocated)
	{
		if (bLodDirty)
		{
			gpuSceneResidency.phase = EGPUResidencyPhase::NeedToReallocate;
		}
		else if (isTransformDirty() || isMaterialDirty)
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
				// Allocate things per section.
				gpuSceneResidency.itemIndices.resize(numSections);
				for (size_t i = 0; i < numSections; ++i)
				{
					const StaticMeshSection& section = sections[i];
					const uint32 itemIx = gpuSceneAllocators->itemIndexAllocator.allocate();
					gpuSceneResidency.itemIndices[i] = itemIx;

					GPUSceneAllocCommand allocCmd{
						.sceneItemIndex = itemIx,
						.sceneItem      = createGPUSceneItem(section, transform.getMatrix(), prevModelMatrix),
					};
					sceneProxy->gpuSceneAllocCommands.emplace_back(allocCmd);

					GPUSceneMaterialCommand materialCmd{
						.sceneItemIndex = itemIx,
						.materialData   = createMaterialConstants(section.material.get(), itemIx),
					};
					sceneProxy->gpuSceneMaterialCommands.emplace_back(materialCmd);
					sceneProxy->gpuSceneAlbedoTextures.push_back(getAlbedoTexture(section.material));
				}
				// Allocate transform.
				{
					gpuSceneResidency.transformIndex = gpuSceneAllocators->transformIndexAllocator.allocate();

					GPUSceneAllocTransformCommand cmd{
						.transformIndex   = gpuSceneResidency.transformIndex,
						.localToWorld     = transform.getMatrix(),
						.prevLocalToWorld = prevModelMatrix,
					};
					sceneProxy->gpuSceneAllocTransformCommands.emplace_back(cmd);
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
				const uint32 itemIx = gpuSceneResidency.itemIndices[i];
				gpuSceneAllocators->itemIndexAllocator.deallocate(itemIx);

				GPUSceneEvictCommand cmd{
					.sceneItemIndex = itemIx
				};
				sceneProxy->gpuSceneEvictCommands.emplace_back(cmd);

				GPUSceneEvictMaterialCommand materialCmd{
					.sceneItemIndex = itemIx
				};
				sceneProxy->gpuSceneEvictMaterialCommands.emplace_back(materialCmd);
			}
			// Deallocate transform.
			{
				gpuSceneAllocators->transformIndexAllocator.deallocate(gpuSceneResidency.transformIndex);

				GPUSceneEvictTransformCommand cmd{
					.transformIndex = gpuSceneResidency.transformIndex
				};
				sceneProxy->gpuSceneEvictTransformCommands.emplace_back(cmd);
			}
			gpuSceneResidency.phase = EGPUResidencyPhase::NotAllocated;
			gpuSceneResidency.itemIndices.clear();
			gpuSceneResidency.transformIndex = 0xffffffff;
			break;
		case EGPUResidencyPhase::NeedToReallocate:
			// Deallocate things per section.
			for (size_t i = 0; i < gpuSceneResidency.itemIndices.size(); ++i)
			{
				const uint32 itemIx = gpuSceneResidency.itemIndices[i];
				gpuSceneAllocators->itemIndexAllocator.deallocate(itemIx);

				GPUSceneEvictCommand cmd{
					.sceneItemIndex = itemIx
				};
				sceneProxy->gpuSceneEvictCommands.emplace_back(cmd);

				GPUSceneEvictMaterialCommand materialCmd{
					.sceneItemIndex = itemIx
				};
				sceneProxy->gpuSceneEvictMaterialCommands.emplace_back(materialCmd);
			}
			// Deallocate transform.
			{
				gpuSceneAllocators->transformIndexAllocator.deallocate(gpuSceneResidency.transformIndex);

				GPUSceneEvictTransformCommand cmd{
					.transformIndex = gpuSceneResidency.transformIndex
				};
				sceneProxy->gpuSceneEvictTransformCommands.emplace_back(cmd);
			}
			// Allocate things per section.
			gpuSceneResidency.itemIndices.resize(numSections);
			for (size_t i = 0; i < numSections; ++i)
			{
				const StaticMeshSection& section = sections[i];
				const uint32 itemIx = gpuSceneAllocators->itemIndexAllocator.allocate();
				gpuSceneResidency.itemIndices[i] = itemIx;

				GPUSceneAllocCommand allocCmd{
					.sceneItemIndex = itemIx,
					.sceneItem      = createGPUSceneItem(section, transform.getMatrix(), prevModelMatrix),
				};
				sceneProxy->gpuSceneAllocCommands.emplace_back(allocCmd);

				GPUSceneMaterialCommand materialCmd{
					.sceneItemIndex = itemIx,
					.materialData   = createMaterialConstants(section.material.get(), itemIx)
				};
				sceneProxy->gpuSceneMaterialCommands.emplace_back(materialCmd);
				sceneProxy->gpuSceneAlbedoTextures.push_back(getAlbedoTexture(section.material));
			}
			// Allocate transform.
			{
				gpuSceneResidency.transformIndex = gpuSceneAllocators->transformIndexAllocator.allocate();

				GPUSceneAllocTransformCommand cmd{
					.transformIndex   = gpuSceneResidency.transformIndex,
					.localToWorld     = transform.getMatrix(),
					.prevLocalToWorld = prevModelMatrix,
				};
				sceneProxy->gpuSceneAllocTransformCommands.emplace_back(cmd);
			}
			gpuSceneResidency.phase = EGPUResidencyPhase::Allocated;
			break;
		// #todo-gpuscene: Separate transform update and material update.
		// Also, update materials smarter. Currently doing ad-hoc and causing descriptor overhead.
		case EGPUResidencyPhase::NeedToUpdate:
			
			// MaterialAsset needs to hide its public fields and provide public methods for dirty flags.
			// Same for StaticMeshSection.
			for (size_t i = 0; i < numSections; ++i)
			{
				const StaticMeshSection& section = sections[i];
				const uint32 itemIx = gpuSceneResidency.itemIndices[i];

				// #wip: Replace with GPUSceneUpdateTransformCommand
				GPUSceneUpdateCommand cmd{
					.sceneItemIndex   = itemIx,
					.localToWorld     = transform.getMatrix(),
					.prevLocalToWorld = prevModelMatrix,
				};
				sceneProxy->gpuSceneUpdateCommands.emplace_back(cmd);

				GPUSceneEvictMaterialCommand evictMaterialCmd{
					.sceneItemIndex = itemIx
				};
				GPUSceneMaterialCommand materialCmd{
					.sceneItemIndex = itemIx,
					.materialData   = createMaterialConstants(section.material.get(), itemIx)
				};
				sceneProxy->gpuSceneEvictMaterialCommands.emplace_back(evictMaterialCmd);
				sceneProxy->gpuSceneMaterialCommands.emplace_back(materialCmd);
				sceneProxy->gpuSceneAlbedoTextures.push_back(getAlbedoTexture(section.material));
				sceneProxy->dirtyMaterials.push_back(section.material.get());
			}
			// Update transform.
			{
				GPUSceneUpdateTransformCommand cmd{
					.transformIndex   = gpuSceneResidency.transformIndex,
					.localToWorld     = transform.getMatrix(),
					.prevLocalToWorld = prevModelMatrix,
				};
				sceneProxy->gpuSceneUpdateTransformCommands.emplace_back(cmd);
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
