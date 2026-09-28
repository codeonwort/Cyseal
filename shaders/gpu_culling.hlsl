#include "common.hlsl"
#include "indirect_draw_common.hlsl"

#define IDrawCommand StaticMeshDrawCommand

// ------------------------------------------------------------------------
// Resource bindings

struct PushConstants
{
	Frustum3D cameraFrustum;
	uint drawIDOffset;
};

[[vk::push_constant]]
ConstantBuffer<PushConstants>       pushConstants;

StructuredBuffer<GPUSceneItem>      gpuSceneBuffer;
StructuredBuffer<GPUSceneTransform> transformBuffer;
StructuredBuffer<IDrawCommand>      drawCommandBuffer;
RWStructuredBuffer<IDrawCommand>    culledDrawCommandBuffer;
RWBuffer<uint>                      culledDrawCounterBuffer;

// ------------------------------------------------------------------------
// Compute shader

AABB calculateWorldBounds(float3 localMin, float3 localMax, float4x4 localToWorld)
{
	float3 worldMin = FLT_MAX;
	float3 worldMax = -FLT_MAX;
	for (uint i = 0; i < 8; ++i)
	{
		float3 v;
		v.x = (i & 1) ? localMin.x : localMax.x;
		v.y = ((i >> 1) & 1) ? localMin.y : localMax.y;
		v.z = ((i >> 2) & 1) ? localMin.z : localMax.z;
		v = mul(float4(v, 1.0), localToWorld).xyz;
		worldMin = min(worldMin, v);
		worldMax = max(worldMax, v);
	}
	AABB ret;
	ret.minBounds = worldMin;
	ret.maxBounds = worldMax;
	return ret;
}

// true if AABB is on positive side of the plane.
bool hitTest_AABB_plane(AABB box, Plane3D plane)
{
	float3 boxCenter = 0.5 * (box.maxBounds + box.minBounds);
	float3 boxHalfSize = 0.5 * (box.maxBounds - box.minBounds);
	float r = dot(boxHalfSize, abs(plane.normal));
	float s = dot(boxCenter, plane.normal) - plane.distance;
	return -r <= s;
}
// true if AABB is inside of the frustum.
bool hitTest_AABB_frustum(AABB box, Frustum3D frustum)
{
	for (int i = 0; i < 6; ++i)
	{
		if (!hitTest_AABB_plane(box, frustum.planes[i]))
		{
			return false;
		}
	}
	return true;
}
// Same as hitTest_AABB_frustum(), but ignore the far plane.
bool hitTest_AABB_frustumNoFarPlane(AABB box, Frustum3D frustum)
{
	for (int i = 0; i < 5; ++i)
	{
		if (!hitTest_AABB_plane(box, frustum.planes[i]))
		{
			return false;
		}
	}
	return true;
}

[numthreads(1, 1, 1)]
void mainCS(uint3 tid : SV_DispatchThreadID)
{
	IDrawCommand drawCmd = drawCommandBuffer.Load(pushConstants.drawIDOffset + tid.x);
	uint objectID = drawCmd.sceneItemIndex;
	GPUSceneItem sceneItem = gpuSceneBuffer.Load(objectID);
	GPUSceneTransform transform = transformBuffer.Load(sceneItem.transformIndex);
	
	if ((sceneItem.flags & GPU_SCENE_ITEM_FLAG_BIT_IS_VALID) == 0)
	{
		return;
	}

	AABB worldBounds = calculateWorldBounds(
		sceneItem.localMinBounds,
		sceneItem.localMaxBounds,
		transform.localToWorld);
	
	bool bShouldDraw = true;
	
	if ((sceneItem.flags & GPU_SCENE_ITEM_FLAG_BIT_INSTANCING) != 0)
	{
		// #todo-instancing: How to cull instanced static meshes???
	}
	else
	{
		bool bInFrustum = hitTest_AABB_frustum(worldBounds, pushConstants.cameraFrustum);
		bShouldDraw = bShouldDraw && bInFrustum;
	}
	
#if 1
	// #todo-barrier: Without it, gpu culling does not work properly on AMD Radeon RX 6700 XT.
	// - NVidia RTX 3080Ti and 5080 work fine without this barrier.
	// - If I don't insert barrier here AND disable optimization when compiling shaders, then it works.
	// - I'm not sure if I actually made memory hazard here or if AMD driver is wonky...
	DeviceMemoryBarrier();
#endif

	if (bShouldDraw)
	{
		uint nextItemIndex;
		InterlockedAdd(culledDrawCounterBuffer[0], 1, nextItemIndex);

		culledDrawCommandBuffer[nextItemIndex] = drawCmd;
	}
}
