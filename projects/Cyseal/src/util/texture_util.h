#pragma once

#include "world/gpu_resource_asset.h"
#include <array>
#include <string>

struct ImageLoadData;

namespace textureUtils
{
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
