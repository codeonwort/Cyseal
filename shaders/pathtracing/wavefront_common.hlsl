struct RayPath
{
	float3   positionWS;
	uint     sobolSeed;
	
	float3   directionWS;
	float    indexOfRefraction;
	
	float3   modulation;
	uint     pathLength;
	
	float3   directLighting;
	uint     _pad0;
	
	float3   indirectLighting;
	uint     _pad1;
};
