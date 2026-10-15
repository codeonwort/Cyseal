#pragma once

#include "gpu_resource_asset.h"
#include "gpu_scene_allocators.h"
#include "render/material.h"
#include "material/material_shader.h"

class MaterialAsset
{
public:
	MaterialAsset(EMaterialId inMaterialID);

	inline bool isDirty() const { return bDirty; }
	inline void setDirtyFlag() { bDirty = true; }
	inline void clearDirtyFlag() { bDirty = false; }

	SharedPtr<MaterialAsset> clone(EMaterialId materialIdOverride = EMaterialId::None)
	{
		SharedPtr<MaterialAsset> inst = makeShared<MaterialAsset>(materialIdOverride != EMaterialId::None ? materialIdOverride : materialID);
		// could be different due to materialIdOverride; let the constructor initializes them.
		//inst->pipelineDesc       = this->pipelineDesc       ;
		//inst->pipelineKey        = this->pipelineKey        ;
		//inst->pipelineFreeNumber = this->pipelineFreeNumber ;

		inst->bDirty             = this->bDirty             ;

		// Set properties that affect pipelineDesc and update again.
		inst->setDoubleSided(this->bDoubleSided);
		inst->updatePipelineKey();

		inst->albedoTexture      = this->albedoTexture      ;
		inst->albedoMultiplier   = this->albedoMultiplier   ;
		inst->roughness          = this->roughness          ;
		inst->metalMask          = this->metalMask          ;
		inst->emission           = this->emission           ;
		inst->indexOfRefraction  = this->indexOfRefraction  ;
		inst->transmittance      = this->transmittance      ;
		inst->albedoSRVIndex     = this->albedoSRVIndex     ;

		inst->normalMapTexture   = this->normalMapTexture   ;
		inst->normalMapSRVIndex  = this->normalMapSRVIndex  ;
		inst->roughnessTexture   = this->roughnessTexture   ;
		inst->roughnessSRVIndex  = this->roughnessSRVIndex  ;
		inst->metalMaskTexture   = this->metalMaskTexture   ;
		inst->metalMaskSRVIndex  = this->metalMaskSRVIndex  ;
		inst->alphaMaskTexture   = this->alphaMaskTexture   ;
		inst->alphaMaskSRVIndex  = this->alphaMaskSRVIndex  ;
		inst->alphaMaskThreshold = this->alphaMaskThreshold ;
		return inst;
	}

// API to upload to GPU material buffer.
public:
	uint32 getPipelineKey() const;
	uint32 getPipelineFreeNumber() const;

	uint32 getMaterialUniformBytes() const;

	void updateBindlessTextureIndices(BindlessTextureIndexAllocator& allocator);

	void writeMaterialCommand(const BindlessTextureIndexAllocator& allocator, struct GPUSceneMaterialCommand* command);

	// Pixel shader might discard pixels and raytracing pipeline might require anyHit shaders.
	bool usesAlphaClipping() const;

// #todo-material: Need generic getters & setters, not each property hardcoded.
// Material property getters & setters //
public:
	inline EMaterialId getMaterialID() const { return materialID; }

	inline const SharedPtr<TextureAsset>& getAlbedoTexture() const { return albedoTexture; }
	inline void setAlbedoTexture(const SharedPtr<TextureAsset>& value) { bDirty = true; albedoTexture = value; }

	inline vec3 getAlbedoMultiplier() const { return albedoMultiplier; }
	inline void setAlbedoMultiplier(const vec3& value) { bDirty = albedoMultiplier != value; albedoMultiplier = value; }

	// Get linear roughness.
	inline float getRoughness() const { return roughness; }
	// Set linear roughness. If your value is a perceptual roughness, pass (value * value).
	inline void setRoughness(float value) { bDirty = roughness != value; roughness = value; }

	float getPerceptualRoughness() const;
	inline void setPerceptualRoughness(float value) { setRoughness(value * value); }

	inline float getMetalMask() const { return metalMask; }
	inline void setMetalMask(float value) { bDirty = metalMask != value; metalMask = value; }

	inline vec3 getEmission() const { return emission; }
	inline void setEmission(const vec3& value) { bDirty = emission != value; emission = value; }

	inline float getIndexOfRefraction() const { return indexOfRefraction; }
	inline void setIndexOfRefraction(float value) { bDirty = indexOfRefraction != value; indexOfRefraction = value; }

	inline vec3 getTransmittance() const { return transmittance; }
	inline void setTransmittance(const vec3& value) { bDirty = transmittance != value; transmittance = value; }

	inline bool getDoubleSided() const { return bDoubleSided; }
	void setDoubleSided(bool value);

	inline const SharedPtr<TextureAsset>& getNormalMapTexture() const { return normalMapTexture; }
	inline void setNormalMapTexture(const SharedPtr<TextureAsset>& value) { bDirty = true; normalMapTexture = value; }

	inline const SharedPtr<TextureAsset>& getRoughnessTexture() const { return roughnessTexture; }
	inline void setRoughnessTexture(const SharedPtr<TextureAsset>& value) { bDirty = true; roughnessTexture = value; }

	inline const SharedPtr<TextureAsset>& getMetalMaskTexture() const { return metalMaskTexture; }
	inline void setMetalMaskTexture(const SharedPtr<TextureAsset>& value) { bDirty = true; metalMaskTexture = value; }

	inline const SharedPtr<TextureAsset>& getAlphaMaskTexture() const { return alphaMaskTexture; }
	inline void setAlphaMaskTexture(const SharedPtr<TextureAsset>& value) { bDirty = true; alphaMaskTexture = value; }

	inline float getAlphaMaskThreshold() const { return alphaMaskThreshold; }
	inline void setAlphaMaskThreshold(float value) { bDirty = alphaMaskThreshold != value; alphaMaskThreshold = value; }

private:
	void updatePipelineKey();

private:
	EMaterialId             materialID          = EMaterialId::None;
	GraphicsPipelineKeyDesc pipelineDesc;
	GraphicsPipelineKey     pipelineKey;
	uint32                  pipelineFreeNumber;
	bool                    bDoubleSided        = false;
	bool                    bDirty              = true;

	// #todo-material: Hard-coded until material shader assembler is introduced.
	SharedPtr<TextureAsset> albedoTexture;
	vec3                    albedoMultiplier    = vec3(1.0f, 1.0f, 1.0f);
	float                   roughness           = 0.0f; // Linear roughness
	float                   metalMask           = 0.0f;
	vec3                    emission            = vec3(0.0f);
	float                   indexOfRefraction   = IoR::Air;
	vec3                    transmittance       = vec3(0.0f);
	uint32                  albedoSRVIndex      = 0xffffffff;

	SharedPtr<TextureAsset> normalMapTexture;
	uint32                  normalMapSRVIndex   = 0xffffffff;
	SharedPtr<TextureAsset> roughnessTexture;
	uint32                  roughnessSRVIndex   = 0xffffffff;
	SharedPtr<TextureAsset> metalMaskTexture;
	uint32                  metalMaskSRVIndex   = 0xffffffff;
	SharedPtr<TextureAsset> alphaMaskTexture;
	uint32                  alphaMaskSRVIndex   = 0xffffffff;
	float                   alphaMaskThreshold  = 0.5f;
};
