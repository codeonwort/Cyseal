#pragma once

#include "denoiser_device.h"

#include "OpenImageDenoise/oidn.h"

class DenoiserDeviceOIDN2 : public IDenoiserDevice
{

public:
	void create(RenderDevice* inRenderDevice) override;
	void destroy() override;
	
	// Resize internal resources, if needed.
	virtual void recreateResources(uint32 inputWidth, uint32 inputHeight, uint32 outputWidth, uint32 outputHeight) override;

	IDenoiserDevice::OfflinePassOutput denoiseOffline(const IDenoiserDevice::OfflinePassInput& passInput) override;

	IDenoiserDevice::RealtimePassOutput denoiseRealtime(RenderCommandList* commandList, const IDenoiserDevice::RealtimePassInput& passInput) override;

	bool isOfflineDenoisingAvailable() const override;

	bool isRealtimeDenoisingAvailable() const override;

private:
	bool checkNoDeviceError();

	RenderDevice* renderDevice = nullptr;

	OIDNDevice oidnDevice = nullptr;
	OIDNDeviceType oidnDeviceType = (OIDNDeviceType)0;
	OIDNFilter oidnFilter = nullptr;

	uint32 width = 0;
	uint32 height = 0;
	size_t oidnBufferPixelByteStride = 0;
	size_t oidnBufferSize = 0;
	OIDNBuffer oidnColorBuffer = nullptr;
	OIDNBuffer oidnAlbedoBuffer = nullptr;
	OIDNBuffer oidnNormalBuffer = nullptr;
	OIDNBuffer oidnDenoisedBuffer = nullptr;

};
