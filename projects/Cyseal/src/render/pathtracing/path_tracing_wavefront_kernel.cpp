#include "path_tracing_wavefront_kernel.h"
#include "render/gpu_scene.h"
#include "world/scene_proxy.h"
#include "rhi/render_device.h"
#include "rhi/render_command.h"
#include "rhi/vertex_buffer_pool.h"
#include "rhi/hardware_raytracing.h"
#include "util/logging.h"

DEFINE_LOG_CATEGORY_STATIC(LogPathTracingWavefrontKernel);

void PathTracingWavefrontKernel::initialize(RenderDevice* inDevice)
{
	device = inDevice;

	rng = RNG<float>(0.0f, 1.0f);

	initializePipelines();
	initializeResources();
}

void PathTracingWavefrontKernel::executeKernel(RenderCommandList* commandList, const FrameInfo& frameInfo, const PassInput& passInput)
{
	//
}

void PathTracingWavefrontKernel::initializePipelines()
{
	// logicKernelPipeline
	{
		// #wip: logicKernelPipeline
	}

	// newPathKernelPipeline
	{
		ShaderStage* shader = device->createShader(EShaderStage::COMPUTE_SHADER, "PathTracing_NewPathCS");
		shader->declarePushConstants();
		shader->loadFromFile(L"pathtracing/wavefront_new_path.hlsl", "mainCS");

		newPathKernelPipeline = UniquePtr<ComputePipelineState>(device->createComputePipelineState(
			ComputePipelineDesc{ .cs = shader, .nodeMask = 0, }
		));

		delete shader;
	}

	{
		// #wip: materialKernelPipeline
	}

	{
		// #wip: raytracingPipeline
	}
}

void PathTracingWavefrontKernel::initializeResources()
{
	//
}

void PathTracingWavefrontKernel::resizeHitGroupShaderTable(uint32 resourceIndex, const SceneProxy* scene)
{
	//
}
