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
	return allocateChunk(1);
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

bool FreeNumberList::allocateAt(uint32 number)
{
	// Invalid input.
	if (number == 0 || number > maxNumber) return false;
	
	// Special cases that touch the head.
	if (head == nullptr)
	{
		head = new(memoryTag) Range{ number, number, nullptr };
		return true;
	}
	else if (number == head->a - 1)
	{
		head->a -= 1;
		return true;
	}
	else if (number < head->a - 1)
	{
		Range* oldHead = head;
		head = new(memoryTag) Range{ number, number, oldHead };
		return true;
	}

	Range* cand = head;
	while (cand != nullptr)
	{
		if (cand->a <= number && number <= cand->b) return false;

		Range* next = cand->next;

		if (number == cand->a - 1)
		{
			cand->a -= 1;
			return true;
		}
		else if (number == cand->b + 1)
		{
			cand->b += 1;
			if ((next != nullptr) && (cand->b == next->a))
			{
				cand->b = next->b;
				cand->next = next->next;
				delete next;
			}
			return true;
		}
		else if (cand->next == nullptr)
		{
			cand->next = new(memoryTag) Range{ number, number, nullptr };
			return true;
		}
		else if (cand->b < number && number < next->a)
		{
			cand->next = new(memoryTag) Range{ number, number, next };
			cand->next->next = next;
			return true;
		}

		cand = next;
	}

	return false;
}

bool FreeNumberList::deallocate(uint32 number)
{
	return deallocateChunk(number, 1);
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
