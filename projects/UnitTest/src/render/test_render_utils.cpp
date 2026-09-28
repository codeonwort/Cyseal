#include "pch.h"
#include "test_render_utils.h"

#include "loader/image_loader.h"
#include "core/int_types.h"
#include "core/assertion.h"

#include <filesystem>
#include <string>

static std::wstring getSolutionDirectory()
{
	static std::wstring solutionDir;
	if (solutionDir.size() == 0)
	{
		std::filesystem::path currentDir = std::filesystem::current_path();
		int count = 64;
		while (count-- > 0)
		{
			auto sln = currentDir;
			sln.append("CysealSolution.sln");
			if (std::filesystem::exists(sln))
			{
				solutionDir = currentDir.wstring() + L"/";
				break;
			}
			currentDir = currentDir.parent_path();
		}
		CHECK(count >= 0); // Couldn't find shader directory
	}
	return solutionDir;
}

namespace render_test
{
	std::vector<uint8> rgba32f_to_rgba8ui(float* src, uint32 numPixels)
	{
		std::vector<uint8> dst(4 * numPixels);
		for (size_t p = 0; p < dst.size(); p += 4)
		{
			float r = src[p], g = src[p + 1], b = src[p + 2], a = src[p + 3];
			dst[p] = (uint32)(r * 255.0f) & 0xff;
			dst[p + 1] = (uint32)(g * 255.0f) & 0xff;
			dst[p + 2] = (uint32)(b * 255.0f) & 0xff;
			dst[p + 3] = (uint32)(a * 255.0f) & 0xff;
		}
		return dst;
	}

	uint32 compareRefImageToRgba8ui(const wchar_t* refImagePath, uint8* imageActual)
	{
		std::wstring solutionDir = getSolutionDirectory();
		if (solutionDir.size() > 0)
		{
			std::wstring fullPath = solutionDir + L"tests/referenceImages/" + refImagePath;

			ImageLoader loader;
			ImageLoadData* refData = loader.load(fullPath, false, false);
			if (refData != nullptr)
			{
				uint8* p1 = reinterpret_cast<uint8*>(refData->buffer);
				uint8* p2 = imageActual;
				int numDiffRows = 0;
				for (uint32 y = 0; y < refData->height; ++y)
				{
					int cmp = std::memcmp(p1, p2, refData->getRowPitch());
					if (0 != cmp) numDiffRows++;
					p1 += refData->getRowPitch();
					p2 += refData->getRowPitch();
				}
				return numDiffRows;
			}
		}
		return 0xffffffff;
	}

	uint32 compareRefImageToRgba32f(const wchar_t* refImagePath, float* imageActual)
	{
		std::wstring solutionDir = getSolutionDirectory();
		if (solutionDir.size() > 0)
		{
			std::wstring fullPath = solutionDir + L"tests/referenceImages/" + refImagePath;

			ImageLoader loader;
			ImageLoadData* refData = loader.load(fullPath, false, false);
			if (refData != nullptr)
			{
				std::vector<uint8> rgba8 = rgba32f_to_rgba8ui(imageActual, refData->width * refData->height);

				uint8* p1 = reinterpret_cast<uint8*>(refData->buffer);
				uint8* p2 = rgba8.data();
				int numDiffRows = 0;
				for (uint32 y = 0; y < refData->height; ++y)
				{
					int cmp = std::memcmp(p1, p2, refData->getRowPitch());
					if (0 != cmp) numDiffRows++;
					p1 += refData->getRowPitch();
					p2 += refData->getRowPitch();
				}
				return numDiffRows;
			}
		}
		return 0xffffffff;
	}

