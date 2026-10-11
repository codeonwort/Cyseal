#include "world1.h"

#include "rhi/render_device.h"
#include "rhi/render_command.h"
#include "rhi/vertex_buffer_pool.h"
#include "rhi/texture_manager.h"
#include "render/static_mesh.h"
#include "render/instanced_static_mesh.h"
#include "render/material.h"
#include "geometry/primitive.h"
#include "geometry/procedural.h"
#include "geometry/meso_geometry.h"
#include "world/gpu_resource_asset.h"
#include "loader/image_loader.h"
#include "loader/pbrt_loader.h"
#include "loader/ply_loader.h"

#include "imgui.h"

#include <array>

#define SUN_DIRECTION        normalize(vec3(-1.0f, -1.0f, -1.0f))
#define SUN_ILLUMINANCE      (2.0f * vec3(1.0f, 1.0f, 1.0f))

#define CREATE_SKYBOX        1

// #todo: Unload for PBRT models other than bedroom
// ... or make a separate world.
#define CREATE_TEST_MESHES   1
#define CRUMPLED_MESHES      0
#define MESH_SPLATTING_DELAY 0

#define LOAD_PBRT_FILE       1
#define PBRT_LOAD_DELAY      30

// living-room contains an invalid leaf texture only for pbrt format :/
// It's tungsten and mitsuba versions are fine.
struct PBRTLoadDesc
{
	std::string  displayName;
	std::wstring filename;
	vec3         position  = vec3(0, 0, 0);
	vec3         scale     = vec3(1, 1, 1);
	vec3         axis      = vec3(0, 1, 0); // For rotation
	float        angle     = 0.0f;          // For rotation
};

#define PBRT_MODEL_NAME_LIVING_ROOM    "Living Room"
#define PBRT_MODEL_NAME_BEDROOM        "Bedroom"
#define PBRT_MODEL_NAME_HOUSE          "House"
#define PBRT_MODEL_NAME_DINING_ROOM    "Dining Room"
#define PBRT_MODEL_NAME_VEACH_MIS      "Veach MIS"
#define PBRT_MODEL_NAME_SAN_MIGUEL     "San Miguel"

PBRTLoadDesc pbrtModelDescs[] = {
	// Fails to load?
	//{
	//	.displayName = PBRT_MODEL_NAME_LIVING_ROOM,
	//	.filename    = L"external/pbrt4/living-room/scene-v4.pbrt",
	//	.position    = vec3(50.0f, -5.0f, 0.0f),
	//	.scale       = vec3(10.0f),
	//},
	{
		.displayName = PBRT_MODEL_NAME_BEDROOM,
		.filename    = L"external/pbrt4_bedroom/bedroom/scene-v4.pbrt",
		.position    = vec3(50.0f, -5.0f, 0.0f),
		.scale       = vec3(10.0f),
	},
	{
		.displayName = PBRT_MODEL_NAME_HOUSE,
		.filename    = L"external/pbrt4_house/house/scene-v4.pbrt",
		.position    = vec3(50.0f, -10.0f, -10.0f),
		.scale       = vec3(5.0f),
	},
	{
		.displayName = PBRT_MODEL_NAME_DINING_ROOM,
		.filename    = L"external/pbrt4_dining_room/dining-room/scene-v4.pbrt",
		.position    = vec3(50.0f, -5.0f, 0.0f),
		.scale       = vec3(10.0f),
	},
	{
		.displayName = PBRT_MODEL_NAME_VEACH_MIS,
		.filename    = L"external/pbrt4_veach_mis/veach-mis/scene-v4.pbrt",
		.position    = vec3(50.0f, -8.0f, -20.0f),
		.scale       = vec3(2.0f),
		.axis        = vec3(0, 1, 0),
		.angle       = 90.0f,
	},
	// Not downloading San Miguel via Setup.ps1 yet.
	// #todo-pbrt-parser: Need to increase VERTEX_BUFFER_POOL_SIZE and INDEX_BUFFER_POOL_SIZE (like 640 MiB each)
	//{
	//	.displayName = PBRT_MODEL_NAME_SAN_MIGUEL,
	//	.filename    = L"external/pbrt4_sanmiguel/sanmiguel-entry.pbrt",
	//	.position    = vec3(50.0f, -5.0f, 0.0f),
	//	.scale       = vec3(1.0f),
	//	.axis        = vec3(1, 0, 0),
	//	.angle       = 90.0f,
	//},
};
static constexpr uint32 kPbrtModelCount = _countof(pbrtModelDescs);

