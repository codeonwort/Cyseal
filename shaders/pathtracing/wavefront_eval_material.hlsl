#include "../common.hlsl"
#include "../bsdf.hlsl"
#include "../material_eval.hlsl"
#include "../raytracing_common.hlsl"
#include "wavefront_common.hlsl"

#define NUM_THREADS               64
#define RANDOM_SEQUENCE_LENGTH    (64 * 64)
#define SURFACE_NORMAL_OFFSET     0.001
#define REFRACTION_START_OFFSET   0.01

#if !defined(WAVEFRONT_SOA)
	#error WAVEFRONT_SOA should be defined as 0 or 1
#endif

#if !defined(EXTENSION_PATH_STREAM_COMPACTION)
	#error EXTENSION_PATH_STREAM_COMPACTION should be 0 or 1
#endif

#if !defined(EVAL_MATERIAL_ID)
	#error EVAL_MATERIAL_ID is undefined
#endif

struct PushConstants
{
	uint sppIndex;
};

struct PassUniform
{
	float4 randFloats0[RANDOM_SEQUENCE_LENGTH / 4];
	float4 randFloats1[RANDOM_SEQUENCE_LENGTH / 4];
	uint   renderTargetWidth;
	uint   renderTargetHeight;
};

[[vk::push_constant]]
ConstantBuffer<PushConstants>                   pushConstants;

ConstantBuffer<PassUniform>                     passUniform;
#if WAVEFRONT_SOA
StructuredBuffer<wavefront::SurfaceHitInfo_SoA0> evalMaterialPoolBuffer_SoA0;
StructuredBuffer<wavefront::SurfaceHitInfo_SoA1> evalMaterialPoolBuffer_SoA1;
StructuredBuffer<wavefront::SurfaceHitInfo_SoA2> evalMaterialPoolBuffer_SoA2;
StructuredBuffer<wavefront::SurfaceHitInfo_SoA3> evalMaterialPoolBuffer_SoA3;
StructuredBuffer<wavefront::SurfaceHitInfo_SoA4> evalMaterialPoolBuffer_SoA4;
#else
StructuredBuffer<wavefront::SurfaceHitInfo>     evalMaterialPoolBuffer;
#endif
Buffer<uint>                                    evalMaterialPoolCounterBuffer;
StructuredBuffer<GPUSceneTransform>             transformBuffer;
ByteAddressBuffer                               materialBuffer;
RWStructuredBuffer<wavefront::RayPath>          rwNextPathBuffer;
RWStructuredBuffer<uint>                        rwNextPathCounterBuffer;
RWStructuredBuffer<wavefront::ExtensionRayPath> rwExtensionPathBuffer;
#if !EXTENSION_PATH_STREAM_COMPACTION
RWStructuredBuffer<uint>                        rwExtensionPathCounterBuffer;
#endif
RWStructuredBuffer<float4>                      rwLightingBuffer0;
RWStructuredBuffer<float4>                      rwLightingBuffer1;

// Material textures
Texture2D bindlessTextures[MAX_BINDLESS_TEXTURES] : register(t0, space1);

SamplerState albedoSampler : register(s0, space0);

// ---------------------------------------------------------
// Shader stages

float2 getRandoms(uint2 texel, uint bounce, uint sppIndex)
{
	uint first = texel.x + passUniform.renderTargetWidth * texel.y;
	
	// Correlation is too obvious when render resolution is multiple of RANDOM_SEQUENCE_WIDTH and/or RANDOM_SEQUENCE_HEIGHT.
	// Try to randomize it.
	first = first + (first & 0x3F) * (texel.x * 13 + texel.y + 19);
	
	uint seq0 = (first + bounce + (first & 0x3F) * sppIndex) % RANDOM_SEQUENCE_LENGTH;
	uint seq1 = (first + bounce + (first & 0x3F) * sppIndex) % RANDOM_SEQUENCE_LENGTH;
	float rand0 = passUniform.randFloats0[seq0 / 4][seq0 % 4];
	float rand1 = passUniform.randFloats1[seq1 / 4][seq1 % 4];
	return float2(rand0, rand1);
}

