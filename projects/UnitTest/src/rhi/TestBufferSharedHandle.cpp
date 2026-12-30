#include "pch.h"
#include "CppUnitTest.h"
using namespace Microsoft::VisualStudio::CppUnitTestFramework;

#include "test_rhi_utils.h"

#include "rhi/render_command.h"
#include "rhi/buffer.h"
#include "rhi/gpu_resource_shared_handle.h"
#include "rhi/dx12/d3d_device.h"
#include "rhi/vulkan/vk_device.h"
#include "render/util/volatile_descriptor.h"
#include "util/resource_finder.h"

namespace RHI
{
	template<ERenderDeviceRawAPI graphicsAPI>
	class TestBufferSharedHandleBase
	{
	// Test methods
	protected:
		void EnsureSharedHandle()
		{
			RenderDevice* renderDevice = rhi_test::createHeadlessDevice(graphicsAPI);

			BufferCreateParams bufferParams{
				.sizeInBytes = 1024 * sizeof(uint32),
				.alignment   = 0,
				.accessFlags = EBufferAccessFlags::SHARED,
			};
			if constexpr (graphicsAPI == ERenderDeviceRawAPI::Vulkan)
			{
				// EBufferAccessFlags::SHARED is not mapped to a flag in VkBufferUsageFlags,
				// and Vulkan complains about zero flag. Just set a random flag.
				// 
				// vkGetPhysicalDeviceExternalBufferProperties(): pExternalBufferInfo->usage is zero.
				// The Vulkan spec states: If the pNext chain does not include a VkBufferUsageFlags2CreateInfo structure,
				// usage must not be 0 (https://vulkan.lunarg.com/doc/view/1.4.321.1/windows/antora/spec/latest/chapters/capabilities.html#VUID-VkPhysicalDeviceExternalBufferInfo-None-09500)
				bufferParams.accessFlags |= EBufferAccessFlags::UAV;
			}

			Buffer* buffer1 = renderDevice->createBuffer(bufferParams);
			Assert::IsTrue(buffer1 != nullptr, L"Buffer is null");

			BufferSharedHandle* sharedHandle = renderDevice->createSharedHandle(buffer1);
			Assert::IsTrue(sharedHandle != nullptr, L"SharedHandle is null");

			// Cleanup
			delete sharedHandle;
			delete buffer1;

			renderDevice->destroy();
			delete renderDevice;
		}
	};

	TEST_CLASS(TestBufferSharedHandleD3D12), TestBufferSharedHandleBase<ERenderDeviceRawAPI::DirectX12>
	{
	public:
		TEST_METHOD(EnsureSharedHandle)
		{
			TestBufferSharedHandleBase::EnsureSharedHandle();
		}
	};

	TEST_CLASS(TestBufferSharedHandleVulkan), TestBufferSharedHandleBase<ERenderDeviceRawAPI::Vulkan>
	{
	public:
		TEST_METHOD(EnsureSharedHandle)
		{
			TestBufferSharedHandleBase::EnsureSharedHandle();
		}
	};
}
