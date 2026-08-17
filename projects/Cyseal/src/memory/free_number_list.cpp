#include "free_number_list.h"
#include "core/assertion.h"

void FreeNumberList::clone(const FreeNumberList& src, FreeNumberList& dst)
{
	CHECK(dst.maxNumber >= src.maxNumber);

	dst.clear();
	Range* srcNode = src.head;
	Range** dstNode = &dst.head;
	Range* dstNodePrev = nullptr;
	while (srcNode != nullptr)
	{
		*dstNode = new Range{ srcNode->a, srcNode->b, nullptr };
		srcNode = srcNode->next;
		if (dstNodePrev != nullptr)
		{
			dstNodePrev->next = *dstNode;
		}
		dstNodePrev = *dstNode;
		dstNode = &((*dstNode)->next);
	}
}

uint32 FreeNumberList::allocate()
{
	// #wip: Turned out I can resue exactly same algorithm for allocateChunk(). Thanks to the past me :p
#if 1
	return allocateChunk(1);
#else
	if (head == nullptr)
	{
		head = new(memoryTag) Range{ 1, 1, nullptr };
		return head->a;
	}
	else if (head->a > 1)
	{
		head->a -= 1;
		return head->a;
	}

	Range* cand = head;
	while (cand != nullptr)
	{
		if (cand->b == maxNumber) return 0;
		Range* next = cand->next;
		if (next == nullptr || cand->b < next->a - 1)
		{
			cand->b += 1;
			uint32 freeNumber = cand->b;
			if (next != nullptr && cand->b == next->a)
			{
				cand->b = next->b;
				cand->next = next->next;
				delete next;
			}
			return freeNumber;
		}
		cand = cand->next;
	}
	return 0;
#endif
}

uint32 FreeNumberList::allocateChunk(uint32 count)
{
	if (head == nullptr)
	{
		head = new(memoryTag) Range{ 1, count, nullptr };
		return head->a;
	}
	else if (head->a > count)
	{
		head->a -= count;
		return head->a;
	}

	Range* cand = head;
	while (cand != nullptr)
	{
		if (cand->b == maxNumber) return 0;
		Range* next = cand->next;
		if (next == nullptr || cand->b < next->a - count)
		{
			uint32 freeNumber = cand->b + 1;
			cand->b += count;
			if (next != nullptr && cand->b == next->a)
			{
				cand->b = next->b;
				cand->next = next->next;
				delete next;
			}
			return freeNumber;
		}
		cand = cand->next;
	}
	return 0;
}

bool FreeNumberList::deallocate(uint32 number)
{
#if 1
	return deallocateChunk(number, 1);
#else
	if (number > maxNumber) return false; // early exit

	Range* candPrev = nullptr;
	Range* cand = head;
	while (cand != nullptr)
	{
		if (cand->a == number || cand->b == number)
		{
			if (cand->a == number) cand->a += 1;
			else cand->b -= 1;
			if (cand->a > cand->b)
			{
				if (cand == head)
				{
					head = cand->next;
				}
				if (candPrev != nullptr)
				{
					candPrev->next = cand->next;
				}
				delete cand;
			}
			return true;
		}
		else if (cand->a < number && number < cand->b)
		{
			cand->next = new(memoryTag) Range{ number + 1, cand->b, cand->next };
			cand->b = number - 1;
			return true;
		}
		candPrev = cand;
		cand = cand->next;
	}
	return false;
#endif
}

bool FreeNumberList::deallocateChunk(uint32 startNumber, uint32 count)
{
	if (startNumber > maxNumber) return false; // early exit

	Range* candPrev = nullptr;
	Range* cand = head;
	while (cand != nullptr)
	{
		if (cand->a <= startNumber && startNumber + count - 1 <= cand->b)
		{
			bool leftMatch = cand->a == startNumber;
			bool rightMatch = startNumber + count - 1 == cand->b;
			if (leftMatch)
			{
				if (rightMatch)
				{
					if (cand == head) head = cand->next;
					if (candPrev != nullptr) candPrev->next = cand->next;
					delete cand;
				}
				else
				{
					cand->a += count;
				}
			}
			else
			{
				if (rightMatch)
				{
					cand->b -= count;
				}
				else
				{
					cand->next = new(memoryTag) Range{ startNumber + count, cand->b, cand->next };
					cand->b = startNumber - 1;
				}
			}
			return true;
		}
		candPrev = cand;
		cand = cand->next;
	}
	return false;
}

inline bool FreeNumberList::canAllocate() const
{
	if (head == nullptr)
	{
		return maxNumber != 0;
	}
	Range* tail = head;
	while (tail != nullptr && tail->next != nullptr)
	{
		if (tail->b < tail->next->a - 1) return true;
		tail = tail->next;
	}
	return tail->b != maxNumber;
}

/// Deallocates everything and returns to the state as if it was just instantiated.
void FreeNumberList::clear()
{
	Range* item = head;
	while (item != nullptr)
	{
		Range* temp = item;
		item = item->next;
		delete temp;
	}
	head = nullptr;
}
