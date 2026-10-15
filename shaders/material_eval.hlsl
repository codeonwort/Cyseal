#include "material.hlsl"
#include "common.hlsl"

struct MaterialEvalInput
{
	float2            texcoord;
	ByteAddressBuffer materialBuffer;
	Texture2D         bindlessTextures[MAX_BINDLESS_TEXTURES];
	SamplerState      albedoSampler;
};

float3 applyNormalMap(float3 n, float4 t, float3 normalMap, float4x4 model)
{
	// #todo-material: HLSL has no inverse() and (float3x3)model is not what I expected ???
	//model = inverse(transpose(model)); // Cannot assure uniform scaling.
	
	if (t.w == 0.0) return normalize(mul(float4(n, 0.0), model).xyz);
	
	float3 T = normalize(mul(float4(t.xyz, 0.0), model).xyz);
	float3 N = normalize(mul(float4(n, 0.0), model).xyz);
	float3 B = cross(T, N);
	float3x3 TBN = float3x3(T, B, N);
	return mul(normalMap, TBN);
}

MaterialOutput_DefaultLit evaluateMaterial_1(GPUSceneItem sceneItem, MaterialEvalInput input)
{
	Material_1 material = input.materialBuffer.Load<Material_1>(sceneItem.materialBufferOffset);
	
	Texture2D albedoTex = input.bindlessTextures[NonUniformResourceIndex(material.albedoTextureIndex)];
	float3 albedo = albedoTex.SampleLevel(input.albedoSampler, input.texcoord, 0.0).rgb;
	albedo *= material.albedoMultiplier.rgb;
	
	MaterialOutput_DefaultLit output;
	output.materialID         = material.materialID;
	output.pipelineFreeNumber = material.pipelineFreeNumber;
	output.pipelineKey        = material.pipelineKey;
	output.albedo             = albedo;
	output.roughness          = material.roughness;
	output.emission           = material.emission;
	output.metalMask          = material.metalMask;
	output.transmittance      = material.transmittance;
	output.indexOfRefraction  = material.indexOfRefraction;
	output.normalMap          = float3(0, 0, 1);
	output.alphaMask          = 1;
	return output;
}

MaterialOutput_DefaultLit evaluateMaterial_2(GPUSceneItem sceneItem, MaterialEvalInput input)
{
	Material_2 material = input.materialBuffer.Load<Material_2>(sceneItem.materialBufferOffset);
	
	Texture2D albedoTex = input.bindlessTextures[NonUniformResourceIndex(material.albedoTextureIndex)];
	float3 albedo = albedoTex.SampleLevel(input.albedoSampler, input.texcoord, 0.0).rgb;
	albedo *= material.albedoMultiplier.rgb;
	
	MaterialOutput_DefaultLit output;
	output.materialID         = material.materialID;
	output.pipelineFreeNumber = material.pipelineFreeNumber;
	output.pipelineKey        = material.pipelineKey;
	output.albedo             = albedo;
	output.roughness          = material.roughness;
	output.emission           = material.emission;
	output.metalMask          = material.metalMask;
	output.transmittance      = material.transmittance;
	output.indexOfRefraction  = material.indexOfRefraction;
	output.normalMap          = float3(0, 0, 1);
	output.alphaMask          = 1;
	return output;
}

MaterialOutput_DefaultLit evaluateMaterial_3(GPUSceneItem sceneItem, MaterialEvalInput input)
{
	Material_3 material = input.materialBuffer.Load<Material_3>(sceneItem.materialBufferOffset);
	
	Texture2D albedoTex    = input.bindlessTextures[NonUniformResourceIndex(material.albedoTextureIndex)];
	Texture2D normalMapTex = input.bindlessTextures[NonUniformResourceIndex(material.normalMapTextureIndex)];
	Texture2D roughnessTex = input.bindlessTextures[NonUniformResourceIndex(material.roughnessTextureIndex)];
	Texture2D metalMaskTex = input.bindlessTextures[NonUniformResourceIndex(material.metalMaskTextureIndex)];
	
	Texture2D alphaMaskTex = input.bindlessTextures[NonUniformResourceIndex(material.alphaMaskTextureIndex)];
	float alphaMaskValue = alphaMaskTex.SampleLevel(input.albedoSampler, input.texcoord, 0.0).r;
	
	MaterialOutput_DefaultLit output;
	output.materialID         = material.materialID;
	output.pipelineFreeNumber = material.pipelineFreeNumber;
	output.pipelineKey        = material.pipelineKey;
	output.albedo             = albedoTex.SampleLevel(input.albedoSampler, input.texcoord, 0.0).rgb;
	output.roughness          = roughnessTex.SampleLevel(input.albedoSampler, input.texcoord, 0.0).r;
	output.emission           = material.emission;
	output.metalMask          = metalMaskTex.SampleLevel(input.albedoSampler, input.texcoord, 0.0).r;
	output.transmittance      = material.transmittance;
	output.indexOfRefraction  = material.indexOfRefraction;
	output.normalMap          = normalize(2.0 * normalMapTex.SampleLevel(input.albedoSampler, input.texcoord, 0.0).rgb - 1.0);
	output.alphaMask          = alphaMaskValue - material.alphaMaskThreshold;
	return output;
}

// #todo-material: Uber logic for visibility buffer decoding and raytracing shaders. How to optimize?
MaterialOutput_DefaultLit evaluateMaterialUber(GPUSceneItem sceneItem, MaterialEvalInput input)
{
	// First field is always materialID.
	MaterialCommonHeader header = input.materialBuffer.Load<MaterialCommonHeader>(sceneItem.materialBufferOffset);
	uint materialID = header.materialID;
	
	MaterialOutput_DefaultLit output;
	if (materialID == MATERIAL_ID_DEFAULT_LIT) output = evaluateMaterial_1(sceneItem, input);
	else if (materialID == MATERIAL_ID_GLASS) output = evaluateMaterial_2(sceneItem, input);
	else if (materialID == MATERIAL_ID_TEMP_COMPLEX) output = evaluateMaterial_3(sceneItem, input);
	return output;
}
