#include "pch.h"
#include "CppUnitTest.h"
using namespace Microsoft::VisualStudio::CppUnitTestFramework;

#include "memory/free_number_list.h"

// Current implementation returns a smallest possible number but it's not guaranteed by spec.
#define CHECK_SMALLEST_POSSIBLE_NUMBER 1

namespace UnitTest
{
	TEST_CLASS(TestFreeNumberList)
	{
	public:
		TEST_METHOD(AllocateFreeNumberList)
		{
			FreeNumberList fn(10);
			uint32 n1 = fn.allocate();
			uint32 n2 = fn.allocate();
			uint32 n3 = fn.allocate();
#if CHECK_SMALLEST_POSSIBLE_NUMBER
			Assert::AreEqual(n1, 1u);
			Assert::AreEqual(n2, 2u);
			Assert::AreEqual(n3, 3u);
#endif
			Assert::IsTrue(fn.deallocate(n1), L"Failed to deallocate a valid number");
			Assert::IsFalse(fn.deallocate(10), L"Succeeded to deallocate an invalid number");
			uint32 n4 = fn.allocate();
			uint32 n5 = fn.allocate();
			uint32 n6 = fn.allocate();
			uint32 n7 = fn.allocate();
#if CHECK_SMALLEST_POSSIBLE_NUMBER
			Assert::AreEqual(n4, 1u); // n1 = 1 was deallocated, so should be n4 = 1
			Assert::AreEqual(n5, 4u);
			Assert::AreEqual(n6, 5u);
			Assert::AreEqual(n7, 6u);
#endif
			Assert::IsTrue(fn.deallocate(n5), L"Failed to deallocate a valid number");
			Assert::IsTrue(fn.deallocate(n6), L"Failed to deallocate a valid number");
			uint32 n8 = fn.allocate();
#if CHECK_SMALLEST_POSSIBLE_NUMBER
			Assert::AreEqual(n8, 4u);
#endif
		}

		TEST_METHOD(OutOfStock)
		{
			const uint32 N = 1024;
			FreeNumberList fn(N);
			for (uint32 i = 0; i < N; ++i)
			{
				uint32 n = fn.allocate();
				Assert::IsTrue(n != 0);
			}
			for (uint32 i = 0; i < 10; ++i)
			{
				uint32 n = fn.allocate();
				Assert::IsTrue(n == 0);
			}
		}

		TEST_METHOD(DeallocationOutOfBounds)
		{
			FreeNumberList fn(1024);
			fn.allocate();
			fn.allocate();
			fn.allocate();
			fn.allocate();
			fn.deallocate(2);
			bool bResult = fn.deallocate(2048);
			Assert::IsFalse(bResult);
		}

		TEST_METHOD(NoRandomCrash)
		{
			const uint32 count = 1024;
			const uint32 iter = 50000;

			FreeNumberList fn(count);

			std::srand((unsigned int)std::time(0));
			for (auto i = 0u; i < iter; ++i)
			{
				if ((std::rand() & 1) == 0)
				{
					fn.allocate();
				}
				else
				{
					uint32 n = std::rand() % 1025;
					fn.deallocate(n);
				}
			}
		}

		TEST_METHOD(ClearIsClear)
		{
			FreeNumberList fn(1000);
			fn.allocateChunk(50);
			fn.allocate();
			uint32 x = fn.allocateChunk(50);
			fn.allocate();
			fn.deallocate(x);

			fn.clear();
			Assert::IsTrue(fn.isEmpty());
		}

		TEST_METHOD(AllocateChunk)
		{
			FreeNumberList fn(10);
			uint32 n1 = fn.allocate();
			// Allocate chunk but deallocate one by one.
			uint32 n2_chunkSize = 5;
			uint32 n2 = fn.allocateChunk(n2_chunkSize);
			Assert::IsTrue(fn.deallocate(n1), L"Failed to deallocate a valid number");
			for (uint32 i = 0; i < n2_chunkSize; ++i)
			{
				Assert::IsTrue(fn.deallocate(n2 + i), L"Failed to deallocate a valid number");
			}
			// Allocate and deallocate chunk.
			uint32 n3_chunkSize = 7;
			uint32 n3 = fn.allocateChunk(n3_chunkSize);
			Assert::IsTrue(fn.deallocateChunk(n3, n3_chunkSize), L"Failed to deallocate a valid number");
		}

		TEST_METHOD(DeallocateChunkOutOfBounds)
		{
			FreeNumberList fn(100);
			Assert::IsFalse(fn.deallocateChunk(1, 1), L"Succeeded to deallocate an invalid chunk");
			uint32 n = fn.allocateChunk(50);
			Assert::IsFalse(fn.deallocateChunk(n, 70), L"Succeeded to deallocate an invalid chunk");
		}

		TEST_METHOD(AllocateAtShouldPass)
		{
			FreeNumberList fn(100);
			uint32 n1 = fn.allocate();
			uint32 n2 = n1 + 1;
			Assert::IsTrue(fn.allocateAt(n2), L"allocateAt() for an unallocated number has failed");
			Assert::IsTrue(fn.deallocate(n1), L"Failed to deallocate a valid number");
			Assert::IsTrue(fn.deallocate(n2), L"Failed to deallocate a valid number");
		}

		TEST_METHOD(AllocateAtShouldFail)
		{
			FreeNumberList fn(100);
			uint32 n1 = fn.allocate();
			uint32 n2 = n1;
			Assert::IsFalse(fn.allocateAt(n2), L"allocateAt() should fail for preallocated number");
		}

		TEST_METHOD(AllocateAtThenAllocateChunk)
		{
			FreeNumberList fn(100);
			const uint32 n1 = 7;
			Assert::IsTrue(fn.allocateAt(n1), L"allocateAt() for an unallocated number has failed");
			const uint32 n2_count = 20;
			uint32 n2_begin = fn.allocateChunk(n2_count);
			Assert::AreNotEqual(n2_begin, 0u, L"allocateChunk() has failed");
			Assert::IsFalse(n2_begin <= n1 && n1 <= n2_begin + n2_count, L"Two allocations overlap");
		}

		TEST_METHOD(AllocateAtRepeat)
		{
			FreeNumberList fn(100);
			const uint32 n1 = 7;
			Assert::IsTrue(fn.allocateAt(n1), L"allocateAt() for an unallocated number has failed");
			Assert::IsTrue(fn.deallocate(n1), L"Failed to deallocate a valid number");
			Assert::IsTrue(fn.allocateAt(n1), L"allocateAt() for an unallocated number has failed");
			Assert::IsTrue(fn.deallocate(n1), L"Failed to deallocate a valid number");
		}
	};
}
