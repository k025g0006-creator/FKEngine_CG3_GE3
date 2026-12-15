#include <Windows.h>
#include <windowsx.h>
#include <cstdint>
#include <string>
#include <format>
#include <filesystem>
#include <fstream>
#include <chrono>
#include <exception>
#include <memory>
#include <d3d12.h>
#include <vector>
#pragma comment(lib, "d3d12.lib")
#include <dxgi1_6.h>
#pragma comment(lib, "dxgi.lib")
#include <cassert>
#include <algorithm>
#include <cmath>
#include <dbghelp.h>
#pragma comment(lib, "Dbghelp.lib")
#include <strsafe.h>
#include <dxgidebug.h>
#pragma comment(lib,"dxguid.lib")
#include <dxcapi.h>
#pragma comment(lib,"dxcompiler.lib")

#include <xaudio2.h>
#pragma comment(lib,"xaudio2.lib")

#define DIRECTINPUT_VERSION   0x0800  
#include <dinput.h>

#pragma comment(lib,"dinput8.lib")
#pragma comment(lib, "dxguid.lib")

#ifdef USE_IMGUI
#include "imgui.h"
#include "imgui_impl_dx12.h"
#include "imgui_impl_win32.h"
extern IMGUI_IMPL_API LRESULT ImGui_ImplWin32_WndProcHandler(HWND hwnd, UINT msg, WPARAM wparam, LPARAM lparam);
#endif

#include <DirectXTex.h>
#include <assimp/Importer.hpp>
#include <assimp/scene.h>
#include <assimp/postprocess.h>
#include <stdexcept>

#include "d3dx12.h"
#include "BlackHoleEffect.h"
#ifdef FK_ENABLE_EFFEKSEER
#include "EffekseerSceneEffect.h"
#endif
#include "Matrix4x4.h"
#include "ResourceObject.h"
#include "Sound.h"
#include "DebugCamera.h"
#include "WinApp.h"

#include <fstream>
#include <sstream>

#include <random>
#include <numbers>
#include <list>


struct Vector4
{
	float x, y, z, w;
};

namespace FKEngine
{
	struct Particle
	{
		Vector3 scale;
		Vector3 rotate;
		Vector3 translate;
	};
}

struct TransformationMatrix
{
	Matrix4x4 WVP;
	Matrix4x4 World;
	Matrix4x4 WorldInverseTranspose; // 法線を変換するための行列（Worldの逆転置行列）
};

// Instancing用（StructuredBufferに入れる）。HLSL側のParticleForGPUと並びを合わせる
struct ParticleForGPU
{
	Matrix4x4 WVP;
	Matrix4x4 World;
	Vector4 color;
};

struct BlackHoleForGPU
{
	Matrix4x4 WVP;
	Vector4 color;
	Vector4 style; // 模様の種類、経過時間、エネルギー、予約
};
static_assert(sizeof(BlackHoleForGPU) == 96);

struct VertexData
{
	Vector4 position;
	Vector2 texcoord;
	Vector3 normal;
};

struct Material
{
	Vector4 color;
	int32_t enableLighting;
	float padding[3];
	Matrix4x4 uvTransform;
	float shininess;     // 光沢度（大きいほどハイライトが小さく鋭くなる）
	Vector3 specularColor; // 物体の鏡面反射色（shininessと合わせて16byteになる）
	int32_t useBlinnPhong; // 1:Blinn-Phong、0:Phong（比較用に切り替えられる）
	float padding3[3];     // 全体を16byteの倍数(128byte)に揃える
};

struct MaterialData
{
	std::string textureFilePath;
	bool doubleSided = false;
};

struct DirectionalLight
{
	Vector4 color;     // ライトの色
	Vector3 direction; // ライトの向き
	float intensity;   // 輝度
};

struct PointLight
{
	Vector4 color;     // ライトの色
	Vector3 position;  // ライトの位置
	float intensity;   // 輝度
	float radius;      // ライトの影響範囲
	float decay;       // 影響範囲内での減衰率
	float padding[2];  // 定数バッファを16byte境界に揃える
};

struct SpotLight
{
	Vector4 color;     // ライトの色
	Vector3 position;  // ライトの位置
	float intensity;   // 輝度
	Vector3 direction; // 光が進む方向
	float distance;    // 影響範囲
	float decay;       // 距離による減衰率
	float cosAngle;         // 照射範囲の境界角のcos
	float cosFalloffStart;  // Falloffを開始する角度のcos
	float padding[1];       // 定数バッファを16byte境界に揃える
};

// カメラのワールド位置（PixelShaderへ送る。HLSL側のCameraと並びを合わせる）
struct CameraForGPU
{
	Vector3 worldPosition;
	float padding; // 定数バッファは16byte単位で読まれるので、float3だけだと範囲外を読んでしまう。16byteに揃える
};


struct Node
{
	Matrix4x4 localMatrix = MakeIdentity4x4();
	std::string name;
	std::vector<Node> children;
};
struct ModelData
{
	std::vector<VertexData> vertices;
	MaterialData material;
	Node rootNode;
};

struct Particle
{
	FKEngine::Particle transform;
	Vector3 velocity;
	Vector4 color;
	float lifeTime;
	float currentTime;
};

enum ClickPattern
{
	kClickPatternCycle,
	kClickPatternFirework,
	kClickPatternShockwave,
	kClickPatternStar,
	kClickPatternHeart,
	kClickPatternSpiral,
	kClickPatternBlackHole,
	kClickPatternCount,
};

struct ClickParticle
{
	Vector2 position;
	Vector2 velocity;
	Vector4 color;
	float radius;
	float lifeTime;
	float age;
};

constexpr uint32_t kClickPatternPoints = 50;
constexpr uint32_t kClickBurstSize = kClickPatternPoints + 1;
constexpr uint32_t kMaxClickParticles = 10 * kClickBurstSize;

// Particleを発生させる装置
struct Emitter
{
	FKEngine::Particle transform; // エミッタのTransform（translateが発生位置）
	uint32_t count;               // 発生数
	float frequency;              // 発生頻度（秒）
	float frequencyTime;          // 頻度用時刻
};

// 加速度フィールド（範囲内のParticleに一定の加速度を与える）
struct AccelerationField
{
	Vector3 acceleration; // 加速度
	AABB area;            // 範囲
};

struct ParticleGPU
{
	Matrix4x4 WVP;
	Matrix4x4 World;
	Vector4 color;
};

Node ReadNode(const aiNode* node);
ModelData LoadModelFile(const std::string& directoryPath, const std::string& filename);

// ---------------------------------------------
// BlendMode
// ---------------------------------------------
enum BlendMode
{
	kBlendModeNone,      // ブレンドなし
	kBlendModeNormal,    // 通常αブレンド。Src * SrcA + Dest * (1 - SrcA)
	kBlendModeAdd,       // 加算。Src * SrcA + Dest * 1
	kBlendModeSubtract,  // 減算。Dest * 1 - Src * SrcA
	kBlendModeMultiply,  // 乗算。Src * 0 + Dest * Src
	kBlendModeScreen,    // スクリーン。Src * (1 - Dest) + Dest * 1
	kCountOfBlendMode,   // 利用してはいけない
};

D3D12_BLEND_DESC CreateBlendDesc(BlendMode mode)
{
	D3D12_BLEND_DESC desc{};
	auto& rt = desc.RenderTarget[0];

	// 全ての色要素を書き込む
	rt.RenderTargetWriteMask = D3D12_COLOR_WRITE_ENABLE_ALL;

	// α値のブレンド設定は全モード共通
	rt.SrcBlendAlpha = D3D12_BLEND_ONE;
	rt.BlendOpAlpha = D3D12_BLEND_OP_ADD;
	rt.DestBlendAlpha = D3D12_BLEND_ZERO;

	if (mode == kBlendModeNone)
	{
		rt.BlendEnable = FALSE;
		return desc;
	}

	rt.BlendEnable = TRUE;

	switch (mode)
	{
	case kBlendModeNormal:
		rt.SrcBlend = D3D12_BLEND_SRC_ALPHA;
		rt.BlendOp = D3D12_BLEND_OP_ADD;
		rt.DestBlend = D3D12_BLEND_INV_SRC_ALPHA;
		break;
	case kBlendModeAdd:
		rt.SrcBlend = D3D12_BLEND_SRC_ALPHA;
		rt.BlendOp = D3D12_BLEND_OP_ADD;
		rt.DestBlend = D3D12_BLEND_ONE;
		break;
	case kBlendModeSubtract:
		rt.SrcBlend = D3D12_BLEND_SRC_ALPHA;
		rt.BlendOp = D3D12_BLEND_OP_REV_SUBTRACT;
		rt.DestBlend = D3D12_BLEND_ONE;
		break;
	case kBlendModeMultiply:
		rt.SrcBlend = D3D12_BLEND_ZERO;
		rt.BlendOp = D3D12_BLEND_OP_ADD;
		rt.DestBlend = D3D12_BLEND_SRC_COLOR;
		break;
	case kBlendModeScreen:
		rt.SrcBlend = D3D12_BLEND_INV_DEST_COLOR;
		rt.BlendOp = D3D12_BLEND_OP_ADD;
		rt.DestBlend = D3D12_BLEND_ONE;
		break;
	default:
		break;
	}
	return desc;
}

BYTE key[256] = {};

BYTE keyPre[256] = {};


void Log(std::ostream& os, const std::string& message)
{
	os << message << std::endl;
	OutputDebugStringA(message.c_str());
}

// キーを押した状態か
bool PushKey(uint8_t keyNumber);

// キーを話した状態か
bool ReleaseKey(uint8_t keyNumber);

// キーを押した瞬間か
bool TriggerKey(uint8_t keyNumber);

// キーを話した瞬間か
bool ReleaseTriggerKey(uint8_t keyNumber);

// string->wstring
std::wstring ConvertString(const std::string& str)
{
	if (str.empty())
	{
		return std::wstring();
	}

	auto sizeNeeded = MultiByteToWideChar(CP_UTF8, 0, reinterpret_cast<const char*>(&str[0]), static_cast<int>(str.size()), NULL, 0);
	if (sizeNeeded == 0)
	{
		return std::wstring();
	}
	std::wstring result(sizeNeeded, 0);
	MultiByteToWideChar(CP_UTF8, 0, reinterpret_cast<const char*>(&str[0]), static_cast<int>(str.size()), &result[0], sizeNeeded);
	return result;
}

// wstring->string
std::string ConvertString(const std::wstring& str)
{
	if (str.empty())
	{
		return std::string();
	}

	auto sizeNeeded = WideCharToMultiByte(CP_UTF8, 0, str.data(), static_cast<int>(str.size()), NULL, 0, NULL, NULL);
	if (sizeNeeded == 0)
	{
		return std::string();
	}
	std::string result(sizeNeeded, 0);
	WideCharToMultiByte(CP_UTF8, 0, str.data(), static_cast<int>(str.size()), result.data(), sizeNeeded, NULL, NULL);
	return result;
}

static LONG WINAPI ExportDump(EXCEPTION_POINTERS* exception)
{
	// 時刻を取得して、時刻を名前に入れたファイルを作成、Dumpsディレクタ以下に出力
	SYSTEMTIME time;
	GetLocalTime(&time);
	wchar_t filePath[MAX_PATH] = { 0 };
	CreateDirectory(L"./Dumps", nullptr);
	StringCchPrintfW(filePath, MAX_PATH, L"./Dumps/%04d-%02d%02d-%02d%02d.dmp", time.wYear, time.wMonth, time.wDay, time.wHour, time.wMinute);
	HANDLE dumpFileHandle = CreateFile(filePath, GENERIC_READ | GENERIC_WRITE, FILE_SHARE_WRITE | FILE_SHARE_READ, 0, CREATE_ALWAYS, 0, 0);

	// processId(このexeのId)とクラッシュ(例外)の発生したthreadIdを取得
	DWORD processId = GetCurrentProcessId();
	DWORD threadId = GetCurrentThreadId();

	// 設定情報を入力
	MINIDUMP_EXCEPTION_INFORMATION minidumpInformation{ 0 };
	minidumpInformation.ThreadId = threadId;
	minidumpInformation.ExceptionPointers = exception;
	minidumpInformation.ClientPointers = TRUE;

	// Dumpを出力。MiniDumpNormalは最低限の情報を出力するフラグ
	MiniDumpWriteDump(GetCurrentProcess(), processId, dumpFileHandle, MiniDumpNormal, &minidumpInformation, nullptr, nullptr);

	// 他に関連づけられているSEH例外ハンドラがあれば実行。通常はプロセスを終了する
	return EXCEPTION_EXECUTE_HANDLER;
}

Microsoft::WRL::ComPtr<IDxcBlob> CompileShader(
	const std::wstring& fileName,
	const wchar_t* profile,
	IDxcUtils* dxcUtils,
	IDxcCompiler3* dxcCompiler,
	IDxcIncludeHandler* includeHandler)
{
	const std::filesystem::path shaderDirectory = L"Resources/Shaders/CG3";
	const std::wstring filePath = (shaderDirectory / fileName).wstring();
	OutputDebugStringW(std::format(L"Begin CompileShader, path:{}, profile:{}\n", filePath, profile).c_str());

	Microsoft::WRL::ComPtr<IDxcBlobEncoding> shaderSource = nullptr;
	HRESULT hr = dxcUtils->LoadFile(filePath.c_str(), nullptr, &shaderSource);
	assert(SUCCEEDED(hr));

	DxcBuffer shaderSourceBuffer;
	shaderSourceBuffer.Ptr = shaderSource->GetBufferPointer();
	shaderSourceBuffer.Size = shaderSource->GetBufferSize();
	shaderSourceBuffer.Encoding = DXC_CP_UTF8;

	LPCWSTR arguments[] =
	{
		filePath.c_str(),
		L"-E",L"main",
		L"-T",profile,
		L"-I",shaderDirectory.c_str(),
		L"-Zi",L"-Qembed_debug",
		L"-Od",
		L"-Zpr",
	};

	Microsoft::WRL::ComPtr<IDxcResult> shaderResult = nullptr;
	hr = dxcCompiler->Compile(
		&shaderSourceBuffer,
		arguments,
		_countof(arguments),
		includeHandler,
		IID_PPV_ARGS(&shaderResult)
	);
	assert(SUCCEEDED(hr));

	Microsoft::WRL::ComPtr<IDxcBlobUtf8> shaderError = nullptr;
	shaderResult->GetOutput(DXC_OUT_ERRORS, IID_PPV_ARGS(&shaderError), nullptr);
	if (shaderError != nullptr && shaderError->GetStringLength() != 0)
	{
		OutputDebugStringA(shaderError->GetStringPointer());
		assert(false);
	}

	Microsoft::WRL::ComPtr<IDxcBlob> shaderBlob = nullptr;
	hr = shaderResult->GetOutput(DXC_OUT_OBJECT, IID_PPV_ARGS(&shaderBlob), nullptr);
	assert(SUCCEEDED(hr));

	OutputDebugStringW(std::format(L"Compile, Succeeded, path:{}, profile:{}\n", filePath, profile).c_str());

	return shaderBlob;
}

// バッファリソースを作成する共通関数
Microsoft::WRL::ComPtr<ID3D12Resource> CreateBufferResource(ID3D12Device* device, size_t sizeInBytes)
{
	D3D12_HEAP_PROPERTIES uploadHeapProperties{};
	uploadHeapProperties.Type = D3D12_HEAP_TYPE_UPLOAD;

	D3D12_RESOURCE_DESC resourceDesc{};
	resourceDesc.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
	resourceDesc.Width = sizeInBytes;
	resourceDesc.Height = 1;
	resourceDesc.DepthOrArraySize = 1;
	resourceDesc.MipLevels = 1;
	resourceDesc.SampleDesc.Count = 1;
	resourceDesc.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;

	Microsoft::WRL::ComPtr<ID3D12Resource> resource = nullptr;
	HRESULT hr = device->CreateCommittedResource(
		&uploadHeapProperties,
		D3D12_HEAP_FLAG_NONE,
		&resourceDesc,
		D3D12_RESOURCE_STATE_GENERIC_READ,
		nullptr,
		IID_PPV_ARGS(&resource)
	);
	assert(SUCCEEDED(hr));

	return resource;
}

Microsoft::WRL::ComPtr<ID3D12DescriptorHeap> CreateDescriptorHeap(
	ID3D12Device* device, D3D12_DESCRIPTOR_HEAP_TYPE heapType, UINT numDescriptors, bool shaderVisible)
{
	Microsoft::WRL::ComPtr<ID3D12DescriptorHeap> descriptorHeap = nullptr;
	D3D12_DESCRIPTOR_HEAP_DESC descriptorHeapDesc{};
	descriptorHeapDesc.Type = heapType;
	descriptorHeapDesc.NumDescriptors = numDescriptors;
	descriptorHeapDesc.Flags = shaderVisible ? D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE : D3D12_DESCRIPTOR_HEAP_FLAG_NONE;
	HRESULT hr = device->CreateDescriptorHeap(&descriptorHeapDesc, IID_PPV_ARGS(&descriptorHeap));
	assert(SUCCEEDED(hr));

	return descriptorHeap;
}

DirectX::ScratchImage LoadTexture(const std::string& filePath)
{
	// テクスチャファイルを読んでプログラムで使えるようにする
	DirectX::ScratchImage image{};
	std::wstring filePathW = ConvertString(filePath);
	HRESULT hr = DirectX::LoadFromWICFile(filePathW.c_str(), DirectX::WIC_FLAGS_FORCE_SRGB, nullptr, image);
	assert(SUCCEEDED(hr));

	// ミップマップの作成
	DirectX::ScratchImage mipImages{};
	hr = DirectX::GenerateMipMaps(image.GetImages(), image.GetImageCount(), image.GetMetadata(), DirectX::TEX_FILTER_SRGB, 0, mipImages);
	assert(SUCCEEDED(hr));

	// ミップマップ付きのデータを返す
	return mipImages;
}

