#include "primitive.h"
#include "rhi/render_command.h"

#include <algorithm>

AABB Geometry::calculateAABB(const std::vector<vec3>& positions)
{
	vec3 minV(0.0f, 0.0f, 0.0f), maxV(0.0f, 0.0f, 0.0f);
	if (positions.size() > 0)
	{
		minV = vec3(FLT_MAX, FLT_MAX, FLT_MAX);
		maxV = vec3(-FLT_MAX, -FLT_MAX, -FLT_MAX);
		for (const vec3& v : positions)
		{
			minV = vecMin(minV, v);
			maxV = vecMax(maxV, v);
		}
	}
	return AABB::fromMinMax(minV, maxV);
}

void Geometry::resizeNumVertices(size_t num)
{
	positions.resize(num);
	normals.resize(num);
	texcoords.resize(num);
}

void Geometry::resizeNumIndices(size_t num)
{
	indices.resize(num);
}

void Geometry::reserveNumVertices(size_t num)
{
	positions.clear();
	normals.clear();
	texcoords.clear();
	positions.reserve(num);
	normals.reserve(num);
	texcoords.reserve(num);
}

void Geometry::reserveNumIndices(size_t num)
{
	indices.clear();
	indices.reserve(num);
}

void Geometry::recalculateNormals()
{
	normals.resize(positions.size(), vec3(0.0f, 0.0f, 0.0f));
	for (uint32 i = 0; i < indices.size(); i += 3)
	{
		uint32 i0 = indices[i + 0];
		uint32 i1 = indices[i + 1];
		uint32 i2 = indices[i + 2];

		vec3 p1 = positions[i1] - positions[i0];
		vec3 p2 = positions[i2] - positions[i0];
		vec3 n = cross(p1, p2);
		if (dot(n, n) > 1e-6)
		{
			n = normalize(n);
			normals[i0] += n;
			normals[i1] += n;
			normals[i2] += n;
		}
	}
	for (uint32 i = 0; i < normals.size(); ++i)
	{
		normals[i] = normalize(normals[i]);
	}
}

void Geometry::recalculateTangents()
{
	const int32 posCount = (int32)positions.size();
	const uint32 indexCount = (uint32)indices.size();

	std::vector<vec3> accum(posCount, vec3(0.0f)); // tangents
	std::vector<vec3> accum2(posCount, vec3(0.0f)); // bitangents

	for (uint32 i = 0u; i < indexCount; i += 3) {
		uint32 i0 = indices[i], i1 = indices[i + 1], i2 = indices[i + 2];

		// delta position
		vec3 dp1 = positions[i1] - positions[i0];
		vec3 dp2 = positions[i2] - positions[i0];

		// delta uv
		vec2 duv1 = texcoords[i1] - texcoords[i0];
		vec2 duv2 = texcoords[i2] - texcoords[i0];
		float r = 1.0f / (duv1.x * duv2.y - duv1.y * duv2.x);

		vec3 tangent   = normalize((dp1 * duv2.y - dp2 * duv1.y) * r);
		vec3 bitangent = normalize((dp2 * duv1.x - dp1 * duv2.x) * r);

		accum[i0] += tangent;
		accum[i1] += tangent;
		accum[i2] += tangent;

		accum2[i0] += bitangent;
		accum2[i1] += bitangent;
		accum2[i2] += bitangent;
	}

	tangents.resize(posCount, vec4(0.0f));
	std::vector<vec3> bitangents(posCount, vec3(0.0f)); // #todo-geometry: Should I store bitangents?

	for (int32 i = 0; i < posCount; ++i) {
		vec3 v = normalize(accum[i]);
		bool invalid = anyIsNaN(v);

		if (invalid)
		{
			tangents[i] = vec4(0.0f);
			bitangents[i] = vec3(0.0f);
		}
		else
		{
			tangents[i] = vec4(v.x, v.y, v.z, 1.0f); // #todo-geometry: tangent w component
			bitangents[i] = normalize(accum2[i]);
		}
	}
}

void Geometry::calculateLocalBounds()
{
	localBounds = Geometry::calculateAABB(positions);
}

void Geometry::finalize()
{
	CHECK(positions.size() == normals.size() && positions.size() == tangents.size() && positions.size() == texcoords.size());

	float numComponents = 0;
	numComponents += 3; // normal
	numComponents += 4; // tangent
	numComponents += 2; // texcoord

	nonPositionBlob.clear();
	nonPositionBlob.reserve((size_t)(positions.size() * numComponents));
	for (size_t i = 0; i < positions.size(); ++i)
	{
		nonPositionBlob.push_back(normals[i].x);
		nonPositionBlob.push_back(normals[i].y);
		nonPositionBlob.push_back(normals[i].z);
		nonPositionBlob.push_back(tangents[i].x);
		nonPositionBlob.push_back(tangents[i].y);
		nonPositionBlob.push_back(tangents[i].z);
		nonPositionBlob.push_back(tangents[i].w);
		nonPositionBlob.push_back(texcoords[i].x);
		nonPositionBlob.push_back(texcoords[i].y);
	}

	calculateLocalBounds();

	bFinalized = true;
}
