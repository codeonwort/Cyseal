#pragma once

#include "core/smart_pointer.h"
#include "memory/memory_tag.h"
#include "memory/free_number_list.h"
#include "memory/suballoc_emu.h"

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

/// <summary>
/// <para>Allocator for asset indices, e.g., for texture descriptor indices.</para>
/// <para>
/// When decoding material, bindless texture heap will be accessed with bindlessTextures[materialData.someTextureIndex]
/// where multiple materials might access the same texture.
/// </para>
/// </summary>
/// <typeparam name="TAsset">Type of the assets.</typeparam>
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

/// <summary>
/// <para>
/// Allocator for memory offsets. For example, each MaterialAsset has corresponding material data to upload to a material buffer,
/// but the size of data (= uniform variables for the material shader) may vary per material asset.
/// Then each MaterialAsset needs a unique offset in the material buffer. This class allocates such offsets.
/// </para>
/// <para>
/// gpuSceneBuffer will access materialBuffer with materialBuffer[gpuSceneItem.materialBufferOffset]
/// where multiple scene items might access the same material.
/// </para>
/// </summary>
/// <typeparam name="TAsset">Type of the assets.</typeparam>
template<typename TAsset>
class GPUSceneAssetMemoryOffsetAllocator
{
public:
	static const uint64 kMaterialBufferMaxBytes = (uint64)(16 * 1024 * 1024); // #todo-material: hard-coded

	GPUSceneAssetMemoryOffsetAllocator()
	{
		offsetAllocator.initialize(kMaterialBufferMaxBytes);
	}

	/// <summary>Query the offset and size associated with given asset.</summary>
	/// <param name="asset"></param>
	/// <param name="outOffset">Allocated offset, invalid if the function returned false.</param>
	/// <param name="outSize">Allocated size, invalid if the function returned false.</param>
	/// <returns>true if the asset was allocated so the query was successful, false otherwise.</returns>
	bool queryAsset(WeakPtr<TAsset> asset, uint32* outOffset, uint32* outSize) const
	{
		auto it = offsetMap.find(asset);
		if (it == offsetMap.end())
		{
			*outOffset = 0xffffffff;
			*outSize = 0;
			return false;
		}
		*outOffset = (uint32)it->second.offset;
		*outSize = it->second.size;
		return true;
	}

	/// <summary>
	/// If already allocated, same as queryAsset(). Otherwise, allocates the asset with given size and returns its offset.
	/// Watch out the behavior of inoutSize parameter. If you don't know the data size, then use queryAsset() instead.
	/// </summary>
	/// <param name="asset"></param>
	/// <param name="outOffset">The offset of the data.</param>
	/// <param name="inoutSize">the size of the data associated with the asset. For query case, should be same as the size that was used for alloc, or the function will fail.</param>
	/// <returns>true if successful, false otherwise.</returns>
	bool getOrAllocAsset(WeakPtr<TAsset> asset, uint32* outOffset, uint32* inoutSize)
	{
		auto it = offsetMap.find(asset);
		if (it == offsetMap.end())
		{
			SuballocItem item = offsetAllocator.allocate(*inoutSize);
			CHECK(item.size == *inoutSize);
			offsetMap.insert({ asset, item });

			*outOffset = (uint32)item.offset;
			return true;
		}
		else
		{
			*outOffset = (uint32)it->second.offset;
			return (*inoutSize == it->second.size);
		}
	}

	/// <summary>
	/// Delete nullified keys. Corresponding offsets and sizes are also deallocated.
	/// </summary>
	/// <param name="outCount">The number of keys deleted.</param>
	/// <param name="outOffsets">Array of offsets related to deleted keys. Nothing is written if null, otherwise you must prepare an array whose length is at least getAllocationCount().</param>
	/// <param name="outSizes">Array of sizes related to deleted keys. Nothing is written if null, otherwise you must prepare an array whose length is at least getAllocationCount().</param>
	void garbageCollect(uint32* outCount, uint32* outOffsets, uint32* outSizes)
	{
		uint32 p = 0;
		for (auto it = offsetMap.begin(); it != offsetMap.end();)
		{
			if (it->first.lock() == nullptr)
			{
				const SuballocItem& item = it->second;
				offsetAllocator.release(item);
				if (outOffsets != nullptr) outOffsets[p++] = (uint32)item.offset;
				if (outSizes != nullptr) outSizes[p++] = item.size;
				it = offsetMap.erase(it);
			}
			else
			{
				++it;
			}
		}
		*outCount = p;
	}

	uint64 getRequiredBufferSize() const { return offsetAllocator.getLastUsedByte(); }
	uint32 getAllocationCount() const { return offsetAllocator.getAllocationCount(); }

private:
	std::map<WeakPtr<TAsset>, SuballocItem, std::owner_less<WeakPtr<TAsset>>> offsetMap;
	SuballocEmulator offsetAllocator;
};

using BindlessTextureIndexAllocator = GPUSceneAssetIndexAllocator<TextureAsset>;
using MaterialBufferOffsetAllocator = GPUSceneAssetMemoryOffsetAllocator<MaterialAsset>;

class GPUSceneAllocators
{
public:
	GPUSceneIndexAllocator itemIndexAllocator;
	GPUSceneIndexAllocator transformIndexAllocator;
	BindlessTextureIndexAllocator bindlessTextureIndexAllocator;
	MaterialBufferOffsetAllocator materialBufferOffsetAllocator;
};
