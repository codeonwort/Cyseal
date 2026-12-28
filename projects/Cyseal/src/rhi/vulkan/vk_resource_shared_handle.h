#include "rhi/gpu_resource_shared_handle.h"

class VulkanBufferSharedHandle : public BufferSharedHandle
{
public:
	VulkanBufferSharedHandle() {}

	~VulkanBufferSharedHandle();

	void initialize(void* inHandle);

private:
	void* handle = nullptr;
};
