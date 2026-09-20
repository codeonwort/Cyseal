#pragma once

#include "static_mesh.h"

#include <vector>

// #wip: Tried to inherit from StaticMesh but scene proxy and gpu scene handling becomes too complex.
// Let's duplicate all static mesh logic for now, but make sure at least GPUSceneItem is shared.

// Static mesh with N instances.
// Each instance has an instance transform which is applied before static mesh's transform.
class InstancedStaticMesh
{
public:
	// #todo-instancing: Add more field for custom data? or I can embed such data in transform matrix;
	// anyway a rigid transform always has [0 0 0 1] in the final row.
	struct InstanceData
	{
		Transform transform;
	};

	InstancedStaticMesh(uint32 instanceCount);
	~InstancedStaticMesh();

	uint32 getInstanceCount() const;

	const Transform& getInstanceTransform(uint32 index) const;

	void setInstanceTransform(uint32 index, const Transform& transform);

private:
	std::vector<Transform> instanceTransforms;
};
