#include "denoiser_device_oidn2.h"
#include "rhi/buffer.h"
#include "rhi/gpu_resource_shared_handle.h"
#include "rhi/render_device.h"
#include "rhi/render_command.h"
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

void DenoiserDeviceOIDN2::create(RenderDevice* inRenderDevice)
{
	renderDevice = inRenderDevice;

	oidnDevice = oidnNewDevice(OIDN_DEVICE_TYPE_DEFAULT);
	oidnCommitDevice(oidnDevice);

	if (checkNoDeviceError())
	{
		// Device info
		oidnDeviceType = (OIDNDeviceType)oidnGetDeviceInt(oidnDevice, "type");
		std::wstring deviceTypeStr = getOIDNDeviceTypeString(oidnDeviceType);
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

IDenoiserDevice::RealtimePassOutput DenoiserDeviceOIDN2::denoiseRealtime(RenderCommandList* commandList, const IDenoiserDevice::RealtimePassInput& passInput)
{
	if (!isRealtimeDenoisingAvailable())
	{
		return RealtimePassOutput::invalidOutput();
	}

	// Does not support different input/output resolutions.
	if (passInput.inputWidth != passInput.outputWidth || passInput.inputHeight != passInput.outputHeight)
	{
		CYLOG(LogOIDN2, Error, L"Input size (%d, %d) is different than output size (%d, %d).",
			passInput.inputWidth, passInput.inputHeight, passInput.outputWidth, passInput.outputHeight);
		return RealtimePassOutput::invalidOutput();
	}

	// Currently does not support render resolution scale.
	if (width != passInput.inputWidth || height != passInput.inputHeight)
	{
		CYLOG(LogOIDN2, Error, L"Input size (%d, %d) is different than internal resource size (%d, %d).",
			passInput.inputWidth, passInput.inputHeight, width, height);
		return RealtimePassOutput::invalidOutput();
	}

#if PLATFORM_WINDOWS
	BufferSharedHandle* noisyHandle = renderDevice->createSharedHandle(passInput.noisyImage);
	BufferSharedHandle* albedoHandle = renderDevice->createSharedHandle(passInput.albedoImage);
	BufferSharedHandle* normalHandle = renderDevice->createSharedHandle(passInput.normalImage);
	BufferSharedHandle* resultHandle = renderDevice->createSharedHandle(passInput.outResultImage);

	OIDNExternalMemoryTypeFlags memoryFlags = OIDN_EXTERNAL_MEMORY_TYPE_FLAG_OPAQUE_WIN32;
	OIDNBuffer oidnColorBufferRework = oidnNewSharedBufferFromWin32Handle(oidnDevice, memoryFlags, noisyHandle->getNativeHandle(), nullptr, passInput.noisyImage->getCreateParams().sizeInBytes);
	OIDNBuffer oidnAlbedoBufferRework = oidnNewSharedBufferFromWin32Handle(oidnDevice, memoryFlags, albedoHandle->getNativeHandle(), nullptr, passInput.albedoImage->getCreateParams().sizeInBytes);
	OIDNBuffer oidnNormalBufferRework = oidnNewSharedBufferFromWin32Handle(oidnDevice, memoryFlags, normalHandle->getNativeHandle(), nullptr, passInput.normalImage->getCreateParams().sizeInBytes);
	OIDNBuffer oidnResultBufferRework = oidnNewSharedBufferFromWin32Handle(oidnDevice, memoryFlags, resultHandle->getNativeHandle(), nullptr, passInput.outResultImage->getCreateParams().sizeInBytes);

	// #wip: OIDN Semaphore? From Intel doc:
	//     When importing from a Win32 handle (oidnNewSharedSemaphoreFromWin32Handle),
	//     ownership of the handle is not transferred to Open Image Denoise. The
	//     application retains ownership and must release the handle using the appropriate
	//     system call (e.g., CloseHandle for NT handle types) once it is
	//     no longer needed. Because NT handles hold their own reference to the underlying
	//     semaphore, the handle may be closed any time after a successful
	//     import. Global share (KMT) handles, however, do not hold such a reference,
	//     so the imported semaphore must be released before the underlying
	//     semaphore is destroyed.
	//OIDNExternalSemaphoreTypeFlags semaphoreFlags = OIDN_EXTERNAL_SEMAPHORE_TYPE_FLAG_OPAQUE_WIN32;
	//OIDNSemaphore noisySem = oidnNewSharedSemaphoreFromWin32Handle(oidnDevice, semaphoreFlags, noisyHandle->getNativeHandle(), nullptr);
	//OIDNSemaphore albedoSem = oidnNewSharedSemaphoreFromWin32Handle(oidnDevice, semaphoreFlags, albedoHandle->getNativeHandle(), nullptr);
	//OIDNSemaphore normalSem = oidnNewSharedSemaphoreFromWin32Handle(oidnDevice, semaphoreFlags, normalHandle->getNativeHandle(), nullptr);
	//OIDNSemaphore resultSem = oidnNewSharedSemaphoreFromWin32Handle(oidnDevice, semaphoreFlags, resultHandle->getNativeHandle(), nullptr);
#else
	#error Unhandled platform
#endif

	oidnSetFilterImage(oidnFilter, "color", oidnColorBufferRework, OIDN_FORMAT_FLOAT3, width, height, 0, oidnBufferPixelByteStride, 0);
	oidnSetFilterImage(oidnFilter, "albedo", oidnAlbedoBufferRework, OIDN_FORMAT_FLOAT3, width, height, 0, oidnBufferPixelByteStride, 0);
	oidnSetFilterImage(oidnFilter, "normal", oidnNormalBufferRework, OIDN_FORMAT_FLOAT3, width, height, 0, oidnBufferPixelByteStride, 0);
	oidnSetFilterImage(oidnFilter, "output", oidnResultBufferRework, OIDN_FORMAT_FLOAT3, width, height, 0, oidnBufferPixelByteStride, 0);

	oidnCommitFilter(oidnFilter);
	oidnExecuteFilter(oidnFilter);

	// #wip: Flush OIDN after denoising. Let's try async.
	oidnSyncDevice(oidnDevice);

	oidnReleaseBuffer(oidnColorBufferRework);
	oidnReleaseBuffer(oidnAlbedoBufferRework);
	oidnReleaseBuffer(oidnNormalBufferRework);
	oidnReleaseBuffer(oidnResultBufferRework);

	//oidnReleaseSemaphore(noisySem);
	//oidnReleaseSemaphore(albedoSem);
	//oidnReleaseSemaphore(normalSem);
	//oidnReleaseSemaphore(resultSem);

	commandList->enqueueDeferredDealloc(noisyHandle);
	commandList->enqueueDeferredDealloc(albedoHandle);
	commandList->enqueueDeferredDealloc(normalHandle);
	commandList->enqueueDeferredDealloc(resultHandle);

	return IDenoiserDevice::RealtimePassOutput{
		.bIsValid = true,
	};;
}

bool DenoiserDeviceOIDN2::isOfflineDenoisingAvailable() const
{
	return oidnDevice != nullptr;
}

bool DenoiserDeviceOIDN2::isRealtimeDenoisingAvailable() const
{
	return oidnDevice != nullptr && oidnDeviceType != OIDN_DEVICE_TYPE_CPU;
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
