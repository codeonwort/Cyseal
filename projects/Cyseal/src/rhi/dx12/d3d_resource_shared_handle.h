#pragma once

#include "rhi/gpu_resource_shared_handle.h"

class D3DBufferSharedHandle : public BufferSharedHandle
{
public:
	D3DBufferSharedHandle() {}

	~D3DBufferSharedHandle();

	virtual void* getNativeHandle() override { return handle; }

	/// The argument should be a WIN32 HANDLE.
	void initialize(void* inHandle);

private:
	void* handle = nullptr;
};
