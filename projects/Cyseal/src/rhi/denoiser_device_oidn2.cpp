#include "denoiser_device_oidn2.h"
#include "rhi/texture.h"
#include "core/platform.h"
#include "util/logging.h"

// #todo-oidn: Note about GPU version
// - To create shared buffers between RHI and OIDN, we need to know which OS and graphics API are used.
//   DenoiserDevice will need to be subclassed for each RHI backend.
// - GPU version will still require command lists to be flushed, so I see no benefit here.
//   Maybe I'll need to read the source code of OIDN and convert the denoising kernel to compute shader.

#if PLATFORM_WINDOWS
	// #todo-oidn: oidn is not Windows-only but I'm downloading Windows pre-built binaries.
	#pragma comment(lib, "OpenImageDenoise.lib")
#else
	#error Not supported yet
#endif

DEFINE_LOG_CATEGORY_STATIC(LogOIDN2);

static std::wstring getOIDNDeviceTypeString(OIDNDeviceType type)
{
	switch (type)
	{
		case OIDN_DEVICE_TYPE_DEFAULT : return L"Default";
		case OIDN_DEVICE_TYPE_CPU     : return L"CPU";
		case OIDN_DEVICE_TYPE_SYCL    : return L"SYCL";
		case OIDN_DEVICE_TYPE_CUDA    : return L"CUDA";
		case OIDN_DEVICE_TYPE_HIP     : return L"HIP";
		case OIDN_DEVICE_TYPE_METAL   : return L"METAL";
		default                       : return L"<unknown>";
	}
}

void DenoiserDeviceOIDN2::create()
{
	oidnDevice = oidnNewDevice(OIDN_DEVICE_TYPE_DEFAULT);
	oidnCommitDevice(oidnDevice);

	if (checkNoDeviceError())
	{
		// Device info
		int32 deviceType = oidnGetDeviceInt(oidnDevice, "type");
		std::wstring deviceTypeStr = getOIDNDeviceTypeString((OIDNDeviceType)deviceType);
		int32 majorVer = oidnGetDeviceInt(oidnDevice, "versionMajor");
		int32 minorVer = oidnGetDeviceInt(oidnDevice, "versionMinor");
		int32 patchVer = oidnGetDeviceInt(oidnDevice, "versionPatch");

		CYLOG(LogOIDN2, Log, TEXT("Intel OpenImageDenoise type=%s ver=%d.%d.%d"),
			deviceTypeStr.c_str(), majorVer, minorVer, patchVer);

		// OIDNFilter
		oidnFilter = oidnNewFilter(oidnDevice, "RT");
		oidnSetFilterBool(oidnFilter, "hdr", true);
	}
	else
	{
		destroy();
	}
}

void DenoiserDeviceOIDN2::destroy()
{
	oidnReleaseFilter(oidnFilter);
	if (oidnColorBuffer != nullptr) oidnReleaseBuffer(oidnColorBuffer);
	if (oidnAlbedoBuffer != nullptr) oidnReleaseBuffer(oidnAlbedoBuffer);
	if (oidnNormalBuffer != nullptr) oidnReleaseBuffer(oidnNormalBuffer);
	if (oidnDenoisedBuffer != nullptr) oidnReleaseBuffer(oidnDenoisedBuffer);
	oidnFilter = nullptr;
	oidnColorBuffer = nullptr;
	oidnAlbedoBuffer = nullptr;
	oidnNormalBuffer = nullptr;
	oidnDenoisedBuffer = nullptr;
	oidnDevice = nullptr;
}

