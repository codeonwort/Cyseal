#include "../common.hlsl"
#include "../material_eval.hlsl"
#include "wavefront_common.hlsl"

#define NUM_THREADS 64

#if !defined(EVAL_MATERIAL_ID)
	#error EVAL_MATERIAL_ID is undefined
#endif

struct PassUniform
{
	uint pad0;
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
