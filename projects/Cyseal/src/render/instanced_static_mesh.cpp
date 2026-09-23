#include "instanced_static_mesh.h"

#include "memory/custom_new_delete.h"
#include "memory/mem_alloc.h"

static GPUSceneItem createGPUSceneItem(const StaticMeshSection& section, uint32 transformIndex, uint32 materialIndex, uint32 instanceCount)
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
		.materialIndex                   = materialIndex,
		.instanceCount                   = instanceCount,
		.flags                           = GPUSceneItem::FlagBits::IsValid,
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

	proxy->lod                   = &(LODs[activeLOD]);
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
	}

	return proxy;
}

void InstancedStaticMesh::updateGPUSceneResidency(SceneProxy* sceneProxy, GPUSceneAllocators* gpuSceneAllocators)
{
	// #wip: InstancedStaticMesh::updateGPUSceneResidency
}

void InstancedStaticMesh::markToEvictFromGPUScene()
{
	CHECK(gpuSceneResidency.phase != EGPUResidencyPhase::NeedToEvict && gpuSceneResidency.phase != EGPUResidencyPhase::NotAllocated);
	gpuSceneResidency.phase = EGPUResidencyPhase::NeedToEvict;
}
