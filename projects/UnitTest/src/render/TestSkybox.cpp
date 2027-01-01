#include "pch.h"
#include "CppUnitTest.h"
using namespace Microsoft::VisualStudio::CppUnitTestFramework;

#include "test_render_utils.h"
#include "../rhi/test_rhi_utils.h"

#include "core/engine.h"
#include "core/console_application.h"
#include "world/scene.h"
#include "world/camera.h"
#include "util/texture_util.h"
#include "rhi/render_command.h"
#include "rhi/dx12/d3d_device.h"
#include "rhi/vulkan/vk_device.h"

#include <array>

#define CAMERA_POSITION      vec3(50.0f, 0.0f, 30.0f)
#define CAMERA_LOOKAT        vec3(50.0f, 0.0f, 0.0f)
#define CAMERA_UP            vec3(0.0f, 1.0f, 0.0f)
#define CAMERA_FOV_Y         70.0f
#define CAMERA_Z_NEAR        0.01f
#define CAMERA_Z_FAR         10000.0f

#define WINDOW_X             200
#define WINDOW_Y             200
// #todo-test: Readback crashes if NPOT.
#define WINDOW_WIDTH         128
#define WINDOW_HEIGHT        128
#define ASPECT_RATIO         ((float)WINDOW_WIDTH / (float)WINDOW_HEIGHT)

struct ActualImage_Skybox
{
	std::vector<uint8> data;
	uint32 width;
	uint32 height;
};

class SkyboxApplication : public ConsoleApplication
{
public:
	SkyboxApplication(CysealEngine* inEngine, ERenderDeviceRawAPI inGraphicsAPI, ActualImage_Skybox* inActualImage)
		: cysealEngine(inEngine)
		, graphicsAPI(inGraphicsAPI)
		, actualImage(inActualImage)
	{}

protected:
	virtual void onExecute(int argc, wchar_t* argv[]) override
	{
		initialize();
		while (tick())
		{
			//
		}
		terminate();
	}

	void initialize()
	{
		CysealEngineCreateParams engineInit{
			.renderDevice = RenderDeviceCreateParams{
				.swapChainParams  = SwapChainCreateParams::noSwapChain(),
				.rawAPI           = graphicsAPI,
			},
			.rendererType = ERendererType::Standard,
		};

		cysealEngine->startup(engineInit);

		cysealEngine->setRenderResolution(WINDOW_WIDTH, WINDOW_HEIGHT);

		camera.lookAt(CAMERA_POSITION, CAMERA_LOOKAT, CAMERA_UP);
		camera.perspective(CAMERA_FOV_Y, ASPECT_RATIO, CAMERA_Z_NEAR, CAMERA_Z_FAR);

		createResources();

		actualImage->width = WINDOW_WIDTH;
		actualImage->height = WINDOW_HEIGHT;

		TextureCreateParams cameraColorParams = TextureCreateParams::texture2D(
			EPixelFormat::R8G8B8A8_UNORM,
			ETextureAccessFlags::RTV | ETextureAccessFlags::CPU_READBACK,
			actualImage->width, actualImage->height);
		cameraColor = gRenderDevice->createTexture(cameraColorParams);
	}

	void terminate()
	{
		delete cameraColor;
		scene.skyboxTexture = nullptr;
		cysealEngine->shutdown();
	}

