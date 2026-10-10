#include "material_asset.h"
#include "material/material_database.h"
#include "render/gpu_scene_command.h"
#include <string>

MaterialAsset::MaterialAsset(EMaterialId inMaterialID)
{
	materialID = inMaterialID;

	pipelineDesc = GraphicsPipelineKeyDesc::getDefaultDesc(materialID);
	updatePipelineKey();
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
	switch (materialID)
	{
		case EMaterialId::DefaultLit  : return (uint32)sizeof(MaterialUniforms_1);
		case EMaterialId::Glass       : return (uint32)sizeof(MaterialUniforms_2);
		case EMaterialId::TempComplex : return (uint32)sizeof(MaterialUniforms_3);
	}
	CHECK_NO_ENTRY();
	return 0;
}

void MaterialAsset::updateBindlessTextureIndices(BindlessTextureIndexAllocator& allocator)
{
	if (albedoTexture) allocator.getOrAllocAsset(albedoTexture, &albedoSRVIndex);
	if (roughnessTexture) allocator.getOrAllocAsset(roughnessTexture, &roughnessSRVIndex);
	if (metalMaskTexture) allocator.getOrAllocAsset(metalMaskTexture, &metalMaskSRVIndex);
}

void MaterialAsset::writeMaterialCommand(GPUSceneMaterialCommand* command)
{
	switch (materialID)
	{
		case EMaterialId::DefaultLit:
			{
				MaterialUniforms_1 uniformData{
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
				std::memcpy(command->pMaterialData, &uniformData, sizeof(uniformData));
			}
			break;
		case EMaterialId::Glass:
			{
				MaterialUniforms_2 uniformData{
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
				std::memcpy(command->pMaterialData, &uniformData, sizeof(uniformData));
			}
			break;
		case EMaterialId::TempComplex:
			{
				MaterialUniforms_3 uniformData{
					.materialID            = (uint32)getMaterialID(),
					.pipelineFreeNumber    = getPipelineFreeNumber(),
					.pipelineKey           = getPipelineKey(),
					.albedoTextureIndex    = albedoSRVIndex,
					.emission              = getEmission(),
					.roughnessTextureIndex = roughnessSRVIndex,
					.transmittance         = getTransmittance(),
					.metalMaskTextureIndex = metalMaskSRVIndex,
					.indexOfRefraction     = getIndexOfRefraction(),
				};
				std::memcpy(command->pMaterialData, &uniformData, sizeof(uniformData));
			}
			break;
		default:
			CHECK_NO_ENTRY();
			break;
	}

	if (albedoTexture) command->textureParameters.push_back(albedoTexture);
	if (roughnessTexture) command->textureParameters.push_back(roughnessTexture);
	if (metalMaskTexture) command->textureParameters.push_back(metalMaskTexture);
}

float MaterialAsset::getPerceptualRoughness() const
{
	return Cymath::sqrt(getRoughness());
}

void MaterialAsset::setDoubleSided(bool value)
{
	pipelineDesc.cullMode = value ? ECullMode::None : ECullMode::Back;
	updatePipelineKey();

	bDirty = bDoubleSided != value;
	bDoubleSided = value;
}

void MaterialAsset::updatePipelineKey()
{
	pipelineKey = GraphicsPipelineKeyDesc::assemblePipelineKey(pipelineDesc);
	pipelineFreeNumber = MaterialShaderDatabase::get().getFreeNumberForPipelineKey(pipelineKey);
}
