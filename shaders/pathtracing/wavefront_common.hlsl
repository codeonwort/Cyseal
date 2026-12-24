#include "../common.hlsl"

namespace wavefront
{
	// Should match with the definition in path_tracing_wavefront_kernel.cpp.
	struct RayPath
	{
		float3   positionWS;
		uint     sobolSeed;
		
		float3   directionWS;
		float    indexOfRefraction;
		
		float3   modulation;
		uint     pathLength;
		
		float3   directLighting; // #todo-wavefront: Don't need to hold this in RayPath if lighting is directly accumulated to lighting buffers.
		uint     imageCoordX;
		
		float3   indirectLighting; // #todo-wavefront: Don't need to hold this in RayPath if lighting is directly accumulated to lighting buffers.
		uint     imageCoordY;
	};
	
	// Should match with the definition in path_tracing_wavefront_kernel.cpp.
	// Info passed from IntersectClosest kernel to EvalMaterial kernel.
	struct SurfaceHitInfo
	{
		float3 positionWS;
		uint   materialBufferOffset;
		float3 normalLS;
		uint   transformIndex;
		float4 tangentLS;
		float2 texcoord;
		uint2  imageCoord;
		float3 inRayDir; // Direction of the ray that was used for tracing the surface hit point.
		uint   currentPathLength;
		float  inIoR;
		float3 modulation;
	};
	
	struct ExtensionRayPath
	{
		float3 positionWS;
		uint   imageCoordX;
		float3 surfaceNormalWS;
		float  imageCoordY;
		float3 modulation;
		uint   pathLength;
	};

	// Return a random direction given u0, u1 in [0, 1)
	float3 cosineWeightedHemisphereSample(float u0, float u1)
	{
		float theta = acos(sqrt(u0));
		float phi = u1 * PI * 2.0;
		return float3(cos(phi) * cos(theta), sin(phi) * cos(theta), sin(theta));
	}
	
	void atomicAddFloat(RWStructuredBuffer<float> target, uint ix, float val)
	{
		float expected = target[ix];
		float original;
	
		// MSDN: Allows a compute shader loop termination condition to be based off of a UAV read.
		//       The loop must not contain synchronization intrinsics.
		[allow_uav_condition]
		while (true)
		{
			float newVal = expected + val;
			InterlockedCompareExchangeFloatBitwise(target[ix], expected, newVal, original);
		
			if (asuint(expected) == asuint(original))
			{
				break;
			}
		
			expected = original;
		}
	}
}
