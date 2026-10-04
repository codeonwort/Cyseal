#include "pch.h"
#include "CppUnitTest.h"
using namespace Microsoft::VisualStudio::CppUnitTestFramework;

#include "core/matrix.h"

namespace UnitTest
{
	TEST_CLASS(TestMatrix)
	{
	public:
		TEST_METHOD(TestCopyFrom1)
		{
			const wchar_t msg[] = L"TestCopyFrom1 failed";

			Matrix A;
			for (int32 y = 0; y < 4; ++y)
			{
				for (int32 x = 0; x < 4; ++x)
				{
					A.m[y][x] = (((float)y + 0.12f) * 3.14f + ((float)x + 0.63f * 2.71f));
				}
			}

			Matrix B;
			B.copyFrom(A);

			bool same = true;
			for (int32 y = 0; y < 4; ++y)
			{
				for (int32 x = 0; x < 4; ++x)
				{
					if (A.m[y][x] != B.m[y][x])
					{
						same = false;
						break;
					}
				}
			}

			Assert::IsTrue(same, msg);
		}

		TEST_METHOD(TestCopyFrom2)
		{
			const wchar_t msg[] = L"TestCopyFrom2 failed";

			float A[4][4];
			for (int32 y = 0; y < 4; ++y)
			{
				for (int32 x = 0; x < 4; ++x)
				{
					A[y][x] = (((float)y + 0.12f) * 3.14f + ((float)x + 0.63f * 2.71f));
				}
			}

			Matrix B;
			B.copyFrom((float*)A);

			bool same = true;
			for (int32 y = 0; y < 4; ++y)
			{
				for (int32 x = 0; x < 4; ++x)
				{
					if (A[y][x] != B.m[y][x])
					{
						same = false;
						break;
					}
				}
			}

			Assert::IsTrue(same, msg);
		}
	};
}
