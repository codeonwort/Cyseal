#include "material_database.h"
#include "material_shader.h"
#include "render/renderer_constants.h"
#include "render/material.h"
#include "rhi/render_device.h"
#include "rhi/rhi_policy.h"

// #todo-renderer: scneeColor could use MSAA but thin G-buffers can't...
#define ENABLE_MATERIAL_MSAA 0

static bool check4xMSAA(RenderDevice* device)
{
#if ENABLE_MATERIAL_MSAA
	return device->supportsMultiSampleLevel(EMultiSampleLevel::x4);
#else
	return false;
#endif
}

static VertexInputLayout createVertexInputLayout()
{
	// #todo-basepass: Should be variant per vertex factory
	return VertexInputLayout{
		// semantic, semanticIndex, format, inputSlot, alignedByteOffset, inputSlotClass, instanceDataStepRate
		{"POSITION", 0, EPixelFormat::R32G32B32_FLOAT,    0, 0,                 EVertexInputClassification::PerVertex, 0},
		{"NORMAL",   0, EPixelFormat::R32G32B32_FLOAT,    1, 0,                 EVertexInputClassification::PerVertex, 0},
		{"TANGENT",  0, EPixelFormat::R32G32B32A32_FLOAT, 1, sizeof(float) * 3, EVertexInputClassification::PerVertex, 0},
		{"TEXCOORD", 0, EPixelFormat::R32G32_FLOAT,       1, sizeof(float) * 7, EVertexInputClassification::PerVertex, 0}
	};
}

MaterialShaderDatabase& MaterialShaderDatabase::get()
{
	static MaterialShaderDatabase instance;
	return instance;
}

void MaterialShaderDatabase::compileMaterials(RenderDevice* device, bool bSkipCompile)
{
	CHECK(!bInitialized);
	if (bInitialized) return;
	
	bInitialized = true;
	bCompilationSkipped = bSkipCompile;

	for (uint32 id = (uint32)EMaterialId::kFirst; id <= (uint32)EMaterialId::kLast; ++id)
	{
		compileMaterial(device, bSkipCompile, id);
	}
}

void MaterialShaderDatabase::destroyMaterials()
{
	CHECK(bInitialized);
	if (!bInitialized) return;

	bInitialized = false;

	if (!bCompilationSkipped)
	{
		for (const auto& kv : database)
		{
			const auto& passes = kv.second;
			if (passes.depthPrepass != nullptr) delete passes.depthPrepass;
			if (passes.depthAndVisibility != nullptr) delete passes.depthAndVisibility;
			if (passes.basePass != nullptr) delete passes.basePass;
		}
	}
	freeNumberTable.clear();
	database.clear();
}

const MaterialShaderPasses* MaterialShaderDatabase::findPasses(GraphicsPipelineKey key) const
{
	for (const auto& kv : database)
	{
		if (kv.first == key) return &kv.second;
	}
	return nullptr;
}

uint32 MaterialShaderDatabase::getFreeNumberForPipelineKey(GraphicsPipelineKey key) const
{
	auto it = freeNumberTable.find(key);
	CHECK(it != freeNumberTable.end());
	return it->second;
}

