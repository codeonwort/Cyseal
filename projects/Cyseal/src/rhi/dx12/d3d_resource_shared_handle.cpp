#include "d3d_resource_shared_handle.h"
#include <Windows.h>

D3DBufferSharedHandle::~D3DBufferSharedHandle()
{
	::CloseHandle((HANDLE)handle);
	handle = NULL;
}

void D3DBufferSharedHandle::initialize(void* inHandle)
{
	handle = inHandle;
}
