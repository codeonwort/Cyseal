#include "../common.hlsl"
#include "../bsdf.hlsl"
#include "../material_eval.hlsl"
#include "../raytracing_common.hlsl"
#include "wavefront_common.hlsl"

#define NUM_THREADS               64
#define RANDOM_SEQUENCE_LENGTH    (64 * 64)
#define SURFACE_NORMAL_OFFSET     0.001
#define REFRACTION_START_OFFSET   0.01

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

ConstantBuffer<SceneUniform>                    sceneUniform;
ConstantBuffer<PassUniform>                     passUniform;
StructuredBuffer<wavefront::SurfaceHitInfo>     evalMaterialPoolBuffer;
Buffer<uint>                                    evalMaterialPoolCounterBuffer;
StructuredBuffer<GPUSceneTransform>             transformBuffer;
ByteAddressBuffer                               materialBuffer;
RWStructuredBuffer<wavefront::RayPath>          rwNextPathBuffer;
RWStructuredBuffer<uint>                        rwNextPathCounterBuffer;
RWStructuredBuffer<wavefront::ExtensionRayPath> rwExtensionPathBuffer;
RWStructuredBuffer<uint>                        rwExtensionPathCounterBuffer;
RWStructuredBuffer<float>                       rwLightingBuffer0;
RWStructuredBuffer<float>                       rwLightingBuffer1;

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
	float3 normalWS = applyNormalMap(surfaceInfo.normalLS, surfaceInfo.tangentLS, material.normalMap, transform.localToWorld);
	float2 randoms = getRandoms(surfaceInfo.imageCoord, surfaceInfo.currentPathLength);
	
	brdfOutput = hwrt::evaluateDefaultLit(
		surfaceInfo.inRayDir, normalWS,
		material.albedo, material.roughness,
		material.metalMask, randoms);
	
	nextRayOffset = SURFACE_NORMAL_OFFSET * normalWS;
#elif EVAL_MATERIAL_ID == MATERIAL_ID_GLASS
	material = evaluateMaterial_2(materialInput);
	float3 normalWS = applyNormalMap(surfaceInfo.normalLS, surfaceInfo.tangentLS, material.normalMap, transform.localToWorld);
	
	brdfOutput = hwrt::evaluateGlass(surfaceInfo.inRayDir, normalWS,
		surfaceInfo.inIoR, material.indexOfRefraction, material.transmittance);

	nextRayOffset = REFRACTION_START_OFFSET * brdfOutput.outRayDir;
#elif EVAL_MATERIAL_ID == MATERIAL_ID_TEMP_COMPLEX
	material = evaluateMaterial_3(materialInput);
	float3 normalWS = applyNormalMap(surfaceInfo.normalLS, surfaceInfo.tangentLS, material.normalMap, transform.localToWorld);
	float2 randoms = getRandoms(surfaceInfo.imageCoord, surfaceInfo.currentPathLength);
	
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
		
		uint writeIx = surfaceInfo.imageCoord.y * passUniform.renderTargetWidth + surfaceInfo.imageCoord.x;
		writeIx *= 4;
		
		if (surfaceInfo.currentPathLength <= 1)
		{
			wavefront::atomicAddFloat(rwLightingBuffer0, writeIx + 0, emission.x);
			wavefront::atomicAddFloat(rwLightingBuffer0, writeIx + 1, emission.y);
			wavefront::atomicAddFloat(rwLightingBuffer0, writeIx + 2, emission.z);
		}
		else
		{
			wavefront::atomicAddFloat(rwLightingBuffer1, writeIx + 0, emission.x);
			wavefront::atomicAddFloat(rwLightingBuffer1, writeIx + 1, emission.y);
			wavefront::atomicAddFloat(rwLightingBuffer1, writeIx + 2, emission.z);
		}
	}
	
	// Cosine-weighted sampling, so no cosine term.
	float3 newModulation = surfaceInfo.modulation * (brdfOutput.diffuseReflectance + brdfOutput.specularReflectance) / brdfOutput.pdf;
	
	// Write to extension path buffer for Next Event Estimation.
	{
		wavefront::ExtensionRayPath extensionRay;
		extensionRay.positionWS      = surfaceInfo.positionWS;
		extensionRay.imageCoordX     = surfaceInfo.imageCoord.x;
		extensionRay.surfaceNormalWS = normalWS;
		extensionRay.imageCoordY     = surfaceInfo.imageCoord.y;
		extensionRay.modulation      = newModulation;
		extensionRay.pathLength      = surfaceInfo.currentPathLength;
		
		uint extensionPathIx;
		InterlockedAdd(rwExtensionPathCounterBuffer[0], 1, extensionPathIx);
		rwExtensionPathBuffer[extensionPathIx] = extensionRay;
	}
	
	// #wip: Why everything acts like mirror? Something wrong here?
	// FFFFFFFFFFFFFFFFFFFFFFFFFUUUUUUUUUUUUUUUUUUUUUUUUUUU passUniform was not bound on C++ side
	
	// Generate new rays starting from surface hit point.
	if (brdfOutput.pdf > 0.0)
	{
		wavefront::RayPath nextPath;
		nextPath.positionWS        = surfaceInfo.positionWS + nextRayOffset;
		nextPath.sobolSeed         = 0; // #todo-wavefront: Set sobol seed
		nextPath.directionWS       = brdfOutput.outRayDir;
		nextPath.indexOfRefraction = material.indexOfRefraction;
		nextPath.modulation        = newModulation;
		nextPath.pathLength        = surfaceInfo.currentPathLength + 1;
		nextPath.directLighting    = float3(0, 0, 0); // #todo-wavefront: Lighting is directly accumulated to lighting buffers, so don't need to transfer for now.
		nextPath.imageCoordX       = surfaceInfo.imageCoord.x;
		nextPath.indirectLighting  = float3(0, 0, 0); // #todo-wavefront: Lighting is directly accumulated to lighting buffers, so don't need to transfer for now.
		nextPath.imageCoordY       = surfaceInfo.imageCoord.y;
		
		uint pathIx;
		InterlockedAdd(rwNextPathCounterBuffer[0], 1, pathIx);
		rwNextPathBuffer[pathIx] = nextPath;
	}
}
