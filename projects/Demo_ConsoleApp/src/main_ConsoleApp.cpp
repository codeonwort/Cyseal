#include <iostream>
#include <filesystem>

#include "core/console_application.h"
#include "rhi/dx12/d3d_device.h"
#include "rhi/vulkan/vk_device.h"
#include "rhi/render_command.h"
#include "rhi/global_descriptor_heaps.h"
#include "loader/image_loader.h"
#include "util/resource_finder.h"
#include "util/logging.h"

#define GRAPHICS_API          ERenderDeviceRawAPI::Vulkan
#define ENABLE_DEBUG_LAYER    true
#define ATTACH_GPU_DEBUGGER   false

#define APP_SHADERS_DIR       L"../../projects/Demo_ConsoleApp/src/shaders/"

DEFINE_LOG_CATEGORY_STATIC(LogApp);

// Demo project to test headless app (console-only, no swapchains).

class DemoConsoleApp : public ConsoleApplication
{
protected:
    virtual void onExecute(int argc, wchar_t* argv[]) override
    {
		// #todo-application: How to gracefully manage virtual paths?
		ResourceFinder::get().addBaseDirectory(APP_SHADERS_DIR);

		// ----------------------------------------------------------------
		// Create render device.

		// #todo-application: Just initialize CysealEngine?

        RenderDeviceCreateParams createParams{
			.swapChainParams     = SwapChainCreateParams::noSwapChain(),
			.rawAPI              = GRAPHICS_API,
			.raytracingTier      = ERaytracingTier::MaxTier,
			.vrsTier             = EVariableShadingRateTier::MaxTier,
			.meshShaderTier      = EMeshShaderTier::MaxTier,
			.samplerFeedbackTier = ESamplerFeedbackTier::MaxTier,
			.enableDebugLayer    = ENABLE_DEBUG_LAYER,
			.bAttachGPUDebugger  = ATTACH_GPU_DEBUGGER,
		};

		RenderDevice* renderDevice = new D3DDevice;
		renderDevice->initialize(createParams);
		gRenderDevice = renderDevice;

		gDescriptorHeaps = new(EMemoryTag::RHI) GlobalDescriptorHeaps;
		gDescriptorHeaps->initialize();

		// ----------------------------------------------------------------
		// Render something.

		CYLOG(LogApp, Log, L"Start console app");
		
		// #todo-application: Resource path?
		std::wstring shaderFileName = L"gen_procedural_tex.hlsl";
		std::wstring filepath = ResourceFinder::get().find(shaderFileName);
		if (filepath.size() == 0)
		{
			CYLOG(LogApp, Error, L"Failed to find: %s", shaderFileName.c_str());
		}
		else
		{
			// Create shader pipeline.

			ShaderStage* shader = renderDevice->createShader(EShaderStage::COMPUTE_SHADER, "GenProcTexCS");
			shader->declarePushConstants();
			shader->loadFromFile(shaderFileName.c_str(), "mainCS");

			ComputePipelineState* pso = renderDevice->createComputePipelineState(
				ComputePipelineDesc{ .cs = shader, .nodeMask = 0, }
			);

			// Create texture and its view.

			const uint32 texWidth = 1024, texHeight = 1024;
			Texture* tex = renderDevice->createTexture(
				TextureCreateParams::texture2D(EPixelFormat::R8G8B8A8_UNORM, ETextureAccessFlags::UAV | ETextureAccessFlags::CPU_READBACK, texWidth, texHeight));

			DescriptorHeap* descriptorHeap = renderDevice->createDescriptorHeap(
				DescriptorHeapDesc{
					.type = EDescriptorHeapType::UAV,
					.numDescriptors = 10,
					.flags = EDescriptorHeapFlags::ShaderVisible,
					.nodeMask = 0,
					.purpose = EDescriptorHeapPurpose::Volatile,
				}
			);

			UnorderedAccessView* uav = renderDevice->createUAV(tex,
				UnorderedAccessViewDesc{
					.format = tex->getCreateParams().format,
					.viewDimension = EUAVDimension::Texture2D,
					.texture2D = Texture2DUAVDesc{ .mipSlice = 0, .planeSlice = 0 },
				}
			);

			// Execute shader.

			const uint32 kFrameIndex = 0;
			RenderCommandQueue* commandQueue = renderDevice->getCommandQueue();
			RenderCommandAllocator* commandAllocator = renderDevice->getCommandAllocator(kFrameIndex);
			RenderCommandList* commandList = renderDevice->getCommandList(kFrameIndex);
			
			commandList->reset(commandAllocator);

			TextureBarrierAuto textureBarriers[] = {
				TextureBarrierAuto::toUnorderedAccess(tex, EBarrierSync::COMPUTE_SHADING),
			};
			commandList->barrierAuto(0, nullptr, _countof(textureBarriers), textureBarriers, 0, nullptr);

			ShaderParameterTable SPT{};
			SPT.rwTexture("rwTexture", uav);

			commandList->setComputePipelineState(pso);
			commandList->bindComputeShaderParameters(pso, &SPT, descriptorHeap);
			commandList->dispatchCompute(texWidth / 8, texHeight / 8, 1);

			commandList->close();
			commandAllocator->markValid();
			commandQueue->executeCommandList(commandList, nullptr);
			renderDevice->flushCommandQueue();

			// Readback texture data.

			commandList->reset(commandAllocator);

			Texture::ReadbackRegion region = Texture::ReadbackRegion::mip0(tex);
			SharedPtr<Texture::ReadbackHandle> readbackHandle = tex->requestReadback(commandList, region);
			CHECK(readbackHandle != nullptr);

			commandList->close();
			commandAllocator->markValid();
			commandQueue->executeCommandList(commandList, nullptr);
			renderDevice->flushCommandQueue();
			CHECK(readbackHandle->bAvailable);

			saveRgba8uiImage(L"ConsoleAppOutput.png", (uint8*)readbackHandle->readbackData, texWidth, texHeight);

			// Cleanup.

			delete uav;
			delete descriptorHeap;
			delete tex;
			delete shader;
			delete pso;
		}

		// ----------------------------------------------------------------
		// Destroy render device.

		delete gDescriptorHeaps; gDescriptorHeaps = nullptr;
		renderDevice->destroy();
		delete renderDevice; gRenderDevice = nullptr;
    }

private:
	// Temp utils copied from unit test codebase.
	bool saveRgba8uiImage(const wchar_t* filepath, uint8* rgba8Image, uint32 width, uint32 height)
	{
		std::wstring solutionDir = getSolutionDirectory();
		if (solutionDir.size() > 0)
		{
			std::wstring fullPath = solutionDir + L"intermediate/" + filepath;
			int rowPitch = width * 4;
			bool bRet = ImageLoader::saveAsPng(fullPath, rgba8Image, width, height, rowPitch);
			return bRet;
		}
		return false;
	}
	std::wstring getSolutionDirectory()
	{
		static std::wstring solutionDir;
		if (solutionDir.size() == 0)
		{
			std::filesystem::path currentDir = std::filesystem::current_path();
			int count = 64;
			while (count-- > 0)
			{
				auto sln = currentDir;
				sln.append("CysealSolution.sln");
				if (std::filesystem::exists(sln))
				{
					solutionDir = currentDir.wstring() + L"/";
					break;
				}
				currentDir = currentDir.parent_path();
			}
			CHECK(count >= 0); // Couldn't find solution directory
		}
		return solutionDir;
	}
};

int wmain(int argc, wchar_t* argv[])
{
    ApplicationCreateParams createParams{
        .nativeWindowHandle  = NULL,
        .applicationName     = L"ConsoleApplication",
		.numProgramArguments = argc,
		.programArguments    = argv,
    };

    DemoConsoleApp app;
    EApplicationReturnCode ret = app.launch(createParams);

    return 0;
}