Microsoft::WRL::ComPtr<ID3D12Resource> CreateTextureResource(ID3D12Device* device, const DirectX::TexMetadata& metadata)
{
	// metadataを基にResourceの設定
	D3D12_RESOURCE_DESC resourceDesc{};
	resourceDesc.Width = UINT(metadata.width);                              // Textureの幅
	resourceDesc.Height = UINT(metadata.height);                            // Textureの高さ
	resourceDesc.MipLevels = UINT16(metadata.mipLevels);                    // mipmapの数
	resourceDesc.DepthOrArraySize = UINT16(metadata.arraySize);             // 奥行き　or 配列Textureの配列数
	resourceDesc.Format = metadata.format;                                  // TextureのFormat
	resourceDesc.SampleDesc.Count = 1;                                      // サンプリングカウント。1固定
	resourceDesc.Dimension = D3D12_RESOURCE_DIMENSION(metadata.dimension);  // Textureの次元数。普段使っているのは2次元

	// 利用するHeapの設定
	D3D12_HEAP_PROPERTIES heapProperties{};
	heapProperties.Type = D3D12_HEAP_TYPE_DEFAULT;                         // 細かい設定を行う
	heapProperties.CPUPageProperty = D3D12_CPU_PAGE_PROPERTY_UNKNOWN;  // WriteBackポリシーでCPUアクセス可能
	heapProperties.MemoryPoolPreference = D3D12_MEMORY_POOL_UNKNOWN;           // プロセッサの近くに配置

	// Resourceを生成する
	ComPtr<ID3D12Resource> resource = nullptr;
	HRESULT hr = device->CreateCommittedResource(
		&heapProperties,                   // Heapの設定
		D3D12_HEAP_FLAG_NONE,              // Heapの特殊な設定。
		&resourceDesc,                     // Resourceの設定
		D3D12_RESOURCE_STATE_COPY_DEST, // 初回のResourceState。
		nullptr,                           // Clear最適地。
		IID_PPV_ARGS(&resource));          // 作成するResourceポインタへのポインタ
	assert(SUCCEEDED(hr));
	return resource;
}

void UploadTextureData(ID3D12Resource* texture, const DirectX::ScratchImage& mipImages)
{
	// Meta情報を取得
	const DirectX::TexMetadata& metadata = mipImages.GetMetadata();

	// 全MipMapについて
	for (size_t mipLevel = 0;mipLevel < metadata.mipLevels;++mipLevel)
	{
		// MipMapLevelを指定して各Imageを取得
		const DirectX::Image* img = mipImages.GetImage(mipLevel, 0, 0);

		// Textureに転送
		HRESULT hr = texture->WriteToSubresource(
			UINT(mipLevel),
			nullptr,               	 // 全領域へコピー
			img->pixels,             // 元データアドレス
			UINT(img->rowPitch),	 // 1ラインサイズ
			UINT(img->slicePitch));	 // 1枚サイズ
		assert(SUCCEEDED(hr));
	}
}

[[nodiscard]]
Microsoft::WRL::ComPtr<ID3D12Resource> UploadTextureData(ID3D12Resource* texture, const DirectX::ScratchImage& mipImages, ID3D12Device* device,
	ID3D12GraphicsCommandList* commandList)
{
	std::vector<D3D12_SUBRESOURCE_DATA> subresources;
	DirectX::PrepareUpload(device, mipImages.GetImages(), mipImages.GetImageCount(), mipImages.GetMetadata(), subresources);
	uint64_t intermediateSize = GetRequiredIntermediateSize(texture, 0, UINT(subresources.size()));
	ComPtr<ID3D12Resource> intermediateResource = CreateBufferResource(device, intermediateSize);

	UpdateSubresources(commandList, texture, intermediateResource.Get(), 0, 0, static_cast<UINT>(subresources.size()), subresources.data());

	// Textureへの転送後は利用できるよう、D3D12_RESOURCE_STATE_COPY_DESTからD3D12_RESOURCE_STATE_GENERIC_READへResourceStateを変更する
	D3D12_RESOURCE_BARRIER barrier{};
	barrier.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
	barrier.Flags = D3D12_RESOURCE_BARRIER_FLAG_NONE;
	barrier.Transition.pResource = texture;
	barrier.Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
	barrier.Transition.StateBefore = D3D12_RESOURCE_STATE_COPY_DEST;
	barrier.Transition.StateAfter = D3D12_RESOURCE_STATE_GENERIC_READ;
	commandList->ResourceBarrier(1, &barrier);
	return intermediateResource;
}

Microsoft::WRL::ComPtr<ID3D12Resource> CreateDepthStencilTextureResource(ID3D12Device* device, int32_t width, int32_t height)
{
	// 生成するResourceの設定
	D3D12_RESOURCE_DESC resourceDesc{};
	resourceDesc.Width = width;   // Textureの幅
	resourceDesc.Height = height; // Textureの高さ
	resourceDesc.MipLevels = 1;   // mipmapの数
	resourceDesc.DepthOrArraySize = 1; // 奥行き　or 配列Textureの配列数
	resourceDesc.Format = DXGI_FORMAT_D24_UNORM_S8_UINT; // DepthStencilとして利用可能なフォーマット
	resourceDesc.SampleDesc.Count = 1; // サンプリングカウント。1固定
	resourceDesc.Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE2D; // 2次元
	resourceDesc.Flags = D3D12_RESOURCE_FLAG_ALLOW_DEPTH_STENCIL; // DepthStencilとして利用するためのフラグ

	// 利用するHeapの設定
	D3D12_HEAP_PROPERTIES heapProperties{};
	heapProperties.Type = D3D12_HEAP_TYPE_DEFAULT;

	// 深度値のクリア設定
	D3D12_CLEAR_VALUE depthClearValue{};
	depthClearValue.DepthStencil.Depth = 1.0f; // 1.0f(最大値)でクリア
	depthClearValue.Format = DXGI_FORMAT_D24_UNORM_S8_UINT; // フォーマット。Resourceと合わせる

	// Resourceを生成する
	ComPtr<ID3D12Resource> resource = nullptr;
	HRESULT hr = device->CreateCommittedResource(
		&heapProperties,                            // Heapの設定
		D3D12_HEAP_FLAG_NONE,                       // Heapの特殊な設定。
		&resourceDesc,                              // Resourceの設定
		D3D12_RESOURCE_STATE_DEPTH_WRITE,           // 初回のResourceState。
		&depthClearValue,                           // Clear最適地。
		IID_PPV_ARGS(&resource));                   // 作成するResourceポインタへのポインタ
	assert(SUCCEEDED(hr));
	return resource;
}

D3D12_CPU_DESCRIPTOR_HANDLE GetCPUDescriptorHandle(ID3D12DescriptorHeap* descriptorHeap, uint32_t descriptorSize, uint32_t index)
{
	D3D12_CPU_DESCRIPTOR_HANDLE handleCPU = descriptorHeap->GetCPUDescriptorHandleForHeapStart();
	handleCPU.ptr += (descriptorSize * index);
	return handleCPU;
}

D3D12_GPU_DESCRIPTOR_HANDLE GetGPUDescriptorHandle(ID3D12DescriptorHeap* descriptorHeap, uint32_t descriptorSize, uint32_t index)
{
	D3D12_GPU_DESCRIPTOR_HANDLE handleGPU = descriptorHeap->GetGPUDescriptorHandleForHeapStart();
	handleGPU.ptr += (descriptorSize * index);
	return handleGPU;
}

Node ReadNode(const aiNode* node)
{
	if (node == nullptr) {
		throw std::runtime_error("Cannot read a null model node.");
	}
	Node result;
	aiMatrix4x4 localMatrix = node->mTransformation;
	localMatrix.Transpose(); // Assimpの列ベクトル用行列から、エンジンの行ベクトル用行列に変換する。
	for (uint32_t row = 0; row < 4; ++row) {
		for (uint32_t column = 0; column < 4; ++column) {
			// 頂点と同じX反転を行列にも適用する（S * M * S、S = diag(-1, 1, 1, 1)）。
			const float rowSign = row == 0 ? -1.0f : 1.0f;
			const float columnSign = column == 0 ? -1.0f : 1.0f;
			result.localMatrix.m[row][column] = localMatrix[row][column] * rowSign * columnSign;
		}
	}
	result.name = node->mName.C_Str();
	result.children.reserve(node->mNumChildren);
	for (uint32_t childIndex = 0; childIndex < node->mNumChildren; ++childIndex) {
		result.children.push_back(ReadNode(node->mChildren[childIndex]));
	}
	return result;
}
ModelData LoadModelFile(const std::string& directoryPath, const std::string& filename)
{
	const std::filesystem::path filePath = std::filesystem::path(directoryPath) / filename;
	Assimp::Importer importer;
	// UVと頂点の回り順を反転し、四角形などのポリゴンは三角形に分割する。
	// MakeLeftHandedは使わず、座標系の変換は下でX成分を反転して行う。
	const aiScene* scene = importer.ReadFile(filePath.string(),
		aiProcess_FlipWindingOrder | aiProcess_FlipUVs | aiProcess_Triangulate);
	if (scene == nullptr || !scene->HasMeshes() || scene->mRootNode == nullptr) {
		throw std::runtime_error("Failed to load model '" + filePath.string() + "': " + importer.GetErrorString());
	}

	ModelData modelData;
	// Node階層を保持する。描画への適用は資料の段階に合わせてRootNodeのみ行う。
	modelData.rootNode = ReadNode(scene->mRootNode);
	for (uint32_t meshIndex = 0; meshIndex < scene->mNumMeshes; ++meshIndex) {
		const aiMesh* mesh = scene->mMeshes[meshIndex];
		// 今回は法線・UVのあるモデルのみ対応する。Releaseでも検証する。
		if (!mesh->HasNormals() || !mesh->HasTextureCoords(0)) {
			throw std::runtime_error("Model requires normals and texture coordinates: " + filePath.string());
		}

		for (uint32_t faceIndex = 0; faceIndex < mesh->mNumFaces; ++faceIndex) {
			const aiFace& face = mesh->mFaces[faceIndex];
			if (face.mNumIndices != 3) {
				throw std::runtime_error("Only triangle faces are supported: " + filePath.string());
			}

			// Faceのインデックスから各要素を取り出し、従来のDrawInstanced用に展開する。
			for (uint32_t element = 0; element < face.mNumIndices; ++element) {
				const uint32_t vertexIndex = face.mIndices[element];
				const aiVector3D& position = mesh->mVertices[vertexIndex];
				const aiVector3D& normal = mesh->mNormals[vertexIndex];
				const aiVector3D& texcoord = mesh->mTextureCoords[0][vertexIndex];
				VertexData vertex{};
				vertex.position = { -position.x, position.y, position.z, 1.0f };
				vertex.normal = { -normal.x, normal.y, normal.z };
				vertex.texcoord = { texcoord.x, texcoord.y };
				modelData.vertices.push_back(vertex);
			}
		}
	}

	// 現在のModelDataはマテリアル1つ分。資料と同様、最後に見つかったテクスチャを使用する。
	for (uint32_t materialIndex = 0; materialIndex < scene->mNumMaterials; ++materialIndex) {
		const aiMaterial* material = scene->mMaterials[materialIndex];
		// glTFのBaseColorを優先し、OBJなどでは従来のDiffuseを使う。
		const aiTextureType textureType = material->GetTextureCount(aiTextureType_BASE_COLOR) != 0
			? aiTextureType_BASE_COLOR : aiTextureType_DIFFUSE;
		if (material->GetTextureCount(textureType) != 0) {
			aiString textureFilePath;
			if (material->GetTexture(textureType, 0, &textureFilePath) == AI_SUCCESS) {
				std::filesystem::path texturePath(textureFilePath.C_Str());
				if (texturePath.is_relative()) {
					texturePath = filePath.parent_path() / texturePath;
				}
				modelData.material.textureFilePath = texturePath.lexically_normal().generic_string();
				int doubleSided = 0;
				material->Get(AI_MATKEY_TWOSIDED, doubleSided);
				modelData.material.doubleSided = doubleSided != 0;
			}
		}
	}
	return modelData;
}

Microsoft::WRL::ComPtr<ID3D12Resource>
CreateTextureResource(const Microsoft::WRL::ComPtr<ID3D12Device>& device, const DirectX::TexMetadata& metadata);

std::random_device seedGenerator;
std::mt19937 randomEngine(seedGenerator());


Particle MakeNewParticle(std::mt19937& randomEngine, const Vector3& translate)
{
	std::uniform_real_distribution<float> distribution(-1.0f, 1.0f);
	std::uniform_real_distribution<float> distColor(0.0f, 1.0f);
	std::uniform_real_distribution<float> distTime(1.0f, 3.0f);

	Particle particle;
	particle.transform.scale = { 1.0f,1.0f,1.0f };
	particle.transform.rotate = { 0.0f,0.0f,0.0f };
	// 発生位置(エミッタの位置)からランダムに少しずらす
	Vector3 randomTranslate{ distribution(randomEngine),distribution(randomEngine),distribution(randomEngine) };
	particle.transform.translate = Vector3::Add(translate, randomTranslate);
	particle.velocity = { distribution(randomEngine),distribution(randomEngine),distribution(randomEngine) };
	particle.color = { distColor(randomEngine),distColor(randomEngine),distColor(randomEngine),1.0f };
	particle.lifeTime = distTime(randomEngine);
	particle.currentTime = 0.0f;
	return particle;
}

// Emitterの設定どおりにParticleを発生させる
std::list<Particle> Emit(const Emitter& emitter, std::mt19937& randomEngine)
{
	std::list<Particle> particles;
	for (uint32_t count = 0; count < emitter.count; ++count)
	{
		particles.push_back(MakeNewParticle(randomEngine, emitter.transform.translate));
	}
	return particles;
}

void EmitClickBurst(std::vector<ClickParticle>& particles, ClickPattern pattern, const POINT& origin,
	std::mt19937& randomEngine)
{
	constexpr float pi = std::numbers::pi_v<float>;
	const Vector2 center{ static_cast<float>(origin.x), static_cast<float>(origin.y) };
	const size_t freeSlots = kMaxClickParticles - particles.size();
	if (freeSlots < kClickBurstSize)
	{
		particles.erase(particles.begin(), particles.begin() + (kClickBurstSize - freeSlots));
	}

	// クリックの瞬間が分かるよう、模様の中心を短く光らせる。
	particles.push_back({ center, { 0.0f, 0.0f }, { 0.8f, 0.95f, 1.0f, 1.0f }, 18.0f, 0.22f, 0.0f });
	std::uniform_real_distribution<float> randomUnit(0.0f, 1.0f);
	for (uint32_t i = 0; i < kClickPatternPoints; ++i)
	{
		const float progress = static_cast<float>(i) / kClickPatternPoints;
		const float angle = 2.0f * pi * progress;
		const Vector2 direction{ std::cos(angle), std::sin(angle) };
		Vector2 offset{ 0.0f, 0.0f };
		Vector2 velocity{ 0.0f, 0.0f };
		Vector4 color{};
		float radius = 5.0f;
		float lifeTime = 0.9f;

		switch (pattern)
		{
		case kClickPatternFirework:
		{
			const float speed = 65.0f + 155.0f * randomUnit(randomEngine);
			velocity = { direction.x * speed, direction.y * speed };
			color = i % 3 == 0 ? Vector4{ 0.35f, 0.55f, 1.0f, 1.0f } : Vector4{ 1.0f, 0.55f, 0.10f, 1.0f };
			radius = 3.0f + 5.0f * randomUnit(randomEngine);
			lifeTime = 0.45f + 0.55f * randomUnit(randomEngine);
			break;
		}
		case kClickPatternShockwave:
			offset = { direction.x * 10.0f, direction.y * 10.0f };
			velocity = { direction.x * 145.0f, direction.y * 145.0f };
			color = { 0.1f, 0.85f, 1.0f, 1.0f };
			radius = 7.0f;
			lifeTime = 0.7f;
			break;
		case kClickPatternStar:
		{
			// 外側と内側の頂点を交互に結んで五芒星の輪郭を作る。
			constexpr uint32_t pointsPerEdge = kClickPatternPoints / 10;
			const uint32_t edge = i / pointsPerEdge;
			const float t = static_cast<float>(i % pointsPerEdge) / pointsPerEdge;
			const float start = static_cast<float>(edge) * pi / 5.0f - pi / 2.0f;
			const float end = start + pi / 5.0f;
			const float startRadius = edge % 2 == 0 ? 50.0f : 23.0f;
			const float endRadius = edge % 2 == 0 ? 23.0f : 50.0f;
			offset = {
				std::lerp(std::cos(start) * startRadius, std::cos(end) * endRadius, t),
				std::lerp(std::sin(start) * startRadius, std::sin(end) * endRadius, t),
			};
			velocity = { offset.x * 0.7f, offset.y * 0.7f };
			color = { 1.0f, 0.85f, 0.22f, 1.0f };
			break;
		}
		case kClickPatternHeart:
		{
			const float x = direction.y;
			const float y = 13.0f * direction.x - 5.0f * std::cos(2.0f * angle)
				- 2.0f * std::cos(3.0f * angle) - std::cos(4.0f * angle);
			offset = { 3.0f * 16.0f * x * x * x, -3.0f * (y + 2.5f) };
			velocity = { offset.x * 0.5f, offset.y * 0.5f };
			color = { 1.0f, 0.12f + 0.4f * progress, 0.48f, 1.0f };
			break;
		}
		case kClickPatternSpiral:
		{
			const float armProgress = static_cast<float>(i / 2) / (kClickPatternPoints / 2 - 1);
			const float turn = 2.4f * pi * armProgress + pi * static_cast<float>(i % 2);
			const float distance = 7.0f + 54.0f * armProgress;
			offset = { std::cos(turn) * distance, std::sin(turn) * distance };
			velocity = { offset.x * 0.65f - offset.y, offset.y * 0.65f + offset.x };
			color = i % 2 == 0 ? Vector4{ 0.15f, 0.85f, 1.0f, 1.0f } : Vector4{ 0.7f, 0.2f, 1.0f, 1.0f };
			break;
		}
		default:
			assert(false);
			return;
		}
		particles.push_back({ { center.x + offset.x, center.y + offset.y }, velocity, color, radius, lifeTime, 0.0f });
	}
}

