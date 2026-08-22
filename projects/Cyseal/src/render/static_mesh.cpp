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
		.flags                           = GPUSceneItem::FlagBits::IsValid,
	};
}

// #wip: Redundant
static MaterialConstants createMaterialConstants(MaterialAsset* material)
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

static Texture* getAlbedoTexture(const MaterialAsset* material)
{
	if (material != nullptr && material->getAlbedoTexture() != nullptr)
	{
		return material->getAlbedoTexture()->getGPUResource().get();
	}
	return nullptr;
}

static WeakPtr<Texture> getAlbedoTextureWeakPtr(const MaterialAsset* material)
{
	if (material != nullptr && material->getAlbedoTexture() != nullptr)
	{
		return WeakPtr<Texture>(material->getAlbedoTexture()->getGPUResource());
	}
	return WeakPtr<Texture>();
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
				// Allocate transform.
				{
					gpuSceneResidency.transformIndex = gpuSceneAllocators->transformIndexAllocator.allocate();

					GPUSceneTransformCommand cmd{
						.transformIndex   = gpuSceneResidency.transformIndex,
						.localToWorld     = transform.getMatrix(),
						.prevLocalToWorld = prevModelMatrix,
					};
					sceneProxy->gpuSceneTransformCommands.emplace_back(cmd);
				}
				// Allocate things per section.
				gpuSceneResidency.itemIndices.resize(numSections);
				for (size_t i = 0; i < numSections; ++i)
				{
					const StaticMeshSection& section = sections[i];
					const uint32 itemIx = gpuSceneAllocators->itemIndexAllocator.allocate();
					gpuSceneResidency.itemIndices[i] = itemIx;

					MaterialAsset* const materialAsset = section.material.get();
					GPUSceneMaterialCommand materialCmd{
						.sceneItemIndex = itemIx,
						.materialData   = createMaterialConstants(materialAsset),
					};
					sceneProxy->gpuSceneMaterialCommands.emplace_back(materialCmd);
					sceneProxy->gpuSceneAlbedoTextures.push_back(getAlbedoTexture(materialAsset));

					uint32 newMaterialNumRef, newMaterialIndex;
#if 1
					gpuSceneAllocators->materialIndexAllocator.queryAsset(materialAsset, &newMaterialNumRef, &newMaterialIndex);
					CHECK(newMaterialNumRef > 0);
#else
					gpuSceneAllocators->materialIndexAllocator.getOrAllocAsset(materialAsset, &newMaterialNumRef, &newMaterialIndex);
					if (newMaterialNumRef == 0)
					{
						GPUSceneNewMaterialCommand newMaterialCmd{
							.materialIndex = newMaterialIndex,
							.materialData = createMaterialConstants(materialAsset),
						};
						sceneProxy->gpuSceneNewMaterialCommands.emplace_back(newMaterialCmd);
						GPUSceneNewTexturesCommand newTexturesCmd{
							.albedo = getAlbedoTextureWeakPtr(materialAsset),
						};
						sceneProxy->gpuSceneNewTexturesCommands.emplace_back(newTexturesCmd);
					}
#endif

					GPUSceneAllocCommand allocCmd{
						.sceneItemIndex = itemIx,
						.sceneItem      = createGPUSceneItem(section, gpuSceneResidency.transformIndex, newMaterialIndex),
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

#if 0
				uint32 materialNumRef, materialIndex;
				gpuSceneAllocators->materialIndexAllocator.deallocAsset(sections[i].material.get(), &materialNumRef, &materialIndex);
#endif
			}
			// Deallocate transform.
			{
				gpuSceneAllocators->transformIndexAllocator.deallocate(gpuSceneResidency.transformIndex);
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

#if 0
				uint32 materialNumRef, materialIndex;
				gpuSceneAllocators->materialIndexAllocator.deallocAsset(sections[i].material.get(), &materialNumRef, &materialIndex);
#endif
			}

			// Each transform index is unique for each static mesh, so no need to reallocate. //
			
			// Allocate things per section.
			gpuSceneResidency.itemIndices.resize(numSections);
			for (size_t i = 0; i < numSections; ++i)
			{
				const StaticMeshSection& section = sections[i];
				const uint32 itemIx = gpuSceneAllocators->itemIndexAllocator.allocate();
				gpuSceneResidency.itemIndices[i] = itemIx;

				MaterialAsset* const materialAsset = section.material.get();
				GPUSceneMaterialCommand materialCmd{
					.sceneItemIndex = itemIx,
					.materialData   = createMaterialConstants(materialAsset)
				};
				sceneProxy->gpuSceneMaterialCommands.emplace_back(materialCmd);
				sceneProxy->gpuSceneAlbedoTextures.push_back(getAlbedoTexture(materialAsset));

				uint32 newMaterialNumRef, newMaterialIndex;
#if 1
				gpuSceneAllocators->materialIndexAllocator.queryAsset(materialAsset, &newMaterialNumRef, &newMaterialIndex);
				CHECK(newMaterialNumRef > 0);
#else
				gpuSceneAllocators->materialIndexAllocator.getOrAllocAsset(materialAsset, &newMaterialNumRef, &newMaterialIndex);
				if (newMaterialNumRef == 0)
				{
					GPUSceneNewMaterialCommand newMaterialCmd{
						.materialIndex = newMaterialIndex,
						.materialData = createMaterialConstants(materialAsset),
					};
					sceneProxy->gpuSceneNewMaterialCommands.emplace_back(newMaterialCmd);
					GPUSceneNewTexturesCommand newTexturesCmd{
						.albedo = getAlbedoTextureWeakPtr(materialAsset),
					};
					sceneProxy->gpuSceneNewTexturesCommands.emplace_back(newTexturesCmd);
				}
#endif

				GPUSceneAllocCommand allocCmd{
					.sceneItemIndex = itemIx,
					.sceneItem      = createGPUSceneItem(section, gpuSceneResidency.transformIndex, newMaterialIndex),
				};
				sceneProxy->gpuSceneAllocCommands.emplace_back(allocCmd);
			}
			gpuSceneResidency.phase = EGPUResidencyPhase::Allocated;
			break;
		case EGPUResidencyPhase::NeedToUpdate:
			if (isMaterialDirty)
			{
				for (size_t i = 0; i < numSections; ++i)
				{
					const StaticMeshSection& section = sections[i];
					const uint32 itemIx = gpuSceneResidency.itemIndices[i];

					GPUSceneEvictMaterialCommand evictMaterialCmd{
						.sceneItemIndex = itemIx
					};
					MaterialAsset* const materialAsset = section.material.get();
					GPUSceneMaterialCommand materialCmd{
						.sceneItemIndex = itemIx,
						.materialData = createMaterialConstants(materialAsset)
					};
					sceneProxy->gpuSceneEvictMaterialCommands.emplace_back(evictMaterialCmd);
					sceneProxy->gpuSceneMaterialCommands.emplace_back(materialCmd);
					sceneProxy->gpuSceneAlbedoTextures.push_back(getAlbedoTexture(materialAsset));

					uint32 newMaterialNumRef, newMaterialIndex;
					gpuSceneAllocators->materialIndexAllocator.queryAsset(materialAsset, &newMaterialNumRef, &newMaterialIndex);
					CHECK(newMaterialNumRef != 0);
#if 0
					if (materialAsset->isTempDirty())
					{
						GPUSceneNewMaterialCommand newMaterialCmd{
							.materialIndex = newMaterialIndex,
							.materialData = createMaterialConstants(materialAsset),
						};
						sceneProxy->gpuSceneNewMaterialCommands.emplace_back(newMaterialCmd);
						GPUSceneNewTexturesCommand newTexturesCmd{
							.albedo = getAlbedoTextureWeakPtr(materialAsset),
						};
						sceneProxy->gpuSceneNewTexturesCommands.emplace_back(newTexturesCmd);

						materialAsset->clearTempDirty();
					}
#endif

					sceneProxy->dirtyMaterials.push_back(materialAsset);
				}
			}
			if (isTransformDirty())
			{
				GPUSceneTransformCommand cmd{
					.transformIndex   = gpuSceneResidency.transformIndex,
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