struct CameraAnim
{
	float period = 1.0f;
	vec3 startPos = vec3(60.0f, 0.0f, 30.0f);
	vec3 endPos = vec3(60.0f, 0.0f, 10.0f);
	vec3 lookAt = vec3(50.0f, 0.0f, 0.0f);
	vec3 up = vec3(0.0f, 1.0f, 0.0f);
} cameraAnim;

void World1::onInitialize()
{
	meshSplattingDelay = MESH_SPLATTING_DELAY;
	pbrtLoadDelay = PBRT_LOAD_DELAY;
	preparePbrtModels();
	prepareScene();
}

void World1::onTick(float deltaSeconds)
{
	for (StaticMesh* sm : pbrtMeshesToDelete) delete sm;
	for (InstancedStaticMesh* ism : pbrtInstancedMeshesToDelete) delete ism;
	pbrtMeshesToDelete.clear();
	pbrtInstancedMeshesToDelete.clear();

	// Animate meshes.
	if (appState->rendererOptions.pathTracing == EPathTracingMode::Disabled)
	{
		static float elapsed = 0.0f;
		elapsed += deltaSeconds;

#if CREATE_TEST_MESHES
		//ground->getTransform().setScale(1.0f + 0.2f * cosf(elapsed));
		ground->setRotation(vec3(0.0f, 1.0f, 0.0f), elapsed * 15.0f);

		// Animate balls to see if update of BLAS instance transforms is going well.
		if (meshSplattingDelay == 0) meshSplatting.tick(deltaSeconds);
		else if (--meshSplattingDelay == 0)
		{
			createMeshSplatting();
		}
#endif

#if LOAD_PBRT_FILE
		if (bChangePbrtModel)
		{
			deletePbrtResources(false);
			bChangePbrtModel = false;
			// Vertex buffer pool overflow for now... delete first and load later.
			pbrtLoadDelay = 5;
		}
		if (pbrtLoadDelay > 0)
		{
			if (--pbrtLoadDelay == 0)
			{
				createPbrtResources();
			}
			bChangePbrtModel = false;
		}
#endif

		if (cameraAnimTimer > 0.0f)
		{
			cameraAnimTimer -= deltaSeconds;
			if (cameraAnimTimer < 0.0f) cameraAnimTimer = 0.0f;

			const float k = cameraAnimTimer / cameraAnim.period;
			vec3 pos = cameraAnim.startPos * k + cameraAnim.endPos * (1 - k);
			camera->setPosition(pos);
		}
	}
}

void World1::onTerminate()
{
#if CREATE_TEST_MESHES
	meshSplatting.destroyResources();
	delete ground;
	delete wallA;
	delete glassBox;
#endif
	deletePbrtResources(true);
	scene->skyboxTexture.reset();
}

void World1::onRenderGUI()
{
	const char* windowName = "World1";

	ImGui::Begin(windowName, nullptr, ImGuiWindowFlags_AlwaysAutoResize);

#if LOAD_PBRT_FILE
	ImGui::SeparatorText("PBRT model");

	ImGui::BeginDisabled(bChangePbrtModel || pbrtLoadDelay > 0);
	if (ImGui::Combo("##PBRT Model Index", &selectedPbrtModelIx, pbrtModelNames.data(), (int32)pbrtModelNames.size()))
	{
		bChangePbrtModel = true;
	}
	ImGui::EndDisabled();

	if (isPbrtBedroomActive())
	{
		ImGui::SeparatorText("PBRT bedroom");
		if (ImGui::Button("Animate camera"))
		{
			cameraAnimTimer = cameraAnim.period;
			camera->lookAt(cameraAnim.startPos, cameraAnim.lookAt, cameraAnim.up);
		}

		ImGui::SeparatorText("Emissive materials");
		for (size_t i = 0; i < pbrtEmissives.size(); ++i)
		{
			std::string r = "R" + std::to_string(i);
			std::string g = "G" + std::to_string(i);
			std::string b = "B" + std::to_string(i);

			vec3 em = pbrtEmissives[i]->getEmission();
			bool xc = ImGui::SliderFloat(r.data(), &em.x, 0.0f, 10.0f, "%.1f", ImGuiSliderFlags_AlwaysClamp);
			bool yc = ImGui::SliderFloat(g.data(), &em.y, 0.0f, 10.0f, "%.1f", ImGuiSliderFlags_AlwaysClamp);
			bool zc = ImGui::SliderFloat(b.data(), &em.z, 0.0f, 10.0f, "%.1f", ImGuiSliderFlags_AlwaysClamp);
			if (xc || yc || zc) pbrtEmissives[i]->setEmission(em);
		}
	}
#endif
	
	float windowX = ImGui::GetMainViewport()->Size.x - ImGui::GetWindowSize().x - 10.0f;
	ImGui::SetWindowPos(windowName, ImVec2(windowX, 10.0f));

	ImGui::End();
}

