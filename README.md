# Cyseal

A toy rendering engine to experiment with DX12 and Vulkan.

# Environment

* Graphics API: DirectX 12
  * Vulkan is work in progress, but it can run only basic compute shaders. (see Demo_ConsoleApp)
* Language: C++20
* OS: Windows 11
* IDE: Visual Studio 2022

Run `Setup.ps1`, build `CysealSolution.sln`, and launch the test project.

# Screenshots

<details open>
  <summary>Collapse</summary>

**Visibility Buffer**

<img src="./document/media/readme_main/vis_buffer_primID.jpg" width="49%" /><img src="./document/media/readme_main/vis_buffer_uv.jpg" width="49%" />
<img src="./document/media/readme_main/vis_buffer_albedo.jpg" width="49%" /><img src="./document/media/readme_main/vis_buffer_roughness.jpg" width="49%" />

Write visibility buffer (objectID + instanceID + primID) in depth prepass. Calculate barycentric UV of triangles from visibility buffer. Generate gbuffers from barycentric UV.

**Hardware Raytracing**

<img src="./document/media/readme_main/hardware_rt_1.jpg" width="33%" /><img src="./document/media/readme_main/hardware_rt_2.jpg" width="33%" /><img src="./document/media/readme_main/hardware_rt_3.jpg" width="33%" />
<img src="./document/media/readme_main/hardware_rt_4.jpg" width="33%" /><img src="./document/media/readme_main/hardware_rt_5.jpg" width="33%" /><img src="./document/media/readme_main/hardware_rt_6.jpg" width="33%" />

Use gbuffers to generate rays starting from surfaces. Accumulate lighting at hit points to generate indirect diffuse/specular reflection textures. Run realtime denoiser.

Generate rays starting from camera for full path tracing. Run offline denoiser.

**Frame Generation**

<img src="./document/media/readme_main/fsr3_framegen_debugview.jpg" width="49%" />

Integrate Optical Flow and Frame Generation modules in AMD FidelityFX SDK 1.1.4 to generate interpolated frames.

Present interpolated frames between real frames.

</details>

# Features

* Rendering Core
  * RHI layer to be used for application layer, which hides Graphics API details (though only DX12 works currently)
  * Half-automatic barrier tracking (only track before state; specify after state manually)
  * Shader reflection system to hide register slot and space details when binding shader parameters
  * Test automation using _Microsoft Unit Testing Framework for C++_
  * Debug visualization modes
* GPU-driven Rendering
  * Visibility buffer and bindless textures
  * Global vertex and index pools
  * GPU scene management
  * Indirect draw (populate drawcalls on GPU -> cull drawcalls via compute shader -> issue indirect draw)
  * GPU instancing (= instanced static mesh) compatible with raster and raytracing pipelines
* Hardware Raytracing
  * Ray Traced Shadows
  * Raytraced indirect diffuse reflection
  * Raytraced indirect specular reflection and refraction with AMD FidelityFX Reflection Denoiser
  * Monte Carlo path tracing with Intel OpenImageDenoise
* Frame Generation
  * FSR3 compute based frame generation in AMD FidelityFX SDK 1.1.4
* Subsystems
  * Custom [PBRT4](https://pbrt.org/fileformat-v4) parser
  * [Dear ImGui](https://github.com/ocornut/imgui) integration

# Third-party Libraries

- [stb](https://github.com/nothings/stb) for image loading
- [Dear ImGui](https://github.com/ocornut/imgui) for GUI
- [IntelOpenImageDenoise](https://github.com/RenderKit/oidn) for offline denoising
- [NVidiaSTBN](https://github.com/NVIDIA-RTX/STBN) for blue noise
- [PBRT4 3D models by Benedikt Bitterli](https://benedikt-bitterli.me/resources)
- [Humus skybox textures](http://www.humus.name) but the site was taken down :(
