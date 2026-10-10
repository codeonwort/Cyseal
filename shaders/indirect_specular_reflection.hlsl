// https://learn.microsoft.com/en-us/windows/win32/direct3d12/direct3d-12-raytracing-hlsl-reference

#include "common.hlsl"
#include "raytracing_common.hlsl"
#include "bsdf.hlsl"

//#ifndef SHADER_STAGE
//    #error Definition of SHADER_STAGE must be provided
//#endif
//#define SHADER_STAGE_RAYGEN     1
//#define SHADER_STAGE_CLOSESTHIT 2
//#define SHADER_STAGE_MISS       3

#define DEBUG_MODE_NONE                                     0
#define DEBUG_MODE_REFLECTED_DIRECTION_ON_PRIMARY_HIT       1
#define DEBUG_MODE_ALBEDO_ON_SECONDARY_HIT                  2

// ---------------------------------------------------------

#ifndef ENABLE_DEBUG_MODE
	#define ENABLE_DEBUG_MODE     0
#endif

// Should match with INDIRECT_DISPATCH_RAYS in C++ side.
#define INDIRECT_DISPATCH_RAYS    1

#define OBJECT_ID_NONE            0xffff

// Set TMin to a non-zero small value to avoid aliasing issues due to floating - point errors.
// TMin should be kept small to prevent missing geometry at close contact areas.
// #todo: See 'Ray Tracing Gems' series.
#define RAYGEN_T_MIN              0.001
#define RAYGEN_T_MAX              10000.0
// Default limit, could be increased when hitting mirror or glass.
#define MAX_PATH_LEN              2
#define MIRROR_EXTRA_LEN          1
#define FORCE_MIRROR_EXTRA_LEN    3
#define GLASS_EXTRA_LEN           2
#define SURFACE_NORMAL_OFFSET     0.001
// Precision of world position from scene depth is bad; need more bias.
#define GBUFFER_NORMAL_OFFSET     0.05
#define REFRACTION_START_OFFSET   0.1

// Sky pass will write sky pixels. (Not supported when using indirect dispatch where not all pixels are written)
#define WRITE_SKY_PIXEL           (0 && !INDIRECT_DISPATCH_RAYS)
// Temp boost sky light.
#define SKYBOX_BOOST              1.0

#define RANDOM_SEQUENCE_WIDTH     64
#define RANDOM_SEQUENCE_HEIGHT    64
#define RANDOM_SEQUENCE_LENGTH    (RANDOM_SEQUENCE_WIDTH * RANDOM_SEQUENCE_HEIGHT)

// Limit history count for glossy reflection mode.
#define MAX_GLOSSY_HISTORY        64

// EIndirectSpecularMode
#define TRACE_DISABLED            0
#define TRACE_FORCE_MIRROR        1
#define TRACE_BRDF                2

struct PassUniform
{
	float4      randFloats0[RANDOM_SEQUENCE_LENGTH / 4];
	float4      randFloats1[RANDOM_SEQUENCE_LENGTH / 4];
	uint        renderTargetWidth;
	uint        renderTargetHeight;
	uint        traceMode;
	uint        debugMode;
};

struct ClosestHitPushConstants
{
	uint objectID;
};

// ---------------------------------------------------------
// Global root signature

ConstantBuffer<SceneUniform>            sceneUniform          : register(b0, space0);
ConstantBuffer<PassUniform>             passUniform           : register(b1, space0);
ByteAddressBuffer                       gIndexBuffer          : register(t0, space0);
ByteAddressBuffer                       gVertexBuffer         : register(t1, space0);
StructuredBuffer<GPUSceneItem>          gpuSceneBuffer        : register(t2, space0);
StructuredBuffer<GPUSceneTransform>     transformBuffer       : register(t3, space0);
ByteAddressBuffer                       materialBuffer        : register(t4, space0);
RaytracingAccelerationStructure         rtScene               : register(t5, space0);
TextureCube                             skybox                : register(t6, space0);
Texture2D<GBUFFER0_DATATYPE>            gbuffer0              : register(t7, space0);
Texture2D<GBUFFER1_DATATYPE>            gbuffer1              : register(t8, space0);
Texture2D<GBUFFER2_DATATYPE>            gbuffer2              : register(t9, space0);
Texture2D                               sceneDepthTexture     : register(t10, space0);
RWTexture2D<float4>                     rwRaytracingTexture   : register(u0, space0);
// For AMD reflection denoiser
RWTexture2D<float4>                     rwRadianceTexture     : register(u1, space0);
RWTexture2D<float>                      rwVarianceTexture     : register(u2, space0);
#if INDIRECT_DISPATCH_RAYS
RWStructuredBuffer<uint>                rwTileCoordBuffer     : register(u3, space0);
#endif

