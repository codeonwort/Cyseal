#include "material_shader.h"

GraphicsPipelineKeyDesc GraphicsPipelineKeyDesc::getDefaultDesc(EMaterialId materialID)
{
	return GraphicsPipelineKeyDesc{
		.materialID = materialID,
		.cullMode   = ECullMode::Back,
	};
}

GraphicsPipelineKey GraphicsPipelineKeyDesc::assemblePipelineKey(const GraphicsPipelineKeyDesc& desc)
{
	GraphicsPipelineKey key = 0;
	key |= ((uint32)desc.materialID & 0xffffu) << 16;
	key |= (uint32)(desc.cullMode) - 1;
	return key;
}
