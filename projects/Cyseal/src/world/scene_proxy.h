#pragma once

#include "light.h"
#include "gpu_resource_asset.h"
#include "core/smart_pointer.h"
#include "render/gpu_scene_command.h"
#include "material/material_shader.h"

#include <vector>

struct StaticMeshProxy;
class StackAllocator;

// Render thread version of scene representation.
// #todo-renderer: Proxy variants for scene entities.
class SceneProxy
{
public:
	~SceneProxy();

	DirectionalLight              sun;
	SharedPtr<Texture>            skyboxTexture;
	std::vector<StaticMeshProxy*> staticMeshes;

	bool   bRebuildGPUScene        = false;
	bool   bRebuildRaytracingScene = false;

	uint32 totalMeshSectionsLOD0   = 0; // All LOD0 mesh sections of all static meshes in the scene.
	std::vector<uint32> sceneItemsPerPipeline; // index = pipeline free number

	uint32 gpuSceneItemMinValidIndex = 0xffffffff;
	uint32 gpuSceneItemMaxValidIndex = 0xffffffff;
	uint32 gpuSceneTransformMinValidIndex = 0xffffffff;
	uint32 gpuSceneTransformMaxValidIndex = 0xffffffff;
	uint32 gpuSceneMaterialMinValidIndex = 0xffffffff;
	uint32 gpuSceneMaterialMaxValidIndex = 0xffffffff;

	StackAllocator* staticMeshProxyAllocator;

public:
	inline bool hasAnyGPUSceneCommands() const
	{
		return gpuSceneEvictCommands.size() > 0
			|| gpuSceneAllocCommands.size() > 0
			|| gpuSceneTransformCommands.size() > 0
			|| gpuSceneEvictMaterialCommands.size() > 0
			|| gpuSceneMaterialCommands.size() > 0
			|| gpuSceneNewMaterialCommands.size() > 0
			;
	}

	std::vector<GPUSceneEvictCommand>                   gpuSceneEvictCommands;
	std::vector<GPUSceneAllocCommand>                   gpuSceneAllocCommands;

	std::vector<GPUSceneTransformCommand>               gpuSceneTransformCommands;

	std::vector<GPUSceneEvictMaterialCommand>           gpuSceneEvictMaterialCommands;
	std::vector<GPUSceneMaterialCommand>                gpuSceneMaterialCommands;
	std::vector<Texture*>                               gpuSceneAlbedoTextures; // For each material command

	// #wip: Need to modify MaterialConstants in GPUScene pass. Is there a way to avoid mutable? :(
	mutable std::vector<GPUSceneNewMaterialCommand>     gpuSceneNewMaterialCommands;
	std::vector<GPUSceneNewTexturesCommand>             gpuSceneNewTexturesCommands; // For each material command

	std::vector<class MaterialAsset*>                   dirtyMaterials; // Duplicate items might exist
};