// Material resource binding
#define TEMP_MAX_SRVS 1024
Texture2D bindlessTextures[TEMP_MAX_SRVS] : register(t0, space3); // bindless in another space

// Samplers
SamplerState albedoSampler : register(s0, space0);
SamplerState skyboxSampler : register(s1, space0);
SamplerState linearSampler : register(s2, space0);

uint getDebugMode() { return passUniform.debugMode; }

uint2 unpackCurrentTexel(uint2 dispatchRaysIndex)
{
#if INDIRECT_DISPATCH_RAYS
	uint packed = rwTileCoordBuffer[dispatchRaysIndex.x];
	uint2 coord = uint2(packed & 0xffff, (packed >> 16) & 0xffff);
	coord += uint2(dispatchRaysIndex.y % 8, dispatchRaysIndex.y / 8);
	return coord;
#else
	return dispatchRaysIndex;
#endif
}

// ---------------------------------------------------------
// Local root signature (closest hit)

[[vk::push_constant]]
ConstantBuffer<ClosestHitPushConstants> g_closestHitCB : register(b0, space2);

// ---------------------------------------------------------

// #todo: For triangle primitives only. Need to support user-defined attrib for procedural primitives.
typedef BuiltInTriangleIntersectionAttributes IntersectionAttributes;

struct [raypayload] RayPayload
{
	float3 surfaceNormal     : read(caller) : write(closesthit, miss);
	float  roughness         : read(caller) : write(closesthit, miss);

	float3 albedo            : read(caller) : write(closesthit, miss);
	float  hitTime           : read(caller) : write(closesthit, miss);

	float3 emission          : read(caller) : write(closesthit, miss);
	uint   objectID          : read(caller) : write(closesthit, miss);

	float  metalMask         : read(caller) : write(closesthit, miss);
	uint   materialID        : read(caller) : write(closesthit, miss);
	float  indexOfRefraction : read(caller) : write(closesthit, miss);
	uint   _pad0             : read()       : write();

	float3 transmittance     : read(caller) : write(closesthit, miss);
	uint   _pad1             : read()       : write();
};

RayPayload createRayPayload()
{
	RayPayload payload;
	payload.surfaceNormal     = float3(0, 0, 0);
	payload.roughness         = 1.0;
	payload.albedo            = float3(0, 0, 0);
	payload.hitTime           = -1.0;
	payload.emission          = float3(0, 0, 0);
	payload.objectID          = OBJECT_ID_NONE;
	payload.metalMask         = 0.0f;
	payload.materialID        = MATERIAL_ID_NONE;
	payload.indexOfRefraction = IOR_AIR;
	payload.transmittance     = float3(0, 0, 0);
	return payload;
}

float2 getScreenResolution()
{
	return float2(passUniform.renderTargetWidth, passUniform.renderTargetHeight);
}

float2 getScreenUV(uint2 texel)
{
	return (float2(texel) + float2(0.5, 0.5)) / getScreenResolution();
}

float2 getRandoms(uint2 texel, uint bounce)
{
	uint first = texel.x + passUniform.renderTargetWidth * texel.y;
	
	// Correlation is too obvious when render resolution is multiple of RANDOM_SEQUENCE_WIDTH and/or RANDOM_SEQUENCE_HEIGHT.
	// Try to randomize it.
	first = first + (first & 0x3F) * (texel.x * 13 + texel.y + 19);
	
	uint seq0 = (first + bounce) % RANDOM_SEQUENCE_LENGTH;
	uint seq1 = (first + bounce) % RANDOM_SEQUENCE_LENGTH;
	float rand0 = passUniform.randFloats0[seq0 / 4][seq0 % 4];
	float rand1 = passUniform.randFloats1[seq1 / 4][seq1 % 4];
	return float2(rand0, rand1);
}

