#pragma once

#include "core/smart_pointer.h"
#include "memory/memory_tag.h"
#include "memory/free_number_list.h"

#include <set>
#include <map>

class MaterialAsset;

/// Allocates linear indices for buffers in gpu scene.
/// ex) indices for gpu scene item buffer or transform buffer.
class GPUSceneIndexAllocator
{
public:
	static const uint32 INVALID_INDEX = 0xffffffff;

	GPUSceneIndexAllocator()
		: allocator(0xffffffff, EMemoryTag::World)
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

/// Allocator for asset (material or texture) indices. Each asset is reference-counted.
/// - gpuSceneBuffer will access materialBuffer with materialBuffer[gpuSceneItem.materialIndex] where multiple items might access the same material.
/// - When decoding material, bindless texture heap will be accessed with bindlessTextures[materialData.someTextureIndex]
///   where multiple materials might access the same texture.
template<typename TAsset>
class GPUSceneAssetIndexAllocator
{
public:
	/// Returns an asset's reference count and linear index. If not allocated, 0 and GPUSceneIndexAllocator::INVALID_INDEX are returned.
	void queryAsset(WeakPtr<TAsset> asset, uint32* outNumRef, uint32* outIndex) const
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
	/// @brief If not allocated, allocates the asset. Otherwise, increase its reference count.
	/// @param asset     An asset to allocate.
	/// @param outNumRef Reference count of the asset. 1 if just allocated. Increases whenever this function is called with the given asset.
	/// @param outIndex  Linear index of the asset.
	void getOrAllocAsset(WeakPtr<TAsset> asset, uint32* outNumRef, uint32* outIndex)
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
	/// @brief Decreases the reference count of the given asset.
	/// @param asset     An asset to deallocate.
	/// @param outNumRef Reference count of the asset. 0 if the asset just lost all its reference count.
	/// @param outIndex  Linear index of the asset. If the asset was totally deallocated, this index could be reused for future getOrAllocAsset() calls.
	/// @return true if the asset was allocated when this function was called. false otherwise.
	bool deallocAsset(WeakPtr<TAsset> asset, uint32* outNumRef, uint32* outIndex)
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

	/// @brief Delete nullified keys. Corresponding indices are also deallocated.
	/// @param outIndices Array of indices related to deleted keys. Nothing is written if null, otherwise you must prepare an array whose length is at least (getMaxValidIndex() + 1).
	void garbageCollect(uint32* outCount, uint32* outIndices)
	{
		uint32 p = 0;
		for (auto it = assetIndexMap.begin(); it != assetIndexMap.end();)
		{
			if (it->first.lock() == nullptr)
			{
				uint32 index = it->second.index;
				assetIndexAllocator.deallocate(index);
				if (outIndices != nullptr) outIndices[p++] = index;
				it = assetIndexMap.erase(it);
			}
			else
			{
				++it;
			}
		}
		*outCount = p;
	}

	uint32 getMinValidIndex() const { return assetIndexAllocator.getMinValidIndex(); }
	uint32 getMaxValidIndex() const { return assetIndexAllocator.getMaxValidIndex(); }

private:
	struct AssetAlloc { uint32 numRef; uint32 index; };
	std::map<WeakPtr<TAsset>, AssetAlloc, std::owner_less<WeakPtr<TAsset>>> assetIndexMap;
	GPUSceneIndexAllocator assetIndexAllocator;
};

class GPUSceneAllocators
{
public:
	GPUSceneIndexAllocator itemIndexAllocator;
	GPUSceneIndexAllocator transformIndexAllocator;
	GPUSceneAssetIndexAllocator<MaterialAsset> materialIndexAllocator;
};
