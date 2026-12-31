#pragma once

#include "core/int_types.h"
#include "core/clamped_numeric.h"

enum class ERendererType
{
	Standard,
	Null,
};

// Also modify:
// - getBufferVisualizationModeNames()
// - buffer_visualization.hlsl
enum class EBufferVisualizationMode : uint32
{
	None                          = 0,
	GBuffer                       = 1,
	DirectLighting                = 2,
	RayTracedShadows              = 3,
	IndirectDiffuse               = 4,
	IndirectSpecular              = 5,
	VelocityMap                   = 6,
	VisibilityBuffer              = 7,
	OpticalFlowVector             = 8,
	InterpolatedFrame             = 9,
	FrameGenerationDebugView      = 10,

	Count,
};

enum class EIndirectDrawMode : uint32
{
	Disabled      = 0,
	PopulateOnCPU = 1, // Populate indirect draw arguments buffer on CPU and write to GPU.
	PopulateOnGPU = 2, // Populate indirect draw arguments buffer on GPU.

	Count,
};

enum class EGBufferDebugMode : uint32
{
	MaterialId    = 0,
	Albedo        = 1,
	Roughness     = 2,
	MetalMask     = 3,
	Normal        = 4,
	Emission      = 5,

	Count
};

enum class EVisibilityBufferDebugMode : uint32
{
	PrimitiveID   = 0,
	BarycentricUV = 1,
	MaterialId    = 2,
	Albedo        = 3,
	Roughness     = 4,
	MetalMask     = 5,
	Normal        = 6,
	Emission      = 7,

	Count
};

enum class ERayTracedShadowsMode : uint32
{
	Disabled         = 0,
	HardShadows      = 1,

	Count
};

enum class EIndirectDiffuseMode : uint32
{
	Disabled         = 0,
	RandomSampled    = 1,
	STBNSampled      = 2,

	Count
};

enum class EIndirectDiffuseDebugMode : uint32
{
	Radiance         = 0,
	HistoryCount     = 1,
	Variance         = 2,

	Count
};

enum class EIndirectSpecularMode : uint32
{
	Disabled         = 0,
	ForceMirror      = 1,
	BRDF             = 2,

	Count
};

enum EIndirectSpecularDebugMode : uint32
{
	None                              = 0,
	ReflectedDirectionOnPrimaryHit    = 1,
	AlbedoOnSecondaryHit              = 2,

	Count,
};

enum class EPathTracingMode : uint32
{
	Disabled               = 0,
	Offline                = 1,
	RealtimeReconstruction = 2,
	RealtimeDenoising      = 3,

	Count
};

enum class EPathTracingKernel : uint32
{
	MegaKernel = 0,
	Wavefront  = 1,

	Count
};

enum class EPathTracingDenoiserState
{
	WaitForFrameAccumulation,
	DenoiseNow,
	KeepDenoisingResult,
};

inline const char** getBufferVisualizationModeNames()
{
	static const char* strings[] =
	{
		"None",
		"GBuffer",
		"DirectLighting",
		"RayTracedShadows",
		"IndirectDiffuse",
		"IndirectSpecular",
		"VelocityMap",
		"VisibilityBuffer",
		"OpticalFlowVector",
		"InterpolatedFrame",
		"FrameGenerationDebugView",
	};
	static_assert(_countof(strings) == (int)EBufferVisualizationMode::Count);
	return strings;
}

inline const char** getIndirectDrawModeNames()
{
	static const char* strings[] =
	{
		"Disabled",
		"PopulateOnCPU",
		"PopulateOnGPU",
	};
	static_assert(_countof(strings) == (int)EIndirectDrawMode::Count);
	return strings;
}

inline const char** getGBufferDebugModeNames()
{
	static const char* strings[] =
	{
		"MaterialId",
		"Albedo",
		"Roughness",
		"MetalMask",
		"NormalWS",
		"Emission",
	};
	static_assert(_countof(strings) == (int)EGBufferDebugMode::Count);
	return strings;
}

inline const char** getVisibilityBufferDebugModeNames()
{
	static const char* strings[] =
	{
		"PrimitiveID",
		"BarycentricUV",
		"MaterialId",
		"Albedo", 
		"Roughness",
		"MetalMask",
		"NormalWS",
		"Emission",
	};
	static_assert(_countof(strings) == (int)EVisibilityBufferDebugMode::Count);
	return strings;
}

inline const char** getRayTracedShadowsModeNames()
{
	static const char* strings[] =
	{
		"Disabled",
		"HardShadows",
	};
	static_assert(_countof(strings) == (int)ERayTracedShadowsMode::Count);
	return strings;
}

inline const char** getIndirectDiffuseModeNames()
{
	static const char* strings[] =
	{
		"Disabled",
		"RandomSampled",
		"STBNSampled",
	};
	static_assert(_countof(strings) == (int)EIndirectDiffuseMode::Count);
	return strings;
}

inline const char** getIndirectDiffuseDebugModeNames()
{
	static const char* strings[] =
	{
		"Radiance",
		"HistoryCount",
		"Variance",
	};
	static_assert(_countof(strings) == (int)EIndirectDiffuseDebugMode::Count);
	return strings;
}

