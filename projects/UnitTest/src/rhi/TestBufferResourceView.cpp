#include "pch.h"
#include "CppUnitTest.h"
using namespace Microsoft::VisualStudio::CppUnitTestFramework;

#include "test_rhi_utils.h"
#include <set>

#include "rhi/render_command.h"
#include "rhi/dx12/d3d_device.h"
#include "rhi/vulkan/vk_device.h"
#include "render/util/volatile_descriptor.h"
#include "util/resource_finder.h"

namespace RHI
{
	template<ERenderDeviceRawAPI graphicsAPI>
	class TestBufferResourceViewBase
	{
	// Test methods
	protected:
		void EnsureUniqueDescriptorIndices()
		{
			// 1. Initialization

			RenderDevice* renderDevice = rhi_test::createHeadlessDevice(graphicsAPI);
			DescriptorHeap* cbvHeap = createDescriptorHeap(renderDevice, EDescriptorHeapType::CBV, 20);
			DescriptorHeap* srvHeap = createDescriptorHeap(renderDevice, EDescriptorHeapType::SRV, 20);
			DescriptorHeap* uavHeap = createDescriptorHeap(renderDevice, EDescriptorHeapType::UAV, 20);

			BufferCreateParams bufferParams{
				.sizeInBytes = 65536 * sizeof(uint32),
				.alignment   = 0,
				.accessFlags = EBufferAccessFlags::CBV | EBufferAccessFlags::SRV | EBufferAccessFlags::UAV,
			};
			Buffer* buffer1 = renderDevice->createBuffer(bufferParams);
			Assert::IsTrue(buffer1 != nullptr, L"Buffer is null");

			const uint32 kNumCBVs = 10, kNumSRVs = 10, kNumUAVs = 10;
			ConstantBufferView* CBVs[kNumUAVs];
			ShaderResourceView* SRVs[kNumUAVs];
			UnorderedAccessView* UAVs[kNumUAVs];

			for (uint32 i = 0; i < kNumCBVs; ++i)
			{
				if (i == 0) CBVs[i] = renderDevice->createCBV(buffer1, cbvHeap, (uint32)bufferParams.sizeInBytes, 0);
				else CBVs[i] = renderDevice->createCBV(buffer1, cbvHeap, 64, i * 256);
				Assert::IsTrue(CBVs[i] != nullptr, L"Failed to create CBV");
			}
			for (uint32 i = 0; i < kNumSRVs; ++i)
			{
				ShaderResourceViewDesc srvDesc{
					.format        = EPixelFormat::UNKNOWN,
					.viewDimension = ESRVDimension::Buffer,
					.buffer        = BufferSRVDesc{
						.firstElement        = (i == 0) ? 0 : (i * 4),
						.numElements         = (i == 0) ? 1024 : i,
						.structureByteStride = sizeof(uint32),
						.flags               = EBufferSRVFlags::None,
					},
				};
				SRVs[i] = renderDevice->createSRV(buffer1, srvHeap, srvDesc);
				Assert::IsTrue(SRVs[i] != nullptr, L"Failed to create SRV");
			}
			for (uint32 i = 0; i < kNumUAVs; ++i)
			{
				UnorderedAccessViewDesc uavDesc{
					.format        = EPixelFormat::UNKNOWN,
					.viewDimension = EUAVDimension::Buffer,
					.buffer        = BufferUAVDesc{
						.firstElement         = (i == 0) ? 0 : (i * 4),
						.numElements          = (i == 0) ? 1024 : i,
						.structureByteStride  = sizeof(uint32),
						.counterOffsetInBytes = 0,
						.flags                = EBufferUAVFlags::None,
					},
				};
				UAVs[i] = renderDevice->createUAV(buffer1, uavHeap, uavDesc);
				Assert::IsTrue(UAVs[i] != nullptr, L"Failed to create UAV");
			}

			// 2. Validation

			std::set<uint32> indices;

			indices.clear();
			for (uint32 i = 0; i < kNumCBVs; ++i)
			{
				uint32 descIndex = CBVs[i]->getDescriptorIndexInHeap();
				Assert::IsFalse(indices.contains(descIndex), L"CBV descriptor index is not unique");
				indices.insert(descIndex);
			}

			indices.clear();
			for (uint32 i = 0; i < kNumSRVs; ++i)
			{
				uint32 descIndex = SRVs[i]->getDescriptorIndexInHeap();
				Assert::IsFalse(indices.contains(descIndex), L"SRV descriptor index is not unique");
				indices.insert(descIndex);
			}

			indices.clear();
			for (uint32 i = 0; i < kNumUAVs; ++i)
			{
				uint32 descIndex = UAVs[i]->getDescriptorIndexInHeap();
				Assert::IsFalse(indices.contains(descIndex), L"UAV descriptor index is not unique");
				indices.insert(descIndex);
			}

			// 3. Cleanup

			for (uint32 i = 0; i < kNumCBVs; ++i) delete CBVs[i];
			for (uint32 i = 0; i < kNumSRVs; ++i) delete SRVs[i];
			for (uint32 i = 0; i < kNumUAVs; ++i) delete UAVs[i];
			delete cbvHeap;
			delete srvHeap;
			delete uavHeap;
			delete buffer1;

			renderDevice->destroy();
			delete renderDevice;
		}

