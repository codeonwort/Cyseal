#include "app.h"
#include "world1.h"
#include "world2.h"
#include "world_specular.h"
#include "world_stress_test.h"

#include "core/core_minimal.h"
#include "memory/memory_tracker.h"
#include "rhi/render_device_capabilities.h"
#include "util/profiling.h"
#include "imgui.h"

/* -------------------------------------------------------
					CONFIGURATION
--------------------------------------------------------*/
#define RENDERER_PRESET      0

#if RENDERER_PRESET == 0
	#define RAW_API          ERenderDeviceRawAPI::DirectX12
	#define RENDERER_TYPE    ERendererType::Standard
#elif RENDERER_PRESET == 1
	#define RAW_API          ERenderDeviceRawAPI::DirectX12
	#define RENDERER_TYPE    ERendererType::Null
#elif RENDERER_PRESET == 2
	#define RAW_API          ERenderDeviceRawAPI::Vulkan
	#define RENDERER_TYPE    ERendererType::Standard
#elif RENDERER_PRESET == 3
	#define RAW_API          ERenderDeviceRawAPI::Vulkan
	#define RENDERER_TYPE    ERendererType::Null
#endif

#define WINDOW_TYPE          EWindowType::WINDOWED
#define RAYTRACING_TIER      ERaytracingTier::MaxTier

#define START_WORLD          EWorldIndex::World1
// Camera position and direction can be overriden by world.
#define CAMERA_POSITION      vec3(50.0f, 0.0f, 30.0f)
#define CAMERA_LOOKAT        vec3(50.0f, 0.0f, 0.0f)
#define CAMERA_UP            vec3(0.0f, 1.0f, 0.0f)
#define CAMERA_FOV_Y         70.0f
#define CAMERA_Z_NEAR        0.01f
#define CAMERA_Z_FAR         10000.0f
// Per second
#define CAMERA_SPEED_FORWARD 20.0f
#define CAMERA_SPEED_UP      20.0f
#define CAMERA_SPEED_RIGHT   20.0f

enum class EWorldIndex : uint32
{
	World1           = 0,
	World2           = 1,
	World_Specular   = 2,
	World_StressTest = 3,

	Count,
};
static const char** getWorldNames()
{
	static const char* names[] = {
		"World1",
		"World2",
		"World_Specular",
		"World_StressTest",
	};
	static_assert(_countof(names) == (int)EWorldIndex::Count);
	return names;
}
World* createWorldInstance(EWorldIndex worldIndex)
{
	switch (worldIndex)
	{
		case EWorldIndex::World1           : return new(EMemoryTag::World) World1;
		case EWorldIndex::World2           : return new(EMemoryTag::World) World2;
		case EWorldIndex::World_Specular   : return new(EMemoryTag::World) World_Specular;
		case EWorldIndex::World_StressTest : return new(EMemoryTag::World) World_StressTest;

		case EWorldIndex::Count:
		default:
			CHECK_NO_ENTRY();
	}
	return nullptr;
}


/* -------------------------------------------------------
					APPLICATION
--------------------------------------------------------*/
CysealEngine cysealEngine;

DEFINE_LOG_CATEGORY_STATIC(LogApplication);

void TestApplication::resetSceneAndCamera()
{
	// World instances will add various objects to the scene.
	scene = Scene{};

	// May overwritten by world.
	camera.lookAt(CAMERA_POSITION, CAMERA_LOOKAT, CAMERA_UP);
	camera.perspective(CAMERA_FOV_Y, getAspectRatio(), CAMERA_Z_NEAR, CAMERA_Z_FAR);
}

