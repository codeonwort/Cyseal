#ifndef _MATERIAL_H
#define _MATERIAL_H

#define MATERIAL_ID_NONE           0
#define MATERIAL_ID_DEFAULT_LIT    1
#define MATERIAL_ID_GLASS          2
#define MATERIAL_ID_TEMP_COMPLEX   3

// See material.h.
#define IOR_AIR                    1.00029

// Standard format for default lit shading model.
struct MaterialOutput_DefaultLit
{
	uint   materialID;
	uint   pipelineFreeNumber;
	uint   pipelineKey;
	float3 albedo;
	float  roughness;
	float3 emission;
	float  metalMask;
	float3 transmittance;
	float  indexOfRefraction;
};

// #wip: Hard-coded material structs until material shader assembler is introduced.

// Used when only extract the common fields that all material uniforms share, for instance:
//     MaterialCommonHeader header = materialBuffer.Load<MaterialCommonHeader>(materialBufferOffset);
struct MaterialCommonHeader
{
	uint materialID;
	uint pipelineFreeNumber;
	uint pipelineKey;
};

struct Material_1
{
	uint   materialID;
	uint   pipelineFreeNumber;
	uint   pipelineKey;
	uint   albedoTextureIndex;
	float3 albedoMultiplier;
	float  roughness;
	float3 emission;
	float  metalMask;
	float3 transmittance;
	float  indexOfRefraction;
};

struct Material_2
{
	uint   materialID;
	uint   pipelineFreeNumber;
	uint   pipelineKey;
	uint   albedoTextureIndex;
	float3 albedoMultiplier;
	float  roughness;
	float3 emission;
	float  metalMask;
	float3 transmittance;
	float  indexOfRefraction;
};

struct Material_3
{
	uint   materialID;
	uint   pipelineFreeNumber;
	uint   pipelineKey;
	uint   albedoTextureIndex;
	float3 emission;
	uint   roughnessTextureIndex;
	float3 transmittance;
	uint   metalMaskTextureIndex;
	float  indexOfRefraction;
};

#endif // _MATERIAL_H
