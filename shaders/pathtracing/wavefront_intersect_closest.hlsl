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
#define MAX_PATH_LEN              6
#define SURFACE_NORMAL_OFFSET     0.001
#define REFRACTION_START_OFFSET   0.01

// #wip: Defien OCTAHEDRAL
#define OCTAHEDRAL 1

#if !defined(WAVEFRONT_SOA)
	#error WAVEFRONT_SOA should be defined as 0 or 1
#endif

struct PassUniform
{
	uint     renderTargetWidth;
	uint     renderTargetHeight;
};

struct HitGroupPushConstants
{
	uint objectID;
};

// #todo-raytracing: For triangle primitives only. Need to support user-defined attrib for procedural primitives.
typedef BuiltInTriangleIntersectionAttributes IntersectionAttributes;

// Should match with IntersectClosest::RayPayload in path_tracing_wavefront_kernel.cpp
struct [raypayload] RayPayload
{
	float3 surfaceNormal        : read(caller) : write(closesthit, miss);
	float  hitTime              : read(caller) : write(closesthit, miss);
	float4 surfaceTangent       : read(caller) : write(closesthit, miss);
	float2 texcoord             : read(caller) : write(closesthit, miss);
	uint   objectID             : read(caller) : write(closesthit, miss);
	uint   materialID           : read(caller) : write(closesthit, miss);
	uint   materialBufferOffset : read(caller) : write(closesthit, miss);
	uint   transformIndex       : read(caller) : write(closesthit, miss);
	uint2  _pad0                : read()       : write();
};

// ---------------------------------------------------------
// Global root signature

ConstantBuffer<SceneUniform>           sceneUniform             : register(b0, space0);
ConstantBuffer<PassUniform>            passUniform              : register(b1, space0);
RaytracingAccelerationStructure        rtScene                  : register(t0, space0);
ByteAddressBuffer                      gIndexBuffer             : register(t1, space0);
ByteAddressBuffer                      gVertexBuffer            : register(t2, space0);
StructuredBuffer<GPUSceneItem>         gpuSceneBuffer           : register(t3, space0);
StructuredBuffer<GPUSceneTransform>    transformBuffer          : register(t4, space0);
ByteAddressBuffer                      materialBuffer           : register(t5, space0);
TextureCube                            skyboxTexture            : register(t6, space0);

StructuredBuffer<wavefront::RayPath>           pathPoolBuffer                                      : register(t0, space1);
Buffer<uint>                                   pathPoolCounterBuffer                               : register(t1, space1);
RWStructuredBuffer<float4>                     rwLightingBuffer0                                   : register(u1, space1);
RWStructuredBuffer<float4>                     rwLightingBuffer1                                   : register(u2, space1);
#if WAVEFRONT_SOA
RWBuffer<uint>                                     rwEvalMaterialPoolCounterBuffers[MATERIAL_ID_COUNT] : register(u0, space2);
RWStructuredBuffer<wavefront::SurfaceHitInfo_SoA0> rwEvalMaterialPoolBuffers_SoA0[MATERIAL_ID_COUNT]   : register(u0, space3);
RWStructuredBuffer<wavefront::SurfaceHitInfo_SoA1> rwEvalMaterialPoolBuffers_SoA1[MATERIAL_ID_COUNT]   : register(u0, space4);
RWStructuredBuffer<wavefront::SurfaceHitInfo_SoA2> rwEvalMaterialPoolBuffers_SoA2[MATERIAL_ID_COUNT]   : register(u0, space5);
RWStructuredBuffer<wavefront::SurfaceHitInfo_SoA3> rwEvalMaterialPoolBuffers_SoA3[MATERIAL_ID_COUNT]   : register(u0, space6);
RWStructuredBuffer<wavefront::SurfaceHitInfo_SoA4> rwEvalMaterialPoolBuffers_SoA4[MATERIAL_ID_COUNT]   : register(u0, space7);
#else
RWStructuredBuffer<wavefront::SurfaceHitInfo>  rwEvalMaterialPoolBuffers[MATERIAL_ID_COUNT]        : register(u0, space2);
RWBuffer<uint>                                 rwEvalMaterialPoolCounterBuffers[MATERIAL_ID_COUNT] : register(u0, space3);
#endif

