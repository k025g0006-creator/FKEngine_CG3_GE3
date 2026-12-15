#include "Object3DBase.h"
#include "Model.h"
#include "ModelManager.h"
#include "DirectXBase.h"
#include "TextureManager.h"
#include "ViewCamera.h"
#include "SRVInformationManager.h"
#include "d3dx12.h"
#include <DirectXMath.h>
#include <cmath>
#include <cstring>
#include <array>
#include <stdexcept>

std::weak_ptr<Object3DBase::RenderState> Object3DBase::sharedRenderState_;

namespace
{
void CheckObject3DResult(HRESULT result)
{
    if (FAILED(result)) {
        throw std::runtime_error("Failed to create Object3DBase rendering resources.");
    }
}

template<class T>
void CreateConstantBuffer(DirectXBase* dx, Microsoft::WRL::ComPtr<ID3D12Resource>& resource, T*& data)
{
    constexpr size_t alignment = D3D12_CONSTANT_BUFFER_DATA_PLACEMENT_ALIGNMENT;
    constexpr size_t size = (sizeof(T) + alignment - 1) & ~(alignment - 1);
    resource = dx->CreateBufferResource(size);
    const D3D12_RANGE noRead{ 0, 0 };
    if (!resource || FAILED(resource->Map(0, &noRead, reinterpret_cast<void**>(&data)))) {
        throw std::runtime_error("Failed to create Object3D constant buffer.");
    }
}

}

void Object3DBase::Initialize(DirectXBase* directXBase, const ViewCamera* defaultCamera)
{
    if (directXBase_ || !directXBase || !directXBase->GetDevice() ||
        !directXBase->GetCommandList()) {
        throw std::invalid_argument("Object3DBase requires initialized DirectXBase and one Initialize call.");
    }
    directXBase_ = directXBase;
    try {
        renderState_ = sharedRenderState_.lock();
        if (!renderState_ || renderState_->device != directXBase_->GetDevice().Get()) {
            renderState_ = std::make_shared<RenderState>();
            renderState_->device = directXBase_->GetDevice().Get();
            CreateGraphicsPipelineState();
        }
        CreateConstantBuffers();
        SetCamera(defaultCamera);
        Update();
        // 完全な描画状態だけを公開する。最後のインスタンスの終了で自動解放される。
        sharedRenderState_ = renderState_;
    } catch (...) {
        Finalize();
        throw;
    }
}

void Object3DBase::Finalize()
{
    transformationResource_.Reset();
    directionalLightResource_.Reset();
    cameraResource_.Reset();
    pointLightResource_.Reset();
    spotLightResource_.Reset();
    transformationData_ = nullptr;
    directionalLightData_ = nullptr;
    cameraData_ = nullptr;
    pointLightData_ = nullptr;
    spotLightData_ = nullptr;
    model_ = nullptr;
    viewCamera_ = nullptr;
    renderState_.reset();
    directXBase_ = nullptr;
}

void Object3DBase::CreateConstantBuffers()
{
    auto* dx = directXBase_;
    CreateConstantBuffer(dx, transformationResource_, transformationData_);
    CreateConstantBuffer(dx, directionalLightResource_, directionalLightData_);
    CreateConstantBuffer(dx, cameraResource_, cameraData_);
    CreateConstantBuffer(dx, pointLightResource_, pointLightData_);
    CreateConstantBuffer(dx, spotLightResource_, spotLightData_);
}

void Object3DBase::SetModel(Model* model)
{
    if (model && (!directXBase_ || model->GetDirectXBase() != directXBase_)) {
        throw std::invalid_argument("Assign a Model initialized with the same DirectXBase.");
    }
    model_ = model;
}

void Object3DBase::SetModel(const std::string& filePath)
{
    SetModel(ModelManager::GetInstance()->FindModel(filePath));
}