void World1::preparePbrtModels()
{
#if LOAD_PBRT_FILE
	pbrtModelNames.clear();
	for (uint32 i = 0; i < kPbrtModelCount; ++i)
	{
		pbrtModelNames.push_back(pbrtModelDescs[i].displayName.c_str());
	}
#endif
}

void World1::prepareScene()
{
#if CREATE_SKYBOX
	createSkybox();
#endif
#if CREATE_TEST_MESHES
	createTestMeshes();
#endif
#if LOAD_PBRT_FILE
	if (pbrtLoadDelay == 0) createPbrtResources();
#endif

	scene->sun.direction = SUN_DIRECTION;
	scene->sun.illuminance = SUN_ILLUMINANCE;
}

void World1::createTestMeshes()
{
	ImageLoader imageLoader;
	ImageLoadData* imageBlob = imageLoader.load(L"bee.png");
	if (imageBlob == nullptr)
	{
		imageBlob = new ImageLoadData;

		// Fill random image
		imageBlob->numComponents = 4;
		imageBlob->width = 256;
		imageBlob->height = 256;
		imageBlob->length = 256 * 256 * 4;
		imageBlob->buffer = new uint8[imageBlob->length];
		int32 p = 0;
		for (int32 y = 0; y < 256; ++y)
		{
			for (int32 x = 0; x < 256; ++x)
			{
				imageBlob->buffer[p] = (uint8)(x ^ y);
				imageBlob->buffer[p+1] = (uint8)(x ^ y);
				imageBlob->buffer[p+2] = (uint8)(x ^ y);
				imageBlob->buffer[p+3] = 0xff;
				p += 4;
			}
		}
	}

	SharedPtr<TextureAsset> albedoTexture = makeShared<TextureAsset>();
	ENQUEUE_RENDER_COMMAND(CreateTexture)(
		[texWeak = WeakPtr<TextureAsset>(albedoTexture), imageBlob](RenderCommandList& commandList)
		{
			SharedPtr<TextureAsset> tex = texWeak.lock();
			CHECK(tex != nullptr);

			TextureCreateParams params = TextureCreateParams::texture2D(
				EPixelFormat::R8G8B8A8_UNORM,
				ETextureAccessFlags::SRV | ETextureAccessFlags::CPU_WRITE,
				imageBlob->width, imageBlob->height, 1);

			Texture* texture = gRenderDevice->createTexture(params);
			texture->uploadData(&commandList, imageBlob->buffer, imageBlob->getRowPitch(), imageBlob->getSlicePitch());
			texture->setDebugName(TEXT("Texture_albedoTest"));

			tex->setGPUResource(SharedPtr<Texture>(texture));

			commandList.enqueueDeferredDealloc(imageBlob);
		}
	);

	if (meshSplattingDelay == 0)
	{
		createMeshSplatting();
	}

	// Ground
	{
		Geometry* planeGeometry = new Geometry;
#if CRUMPLED_MESHES
		ProceduralGeometry::crumpledPaper(*planeGeometry,
			100.0f, 100.0f, 16, 16,
			2.0f,
			ProceduralGeometry::EPlaneNormal::Y);
#else
		ProceduralGeometry::plane(*planeGeometry,
			100.0f, 100.0f, 2, 2,
			ProceduralGeometry::EPlaneNormal::Y);
#endif
		MesoGeometryAssets geomAssets = MesoGeometryAssets::createFrom(planeGeometry);

		auto material = makeShared<MaterialAsset>(EMaterialId::DefaultLit);
		material->setAlbedoMultiplier(vec3(0.1f));
		material->setAlbedoTexture(gTextureManager->getSystemTextureWhite2D());
		material->setPerceptualRoughness(0.005f);
		material->setDoubleSided(true);

		ground = new StaticMesh;
		ground->setPosition(vec3(0.0f, -10.0f, 0.0f));
		MesoGeometryAssets::addStaticMeshSections(ground, 0, geomAssets, material);

		scene->addStaticMesh(ground);
	}

	// wallA
	{
		Geometry* planeGeometry = new Geometry;
#if CRUMPLED_MESHES
		ProceduralGeometry::crumpledPaper(*planeGeometry,
			50.0f, 50.0f, 16, 16,
			1.0f,
			ProceduralGeometry::EPlaneNormal::X);
#else
		ProceduralGeometry::plane(*planeGeometry,
			50.0f, 50.0f, 2, 2,
			ProceduralGeometry::EPlaneNormal::X);
#endif
		MesoGeometryAssets geomAssets = MesoGeometryAssets::createFrom(planeGeometry);

		auto material = makeShared<MaterialAsset>(EMaterialId::DefaultLit);
		material->setAlbedoMultiplier(vec3(0.1f));
		material->setAlbedoTexture(albedoTexture);
		material->setPerceptualRoughness(0.1f);
		material->setDoubleSided(true);

		wallA = new StaticMesh;
		wallA->setPosition(vec3(-25.0f, 0.0f, 0.0f));
		wallA->setRotation(vec3(0.0f, 0.0f, 1.0f), -10.0f);
		MesoGeometryAssets::addStaticMeshSections(wallA, 0, geomAssets, material);

		scene->addStaticMesh(wallA);
	}

	// glassBox
	{
		Geometry* geometry = new Geometry;
		ProceduralGeometry::icosphere(*geometry, 1);
		AABB localBounds = geometry->localBounds;

		auto material = makeShared<MaterialAsset>(EMaterialId::Glass);
		material->setAlbedoMultiplier(vec3(0.0f));
		material->setAlbedoTexture(gTextureManager->getSystemTextureWhite2D());
		material->setPerceptualRoughness(0.1f);
		material->setIndexOfRefraction(IoR::CrownGlass);

		MesoGeometryAssets geomAssets = MesoGeometryAssets::createFrom(geometry);

		glassBox = new StaticMesh;
		glassBox->setScale(10.0f);
		MesoGeometryAssets::addStaticMeshSections(glassBox, 0, geomAssets, material);

		scene->addStaticMesh(glassBox);
	}
}

