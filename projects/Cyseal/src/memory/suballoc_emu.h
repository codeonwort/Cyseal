#pragma once

#include "core/int_types.h"
#include <list>

struct SuballocItem
{
	uint64 offset;
	uint32 size;

	inline bool isValid() const { return size > 0; }

	inline bool operator==(const SuballocItem& other) const { return offset == other.offset && size == other.size; }
	inline bool operator!=(const SuballocItem& other) const { return !(*this == other); }
};

/// <summary>
/// Emulates suballocations in a memory chunk. No real memory chunk is allocated.
/// Mainly used for managing suballocations in GPU buffer.
/// </summary>
class SuballocEmulator
{
public:
	void initialize(uint64 inTotalBytes)
	{
		bytesTotal = inTotalBytes;
		items.clear();
	}

	SuballocItem allocate(uint32 sizeInBytes);

	bool release(const SuballocItem& item);

	inline uint64 getTotalBytes() const { return bytesTotal; }
	inline uint64 getUsedBytes() const { return bytesAllocated; }
	// Does not guarantee that we can further allocate all of them due to internal fragmentation.
	inline uint64 getAvailableBytes() const { return bytesTotal - bytesAllocated; }

	inline uint64 getLastUsedByte() const
	{
		if (items.size() == 0) return 0;
		const SuballocItem& item = items.back();
		return item.offset + item.size;
	}

	inline size_t getAllocationCount() const { return items.size(); }

private:
	std::list<SuballocItem> items; // ascending order by SuballocItem::offset.
	uint64 bytesTotal = 0;
	uint64 bytesAllocated = 0;
};