// ---------------------------------------------------------
// Light sampling

float3 sampleSky(float3 dir)
{
	return SKYBOX_BOOST * skybox.SampleLevel(skyboxSampler, dir, 0.0).rgb;
}

float3 traceSun(float3 rayOrigin, float3 surfaceNormal)
{
	RayPayload rayPayload = createRayPayload();

	RayDesc rayDesc;
	rayDesc.Origin = rayOrigin;
	rayDesc.Direction = -(sceneUniform.sunDirection.xyz);
	rayDesc.TMin = RAYGEN_T_MIN;
	rayDesc.TMax = RAYGEN_T_MAX;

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
		rayPayload);

	if (rayPayload.objectID == OBJECT_ID_NONE)
	{
		float NdotW = dot(sceneUniform.sunDirection.xyz, -surfaceNormal);
		return NdotW * sceneUniform.sunIlluminance;
	}

	return 0;
}

float3 traceLightSources(float3 rayOrigin, float3 surfaceNormal)
{
	float3 E = 0;
	
	// #todo: Pick one light source
	E += traceSun(rayOrigin, surfaceNormal);
	
	return E;
}

// ---------------------------------------------------------
// Material evaluation

MaterialOutput_DefaultLit evaluateMaterial(GPUSceneItem sceneItem, float2 texcoord)
{
	MaterialOutput_DefaultLit output;
	
	MaterialCommonHeader header = materialBuffer.Load<MaterialCommonHeader>(sceneItem.materialBufferOffset);
	uint materialID = header.materialID;
	
	if (materialID == MATERIAL_ID_DEFAULT_LIT)
	{
		Material_1 material = materialBuffer.Load<Material_1>(sceneItem.materialBufferOffset);

		Texture2D albedoTex = bindlessTextures[NonUniformResourceIndex(material.albedoTextureIndex)];
		float3 albedo = albedoTex.SampleLevel(albedoSampler, texcoord, 0.0).rgb;
		albedo *= material.albedoMultiplier.rgb;

		output.materialID         = material.materialID;
		output.pipelineFreeNumber = material.pipelineFreeNumber;
		output.pipelineKey        = material.pipelineKey;
		output.albedo             = albedo;
		output.roughness          = material.roughness;
		output.emission           = material.emission;
		output.metalMask          = material.metalMask;
		output.transmittance      = material.transmittance;
		output.indexOfRefraction  = material.indexOfRefraction;
	}
	else if (materialID == MATERIAL_ID_GLASS)
	{
		Material_2 material = materialBuffer.Load<Material_2>(sceneItem.materialBufferOffset);
		
		Texture2D albedoTex = bindlessTextures[NonUniformResourceIndex(material.albedoTextureIndex)];
		float3 albedo = albedoTex.SampleLevel(albedoSampler, texcoord, 0.0).rgb;
		albedo *= material.albedoMultiplier.rgb;
		
		output.materialID         = material.materialID;
		output.pipelineFreeNumber = material.pipelineFreeNumber;
		output.pipelineKey        = material.pipelineKey;
		output.albedo             = albedo;
		output.roughness          = material.roughness;
		output.emission           = material.emission;
		output.metalMask          = material.metalMask;
		output.transmittance      = material.transmittance;
		output.indexOfRefraction  = material.indexOfRefraction;
	}
	else if (materialID == MATERIAL_ID_TEMP_COMPLEX)
	{
		Material_3 material = materialBuffer.Load<Material_3>(sceneItem.materialBufferOffset);
		
		Texture2D albedoTex    = bindlessTextures[NonUniformResourceIndex(material.albedoTextureIndex)];
		Texture2D roughnessTex = bindlessTextures[NonUniformResourceIndex(material.roughnessTextureIndex)];
		Texture2D metalMaskTex = bindlessTextures[NonUniformResourceIndex(material.metalMaskTextureIndex)];
		
		output.materialID         = material.materialID;
		output.pipelineFreeNumber = material.pipelineFreeNumber;
		output.pipelineKey        = material.pipelineKey;
		output.albedo             = albedoTex.SampleLevel(albedoSampler, texcoord, 0.0).rgb;
		output.roughness          = roughnessTex.SampleLevel(albedoSampler, texcoord, 0.0).rgb;
		output.emission           = material.emission;
		output.metalMask          = metalMaskTex.SampleLevel(albedoSampler, texcoord, 0.0).rgb;
		output.transmittance      = material.transmittance;
		output.indexOfRefraction  = material.indexOfRefraction;
	}
	
	return output;
}

