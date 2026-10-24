#include "path_tracing_wavefront_kernel.h"
#include "render/gpu_scene.h"
#include "world/scene_proxy.h"
#include "rhi/render_device.h"
#include "rhi/render_command.h"
#include "rhi/vertex_buffer_pool.h"
#include "rhi/hardware_raytracing.h"
#include "util/logging.h"

#define RANDOM_SEQUENCE_LENGTH    (64 * 64)
#define MAX_FRAMES_IN_FLIGHT      2
#define MAX_NEW_CAMERA_RAYS       (3840 * 2160)

// Should match with the definition in wavefront_common.hlsl
struct RayPath
{
	vec3      positionWS;
	uint32    sobolSeed;
	vec3      directionWS;
	float     indexOfRefraction;
	vec3      modulation;
	uint32    pathLength;
	vec3      directLighting;
	uint32    _pad0;
	vec3      indirectLighting;
	uint32    _pad1;
};

struct PassUniform_NewPath
{
	uint32   sobolSeeds0[RANDOM_SEQUENCE_LENGTH];
	uint32   sobolSeeds1[RANDOM_SEQUENCE_LENGTH];
	uint32   renderTargetWidth;
	uint32   renderTargetHeight;
};

DEFINE_LOG_CATEGORY_STATIC(LogPathTracingWavefrontKernel);

void PathTracingWavefrontKernel::initialize(RenderDevice* inDevice)
{
	device = inDevice;

	sobolSeedRng.init(0, 64 * 64);

	initializePipelines();
	initializeResources();
}

void PathTracingWavefrontKernel::executeKernel(RenderCommandList* commandList, const FrameInfo& frameInfo, const PassInput& passInput)
{
	executeNewPathKernel(commandList, frameInfo, passInput);
}

void PathTracingWavefrontKernel::initializePipelines()
{
	// logicKernelPipeline
	{
		// #wip: logicKernelPipeline
	}

	// newPathKernelPipeline
	{
		newPathPassDescriptor.initialize(L"PathTracing_Wavefront_NewPath", MAX_FRAMES_IN_FLIGHT, sizeof(PassUniform_NewPath));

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
	pathPoolBuffer = UniquePtr<Buffer>(device->createBuffer(
		BufferCreateParams{
			.sizeInBytes = sizeof(RayPath) * MAX_NEW_CAMERA_RAYS,
			.alignment   = 0,
			.accessFlags = EBufferAccessFlags::UAV,
		}
	));
	pathPoolBufferUAV = UniquePtr<UnorderedAccessView>(device->createUAV(
		pathPoolBuffer.get(),
		UnorderedAccessViewDesc{
			.format        = EPixelFormat::UNKNOWN,
			.viewDimension = EUAVDimension::Buffer,
			.buffer        = BufferUAVDesc{
				.firstElement         = 0,
				.numElements          = MAX_NEW_CAMERA_RAYS,
				.structureByteStride  = sizeof(RayPath),
				.counterOffsetInBytes = 0,
				.flags                = EBufferUAVFlags::None,
			},
		}
	));

	pathPoolCounterBuffer = UniquePtr<Buffer>(device->createBuffer(
		BufferCreateParams{
			.sizeInBytes = sizeof(uint32) * 4u,
			.alignment   = 0,
			.accessFlags = EBufferAccessFlags::CPU_WRITE | EBufferAccessFlags::UAV,
		}
	));
	pathPoolCounterBufferUAV = UniquePtr<UnorderedAccessView>(device->createUAV(
		pathPoolCounterBuffer.get(),
		UnorderedAccessViewDesc{
			.format        = EPixelFormat::UNKNOWN,
			.viewDimension = EUAVDimension::Buffer,
			.buffer        = BufferUAVDesc{
				.firstElement         = 0,
				.numElements          = 4,
				.structureByteStride  = sizeof(uint32),
				.counterOffsetInBytes = 0,
				.flags                = EBufferUAVFlags::None,
			},
		}
	));
}

void PathTracingWavefrontKernel::executeNewPathKernel(RenderCommandList* commandList, const FrameInfo& frameInfo, const PassInput& passInput)
{
	SCOPED_DRAW_EVENT(commandList, NewPathKernel);

	const uint32 currFrame = frameInfo.frameID % 2;
	const uint32 prevFrame = (frameInfo.frameID + 1) % 2;

	if (passInput.randomSeed > 0)
	{
		sobolSeedRng.resetSeed(passInput.randomSeed);
	}

	ConstantBufferView* uniformCBV = newPathPassDescriptor.getUniformCBV(currFrame);

	{
		auto uboData = new PassUniform_NewPath; // too big for stack, do heap alloc

		for (uint32 i = 0; i < RANDOM_SEQUENCE_LENGTH; ++i)
		{
			uboData->sobolSeeds0[i] = sobolSeedRng.get();
			uboData->sobolSeeds1[i] = sobolSeedRng.get();
		}
		uboData->renderTargetWidth = passInput.renderTargetWidth;
		uboData->renderTargetHeight = passInput.renderTargetHeight;

		uniformCBV->writeToGPU(commandList, uboData, sizeof(PassUniform_NewPath));
		delete uboData;
	}

	uint32 zeroValue = 0u;
	pathPoolCounterBuffer->singleWriteToGPU(commandList, &zeroValue, sizeof(uint32), 0);

	BufferBarrierAuto bufferBarriers[] = {
		{ EBarrierSync::COMPUTE_SHADING, EBarrierAccess::UNORDERED_ACCESS, pathPoolBuffer.get() },
		{ EBarrierSync::COMPUTE_SHADING, EBarrierAccess::UNORDERED_ACCESS, pathPoolCounterBuffer.get() },
	};
	commandList->barrierAuto(_countof(bufferBarriers), bufferBarriers, 0, nullptr, 0, nullptr);

	ShaderParameterTable SPT{};
	SPT.constantBuffer("sceneUniform", passInput.sceneUniformBuffer);
	SPT.constantBuffer("passUniform", uniformCBV);
	SPT.rwStructuredBuffer("rwPathPoolBuffer", pathPoolBufferUAV.get());
	SPT.rwStructuredBuffer("rwPathPoolCounterBuffer", pathPoolCounterBufferUAV.get());

	DescriptorHeap* volatileHeap = newPathPassDescriptor.resizeDescriptorHeap(currFrame, SPT.totalDescriptors());
	ComputePipelineState* pipelineState = newPathKernelPipeline.get();

	commandList->setComputePipelineState(pipelineState);
	commandList->bindComputeShaderParameters(pipelineState, &SPT, volatileHeap);

	uint32 dispatchX = (passInput.renderTargetWidth + 7) / 8;
	uint32 dispatchY = (passInput.renderTargetHeight + 7) / 8;
	commandList->dispatchCompute(dispatchX, dispatchY, 1);
}

void PathTracingWavefrontKernel::resizeHitGroupShaderTable(uint32 resourceIndex, const SceneProxy* scene)
{
	//
}
