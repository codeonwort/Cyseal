#include "common.hlsl"

// A special variant of 7x7 Gaussian blur for pixels with low history count.

// #wip: Replace weight formula with the ones presented in the SVGF paper.
#define SVGF_WEIGHTS 0

// ------------------------------------------------------------------------
// Resource bindings

struct PassUniform
{
	float4 kernelAndOffset[49]; // (kernel, offsetX, offsetY, _unused)
	float  cPhi;
	float  nPhi;
	float  pPhi;
	float  _pad0;
	uint   textureWidth;
	uint   textureHeight;
	uint   _pad1;
	uint   _pad2;
};

ConstantBuffer<SceneUniform>   sceneUniform;
ConstantBuffer<PassUniform>    passUniform;
StructuredBuffer<uint>         inTileCoordBuffer;
Texture2D<GBUFFER0_DATATYPE>   inGBuffer0Texture;
Texture2D<GBUFFER1_DATATYPE>   inGBuffer1Texture;
Texture2D<float4>              inHistoryTexture; // #wip: history is packed with moments :(
Texture2D<float>               inDepthTexture;
RWTexture2D<float4>            inColorTexture;
RWTexture2D<float>             inVarianceTexture;
RWTexture2D<float4>            outColorTexture;
RWTexture2D<float>             outVarianceTexture;

// ------------------------------------------------------------------------
// Compute shader

float2 getScreenResolution()
{
	return float2(passUniform.textureWidth, passUniform.textureHeight);
}

float2 getScreenUV(uint2 texel)
{
	return (float2(texel) + float2(0.5, 0.5)) / getScreenResolution();
}

int2 clampTexel(int2 texel)
{
	return clamp(texel, int2(0, 0), int2(passUniform.textureWidth - 1, passUniform.textureHeight - 1));
}

float loadDeviceZ(uint2 texel)
{
	return inDepthTexture.Load(int3(texel, 0)).x;
}

float loadHistory(uint2 texel)
{
	return inHistoryTexture.Load(int3(texel, 0)).z;
}

float3 getWorldPosition(uint2 tid)
{
	float sceneDepth = loadDeviceZ(tid);
	float2 uv = getScreenUV(tid.xy);
	float4 positionCS = getPositionCS(uv, sceneDepth);
	return clipSpaceToWorldSpace(positionCS, sceneUniform.viewProjInvMatrix);
}

// x in low 16-bit, y in high 16-bit.
uint2 unpackUint16x2(uint packed)
{
	return uint2(packed & 0xffff, (packed >> 16) & 0xffff);
}
uint packUint16x2(uint x, uint y)
{
	return ((y & 0xffff) << 16) | (x & 0xffff);
}

[numthreads(8, 8, 1)]
void mainCS(uint3 tid : SV_DispatchThreadID, uint3 gtid : SV_GroupThreadID)
{
	uint tileCoordPacked = inTileCoordBuffer.Load(tid.x);
	uint2 tileCoord = unpackUint16x2(tileCoordPacked);
	uint2 texel = tileCoord + gtid.xy;
	
	if (texel.x >= passUniform.textureWidth || texel.y >= passUniform.textureHeight)
	{
		return;
	}

	GBUFFER0_DATATYPE gbuffer0Data = inGBuffer0Texture.Load(int3(texel, 0));
	GBUFFER1_DATATYPE gbuffer1Data = inGBuffer1Texture.Load(int3(texel, 0));
	GBufferData gbufferData = decodeGBuffers(gbuffer0Data, gbuffer1Data);

	float3 color0   = inColorTexture[texel].xyz;
	float  var0     = inVarianceTexture[texel].x;
	float  history0 = loadHistory(texel);
	float3 albedo0  = gbufferData.albedo;
	float3 normal0  = gbufferData.normalWS;
	float  deviceZ0 = loadDeviceZ(tid.xy);
	float3 pos0     = getWorldPosition(tid.xy);
	
	if (deviceZ0 == DEVICE_Z_FAR)
	{
		outColorTexture[tid.xy] = float4(color0, 1.0);
		outVarianceTexture[tid.xy] = 0;
		return;
	}
	
	if (history0 > 4)
	{
		outColorTexture[tid.xy] = float4(color0, 1.0);
		outVarianceTexture[tid.xy] = var0;
		return;
	}
	
	float3 sum = float3(0.0, 0.0, 0.0);
	float weightSum = 0.0;
	float nextVariance = 0.0;
	
	for (int i = 0; i < 49; ++i)
	{
		float4 params = passUniform.kernelAndOffset[i];
		float kernel = params.x;
		float2 offset = params.yz;

		int2 neighborTexel = clampTexel(int2(float2(tid.xy) + offset));

		GBUFFER0_DATATYPE neighborGBuffer0Data = inGBuffer0Texture.Load(int3(neighborTexel, 0));
		GBUFFER1_DATATYPE neighborGBuffer1Data = inGBuffer1Texture.Load(int3(neighborTexel, 0));
		GBufferData neighborGBufferData = decodeGBuffers(neighborGBuffer0Data, neighborGBuffer1Data);

		float3 color1   = inColorTexture[neighborTexel].xyz;
		float3 albedo1  = neighborGBufferData.albedo;
		float3 normal1  = neighborGBufferData.normalWS;
		float  deviceZ1 = loadDeviceZ(neighborTexel);
		float3 pos1     = getWorldPosition(neighborTexel);
		
		if (deviceZ1 == DEVICE_Z_FAR)
		{
			continue;
		}
		
		const float svgf_eps = 1e-6;
		
		float3 diff;
		float distSq;

#if SVGF_WEIGHTS
		float luminanceDiff = length(color0 - color1);
		float colorWeight = exp(-1 * luminanceDiff / (passUniform.cPhi * sqrt(var0) + svgf_eps));
#else
		diff = color0 - color1;
		distSq = dot(diff, diff);
		float colorWeight = min(1.0, exp(-distSq / passUniform.cPhi));
#endif

#if 1 || SVGF_WEIGHTS
		float albedoWeight = 1;
#else
		diff = albedo0 - albedo1;
		distSq = max(0.0, dot(diff, diff));
		float albedoWeight = min(1.0, exp(-distSq / passUniform.cPhi));
#endif

#if SVGF_WEIGHTS
		// Produces NaN if too small... ensure some lower bound.
		float normalWeight = max(pow(saturate(dot(normal0, normal1)), passUniform.nPhi), svgf_eps);
#else
		diff = normal0 - normal1;
		distSq = max(0.0, dot(diff, diff));
		float normalWeight = min(1.0, exp(-distSq / passUniform.nPhi));
#endif

#if SVGF_WEIGHTS
		// #wip: Is this right? What is 'the local depth model using screen-space partial derivatives of clip-space depth'?
		float gradZ = max(0.0, abs(deviceZ1 - deviceZ0) / deviceZ0);
		float posWeight = exp(-1 * abs(deviceZ0 - deviceZ1) / (passUniform.pPhi * length(gradZ * offset) + svgf_eps));
#else
		diff = pos0 - pos1;
		distSq = dot(diff, diff);
		float posWeight = min(1.0, exp(-distSq / passUniform.pPhi));
#endif

		float weight = colorWeight * albedoWeight * normalWeight * posWeight;
		sum += color1 * weight * kernel;
		weightSum += weight * kernel;
		
		nextVariance += kernel * kernel * weight * weight * var0;
	}
	
	float3 finalColor = sum / weightSum;
	nextVariance /= (weightSum * weightSum);
	
	outColorTexture[tid.xy] = float4(finalColor, 1.0);
	outVarianceTexture[tid.xy] = nextVariance;
}
