// https://learn.microsoft.com/en-us/windows/win32/direct3d12/direct3d-12-raytracing-hlsl-reference

#include "common.hlsl"
#include "raytracing_common.hlsl"
#include "material_eval.hlsl"

//#ifndef SHADER_STAGE
//    #error Definition of SHADER_STAGE must be provided
//#endif
//#define SHADER_STAGE_RAYGEN     1
//#define SHADER_STAGE_CLOSESTHIT 2
//#define SHADER_STAGE_MISS       3

// ---------------------------------------------------------

#define OBJECT_ID_NONE            0xffff

// Set TMin to a non-zero small value to avoid aliasing issues due to floating point errors.
// TMin should be kept small to prevent missing geometry at close contact areas.
// #todo-shadows: Bad shadow masks on sphere surfaces :(
#define RAYGEN_T_MIN              0.05
#define RAYGEN_T_MAX              10000.0
#define SURFACE_NORMAL_OFFSET     0.05

struct VertexAttributes
{
	float3 normal;
	float2 texcoord;
};

struct HitGroupPushConstants
{
	uint objectID;
};

// ---------------------------------------------------------
// Global root signature

ConstantBuffer<SceneUniform>            sceneUniform            : register(b0, space0);
ByteAddressBuffer                       gIndexBuffer            : register(t0, space0);
ByteAddressBuffer                       gVertexBuffer           : register(t1, space0);
StructuredBuffer<GPUSceneItem>          gpuSceneBuffer          : register(t2, space0);
StructuredBuffer<GPUSceneTransform>     transformBuffer         : register(t3, space0);
ByteAddressBuffer                       materialBuffer          : register(t4, space0);
RaytracingAccelerationStructure         rtScene                 : register(t5, space0);
RWTexture2D<float>                      renderTarget            : register(u0, space0);

// Material resource binding
Texture2D bindlessTextures[MAX_BINDLESS_TEXTURES] : register(t0, space3); // bindless in another space

// Samplers
SamplerState albedoSampler : register(s0, space0);

// ---------------------------------------------------------
// Local root signature (any/closest hit)

[[vk::push_constant]]
ConstantBuffer<HitGroupPushConstants> g_hitGroupCB : register(b0, space2);

// ---------------------------------------------------------

// Should match with the definition in ray_traced_shadows.cpp.
typedef BuiltInTriangleIntersectionAttributes MyAttributes;

// Should match with the definition in ray_traced_shadows.cpp.
struct [raypayload] RayPayload
{
	float3 surfaceNormal : read(caller) : write(closesthit, miss);
	float  hitTime       : read(caller) : write(closesthit, miss);
	uint   objectID      : read(caller) : write(closesthit, miss);
};

RayPayload createRayPayload()
{
	RayPayload payload;
	payload.surfaceNormal = float3(0, 0, 0);
	payload.hitTime       = -1.0;
	payload.objectID      = OBJECT_ID_NONE;
	return payload;
}

void generateCameraRay(uint2 texel, out float3 origin, out float3 direction)
{
	float2 xy = float2(texel) + 0.5;
	float2 screenPos = (xy / DispatchRaysDimensions().xy) * 2.0 - 1.0;
	screenPos.y = -screenPos.y;

	float4 worldPos = mul(float4(screenPos, 0.0, 1.0), sceneUniform.viewProjInvMatrix);
	worldPos.xyz /= worldPos.w;

	origin = sceneUniform.cameraPosition.xyz;
	direction = normalize(worldPos.xyz - origin);
}

