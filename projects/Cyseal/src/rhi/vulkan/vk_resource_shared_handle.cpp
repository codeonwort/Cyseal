#include "vk_resource_shared_handle.h"
#include "core/platform.h"

#if PLATFORM_WINDOWS
#include <Windows.h>
#endif

VulkanBufferSharedHandle::~VulkanBufferSharedHandle()
{
#if PLATFORM_WINDOWS
	::CloseHandle((HANDLE)handle);
	handle = NULL;
#else
	#error Unhandled platform
#endif
}

void VulkanBufferSharedHandle::initialize(void* inHandle)
{
	handle = inHandle;
}
