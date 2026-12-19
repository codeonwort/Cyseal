#include "../common.hlsl"

// ---------------------------------------------------------

#define MAX_HISTORY 64

struct PassUniform
{
	uint2  screenSize;
	float2 invScreenSize;
	uint   bInvalidateHistory;
	uint   bLimitHistory;
	uint   _pad0;
	uint   _pad1;
};

// ---------------------------------------------------------
// Shader parameters

ConstantBuffer<SceneUniform> sceneUniform;
ConstantBuffer<PassUniform>  passUniform;
Texture2D                    sceneDepthTexture;
Texture2D                    raytracingTexture0; // Direct lighting component of raytracing kernel
Texture2D                    raytracingTexture1; // Indirect lighting component of raytracing kernel
Texture2D                    velocityMapTexture;
Texture2D                    prevSceneDepthTexture;
Texture2D                    prevDirectColorTexture;
Texture2D                    prevDirectMomentTexture;
Texture2D                    prevGiColorTexture;
Texture2D                    prevGiMomentTexture;
RWTexture2D<float4>          currentDirectColorTexture;
RWTexture2D<float4>          currentDirectMomentTexture;
RWTexture2D<float4>          currentGiColorTexture;
RWTexture2D<float4>          currentGiMomentTexture;

SamplerState linearSampler : register(s0, space0);
SamplerState pointSampler  : register(s1, space0);

// ---------------------------------------------------------
// Shader

struct PrevFrameInfo
{
	bool   bValid;
	float3 positionWS;
	float  linearDepth;
	float3 directLighting;
	float  directHistoryCount;
	float2 directMoments;
	float3 giLighting;
	float  giHistoryCount;
	float2 giMoments;
};

float2 getScreenUV(uint2 texel)
{
	return (float2(texel) + float2(0.5, 0.5)) * passUniform.invScreenSize;
}

float getLuminance(float3 color)
{
	return dot(color, float3(0.2126, 0.7152, 0.0722));
}

PrevFrameInfo getReprojectedInfo(float2 currentScreenUV, float currentLinearDepth, float3 currentPositionWS)
{
	// Assumes prev screen size == curr screen size
	float2 fPrevScreenSize   = float2(passUniform.screenSize);
	float2 prevInvScreenSize = passUniform.invScreenSize;
	
	float2 velocity          = velocityMapTexture.SampleLevel(pointSampler, currentScreenUV, 0).xy;
	float2 screenUV          = currentScreenUV - velocity;
	float2 fTexel            = screenUV * fPrevScreenSize;
	float4 positionCS        = textureUVToClipSpace(screenUV);
	
	float3 directLighting    = prevDirectColorTexture.SampleLevel(linearSampler, screenUV, 0).xyz;
	float3 giLighting        = prevGiColorTexture.SampleLevel(linearSampler, screenUV, 0).xyz;
	
	PrevFrameInfo info;
	info.bValid = false;
	
	if (uvOutOfBounds(screenUV))
	{
		return info;
	}
	
	float2 tabDir = step(frac(fTexel), float2(0.5, 0.5)) - 0.5;
	float2 tabDeltaUV = tabDir * prevInvScreenSize;
	
	for (int dy = 0; dy <= 1; dy++)
	{
		for (int dx = 0; dx <= 1; dx++)
		{
			float2 tabUV = screenUV + float2(dx, dy) * tabDeltaUV;
			float2 unscaledTabUV = tabUV * fPrevScreenSize * sceneUniform.unscaledScreenResolution.zw;
			
			float sceneDepth = prevSceneDepthTexture.SampleLevel(pointSampler, tabUV, 0).x;
			// Use unscaled UV because projInv was built without knowing resolution scaling.
			// Also assume projInv is same for prev and curr frames.
			float linearDepth = getLinearDepth(unscaledTabUV, sceneDepth, sceneUniform.projInvMatrix);
			float4 directMoments = prevDirectMomentTexture.SampleLevel(pointSampler, tabUV, 0);
			float4 giMoments = prevGiMomentTexture.SampleLevel(pointSampler, tabUV, 0);
			
			float3 positionWS = getWorldPositionFromSceneDepth(unscaledTabUV, sceneDepth, sceneUniform.prevViewProjInvMatrix);
			
			float depthDiff = abs(linearDepth - currentLinearDepth) / currentLinearDepth;
			bool bReproject = (length(positionWS - currentPositionWS) <= 0.05) || (depthDiff <= 0.03);
			
			if (bReproject)
			{
				info.bValid             = true;
				info.positionWS         = positionWS;
				info.linearDepth        = linearDepth;
				info.directLighting     = directLighting;
				info.directHistoryCount = directMoments.z;
				info.directMoments      = directMoments.xy;
				info.giLighting         = giLighting;
				info.giHistoryCount     = giMoments.z;
				info.giMoments          = giMoments.xy;
				
				break;
			}
		}
	}

	return info;
}