void Object3DBase::Update()
{
    if (!directXBase_ || !transformationData_) { throw std::logic_error("Initialize Object3DBase before Update."); }
    const Matrix4x4 worldMatrix = Math::MakeAffineMatrix(transform_.scale, transform_.rotate, transform_.translate);
    transformationMatrix_.World = worldMatrix;
    transformationMatrix_.WVP = viewCamera_ ? Math::Multiply(worldMatrix, viewCamera_->GetViewProjectionMatrix()) : worldMatrix;
    transformationMatrix_.WorldInverseTranspose = Math::Transpose(Math::Inverse(worldMatrix));
    camera_.worldPosition = viewCamera_ ? viewCamera_->GetWorldPosition() : Vector3{};
    *transformationData_ = transformationMatrix_;
    *directionalLightData_ = directionalLight_;
    *cameraData_ = camera_;
    *pointLightData_ = pointLight_;
    *spotLightData_ = spotLight_;
}

void Object3DBase::Draw() const
{
    if (!model_) { return; }
    if (!directXBase_ || !transformationData_) { throw std::logic_error("Initialize Object3DBase before Draw."); }
    auto* commands = directXBase_->GetCommandList().Get();
    commands->SetGraphicsRootConstantBufferView(1, transformationResource_->GetGPUVirtualAddress());
    commands->SetGraphicsRootConstantBufferView(3, directionalLightResource_->GetGPUVirtualAddress());
    commands->SetGraphicsRootConstantBufferView(4, cameraResource_->GetGPUVirtualAddress());
    commands->SetGraphicsRootConstantBufferView(5, pointLightResource_->GetGPUVirtualAddress());
    commands->SetGraphicsRootConstantBufferView(6, spotLightResource_->GetGPUVirtualAddress());
    // シャドウパスを使わないシーンでも、未使用のテーブルに有効なSRVを設定する。
    if (!renderState_->descriptors) { TextureManager::GetInstance()->BindTexture(8, model_->GetTextureIndex()); }
    model_->Draw();
}

