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

ConstantBuffer<SceneUniform>    sceneUniform;
ConstantBuffer<PassUniform>     passUniform;
RWStructuredBuffer<RayPath>     rwPathPoolBuffer;
RWBuffer<uint>                  rwCounterBuffer;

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
	// #wip: Implement Sobol Sequence
	return float2(0, 0);
}

// Return a random direction given u0, u1 in [0, 1)
float3 cosineWeightedHemisphereSample(float u0, float u1)
{
	float theta = acos(sqrt(u0));
	float phi = u1 * PI * 2.0;
	return float3(cos(phi) * cos(theta), sin(phi) * cos(theta), sin(theta));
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
	
	// #wip: Exclude sky pixels here?
	
	RayPath path;
	path.positionWS        = cameraRayOrigin;
	path.sobolSeed         = 0; // #wip: Set sobol seed
	path.directionWS       = cameraRayDir;
	path.indexOfRefraction = IOR_AIR;
	path.modulation        = float3(1, 1, 1);
	path.pathLength        = 0;
	path.directLighting    = float3(0, 0, 0);
	path._pad0             = 0;
	path.indirectLighting  = float3(0, 0, 0);
	path._pad1             = 0;
	
	uint ix;
	InterlockedAdd(rwCounterBuffer[0], 1, ix);
	rwPathPoolBuffer[ix] = path;
}
