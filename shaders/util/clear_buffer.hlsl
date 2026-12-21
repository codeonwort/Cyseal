#define BUFFER_FORMAT_FLOAT4 0
#define BUFFER_FORMAT_FLOAT2 1
#define BUFFER_FORMAT_FLOAT1 2
#define BUFFER_FORMAT_UINT4  3
#define BUFFER_FORMAT_UINT2  4
#define BUFFER_FORMAT_UINT1  5
#define BUFFER_FORMAT_INT4   6
#define BUFFER_FORMAT_INT2   7
#define BUFFER_FORMAT_INT1   8

#if !defined(BUFFER_FORMAT_ENUM)
	#error BUFFER_FORMAT_ENUM is not defined
#elif BUFFER_FORMAT_ENUM == BUFFER_FORMAT_FLOAT4
	#define BUFFER_FORMAT float4
	#define CLEAR_VALUE_TYPE float4
#elif BUFFER_FORMAT_ENUM == BUFFER_FORMAT_FLOAT2
	#define BUFFER_FORMAT float2
	#define CLEAR_VALUE_TYPE float4
#elif BUFFER_FORMAT_ENUM == BUFFER_FORMAT_FLOAT1
	#define BUFFER_FORMAT float1
	#define CLEAR_VALUE_TYPE float4
#elif BUFFER_FORMAT_ENUM == BUFFER_FORMAT_UINT4
	#define BUFFER_FORMAT uint4
	#define CLEAR_VALUE_TYPE uint4
#elif BUFFER_FORMAT_ENUM == BUFFER_FORMAT_UINT2
	#define BUFFER_FORMAT uint2
	#define CLEAR_VALUE_TYPE uint4
#elif BUFFER_FORMAT_ENUM == BUFFER_FORMAT_UINT1
	#define BUFFER_FORMAT uint1
	#define CLEAR_VALUE_TYPE uint4
#elif BUFFER_FORMAT_ENUM == BUFFER_FORMAT_INT4
	#define BUFFER_FORMAT int4
	#define CLEAR_VALUE_TYPE int4
#elif BUFFER_FORMAT_ENUM == BUFFER_FORMAT_INT2
	#define BUFFER_FORMAT int2
	#define CLEAR_VALUE_TYPE int4
#elif BUFFER_FORMAT_ENUM == BUFFER_FORMAT_INT1
	#define BUFFER_FORMAT int1
	#define CLEAR_VALUE_TYPE int4
#else
	#error BUFFER_FORMAT_ENUM is defined but the value is invalid
#endif

struct PushConstants
{
	CLEAR_VALUE_TYPE clearValue;
	uint             numElements; // bufferSize / stride
};

[[vk::push_constant]]
ConstantBuffer<PushConstants>       pushConstants;

RWStructuredBuffer<BUFFER_FORMAT>   rwBuffer;

[numthreads(64, 1, 1)]
void mainCS(uint3 tid : SV_DispatchThreadID)
{
	if (tid.x < pushConstants.numElements)
	{
#if BUFFER_FORMAT_ENUM == BUFFER_FORMAT_FLOAT4 || BUFFER_FORMAT_ENUM == BUFFER_FORMAT_UINT4 || BUFFER_FORMAT_ENUM == BUFFER_FORMAT_INT4
		rwBuffer[tid.x] = pushConstants.clearValue;
#elif BUFFER_FORMAT_ENUM == BUFFER_FORMAT_FLOAT2 || BUFFER_FORMAT_ENUM == BUFFER_FORMAT_UINT2 || BUFFER_FORMAT_ENUM == BUFFER_FORMAT_INT2
		rwBuffer[tid.x] = pushConstants.clearValue.xy;
#elif BUFFER_FORMAT_ENUM == BUFFER_FORMAT_FLOAT1 || BUFFER_FORMAT_ENUM == BUFFER_FORMAT_UINT1 || BUFFER_FORMAT_ENUM == BUFFER_FORMAT_INT1
		rwBuffer[tid.x] = pushConstants.clearValue.x;
#else
		#error Invalid case
#endif
	}
}