SamplerState skyboxSampler : register(s0, space0);

// ---------------------------------------------------------
// Local root signature (closest hit)

[[vk::push_constant]]
ConstantBuffer<HitGroupPushConstants> g_hitGroupCB : register(b0, space2);

// ---------------------------------------------------------
// Shader stages

RayPayload createRayPayload()
{
	RayPayload payload;
	payload.surfaceNormal        = float3(0, 0, 0);
	payload.hitTime              = -1.0;
	payload.surfaceTangent       = float4(0, 0, 0, 0);
	payload.texcoord             = float2(0, 0);
	payload.objectID             = OBJECT_ID_NONE;
	payload.materialID           = MATERIAL_ID_NONE;
	payload.materialBufferOffset = 0xffffffff;
	payload.transformIndex       = 0xffffffff;
	payload._pad0                = 0;
	return payload;
}

float3 sampleSky(float3 dir)
{
	return skyboxTexture.SampleLevel(skyboxSampler, dir, 0.0).rgb;
}

[shader("raygeneration")]
void MainRaygen()
{
	// ---------------------------------------------------------
	// Draw a path that was generated by NewPath kernel.
	
	uint pathIndex = DispatchRaysIndex().x;
	wavefront::RayPath rayPath = pathPoolBuffer.Load(pathIndex);
	
	// ---------------------------------------------------------
	// Shoot a ray.
	
	RayDesc rayDesc;
	rayDesc.Origin    = rayPath.positionWS;
	rayDesc.Direction = rayPath.directionWS;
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
	
	// ---------------------------------------------------------
	// Process the raytracing result.
	
	if (hitPayload.objectID == OBJECT_ID_NONE)
	{
		float3 skyLighting = rayPath.modulation * sampleSky(rayDesc.Direction);
		
		float4 lighting = rwLightingBuffer1[rayPath.imageCoordLinearIndex];
		lighting.xyz += skyLighting;
		rwLightingBuffer1[rayPath.imageCoordLinearIndex] = lighting;
	}
	else
	{
#if WAVEFRONT_SOA
		wavefront::SurfaceHitInfo_SoA0 surfaceInfo_SoA0;
		wavefront::SurfaceHitInfo_SoA1 surfaceInfo_SoA1;
		wavefront::SurfaceHitInfo_SoA2 surfaceInfo_SoA2;
		wavefront::SurfaceHitInfo_SoA3 surfaceInfo_SoA3;
		wavefront::SurfaceHitInfo_SoA4 surfaceInfo_SoA4;
		
		surfaceInfo_SoA0.positionWS            = hitPayload.hitTime * rayDesc.Direction + rayDesc.Origin;
		surfaceInfo_SoA0.inIoR                 = rayPath.indexOfRefraction;
		surfaceInfo_SoA1.materialBufferOffset  = hitPayload.materialBufferOffset;
		surfaceInfo_SoA1.transformIndex        = hitPayload.transformIndex;
		surfaceInfo_SoA1.imageCoordLinearIndex = rayPath.imageCoordLinearIndex;
		surfaceInfo_SoA1.pathLength            = rayPath.pathLength + 1;
		surfaceInfo_SoA2.encodedNormalLS       = octahedral::encode(hitPayload.surfaceNormal);
		surfaceInfo_SoA2.encodedTangentLS      = octahedral::encode(hitPayload.surfaceTangent);
		surfaceInfo_SoA3.texcoord              = hitPayload.texcoord;
		surfaceInfo_SoA3.encodedInRayDir       = octahedral::encode(rayPath.directionWS);
		surfaceInfo_SoA4.modulation            = rayPath.modulation;
		surfaceInfo_SoA4._pad0                 = 0;
#else
		wavefront::SurfaceHitInfo surfaceInfo;
	#if OCTAHEDRAL
		surfaceInfo.positionWS            = hitPayload.hitTime * rayDesc.Direction + rayDesc.Origin;
		surfaceInfo.materialBufferOffset  = hitPayload.materialBufferOffset;
		surfaceInfo.encodedNormalLS       = octahedral::encode(hitPayload.surfaceNormal);
		surfaceInfo.encodedTangentLS      = octahedral::encode(hitPayload.surfaceTangent);
		surfaceInfo.texcoord              = hitPayload.texcoord;
		surfaceInfo.transformIndex        = hitPayload.transformIndex;
		surfaceInfo.imageCoordLinearIndex = rayPath.imageCoordLinearIndex;
		surfaceInfo.inRayDir              = rayPath.directionWS;
		surfaceInfo.currentPathLength     = rayPath.pathLength + 1;
		surfaceInfo.modulation            = rayPath.modulation;
		surfaceInfo.inIoR                 = rayPath.indexOfRefraction;
	#else
		surfaceInfo.positionWS            = hitPayload.hitTime * rayDesc.Direction + rayDesc.Origin;
		surfaceInfo.materialBufferOffset  = hitPayload.materialBufferOffset;
		surfaceInfo.normalLS              = hitPayload.surfaceNormal;
		surfaceInfo.transformIndex        = hitPayload.transformIndex;
		surfaceInfo.tangentLS             = hitPayload.surfaceTangent;
		surfaceInfo.texcoord              = hitPayload.texcoord;
		surfaceInfo.imageCoordLinearIndex = rayPath.imageCoordLinearIndex;
		surfaceInfo.currentPathLength     = rayPath.pathLength + 1;
		surfaceInfo.inRayDir              = rayPath.directionWS;
		surfaceInfo.inIoR                 = rayPath.indexOfRefraction;
		surfaceInfo.modulation            = rayPath.modulation;
		surfaceInfo._pad0                 = 0;
	#endif // OCTAHEDRAL
#endif // WAVEFRONT_SOA
		
		uint queueIx = hitPayload.materialID - 1; // Valid materialID starts from 1.
		
		uint nextPathIx;
		InterlockedAdd(rwEvalMaterialPoolCounterBuffers[queueIx][0], 1, nextPathIx);
#if WAVEFRONT_SOA
		rwEvalMaterialPoolBuffers_SoA0[queueIx][nextPathIx] = surfaceInfo_SoA0;
		rwEvalMaterialPoolBuffers_SoA1[queueIx][nextPathIx] = surfaceInfo_SoA1;
		rwEvalMaterialPoolBuffers_SoA2[queueIx][nextPathIx] = surfaceInfo_SoA2;
		rwEvalMaterialPoolBuffers_SoA3[queueIx][nextPathIx] = surfaceInfo_SoA3;
		rwEvalMaterialPoolBuffers_SoA4[queueIx][nextPathIx] = surfaceInfo_SoA4;
#else
		rwEvalMaterialPoolBuffers[queueIx][nextPathIx] = surfaceInfo;
#endif
	}
}

