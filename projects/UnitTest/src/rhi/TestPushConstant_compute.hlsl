struct PushConstants
{
	uint param0;
	uint param1;
	uint param2;
	uint param3;
};

[[vk::push_constant]]
ConstantBuffer<PushConstants> pushConstants;

RWStructuredBuffer<uint> rwBuffer;

[numthreads(1, 1, 1)]
void mainCS(uint3 tid : SV_DispatchThreadID)
{
	rwBuffer[pushConstants.param0 + 0] = pushConstants.param1;
	rwBuffer[pushConstants.param0 + 1] = pushConstants.param2;
	rwBuffer[pushConstants.param0 + 2] = pushConstants.param3;
}
