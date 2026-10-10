#pragma once

#include <stdlib.h>
#include "core/types.h"
#include "core/assertion.h"

// Custom memory allocators.

class StackAllocator
{

public:
	explicit StackAllocator(uint32 bytes);
	~StackAllocator();

	/// <summary>It's guaranteed that allocations are tightly stacked starting from the base address.</summary>
	/// <param name="bytes">Bytes to allocate.</param>
	/// <returns>Address to the allocated memory block. Null if failed.</returns>
	void* alloc(uint32 bytes);

	/// <summary>Resets current address to the base address.</summary>
	void clear();

	/// <summary>Returns the base address of the internal memory block. Use if you know what you're doing.</summary>
	inline void* getMemoryBlock() const { return memblock; }

	inline uint32 getUsedBytes() const { return usedBytes; }

private:
	void* memblock;
	uint32 totalBytes;
	uint32 usedBytes;

};

template<typename T>
class PoolAllocator
{
	struct FreeNode
	{
		T element;
		FreeNode* next;
	};
	
public:
	explicit PoolAllocator(uint32 numElements)
	{
		memblock = malloc(numElements * sizeof(FreeNode));
		void* current = memblock;
		FreeNode* prev = nullptr;
		for (auto i = 0u; i < numElements; ++i)
		{
			FreeNode* node = reinterpret_cast<FreeNode*>(current);
			current = reinterpret_cast<uint8_t*>(current) + sizeof(FreeNode);
			new (&(node->element)) T();
			node->next = prev;
			prev = node;
		}
		freeList = prev;
	}
	~PoolAllocator()
	{
		free(memblock);
	}

	T* alloc()
	{
		if (freeList == nullptr)
		{
			return nullptr;
		}
		T* elem = &(freeList->element);
		freeList = freeList->next;
		return elem;
	}

	void dealloc(T* element)
	{
		FreeNode* node = reinterpret_cast<FreeNode*>(element);
		node->next = freeList;
		freeList = node;
	}

private:
	void* memblock;
	FreeNode* freeList;

};
