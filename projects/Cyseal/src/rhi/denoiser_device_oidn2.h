#pragma once

#include "denoiser_device.h"

#include "OpenImageDenoise/oidn.h"

class DenoiserDeviceOIDN2 : public IDenoiserDevice
{

public:
	void create() override;
	void destroy() override;
	
	// Resize internal resources, if needed.
	virtual void recreateResources(uint32 inputWidth, uint32 inputHeight, uint32 outputWidth, uint32 outputHeight) override;

	bool isOfflineDenoisingAvailable() const override;

	IDenoiserDevice::OfflinePassOutput denoiseOffline(const IDenoiserDevice::OfflinePassInput& passInput) override;

private:
	bool checkNoDeviceError();

	OIDNDevice oidnDevice = nullptr;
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
