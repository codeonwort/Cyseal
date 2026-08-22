#include "scene.h"
#include "scene_proxy.h"
#include "render/static_mesh.h"
#include "memory/mem_alloc.h"

static uint32 calculateLOD(const StaticMesh* mesh, const Camera& camera)
{
	const size_t numLODs = mesh->getNumLODs();
	float distance = (camera.getPosition() - mesh->getPosition()).length();
	// #todo-lod: Temp criteria
	uint32 lod = 0;
	if (distance >= 90.0f) lod = 3;
	else if (distance >= 60.0f) lod = 2;
	else if (distance >= 30.0f) lod = 1;
	// Clamp LOD
	if (lod >= numLODs) lod = (uint32)(numLODs - 1);
	return lod;
}

static MaterialConstants createMaterialConstants(MaterialAsset* material)
{
	MaterialConstants constants{};
	if (material != nullptr)
	{
		constants.albedoMultiplier   = material->getAlbedoMultiplier();
		constants.roughness          = material->getRoughness();
		constants.emission           = material->getEmission();
		constants.metalMask          = material->getMetalMask();
		constants.materialID         = (uint32)material->getMaterialID();
		constants.indexOfRefraction  = material->getIndexOfRefraction();
		constants.pipelineFreeNumber = material->getPipelineFreeNumber();
		constants.transmittance      = material->getTransmittance();
		constants.pipelineKey        = material->getPipelineKey();
	}
	// Filled by GPUScene when processing gpu scene commands.
	constants.albedoTextureIndex    = 0xffffffff;

	return constants;
}
static WeakPtr<TextureAsset> getAlbedoTextureAssetWeakPtr(const MaterialAsset* material)
{
	if (material != nullptr && material->getAlbedoTexture() != nullptr)
	{
		return WeakPtr<TextureAsset>(material->getAlbedoTexture());
	}
	return WeakPtr<TextureAsset>();
}

Scene::~Scene()
{
	CHECK(staticMeshes.size() == 0);
	CHECK(staticMeshesToRemove.size() == 0);
	CHECK(skyboxTexture == nullptr);
}

void Scene::updateMeshLODs(const Camera& camera, const RendererOptions& rendererOptions)
{
	size_t numStaticMeshes = staticMeshes.size();
	for (uint32 i = 0; i < numStaticMeshes; ++i)
	{
		StaticMesh* sm = staticMeshes[i];
		// #todo-lod: Mesh LOD is currently incompatible with raytracing passes.
		uint32 lod = rendererOptions.anyRayTracingEnabled() ? 0 : calculateLOD(sm, camera);
		sm->setActiveLOD(lod);
	}
}

