#include "rhi/gpu_resource_shared_handle.h"

class VulkanBufferSharedHandle : public BufferSharedHandle
{
public:
	VulkanBufferSharedHandle() {}

	~VulkanBufferSharedHandle();

	virtual void* getNativeHandle() override { return handle; }

	void initialize(void* inHandle);

private:
	void* handle = nullptr;
};