// ---------------------------------------------
// トリガー処理
// ---------------------------------------------

// キーを押した状態か
bool PushKey(uint8_t keyNumber)
{
	return key[keyNumber] != 0;
}

// キーを離した状態か
bool ReleaseKey(uint8_t keyNumber)
{
	return key[keyNumber] == 0;
}

// キーを押した瞬間か
bool TriggerKey(uint8_t keyNumber)
{
	return key[keyNumber] != 0 && keyPre[keyNumber] == 0;
}

// キーを離した瞬間か
bool ReleaseTriggerKey(uint8_t keyNumber)
{
	return key[keyNumber] == 0 && keyPre[keyNumber] != 0;
}


// Windowsアプリでのエントリーポイント(main関数)
int WINAPI WinMain(_In_ HINSTANCE hInstance, _In_opt_ HINSTANCE hPrevInstance, _In_ LPSTR lpCmdLine, _In_ int nCmdShow)
{
	struct D3DResourceLeakChecker
	{
		~D3DResourceLeakChecker()
		{
			// リソースリークチェック
			Microsoft::WRL::ComPtr<IDXGIDebug1> debug;
			if (SUCCEEDED(DXGIGetDebugInterface1(0, IID_PPV_ARGS(&debug))))
			{
				debug->ReportLiveObjects(DXGI_DEBUG_ALL, DXGI_DEBUG_RLO_ALL);
				debug->ReportLiveObjects(DXGI_DEBUG_APP, DXGI_DEBUG_RLO_ALL);
				debug->ReportLiveObjects(DXGI_DEBUG_D3D12, DXGI_DEBUG_RLO_ALL);
			}
		}
	};

	struct ComApartment
	{
		const HRESULT result = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
		~ComApartment()
		{
			if (SUCCEEDED(result)) { CoUninitialize(); }
		}
	} comApartment;
	if (FAILED(comApartment.result)) { return 1; }

	D3DResourceLeakChecker leakCheck;
	Microsoft::WRL::ComPtr<ID3D12Device> device;

	ComPtr<IXAudio2> xAudio2;
	std::unique_ptr<IXAudio2MasteringVoice, AudioVoiceDeleter> masterVoice;

	Sound sound1;


#ifdef _DEBUG
	ComPtr<ID3D12Debug1> debugController = nullptr;
	if (SUCCEEDED(D3D12GetDebugInterface(IID_PPV_ARGS(&debugController))))
	{
		// デバックレイヤーを有効化する
		debugController->EnableDebugLayer();

		// さらにGPU側でもチェックを行うようにする
		debugController->SetEnableGPUBasedValidation(TRUE);
	}
#endif

	// 誰も補足しなかった場合に(Unhandled), 補足する関数を登録
	SetUnhandledExceptionFilter(ExportDump);

	// ログのディレクトリを用意
	std::filesystem::create_directory("logs");

	// 現在時刻を取得
	std::chrono::system_clock::time_point now = std::chrono::system_clock::now();

	// ログファイルの名前にコンマ何秒は要らないので、削って秒にする
	std::chrono::time_point<std::chrono::system_clock, std::chrono::seconds>
		nowSeconds = std::chrono::time_point_cast<std::chrono::seconds>(now);

	// 日本時間（PCの設定時間）に変換
	std::chrono::zoned_time localTime{ std::chrono::current_zone(),nowSeconds };

	// formatを使って年月日_時分秒の文字列に変換
	std::string dateString = std::format("{:%Y%m%d_%H%M%S}", localTime);

	// 時刻を使ってファイル名を決定
	std::string logFilePath = std::format("logs/") + dateString + ".log";

	// ファイルを作って書き込み準備
	std::ofstream logStream(logFilePath);

	// ウィンドウの生成
	auto winApp = std::make_unique<WinApp>();
	winApp->Initialize();
	HWND hwnd = winApp->GetHwnd();

	const int32_t kClientWidth = WinApp::kClientWidth;
	const int32_t kClientHeight = WinApp::kClientHeight;

	Log(logStream, std::format("Application Started. Window Size: {}x{}", kClientWidth, kClientHeight));

	// DXGIファクトリーの生成
	Microsoft::WRL::ComPtr<IDXGIFactory7> dxgiFactory = nullptr;

	// 関数が成功したかどうかをSUCCEEDEDマクロで判定できる
	HRESULT hr = CreateDXGIFactory(IID_PPV_ARGS(&dxgiFactory));

	// 初期化の根本的な部分でエラーが出た場合はプログラムが間違っているか、どうにもできない場合が多いのでassertにしておく
	assert(SUCCEEDED(hr));

	// 使用するアダプター用の変数。最初にnullptrを入れておく
	Microsoft::WRL::ComPtr<IDXGIAdapter4> useAdapter = nullptr;

	// 良い順にアダプターを頼む
	for (UINT i = 0; dxgiFactory->EnumAdapterByGpuPreference(i,
		DXGI_GPU_PREFERENCE_HIGH_PERFORMANCE, IID_PPV_ARGS(&useAdapter)) !=
		DXGI_ERROR_NOT_FOUND; i++)
	{

		// アダプターの情報を取得する
		DXGI_ADAPTER_DESC3 adapterDesc{};
		hr = useAdapter->GetDesc3(&adapterDesc);

		// 取得できないのは一大事
		assert(SUCCEEDED(hr));

		// ソフトウェアアダプタでなければ採用！
		if (!(adapterDesc.Flags & DXGI_ADAPTER_FLAG3_SOFTWARE))
		{
			std::wstring wmsg = std::format(L"Use Adapter:{}\n", adapterDesc.Description);
			Log(logStream, ConvertString(wmsg));
			break;
		}
		useAdapter = nullptr;
	}

	// 適切なアダプターが見つからなかったので起動できない
	assert(useAdapter != nullptr);


	// 機能レベルとログ出力用の文字列
	D3D_FEATURE_LEVEL featureLevels[] =
	{
		D3D_FEATURE_LEVEL_12_2, D3D_FEATURE_LEVEL_12_1, D3D_FEATURE_LEVEL_12_0
	};
	const char* featureLevelStrings[] =
	{
		"12.2", "12.1", "12.0"
	};

	// 高い順に生成できるか試していく
	for (size_t i = 0; i < _countof(featureLevels); ++i)
	{
		hr = D3D12CreateDevice(useAdapter.Get(), featureLevels[i], IID_PPV_ARGS(&device));

		if (SUCCEEDED(hr))
		{
			std::string msg = std::format("Feature Level: {}\n", featureLevelStrings[i]);
			Log(logStream, msg);
			break;
		}
	}

	assert(device != nullptr);
	Log(logStream, "Complete create D3D12Device!!!\n");

#ifdef _DEBUG
	ComPtr<ID3D12InfoQueue> infoQueue = nullptr;
	if (SUCCEEDED(device->QueryInterface(IID_PPV_ARGS(&infoQueue))))
	{
		// ヤバイエラー時に止まる
		infoQueue->SetBreakOnSeverity(D3D12_MESSAGE_SEVERITY_CORRUPTION, true);

		// エラー時に止まる
		infoQueue->SetBreakOnSeverity(D3D12_MESSAGE_SEVERITY_ERROR, true);

		// 警告時に止まる
		infoQueue->SetBreakOnSeverity(D3D12_MESSAGE_SEVERITY_WARNING, true);

		// 抑制するメッセージのID
		D3D12_MESSAGE_ID denyIds[] =
		{
			D3D12_MESSAGE_ID_RESOURCE_BARRIER_MISMATCHING_COMMAND_LIST_TYPE
		};

		// 抑制するレベル
		D3D12_MESSAGE_SEVERITY severities[] = { D3D12_MESSAGE_SEVERITY_INFO };
		D3D12_INFO_QUEUE_FILTER filter{};
		filter.DenyList.NumIDs = _countof(denyIds);
		filter.DenyList.pIDList = denyIds;
		filter.DenyList.NumSeverities = _countof(severities);
		filter.DenyList.pSeverityList = severities;

		// 指定したメッセージの表示を抑制する
		infoQueue->PushStorageFilter(&filter);
	}
#endif

	// DescriptorSizeを取得しておく
	const uint32_t descriptorSizeSRV = device->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV);
	const uint32_t descriptorSizeRTV = device->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_RTV);
	const uint32_t descriptorSizeDSV = device->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_DSV);

	// コマンドキューを生成する
	ComPtr<ID3D12CommandQueue> commandQueue = nullptr;
	D3D12_COMMAND_QUEUE_DESC commandQueueDesc{};
	hr = device->CreateCommandQueue(&commandQueueDesc, IID_PPV_ARGS(&commandQueue));

	// コマンドキューの生成が上手くいかなかったので起動できない
	assert(SUCCEEDED(hr));

	// コマンドアロケータを生成する
	ComPtr<ID3D12CommandAllocator> commandAllocator = nullptr;
	hr = device->CreateCommandAllocator(D3D12_COMMAND_LIST_TYPE_DIRECT, IID_PPV_ARGS(&commandAllocator));

	// コマンドアロケータの生成が上手くいかなかったので起動できない
	assert(SUCCEEDED(hr));

	// コマンドリストを生成する
	ComPtr<ID3D12GraphicsCommandList> commandList = nullptr;
	hr = device->CreateCommandList(0, D3D12_COMMAND_LIST_TYPE_DIRECT, commandAllocator.Get(), nullptr, IID_PPV_ARGS(&commandList));

	// コマンドリストの生成が上手くいかなかったので起動できない
	assert(SUCCEEDED(hr));

	// スワップチェーンを生成する
	ComPtr<IDXGISwapChain4> swapChain = nullptr;
	DXGI_SWAP_CHAIN_DESC1 swapChainDesc{};
	swapChainDesc.Width = kClientWidth;      // 画面の幅、ウィンドウのクライアント領域を同じものにしておく
	swapChainDesc.Height = kClientHeight;    // 画面の高さ、ウィンドウのクライアント領域を同じものにしておく
	swapChainDesc.Format = DXGI_FORMAT_R8G8B8A8_UNORM; // 色の形式
	swapChainDesc.SampleDesc.Count = 1;  // マルチサンプルしない
	swapChainDesc.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;  // 描画のターゲットとして利用する
	swapChainDesc.BufferCount = 2;  // ダブルバッファ
	swapChainDesc.SwapEffect = DXGI_SWAP_EFFECT_FLIP_DISCARD;  //  モニターにうつしたら、中身を破棄

	// コマンドキュー、ウィンドウハンドル、設定を渡して設定する
	hr = dxgiFactory->CreateSwapChainForHwnd(commandQueue.Get(), hwnd, &swapChainDesc, nullptr, nullptr, reinterpret_cast<IDXGISwapChain1**>(swapChain.GetAddressOf()));

	// ディスクリプタヒープの生成
	// RTV用のヒープでディスクリプタの数は2。RTVはShader内で触るものではないので、ShaderVisibleはtrue
	ComPtr<ID3D12DescriptorHeap> rtvDescriptorHeap = CreateDescriptorHeap(device.Get(), D3D12_DESCRIPTOR_HEAP_TYPE_RTV, 2, false);

	// SRVはShader内で触るものなので、ShaderVisibleはtrue
	constexpr uint32_t srvDescriptorCount = 128;
	ComPtr<ID3D12DescriptorHeap> srvDescriptorHeap = CreateDescriptorHeap(device.Get(), D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV, srvDescriptorCount, true);


	// SwapChainからResourceを引っ張ってくる
	ComPtr<ID3D12Resource> swapChainResources[2] = { nullptr };
	hr = swapChain->GetBuffer(0, IID_PPV_ARGS(&swapChainResources[0]));

	// うまく取得できなければ起動できない
	assert(SUCCEEDED(hr));

	hr = swapChain->GetBuffer(1, IID_PPV_ARGS(&swapChainResources[1]));
	assert(SUCCEEDED(hr));


	// RTVの設定
	D3D12_RENDER_TARGET_VIEW_DESC rtvDesc{};
	rtvDesc.Format = DXGI_FORMAT_R8G8B8A8_UNORM_SRGB;
	rtvDesc.ViewDimension = D3D12_RTV_DIMENSION_TEXTURE2D;

	// ディスクリプタの戦闘を取得する
	D3D12_CPU_DESCRIPTOR_HANDLE rtvStartHandle = rtvDescriptorHeap->GetCPUDescriptorHandleForHeapStart();

	// RTVを2つ作るのでディスクリプタを2つ用意
	D3D12_CPU_DESCRIPTOR_HANDLE rtvHandles[2];

	// まず1つ目を作る。1つ目は最初のところに作る。作る場所をこちらで指定してあげる必要がある
	rtvHandles[0] = GetCPUDescriptorHandle(rtvDescriptorHeap.Get(), descriptorSizeRTV, 0);
	device->CreateRenderTargetView(swapChainResources[0].Get(), &rtvDesc, rtvHandles[0]);

	// 2つ目のディスクリプタハンドルを得る（自力で）
	rtvHandles[1] = GetCPUDescriptorHandle(rtvDescriptorHeap.Get(), descriptorSizeRTV, 1);

	// 2つ目を作る
	device->CreateRenderTargetView(swapChainResources[1].Get(), &rtvDesc, rtvHandles[1]);

	/////////////////////////////////////////////////////////////////
#ifdef USE_IMGUI
	// ImGuiの初期化
	IMGUI_CHECKVERSION();
	ImGui::CreateContext();
	ImGui::StyleColorsDark();
	ImGuiIO& io = ImGui::GetIO();
	io.Fonts->AddFontFromFileTTF("C:\\Windows\\Fonts\\meiryo.ttc", 16.0f, nullptr, io.Fonts->GetGlyphRangesJapanese());

	// シーンが使用する固定スロット (0～9) の後ろを ImGui に割り当てる。
	constexpr uint32_t firstImGuiSrvIndex = 10;
	std::vector<uint32_t> imguiDescriptorSlots;
	imguiDescriptorSlots.reserve(srvDescriptorCount - firstImGuiSrvIndex);
	for (uint32_t index = srvDescriptorCount; index > firstImGuiSrvIndex; --index)
	{
		imguiDescriptorSlots.push_back(index - 1);
	}

	ImGui_ImplDX12_InitInfo imguiInit{};
	imguiInit.Device = device.Get();
	imguiInit.CommandQueue = commandQueue.Get();
	imguiInit.NumFramesInFlight = swapChainDesc.BufferCount;
	imguiInit.RTVFormat = rtvDesc.Format;
	imguiInit.DSVFormat = DXGI_FORMAT_D24_UNORM_S8_UINT;
	imguiInit.SrvDescriptorHeap = srvDescriptorHeap.Get();
	imguiInit.UserData = &imguiDescriptorSlots;
	imguiInit.SrvDescriptorAllocFn = [](ImGui_ImplDX12_InitInfo* info,
		D3D12_CPU_DESCRIPTOR_HANDLE* cpu, D3D12_GPU_DESCRIPTOR_HANDLE* gpu)
	{
		auto& slots = *static_cast<std::vector<uint32_t>*>(info->UserData);
		if (slots.empty()) { std::terminate(); }
		const uint32_t index = slots.back();
		slots.pop_back();
		const uint32_t descriptorSize = info->Device->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV);
		*cpu = GetCPUDescriptorHandle(info->SrvDescriptorHeap, descriptorSize, index);
		*gpu = GetGPUDescriptorHandle(info->SrvDescriptorHeap, descriptorSize, index);
	};
	imguiInit.SrvDescriptorFreeFn = [](ImGui_ImplDX12_InitInfo* info,
		D3D12_CPU_DESCRIPTOR_HANDLE cpu, D3D12_GPU_DESCRIPTOR_HANDLE)
	{
		auto& slots = *static_cast<std::vector<uint32_t>*>(info->UserData);
		const uint32_t descriptorSize = info->Device->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV);
		const SIZE_T offset = cpu.ptr - info->SrvDescriptorHeap->GetCPUDescriptorHandleForHeapStart().ptr;
		slots.push_back(static_cast<uint32_t>(offset / descriptorSize));
	};
	const bool imguiWin32Initialized = ImGui_ImplWin32_Init(hwnd);
	if (!imguiWin32Initialized || !ImGui_ImplDX12_Init(&imguiInit))
	{
		Log(logStream, "Failed to initialize the CG3 ImGui backends.");
		if (imguiWin32Initialized) { ImGui_ImplWin32_Shutdown(); }
		ImGui::DestroyContext();
		winApp->Finalize();
		return 1;
	}
