#pragma once

#include "rhi_forward.h"

/// <summary>
/// For sharing buffer resources between different GPU related APIs.
/// e.g., to create a buffer in DX12 and share it with CUDA.
/// See RenderDevice::createSharedHandle().
/// </summary>
class BufferSharedHandle
{
public:
	virtual ~BufferSharedHandle() = default;

	virtual void* getNativeHandle() = 0;

private:
	//
};
