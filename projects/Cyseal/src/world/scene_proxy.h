#pragma once

#include "light.h"
#include "gpu_resource_asset.h"
#include "gpu_scene_allocators.h"
#include "core/smart_pointer.h"
#include "render/gpu_scene_command.h"
#include "material/material_shader.h"

#include <vector>

struct StaticMeshProxy;
struct InstancedStaticMeshProxy;
class StackAllocator;

// Render thread version of scene representation.
// #todo-renderer: Proxy variants for scene entities.
class SceneProxy
{
public:
	~SceneProxy();

	DirectionalLight                       sun;
	SharedPtr<Texture>                     skyboxTexture;
	std::vector<StaticMeshProxy*>          staticMeshes;
	std::vector<InstancedStaticMeshProxy*> instancedStaticMeshes;

	bool   bRebuildGPUScene        = false;
	bool   bRebuildRaytracingScene = false;
	
	uint32 totalMeshSectionsLOD0 = 0; // All LOD0 mesh sections of all static meshes in the scene.
	uint32 totalDirtyTransforms = 0; // Static meshes + each instance in instanced static meshes considered.
	std::vector<uint32> sceneItemsPerPipeline; // index = pipeline free number

	uint32 gpuSceneItemMinValidIndex      = 0xffffffff;
	uint32 gpuSceneItemMaxValidIndex      = 0xffffffff;
	uint32 gpuSceneTransformMinValidIndex = 0xffffffff;
	uint32 gpuSceneTransformMaxValidIndex = 0xffffffff;
	uint64 gpuSceneMaterialBufferMinBytes = 0;

	// Owned by SceneProxy
	StackAllocator* staticMeshProxyAllocator;
	StackAllocator* instancedStaticMeshProxyAllocator;
	// Owned by Scene
	BindlessTextureIndexAllocator* bindlessTextureIndexAllocator;

public:
	inline bool hasAnyGPUSceneCommands() const
	{
		return gpuSceneEvictCommands.size() > 0
			|| gpuSceneAllocCommands.size() > 0
			|| gpuSceneTransformCommands.size() > 0
			|| gpuSceneMaterialCommands.size() > 0
			;
	}

	std::vector<GPUSceneEvictCommand>                   gpuSceneEvictCommands;
	std::vector<GPUSceneAllocCommand>                   gpuSceneAllocCommands;

	std::vector<GPUSceneTransformCommand>               gpuSceneTransformCommands;

	// #todo-gpuscene: Need to modify MaterialConstants in GPUScene pass. Is there a way to avoid mutable? :(
	mutable std::vector<GPUSceneMaterialCommand>        gpuSceneMaterialCommands;
	std::vector<GPUSceneTexturesCommand>                gpuSceneTexturesCommands; // For each material command
};
