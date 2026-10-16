#include "scene.h"
#include "scene_proxy.h"
#include "render/static_mesh.h"
#include "render/instanced_static_mesh.h"
#include "material/material_database.h"
#include "rhi/texture_manager.h"
#include "memory/mem_alloc.h"

#define MATERIAL_UNIFORM_ALLOCATOR_SIZE (64 * 1024)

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

static uint32 calculateLOD(const InstancedStaticMesh* mesh, const Camera& camera)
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

Scene::~Scene()
{
	CHECK(staticMeshes.size() == 0);
	CHECK(staticMeshesToRemove.size() == 0);
	CHECK(instancedStaticMeshes.size() == 0);
	CHECK(instancedStaticMeshesToRemove.size() == 0);
	CHECK(skyboxTexture == nullptr);
}

void Scene::clearAllGpuRelatedObjects()
{
	clearStaticMeshes();
	clearInstancedStaticMeshes();
	clearSkybox();
}

void Scene::garbageCollect()
{
	uint32 n1, n2;
	gpuSceneAllocators.materialBufferOffsetAllocator.garbageCollect(&n1, nullptr, nullptr);
	gpuSceneAllocators.bindlessTextureIndexAllocator.garbageCollect(&n2, nullptr);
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

	// #todo-instancing: LOD of ISM?
	size_t numInstancedStaticMeshes = instancedStaticMeshes.size();
	for (uint32 i = 0; i < numInstancedStaticMeshes; ++i)
	{
		InstancedStaticMesh* ism = instancedStaticMeshes[i];
		// #todo-lod: Mesh LOD is currently incompatible with raytracing passes.
		uint32 lod = rendererOptions.anyRayTracingEnabled() ? 0 : calculateLOD(ism, camera);
		ism->setActiveLOD(lod);
	}
}

void Scene::reassignBLASIndicesForRebuild()
{
	if (bRebuildRaytracingScene)
	{
		uint32 blasIndex = 0;
		for (auto sm : staticMeshes) sm->setBLASIndex(blasIndex++);
		for (auto ism : instancedStaticMeshes) ism->setBLASIndex(blasIndex++);
	}
}