void Object3DBase::CreateRootSignature()
{
    auto& device = directXBase_->GetDevice();
    HRESULT hr = S_OK;
	D3D12_DESCRIPTOR_RANGE descriptorRange[1] = {};
	descriptorRange[0].BaseShaderRegister = 0;
	descriptorRange[0].NumDescriptors = 1;
	descriptorRange[0].RangeType = D3D12_DESCRIPTOR_RANGE_TYPE_SRV;
	descriptorRange[0].OffsetInDescriptorsFromTableStart = D3D12_DESCRIPTOR_RANGE_OFFSET_APPEND;


	// RootParameterの設定
	D3D12_ROOT_PARAMETER rootParameters[9] = {};

	// [0] CBV  PixelShaderで利用
	rootParameters[0].ParameterType = D3D12_ROOT_PARAMETER_TYPE_CBV;
	rootParameters[0].ShaderVisibility = D3D12_SHADER_VISIBILITY_PIXEL;
	rootParameters[0].Descriptor.ShaderRegister = 0;

	// [1] CBV  VertexShaderで利用
	rootParameters[1].ParameterType = D3D12_ROOT_PARAMETER_TYPE_CBV;
	rootParameters[1].ShaderVisibility = D3D12_SHADER_VISIBILITY_VERTEX;
	rootParameters[1].Descriptor.ShaderRegister = 0;

	// [2] DescriptorTable  PixelShaderで利用
	rootParameters[2].ParameterType = D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
	rootParameters[2].ShaderVisibility = D3D12_SHADER_VISIBILITY_PIXEL;
	rootParameters[2].DescriptorTable.pDescriptorRanges = descriptorRange;
	rootParameters[2].DescriptorTable.NumDescriptorRanges = _countof(descriptorRange);

	rootParameters[3].ParameterType = D3D12_ROOT_PARAMETER_TYPE_CBV;    // CBVを使う
	rootParameters[3].ShaderVisibility = D3D12_SHADER_VISIBILITY_PIXEL; // PixelShaderで使う
	rootParameters[3].Descriptor.ShaderRegister = 1;                    // レジスタ番号1を使う

	// カメラの位置（b2）。PixelShaderで使う
	rootParameters[4].ParameterType = D3D12_ROOT_PARAMETER_TYPE_CBV;
	rootParameters[4].ShaderVisibility = D3D12_SHADER_VISIBILITY_PIXEL;
	rootParameters[4].Descriptor.ShaderRegister = 2;

	// [5] PointLight CBV (b3)
	rootParameters[5].ParameterType = D3D12_ROOT_PARAMETER_TYPE_CBV;
	rootParameters[5].ShaderVisibility = D3D12_SHADER_VISIBILITY_PIXEL;
	rootParameters[5].Descriptor.ShaderRegister = 3;

	// [6] SpotLight CBV (b4)
	rootParameters[6].ParameterType = D3D12_ROOT_PARAMETER_TYPE_CBV;
	rootParameters[6].ShaderVisibility = D3D12_SHADER_VISIBILITY_PIXEL;
	rootParameters[6].Descriptor.ShaderRegister = 4;

	// StaticSamplerの設定
    rootParameters[7].ParameterType = D3D12_ROOT_PARAMETER_TYPE_32BIT_CONSTANTS;
    rootParameters[7].Constants = {5, 0, sizeof(RenderState::ShadowData) / sizeof(UINT)};
    rootParameters[7].ShaderVisibility = D3D12_SHADER_VISIBILITY_ALL;
    D3D12_DESCRIPTOR_RANGE shadowRange = descriptorRange[0];
    shadowRange.BaseShaderRegister = 1;
    rootParameters[8].ParameterType = D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
    rootParameters[8].DescriptorTable = {1, &shadowRange};
    rootParameters[8].ShaderVisibility = D3D12_SHADER_VISIBILITY_PIXEL;
	D3D12_STATIC_SAMPLER_DESC staticSamplers[2] = {};
    auto& comparison = staticSamplers[1];
    comparison.Filter = D3D12_FILTER_COMPARISON_MIN_MAG_LINEAR_MIP_POINT;
    comparison.AddressU = comparison.AddressV = comparison.AddressW = D3D12_TEXTURE_ADDRESS_MODE_BORDER;
    comparison.BorderColor = D3D12_STATIC_BORDER_COLOR_OPAQUE_WHITE;
    comparison.ComparisonFunc = D3D12_COMPARISON_FUNC_LESS_EQUAL;
    comparison.ShaderRegister = 1;
    comparison.ShaderVisibility = D3D12_SHADER_VISIBILITY_PIXEL;
	staticSamplers[0].Filter = D3D12_FILTER_MIN_MAG_MIP_LINEAR;        // バイリニアフィルタ
	staticSamplers[0].AddressU = D3D12_TEXTURE_ADDRESS_MODE_WRAP;      // リピート設定
	staticSamplers[0].AddressV = D3D12_TEXTURE_ADDRESS_MODE_WRAP;
	staticSamplers[0].AddressW = D3D12_TEXTURE_ADDRESS_MODE_WRAP;
	staticSamplers[0].ComparisonFunc = D3D12_COMPARISON_FUNC_NEVER;
	staticSamplers[0].MaxLOD = D3D12_FLOAT32_MAX;                      // ありったけのMipmapを使う
	staticSamplers[0].ShaderRegister = 0;                              // レジスタ番号0を使う
	staticSamplers[0].ShaderVisibility = D3D12_SHADER_VISIBILITY_PIXEL;

	// 4. RootSignatureDesc全体の結合
	D3D12_ROOT_SIGNATURE_DESC descriptionRootSignature{};
	descriptionRootSignature.Flags = D3D12_ROOT_SIGNATURE_FLAG_ALLOW_INPUT_ASSEMBLER_INPUT_LAYOUT;
	descriptionRootSignature.pParameters = rootParameters;
	descriptionRootSignature.NumParameters = _countof(rootParameters);
	descriptionRootSignature.pStaticSamplers = staticSamplers;
	descriptionRootSignature.NumStaticSamplers = _countof(staticSamplers);


	// シリアライズしてバイナリにする
	Microsoft::WRL::ComPtr<ID3DBlob> signatureBlob = nullptr;
	Microsoft::WRL::ComPtr<ID3DBlob> errorBlob = nullptr;

	hr = D3D12SerializeRootSignature(&descriptionRootSignature,
		D3D_ROOT_SIGNATURE_VERSION_1, &signatureBlob, &errorBlob);
	CheckObject3DResult(hr);
	// バイナリを元に生成
	hr = device->CreateRootSignature(0,
		signatureBlob->GetBufferPointer(), signatureBlob->GetBufferSize(),
		IID_PPV_ARGS(&renderState_->rootSignature));
	CheckObject3DResult(hr);

}

