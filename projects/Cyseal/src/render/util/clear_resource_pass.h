#pragma once

#include "render/scene_render_pass.h"
#include "render/util/volatile_descriptor.h"
#include "rhi/rhi_forward.h"
#include "rhi/descriptor_heap.h"
#include "core/smart_pointer.h"

enum class EClearBufferFormat : uint32
{
	BUFFER_FORMAT_FLOAT4 = 0,
	BUFFER_FORMAT_FLOAT2 = 1,
	BUFFER_FORMAT_FLOAT1 = 2,
	BUFFER_FORMAT_UINT4  = 3,
	BUFFER_FORMAT_UINT2  = 4,
	BUFFER_FORMAT_UINT1  = 5,
	BUFFER_FORMAT_INT4   = 6,
	BUFFER_FORMAT_INT2   = 7,
	BUFFER_FORMAT_INT1   = 8,

	Count,
};

enum class EClearTextureDimension : uint32
{
	TEXTURE_DIMENSION_1D = 0,
	TEXTURE_DIMENSION_2D = 1,
	TEXTURE_DIMENSION_3D = 2,

	Count,
};

enum class EClearTextureFormat : uint32
{
	TEXTURE_FORMAT_FLOAT4 = 0,
	TEXTURE_FORMAT_FLOAT2 = 1,
	TEXTURE_FORMAT_FLOAT1 = 2,
	TEXTURE_FORMAT_UINT4  = 3,
	TEXTURE_FORMAT_UINT2  = 4,
	TEXTURE_FORMAT_UINT1  = 5,
	TEXTURE_FORMAT_INT4   = 6,
	TEXTURE_FORMAT_INT2   = 7,
	TEXTURE_FORMAT_INT1   = 8,

	Count,
};

class ClearResourcePass final : public SceneRenderPass
{
public:
	enum class EClearValueType { Float, UInt, Int };
	struct ClearValue
	{
		EClearValueType valueType;
		uint32          numElements;
		union
		{
			float asFloat[4];
			uint32 asUInt[4];
			int asInt[4];
		};
	};
	static ClearValue float4ClearValue(float x, float y, float z, float w)
	{
		return ClearValue{
			.valueType = EClearValueType::Float,
			.numElements = 4,
			.asFloat = { x, y, z, w },
		};
	}
	static ClearValue float2ClearValue(float x, float y)
	{
		return ClearValue{
			.valueType = EClearValueType::Float,
			.numElements = 2,
			.asFloat = { x, y, 0, 0 },
		};
	}
	static ClearValue float1ClearValue(float x)
	{
		return ClearValue{
			.valueType = EClearValueType::Float,
			.numElements = 1,
			.asFloat = { x, 0, 0, 0 },
		};
	}
	static ClearValue uint4ClearValue(uint32 x, uint32 y, uint32 z, uint32 w)
	{
		return ClearValue{
			.valueType = EClearValueType::UInt,
			.numElements = 4,
			.asUInt = { x, y, z, w },
		};
	}
	static ClearValue uint2ClearValue(uint32 x, uint32 y)
	{
		return ClearValue{
			.valueType = EClearValueType::UInt,
			.numElements = 2,
			.asUInt = { x, y, 0, 0 },
		};
	}
	static ClearValue uint1ClearValue(uint32 x)
	{
		return ClearValue{
			.valueType = EClearValueType::UInt,
			.numElements = 1,
			.asUInt = { x, 0, 0, 0 },
		};
	}
	static ClearValue int4ClearValue(int32 x, int32 y, int32 z, int32 w)
	{
		return ClearValue{
			.valueType = EClearValueType::Int,
			.numElements = 4,
			.asInt = { x, y, z, w },
		};
	}
	static ClearValue int2ClearValue(int32 x, int32 y)
	{
		return ClearValue{
			.valueType = EClearValueType::Int,
			.numElements = 2,
			.asInt = { x, y, 0, 0 },
		};
	}
	static ClearValue int1ClearValue(int32 x)
	{
		return ClearValue{
			.valueType = EClearValueType::Int,
			.numElements = 1,
			.asInt = { x, 0, 0, 0 },
		};
	}

	void initialize(RenderDevice* inRenderDevice);

	void resetPerFrameResources(const FrameInfo& frameInfo);

	void enqueueClear(Buffer* buffer, UnorderedAccessView* uav, ClearValue clearValue);
	void enqueueClear(Texture* texture, UnorderedAccessView* uav, ClearValue clearValue);

	/// CAUTION: No barrier after clear.
	void executeClears(RenderCommandList* commandList, const FrameInfo& frameInfo);

private:
	RenderDevice* device = nullptr;

	uint32                            currentNumOperations = 0;

	UniquePtr<ComputePipelineState>   bufPipelines[(uint32)EClearBufferFormat::Count];
	UniquePtr<ComputePipelineState>   texPipelines[(uint32)EClearTextureDimension::Count][(uint32)EClearTextureFormat::Count];
	VolatileDescriptorHelper          passDescriptor;
	DescriptorIndexTracker            descriptorIndexTracker;

	std::vector<Buffer*>              buffersToClear;
	std::vector<UnorderedAccessView*> bufferUAVsToClear;
	std::vector<ClearValue>           bufferClearValues;

	std::vector<Texture*>             texturesToClear;
	std::vector<UnorderedAccessView*> textureUAVsToClear;
	std::vector<ClearValue>           textureClearValues;
};