[numthreads(8, 8, 1)]
void mainCS(uint3 tid : SV_DispatchThreadID)
{
	if (any(tid.xy >= passUniform.screenSize))
	{
		return;
	}
	
	uint2 texel = tid.xy;
	float2 screenUV = getScreenUV(texel);

	float sceneDepth = sceneDepthTexture.Load(int3(texel, 0)).r;
	float3 positionWS = getWorldPositionFromSceneDepth(screenUV, sceneDepth, sceneUniform.viewProjInvMatrix);
	float linearDepth = getLinearDepth(screenUV, sceneDepth, sceneUniform.projInvMatrix);

	float3 directLighting = raytracingTexture0.Load(int3(texel, 0)).xyz;
	float  directHistoryCount = 0;
	float2 directMoments = 0;
	
	float3 giLighting = raytracingTexture1.Load(int3(texel, 0)).xyz;
	float  giHistoryCount = 0;
	float2 giMoments = 0;
	
	if (sceneDepth != DEVICE_Z_FAR)
	{
		directMoments.x = getLuminance(directLighting);
		directMoments.y = directMoments.x * directMoments.x;
		
		giMoments.x = getLuminance(giLighting);
		giMoments.y = giMoments.x * giMoments.x;
		
		PrevFrameInfo prevFrame = getReprojectedInfo(screenUV, linearDepth, positionWS);
		
		float3 prevDirectLighting = 0;
		float2 prevDirectMoments = 0;
		float3 prevGiLighting = 0;
		float2 prevGiMoments = 0;
		if (prevFrame.bValid && (passUniform.bInvalidateHistory == 0))
		{
			directHistoryCount = prevFrame.directHistoryCount;
			prevDirectLighting = prevFrame.directLighting;
			prevDirectMoments  = prevFrame.directMoments;
			
			giHistoryCount     = prevFrame.giHistoryCount;
			prevGiLighting     = prevFrame.giLighting;
			prevGiMoments      = prevFrame.giMoments;
		}
		
		directLighting = lerp(prevDirectLighting, directLighting, 1.0 / (1.0 + directHistoryCount));
		directMoments = lerp(prevDirectMoments, directMoments, 1.0 / (1.0 + directHistoryCount));
		directHistoryCount += 1;
		
		giLighting = lerp(prevGiLighting, giLighting, 1.0 / (1.0 + giHistoryCount));
		giMoments = lerp(prevGiMoments, giMoments, 1.0 / (1.0 + giHistoryCount));
		giHistoryCount += 1;
		
		if (passUniform.bLimitHistory != 0)
		{
			directHistoryCount = min(directHistoryCount, MAX_HISTORY);
			giHistoryCount = min(giHistoryCount, MAX_HISTORY);
		}
	}
	
	currentDirectColorTexture[texel]  = float4(directLighting, 1);
	currentDirectMomentTexture[texel] = float4(directMoments, directHistoryCount, 1);
	currentGiColorTexture[texel]      = float4(giLighting, 1);
	currentGiMomentTexture[texel]     = float4(giMoments, giHistoryCount, 1);
}
