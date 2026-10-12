#include "world_utils.h"

#include "util/texture_util.h"

namespace worldUtils
{
	SharedPtr<TextureAsset> createSkyboxAsset(const wchar_t* inDebugName)
	{
		std::array<std::wstring, 6> filepaths = {
			L"skybox_Footballfield/posx.jpg", L"skybox_Footballfield/negx.jpg",
			L"skybox_Footballfield/posy.jpg", L"skybox_Footballfield/negy.jpg",
			L"skybox_Footballfield/posz.jpg", L"skybox_Footballfield/negz.jpg",
		};
		textureUtils::SkyboxParams params{
			.pixelFormat        = EPixelFormat::R8G8B8A8_UNORM,
			.textureAccessFlags = ETextureAccessFlags::SRV | ETextureAccessFlags::CPU_WRITE,
			.mipLevels          = 1,
			.debugName          = inDebugName,
		};
		return textureUtils::createSkyboxTexture(filepaths, params);
	}
}
