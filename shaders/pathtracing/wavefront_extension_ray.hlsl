#include "../common.hlsl"
#include "../raytracing_common.hlsl"
#include "../bsdf.hlsl"
#include "../material_eval.hlsl"
#include "wavefront_common.hlsl"

// ---------------------------------------------------------
// Definitions

#define OBJECT_ID_NONE            0xffff

// Set TMin to a non-zero small value to avoid aliasing issues due to floating point errors.
// TMin should be kept small to prevent missing geometry at close contact areas.
// #todo-raytracing: See 'Ray Tracing Gems' series.
#define RAYGEN_T_MIN              0.001
#define RAYGEN_T_MAX              10000.0

struct PassUniform
{
	uint renderTargetWidth;
	uint renderTargetHeight;
};

struct HitGroupPushConstants
{
	uint objectID;
};

// #todo-raytracing: For triangle primitives only. Need to support user-defined attrib for procedural primitives.
typedef BuiltInTriangleIntersectionAttributes IntersectionAttributes;

// Should match with ExtensionRay::RayPayload in path_tracing_wavefront_kernel.cpp
struct [raypayload] RayPayload
{
	float  hitTime  : read(caller) : write(closesthit, miss);
	uint   objectID : read(caller) : write(closesthit, miss);
};

// ---------------------------------------------------------
// Global root signature

ConstantBuffer<SceneUniform>                  sceneUniform        : register(b0, space0);
ConstantBuffer<PassUniform>                   passUniform         : register(b1, space0);
RaytracingAccelerationStructure               rtScene             : register(t0, space0);
StructuredBuffer<wavefront::ExtensionRayPath> extensionPathBuffer : register(t1, space0);
RWStructuredBuffer<float>                     rwLightingBuffer0   : register(u0, space0);
RWStructuredBuffer<float>                     rwLightingBuffer1   : register(u1, space0);

// ---------------------------------------------------------
// Local root signature (closest hit)

[[vk::push_constant]]
ConstantBuffer<HitGroupPushConstants> g_hitGroupCB : register(b0, space1);

// ---------------------------------------------------------
// Shader stages

RayPayload createRayPayload()
{
	RayPayload payload;
	payload.hitTime  = -1.0;
	payload.objectID = OBJECT_ID_NONE;
	return payload;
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

[shader("raygeneration")]
void MainRaygen()
{
	uint pathIndex = DispatchRaysIndex().x;
	wavefront::ExtensionRayPath extensionRayPath = extensionPathBuffer.Load(pathIndex);
	
	float3 inRadiance = 0;
	
	// ---------------------------------------------------------
	// Trace the sun.
	
	RayDesc rayDesc;
	rayDesc.Origin    = extensionRayPath.positionWS;
	rayDesc.Direction = -(sceneUniform.sunDirection.xyz);
	rayDesc.TMin      = RAYGEN_T_MIN;
	rayDesc.TMax      = RAYGEN_T_MAX;
	
	RayPayload hitPayload = createRayPayload();

	uint instanceInclusionMask = ~0; // Do not ignore anything
	uint rayContributionToHitGroupIndex = 0;
	uint multiplierForGeometryContributionToHitGroupIndex = 1;
	uint missShaderIndex = 0;
	TraceRay(
		rtScene,
		RAY_FLAG_NONE,
		instanceInclusionMask,
		rayContributionToHitGroupIndex,
		multiplierForGeometryContributionToHitGroupIndex,
		missShaderIndex,
		rayDesc,
		hitPayload);
	
	// Nothing hit => the sun is visible.
	if (hitPayload.objectID == OBJECT_ID_NONE)
	{
		float NdotW = dot(sceneUniform.sunDirection.xyz, -extensionRayPath.surfaceNormalWS);
		inRadiance += NdotW * sceneUniform.sunIlluminance;
	}
	
	// ---------------------------------------------------------
	// Accumulate incoming radiance.
	
	inRadiance *= extensionRayPath.modulation;
	
	uint writeIx = extensionRayPath.imageCoordY * passUniform.renderTargetWidth + extensionRayPath.imageCoordX;
	writeIx *= 4;
	
	if (extensionRayPath.pathLength <= 1)
	{
		atomicAddFloat(rwLightingBuffer0, writeIx + 0, inRadiance.x);
		atomicAddFloat(rwLightingBuffer0, writeIx + 1, inRadiance.y);
		atomicAddFloat(rwLightingBuffer0, writeIx + 2, inRadiance.z);
	}
	else
	{
		atomicAddFloat(rwLightingBuffer1, writeIx + 0, inRadiance.x);
		atomicAddFloat(rwLightingBuffer1, writeIx + 1, inRadiance.y);
		atomicAddFloat(rwLightingBuffer1, writeIx + 2, inRadiance.z);
	}
}

[shader("closesthit")]
void MainClosestHit(inout RayPayload payload, in IntersectionAttributes attr)
{
	uint objectID = g_hitGroupCB.objectID;
	
	payload.hitTime       = RayTCurrent();
	payload.objectID      = objectID;
}

[shader("miss")]
void MainMiss(inout RayPayload payload)
{
	payload.hitTime       = -1.0;
	payload.objectID      = OBJECT_ID_NONE;
}
