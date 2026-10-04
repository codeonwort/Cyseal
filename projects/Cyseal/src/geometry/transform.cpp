#include "transform.h"

Transform Transform::fromModelMatrix(const Matrix& inM)
{
	// Reference: GLM ( https://github.com/g-truc/glm/blob/master/glm/gtx/matrix_decompose.inl )

	Matrix M;
	M.copyFrom(inM);

	vec3 translation = vec3(M.m[3][0], M.m[3][1], M.m[3][2]);
	M.m[3][0] = M.m[3][1] = M.m[3][2] = 0.0f;

	vec3 row[3];
	for (uint32 i = 0; i < 3; ++i) row[i] = vec3(M.m[i][0], M.m[i][1], M.m[i][2]);

	// Compute scale factors and normalize rows.
	// #todo-matrix: Ignore skew. See the reference when needed.
	vec3 scale = vec3(1, 1, 1);
	scale.x = row[0].length();
	scale.y = row[1].length();
	scale.z = row[2].length();
	row[0].normalize();
	row[1].normalize();
	row[2].normalize();

	// Check for a coordinate system flip. If the determinant is -1, then negate the matrix.
	vec3 Pdum3 = cross(row[1], row[2]);
	if (dot(row[0], Pdum3) < 0)
	{
		scale = -scale;
		row[0] = -row[0];
		row[1] = -row[1];
		row[2] = -row[2];
	}

	quaternion rotation;
	int32 i, j, k = 0;
	float root, trace = row[0].x + row[1].y + row[2].z;
	if (trace > 0.0f)
	{
		root = sqrt(trace + 1.0f);
		rotation.w = 0.5f * root;
		root = 0.5f / root;
		rotation.x = root * (row[1].z - row[2].y);
		rotation.y = root * (row[2].x - row[0].z);
		rotation.z = root * (row[0].y - row[1].x);
	}
	else
	{
		static int32 next[3] = { 1, 2, 0 };
		i = 0;
		if (row[1].y > row[0].x) i = 1;
		if (row[2].z > row[i].data[i]) i = 2;
		j = next[i];
		k = next[j];

		root = sqrt(row[i].data[i] - row[j].data[j] - row[k].data[k] + 1.0f);
		rotation.data[i] = 0.5f * root;
		root = 0.5f / root;
		rotation.data[j] = root * (row[i].data[j] + row[j].data[i]);
		rotation.data[k] = root * (row[i].data[k] + row[k].data[i]);
		rotation.w = root * (row[j].data[k] - row[k].data[j]);
	}

	// Compose the transform
	Transform T;
	T.setPosition(translation);
	T.setScale(scale);
	T.setRotation(rotation);
	return T;
}

void Transform::setPosition(const vec3& newPosition)
{
	position = newPosition;
	bDirty = true;
}

void Transform::setRotation(const quaternion& quat)
{
	rotation = quat;
	bDirty = true;
}

void Transform::setRotation(const vec3& axis, float angleInDegrees)
{
	float t = 0.5f * Cymath::radians(angleInDegrees);
	rotation = quaternion(axis * Cymath::sin(t), Cymath::cos(t));
	bDirty = true;
}

void Transform::appendRotation(const vec3& axis, float angleInDegrees)
{
	float t = 0.5f * Cymath::radians(angleInDegrees);
	quaternion Q(axis * Cymath::sin(t), Cymath::cos(t));
	rotation = Q * rotation;
	bDirty = true;
}

void Transform::setScale(float newScale)
{
	setScale(vec3(newScale, newScale, newScale));
}

void Transform::setScale(const vec3& newScale)
{
	scale = newScale;
	bDirty = true;
}

const float* Transform::getMatrixData() const
{
	updateMatrix();
	return &(m.m[0][0]);
}

void Transform::updateMatrix() const
{
	if (bDirty)
	{
		m.identity();
		m.m[0][0] = scale.x;
		m.m[1][1] = scale.y;
		m.m[2][2] = scale.z;

		m = rotation.toMatrix() * m;

		m.m[3][0] = position.x;
		m.m[3][1] = position.y;
		m.m[3][2] = position.z;

		bDirty = false;
	}
}
