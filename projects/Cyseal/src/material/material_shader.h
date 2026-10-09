#pragma once

#include "rhi/rhi_forward.h"
#include "rhi/pipeline_state.h"
#include "render/material.h"

// #todo-renderer: Support other topologies
#define kPrimitiveTopology           EPrimitiveTopology::TRIANGLELIST

// Encode GraphicsPipelineKeyDesc into single integer.
using GraphicsPipelineKey = uint32;

// #wip: Rename to MaterialPipelineKeyDesc?
struct GraphicsPipelineKeyDesc
{
	EMaterialId materialID; // bits 31..16
	/* reserved */          // bits 15..2
	ECullMode   cullMode;   // bits 1..0

public:
	static GraphicsPipelineKeyDesc getDefaultDesc(EMaterialId materialID);

	static GraphicsPipelineKey assemblePipelineKey(const GraphicsPipelineKeyDesc& desc);
};
