#include "suballoc_emu.h"

// Do [x0, x1) and [y0, y1) intersect?
static bool rangeOverlaps(uint64 x0, uint64 x1, uint64 y0, uint64 y1)
{
	return x1 > y0 && y1 > x0;
}

// #todo-vram-pool: Implement better data structure.
// - I have other things to do so here's a super naive linked list approach written in 5 minutes :(
// - Or, just use https://github.com/sebbbi/OffsetAllocator.
SuballocItem SuballocEmulator::allocate(uint32 sizeInBytes)
{
	uint64 offset = 0;
	auto it = items.begin();
	for (; it != items.end(); ++it)
	{
		if (rangeOverlaps(offset, offset + sizeInBytes, it->offset, it->offset + it->size))
		{
			offset = it->offset + it->size;
		}
		else
		{
			break;
		}
	}
	if (it != items.end())
	{
		SuballocItem item{ offset, sizeInBytes };
		items.insert(it, item);
		bytesAllocated += sizeInBytes;
		return item;
	}
	if (offset + sizeInBytes <= bytesTotal)
	{
		SuballocItem item{ offset, sizeInBytes };
		items.push_back(item);
		bytesAllocated += sizeInBytes;
		return item;
	}
	return SuballocItem{ 0, 0 };
}


bool SuballocEmulator::release(const SuballocItem& item)
{
	auto it = std::find(items.begin(), items.end(), item);
	if (it != items.end())
	{
		items.erase(it);
		return true;
	}
	return false;
}
