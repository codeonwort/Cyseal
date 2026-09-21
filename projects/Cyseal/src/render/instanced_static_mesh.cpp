#include "instanced_static_mesh.h"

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
	// #wip: InstancedStaticMesh::createInstancedStaticMeshProxy
	return nullptr;
}

void InstancedStaticMesh::updateGPUSceneResidency(SceneProxy* sceneProxy, GPUSceneAllocators* gpuSceneAllocators)
{
	// #wip: InstancedStaticMesh::updateGPUSceneResidency
}

void InstancedStaticMesh::markToEvictFromGPUScene()
{
	// #wip: InstancedStaticMesh::markToEvictFromGPUScene
}