void Object3DBase::CreateGraphicsPipelineState()
{
    CreateRootSignature();
    auto& device = directXBase_->GetDevice();
    HRESULT hr = S_OK;
	// InputLayout
	D3D12_INPUT_ELEMENT_DESC inputElementDescs[3] = {};
	inputElementDescs[0].SemanticName = "POSITION";
	inputElementDescs[0].SemanticIndex = 0;
	inputElementDescs[0].Format = DXGI_FORMAT_R32G32B32A32_FLOAT;
	inputElementDescs[0].AlignedByteOffset = D3D12_APPEND_ALIGNED_ELEMENT;
	inputElementDescs[1].SemanticName = "TEXCOORD";
	inputElementDescs[1].SemanticIndex = 0;
	inputElementDescs[1].Format = DXGI_FORMAT_R32G32_FLOAT;
	inputElementDescs[1].AlignedByteOffset = D3D12_APPEND_ALIGNED_ELEMENT;
	inputElementDescs[2].SemanticName = "NORMAL";
	inputElementDescs[2].SemanticIndex = 0;
	inputElementDescs[2].Format = DXGI_FORMAT_R32G32B32_FLOAT;
	inputElementDescs[2].AlignedByteOffset = D3D12_APPEND_ALIGNED_ELEMENT;

	D3D12_INPUT_LAYOUT_DESC inputLayoutDesc{};
	inputLayoutDesc.pInputElementDescs = inputElementDescs;
	inputLayoutDesc.NumElements = _countof(inputElementDescs);

	// RasterizerStateの設定
	D3D12_RASTERIZER_DESC rasterizerDesc{};

	// 裏面（時計回り）を表示しない
	rasterizerDesc.CullMode = D3D12_CULL_MODE_BACK;

	// 三角形の中を塗りつぶす
	rasterizerDesc.FillMode = D3D12_FILL_MODE_SOLID;

	// Shaderをコンパイルする
	Microsoft::WRL::ComPtr<IDxcBlob> vertexShaderBlob = directXBase_->CompileShader(L"Resources/Shaders/Object3d.VS.hlsl", L"vs_6_0");
	if (!vertexShaderBlob) { throw std::runtime_error("Failed to compile Object3D vertex shader."); }

	Microsoft::WRL::ComPtr<IDxcBlob> pixelShaderBlob = directXBase_->CompileShader(L"Resources/Shaders/Object3d.PS.hlsl", L"ps_6_0");
	if (!pixelShaderBlob) { throw std::runtime_error("Failed to compile Object3D pixel shader."); }

	// DepthStencilStateの設定
	D3D12_DEPTH_STENCIL_DESC depthStencilDesc{};

	// Depthの機能を有効化する
	depthStencilDesc.DepthEnable = true;

	// 書き込みします
	depthStencilDesc.DepthWriteMask = D3D12_DEPTH_WRITE_MASK_ALL;

	// 比較関数はLessEqual。つまり、近ければ描画される
	depthStencilDesc.DepthFunc = D3D12_COMPARISON_FUNC_LESS_EQUAL;

	// PSOを生成する
	D3D12_GRAPHICS_PIPELINE_STATE_DESC graphicsPipelineStateDesc{};
	graphicsPipelineStateDesc.pRootSignature = renderState_->rootSignature.Get(); // RootSignature
	graphicsPipelineStateDesc.InputLayout = inputLayoutDesc;  // InputLayout
	graphicsPipelineStateDesc.VS =
	{ vertexShaderBlob->GetBufferPointer(), vertexShaderBlob->GetBufferSize() }; // VertexShader
	graphicsPipelineStateDesc.PS =
	{ pixelShaderBlob->GetBufferPointer(),pixelShaderBlob->GetBufferSize() }; // PixelShader
	graphicsPipelineStateDesc.RasterizerState = rasterizerDesc;  // RasterizerState

	// DepthStencilStateの設定
	graphicsPipelineStateDesc.DepthStencilState = depthStencilDesc;
	graphicsPipelineStateDesc.DSVFormat = DXGI_FORMAT_D24_UNORM_S8_UINT;

	// 書き込むRTVの情報
	graphicsPipelineStateDesc.NumRenderTargets = 1;
	graphicsPipelineStateDesc.RTVFormats[0] = DXGI_FORMAT_R8G8B8A8_UNORM_SRGB;

	// 利用するトポロジ（形状）のタイプ。三角形
	graphicsPipelineStateDesc.PrimitiveTopologyType =
		D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE;

	// どのように画面に色を打ち込むかの設定（気にしなくていい）
	graphicsPipelineStateDesc.SampleDesc.Count = 1;
	graphicsPipelineStateDesc.SampleMask = D3D12_DEFAULT_SAMPLE_MASK;

	// 実際に生成
	// BlendModeごとにPSOを生成する（BlendModeを変える = PSOを変える）
	for (int i = 0; i < kCountOfBlendMode; ++i)
	{
		graphicsPipelineStateDesc.BlendState = CreateBlendDesc(static_cast<BlendMode>(i));
		hr = device->CreateGraphicsPipelineState(&graphicsPipelineStateDesc,
			IID_PPV_ARGS(&renderState_->pipelineStates[i]));
		CheckObject3DResult(hr);
	}

    auto shadowVS = directXBase_->CompileShader(L"Resources/Shaders/Shadow.VS.hlsl", L"vs_6_0");
    auto shadowPS = directXBase_->CompileShader(L"Resources/Shaders/Shadow.PS.hlsl", L"ps_6_0");
    if (!shadowVS || !shadowPS) { throw std::runtime_error("Shadow shader compilation failed."); }
    auto& depthPass = graphicsPipelineStateDesc;
    depthPass.VS = {shadowVS->GetBufferPointer(), shadowVS->GetBufferSize()};
    depthPass.PS = {shadowPS->GetBufferPointer(), shadowPS->GetBufferSize()};
    depthPass.NumRenderTargets = 0;
    depthPass.RTVFormats[0] = DXGI_FORMAT_UNKNOWN;
    depthPass.BlendState = CreateBlendDesc(kBlendModeNone);
    depthPass.DSVFormat = DXGI_FORMAT_D32_FLOAT;
    depthPass.RasterizerState.CullMode = D3D12_CULL_MODE_NONE;
    depthPass.RasterizerState.DepthClipEnable = TRUE;
    depthPass.RasterizerState.SlopeScaledDepthBias = 1.5f;
    depthPass.RasterizerState.DepthBiasClamp = 0.002f;
    CheckObject3DResult(device->CreateGraphicsPipelineState(&depthPass, IID_PPV_ARGS(&renderState_->shadowPipeline)));

}

