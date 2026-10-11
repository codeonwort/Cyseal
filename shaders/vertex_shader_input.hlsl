// Vertex attributes except for position
struct NonPositionAttributes
{
	float3 normal;   // 12 bytes
	float4 tangent;  // 16 bytes
	float2 texcoord; // 8 bytes
	                 // -> total 36 bytes
};

void fetchPositionAttributes(ByteAddressBuffer vertexPool, uint offset, uint3 indices,
	out float3 p0, out float3 p1, out float3 p2)
{
	p0 = vertexPool.Load<float3>(offset + 12 * indices.x);
	p1 = vertexPool.Load<float3>(offset + 12 * indices.y);
	p2 = vertexPool.Load<float3>(offset + 12 * indices.z);
}

void fetchNonPositionAttributes(ByteAddressBuffer vertexPool, uint offset, uint3 indices,
	out NonPositionAttributes v0, out NonPositionAttributes v1, out NonPositionAttributes v2)
{
	v0 = vertexPool.Load<NonPositionAttributes>(offset + 36 * indices.x);
	v1 = vertexPool.Load<NonPositionAttributes>(offset + 36 * indices.y);
	v2 = vertexPool.Load<NonPositionAttributes>(offset + 36 * indices.z);
}
