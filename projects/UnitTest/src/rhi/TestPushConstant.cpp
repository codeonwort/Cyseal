#include "pch.h"
#include "CppUnitTest.h"
using namespace Microsoft::VisualStudio::CppUnitTestFramework;

#include "test_rhi_utils.h"
#include "rhi/render_command.h"
#include "rhi/buffer.h"
#include "rhi/dx12/d3d_device.h"
#include "rhi/vulkan/vk_device.h"
#include "render/util/volatile_descriptor.h"
#include "util/resource_finder.h"

#define TEST_SHADERS_DIR L"../../projects/UnitTest/src/rhi/"

namespace RHI
{
	template<ERenderDeviceRawAPI graphicsAPI>
	class TestPushConstantBase
	{
	protected:
		void UploadComputePushConstant()
		{
			ResourceFinder::get().addBaseDirectory(TEST_SHADERS_DIR);

			RenderDevice* renderDevice = rhi_test::createHeadlessDevice(graphicsAPI);

			DescriptorHeap* uavHeap = renderDevice->createDescriptorHeap(DescriptorHeapDesc{
				.type           = EDescriptorHeapType::UAV,
				.numDescriptors = 10,
				.flags          = EDescriptorHeapFlags::None,
				.nodeMask       = 0,
				.purpose        = EDescriptorHeapPurpose::Persistent,
			});

			BufferCreateParams bufferParams{
				.sizeInBytes = sizeof(uint32) * 16,
				.alignment   = 0,
				.accessFlags = EBufferAccessFlags::CPU_READBACK | EBufferAccessFlags::UAV,
			};
			Buffer* buffer = renderDevice->createBuffer(bufferParams);

			UnorderedAccessViewDesc uavDesc{
				.format        = EPixelFormat::UNKNOWN,
				.viewDimension = EUAVDimension::Buffer,
				.buffer        = BufferUAVDesc{
					.firstElement         = 0,
					.numElements          = 16,
					.structureByteStride  = sizeof(uint32),
					.counterOffsetInBytes = 0,
					.flags                = EBufferUAVFlags::None,
				},
			};
			UnorderedAccessView* bufferUAV = renderDevice->createUAV(buffer, uavHeap, uavDesc);

			ShaderStage* cs = renderDevice->createShader(EShaderStage::COMPUTE_SHADER, "TestCS");
			cs->declarePushConstants({ {"pushConstants", 4} });
			cs->loadFromFile(L"TestPushConstant_compute.hlsl", "mainCS");
			ComputePipelineDesc pipelineDesc{ .cs = cs, .nodeMask = 0 };
			ComputePipelineState* pipeline = renderDevice->createComputePipelineState(pipelineDesc);
			delete cs;

			VolatileDescriptorHelper passDescriptor;
			passDescriptor.initialize(renderDevice, L"TestPushConstant", 1, 0);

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

			beginRendering();
			{
				BufferBarrierAuto bufferBarrier{ EBarrierSync::COMPUTE_SHADING, EBarrierAccess::UNORDERED_ACCESS, buffer };
				commandList->barrierAuto(1, &bufferBarrier, 0, nullptr, 0, nullptr);

				ShaderParameterTable SPT{};
				SPT.pushConstants("pushConstants", { 0, 11, 22, 33 });
				SPT.rwStructuredBuffer("rwBuffer", bufferUAV);

				DescriptorHeap* volatileHeap = passDescriptor.resizeDescriptorHeap(0, SPT.totalDescriptors());

				// Set buffer[0..2] = [11, 22, 33]
				commandList->setComputePipelineState(pipeline);
				commandList->bindComputeShaderParameters(pipeline, &SPT, volatileHeap);
				commandList->dispatchCompute(1, 1, 1);

				// Set buffer[3..5] = [44, 55, 66]
				SPT.pushConstants("pushConstants", { 3, 44, 55, 66 });
				commandList->updateComputeRootConstants(pipeline, &SPT);
				commandList->dispatchCompute(1, 1, 1);

				// Set buffer[6..8] = [44, 55, 66]
				// (only touches pushConstants.param0, so param1, param2, param3 should remain same)
				SPT.pushConstant("pushConstants", 6);
				commandList->updateComputeRootConstants(pipeline, &SPT);
				commandList->dispatchCompute(1, 1, 1);

				// Touches buffer[8] twice so put a barrier.
				GlobalBarrier globalBarrier{
					EBarrierSync::COMPUTE_SHADING, EBarrierSync::COMPUTE_SHADING,
					EBarrierAccess::UNORDERED_ACCESS, EBarrierAccess::UNORDERED_ACCESS,
				};
				commandList->barrier(0, nullptr, 0, nullptr, 1, &globalBarrier);

				// Set buffer[8] = 99
				SPT.pushConstant("pushConstants", 99, 3 /* offset */);
				commandList->updateComputeRootConstants(pipeline, &SPT);
				commandList->dispatchCompute(1, 1, 1);
			}
			finishRendering();

			beginRendering();
			auto request = buffer->requestReadback(commandList, 0, Buffer::READBACK_SIZE_ALL);
			Assert::IsTrue(request != nullptr, L"Failed to request readback");
			finishRendering();

			Assert::IsTrue(request->bAvailable);
			uint32* readbackData = reinterpret_cast<uint32*>(request->readbackData);
			Assert::IsTrue(readbackData[0] == 11);
			Assert::IsTrue(readbackData[1] == 22);
			Assert::IsTrue(readbackData[2] == 33);
			Assert::IsTrue(readbackData[3] == 44);
			Assert::IsTrue(readbackData[4] == 55);
			Assert::IsTrue(readbackData[5] == 66);
			Assert::IsTrue(readbackData[6] == 44);
			Assert::IsTrue(readbackData[7] == 55);
			Assert::IsTrue(readbackData[8] == 99);
			request.reset();

			// Cleanup
			passDescriptor.destroy();
			delete pipeline;
			delete bufferUAV;
			delete buffer;
			delete uavHeap;
			renderDevice->destroy();
			delete renderDevice;
		}
	};

	TEST_CLASS(TestPushConstantD3D12), TestPushConstantBase<ERenderDeviceRawAPI::DirectX12>
	{
	public:
		TEST_METHOD(UploadComputePushConstant)
		{
			TestPushConstantBase::UploadComputePushConstant();
		}
	};

	TEST_CLASS(TestPushConstantVulkan), TestPushConstantBase<ERenderDeviceRawAPI::Vulkan>
	{
	public:
		TEST_METHOD(UploadComputePushConstant)
		{
			TestPushConstantBase::UploadComputePushConstant();
		}
	};
}
