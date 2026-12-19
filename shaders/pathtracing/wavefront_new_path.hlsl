#include "../common.hlsl"
#include "wavefront_common.hlsl"

#define RANDOM_SEQUENCE_WIDTH     64
#define RANDOM_SEQUENCE_HEIGHT    64
#define RANDOM_SEQUENCE_LENGTH    (RANDOM_SEQUENCE_WIDTH * RANDOM_SEQUENCE_HEIGHT)

struct PassUniform
{
	uint4    sobolSeeds0[RANDOM_SEQUENCE_LENGTH / 4];
	uint4    sobolSeeds1[RANDOM_SEQUENCE_LENGTH / 4];
	uint     renderTargetWidth;
	uint     renderTargetHeight;
};

ConstantBuffer<SceneUniform>               sceneUniform;
ConstantBuffer<PassUniform>                passUniform;
RWStructuredBuffer<wavefront::RayPath>     rwPathPoolBuffer;
RWBuffer<uint>                             rwPathPoolCounterBuffer;

void generateCameraRay(uint2 texel, out float3 origin, out float3 direction)
{
	float2 xy = float2(texel) + 0.5;
	float2 size = float2(passUniform.renderTargetWidth, passUniform.renderTargetHeight);
	float2 screenPos = (xy / size) * 2.0 - 1.0;
	screenPos.y = -screenPos.y;

	float4 worldPos = mul(float4(screenPos, 0.0, 1.0), sceneUniform.viewProjInvMatrix);
	worldPos.xyz /= worldPos.w;

	origin = sceneUniform.cameraPosition.xyz;
	direction = normalize(worldPos.xyz - origin);
}

float2 getScreenResolution()
{
	return float2(passUniform.renderTargetWidth, passUniform.renderTargetHeight);
}

float2 getScreenUV(uint2 texel)
{
	return (float2(texel) + float2(0.5, 0.5)) / getScreenResolution();
}

float2 getRandoms(uint2 texel, uint sobolSeed)
{
	// #todo-wavefront: Implement Sobol Sequence
	return float2(0, 0);
}

// ---------------------------------------------------------
// Shader stages

[numthreads(8, 8, 1)]
void mainCS(uint3 tid : SV_DispatchThreadID)
{
	uint2 texel = tid.xy;
	if (texel.x >= passUniform.renderTargetWidth || texel.y >= passUniform.renderTargetHeight)
	{
		return;
	}

	float3 cameraRayOrigin, cameraRayDir;
	generateCameraRay(texel, cameraRayOrigin, cameraRayDir);
	
	// #note: Can exclude sky pixels using sceneDepth texture here,
	// but let IntersectClosest kernel put such paths to the escaped path pool.
	
	wavefront::RayPath path;
	path.positionWS        = cameraRayOrigin;
	path.sobolSeed         = 0; // #todo-wavefront: Set sobol seed
	path.directionWS       = cameraRayDir;
	path.indexOfRefraction = IOR_AIR;
	path.modulation        = float3(1, 1, 1); // Accumulation of (brdf * cosine_term), better name?
	path.pathLength        = 0;
	path.directLighting    = float3(0, 0, 0);
	path.imageCoordX       = texel.x;
	path.indirectLighting  = float3(0, 0, 0);
	path.imageCoordY       = texel.y;
	
	uint ix;
	InterlockedAdd(rwPathPoolCounterBuffer[0], 1, ix);
	rwPathPoolBuffer[ix] = path;
}