// ---------------------------------------------------------
// Shader stages

// {rayOrigin, rayDir} = ray that starts from gbuffer surface
// returns (xyz = radiance, w = ray length between gbuffer surface and next surface)
float4 traceIncomingRadiance(uint2 texel, float3 rayOrigin, float3 rayDir)
{
	RayPayload currentRayPayload = createRayPayload();
	float prevIoR = IOR_AIR; // #todo-refraction: Assume primary ray is always in air.
	float rayLength = 0.0;

	RayDesc currentRay;
	currentRay.Origin = rayOrigin;
	currentRay.Direction = rayDir;
	currentRay.TMin = RAYGEN_T_MIN;
	currentRay.TMax = RAYGEN_T_MAX;

	float3 Li = 0;
	float3 modulation = 1; // Accumulation of (brdf * cosine_term), better name?
	uint pathLen = 0;
	
	uint pathMaxLen = MAX_PATH_LEN;
	uint mirrorHitCount = 0, glassHitCount = 0;

	while (pathLen < pathMaxLen)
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

		const uint materialID = currentRayPayload.materialID;

		// Hit the sky. Sample the skybox.
		if (currentRayPayload.objectID == OBJECT_ID_NONE)
		{
			Li += modulation * sampleSky(currentRay.Direction);
			pathLen += 1;
			break;
		}

		// #todo: Sometimes surfaceNormal is NaN
		float3 surfaceNormal = currentRayPayload.surfaceNormal;

		float3 surfacePosition = currentRayPayload.hitTime * currentRay.Direction + currentRay.Origin;
		
		if (pathLen == 0 && currentRayPayload.objectID != OBJECT_ID_NONE)
		{
			rayLength = length(rayOrigin - surfacePosition);
		}
		
#if ENABLE_DEBUG_MODE
		if (getDebugMode() == DEBUG_MODE_ALBEDO_ON_SECONDARY_HIT)
		{
			return float4(currentRayPayload.albedo, rayLength);
		}
#endif

		float2 randoms = getRandoms(texel, pathLen);

		float3 nextRayOffset = 0;
		MicrofacetBRDFOutput brdfOutput;
		if (materialID == MATERIAL_ID_DEFAULT_LIT)
		{
			if (passUniform.traceMode == TRACE_BRDF)
			{
				brdfOutput = hwrt::evaluateDefaultLit(
					currentRay.Direction, surfaceNormal,
					currentRayPayload.albedo, currentRayPayload.roughness,
					currentRayPayload.metalMask, randoms);
				
				if (currentRayPayload.roughness < 0.01)
				{
					if (mirrorHitCount < MIRROR_EXTRA_LEN)
					{
						pathMaxLen += 1;
					}
					mirrorHitCount += 1;
				}
			}
			else if (passUniform.traceMode == TRACE_FORCE_MIRROR)
			{
				brdfOutput = hwrt::evaluateMirror(currentRay.Direction, surfaceNormal);
				if (mirrorHitCount < FORCE_MIRROR_EXTRA_LEN)
				{
					pathMaxLen += 1;
				}
				mirrorHitCount += 1;
			}
			nextRayOffset = SURFACE_NORMAL_OFFSET * surfaceNormal;
		}
		else if (materialID == MATERIAL_ID_GLASS)
		{
			brdfOutput = hwrt::evaluateGlass(currentRay.Direction, surfaceNormal,
				prevIoR, currentRayPayload.indexOfRefraction, currentRayPayload.transmittance);
			nextRayOffset = REFRACTION_START_OFFSET * brdfOutput.outRayDir;
			
			if (glassHitCount < GLASS_EXTRA_LEN)
			{
				pathMaxLen += 1;
			}
			glassHitCount += 1;
		}
		
		// #todo-raytracing: Sometimes surfaceNormal is NaN so brdfOutput is also NaN.
		if (microfacetBRDFOutputHasNaN(brdfOutput))
		{
			brdfOutput.pdf = 0.0;
		}

		if (brdfOutput.pdf <= 0.0)
		{
			break;
		}
		
		/*
		L = Le0 + brdf0 * dot0 * Lr0
		  = Le0 + brdf0 * dot0 * (Le1 + brdf1 * dot1 * Lr1)
		  = Le0 + brdf0 * dot0 * (Le1 + brdf1 * dot1 * (Le2 + brdf2 * dot2 * Lr2))
		  = Le0
			+ (brdf0 * dot0 * Le1)
			+ (brdf0 * dot0 * brdf1 * dot1) * Le2
			+ (brdf0 * dot0 * brdf1 * dot1 * brdf2 * dot2) * Lr2
		  = ...
		*/
		float3 inRadiance = traceLightSources(surfacePosition, surfaceNormal);
		float3 nextMod = modulation * (brdfOutput.diffuseReflectance + brdfOutput.specularReflectance) / brdfOutput.pdf;
		Li += (modulation * currentRayPayload.emission) + (nextMod * inRadiance);
		modulation = nextMod;

		// Construct next ray.
		currentRay.Origin = surfacePosition + nextRayOffset;
		currentRay.Direction = brdfOutput.outRayDir;
		//currentRay.TMin = RAYGEN_T_MIN;
		//currentRay.TMax = RAYGEN_T_MAX;
		prevIoR = currentRayPayload.indexOfRefraction;
		pathLen += 1;
	}

	return float4(Li, rayLength);
}

