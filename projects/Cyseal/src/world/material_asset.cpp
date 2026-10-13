#include "material_asset.h"
#include "material/material_database.h"
#include "render/gpu_scene_command.h"
#include "rhi/texture_manager.h"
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
	if (normalMapTexture) allocator.getOrAllocAsset(normalMapTexture, &normalMapSRVIndex);
	if (roughnessTexture) allocator.getOrAllocAsset(roughnessTexture, &roughnessSRVIndex);
	if (metalMaskTexture) allocator.getOrAllocAsset(metalMaskTexture, &metalMaskSRVIndex);
	if (alphaMaskTexture) allocator.getOrAllocAsset(alphaMaskTexture, &alphaMaskSRVIndex);
}

void MaterialAsset::writeMaterialCommand(const BindlessTextureIndexAllocator& allocator, GPUSceneMaterialCommand* command)
{
	auto checkFallback = [pAllocator = &allocator](WeakPtr<TextureAsset>* tex, uint32* srvIndex, const WeakPtr<TextureAsset>& fallback) {
		if (tex->lock() == nullptr)
		{
			*tex = fallback;
			pAllocator->queryAsset(*tex, srvIndex);
			CHECK(*srvIndex != GPUSceneIndexAllocator::INVALID_INDEX);
		}
	};

	switch (materialID)
	{
		case EMaterialId::DefaultLit:
			{
				WeakPtr<TextureAsset> albedoTextureWithFallback = albedoTexture;
				uint32 albedoSRVIndexWithFallback = albedoSRVIndex;
				checkFallback(&albedoTextureWithFallback, &albedoSRVIndexWithFallback, gTextureManager->getSystemTextureGrey2D());

				MaterialUniforms_1 uniformData{
					.materialID         = (uint32)getMaterialID(),
					.pipelineFreeNumber = getPipelineFreeNumber(),
					.pipelineKey        = getPipelineKey(),
					.albedoTextureIndex = albedoSRVIndexWithFallback,
					.albedoMultiplier   = getAlbedoMultiplier(),
					.roughness          = getRoughness(),
					.emission           = getEmission(),
					.metalMask          = getMetalMask(),
					.transmittance      = getTransmittance(),
					.indexOfRefraction  = getIndexOfRefraction(),
				};
				std::memcpy(command->pMaterialData, &uniformData, sizeof(uniformData));

				command->textureParameters.push_back(albedoTextureWithFallback);
			}
			break;
		case EMaterialId::Glass:
			{
				WeakPtr<TextureAsset> albedoTextureWithFallback = albedoTexture;
				uint32 albedoSRVIndexWithFallback = albedoSRVIndex;
				checkFallback(&albedoTextureWithFallback, &albedoSRVIndexWithFallback, gTextureManager->getSystemTextureGrey2D());

				MaterialUniforms_2 uniformData{
					.materialID         = (uint32)getMaterialID(),
					.pipelineFreeNumber = getPipelineFreeNumber(),
					.pipelineKey        = getPipelineKey(),
					.albedoTextureIndex = albedoSRVIndexWithFallback,
					.albedoMultiplier   = getAlbedoMultiplier(),
					.roughness          = getRoughness(),
					.emission           = getEmission(),
					.metalMask          = getMetalMask(),
					.transmittance      = getTransmittance(),
					.indexOfRefraction  = getIndexOfRefraction(),
				};
				std::memcpy(command->pMaterialData, &uniformData, sizeof(uniformData));

				command->textureParameters.push_back(albedoTextureWithFallback);
			}
			break;
		case EMaterialId::TempComplex:
			{
				WeakPtr<TextureAsset> albedoTextureWithFallback = albedoTexture;
				uint32 albedoSRVIndexWithFallback = albedoSRVIndex;
				checkFallback(&albedoTextureWithFallback, &albedoSRVIndexWithFallback, gTextureManager->getSystemTextureGrey2D());

				WeakPtr<TextureAsset> normalMapTextureWithFallback = normalMapTexture;
				uint32 normalMapSRVIndexWithFallback = normalMapSRVIndex;
				checkFallback(&normalMapTextureWithFallback, &normalMapSRVIndexWithFallback, gTextureManager->getSystemTextureBlue2D());

				WeakPtr<TextureAsset> roughnessTextureWithFallback = roughnessTexture;
				uint32 roughnessSRVIndexWithFallback = roughnessSRVIndex;
				checkFallback(&roughnessTextureWithFallback, &roughnessSRVIndexWithFallback, gTextureManager->getSystemTextureBlack2D());

				WeakPtr<TextureAsset> metalMaskTextureWithFallback = metalMaskTexture;
				uint32 metalMaskSRVIndexWithFallback = metalMaskSRVIndex;
				checkFallback(&metalMaskTextureWithFallback, &metalMaskSRVIndexWithFallback, gTextureManager->getSystemTextureBlack2D());

				WeakPtr<TextureAsset> alphaMaskTextureWithFallback = alphaMaskTexture;
				uint32 alphaMaskSRVIndexWithFallback = alphaMaskSRVIndex;
				checkFallback(&alphaMaskTextureWithFallback, &alphaMaskSRVIndexWithFallback, gTextureManager->getSystemTextureWhite2D());

				MaterialUniforms_3 uniformData{
					.materialID            = (uint32)getMaterialID(),
					.pipelineFreeNumber    = getPipelineFreeNumber(),
					.pipelineKey           = getPipelineKey(),
					.albedoTextureIndex    = albedoSRVIndexWithFallback,
					.emission              = getEmission(),
					.roughnessTextureIndex = roughnessSRVIndexWithFallback,
					.transmittance         = getTransmittance(),
					.metalMaskTextureIndex = metalMaskSRVIndexWithFallback,
					.normalMapTextureIndex = normalMapSRVIndexWithFallback,
					.indexOfRefraction     = getIndexOfRefraction(),
					.alphaMaskTextureIndex = alphaMaskSRVIndexWithFallback,
					.alphaMaskThreshold    = getAlphaMaskThreshold(),
				};
				std::memcpy(command->pMaterialData, &uniformData, sizeof(uniformData));

				command->textureParameters.push_back(albedoTextureWithFallback);
				command->textureParameters.push_back(normalMapTextureWithFallback);
				command->textureParameters.push_back(roughnessTextureWithFallback);
				command->textureParameters.push_back(metalMaskTextureWithFallback);
				command->textureParameters.push_back(alphaMaskTextureWithFallback);
			}
			break;
		default:
			CHECK_NO_ENTRY();
			break;
	}
}

bool MaterialAsset::usesAlphaClipping() const
{
	// #todo-material: Temp condition for alpha clipping materials.
	return materialID == EMaterialId::TempComplex;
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
