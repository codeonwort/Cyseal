#include "render_device.h"
#include "gpu_resource_binding.h"
#include "descriptor_heap.h"
#include "swap_chain.h"

#include "denoiser_device.h"
#include "denoiser_device_oidn2.h"

RenderDevice* gRenderDevice = nullptr;

DEFINE_LOG_CATEGORY(LogDevice);

void RenderDevice::initialize(const RenderDeviceCreateParams& inCreateParams)
{
	createParams = inCreateParams;

	initializeDenoiserDevice();

	onInitialize(createParams);
}

void RenderDevice::destroy()
{
	onDestroy();

	denoiserDevice->destroy();
	delete denoiserDevice;
}

void RenderDevice::initializeDearImgui()
{
	imguiSRVHeap = createDescriptorHeap(
		DescriptorHeapDesc{
			.type           = EDescriptorHeapType::CBV_SRV_UAV,
			.numDescriptors = 1,
			.flags          = EDescriptorHeapFlags::ShaderVisible,
			.nodeMask       = 0,
			.purpose        = EDescriptorHeapPurpose::Volatile,
		}
	);
}

void RenderDevice::shutdownDearImgui()
{
	CHECK(imguiSRVHeap != nullptr);
	delete imguiSRVHeap;
	imguiSRVHeap = nullptr;
}

void RenderDevice::initializeDenoiserDevice()
{
	// #todo-oidn2: Select denoiser impl when I integrate OIDN3.
	denoiserDevice = new DenoiserDeviceOIDN2;
	denoiserDevice->create(this);
}

uint32 RenderDevice::maxFramesInFlight() const
{
	return getCreateParams().swapChainParams.bHeadless ? 1 : getSwapChain()->getBufferCount();
}
