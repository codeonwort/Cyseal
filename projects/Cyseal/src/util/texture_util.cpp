#include "texture_util.h"
#include "core/engine.h"
#include "loader/image_loader.h"

namespace textureUtils
{
	SharedPtr<TextureAsset> createTexture2D(const std::wstring& imagePath, const Tex2DParams& params)
	{
		ImageLoader imageLoader;
		ImageLoadData* imageBlob = imageLoader.load(imagePath);
		CHECK(imageBlob != nullptr);

		return createTexture2D(imageBlob, params);
	}

	SharedPtr<TextureAsset> createTexture2D(ImageLoadData* imageBlob, const Tex2DParams& params)
	{
		auto asset = makeShared<TextureAsset>();

		ENQUEUE_RENDER_COMMAND(CreateSkybox)(
			[texWeak = WeakPtr<TextureAsset>(asset), imageBlob, params](RenderCommandList& commandList)
			{
				SharedPtr<TextureAsset> tex = texWeak.lock();
				CHECK(tex != nullptr);
				CHECK(ENUM_HAS_FLAG(params.textureAccessFlags, ETextureAccessFlags::CPU_WRITE));

				TextureCreateParams texDesc = TextureCreateParams::textureCube(
					params.pixelFormat,
					params.textureAccessFlags,
					imageBlob->width, imageBlob->height, params.mipLevels);

				Texture* texture = gRenderDevice->createTexture(texDesc);
				texture->uploadData(&commandList, imageBlob->buffer, imageBlob->getRowPitch(), imageBlob->getSlicePitch());
				if (params.debugName.size() > 0)
				{
					texture->setDebugName(params.debugName.c_str());
				}

				tex->setGPUResource(SharedPtr<Texture>(texture));

				commandList.enqueueDeferredDealloc(imageBlob);
			}
		);

		return asset;
	}

	SharedPtr<TextureAsset> createSkyboxTexture(std::array<std::wstring, 6> imagePaths, const SkyboxParams& params)
	{
		ImageLoader imageLoader;
		std::array<ImageLoadData*, 6> skyboxBlobs = { nullptr, };
		bool bValidSkyboxBlobs = true;
		for (uint32 i = 0; i < 6; ++i)
		{
			skyboxBlobs[i] = imageLoader.load(imagePaths[i]);
			bValidSkyboxBlobs = bValidSkyboxBlobs
				&& (skyboxBlobs[i] != nullptr)
				&& (skyboxBlobs[i]->width == skyboxBlobs[0]->width)
				&& (skyboxBlobs[i]->height == skyboxBlobs[0]->height);
		}
		CHECK(bValidSkyboxBlobs);

		return createSkyboxTexture(skyboxBlobs, params);
	}

	SharedPtr<TextureAsset> createSkyboxTexture(std::array<ImageLoadData*, 6> imageBlobs, const SkyboxParams& params)
	{
		auto asset = makeShared<TextureAsset>();

		ENQUEUE_RENDER_COMMAND(CreateSkybox)(
			[texWeak = WeakPtr<TextureAsset>(asset), imageBlobs, params](RenderCommandList& commandList)
			{
				SharedPtr<TextureAsset> tex = texWeak.lock();
				CHECK(tex != nullptr);
				CHECK(ENUM_HAS_FLAG(params.textureAccessFlags, ETextureAccessFlags::CPU_WRITE));

				TextureCreateParams texDesc = TextureCreateParams::textureCube(
					params.pixelFormat,
					params.textureAccessFlags,
					imageBlobs[0]->width, imageBlobs[0]->height, params.mipLevels);

				Texture* texture = gRenderDevice->createTexture(texDesc);
				for (uint32 i = 0; i < 6; ++i)
				{
					texture->uploadData(&commandList,
						imageBlobs[i]->buffer,
						imageBlobs[i]->getRowPitch(),
						imageBlobs[i]->getSlicePitch(),
						i);
				}
				if (params.debugName.size() > 0)
				{
					texture->setDebugName(params.debugName.c_str());
				}

				tex->setGPUResource(SharedPtr<Texture>(texture));

				for (ImageLoadData* imageBlob : imageBlobs)
				{
					commandList.enqueueDeferredDealloc(imageBlob);
				}
			}
		);

		return asset;
	}
}
