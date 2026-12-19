#include "common.hlsl"
#include "vertex_shader_input.hlsl"
#include "material_eval.hlsl"

// ------------------------------------------------------------------------
// Resource bindings

struct PushConstants
{
	uint packedTextureSize;  // low 16-bit: width, high 16-bit: height
};

[[vk::push_constant]]
ConstantBuffer<PushConstants>       pushConstants;

ConstantBuffer<SceneUniform>        sceneUniform;
ByteAddressBuffer                   gIndexBuffer;
ByteAddressBuffer                   gVertexBuffer;
StructuredBuffer<GPUSceneItem>      gpuSceneBuffer;
StructuredBuffer<GPUSceneTransform> transformBuffer;
ByteAddressBuffer                   materialBuffer;

Texture2D                           sceneDepthTexture;
Texture2D<uint>                     visBuffer0Texture;
Texture2D<uint>                     visBuffer1Texture;
RWTexture2D<float4>                 rwBarycentricTexture;
RWTexture2D<GBUFFER0_DATATYPE>      rwVisGBuffer0Texture;
RWTexture2D<GBUFFER1_DATATYPE>      rwVisGBuffer1Texture;
RWTexture2D<GBUFFER2_DATATYPE>      rwVisGBuffer2Texture;

Texture2D bindlessTextures[MAX_BINDLESS_TEXTURES] : register(t0, space1); // bindless in another space
SamplerState albedoSampler;

uint2 unpackTextureSize()
{
	uint xy = pushConstants.packedTextureSize;
	return uint2(xy & 0xffff, (xy >> 16) & 0xffff);
}

GPUSceneTransform getGPUSceneTransform(GPUSceneItem item, uint instanceID) { return transformBuffer.Load(item.transformIndex + instanceID); }

// ------------------------------------------------------------------------
// Kernel

// Triangle properties in object space
struct PrimData
{
	float3 p0, p1, p2; // vertex positions
	float3 n0, n1, n2; // vertex normals
	float4 t0, t1, t2; // vertex tangents
	float2 uv0, uv1, uv2; // texcoords at vertices
	float4x4 localToWorld;
};

struct RayHitResult
{
	bool bHit;
	float2 barycentricUV;
	float3 posWS; // hit position
	float3 normalLS;// interpolated normal at the hit position
	float4 tangentLS; // interpolated tangent at the hit position
	float2 texcoord;// interpolated texcoord at the hit position
};

PrimData fetchPrimitive(VisibilityBufferData visData)
{
	// A triangle has 3 indices, 4 = sizeof(uint32)
	const uint triangleIndexStride = 3 * 4;
	
	uint objectID = visData.objectID;
	uint instanceID = visData.instanceID;
	uint primID = visData.primitiveID;
	
	GPUSceneItem sceneItem = gpuSceneBuffer.Load(objectID);
	GPUSceneTransform transform = getGPUSceneTransform(sceneItem, instanceID);
	
	// Byte offset of first index in gIndexBuffer
	uint firstIndexOffset = primID * triangleIndexStride + sceneItem.indexBufferOffset;
	uint3 indices = gIndexBuffer.Load<uint3>(firstIndexOffset);
	
	float3 p0, p1, p2;
	NonPositionAttributes v0, v1, v2;
	fetchPositionAttributes(gVertexBuffer, sceneItem.positionBufferOffset, indices, p0, p1, p2);
	fetchNonPositionAttributes(gVertexBuffer, sceneItem.nonPositionBufferOffset, indices, v0, v1, v2);
	
	PrimData primData;
	primData.p0 = p0;
	primData.p1 = p1;
	primData.p2 = p2;
	primData.n0 = v0.normal;
	primData.n1 = v1.normal;
	primData.n2 = v2.normal;
	primData.t0 = v0.tangent;
	primData.t1 = v1.tangent;
	primData.t2 = v2.tangent;
	primData.uv0 = v0.texcoord;
	primData.uv1 = v1.texcoord;
	primData.uv2 = v2.texcoord;
	primData.localToWorld = transform.localToWorld;
	return primData;
}