[shader("raygeneration")]
void MainRaygen()
{
	uint2 texel = unpackCurrentTexel(DispatchRaysIndex().xy);
	float2 screenUV = getScreenUV(texel);
	
	if (texel.x >= passUniform.renderTargetWidth || texel.y >= passUniform.renderTargetHeight)
	{
		return;
	}

	float sceneDepth = sceneDepthTexture.Load(int3(texel, 0)).r;
	float3 positionWS = getWorldPositionFromSceneDepth(screenUV, sceneDepth, sceneUniform.viewProjInvMatrix);
	float3 viewDirection = normalize(positionWS - sceneUniform.cameraPosition.xyz);
	float linearDepth = getLinearDepth(screenUV, sceneDepth, sceneUniform.projInvMatrix);

	if (sceneDepth == DEVICE_Z_FAR)
	{
#if WRITE_SKY_PIXEL
		float3 Wo = sampleSky(viewDirection, 0.0);
#else
		float3 Wo = 0;
#endif
		rwRaytracingTexture[texel] = float4(Wo, 0.0);
		rwRadianceTexture[texel] = float4(Wo, 0.0);
		rwVarianceTexture[texel] = 0.0;
		return;
	}

	GBUFFER0_DATATYPE gbuffer0Data = gbuffer0.Load(int3(texel, 0));
	GBUFFER1_DATATYPE gbuffer1Data = gbuffer1.Load(int3(texel, 0));
	GBUFFER2_DATATYPE gbuffer2Data = gbuffer2.Load(int3(texel, 0));
	GBufferData gbufferData = decodeGBuffers(gbuffer0Data, gbuffer1Data, gbuffer2Data);

	float3 albedo = gbufferData.albedo;
	float3 normalWS = normalize(gbufferData.normalWS);
	float roughness = gbufferData.roughness;
	float metalMask = gbufferData.metalMask;

	float2 randoms = getRandoms(texel, 0);

	// Consider only specular part for first indirect bounce, but consider both for further bounces.
	// Therefore it's L(D|S)SE path.
	float3 Wo = 0;
	float rayLength = 0.0;
	MicrofacetBRDFOutput brdfOutput;
	if (gbufferData.materialID == MATERIAL_ID_DEFAULT_LIT)
	{
		if (passUniform.traceMode == TRACE_BRDF)
		{
			brdfOutput = hwrt::evaluateDefaultLit(viewDirection, normalWS, albedo, roughness, metalMask, randoms);

			// #todo: Sometimes surfaceNormal is NaN so brdfOutput is also NaN.
			if (microfacetBRDFOutputHasNaN(brdfOutput)) brdfOutput.pdf = 0.0;
		}
		else if (passUniform.traceMode == TRACE_FORCE_MIRROR)
		{
			brdfOutput = hwrt::evaluateMirror(viewDirection, normalWS);
		}
		float3 relaxedPositionWS = normalWS * GBUFFER_NORMAL_OFFSET + positionWS;
		float4 LiAndRayLen = traceIncomingRadiance(texel, relaxedPositionWS, brdfOutput.outRayDir);
		
#if ENABLE_DEBUG_MODE
		Wo = LiAndRayLen.xyz;
		rayLength = LiAndRayLen.w;
#else
		Wo = (brdfOutput.specularReflectance / brdfOutput.pdf) * LiAndRayLen.xyz;
		rayLength = LiAndRayLen.w;
#endif
	}
	else if (gbufferData.materialID == MATERIAL_ID_GLASS)
	{
		float ior = gbufferData.indexOfRefraction;
		float3 transmittance = 1; // #todo-refraction: Read transmittance from gbuffer
		brdfOutput = hwrt::evaluateGlass(viewDirection, normalWS, IOR_AIR, ior, transmittance);

		float3 relaxedPositionWS = positionWS + (brdfOutput.outRayDir * REFRACTION_START_OFFSET);
		float4 LiAndRayLen = traceIncomingRadiance(texel, relaxedPositionWS, brdfOutput.outRayDir);

#if ENABLE_DEBUG_MODE
		Wo = LiAndRayLen.xyz;
		rayLength = LiAndRayLen.w;
#else
		Wo = (brdfOutput.specularReflectance / brdfOutput.pdf) * LiAndRayLen.xyz;
		rayLength = LiAndRayLen.w;
#endif
	}
	
	if (microfacetBRDFOutputIsInvalid(brdfOutput) || any(isnan(Wo)))
	{
		Wo = 0;
		rayLength = 0;
	}
	
#if ENABLE_DEBUG_MODE
	if (getDebugMode() == DEBUG_MODE_REFLECTED_DIRECTION_ON_PRIMARY_HIT)
	{
		float3 color = 0.5 + 0.5 * brdfOutput.outRayDir;
		rwRaytracingTexture[texel] = float4(color, rayLength);
		rwRadianceTexture[texel] = float4(color, rayLength);
		rwVarianceTexture[texel] = rayLength;
	}
	else if (getDebugMode() == DEBUG_MODE_ALBEDO_ON_SECONDARY_HIT)
	{
		rwRaytracingTexture[texel] = float4(Wo, rayLength);
		rwRadianceTexture[texel] = float4(Wo, rayLength);
		rwVarianceTexture[texel] = rayLength;
	}
#else
	// #todo-specular: If invalid sample was generated, then write Wo = 0 but temporal accumulation averages it anyway, so it could get darker.
	rwRaytracingTexture[texel] = float4(Wo, rayLength);
	rwRadianceTexture[texel] = float4(Wo, rayLength);
	rwVarianceTexture[texel] = rayLength;
#endif
}

