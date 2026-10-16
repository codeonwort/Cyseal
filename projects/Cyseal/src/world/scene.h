#pragma once

#include "light.h"
#include "camera.h"
#include "gpu_resource_asset.h"
#include "gpu_scene_allocators.h"
#include "core/smart_pointer.h"
#include "render/renderer_options.h"

#include <vector>

class StaticMesh;
class InstancedStaticMesh;
class SceneProxy;
class MaterialAsset;

/// Main thread version of scene representation.
class Scene
{
public:
	~Scene();

	/// Clear every objects that involve GPU resources.
	/// NOTE: After that, need to clear GPU scene also.
	///   1. Create a scene proxy and render the scene to also clear GPU scene items.
	///   2. Invoke garbageCollect() to clear GPU residency of materials and textures.
	void clearAllGpuRelatedObjects();

	void garbageCollect();

	// Methods should be called before creating a scene proxy.
	void updateMeshLODs(const Camera& camera, const RendererOptions& rendererOptions);
	void reassignBLASIndicesForRebuild();

	// A renderer uses scene proxy, not the scene itself, for rendering.
	SceneProxy* createProxy();

	void addStaticMesh(StaticMesh* staticMesh);
	void removeStaticMesh(StaticMesh* staticMesh);
	void clearStaticMeshes();

	void addInstancedStaticMesh(InstancedStaticMesh* instancedStaticMesh);
	void removeInstancedStaticMesh(InstancedStaticMesh* instancedStaticMesh);
	void clearInstancedStaticMeshes();

	void clearSkybox();

public:
	DirectionalLight                     sun;
	SharedPtr<TextureAsset>              skyboxTexture;

private:
	std::vector<StaticMesh*>             staticMeshes;
	std::vector<InstancedStaticMesh*>    instancedStaticMeshes;
	bool                                 bRebuildGPUScene = false;
	// #note: Becomes true whenever bRebuildGPUScene is true, so RT scene rebuild can happen
	// when active LOD of static meshes are non-zero. To deal with it render proxies provide both standard LOD and raytracing LOD meshes.
	bool                                 bRebuildRaytracingScene = false;
	std::vector<StaticMesh*>             staticMeshesToRemove;
	std::vector<InstancedStaticMesh*>    instancedStaticMeshesToRemove;
	GPUSceneAllocators                   gpuSceneAllocators;
};
