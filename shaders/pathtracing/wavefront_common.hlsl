#include "../common.hlsl"

namespace wavefront
{
	struct RayPath
	{
		float3   positionWS;
		uint     sobolSeed;
		
		float3   directionWS;
		float    indexOfRefraction;
		
		float3   modulation;
		uint     pathLength;
		
		float3   directLighting;
		uint     imageCoordX;
		
		float3   indirectLighting;
		uint     imageCoordY;
	};
	
	// Info passed from IntersectClosest kernel to EvalMaterial kernel.
	struct SurfaceHitInfo
	{
		float3 positionWS;
		uint   materialBufferOffset;
		float3 normalWS;
		uint   transformIndex;
		float4 tangentWS;
		float2 texcoord;
		uint2  imageCoord;
		uint   currentPathLength;
		uint3  _pad0;
	};

	// Return a random direction given u0, u1 in [0, 1)
	float3 cosineWeightedHemisphereSample(float u0, float u1)
	{
		float theta = acos(sqrt(u0));
		float phi = u1 * PI * 2.0;
		return float3(cos(phi) * cos(theta), sin(phi) * cos(theta), sin(theta));
	}
}
