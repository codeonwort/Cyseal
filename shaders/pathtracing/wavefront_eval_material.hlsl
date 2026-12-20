#include "../common.hlsl"
#include "../bsdf.hlsl"
#include "../material_eval.hlsl"
#include "../raytracing_common.hlsl"
#include "wavefront_common.hlsl"

#define NUM_THREADS            64
#define RANDOM_SEQUENCE_LENGTH (64 * 64)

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

ConstantBuffer<SceneUniform>                sceneUniform;
ConstantBuffer<PassUniform>                 passUniform;
StructuredBuffer<wavefront::SurfaceHitInfo> pathPoolBuffer;
Buffer<uint>                                pathPoolCounterBuffer;
StructuredBuffer<GPUSceneTransform>         transformBuffer;
ByteAddressBuffer                           materialBuffer;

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
	uint totalPathCount = pathPoolCounterBuffer.Load(0);
	if (pathIx >= totalPathCount)
	{
		return;
	}

	wavefront::SurfaceHitInfo surfaceInfo = pathPoolBuffer.Load(pathIx);
	GPUSceneTransform transform = transformBuffer.Load(surfaceInfo.transformIndex);
	
	MaterialEvalInput materialInput;
	materialInput.texcoord             = surfaceInfo.texcoord;
	materialInput.materialBuffer       = materialBuffer;
	materialInput.materialBufferOffset = surfaceInfo.materialBufferOffset;
	materialInput.bindlessTextures     = bindlessTextures;
	materialInput.albedoSampler        = albedoSampler;
	
	MaterialOutput_DefaultLit material;
#if EVAL_MATERIAL_ID == MATERIAL_ID_DEFAULT_LIT
	material = evaluateMaterial_1(materialInput);
	
	float2 randoms = getRandoms(surfaceInfo.imageCoord, surfaceInfo.currentPathLength);
	
	// #wip: SurfaceHitInfo lacks of outgoing direction.
	//MicrofacetBRDFOutput brdfOutput = hwrt::evaluateDefaultLit(
	//	surfaceInfo.outRayDir, surfaceInfo.normalWS,
	//	material.albedo, material.roughness,
	//	material.metalMask, randoms);
#elif EVAL_MATERIAL_ID == MATERIAL_ID_GLASS
	material = evaluateMaterial_2(materialInput);
#elif EVAL_MATERIAL_ID == MATERIAL_ID_TEMP_COMPLEX
	material = evaluateMaterial_3(materialInput);
#else
	#error Invalid material ID
#endif
	
	float3 normalWS = applyNormalMap(surfaceInfo.normalWS, surfaceInfo.tangentWS, material.normalMap, transform.localToWorld);
	
	// #todo-wavefront: Sample incoming direction basd on material properties
}
