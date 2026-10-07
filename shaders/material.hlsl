#ifndef _MATERIAL_H
#define _MATERIAL_H

#define MATERIAL_ID_NONE           0
#define MATERIAL_ID_DEFAULT_LIT    1
#define MATERIAL_ID_GLASS          2

// See material.h.
#define IOR_AIR                 1.00029

// Should match with MaterialConstants in material.h.
struct Material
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

#endif // _MATERIAL_H