void World1::createMeshSplatting()
{
	meshSplatting.createResources(
		MeshSplatting::CreateParams{
			.center = vec3(0.0f, -4.0f, 0.0f),
			.radius = 16.0f,
			.height = 20.0f,
			.numLoop = 2,
			.numMeshes = 32
		}
	);
	for (StaticMesh* sm : meshSplatting.getStaticMeshes())
	{
		scene->addStaticMesh(sm);
	}
}

void World1::createSkybox()
{
	ImageLoader imageLoader;

	// Skybox
	std::wstring skyboxFilepaths[] = {
		L"skybox_Footballfield/posx.jpg", L"skybox_Footballfield/negx.jpg",
		L"skybox_Footballfield/posy.jpg", L"skybox_Footballfield/negy.jpg",
		L"skybox_Footballfield/posz.jpg", L"skybox_Footballfield/negz.jpg",
	};
	std::array<ImageLoadData*, 6> skyboxBlobs = { nullptr, };
	bool bValidSkyboxBlobs = true;
	for (uint32 i = 0; i < 6; ++i)
	{
		skyboxBlobs[i] = imageLoader.load(skyboxFilepaths[i]);
		bValidSkyboxBlobs = bValidSkyboxBlobs
			&& (skyboxBlobs[i] != nullptr)
			&& (skyboxBlobs[i]->width == skyboxBlobs[0]->width)
			&& (skyboxBlobs[i]->height == skyboxBlobs[0]->height);
	}
	if (bValidSkyboxBlobs)
	{
		SharedPtr<TextureAsset> skyboxTexture = makeShared<TextureAsset>();
		ENQUEUE_RENDER_COMMAND(CreateSkybox)(
			[texWeak = WeakPtr<TextureAsset>(skyboxTexture), skyboxBlobs](RenderCommandList& commandList) {
				SharedPtr<TextureAsset> tex = texWeak.lock();
				CHECK(tex != nullptr);

				TextureCreateParams params = TextureCreateParams::textureCube(
					EPixelFormat::R8G8B8A8_UNORM,
					ETextureAccessFlags::SRV | ETextureAccessFlags::CPU_WRITE,
					skyboxBlobs[0]->width, skyboxBlobs[0]->height, 1);

				Texture* texture = gRenderDevice->createTexture(params);
				for (uint32 i = 0; i < 6; ++i)
				{
					texture->uploadData(&commandList,
						skyboxBlobs[i]->buffer,
						skyboxBlobs[i]->getRowPitch(),
						skyboxBlobs[i]->getSlicePitch(),
						i);
				}
				texture->setDebugName(TEXT("Texture_skybox"));

				tex->setGPUResource(SharedPtr<Texture>(texture));

				for (ImageLoadData* imageBlob : skyboxBlobs)
				{
					commandList.enqueueDeferredDealloc(imageBlob);
				}
			}
		);
		scene->skyboxTexture = skyboxTexture;
	}
}