void DenoiserDeviceOIDN2::recreateResources(uint32 inputWidth, uint32 inputHeight, uint32 outputWidth, uint32 outputHeight)
{
	CHECK(inputWidth == outputWidth && inputHeight == outputHeight);

	if (width == inputWidth && height == inputHeight)
	{
		return;
	}
	width = inputWidth;
	height = inputHeight;

	if (oidnColorBuffer != nullptr) oidnReleaseBuffer(oidnColorBuffer);
	if (oidnAlbedoBuffer != nullptr) oidnReleaseBuffer(oidnAlbedoBuffer);
	if (oidnNormalBuffer != nullptr) oidnReleaseBuffer(oidnNormalBuffer);
	if (oidnDenoisedBuffer != nullptr) oidnReleaseBuffer(oidnDenoisedBuffer);

	oidnBufferPixelByteStride = 4 * sizeof(float);
	oidnBufferSize = width * height * oidnBufferPixelByteStride;

	oidnColorBuffer = oidnNewBufferWithStorage(oidnDevice, oidnBufferSize, OIDN_STORAGE_DEVICE);
	oidnAlbedoBuffer = oidnNewBufferWithStorage(oidnDevice, oidnBufferSize, OIDN_STORAGE_DEVICE);
	oidnNormalBuffer = oidnNewBufferWithStorage(oidnDevice, oidnBufferSize, OIDN_STORAGE_DEVICE);
	oidnDenoisedBuffer = oidnNewBufferWithStorage(oidnDevice, oidnBufferSize, OIDN_STORAGE_DEVICE);
	checkNoDeviceError();
}

IDenoiserDevice::OfflinePassOutput DenoiserDeviceOIDN2::denoiseOffline(const IDenoiserDevice::OfflinePassInput& passInput)
{
	if (!isOfflineDenoisingAvailable())
	{
		return OfflinePassOutput::invalidOutput();
	}

	// Does not support different input/output resolutions.
	if (passInput.inputWidth != passInput.outputWidth || passInput.inputHeight != passInput.outputHeight)
	{
		CYLOG(LogOIDN2, Error, L"Input size (%d, %d) is different than output size (%d, %d).",
			passInput.inputWidth, passInput.inputHeight, passInput.outputWidth, passInput.outputHeight);
		return OfflinePassOutput::invalidOutput();
	}

	// Currently does not support render resolution scale.
	if (width != passInput.inputWidth || height != passInput.inputHeight)
	{
		CYLOG(LogOIDN2, Error, L"Input size (%d, %d) is different than internal resource size (%d, %d).",
			passInput.inputWidth, passInput.inputHeight, width, height);
		return OfflinePassOutput::invalidOutput();
	}

	oidnWriteBuffer(oidnColorBuffer, 0, oidnBufferSize, passInput.noisyImage);
	oidnWriteBuffer(oidnAlbedoBuffer, 0, oidnBufferSize, passInput.albedoImage);
	oidnWriteBuffer(oidnNormalBuffer, 0, oidnBufferSize, passInput.normalImage);

	CHECK(checkNoDeviceError());

	oidnSetFilterImage(oidnFilter, "color", oidnColorBuffer, OIDN_FORMAT_FLOAT3, width, height, 0, oidnBufferPixelByteStride, 0);
	oidnSetFilterImage(oidnFilter, "albedo", oidnAlbedoBuffer, OIDN_FORMAT_FLOAT3, width, height, 0, oidnBufferPixelByteStride, 0);
	oidnSetFilterImage(oidnFilter, "normal", oidnNormalBuffer, OIDN_FORMAT_FLOAT3, width, height, 0, oidnBufferPixelByteStride, 0);
	oidnSetFilterImage(oidnFilter, "output", oidnDenoisedBuffer, OIDN_FORMAT_FLOAT3, width, height, 0, oidnBufferPixelByteStride, 0);
	
	oidnCommitFilter(oidnFilter);
	oidnExecuteFilter(oidnFilter);

	CHECK(checkNoDeviceError());

	OfflinePassOutput output{ true };
	output.resultImage.resize(oidnBufferSize);
	oidnReadBuffer(oidnDenoisedBuffer, 0, oidnBufferSize, output.resultImage.data());

	return output;
}

bool DenoiserDeviceOIDN2::isOfflineDenoisingAvailable() const
{
	return oidnDevice != nullptr;
}

bool DenoiserDeviceOIDN2::checkNoDeviceError()
{
	const char* oidnErr;
	if (oidnGetDeviceError(oidnDevice, &oidnErr) != OIDN_ERROR_NONE)
	{
		CYLOG(LogOIDN2, Error, L"oidn error: %S", oidnErr);
		return false;
	}
	return true;
}