#endif
	/////////////////////////////////////////////////////////////////

	// 初期値0でFenceを作る
	ComPtr<ID3D12Fence> fence = nullptr;
	uint64_t fenceValue = 0;
	hr = device->CreateFence(fenceValue, D3D12_FENCE_FLAG_NONE, IID_PPV_ARGS(&fence));
	assert(SUCCEEDED(hr));

	// FenceのSignalを持つためのイベントを作成する
	HANDLE fenceEvent = CreateEvent(NULL, FALSE, FALSE, NULL);
	assert(fenceEvent != nullptr);

	// dxcCompilerを初期化
	IDxcUtils* dxcUtils = nullptr;
	IDxcCompiler3* dxcCompiler = nullptr;
	hr = DxcCreateInstance(CLSID_DxcUtils, IID_PPV_ARGS(&dxcUtils));
	assert(SUCCEEDED(hr));
	hr = DxcCreateInstance(CLSID_DxcCompiler, IID_PPV_ARGS(&dxcCompiler));
	assert(SUCCEEDED(hr));

	// 現時点でincludeはしないが、includeに対応するための設定を行っていく
	IDxcIncludeHandler* includeHandler = nullptr;
	hr = dxcUtils->CreateDefaultIncludeHandler(&includeHandler);
	assert(SUCCEEDED(hr));


	D3D12_DESCRIPTOR_RANGE descriptorRange[1] = {};
	descriptorRange[0].BaseShaderRegister = 0;
	descriptorRange[0].NumDescriptors = 1;
	descriptorRange[0].RangeType = D3D12_DESCRIPTOR_RANGE_TYPE_SRV;
	descriptorRange[0].OffsetInDescriptorsFromTableStart = D3D12_DESCRIPTOR_RANGE_OFFSET_APPEND;


	// RootParameterの設定
	D3D12_ROOT_PARAMETER rootParameters[7] = {};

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
	D3D12_STATIC_SAMPLER_DESC staticSamplers[1] = {};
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
	if (FAILED(hr))
	{
		Log(logStream, reinterpret_cast<char*>(errorBlob->GetBufferPointer()));
		assert(false);
	}
	// バイナリを元に生成
	ComPtr<ID3D12RootSignature> rootSignature = nullptr;
	hr = device->CreateRootSignature(0,
		signatureBlob->GetBufferPointer(), signatureBlob->GetBufferSize(),
		IID_PPV_ARGS(&rootSignature));
	assert(SUCCEEDED(hr));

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
	Microsoft::WRL::ComPtr<IDxcBlob> vertexShaderBlob = CompileShader(L"Object3d.VS.hlsl",
		L"vs_6_0", dxcUtils, dxcCompiler, includeHandler);
	assert(vertexShaderBlob != nullptr);

	Microsoft::WRL::ComPtr<IDxcBlob> pixelShaderBlob = CompileShader(L"Object3d.PS.hlsl",
		L"ps_6_0", dxcUtils, dxcCompiler, includeHandler);
	assert(pixelShaderBlob != nullptr);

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
	graphicsPipelineStateDesc.pRootSignature = rootSignature.Get(); // RootSignature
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
	ComPtr<ID3D12PipelineState> graphicsPipelineStates[kCountOfBlendMode];
	ComPtr<ID3D12PipelineState> doubleSidedGraphicsPipelineStates[kCountOfBlendMode];
	for (int i = 0; i < kCountOfBlendMode; ++i)
	{
		graphicsPipelineStateDesc.BlendState = CreateBlendDesc(static_cast<BlendMode>(i));
		hr = device->CreateGraphicsPipelineState(&graphicsPipelineStateDesc,
			IID_PPV_ARGS(&graphicsPipelineStates[i]));
		assert(SUCCEEDED(hr));
		D3D12_GRAPHICS_PIPELINE_STATE_DESC doubleSidedDesc = graphicsPipelineStateDesc;
		doubleSidedDesc.RasterizerState.CullMode = D3D12_CULL_MODE_NONE;
		hr = device->CreateGraphicsPipelineState(&doubleSidedDesc,
			IID_PPV_ARGS(&doubleSidedGraphicsPipelineStates[i]));
		assert(SUCCEEDED(hr));
	}

	// モデル類は通常の不透明描画、Particleは加算ブレンドで描画する
	int currentBlendMode = kBlendModeNone;
	int currentParticleBlendMode = kBlendModeAdd;

	////////////////////////////// Particle用 ////////////////////////////
	// Instancing用のStructuredBuffer(SRV)をVertexShaderのt0で使うためのDescriptorRange
	D3D12_DESCRIPTOR_RANGE descriptorRangeForInstancing[1] = {};
	descriptorRangeForInstancing[0].BaseShaderRegister = 0;   // 0から始まる
	descriptorRangeForInstancing[0].NumDescriptors = 1;       // 数は1つ
	descriptorRangeForInstancing[0].RangeType = D3D12_DESCRIPTOR_RANGE_TYPE_SRV; // SRVを使う
	descriptorRangeForInstancing[0].OffsetInDescriptorsFromTableStart = D3D12_DESCRIPTOR_RANGE_OFFSET_APPEND;

	// Particle用のRootParameter（Object3d用とは別に作って管理する）
	D3D12_ROOT_PARAMETER particleRootParameters[3] = {};

	// [0] Material CBV  PixelShaderで利用
	particleRootParameters[0].ParameterType = D3D12_ROOT_PARAMETER_TYPE_CBV;
	particleRootParameters[0].ShaderVisibility = D3D12_SHADER_VISIBILITY_PIXEL;
	particleRootParameters[0].Descriptor.ShaderRegister = 0;

	// [1] Instancing用StructuredBuffer  DescriptorTable  VertexShaderで利用
	particleRootParameters[1].ParameterType = D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
	particleRootParameters[1].ShaderVisibility = D3D12_SHADER_VISIBILITY_VERTEX;
	particleRootParameters[1].DescriptorTable.pDescriptorRanges = descriptorRangeForInstancing;
	particleRootParameters[1].DescriptorTable.NumDescriptorRanges = _countof(descriptorRangeForInstancing);

	// [2] Texture  DescriptorTable  PixelShaderで利用
	particleRootParameters[2].ParameterType = D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
	particleRootParameters[2].ShaderVisibility = D3D12_SHADER_VISIBILITY_PIXEL;
	particleRootParameters[2].DescriptorTable.pDescriptorRanges = descriptorRange;
	particleRootParameters[2].DescriptorTable.NumDescriptorRanges = _countof(descriptorRange);

	D3D12_ROOT_SIGNATURE_DESC particleRootSignatureDesc{};
	particleRootSignatureDesc.Flags = D3D12_ROOT_SIGNATURE_FLAG_ALLOW_INPUT_ASSEMBLER_INPUT_LAYOUT;
	particleRootSignatureDesc.pParameters = particleRootParameters;
	particleRootSignatureDesc.NumParameters = _countof(particleRootParameters);
	particleRootSignatureDesc.pStaticSamplers = staticSamplers;
	particleRootSignatureDesc.NumStaticSamplers = _countof(staticSamplers);

	Microsoft::WRL::ComPtr<ID3DBlob> particleSignatureBlob = nullptr;
	Microsoft::WRL::ComPtr<ID3DBlob> particleErrorBlob = nullptr;
	hr = D3D12SerializeRootSignature(&particleRootSignatureDesc,
		D3D_ROOT_SIGNATURE_VERSION_1, &particleSignatureBlob, &particleErrorBlob);
	if (FAILED(hr))
	{
		Log(logStream, reinterpret_cast<char*>(particleErrorBlob->GetBufferPointer()));
		assert(false);
	}
	ComPtr<ID3D12RootSignature> particleRootSignature = nullptr;
	hr = device->CreateRootSignature(0,
		particleSignatureBlob->GetBufferPointer(), particleSignatureBlob->GetBufferSize(),
		IID_PPV_ARGS(&particleRootSignature));
	assert(SUCCEEDED(hr));

	// Particle用のShaderをコンパイルする
	Microsoft::WRL::ComPtr<IDxcBlob> particleVertexShaderBlob = CompileShader(L"Particle.VS.hlsl",
		L"vs_6_0", dxcUtils, dxcCompiler, includeHandler);
	assert(particleVertexShaderBlob != nullptr);

	Microsoft::WRL::ComPtr<IDxcBlob> particlePixelShaderBlob = CompileShader(L"Particle.PS.hlsl",
		L"ps_6_0", dxcUtils, dxcCompiler, includeHandler);
	assert(particlePixelShaderBlob != nullptr);

	// Particle用のPSO（Object3d用の設定をコピーして、RootSignatureとShaderだけ差し替える）
	D3D12_GRAPHICS_PIPELINE_STATE_DESC particlePipelineStateDesc = graphicsPipelineStateDesc;
	// 平面のパーティクルは裏からも見えるようにする。
	particlePipelineStateDesc.RasterizerState.CullMode = D3D12_CULL_MODE_NONE;
	particlePipelineStateDesc.pRootSignature = particleRootSignature.Get();
	// Particleは深度を書き込まない（DepthTestはそのまま行うので、不透明なObjectとの前後関係は保たれる）
	particlePipelineStateDesc.DepthStencilState.DepthWriteMask = D3D12_DEPTH_WRITE_MASK_ZERO;
	particlePipelineStateDesc.VS = { particleVertexShaderBlob->GetBufferPointer(), particleVertexShaderBlob->GetBufferSize() };
	particlePipelineStateDesc.PS = { particlePixelShaderBlob->GetBufferPointer(), particlePixelShaderBlob->GetBufferSize() };

	ComPtr<ID3D12PipelineState> particlePipelineStates[kCountOfBlendMode];
	for (int i = 0; i < kCountOfBlendMode; ++i)
	{
		particlePipelineStateDesc.BlendState = CreateBlendDesc(static_cast<BlendMode>(i));
		hr = device->CreateGraphicsPipelineState(&particlePipelineStateDesc,
			IID_PPV_ARGS(&particlePipelineStates[i]));
		assert(SUCCEEDED(hr));
	}

	// クリック演出はシーンに重ねて加算描画する。
	D3D12_GRAPHICS_PIPELINE_STATE_DESC clickParticlePipelineStateDesc = particlePipelineStateDesc;
	clickParticlePipelineStateDesc.BlendState = CreateBlendDesc(kBlendModeAdd);
	clickParticlePipelineStateDesc.DepthStencilState.DepthEnable = FALSE;
	ComPtr<ID3D12PipelineState> clickParticlePipelineState;
	hr = device->CreateGraphicsPipelineState(&clickParticlePipelineStateDesc,
		IID_PPV_ARGS(&clickParticlePipelineState));
	assert(SUCCEEDED(hr));

	D3D12_GRAPHICS_PIPELINE_STATE_DESC instancedQuadPipelineStateDesc = clickParticlePipelineStateDesc;
	instancedQuadPipelineStateDesc.BlendState = CreateBlendDesc(kBlendModeNone);
	ComPtr<ID3D12PipelineState> instancedQuadPipelineState;
	hr = device->CreateGraphicsPipelineState(&instancedQuadPipelineStateDesc, IID_PPV_ARGS(&instancedQuadPipelineState));
	assert(SUCCEEDED(hr));

	const auto blackHoleVertexShader = CompileShader(L"BlackHole.VS.hlsl",
		L"vs_6_0", dxcUtils, dxcCompiler, includeHandler);
	const auto blackHolePixelShader = CompileShader(L"BlackHole.PS.hlsl",
		L"ps_6_0", dxcUtils, dxcCompiler, includeHandler);
	D3D12_GRAPHICS_PIPELINE_STATE_DESC blackHolePipelineStateDesc = clickParticlePipelineStateDesc;
	blackHolePipelineStateDesc.InputLayout.NumElements = 1; // POSITIONのみで模様を生成する。
	blackHolePipelineStateDesc.VS = { blackHoleVertexShader->GetBufferPointer(), blackHoleVertexShader->GetBufferSize() };
	blackHolePipelineStateDesc.PS = { blackHolePixelShader->GetBufferPointer(), blackHolePixelShader->GetBufferSize() };
	// 黒い中心で背景を覆いながら、光は加算できるようにする。
	blackHolePipelineStateDesc.BlendState = CreateBlendDesc(kBlendModeNormal);
	blackHolePipelineStateDesc.BlendState.RenderTarget[0].SrcBlend = D3D12_BLEND_ONE;
	blackHolePipelineStateDesc.BlendState.RenderTarget[0].DestBlendAlpha = D3D12_BLEND_INV_SRC_ALPHA;
	ComPtr<ID3D12PipelineState> blackHolePipelineState;
	hr = device->CreateGraphicsPipelineState(&blackHolePipelineStateDesc, IID_PPV_ARGS(&blackHolePipelineState));
	assert(SUCCEEDED(hr));

	////////////////////////////// モデル読み込み ////////////////////////////
	ModelData modelData = LoadModelFile("Resources", "plane.gltf");
	ModelData terrainData = LoadModelFile("Resources", "terrain.obj");
	//ModelData modelDataAxis = LoadModelFile("Resources", "axis.obj");

	// 頂点リソースを作る
	ComPtr<ID3D12Resource> vertexResourceModel = CreateBufferResource(device.Get(), sizeof(VertexData) * modelData.vertices.size());

	// 頂点バッファビューを作成する
	D3D12_VERTEX_BUFFER_VIEW vertexBufferViewModel{};
	vertexBufferViewModel.BufferLocation = vertexResourceModel->GetGPUVirtualAddress(); // リソースの先頭アドレスから使う
	vertexBufferViewModel.SizeInBytes = UINT(sizeof(VertexData) * modelData.vertices.size()); // 使用するリソースのサイズは頂点のサイズ
	vertexBufferViewModel.StrideInBytes = sizeof(VertexData);

	// 頂点リソースにデータを書き込む
	VertexData* vertexDataModel = nullptr;
	vertexResourceModel->Map(0, nullptr, reinterpret_cast<void**>(&vertexDataModel));
	std::memcpy(vertexDataModel, modelData.vertices.data(), sizeof(VertexData) * modelData.vertices.size()); // 頂点データをリソースにコピー

	ComPtr<ID3D12Resource> terrainVertexResource = CreateBufferResource(
		device.Get(), sizeof(VertexData) * terrainData.vertices.size());
	D3D12_VERTEX_BUFFER_VIEW terrainVertexBufferView{};
	terrainVertexBufferView.BufferLocation = terrainVertexResource->GetGPUVirtualAddress();
	terrainVertexBufferView.SizeInBytes = UINT(sizeof(VertexData) * terrainData.vertices.size());
	terrainVertexBufferView.StrideInBytes = sizeof(VertexData);
	VertexData* terrainVertexData = nullptr;
	hr = terrainVertexResource->Map(0, nullptr, reinterpret_cast<void**>(&terrainVertexData));
	assert(SUCCEEDED(hr));
	std::memcpy(terrainVertexData, terrainData.vertices.data(), sizeof(VertexData) * terrainData.vertices.size());


	/////////////////////////////////////////////////////////////////////////


	///////////////////// 頂点リソース用のヒープの設定

	const uint32_t kSubdivision = 32;
	const uint32_t kVertexCount = kSubdivision * kSubdivision * 6;

	ComPtr<ID3D12Resource> vertexResource = CreateBufferResource(device.Get(), sizeof(VertexData) * kVertexCount);

	// Sprite用の頂点リソースを作る
	ComPtr<ID3D12Resource> vertexResourceSprite = CreateBufferResource(device.Get(), sizeof(VertexData) * 6);

	// マテリアル用のリソースを作る。今回はcolor1つ分のサイズを用意する
	ComPtr<ID3D12Resource> materialResource = CreateBufferResource(device.Get(), sizeof(Material));

	// マテリアルにデータを書き込む
	Material* materialData = nullptr;

	// Sprite用のマテリアルリソースを作る
	ComPtr<ID3D12Resource> materialResourceSprite = CreateBufferResource(device.Get(), sizeof(Material));

	Material* materialDataSprite = nullptr;

	// 書き込むためのアドレスを取得
	hr = materialResourceSprite->Map(0, nullptr, reinterpret_cast<void**>(&materialDataSprite));
	assert(SUCCEEDED(hr));

	// 書き込むためのアドレスを取得
	hr = materialResource->Map(0, nullptr, reinterpret_cast<void**>(&materialData));
	assert(SUCCEEDED(hr));

	// WHITE
	materialData->color = Vector4{ 1.0f, 1.0f, 1.0f, 1.0f };
	materialData->enableLighting = 1;
	materialData->shininess = 40.0f;
	materialData->specularColor = { 0.25f, 0.25f, 0.25f };
	materialData->useBlinnPhong = 1;

	materialDataSprite->color = Vector4{ 1.0f, 1.0f, 1.0f, 1.0f };

	// ImGuiでの初期化
	float colorArray[4] = { 1.0f, 1.0f, 1.0f, 1.0f };

	// WVP用のリソースを作る。Matrix4x4 1つ分のサイズを用意する
	ComPtr<ID3D12Resource> wvpResource = CreateBufferResource(device.Get(), sizeof(TransformationMatrix));
	ComPtr<ID3D12Resource> modelWvpResource = CreateBufferResource(device.Get(), sizeof(TransformationMatrix));
	ComPtr<ID3D12Resource> terrainWvpResource = CreateBufferResource(device.Get(), sizeof(TransformationMatrix));

	// データを書き込む
	Matrix4x4* wvpData = nullptr;

	TransformationMatrix* transformationMatrixData = nullptr;

	// 書き込むためのアドレスを取得

	wvpResource->Map(0, nullptr, reinterpret_cast<void**>(&transformationMatrixData));
	TransformationMatrix* modelTransformationData = nullptr;
	hr = modelWvpResource->Map(0, nullptr, reinterpret_cast<void**>(&modelTransformationData));
	assert(SUCCEEDED(hr));
	TransformationMatrix* terrainTransformationData = nullptr;
	hr = terrainWvpResource->Map(0, nullptr, reinterpret_cast<void**>(&terrainTransformationData));
	assert(SUCCEEDED(hr));

	// 単位行列を書き込んでおく
	transformationMatrixData->WVP = MakeIdentity4x4();
	transformationMatrixData->World = MakeIdentity4x4();
	transformationMatrixData->WorldInverseTranspose = MakeIdentity4x4();
	*modelTransformationData = *transformationMatrixData;
	terrainTransformationData->WVP = MakeIdentity4x4();
	terrainTransformationData->World = MakeIdentity4x4();
	terrainTransformationData->WorldInverseTranspose = MakeIdentity4x4();

	FKEngine::Particle transformSprite{ {1.0f,1.0f,1.0f},{0.0f,0.0f,0.0f},{0.0f,0.0f,0.0f} };

	// Sprite用のtransformationMatrix用のリソースを作る。Matrix4x4 1つ分のサイズを用意する
	ComPtr<ID3D12Resource> transformationMatrixResourceSprite = CreateBufferResource(device.Get(), sizeof(TransformationMatrix));

	// データを書き込む
	Matrix4x4* transformationMatrixDataSprite = nullptr;

	// 書き込むためのアドレスを取得
	transformationMatrixResourceSprite->Map(0, nullptr, reinterpret_cast<void**>(&transformationMatrixDataSprite));

	// 単位行列を書き込んでおく
	*transformationMatrixDataSprite = MakeIdentity4x4();

	ComPtr<ID3D12Resource> indexResourceSprite = CreateBufferResource(device.Get(), sizeof(uint32_t) * 6);


	D3D12_INDEX_BUFFER_VIEW indexBufferViewSprite{};

	// リソースの先頭アドレスから使う
	indexBufferViewSprite.BufferLocation = indexResourceSprite->GetGPUVirtualAddress();

	// 使用するリソースのサイズはインデックス6つ分のサイズ
	indexBufferViewSprite.SizeInBytes = sizeof(uint32_t) * 6;

	// インデックスはuint32_tとする
	indexBufferViewSprite.Format = DXGI_FORMAT_R32_UINT;

	// インデックスリソースにデータを書き込む
	uint32_t* indexDataSprite = nullptr;
	indexResourceSprite->Map(0, nullptr, reinterpret_cast<void**>(&indexDataSprite));

	indexDataSprite[0] = 0;  indexDataSprite[1] = 1;   indexDataSprite[2] = 2;
	indexDataSprite[3] = 3;  indexDataSprite[4] = 4;   indexDataSprite[5] = 5;


	// VBV
	// 頂点バッファビューを作成する
	D3D12_VERTEX_BUFFER_VIEW vertexBufferView{};

	// 頂点バッファビューを作成する
	D3D12_VERTEX_BUFFER_VIEW vertexBufferViewSprite{};

	// リソールの先頭のアドレスから使う
	vertexBufferView.BufferLocation = vertexResource->GetGPUVirtualAddress();
	vertexBufferViewSprite.BufferLocation = vertexResourceSprite->GetGPUVirtualAddress();

	// 使用するリソースのサイズは頂点6つ分のサイズ
	vertexBufferView.SizeInBytes = sizeof(VertexData) * kVertexCount;
	vertexBufferViewSprite.SizeInBytes = sizeof(VertexData) * 6;

	// 頂点1つ分のサイズ
	vertexBufferView.StrideInBytes = sizeof(VertexData);
	vertexBufferViewSprite.StrideInBytes = sizeof(VertexData);

	// 頂点リソースにデータを書き込む
	VertexData* vertexData = nullptr;
	VertexData* vertexDataSprite = nullptr;

	// 書き込むためのアドレスを取得
	hr = vertexResource->Map(0, nullptr, reinterpret_cast<void**>(&vertexData));
	assert(SUCCEEDED(hr));

	ComPtr<ID3D12Resource> directionalLightResource = nullptr;
	DirectionalLight* directionalLightData = nullptr;

	directionalLightResource = CreateBufferResource(device.Get(), sizeof(DirectionalLight));

	// MapしてCPU側のアドレスを取得し、初期データを書き込む
	directionalLightResource->Map(0, nullptr, reinterpret_cast<void**>(&directionalLightData));

	directionalLightData->color = { 1.0f, 1.0f, 1.0f, 1.0f };      // 白色の光
	directionalLightData->direction = { 0.0f, -1.0f, 1.0f };     // 斜め下・手前方向へ進む光
	directionalLightData->intensity = 0.0f;

	ComPtr<ID3D12Resource> pointLightResource = CreateBufferResource(device.Get(), sizeof(PointLight));
	PointLight* pointLightData = nullptr;
	hr = pointLightResource->Map(0, nullptr, reinterpret_cast<void**>(&pointLightData));
	assert(SUCCEEDED(hr));
	pointLightData->color = { 1.0f, 0.85f, 0.65f, 1.0f };
	pointLightData->position = { 0.0f, 2.0f, -3.0f };
	pointLightData->intensity = 0.0f;
	pointLightData->radius = 10.0f;
	pointLightData->decay = 2.0f;
	pointLightData->padding[0] = 0.0f;
	pointLightData->padding[1] = 0.0f;

	ComPtr<ID3D12Resource> spotLightResource = CreateBufferResource(device.Get(), sizeof(SpotLight));
	SpotLight* spotLightData = nullptr;
	hr = spotLightResource->Map(0, nullptr, reinterpret_cast<void**>(&spotLightData));
	assert(SUCCEEDED(hr));
	spotLightData->color = { 1.0f, 1.0f, 1.0f, 1.0f };
	spotLightData->position = { 2.0f, 1.25f, 0.0f };
	spotLightData->intensity = 4.0f;
	Vector3 initialSpotDirection = { -1.0f, -1.0f, 0.0f };
	spotLightData->direction = Vector3::Normalize(initialSpotDirection);
	spotLightData->distance = 7.0f;
	spotLightData->decay = 2.0f;
	spotLightData->cosAngle = std::cos(std::numbers::pi_v<float> / 3.0f);
	spotLightData->cosFalloffStart = std::cos(std::numbers::pi_v<float> / 6.0f);
	spotLightData->padding[0] = 0.0f;

	// カメラのワールド位置を送るためのResource。Mapしたままにして、毎フレーム書き換える
	ComPtr<ID3D12Resource> cameraResource = CreateBufferResource(device.Get(), sizeof(CameraForGPU));
	CameraForGPU* cameraData = nullptr;
	cameraResource->Map(0, nullptr, reinterpret_cast<void**>(&cameraData));
	cameraData->worldPosition = { 0.0f, 0.0f, 0.0f };
	materialDataSprite->enableLighting = 0;
	materialDataSprite->shininess = 40.0f;
	materialDataSprite->specularColor = { 1.0f, 1.0f, 1.0f };
	materialDataSprite->useBlinnPhong = 1;

	const float pi = 3.14159265f;
	float latitudeStep = pi / kSubdivision;
	float longitudeStep = 2.0f * pi / kSubdivision;

	for (uint32_t latIndex = 0;latIndex < kSubdivision;++latIndex)
	{
		float theta = -pi / 2.0f + static_cast<float>(latIndex) * latitudeStep;

		for (uint32_t lonIndex = 0;lonIndex < kSubdivision;++lonIndex)
		{
			float phi = static_cast<float>(lonIndex) * longitudeStep + pi;

			uint32_t startIndex = (latIndex * kSubdivision + lonIndex) * 6;

			Vector4 a =
			{
				cosf(theta) * cosf(phi), sinf(theta), cosf(theta) * sinf(phi), 1.0f
			};

			Vector4 b =
			{
				cosf(theta + latitudeStep) * cosf(phi), sinf(theta + latitudeStep), cosf(theta + latitudeStep) * sinf(phi), 1.0f
			};

			Vector4 c =
			{
				cosf(theta) * cosf(phi + longitudeStep), sinf(theta), cosf(theta) * sinf(phi + longitudeStep), 1.0f
			};

			Vector4 d =
			{
				cosf(theta + latitudeStep) * cosf(phi + longitudeStep), sinf(theta + latitudeStep), cosf(theta + latitudeStep) * sinf(phi + longitudeStep), 1.0f
			};

			float fSubdivision = static_cast<float>(kSubdivision);
			float u1 = static_cast<float>(lonIndex) / fSubdivision;
			float u2 = static_cast<float>(lonIndex + 1) / fSubdivision;
			float v1 = 1.0f - static_cast<float>(latIndex) / fSubdivision;
			float v2 = 1.0f - static_cast<float>(latIndex + 1) / fSubdivision;

			// 三角形1
			vertexData[startIndex + 0].position = a;
			vertexData[startIndex + 0].texcoord = { u1, v1 };

			// 法線情報
			vertexData[startIndex + 0].normal.x = vertexData[startIndex + 0].position.x;
			vertexData[startIndex + 0].normal.y = vertexData[startIndex + 0].position.y;
			vertexData[startIndex + 0].normal.z = vertexData[startIndex + 0].position.z;

			vertexData[startIndex + 1].position = b;
			vertexData[startIndex + 1].texcoord = { u1, v2 };
			vertexData[startIndex + 1].normal.x = vertexData[startIndex + 1].position.x;
			vertexData[startIndex + 1].normal.y = vertexData[startIndex + 1].position.y;
			vertexData[startIndex + 1].normal.z = vertexData[startIndex + 1].position.z;

			vertexData[startIndex + 2].position = d;
			vertexData[startIndex + 2].texcoord = { u2, v2 };
			vertexData[startIndex + 2].normal.x = vertexData[startIndex + 2].position.x;
			vertexData[startIndex + 2].normal.y = vertexData[startIndex + 2].position.y;
			vertexData[startIndex + 2].normal.z = vertexData[startIndex + 2].position.z;

			// 三角形2
			vertexData[startIndex + 3].position = a;
			vertexData[startIndex + 3].texcoord = { u1, v1 };
			vertexData[startIndex + 3].normal.x = vertexData[startIndex + 3].position.x;
			vertexData[startIndex + 3].normal.y = vertexData[startIndex + 3].position.y;
			vertexData[startIndex + 3].normal.z = vertexData[startIndex + 3].position.z;

			vertexData[startIndex + 4].position = d;
			vertexData[startIndex + 4].texcoord = { u2, v2 };
			vertexData[startIndex + 4].normal.x = vertexData[startIndex + 4].position.x;
			vertexData[startIndex + 4].normal.y = vertexData[startIndex + 4].position.y;
			vertexData[startIndex + 4].normal.z = vertexData[startIndex + 4].position.z;

			vertexData[startIndex + 5].position = c;
			vertexData[startIndex + 5].texcoord = { u2, v1 };
			vertexData[startIndex + 5].normal.x = vertexData[startIndex + 5].position.x;
			vertexData[startIndex + 5].normal.y = vertexData[startIndex + 5].position.y;
			vertexData[startIndex + 5].normal.z = vertexData[startIndex + 5].position.z;
		}
	}

	vertexResourceSprite->Map(0, nullptr, reinterpret_cast<void**>(&vertexDataSprite));

	// 1枚目の三角形
	vertexDataSprite[0].position = { 0.0f, 360.0f, 0.0f, 1.0f }; // 左下
	vertexDataSprite[0].texcoord = { 0.0f, 1.0f };
	vertexDataSprite[0].normal = { 0.0f, 0.0f, -1.0f };

	vertexDataSprite[1].position = { 640.0f, 360.0f, 0.0f, 1.0f }; // 右下
	vertexDataSprite[1].texcoord = { 1.0f, 1.0f };
	vertexDataSprite[1].normal = { 0.0f, 0.0f, -1.0f };

	vertexDataSprite[2].position = { 0.0f, 0.0f, 0.0f, 1.0f }; // 左上
	vertexDataSprite[2].texcoord = { 0.0f, 0.0f };
	vertexDataSprite[2].normal = { 0.0f, 0.0f, -1.0f };

	// 2枚目の三角形 (左上 → 右下 → 右上 の順で結ぶ：コード上は反時計回り)
	vertexDataSprite[3].position = { 0.0f, 0.0f, 0.0f, 1.0f }; // 左上
	vertexDataSprite[3].texcoord = { 0.0f, 0.0f };
	vertexDataSprite[3].normal = { 0.0f, 0.0f, -1.0f };

	vertexDataSprite[4].position = { 640.0f, 360.0f, 0.0f, 1.0f }; // 右下
	vertexDataSprite[4].texcoord = { 1.0f, 1.0f };
	vertexDataSprite[4].normal = { 0.0f, 0.0f, -1.0f };

	vertexDataSprite[5].position = { 640.0f, 0.0f, 0.0f, 1.0f }; // 右上
	vertexDataSprite[5].texcoord = { 1.0f, 0.0f };
	vertexDataSprite[5].normal = { 0.0f, 0.0f, -1.0f };

	// ビューポート
	D3D12_VIEWPORT viewport{};

	// クライアント領域のサイズと一緒にして画面全体に表示
	viewport.Width = kClientWidth;
	viewport.Height = kClientHeight;
	viewport.TopLeftX = 0;
	viewport.TopLeftY = 0;
	viewport.MinDepth = 0.0f;
	viewport.MaxDepth = 1.0f;

	// シザー矩形
	D3D12_RECT scissorRect{};

	// 基本的にビューポートと同じ矩形が構成されるようにする
	scissorRect.left = 0;
	scissorRect.right = kClientWidth;
	scissorRect.top = 0;
	scissorRect.bottom = kClientHeight;

	// Transform変数を作る
	FKEngine::Particle transform{ {1.0f,1.0f,1.0f},{0.0f,0.0f,0.0f},{0.0f,1.0f,0.0f} };
	FKEngine::Particle modelTransform{ {1.0f,1.0f,1.0f},{0.0f,0.0f,0.0f},{-3.0f,1.5f,0.0f} };
	bool showParticlesOnly = true;
	bool showInstancedQuads = false;
	bool showModel = true;
	bool modelDoubleSided = modelData.material.doubleSided;
	bool applyRootNodeTransform = true;

	FKEngine::Particle cameraTransform{ {1.0f,1.0f,1.0f},{0.38f,0.0f,0.0f},{0.0f,6.0f,-16.0f} };

	// デバッグカメラ
	DebugCamera debugCamera;
	debugCamera.Initialize(kClientWidth, kClientHeight);
	debugCamera.SetTranslation(cameraTransform.translate); // 通常カメラと同じ位置から開始

	// デバッグカメラが有効かどうか
	bool isDebugCameraActive = false;


	FKEngine::Particle uvTransformSprite
	{
		{1.0f,1.0f,1.0f},
		{0.0f,0.0f,0.0f},
		{0.0f,0.0f,0.0f},
	};


	// Textureを読んで転送する
	DirectX::ScratchImage mipImages = LoadTexture("Resources/uvChecker.png");
	const DirectX::TexMetadata& metadata = mipImages.GetMetadata();
	ComPtr<ID3D12Resource> textureResource = CreateTextureResource(device.Get(), metadata);

	ComPtr<ID3D12Resource> intermediateResource = UploadTextureData(textureResource.Get(), mipImages, device.Get(), commandList.Get());

	ComPtr<ID3D12Resource> depthStencilResource = CreateDepthStencilTextureResource(device.Get(), kClientWidth, kClientHeight);

	DirectX::ScratchImage mipImages2 = LoadTexture(modelData.material.textureFilePath);
	const DirectX::TexMetadata& metadata2 = mipImages2.GetMetadata();
	ComPtr<ID3D12Resource> textureResource2 = CreateTextureResource(device.Get(), metadata2);
	ComPtr<ID3D12Resource> intermediateResource2 = UploadTextureData(textureResource2.Get(), mipImages2, device.Get(), commandList.Get());

	// Particle用のTexture(circle.png)
	DirectX::ScratchImage mipImages3 = LoadTexture("Resources/circle.png");
	const DirectX::TexMetadata& metadata3 = mipImages3.GetMetadata();
	ComPtr<ID3D12Resource> textureResource3 = CreateTextureResource(device.Get(), metadata3);
	ComPtr<ID3D12Resource> intermediateResource3 = UploadTextureData(textureResource3.Get(), mipImages3, device.Get(), commandList.Get());

	// Particle(球)用のTexture(monsterBall.png)
	DirectX::ScratchImage mipImages4 = LoadTexture("Resources/monsterBall.png");
	const DirectX::TexMetadata& metadata4 = mipImages4.GetMetadata();
	ComPtr<ID3D12Resource> textureResource4 = CreateTextureResource(device.Get(), metadata4);
	ComPtr<ID3D12Resource> intermediateResource4 = UploadTextureData(textureResource4.Get(), mipImages4, device.Get(), commandList.Get());

	// terrain.mtl の map_Kd で指定された草テクスチャ
	DirectX::ScratchImage terrainMipImages = LoadTexture(terrainData.material.textureFilePath);
	const DirectX::TexMetadata& terrainMetadata = terrainMipImages.GetMetadata();
	ComPtr<ID3D12Resource> terrainTextureResource = CreateTextureResource(device.Get(), terrainMetadata);
	ComPtr<ID3D12Resource> terrainTextureUploadResource = UploadTextureData(
		terrainTextureResource.Get(), terrainMipImages, device.Get(), commandList.Get());


	// DirectInputの初期化
	IDirectInput8* directInput = nullptr;
	hr = DirectInput8Create(winApp->GetHInstance(), DIRECTINPUT_VERSION, IID_IDirectInput8, (void**)&directInput, nullptr);
	assert(SUCCEEDED(hr));

	// キーボードデバイスの生成
	IDirectInputDevice8* keyboard = nullptr;
	hr = directInput->CreateDevice(GUID_SysKeyboard, &keyboard, NULL);
	assert(SUCCEEDED(hr));

	// 入力データ形式のセット
	hr = keyboard->SetDataFormat(&c_dfDIKeyboard);  // 標準形式
	assert(SUCCEEDED(hr));

	// 排他制御レベルのセット
	hr = keyboard->SetCooperativeLevel(hwnd, DISCL_FOREGROUND | DISCL_NONEXCLUSIVE | DISCL_NOWINKEY);
	assert(SUCCEEDED(hr));

	// マウスデバイスの生成
	IDirectInputDevice8* mouse = nullptr;
	hr = directInput->CreateDevice(GUID_SysMouse, &mouse, NULL);
	assert(SUCCEEDED(hr));

	// 入力データ形式のセット（マウスの標準形式）
	hr = mouse->SetDataFormat(&c_dfDIMouse);
	assert(SUCCEEDED(hr));

	// 排他制御レベルのセット
	hr = mouse->SetCooperativeLevel(hwnd, DISCL_FOREGROUND | DISCL_NONEXCLUSIVE);
	assert(SUCCEEDED(hr));


	// DSV用のヒープでディスクリプタの数は1。DSVはShader内で触るものではないので、ShaderVisibleはfalse
	ComPtr<ID3D12DescriptorHeap> dsvDescriptorHeap = CreateDescriptorHeap(device.Get(), D3D12_DESCRIPTOR_HEAP_TYPE_DSV, 1, false);

	// DSVの設定
	D3D12_DEPTH_STENCIL_VIEW_DESC dsvDesc{};
	dsvDesc.Format = DXGI_FORMAT_D24_UNORM_S8_UINT;        // Format。基本的にはResourceに合わせる
	dsvDesc.ViewDimension = D3D12_DSV_DIMENSION_TEXTURE2D; // 2dTexture
	// DSVHeapの先頭にDSVを作る
	device->CreateDepthStencilView(depthStencilResource.Get(), &dsvDesc, dsvDescriptorHeap->GetCPUDescriptorHandleForHeapStart());


	D3D12_SHADER_RESOURCE_VIEW_DESC srvDesc{};
	srvDesc.Format = metadata.format;
	srvDesc.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
	srvDesc.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2D;
	srvDesc.Texture2D.MipLevels = UINT(metadata.mipLevels);

	D3D12_SHADER_RESOURCE_VIEW_DESC srvDesc2{};
	srvDesc2.Format = metadata2.format;
	srvDesc2.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
	srvDesc2.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2D;
	srvDesc2.Texture2D.MipLevels = UINT(metadata2.mipLevels);

	D3D12_SHADER_RESOURCE_VIEW_DESC srvDesc3{};
	srvDesc3.Format = metadata3.format;
	srvDesc3.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
	srvDesc3.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2D;
	srvDesc3.Texture2D.MipLevels = UINT(metadata3.mipLevels);

	D3D12_SHADER_RESOURCE_VIEW_DESC srvDesc4{};
	srvDesc4.Format = metadata4.format;
	srvDesc4.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
	srvDesc4.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2D;
	srvDesc4.Texture2D.MipLevels = UINT(metadata4.mipLevels);

	// SRVを作成するDescriptorHeapの場所を決める
	D3D12_CPU_DESCRIPTOR_HANDLE textureSrvHandleCPU = GetCPUDescriptorHandle(srvDescriptorHeap.Get(), descriptorSizeSRV, 1);
	D3D12_GPU_DESCRIPTOR_HANDLE textureSrvHandleGPU = GetGPUDescriptorHandle(srvDescriptorHeap.Get(), descriptorSizeSRV, 1);

	D3D12_CPU_DESCRIPTOR_HANDLE textureSrvHandleCPU2 = GetCPUDescriptorHandle(srvDescriptorHeap.Get(), descriptorSizeSRV, 2);
	D3D12_GPU_DESCRIPTOR_HANDLE textureSrvHandleGPU2 = GetGPUDescriptorHandle(srvDescriptorHeap.Get(), descriptorSizeSRV, 2);

	// Heapの4番目にParticle用のcircle.pngのSRVを作成する（0:ImGui 1,2:Texture 3:Instancing 4:circle）
	D3D12_CPU_DESCRIPTOR_HANDLE textureSrvHandleCPU3 = GetCPUDescriptorHandle(srvDescriptorHeap.Get(), descriptorSizeSRV, 4);
	D3D12_GPU_DESCRIPTOR_HANDLE textureSrvHandleGPU3 = GetGPUDescriptorHandle(srvDescriptorHeap.Get(), descriptorSizeSRV, 4);

	// Heapの6番目にParticle(球)用のmonsterBall.pngのSRVを作成する（5:monsterBall）
	D3D12_CPU_DESCRIPTOR_HANDLE textureSrvHandleCPU4 = GetCPUDescriptorHandle(srvDescriptorHeap.Get(), descriptorSizeSRV, 5);
	D3D12_GPU_DESCRIPTOR_HANDLE textureSrvHandleGPU4 = GetGPUDescriptorHandle(srvDescriptorHeap.Get(), descriptorSizeSRV, 5);
	D3D12_CPU_DESCRIPTOR_HANDLE terrainTextureSrvHandleCPU = GetCPUDescriptorHandle(srvDescriptorHeap.Get(), descriptorSizeSRV, 6);
	D3D12_GPU_DESCRIPTOR_HANDLE terrainTextureSrvHandleGPU = GetGPUDescriptorHandle(srvDescriptorHeap.Get(), descriptorSizeSRV, 6);


	// SRVの生成
	device->CreateShaderResourceView(textureResource.Get(), &srvDesc, textureSrvHandleCPU);
	device->CreateShaderResourceView(textureResource2.Get(), &srvDesc2, textureSrvHandleCPU2);
	device->CreateShaderResourceView(textureResource3.Get(), &srvDesc3, textureSrvHandleCPU3);
	device->CreateShaderResourceView(textureResource4.Get(), &srvDesc4, textureSrvHandleCPU4);
	D3D12_SHADER_RESOURCE_VIEW_DESC terrainSrvDesc{};
	terrainSrvDesc.Format = terrainMetadata.format;
	terrainSrvDesc.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
	terrainSrvDesc.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2D;
	terrainSrvDesc.Texture2D.MipLevels = UINT(terrainMetadata.mipLevels);
	device->CreateShaderResourceView(terrainTextureResource.Get(), &terrainSrvDesc, terrainTextureSrvHandleCPU);

	////////////////////////////// Instancing ////////////////////////////
	const uint32_t kNumMaxInstance = 100; // 最大インスタンス数
	constexpr uint32_t kInstancedQuadCount = 10;
	constexpr uint32_t kInstancedQuadOffset = kNumMaxInstance + kMaxClickParticles;

	// Instancing用のTransformationMatrixリソースを作る
	Microsoft::WRL::ComPtr<ID3D12Resource> instancingResource =
		CreateBufferResource(device.Get(), sizeof(ParticleForGPU) * (kInstancedQuadOffset + kInstancedQuadCount));

	// 書き込むためのアドレスを取得
	ParticleForGPU* instancingData = nullptr;
	instancingResource->Map(0, nullptr, reinterpret_cast<void**>(&instancingData));

	// 単位行列を書き込んでおく
	for (uint32_t index = 0; index < kNumMaxInstance; ++index)
	{
		instancingData[index].WVP = MakeIdentity4x4();
		instancingData[index].World = MakeIdentity4x4();
		instancingData[index].color = { 1.0f, 1.0f, 1.0f, 1.0f };
	}

	// StructuredBuffer用のSRVを作る
	D3D12_SHADER_RESOURCE_VIEW_DESC instancingSrvDesc{};
	instancingSrvDesc.Format = DXGI_FORMAT_UNKNOWN;
	instancingSrvDesc.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
	instancingSrvDesc.ViewDimension = D3D12_SRV_DIMENSION_BUFFER;
	instancingSrvDesc.Buffer.FirstElement = 0;
	instancingSrvDesc.Buffer.Flags = D3D12_BUFFER_SRV_FLAG_NONE;
	instancingSrvDesc.Buffer.NumElements = kNumMaxInstance;
	instancingSrvDesc.Buffer.StructureByteStride = sizeof(ParticleForGPU);

	// Heapの3番目にInstancing用のSRVを作成する（0:ImGui 1,2:Texture）
	D3D12_CPU_DESCRIPTOR_HANDLE instancingSrvHandleCPU = GetCPUDescriptorHandle(srvDescriptorHeap.Get(), descriptorSizeSRV, 3);
	D3D12_GPU_DESCRIPTOR_HANDLE instancingSrvHandleGPU = GetGPUDescriptorHandle(srvDescriptorHeap.Get(), descriptorSizeSRV, 3);
	device->CreateShaderResourceView(instancingResource.Get(), &instancingSrvDesc, instancingSrvHandleCPU);

	// 同じバッファの後半をクリック演出専用のSRVとして参照する。
	instancingSrvDesc.Buffer.FirstElement = kNumMaxInstance;
	instancingSrvDesc.Buffer.NumElements = kMaxClickParticles;
	constexpr uint32_t kClickParticleSrvIndex = 7;
	const D3D12_GPU_DESCRIPTOR_HANDLE clickParticleSrv = GetGPUDescriptorHandle(
		srvDescriptorHeap.Get(), descriptorSizeSRV, kClickParticleSrvIndex);
	device->CreateShaderResourceView(instancingResource.Get(), &instancingSrvDesc,
		GetCPUDescriptorHandle(srvDescriptorHeap.Get(), descriptorSizeSRV, kClickParticleSrvIndex));
	ParticleForGPU* const clickInstancingData = instancingData + kNumMaxInstance;

	D3D12_SHADER_RESOURCE_VIEW_DESC instancedQuadSrvDesc = instancingSrvDesc;
	instancedQuadSrvDesc.Buffer.FirstElement = kInstancedQuadOffset;
	instancedQuadSrvDesc.Buffer.NumElements = kInstancedQuadCount;
	constexpr uint32_t kInstancedQuadSrvIndex = 9;
	const auto instancedQuadSrv = GetGPUDescriptorHandle(srvDescriptorHeap.Get(), descriptorSizeSRV, kInstancedQuadSrvIndex);
	device->CreateShaderResourceView(instancingResource.Get(), &instancedQuadSrvDesc,
		GetCPUDescriptorHandle(srvDescriptorHeap.Get(), descriptorSizeSRV, kInstancedQuadSrvIndex));

	const auto blackHoleResource = CreateBufferResource(device.Get(), sizeof(BlackHoleForGPU) * BlackHoleEffect::kMaxSprites);
	BlackHoleForGPU* blackHoleData = nullptr;
	hr = blackHoleResource->Map(0, nullptr, reinterpret_cast<void**>(&blackHoleData));
	assert(SUCCEEDED(hr));
	D3D12_SHADER_RESOURCE_VIEW_DESC blackHoleSrvDesc = instancingSrvDesc;
	blackHoleSrvDesc.Buffer.FirstElement = 0;
	blackHoleSrvDesc.Buffer.NumElements = BlackHoleEffect::kMaxSprites;
	blackHoleSrvDesc.Buffer.StructureByteStride = sizeof(BlackHoleForGPU);
	constexpr uint32_t kBlackHoleSrvIndex = 8;
	const D3D12_GPU_DESCRIPTOR_HANDLE blackHoleSrv = GetGPUDescriptorHandle(
		srvDescriptorHeap.Get(), descriptorSizeSRV, kBlackHoleSrvIndex);
	device->CreateShaderResourceView(blackHoleResource.Get(), &blackHoleSrvDesc,
		GetCPUDescriptorHandle(srvDescriptorHeap.Get(), descriptorSizeSRV, kBlackHoleSrvIndex));

	// クリック演出はオブジェクトの色やUV設定から独立させる。
	const auto clickParticleMaterialResource = CreateBufferResource(device.Get(), sizeof(Material));
	Material* clickParticleMaterial = nullptr;
	hr = clickParticleMaterialResource->Map(0, nullptr, reinterpret_cast<void**>(&clickParticleMaterial));
	assert(SUCCEEDED(hr));
	*clickParticleMaterial = {};
	clickParticleMaterial->color = { 1.0f, 1.0f, 1.0f, 1.0f };
	clickParticleMaterial->uvTransform = MakeIdentity4x4();
	clickParticleMaterialResource->Unmap(0, nullptr);

	// CPU側のParticleはlistで管理する（最大数を予め決めなくてよい）
	std::list<Particle> particles;
	std::vector<ClickParticle> clickParticles;
	clickParticles.reserve(kMaxClickParticles);
	BlackHoleEffect blackHole;
	const std::filesystem::path blackHoleSettingsPath = "Resources/CG3/blackhole.txt";
	BlackHoleSettings savedBlackHoleSettings;
	LoadBlackHoleSettings(blackHoleSettingsPath, savedBlackHoleSettings);
	BlackHoleSettings draftBlackHoleSettings = savedBlackHoleSettings;
