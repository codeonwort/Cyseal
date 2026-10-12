#pragma once

#include "world/gpu_resource_asset.h"
#include <array>
#include <string>

struct ImageLoadData;

namespace textureUtils
{
	struct Tex2DParams
	{
		EPixelFormat        pixelFormat;
		ETextureAccessFlags textureAccessFlags;
		uint32              mipLevels;
		std::wstring        debugName;
	};

	SharedPtr<TextureAsset> createTexture2D(const std::wstring& imagePath, const Tex2DParams& params);
	SharedPtr<TextureAsset> createTexture2D(ImageLoadData* imageBlob, const Tex2DParams& params);

	struct SkyboxParams
	{
		EPixelFormat        pixelFormat;
		ETextureAccessFlags textureAccessFlags;
		uint32              mipLevels;
		std::wstring        debugName;
	};

	SharedPtr<TextureAsset> createSkyboxTexture(std::array<std::wstring, 6> imagePaths, const SkyboxParams& params);
	SharedPtr<TextureAsset> createSkyboxTexture(std::array<ImageLoadData*, 6> imageBlobs, const SkyboxParams& params);
}