SceneProxy* Scene::createProxy()
{
	SceneProxy* proxy = new(EMemoryTag::World) SceneProxy;

	// Collect stats for materials and static meshes.

	size_t totalActiveMeshSections = 0;
	std::vector<uint32> sceneItemsPerPipeline(GraphicsPipelineKeyDesc::numPipelineKeyDescs(), 0);
	std::vector<MaterialAsset*> materialsToUpdate;
	std::vector<WeakPtr<MaterialAsset>> materialPtrsToUpdate;

	for (StaticMesh* sm : staticMeshes)
	{
		const std::vector<StaticMeshSection>& sections = sm->getSections(sm->getActiveLOD());

		totalActiveMeshSections += sections.size();
		for (const StaticMeshSection& section : sections)
		{
			MaterialAsset* material = section.material.get();
			WeakPtr<MaterialAsset> materialPtr = WeakPtr<MaterialAsset>(section.material);

			uint32 pipelineKey = material->getPipelineKey();
			uint32 pipelineFN = material->getPipelineFreeNumber();
			sceneItemsPerPipeline[pipelineFN] += 1;

			uint32 materialNumRef, materialIndex;
			gpuSceneAllocators.materialIndexAllocator.queryAsset(materialPtr, &materialNumRef, &materialIndex);
			if (material->isDirty() || materialNumRef == 0)
			{
				material->setDirtyFlag();
				materialsToUpdate.push_back(material);
				materialPtrsToUpdate.push_back(materialPtr);
			}
		}
	}

	// Update materials.

	for (size_t i = 0; i < materialsToUpdate.size(); ++i)
	{
		MaterialAsset* materialAsset = materialsToUpdate[i];
		const auto& materialPtr = materialPtrsToUpdate[i];
		if (materialAsset->isDirty())
		{
			uint32 numRef, index;
			gpuSceneAllocators.materialIndexAllocator.getOrAllocAsset(materialPtr, &numRef, &index);

			GPUSceneMaterialCommand materialCmd{
				.materialIndex = index,
				.materialData  = createMaterialConstants(materialAsset),
			};
			GPUSceneTexturesCommand texturesCmd{
				.albedo        = getAlbedoTextureAssetWeakPtr(materialAsset),
			};
			proxy->gpuSceneMaterialCommands.emplace_back(materialCmd);
			proxy->gpuSceneTexturesCommands.emplace_back(texturesCmd);

			materialAsset->clearDirtyFlag();
		}
	}

	// Update static meshes.

	const uint32 stackAllocatorSize = (uint32)(totalActiveMeshSections * sizeof(StaticMeshProxy));
	proxy->staticMeshProxyAllocator = new(EMemoryTag::Renderer) StackAllocator(stackAllocatorSize);

	for (StaticMesh* sm : staticMeshesToRemove)
	{
		CHECK(sm->isMarkedToBeEvictedFromGPUScene());
		sm->updateGPUSceneResidency(proxy, &gpuSceneAllocators);
	}
	staticMeshesToRemove.clear();

	std::vector<StaticMeshProxy*> staticMeshProxyList;
	uint32 totalMeshSectionsLOD0 = 0;
	for (StaticMesh* sm : staticMeshes)
	{
		sm->updateGPUSceneResidency(proxy, &gpuSceneAllocators);
		staticMeshProxyList.push_back(sm->createStaticMeshProxy(proxy->staticMeshProxyAllocator));

		totalMeshSectionsLOD0 += (uint32)(sm->getSections(0).size());

		sm->savePrevTransform();
	}

	// Finalize proxy.
	proxy->sun                            = sun;
	proxy->skyboxTexture                  = skyboxTexture ? skyboxTexture->getGPUResource() : nullptr;
	proxy->staticMeshes                   = std::move(staticMeshProxyList);
	proxy->bRebuildGPUScene               = bRebuildGPUScene;
	proxy->bRebuildRaytracingScene        = bRebuildRaytracingScene;
	proxy->totalMeshSectionsLOD0          = totalMeshSectionsLOD0;
	proxy->sceneItemsPerPipeline          = std::move(sceneItemsPerPipeline);
	proxy->gpuSceneItemMinValidIndex      = gpuSceneAllocators.itemIndexAllocator.getMinValidIndex();
	proxy->gpuSceneItemMaxValidIndex      = gpuSceneAllocators.itemIndexAllocator.getMaxValidIndex();
	proxy->gpuSceneTransformMinValidIndex = gpuSceneAllocators.transformIndexAllocator.getMinValidIndex();
	proxy->gpuSceneTransformMaxValidIndex = gpuSceneAllocators.transformIndexAllocator.getMaxValidIndex();
	proxy->gpuSceneMaterialMinValidIndex  = gpuSceneAllocators.materialIndexAllocator.getMinValidIndex();
	proxy->gpuSceneMaterialMaxValidIndex  = gpuSceneAllocators.materialIndexAllocator.getMaxValidIndex();

	// Clear flags.
	bRebuildGPUScene = false;
	bRebuildRaytracingScene = false;
	for (StaticMesh* sm : staticMeshes)
	{
		sm->clearDirtyFlags();
	}

	// Garbage collect material index allocator.
	uint32 numDeletedMaterials;
	gpuSceneAllocators.materialIndexAllocator.garbageCollect(&numDeletedMaterials, nullptr);

	return proxy;
}

void Scene::addStaticMesh(StaticMesh* staticMesh)
{
	staticMeshes.push_back(staticMesh);
	bRebuildGPUScene = true;
	bRebuildRaytracingScene = true;
}

void Scene::removeStaticMesh(StaticMesh* staticMesh)
{
	auto it = std::find(staticMeshes.begin(), staticMeshes.end(), staticMesh);
	if (it != staticMeshes.end())
	{
		staticMeshes.erase(it);
		staticMeshesToRemove.push_back(staticMesh);
		staticMesh->markToEvictFromGPUScene();
	}
}

void Scene::clearStaticMeshes()
{
	staticMeshesToRemove = std::move(staticMeshes);
	for (StaticMesh* sm : staticMeshesToRemove)
	{
		sm->markToEvictFromGPUScene();
	}
	staticMeshes.clear();
}

void Scene::clearSkybox()
{
	skyboxTexture.reset();
}
