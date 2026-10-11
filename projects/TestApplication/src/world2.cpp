#include "world2.h"

#include "rhi/vertex_buffer_pool.h"
#include "rhi/texture_manager.h"
#include "render/static_mesh.h"
#include "render/instanced_static_mesh.h"
#include "geometry/primitive.h"
#include "geometry/procedural.h"
#include "geometry/meso_geometry.h"
#include "world/material_asset.h"
#include "loader/image_loader.h"

#include <array>

#define SUN_DIRECTION        normalize(vec3(-1.0f, -1.0f, -1.0f))
#define SUN_ILLUMINANCE      (2.0f * vec3(1.0f, 1.0f, 1.0f))

#define CAMERA_POSITION      vec3(0.0f, 6.0f, 70.0f)
#define CAMERA_LOOKAT        vec3(0.0f, 0.0f, 0.0f)
#define CAMERA_UP            vec3(0.0f, 1.0f, 0.0f)
#define CAMERA_FOV_Y         70.0f
#define CAMERA_Z_NEAR        0.01f
#define CAMERA_Z_FAR         10000.0f
#define BALL_ROWS            4
#define BALL_COLS            6

#define CREATE_GROUND        1
#define CREATE_STATIC_MESHES 1
#define CREATE_ISM           1

#define GROUND_PBR_TEXTURE   1

