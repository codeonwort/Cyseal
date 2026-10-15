#pragma once

#include "core/core_minimal.h"
#include "static_mesh_common.h"

class SceneProxy;
class StackAllocator;
class GPUSceneAllocators;

struct InstancedStaticMeshProxy
{
	// #todo-renderer: See StaticMeshProxy for the same problem.
	const StaticMeshLOD* lod;
	const StaticMeshLOD* raytracingLod;
	bool                 bLodDirty;
	uint32               instanceCount;
	// No need to deallocate manually because they are allocated from stack allocator.
	Matrix*              localToWorldArray;
	Matrix*              prevLocalToWorldArray;
	bool*                bTransformDirtyArray;
	uint32               dirtyTransformCount;
	uint32               blasIndex;

	inline const std::vector<StaticMeshSection>& getSections() const { return lod->sections; }
	inline const std::vector<StaticMeshSection>& getRaytracingSections() const { return raytracingLod->sections; }
	inline bool isLodDirty() const { return bLodDirty; }
	inline const Matrix& getLocalToWorld(uint32 ix) const { return localToWorldArray[ix]; }
	inline const Matrix& getPrevLocalToWorld(uint32 ix) const { return prevLocalToWorldArray[ix]; }
	inline bool isTransformDirty(uint32 ix) const { return bTransformDirtyArray[ix]; }

	inline static uint32 computeProxySize(size_t instanceCount)
	{
		size_t sz = sizeof(InstancedStaticMeshProxy);
		sz += instanceCount * sizeof(Matrix); // localToWorldArray
		sz += instanceCount * sizeof(Matrix); // prevLocalToWorldArray
		sz += instanceCount * sizeof(bool); // bTransformDirtyArray
		return (uint32)sz;
	}
};

// Static mesh with N instances.
// Each instance has an instance transform which is applied before static mesh's transform.
class InstancedStaticMesh
{
public:
	// #todo-instancing: Add more field for custom data? or I can embed such data in transform matrix;
	// anyway a rigid transform always has [0 0 0 1] in the final row.
	struct InstanceData
	{
		Transform transform;
	};

	InstancedStaticMesh(uint32 instanceCount);

	~InstancedStaticMesh();

// Mesh API
public:
	void addSection(
		uint32 lod,
		SharedPtr<VertexBufferAsset> positionBuffer,
		SharedPtr<VertexBufferAsset> nonPositionBuffer,
		SharedPtr<IndexBufferAsset> indexBuffer,
		SharedPtr<MaterialAsset> material,
		const AABB& localBounds);

	inline const std::vector<StaticMeshSection>& getSections(uint32 lod) const
	{
		CHECK(lod < LODs.size());
		return LODs[lod].sections;
	}

	inline size_t getNumLODs() const { return LODs.size(); }
	inline uint32 getActiveLOD() const { return activeLOD; }
	inline void setActiveLOD(uint32 lod)
	{
		bLodDirty = bLodDirty || (activeLOD != lod);
		activeLOD = lod;
	}

	inline bool isLodDirty() const { return bLodDirty; }
	inline void clearLodDirtyFlag() { bLodDirty = false; }

// Transform API
public:
	inline vec3 getPosition() const { return baseTransform.getPosition(); }
	inline quaternion getRotation() const { return baseTransform.getRotation(); }
	inline vec3 getScale() const { return baseTransform.getScale(); }

	inline void setPosition(const vec3& newPosition)
	{
		baseTransform.setPosition(newPosition);
		baseTransformDirtyCounter = 2;
	}
	inline void setRotation(const vec3& axis, float angle)
	{
		baseTransform.setRotation(axis, angle);
		baseTransformDirtyCounter = 2;
	}
	inline void setScale(float newScale)
	{
		setScale(vec3(newScale, newScale, newScale));
	}
	inline void setScale(const vec3& newScale)
	{
		baseTransform.setScale(newScale);
		baseTransformDirtyCounter = 2;
	}

	inline const Matrix& getTransformMatrix() const { return baseTransform.getMatrix(); }
	inline bool isTransformDirty() const { return baseTransformDirtyCounter > 0; }

	inline uint32 getInstanceCount() const { return (uint32)instanceTransforms.size(); }
	inline const Transform& getInstanceTransform(uint32 index) const { return instanceTransforms[index]; }
	inline void setInstanceTransform(uint32 index, const Transform& transform)
	{
		instanceTransforms[index] = transform;
		instanceTransformDirtyCounters[index] = 2;
	}
	inline const Matrix& getInstanceTransformMatrix(uint32 ix) const { return instanceTransforms[ix].getMatrix(); }
	inline bool isInstanceTransformDirty(uint32 ix) const { return instanceTransformDirtyCounters[ix] > 0; }

	inline void savePrevTransforms()
	{
		prevBaseModelMatrix = baseTransform.getMatrix();
		for (size_t i = 0; i < instanceTransformDirtyCounters.size(); ++i)
		{
			if (instanceTransformDirtyCounters[i] > 0)
			{
				prevCombinedModelMatrices[i] = instanceTransforms[i].getMatrix() * prevBaseModelMatrix;
			}
		}
	}

	inline void clearTransformDirtyFlags()
	{
		baseTransformDirtyCounter -= 1;
		if (baseTransformDirtyCounter < 0) baseTransformDirtyCounter = 0;
		for (size_t i = 0; i < instanceTransformDirtyCounters.size(); ++i)
		{
			instanceTransformDirtyCounters[i] -= 1;
			if (instanceTransformDirtyCounters[i] < 0)
			{
				instanceTransformDirtyCounters[i] = 0;
			}
		}
	}

// GPU driven rendering
public:
	inline void setBLASIndex(uint32 index) { blasIndex = index; }

	inline uint32 computeProxySize() const { return InstancedStaticMeshProxy::computeProxySize(instanceTransforms.size()); }

	InstancedStaticMeshProxy* createInstancedStaticMeshProxy(StackAllocator* allocator) const;

	void updateGPUSceneResidency(SceneProxy* sceneProxy, GPUSceneAllocators* gpuSceneAllocators);

	void markToEvictFromGPUScene();

	inline bool isMarkedToBeEvictedFromGPUScene() const { return gpuSceneResidency.phase == EGPUResidencyPhase::NeedToEvict; }

// Fields
private:
	enum class EGPUResidencyPhase : uint32
	{
		NotAllocated    = 0,
		Allocated       = 1,
		NeedToEvict     = 2, // Allocated but need to evict.
		NeedToUpdate    = 3, // Allocated but need to update LOD or transforms.
	};
	struct GPUSceneResidency
	{
		EGPUResidencyPhase phase               = EGPUResidencyPhase::NotAllocated;
		uint32             itemIndexStart      = 0xffffffff;
		uint32             itemIndexCount      = 0;
		uint32             transformIndexStart = 0xffffffff;
		uint32             transformIndexCount = 0;
	};

	std::vector<StaticMeshLOD> LODs;
	uint32                     activeLOD = 0;
	bool                       bLodDirty = false;

	Transform                  baseTransform;
	Matrix                     prevBaseModelMatrix;
	int32                      baseTransformDirtyCounter = 0; // Was a boolean, but modified to update prev model matrix.
	
	std::vector<Transform>     instanceTransforms; // Local transforms of instances.
	std::vector<Matrix>        prevCombinedModelMatrices; // Base transform and instance transform combined.
	std::vector<int32>         instanceTransformDirtyCounters;

	uint32                     blasIndex = 0xffffffff;

	GPUSceneResidency          gpuSceneResidency;
};
