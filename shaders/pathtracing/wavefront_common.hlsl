#include "../common.hlsl"

// #wip: Define OCTAHEDRAL
#define OCTAHEDRAL 1

namespace wavefront
{
	// Should match with the definition in path_tracing_wavefront_kernel.cpp.
	struct RayPath
	{
		float3   positionWS;
		uint     pathLength;
		float3   directionWS;
		float    indexOfRefraction;
		float3   modulation;
		uint     imageCoordLinearIndex;
	};
	
	// Should match with the definition in path_tracing_wavefront_kernel.cpp.
	// Info passed from IntersectClosest kernel to EvalMaterial kernel.
	struct SurfaceHitInfo
	{
		#if OCTAHEDRAL
		float3 positionWS;
		uint   materialBufferOffset;
		float2 encodedNormalLS;
		float2 encodedTangentLS;
		float2 texcoord;
		uint   transformIndex;
		uint   imageCoordLinearIndex;
		float3 inRayDir; // Direction of the ray that was used for tracing the surface hit point.
		uint   currentPathLength;
		float3 modulation;
		float  inIoR;
		#else
		float3 positionWS;
		uint   materialBufferOffset;
		float3 normalLS;
		uint   transformIndex;
		float4 tangentLS;
		float2 texcoord;
		uint   imageCoordLinearIndex;
		uint   currentPathLength;
		float3 inRayDir; // Direction of the ray that was used for tracing the surface hit point.
		float  inIoR;
		float3 modulation;
		float  _pad0;
		#endif
	};
	
	// Group by 16 bytes
	struct SurfaceHitInfo_SoA0
	{
		float3 positionWS;
		float  inIoR;
	};
	struct SurfaceHitInfo_SoA1
	{
		uint   materialBufferOffset;
		uint   transformIndex;
		uint   imageCoordLinearIndex;
		uint   pathLength;
	};
	struct SurfaceHitInfo_SoA2
	{
		float2 encodedNormalLS;
		float2 encodedTangentLS;
	};
	struct SurfaceHitInfo_SoA3
	{
		float2 texcoord;
		float2 encodedInRayDir; // Direction of the ray that was used for tracing the surface hit point.
	};
	struct SurfaceHitInfo_SoA4
	{
		float3 modulation;
		float  _pad0;
	};
	
	struct ExtensionRayPath
	{
		float3 positionWS;
		uint   imageCoordLinearIndex;
		float3 surfaceNormalWS;
		uint   pathLength;
		float3 modulation;
		float  _pad0;
	};

	// Return a random direction given u0, u1 in [0, 1)
	float3 cosineWeightedHemisphereSample(float u0, float u1)
	{
		float theta = acos(sqrt(u0));
		float phi = u1 * PI * 2.0;
		return float3(cos(phi) * cos(theta), sin(phi) * cos(theta), sin(theta));
	}
}

// Octahedral normal vector encoding
namespace octahedral
{
	float2 _wrap(float2 v)
	{
		float2 w = 1.0 - abs( v.yx );
		if (v.x < 0.0) w.x = -w.x;
		if (v.y < 0.0) w.y = -w.y;
		return w;
	}
	
	float2 encode(float3 n)
	{
		n /= ( abs( n.x ) + abs( n.y ) + abs( n.z ) );
		n.xy = n.z > 0.0 ? n.xy : _wrap(n.xy);
		n.xy = n.xy * 0.5 + 0.5;
		return n.xy;
	}
	
	float3 decode(float2 f)
	{
		f = f * 2.0 - 1.0;
		// https://twitter.com/Stubbesaurus/status/937994790553227264
		float3 n = float3( f.x, f.y, 1.0 - abs( f.x ) - abs( f.y ) );
		float t = max( -n.z, 0.0 );
		n.x += n.x >= 0.0 ? -t : t;
		n.y += n.y >= 0.0 ? -t : t;
		return normalize( n );
	}
}
