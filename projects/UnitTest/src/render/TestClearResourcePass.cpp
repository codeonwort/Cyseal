#include "pch.h"
#include "CppUnitTest.h"
using namespace Microsoft::VisualStudio::CppUnitTestFramework;

#include "../rhi/test_rhi_utils.h"

#include "rhi/render_command.h"
#include "rhi/buffer.h"
#include "rhi/dx12/d3d_device.h"
#include "rhi/vulkan/vk_device.h"

#include "render/util/clear_resource_pass.h"
#include "util/resource_finder.h"

namespace RHI
{
	template<ERenderDeviceRawAPI graphicsAPI>
	class TestClearResourcePassBase
	{
	protected:
		void ClearBuffer()
		{
			// 1. Initialization

			ResourceFinder::get().addBaseDirectory(L"../../shaders/");

			RenderDevice* renderDevice = rhi_test::createHeadlessDevice(graphicsAPI);
			auto commandList = renderDevice->getCommandList(0);
			auto commandAllocator = renderDevice->getCommandAllocator(0);
			auto commandQueue = renderDevice->getCommandQueue();
			SwapChain* nullSwapChain = nullptr;

			auto beginRendering = [&]() {
				commandList->reset(commandAllocator);
			};
			auto finishRendering = [&]() {
				commandList->close();
				commandAllocator->markValid();
				commandQueue->executeCommandList(commandList, nullSwapChain);
				renderDevice->flushCommandQueue();
			};

			DescriptorHeapDesc heapDesc{
				.type           = EDescriptorHeapType::UAV,
				.numDescriptors = 20,
				.flags          = EDescriptorHeapFlags::None,
				.nodeMask       = 0,
				.purpose        = EDescriptorHeapPurpose::Persistent,
			};
			DescriptorHeap* uavHeap = renderDevice->createDescriptorHeap(heapDesc);

			BufferCreateParams bufferParams{
				.sizeInBytes = 1024 * sizeof(float),
				.alignment   = 0,
				.accessFlags = EBufferAccessFlags::UAV | EBufferAccessFlags::CPU_READBACK,
			};
			Buffer* buffer1 = renderDevice->createBuffer(bufferParams);
			Assert::IsTrue(buffer1 != nullptr, L"Buffer is null");

			const uint32 kStride1 = 4 * sizeof(float);
			UnorderedAccessViewDesc uavDesc1{
				.format        = EPixelFormat::UNKNOWN,
				.viewDimension = EUAVDimension::Buffer,
				.buffer        = BufferUAVDesc{
					.firstElement         = 0,
					.numElements          = (uint32)(bufferParams.sizeInBytes / kStride1),
					.structureByteStride  = kStride1,
					.counterOffsetInBytes = 0,
					.flags                = EBufferUAVFlags::None,
				},
			};
			UnorderedAccessView* uav1 = renderDevice->createUAV(buffer1, uavHeap, uavDesc1);

			const uint32 kStride2 = 2 * sizeof(uint32);
			UnorderedAccessViewDesc uavDesc2{
				.format        = EPixelFormat::UNKNOWN,
				.viewDimension = EUAVDimension::Buffer,
				.buffer        = BufferUAVDesc{
					.firstElement         = 0,
					.numElements          = (uint32)(bufferParams.sizeInBytes / kStride2),
					.structureByteStride  = kStride2,
					.counterOffsetInBytes = 0,
					.flags                = EBufferUAVFlags::None,
				},
			};
			UnorderedAccessView* uav2 = renderDevice->createUAV(buffer1, uavHeap, uavDesc2);

			const uint32 kStride3 = 1 * sizeof(int32);
			UnorderedAccessViewDesc uavDesc3{
				.format        = EPixelFormat::UNKNOWN,
				.viewDimension = EUAVDimension::Buffer,
				.buffer        = BufferUAVDesc{
					.firstElement         = 0,
					.numElements          = (uint32)(bufferParams.sizeInBytes / kStride3),
					.structureByteStride  = kStride3,
					.counterOffsetInBytes = 0,
					.flags                = EBufferUAVFlags::None,
				},
			};
			UnorderedAccessView* uav3 = renderDevice->createUAV(buffer1, uavHeap, uavDesc3);

			ClearResourcePass* clearPass = new ClearResourcePass;
			clearPass->initialize(renderDevice);

			// 2. Validation

			{
				beginRendering();
				FrameInfo frameInfo{ 0, 0 };
				clearPass->resetPerFrameResources(frameInfo);
				clearPass->enqueueClear(buffer1, uav1, ClearResourcePass::float4ClearValue(1.0f, 2.0f, 3.0f, 4.0f));
				clearPass->executeClears(commandList, frameInfo);
				finishRendering();

				beginRendering();
				auto request = buffer1->requestReadback(commandList, 0, Buffer::READBACK_SIZE_ALL);
				CHECK(request != nullptr);
				finishRendering();

				Assert::IsTrue(request->bAvailable);
				Assert::IsTrue(request->readbackSize == bufferParams.sizeInBytes);
				uint32 numFailed = 0;
				vec4* readbackData = reinterpret_cast<vec4*>(request->readbackData);
				for (size_t i = 0; i < uavDesc1.buffer.numElements; ++i)
				{
					if (readbackData[i] != vec4(1.0f, 2.0f, 3.0f, 4.0f)) numFailed += 1;
				}
				Assert::AreEqual(0u, numFailed);
			}
			{
				beginRendering();
				FrameInfo frameInfo{ 0, 0 };
				clearPass->resetPerFrameResources(frameInfo);
				clearPass->enqueueClear(buffer1, uav2, ClearResourcePass::uint2ClearValue(42, 37));
				clearPass->executeClears(commandList, frameInfo);
				finishRendering();

				beginRendering();
				auto request = buffer1->requestReadback(commandList, 0, Buffer::READBACK_SIZE_ALL);
				CHECK(request != nullptr);
				finishRendering();

				Assert::IsTrue(request->bAvailable);
				Assert::IsTrue(request->readbackSize == bufferParams.sizeInBytes);
				uint32 numFailed = 0;
				uint32* readbackData = reinterpret_cast<uint32*>(request->readbackData);
				for (size_t i = 0; i < uavDesc2.buffer.numElements; i += 2)
				{
					if (readbackData[i * 2 + 0] != 42 || readbackData[i * 2 + 1] != 37) numFailed += 1;
				}
				Assert::AreEqual(0u, numFailed);
			}
			{
				beginRendering();
				FrameInfo frameInfo{ 0, 0 };
				clearPass->resetPerFrameResources(frameInfo);
				clearPass->enqueueClear(buffer1, uav3, ClearResourcePass::int1ClearValue(-159));
				clearPass->executeClears(commandList, frameInfo);
				finishRendering();

				beginRendering();
				auto request = buffer1->requestReadback(commandList, 0, Buffer::READBACK_SIZE_ALL);
				CHECK(request != nullptr);
				finishRendering();

				Assert::IsTrue(request->bAvailable);
				Assert::IsTrue(request->readbackSize == bufferParams.sizeInBytes);
				uint32 numFailed = 0;
				int32* readbackData = reinterpret_cast<int32*>(request->readbackData);
				for (size_t i = 0; i < uavDesc3.buffer.numElements; i += 1)
				{
					if (readbackData[i] != -159) numFailed += 1;
				}
				Assert::AreEqual(0u, numFailed);
			}

			// 3. Cleanup

			delete uav1;
			delete buffer1;
			delete clearPass;
			renderDevice->destroy();
			delete renderDevice;
		}
	};

	TEST_CLASS(TestClearResourcePassD3D12), TestClearResourcePassBase<ERenderDeviceRawAPI::DirectX12>
	{
	public:
		TEST_METHOD(ClearBuffer)
		{
			TestClearResourcePassBase::ClearBuffer();
		}
	};

	TEST_CLASS(TestClearResourcePassVulkan), TestClearResourcePassBase<ERenderDeviceRawAPI::Vulkan>
	{
	public:
		TEST_METHOD(ClearBuffer)
		{
			TestClearResourcePassBase::ClearBuffer();
		}
	};
}
