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
	inline uint32 allocateChunk(uint32 count)
	{
		uint32 n = allocator.allocateChunk(count) - 1;
		for (uint32 i = 0; i < count; ++i)
		{
			allocatedNumbers.insert(n + i);
		}
		return n;
	}
	inline bool deallocate(uint32 n)
	{
		allocatedNumbers.erase(n + 1);
		return allocator.deallocate(n + 1);
	}
	inline bool deallocateChunk(uint32 startNumber, uint32 count)
	{
		bool valid = allocator.deallocateChunk(startNumber + 1, count);
		if (valid)
		{
			for (uint32 i = 0; i < count; ++i)
			{
				allocatedNumbers.erase(startNumber + 1 + i);
			}
		}
		CHECK(valid);
		return valid;
	}

	inline uint32 getMinValidIndex() const { return (allocatedNumbers.size() > 0) ? *(allocatedNumbers.begin()) : INVALID_INDEX; }
	inline uint32 getMaxValidIndex() const { return (allocatedNumbers.size() > 0) ? *(allocatedNumbers.rbegin()) : INVALID_INDEX; }

private:
	FreeNumberList allocator;
	std::set<uint32> allocatedNumbers; // #todo-gpuscene: I don't need this if FreeNumberList internally tracks min/max indices.
};

/// Allocator for asset (material or texture) indices.
/// - gpuSceneBuffer will access materialBuffer with materialBuffer[gpuSceneItem.materialIndex] where multiple items might access the same material.
/// - When decoding material, bindless texture heap will be accessed with bindlessTextures[materialData.someTextureIndex]
///   where multiple materials might access the same texture.
template<typename TAsset>
class GPUSceneAssetIndexAllocator
{
public:
	/// Returns an asset's allocated linear index. If not allocated, GPUSceneIndexAllocator::INVALID_INDEX is returned.
	void queryAsset(WeakPtr<TAsset> asset, uint32* outIndex) const
	{
		auto it = assetIndexMap.find(asset);
		if (it == assetIndexMap.end())
		{
			*outIndex = GPUSceneIndexAllocator::INVALID_INDEX;
		}
		else
		{
			*outIndex = it->second;
		}
	}

	/// @brief If not allocated, allocates the asset. Otherwise, just return its index.
	/// @param asset     An asset to allocate.
	/// @param outIndex  Linear index of the asset.
	void getOrAllocAsset(WeakPtr<TAsset> asset, uint32* outIndex)
	{
		auto it = assetIndexMap.find(asset);
		if (it == assetIndexMap.end())
		{
			uint32 index = assetIndexAllocator.allocate();
			assetIndexMap.insert({ asset, index });

			*outIndex = index;
		}
		else
		{
			*outIndex = it->second;
		}
	}

	/// @brief Decreases the reference count of the given asset.
	/// @param asset     An asset to deallocate.
	/// @param outIndex  Linear index of the asset before deallocation. The index becomes allocatable.
	/// @return true if the asset was allocated when this function was called. false otherwise.
	bool deallocAsset(WeakPtr<TAsset> asset, uint32* outIndex)
	{
		auto it = assetIndexMap.find(asset);
		if (it == assetIndexMap.end())
		{
			*outIndex = GPUSceneIndexAllocator::INVALID_INDEX;
			return false;
		}

		*outIndex = it->second;
		assetIndexAllocator.deallocate(it->second);
		assetIndexMap.erase(it);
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
				uint32 index = it->second;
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
	std::map<WeakPtr<TAsset>, uint32, std::owner_less<WeakPtr<TAsset>>> assetIndexMap; // value = index in assetIndexAllocator
	GPUSceneIndexAllocator assetIndexAllocator;
};

class GPUSceneAllocators
{
public:
	GPUSceneIndexAllocator itemIndexAllocator;
	GPUSceneIndexAllocator transformIndexAllocator;
	GPUSceneAssetIndexAllocator<MaterialAsset> materialIndexAllocator;
};