bool TestApplication::onInitialize()
{
	SwapChainCreateParams swapChainParams{
		.bHeadless          = false,
		.nativeWindowHandle = getHWND(),
		.windowType         = WINDOW_TYPE,
		.windowWidth        = getWindowWidth(),
		.windowHeight       = getWindowHeight(),
	};

	CysealEngineCreateParams engineInit{
		.renderDevice = RenderDeviceCreateParams{
			.swapChainParams  = swapChainParams,
			.rawAPI           = RAW_API,
			.raytracingTier   = RAYTRACING_TIER,
		},
		.rendererType = RENDERER_TYPE,
	};
	cysealEngine.startup(engineInit);
	cysealEngine.setRenderAndDisplayResolution(getWindowWidth(), getWindowHeight());

	newViewportWidth = getWindowWidth();
	newViewportHeight = getWindowHeight();

	resetSceneAndCamera();

	appState.currentWorldIndex = (int32)START_WORLD;

	world = createWorldInstance((EWorldIndex)appState.currentWorldIndex);
	world->preinitialize(&scene, &camera, &appState);
	world->onInitialize();

	return true;
}

void TestApplication::onTick(float deltaSeconds)
{
	// #todo-renderthread: Start to render using prev frame's scene proxy.

	if (bChangeWorld)
	{
		// Clear GPU scene residency.
		scene.clearAllGpuRelatedObjects();
		SceneProxy* sceneProxy = scene.createProxy();
		// #todo-renderer: Better to run only GPUScene pass, excluding other render passes.
		cysealEngine.renderScene(sceneProxy, &camera, appState.rendererOptions);
		delete sceneProxy;

		world->onTerminate();
		delete world;

		scene.garbageCollect();
		resetSceneAndCamera();

		world = createWorldInstance((EWorldIndex)appState.currentWorldIndex);
		world->preinitialize(&scene, &camera, &appState);
		world->onInitialize();
	}

	{
		SCOPED_CPU_EVENT(WorldLogic);

		{
			wchar_t buf[256];
			float newFPS = 1.0f / deltaSeconds;

			// 1 frame time includes 1 interpolated frame + 1 real frame, so 2x frame rate.
			// #todo-fsr3-present: Need to measure real FPS. Inaccurate e.g., if vsync is enabled and base framerate is already as fast as monitor refresh rate.
			if (appState.rendererOptions.bGenerateFrame) newFPS *= 2.0f;

			framesPerSecond += 0.05f * (newFPS - framesPerSecond);
			swprintf_s(buf, L"Hello World / FPS: %.2f", framesPerSecond);
			setWindowTitle(std::wstring(buf));
		}

		// Control camera by user input.
		bool bCameraHasMoved = false;
		{
			const bool bInputLeft = ImGui::IsKeyDown(ImGuiKey_A) || ImGui::IsKeyDown(ImGuiKey_GamepadLStickLeft);
			const bool bInputRight = ImGui::IsKeyDown(ImGuiKey_D) || ImGui::IsKeyDown(ImGuiKey_GamepadLStickRight);
			const bool bInputFront = ImGui::IsKeyDown(ImGuiKey_W) || ImGui::IsKeyDown(ImGuiKey_GamepadLStickUp);
			const bool bInputBack = ImGui::IsKeyDown(ImGuiKey_S) || ImGui::IsKeyDown(ImGuiKey_GamepadLStickDown);
			const bool bInputRotateLeft = ImGui::IsKeyDown(ImGuiKey_Q) || ImGui::IsKeyDown(ImGuiKey_GamepadRStickLeft);
			const bool bInputRotateRight = ImGui::IsKeyDown(ImGuiKey_E) || ImGui::IsKeyDown(ImGuiKey_GamepadRStickRight);
			const bool bInputRotateUp = ImGui::IsKeyDown(ImGuiKey_Z) || ImGui::IsKeyDown(ImGuiKey_GamepadRStickUp);
			const bool bInputRotateDown = ImGui::IsKeyDown(ImGuiKey_C) || ImGui::IsKeyDown(ImGuiKey_GamepadRStickDown);
			const bool bInputUp = ImGui::IsKeyDown(ImGuiKey_GamepadR2);
			const bool bInputDown = ImGui::IsKeyDown(ImGuiKey_GamepadL2);

			float moveX = bInputLeft ? -1.0f : bInputRight ? 1.0f : 0.0f;
			float moveY = bInputUp ? 1.0f : bInputDown ? -1.0f : 0.0f;
			float moveZ = bInputFront ? 1.0f : bInputBack ? -1.0f : 0.0f;
			float rotateY = bInputRotateLeft ? -1.0f : bInputRotateRight ? 1.0f : 0.0f;
			float rotateX = bInputRotateUp ? 1.0f : bInputRotateDown ? -1.0f : 0.0f;

			bCameraHasMoved = (moveX != 0.0f || moveZ != 0.0f || rotateY != 0.0f || rotateX != 0.0f);

			camera.rotatePitch(rotateX * deltaSeconds * 45.0f);
			camera.rotateYaw(rotateY * deltaSeconds * 45.0f);
			camera.moveForward(moveZ * deltaSeconds * CAMERA_SPEED_FORWARD);
			camera.moveUp(moveY * deltaSeconds * CAMERA_SPEED_UP);
			camera.moveRight(moveX * deltaSeconds * CAMERA_SPEED_RIGHT);
		}
		appState.rendererOptions.pathTracing.bCameraHasMoved = bCameraHasMoved;

		const uint32 PATH_TRACING_MAX_FRAMES = (uint32)appState.pathTracingMaxFrames;

		if (appState.rendererOptions.pathTracing.mode == EPathTracingMode::Disabled)
		{
			appState.pathTracingNumFrames = 0;
			appState.rendererOptions.pathTracing.denoiserState = EPathTracingDenoiserState::WaitForFrameAccumulation;
		}
		else if (appState.rendererOptions.pathTracing.mode == EPathTracingMode::Offline)
		{
			if (bCameraHasMoved)
			{
				appState.pathTracingNumFrames = 0;
				appState.rendererOptions.pathTracing.denoiserState = EPathTracingDenoiserState::WaitForFrameAccumulation;
			}
			else
			{
				appState.pathTracingNumFrames += 1;
				if (appState.pathTracingNumFrames == PATH_TRACING_MAX_FRAMES)
				{
					appState.rendererOptions.pathTracing.denoiserState = EPathTracingDenoiserState::DenoiseNow;
				}
				else if (appState.pathTracingNumFrames > PATH_TRACING_MAX_FRAMES)
				{
					appState.rendererOptions.pathTracing.denoiserState = EPathTracingDenoiserState::KeepDenoisingResult;
				}
			}
		}
		else if (appState.rendererOptions.pathTracing.mode == EPathTracingMode::RealtimeReconstruction)
		{
			appState.pathTracingNumFrames = (std::min)(appState.pathTracingNumFrames + 1, PATH_TRACING_MAX_FRAMES);
			appState.rendererOptions.pathTracing.denoiserState = EPathTracingDenoiserState::WaitForFrameAccumulation;
		}
		else if (appState.rendererOptions.pathTracing.mode == EPathTracingMode::RealtimeDenoising)
		{
			appState.pathTracingNumFrames = (std::min)(appState.pathTracingNumFrames + 1, PATH_TRACING_MAX_FRAMES);
			appState.rendererOptions.pathTracing.denoiserState = EPathTracingDenoiserState::DenoiseNow;
		}
		else
		{
			CHECK_NO_ENTRY();
		}

		world->onTick(deltaSeconds);
	}

	// #todo: Move rendering loop to engine
	{
		SCOPED_CPU_EVENT(ExecuteRenderer);

		scene.updateMeshLODs(camera, appState.rendererOptions);

		SceneProxy* sceneProxy = scene.createProxy();

		if (bViewportNeedsResize)
		{
			float k = (float)appState.displayScale / 100.0f;
			cysealEngine.setDisplayResolution(newViewportWidth, newViewportHeight);
			cysealEngine.setRenderResolution((uint32)(k * (float)newViewportWidth), (uint32)(k * (float)newViewportHeight));
			bViewportNeedsResize = false;
		}

		cysealEngine.beginImguiNewFrame();
		{
			if (world != nullptr)
			{
				world->onRenderGUI();
			}

			//ImGui::ShowDemoWindow(0);

			ImGui::Begin("Cyseal");

			ImGuiTreeNodeFlags sectionDefaultFlags = 0; //ImGuiTreeNodeFlags_DefaultOpen;

			if (ImGui::CollapsingHeader("Resolution", sectionDefaultFlags))
			{
				int32 oldDisplayScale = appState.displayScale;
				ImGui::SliderInt("Display Scale", &appState.displayScale, 25, 200, "%d percent", ImGuiSliderFlags_AlwaysClamp);
				bViewportNeedsResize = oldDisplayScale != appState.displayScale;
				if (!appState.rendererOptions.resolutionScaleAvailable())
				{
					ImGui::BeginDisabled();
				}
				ImGui::SliderInt("Render Scale", &appState.renderResolutionScale, 25, 100, "%d percent", ImGuiSliderFlags_AlwaysClamp);
				appState.rendererOptions.setResolutionScale(appState.renderResolutionScale);
				if (!appState.rendererOptions.resolutionScaleAvailable())
				{
					ImGui::Text("Render Scale is unavailable for path tracing");
					ImGui::EndDisabled();
				}
			}

			if (ImGui::CollapsingHeader("Indirect Draw", sectionDefaultFlags))
			{
				if (ImGui::BeginTable("##Indirect Draw", 2))
				{
					ImGui::TableNextRow();
					ImGui::TableNextColumn(); ImGui::Text("Indirect Draw Mode");
					ImGui::TableNextColumn(); ImGui::Combo("##Indirect Draw Mode", &appState.selectedIndirectDrawMode, getIndirectDrawModeNames(), (int32)EIndirectDrawMode::Count);
					ImGui::EndTable();
				}
				appState.rendererOptions.indirectDrawMode = (EIndirectDrawMode)appState.selectedIndirectDrawMode;

				if (appState.rendererOptions.indirectDrawMode == EIndirectDrawMode::Disabled)
				{
					ImGui::BeginDisabled();
				}
				ImGui::Checkbox("GPU Culling", &appState.rendererOptions.bEnableGPUCulling);
				if (appState.rendererOptions.indirectDrawMode == EIndirectDrawMode::Disabled)
				{
					ImGui::EndDisabled();
				}
			}

			if (ImGui::CollapsingHeader("Depth and Visibility", sectionDefaultFlags))
			{
				ImGui::Checkbox("Depth Prepass", &appState.rendererOptions.bEnableDepthPrepass);
				if (!appState.rendererOptions.bEnableDepthPrepass)
				{
					ImGui::BeginDisabled();
				}
				ImGui::Checkbox("Depth Prepass - Visibility Buffer", &appState.rendererOptions.bEnableVisibilityBuffer);
				if (!appState.rendererOptions.bEnableDepthPrepass)
				{
					ImGui::EndDisabled();
				}
			}

			if (ImGui::CollapsingHeader("Frame Generation", sectionDefaultFlags))
			{
				const bool bMaxFpsChanged = ImGui::SliderFloat("Max FPS", &appState.maxFrameRate, 30.0f, 480.0f);
				if (bMaxFpsChanged)
				{
					setFPSLimit(appState.maxFrameRate);
				}
				ImGui::Checkbox("Force VSync", &appState.rendererOptions.bForceVSync);
				if (appState.rendererOptions.pathTracing.mode != EPathTracingMode::Disabled)
				{
					ImGui::BeginDisabled();
				}
				ImGui::Checkbox("Generate frames", &appState.rendererOptions.bGenerateFrame);
				if (appState.rendererOptions.pathTracing.mode != EPathTracingMode::Disabled)
				{
					ImGui::EndDisabled();
				}
			}

			if (ImGui::CollapsingHeader("Debug Visualization", sectionDefaultFlags))
			{
				if (ImGui::BeginTable("##Debug Visualization", 2))
				{
					ImGui::TableNextRow();
					ImGui::TableNextColumn(); ImGui::Text("Mode");
					ImGui::TableNextColumn(); ImGui::Combo("##Debug Visualization Mode", &appState.selectedBufferVisualizationMode, getBufferVisualizationModeNames(), (int32)EBufferVisualizationMode::Count);

					if (appState.selectedBufferVisualizationMode == (int32)EBufferVisualizationMode::GBuffer)
					{
						ImGui::TableNextColumn(); ImGui::Text("Debug Mode");
						ImGui::TableNextColumn(); ImGui::Combo("##GBuffer Debug Mode", &appState.selectedGBufferDebugMode, getGBufferDebugModeNames(), (int32)EGBufferDebugMode::Count);
						appState.rendererOptions.gbufferDebugMode = (EGBufferDebugMode)appState.selectedGBufferDebugMode;
					}
					else if (appState.selectedBufferVisualizationMode == (int32)EBufferVisualizationMode::VisibilityBuffer)
					{
						ImGui::TableNextColumn(); ImGui::Text("Debug Mode");
						ImGui::TableNextColumn(); ImGui::Combo("##Visibility Buffer Debug Mode", &appState.selectedVisibilityBufferDebugMode, getVisibilityBufferDebugModeNames(), (int32)EVisibilityBufferDebugMode::Count);
						appState.rendererOptions.visibilityBufferDebugMode = (EVisibilityBufferDebugMode)appState.selectedVisibilityBufferDebugMode;
					}
					else if (appState.selectedBufferVisualizationMode == (int32)EBufferVisualizationMode::IndirectDiffuse)
					{
						ImGui::TableNextColumn(); ImGui::Text("Debug Mode");
						ImGui::TableNextColumn(); ImGui::Combo("##Indirect Diffuse Reflection Debug Mode", &appState.selectedIndirectDiffuseDebugMode, getIndirectDiffuseDebugModeNames(), (int32)EIndirectDiffuseDebugMode::Count);
						appState.rendererOptions.indirectDiffuse.debugMode = (EIndirectDiffuseDebugMode)appState.selectedIndirectDiffuseDebugMode;
					}

					ImGui::EndTable();
				}
				appState.rendererOptions.bufferVisualization = (EBufferVisualizationMode)appState.selectedBufferVisualizationMode;
			}

			if (ImGui::CollapsingHeader("Ray Tracing", sectionDefaultFlags))
			{
				ImGui::SeparatorText("Ray Traced Shadows");
				if (ImGui::BeginTable("##Ray Traced Shadows", 2))
				{
					ImGui::TableNextRow();
					ImGui::TableNextColumn(); ImGui::Text("Mode");
					ImGui::TableNextColumn(); ImGui::Combo("##Ray Traced Shadows Mode", &appState.selectedRayTracedShadowsMode, getRayTracedShadowsModeNames(), (int32)ERayTracedShadowsMode::Count);
					ImGui::EndTable();
				}
				appState.rendererOptions.rayTracedShadows = (ERayTracedShadowsMode)appState.selectedRayTracedShadowsMode;

				ImGui::SeparatorText("Indirect Diffuse Reflection");
				if (ImGui::BeginTable("##Indirect Diffuse Reflection", 2))
				{
					ImGui::TableNextRow();
					ImGui::TableNextColumn(); ImGui::Text("Mode");
					ImGui::TableNextColumn(); ImGui::Combo("##Indirect Diffuse Reflection Mode", &appState.selectedIndirectDiffuseMode, getIndirectDiffuseModeNames(), (int32)EIndirectDiffuseMode::Count);
					ImGui::TableNextColumn(); ImGui::Text("Denoiser cPhi"); // color weight
					ImGui::TableNextColumn(); ImGui::SliderFloat("##Indirect Diffuse cPhi", &appState.rendererOptions.indirectDiffuse.cPhi, 0.0f, 16.0f, "%.2f");
					ImGui::TableNextColumn(); ImGui::Text("Denoiser nPhi"); // normal weight
					ImGui::TableNextColumn(); ImGui::SliderFloat("##Indirect Diffuse nPhi", &appState.rendererOptions.indirectDiffuse.nPhi, 0.0f, 256.0f, "%.2f");
					ImGui::TableNextColumn(); ImGui::Text("Denoiser pPhi"); // position weight
					ImGui::TableNextColumn(); ImGui::SliderFloat("##Indirect Diffuse pPhi", &appState.rendererOptions.indirectDiffuse.pPhi, 0.0f, 16.0f, "%.2f");
					ImGui::TableNextColumn(); ImGui::Text("Blur count");
					ImGui::TableNextColumn(); ImGui::SliderInt("##Indirect Diffuse blurCount", &appState.rendererOptions.indirectDiffuse.blurCount, 2, 8);
					ImGui::EndTable();
				}
				appState.rendererOptions.indirectDiffuse.mode = (EIndirectDiffuseMode)appState.selectedIndirectDiffuseMode;

				ImGui::SeparatorText("Indirect Specular Reflection");
				if (ImGui::BeginTable("##Indirect Specular Reflection", 2))
				{
					ImGui::TableNextRow();
					ImGui::TableNextColumn(); ImGui::Text("Mode");
					ImGui::TableNextColumn(); ImGui::Combo("##Indirect Specular Reflection Mode", &appState.selectedIndirectSpecularMode, getIndirectSpecularModeNames(), (int32)EIndirectSpecularMode::Count);
					ImGui::TableNextColumn(); ImGui::Text("Debug Mode");
					ImGui::TableNextColumn(); ImGui::Combo("##Indirect Specular Reflection Debug Mode", &appState.selectedIndirectSpecularDebugMode, getIndirectSpecularDebugModeNames(), (int32)EIndirectSpecularDebugMode::Count);
					ImGui::EndTable();
				}
				appState.rendererOptions.indirectSpecular = (EIndirectSpecularMode)appState.selectedIndirectSpecularMode;
				appState.rendererOptions.indirectSpecularDebugMode = (EIndirectSpecularDebugMode)appState.selectedIndirectSpecularDebugMode;
			}

			const int32 pathTracingModeOld = appState.selectedPathTracingMode;
			const int32 pathTracingMaxFramesOld = appState.pathTracingMaxFrames;
			const bool bShowPathTracingSection = ImGui::CollapsingHeader("Path Tracing", sectionDefaultFlags);
			if (bShowPathTracingSection)
			{
				if (ImGui::BeginTable("##Path Tracing", 2))
				{
					ImGui::TableNextRow();
					ImGui::TableNextColumn(); ImGui::Text("Mode");
					ImGui::TableNextColumn(); ImGui::Combo("##Path Tracing Mode", &appState.selectedPathTracingMode, getPathTracingModeNames(), (int32)EPathTracingMode::Count);
					ImGui::TableNextRow();
					ImGui::TableNextColumn(); ImGui::Text("Kernel");
					ImGui::TableNextColumn(); ImGui::Combo("##Path Tracing Kernel", &appState.selectedPathTracingKernel, getPathTracingKernelNames(), (int32)EPathTracingKernel::Count);
					ImGui::TableNextRow();
					ImGui::TableNextColumn(); ImGui::Text("Max Frames");
					if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)) ImGui::SetTooltip("Offline mode only; the number of frames to accumulate before denoising.");
					ImGui::TableNextColumn(); ImGui::InputInt("##Path Tracing Max Frames", &appState.pathTracingMaxFrames);
					ImGui::TableNextRow();
					ImGui::TableNextColumn(); ImGui::Text("Samples Per Pixel");
					ImGui::TableNextColumn(); ImGui::SliderInt("##Path Tracing SPP", &appState.rendererOptions.pathTracing.spp, 1, 16);
					ImGui::TableNextRow();
					ImGui::TableNextColumn(); ImGui::Text("Skip Temporal Reprojection");
					if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)) ImGui::SetTooltip("Realtime modes only; disable temporal reprojection.");
					ImGui::TableNextColumn(); ImGui::Checkbox("##Path Tracing Skip Reprojection", &appState.rendererOptions.pathTracing.bDisableReprojection);
					ImGui::TableNextRow();
					ImGui::TableNextColumn(); ImGui::Text("Skip Spatial Reconstruction");
					if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)) ImGui::SetTooltip("RealtimeReconstruction mode only; disable spatial reconstruction.");
					ImGui::TableNextColumn(); ImGui::Checkbox("##Path Tracing Skip Reconstruction", &appState.rendererOptions.pathTracing.bDisableReconstruction);
					ImGui::TableNextRow();
					ImGui::TableNextColumn(); ImGui::Text("Random Seed");
					if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)) ImGui::SetTooltip("Only effective if greater than zero. Fix the random seeed for generating ray directions.");
					ImGui::TableNextColumn(); ImGui::InputInt("##Path Tracing Random Seed", &appState.pathTracingRandomSeed);
					ImGui::EndTable();
				}
			}
			// Run this part regardless of the section's visibility.
			{
				appState.rendererOptions.pathTracing.mode = (EPathTracingMode)appState.selectedPathTracingMode;
				appState.rendererOptions.pathTracing.kernel = (EPathTracingKernel)appState.selectedPathTracingKernel;
				appState.rendererOptions.pathTracing.randomSeed = appState.pathTracingRandomSeed > 0 ? (uint32)appState.pathTracingRandomSeed : 0;
				appState.pathTracingMaxFrames = (std::max)(appState.pathTracingMaxFrames, 1);
				if (pathTracingModeOld != appState.selectedPathTracingMode || pathTracingMaxFramesOld != appState.pathTracingMaxFrames)
				{
					appState.pathTracingNumFrames = 0;
					appState.rendererOptions.pathTracing.denoiserState = EPathTracingDenoiserState::WaitForFrameAccumulation;
					appState.rendererOptions.pathTracing.bCameraHasMoved = true;
				}
			}
			if (bShowPathTracingSection)
			{
				ImGui::Text("Frames: %u", appState.pathTracingNumFrames);
			}

			if (ImGui::CollapsingHeader("World", sectionDefaultFlags))
			{
				if (ImGui::BeginTable("##World", 2))
				{
					int32 oldWorldIndex = appState.currentWorldIndex;
					ImGui::TableNextRow();
					ImGui::TableNextColumn(); ImGui::Text("World");
					ImGui::TableNextColumn(); ImGui::Combo("##World Name", &appState.currentWorldIndex, getWorldNames(), (int32)EWorldIndex::Count);
					ImGui::EndTable();
					bChangeWorld = oldWorldIndex != appState.currentWorldIndex;
				}
			}

			if (ImGui::CollapsingHeader("Control", ImGuiTreeNodeFlags_DefaultOpen))
			{
				ImGui::Text("WASD : move camera");
				ImGui::Text("QE   : rotate camera");
			}

			if (ImGui::CollapsingHeader("Info", ImGuiTreeNodeFlags_DefaultOpen))
			{
				if (appState.rendererOptions.anyRayTracingEnabled())
				{
					ImGui::Text("Static Mesh LOD is disabled if any raytracing is enabled");
				}
				else
				{
					ImGui::Text("Static Mesh LOD is enabled");
				}
			}

			if (ImGui::CollapsingHeader("Memory", ImGuiTreeNodeFlags_DefaultOpen))
			{
				for (uint32 i = 0; i < (uint32)EMemoryTag::Count; ++i)
				{
					ImGui::Text("Tag: %u, bytes = %u", i, MemoryTracker::get().getTotalBytes((EMemoryTag)i));
				}
				VideoMemoryInfo vramInfo{};
				if (gRenderDevice->queryVideoMemory(&vramInfo))
				{
					ImGui::Text("VRAM: GiB = %f", (float)vramInfo.currentUsage / (1024.0f * 1024.0f));
				}
				else
				{
					ImGui::Text("VRAM: Failed to query");
				}
			}
			
			ImGui::End();
		}
		cysealEngine.renderImgui();

		appState.rendererOptions.prevFrameTime = 1000.0f * deltaSeconds;
		cysealEngine.renderScene(sceneProxy, &camera, appState.rendererOptions);

		delete sceneProxy;
	}
}

void TestApplication::onTerminate()
{
	world->onTerminate();

	cysealEngine.shutdown();
}

void TestApplication::onWindowResize(uint32 newWidth, uint32 newHeight)
{
	bViewportNeedsResize = true;
	newViewportWidth = newWidth;
	newViewportHeight = newHeight;

	camera.perspective(CAMERA_FOV_Y, getAspectRatio(), CAMERA_Z_NEAR, CAMERA_Z_FAR);
}
