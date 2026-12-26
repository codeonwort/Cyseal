#include "world_stress_test.h"
#include "world_utils.h"

#include "rhi/vertex_buffer_pool.h"
#include "rhi/texture_manager.h"
#include "render/static_mesh.h"
#include "geometry/primitive.h"
#include "geometry/procedural.h"
#include "geometry/meso_geometry.h"
#include "world/material_asset.h"

#define SUN_DIRECTION        normalize(vec3(-1.0f, -1.0f, -1.0f))
#define SUN_ILLUMINANCE      (2.0f * vec3(1.0f, 1.0f, 1.0f))

#define CAMERA_POSITION      vec3(0.0f, 6.0f, 70.0f)
#define CAMERA_LOOKAT        vec3(0.0f, 0.0f, 0.0f)
#define CAMERA_UP            vec3(0.0f, 1.0f, 0.0f)
#define CAMERA_FOV_Y         70.0f
#define CAMERA_Z_NEAR        0.01f
#define CAMERA_Z_FAR         10000.0f

#define NUM_ROWS             400
#define NUM_COLS             100
#define NUM_MATERIALS        20

void World_StressTest::onInitialize()
{
	camera->lookAt(CAMERA_POSITION, CAMERA_LOOKAT, CAMERA_UP);
	camera->perspective(CAMERA_FOV_Y, camera->getAspectRatio(), CAMERA_Z_NEAR, CAMERA_Z_FAR);

	// Ground
	{
		Geometry* planeGeometry = new Geometry;
		ProceduralGeometry::plane(*planeGeometry, 2000.0f, 2000.0f, 2, 2, ProceduralGeometry::EPlaneNormal::Y);

		auto material = makeShared<MaterialAsset>(EMaterialId::DefaultLit);
		material->setAlbedoMultiplier(vec3(0.5f, 0.5f, 0.5f));
		material->setAlbedoTexture(gTextureManager->getSystemTextureWhite2D());
		material->setPerceptualRoughness(0.2f);

		ground = new StaticMesh;
		ground->setPosition(vec3(0.0f, -10.0f, 0.0f));

		MesoGeometryAssets geomAssets = MesoGeometryAssets::createFrom(planeGeometry);
		MesoGeometryAssets::addStaticMeshSections(ground, 0, geomAssets, material);

		scene->addStaticMesh(ground);
	}

	// Spawn boxes
	{
		RNG<float> rng;
		rng.resetSeed(20261226);

		const float spaceX = 4.0f;
		const float rangeY = 100.0f;
		const float spaceZ = 4.0f;
		float x0 = -0.5f * (float)NUM_COLS * spaceX;
		float y0 = -5.0f;
		float z0 = 0.0f;

		struct BoxSpawnParams
		{
			vec3 scale      = vec3(1, 1, 1);
			vec3 position   = vec3(0, 0, 0);
			vec3 axis       = vec3(0, 1, 0);
			float angle     = 0.0f;
		};
		std::vector<BoxSpawnParams> boxSpawnParams;

		for (uint32 row = 0; row < NUM_ROWS; ++row)
		{
			for (uint32 col = 0; col < NUM_COLS; ++col)
			{
				vec3 scale = vec3(1 + 2 * rng.get(), 1 + 2 * rng.get(), 1 + 2 * rng.get());
				vec3 pos = vec3(x0 + spaceX * (float)col, y0 + rangeY * rng.get(), z0 - spaceZ * (float)row);

				float axisX = (0.2f + 0.8f * rng.get()) * (rng.get() < 0.5f ? 1 : -1);
				float axisY = (0.2f + 0.8f * rng.get()) * (rng.get() < 0.5f ? 1 : -1);
				float axisZ = (0.2f + 0.8f * rng.get()) * (rng.get() < 0.5f ? 1 : -1);
				vec3 axis = normalize(vec3(axisX, axisY, axisZ));
				float angle = rng.get() * 180.0f;
				
				boxSpawnParams.push_back({ .scale = scale, .position = pos, .axis = axis, .angle = angle });
			}
		}

		std::vector<SharedPtr<MaterialAsset>> materialAssets;
		for (uint32 i = 0; i < NUM_MATERIALS; ++i)
		{
			vec3 albedo = vec3(0.1f + 0.8f * rng.get(), 0.1f + 0.8f * rng.get(), 0.1f + 0.8f * rng.get());
			float roughness = (rng.get() <= 0.8) ? 0.9f : 0.01f; // Perceptual (CAUTION: the system expects linear !!!)
			float metalMask = (rng.get() <= 0.8) ? 0.0f : 1.0f;

			auto material = makeShared<MaterialAsset>(EMaterialId::DefaultLit);
			material->setAlbedoMultiplier(albedo);
			material->setAlbedoTexture(gTextureManager->getSystemTextureWhite2D());
			material->setPerceptualRoughness(roughness);
			material->setMetalMask(metalMask);

			materialAssets.push_back(material);
		}

		Geometry* geomCube = new Geometry;
		ProceduralGeometry::cube(*geomCube);
		Geometry* geomSphere = new Geometry;
		ProceduralGeometry::icosphere(*geomSphere, 4);

		std::vector<MesoGeometryAssets> geomAssets = {
			MesoGeometryAssets::createFrom(geomCube),
			MesoGeometryAssets::createFrom(geomSphere),
		};

		RNGInt<uint32> geomPicker;
		geomPicker.resetSeed(20261226);
		geomPicker.init(0, (uint32)geomAssets.size() - 1);

		RNGInt<uint32> materialPicker;
		materialPicker.resetSeed(20261226);
		materialPicker.init(0, (uint32)materialAssets.size() - 1);

		for (const BoxSpawnParams& params : boxSpawnParams)
		{
			auto box = new StaticMesh;
			box->setScale(params.scale);
			box->setPosition(params.position);
			box->setRotation(params.axis, params.angle);

			const auto& geom = geomAssets[geomPicker.get()];
			const auto& mat = materialAssets[materialPicker.get()];
			MesoGeometryAssets::addStaticMeshSections(box, 0, geom, mat);

			boxes.push_back(box);
			scene->addStaticMesh(box);
		}
	}

	scene->skyboxTexture = worldUtils::createSkyboxAsset();

	scene->sun.direction = SUN_DIRECTION;
	scene->sun.illuminance = SUN_ILLUMINANCE;
}

void World_StressTest::onTerminate()
{
	delete ground;
	for (StaticMesh* box : boxes) delete box;
	scene->skyboxTexture.reset();
}

void World_StressTest::onTick(float deltaSeconds)
{
	//
}
