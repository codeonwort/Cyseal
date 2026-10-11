#pragma once

#include "core/int_types.h"
#include <math.h>

class vec4
{

public:
#pragma warning(push)
#pragma warning(disable : 4201)
	union
	{
		struct { float x, y, z, w; };
		float data[4];
	};
#pragma warning(default : 4201)
#pragma warning(pop)

public:
	vec4() : vec4(0.0f, 0.0f, 0.0f, 0.0f) {}
	vec4(float e0) { x = y = z = w = e0; }
	vec4(float e0, float e1, float e2, float e3)
	{
		x = e0;
		y = e1;
		z = e2;
		w = e3;
	}

	inline bool operator==(const vec4& v2) const { return x == v2.x && y == v2.y && z == v2.z && w == v2.w; }
	inline bool operator!=(const vec4& v2) const { return !(*this == v2); }

	inline const vec4& operator+() const { return *this; }
	inline vec4 operator-() const { return vec4(-x, -y, -z, -w); }

	inline vec4& operator+=(const vec4 &v2);
	inline vec4& operator-=(const vec4 &v2);
	inline vec4& operator*=(const vec4 &v2);
	inline vec4& operator/=(const vec4 &v2);
	inline vec4& operator+=(const float t);
	inline vec4& operator-=(const float t);
	inline vec4& operator*=(const float t);
	inline vec4& operator/=(const float t);

	inline float length() const { return sqrtf(x * x + y * y + z * z + w * w); }
	inline float lengthSquared() const { return (x * x + y * y + z * z + w * w); }
};

inline vec4 operator+(const vec4& v1, const vec4& v2)
{
	return vec4(v1.x + v2.x, v1.y + v2.y, v1.z + v2.z, v1.w + v2.w);
}
inline vec4 operator-(const vec4& v1, const vec4& v2)
{
	return vec4(v1.x - v2.x, v1.y - v2.y, v1.z - v2.z, v1.w - v2.w);
}
inline vec4 operator*(const vec4& v1, const vec4& v2)
{
	return vec4(v1.x * v2.x, v1.y * v2.y, v1.z * v2.z, v1.w * v2.w);
}
inline vec4 operator/(const vec4& v1, const vec4& v2)
{
	return vec4(v1.x / v2.x, v1.y / v2.y, v1.z / v2.z, v1.w / v2.w);
}

inline vec4 operator+(const vec4& v1, float t)
{
	return vec4(v1.x + t, v1.y + t, v1.z + t, v1.w + t);
}
inline vec4 operator+(float t, const vec4& v1)
{
	return vec4(v1.x + t, v1.y + t, v1.z + t, v1.w + t);
}
inline vec4 operator-(const vec4& v1, float t)
{
	return vec4(v1.x - t, v1.y - t, v1.z - t, v1.w - t);
}
inline vec4 operator-(float t, const vec4& v1)
{
	return vec4(v1.x - t, v1.y - t, v1.z - t, v1.w - t);
}

inline vec4 operator*(const vec4& v1, float t)
{
	return vec4(v1.x * t, v1.y * t, v1.z * t, v1.w * t);
}
inline vec4 operator/(const vec4& v1, float t)
{
	return vec4(v1.x / t, v1.y / t, v1.z / t, v1.w / t);
}
inline vec4 operator*(float t, const vec4& v1)
{
	return vec4(v1.x * t, v1.y * t, v1.z * t, v1.w * t);
}

inline vec4 abs(const vec4& v)
{
	return vec4((float)fabs(v.x), (float)fabs(v.y), (float)fabs(v.z), (float)fabs(v.w));
}

inline float dot(const vec4& v1, const vec4& v2)
{
	return v1.x * v2.x + v1.y * v2.y + v1.z * v2.z + v1.w * v2.w;
}

inline vec4 lerp(const vec4& v1, const vec4& v2, float k)
{
	return v1 * (1 - k) + v2 * k;
}

// I hate min/max macros
inline vec4 vecMin(const vec4& v1, const vec4& v2)
{
	return vec4{
		v1.x < v2.x ? v1.x : v2.x,
		v1.y < v2.y ? v1.y : v2.y,
		v1.z < v2.z ? v1.z : v2.z,
		v1.w < v2.w ? v1.w : v2.w,
	};
}
inline vec4 vecMax(const vec4& v1, const vec4& v2)
{
	return vec4{
		v1.x >= v2.x ? v1.x : v2.x,
		v1.y >= v2.y ? v1.y : v2.y,
		v1.z >= v2.z ? v1.z : v2.z,
		v1.w >= v2.w ? v1.w : v2.w,
	};
}

inline bool anyIsNaN(const vec4& v)
{
	return isnan(v.x) || isnan(v.y) || isnan(v.z) || isnan(v.w);
}

inline bool allLessThan(const vec4& v1, const vec4& v2)
{
	return v1.x < v2.x && v1.y < v2.y && v1.z < v2.z && v1.w < v2.w;
}

inline bool allGreaterThan(const vec4& v1, const vec4& v2)
{
	return v1.x > v2.x && v1.y > v2.y && v1.z > v2.z && v1.w > v2.w;
}

inline vec4& vec4::operator+=(const vec4& v)
{
	x += v.x;
	y += v.y;
	z += v.z;
	w += v.w;
	return *this;
}
inline vec4& vec4::operator-=(const vec4& v)
{
	x -= v.x;
	y -= v.y;
	z -= v.z;
	w -= v.w;
	return *this;
}
inline vec4& vec4::operator*=(const vec4& v)
{
	x *= v.x;
	y *= v.y;
	z *= v.z;
	w *= v.w;
	return *this;
}
inline vec4& vec4::operator/=(const vec4& v)
{
	x /= v.x;
	y /= v.y;
	z /= v.z;
	w /= v.w;
	return *this;
}
inline vec4& vec4::operator+=(const float t)
{
	x += t;
	y += t;
	z += t;
	w += t;
	return *this;
}
inline vec4& vec4::operator-=(const float t)
{
	x -= t;
	y -= t;
	z -= t;
	w -= t;
	return *this;
}
inline vec4& vec4::operator*=(const float t)
{
	x *= t;
	y *= t;
	z *= t;
	w *= t;
	return *this;
}
inline vec4& vec4::operator/=(const float t)
{
	float k = 1.0f / t;
	x *= k;
	y *= k;
	z *= k;
	w *= k;
	return *this;
}
