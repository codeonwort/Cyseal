#pragma once

#include "core/int_types.h"
#include "memory/custom_new_delete.h"

// Possible improvements
// 1. Binary search the intervals to alloc/dealloc.

// Dynamic allocator for positive integers.
class FreeNumberList
{
	// Represent allocated numbers
	struct Range { uint32 a, b; Range* next; }; // [a, b]

public:
	static void clone(const FreeNumberList& src, FreeNumberList& dst);

public:
	FreeNumberList(uint32 inMaxNumber = 0xffffffff, EMemoryTag inMemoryTag = EMemoryTag::Etc)
		: maxNumber(inMaxNumber)
		, memoryTag(inMemoryTag)
		, head(nullptr)
	{
	}

	~FreeNumberList()
	{
		clear();
	}

	/// Allocates a new free number, greater than 0.
	/// It's not guaranteed that the smallest free number will be returned.
	/// @return The allocated number. 0 if failed.
	uint32 allocate();
	
	/// Allocates several numbers at once. The numbers are guaranteed to be consecutive.
	/// @param count The allocation count.
	/// @return The start value of allocated numbers. For example, if x = allocateChunk(100), then [x, x + 100) were allocated. 0 is returned if failed.
	uint32 allocateChunk(uint32 count);

	/// <summary>Instead of getting a random number, try allocating a specific number.</summary>
	/// <param name="number">The free number you want to allocate, greater than 0.</param>
	/// <returns>true if successful, false if already occupied or out of range.</returns>
	bool allocateAt(uint32 number);

	/// Puts back the number to the free list.
	/// Fail if it's not a free number.
	/// @return true if successful, false otherwise.
	bool deallocate(uint32 number);

	/// Deallocate several numbers at once.
	/// Be aware that it doesn't matter whether the numbers were allocated via allocate() or allocateChunk().
	/// If 1 was allocated via allocate() and [2, 10] were allocated via allocateChunk(), then deallocateChunk(
	/// @param startNumber The start number to deallocate.
	/// @param count       Total deallocation count.
	/// @return true if successful, false otherwise. If any number in the range were not allocated, the whole operation fails.
	bool deallocateChunk(uint32 startNumber, uint32 count);

	// Returns true if can allocate further.
	bool canAllocate() const;

	/// Deallocates everything and returns to the state as if it was just instantiated.
	void clear();

	/// @return true if nothing was allocated, false otherwise.
	bool isEmpty() const { return head == nullptr; }

private:
	uint32 maxNumber;
	EMemoryTag memoryTag;

	Range* head;
};