	bool tick()
	{
		// #todo-test: Need to wait at least 1 frame, otherwise the result is black. Dunno why...
		bool bNeedReadback = (actualImage->data.size() == 0) && (exitCounter == 1);

		if (exitCounter++ > 1)
		{
			return false;
		}
		else
		{
			SceneProxy* sceneProxy = scene.createProxy();
			RendererOptions rendererOptions{};
			rendererOptions.finalRenderTarget = cameraColor;

			cysealEngine->beginImguiNewFrame();
			/* It won't intervene the result as there's no GUI if I invoke nothing in ImGui. */
			cysealEngine->renderImgui();

			cysealEngine->renderScene(sceneProxy, &camera, rendererOptions);

			delete sceneProxy;

			if (bNeedReadback)
			{
				RenderCommandList* commandList = beginRendering();
				auto handle = cameraColor->requestReadback(commandList, Texture::ReadbackRegion::mip0(cameraColor));
				finishRendering(commandList);
				Assert::IsTrue(handle->bAvailable);

				uint8* readbackData = reinterpret_cast<uint8*>(handle->readbackData);
				actualImage->data.assign(readbackData, readbackData + handle->totalBytes);
			}
		}

		return true;
	}

private:
	void createResources()
	{
		const std::array<std::wstring, 6> skyboxFilepaths = {
			L"skybox_Footballfield/posx.jpg", L"skybox_Footballfield/negx.jpg",
			L"skybox_Footballfield/posy.jpg", L"skybox_Footballfield/negy.jpg",
			L"skybox_Footballfield/posz.jpg", L"skybox_Footballfield/negz.jpg",
		};
		textureUtils::SkyboxParams params{
			.pixelFormat        = EPixelFormat::R8G8B8A8_UNORM,
			.textureAccessFlags = ETextureAccessFlags::SRV | ETextureAccessFlags::CPU_WRITE,
			.mipLevels          = 1,
			.debugName          = L"Texture_skybox",
		};
		scene.skyboxTexture = textureUtils::createSkyboxTexture(skyboxFilepaths, params);
	}

	RenderCommandList* beginRendering()
	{
		RenderCommandList* commandList = gRenderDevice->getCommandList(0);
		RenderCommandAllocator* commandAllocator = gRenderDevice->getCommandAllocator(0);

		commandList->reset(commandAllocator);
		return commandList;
	}
	void finishRendering(RenderCommandList* commandList)
	{
		RenderCommandAllocator* commandAllocator = gRenderDevice->getCommandAllocator(0);
		RenderCommandQueue* commandQueue = gRenderDevice->getCommandQueue();
		SwapChain* nullSwapChain = nullptr;

		commandList->close();
		commandAllocator->markValid();
		commandQueue->executeCommandList(commandList, nullSwapChain);
		gRenderDevice->flushCommandQueue();
	}

private:
	CysealEngine* cysealEngine = nullptr;
	ERenderDeviceRawAPI graphicsAPI;

	Scene scene;
	Camera camera;
	int32 exitCounter = 0;

	Texture* cameraColor = nullptr;
	ActualImage_Skybox* actualImage = nullptr;
};

namespace Render
{
	template<ERenderDeviceRawAPI graphicsAPI>
	class TestSkyboxBase
	{
	protected:
		void RenderSkybox()
		{
			ActualImage_Skybox actualImage;

			CysealEngine cysealEngine;

			ConsoleApplication* app = new SkyboxApplication(&cysealEngine, graphicsAPI, &actualImage);

			ApplicationCreateParams createParams{
				.nativeWindowHandle = (HWND)NULL,
				.applicationName = L"TestSkybox",
			};

			// Enters the main loop.
			EApplicationReturnCode ret = app->launch(createParams);
			static_cast<void>(ret);

			Assert::IsTrue(ret == EApplicationReturnCode::Ok);

			uint32 numDiff = render_test::compareRefImageToRgba8ui(L"TestSkybox/ref.png", actualImage.data.data());
			render_test::saveRgba8uiImage(L"TestSkybox/actual.png", actualImage.data.data(), actualImage.width, actualImage.height);
			if (numDiff != 0)
			{
				render_test::diffAndSaveRgba8uiImage(L"TestSkybox/ref.png", L"TestSkybox/actual.png", actualImage.data.data(), actualImage.width, actualImage.height);
			}
			Assert::AreEqual(0u, numDiff);
		}
	};

	TEST_CLASS(TestSkyboxD3D12), TestSkyboxBase<ERenderDeviceRawAPI::DirectX12>
	{
	public:
		TEST_METHOD(RenderSkybox)
		{
			TestSkyboxBase::RenderSkybox();
		}
	};

	// #todo-test: VK can't run SceneRenderer yet.
#if 0
	TEST_CLASS(TestSkyboxVulkan), TestSkyboxBase<ERenderDeviceRawAPI::Vulkan>
	{
	public:
		TEST_METHOD(RenderSkybox)
		{
			TestSkyboxBase::RenderSkybox();
		}
	};
#endif
}
