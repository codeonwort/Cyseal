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

	StackAllocator* staticMeshProxyAllocator;

public:
	inline bool hasAnyGPUSceneCommands() const
	{
		return gpuSceneEvictCommands.size() > 0
			|| gpuSceneAllocCommands.size() > 0
			|| gpuSceneUpdateCommands.size() > 0
			|| gpuSceneAllocTransformCommands.size() > 0
			|| gpuSceneUpdateTransformCommands.size() > 0
			|| gpuSceneEvictTransformCommands.size() > 0
			|| gpuSceneEvictMaterialCommands.size() > 0
			|| gpuSceneMaterialCommands.size() > 0;
	}

	std::vector<GPUSceneEvictCommand>           gpuSceneEvictCommands;
	std::vector<GPUSceneAllocCommand>           gpuSceneAllocCommands;
	std::vector<GPUSceneUpdateCommand>          gpuSceneUpdateCommands;

	std::vector<GPUSceneAllocTransformCommand>  gpuSceneAllocTransformCommands;
	std::vector<GPUSceneUpdateTransformCommand> gpuSceneUpdateTransformCommands;
	std::vector<GPUSceneEvictTransformCommand>  gpuSceneEvictTransformCommands;

	std::vector<GPUSceneEvictMaterialCommand>   gpuSceneEvictMaterialCommands;
	std::vector<GPUSceneMaterialCommand>        gpuSceneMaterialCommands;
	std::vector<Texture*>                       gpuSceneAlbedoTextures; // For each material command

	std::vector<class MaterialAsset*>           dirtyMaterials; // Duplicate items might exist
};
