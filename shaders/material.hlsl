#ifndef _MATERIAL_H
#define _MATERIAL_H

#define MATERIAL_ID_NONE           0
#define MATERIAL_ID_DEFAULT_LIT    1
#define MATERIAL_ID_GLASS          2
#define MATERIAL_ID_TEMP_COMPLEX   3
// Should be the last material ID
#define MATERIAL_ID_COUNT          3

// error X3596: By default, unbounded size descriptor tables are disabled
// to support frame captures in graphics tools. Use of unbounded (or large)
// size descriptor tables can produce unusually large and potentially unusable
// frame captures in graphics tools.  Please specify a reasonably small upper
// bound on table size.  If that isn't an option, unbounded size descriptor
// tables can be enabled using the compiler using switch: /enable_unbounded_descriptor_tables
#define MAX_BINDLESS_TEXTURES 1024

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
	float3 normalMap;
	float  alphaMask;
};

// Used when only extract the common fields that all material uniforms share, for instance:
//     MaterialCommonHeader header = materialBuffer.Load<MaterialCommonHeader>(materialBufferOffset);
struct MaterialCommonHeader
{
	uint materialID;
	uint pipelineFreeNumber;
	uint pipelineKey;
};

// #todo-material: Hard-coded material structs until material shader assembler is introduced.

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
	uint   normalMapTextureIndex;
	float  indexOfRefraction;
	uint   alphaMaskTextureIndex;
	float  alphaMaskThreshold;
};

#endif // _MATERIAL_H