[shader("closesthit")]
void MainClosestHit(inout RayPayload payload, in IntersectionAttributes attr)
{
	uint objectID = g_closestHitCB.objectID;
	uint instanceID = InstanceID();
	GPUSceneItem sceneItem = gpuSceneBuffer.Load(objectID);
	GPUSceneTransform transform = transformBuffer.Load(sceneItem.transformIndex + instanceID);

	hwrt::PrimitiveHitResult hitResult = hwrt::onPrimitiveHit(
		PrimitiveIndex(), attr.barycentrics, sceneItem, transform, gVertexBuffer, gIndexBuffer);
	
	MaterialOutput_DefaultLit material = evaluateMaterial(sceneItem, hitResult.texcoord);

	// Output payload
	payload.surfaceNormal     = hitResult.surfaceNormal;
	payload.roughness         = material.roughness;
	payload.albedo            = material.albedo;
	payload.hitTime           = RayTCurrent();
	payload.emission          = material.emission;
	payload.objectID          = objectID;
	payload.metalMask         = material.metalMask;
	payload.materialID        = material.materialID;
	payload.indexOfRefraction = material.indexOfRefraction;
	payload.transmittance     = material.transmittance;
}

[shader("miss")]
void MainMiss(inout RayPayload payload)
{
	payload.hitTime       = -1.0;
	payload.objectID      = OBJECT_ID_NONE;
}
