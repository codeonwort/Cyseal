#pragma once

#include "material.h"

// Should match with GPUSceneItem in common.hlsl
struct GPUSceneItem
{
	enum class FlagBits : uint32
	{
		IsValid = 1 << 0, // If false, this item should be ignored when accessed from gpu scene buffer on GPU.
	};

	Float4x4 localToWorld;
	Float4x4 prevLocalToWorld;

	vec3     localMinBounds;
	uint32   positionBufferOffset;

	vec3     localMaxBounds;
	uint32   nonPositionBufferOffset;

	uint32   indexBufferOffset;
	uint32   positionCountAndStridePacked;
	uint32   nonPositionCountAndStridePacked;
	uint32   indexSizeAndFormatPacked;

	uint32   indexCount;
	vec2     _pad0;
	FlagBits flags;
};
ENUM_CLASS_FLAGS(GPUSceneItem::FlagBits);

struct TransformItem
{
	Float4x4 localToWorld;
	Float4x4 prevLocalToWorld;
};

// Should match with definitions in gpu_scene.hlsl
struct GPUSceneEvictCommand
{
	uint32       sceneItemIndex;
};
struct GPUSceneAllocCommand
{
	uint32       sceneItemIndex;
	uint32       _pad0;
	uint32       _pad1;
	uint32       _pad2;
	GPUSceneItem sceneItem;
};
// #wip: Remove when GPUSceneItem no more contains transforms directly.
struct GPUSceneUpdateCommand
{
	uint32       sceneItemIndex;
	uint32       _pad0;
	uint32       _pad1;
	uint32       _pad2;
	Float4x4     localToWorld;
	Float4x4     prevLocalToWorld;
};

struct GPUSceneAllocTransformCommand
{
	uint32       transformIndex;
	uint32       _pad0;
	uint32       _pad1;
	uint32       _pad2;
	Float4x4     localToWorld;
	Float4x4     prevLocalToWorld;
};
struct GPUSceneEvictTransformCommand
{
	uint32       transformIndex;
};
struct GPUSceneUpdateTransformCommand
{
	uint32       transformIndex;
	uint32       _pad0;
	uint32       _pad1;
	uint32       _pad2;
	Float4x4     localToWorld;
	Float4x4     prevLocalToWorld;
};

struct GPUSceneMaterialCommand
{
	uint32            sceneItemIndex;
	uint32            _pad0;
	uint32            _pad1;
	uint32            _pad2;
	MaterialConstants materialData;
};
struct GPUSceneEvictMaterialCommand
{
	uint32            sceneItemIndex;
};
