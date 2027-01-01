[[vk::image_format("rgba8")]]
RWTexture2D<float4> rwTexture;

[numthreads(8, 8, 1)]
void mainCS(uint2 tid : SV_DispatchThreadID)
{
	uint n = (tid.x & 0xff) ^ (tid.y & 0xff);
	float r = float(n) / 255.0;
	float g = float(n) / 255.0;
	float b = float(n) / 255.0;
	
	rwTexture[tid] = float4(r, g, b, 1);
}