// v0, v1, v2: triangle vertex positions
// n0, n1, n2: normals at vertices
// t0, t1, t2: tangents at vertices
// uv0, uv1, uv2: texcoord at vertices
// o, d: ray origin and direction
RayHitResult intersectRayTriangle(
	float3 v0, float3 v1, float3 v2,
	float3 n0, float3 n1, float3 n2,
	float4 t0, float4 t1, float4 t2,
	float2 uv0, float2 uv1, float2 uv2,
	float3 o, float3 d, float t_min = 0.0, float t_max = FLT_MAX)
{
	RayHitResult ret;
	ret.bHit = false;
	
	float3 n = normalize(cross(v1 - v0, v2 - v0));
	float t = dot((v0 - o), n) / dot(d, n);
	float3 p = o + t * d;
	
	// Just in case
	if (any(isnan(n)) || isnan(t))
	{
		ret.bHit = true;
		ret.barycentricUV = float2(0, 0);
		ret.posWS = v0;
		ret.normalLS = n0;
		ret.tangentLS = t0;
		ret.texcoord = uv0;
		return ret;
	}

	//if (t < t_min || t > t_max)
	//{
	//	return ret;
	//}

	float3 u = v1 - v0;
	float3 v = v2 - v0;
	float3 w = p - v0;

	float uv = dot(u, v);
	float wv = dot(w, v);
	float uu = dot(u, u);
	float vv = dot(v, v);
	float wu = dot(w, u);
	float uvuv = uv * uv;
	float uuvv = uu * vv;

	float paramU = (uv * wv - vv * wu) / (uvuv - uuvv);
	float paramV = (uv * wu - uu * wv) / (uvuv - uuvv);
	
	// #todo-visibility: I dunno but it happens... let's force barycentric UV range.
	paramU = saturate(paramU);
	paramV = min(saturate(paramV), 1.0 - paramU);
	float paramW = 1 - paramU - paramV;
	//if (isnan(paramU)) paramU = 0;
	//if (isnan(paramV)) paramV = 0;

	//if (0.0f <= paramU && 0.0f <= paramV && paramU + paramV <= 1.0f)
	{
		ret.bHit = true;
		ret.barycentricUV = float2(paramU, paramV);
		//ret.hitT = t;
		ret.posWS = p;
		ret.normalLS = normalize(paramW * n0 + paramU * n1 + paramV * n2);
		ret.tangentLS.xyz = normalize(paramW * t0.xyz + paramU * t1.xyz + paramV * t2.xyz);
		ret.tangentLS.w = t0.w; // #todo-geometry: How to interpolate tangent.w?
		ret.texcoord = paramW * uv0 + paramU * uv1 + paramV * uv2;
	}
	
	return ret;
}

