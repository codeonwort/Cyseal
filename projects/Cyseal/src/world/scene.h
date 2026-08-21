#pragma once

#include "light.h"
#include "camera.h"
#include "gpu_resource_asset.h"
#include "gpu_scene_allocators.h"
#include "core/smart_pointer.h"
#include "render/renderer_options.h"

#include <vector>

class StaticMesh;
class SceneProxy;
class MaterialAsset;

/// Main thread version of scene representation.
class Scene
{
public:
	~Scene();

	void updateMeshLODs(const Camera& camera, const RendererOptions& rendererOptions);

	SceneProxy* createProxy();

	void addStaticMesh(StaticMesh* staticMesh);

	void removeStaticMesh(StaticMesh* staticMesh);

	void clearStaticMeshes();
	void clearSkybox();

public:
	DirectionalLight sun;
	SharedPtr<TextureAsset> skyboxTexture;

private:
	std::vector<StaticMesh*> staticMeshes;
	bool bRebuildGPUScene = false;
	bool bRebuildRaytracingScene = false;

	std::vector<StaticMesh*> staticMeshesToRemove;

	GPUSceneAllocators gpuSceneAllocators;
};
