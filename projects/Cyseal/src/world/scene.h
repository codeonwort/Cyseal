#pragma once

#include "light.h"
#include "camera.h"
#include "gpu_resource_asset.h"
#include "core/smart_pointer.h"
#include "render/renderer_options.h"
#include "memory/memory_tag.h"
#include "memory/free_number_list.h"

#include <vector>
#include <set>
#include <map>

class StaticMesh;
class SceneProxy;
class MaterialAsset;

// Allocates linear indices for buffers in gpu scene.
// ex) indices for gpu scene item buffer or transform buffer.
class GPUSceneIndexAllocator
{
public:
	static const uint32 INVALID_INDEX = 0xffffffff;

	GPUSceneIndexAllocator()
		: allocator(INVALID_INDEX, EMemoryTag::World)
	{}

	inline uint32 allocate()
	{
		uint32 n = allocator.allocate() - 1;
		allocatedNumbers.insert(n);
		return n;
	}
	inline bool deallocate(uint32 n)
	{
		allocatedNumbers.erase(n + 1);
		return allocator.deallocate(n + 1);
	}

	inline uint32 getMinValidIndex() const { return (allocatedNumbers.size() > 0) ? *(allocatedNumbers.begin()) : INVALID_INDEX; }
	inline uint32 getMaxValidIndex() const { return (allocatedNumbers.size() > 0) ? *(allocatedNumbers.rbegin()) : INVALID_INDEX; }

private:
	FreeNumberList allocator;
	std::set<uint32> allocatedNumbers; // #todo-gpuscene: I don't need this if FreeNumberList internally tracks min/max indices.
};

template<typename TAsset>
class GPUSceneAssetIndexAllocator
{
public:
	void queryAsset(TAsset* asset, uint32* outNumRef, uint32* outIndex) const
	{
		auto it = assetIndexMap.find(asset);
		if (it == assetIndexMap.end())
		{
			*outNumRef = 0;
			*outIndex = GPUSceneIndexAllocator::INVALID_INDEX;
		}
		else
		{
			*outNumRef = it->second.numRef;
			*outIndex = it->second.index;
		}
	}
	void getOrAllocAsset(TAsset* asset, uint32* outNumRef, uint32* outIndex)
	{
		auto it = assetIndexMap.find(asset);
		if (it == assetIndexMap.end())
		{
			uint32 index = assetIndexAllocator.allocate();
			assetIndexMap.insert({ asset, {1, index} });

			*outNumRef = 1;
			*outIndex = index;
		}
		else
		{
			it->second.numRef += 1;

			*outNumRef = it->second.numRef;
			*outIndex = it->second.index;
		}
	}
	bool deallocAsset(TAsset* asset, uint32* outNumRef, uint32* outIndex)
	{
		auto it = assetIndexMap.find(asset);
		if (it == assetIndexMap.end())
		{
			*outNumRef = 0;
			*outIndex = GPUSceneIndexAllocator::INVALID_INDEX;
			return false;
		}

		it->second.numRef -= 1;
		*outNumRef = it->second.numRef;
		*outIndex = it->second.index;
		if (it->second.numRef == 0)
		{
			assetIndexAllocator.deallocate(it->second.index);
			assetIndexMap.erase(it);
		}
		return true;
	}
	uint32 getMinValidIndex() const { return assetIndexAllocator.getMinValidIndex(); }
	uint32 getMaxValidIndex() const { return assetIndexAllocator.getMaxValidIndex(); }

private:
	struct AssetAlloc { uint32 numRef; uint32 index; };
	std::map<TAsset*, AssetAlloc> assetIndexMap;
	GPUSceneIndexAllocator assetIndexAllocator;
};

class GPUSceneAllocators
{
public:
	GPUSceneIndexAllocator itemIndexAllocator;
	GPUSceneIndexAllocator transformIndexAllocator;
	GPUSceneAssetIndexAllocator<MaterialAsset> materialIndexAllocator;
};

// Main thread version of scene representation.
class Scene
{
public:
	~Scene();

	void updateMeshLODs(const Camera& camera, const RendererOptions& rendererOptions);

	SceneProxy* createProxy();

	void addStaticMesh(StaticMesh* staticMesh);

	void removeStaticMesh(StaticMesh* staticMesh);

	void clearStaticMeshes();
	void clearSkybox();

public:
	DirectionalLight sun;
	SharedPtr<TextureAsset> skyboxTexture;

private:
	std::vector<StaticMesh*> staticMeshes;
	bool bRebuildGPUScene = false;
	bool bRebuildRaytracingScene = false;

	std::vector<StaticMesh*> staticMeshesToRemove;

	GPUSceneAllocators gpuSceneAllocators;
};