float traceShadowing(uint2 texel, float3 rayOrigin, float3 rayDir)
{
	RayPayload currentRayPayload = createRayPayload();

	RayDesc currentRay;
	currentRay.Origin = rayOrigin;
	currentRay.Direction = rayDir;
	currentRay.TMin = RAYGEN_T_MIN;
	currentRay.TMax = RAYGEN_T_MAX;

	bool bIsSkyPixel = false;

	// Shoot ray from camera to screen.
	{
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
			currentRay,
			currentRayPayload);

		// Hit the sky.
		if (currentRayPayload.objectID == OBJECT_ID_NONE)
		{
			bIsSkyPixel = true;
		}
	}

	if (bIsSkyPixel)
	{
		return 1.0;
	}
	
	// Or gather from neighbor pixels?
	if (any(isnan(currentRayPayload.surfaceNormal)))
	{
		return 0.0;
	}
	
	// Shoot ray from surface to Sun.
	float3 surfaceNormal = currentRayPayload.surfaceNormal;
	float3 surfacePosition = currentRayPayload.hitTime * currentRay.Direction + currentRay.Origin;
	currentRay.Origin = surfacePosition + SURFACE_NORMAL_OFFSET * surfaceNormal;
	currentRay.Direction = -(sceneUniform.sunDirection.xyz);
	//currentRay.TMin = RAYGEN_T_MIN;
	//currentRay.TMax = RAYGEN_T_MAX;
	{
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
			currentRay,
			currentRayPayload);
	
		// Hit the sky.
		if (currentRayPayload.objectID == OBJECT_ID_NONE)
		{
			bIsSkyPixel = true;
		}
	}
	
	return bIsSkyPixel ? 1.0 : 0.0;
}

[shader("raygeneration")]
void MainRaygen()
{
	uint2 texel = DispatchRaysIndex().xy;

	float3 cameraPosition, cameraToScreen;
	generateCameraRay(texel, cameraPosition, cameraToScreen);
	
	float shadowMask = traceShadowing(texel, cameraPosition, cameraToScreen);

	renderTarget[texel] = shadowMask;
}

[shader("anyhit")]
void MainAnyHit(inout RayPayload payload, in MyAttributes attr)
{
	uint objectID = g_hitGroupCB.objectID;
	uint instanceID = InstanceID();
	GPUSceneItem sceneItem = gpuSceneBuffer.Load(objectID);
	GPUSceneTransform transform = transformBuffer.Load(sceneItem.transformIndex + instanceID);
	
	hwrt::PrimitiveHitResult hitResult = hwrt::onPrimitiveHit(
		PrimitiveIndex(), attr.barycentrics, sceneItem, transform, gVertexBuffer, gIndexBuffer);
	
	MaterialEvalInput materialInput;
	materialInput.texcoord             = hitResult.texcoord;
	materialInput.materialBuffer       = materialBuffer;
	materialInput.materialBufferOffset = sceneItem.materialBufferOffset;
	materialInput.bindlessTextures     = bindlessTextures;
	materialInput.albedoSampler        = albedoSampler;
	MaterialOutput_DefaultLit material = evaluateMaterialUber(materialInput);
	
	if (material.alphaMask < 0.0)
	{
		IgnoreHit();
	}
	else
	{
		// NOTE: Do not invoke AcceptHitAndEndSearch() here. Any hits occur in random order,
		// just exit then closest hit will handle it.
	}
}

[shader("closesthit")]
void MainClosestHit(inout RayPayload payload, in MyAttributes attr)
{
	uint objectID = g_hitGroupCB.objectID;
	uint instanceID = InstanceID();
	GPUSceneItem sceneItem = gpuSceneBuffer.Load(objectID);
	GPUSceneTransform transform = transformBuffer.Load(sceneItem.transformIndex + instanceID);
	
	hwrt::PrimitiveHitResult hitResult = hwrt::onPrimitiveHit(
		PrimitiveIndex(), attr.barycentrics, sceneItem, transform, gVertexBuffer, gIndexBuffer);
	
	MaterialEvalInput materialInput;
	materialInput.texcoord             = hitResult.texcoord;
	materialInput.materialBuffer       = materialBuffer;
	materialInput.materialBufferOffset = sceneItem.materialBufferOffset;
	materialInput.bindlessTextures     = bindlessTextures;
	materialInput.albedoSampler        = albedoSampler;
	MaterialOutput_DefaultLit material = evaluateMaterialUber(materialInput);
	
	float3 normalWS = applyNormalMap(hitResult.surfaceNormal, hitResult.surfaceTangent, material.normalMap, transform.localToWorld);

	// Output payload
	payload.surfaceNormal = normalWS;
	payload.hitTime       = RayTCurrent();
	payload.objectID      = objectID;
}

[shader("miss")]
void MainMiss(inout RayPayload payload)
{
	payload.hitTime       = -1.0;
	payload.objectID      = OBJECT_ID_NONE;
}