void Object3DBase::SetCommonRenderState(BlendMode blendMode) const
{
    if (!directXBase_ || !renderState_) { throw std::logic_error("Initialize Object3DBase before drawing."); }
    if (blendMode < kBlendModeNone || blendMode >= kCountOfBlendMode)
	{
        throw std::out_of_range("Invalid Object3D blend mode.");
    }
    auto* commandList = directXBase_->GetCommandList().Get();
    commandList->SetGraphicsRootSignature(renderState_->rootSignature.Get());
    commandList->SetPipelineState(renderState_->pipelineStates[blendMode].Get());
    commandList->SetGraphicsRoot32BitConstants(7, sizeof(RenderState::ShadowData) / sizeof(UINT), &renderState_->shadowData, 0);
    if (renderState_->descriptors) {
        renderState_->descriptors->SetGraphicsRootDescriptorTable(8, renderState_->shadowIndex);
    }
    commandList->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
}

Object3DBase::RenderState::~RenderState()
{
    if (descriptors) { descriptors->Free(descriptors->GetCPUDescriptorHandle(shadowIndex)); }
}

void Object3DBase::DrawShadowMap(SRVInformationManager& descriptors,
    std::span<const Object3DBase* const> casters, const ShadowSettings& settings) const
{
    constexpr UINT resolution = 2048;
    constexpr float extent = 16.0f;
    auto& state = *renderState_;
    if (!state.descriptors) {
        const D3D12_DESCRIPTOR_HEAP_DESC heapDesc{D3D12_DESCRIPTOR_HEAP_TYPE_DSV, 1};
        CheckObject3DResult(state.device->CreateDescriptorHeap(&heapDesc, IID_PPV_ARGS(&state.shadowDsv)));
        const CD3DX12_HEAP_PROPERTIES heap(D3D12_HEAP_TYPE_DEFAULT);
        const auto desc = CD3DX12_RESOURCE_DESC::Tex2D(DXGI_FORMAT_R32_TYPELESS, resolution, resolution,
            1, 1, 1, 0, D3D12_RESOURCE_FLAG_ALLOW_DEPTH_STENCIL);
        const CD3DX12_CLEAR_VALUE clear(DXGI_FORMAT_D32_FLOAT, 1.0f, 0);
        CheckObject3DResult(state.device->CreateCommittedResource(&heap, D3D12_HEAP_FLAG_NONE, &desc,
            D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE, &clear, IID_PPV_ARGS(&state.shadowMap)));
        D3D12_DEPTH_STENCIL_VIEW_DESC dsv{};
        dsv.Format = DXGI_FORMAT_D32_FLOAT;
        dsv.ViewDimension = D3D12_DSV_DIMENSION_TEXTURE2D;
        state.device->CreateDepthStencilView(state.shadowMap.Get(), &dsv, state.shadowDsv->GetCPUDescriptorHandleForHeapStart());
        state.shadowIndex = descriptors.Allocate();
        state.descriptors = &descriptors;
        descriptors.CreateSRVForTexture2D(state.shadowIndex, state.shadowMap.Get(), DXGI_FORMAT_R32_FLOAT, 1);
    }

    auto& data = state.shadowData;
    data.strength = 0.0f;
    const auto& direction = directionalLight_.direction;
    if (settings.strength <= 0 || directionalLight_.intensity <= 0 || Vector3::Length(direction) < 0.0001f) { return; }
    using namespace DirectX;
    const auto forward = XMVector3Normalize(XMVectorSet(direction.x, direction.y, direction.z, 0));
    const auto up = std::abs(XMVectorGetY(forward)) > 0.99f ? g_XMIdentityR2.v : g_XMIdentityR1.v;
    const auto view = XMMatrixLookToLH(XMVectorScale(forward, -32.0f), forward, up);
    const auto projection = XMMatrixOrthographicLH(extent * 2, extent * 2, 0.1f, 64.0f);
    XMFLOAT4X4 matrix;
    XMStoreFloat4x4(&matrix, XMMatrixMultiply(view, projection));
    std::memcpy(data.lightViewProjection.m, matrix.m, sizeof(matrix.m));
    data.strength = settings.strength;
    data.texelSize = 1.0f / resolution;
    data.filterStep = settings.softness * data.texelSize;
    data.filterSamples = settings.filter == ShadowSettings::Filter::High ? 9u :
        settings.filter == ShadowSettings::Filter::Balanced ? 4u : 1u;
    if (data.filterStep <= 0.0f) { data.filterSamples = 1; }

    auto* commands = directXBase_->GetCommandList().Get();
    D3D12_RESOURCE_BARRIER barrier = CD3DX12_RESOURCE_BARRIER::Transition(state.shadowMap.Get(),
        D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE, D3D12_RESOURCE_STATE_DEPTH_WRITE);
    commands->ResourceBarrier(1, &barrier);
    const auto depth = state.shadowDsv->GetCPUDescriptorHandleForHeapStart();
    commands->OMSetRenderTargets(0, nullptr, FALSE, &depth);
    commands->ClearDepthStencilView(depth, D3D12_CLEAR_FLAG_DEPTH, 1.0f, 0, 0, nullptr);
    const D3D12_VIEWPORT viewport{0, 0, resolution, resolution, 0, 1};
    const D3D12_RECT rect{0, 0, resolution, resolution};
    commands->RSSetViewports(1, &viewport);
    commands->RSSetScissorRects(1, &rect);
    commands->SetGraphicsRootSignature(state.rootSignature.Get());
    commands->SetGraphicsRoot32BitConstants(7, sizeof(data) / sizeof(UINT), &data, 0);
    commands->SetPipelineState(state.shadowPipeline.Get());
    commands->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    for (const auto* caster : casters) { if (caster) { caster->Draw(); } }
    std::swap(barrier.Transition.StateBefore, barrier.Transition.StateAfter);
    commands->ResourceBarrier(1, &barrier);
    directXBase_->BindMainRenderTargets();
}
