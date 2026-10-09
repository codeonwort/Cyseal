#include "material_asset.h"
#include "material/material_database.h"
#include "render/gpu_scene_command.h"
#include <string>

MaterialAsset::MaterialAsset()
{
	updatePipelineKey(GraphicsPipelineKeyDesc::kDefaultPipelineKeyDesc);
}

uint32 MaterialAsset::getPipelineKey() const
{
	static_assert(sizeof(uint32) == sizeof(GraphicsPipelineKey));
	return (uint32)pipelineKey;
}

uint32 MaterialAsset::getPipelineFreeNumber() const
{
	return pipelineFreeNumber;
}

uint32 MaterialAsset::getMaterialUniformBytes() const
{
	// #todo-material: Compute the uniform size of associated material shader.
	return (uint32)sizeof(MaterialConstants);
}

void MaterialAsset::updateBindlessTextureIndices(BindlessTextureIndexAllocator& allocator)
{
	allocator.getOrAllocAsset(albedoTexture, &albedoSRVIndex);
}

void MaterialAsset::writeMaterialUniform(void* baseAddr)
{
	MaterialConstants uniformData{
		.materialID         = (uint32)getMaterialID(),
		.pipelineFreeNumber = getPipelineFreeNumber(),
		.pipelineKey        = getPipelineKey(),
		.albedoTextureIndex = albedoSRVIndex,
		.albedoMultiplier   = getAlbedoMultiplier(),
		.roughness          = getRoughness(),
		.emission           = getEmission(),
		.metalMask          = getMetalMask(),
		.transmittance      = getTransmittance(),
		.indexOfRefraction  = getIndexOfRefraction(),
	};
	std::memcpy(baseAddr, &uniformData, sizeof(MaterialConstants));
}

void MaterialAsset::writeTextureWeakPtrs(GPUSceneTexturesCommand* command)
{
	command->albedo = albedoTexture;
}

float MaterialAsset::getPerceptualRoughness() const
{
	return Cymath::sqrt(getRoughness());
}

void MaterialAsset::setDoubleSided(bool value)
{
	const auto& desc = value
		? GraphicsPipelineKeyDesc::kNoCullPipelineKeyDesc
		: GraphicsPipelineKeyDesc::kDefaultPipelineKeyDesc;
	updatePipelineKey(desc);

	bDirty = bDoubleSided != value;
	bDoubleSided = value;
}

void MaterialAsset::updatePipelineKey(const GraphicsPipelineKeyDesc& desc)
{
	pipelineKey = GraphicsPipelineKeyDesc::assemblePipelineKey(desc);
	pipelineFreeNumber = MaterialShaderDatabase::get().getFreeNumberForPipelineKey(pipelineKey);
}
