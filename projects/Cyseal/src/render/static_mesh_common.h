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

namespace static_mesh
{
	inline uint32 packVertexCountAndStride(uint32 count, uint32 stride)
	{
		CHECK(count < (1 << 24));
		CHECK(stride < (1 << 10));
		return (stride << 24) | count;
	}

	inline uint32 packIndexSizeAndFormat(uint32 size, EPixelFormat format)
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
}