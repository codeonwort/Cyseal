#pragma once

#if COMPILE_BACKEND_VULKAN

#include "rhi/buffer.h"
#include "core/smart_pointer.h"

#define VK_NO_PROTOTYPES
#include <vulkan/vulkan_core.h>

class VulkanDevice;

// Generic wrapper of GPU buffer.
class VulkanBuffer : public Buffer
{
public:
	VulkanBuffer(VulkanDevice* inDevice) : device(inDevice) {}
	virtual ~VulkanBuffer();

	virtual void writeToGPU(RenderCommandList* commandList, uint32 numUploads, Buffer::UploadDesc* uploadDescs) override;
	virtual SharedPtr<ReadbackHandle> requestReadback(RenderCommandList* commandList, uint64 offset, uint64 size) override;

	virtual void* getRawResource() const { return vkBuffer; }
	virtual void setDebugName(const wchar_t* inDebugName) override;

	void internal_finalizeReadbackBuffer();
	inline VkDeviceMemory internal_getVkDeviceMemory() const { return vkBufferMemory; }

protected:
	virtual void onInitialize() override;

private:
	VulkanDevice* device = nullptr;
	VkDeviceMemory vkBufferMemory = VK_NULL_HANDLE;
	VkBuffer vkBuffer = VK_NULL_HANDLE;

	VkDeviceMemory vkUploadMemory = VK_NULL_HANDLE;
	VkBuffer vkUploadBuffer = VK_NULL_HANDLE;

	VkDeviceMemory vkReadbackMemory = VK_NULL_HANDLE;
	VkBuffer vkReadbackBuffer = VK_NULL_HANDLE;
	WeakPtr<Buffer::ReadbackHandle> readbackHandle;
};

// Specialized wrapper for vertex buffer.
class VulkanVertexBuffer : public VertexBuffer
{
public:
	VulkanVertexBuffer(VulkanDevice* inDevice) : device(inDevice) {}
	~VulkanVertexBuffer();

	//~ BEGIN GPUResource interface
	virtual void* getRawResource() const override { return getVkBuffer(); }
	//~ END GPUResource interface

	//~ BEGIN VertexBuffer interface
	virtual void initialize(uint32 sizeInBytes, EBufferAccessFlags usageFlags) override;
	virtual void initializeWithinPool(VertexBufferPool* pool, uint64 offsetInPool, uint32 sizeInBytes) override;
	virtual void updateData(RenderCommandList* commandList, void* data, uint32 strideInBytes) override;
	virtual uint32 getVertexCount() const override { return vertexCount; };
	virtual uint64 getBufferOffsetInBytes() const override { return offsetInParentBuffer; }
	virtual uint32 getBufferSizeInBytes() const { return (uint32)bufferSize; }
	virtual uint32 getBufferStrideInBytes() const { return bufferStride; }
	// #todo-vk: internal_getGPUVirtualAddress()
	virtual uint64 internal_getGPUVirtualAddress() const override { CHECK_NO_ENTRY(); return 0; }
	//~ END VertexBuffer interface

	VkBuffer getVkBuffer() const;

private:
	VulkanDevice* device = nullptr;
	// internalBuffer is created only if current VulkanVertexBuffer is an independent buffer.
	// If current VulkanVertexBuffer was suballocated from a VertexBufferPool, internalBuffer is null.
	VulkanBuffer* internalBuffer = nullptr;

	uint32 vertexCount = 0;
	uint64 bufferSize = 0;
	uint32 bufferStride = 0;
	uint64 offsetInParentBuffer = 0;
};

// Specialized wrapper for index buffer.
class VulkanIndexBuffer : public IndexBuffer
{
public:
	VulkanIndexBuffer(VulkanDevice* inDevice) : device(inDevice) {}
	~VulkanIndexBuffer();

	//~ BEGIN GPUResource interface
	virtual void* getRawResource() const override { return getVkBuffer(); }
	//~ END GPUResource interface

	//~ BEGIN IndexBuffer interface
	virtual void initialize(uint32 sizeInBytes, EPixelFormat format, EBufferAccessFlags usageFlags) override;
	virtual void initializeWithinPool(IndexBufferPool* pool, uint64 offsetInPool, uint32 sizeInBytes) override;
	virtual void updateData(RenderCommandList* commandList, void* data, EPixelFormat format) override;
	virtual uint32 getIndexCount() const override { return indexCount; }
	virtual EPixelFormat getIndexFormat() const override { return indexFormat; }
	virtual uint64 getBufferOffsetInBytes() const override { return offsetInParentBuffer; }
	virtual uint32 getBufferSizeInBytes() const override { return (uint32)vkBufferSize; }
	// #todo-vk: internal_getGPUVirtualAddress()
	virtual uint64 internal_getGPUVirtualAddress() const override { CHECK_NO_ENTRY(); return 0; }
	//~ END IndexBuffer interface

	VkBuffer getVkBuffer() const;
	inline VkIndexType getVkIndexType() const { return vkIndexType; }

private:
	VulkanDevice* device = nullptr;
	// internalBuffer is created only if current VulkanIndexBuffer is an independent buffer.
	// If current VulkanIndexBuffer was suballocated from an IndexBufferPool, internalBuffer is null.
	VulkanBuffer* internalBuffer = nullptr;

	EPixelFormat indexFormat = EPixelFormat::R32_UINT;
	uint32 indexCount = 0;
	uint64 offsetInParentBuffer = 0;

	VkDeviceSize vkBufferSize = 0;
	VkIndexType vkIndexType = VK_INDEX_TYPE_MAX_ENUM;
};

#endif // COMPILE_BACKEND_VULKAN