SceneProxy* Scene::createProxy()
{
	SceneProxy* proxy = new(EMemoryTag::World) SceneProxy;

	reassignBLASIndicesForRebuild();

	// Collect stats for materials and static meshes.

	uint32 totalMeshSectionsLOD0 = 0; // Collect LOD0 sections of SM and ISM regardless of active LOD. For ISM, it's not multiplied by instance count.
	size_t totalActiveStaticMeshSections = 0;
	uint32 instancedStaticMeshProxyTotalBytes = 0;
	uint32 totalDirtyTransforms = 0; // Total number of dirty transforms. For ISM, each instance is counted individually.

	std::vector<uint32> sceneItemsPerPipeline(MaterialShaderDatabase::get().totalPipelineCount(), 0);
	std::vector<MaterialAsset*> materialsToUpdate;
	std::vector<WeakPtr<MaterialAsset>> materialPtrsToUpdate;

	for (StaticMesh* sm : staticMeshes)
	{
		const std::vector<StaticMeshSection>& sections = sm->getSections(sm->getActiveLOD());
		totalActiveStaticMeshSections += sections.size();

		totalMeshSectionsLOD0 += (uint32)(sm->getSections(0).size());

		for (const StaticMeshSection& section : sections)
		{
			MaterialAsset* material = section.material.get();
			WeakPtr<MaterialAsset> materialPtr = WeakPtr<MaterialAsset>(section.material);

			uint32 pipelineKey = material->getPipelineKey();
			uint32 pipelineFN = material->getPipelineFreeNumber();
			sceneItemsPerPipeline[pipelineFN] += 1;

			uint32 materialBufferOffset, materialUniformSize;
			bool bAllocated = gpuSceneAllocators.materialBufferOffsetAllocator.queryAsset(materialPtr, &materialBufferOffset, &materialUniformSize);
			if (material->isDirty() || bAllocated == false)
			{
				material->setDirtyFlag();
				materialsToUpdate.push_back(material);
				materialPtrsToUpdate.push_back(materialPtr);
			}
		}
	}
	for (InstancedStaticMesh* ism : instancedStaticMeshes)
	{
		const std::vector<StaticMeshSection>& sections = ism->getSections(ism->getActiveLOD());
		instancedStaticMeshProxyTotalBytes += ism->computeProxySize();

		totalMeshSectionsLOD0 += (uint32)(ism->getSections(0).size());

		for (const StaticMeshSection& section : sections)
		{
			MaterialAsset* material = section.material.get();
			WeakPtr<MaterialAsset> materialPtr = WeakPtr<MaterialAsset>(section.material);

			uint32 pipelineKey = material->getPipelineKey();
			uint32 pipelineFN = material->getPipelineFreeNumber();
			sceneItemsPerPipeline[pipelineFN] += 1;

			uint32 materialBufferOffset, materialUniformSize;
			bool bAllocated = gpuSceneAllocators.materialBufferOffsetAllocator.queryAsset(materialPtr, &materialBufferOffset, &materialUniformSize);
			if (material->isDirty() || bAllocated == false)
			{
				material->setDirtyFlag();
				materialsToUpdate.push_back(material);
				materialPtrsToUpdate.push_back(materialPtr);
			}
		}
	}

	// Update materials.

	proxy->materialUniformAllocator = new(EMemoryTag::Renderer) StackAllocator(MATERIAL_UNIFORM_ALLOCATOR_SIZE);
	void* materialUniformBaseAddr = proxy->materialUniformAllocator->getMemoryBlock();

	gTextureManager->updateBindlessTextureIndices(&gpuSceneAllocators.bindlessTextureIndexAllocator);

	for (size_t i = 0; i < materialsToUpdate.size(); ++i)
	{
		MaterialAsset* materialAsset = materialsToUpdate[i];
		const auto& materialPtr = materialPtrsToUpdate[i];
		if (materialAsset->isDirty())
		{
			materialAsset->updateBindlessTextureIndices(gpuSceneAllocators.bindlessTextureIndexAllocator);

			uint32 materialUniformSize = materialAsset->getMaterialUniformBytes();
			uint32 materialBufferOffset;
			bool bAllocated = gpuSceneAllocators.materialBufferOffsetAllocator.getOrAllocAsset(materialPtr, &materialBufferOffset, &materialUniformSize);
			CHECK(bAllocated);

			void* pMaterialData = proxy->materialUniformAllocator->alloc(materialUniformSize);
			CHECK(pMaterialData != nullptr);

			GPUSceneMaterialCommand materialCmd{
				.srcOffset     = (uint32)((uint8_t*)pMaterialData - (uint8_t*)materialUniformBaseAddr),
				.dstOffset     = materialBufferOffset,
				.uniformSize   = materialUniformSize,
				.pMaterialData = pMaterialData,
			};
			materialAsset->writeMaterialCommand(gpuSceneAllocators.bindlessTextureIndexAllocator, &materialCmd);

			proxy->gpuSceneMaterialCommands.emplace_back(materialCmd);

			materialAsset->clearDirtyFlag();
		}
	}

	// Update static meshes.

	const uint32 smStackAllocatorSize = (uint32)(totalActiveStaticMeshSections * sizeof(StaticMeshProxy));
	proxy->staticMeshProxyAllocator = new(EMemoryTag::Renderer) StackAllocator(smStackAllocatorSize);

	for (StaticMesh* sm : staticMeshesToRemove)
	{
		CHECK(sm->isMarkedToBeEvictedFromGPUScene());
		sm->updateGPUSceneResidency(proxy, &gpuSceneAllocators);
	}
	staticMeshesToRemove.clear();

	std::vector<StaticMeshProxy*> staticMeshProxyList;
	
	for (StaticMesh* sm : staticMeshes)
	{
		sm->updateGPUSceneResidency(proxy, &gpuSceneAllocators);

		StaticMeshProxy* smProxy = sm->createStaticMeshProxy(proxy->staticMeshProxyAllocator);
		if (smProxy->bTransformDirty) totalDirtyTransforms += 1;

		staticMeshProxyList.push_back(smProxy);
		sm->savePrevTransform();
	}

	// Update instanced static meshes.

	proxy->instancedStaticMeshProxyAllocator = new(EMemoryTag::Renderer) StackAllocator(instancedStaticMeshProxyTotalBytes);

	for (InstancedStaticMesh* ism : instancedStaticMeshesToRemove)
	{
		CHECK(ism->isMarkedToBeEvictedFromGPUScene());
		ism->updateGPUSceneResidency(proxy, &gpuSceneAllocators);
	}
	instancedStaticMeshesToRemove.clear();

	std::vector<InstancedStaticMeshProxy*> instancedStaticMeshProxyList;
	for (InstancedStaticMesh* ism : instancedStaticMeshes)
	{
		ism->updateGPUSceneResidency(proxy, &gpuSceneAllocators);

		InstancedStaticMeshProxy* ismProxy = ism->createInstancedStaticMeshProxy(proxy->instancedStaticMeshProxyAllocator);
		totalDirtyTransforms += ismProxy->dirtyTransformCount;

		instancedStaticMeshProxyList.push_back(ismProxy);
		ism->savePrevTransforms();
	}

	// Finalize proxy.
	proxy->sun                            = sun;
	proxy->skyboxTexture                  = skyboxTexture ? skyboxTexture->getGPUResource() : nullptr;
	proxy->staticMeshes                   = std::move(staticMeshProxyList);
	proxy->instancedStaticMeshes          = std::move(instancedStaticMeshProxyList);
	proxy->bRebuildGPUScene               = bRebuildGPUScene;
	proxy->bRebuildRaytracingScene        = bRebuildRaytracingScene;
	proxy->totalMeshSectionsLOD0          = totalMeshSectionsLOD0;
	proxy->totalDirtyTransforms           = totalDirtyTransforms;
	proxy->sceneItemsPerPipeline          = std::move(sceneItemsPerPipeline);
	proxy->gpuSceneItemMinValidIndex      = gpuSceneAllocators.itemIndexAllocator.getMinValidIndex();
	proxy->gpuSceneItemMaxValidIndex      = gpuSceneAllocators.itemIndexAllocator.getMaxValidIndex();
	proxy->gpuSceneTransformMinValidIndex = gpuSceneAllocators.transformIndexAllocator.getMinValidIndex();
	proxy->gpuSceneTransformMaxValidIndex = gpuSceneAllocators.transformIndexAllocator.getMaxValidIndex();
	proxy->gpuSceneMaterialBufferMinBytes = gpuSceneAllocators.materialBufferOffsetAllocator.getRequiredBufferSize();
	proxy->bindlessTextureIndexAllocator  = &gpuSceneAllocators.bindlessTextureIndexAllocator;

	// Clear flags.
	bRebuildGPUScene = false;
	bRebuildRaytracingScene = false;
	for (StaticMesh* sm : staticMeshes)
	{
		sm->clearDirtyFlags();
	}
	for (InstancedStaticMesh* ism : instancedStaticMeshes)
	{
		ism->clearLodDirtyFlag();
		ism->clearTransformDirtyFlags();
	}

	// Garbage collect material offset allocator.
	uint32 numDeletedMaterials;
	gpuSceneAllocators.materialBufferOffsetAllocator.garbageCollect(&numDeletedMaterials, nullptr, nullptr);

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

void Scene::addInstancedStaticMesh(InstancedStaticMesh* instance)
{
	instancedStaticMeshes.push_back(instance);
	bRebuildGPUScene = true;
	bRebuildRaytracingScene = true;
}

void Scene::removeInstancedStaticMesh(InstancedStaticMesh* instance)
{
	auto it = std::find(instancedStaticMeshes.begin(), instancedStaticMeshes.end(), instance);
	if (it != instancedStaticMeshes.end())
	{
		instancedStaticMeshes.erase(it);
		instancedStaticMeshesToRemove.push_back(instance);
		instance->markToEvictFromGPUScene();
	}
}

void Scene::clearInstancedStaticMeshes()
{
	instancedStaticMeshesToRemove = std::move(instancedStaticMeshes);
	for (InstancedStaticMesh* ism : instancedStaticMeshesToRemove)
	{
		ism->markToEvictFromGPUScene();
	}
	instancedStaticMeshes.clear();
}

void Scene::clearSkybox()
{
	skyboxTexture.reset();
}