inline const char** getIndirectSpecularModeNames()
{
	static const char* strings[] =
	{
		"Disabled",
		"ForceMirror",
		"BRDF",
	};
	static_assert(_countof(strings) == (int)EIndirectSpecularMode::Count);
	return strings;
}

inline const char** getIndirectSpecularDebugModeNames()
{
	static const char* strings[] =
	{
		"None",
		"ReflectedDirectionOnPrimaryHit",
		"AlbedoOnSecondaryHit",
	};
	static_assert(_countof(strings) == (int)EIndirectSpecularDebugMode::Count);
	return strings;
}

inline const char** getPathTracingModeNames()
{
	static const char* strings[] =
	{
		"Disabled",
		"Offline",
		"RealtimeReconstruction",
		"RealtimeDenoising",
	};
	static_assert(_countof(strings) == (int)EPathTracingMode::Count);
	return strings;
}

inline const char** getPathTracingKernelNames()
{
	static const char* strings[] =
	{
		"MegaKernel",
		"Wavefront",
	};
	static_assert(_countof(strings) == (int)EPathTracingKernel::Count);
	return strings;
}

struct RendererOptions
{
	// Presentation
	bool                       bForceVSync = true;

	// Indirect draw
	EIndirectDrawMode          indirectDrawMode = EIndirectDrawMode::PopulateOnGPU;
	bool                       bEnableGPUCulling = true;

	// Depth and visibility pass
	bool                       bEnableDepthPrepass = true;
	bool                       bEnableVisibilityBuffer = true;
	EVisibilityBufferDebugMode visibilityBufferDebugMode = (EVisibilityBufferDebugMode)0;

	// GBuffer
	EGBufferDebugMode          gbufferDebugMode = (EGBufferDebugMode)0;

	// Frame generation
	bool                       bGenerateFrame = true;
	float                      prevFrameTime = 0.0f; // In milliseconds, used for frame pacing.

	// Debug visualization
	EBufferVisualizationMode   bufferVisualization = EBufferVisualizationMode::None;

	// Ray traced shadows
	ERayTracedShadowsMode      rayTracedShadows = ERayTracedShadowsMode::Disabled;

	// Ray traced indirect diffuse
	struct IndirectDiffuse
	{
		EIndirectDiffuseMode      mode       = EIndirectDiffuseMode::Disabled;
		EIndirectDiffuseDebugMode debugMode  = EIndirectDiffuseDebugMode::Radiance;
		uint32                    randomSeed = 0;
		float                     cPhi       = 4.0f;
		float                     nPhi       = 128.0f;
		float                     pPhi       = 1.0f;
		int32                     blurCount  = 5;
	} indirectDiffuse;

	// Ray traced indirect specular
	EIndirectSpecularMode      indirectSpecular = EIndirectSpecularMode::Disabled;
	EIndirectSpecularDebugMode indirectSpecularDebugMode = EIndirectSpecularDebugMode::None;
	uint32                     indirectSpecularRandomSeed = 0;

	// Path tracing
	struct PathTracing
	{
		EPathTracingMode           mode                   = EPathTracingMode::Disabled;
		uint32                     randomSeed             = 0;
		bool                       bCameraHasMoved        = false;
		EPathTracingDenoiserState  denoiserState          = EPathTracingDenoiserState::WaitForFrameAccumulation;
		EPathTracingKernel         kernel                 = EPathTracingKernel::MegaKernel;
		int32                      spp                    = 1;
		bool                       bDisableReprojection   = false;
		bool                       bDisableReconstruction = false;
	} pathTracing;

	// Render target
	class Texture*             finalRenderTarget = nullptr; // If specified, render the result to it. If null, render to backbuffer.
	inline uint32              getResolutionScale() const { return resolutionScaleAvailable() ? resolutionScale : 100; }
	void                       setResolutionScale(uint32 value) { resolutionScale = value; }

private:
	Clamped<uint32>            resolutionScale{ 100, 25, 100 }; // Without resizing internal render targets, control the scale of render resolution.

public:
	inline bool anyRayTracingEnabled() const
	{
		bool bShadows = rayTracedShadows != ERayTracedShadowsMode::Disabled;
		bool bIndirectDiffuse = indirectDiffuse.mode != EIndirectDiffuseMode::Disabled;
		bool bIndirectSpecular = indirectSpecular != EIndirectSpecularMode::Disabled;
		bool bPathTracing = pathTracing.mode != EPathTracingMode::Disabled;
		return bShadows || bIndirectDiffuse || bIndirectSpecular || bPathTracing;
	}

	inline bool renderToBackbuffer() const { return finalRenderTarget == nullptr; }

	// #todo-pathtracing: Support resolution scaling.
	// #todo-oidn: Looks like OIDN can denoise subregion of an image. (oidnSetFilterImage)
	inline bool resolutionScaleAvailable() const { return pathTracing.mode == EPathTracingMode::Disabled; }
};
