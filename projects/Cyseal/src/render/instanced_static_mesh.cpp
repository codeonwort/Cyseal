#include "instanced_static_mesh.h"

InstancedStaticMesh::InstancedStaticMesh(uint32 instanceCount)
{
	instanceTransforms.resize(instanceCount);
}

InstancedStaticMesh::~InstancedStaticMesh()
{
}

uint32 InstancedStaticMesh::getInstanceCount() const
{
	return (uint32)instanceTransforms.size();
}

const Transform& InstancedStaticMesh::getInstanceTransform(uint32 index) const
{
	return instanceTransforms[index];
}

void InstancedStaticMesh::setInstanceTransform(uint32 index, const Transform& transform)
{
	instanceTransforms[index] = transform;
}