void World1::createPbrtResources()
{
	const PBRTLoadDesc& modelDesc = pbrtModelDescs[selectedPbrtModelIx];

	// #todo-pathtracing: Something messed up if the pbrt mesh is added prior to other meshes.
	// Currently only pbrt mesh contains multiple mesh sections.
	// It's highly suspicious that mesh index, gpu scene item index, and material index are out of sync.
	PBRT4Loader pbrtLoader;
	PBRT4Scene* pbrtScene = pbrtLoader.loadFromFile(modelDesc.filename);

	if (isPbrtBedroomActive())
	{
		pbrtEmissives.clear();
		for (size_t i = 0; i < pbrtScene->triangleMeshes.size(); ++i)
		{
			MaterialAsset* mat = pbrtScene->triangleMeshes[i].material.get();
			if (mat->getEmission().x > 0.0f)
			{
				pbrtEmissives.push_back(mat);
			}
		}

		MaterialAsset* M_curtains = pbrtLoader.findNamedMaterial("Curtains");
		if (M_curtains != nullptr)
		{
			M_curtains->setDoubleSided(true);
		}
	}

	if (pbrtScene != nullptr)
	{
		PBRT4Scene::ToCyseal ret = PBRT4Scene::toCyseal(pbrtScene);

		pbrtMeshes = std::move(ret.rootObjects);
		for (StaticMesh* pbrtMesh : pbrtMeshes)
		{
			pbrtMesh->setPosition(modelDesc.position);
			pbrtMesh->setScale(modelDesc.scale);
			pbrtMesh->setRotation(modelDesc.axis, modelDesc.angle);

			scene->addStaticMesh(pbrtMesh);
		}

		pbrtInstancedMeshes = std::move(ret.instancedObjects);
		for (InstancedStaticMesh* pbrtInst : pbrtInstancedMeshes)
		{
			pbrtInst->setPosition(modelDesc.position);
			pbrtInst->setScale(modelDesc.scale);
			pbrtInst->setRotation(modelDesc.axis, modelDesc.angle);

			scene->addInstancedStaticMesh(pbrtInst);
		}

		ENQUEUE_RENDER_COMMAND(DeallocPbrtScene)(
			[pbrtScene](RenderCommandList& commandList) {
				commandList.enqueueDeferredDealloc(pbrtScene);
			}
		);
	}
}

void World1::deletePbrtResources(bool bImmediate)
{
#if LOAD_PBRT_FILE
	if (bImmediate)
	{
		for (StaticMesh* pbrtMesh : pbrtMeshes) delete pbrtMesh;
		for (InstancedStaticMesh* pbrtInst : pbrtInstancedMeshes) delete pbrtInst;
	}
	else
	{
		for (StaticMesh* pbrtMesh : pbrtMeshes)
		{
			scene->removeStaticMesh(pbrtMesh);
			pbrtMeshesToDelete.push_back(pbrtMesh);
		}
		for (InstancedStaticMesh* pbrtInst : pbrtInstancedMeshes)
		{
			scene->removeInstancedStaticMesh(pbrtInst);
			pbrtInstancedMeshesToDelete.push_back(pbrtInst);
		}
	}
	pbrtMeshes.clear();
	pbrtInstancedMeshes.clear();
#endif
}

bool World1::isPbrtBedroomActive() const
{
#if LOAD_PBRT_FILE
	return 0 == std::strncmp(pbrtModelNames[selectedPbrtModelIx], PBRT_MODEL_NAME_BEDROOM, _countof(PBRT_MODEL_NAME_BEDROOM));
#else
	return false;
#endif
}