		void EnsureConsecutiveDescriptorIndices()
		{
			// 1. Initialization

			RenderDevice* renderDevice = rhi_test::createHeadlessDevice(graphicsAPI);
			DescriptorHeap* srvHeap = createDescriptorHeap(renderDevice, EDescriptorHeapType::SRV, 20);
			DescriptorHeap* uavHeap = createDescriptorHeap(renderDevice, EDescriptorHeapType::UAV, 20);

			BufferCreateParams bufferParams{
				.sizeInBytes = 1024 * sizeof(uint32),
				.alignment   = 0,
				.accessFlags = EBufferAccessFlags::SRV | EBufferAccessFlags::UAV,
			};

			const uint32 kNumBuffers = 10;
			Buffer* buffers[kNumBuffers];
			for (uint32 i = 0; i < kNumBuffers; ++i)
			{
				buffers[i] = renderDevice->createBuffer(bufferParams);
				Assert::IsTrue(buffers[i] != nullptr, L"Failed to create a Buffer");
			}

			const ShaderResourceViewDesc invalidSrvDesc = { EPixelFormat::UNKNOWN, ESRVDimension::Unknown, {.buffer = {} } };
			const UnorderedAccessViewDesc invalidUavDesc = { EPixelFormat::UNKNOWN, EUAVDimension::Unknown, {.buffer = {} } };
			ShaderResourceViewDesc srvDescs[kNumBuffers] = { invalidSrvDesc, };
			UnorderedAccessViewDesc uavDescs[kNumBuffers] = { invalidUavDesc, };
			ShaderResourceView* SRVs[kNumBuffers];
			UnorderedAccessView* UAVs[kNumBuffers];

			for (uint32 i = 0; i < kNumBuffers; ++i)
			{
				srvDescs[i] = ShaderResourceViewDesc{
					.format        = EPixelFormat::UNKNOWN,
					.viewDimension = ESRVDimension::Buffer,
					.buffer        = BufferSRVDesc{
						.firstElement        = 0,
						.numElements         = 1024,
						.structureByteStride = sizeof(uint32),
						.flags               = EBufferSRVFlags::None,
					},
				};
			}
			for (uint32 i = 0; i < kNumBuffers; ++i)
			{
				uavDescs[i] = UnorderedAccessViewDesc{
					.format        = EPixelFormat::UNKNOWN,
					.viewDimension = EUAVDimension::Buffer,
					.buffer        = BufferUAVDesc{
						.firstElement         = 0,
						.numElements          = 1024,
						.structureByteStride  = sizeof(uint32),
						.counterOffsetInBytes = 0,
						.flags                = EBufferUAVFlags::None,
					},
				};
			}

			renderDevice->createSRVArray(kNumBuffers, SRVs, srvHeap, (GPUResource**)buffers, srvDescs);
			renderDevice->createUAVArray(kNumBuffers, UAVs, uavHeap, (GPUResource**)buffers, uavDescs);

			// 2. Validation

			uint32 firstIndex = SRVs[0]->getDescriptorIndexInHeap();
			for (uint32 i = 1; i < kNumBuffers; ++i)
			{
				uint32 descIndex = SRVs[i]->getDescriptorIndexInHeap();
				Assert::IsTrue(descIndex == firstIndex + i, L"SRV descriptor indices are not consecutive");
			}

			firstIndex = UAVs[0]->getDescriptorIndexInHeap();
			for (uint32 i = 0; i < kNumBuffers; ++i)
			{
				uint32 descIndex = UAVs[i]->getDescriptorIndexInHeap();
				Assert::IsTrue(descIndex == firstIndex + i, L"UAV descriptor indices are not consecutive");
			}

			// 3. Cleanup

			for (uint32 i = 0; i < kNumBuffers; ++i) delete SRVs[i];
			for (uint32 i = 0; i < kNumBuffers; ++i) delete UAVs[i];
			delete srvHeap;
			delete uavHeap;
			for (uint32 i = 0; i < kNumBuffers; ++i) delete buffers[i];

			renderDevice->destroy();
			delete renderDevice;
		}

	// Utils
	protected:
		DescriptorHeap* createDescriptorHeap(RenderDevice* device, EDescriptorHeapType type, uint32 numDescriptors)
		{
			DescriptorHeapDesc desc{
				.type           = type,
				.numDescriptors = numDescriptors,
				.flags          = EDescriptorHeapFlags::None,
				.nodeMask       = 0,
				.purpose        = EDescriptorHeapPurpose::Persistent,
			};
			return device->createDescriptorHeap(desc);
		}
	};

	TEST_CLASS(TestBufferResourceViewD3D12), TestBufferResourceViewBase<ERenderDeviceRawAPI::DirectX12>
	{
	public:
		TEST_METHOD(EnsureUniqueDescriptorIndices)
		{
			TestBufferResourceViewBase::EnsureUniqueDescriptorIndices();
		}
		TEST_METHOD(EnsureConsecutiveDescriptorIndices)
		{
			TestBufferResourceViewBase::EnsureConsecutiveDescriptorIndices();
		}
	};

	TEST_CLASS(TestBufferResourceViewVulkan), TestBufferResourceViewBase<ERenderDeviceRawAPI::Vulkan>
	{
	public:
		TEST_METHOD(EnsureUniqueDescriptorIndices)
		{
			TestBufferResourceViewBase::EnsureUniqueDescriptorIndices();
		}
		TEST_METHOD(EnsureConsecutiveDescriptorIndices)
		{
			TestBufferResourceViewBase::EnsureConsecutiveDescriptorIndices();
		}
	};
}
