#pragma once

#if COMPILE_BACKEND_VULKAN

#include "vk_device.h"
#include "vk_shader.h"
#include "rhi/pipeline_state.h"

#define VK_NO_PROTOTYPES
#include <vulkan/vulkan_core.h>

#include <map>

class VulkanGraphicsPipelineState : public GraphicsPipelineState
{
public:
	VulkanGraphicsPipelineState(VulkanDevice* inDevice, VkPipeline inVkPipeline, VkRenderPass inVkRenderPass)
		: device(inDevice)
		, vkPipeline(inVkPipeline)
		, vkRenderPass(inVkRenderPass)
	{
	}

	~VulkanGraphicsPipelineState()
	{
		VkDevice vkDevice = device->getRaw();
		vkDestroyPipeline(vkDevice, vkPipeline, nullptr);
		vkDestroyRenderPass(vkDevice, vkRenderPass, nullptr);
	}

	virtual void setDebugName(const wchar_t* inDebugName) override;

	inline VkPipeline getVkPipeline() const { return vkPipeline; }

private:
	VulkanDevice* device = nullptr;
	VkPipeline vkPipeline = VK_NULL_HANDLE;
	VkRenderPass vkRenderPass = VK_NULL_HANDLE;
};

class VulkanComputePipelineState : public ComputePipelineState
{
public:
	VulkanComputePipelineState(VulkanDevice* inDevice)
		: device(inDevice)
	{}

	~VulkanComputePipelineState();

	virtual void setDebugName(const wchar_t* inDebugName) override;

	void initialize(const ComputePipelineDesc& inDesc);

	const VulkanPushConstantParameter* findPushConstantParameter(const std::string& name) const;
	const VulkanShaderParameter* findShaderParameter(const std::string& name) const;

	inline VkPipeline getVkPipeline() const { return vkPipeline; }
	inline VkPipelineLayout getVkPipelineLayout() const { return vkPipelineLayout; }
	inline const std::vector<VkDescriptorSetLayout>& getVkDescriptorSetLayouts() const { return vkDescriptorSetLayouts; }

private:
	void createPipelineLayout(const ComputePipelineDesc& inDesc);

private:
	VulkanDevice* device = nullptr;
	VkPipeline vkPipeline = VK_NULL_HANDLE;
	VkPipelineLayout vkPipelineLayout = VK_NULL_HANDLE;

	VulkanShaderParameterTable parameterTable; // Copied from VulkanShaderStage
	std::map<std::string, const VulkanShaderParameter*> parameterHashMap; // For fast query

	// Ownership taken from VulkanShaderStage.
	std::vector<VkDescriptorSetLayout> vkDescriptorSetLayouts;
};

#endif // COMPILE_BACKEND_VULKAN
