#pragma once

#include "core/core_minimal.h"
#include "static_mesh_common.h"

class SceneProxy;
class StackAllocator;
class GPUSceneAllocators;

struct StaticMeshProxy
{
	const StaticMeshLOD* lod; // #todo-renderer: Use-after-free hazard when multithreading comes.
	                          // but must be a pointer for now, as StaticMeshProxy is allocated by StackAllocator so should be a POD.
	const StaticMeshLOD* raytracingLod; // Raytracing scene rebuild can happen when RT is off and active LODs of meshes are non-zero, so pass LOD0 here separately.
	Matrix               localToWorld;
	Matrix               prevLocalToWorld;
	bool                 bTransformDirty;
	bool                 bLodDirty;
	uint32               blasIndex;

	inline const std::vector<StaticMeshSection>& getSections() const { return lod->sections; }
	inline const std::vector<StaticMeshSection>& getRaytracingSections() const { return raytracingLod->sections; }
	inline const Matrix& getLocalToWorld() const { return localToWorld; }
	inline const Matrix& getPrevLocalToWorld() const { return prevLocalToWorld; }
	inline bool isTransformDirty() const { return bTransformDirty; }
	inline bool isLodDirty() const { return bLodDirty; }
};

class StaticMesh
{
public:
	virtual ~StaticMesh();

// Mesh data management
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

	inline vec3 getPosition() const { return transform.getPosition(); }
	inline quaternion getRotation() const { return transform.getRotation(); }
	inline vec3 getScale() const { return transform.getScale(); }

	inline void setPosition(const vec3& newPosition)
	{
		transform.setPosition(newPosition);
		transformDirtyCounter = 2;
	}
	inline void setRotation(const vec3& axis, float angle)
	{
		transform.setRotation(axis, angle);
		transformDirtyCounter = 2;
	}
	inline void setScale(float newScale)
	{
		setScale(vec3(newScale, newScale, newScale));
	}
	inline void setScale(const vec3& newScale)
	{
		transform.setScale(newScale);
		transformDirtyCounter = 2;
	}

	inline const Matrix& getTransformMatrix() const { return transform.getMatrix(); }
	bool isTransformDirty() const;

	inline bool isLodDirty() const { return bLodDirty; }

	inline void savePrevTransform() { prevModelMatrix = transform.getMatrix(); }
	inline void clearDirtyFlags()
	{
		transformDirtyCounter -= 1;
		if (transformDirtyCounter < 0) transformDirtyCounter = 0;

		bLodDirty = false;
	}

// GPU driven rendering
public:
	inline void setBLASIndex(uint32 index) { blasIndex = index; }

	void updateGPUSceneResidency(SceneProxy* sceneProxy, GPUSceneAllocators* gpuSceneAllocators);

	void markToEvictFromGPUScene();

	inline bool isMarkedToBeEvictedFromGPUScene() const { return gpuSceneResidency.phase == EGPUResidencyPhase::NeedToEvict; }

	StaticMeshProxy* createStaticMeshProxy(StackAllocator* allocator) const;

private:
	enum class EGPUResidencyPhase : uint32
	{
		NotAllocated     = 0,
		Allocated        = 1,
		NeedToEvict      = 2, // Allocated but need to evict.
		NeedToUpdate     = 3, // Allocated but need to update LOD or transforms.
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
	uint32                     activeLOD             = 0;

	Transform                  transform;
	Matrix                     prevModelMatrix;
	int32                      transformDirtyCounter = 0; // Was a boolean, but modified to update prev model matrix.
	bool                       bLodDirty             = false;

	uint32                     blasIndex             = 0xffffffff;

	GPUSceneResidency          gpuSceneResidency;
};
