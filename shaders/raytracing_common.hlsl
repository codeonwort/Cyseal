#ifndef _RAYTRACING_COMMON_H
#define _RAYTRACING_COMMON_H

#include "common.hlsl"
#include "material.hlsl"
#include "bsdf.hlsl"
#include "vertex_shader_input.hlsl"

namespace hwrt
{
	struct PrimitiveHitResult
	{
		float2 texcoord;
		float3 surfaceNormal; // local space
		float4 surfaceTangent; // local space
	};

	float2 applyBarycentrics(float3 bary, float2 v0, float2 v1, float2 v2)
	{
		return bary.x * v0 + bary.y * v1 + bary.z * v2;
	}
	float3 applyBarycentrics(float3 bary, float3 v0, float3 v1, float3 v2)
	{
		return bary.x * v0 + bary.y * v1 + bary.z * v2;
	}
	float4 applyBarycentrics(float3 bary, float4 v0, float4 v1, float4 v2)
	{
		float4 v;
		v.xyz = bary.x * v0.xyz + bary.y * v1.xyz + bary.z * v2.xyz;
		v.w = v0.w; // #todo-geometry: How to interpolate tangent.w?
		return v;
	}

	PrimitiveHitResult onPrimitiveHit(
		uint primitiveIndex,
		float2 barycentrics,
		GPUSceneItem sceneItem,
		GPUSceneTransform transform,
		ByteAddressBuffer gVertexBuffer,
		ByteAddressBuffer gIndexBuffer)
	{
		// A triangle has 3 indices, 4 = sizeof(uint32)
		const uint triangleIndexStride = 3 * 4;

		// Byte offset of first index in gIndexBuffer
		uint firstIndexOffset = primitiveIndex * triangleIndexStride + sceneItem.indexBufferOffset;
		uint3 indices = gIndexBuffer.Load<uint3>(firstIndexOffset);
		
		float3 p0, p1, p2;
		NonPositionAttributes v0, v1, v2;
		fetchPositionAttributes(gVertexBuffer, sceneItem.positionBufferOffset, indices, p0, p1, p2);
		fetchNonPositionAttributes(gVertexBuffer, sceneItem.nonPositionBufferOffset, indices, v0, v1, v2);

		float3 bary = float3(1.0 - barycentrics.x - barycentrics.y, barycentrics.x, barycentrics.y);

		PrimitiveHitResult ret;
		ret.texcoord = applyBarycentrics(bary, v0.texcoord, v1.texcoord, v2.texcoord);
		ret.surfaceNormal = applyBarycentrics(bary, v0.normal, v1.normal, v2.normal);
		ret.surfaceTangent = applyBarycentrics(bary, v0.tangent, v1.tangent, v2.tangent);
		return ret;
	}

	MicrofacetBRDFOutput evaluateDefaultLit(float3 inRayDir, float3 surfaceNormal,
		float3 albedo, float roughness, float metalMask, float2 randoms)
	{
		MicrofacetBRDFInput brdfInput;
		brdfInput.inRayDir      = inRayDir;
		brdfInput.surfaceNormal = surfaceNormal;
		brdfInput.baseColor     = albedo;
		brdfInput.roughness     = roughness;
		brdfInput.metallic      = metalMask;
		brdfInput.rand0         = randoms.x;
		brdfInput.rand1         = randoms.y;

		// #todo-deprecated: Search for LEGACY_SPECULAR_BRDF. Delete together.
		//return legacyMicrofacetBRDF(brdfInput);
		
		return torranceSparrowBrdf::microfacetBRDF(brdfInput);
	}
	
	MicrofacetBRDFOutput evaluateMirror(float3 inRayDir, float3 surfaceNormal)
	{
		MicrofacetBRDFOutput brdfOutput;
		brdfOutput.diffuseReflectance  = 0.0;
		brdfOutput.specularReflectance = 1.0;
		brdfOutput.outRayDir           = reflect(inRayDir, surfaceNormal);
		brdfOutput.pdf                 = 1.0;

		return brdfOutput;
	}

	MicrofacetBRDFOutput evaluateGlass(float3 inRayDir, float3 surfaceNormal,
		float prevIoR, float IoR, float3 transmittance)
	{
		float3 V = inRayDir;
		float3 N = dot(surfaceNormal, V) <= 0 ? surfaceNormal : -surfaceNormal;
		float ior = prevIoR / IoR;

		MicrofacetBRDFOutput brdfOutput;
		brdfOutput.diffuseReflectance  = 1.0 - transmittance;
		brdfOutput.specularReflectance = transmittance;
		brdfOutput.outRayDir           = getRefractedDirection(V, N, ior);
		brdfOutput.pdf                 = 1.0;

		return brdfOutput;
	}
}

#endif // _RAYTRACING_COMMON_H