[shader("closesthit")]
void MainClosestHit(inout RayPayload payload, in IntersectionAttributes attr)
{
	uint objectID = g_hitGroupCB.objectID;
	uint instanceID = InstanceID();
	GPUSceneItem sceneItem = gpuSceneBuffer.Load(objectID);
	GPUSceneTransform transform = transformBuffer.Load(sceneItem.transformIndex + instanceID);
	MaterialCommonHeader materialHeader = materialBuffer.Load<MaterialCommonHeader>(sceneItem.materialBufferOffset);

	hwrt::PrimitiveHitResult hitResult = hwrt::onPrimitiveHit(
		PrimitiveIndex(), attr.barycentrics, sceneItem, transform, gVertexBuffer, gIndexBuffer);
	
	// Output payload
	payload.surfaceNormal        = hitResult.surfaceNormal;
	payload.hitTime              = RayTCurrent();
	payload.surfaceTangent       = hitResult.surfaceTangent;
	payload.texcoord             = hitResult.texcoord;
	payload.objectID             = objectID;
	payload.materialID           = materialHeader.materialID;
	payload.materialBufferOffset = sceneItem.materialBufferOffset;
	payload.transformIndex       = sceneItem.transformIndex + instanceID;
}

[shader("miss")]
void MainMiss(inout RayPayload payload)
{
	payload.hitTime       = -1.0;
	payload.objectID      = OBJECT_ID_NONE;
}