#ifdef USE_IMGUI
	const char* blackHoleEditorStatus = "";
#endif
#ifdef FK_ENABLE_EFFEKSEER
	EffekseerSceneEffect cosmicMist;
	if (!cosmicMist.Initialize(device.Get(), commandQueue.Get(), swapChainDesc.BufferCount,
		swapChainResources[0]->GetDesc(), rtvDesc.Format, dsvDesc.Format,
		u"Resources/Effekseer/CosmicMist/CosmicMist.efkefc", 0.4f))
	{
		Log(logStream, "CosmicMist: failed to initialize Effekseer or load the effect.");
	}
#endif
	int selectedClickPattern = kClickPatternCycle;
	int nextClickPattern = kClickPatternFirework;
	auto lastClickParticleUpdate = std::chrono::steady_clock::now();

	// Particleを発生させるEmitter（どこから・何個・どのくらいの頻度で発生するか）
	Emitter emitter{};
	emitter.transform = { {1.0f,1.0f,1.0f},{0.0f,0.0f,0.0f},{0.0f,0.0f,0.0f} };
	emitter.count = 3;          // 3個ずつ発生
	emitter.frequency = 0.5f;   // 0.5秒ごとに発生
	emitter.frequencyTime = 0.0f; // 頻度用時刻。0で初期化

	// Δtを定義。とりあえず60fps固定
	const float kDeltaTime = 1.0f / 60.0f;

	// 風を表現するField。+x方向に15m/sの加速度、範囲は原点中心で-1〜1
	AccelerationField accelerationField;
	accelerationField.acceleration = { 15.0f, 0.0f, 0.0f };
	accelerationField.area.min = { -1.0f, -1.0f, -1.0f };
	accelerationField.area.max = { 1.0f, 1.0f, 1.0f };

	// trueでFieldの加速度を適用する（ImGuiでON/OFF切り替え）
	bool useAccelerationField = true;

	// trueでParticle用のPipeline(Instancing描画)、falseで従来のObject3d用Pipelineで描画する
	bool useInstancing = true;

	bool useModelTexture = true; // glTF/OBJのマテリアルから読み込んだテクスチャを使用する

	// trueでParticleを常にカメラの方へ向ける(Billboard)
	bool useBillboard = true;

	// trueでモンスターボールを1個だけ表示する（ライティング付きのObject3d用Pipelineで描画）
	bool showBall = true;

	// falseにするとParticleの移動と経過時間が止まる（確認用）
	bool update = true;

	// xAudioエンジンのインスタンスを生成
	hr = XAudio2Create(&xAudio2, 0, XAUDIO2_DEFAULT_PROCESSOR);

	IXAudio2MasteringVoice* createdVoice = nullptr;
	if (SUCCEEDED(hr)) { hr = xAudio2->CreateMasteringVoice(&createdVoice); }
	if (SUCCEEDED(hr))
	{
		masterVoice.reset(createdVoice);
		sound1.Load("Resources/Alarm01.wav");
		sound1.Play(xAudio2.Get());
	}
	else
	{
		Log(logStream, std::format("CG3 audio initialization failed (0x{:08X}).", static_cast<unsigned>(hr)));
	}

	while (true)
	{
		// ウィンドウのメッセージ処理。終了メッセージが来たらループを抜ける
		MSG windowMessage{};
		if (winApp->ProcessMessage(windowMessage))
		{
			break;
		}
		else
		{

			// キーボード情報の取得開始
			keyboard->Acquire();

			// 全キーの入力状態を取得する
			keyboard->GetDeviceState(sizeof(key), key);

			// マウス情報の取得開始
			mouse->Acquire();

			// マウスの入力状態（相対移動量・ボタン）を取得する
			DIMOUSESTATE mouseState{};
			mouse->GetDeviceState(sizeof(DIMOUSESTATE), &mouseState);

			if (TriggerKey(DIK_0))
			{
				OutputDebugStringA("Hit 0\n"); // 出力ウィンドウに「Hit 0」と表示
			}

			// デバッグカメラのON/OFF切り替え
			if (TriggerKey(DIK_F1))
			{
				isDebugCameraActive = !isDebugCameraActive;
			}

			bool blackHoleRequested = TriggerKey(DIK_B);
			bool blackHolePreviewRequested = false;
#ifdef FK_ENABLE_EFFEKSEER
			bool cosmicMistRequested = TriggerKey(DIK_M);
#endif
			bool mouseCapturedByImGui = false;
#ifdef USE_IMGUI
			ImGui_ImplDX12_NewFrame();
			ImGui_ImplWin32_NewFrame();
			ImGui::NewFrame();
			mouseCapturedByImGui = ImGui::GetIO().WantCaptureMouse;
			blackHoleRequested = blackHoleRequested && !ImGui::GetIO().WantCaptureKeyboard;

			ImGui::Begin("設定");
			ImGui::Checkbox("パーティクルのみ表示", &showParticlesOnly);
			ImGui::Checkbox("板ポリ10枚を表示", &showInstancedQuads);
			const char* clickPatternNames[] = { "順番に切り替え", "花火", "衝撃波", "星", "ハート", "二重らせん", "ブラックホール" };
			static_assert(IM_ARRAYSIZE(clickPatternNames) == kClickPatternCount);
			ImGui::Combo("クリック時の模様", &selectedClickPattern, clickPatternNames, IM_ARRAYSIZE(clickPatternNames));
			ImGui::TextUnformatted(isDebugCameraActive ? "画面を右クリックで発生" : "画面を左クリックで発生");
			if (ImGui::Button("中央にブラックホールを出す (B)"))
			{
				blackHoleRequested = true;
			}
			if (ImGui::CollapsingHeader("ブラックホール Editor"))
			{
				ImGui::SliderInt("吸い込む粒の数", &draftBlackHoleSettings.orbitCount,
					BlackHoleSettings::kMinOrbitCount, BlackHoleSettings::kMaxOrbitCount,
					"%d", ImGuiSliderFlags_AlwaysClamp);
				ImGui::SliderFloat("爆発までの時間", &draftBlackHoleSettings.pullDuration,
					BlackHoleSettings::kMinPullDuration, BlackHoleSettings::kMaxPullDuration,
					"%.2f 秒", ImGuiSliderFlags_AlwaysClamp);
				ImGui::ColorEdit3("主衝撃波の色", draftBlackHoleSettings.shockwaveColor.data());
				blackHolePreviewRequested = ImGui::Button("編集中の設定でプレビュー");
				if (ImGui::Button("設定を保存"))
				{
					if (SaveBlackHoleSettings(blackHoleSettingsPath, draftBlackHoleSettings))
					{
						savedBlackHoleSettings = draftBlackHoleSettings;
						blackHoleEditorStatus = "blackhole.txt に保存しました";
					}
					else
					{
						blackHoleEditorStatus = "blackhole.txt に保存できませんでした";
					}
				}
				ImGui::SameLine();
				if (ImGui::Button("保存済みの設定を読み込み"))
				{
					if (LoadBlackHoleSettings(blackHoleSettingsPath, savedBlackHoleSettings))
					{
						draftBlackHoleSettings = savedBlackHoleSettings;
						blackHoleEditorStatus = "blackhole.txt を読み込みました";
					}
					else
					{
						blackHoleEditorStatus = "blackhole.txt を読み込めませんでした";
					}
				}
				ImGui::TextUnformatted(blackHoleEditorStatus);
			}
#ifdef FK_ENABLE_EFFEKSEER
			cosmicMistRequested = cosmicMistRequested && !ImGui::GetIO().WantCaptureKeyboard;
			ImGui::BeginDisabled(!cosmicMist.IsReady());
			if (ImGui::Button("CosmicMist を再生 (M)"))
			{
				cosmicMistRequested = true;
			}
			ImGui::EndDisabled();
#endif
			ImGui::Separator();
			ImGui::ColorEdit4("色", colorArray);
			const char* blendModeNames[] = { "なし", "通常", "加算", "減算", "乗算", "スクリーン" };
			ImGui::Combo("オブジェクトの合成方法", &currentBlendMode, blendModeNames, IM_ARRAYSIZE(blendModeNames));
			ImGui::Combo("パーティクルの合成方法", &currentParticleBlendMode, blendModeNames, IM_ARRAYSIZE(blendModeNames));
			ImGui::Checkbox("モデル内のテクスチャを使用", &useModelTexture);
			ImGui::Checkbox("ビルボード表示", &useBillboard);
			ImGui::Checkbox("更新する", &update);
			// Emitterの設定
			ImGui::DragFloat3("発生位置", &emitter.transform.translate.x, 0.05f, -100.0f, 100.0f);
			int emitCount = int(emitter.count);
			if (ImGui::DragInt("発生数", &emitCount, 0.1f, 0, 20))
			{
				emitter.count = uint32_t(emitCount);
			}
			ImGui::DragFloat("発生間隔", &emitter.frequency, 0.01f, 0.05f, 5.0f);
			// ボタンを押したらEmitterの設定どおりにParticleが追加される
			if (ImGui::Button("パーティクルを追加"))
			{
				particles.splice(particles.end(), Emit(emitter, randomEngine));
			}
			ImGui::Text("加速度フィールド");
			ImGui::Checkbox("加速度フィールドを使う", &useAccelerationField);
			ImGui::DragFloat3("加速度", &accelerationField.acceleration.x, 0.1f);
			ImGui::DragFloat3("影響範囲 最小", &accelerationField.area.min.x, 0.05f);
			ImGui::DragFloat3("影響範囲 最大", &accelerationField.area.max.x, 0.05f);
			ImGui::Checkbox("パーティクルのインスタンシング", &useInstancing);
			ImGui::Separator();
			ImGui::Text("glTFモデル：plane.gltf");
			ImGui::Checkbox("glTFモデルを表示", &showModel);
			ImGui::Checkbox("モデルを両面表示", &modelDoubleSided);
			ImGui::Checkbox("RootNodeの変換を適用", &applyRootNodeTransform);
			ImGui::Text("RootNode: %s", modelData.rootNode.name.c_str());
			ImGui::DragFloat3("モデルの位置", &modelTransform.translate.x, 0.05f);
			ImGui::DragFloat3("モデルの回転", &modelTransform.rotate.x, 0.01f);
			ImGui::DragFloat3("モデルの大きさ", &modelTransform.scale.x, 0.01f, 0.01f, 10.0f);
			ImGui::Separator();
			ImGui::Text("モンスターボール");
			ImGui::Checkbox("表示する", &showBall);
			ImGui::DragFloat3("位置", &transform.translate.x, 0.05f);
			// 全成分を同じ値でスケールする（X,Y,Zが同じ値になる）
			float uniformScale = transform.scale.x;
			if (ImGui::DragFloat("全体の大きさ", &uniformScale, 0.01f, 0.01f, 10.0f))
			{
				transform.scale = { uniformScale, uniformScale, uniformScale };
			}
			ImGui::DragFloat3("各軸の大きさ", &transform.scale.x, 0.01f, 0.01f, 10.0f);
			ImGui::Separator();
			ImGui::Text("ライティング設定");

			bool enableLighting = (materialData->enableLighting != 0);
			if (ImGui::Checkbox("ライティングを有効にする", &enableLighting))
			{
				materialData->enableLighting = enableLighting ? 1 : 0;
			}

			// 光沢度（鏡面反射のハイライトの鋭さ）
			ImGui::SliderFloat("光沢度", &materialData->shininess, 1.0f, 200.0f);
			// 鏡面反射の計算方法の切り替え（ON:Blinn-Phong、OFF:Phong）
			bool useBlinnPhong = (materialData->useBlinnPhong != 0);
			if (ImGui::Checkbox("Blinn-Phong反射を使う", &useBlinnPhong))
			{
				materialData->useBlinnPhong = useBlinnPhong ? 1 : 0;
			}
			// 鏡面反射色（ハイライトの色）と、ライトの色
			ImGui::ColorEdit3("鏡面反射の色", &materialData->specularColor.x);
			ImGui::ColorEdit3("平行光の色", &directionalLightData->color.x);
			ImGui::Separator();
			ImGui::Text("ポイントライト");
			ImGui::ColorEdit3("ポイントライトの色", &pointLightData->color.x);
			ImGui::DragFloat3("ポイントライトの位置", &pointLightData->position.x, 0.05f);
			ImGui::SliderFloat("ポイントライトの明るさ", &pointLightData->intensity, 0.0f, 20.0f);
			ImGui::SliderFloat("影響範囲", &pointLightData->radius, 0.1f, 50.0f, "%.1f");
			ImGui::SliderFloat("ポイントライトの減衰率", &pointLightData->decay, 0.1f, 8.0f, "%.1f");
			ImGui::Separator();
			ImGui::Text("スポットライト");
			ImGui::ColorEdit3("スポットライトの色", &spotLightData->color.x);
			ImGui::DragFloat3("スポットライトの位置", &spotLightData->position.x, 0.05f);
			ImGui::SliderFloat("スポットライトの明るさ", &spotLightData->intensity, 0.0f, 20.0f);
			ImGui::SliderFloat("照射距離", &spotLightData->distance, 0.1f, 50.0f, "%.1f");
			ImGui::SliderFloat("スポットライトの減衰率", &spotLightData->decay, 0.1f, 8.0f, "%.1f");
			float spotDirection[3] = { spotLightData->direction.x, spotLightData->direction.y, spotLightData->direction.z };
			if (ImGui::SliderFloat3("照射方向", spotDirection, -1.0f, 1.0f))
			{
				Vector3 direction = { spotDirection[0], spotDirection[1], spotDirection[2] };
				if (direction.x != 0.0f || direction.y != 0.0f || direction.z != 0.0f)
				{
					spotLightData->direction = Vector3::Normalize(direction);
				}
			}
			float spotAngle = std::acos(std::clamp(spotLightData->cosAngle, -1.0f, 1.0f));
			if (ImGui::SliderAngle("コーンの角度", &spotAngle, 1.0f, 89.0f))
			{
				spotLightData->cosAngle = std::cos(spotAngle);
			}
			float spotConeAngleDegrees = spotAngle * (180.0f / std::numbers::pi_v<float>);
			float spotFalloffStartAngle = std::acos(std::clamp(spotLightData->cosFalloffStart, -1.0f, 1.0f));
			float maxFalloffStartAngle = spotConeAngleDegrees > 1.1f ? spotConeAngleDegrees - 0.1f : 1.0f;
			if (ImGui::SliderAngle("減衰開始角度", &spotFalloffStartAngle, 1.0f, maxFalloffStartAngle))
			{
				spotLightData->cosFalloffStart = std::cos(spotFalloffStartAngle);
			}

			// 平行光源の向きの変更
			float lightDirection[3] = { directionalLightData->direction.x, directionalLightData->direction.y, directionalLightData->direction.z };
			if (ImGui::SliderFloat3("平行光の向き", lightDirection, -1.0f, 1.0f))
			{
				Vector3 dir = { lightDirection[0], lightDirection[1], lightDirection[2] };

				if (dir.x != 0.0f || dir.y != 0.0f || dir.z != 0.0f)
				{
					directionalLightData->direction = Vector3::Normalize(dir);
				}
				else
				{
					directionalLightData->direction = { 0.0f, -1.0f, 0.0f }; // オール0の時は下向きにする
				}
			}
			ImGui::SliderFloat("平行光の明るさ", &directionalLightData->intensity, 0.0f, 3.0f);

			ImGui::DragFloat2("テクスチャ位置", &uvTransformSprite.translate.x, 0.01f, -10.0f, 10.0f);
			ImGui::DragFloat2("テクスチャ拡大率", &uvTransformSprite.scale.x, 0.01f, -10.0f, 10.0f);
			ImGui::SliderAngle("テクスチャ回転", &uvTransformSprite.rotate.z);

			ImGui::Separator();
			ImGui::Text("モデルの変形");

			ImGui::SliderAngle("X軸回転", &transform.rotate.x);
			ImGui::SliderAngle("Y軸回転", &transform.rotate.y);
			ImGui::SliderAngle("Z軸回転", &transform.rotate.z);

			ImGui::Separator();
			ImGui::Text("デバッグカメラ");
			ImGui::Text(isDebugCameraActive ? "状態：有効（F1で無効化）" : "状態：無効（F1で有効化）");
			ImGui::Checkbox("デバッグカメラを有効にする", &isDebugCameraActive);
			ImGui::Text("移動：W/A/S/D、上下：E/Q");
			ImGui::Text("視点操作：マウス");
			{
				Vector3 debugCamPos = debugCamera.GetTranslation();
				if (ImGui::DragFloat3("カメラ位置", &debugCamPos.x, 0.1f))
				{
					debugCamera.SetTranslation(debugCamPos);
				}
			}

			ImGui::End();

			ImGui::Render();
#endif

			// UIの操作ではカメラを回転させず、エフェクトも発生させない。
			if (isDebugCameraActive)
			{
				const bool isLeftMouseDown = (mouseState.rgbButtons[0] & 0x80) != 0;
				debugCamera.Update(key, mouseState.lX, mouseState.lY, isLeftMouseDown && !mouseCapturedByImGui);
			}

			const auto now = std::chrono::steady_clock::now();
			const float clickDeltaTime = std::chrono::duration<float>(now - lastClickParticleUpdate).count();
			lastClickParticleUpdate = now;
			blackHole.Update(clickDeltaTime);
			for (ClickParticle& particle : clickParticles)
			{
				particle.age += clickDeltaTime;
				particle.position.x += particle.velocity.x * clickDeltaTime;
				particle.position.y += particle.velocity.y * clickDeltaTime;
			}
			std::erase_if(clickParticles, [](const ClickParticle& particle) { return particle.age >= particle.lifeTime; });

			uint32_t numClickInstances = 0;
			uint32_t numQuadInstances = 0;
			uint32_t numBlackHoleInstances = 0;
			const UINT clickButton = isDebugCameraActive ? WM_RBUTTONDOWN : WM_LBUTTONDOWN;
			const bool sceneClicked = windowMessage.hwnd == hwnd && windowMessage.message == clickButton && !mouseCapturedByImGui;
			RECT clientRect{};
			if ((showInstancedQuads || sceneClicked || !clickParticles.empty() || blackHoleRequested || blackHolePreviewRequested || blackHole.IsActive()) &&
				GetClientRect(hwnd, &clientRect) && !IsRectEmpty(&clientRect))
			{
				const POINT clickPoint{ GET_X_LPARAM(windowMessage.lParam), GET_Y_LPARAM(windowMessage.lParam) };
				if (sceneClicked && PtInRect(&clientRect, clickPoint))
				{
					int pattern = selectedClickPattern;
					if (pattern == kClickPatternCycle)
					{
						pattern = nextClickPattern;
						nextClickPattern = nextClickPattern == kClickPatternSpiral ? kClickPatternFirework : nextClickPattern + 1;
					}
					if (pattern == kClickPatternBlackHole)
					{
						blackHoleRequested = true;
					}
					else
					{
						EmitClickBurst(clickParticles, static_cast<ClickPattern>(pattern), clickPoint, randomEngine);
					}
				}
				if (blackHolePreviewRequested)
				{
					blackHole.Start(randomEngine, draftBlackHoleSettings);
				}
				else if (blackHoleRequested)
				{
					// 起動中に保存された変更も、次の発動から使う。
					LoadBlackHoleSettings(blackHoleSettingsPath, savedBlackHoleSettings);
					blackHole.Start(randomEngine, savedBlackHoleSettings);
				}

				// 実際のクライアント領域を使い、リサイズ後もマウス座標と描画位置を一致させる。
				const float clientWidth = static_cast<float>(clientRect.right);
				const float clientHeight = static_cast<float>(clientRect.bottom);
				const Matrix4x4 overlayProjection = MakeOrthographicMatrix(0.0f, 0.0f, clientWidth, clientHeight, 0.0f, 1.0f);
				if (showInstancedQuads)
				{
					const float unit = (std::min)(clientWidth, clientHeight);
					const float halfSize = unit * 0.16f;
					// glTF の板は Y 上向き、画面座標は Y 下向き。
					const Matrix4x4 scale = MakeScaleMatrix({ halfSize, -halfSize, 1.0f });
					for (uint32_t i = 0; i < kInstancedQuadCount; ++i)
					{
						// 右下の板から描き、10枚の縁が少しずつ見えるように重ねる。
						const float offset = 4.5f - static_cast<float>(i);
						const Matrix4x4 translation = MakeTranslateMatrix({
							clientWidth * 0.58f + offset * unit * 0.027f,
							clientHeight * 0.50f + offset * unit * 0.018f, 0.5f });
						ParticleForGPU& instance = instancingData[kInstancedQuadOffset + i];
						instance.World = Multiply(scale, translation);
						instance.WVP = Multiply(instance.World, overlayProjection);
						instance.color = { 1.0f, 1.0f, 1.0f, 1.0f };
					}
					numQuadInstances = kInstancedQuadCount;
				}
				for (const ClickParticle& particle : clickParticles)
				{
					const float remaining = 1.0f - particle.age / particle.lifeTime;
					const float radius = particle.radius * (0.45f + 0.55f * remaining);
					ParticleForGPU& instance = clickInstancingData[numClickInstances++];
					instance.World = Multiply(MakeScaleMatrix({ radius, radius, 1.0f }),
						MakeTranslateMatrix({ particle.position.x, particle.position.y, 0.5f }));
					instance.WVP = Multiply(instance.World, overlayProjection);
					instance.color = particle.color;
					instance.color.w *= remaining * remaining;
				}
				for (const BlackHoleSprite& sprite : blackHole.BuildSprites(clientWidth, clientHeight))
				{
					Matrix4x4 world = Multiply(MakeScaleMatrix({ sprite.halfSize.x, sprite.halfSize.y, 1.0f }),
						MakeRotateZMatrix(sprite.rotation));
					world.m[3][0] = sprite.position.x;
					world.m[3][1] = sprite.position.y;
					world.m[3][2] = 0.5f;
					BlackHoleForGPU& instance = blackHoleData[numBlackHoleInstances++];
					instance.WVP = Multiply(world, overlayProjection);
					instance.color = { sprite.color[0], sprite.color[1], sprite.color[2], sprite.color[3] };
					instance.style = { static_cast<float>(sprite.shape), sprite.time, sprite.energy, 0.0f };
				}
			}

			//transform.rotate.y += 0.01f;



			// オブジェクトのワールド行列
			Matrix4x4 worldMatrix = MakeAffineMatrix(transform.scale, transform.rotate, transform.translate);
			Matrix4x4 worldMatrixSprite = MakeAffineMatrix(transformSprite.scale, transformSprite.rotate, transformSprite.translate);

			// カメラの行列（デバッグカメラが有効な場合はそちらを使用）
			Matrix4x4 viewMatrix{};
			if (isDebugCameraActive)
			{
				viewMatrix = debugCamera.GetViewMatrix();
			}
			else
			{
				Matrix4x4 cameraMatrix = MakeAffineMatrix(cameraTransform.scale, cameraTransform.rotate, cameraTransform.translate);
				viewMatrix = Inverse(cameraMatrix); // カメラの逆行列がビュー行列
			}

			// ビュー行列の逆行列がカメラのワールド行列。その平行移動成分がカメラのワールド位置
			{
				Matrix4x4 cameraWorldMatrix = Inverse(viewMatrix);
				cameraData->worldPosition = { cameraWorldMatrix.m[3][0], cameraWorldMatrix.m[3][1], cameraWorldMatrix.m[3][2] };
			}

			Matrix4x4 viewMatrixSprite = MakeIdentity4x4(); // スプライトはカメラの影響を受けないので、ビュー行列は単位行列

			// 投影行列
			Matrix4x4 projectionMatrix = MakePerspectiveFovMatrix(0.45f, float(kClientWidth) / float(kClientHeight), 0.1f, 100.0f);
#ifdef FK_ENABLE_EFFEKSEER
			if (cosmicMistRequested)
			{
				cosmicMist.Play(0.0f, 0.5f, 0.0f);
			}
			cosmicMist.Update(clickDeltaTime, viewMatrix.m, projectionMatrix.m);
#endif
			Matrix4x4 projectionMatrixSprite = MakeOrthographicMatrix(0.0f, 0.0f, float(kClientWidth), float(kClientHeight), 0.0f, 100.0f);

			// 行列の合成
			Matrix4x4 worldViewProjectionMatrix = Multiply(worldMatrix, Multiply(viewMatrix, projectionMatrix));
			Matrix4x4 worldViewProjectionMatrixSprite = Multiply(worldMatrixSprite, Multiply(viewMatrixSprite, projectionMatrixSprite));

			// 定数バッファへ書き込み
			transformationMatrixData->WVP = worldViewProjectionMatrix;
			transformationMatrixData->World = worldMatrix;
			// 法線用。非均一スケールでも法線が面に対して垂直のままになる
			transformationMatrixData->WorldInverseTranspose = Transpose(Inverse(worldMatrix));
			const Matrix4x4 rootMatrix = applyRootNodeTransform ? modelData.rootNode.localMatrix : MakeIdentity4x4();
			const Matrix4x4 modelWorldMatrix = Multiply(rootMatrix,
				MakeAffineMatrix(modelTransform.scale, modelTransform.rotate, modelTransform.translate));
			modelTransformationData->World = modelWorldMatrix;
			modelTransformationData->WVP = Multiply(modelWorldMatrix, Multiply(viewMatrix, projectionMatrix));
			modelTransformationData->WorldInverseTranspose = Transpose(Inverse(modelWorldMatrix));
			const Matrix4x4 terrainWorldMatrix = terrainData.rootNode.localMatrix;
			terrainTransformationData->WVP = Multiply(terrainWorldMatrix, Multiply(viewMatrix, projectionMatrix));
			terrainTransformationData->World = terrainWorldMatrix;
			terrainTransformationData->WorldInverseTranspose = Transpose(Inverse(terrainWorldMatrix));

			// Instancing用のTransformationMatrixを更新する
			Matrix4x4 viewProjectionMatrix = Multiply(viewMatrix, projectionMatrix);

			// BillboardMatrixを作る（全てのParticleで同じ行列を使える）
			Matrix4x4 billboardMatrix = MakeIdentity4x4(); // 利用しない場合は単位行列
			if (useBillboard)
			{
				// ビュー行列の逆行列がカメラのワールド行列（デバッグカメラ使用時も同じ式で求まる）
				Matrix4x4 cameraMatrix = Inverse(viewMatrix);
				// 板ポリの裏が見えているので、Y軸でπ回転させて表をカメラ側へ向ける
				Matrix4x4 backToFrontMatrix = MakeRotateYMatrix(std::numbers::pi_v<float>);
				billboardMatrix = Multiply(backToFrontMatrix, cameraMatrix);
				// 平行移動成分はいらない
				billboardMatrix.m[3][0] = 0.0f;
				billboardMatrix.m[3][1] = 0.0f;
				billboardMatrix.m[3][2] = 0.0f;
			}
			// Emitterの頻度に従ってParticleを発生させる
			if (update)
			{
				emitter.frequencyTime += kDeltaTime; // 時刻を進める
				if (emitter.frequency <= emitter.frequencyTime) // 頻度より大きいなら発生
				{
					// 発生処理。発生したParticleをparticlesの後ろに連結する
					particles.splice(particles.end(), Emit(emitter, randomEngine));
					// 余計に過ぎた時間も加味して頻度用時刻を更新する
					emitter.frequencyTime -= emitter.frequency;
				}
			}

			uint32_t numInstance = 0; // 描画すべきインスタンス数
			for (std::list<Particle>::iterator particleIterator = particles.begin();
				particleIterator != particles.end(); )
			{
				// 生存期間が過ぎたParticleはlistから消す。戻り値が次のイテレータとなる
				if ((*particleIterator).lifeTime <= (*particleIterator).currentTime)
				{
					particleIterator = particles.erase(particleIterator);
					continue;
				}

				if (update)
				{
					// Fieldの範囲内のParticleには加速度を適用する
					if (useAccelerationField && IsCollision(accelerationField.area, (*particleIterator).transform.translate))
					{
						(*particleIterator).velocity.x += accelerationField.acceleration.x * kDeltaTime;
						(*particleIterator).velocity.y += accelerationField.acceleration.y * kDeltaTime;
						(*particleIterator).velocity.z += accelerationField.acceleration.z * kDeltaTime;
					}

					// 速度を反映して移動させる
					(*particleIterator).transform.translate.x += (*particleIterator).velocity.x * kDeltaTime;
					(*particleIterator).transform.translate.y += (*particleIterator).velocity.y * kDeltaTime;
					(*particleIterator).transform.translate.z += (*particleIterator).velocity.z * kDeltaTime;
					(*particleIterator).currentTime += kDeltaTime; // 経過時間を足す
				}

				// GPU側のバッファは最大数固定なので、範囲外に書き込まないようにする（バッファオーバーラン対策）
				if (numInstance < kNumMaxInstance)
				{
					// scale * billboard * translate
					Matrix4x4 scaleMatrix = MakeScaleMatrix((*particleIterator).transform.scale);
					Matrix4x4 translateMatrix = MakeTranslateMatrix((*particleIterator).transform.translate);
					Matrix4x4 instanceWorldMatrix = Multiply(Multiply(scaleMatrix, billboardMatrix), translateMatrix);
					instanceWorldMatrix = Multiply(rootMatrix, instanceWorldMatrix);
					Matrix4x4 instanceWVPMatrix = Multiply(instanceWorldMatrix, viewProjectionMatrix);
					instancingData[numInstance].WVP = instanceWVPMatrix;
					instancingData[numInstance].World = instanceWorldMatrix;
					instancingData[numInstance].color = (*particleIterator).color;
					// 経過時間が生存時間に近づくほどαを0に近づける
					float alpha = 1.0f - ((*particleIterator).currentTime / (*particleIterator).lifeTime);
					instancingData[numInstance].color.w = alpha;
					++numInstance; // 生きているParticleの数を1つカウントする
				}
				++particleIterator; // 次のイテレータに進める
			}

			*transformationMatrixDataSprite = worldViewProjectionMatrixSprite;

			// UVTransform用の行列
			Matrix4x4 uvTransformMatrix = MakeScaleMatrix(uvTransformSprite.scale);
			uvTransformMatrix = Multiply(uvTransformMatrix, MakeRotateZMatrix(uvTransformSprite.rotate.z));
			uvTransformMatrix = Multiply(uvTransformMatrix, MakeTranslateMatrix(uvTransformSprite.translate));

			materialDataSprite->uvTransform = uvTransformMatrix;

			materialData->uvTransform = MakeIdentity4x4();

			// ImGuiでの色変更
			materialData->color.x = colorArray[0];
			materialData->color.y = colorArray[1];
			materialData->color.z = colorArray[2];
			materialData->color.w = colorArray[3];

			// これから書き込むバックバッファのインデックスを取得
			UINT backBufferIndex = swapChain->GetCurrentBackBufferIndex();

			// TransitionBarrierの設定
			D3D12_RESOURCE_BARRIER barrier{};

			// 今回のバリアはTransition
			barrier.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;

			// Noneにしておく
			barrier.Flags = D3D12_RESOURCE_BARRIER_FLAG_NONE;

			// バリアを張る対象のリソース。現在のバックバッファに対して行う。
			barrier.Transition.pResource = swapChainResources[backBufferIndex].Get();

			// 遷移前（現在）のResourceState
			barrier.Transition.StateBefore = D3D12_RESOURCE_STATE_PRESENT;

			// TransitionBarrierを張る
			barrier.Transition.StateAfter = D3D12_RESOURCE_STATE_RENDER_TARGET;
			commandList->ResourceBarrier(1, &barrier);

			// 指定した色で画面全体をクリアする
			float clearColor[] = { 0.1f,0.25f,0.5f,1.0f };

			// 描画先のRTVとDSVを設定する
			D3D12_CPU_DESCRIPTOR_HANDLE dsvHandle = dsvDescriptorHeap->GetCPUDescriptorHandleForHeapStart();
			commandList->ClearDepthStencilView(dsvHandle, D3D12_CLEAR_FLAG_DEPTH, 1.0f, 0, 0, nullptr);

			commandList->ClearRenderTargetView(rtvHandles[backBufferIndex], clearColor, 0, nullptr);

			//////////////////////////////////////////////////////////////////////////////////////////
			// 描画先のRTVを設定する
			commandList->OMSetRenderTargets(1, &rtvHandles[backBufferIndex], false, &dsvHandle);

			commandList->RSSetViewports(1, &viewport);       // Viewportを設定
			commandList->RSSetScissorRects(1, &scissorRect); // Scissorを設定

			// RootSignatureを設定。PSOに設定しているけど別途設定が必要
			commandList->SetGraphicsRootSignature(rootSignature.Get());
			commandList->SetPipelineState(graphicsPipelineStates[currentBlendMode].Get());     // PSOを設定
			// 形状を設定。PSOに設定しているものとはまた別。同じものを設定すると考えておけばよい
			commandList->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);


			// 探索用のDescriptorHeapの設定
			ComPtr<ID3D12DescriptorHeap> descriptorHeaps[] = { srvDescriptorHeap };
			commandList->SetDescriptorHeaps(1, descriptorHeaps->GetAddressOf());
			// マテリアルCBufferの場所を設定
			commandList->SetGraphicsRootConstantBufferView(0, materialResource->GetGPUVirtualAddress());
			commandList->SetGraphicsRootConstantBufferView(1, terrainWvpResource->GetGPUVirtualAddress());
			commandList->SetGraphicsRootDescriptorTable(2, terrainTextureSrvHandleGPU);
			commandList->SetGraphicsRootConstantBufferView(3, directionalLightResource->GetGPUVirtualAddress());
			// カメラとPointLightの定数バッファ
			commandList->SetGraphicsRootConstantBufferView(4, cameraResource->GetGPUVirtualAddress());
			commandList->SetGraphicsRootConstantBufferView(5, pointLightResource->GetGPUVirtualAddress());
			commandList->SetGraphicsRootConstantBufferView(6, spotLightResource->GetGPUVirtualAddress());

			// 地形を描画する
			if (!showParticlesOnly)
			{
				commandList->IASetVertexBuffers(0, 1, &terrainVertexBufferView);
				commandList->DrawInstanced(UINT(terrainData.vertices.size()), 1, 0, 0);
			}

			// glTFモデルとモンスターボールは、それぞれの変換バッファで描画する
			commandList->SetGraphicsRootConstantBufferView(1, wvpResource->GetGPUVirtualAddress());
			commandList->SetGraphicsRootDescriptorTable(2, useModelTexture ? textureSrvHandleGPU2 : textureSrvHandleGPU);

			/////////////////// 三角形用の描画
			//commandList->IASetVertexBuffers(0, 1, &vertexBufferView); //  球のVBVを設定
			commandList->IASetVertexBuffers(0, 1, &vertexBufferViewModel); // モデルのVBVを設定

			//commandList->DrawInstanced(kVertexCount, 1, 0, 0);
			if (!showParticlesOnly && showModel)
			{
				commandList->SetPipelineState(modelDoubleSided
					? doubleSidedGraphicsPipelineStates[currentBlendMode].Get()
					: graphicsPipelineStates[currentBlendMode].Get());
				commandList->SetGraphicsRootConstantBufferView(1, modelWvpResource->GetGPUVirtualAddress());
				commandList->DrawInstanced(UINT(modelData.vertices.size()), 1, 0, 0);
			}

			// モンスターボールを1個だけ描画する（Enable LightingやLight Directionなどが効く）
			if (!showParticlesOnly && showBall)
			{
				commandList->SetPipelineState(graphicsPipelineStates[currentBlendMode].Get());
				commandList->SetGraphicsRootConstantBufferView(1, wvpResource->GetGPUVirtualAddress());
				commandList->IASetVertexBuffers(0, 1, &vertexBufferView); // 球のVBV
				commandList->SetGraphicsRootDescriptorTable(2, textureSrvHandleGPU4); // monsterBall.png
				commandList->DrawInstanced(kVertexCount, 1, 0, 0);
			}

			///////////////////////////////////

			////////////////// Spriteの描画。変更が必要なものだけ変更する
			commandList->IASetVertexBuffers(0, 1, &vertexBufferViewSprite); // VBVを設定

			commandList->SetGraphicsRootConstantBufferView(0, materialResourceSprite->GetGPUVirtualAddress());

			// transformationMatrixの場所を設定
			commandList->SetGraphicsRootConstantBufferView(1, transformationMatrixResourceSprite->GetGPUVirtualAddress());

			commandList->SetGraphicsRootDescriptorTable(2, textureSrvHandleGPU);

			commandList->IASetIndexBuffer(&indexBufferViewSprite);

			// 描画！（DrawCall/ドローコール）6頂点で1つのインスタンス。
			//commandList->DrawInstanced(6, 1, 0, 0);
			//commandList->DrawIndexedInstanced(6, 1, 0, 0, 0);
			///////////////////////////////////

#ifdef FK_ENABLE_EFFEKSEER
			if (cosmicMist.Draw(commandList.Get(), swapChainResources[backBufferIndex].Get()))
			{
				// Effekseer が設定したヒープから、CG3 のパーティクルと ImGui 用のヒープに戻す。
				commandList->SetDescriptorHeaps(1, descriptorHeaps->GetAddressOf());
			}
#endif

			////////////////// Particle(Instancing)の描画
			// RootSignatureが変わるので、必要なものは全て設定し直す
			if ((useInstancing && numInstance > 0) || numQuadInstances > 0 || numClickInstances > 0 || numBlackHoleInstances > 0)
			{
				assert(kNumMaxInstance <= 100); // 確保したResourceの数を超えないようにする

				commandList->SetGraphicsRootSignature(particleRootSignature.Get());
				commandList->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
				commandList->IASetVertexBuffers(0, 1, &vertexBufferViewModel);

				if (numQuadInstances > 0)
				{
					commandList->SetPipelineState(instancedQuadPipelineState.Get());
					commandList->SetGraphicsRootConstantBufferView(0, clickParticleMaterialResource->GetGPUVirtualAddress());
					commandList->SetGraphicsRootDescriptorTable(1, instancedQuadSrv);
					commandList->SetGraphicsRootDescriptorTable(2, textureSrvHandleGPU); // uvChecker.png
					commandList->DrawInstanced(UINT(modelData.vertices.size()), numQuadInstances, 0, 0);
				}
				commandList->SetGraphicsRootDescriptorTable(2, textureSrvHandleGPU3); // circle.png

				if (useInstancing && numInstance > 0)
				{
					commandList->SetPipelineState(particlePipelineStates[currentParticleBlendMode].Get());
					commandList->SetGraphicsRootConstantBufferView(0, materialResource->GetGPUVirtualAddress());
					commandList->SetGraphicsRootDescriptorTable(1, instancingSrvHandleGPU);
					commandList->DrawInstanced(UINT(modelData.vertices.size()), numInstance, 0, 0);
				}
				if (numClickInstances > 0)
				{
					commandList->SetPipelineState(clickParticlePipelineState.Get());
					commandList->SetGraphicsRootConstantBufferView(0, clickParticleMaterialResource->GetGPUVirtualAddress());
					commandList->SetGraphicsRootDescriptorTable(1, clickParticleSrv);
					commandList->DrawInstanced(UINT(modelData.vertices.size()), numClickInstances, 0, 0);
				}
				if (numBlackHoleInstances > 0)
				{
					commandList->SetPipelineState(blackHolePipelineState.Get());
					commandList->SetGraphicsRootDescriptorTable(1, blackHoleSrv);
					commandList->DrawInstanced(UINT(modelData.vertices.size()), numBlackHoleInstances, 0, 0);
				}
			}
			///////////////////////////////////

#ifdef USE_IMGUI
			// 実際のcommandListのImGuiの描画コマンドを頼む
			ImGui_ImplDX12_RenderDrawData(ImGui::GetDrawData(), commandList.Get());
#endif
			//////////////////////////////////////////////////////////////////////////////////////////


			// 画面に描く処理はすべて終わり、画面に映すので、状態を遷移
			// 今回はRenderTargetからPresentにする
			barrier.Transition.StateBefore = D3D12_RESOURCE_STATE_RENDER_TARGET;
			barrier.Transition.StateAfter = D3D12_RESOURCE_STATE_PRESENT;

			// TransitionBarrierを張る
			commandList->ResourceBarrier(1, &barrier);

			// コマンドリストの内容を確定させる。全てのコマンドを積んでからCloseすること
			hr = commandList->Close();
			assert(SUCCEEDED(hr));

			// GPUにコマンドリストの実行を行わせる
			ComPtr<ID3D12CommandList> commandLists[] = { commandList.Get() };
			commandQueue->ExecuteCommandLists(1, commandLists->GetAddressOf());

			// GPUとOUに画面の交換を行うよう通知する
			swapChain->Present(1, 0);

			// Fenceの値を更新
			fenceValue++;

			// GPUがここまでたどりついたときに、Fenceの値を指定した値に代入するようにSignalを送る
			commandQueue->Signal(fence.Get(), fenceValue);

			// Fenceの値が指定したSignal値二たどり着いているか確認する
			// GetCompletedValueの初期値はFence作成時に渡した初期値
			if (fence->GetCompletedValue() < fenceValue)
			{
				// 指定したSignalにたどり着いていないので、たどり着くまで待つようにイベントを設定する
				fence->SetEventOnCompletion(fenceValue, fenceEvent);

				// イベントを待つ
				WaitForSingleObject(fenceEvent, INFINITE);
			}

			// 次のフレーム用のコマンドリストを準備
			hr = commandAllocator->Reset();
			assert(SUCCEEDED(hr));
			hr = commandList->Reset(commandAllocator.Get(), nullptr);
			assert(SUCCEEDED(hr));

			// 前フレームのキー入力状態を保存
			memcpy(keyPre, key, sizeof(key));
		}
	}

	// 文字列を格納する
	std::string str0{ "STRING!!!" };
	int number = 10;

	// 整数を文字列にする
	std::string str1{ std::to_string(10) };

	Log(logStream, std::format("End Message: {}, Value: {}", str0, number));
	Log(logStream, "Hello, DirectX! Shutdown successful.");

#ifdef USE_IMGUI
	// ImGuiの終了処理
	ImGui_ImplDX12_Shutdown();
	ImGui_ImplWin32_Shutdown();
	ImGui::DestroyContext();
#endif

	CloseHandle(fenceEvent);


	// ウィンドウの終了処理
	winApp->Finalize();

	return 0;
}
