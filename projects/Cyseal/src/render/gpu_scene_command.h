#pragma once

#include "material.h"

// Should match with GPUSceneItem in common.hlsl
struct GPUSceneItem
{
	enum class FlagBits : uint32
	{
		IsValid    = 1 << 0, // If false, this item should be ignored when accessed from gpu scene buffer on GPU.
		Instancing = 1 << 1, // If true, this item is instanced.
	};

	vec3     localMinBounds;
	uint32   positionBufferOffset;

	vec3     localMaxBounds;
	uint32   nonPositionBufferOffset;

	uint32   indexBufferOffset;
	uint32   positionCountAndStridePacked;
	uint32   nonPositionCountAndStridePacked;
	uint32   indexSizeAndFormatPacked;

	uint32   indexCount;
	uint32   transformIndex; // transformBuffer[gpuSceneItem.transformIndex]
	uint32   materialBufferOffset; // Read material buffer as ByteAddressBuffer. It's guaranteed that first few fields are fixed regardless of material variation. See GPUSceneMaterialCommand.
	uint32   materialConstantsSize;

	uint32   instanceCount; // 1 if standard static mesh, >= 1 if instanced.
	uint32   _pad1;
	uint32   _pad2;
	FlagBits flags;
};
ENUM_CLASS_FLAGS(GPUSceneItem::FlagBits);

struct TransformItem
{
	Float4x4 localToWorld;
	Float4x4 prevLocalToWorld;
};

// --------------------------------------------------------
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

struct GPUSceneTransformCommand
{
	uint32       transformIndex;
	uint32       _pad0;
	uint32       _pad1;
	uint32       _pad2;
	Float4x4     localToWorld;
	Float4x4     prevLocalToWorld;
};

// --------------------------------------------------------
// Material update command. Not uploaded as is to GPU.

// Unlike GPUSceneItem is evicted explicitly by GPUSceneEvictCommand,
// Materials and bindless textures are garbage collected.

struct GPUSceneMaterialCommand
{
	uint32       srcOffset; // offset of uniform data in the source material command buffer.
	uint32       dstOffset; // offset of uniform data in the target material buffer.
	uint32       uniformSize;
	void*        pMaterialData;

	std::vector<WeakPtr<TextureAsset>> textureParameters;
};