[numthreads(8, 8, 1)]
void mainCS(uint3 tid: SV_DispatchThreadID)
{
	uint2 texSize = unpackTextureSize();
	if (tid.x >= texSize.x || tid.y >= texSize.y)
	{
		return;
	}
	
	float deviceZ = sceneDepthTexture.Load(int3(tid.xy, 0)).r;
	
	if (deviceZ == DEVICE_Z_FAR)
	{
		GBufferData gbufferData;
		gbufferData.albedo            = 0;
		gbufferData.roughness         = 0;
		gbufferData.normalWS          = 0;
		gbufferData.metalMask         = 0;
		gbufferData.emission          = 0;
		gbufferData.materialID        = MATERIAL_ID_NONE;
		gbufferData.indexOfRefraction = 1.0f;
		
		GBUFFER0_DATATYPE gbuffer0;
		GBUFFER1_DATATYPE gbuffer1;
		GBUFFER2_DATATYPE gbuffer2;
		encodeGBuffers(gbufferData, gbuffer0, gbuffer1, gbuffer2);
		
		rwBarycentricTexture[tid.xy] = float4(0, 0, 0, 0);
		rwVisGBuffer0Texture[tid.xy] = gbuffer0;
		rwVisGBuffer1Texture[tid.xy] = gbuffer1;
		return;
	}
	
	float2 screenUV = (float2(tid.xy) + 0.5) / float2(texSize);
	float3 posWS = getWorldPositionFromSceneDepth(screenUV, deviceZ, sceneUniform.viewProjInvMatrix);
	
	uint visPacked0 = visBuffer0Texture.Load(int3(tid.xy, 0)).r;
	uint visPacked1 = visBuffer1Texture.Load(int3(tid.xy, 0)).r;
	VisibilityBufferData visUnpacked = decodeVisibilityBuffer(visPacked0, visPacked1);
	
	PrimData primData = fetchPrimitive(visUnpacked);
	
	float3 cameraPos = sceneUniform.cameraPosition.xyz;
	float3 cameraDir = normalize(posWS - cameraPos);
	
	float3 p0 = mul(float4(primData.p0, 1.0), primData.localToWorld).xyz;
	float3 p1 = mul(float4(primData.p1, 1.0), primData.localToWorld).xyz;
	float3 p2 = mul(float4(primData.p2, 1.0), primData.localToWorld).xyz;
	
	RayHitResult hitResult = intersectRayTriangle(
		p0, p1, p2,
		primData.n0, primData.n1, primData.n2,
		primData.t0, primData.t1, primData.t2,
		primData.uv0, primData.uv1, primData.uv2,
		cameraPos, cameraDir);
	
	GPUSceneItem gpuSceneItem = gpuSceneBuffer.Load(visUnpacked.objectID);
	
	MaterialEvalInput materialInput;
	materialInput.texcoord             = hitResult.texcoord;
	materialInput.materialBuffer       = materialBuffer;
	materialInput.materialBufferOffset = gpuSceneItem.materialBufferOffset;
	materialInput.bindlessTextures     = bindlessTextures;
	materialInput.albedoSampler        = albedoSampler;
	MaterialOutput_DefaultLit material = evaluateMaterialUber(materialInput);
	
	float3 normalWS = applyNormalMap(hitResult.normalLS, hitResult.tangentLS, material.normalMap, primData.localToWorld);
	
	GBufferData gbufferData;
	gbufferData.albedo            = material.albedo;
	gbufferData.roughness         = material.roughness;
	gbufferData.normalWS          = normalWS;
	gbufferData.metalMask         = material.metalMask;
	gbufferData.emission          = material.emission;
	gbufferData.materialID        = material.materialID;
	gbufferData.indexOfRefraction = material.indexOfRefraction;
	
	GBUFFER0_DATATYPE gbuffer0;
	GBUFFER1_DATATYPE gbuffer1;
	GBUFFER2_DATATYPE gbuffer2;
	encodeGBuffers(gbufferData, gbuffer0, gbuffer1, gbuffer2);
	
	// #todo-visibility: Currently always true as intersectRayTriangle() auto-correct UV ranges.
	if (hitResult.bHit)
	{
		rwBarycentricTexture[tid.xy] = float4(hitResult.barycentricUV, 0, 0);
		rwVisGBuffer0Texture[tid.xy] = gbuffer0;
		rwVisGBuffer1Texture[tid.xy] = gbuffer1;
		rwVisGBuffer2Texture[tid.xy] = gbuffer2;
	}
	else
	{
		// This case should not happen.
		rwBarycentricTexture[tid.xy] = float4(-1, -1, 0, 0);
		rwVisGBuffer0Texture[tid.xy] = 0;
		rwVisGBuffer1Texture[tid.xy] = 0;
		rwVisGBuffer2Texture[tid.xy] = 0;
	}
}
