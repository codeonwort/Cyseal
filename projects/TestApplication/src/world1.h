#pragma once

#include "world.h"
#include "mesh_splatting.h"

class StaticMesh;

class World1 : public World
{
public:
	virtual void onInitialize() override;
	virtual void onTick(float deltaSeconds) override;
	virtual void onTerminate() override;

	virtual void onRenderGUI() override;

private:
	void preparePbrtModels();
	void prepareScene();
	void createTestMeshes();
	void createMeshSplatting();
	void createSkybox();
	void createPbrtResources();
	void deletePbrtResources(bool bImmediate);

	uint32 meshSplattingDelay = 0;
	MeshSplatting meshSplatting;

	StaticMesh* ground = nullptr;
	StaticMesh* wallA = nullptr;
	StaticMesh* glassBox = nullptr;

	std::vector<const char*> pbrtModelNames;
	int32 selectedPbrtModelIx = 0;
	bool bChangePbrtModel = false;
	bool isPbrtBedroomActive() const;

	uint32 pbrtLoadDelay = 0;
	std::vector<StaticMesh*> pbrtMeshes;
	std::vector<InstancedStaticMesh*> pbrtInstancedMeshes;
	std::vector<StaticMesh*> pbrtMeshesToDelete;
	std::vector<InstancedStaticMesh*> pbrtInstancedMeshesToDelete;

	float cameraAnimTimer = 0.0f;
	std::vector<class MaterialAsset*> pbrtEmissives; // For PBRT bedroom only
};