void MaterialShaderDatabase::compileMaterial(RenderDevice* device, bool bSkipCompile, uint32 materialID)
{
	std::wstring MATERIAL_ID = L"MATERIAL_ID=" + std::to_wstring(materialID);

	ShaderStage* depthVS = nullptr;
	ShaderStage* depthPS = nullptr;
	if (!bSkipCompile)
	{
		depthVS = device->createShader(EShaderStage::VERTEX_SHADER, "DepthPrepassVS");
		depthPS = device->createShader(EShaderStage::PIXEL_SHADER, "DepthPrepassPS");
		depthVS->declarePushConstants({ { "pushConstants", 1} });
		depthPS->declarePushConstants({ { "pushConstants", 1} });
		depthVS->loadFromFile(L"base_pass.hlsl", "mainVS", { L"DEPTH_PREPASS", MATERIAL_ID });
		depthPS->loadFromFile(L"base_pass.hlsl", "mainPS", { L"DEPTH_PREPASS", MATERIAL_ID });
	}

	ShaderStage* visVS = nullptr;
	ShaderStage* visPS = nullptr;
	if (!bSkipCompile)
	{
		visVS = device->createShader(EShaderStage::VERTEX_SHADER, "DepthAndVisVS");
		visPS = device->createShader(EShaderStage::PIXEL_SHADER, "DepthAndVisPS");
		visVS->declarePushConstants({ { "pushConstants", 1} });
		visPS->declarePushConstants({ { "pushConstants", 1} });
		visVS->loadFromFile(L"base_pass.hlsl", "mainVS", { L"DEPTH_PREPASS", L"VISIBILITY_BUFFER", MATERIAL_ID });
		visPS->loadFromFile(L"base_pass.hlsl", "mainPS", { L"DEPTH_PREPASS", L"VISIBILITY_BUFFER", MATERIAL_ID });
	}

	ShaderStage* baseVS = nullptr;
	ShaderStage* basePS = nullptr;
	if (!bSkipCompile)
	{
		baseVS = device->createShader(EShaderStage::VERTEX_SHADER, "BasePassVS");
		basePS = device->createShader(EShaderStage::PIXEL_SHADER, "BasePassPS");
		baseVS->declarePushConstants({ { "pushConstants", 1} });
		basePS->declarePushConstants({ { "pushConstants", 1} });
		baseVS->loadFromFile(L"base_pass.hlsl", "mainVS", { MATERIAL_ID });
		basePS->loadFromFile(L"base_pass.hlsl", "mainPS", { MATERIAL_ID });
	}

	GraphicsPipelineKeyDesc psoPermutations[] = {
		GraphicsPipelineKeyDesc{ .materialID = (EMaterialId)materialID, .cullMode = ECullMode::Back },
		GraphicsPipelineKeyDesc{ .materialID = (EMaterialId)materialID, .cullMode = ECullMode::None },
	};

	// Compile material shader permutations for corresponding render passes.
	for (size_t i = 0; i < _countof(psoPermutations); ++i)
	{
		const GraphicsPipelineKeyDesc& keyDesc = psoPermutations[i];
		GraphicsPipelineKey pipelineKey = GraphicsPipelineKeyDesc::assemblePipelineKey(keyDesc);

		MaterialShaderPasses passes{};
		if (!bSkipCompile)
		{
			passes.depthPrepass = createDepthPipeline(device, keyDesc, depthVS, depthPS, false);
			passes.depthAndVisibility = createDepthPipeline(device, keyDesc, visVS, visPS, true);
			passes.basePass = createBasePipeline(device, keyDesc, baseVS, basePS);
		}

		database.push_back({ pipelineKey, passes });

		createFreeNumberForPipelineKey(pipelineKey);
	}

	if (!bSkipCompile)
	{
		delete depthVS; delete depthPS;
		delete visVS; delete visPS;
		delete baseVS; delete basePS;
	}
}

GraphicsPipelineState* MaterialShaderDatabase::createDepthPipeline(
	RenderDevice* device,
	const GraphicsPipelineKeyDesc& pipelineKeyDesc,
	ShaderStage* vs,
	ShaderStage* ps,
	bool bUseVisibilityBuffer)
{
	RasterizerDesc rasterizerDesc = RasterizerDesc();
	rasterizerDesc.cullMode = pipelineKeyDesc.cullMode;

	DepthstencilDesc depthStencilDesc = getReverseZPolicy() == EReverseZPolicy::Reverse
		? DepthstencilDesc::ReverseZSceneDepth()
		: DepthstencilDesc::StandardSceneDepth();

	VertexInputLayout inputLayout = createVertexInputLayout();

	// #todo-material: Need different samplers per material shader.
	std::vector<StaticSamplerDesc> staticSamplers = {
		StaticSamplerDesc{
			.name             = "albedoSampler",
			.filter           = ETextureFilter::MIN_MAG_MIP_LINEAR,
			.addressU         = ETextureAddressMode::Wrap,
			.addressV         = ETextureAddressMode::Wrap,
			.addressW         = ETextureAddressMode::Wrap,
			.mipLODBias       = 0.0f,
			.maxAnisotropy    = 0,
			.comparisonFunc   = EComparisonFunc::Always,
			.borderColor      = EStaticBorderColor::TransparentBlack,
			.minLOD           = 0.0f,
			.maxLOD           = FLT_MAX,
			.shaderVisibility = EShaderVisibility::All,
		},
	};

	const bool bMSAAx4 = check4xMSAA(device);
	GraphicsPipelineDesc pipelineDesc{
		.vs                     = vs,
		.ps                     = ps,
		.blendDesc              = BlendDesc(),
		.sampleMask             = 0xffffffff,
		.rasterizerDesc         = std::move(rasterizerDesc),
		.depthstencilDesc       = std::move(depthStencilDesc),
		.inputLayout            = inputLayout,
		.primitiveTopologyType  = EPrimitiveTopologyType::Triangle,
		.numRenderTargets       = bUseVisibilityBuffer ? NUM_VBUFFERS : 0u,
		.rtvFormats             = {}, // Filled below
		.dsvFormat              = PF_sceneDepthDSV,
		.sampleDesc = SampleDesc{
			.count              = bMSAAx4 ? 4u : 1u,
			.quality            = bMSAAx4 ? (device->getMultiSampleQuality(EMultiSampleLevel::x4) - 1) : 0,
		},
		.staticSamplers         = std::move(staticSamplers),
	};
	for (uint32 i = 0; i < NUM_VBUFFERS; ++i)
	{
		pipelineDesc.rtvFormats[i] = bUseVisibilityBuffer ? PF_visibilityBuffers[i] : EPixelFormat::UNKNOWN;
	}

	GraphicsPipelineState* pso = device->createGraphicsPipelineState(pipelineDesc);
	std::wstring psoName = bUseVisibilityBuffer ? L"DepthAndVis_" : L"Depth_";
	psoName += std::to_wstring(GraphicsPipelineKeyDesc::assemblePipelineKey(pipelineKeyDesc));
	pso->setDebugName(psoName.c_str());
	return pso;
}

