#pragma once

#include "core/smart_pointer.h"
#include "geometry/transform.h"
#include "world/gpu_resource_asset.h"
#include "world/material_asset.h"

#include <vector>

struct StaticMeshSection
{
	SharedPtr<VertexBufferAsset> positionBuffer;
	SharedPtr<VertexBufferAsset> nonPositionBuffer;
	SharedPtr<IndexBufferAsset>  indexBuffer;
	SharedPtr<MaterialAsset>     material;
	AABB                         localBounds;
};

struct StaticMeshLOD
{
	std::vector<StaticMeshSection> sections;
};