	vec3 computeMinSquareErrorRgba8ui(const wchar_t* refImagePath, uint8* imageActual)
	{
		std::wstring solutionDir = getSolutionDirectory();
		if (solutionDir.size() > 0)
		{
			std::wstring fullPath = solutionDir + L"tests/referenceImages/" + refImagePath;

			ImageLoader loader;
			ImageLoadData* refData = loader.load(fullPath, false, false);
			if (refData != nullptr)
			{
				uint8* p1 = reinterpret_cast<uint8*>(refData->buffer);
				uint8* p2 = imageActual;
				float errRed = 0.0f, errGreen = 0.0f, errBlue = 0.0f;
				for (uint32 y = 0; y < refData->height; ++y)
				{
					for (uint32 x = 0; x < refData->width; ++x)
					{
						float r1 = (float)(p1[x * 4 + 0]) / 255.0f, g1 = (float)(p1[x * 4 + 1]) / 255.0f, b1 = (float)(p1[x * 4 + 2]) / 255.0f;
						float r2 = (float)(p2[x * 4 + 0]) / 255.0f, g2 = (float)(p2[x * 4 + 1]) / 255.0f, b2 = (float)(p2[x * 4 + 2]) / 255.0f;
						float rDiff = std::abs(r1 - r2), gDiff = std::abs(g1 - g2), bDiff = std::abs(b1 - b2);
						errRed += rDiff * rDiff; errGreen += gDiff * gDiff; errBlue += bDiff * bDiff;
					}
					p1 += refData->getRowPitch();
					p2 += refData->getRowPitch();
				}
				return vec3(errRed, errGreen, errBlue) / (float)(refData->width * refData->height);
			}
		}
		return FLT_MAX;
	}

	bool saveRgba8uiImage(const wchar_t* filepath, uint8* rgba8Image, uint32 width, uint32 height)
	{
		std::wstring solutionDir = getSolutionDirectory();
		if (solutionDir.size() > 0)
		{
			std::wstring fullPath = solutionDir + L"intermediate/testResults/" + filepath;
			int rowPitch = width * 4;
			bool bRet = ImageLoader::saveAsPng(fullPath, rgba8Image, width, height, rowPitch);
			return bRet;
		}
		return false;
	}

	bool saveRgba32fImage(const wchar_t* filepath, float* rgba32fImage, uint32 width, uint32 height)
	{
		std::vector<uint8> rgba8 = rgba32f_to_rgba8ui(rgba32fImage, width * height);
		return saveRgba8uiImage(filepath, rgba8.data(), width, height);
	}

	bool diffAndSaveRgba8uiImage(const wchar_t* refImagePath, const wchar_t* actualImagePath, uint8* actualImage, uint32 width, uint32 height)
	{
		std::wstring solutionDir = getSolutionDirectory();
		if (solutionDir.size() > 0)
		{
			std::wstring refFullPath = solutionDir + L"tests/referenceImages/" + refImagePath;
			ImageLoader refLoader;
			ImageLoadData* refData = refLoader.load(refFullPath, false, false);
			if (refData == nullptr) return false;
			uint8* refImage = refData->buffer;

			std::filesystem::path diffFullPath = solutionDir + L"intermediate/testResults/" + actualImagePath;
			diffFullPath.replace_filename(diffFullPath.stem().string() + ".diff" + diffFullPath.extension().string());

			const int rowPitch = width * 4;

			uint8* diffImage = new uint8[rowPitch * height];
			float* distArray = new float[width * height];
			float distMin = 1.0f, distMax = 0.0f;
			uint32 pDist = 0;
			for (uint32 p = 0; p < rowPitch * height; p += 4)
			{
				float dr = std::abs((float)(refImage[p + 0] - actualImage[p + 0]) / 255.0f);
				float dg = std::abs((float)(refImage[p + 1] - actualImage[p + 1]) / 255.0f);
				float db = std::abs((float)(refImage[p + 2] - actualImage[p + 2]) / 255.0f);
				float dist = (dr + dg + db) / 3.0f;
				distArray[pDist++] = dist;
				if (dist < distMin) distMin = dist;
				if (dist > distMax) distMax = dist;
			}
			pDist = 0;
			for (uint32 p = 0; p < rowPitch * height; p += 4)
			{
				float dist = (distArray[pDist++] - distMin) / (distMax - distMin);
				float dr = std::lerp(0.0f, 1.0f, dist);
				float dg = std::lerp(1.0f, 0.0f, dist);
				float db = 0.0f; // std::lerp(0.0f, 0.0f, dist);
				diffImage[p + 0] = (uint32)(dr * 255.0f) & 0xff;
				diffImage[p + 1] = (uint32)(dg * 255.0f) & 0xff;
				diffImage[p + 2] = (uint32)(db * 255.0f) & 0xff;
				diffImage[p + 3] = 0xff;
			}

			bool bRet = ImageLoader::saveAsPng(diffFullPath, diffImage, width, height, rowPitch);

			delete[] diffImage;
			delete[] distArray;
			return bRet;
		}
		return false;
	}
}