GraphicsPipelineState* MaterialShaderDatabase::createBasePipeline(
	RenderDevice* device,
	const GraphicsPipelineKeyDesc& pipelineKeyDesc,
	ShaderStage* vs,
	ShaderStage* ps)
{
	RasterizerDesc rasterizerDesc = RasterizerDesc();
	rasterizerDesc.cullMode = pipelineKeyDesc.cullMode;

	VertexInputLayout inputLayout = createVertexInputLayout();

	// #todo-material: Need different samplers per material shader.
	std::vector<StaticSamplerDesc> staticSamplers = {
		StaticSamplerDesc{
			.name             = "albedoSampler",
			.filter           = ETextureFilter::MIN_MAG_MIP_LINEAR,
			.addressU         = ETextureAddressMode::Wrap,
			.addressV         = ETextureAddressMode::Wrap,
			.addressW         = ETextureAddressMode::Wrap,
			.mipLODBias       = 0.0f,
			.maxAnisotropy    = 0,
			.comparisonFunc   = EComparisonFunc::Always,
			.borderColor      = EStaticBorderColor::TransparentBlack,
			.minLOD           = 0.0f,
			.maxLOD           = FLT_MAX,
			.shaderVisibility = EShaderVisibility::All,
		},
	};

	const uint32 numRTVs = (uint32)(1 + NUM_GBUFFERS + 1); // sceneColor + gbuffers + velocityMap

	constexpr bool bReverseZ = getReverseZPolicy() == EReverseZPolicy::Reverse;
	DepthstencilDesc depthStencilDesc = bReverseZ
		? DepthstencilDesc::ReverseZSceneDepth()
		: DepthstencilDesc::StandardSceneDepth();
	
	// Change comparison func for depth prepass.
	depthStencilDesc.depthFunc = bReverseZ
		? EComparisonFunc::GreaterEqual
		: EComparisonFunc::LessEqual;

	const bool bMSAAx4 = check4xMSAA(device);
	GraphicsPipelineDesc pipelineDesc{
		.vs                     = vs,
		.ps                     = ps,
		.blendDesc              = BlendDesc(),
		.sampleMask             = 0xffffffff,
		.rasterizerDesc         = std::move(rasterizerDesc),
		.depthstencilDesc       = std::move(depthStencilDesc),
		.inputLayout            = inputLayout,
		.primitiveTopologyType  = EPrimitiveTopologyType::Triangle,
		.numRenderTargets       = numRTVs,
		.rtvFormats             = { EPixelFormat::UNKNOWN, }, // Fill later
		.dsvFormat              = PF_sceneDepthDSV,
		.sampleDesc = SampleDesc{
			.count              = bMSAAx4 ? 4u : 1u,
			.quality            = bMSAAx4 ? (device->getMultiSampleQuality(EMultiSampleLevel::x4) - 1) : 0,
		},
		.staticSamplers         = std::move(staticSamplers),
	};
	uint32 rtvIndex = 0;
	pipelineDesc.rtvFormats[rtvIndex++] = PF_sceneColor;
	for (size_t i = 0; i < NUM_GBUFFERS; ++i)
	{
		pipelineDesc.rtvFormats[rtvIndex++] = PF_gbuffers[i];
	}
	pipelineDesc.rtvFormats[rtvIndex++] = PF_velocityMap;
	CHECK(rtvIndex == numRTVs);

	GraphicsPipelineState* pso = device->createGraphicsPipelineState(pipelineDesc);
	std::wstring psoName = L"Base_";
	psoName += std::to_wstring(GraphicsPipelineKeyDesc::assemblePipelineKey(pipelineKeyDesc));
	pso->setDebugName(psoName.c_str());
	return pso;
}

void MaterialShaderDatabase::createFreeNumberForPipelineKey(GraphicsPipelineKey key)
{
	uint32 num = (uint32)freeNumberTable.size();
	auto it = freeNumberTable.insert(std::make_pair(key, num));

	bool success = it.second; // If false, already exists.
	CHECK(success);
}