[numthreads(NUM_THREADS, 1, 1)]
void mainCS(uint3 tid : SV_DispatchThreadID)
{
	uint pathIx = tid.x;
	uint totalPathCount = evalMaterialPoolCounterBuffer.Load(0);
	if (pathIx >= totalPathCount)
	{
		return;
	}

#if WAVEFRONT_SOA
	wavefront::SurfaceHitInfo_SoA0 surfaceInfo_SoA0 = evalMaterialPoolBuffer_SoA0.Load(pathIx);
	wavefront::SurfaceHitInfo_SoA1 surfaceInfo_SoA1 = evalMaterialPoolBuffer_SoA1.Load(pathIx);
	wavefront::SurfaceHitInfo_SoA2 surfaceInfo_SoA2 = evalMaterialPoolBuffer_SoA2.Load(pathIx);
	wavefront::SurfaceHitInfo_SoA3 surfaceInfo_SoA3 = evalMaterialPoolBuffer_SoA3.Load(pathIx);
	wavefront::SurfaceHitInfo_SoA4 surfaceInfo_SoA4 = evalMaterialPoolBuffer_SoA4.Load(pathIx);
	
	GPUSceneTransform transform = transformBuffer.Load(surfaceInfo_SoA1.transformIndex);
	float3 positionWS           = surfaceInfo_SoA0.positionWS;
	float inIoR                 = surfaceInfo_SoA0.inIoR;
	float3 normalLS             = octahedral::decode(surfaceInfo_SoA2.encodedNormalLS);
	float4 tangentLS            = float4(octahedral::decode(surfaceInfo_SoA2.encodedTangentLS), 1.0);
	uint materialBufferOffset   = surfaceInfo_SoA1.materialBufferOffset;
	uint imageCoordLinearIndex  = surfaceInfo_SoA1.imageCoordLinearIndex;
	uint currentPathLength      = surfaceInfo_SoA1.pathLength;
	float2 texcoord             = surfaceInfo_SoA3.texcoord;
	float3 inRayDir             = octahedral::decode(surfaceInfo_SoA3.encodedInRayDir);
	float3 modulation           = surfaceInfo_SoA4.modulation;
#else
	wavefront::SurfaceHitInfo surfaceInfo = evalMaterialPoolBuffer.Load(pathIx);
	
	GPUSceneTransform transform = transformBuffer.Load(surfaceInfo.transformIndex);
	float3 normalLS             = octahedral::decode(surfaceInfo.encodedNormalLS);
	float4 tangentLS            = float4(octahedral::decode(surfaceInfo.encodedTangentLS), 1.0);
	float3 positionWS           = surfaceInfo.positionWS;
	uint materialBufferOffset   = surfaceInfo.materialBufferOffset;
	uint imageCoordLinearIndex  = surfaceInfo.imageCoordLinearIndex;
	uint currentPathLength      = surfaceInfo.currentPathLength;
	float2 texcoord             = surfaceInfo.texcoord;
	float3 inRayDir             = surfaceInfo.inRayDir;
	float inIoR                 = surfaceInfo.inIoR;
	float3 modulation           = surfaceInfo.modulation;
#endif // WAVEFRONT_SOA
	
	uint imageCoordX = (imageCoordLinearIndex % passUniform.renderTargetWidth);
	uint imageCoordY = (imageCoordLinearIndex / passUniform.renderTargetWidth);
	uint2 imageCoord = uint2(imageCoordX, imageCoordY);
	
	MaterialEvalInput materialInput;
	materialInput.texcoord             = texcoord;
	materialInput.materialBuffer       = materialBuffer;
	materialInput.materialBufferOffset = materialBufferOffset;
	materialInput.bindlessTextures     = bindlessTextures;
	materialInput.albedoSampler        = albedoSampler;
	
	MaterialOutput_DefaultLit material;
	MicrofacetBRDFOutput brdfOutput;
	float3 nextRayOffset = 0;
#if EVAL_MATERIAL_ID == MATERIAL_ID_DEFAULT_LIT
	material = evaluateMaterial_1(materialInput);
	float3 normalWS = applyNormalMap(normalLS, tangentLS, material.normalMap, transform.localToWorld);
	float2 randoms = getRandoms(imageCoord, currentPathLength, pushConstants.sppIndex);
	
	brdfOutput = hwrt::evaluateDefaultLit(
		inRayDir, normalWS, material.albedo, material.roughness, material.metalMask, randoms);
	
	nextRayOffset = SURFACE_NORMAL_OFFSET * normalWS;
#elif EVAL_MATERIAL_ID == MATERIAL_ID_GLASS
	material = evaluateMaterial_2(materialInput);
	float3 normalWS = applyNormalMap(normalLS, tangentLS, material.normalMap, transform.localToWorld);
	
	brdfOutput = hwrt::evaluateGlass(inRayDir, normalWS, inIoR, material.indexOfRefraction, material.transmittance);

	nextRayOffset = REFRACTION_START_OFFSET * brdfOutput.outRayDir;
#elif EVAL_MATERIAL_ID == MATERIAL_ID_TEMP_COMPLEX
	material = evaluateMaterial_3(materialInput);
	float3 normalWS = applyNormalMap(normalLS, tangentLS, material.normalMap, transform.localToWorld);
	float2 randoms = getRandoms(imageCoord, currentPathLength, pushConstants.sppIndex);
	
	brdfOutput = hwrt::evaluateDefaultLit(
		inRayDir, normalWS, material.albedo, material.roughness, material.metalMask, randoms);
	
	nextRayOffset = SURFACE_NORMAL_OFFSET * normalWS;
#else
	#error Invalid material ID
#endif
	
	// #todo-pathtracing: Sometimes surface normal is NaN so brdfOutput is also NaN.
	if (microfacetBRDFOutputHasNaN(brdfOutput))
	{
		brdfOutput.pdf = 0.0;
	}
	
	// #todo-wavefront: Extract into a separate kernel?
	if (any(material.emission > 0))
	{
		float3 emission = modulation * material.emission;
		
		if (currentPathLength <= 1)
		{
			float4 lighting = rwLightingBuffer0[imageCoordLinearIndex];
			lighting.xyz += emission;
			rwLightingBuffer0[imageCoordLinearIndex] = lighting;
		}
		else
		{
			float4 lighting = rwLightingBuffer1[imageCoordLinearIndex];
			lighting.xyz += emission;
			rwLightingBuffer1[imageCoordLinearIndex] = lighting;
		}
	}
	
	// Cosine-weighted sampling, so no cosine term.
	float3 newModulation = modulation * (brdfOutput.diffuseReflectance + brdfOutput.specularReflectance) / brdfOutput.pdf;
	
	// Write to extension path buffer for Next Event Estimation.
	{
		wavefront::ExtensionRayPath extensionRay;
		extensionRay.positionWS            = positionWS;
		extensionRay.imageCoordLinearIndex = imageCoordLinearIndex;
		extensionRay.surfaceNormalWS       = normalWS;
		extensionRay.pathLength            = currentPathLength;
		extensionRay.modulation            = newModulation;
		extensionRay._pad0                 = 0;
		
#if EXTENSION_PATH_STREAM_COMPACTION
		rwExtensionPathBuffer[imageCoordLinearIndex] = extensionRay;
#else
		uint extensionPathIx;
		InterlockedAdd(rwExtensionPathCounterBuffer[0], 1, extensionPathIx);
		rwExtensionPathBuffer[extensionPathIx] = extensionRay;
#endif
		
	}
	
	// Generate new rays starting from surface hit point.
	if (brdfOutput.pdf > 0.0)
	{
		wavefront::RayPath nextPath;
		nextPath.positionWS            = positionWS + nextRayOffset;
		nextPath.pathLength            = currentPathLength + 1;
		nextPath.directionWS           = brdfOutput.outRayDir;
		nextPath.indexOfRefraction     = material.indexOfRefraction;
		nextPath.modulation            = newModulation;
		nextPath.imageCoordLinearIndex = imageCoordLinearIndex;
		
		uint pathIx;
		InterlockedAdd(rwNextPathCounterBuffer[0], 1, pathIx);
		rwNextPathBuffer[pathIx] = nextPath;
	}
}