void World2::onInitialize()
{
	camera->lookAt(CAMERA_POSITION, CAMERA_LOOKAT, CAMERA_UP);
	camera->perspective(CAMERA_FOV_Y, camera->getAspectRatio(), CAMERA_Z_NEAR, CAMERA_Z_FAR);

#if CREATE_GROUND
	SharedPtr<TextureAsset> groundAlbedo = makeShared<TextureAsset>();
	SharedPtr<TextureAsset> groundNormalMap = makeShared<TextureAsset>();
	SharedPtr<TextureAsset> groundRoughness = makeShared<TextureAsset>();
#if GROUND_PBR_TEXTURE
	{
		ImageLoader imageLoader;

		std::wstring imageFilepaths[] = {
			L"ambientcg-bricks105-1k-jpg/Bricks105_1K-JPG_Color.jpg",
			L"ambientcg-bricks105-1k-jpg/Bricks105_1K-JPG_NormalDX.jpg",
			L"ambientcg-bricks105-1k-jpg/Bricks105_1K-JPG_Roughness.jpg",
		};
		std::array<ImageLoadData*, 3> imageBlobs = { nullptr, nullptr, nullptr };
		for (uint32 i = 0; i < 3; ++i) imageBlobs[i] = imageLoader.load(imageFilepaths[i]);

		ENQUEUE_RENDER_COMMAND(CreateTexture)(
			[albedoWeak = WeakPtr<TextureAsset>(groundAlbedo),
			normalMapWeak = WeakPtr<TextureAsset>(groundNormalMap),
			roughnessWeak = WeakPtr<TextureAsset>(groundRoughness),
			blobs = imageBlobs]
			(RenderCommandList& commandList)
			{
				SharedPtr<TextureAsset> assets[] = { albedoWeak.lock(), normalMapWeak.lock(), roughnessWeak.lock() };
				EPixelFormat formats[] = { EPixelFormat::R8G8B8A8_UNORM, EPixelFormat::R8G8B8A8_UNORM, EPixelFormat::R8G8B8A8_UNORM, };

				for (size_t i = 0; i < 3; ++i)
				{
					TextureCreateParams params = TextureCreateParams::texture2D(
						formats[i],
						ETextureAccessFlags::SRV | ETextureAccessFlags::CPU_WRITE,
						blobs[i]->width, blobs[i]->height, 1);

					Texture* texture = gRenderDevice->createTexture(params);
					texture->uploadData(&commandList, blobs[i]->buffer, blobs[i]->getRowPitch(), blobs[i]->getSlicePitch());

					assets[i]->setGPUResource(SharedPtr<Texture>(texture));

					commandList.enqueueDeferredDealloc(blobs[i]);
				}
			}
		);
	}
#endif
	{
		Geometry* planeGeometry = new Geometry;
		ProceduralGeometry::plane(*planeGeometry,
			100.0f, 100.0f, 2, 2, ProceduralGeometry::EPlaneNormal::Y);

		MesoGeometryAssets geomAssets = MesoGeometryAssets::createFrom(planeGeometry);

#if GROUND_PBR_TEXTURE
		auto material = makeShared<MaterialAsset>(EMaterialId::TempComplex);
		material->setAlbedoTexture(groundAlbedo);
		material->setNormalMapTexture(groundNormalMap);
		material->setRoughnessTexture(groundRoughness);
#else
		auto material = makeShared<MaterialAsset>(EMaterialId::DefaultLit);
		material->setAlbedoMultiplier(vec3(1.0f, 1.0f, 1.0f));
		material->setAlbedoTexture(gTextureManager->getSystemTextureGrey2D());
		material->setRoughness(1.0f);
#endif

		ground = new StaticMesh;
		ground->setPosition(vec3(0.0f, -10.0f, 0.0f));
		MesoGeometryAssets::addStaticMeshSections(ground, 0, geomAssets, material);

		scene->addStaticMesh(ground);
	}
#endif
#if CREATE_STATIC_MESHES
	{
		const uint32 TOTAL_BALLS = BALL_ROWS * BALL_COLS;
		
		SharedPtr<TextureAsset> baseTextures[] = {
			gTextureManager->getSystemTextureWhite2D(),
			gTextureManager->getSystemTextureRed2D(),
			gTextureManager->getSystemTextureGreen2D(),
			gTextureManager->getSystemTextureBlue2D(),
		};
		std::vector<SharedPtr<MaterialAsset>> baseMaterials;
		for (const auto& baseTex : baseTextures)
		{
			auto material = makeShared<MaterialAsset>(EMaterialId::DefaultLit);
			material->setAlbedoTexture(baseTex);
			material->setAlbedoMultiplier(vec3(0.5f, 0.5f, 0.5f));
			material->setRoughness(1.0f);
			baseMaterials.push_back(material);
		}

		balls.reserve(TOTAL_BALLS);
		for (uint32 row = 0; row < BALL_ROWS; ++row)
		{
			for (uint32 col = 0; col < BALL_COLS; ++col)
			{
				float x = (float)col * 6.0f;
				float y = 1.0f;
				float z = 50.0f - (float)row * 10.0f;

				auto ball = new StaticMesh;
				ball->setScale(2.0f);
				ball->setPosition(vec3(x, y, z));
				balls.emplace_back(ball);
				scene->addStaticMesh(ball);

				for (uint32 lod = 0; lod < 3; ++lod)
				{
					Geometry* G = new Geometry;
					ProceduralGeometry::icosphere(*G, 2 - lod);

					MesoGeometryAssets geomAssets = MesoGeometryAssets::createFrom(G);
					auto material = baseMaterials[(row ^ col) % baseMaterials.size()];

					MesoGeometryAssets::addStaticMeshSections(ball, lod, geomAssets, material);
				}
			}
		}
	}
#endif
#if CREATE_ISM
	{
		ism = new InstancedStaticMesh(10);

		for (uint32 i = 0; i < ism->getInstanceCount(); ++i)
		{
			Transform instT;
			instT.setPosition(vec3((float)i * 3.0f, 0.0f, 0.0f));
			ism->setInstanceTransform(i, instT);
		}
		ism->setScale(2.0f);

		auto material = makeShared<MaterialAsset>(EMaterialId::DefaultLit);
		material->setAlbedoTexture(gTextureManager->getSystemTextureRed2D());
		material->setAlbedoMultiplier(vec3(0.5f, 0.5f, 0.5f));
		material->setRoughness(1.0f);

		for (uint32 lod = 0; lod < 3; ++lod)
		{
			Geometry* G = new Geometry;
			ProceduralGeometry::icosphere(*G, 2 - lod);

			MesoGeometryAssets geomAssets = MesoGeometryAssets::createFrom(G);
			MesoGeometryAssets::addInstancedStaticMeshSections(ism, lod, geomAssets, material);
		}

		scene->addInstancedStaticMesh(ism);
	}
#endif

	scene->sun.direction = SUN_DIRECTION;
	scene->sun.illuminance = SUN_ILLUMINANCE;
}

void World2::onTerminate()
{
#if CREATE_GROUND
	delete ground;
#endif
#if CREATE_STATIC_MESHES
	for (auto ball : balls)
	{
		delete ball;
	}
#endif
#if CREATE_ISM
	delete ism;
#endif
}

void World2::onTick(float deltaSeconds)
{
#if CREATE_ISM
	static float sTime = 0.0f;
	sTime += deltaSeconds;
	for (uint32 i = 0; i < ism->getInstanceCount(); ++i)
	{
		Transform instT = ism->getInstanceTransform(i);

		vec3 pos = instT.getPosition();
		pos.y = std::sinf((float)i * 0.3f + sTime * 2.0f);
		instT.setPosition(pos);

		ism->setInstanceTransform(i, instT);
	}
#endif
}
