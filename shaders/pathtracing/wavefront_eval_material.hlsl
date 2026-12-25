#include "../common.hlsl"
#include "../bsdf.hlsl"
#include "../material_eval.hlsl"
#include "../raytracing_common.hlsl"
#include "wavefront_common.hlsl"

#define NUM_THREADS               64
#define RANDOM_SEQUENCE_LENGTH    (64 * 64)
#define SURFACE_NORMAL_OFFSET     0.001
#define REFRACTION_START_OFFSET   0.01

// #wip: Define OCTAHEDRAL
#define OCTAHEDRAL 1

#if !defined(EXTENSION_PATH_STREAM_COMPACTION)
	#error EXTENSION_PATH_STREAM_COMPACTION should be 0 or 1
#endif

#if !defined(EVAL_MATERIAL_ID)
	#error EVAL_MATERIAL_ID is undefined
#endif

struct PassUniform
{
	float4 randFloats0[RANDOM_SEQUENCE_LENGTH / 4];
	float4 randFloats1[RANDOM_SEQUENCE_LENGTH / 4];
	uint   renderTargetWidth;
	uint   renderTargetHeight;
};

ConstantBuffer<PassUniform>                     passUniform;
StructuredBuffer<wavefront::SurfaceHitInfo>     evalMaterialPoolBuffer;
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

[numthreads(NUM_THREADS, 1, 1)]
void mainCS(uint3 tid : SV_DispatchThreadID)
{
	uint pathIx = tid.x;
	uint totalPathCount = evalMaterialPoolCounterBuffer.Load(0);
	if (pathIx >= totalPathCount)
	{
		return;
	}

	wavefront::SurfaceHitInfo surfaceInfo = evalMaterialPoolBuffer.Load(pathIx);
	GPUSceneTransform transform = transformBuffer.Load(surfaceInfo.transformIndex);
#if OCTAHEDRAL
	float3 normalLS = octahedral::decode(surfaceInfo.encodedNormalLS);
	float4 tangentLS = float4(octahedral::decode(surfaceInfo.encodedTangentLS), 1.0);
#else
	float3 normalLS = surfaceInfo.normalLS;
	float4 tangentLS = surfaceInfo.tangentLS;
#endif
	
	uint imageCoordX = (surfaceInfo.imageCoordLinearIndex % passUniform.renderTargetWidth);
	uint imageCoordY = (surfaceInfo.imageCoordLinearIndex / passUniform.renderTargetWidth);
	uint2 imageCoord = uint2(imageCoordX, imageCoordY);
	
	MaterialEvalInput materialInput;
	materialInput.texcoord             = surfaceInfo.texcoord;
	materialInput.materialBuffer       = materialBuffer;
	materialInput.materialBufferOffset = surfaceInfo.materialBufferOffset;
	materialInput.bindlessTextures     = bindlessTextures;
	materialInput.albedoSampler        = albedoSampler;
	
	MaterialOutput_DefaultLit material;
	MicrofacetBRDFOutput brdfOutput;
	float3 nextRayOffset = 0;
#if EVAL_MATERIAL_ID == MATERIAL_ID_DEFAULT_LIT
	material = evaluateMaterial_1(materialInput);
	float3 normalWS = applyNormalMap(normalLS, tangentLS, material.normalMap, transform.localToWorld);
	float2 randoms = getRandoms(imageCoord, surfaceInfo.currentPathLength);
	
	brdfOutput = hwrt::evaluateDefaultLit(
		surfaceInfo.inRayDir, normalWS,
		material.albedo, material.roughness,
		material.metalMask, randoms);
	
	nextRayOffset = SURFACE_NORMAL_OFFSET * normalWS;
#elif EVAL_MATERIAL_ID == MATERIAL_ID_GLASS
	material = evaluateMaterial_2(materialInput);
	float3 normalWS = applyNormalMap(normalLS, tangentLS, material.normalMap, transform.localToWorld);
	
	brdfOutput = hwrt::evaluateGlass(surfaceInfo.inRayDir, normalWS,
		surfaceInfo.inIoR, material.indexOfRefraction, material.transmittance);

	nextRayOffset = REFRACTION_START_OFFSET * brdfOutput.outRayDir;
#elif EVAL_MATERIAL_ID == MATERIAL_ID_TEMP_COMPLEX
	material = evaluateMaterial_3(materialInput);
	float3 normalWS = applyNormalMap(normalLS, tangentLS, material.normalMap, transform.localToWorld);
	float2 randoms = getRandoms(imageCoord, surfaceInfo.currentPathLength);
	
	brdfOutput = hwrt::evaluateDefaultLit(
		surfaceInfo.inRayDir, normalWS,
		material.albedo, material.roughness,
		material.metalMask, randoms);
	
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
		float3 emission = surfaceInfo.modulation * material.emission;
		
		if (surfaceInfo.currentPathLength <= 1)
		{
			float4 lighting = rwLightingBuffer0[surfaceInfo.imageCoordLinearIndex];
			lighting.xyz += emission;
			rwLightingBuffer0[surfaceInfo.imageCoordLinearIndex] = lighting;
		}
		else
		{
			float4 lighting = rwLightingBuffer1[surfaceInfo.imageCoordLinearIndex];
			lighting.xyz += emission;
			rwLightingBuffer1[surfaceInfo.imageCoordLinearIndex] = lighting;
		}
	}
	
	// Cosine-weighted sampling, so no cosine term.
	float3 newModulation = surfaceInfo.modulation * (brdfOutput.diffuseReflectance + brdfOutput.specularReflectance) / brdfOutput.pdf;
	
	// Write to extension path buffer for Next Event Estimation.
	{
		wavefront::ExtensionRayPath extensionRay;
		extensionRay.positionWS            = surfaceInfo.positionWS;
		extensionRay.imageCoordLinearIndex = surfaceInfo.imageCoordLinearIndex;
		extensionRay.surfaceNormalWS       = normalWS;
		extensionRay.pathLength            = surfaceInfo.currentPathLength;
		extensionRay.modulation            = newModulation;
		extensionRay._pad0                 = 0;
		
#if EXTENSION_PATH_STREAM_COMPACTION
		rwExtensionPathBuffer[surfaceInfo.imageCoordLinearIndex] = extensionRay;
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
		nextPath.positionWS            = surfaceInfo.positionWS + nextRayOffset;
		nextPath.pathLength            = surfaceInfo.currentPathLength + 1;
		nextPath.directionWS           = brdfOutput.outRayDir;
		nextPath.indexOfRefraction     = material.indexOfRefraction;
		nextPath.modulation            = newModulation;
		nextPath.imageCoordLinearIndex = surfaceInfo.imageCoordLinearIndex;
		
		uint pathIx;
		InterlockedAdd(rwNextPathCounterBuffer[0], 1, pathIx);
		rwNextPathBuffer[pathIx] = nextPath;
	}
}
